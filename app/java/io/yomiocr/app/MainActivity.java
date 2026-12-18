// SPDX-License-Identifier: GPL-3.0-or-later
package io.yomiocr.app;

import android.app.Activity;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Color;
import android.graphics.Typeface;
import android.os.Bundle;
import android.util.DisplayMetrics;
import android.view.Gravity;
import android.view.MotionEvent;
import android.widget.Button;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.InputStream;

public class MainActivity extends Activity {
    private TextView txtEstado;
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
        txtEstado.setText("Copiando assets y preparando prueba...");
        txtEstado.setTextColor(Color.parseColor("#B8B8C8"));
        txtEstado.setTextSize(14f);
        txtEstado.setPadding(0, pad / 2, 0, pad);
        root.addView(txtEstado);

        Button btnProbar = new Button(this);
        btnProbar.setText("Ejecutar prueba OCR + diccionario");
        btnProbar.setOnClickListener(v -> ejecutarPrueba(120, 80));
        root.addView(btnProbar);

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
                ejecutarPrueba(px, py);
            }
            return true;
        });

        setContentView(scroll);

        new Thread(() -> {
            try {
                AssetsCopier.ensureCopied(this);
                try (InputStream in = getAssets().open("prueba.png")) {
                    BitmapFactory.Options opt = new BitmapFactory.Options();
                    opt.inPreferredConfig = Bitmap.Config.ARGB_8888;
                    bmpEntrada = BitmapFactory.decodeStream(in, null, opt);
                }
                runOnUiThread(() -> {
                    if (bmpEntrada != null) imgPrueba.setImageBitmap(bmpEntrada);
                    ejecutarPrueba(120, 80);
                });
            } catch (Exception e) {
                runOnUiThread(() -> txtEstado.setText("Error al inicializar: " + e.getMessage()));
            }
        }).start();
    }

    private void ejecutarPrueba(int tapX, int tapY) {
        if (bmpEntrada == null) return;
        txtEstado.setText("Buscando en (" + tapX + ", " + tapY + ")...");
        new Thread(() -> {
            Bitmap out = Bitmap.createBitmap(bmpEntrada.getWidth(), bmpEntrada.getHeight(), Bitmap.Config.ARGB_8888);
            String res = NativeBridge.runImageTest(bmpEntrada, tapX, tapY, out);
            runOnUiThread(() -> {
                txtEstado.setText(res);
                imgPrueba.setImageBitmap(out);
            });
        }).start();
    }
}
