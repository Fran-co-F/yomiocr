// SPDX-License-Identifier: GPL-3.0-or-later
package io.yomiocr.app;

import android.Manifest;
import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Color;
import android.graphics.Typeface;
import android.media.projection.MediaProjectionManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.util.DisplayMetrics;
import android.view.Gravity;
import android.view.MotionEvent;
import android.widget.Button;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.InputStream;

public class MainActivity extends Activity {
    private static final int REQ_MEDIA_PROJECTION = 1001;
    private static final int REQ_NOTIF = 1002;
    private static final int REQ_OVERLAY = 1003;

    private final Handler ui = new Handler(Looper.getMainLooper());
    private TextView txtEstado;
    private Button btnPermisoOverlay;
    private Button btnCaptura;
    private Button btnProbarOverlay;
    private ImageView imgPrueba;
    private Bitmap bmpEntrada;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        DisplayMetrics dm = getResources().getDisplayMetrics();
        NativeBridge.attachContext(this);
        NativeBridge.initPaths(getFilesDir().getAbsolutePath(), getCacheDir().getAbsolutePath());
        NativeBridge.updateDisplay(dm.widthPixels, dm.heightPixels, dm.density, 0);

        ScrollView scroll = new ScrollView(this);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        int pad = (int) (16 * dm.density);
        root.setPadding(pad, pad * 2, pad, pad);
        scroll.addView(root);

        TextView titulo = new TextView(this);
        titulo.setText("yomiocr " + NativeBridge.getVersion());
        titulo.setTextColor(Color.parseColor("#E3E3E8"));
        titulo.setTextSize(22f);
        titulo.setTypeface(Typeface.DEFAULT_BOLD);
        root.addView(titulo);

        txtEstado = new TextView(this);
        txtEstado.setText("Copiando assets y preparando...");
        txtEstado.setTextColor(Color.parseColor("#B8B8C8"));
        txtEstado.setTextSize(14f);
        txtEstado.setPadding(0, pad / 2, 0, pad);
        root.addView(txtEstado);

        btnPermisoOverlay = new Button(this);
        btnPermisoOverlay.setOnClickListener(v -> pedirPermisoOverlay());
        root.addView(btnPermisoOverlay);

        btnCaptura = new Button(this);
        btnCaptura.setOnClickListener(v -> {
            if (CapturaService.isRunning()) {
                Intent stop = new Intent(this, CapturaService.class);
                stop.setAction(CapturaService.ACTION_STOP);
                startService(stop);
            } else {
                if (!Settings.canDrawOverlays(this)) {
                    Toast.makeText(this, "Primero otorgá el permiso «Mostrar sobre otras apps»", Toast.LENGTH_SHORT).show();
                    pedirPermisoOverlay();
                    return;
                }
                pedirPermisoCaptura();
            }
        });
        root.addView(btnCaptura);

        btnProbarOverlay = new Button(this);
        btnProbarOverlay.setText("Probar popup EGL sobre pantalla (en 3 s)");
        btnProbarOverlay.setOnClickListener(v -> probarPopupOverlay());
        root.addView(btnProbarOverlay);

        Button btnProbarAsset = new Button(this);
        btnProbarAsset.setText("Probar OCR sobre imagen de prueba");
        btnProbarAsset.setOnClickListener(v -> ejecutarPruebaAsset(120, 80));
        root.addView(btnProbarAsset);

        imgPrueba = new ImageView(this);
        imgPrueba.setAdjustViewBounds(true);
        imgPrueba.setScaleType(ImageView.ScaleType.FIT_CENTER);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.topMargin = pad;
        lp.gravity = Gravity.CENTER_HORIZONTAL;
        root.addView(imgPrueba, lp);

        imgPrueba.setOnTouchListener((v, ev) -> {
            if (ev.getAction() == MotionEvent.ACTION_UP && bmpEntrada != null && v.getWidth() > 0 && v.getHeight() > 0) {
                int px = (int) (ev.getX() * bmpEntrada.getWidth() / v.getWidth());
                int py = (int) (ev.getY() * bmpEntrada.getHeight() / v.getHeight());
                ejecutarPruebaAsset(px, py);
            }
            return true;
        });

        setContentView(scroll);
        CapturaService.setOnStateChanged(() -> ui.post(this::refrescarBotones));
        refrescarBotones();

        new Thread(() -> {
            try {
                AssetsCopier.ensureCopied(this);
                try (InputStream in = getAssets().open("prueba.png")) {
                    BitmapFactory.Options opt = new BitmapFactory.Options();
                    opt.inPreferredConfig = Bitmap.Config.ARGB_8888;
                    bmpEntrada = BitmapFactory.decodeStream(in, null, opt);
                }
                ui.post(() -> {
                    if (bmpEntrada != null) imgPrueba.setImageBitmap(bmpEntrada);
                    txtEstado.setText("Listo. Habilitá el permiso de overlay e iniciá la captura.");
                });
            } catch (Exception e) {
                ui.post(() -> txtEstado.setText("Error al inicializar: " + e.getMessage()));
            }
        }).start();
    }

    @Override
    protected void onResume() {
        super.onResume();
        refrescarBotones();
    }

    private void refrescarBotones() {
        boolean tieneOverlay = Settings.canDrawOverlays(this);
        boolean activa = CapturaService.isRunning();
        btnPermisoOverlay.setText(tieneOverlay
                ? "Permiso «Mostrar sobre otras apps»: OK"
                : "Otorgar permiso «Mostrar sobre otras apps»");
        btnPermisoOverlay.setEnabled(!tieneOverlay);
        btnCaptura.setText(activa ? "Detener yomiocr" : "Iniciar captura y núcleo");
        btnProbarOverlay.setEnabled(activa && tieneOverlay);
    }

    private void pedirPermisoOverlay() {
        Intent i = new Intent(Settings.ACTION_MANAGE_OVERLAY_PERMISSION,
                Uri.parse("package:" + getPackageName()));
        startActivityForResult(i, REQ_OVERLAY);
    }

    private void pedirPermisoCaptura() {
        if (Build.VERSION.SDK_INT >= 33 &&
                checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, REQ_NOTIF);
        }
        MediaProjectionManager mpm = (MediaProjectionManager) getSystemService(Context.MEDIA_PROJECTION_SERVICE);
        if (mpm != null) {
            startActivityForResult(mpm.createScreenCaptureIntent(), REQ_MEDIA_PROJECTION);
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQ_OVERLAY) {
            refrescarBotones();
        } else if (requestCode == REQ_MEDIA_PROJECTION) {
            if (resultCode == RESULT_OK && data != null) {
                Intent svc = new Intent(this, CapturaService.class);
                svc.setAction(CapturaService.ACTION_START);
                svc.putExtra(CapturaService.EXTRA_RESULT_CODE, resultCode);
                svc.putExtra(CapturaService.EXTRA_RESULT_DATA, data);
                startForegroundService(svc);
                txtEstado.setText("yomiocr activo. Arrastrá la burbuja «読» sobre texto japonés y tocala (o mantené apretado para escanear en vivo).");
            } else {
                txtEstado.setText("Permiso de captura cancelado.");
            }
        }
    }

    private void probarPopupOverlay() {
        if (!CapturaService.isRunning() || !Settings.canDrawOverlays(this)) return;
        if (!NativeBridge.isCoreRunning()) NativeBridge.startCore();
        DisplayMetrics dm = getResources().getDisplayMetrics();
        int cx = (int) (dm.widthPixels / dm.density / 2f);
        int cy = (int) (dm.heightPixels / dm.density / 2f);
        Toast.makeText(this, "Buscando en el centro de la pantalla en 3 s...", Toast.LENGTH_SHORT).show();
        ui.postDelayed(() -> NativeBridge.triggerScanTap(cx, cy), 3000);
    }

    private void ejecutarPruebaAsset(int tapX, int tapY) {
        if (bmpEntrada == null) return;
        txtEstado.setText("Buscando en (" + tapX + ", " + tapY + ")...");
        new Thread(() -> {
            Bitmap out = Bitmap.createBitmap(bmpEntrada.getWidth(), bmpEntrada.getHeight(), Bitmap.Config.ARGB_8888);
            String res = NativeBridge.runImageTest(bmpEntrada, tapX, tapY, out);
            ui.post(() -> {
                txtEstado.setText(res);
                imgPrueba.setImageBitmap(out);
            });
        }).start();
    }
}
