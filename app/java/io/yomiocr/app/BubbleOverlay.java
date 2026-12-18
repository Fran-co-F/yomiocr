// SPDX-License-Identifier: GPL-3.0-or-later
package io.yomiocr.app;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.PixelFormat;
import android.os.Build;
import android.os.Handler;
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
 * Burbuja flotante arrastrable administrada dentro del propio servicio en primer plano
 * (CapturaService) para evitar que HyperOS/Android cierre un servicio en segundo plano aparte.
 */
public final class BubbleOverlay {
    private static final String TAG = "yomiocr";
    private static final int TAM_DP = 46;
    private static final long LONG_PRESS_MS = 280;

    private final Context ctx;
    private final WindowManager wm;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private final int tamPx;
    private final int touchSlop;
    private final float density;

    private WindowManager.LayoutParams lp;
    private BurbujaView burbuja;

    private float downRawX, downRawY;
    private int startWinX, startWinY;
    private boolean movido;
    private boolean escaneoVivo;
    private Runnable longPressTask;

    public BubbleOverlay(Context ctx) {
        this.ctx = ctx;
        this.wm = (WindowManager) ctx.getSystemService(Context.WINDOW_SERVICE);
        DisplayMetrics dm = ctx.getResources().getDisplayMetrics();
        this.density = dm.density > 0 ? dm.density : 2.0f;
        this.tamPx = Math.round(TAM_DP * density);
        this.touchSlop = ViewConfiguration.get(ctx).getScaledTouchSlop();
    }

    public void show() {
        ui.post(() -> {
            if (!Settings.canDrawOverlays(ctx) || wm == null || burbuja != null) return;
            burbuja = new BurbujaView(ctx);
            DisplayMetrics dm = new DisplayMetrics();
            if (wm.getDefaultDisplay() != null) wm.getDefaultDisplay().getRealMetrics(dm);
            else dm = ctx.getResources().getDisplayMetrics();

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
            try {
                wm.addView(burbuja, lp);
                OverlayManager om = OverlayManager.getInstance();
                if (om != null) om.setBubbleHooks(this::ocultarParaCaptura, this::mostrarTrasCaptura);
                Log.i(TAG, "Burbuja flotante mostrada (en servicio en primer plano)");
            } catch (Exception e) {
                Log.e(TAG, "Error al mostrar burbuja: " + e.getMessage());
                burbuja = null;
            }
        });
    }

    public void recenter() {
        ui.post(() -> {
            if (burbuja == null || wm == null || lp == null) {
                show();
                return;
            }
            DisplayMetrics dm = new DisplayMetrics();
            if (wm.getDefaultDisplay() != null) wm.getDefaultDisplay().getRealMetrics(dm);
            else dm = ctx.getResources().getDisplayMetrics();
            lp.x = Math.max(0, dm.widthPixels - tamPx - Math.round(16 * density));
            lp.y = Math.max(0, dm.heightPixels / 3);
            burbuja.setVisibility(View.VISIBLE);
            try {
                wm.updateViewLayout(burbuja, lp);
            } catch (Exception ignored) {
            }
        });
    }

    public void hide() {
        ui.post(() -> {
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
        });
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
                    if (!movido && burbuja != null) {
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
                    if (burbuja != null) burbuja.setActivo(false);
                    NativeBridge.triggerScanEnd();
                } else if (!movido) {
                    if (burbuja != null) {
                        burbuja.performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP);
                        burbuja.setActivo(true);
                        ui.postDelayed(() -> {
                            if (burbuja != null && !escaneoVivo) burbuja.setActivo(false);
                        }, 220);
                    }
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
                    if (burbuja != null) burbuja.setActivo(false);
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
