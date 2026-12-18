// SPDX-License-Identifier: GPL-3.0-or-later
package io.yomiocr.app;

import android.content.Context;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.LinkedHashMap;
import java.util.Map;

/**
 * Lee y escribe filesDir/yomiocr/config.ini en el mismo formato clave = valor que src/ajustes.c.
 */
public final class ConfigStore {
    private final File archivo;
    private final Map<String, String> vals = new LinkedHashMap<>();

    public ConfigStore(Context ctx) {
        File dir = new File(ctx.getFilesDir(), "yomiocr");
        dir.mkdirs();
        this.archivo = new File(dir, "config.ini");
        cargar();
    }

    public void cargar() {
        vals.clear();
        if (!archivo.exists()) return;
        try (BufferedReader br = new BufferedReader(
                new InputStreamReader(new FileInputStream(archivo), StandardCharsets.UTF_8))) {
            String linea;
            while ((linea = br.readLine()) != null) {
                String t = linea.trim();
                if (t.isEmpty() || t.startsWith("#")) continue;
                int eq = t.indexOf('=');
                if (eq <= 0) continue;
                String k = t.substring(0, eq).trim();
                String v = t.substring(eq + 1).trim();
                vals.put(k, v);
            }
        } catch (IOException ignored) {
        }
    }

    public String get(String clave, String defecto) {
        String v = vals.get(clave);
        return v != null ? v : defecto;
    }

    public int getInt(String clave, int defecto) {
        try {
            String v = vals.get(clave);
            return v != null ? Integer.parseInt(v) : defecto;
        } catch (NumberFormatException e) {
            return defecto;
        }
    }

    public boolean getBool(String clave, boolean defecto) {
        String v = vals.get(clave);
        if (v == null) return defecto;
        return "1".equals(v) || "true".equalsIgnoreCase(v) || "si".equalsIgnoreCase(v);
    }

    public void put(String clave, String valor) {
        vals.put(clave, valor == null ? "" : valor.trim());
    }

    public void putInt(String clave, int valor) {
        vals.put(clave, Integer.toString(valor));
    }

    public void putBool(String clave, boolean valor) {
        vals.put(clave, valor ? "1" : "0");
    }

    public void guardar() throws IOException {
        File tmp = new File(archivo.getParentFile(), "config.ini.tmp");
        StringBuilder sb = new StringBuilder();
        sb.append("# yomiocr: ajustes (leído por src/ajustes.c)\n");
        for (Map.Entry<String, String> e : vals.entrySet()) {
            sb.append(e.getKey()).append(" = ").append(e.getValue()).append('\n');
        }
        try (FileOutputStream out = new FileOutputStream(tmp)) {
            out.write(sb.toString().getBytes(StandardCharsets.UTF_8));
        }
        if (!tmp.renameTo(archivo)) {
            tmp.delete();
            throw new IOException("No se pudo guardar config.ini");
        }
    }
}
