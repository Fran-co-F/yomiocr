// SPDX-License-Identifier: GPL-3.0-or-later
package io.yomiocr.app;

import android.content.Context;
import android.graphics.PixelFormat;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.util.DisplayMetrics;
import android.util.Log;
import android.view.Choreographer;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.ViewConfiguration;
import android.view.WindowManager;

import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;

/**
 * Administra las superficies overlay (TYPE_APPLICATION_OVERLAY) donde el núcleo en C dibuja el
 * popup de diccionario (id=0) y el resaltado de la palabra (id=1) mediante EGL/GLES2.
 */
public final class OverlayManager {
    private static final String TAG = "yomiocr";
    private static final int MAX_SUPS = 4;

    private static volatile OverlayManager instancia;

    private final Context appCtx;
    private final WindowManager wm;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private final Ventana[] ventanas = new Ventana[MAX_SUPS];
    private final int touchSlop;
    private volatile Runnable beforeCaptureHide;
    private volatile Runnable afterCaptureShow;

    public static void init(Context ctx) {
        if (instancia == null) {
            synchronized (OverlayManager.class) {
                if (instancia == null) {
                    instancia = new OverlayManager(ctx.getApplicationContext());
                }
            }
        }
    }

    public static OverlayManager getInstance() {
        return instancia;
    }

    public void setBubbleHooks(Runnable hide, Runnable show) {
        this.beforeCaptureHide = hide;
        this.afterCaptureShow = show;
    }

    private OverlayManager(Context ctx) {
        this.appCtx = ctx;
        this.wm = (WindowManager) ctx.getSystemService(Context.WINDOW_SERVICE);
        this.touchSlop = ViewConfiguration.get(ctx).getScaledTouchSlop();
    }

    public boolean canDrawOverlays() {
        return Settings.canDrawOverlays(appCtx);
    }

    private float getDensity() {
        DisplayMetrics dm = appCtx.getResources().getDisplayMetrics();
        return dm.density > 0 ? dm.density : 2.0f;
    }

    /**
     * Crea o reposiciona/redimensiona el overlay `id` en coordenadas físicas (x, y, w, h) y devuelve
     * su Surface lista para ANativeWindow_fromSurface.
     */
    public Surface showOverlay(int id, int x, int y, int w, int h, boolean touchable) {
        if (id < 0 || id >= MAX_SUPS || wm == null || !canDrawOverlays()) return null;
        final int fw = Math.max(2, w);
        final int fh = Math.max(2, h);
        final AtomicReference<CountDownLatch> latchRef = new AtomicReference<>();
        final AtomicReference<Ventana> vRef = new AtomicReference<>();
        final CountDownLatch uiDone = new CountDownLatch(1);

        ui.post(() -> {
            try {
                Ventana v = ventanas[id];
                if (v == null) {
                    v = new Ventana(id);
                    ventanas[id] = v;
                }
                v.touchable = touchable;
                vRef.set(v);
                latchRef.set(v.mostrarEnUi(x, y, fw, fh, touchable));
            } catch (Exception e) {
                Log.e(TAG, "showOverlay(" + id + ") error: " + e.getMessage());
            } finally {
                uiDone.countDown();
            }
        });

        try {
            uiDone.await(500, TimeUnit.MILLISECONDS);
            CountDownLatch ready = latchRef.get();
            if (ready != null) {
                ready.await(500, TimeUnit.MILLISECONDS);
            }
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        }
        Ventana v = vRef.get();
        if (v == null) {
            Log.e(TAG, "showOverlay(" + id + "): ventana nula");
            return null;
        }
        Surface s = v.surface;
        if (s == null || !s.isValid()) {
            Log.e(TAG, "showOverlay(" + id + "): Surface no lista tras espera (" + fw + "x" + fh + ")");
            return null;
        }
        return s;
    }

    public void setOverlayInput(int id, boolean touchable) {
        if (id < 0 || id >= MAX_SUPS || wm == null) return;
        ui.post(() -> {
            Ventana v = ventanas[id];
            if (v == null || !v.agregada) return;
            v.touchable = touchable;
            v.aplicarFlags();
            try {
                wm.updateViewLayout(v.sv, v.lp);
            } catch (Exception e) {
                Log.e(TAG, "setOverlayInput(" + id + ") error: " + e.getMessage());
            }
        });
    }

    public void hideOverlay(int id) {
        if (id < 0 || id >= MAX_SUPS || wm == null) return;
        CountDownLatch done = new CountDownLatch(1);
        ui.post(() -> {
            try {
                Ventana v = ventanas[id];
                if (v != null) {
                    v.ocultarEnUi();
                    ventanas[id] = null;
                }
            } finally {
                done.countDown();
            }
        });
        try {
            done.await(300, TimeUnit.MILLISECONDS);
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        }
    }

    public void hideAll() {
        for (int i = 0; i < MAX_SUPS; i++) hideOverlay(i);
    }

    /**
     * Espera 2 vsyncs de SurfaceFlinger tras ocultar overlays/burbuja para que no salgan en la
     * captura de MediaProjection.
     */
    public void syncBeforeCapture() {
        Runnable hide = beforeCaptureHide;
        if (hide != null) {
            CountDownLatch hDone = new CountDownLatch(1);
            ui.post(() -> {
                try {
                    hide.run();
                } finally {
                    hDone.countDown();
                }
            });
            try {
                hDone.await(150, TimeUnit.MILLISECONDS);
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
            }
        }
        CapturaService cap = CapturaService.getInstance();
        if (cap != null) cap.descartarPendientes();

        CountDownLatch vsync = new CountDownLatch(1);
        ui.post(() -> Choreographer.getInstance().postFrameCallback(t1 ->
                Choreographer.getInstance().postFrameCallback(t2 -> vsync.countDown())));
        try {
            vsync.await(120, TimeUnit.MILLISECONDS);
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        }
    }

    public void restoreAfterCapture() {
        Runnable show = afterCaptureShow;
        if (show != null) ui.post(show);
    }

    private final class Ventana implements SurfaceHolder.Callback {
        final int id;
        final SurfaceView sv;
        final WindowManager.LayoutParams lp;
        boolean agregada;
        boolean touchable;
        volatile Surface surface;
        volatile CountDownLatch readyLatch = new CountDownLatch(1);

        /* Estado táctil para desplazamiento (scroll) y toque en botones Anki */
        private float downX, downY, lastY;
        private boolean arrastrando;

        Ventana(int id) {
            this.id = id;
            this.sv = new SurfaceView(appCtx);
            this.sv.setZOrderOnTop(true);
            this.sv.getHolder().setFormat(PixelFormat.TRANSLUCENT);
            this.sv.getHolder().addCallback(this);
            this.sv.setOnTouchListener(this::manejarToque);

            this.lp = new WindowManager.LayoutParams(
                    2, 2,
                    WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY,
                    0,
                    PixelFormat.TRANSLUCENT
            );
            this.lp.gravity = Gravity.TOP | Gravity.START;
            if (Build.VERSION.SDK_INT >= 30) {
                this.lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS;
            } else if (Build.VERSION.SDK_INT >= 28) {
                this.lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            }
            aplicarFlags();
        }

        void aplicarFlags() {
            int f = WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
                    | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN
                    | WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS;
            if (touchable) {
                f |= WindowManager.LayoutParams.FLAG_WATCH_OUTSIDE_TOUCH;
            } else {
                f |= WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE;
            }
            lp.flags = f;
        }

        CountDownLatch mostrarEnUi(int x, int y, int w, int h, boolean recibe) {
            this.touchable = recibe;
            aplicarFlags();
            lp.x = x;
            lp.y = y;
            lp.width = w;
            lp.height = h;
            sv.getHolder().setFixedSize(w, h);
            if (!agregada) {
                readyLatch = new CountDownLatch(1);
                wm.addView(sv, lp);
                agregada = true;
                return readyLatch;
            }
            wm.updateViewLayout(sv, lp);
            return (surface != null && surface.isValid()) ? null : readyLatch;
        }

        void ocultarEnUi() {
            if (!agregada) return;
            try {
                wm.removeViewImmediate(sv);
            } catch (Exception e) {
                try {
                    wm.removeView(sv);
                } catch (Exception ignored) {
                }
            }
            agregada = false;
            surface = null;
        }

        @Override
        public void surfaceCreated(SurfaceHolder holder) {
            surface = holder.getSurface();
            readyLatch.countDown();
        }

        @Override
        public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
            surface = holder.getSurface();
            readyLatch.countDown();
        }

        @Override
        public void surfaceDestroyed(SurfaceHolder holder) {
            surface = null;
            NativeBridge.onSurfaceLost(id);
        }

        private boolean manejarToque(android.view.View v, MotionEvent ev) {
            if (!touchable) return false;
            int act = ev.getActionMasked();
            if (act == MotionEvent.ACTION_OUTSIDE) {
                NativeBridge.sendDismiss();
                return true;
            }
            float d = getDensity();
            float lx = ev.getX() / d;
            float ly = ev.getY() / d;
            switch (act) {
                case MotionEvent.ACTION_DOWN:
                    downX = ev.getX();
                    downY = ev.getY();
                    lastY = ev.getY();
                    arrastrando = false;
                    NativeBridge.sendPointerEnter(id, lx, ly);
                    return true;
                case MotionEvent.ACTION_MOVE: {
                    float dy = ev.getY() - lastY;
                    if (!arrastrando && (Math.abs(ev.getY() - downY) > touchSlop
                            || Math.abs(ev.getX() - downX) > touchSlop)) {
                        arrastrando = true;
                    }
                    if (arrastrando && Math.abs(dy) > 0.5f) {
                        /* En ocrpop.c: desp += v * 2.5; pasar -dy_dp / 2.5 sigue el dedo 1:1 */
                        NativeBridge.sendPointerAxis(id, -(dy / d) / 2.5);
                        lastY = ev.getY();
                    }
                    return true;
                }
                case MotionEvent.ACTION_UP:
                    if (!arrastrando) {
                        NativeBridge.sendPointerClick(id, lx, ly);
                    }
                    NativeBridge.sendPointerLeave(id);
                    return true;
                case MotionEvent.ACTION_CANCEL:
                    NativeBridge.sendPointerLeave(id);
                    return true;
                default:
                    return false;
            }
        }
    }
}
