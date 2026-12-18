// SPDX-License-Identifier: GPL-3.0-or-later
package io.yomiocr.app;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Typeface;
import android.net.Uri;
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

import java.io.InputStream;

/**
 * Pantalla de permisos (overlay, batería, HyperOS) y prueba offline de OCR.
 * Accesible desde el menú contextual del ícono («Permisos y prueba») o la notificación.
 */
public class MainActivity extends Activity {
    private static final int REQ_OVERLAY = 1003;

    private final Handler ui = new Handler(Looper.getMainLooper());
    private UiStyle st;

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
        TextView titulo = new TextView(this);
        titulo.setText("Permisos y prueba");
        titulo.setTextColor(UiStyle.C_TEXT);
        titulo.setTextSize(22f);
        titulo.setTypeface(Typeface.DEFAULT_BOLD);
        root.addView(titulo);

        TextView sub = new TextView(this);
        sub.setText("yomiocr " + NativeBridge.getVersion() + " — tocá el ícono para sacar la burbuja; mantenelo apretado para ajustes.");
        sub.setTextColor(UiStyle.C_MUTED);
        sub.setTextSize(12.5f);
        sub.setPadding(0, st.dp(4), 0, st.dp(14));
        root.addView(sub);

        /* Tarjeta 1: Permisos del sistema y HyperOS */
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

        /* Tarjeta 2: Prueba rápida offline */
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
        refrescarPermisos();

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
                    refrescarPermisos();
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
        row.setPadding(0, st.dp(6), 0, st.dp(6));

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
        row.setPadding(0, st.dp(6), 0, st.dp(6));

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

    @Override
    protected void onResume() {
        super.onResume();
        refrescarPermisos();
    }

    private void refrescarPermisos() {
        boolean tieneOverlay = Settings.canDrawOverlays(this);
        boolean sinAhorro = HyperOsHelper.ignoraOptimizacionBateria(this);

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

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQ_OVERLAY) {
            refrescarPermisos();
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
