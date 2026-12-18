// SPDX-License-Identifier: GPL-3.0-or-later
package io.yomiocr.app;

import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.view.Surface;
import android.widget.Toast;

public final class NativeBridge {
    private static volatile Context appCtx;
    private static final Handler UI = new Handler(Looper.getMainLooper());

    static {
        System.loadLibrary("onnxruntime");
        System.loadLibrary("yomiocr");
    }

    private NativeBridge() {}

    public static void attachContext(Context ctx) {
        appCtx = ctx.getApplicationContext();
        OverlayManager.init(appCtx);
    }

    public static native String getVersion();

    public static native void initPaths(String filesDir, String cacheDir);

    public static native void updateDisplay(int widthPx, int heightPx, float density, int rotation);

    public static native boolean startCore();

    public static native void stopCore();

    public static native boolean isCoreRunning();

    public static native void triggerScanTap(int xDp, int yDp);

    public static native void triggerScanStart(int xDp, int yDp);

    public static native void triggerScanMove(int xDp, int yDp);

    public static native void triggerScanEnd();

    public static native void sendDismiss();

    public static native void sendPointerEnter(int supId, double xDp, double yDp);

    public static native void sendPointerLeave(int supId);

    public static native void sendPointerClick(int supId, double xDp, double yDp);

    public static native void sendPointerAxis(int supId, double v);

    public static native void onSurfaceLost(int supId);

    public static native String runImageTest(Bitmap inBitmap, int tapX, int tapY, Bitmap outBitmap);

    public static native String testCaptureOcr(int tapX, int tapY);

    public static native String testAnki();

    public static native int refreshDictionaries();

    /* ---------- callbacks invocados desde C por JNI ---------- */

    public static byte[] captureScreen(int[] meta) {
        CapturaService svc = CapturaService.getInstance();
        if (svc == null) return null;
        return svc.capturarCuadro(meta);
    }

    public static Surface showOverlay(int id, int x, int y, int w, int h, boolean touchable) {
        OverlayManager om = OverlayManager.getInstance();
        if (om == null) return null;
        return om.showOverlay(id, x, y, w, h, touchable);
    }

    public static void setOverlayInput(int id, boolean touchable) {
        OverlayManager om = OverlayManager.getInstance();
        if (om != null) om.setOverlayInput(id, touchable);
    }

    public static void hideOverlay(int id) {
        OverlayManager om = OverlayManager.getInstance();
        if (om != null) om.hideOverlay(id);
    }

    public static void syncBeforeCapture() {
        OverlayManager om = OverlayManager.getInstance();
        if (om != null) om.syncBeforeCapture();
    }

    public static void restoreAfterCapture() {
        OverlayManager om = OverlayManager.getInstance();
        if (om != null) om.restoreAfterCapture();
    }

    public static void onLookupEmpty() {
        Context c = appCtx;
        if (c != null) {
            UI.post(() -> Toast.makeText(c, "No se encontró texto japonés ahí", Toast.LENGTH_SHORT).show());
        }
    }

    public static boolean copyToClipboard(String texto) {
        Context c = appCtx;
        if (c == null || texto == null) return false;
        UI.post(() -> {
            ClipboardManager cm = (ClipboardManager) c.getSystemService(Context.CLIPBOARD_SERVICE);
            if (cm != null) {
                cm.setPrimaryClip(ClipData.newPlainText("yomiocr", texto));
            }
        });
        return true;
    }

    public static void openUrl(String url) {
        Context c = appCtx;
        if (c == null || url == null || url.isEmpty()) return;
        UI.post(() -> {
            try {
                Intent i = new Intent(Intent.ACTION_VIEW, Uri.parse(url));
                i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                c.startActivity(i);
            } catch (Exception ignored) {
            }
        });
    }
}
