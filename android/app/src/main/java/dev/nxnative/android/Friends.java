package dev.nxnative.android;

import android.content.Context;
import android.os.Handler;
import android.os.Looper;

import org.json.JSONArray;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.List;

/** D2N: the Rustendo friend list, requests and presence, from the account API with the account's access token (scopes friends and presence; Rustendo.api).
 *  GET /api/friends lists friends (presence.status 0 offline, 1 online, 2 in online play, presence.app_id the title), requests received and sent;
 *  POST /api/friends {friend_code} adds; POST /api/friends/{accept,decline,remove} {pid}. Presence: POST /api/presence {status, app_id} every 60 s (the server
 *  ends it 150 s after the last one): 1 in the launcher and while a game runs (with its title ID), 0 once when leaving. Names, pids and friend codes are never logged. */
final class Friends {
    private Friends() {}

    static final String MKW = "0400c3f00006e000";

    static final class Friend {
        final long pid; final String name, code, game, avatar; final int status;   // avatar: the picture's token (Avatars.java), "" when the friend has none
        Friend(long pid, String name, String code, int status, String game, String avatar) {
            this.pid = pid; this.name = name; this.code = code; this.status = status; this.game = game; this.avatar = avatar;
        }
    }
    static final class Lists {
        final List<Friend> friends = new ArrayList<>(), requests = new ArrayList<>(), sent = new ArrayList<>();
    }

    /** The lists (blocking: off the main thread). Throws Rustendo.HttpError (401: signed out) or an I/O error */
    static Lists fetch(Context c) throws Exception {
        JSONObject r = new JSONObject(Rustendo.api(c, "GET", "/friends", null));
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
                String id = p.optString("app_id", "").toLowerCase(java.util.Locale.ROOT);
                if (status >= 1 && !id.isEmpty()) {   // in a game: shown as playing it
                    status = 2;
                    game = id.equals(MKW) ? "Mario Kart World" : id.equals(MK8D) ? "Mario Kart 8 Deluxe" : e.optString("playing", "");
                }
            }
            out.add(new Friend(e.optLong("pid"), name, e.optString("friend_code", ""), status, game, avatarToken(e.optJSONObject("avatar"), name)));
        }
    }

    /** The picture's token the website draws it from: base64url of {"b","f","i","n"} (the account service's avatar_token); "" when the avatar has no layer */
    static String avatarToken(JSONObject avatar, String name) {
        if (avatar == null) return "";
        try {
            JSONObject t = new JSONObject();
            boolean any = false;
            for (String[] k : new String[][] {{"b", "background"}, {"f", "frame"}, {"i", "icon"}}) {
                Object v = avatar.opt(k[1]);
                boolean has = v instanceof String && !((String) v).isEmpty();
                t.put(k[0], has ? v : JSONObject.NULL);
                any |= has;
            }
            if (!any) return "";
            t.put("n", name);
            return android.util.Base64.encodeToString(t.toString().getBytes(java.nio.charset.StandardCharsets.UTF_8),
                    android.util.Base64.URL_SAFE | android.util.Base64.NO_PADDING | android.util.Base64.NO_WRAP);
        } catch (Exception e) {
            return "";
        }
    }

    /** Sends a friend request to a friend code; null when sent, else the HTTP status (404 unknown code, 400 own code, 409 list full) */
    static Integer add(Context c, String code) throws Exception {
        try { Rustendo.api(c, "POST", "/friends", new JSONObject().put("friend_code", code.trim())); return null; }
        catch (Rustendo.HttpError e) { return e.code; }
    }

    /** accept, decline or remove (blocking) */
    static void act(Context c, String verb, long pid) throws Exception {
        Rustendo.api(c, "POST", "/friends/" + verb, new JSONObject().put("pid", pid));
    }

    /** Players online in Mario Kart World on Rustendo now, -1 when unknown (blocking) */
    static final String MK8D = "0100152000022000";
    static int mkwOnline(Context c) { return online(c, MKW); }
    /** Players Rustendo counts in a game now (its public GET /api/games: [{title_id, online, …}]); -1 when it cannot be read or the game is not on the list */
    static int online(Context c, String titleId) {
        try {
            JSONArray games = new JSONArray(Rustendo.publicApi(c, "/games"));
            for (int i = 0; i < games.length(); i++) {
                JSONObject g = games.optJSONObject(i);
                if (g != null && g.optString("title_id", "").equalsIgnoreCase(titleId)) return g.optInt("online", -1);
            }
            return -1;
        } catch (Exception e) {
            return -1;
        }
    }

    // ------------------------------------------------------------------ presence
    private static final Handler UI = new Handler(Looper.getMainLooper());
    private static Runnable tick;

    /** Shows the player online (status 1, with the running game's title ID in appId, "" in the launcher) on Rustendo, again every 60 s until stop(); nothing
     *  when signed out or online play is off */
    static void presence(Context c, int status, String appId) {
        Context app = c.getApplicationContext();
        if (tick != null) UI.removeCallbacks(tick);
        tick = new Runnable() {
            @Override public void run() {
                if (Rustendo.signedIn(app) && Rustendo.enabled(app)) send(app, status, appId);
                UI.postDelayed(this, 60000);
            }
        };
        tick.run();
    }

    /** Stops the repeats (offline: tells Rustendo the player left, status 0) */
    static void stop(Context c, boolean offline) {
        if (tick != null) { UI.removeCallbacks(tick); tick = null; }
        if (offline && Rustendo.signedIn(c)) send(c.getApplicationContext(), 0, "");
    }

    private static void send(Context c, int status, String appId) {
        new Thread(() -> {
            try { Rustendo.api(c, "POST", "/presence", new JSONObject().put("status", status).put("app_id", appId)); }
            catch (Exception ignored) {}   // best effort: the next tick tries again
        }, "nx-presence").start();
    }
}
