// SPDX-License-Identifier: GPL-3.0-or-later
package io.yomiocr.app;

import android.app.Activity;
import android.graphics.Color;
import android.graphics.Typeface;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.text.InputType;
import android.util.DisplayMetrics;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Spinner;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;

import java.io.IOException;

/**
 * Pantalla de ajustes de yomiocr para Android: popup, OCR y AnkiConnect Android.
 * Guarda directamente en filesDir/yomiocr/config.ini para que el núcleo recargue al vuelo.
 */
public class SettingsActivity extends Activity {
    private final Handler ui = new Handler(Looper.getMainLooper());
    private ConfigStore cfg;
    private LinearLayout root;
    private int pad;

    private EditText edAncho, edAlto, edTamTit, edTamTxt, edOpacidad, edCerrarSeg;
    private Switch swBlur, swResaltar, swCopiar;

    private Spinner spMotor;
    private EditText edHilos, edDescargar;

    private Switch swAnki, swDuplicados;
    private EditText edAnkiUrl, edAnkiClave, edMazo, edModelo;
    private EditText edCPalabra, edCLectura, edCSignificado, edCOracion, edCImagen, edEtiquetas;
    private Spinner spModoImg;
    private TextView txtAnkiRes;

    private static final String[] MOTORES = {"meikiocr", "mida"};
    private static final String[] MODOS_IMG = {"paragraph", "fullscreen", "both"};

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        cfg = new ConfigStore(this);
        DisplayMetrics dm = getResources().getDisplayMetrics();
        pad = Math.round(14 * dm.density);

        ScrollView scroll = new ScrollView(this);
        root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(pad, pad * 2, pad, pad * 2);
        scroll.addView(root);

        TextView tit = new TextView(this);
        tit.setText("Ajustes de yomiocr");
        tit.setTextColor(Color.parseColor("#E3E3E8"));
        tit.setTextSize(22f);
        tit.setTypeface(Typeface.DEFAULT_BOLD);
        root.addView(tit);

        seccion("Popup");
        edAncho = campoNum("Ancho del popup (dp)", cfg.getInt("ancho", 340));
        edAlto = campoNum("Alto máximo (dp)", cfg.getInt("alto_max", 420));
        edTamTit = campoNum("Tamaño letra término", cfg.getInt("tam_titulo", 20));
        edTamTxt = campoNum("Tamaño letra definiciones", cfg.getInt("tam_texto", 14));
        edOpacidad = campoNum("Opacidad del fondo (50-100%)", cfg.getInt("opacidad", 96));
        edCerrarSeg = campoNum("Cerrar popup solo tras (seg, 0=nunca)", cfg.getInt("cerrar_seg", 0));
        swBlur = campoSwitch("Difuminar fondo del popup", cfg.getBool("blur", true));
        swResaltar = campoSwitch("Resaltar palabra en pantalla", cfg.getBool("resaltar", true));
        swCopiar = campoSwitch("Copiar oración al portapapeles", cfg.getBool("copiar_oracion", false));

        seccion("OCR");
        spMotor = campoSpinner("Motor OCR (mida requiere importar .onnx aparte)", MOTORES, cfg.get("motor_ocr", "meikiocr"));
        edHilos = campoNum("Hilos CPU (0=auto, rec. 4)", cfg.getInt("hilos_ocr", 4));
        edDescargar = campoNum("Descargar modelos sin uso tras (min, 0=nunca)", cfg.getInt("descargar_min", 5));

        seccion("Anki (AnkiConnect Android)");
        swAnki = campoSwitch("Mostrar botones de Anki en el popup", cfg.getBool("anki", false));
        edAnkiUrl = campoTexto("URL de AnkiConnect", cfg.get("anki_url", "http://127.0.0.1:8765"));
        edAnkiClave = campoTexto("Clave API (opcional)", cfg.get("anki_clave", ""));
        edMazo = campoTexto("Mazo", cfg.get("anki_mazo", "Default"));
        edModelo = campoTexto("Tipo de nota", cfg.get("anki_tipo", "Basic"));
        edCPalabra = campoTexto("Campo: palabra", cfg.get("campo_palabra", "Front"));
        edCLectura = campoTexto("Campo: lectura (vacío = omitir)", cfg.get("campo_lectura", ""));
        edCSignificado = campoTexto("Campo: significado", cfg.get("campo_significado", "Back"));
        edCOracion = campoTexto("Campo: oración (vacío = omitir)", cfg.get("campo_oracion", ""));
        edCImagen = campoTexto("Campo: imagen (vacío = omitir)", cfg.get("campo_imagen", ""));
        spModoImg = campoSpinner("Imagen de", MODOS_IMG, cfg.get("imagen", "paragraph"));
        edEtiquetas = campoTexto("Etiquetas", cfg.get("etiquetas", "yomiocr"));
        swDuplicados = campoSwitch("Permitir notas repetidas", cfg.getBool("duplicados", false));

        Button btnProbarAnki = new Button(this);
        btnProbarAnki.setText("Guardar y probar conexión con AnkiConnect");
        btnProbarAnki.setOnClickListener(v -> {
            if (!guardarEnDisco(false)) return;
            txtAnkiRes.setText("Probando AnkiConnect...");
            new Thread(() -> {
                String msg = NativeBridge.testAnki();
                ui.post(() -> txtAnkiRes.setText(msg));
            }).start();
        });
        root.addView(btnProbarAnki);

        txtAnkiRes = new TextView(this);
        txtAnkiRes.setTextColor(Color.parseColor("#9BB7E8"));
        txtAnkiRes.setTextSize(13f);
        txtAnkiRes.setPadding(0, pad / 3, 0, pad / 2);
        root.addView(txtAnkiRes);

        Button btnGuardar = new Button(this);
        btnGuardar.setText("Guardar ajustes");
        btnGuardar.setOnClickListener(v -> {
            if (guardarEnDisco(true)) finish();
        });
        root.addView(btnGuardar);

        setContentView(scroll);
    }

    private void seccion(String texto) {
        TextView tv = new TextView(this);
        tv.setText(texto);
        tv.setTextColor(Color.parseColor("#9BB7E8"));
        tv.setTextSize(16f);
        tv.setTypeface(Typeface.DEFAULT_BOLD);
        tv.setPadding(0, pad, 0, pad / 3);
        root.addView(tv);
    }

    private EditText campoTexto(String label, String val) {
        TextView tv = new TextView(this);
        tv.setText(label);
        tv.setTextColor(Color.parseColor("#C8C8D4"));
        tv.setTextSize(13f);
        root.addView(tv);

        EditText ed = new EditText(this);
        ed.setText(val);
        ed.setSingleLine(true);
        ed.setTextColor(Color.parseColor("#E3E3E8"));
        root.addView(ed);
        return ed;
    }

    private EditText campoNum(String label, int val) {
        EditText ed = campoTexto(label, Integer.toString(val));
        ed.setInputType(InputType.TYPE_CLASS_NUMBER);
        return ed;
    }

    private Switch campoSwitch(String label, boolean val) {
        Switch sw = new Switch(this);
        sw.setText(label);
        sw.setChecked(val);
        sw.setTextColor(Color.parseColor("#E3E3E8"));
        sw.setPadding(0, pad / 3, 0, pad / 3);
        root.addView(sw);
        return sw;
    }

    private Spinner campoSpinner(String label, String[] opciones, String actual) {
        TextView tv = new TextView(this);
        tv.setText(label);
        tv.setTextColor(Color.parseColor("#C8C8D4"));
        tv.setTextSize(13f);
        root.addView(tv);

        Spinner sp = new Spinner(this);
        ArrayAdapter<String> ad = new ArrayAdapter<>(this, android.R.layout.simple_spinner_item, opciones);
        ad.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        sp.setAdapter(ad);
        for (int i = 0; i < opciones.length; i++) {
            if (opciones[i].equals(actual)) {
                sp.setSelection(i);
                break;
            }
        }
        root.addView(sp);
        return sp;
    }

    private int parseInt(EditText ed, int def, int min, int max) {
        try {
            int v = Integer.parseInt(ed.getText().toString().trim());
            return Math.max(min, Math.min(max, v));
        } catch (NumberFormatException e) {
            return def;
        }
    }

    private boolean guardarEnDisco(boolean avisar) {
        cfg.putInt("ancho", parseInt(edAncho, 340, 300, 900));
        cfg.putInt("alto_max", parseInt(edAlto, 420, 200, 1200));
        cfg.putInt("tam_titulo", parseInt(edTamTit, 20, 14, 40));
        cfg.putInt("tam_texto", parseInt(edTamTxt, 14, 10, 30));
        cfg.putInt("opacidad", parseInt(edOpacidad, 96, 50, 100));
        cfg.putInt("cerrar_seg", parseInt(edCerrarSeg, 0, 0, 30));
        cfg.putBool("blur", swBlur.isChecked());
        cfg.putBool("resaltar", swResaltar.isChecked());
        cfg.putBool("copiar_oracion", swCopiar.isChecked());

        cfg.put("motor_ocr", MOTORES[spMotor.getSelectedItemPosition()]);
        cfg.putInt("hilos_ocr", parseInt(edHilos, 4, 0, 16));
        cfg.putInt("descargar_min", parseInt(edDescargar, 5, 0, 60));

        cfg.putBool("anki", swAnki.isChecked());
        cfg.put("anki_url", edAnkiUrl.getText().toString());
        cfg.put("anki_clave", edAnkiClave.getText().toString());
        cfg.put("anki_mazo", edMazo.getText().toString());
        cfg.put("anki_tipo", edModelo.getText().toString());
        cfg.put("campo_palabra", edCPalabra.getText().toString());
        cfg.put("campo_lectura", edCLectura.getText().toString());
        cfg.put("campo_significado", edCSignificado.getText().toString());
        cfg.put("campo_oracion", edCOracion.getText().toString());
        cfg.put("campo_imagen", edCImagen.getText().toString());
        cfg.put("imagen", MODOS_IMG[spModoImg.getSelectedItemPosition()]);
        cfg.put("etiquetas", edEtiquetas.getText().toString());
        cfg.putBool("duplicados", swDuplicados.isChecked());

        try {
            cfg.guardar();
            if (avisar) Toast.makeText(this, "Ajustes guardados", Toast.LENGTH_SHORT).show();
            return true;
        } catch (IOException e) {
            Toast.makeText(this, "Error al guardar: " + e.getMessage(), Toast.LENGTH_LONG).show();
            return false;
        }
    }
}
