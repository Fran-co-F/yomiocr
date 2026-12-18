// SPDX-License-Identifier: GPL-3.0-or-later
package io.yomiocr.app;

import android.Manifest;
import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.database.Cursor;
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
import android.provider.OpenableColumns;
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

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.List;

public class MainActivity extends Activity {
    private static final int REQ_MEDIA_PROJECTION = 1001;
    private static final int REQ_NOTIF = 1002;
    private static final int REQ_OVERLAY = 1003;
    private static final int REQ_IMPORT_DIC = 1004;
    private static final int REQ_IMPORT_MODELO = 1005;

    private final Handler ui = new Handler(Looper.getMainLooper());
    private TextView txtEstado;
    private TextView txtRecursos;
    private Button btnPermisoOverlay;
    private Button btnBateria;
    private Button btnCaptura;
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
        root.setPadding(pad, pad * 2, pad, pad * 2);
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
        txtEstado.setPadding(0, pad / 2, 0, pad / 2);
        root.addView(txtEstado);

        btnPermisoOverlay = new Button(this);
        btnPermisoOverlay.setOnClickListener(v -> pedirPermisoOverlay());
        root.addView(btnPermisoOverlay);

        btnBateria = new Button(this);
        btnBateria.setOnClickListener(v -> HyperOsHelper.pedirExencionBateria(this));
        root.addView(btnBateria);

        if (HyperOsHelper.esHyperOsOMiui()) {
            TextView txtHyper = new TextView(this);
            txtHyper.setText("HyperOS / Xiaomi: habilitá «Ventanas emergentes en segundo plano» e «Inicio automático» para que el sistema no cierre la burbuja.");
            txtHyper.setTextColor(Color.parseColor("#E0B870"));
            txtHyper.setTextSize(12.5f);
            txtHyper.setPadding(0, pad / 3, 0, pad / 4);
            root.addView(txtHyper);

            Button btnEmergentes = new Button(this);
            btnEmergentes.setText("HyperOS: ventanas emergentes en 2.º plano");
            btnEmergentes.setOnClickListener(v -> HyperOsHelper.abrirPermisosEmergentes(this));
            root.addView(btnEmergentes);

            Button btnAutostart = new Button(this);
            btnAutostart.setText("HyperOS: inicio automático");
            btnAutostart.setOnClickListener(v -> HyperOsHelper.abrirInicioAutomatico(this));
            root.addView(btnAutostart);
        }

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

        Button btnAjustes = new Button(this);
        btnAjustes.setText("Ajustes y Anki");
        btnAjustes.setOnClickListener(v -> startActivity(new Intent(this, SettingsActivity.class)));
        root.addView(btnAjustes);

        Button btnImportDic = new Button(this);
        btnImportDic.setText("Importar diccionario (.ydx)");
        btnImportDic.setOnClickListener(v -> abrirSelector(REQ_IMPORT_DIC));
        root.addView(btnImportDic);

        Button btnImportModelo = new Button(this);
        btnImportModelo.setText("Importar modelo OCR opcional (.onnx)");
        btnImportModelo.setOnClickListener(v -> abrirSelector(REQ_IMPORT_MODELO));
        root.addView(btnImportModelo);

        txtRecursos = new TextView(this);
        txtRecursos.setTextColor(Color.parseColor("#9AA0B4"));
        txtRecursos.setTextSize(12.5f);
        txtRecursos.setPadding(0, pad / 2, 0, pad / 2);
        root.addView(txtRecursos);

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
                    txtEstado.setText("Listo. Activá yomiocr y usá la burbuja «読» sobre cualquier app.");
                    refrescarEstado();
                });
            } catch (Exception e) {
                ui.post(() -> txtEstado.setText("Error al inicializar: " + e.getMessage()));
            }
        }).start();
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
        btnPermisoOverlay.setText(tieneOverlay
                ? "Permiso «Mostrar sobre otras apps»: OK"
                : "Otorgar permiso «Mostrar sobre otras apps»");
        btnPermisoOverlay.setEnabled(!tieneOverlay);
        btnBateria.setText(sinAhorro
                ? "Ahorro de batería: sin restricciones (OK)"
                : "Excluir del ahorro de batería (recomendado)");
        btnBateria.setEnabled(!sinAhorro);
        btnCaptura.setText(activa ? "Detener yomiocr" : "Activar yomiocr (burbuja + captura)");
        actualizarResumenRecursos();
    }

    private void actualizarResumenRecursos() {
        File base = new File(getFilesDir(), "yomiocr");
        List<String> dics = new ArrayList<>();
        File jit = new File(base, "jitendex.ydx");
        if (jit.exists()) dics.add(jit.getName());
        File ddir = new File(base, "diccionarios");
        File[] fl = ddir.listFiles();
        if (fl != null) {
            for (File f : fl) {
                if (f.isFile() && f.getName().endsWith(".ydx")) dics.add(f.getName());
            }
        }
        List<String> mods = new ArrayList<>();
        File mdir = new File(base, "modelos");
        File[] ml = mdir.listFiles();
        if (ml != null) {
            for (File f : ml) {
                if (f.isFile() && f.getName().endsWith(".onnx")) mods.add(f.getName());
            }
        }
        StringBuilder sb = new StringBuilder();
        sb.append("Diccionarios (").append(dics.size()).append("): ")
          .append(dics.isEmpty() ? "ninguno — importá un .ydx" : String.join(", ", dics)).append('\n');
        sb.append("Modelos OCR (").append(mods.size()).append("): ")
          .append(mods.isEmpty() ? "faltan modelos meikiocr" : String.join(", ", mods));
        txtRecursos.setText(sb.toString());
    }

    private void abrirSelector(int reqCode) {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        startActivityForResult(i, reqCode);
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
                txtEstado.setText("yomiocr activo. Arrastrá la burbuja «読» sobre texto japonés y tocala (o mantené apretado para escanear en vivo).");
            } else {
                txtEstado.setText("Permiso de captura cancelado.");
            }
        } else if ((requestCode == REQ_IMPORT_DIC || requestCode == REQ_IMPORT_MODELO)
                && resultCode == RESULT_OK && data != null && data.getData() != null) {
            boolean esDic = (requestCode == REQ_IMPORT_DIC);
            importarArchivo(data.getData(), esDic);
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
        txtEstado.setText("Importando " + nombre + "...");

        new Thread(() -> {
            File tmp = new File(destinoDir, nombre + ".tmp");
            try (InputStream in = getContentResolver().openInputStream(uri);
                 FileOutputStream out = new FileOutputStream(tmp)) {
                if (in == null) throw new Exception("No se pudo abrir el archivo");
                byte[] buf = new byte[65536];
                int n;
                while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
                if (!tmp.renameTo(destino)) throw new Exception("No se pudo guardar en " + destino.getName());
                if (esDic) NativeBridge.refreshDictionaries();
                ui.post(() -> {
                    txtEstado.setText("Importado: " + nombre);
                    refrescarEstado();
                    Toast.makeText(this, "Importado " + nombre, Toast.LENGTH_SHORT).show();
                });
            } catch (Exception e) {
                tmp.delete();
                ui.post(() -> txtEstado.setText("Error al importar: " + e.getMessage()));
            }
        }).start();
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
