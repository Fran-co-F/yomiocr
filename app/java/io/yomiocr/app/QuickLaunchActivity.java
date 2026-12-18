// SPDX-License-Identifier: GPL-3.0-or-later
package io.yomiocr.app;

import android.Manifest;
import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.media.projection.MediaProjectionConfig;
import android.media.projection.MediaProjectionManager;
import android.os.Build;
import android.os.Bundle;
import android.provider.Settings;
import android.util.DisplayMetrics;
import android.widget.Toast;

import java.io.File;

/**
 * Actividad lanzadora transparente: al tocar el ícono de yomiocr activa directamente la captura
 * y muestra la burbuja flotante sin abrir pantallas intermedias (salvo si falta el permiso de
 * overlay). Al mantener apretado el ícono se accede al menú contextual de ajustes.
 */
public class QuickLaunchActivity extends Activity {
    private static final int REQ_MEDIA_PROJECTION = 2001;
    private static final int REQ_NOTIF = 2002;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        DisplayMetrics dm = getResources().getDisplayMetrics();
        NativeBridge.attachContext(this);
        NativeBridge.initPaths(getFilesDir().getAbsolutePath(), getCacheDir().getAbsolutePath());
        NativeBridge.updateDisplay(dm.widthPixels, dm.heightPixels, dm.density, 0);

        File base = new File(getFilesDir(), "yomiocr");
        boolean primerArranque = !new File(base, "deconjugator.json").exists();
        if (primerArranque) {
            Toast.makeText(this, "Preparando modelos de yomiocr...", Toast.LENGTH_SHORT).show();
            new Thread(() -> {
                try {
                    AssetsCopier.ensureCopied(this);
                    NativeBridge.refreshDictionaries();
                } catch (Exception ignored) {
                }
                runOnUiThread(this::continuar);
            }).start();
        } else {
            continuar();
        }
    }

    private void continuar() {
        if (!Settings.canDrawOverlays(this)) {
            Intent i = new Intent(this, MainActivity.class);
            startActivity(i);
            finish();
            return;
        }
        if (CapturaService.isRunning()) {
            CapturaService svc = CapturaService.getInstance();
            if (svc != null) svc.mostrarBurbuja();
            Toast.makeText(this, "Burbuja activa — mantené el ícono para ajustes", Toast.LENGTH_SHORT).show();
            finish();
            return;
        }
        if (Build.VERSION.SDK_INT >= 33
                && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, REQ_NOTIF);
            return;
        }
        pedirMediaProjection();
    }

    private void pedirMediaProjection() {
        MediaProjectionManager mpm = (MediaProjectionManager) getSystemService(Context.MEDIA_PROJECTION_SERVICE);
        if (mpm == null) {
            finish();
            return;
        }
        if (Build.VERSION.SDK_INT >= 34) {
            startActivityForResult(
                    mpm.createScreenCaptureIntent(MediaProjectionConfig.createConfigForDefaultDisplay()),
                    REQ_MEDIA_PROJECTION);
        } else {
            startActivityForResult(mpm.createScreenCaptureIntent(), REQ_MEDIA_PROJECTION);
        }
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode == REQ_NOTIF) {
            pedirMediaProjection();
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQ_MEDIA_PROJECTION && resultCode == RESULT_OK && data != null) {
            Intent svc = new Intent(this, CapturaService.class);
            svc.setAction(CapturaService.ACTION_START);
            svc.putExtra(CapturaService.EXTRA_RESULT_CODE, resultCode);
            svc.putExtra(CapturaService.EXTRA_RESULT_DATA, data);
            startForegroundService(svc);
        }
        finish();
    }
}
