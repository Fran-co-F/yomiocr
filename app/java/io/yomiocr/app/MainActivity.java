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
import android.media.projection.MediaProjectionConfig;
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

/**
 * Pantalla de permisos, estado del servicio, accesos de HyperOS y prueba offline de OCR.
 * Accesible desde el menú contextual del ícono («Permisos y prueba»), la notificación o Ajustes.
 */
public class MainActivity extends Activity {
    private static final int REQ_MEDIA_PROJECTION = 1001;
    private static final int REQ_NOTIF = 1002;
    private static final int REQ_OVERLAY = 1003;

    private final Handler ui = new Handler(Looper.getMainLooper());
    private UiStyle st;

    private TextView badgeEstado;
    private Button btnCaptura;
    private TextView badgeOverlay;
    private TextView badgeBateria;
    private TextView txtPrueba;
    private ImageView imgPrueba;
    private Bitmap bmpEntrada;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        DisplayMetrics dm = getResources().getDisplayMetrics();
        NativeBridge.attachContext(this);
        NativeBridge.initPaths(getFilesDir().getAbsolutePath(), getCacheDir().getAbsolutePath());
        NativeBridge.updateDisplay(dm.widthPixels, dm.heightPixels, dm.density, 0);

        st = new UiStyle(this);

        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(UiStyle.C_BG);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(st.dp(16), st.dp(40), st.dp(16), st.dp(24));
        scroll.addView(root);

        /* Encabezado */
        LinearLayout header = new LinearLayout(this);
        header.setOrientation(LinearLayout.HORIZONTAL);
        header.setGravity(Gravity.CENTER_VERTICAL);
        header.setPadding(0, 0, 0, st.dp(14));

        TextView titulo = new TextView(this);
        titulo.setText("yomiocr " + NativeBridge.getVersion());
        titulo.setTextColor(UiStyle.C_TEXT);
        titulo.setTextSize(22f);
        titulo.setTypeface(Typeface.DEFAULT_BOLD);
        header.addView(titulo, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));

        badgeEstado = st.badge("Inactivo", UiStyle.C_ACCENT_SOFT, UiStyle.C_MUTED);
        header.addView(badgeEstado);
        root.addView(header);

        /* Tarjeta 1: Burbuja y accesos a ajustes */
        LinearLayout cCtrl = st.card(root, "Burbuja y configuración");

        btnCaptura = st.button("Activar burbuja flotante", true);
        btnCaptura.setOnClickListener(v -> {
            if (CapturaService.isRunning()) {
                Intent stop = new Intent(this, CapturaService.class);
                stop.setAction(CapturaService.ACTION_STOP);
                startService(stop);
            } else {
                if (!Settings.canDrawOverlays(this)) {
                    Toast.makeText(this, "Primero otorgá «Mostrar sobre otras apps»", Toast.LENGTH_SHORT).show();
                    pedirPermisoOverlay();
                    return;
                }
                pedirPermisoCaptura();
            }
        });
        cCtrl.addView(btnCaptura, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));

        LinearLayout rowTabs = new LinearLayout(this);
        rowTabs.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout.LayoutParams rlp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        rlp.topMargin = st.dp(10);

        Button bPop = st.smallButton("Popup / OCR", UiStyle.C_ACCENT_SOFT, UiStyle.C_TEXT);
        bPop.setOnClickListener(v -> abrirAjustes(SettingsActivity.ACTION_TAB_POPUP));
        Button bAnki = st.smallButton("Anki", UiStyle.C_ACCENT_SOFT, UiStyle.C_TEXT);
        bAnki.setOnClickListener(v -> abrirAjustes(SettingsActivity.ACTION_TAB_ANKI));
        Button bDics = st.smallButton("Diccionarios", UiStyle.C_ACCENT_SOFT, UiStyle.C_TEXT);
        bDics.setOnClickListener(v -> abrirAjustes(SettingsActivity.ACTION_TAB_DICS));

        LinearLayout.LayoutParams b1 = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        b1.rightMargin = st.dp(6);
        LinearLayout.LayoutParams b2 = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        b2.rightMargin = st.dp(6);
        LinearLayout.LayoutParams b3 = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        rowTabs.addView(bPop, b1);
        rowTabs.addView(bAnki, b2);
        rowTabs.addView(bDics, b3);
        cCtrl.addView(rowTabs, rlp);

        TextView tip = new TextView(this);
        tip.setText("Atajo rápido: tocar el ícono de yomiocr saca la burbuja directo; mantenerlo apretado abre cada pestaña de ajustes.");
        tip.setTextColor(UiStyle.C_MUTED);
        tip.setTextSize(12f);
        tip.setPadding(0, st.dp(10), 0, 0);
        cCtrl.addView(tip);

        /* Tarjeta 2: Permisos del sistema y HyperOS */
        LinearLayout cPerm = st.card(root, "Permisos");
        badgeOverlay = filaPermiso(cPerm, "Mostrar sobre otras apps",
                "Necesario para la burbuja y el popup", v -> pedirPermisoOverlay());
        st.divider(cPerm);
        badgeBateria = filaPermiso(cPerm, "Sin ahorro de batería",
                "Evita que el sistema cierre la captura", v -> HyperOsHelper.pedirExencionBateria(this));

        if (HyperOsHelper.esHyperOsOMiui()) {
            st.divider(cPerm);
            filaAccion(cPerm, "HyperOS: ventanas emergentes en 2.º plano",
                    "Permite dibujar el popup sobre otras apps",
                    v -> HyperOsHelper.abrirPermisosEmergentes(this));
            st.divider(cPerm);
            filaAccion(cPerm, "HyperOS: inicio automático",
                    "Evita que Xiaomi cierre el servicio al salir",
                    v -> HyperOsHelper.abrirInicioAutomatico(this));
        }

        /* Tarjeta 3: Prueba rápida offline */
        LinearLayout cTest = st.card(root, "Prueba offline (OCR + diccionario)");

        txtPrueba = new TextView(this);
        txtPrueba.setText("Preparando assets...");
        txtPrueba.setTextColor(UiStyle.C_MUTED);
        txtPrueba.setTextSize(13f);
        txtPrueba.setPadding(0, 0, 0, st.dp(10));
        cTest.addView(txtPrueba);

        Button btnProbar = st.button("Probar OCR sobre imagen de muestra", false);
        btnProbar.setOnClickListener(v -> ejecutarPruebaAsset(120, 80));
        cTest.addView(btnProbar, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));

        imgPrueba = new ImageView(this);
        imgPrueba.setAdjustViewBounds(true);
        imgPrueba.setScaleType(ImageView.ScaleType.FIT_CENTER);
        LinearLayout.LayoutParams ilp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        ilp.topMargin = st.dp(10);
        cTest.addView(imgPrueba, ilp);

        imgPrueba.setOnTouchListener((v, ev) -> {
            if (ev.getAction() == MotionEvent.ACTION_UP && bmpEntrada != null && v.getWidth() > 0 && v.getHeight() > 0) {
                int px = (int) (ev.getX() * bmpEntrada.getWidth() / v.getWidth());
                int py = (int) (ev.getY() * bmpEntrada.getHeight() / v.getHeight());
                ejecutarPruebaAsset(px, py);
            }
            return true;
        });

        setContentView(scroll);
        CapturaService.setOnStateChanged(() -> ui.post(this::refrescarEstado));
        refrescarEstado();

        new Thread(() -> {
            try {
                AssetsCopier.ensureCopied(this);
                NativeBridge.refreshDictionaries();
                try (InputStream in = getAssets().open("prueba.png")) {
                    BitmapFactory.Options opt = new BitmapFactory.Options();
                    opt.inPreferredConfig = Bitmap.Config.ARGB_8888;
                    bmpEntrada = BitmapFactory.decodeStream(in, null, opt);
                }
                ui.post(() -> {
                    if (bmpEntrada != null) imgPrueba.setImageBitmap(bmpEntrada);
                    txtPrueba.setText("Tocá el botón o cualquier palabra japonesa de la imagen para probar.");
                    refrescarEstado();
                });
            } catch (Exception e) {
                ui.post(() -> txtPrueba.setText("Error al inicializar: " + e.getMessage()));
            }
        }).start();
    }

    private TextView filaPermiso(LinearLayout parent, String titulo, String sub, android.view.View.OnClickListener click) {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(0, st.dp(4), 0, st.dp(4));

        LinearLayout texts = new LinearLayout(this);
        texts.setOrientation(LinearLayout.VERTICAL);
        TextView t = new TextView(this);
        t.setText(titulo);
        t.setTextColor(UiStyle.C_TEXT);
        t.setTextSize(14f);
        texts.addView(t);

        TextView s = new TextView(this);
        s.setText(sub);
        s.setTextColor(UiStyle.C_MUTED);
        s.setTextSize(12f);
        texts.addView(s);

        LinearLayout.LayoutParams tlp = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        tlp.rightMargin = st.dp(10);
        row.addView(texts, tlp);

        TextView badge = st.badge("Falta", UiStyle.C_WARN_BG, UiStyle.C_WARN);
        row.addView(badge);
        row.setOnClickListener(click);
        parent.addView(row);
        return badge;
    }

    private void filaAccion(LinearLayout parent, String titulo, String sub, android.view.View.OnClickListener click) {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(0, st.dp(4), 0, st.dp(4));

        LinearLayout texts = new LinearLayout(this);
        texts.setOrientation(LinearLayout.VERTICAL);
        TextView t = new TextView(this);
        t.setText(titulo);
        t.setTextColor(UiStyle.C_TEXT);
        t.setTextSize(14f);
        texts.addView(t);

        TextView s = new TextView(this);
        s.setText(sub);
        s.setTextColor(UiStyle.C_MUTED);
        s.setTextSize(12f);
        texts.addView(s);

        LinearLayout.LayoutParams tlp = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        tlp.rightMargin = st.dp(10);
        row.addView(texts, tlp);

        Button btn = st.smallButton("Abrir", UiStyle.C_ACCENT_SOFT, UiStyle.C_BLUE);
        btn.setOnClickListener(click);
        row.addView(btn);
        row.setOnClickListener(click);
        parent.addView(row);
    }

    private void abrirAjustes(String action) {
        Intent i = new Intent(this, SettingsActivity.class);
        i.setAction(action);
        startActivity(i);
    }

    @Override
    protected void onResume() {
        super.onResume();
        refrescarEstado();
    }

    private void refrescarEstado() {
        boolean tieneOverlay = Settings.canDrawOverlays(this);
        boolean sinAhorro = HyperOsHelper.ignoraOptimizacionBateria(this);
        boolean activa = CapturaService.isRunning();

        badgeEstado.setText(activa ? "Activo" : "Inactivo");
        badgeEstado.setTextColor(activa ? UiStyle.C_OK : UiStyle.C_MUTED);
        badgeEstado.setBackground(st.rounded(activa ? UiStyle.C_OK_BG : UiStyle.C_ACCENT_SOFT, 0, 8));

        btnCaptura.setText(activa ? "Detener burbuja" : "Activar burbuja flotante");
        btnCaptura.setBackground(st.rounded(activa ? UiStyle.C_DANGER_BG : UiStyle.C_ACCENT, 0, 10));
        btnCaptura.setTextColor(activa ? UiStyle.C_DANGER : Color.WHITE);

        badgeOverlay.setText(tieneOverlay ? "OK" : "Otorgar");
        badgeOverlay.setTextColor(tieneOverlay ? UiStyle.C_OK : UiStyle.C_WARN);
        badgeOverlay.setBackground(st.rounded(tieneOverlay ? UiStyle.C_OK_BG : UiStyle.C_WARN_BG, 0, 8));

        badgeBateria.setText(sinAhorro ? "OK" : "Configurar");
        badgeBateria.setTextColor(sinAhorro ? UiStyle.C_OK : UiStyle.C_WARN);
        badgeBateria.setBackground(st.rounded(sinAhorro ? UiStyle.C_OK_BG : UiStyle.C_WARN_BG, 0, 8));
    }

    private void pedirPermisoOverlay() {
        Intent i = new Intent(Settings.ACTION_MANAGE_OVERLAY_PERMISSION,
                Uri.parse("package:" + getPackageName()));
        startActivityForResult(i, REQ_OVERLAY);
    }

    private void pedirPermisoCaptura() {
        if (Build.VERSION.SDK_INT >= 33
                && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, REQ_NOTIF);
        }
        MediaProjectionManager mpm = (MediaProjectionManager) getSystemService(Context.MEDIA_PROJECTION_SERVICE);
        if (mpm != null) {
            if (Build.VERSION.SDK_INT >= 34) {
                startActivityForResult(
                        mpm.createScreenCaptureIntent(MediaProjectionConfig.createConfigForDefaultDisplay()),
                        REQ_MEDIA_PROJECTION);
            } else {
                startActivityForResult(mpm.createScreenCaptureIntent(), REQ_MEDIA_PROJECTION);
            }
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQ_OVERLAY) {
            refrescarEstado();
        } else if (requestCode == REQ_MEDIA_PROJECTION) {
            if (resultCode == RESULT_OK && data != null) {
                Intent svc = new Intent(this, CapturaService.class);
                svc.setAction(CapturaService.ACTION_START);
                svc.putExtra(CapturaService.EXTRA_RESULT_CODE, resultCode);
                svc.putExtra(CapturaService.EXTRA_RESULT_DATA, data);
                startForegroundService(svc);
                Toast.makeText(this, "Burbuja «読» activada", Toast.LENGTH_SHORT).show();
                finish();
            }
        }
    }

    private void ejecutarPruebaAsset(int tapX, int tapY) {
        if (bmpEntrada == null) return;
        txtPrueba.setText("Buscando en (" + tapX + ", " + tapY + ")...");
        new Thread(() -> {
            Bitmap out = Bitmap.createBitmap(bmpEntrada.getWidth(), bmpEntrada.getHeight(), Bitmap.Config.ARGB_8888);
            String res = NativeBridge.runImageTest(bmpEntrada, tapX, tapY, out);
            ui.post(() -> {
                txtPrueba.setText(res);
                imgPrueba.setImageBitmap(out);
            });
        }).start();
    }
}
