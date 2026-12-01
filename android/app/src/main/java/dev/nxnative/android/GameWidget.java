package dev.nxnative.android;

import android.app.PendingIntent;
import android.appwidget.AppWidgetManager;
import android.appwidget.AppWidgetProvider;
import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.os.Handler;
import android.os.Looper;
import android.widget.RemoteViews;

import java.io.File;
import java.util.Locale;
import java.util.concurrent.atomic.AtomicBoolean;

/**
 * D2N: Mario Kart World on the home screen as a widget with the game's own picture (its cover, or the icon in the player's game file), a tap starts the game
 * (FrontendLaunch, as a pinned shortcut would). For home screens that cannot pin an app's shortcut (the Retroid Pocket's): widgets are added from the home screen
 * itself (hold an empty spot › Widgets › D2N), so no request from the app is needed.
 */
public final class GameWidget extends AppWidgetProvider {
    static final String MKW = "0400C3F00006E000";

    @Override public void onUpdate(Context c, AppWidgetManager mgr, int[] ids) {
        Game g = null;
        for (Game x : Game.load(c)) if (x.titleId.equalsIgnoreCase(MKW)) g = x;
        RemoteViews v = new RemoteViews(c.getPackageName(), R.layout.d2n_game_widget);
        Intent start = new Intent(Intent.ACTION_MAIN).setClassName(c, FrontendLaunch.class.getName()).putExtra("title_id", MKW)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        if (g == null) start = new Intent(c, MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);   // the game is not on Home yet: the launcher
        v.setOnClickPendingIntent(R.id.widget_root, PendingIntent.getActivity(c, 0, start, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT));
        mgr.updateAppWidget(ids, v);
        if (g == null) return;
        Bitmap cover = Covers.bitmap(c, g);
        if (cover != null) { art(mgr, ids, v, cover); return; }
        PendingResult pr = goAsync();   // the game file's icon is read off the main thread
        AtomicBoolean done = new AtomicBoolean();
        new Handler(Looper.getMainLooper()).postDelayed(() -> { if (done.compareAndSet(false, true)) pr.finish(); }, 8000);
        GameMeta.loadControl(new File(g.gameDir), Edition.control(c, g), m -> {
            if (!done.compareAndSet(false, true)) return;
            try { if (m.icon != null) art(mgr, ids, v, m.icon); } finally { pr.finish(); }
        });
    }

    private static void art(AppWidgetManager mgr, int[] ids, RemoteViews v, Bitmap b) {
        int side = Math.min(b.getWidth(), b.getHeight()), size = Math.min(side, 320);
        Bitmap sq = Bitmap.createBitmap(b, (b.getWidth() - side) / 2, (b.getHeight() - side) / 2, side, side);
        v.setImageViewBitmap(R.id.widget_art, Bitmap.createScaledBitmap(sq, size, size, true));
        mgr.updateAppWidget(ids, v);
    }

    /** The widgets show the game's picture again (a new cover, the game added) */
    static void refresh(Context c) {
        try {
            AppWidgetManager mgr = AppWidgetManager.getInstance(c);
            int[] ids = mgr.getAppWidgetIds(new android.content.ComponentName(c, GameWidget.class));
            if (ids.length > 0) c.sendBroadcast(new Intent(c, GameWidget.class).setAction(AppWidgetManager.ACTION_APPWIDGET_UPDATE).putExtra(AppWidgetManager.EXTRA_APPWIDGET_IDS, ids));
        } catch (Exception ignored) {}
    }
}
