// SPDX-License-Identifier: GPL-3.0-or-later
package io.yomiocr.app;

import android.content.Context;
import android.content.res.AssetManager;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;

/**
 * Copia los assets empaquetados (deconjugator.json, modelos de meikiocr y diccionario opcional)
 * al almacenamiento interno (filesDir/yomiocr/) la primera vez que arranca la app.
 */
public final class AssetsCopier {
    private static final String TAG = "yomiocr";

    private AssetsCopier() {}

    public static void ensureCopied(Context ctx) throws IOException {
        File base = new File(ctx.getFilesDir(), "yomiocr");
        File modelos = new File(base, "modelos");
        File dics = new File(base, "diccionarios");
        base.mkdirs();
        modelos.mkdirs();
        dics.mkdirs();

        AssetManager am = ctx.getAssets();
        copyAssetIfExists(am, "deconjugator.json", new File(base, "deconjugator.json"));
        copyAssetIfExists(am, "jitendex.ydx", new File(base, "jitendex.ydx"));

        String[] lista = am.list("modelos");
        if (lista != null) {
            for (String nombre : lista) {
                if (nombre.endsWith(".onnx")) {
                    copyAssetIfExists(am, "modelos/" + nombre, new File(modelos, nombre));
                }
            }
        }
    }

    private static void copyAssetIfExists(AssetManager am, String assetPath, File dest) throws IOException {
        if (dest.exists() && dest.length() > 0) return;
        InputStream in;
        try {
            in = am.open(assetPath);
        } catch (IOException e) {
            return; /* opcional (ej: modelos o diccionario no empaquetados) */
        }
        File tmp = new File(dest.getParentFile(), dest.getName() + ".tmp");
        try (InputStream src = in; FileOutputStream out = new FileOutputStream(tmp)) {
            byte[] buf = new byte[65536];
            int n;
            while ((n = src.read(buf)) > 0) {
                out.write(buf, 0, n);
            }
        }
        if (!tmp.renameTo(dest)) {
            tmp.delete();
            throw new IOException("No se pudo mover " + dest.getName());
        }
        Log.i(TAG, "asset copiado: " + assetPath + " -> " + dest.getAbsolutePath());
    }
}
