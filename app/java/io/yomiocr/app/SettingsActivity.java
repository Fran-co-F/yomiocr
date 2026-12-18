// SPDX-License-Identifier: GPL-3.0-or-later
package io.yomiocr.app;

import android.app.Activity;
import android.content.Intent;
import android.database.Cursor;
import android.graphics.Color;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.OpenableColumns;
import android.view.Gravity;
import android.view.View;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Spinner;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.Locale;

/**
 * Pantalla de configuración con 3 pestañas accesibles también directamente desde el menú
 * contextual del ícono de la app:
 *   0 = Popup y OCR
 *   1 = Anki (AnkiConnect Android)
 *   2 = Diccionarios y modelos OCR
 */
public class SettingsActivity extends Activity {
    public static final String ACTION_TAB_POPUP = "io.yomiocr.app.TAB_POPUP";
    public static final String ACTION_TAB_ANKI = "io.yomiocr.app.TAB_ANKI";
    public static final String ACTION_TAB_DICS = "io.yomiocr.app.TAB_DICS";
    public static final String EXTRA_TAB = "tab_index";

    private static final int REQ_IMPORT_DIC = 3001;
    private static final int REQ_IMPORT_MODELO = 3002;

    private static final String[] MOTORES = {"meikiocr", "mida"};
    private static final String[] MOTORES_LABELS = {"meikiocr (incluido)", "mida + VOCR6 (importado aparte)"};
    private static final String[] MODOS_IMG = {"paragraph", "fullscreen", "both"};
    private static final String[] MODOS_IMG_LABELS = {"Solo la línea", "Pantalla completa", "Ambas imágenes"};

    private final Handler ui = new Handler(Looper.getMainLooper());
    private UiStyle st;
    private ConfigStore cfg;

    private int tabActual = 0;
    private final TextView[] tabBtns = new TextView[3];
    private final ScrollView[] tabViews = new ScrollView[3];

    /* Tab 0: Popup y OCR */
    private UiStyle.SliderHolder slAncho, slAlto, slTamTit, slTamTxt, slOpacidad, slCerrarSeg;
    private Switch swBlur, swResaltar, swCopiar;
    private Spinner spMotor;
    private UiStyle.SliderHolder slHilos, slDescargar;

    /* Tab 1: Anki */
    private Switch swAnki, swDuplicados;
    private EditText edAnkiUrl, edAnkiClave, edMazo, edModelo;
    private EditText edCPalabra, edCLectura, edCSignificado, edCOracion, edCImagen, edEtiquetas;
    private Spinner spModoImg;
    private TextView txtAnkiRes;

    /* Tab 2: Diccionarios y modelos */
    private LinearLayout boxListaDics;
    private LinearLayout boxListaModelos;
    private TextView txtImportEstado;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        NativeBridge.attachContext(this);
        NativeBridge.initPaths(getFilesDir().getAbsolutePath(), getCacheDir().getAbsolutePath());

        st = new UiStyle(this);
        cfg = new ConfigStore(this);
        tabActual = tabDesdeIntent(getIntent());

        LinearLayout outer = new LinearLayout(this);
        outer.setOrientation(LinearLayout.VERTICAL);
        outer.setBackgroundColor(UiStyle.C_BG);

        /* Barra superior fija */
        LinearLayout topBar = new LinearLayout(this);
        topBar.setOrientation(LinearLayout.HORIZONTAL);
        topBar.setGravity(Gravity.CENTER_VERTICAL);
        topBar.setPadding(st.dp(16), st.dp(38), st.dp(16), st.dp(10));

        TextView titulo = new TextView(this);
        titulo.setText("Ajustes");
        titulo.setTextColor(UiStyle.C_TEXT);
        titulo.setTextSize(22f);
        titulo.setTypeface(Typeface.DEFAULT_BOLD);
        topBar.addView(titulo, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));

        Button btnSetup = st.smallButton("Permisos", UiStyle.C_ACCENT_SOFT, UiStyle.C_TEXT);
        btnSetup.setOnClickListener(v -> startActivity(new Intent(this, MainActivity.class)));
        LinearLayout.LayoutParams slp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        slp.rightMargin = st.dp(8);
        topBar.addView(btnSetup, slp);

        Button btnGuardar = st.smallButton("Guardar", UiStyle.C_ACCENT, Color.WHITE);
        btnGuardar.setTypeface(Typeface.DEFAULT_BOLD);
        btnGuardar.setOnClickListener(v -> {
            if (guardarEnDisco(true)) finish();
        });
        topBar.addView(btnGuardar);
        outer.addView(topBar);

        /* Selector de pestañas estilo pill */
        LinearLayout tabBar = new LinearLayout(this);
        tabBar.setOrientation(LinearLayout.HORIZONTAL);
        tabBar.setBackground(st.rounded(UiStyle.C_CARD, UiStyle.C_CARD_BORDER, 12));
        tabBar.setPadding(st.dp(4), st.dp(4), st.dp(4), st.dp(4));
        LinearLayout.LayoutParams tblp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        tblp.leftMargin = st.dp(16);
        tblp.rightMargin = st.dp(16);
        tblp.bottomMargin = st.dp(10);

        String[] nombres = {"Popup y OCR", "Anki", "Diccionarios"};
        for (int i = 0; i < 3; i++) {
            final int idx = i;
            TextView tv = new TextView(this);
            tv.setText(nombres[i]);
            tv.setGravity(Gravity.CENTER);
            tv.setTextSize(13.5f);
            tv.setPadding(st.dp(8), st.dp(9), st.dp(8), st.dp(9));
            tv.setOnClickListener(v -> seleccionarTab(idx));
            tabBtns[i] = tv;
            tabBar.addView(tv, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        }
        outer.addView(tabBar, tblp);

        /* Contenido de las 3 pestañas */
        tabViews[0] = construirTabPopupOcr();
        tabViews[1] = construirTabAnki();
        tabViews[2] = construirTabDiccionarios();

        for (int i = 0; i < 3; i++) {
            outer.addView(tabViews[i], new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));
        }

        setContentView(outer);
        seleccionarTab(tabActual);

        new Thread(() -> {
            try {
                AssetsCopier.ensureCopied(this);
            } catch (Exception ignored) {
            }
            ui.post(this::refrescarListasRecursos);
        }).start();
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        seleccionarTab(tabDesdeIntent(intent));
    }

    private int tabDesdeIntent(Intent i) {
        if (i == null) return 0;
        String act = i.getAction();
        if (ACTION_TAB_ANKI.equals(act)) return 1;
        if (ACTION_TAB_DICS.equals(act)) return 2;
        if (ACTION_TAB_POPUP.equals(act)) return 0;
        int idx = i.getIntExtra(EXTRA_TAB, 0);
        return Math.max(0, Math.min(2, idx));
    }

    private void seleccionarTab(int idx) {
        tabActual = idx;
        for (int i = 0; i < 3; i++) {
            boolean sel = (i == idx);
            tabViews[i].setVisibility(sel ? View.VISIBLE : View.GONE);
            tabBtns[i].setBackground(sel ? st.rounded(UiStyle.C_ACCENT, 0, 9) : null);
            tabBtns[i].setTextColor(sel ? Color.WHITE : UiStyle.C_MUTED);
            tabBtns[i].setTypeface(sel ? Typeface.DEFAULT_BOLD : Typeface.DEFAULT);
        }
        if (idx == 2) refrescarListasRecursos();
    }

    private ScrollView contenedorScroll(LinearLayout inner) {
        ScrollView sv = new ScrollView(this);
        inner.setOrientation(LinearLayout.VERTICAL);
        inner.setPadding(st.dp(16), st.dp(4), st.dp(16), st.dp(24));
        sv.addView(inner);
        return sv;
    }

    private ScrollView construirTabPopupOcr() {
        LinearLayout body = new LinearLayout(this);

        LinearLayout cTam = st.card(body, "Tamaño y aspecto del popup");
        slAncho = st.sliderRow(cTam, "Ancho", 300, 600, 10, cfg.getInt("ancho", 340), v -> v + " dp");
        slAlto = st.sliderRow(cTam, "Alto máximo", 220, 800, 20, cfg.getInt("alto_max", 420), v -> v + " dp");
        slTamTit = st.sliderRow(cTam, "Letra del término", 14, 36, 1, cfg.getInt("tam_titulo", 20), v -> v + " px");
        slTamTxt = st.sliderRow(cTam, "Letra de definiciones", 10, 26, 1, cfg.getInt("tam_texto", 14), v -> v + " px");
        slOpacidad = st.sliderRow(cTam, "Opacidad del fondo", 50, 100, 2, cfg.getInt("opacidad", 96), v -> v + "%");
        slCerrarSeg = st.sliderRow(cTam, "Cierre automático", 0, 30, 1, cfg.getInt("cerrar_seg", 0),
                v -> v == 0 ? "Nunca" : v + " s");

        LinearLayout cComp = st.card(body, "Comportamiento");
        swBlur = st.switchRow(cComp, "Difuminar fondo", "Desenfoca la imagen detrás del popup", cfg.getBool("blur", true));
        st.divider(cComp);
        swResaltar = st.switchRow(cComp, "Resaltar palabra", "Marca en pantalla la palabra encontrada", cfg.getBool("resaltar", true));
        st.divider(cComp);
        swCopiar = st.switchRow(cComp, "Copiar oración", "Copia el renglón al portapapeles al buscar", cfg.getBool("copiar_oracion", false));

        LinearLayout cOcr = st.card(body, "Motor de OCR");
        spMotor = crearSpinner(cOcr, "Motor", MOTORES, MOTORES_LABELS, cfg.get("motor_ocr", "meikiocr"));
        slHilos = st.sliderRow(cOcr, "Hilos de CPU", 0, 8, 1, cfg.getInt("hilos_ocr", 4),
                v -> v == 0 ? "Auto" : v + " hilos");
        slDescargar = st.sliderRow(cOcr, "Descargar modelos sin uso tras", 0, 30, 1, cfg.getInt("descargar_min", 5),
                v -> v == 0 ? "Nunca" : v + " min");

        return contenedorScroll(body);
    }

    private ScrollView construirTabAnki() {
        LinearLayout body = new LinearLayout(this);

        LinearLayout cCon = st.card(body, "AnkiConnect Android");
        swAnki = st.switchRow(cCon, "Botones de Anki en el popup",
                "Agrega «+ Anki» y «✓ Anki» en cada entrada", cfg.getBool("anki", false));
        edAnkiUrl = st.textField(cCon, "URL de AnkiConnect", "http://127.0.0.1:8765",
                cfg.get("anki_url", "http://127.0.0.1:8765"));
        edAnkiClave = st.textField(cCon, "Clave API (opcional)", "Dejar vacío si no usás clave",
                cfg.get("anki_clave", ""));

        Button btnProbar = st.button("Guardar y probar conexión", true);
        LinearLayout.LayoutParams blp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        blp.topMargin = st.dp(8);
        cCon.addView(btnProbar, blp);

        txtAnkiRes = new TextView(this);
        txtAnkiRes.setTextColor(UiStyle.C_MUTED);
        txtAnkiRes.setTextSize(13f);
        txtAnkiRes.setPadding(0, st.dp(8), 0, 0);
        cCon.addView(txtAnkiRes);

        btnProbar.setOnClickListener(v -> {
            if (!guardarEnDisco(false)) return;
            txtAnkiRes.setTextColor(UiStyle.C_BLUE);
            txtAnkiRes.setText("Conectando con AnkiConnect...");
            new Thread(() -> {
                String msg = NativeBridge.testAnki();
                boolean ok = msg != null && (msg.toLowerCase(Locale.ROOT).contains("ok")
                        || msg.toLowerCase(Locale.ROOT).contains("listo")
                        || msg.toLowerCase(Locale.ROOT).contains("conect"));
                ui.post(() -> {
                    txtAnkiRes.setTextColor(ok ? UiStyle.C_OK : UiStyle.C_WARN);
                    txtAnkiRes.setText(msg);
                });
            }).start();
        });

        LinearLayout cNota = st.card(body, "Mazo y campos de la nota");
        edMazo = st.textField(cNota, "Mazo", "Default", cfg.get("anki_mazo", "Default"));
        edModelo = st.textField(cNota, "Tipo de nota", "Basic", cfg.get("anki_tipo", "Basic"));
        edCPalabra = st.textField(cNota, "Campo: palabra", "Front", cfg.get("campo_palabra", "Front"));
        edCLectura = st.textField(cNota, "Campo: lectura (opcional)", "Vacío = omitir", cfg.get("campo_lectura", ""));
        edCSignificado = st.textField(cNota, "Campo: significado", "Back", cfg.get("campo_significado", "Back"));
        edCOracion = st.textField(cNota, "Campo: oración (opcional)", "Vacío = omitir", cfg.get("campo_oracion", ""));
        edCImagen = st.textField(cNota, "Campo: imagen (opcional)", "Vacío = omitir", cfg.get("campo_imagen", ""));
        spModoImg = crearSpinner(cNota, "Captura para el campo imagen", MODOS_IMG, MODOS_IMG_LABELS,
                cfg.get("imagen", "paragraph"));
        edEtiquetas = st.textField(cNota, "Etiquetas", "yomiocr", cfg.get("etiquetas", "yomiocr"));
        st.divider(cNota);
        swDuplicados = st.switchRow(cNota, "Permitir notas repetidas",
                "Agrega la palabra aunque ya exista en el mazo", cfg.getBool("duplicados", false));

        return contenedorScroll(body);
    }

    private ScrollView construirTabDiccionarios() {
        LinearLayout body = new LinearLayout(this);

        LinearLayout cDics = st.card(body, "Diccionarios (.ydx)");
        boxListaDics = new LinearLayout(this);
        boxListaDics.setOrientation(LinearLayout.VERTICAL);
        cDics.addView(boxListaDics);

        Button btnImpDic = st.button("Importar diccionario (.ydx)", true);
        LinearLayout.LayoutParams blp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        blp.topMargin = st.dp(10);
        btnImpDic.setOnClickListener(v -> abrirSelector(REQ_IMPORT_DIC));
        cDics.addView(btnImpDic, blp);

        LinearLayout cMods = st.card(body, "Modelos de OCR (.onnx)");
        boxListaModelos = new LinearLayout(this);
        boxListaModelos.setOrientation(LinearLayout.VERTICAL);
        cMods.addView(boxListaModelos);

        TextView notaMida = new TextView(this);
        notaMida.setText("Los modelos de meikiocr vienen incluidos. Si querés usar «mida + VOCR6», importá sus 3 archivos .onnx acá.");
        notaMida.setTextColor(UiStyle.C_MUTED);
        notaMida.setTextSize(12f);
        notaMida.setPadding(0, st.dp(8), 0, st.dp(8));
        cMods.addView(notaMida);

        Button btnImpMod = st.button("Importar modelo OCR (.onnx)", false);
        btnImpMod.setOnClickListener(v -> abrirSelector(REQ_IMPORT_MODELO));
        cMods.addView(btnImpMod, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));

        txtImportEstado = new TextView(this);
        txtImportEstado.setTextColor(UiStyle.C_BLUE);
        txtImportEstado.setTextSize(13f);
        txtImportEstado.setPadding(st.dp(4), st.dp(6), st.dp(4), 0);
        body.addView(txtImportEstado);

        return contenedorScroll(body);
    }

    private Spinner crearSpinner(LinearLayout parent, String label, String[] vals, String[] labels, String actual) {
        TextView tv = new TextView(this);
        tv.setText(label);
        tv.setTextColor(UiStyle.C_MUTED);
        tv.setTextSize(12.5f);
        tv.setPadding(0, st.dp(6), 0, st.dp(4));
        parent.addView(tv);

        Spinner sp = new Spinner(this);
        sp.setBackground(st.rounded(UiStyle.C_INPUT, UiStyle.C_CARD_BORDER, 10));
        sp.setPadding(st.dp(8), st.dp(6), st.dp(8), st.dp(6));
        ArrayAdapter<String> ad = new ArrayAdapter<>(this, android.R.layout.simple_spinner_item, labels);
        ad.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        sp.setAdapter(ad);
        for (int i = 0; i < vals.length; i++) {
            if (vals[i].equals(actual)) {
                sp.setSelection(i);
                break;
            }
        }
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.bottomMargin = st.dp(6);
        parent.addView(sp, lp);
        return sp;
    }

    private void refrescarListasRecursos() {
        if (boxListaDics == null || boxListaModelos == null) return;
        boxListaDics.removeAllViews();
        boxListaModelos.removeAllViews();

        File base = new File(getFilesDir(), "yomiocr");
        int nDics = 0;
        File jit = new File(base, "jitendex.ydx");
        if (jit.exists()) {
            agregarFilaArchivo(boxListaDics, jit, false);
            nDics++;
        }
        File ddir = new File(base, "diccionarios");
        File[] fl = ddir.listFiles();
        if (fl != null) {
            for (File f : fl) {
                if (f.isFile() && f.getName().endsWith(".ydx")) {
                    agregarFilaArchivo(boxListaDics, f, true);
                    nDics++;
                }
            }
        }
        if (nDics == 0) {
            TextView vacio = new TextView(this);
            vacio.setText("Sin diccionarios instalados. Importá un archivo .ydx generado con tools/importar.py.");
            vacio.setTextColor(UiStyle.C_WARN);
            vacio.setTextSize(13f);
            boxListaDics.addView(vacio);
        }

        int nMods = 0;
        File mdir = new File(base, "modelos");
        File[] ml = mdir.listFiles();
        if (ml != null) {
            for (File f : ml) {
                if (f.isFile() && f.getName().endsWith(".onnx")) {
                    boolean borrable = !f.getName().startsWith("meiki.");
                    agregarFilaArchivo(boxListaModelos, f, borrable);
                    nMods++;
                }
            }
        }
        if (nMods == 0) {
            TextView vacio = new TextView(this);
            vacio.setText("No hay modelos .onnx instalados.");
            vacio.setTextColor(UiStyle.C_WARN);
            vacio.setTextSize(13f);
            boxListaModelos.addView(vacio);
        }
    }

    private void agregarFilaArchivo(LinearLayout parent, File f, boolean borrable) {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setBackground(st.rounded(UiStyle.C_INPUT, UiStyle.C_CARD_BORDER, 10));
        row.setPadding(st.dp(12), st.dp(9), st.dp(10), st.dp(9));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.bottomMargin = st.dp(6);

        LinearLayout info = new LinearLayout(this);
        info.setOrientation(LinearLayout.VERTICAL);
        TextView nom = new TextView(this);
        nom.setText(f.getName());
        nom.setTextColor(UiStyle.C_TEXT);
        nom.setTextSize(13.5f);
        info.addView(nom);

        TextView tam = new TextView(this);
        tam.setText(String.format(Locale.US, "%.1f MB", f.length() / (1024.0 * 1024.0)));
        tam.setTextColor(UiStyle.C_MUTED);
        tam.setTextSize(11.5f);
        info.addView(tam);

        row.addView(info, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));

        if (borrable) {
            Button del = st.smallButton("Quitar", UiStyle.C_DANGER_BG, UiStyle.C_DANGER);
            del.setOnClickListener(v -> {
                if (f.delete()) {
                    if (f.getName().endsWith(".ydx")) NativeBridge.refreshDictionaries();
                    refrescarListasRecursos();
                    Toast.makeText(this, "Quitado " + f.getName(), Toast.LENGTH_SHORT).show();
                }
            });
            row.addView(del);
        } else {
            row.addView(st.badge("Incluido", UiStyle.C_OK_BG, UiStyle.C_OK));
        }
        parent.addView(row, lp);
    }

    private void abrirSelector(int reqCode) {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        startActivityForResult(i, reqCode);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if ((requestCode == REQ_IMPORT_DIC || requestCode == REQ_IMPORT_MODELO)
                && resultCode == RESULT_OK && data != null && data.getData() != null) {
            importarArchivo(data.getData(), requestCode == REQ_IMPORT_DIC);
        }
    }

    private String nombreArchivoUri(Uri uri, String defecto) {
        try (Cursor c = getContentResolver().query(uri, new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (c != null && c.moveToFirst()) {
                String n = c.getString(0);
                if (n != null && !n.trim().isEmpty()) return n.trim();
            }
        } catch (Exception ignored) {
        }
        return defecto;
    }

    private void importarArchivo(Uri uri, boolean esDic) {
        String ext = esDic ? ".ydx" : ".onnx";
        final String nombre = new File(nombreArchivoUri(uri, esDic ? "diccionario.ydx" : "modelo.onnx")).getName();
        if (!nombre.endsWith(ext)) {
            Toast.makeText(this, "Elegí un archivo " + ext, Toast.LENGTH_LONG).show();
            return;
        }
        File destinoDir = new File(new File(getFilesDir(), "yomiocr"), esDic ? "diccionarios" : "modelos");
        destinoDir.mkdirs();
        File destino = new File(destinoDir, nombre);
        txtImportEstado.setText("Importando " + nombre + "...");

        new Thread(() -> {
            File tmp = new File(destinoDir, nombre + ".tmp");
            try (InputStream in = getContentResolver().openInputStream(uri);
                 FileOutputStream out = new FileOutputStream(tmp)) {
                if (in == null) throw new Exception("No se pudo abrir el archivo");
                byte[] buf = new byte[65536];
                int n;
                while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
                if (!tmp.renameTo(destino)) throw new Exception("No se pudo guardar " + destino.getName());
                if (esDic) NativeBridge.refreshDictionaries();
                ui.post(() -> {
                    txtImportEstado.setText("Importado: " + nombre);
                    refrescarListasRecursos();
                    Toast.makeText(this, "Importado " + nombre, Toast.LENGTH_SHORT).show();
                });
            } catch (Exception e) {
                tmp.delete();
                ui.post(() -> txtImportEstado.setText("Error al importar: " + e.getMessage()));
            }
        }).start();
    }

    private boolean guardarEnDisco(boolean avisar) {
        cfg.putInt("ancho", slAncho.value());
        cfg.putInt("alto_max", slAlto.value());
        cfg.putInt("tam_titulo", slTamTit.value());
        cfg.putInt("tam_texto", slTamTxt.value());
        cfg.putInt("opacidad", slOpacidad.value());
        cfg.putInt("cerrar_seg", slCerrarSeg.value());
        cfg.putBool("blur", swBlur.isChecked());
        cfg.putBool("resaltar", swResaltar.isChecked());
        cfg.putBool("copiar_oracion", swCopiar.isChecked());

        cfg.put("motor_ocr", MOTORES[spMotor.getSelectedItemPosition()]);
        cfg.putInt("hilos_ocr", slHilos.value());
        cfg.putInt("descargar_min", slDescargar.value());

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
