// SPDX-License-Identifier: GPL-3.0-or-later
package io.yomiocr.app;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.PowerManager;
import android.provider.Settings;

import java.lang.reflect.Method;
import java.util.Locale;

/**
 * Utilidades de permisos en segundo plano para Android y dispositivos Xiaomi / POCO / Redmi
 * con HyperOS o MIUI (ahorro de batería, ventanas emergentes en segundo plano e inicio automático).
 */
public final class HyperOsHelper {
    private HyperOsHelper() {}

    public static boolean esHyperOsOMiui() {
        String fab = Build.MANUFACTURER != null ? Build.MANUFACTURER.toLowerCase(Locale.ROOT) : "";
        String mar = Build.BRAND != null ? Build.BRAND.toLowerCase(Locale.ROOT) : "";
        if (fab.contains("xiaomi") || fab.contains("poco") || fab.contains("redmi")
                || mar.contains("xiaomi") || mar.contains("poco") || mar.contains("redmi")) {
            return true;
        }
        try {
            Class<?> sp = Class.forName("android.os.SystemProperties");
            Method get = sp.getMethod("get", String.class);
            String miui = (String) get.invoke(null, "ro.miui.ui.version.name");
            String hyper = (String) get.invoke(null, "ro.mi.os.version.name");
            return (miui != null && !miui.isEmpty()) || (hyper != null && !hyper.isEmpty());
        } catch (Exception ignored) {
            return false;
        }
    }

    public static boolean ignoraOptimizacionBateria(Context ctx) {
        PowerManager pm = (PowerManager) ctx.getSystemService(Context.POWER_SERVICE);
        return pm != null && pm.isIgnoringBatteryOptimizations(ctx.getPackageName());
    }

    public static void pedirExencionBateria(Context ctx) {
        try {
            Intent i = new Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS);
            i.setData(Uri.parse("package:" + ctx.getPackageName()));
            ctx.startActivity(i);
        } catch (Exception e) {
            abrirDetallesApp(ctx);
        }
    }

    /**
     * Abre el editor de otros permisos de HyperOS/MIUI donde está «Mostrar ventanas emergentes
     * mientras se ejecuta en segundo plano». Si no existe, cae a Detalles de la app.
     */
    public static void abrirPermisosEmergentes(Context ctx) {
        Intent[] intentos = new Intent[]{
            new Intent("miui.intent.action.APP_PERM_EDITOR")
                    .setClassName("com.miui.securitycenter",
                            "com.miui.permcenter.permissions.PermissionsEditorActivity")
                    .putExtra("extra_pkgname", ctx.getPackageName()),
            new Intent("miui.intent.action.APP_PERM_EDITOR")
                    .putExtra("extra_pkgname", ctx.getPackageName()),
        };
        if (!lanzarPrimero(ctx, intentos)) {
            abrirDetallesApp(ctx);
        }
    }

    /** Abre la pantalla de «Inicio automático en segundo plano» en HyperOS/MIUI. */
    public static void abrirInicioAutomatico(Context ctx) {
        Intent[] intentos = new Intent[]{
            new Intent().setComponent(new ComponentName(
                    "com.miui.securitycenter",
                    "com.miui.permcenter.autostart.AutoStartManagementActivity")),
            new Intent("miui.intent.action.OP_AUTO_START").addCategory(Intent.CATEGORY_DEFAULT),
        };
        if (!lanzarPrimero(ctx, intentos)) {
            abrirDetallesApp(ctx);
        }
    }

    public static void abrirDetallesApp(Context ctx) {
        Intent i = new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                Uri.parse("package:" + ctx.getPackageName()));
        ctx.startActivity(i);
    }

    private static boolean lanzarPrimero(Context ctx, Intent[] lista) {
        for (Intent i : lista) {
            try {
                if (i.resolveActivity(ctx.getPackageManager()) != null) {
                    ctx.startActivity(i);
                    return true;
                }
            } catch (Exception ignored) {
            }
        }
        return false;
    }
}
