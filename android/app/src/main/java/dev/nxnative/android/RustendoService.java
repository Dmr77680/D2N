package dev.nxnative.android;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.IBinder;

/**
 * D2N: keeps the launcher's process running while the Rustendo sign-in page is in the browser (Rustendo.signIn). Without it Android stops or freezes the
 * process of an app in the background, and the browser's return to 127.0.0.1 would find nobody to answer. It runs Rustendo.awaitCallback and stops itself.
 */
public final class RustendoService extends Service {
    private static final String CHANNEL = "rustendo";
    private static final int NOTE = 0x4e58;

    static void start(Context c) { c.startForegroundService(new Intent(c, RustendoService.class)); }
    static void stop(Context c) { c.stopService(new Intent(c, RustendoService.class)); }

    @Override public IBinder onBind(Intent i) { return null; }

    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        NotificationManager nm = getSystemService(NotificationManager.class);
        nm.createNotificationChannel(new NotificationChannel(CHANNEL, "Rustendo sign-in", NotificationManager.IMPORTANCE_LOW));
        Notification n = new Notification.Builder(this, CHANNEL).setSmallIcon(android.R.drawable.stat_sys_download)
                .setContentTitle("D2N").setContentText("Signing in to Rustendo…").setOngoing(true).build();
        try {
            startForeground(NOTE, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC);
        } catch (Exception e) {
            // refused (the app was already in the background): the wait still runs, as long as Android lets the process live
        }
        new Thread(() -> { Rustendo.awaitCallback(); stopSelf(); }, "rustendo-callback").start();
        return START_NOT_STICKY;
    }
}
