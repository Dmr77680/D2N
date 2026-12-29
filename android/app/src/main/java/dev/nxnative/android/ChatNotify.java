package dev.nxnative.android;

import android.app.Activity;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.job.JobInfo;
import android.app.job.JobParameters;
import android.app.job.JobScheduler;
import android.app.job.JobService;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.os.Handler;
import android.os.Looper;
import android.widget.Toast;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.HashMap;
import java.util.Map;

/**
 * D2N: new chat messages from friends, as Android notifications (a tap opens that friend's chat: MainActivity's "chat_pid" / "chat_name" extras), and as a short
 * message on the screen while the game runs. Checked every 20 s while the launcher or the game shows (start / stop), and every 15 minutes with the app closed
 * (ChatNotify.Job, JobScheduler). What was already notified is a small file (seen per friend: the newest message ID), shared by the launcher's and the game's processes.
 */
final class ChatNotify {
    private ChatNotify() {}

    static final String CHANNEL = "d2n_chat";
    private static final int JOB_ID = 0xD2C4;
    private static final Handler UI = new Handler(Looper.getMainLooper());
    private static Activity host;
    private static boolean inGame;
    private static final Runnable TICK = new Runnable() {
        @Override public void run() {
            Activity a = host;
            if (a == null) return;
            final boolean game = inGame;
            new Thread(() -> check(a.getApplicationContext(), game ? a : null), "d2n-chat-notify").start();
            UI.postDelayed(this, 20000);
        }
    };

    /** While an activity shows (MainActivity, GameActivity: inGame, which also shows a short on-screen message) */
    static void start(Activity a, boolean game) {
        if (!Chat.ON) return;   // messages are off (Chat.java)
        host = a;
        inGame = game;
        UI.removeCallbacks(TICK);
        UI.postDelayed(TICK, 3000);
        schedule(a);
    }
    static void stop(Activity a) {
        if (host != a) return;
        host = null;
        UI.removeCallbacks(TICK);
    }

    /** The 15-minute check with the app closed */
    static void schedule(Context c) {
        if (!Chat.ON) return;
        try {
            JobScheduler js = c.getSystemService(JobScheduler.class);
            if (js == null || js.getPendingJob(JOB_ID) != null) return;
            js.schedule(new JobInfo.Builder(JOB_ID, new ComponentName(c, Job.class))
                    .setPeriodic(15 * 60 * 1000L).setRequiredNetworkType(JobInfo.NETWORK_TYPE_ANY).build());
        } catch (Exception ignored) { /* no background check on this phone */ }
    }

    public static final class Job extends JobService {
        @Override public boolean onStartJob(JobParameters p) {
            new Thread(() -> { check(getApplicationContext(), null); jobFinished(p, false); }, "d2n-chat-job").start();
            return true;
        }
        @Override public boolean onStopJob(JobParameters p) { return true; }
    }

    // ---- the friends' names (the friends list writes them: Friends.fetch → remember) ----
    private static File namesFile(Context c) { return new File(c.getFilesDir(), "chat-names.json"); }
    static void remember(Context c, java.util.List<Friends.Friend> friends) {
        try {
            JSONObject j = new JSONObject();
            for (Friends.Friend f : friends) j.put(String.valueOf(f.pid), f.name);
            Files.write(namesFile(c).toPath(), j.toString().getBytes(StandardCharsets.UTF_8));
        } catch (Exception ignored) {}
    }
    private static JSONObject read(File f) {
        try { return new JSONObject(new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8)); } catch (Exception e) { return new JSONObject(); }
    }

    private static long namesFetched;

    /** One check (blocking): every friend with a message newer than the one already notified gets a notification (and, in the game, a short on-screen message) */
    static synchronized void check(Context c, Activity game) {
        if (!Chat.ON || Rustendo.pid(c) <= 0) return;
        Chat.Reply r = Chat.request(c, "GET", "/v1/unread", null);
        JSONArray arr = r.json == null ? null : r.json.optJSONArray("unread");
        if (r.code != 200 || arr == null) return;
        File seenFile = new File(c.getFilesDir(), "chat-seen.json");
        JSONObject seen = read(seenFile), names = read(namesFile(c));
        boolean changed = false;
        for (int i = 0; i < arr.length(); i++) {
            JSONObject e = arr.optJSONObject(i);
            if (e == null) continue;
            long pid = e.optLong("pid"), last = e.optLong("last_id");
            int count = e.optInt("count");
            String key = String.valueOf(pid);
            long before = seen.optLong(key, 0);
            if (last <= before) continue;
            try { seen.put(key, last); } catch (Exception ignored) {}
            changed = true;
            if (pid == Chat.openPid) continue;   // that chat is open: its window shows it
            if (!names.has(key) && System.currentTimeMillis() - namesFetched > 60000) {   // a friend whose name is not known yet: the friends list asked again (it writes the names)
                namesFetched = System.currentTimeMillis();
                try { Friends.fetch(c); names = read(namesFile(c)); } catch (Exception ignored) {}
            }
            String name = names.optString(key, Tx.s(R.string.d2n_chat_friend));
            String text = lastText(c, pid, before);
            notify(c, pid, name, text != null ? text : count > 1 ? Tx.s(R.string.d2n_chat_notif_many, count) : Tx.s(R.string.d2n_chat_notif_new));
            if (game != null) {
                final String shown = Tx.s(R.string.d2n_chat_toast, name, text != null ? text : Tx.s(R.string.d2n_chat_notif_new));
                game.runOnUiThread(() -> Toast.makeText(game, shown, Toast.LENGTH_LONG).show());
            }
        }
        if (changed) try { Files.write(seenFile.toPath(), seen.toString().getBytes(StandardCharsets.UTF_8)); } catch (Exception ignored) {}
    }

    /** The newest message's text from that friend after the one already notified, or null */
    private static String lastText(Context c, long pid, long after) {
        Chat.Reply r = Chat.request(c, "GET", "/v1/messages?with=" + pid + (after > 0 ? "&after=" + after : ""), null);
        JSONArray m = r.json == null ? null : r.json.optJSONArray("messages");
        if (m == null) return null;
        for (int i = m.length() - 1; i >= 0; i--) {
            JSONObject e = m.optJSONObject(i);
            if (e != null && !e.optBoolean("from_me")) return e.optString("text", null);
        }
        return null;
    }

    private static void notify(Context c, long pid, String name, String text) {
        try {
            NotificationManager nm = c.getSystemService(NotificationManager.class);
            if (nm == null) return;
            nm.createNotificationChannel(new NotificationChannel(CHANNEL, Tx.s(R.string.d2n_chat_notif_channel), NotificationManager.IMPORTANCE_HIGH));
            // A game running: its screen opens the chat over the race (the game goes on behind); otherwise the launcher
            Intent open = new Intent(c, gameRunning(c) ? GameActivity.class : MainActivity.class).putExtra("chat_pid", pid).putExtra("chat_name", name)
                    .setAction("d2n.chat." + pid).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            PendingIntent pi = PendingIntent.getActivity(c, (int) pid, open, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
            Notification n = new Notification.Builder(c, CHANNEL).setSmallIcon(R.drawable.ic_launcher_monochrome)
                    .setContentTitle(Tx.s(R.string.d2n_chat_notif_title, name)).setContentText(text)
                    .setStyle(new Notification.BigTextStyle().bigText(text))
                    .setCategory(Notification.CATEGORY_MESSAGE).setAutoCancel(true).setContentIntent(pi).build();
            nm.notify((int) pid, n);
        } catch (Exception ignored) { /* notifications off */ }
    }

    /** The game's process (":game", GameActivity) is alive */
    static boolean gameRunning(Context c) {
        try {
            android.app.ActivityManager am = c.getSystemService(android.app.ActivityManager.class);
            if (am == null || am.getRunningAppProcesses() == null) return false;
            for (android.app.ActivityManager.RunningAppProcessInfo p : am.getRunningAppProcesses())
                if (p.processName != null && p.processName.endsWith(":game")) return true;
        } catch (Exception ignored) {}
        return false;
    }

    /** Clears that friend's notification (its chat opened) */
    static void cancel(Context c, long pid) {
        try { NotificationManager nm = c.getSystemService(NotificationManager.class); if (nm != null) nm.cancel((int) pid); } catch (Exception ignored) {}
    }
}
