// SPDX-License-Identifier: GPL-3.0-or-later
package io.yomiocr.app;

import android.graphics.Bitmap;

public final class NativeBridge {
    static {
        System.loadLibrary("onnxruntime");
        System.loadLibrary("yomiocr");
    }

    private NativeBridge() {}

    public static native String getVersion();

    public static native void initPaths(String filesDir, String cacheDir);

    public static native void updateDisplay(int widthPx, int heightPx, float density, int rotation);

    public static native String runImageTest(Bitmap inBitmap, int tapX, int tapY, Bitmap outBitmap);
}
