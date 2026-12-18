// SPDX-License-Identifier: GPL-3.0-or-later
package io.yomiocr.app;

import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.PixelFormat;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.provider.Settings;
import android.util.DisplayMetrics;
import android.util.Log;
import android.view.Gravity;
import android.view.HapticFeedbackConstants;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.WindowManager;

/**
 * Burbuja flotante arrastrable que hace de disparador y cursor (plat_cursor / plat_shift):
 * - Arrastrar: posiciona la mira sobre el texto japonés.
 * - Toque corto: captura la pantalla y busca la palabra bajo el centro de la burbuja.
 * - Mantener apretado y deslizar: escaneo en vivo (como mantener Shift en escritorio); al soltar,
 *   el popup queda fijo para desplazar definiciones o enviar a Anki.
 */
public class OverlayService extends Service {
    private static final String TAG = "yomiocr";
    private static final int TAM_DP = 46;
    private static final long LONG_PRESS_MS = 280;

    private static volatile OverlayService instancia;

    private WindowManager wm;
    private WindowManager.LayoutParams lp;
    private BurbujaView burbuja;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private int tamPx;
    private int touchSlop;
    private float density;

    /* Estado de gestos */
    private float downRawX, downRawY;
    private int startWinX, startWinY;
    private boolean movido;
    private boolean escaneoVivo;
    private Runnable longPressTask;

    public static boolean isRunning() {
        return instancia != null;
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    @Override
    public void onCreate() {
        super.onCreate();
        NativeBridge.attachContext(this);
        wm = (WindowManager) getSystemService(Context.WINDOW_SERVICE);
        DisplayMetrics dm = getResources().getDisplayMetrics();
        density = dm.density > 0 ? dm.density : 2.0f;
        tamPx = Math.round(TAM_DP * density);
        touchSlop = ViewConfiguration.get(this).getScaledTouchSlop();
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (!Settings.canDrawOverlays(this)) {
            Log.w(TAG, "OverlayService: falta permiso SYSTEM_ALERT_WINDOW");
            stopSelf();
            return START_NOT_STICKY;
        }
        mostrarBurbuja();
        OverlayManager om = OverlayManager.getInstance();
        if (om != null) {
            om.setBubbleHooks(this::ocultarParaCaptura, this::mostrarTrasCaptura);
        }
        instancia = this;
        return START_NOT_STICKY;
    }

    private void mostrarBurbuja() {
        if (burbuja != null || wm == null) return;
        burbuja = new BurbujaView(this);
        DisplayMetrics dm = new DisplayMetrics();
        if (wm.getDefaultDisplay() != null) wm.getDefaultDisplay().getRealMetrics(dm);
        else dm = getResources().getDisplayMetrics();

        lp = new WindowManager.LayoutParams(
                tamPx, tamPx,
                WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY,
                WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
                        | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN
                        | WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS,
                PixelFormat.TRANSLUCENT
        );
        lp.gravity = Gravity.TOP | Gravity.START;
        if (Build.VERSION.SDK_INT >= 30) {
            lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS;
        } else if (Build.VERSION.SDK_INT >= 28) {
            lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        }
        lp.x = Math.max(0, dm.widthPixels - tamPx - Math.round(16 * density));
        lp.y = Math.max(0, dm.heightPixels / 3);

        burbuja.setOnTouchListener(this::manejarToque);
        wm.addView(burbuja, lp);
        Log.i(TAG, "Burbuja flotante mostrada");
    }

    private void ocultarParaCaptura() {
        if (burbuja != null) burbuja.setVisibility(View.INVISIBLE);
    }

    private void mostrarTrasCaptura() {
        if (burbuja != null) burbuja.setVisibility(View.VISIBLE);
    }

    private int centroXDp() {
        return Math.round((lp.x + tamPx / 2f) / density);
    }

    private int centroYDp() {
        return Math.round((lp.y + tamPx / 2f) / density);
    }

    private boolean manejarToque(View v, MotionEvent ev) {
        switch (ev.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                downRawX = ev.getRawX();
                downRawY = ev.getRawY();
                startWinX = lp.x;
                startWinY = lp.y;
                movido = false;
                escaneoVivo = false;
                cancelarLongPress();
                longPressTask = () -> {
                    if (!movido) {
                        escaneoVivo = true;
                        burbuja.setActivo(true);
                        burbuja.performHapticFeedback(HapticFeedbackConstants.LONG_PRESS);
                        NativeBridge.triggerScanStart(centroXDp(), centroYDp());
                    }
                };
                ui.postDelayed(longPressTask, LONG_PRESS_MS);
                return true;

            case MotionEvent.ACTION_MOVE: {
                float dx = ev.getRawX() - downRawX;
                float dy = ev.getRawY() - downRawY;
                if (!movido && (Math.abs(dx) > touchSlop || Math.abs(dy) > touchSlop)) {
                    movido = true;
                    if (!escaneoVivo) cancelarLongPress();
                }
                if (movido || escaneoVivo) {
                    DisplayMetrics dm = new DisplayMetrics();
                    if (wm.getDefaultDisplay() != null) wm.getDefaultDisplay().getRealMetrics(dm);
                    int nx = Math.round(startWinX + dx);
                    int ny = Math.round(startWinY + dy);
                    if (dm.widthPixels > 0) nx = Math.max(0, Math.min(nx, dm.widthPixels - tamPx));
                    if (dm.heightPixels > 0) ny = Math.max(0, Math.min(ny, dm.heightPixels - tamPx));
                    lp.x = nx;
                    lp.y = ny;
                    try {
                        wm.updateViewLayout(burbuja, lp);
                    } catch (Exception ignored) {
                    }
                    if (escaneoVivo) {
                        NativeBridge.triggerScanMove(centroXDp(), centroYDp());
                    }
                }
                return true;
            }

            case MotionEvent.ACTION_UP:
                cancelarLongPress();
                if (escaneoVivo) {
                    escaneoVivo = false;
                    burbuja.setActivo(false);
                    NativeBridge.triggerScanEnd();
                } else if (!movido) {
                    /* Toque corto en la burbuja: buscar bajo su centro */
                    burbuja.performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP);
                    burbuja.setActivo(true);
                    ui.postDelayed(() -> { if (burbuja != null && !escaneoVivo) burbuja.setActivo(false); }, 220);
                    int cx = centroXDp(), cy = centroYDp();
                    Log.i(TAG, "Toque en burbuja -> buscar en (" + cx + ", " + cy + ") dp, core=" + NativeBridge.isCoreRunning());
                    if (!NativeBridge.isCoreRunning()) {
                        NativeBridge.startCore();
                        ui.postDelayed(() -> NativeBridge.triggerScanTap(cx, cy), 150);
                    } else {
                        NativeBridge.triggerScanTap(cx, cy);
                    }
                }
                return true;

            case MotionEvent.ACTION_CANCEL:
                cancelarLongPress();
                if (escaneoVivo) {
                    escaneoVivo = false;
                    burbuja.setActivo(false);
                    NativeBridge.triggerScanEnd();
                }
                return true;

            default:
                return false;
        }
    }

    private void cancelarLongPress() {
        if (longPressTask != null) {
            ui.removeCallbacks(longPressTask);
            longPressTask = null;
        }
    }

    @Override
    public void onDestroy() {
        cancelarLongPress();
        OverlayManager om = OverlayManager.getInstance();
        if (om != null) om.setBubbleHooks(null, null);
        if (burbuja != null && wm != null) {
            try {
                wm.removeViewImmediate(burbuja);
            } catch (Exception ignored) {
            }
            burbuja = null;
        }
        if (instancia == this) instancia = null;
        super.onDestroy();
    }

    /** Mira circular semitransparente con el kanji 読 y retícula central al escanear. */
    private final class BurbujaView extends View {
        private final Paint pFondo = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint pBorde = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint pTexto = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint pMira = new Paint(Paint.ANTI_ALIAS_FLAG);
        private boolean activo;

        BurbujaView(Context ctx) {
            super(ctx);
            pFondo.setStyle(Paint.Style.FILL);
            pBorde.setStyle(Paint.Style.STROKE);
            pBorde.setStrokeWidth(2.5f * density);
            pTexto.setColor(Color.parseColor("#E3E3E8"));
            pTexto.setTextAlign(Paint.Align.CENTER);
            pTexto.setTextSize(18f * density);
            pMira.setColor(Color.parseColor("#B4C8FF"));
            pMira.setStyle(Paint.Style.STROKE);
            pMira.setStrokeWidth(1.5f * density);
            aplicarColores();
        }

        void setActivo(boolean a) {
            if (activo == a) return;
            activo = a;
            aplicarColores();
            invalidate();
        }

        private void aplicarColores() {
            if (activo) {
                pFondo.setColor(Color.argb(110, 36, 44, 72));
                pBorde.setColor(Color.parseColor("#9BB7E8"));
            } else {
                pFondo.setColor(Color.argb(185, 28, 28, 37));
                pBorde.setColor(Color.parseColor("#8A8AB8"));
            }
        }

        @Override
        protected void onDraw(Canvas c) {
            float cx = getWidth() / 2f;
            float cy = getHeight() / 2f;
            float r = Math.min(cx, cy) - 2f * density;
            c.drawCircle(cx, cy, r, pFondo);
            c.drawCircle(cx, cy, r, pBorde);
            if (activo) {
                float d = 7f * density;
                c.drawLine(cx - d, cy, cx + d, cy, pMira);
                c.drawLine(cx, cy - d, cx, cy + d, pMira);
            } else {
                Paint.FontMetrics fm = pTexto.getFontMetrics();
                float ty = cy - (fm.ascent + fm.descent) / 2f;
                c.drawText("読", cx, ty, pTexto);
            }
        }
    }
}
