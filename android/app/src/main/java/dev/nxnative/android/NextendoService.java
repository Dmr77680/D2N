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
 * Banana-Den: keeps the launcher's process running while the Nextendo sign-in page is in the browser (Nextendo.signIn). Without it Android stops or freezes the
 * process of an app in the background, and the browser's return to 127.0.0.1 would find nobody to answer. It runs Nextendo.awaitCallback and stops itself.
 */
public final class NextendoService extends Service {
    private static final String CHANNEL = "nextendo";
    private static final int NOTE = 0x4e58;

    static void start(Context c) { c.startForegroundService(new Intent(c, NextendoService.class)); }
    static void stop(Context c) { c.stopService(new Intent(c, NextendoService.class)); }

    @Override public IBinder onBind(Intent i) { return null; }

    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        NotificationManager nm = getSystemService(NotificationManager.class);
        nm.createNotificationChannel(new NotificationChannel(CHANNEL, "Nextendo sign-in", NotificationManager.IMPORTANCE_LOW));
        Notification n = new Notification.Builder(this, CHANNEL).setSmallIcon(android.R.drawable.stat_sys_download)
                .setContentTitle("Banana-DEN").setContentText("Signing in to Nextendo…").setOngoing(true).build();
        try {
            startForeground(NOTE, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC);
        } catch (Exception e) {
            // refused (the app was already in the background): the wait still runs, as long as Android lets the process live
        }
        new Thread(() -> { Nextendo.awaitCallback(); stopSelf(); }, "nextendo-callback").start();
        return START_NOT_STICKY;
    }
}
