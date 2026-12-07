package dev.nxnative.android;

import android.content.Context;
import android.os.Handler;
import android.os.Looper;

import org.json.JSONArray;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.List;

/** D2N: the Nextendo friend list, requests and presence, from Nextendo's web API with the account's access token (scopes friends and presence; Nextendo.api).
 *  GET /api/friends?images=0 lists friends (presence.status 0 offline, 1 online, 2 playing), requests received and sent; POST /api/friends {friend_code} adds;
 *  POST /api/friends/{accept,decline,remove} {pid}. Presence: POST /api/presence every 60 s (Nextendo forgets it after 90 s): 1 in the launcher, 2 with the
 *  game's id while it runs, 0 once when leaving. Names, pids and friend codes are never logged. */
final class Friends {
    private Friends() {}

    static final String MKW = "0400c3f00006e000";

    static final class Friend {
        final long pid; final String name, code, game; final int status;
        Friend(long pid, String name, String code, int status, String game) { this.pid = pid; this.name = name; this.code = code; this.status = status; this.game = game; }
    }
    static final class Lists {
        final List<Friend> friends = new ArrayList<>(), requests = new ArrayList<>(), sent = new ArrayList<>();
    }

    /** The lists (blocking: off the main thread). Throws Nextendo.HttpError (401: signed out) or an I/O error */
    static Lists fetch(Context c) throws Exception {
        JSONObject r = new JSONObject(Nextendo.api(c, "GET", "/friends?images=0", null));
        Lists l = new Lists();
        read(r.optJSONArray("friends"), l.friends, true);
        read(r.optJSONArray("requests"), l.requests, false);
        read(r.optJSONArray("sent"), l.sent, false);
        l.friends.sort((a, b) -> a.status != b.status ? b.status - a.status : a.name.compareToIgnoreCase(b.name));   // playing, online, then offline; by name
        ChatNotify.remember(c, l.friends);   // the names on the message notifications
        return l;
    }

    private static void read(JSONArray a, List<Friend> out, boolean presence) {
        if (a == null) return;
        for (int i = 0; i < a.length() && out.size() < 300; i++) {
            JSONObject e = a.optJSONObject(i);
            if (e == null || e.optLong("pid", 0) <= 0) continue;
            String name = e.optString("name", "");
            if (name.isEmpty()) name = e.optString("username", "?");
            int status = 0; String game = "";
            JSONObject p = presence ? e.optJSONObject("presence") : null;
            if (p != null && !e.optBoolean("banned", false)) {
                status = Math.max(0, Math.min(2, p.optInt("status", 0)));
                if (status == 2) {
                    String id = p.optString("app_id", p.optString("title_id", "")).toLowerCase(java.util.Locale.ROOT);
                    if (id.equals(MKW)) game = "Mario Kart World";
                    else for (String k : new String[] {"title", "app_name", "game", "name"}) { String t = p.optString(k, ""); if (!t.isEmpty()) { game = t; break; } }
                }
            }
            out.add(new Friend(e.optLong("pid"), name, e.optString("friend_code", ""), status, game));
        }
    }

    /** Sends a friend request to a friend code; null when sent, else the HTTP status (404 unknown code, 400 own code, 409 list full) */
    static Integer add(Context c, String code) throws Exception {
        try { Nextendo.api(c, "POST", "/friends", new JSONObject().put("friend_code", code.trim())); return null; }
        catch (Nextendo.HttpError e) { return e.code; }
    }

    /** accept, decline or remove (blocking) */
    static void act(Context c, String verb, long pid) throws Exception {
        Nextendo.api(c, "POST", "/friends/" + verb, new JSONObject().put("pid", pid));
    }

    /** Players online in Mario Kart World on Nextendo now (Nextendo's public GET /api/online-counts: {"counts":{title id: players}}), -1 when unknown (blocking) */
    static final String MK8D = "0100152000022000";
    static int mkwOnline() { return online(MKW); }
    /** Players Nextendo counts in a game now (GET /api/online-counts, keyed by title ID in lower case); -1 when it cannot be read */
    static int online(String titleId) {
        try {
            JSONObject r = new JSONObject(Nextendo.json("GET", Nextendo.API + "/online-counts", null, null));
            JSONObject counts = r.optJSONObject("counts");
            if (counts == null) return -1;
            for (java.util.Iterator<String> it = counts.keys(); it.hasNext(); ) { String k = it.next(); if (k.equalsIgnoreCase(titleId)) return counts.optInt(k, -1); }
            return 0;   // no entry: nobody in the game right now
        } catch (Exception e) {
            return -1;
        }
    }

    // ------------------------------------------------------------------ presence
    private static final Handler UI = new Handler(Looper.getMainLooper());
    private static Runnable tick;

    /** Shows the player online (status 1) or in the game (2 with appId) on Nextendo, again every 60 s until stop(); nothing when signed out or online play is off */
    static void presence(Context c, int status, String appId) {
        Context app = c.getApplicationContext();
        if (tick != null) UI.removeCallbacks(tick);
        tick = new Runnable() {
            @Override public void run() {
                if (Nextendo.signedIn(app) && Nextendo.enabled(app)) send(app, status, appId);
                UI.postDelayed(this, 60000);
            }
        };
        tick.run();
    }

    /** Stops the repeats (offline: tells Nextendo the player left, status 0) */
    static void stop(Context c, boolean offline) {
        if (tick != null) { UI.removeCallbacks(tick); tick = null; }
        if (offline && Nextendo.signedIn(c)) send(c.getApplicationContext(), 0, "");
    }

    private static void send(Context c, int status, String appId) {
        new Thread(() -> {
            try { Nextendo.api(c, "POST", "/presence", new JSONObject().put("status", status).put("app_id", appId).put("app_detail", "").put("platform", "app")); }
            catch (Exception ignored) {}   // best effort: the next tick tries again
        }, "nx-presence").start();
    }
}
