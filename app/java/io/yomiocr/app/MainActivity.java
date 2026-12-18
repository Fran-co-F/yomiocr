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
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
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

    private final Handler ui = new Handler(Looper.getMainLooper());
    private TextView txtEstado;
    private Button btnCaptura;
    private Button btnProbarCaptura;
    private ImageView imgPrueba;
    private Bitmap bmpEntrada;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        DisplayMetrics dm = getResources().getDisplayMetrics();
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

        btnCaptura = new Button(this);
        btnCaptura.setOnClickListener(v -> {
            if (CapturaService.isRunning()) {
                Intent stop = new Intent(this, CapturaService.class);
                stop.setAction(CapturaService.ACTION_STOP);
                startService(stop);
            } else {
                pedirPermisoCaptura();
            }
        });
        root.addView(btnCaptura);

        btnProbarCaptura = new Button(this);
        btnProbarCaptura.setText("Capturar pantalla y probar OCR (en 3 s)");
        btnProbarCaptura.setOnClickListener(v -> probarCapturaDiferida());
        root.addView(btnProbarCaptura);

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
                    txtEstado.setText("Listo. Activá la captura de pantalla o tocá la imagen de prueba.");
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
        boolean activa = CapturaService.isRunning();
        btnCaptura.setText(activa ? "Detener captura de pantalla" : "Iniciar captura (MediaProjection)");
        btnProbarCaptura.setEnabled(activa);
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
        if (requestCode == REQ_MEDIA_PROJECTION) {
            if (resultCode == RESULT_OK && data != null) {
                Intent svc = new Intent(this, CapturaService.class);
                svc.setAction(CapturaService.ACTION_START);
                svc.putExtra(CapturaService.EXTRA_RESULT_CODE, resultCode);
                svc.putExtra(CapturaService.EXTRA_RESULT_DATA, data);
                startForegroundService(svc);
                txtEstado.setText("Captura iniciada. Podés cambiar de app o probar OCR en pantalla.");
            } else {
                txtEstado.setText("Permiso de captura cancelado.");
            }
        }
    }

    private void probarCapturaDiferida() {
        if (!CapturaService.isRunning()) {
            Toast.makeText(this, "Primero iniciá la captura", Toast.LENGTH_SHORT).show();
            return;
        }
        txtEstado.setText("Capturando pantalla en 3 segundos...");
        Toast.makeText(this, "Capturando en 3 s...", Toast.LENGTH_SHORT).show();
        ui.postDelayed(() -> new Thread(() -> {
            String res = NativeBridge.testCaptureOcr(-1, -1);
            ui.post(() -> {
                txtEstado.setText(res);
                Toast.makeText(this, res.length() > 140 ? res.substring(0, 140) + "…" : res, Toast.LENGTH_LONG).show();
            });
        }).start(), 3000);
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
