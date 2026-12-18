// SPDX-License-Identifier: GPL-3.0-or-later
package io.yomiocr.app;

import android.app.Activity;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.graphics.PixelFormat;
import android.hardware.display.DisplayManager;
import android.hardware.display.VirtualDisplay;
import android.media.Image;
import android.media.ImageReader;
import android.media.projection.MediaProjection;
import android.media.projection.MediaProjectionManager;
import android.os.Build;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.IBinder;
import android.os.Looper;
import android.util.DisplayMetrics;
import android.util.Log;
import android.view.Display;
import android.view.WindowManager;
import android.widget.Toast;

import java.nio.ByteBuffer;

/**
 * Servicio en primer plano único que administra MediaProjection (ImageReader bajo demanda), el
 * núcleo nativo y la burbuja flotante (BubbleOverlay), evitando servicios en segundo plano
 * separados que HyperOS suele cerrar.
 */
public class CapturaService extends Service {
    private static final String TAG = "yomiocr";
    private static final String CHANNEL_ID = "yomiocr_captura";
    private static final int NOTIF_ID = 1001;

    public static final String ACTION_START = "io.yomiocr.app.CAPTURA_START";
    public static final String ACTION_STOP = "io.yomiocr.app.CAPTURA_STOP";
    public static final String EXTRA_RESULT_CODE = "result_code";
    public static final String EXTRA_RESULT_DATA = "result_data";

    private static volatile CapturaService instancia;
    private static volatile Runnable onStateChanged;

    private final Handler ui = new Handler(Looper.getMainLooper());
    private MediaProjection projection;
    private MediaProjection.Callback projCallback;
    private VirtualDisplay virtualDisplay;
    private ImageReader imageReader;
    private HandlerThread bgThread;
    private Handler bgHandler;
    private BubbleOverlay bubble;

    private final Object frameLock = new Object();
    private byte[] ultimoRgba;
    private int ultimoW, ultimoH, ultimoStride;
    private int dispW, dispH, dispDpi;
    private float dispDensity;
    private long frameSeq;

    public static boolean isRunning() {
        return instancia != null && instancia.projection != null;
    }

    public static void setOnStateChanged(Runnable r) {
        onStateChanged = r;
    }

    public static CapturaService getInstance() {
        return instancia;
    }

    public void mostrarBurbuja() {
        if (bubble != null) bubble.recenter();
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    @Override
    public void onCreate() {
        super.onCreate();
        NativeBridge.attachContext(this);
        NativeBridge.initPaths(getFilesDir().getAbsolutePath(), getCacheDir().getAbsolutePath());
        bgThread = new HandlerThread("yomiocr-captura");
        bgThread.start();
        bgHandler = new Handler(bgThread.getLooper());
        bubble = new BubbleOverlay(this);
        crearCanalNotificacion();
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent == null || ACTION_STOP.equals(intent.getAction())) {
            detenerTodo(false);
            stopSelf();
            return START_NOT_STICKY;
        }
        int resultCode = intent.getIntExtra(EXTRA_RESULT_CODE, Activity.RESULT_CANCELED);
        Intent resultData = intent.getParcelableExtra(EXTRA_RESULT_DATA);
        if (resultCode != Activity.RESULT_OK || resultData == null) {
            Log.e(TAG, "CapturaService: faltan credenciales de MediaProjection");
            stopSelf();
            return START_NOT_STICKY;
        }

        Notification notif = construirNotificacion();
        if (Build.VERSION.SDK_INT >= 29) {
            startForeground(NOTIF_ID, notif, ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION);
        } else {
            startForeground(NOTIF_ID, notif);
        }

        detenerProyeccion();

        MediaProjectionManager mpm = (MediaProjectionManager) getSystemService(Context.MEDIA_PROJECTION_SERVICE);
        if (mpm == null) {
            stopSelf();
            return START_NOT_STICKY;
        }
        final MediaProjection mp = mpm.getMediaProjection(resultCode, resultData);
        if (mp == null) {
            Log.e(TAG, "MediaProjectionManager devolvió null");
            stopSelf();
            return START_NOT_STICKY;
        }
        projection = mp;

        projCallback = new MediaProjection.Callback() {
            @Override
            public void onStop() {
                if (projection != mp) return; /* callback tardío de una proyección anterior */
                Log.w(TAG, "MediaProjection detenida por el sistema");
                detenerTodo(true);
                stopSelf();
            }

            @Override
            public void onCapturedContentResize(int width, int height) {
                if (projection != mp) return;
                if (width > 0 && height > 0 && (width != dispW || height != dispH)) {
                    Log.i(TAG, "Cambio de tamaño capturado: " + width + "x" + height);
                    recrearReader(width, height);
                }
            }
        };
        mp.registerCallback(projCallback, bgHandler);

        actualizarMetricasPantalla();
        crearVirtualDisplay(dispW, dispH);
        instancia = this;

        /* Iniciar núcleo nativo en hilo aparte (sin bloquear el hilo UI si uno anterior está cerrando). */
        new Thread(() -> {
            if (NativeBridge.startCore()) {
                bubble.show();
            } else {
                ui.post(() -> Toast.makeText(this, "Error al iniciar núcleo de yomiocr", Toast.LENGTH_LONG).show());
            }
        }).start();

        notificarCambioEstado();
        Log.i(TAG, "MediaProjection activa: " + dispW + "x" + dispH + " (density=" + dispDensity + ")");
        return START_NOT_STICKY;
    }

    private void actualizarMetricasPantalla() {
        WindowManager wm = (WindowManager) getSystemService(Context.WINDOW_SERVICE);
        DisplayMetrics dm = new DisplayMetrics();
        int rot = 0;
        if (wm != null) {
            Display d = wm.getDefaultDisplay();
            if (d != null) {
                d.getRealMetrics(dm);
                rot = d.getRotation();
            }
        }
        if (dm.widthPixels <= 0 || dm.heightPixels <= 0) {
            dm = getResources().getDisplayMetrics();
        }
        dispW = dm.widthPixels;
        dispH = dm.heightPixels;
        dispDpi = dm.densityDpi > 0 ? dm.densityDpi : 320;
        dispDensity = dm.density > 0 ? dm.density : 2.0f;
        NativeBridge.updateDisplay(dispW, dispH, dispDensity, rot);
    }

    private void crearVirtualDisplay(int w, int h) {
        synchronized (frameLock) {
            if (imageReader != null) {
                imageReader.close();
                imageReader = null;
            }
            ultimoRgba = null;
            imageReader = ImageReader.newInstance(w, h, PixelFormat.RGBA_8888, 2);
            imageReader.setOnImageAvailableListener(reader -> {
                synchronized (frameLock) {
                    frameSeq++;
                    frameLock.notifyAll();
                }
            }, bgHandler);

            virtualDisplay = projection.createVirtualDisplay(
                    "yomiocr",
                    w, h, dispDpi,
                    DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR,
                    imageReader.getSurface(),
                    null,
                    bgHandler
            );
        }
    }

    private void recrearReader(int w, int h) {
        synchronized (frameLock) {
            if (projection == null || virtualDisplay == null) return;
            dispW = w;
            dispH = h;
            if (imageReader != null) {
                imageReader.close();
                imageReader = null;
            }
            ultimoRgba = null;
            imageReader = ImageReader.newInstance(w, h, PixelFormat.RGBA_8888, 2);
            imageReader.setOnImageAvailableListener(reader -> {
                synchronized (frameLock) {
                    frameSeq++;
                    frameLock.notifyAll();
                }
            }, bgHandler);
            virtualDisplay.resize(w, h, dispDpi);
            virtualDisplay.setSurface(imageReader.getSurface());
        }
        actualizarMetricasPantalla();
    }

    /** Descarta cuadros viejos en cola antes de ocultar overlays y capturar (sin pisar ultimoRgba). */
    public void descartarPendientes() {
        synchronized (frameLock) {
            if (imageReader == null) return;
            try (Image img = imageReader.acquireLatestImage()) {
                /* descartado para forzar cuadro fresco sin burbuja */
            } catch (Exception ignored) {
            }
        }
    }

    public byte[] capturarCuadro(int[] meta) {
        int oldW = dispW, oldH = dispH;
        actualizarMetricasPantalla();
        if (dispW != oldW || dispH != oldH) {
            recrearReader(dispW, dispH);
        }

        synchronized (frameLock) {
            if (imageReader == null) return null;
            Image img = null;
            try {
                img = imageReader.acquireLatestImage();
                if (img == null) {
                    long seq = frameSeq;
                    long espera = ultimoRgba == null ? 600 : 180;
                    long fin = System.currentTimeMillis() + espera;
                    while (frameSeq == seq && System.currentTimeMillis() < fin) {
                        try {
                            frameLock.wait(40);
                        } catch (InterruptedException e) {
                            Thread.currentThread().interrupt();
                            break;
                        }
                    }
                    img = imageReader.acquireLatestImage();
                }
                if (img != null) {
                    copiarImagenBloqueado(img);
                }
            } catch (Exception e) {
                Log.e(TAG, "Error en acquireLatestImage: " + e.getMessage());
            } finally {
                if (img != null) img.close();
            }

            if (ultimoRgba == null || ultimoW <= 0 || ultimoH <= 0) {
                Log.w(TAG, "capturarCuadro: sin cuadro disponible");
                return null;
            }
            meta[0] = ultimoW;
            meta[1] = ultimoH;
            meta[2] = ultimoStride;
            byte[] copia = new byte[ultimoRgba.length];
            System.arraycopy(ultimoRgba, 0, copia, 0, ultimoRgba.length);
            return copia;
        }
    }

    private void copiarImagenBloqueado(Image img) {
        Image.Plane[] planes = img.getPlanes();
        if (planes == null || planes.length == 0) return;
        int w = img.getWidth();
        int h = img.getHeight();
        int rowStride = planes[0].getRowStride();
        ByteBuffer buf = planes[0].getBuffer();
        if (buf == null) return;
        int needed = rowStride * h;
        int avail = buf.remaining();
        if (avail < (h - 1) * rowStride + w * 4) return;
        if (ultimoRgba == null || ultimoRgba.length < needed) {
            ultimoRgba = new byte[needed];
        }
        buf.rewind();
        buf.get(ultimoRgba, 0, Math.min(avail, needed));
        ultimoW = w;
        ultimoH = h;
        ultimoStride = rowStride;
    }

    private void detenerProyeccion() {
        synchronized (frameLock) {
            if (virtualDisplay != null) {
                virtualDisplay.release();
                virtualDisplay = null;
            }
            if (imageReader != null) {
                imageReader.close();
                imageReader = null;
            }
            if (projection != null) {
                if (projCallback != null) {
                    try {
                        projection.unregisterCallback(projCallback);
                    } catch (Exception ignored) {
                    }
                    projCallback = null;
                }
                MediaProjection old = projection;
                projection = null;
                try {
                    old.stop();
                } catch (Exception ignored) {
                }
            }
            ultimoRgba = null;
        }
    }

    private void detenerTodo(boolean porSistema) {
        if (bubble != null) bubble.hide();
        detenerProyeccion();
        if (NativeBridge.isCoreRunning()) NativeBridge.stopCore();
        OverlayManager om = OverlayManager.getInstance();
        if (om != null) om.hideAll();
        if (instancia == this) instancia = null;
        notificarCambioEstado();
        if (porSistema) {
            ui.post(() -> Toast.makeText(this, "yomiocr: captura detenida por el sistema", Toast.LENGTH_SHORT).show());
        }
    }

    private static void notificarCambioEstado() {
        Runnable r = onStateChanged;
        if (r != null) r.run();
    }

    @Override
    public void onDestroy() {
        detenerTodo(false);
        if (bgThread != null) {
            bgThread.quitSafely();
            bgThread = null;
        }
        super.onDestroy();
    }

    private void crearCanalNotificacion() {
        NotificationManager nm = (NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE);
        if (nm == null) return;
        NotificationChannel ch = new NotificationChannel(
                CHANNEL_ID, "Captura de pantalla de yomiocr", NotificationManager.IMPORTANCE_LOW);
        ch.setShowBadge(false);
        nm.createNotificationChannel(ch);
    }

    private Notification construirNotificacion() {
        Intent open = new Intent(this, MainActivity.class);
        open.setFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP);
        PendingIntent piOpen = PendingIntent.getActivity(
                this, 0, open, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);

        Intent stop = new Intent(this, CapturaService.class);
        stop.setAction(ACTION_STOP);
        PendingIntent piStop = PendingIntent.getService(
                this, 1, stop, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);

        return new Notification.Builder(this, CHANNEL_ID)
                .setSmallIcon(R.mipmap.ic_launcher)
                .setContentTitle("yomiocr activo")
                .setContentText("Listo para capturar texto japonés en pantalla")
                .setOngoing(true)
                .setContentIntent(piOpen)
                .addAction(new Notification.Action.Builder(null, "Detener", piStop).build())
                .build();
    }
}
