package dev.nxnative.android;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.util.Base64;
import android.util.Log;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.net.URL;
import java.net.URLDecoder;
import java.net.URLEncoder;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.SecureRandom;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Locale;

/**
 * D2N: the player's Rustendo Network account, for online play (the host's side is dm/host/hle_rustendo.c). Follows Rustendo's integration guide for recomps and
 * emulators (rustendo.network/docs/recomp).
 *
 * Sign-in is OAuth 2.0 with PKCE in the phone's browser: the password is typed on the Rustendo website, never here. The browser comes back to a one-shot server on
 * 127.0.0.1 (a loopback redirect; any port matches the app's registered one), which RustendoService keeps alive while the browser is in front. The refresh token
 * stays in the app's private storage. Before a game starts, the launcher asks the server for the game's id token (GET /api/game/id-token, signed by the server),
 * the account (GET /api/me), the network settings (GET /api/developers/network-config: server, NAT host, CA) and the game servers' key pins (GET /api/tls-pins),
 * and writes them to the server's folder (files/rustendo-live/session.txt and ca.pem for the live server); the game gets DM_RUSTENDO=1 and DM_NX_SESSION=<that file> (env). No token is ever logged.
 *
 * The live server is the default; a self-hosted one is a setting away (server()). Each server keeps its sign-in in its own preferences and folder, so switching
 * never sends one server's tokens to another. The client id is a public PKCE client's: it has no secret, and it shows in the sign-in address anyway.
 */
final class Rustendo {
    /** D2N's app on rustendo.network (Dashboard > Developer apps): redirect http://127.0.0.1:53682/callback, scopes identity friends presence game */
    static final String CLIENT_ID = "";
    static final String LIVE = "https://rustendo.network";
    static final String SCOPES = "identity friends presence game";
    /** Games whose network settings the server gives apart (network-config?game=…): their title ID and the server's name for them */
    private static final String[][] GAME_CONFIG = {{"0100152000022000", "mk8dx"}};
    private static final String TAG = "rustendo";
    private static final SecureRandom RNG = new SecureRandom();
    private static final Handler UI = new Handler(Looper.getMainLooper());

    private Rustendo() {}

    // ------------------------------------------------------------------ the server and its sign-in
    // MODE_MULTI_PROCESS: the launcher and the game (process :game) both use the account, and its refresh token rotates at every refresh; with MODE_PRIVATE
    // each process kept its own copy in memory, so one refreshed with a token the other had already used, the server answered 400, and the player was signed out
    @SuppressWarnings("deprecation")
    private static SharedPreferences prefs(Context c, String name) { return c.getApplicationContext().getSharedPreferences(name, Context.MODE_MULTI_PROCESS); }
    /** The settings that hold for every server: which server, and the Play online switch */
    private static SharedPreferences global(Context c) { migrate(c); return prefs(c, "rustendo"); }
    /** The current server's sign-in (the live server's under "rustendo_live", a custom one's under a name made from its address) */
    private static SharedPreferences p(Context c) { return prefs(c, key(c)); }
    private static String key(Context c) {
        String s = server(c);
        if (s.equals(LIVE)) return "rustendo_live";
        try {
            byte[] h = MessageDigest.getInstance("SHA-256").digest(s.getBytes(StandardCharsets.UTF_8));
            StringBuilder b = new StringBuilder("rustendo_");
            for (int i = 0; i < 6; i++) b.append(String.format(Locale.ROOT, "%02x", h[i]));
            return b.toString();
        } catch (Exception e) {
            return "rustendo_custom";
        }
    }

    /** The server's address, "scheme://host[:port]": the live server unless a custom one was set */
    static String server(Context c) { String s = global(c).getString("server", ""); return s.isEmpty() ? LIVE : s; }
    static boolean customServer(Context c) { return !server(c).equals(LIVE); }
    /** Sets the server (empty: the live one); null when done, else why the address was refused. The other server's sign-in is kept for when it comes back */
    static String server(Context c, String raw) {
        String s = raw == null ? "" : raw.trim();
        while (s.endsWith("/")) s = s.substring(0, s.length() - 1);
        if (s.isEmpty() || s.equalsIgnoreCase(LIVE)) { global(c).edit().remove("server").apply(); return null; }
        String n = normalize(s);
        if (n == null) return "The address must start with https:// (http:// only for 127.0.0.1 or localhost), with no path";
        global(c).edit().putString("server", n).apply();
        return null;
    }
    /** "https://host[:port]", or "http://127.0.0.1[:port]" / "http://localhost[:port]" for a server on this phone; null for anything else */
    static String normalize(String s) {
        String low = s.toLowerCase(Locale.ROOT), rest;
        if (low.startsWith("https://")) rest = low.substring(8);
        else if (low.startsWith("http://127.0.0.1") || low.startsWith("http://localhost")) rest = low.substring(7);
        else return null;
        if (rest.isEmpty() || !rest.matches("[a-z0-9.\\-\\[\\]:]+")) return null;
        if (low.startsWith("http://") && !rest.matches("(127\\.0\\.0\\.1|localhost)(:[0-9]{1,5})?")) return null;
        return s.substring(0, s.length() - rest.length()).toLowerCase(Locale.ROOT) + rest;
    }

    static boolean signedIn(Context c) { return !p(c).getString("refresh", "").isEmpty(); }
    static String username(Context c) { return p(c).getString("username", ""); }
    static String friendCode(Context c) { return p(c).getString("friend_code", ""); }
    static boolean enabled(Context c) { return global(c).getBoolean("enabled", true); }
    static void enabled(Context c, boolean on) { global(c).edit().putBoolean("enabled", on).apply(); }
    static File dir(Context c) { File d = new File(c.getFilesDir(), key(c).replace('_', '-')); d.mkdirs(); return d; }
    static File sessionFile(Context c) { return new File(dir(c), "session.txt"); }

    /** Once per process: Nextendo Network closed in December 2026; its sign-in and session files are removed, never sent anywhere */
    private static volatile boolean migrated;
    private static void migrate(Context c) {
        if (migrated) return;
        migrated = true;
        SharedPreferences old = prefs(c, "nextendo");
        if (!old.getAll().isEmpty()) old.edit().clear().commit();
        File d = new File(c.getFilesDir(), "nextendo");
        File[] files = d.listFiles();
        if (files != null) for (File f : files) f.delete();
        d.delete();
    }

    /** The game's environment lines: online on Rustendo when the player is signed in, has it on, and a session was written */
    static List<String> env(Context c) {
        if (!signedIn(c) || !enabled(c) || !sessionFile(c).isFile()) return Collections.emptyList();
        List<String> l = new ArrayList<>();
        l.add("DM_RUSTENDO=1");
        l.add("DM_NX_SESSION=" + sessionFile(c).getAbsolutePath());
        return l;
    }

    /** For the log: online on, or the first reason it is off (no token or account detail) */
    static String state(Context c) {
        String where = customServer(c) ? "custom server" : "live server";
        if (!signedIn(c)) return "off: not signed in to the " + where + " (Settings > Rustendo > Sign in)";
        if (!enabled(c)) return "off: the Play online switch is off (Settings > Rustendo)";
        File f = sessionFile(c);
        if (!f.isFile()) return "off: signed in as " + username(c) + " on the " + where + ", but no session was written yet (" + lastError(c) + ")";
        long age = (System.currentTimeMillis() - f.lastModified()) / 60000;
        return "on (DM_RUSTENDO=1), signed in as " + username(c) + " on the " + where + ", session written " + age + " min ago";
    }
    /** Why the last session could not be written, for the log and the settings page; "" when it was */
    static String lastError(Context c) { return p(c).getString("session_error", ""); }

    static void signOut(Context c) {
        String refresh = p(c).getString("refresh", "");
        String site = server(c);
        p(c).edit().clear().apply();
        sessionFile(c).delete();
        new File(dir(c), "ca.pem").delete();
        if (!refresh.isEmpty()) new Thread(() -> { try { post(site + "/oauth/revoke", "token=" + enc(refresh), null); } catch (Exception ignored) {} }, "rustendo-revoke").start();
    }

    // ------------------------------------------------------------------ sign-in
    interface Done { void done(boolean ok, String message); }
    static final class Pending { ServerSocket server; String verifier, state, redirect, site; Done done; Context app; boolean taken; }
    static volatile Pending pending;

    /** Opens the browser on the server's sign-in page; done runs on the UI thread when the browser came back (or it failed) */
    static void signIn(Activity a, Done done) {
        if (CLIENT_ID.isEmpty() && !customServer(a)) { done.done(false, "This build has no Rustendo app id yet: online play comes in a later version"); return; }
        new Thread(() -> {
            try {
                Pending pd = new Pending();
                pd.app = a.getApplicationContext();
                pd.done = done;
                pd.site = server(pd.app);
                pd.verifier = b64(random(32));
                pd.state = b64(random(16));
                String challenge = b64(MessageDigest.getInstance("SHA-256").digest(pd.verifier.getBytes(StandardCharsets.US_ASCII)));
                pd.server = new ServerSocket(0, 4, InetAddress.getByName("127.0.0.1"));
                pd.redirect = "http://127.0.0.1:" + pd.server.getLocalPort() + "/callback";
                String url = pd.site + "/oauth/authorize?client_id=" + enc(clientId(pd.app)) + "&redirect_uri=" + enc(pd.redirect) + "&scope=" + enc(SCOPES)
                        + "&state=" + pd.state + "&code_challenge=" + challenge + "&code_challenge_method=S256";
                Pending old = pending;
                if (old != null) try { old.server.close(); } catch (Exception ignored) {}
                pending = pd;
                UI.post(() -> {
                    try {
                        RustendoService.start(a);   // keeps the process running (and its callback server answering) while the browser is in front
                        a.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
                    } catch (Exception e) {
                        finish(pd, false, "No browser could open the sign-in page");
                    }
                });
            } catch (Exception e) {
                Log.w(TAG, "sign-in could not start: " + e);
                UI.post(() -> done.done(false, "Sign-in could not start: " + e.getMessage()));
            }
        }, "rustendo-signin").start();
    }
    /** The live server knows D2N by its registered id; a self-hosted server has no app registry and takes any id with a loopback redirect */
    private static String clientId(Context c) { return CLIENT_ID.isEmpty() ? "d2n" : CLIENT_ID; }

    /** RustendoService's thread: waits for the browser's return, trades the code for tokens, then fetches the first game session */
    static void awaitCallback() {
        Pending pd = pending;
        if (pd == null) return;
        synchronized (pd) { if (pd.taken) return; pd.taken = true; }   // one waiting thread per sign-in, however often the service was started
        try {
            pd.server.setSoTimeout(10 * 60 * 1000);
            String code = null, err = null;
            while (code == null && err == null) {
                try (Socket s = pd.server.accept()) {
                    s.setSoTimeout(10000);
                    String line = readLine(s.getInputStream());
                    // "GET /callback?code=...&state=... HTTP/1.1"; anything else (a favicon) gets a 404 and the wait goes on
                    String path = line.split(" ").length > 1 ? line.split(" ")[1] : "";
                    if (!path.startsWith("/callback")) { reply(s, 404, "Not found"); continue; }
                    String q = path.contains("?") ? path.substring(path.indexOf('?') + 1) : "";
                    String c = param(q, "code"), st = param(q, "state"), e = param(q, "error");
                    if (!pd.state.equals(st)) err = "The sign-in answer did not match this request";
                    else if (e != null) err = "Rustendo refused the sign-in (" + e + ")";
                    else if (c == null || c.isEmpty()) err = "The sign-in answer had no code";
                    else code = c;
                    reply(s, err == null ? 200 : 400, err == null ? "Signed in to Rustendo. You can close this tab and go back to D2N." : err);
                }
            }
            if (err != null) { finish(pd, false, err); return; }
            if (!pd.site.equals(server(pd.app))) { finish(pd, false, "The server was changed during the sign-in: sign in again"); return; }
            JSONObject t = new JSONObject(post(pd.site + "/oauth/token", "grant_type=authorization_code&code=" + enc(code) + "&code_verifier=" + enc(pd.verifier)
                    + "&redirect_uri=" + enc(pd.redirect) + "&client_id=" + enc(clientId(pd.app)), null));
            saveTokens(pd.app, t);
            try {
                JSONObject me = new JSONObject(get(pd.site + "/api/me", accessToken(pd.app)));
                p(pd.app).edit().putString("username", me.optString("username", "")).putString("friend_code", me.optString("friend_code", ""))
                        .putLong("pid", me.optLong("pid", 0)).apply();
            } catch (Exception e) { Log.w(TAG, "profile: " + e.getMessage()); }
            String why = fetchSession(pd.app);
            finish(pd, true, why == null ? "Signed in as " + username(pd.app) : "Signed in as " + username(pd.app) + ", but: " + why);
        } catch (HttpError e) {
            Log.w(TAG, "sign-in failed: " + e.getMessage());
            finish(pd, false, "Sign-in failed: " + e.getMessage());
        } catch (Exception e) {
            Log.w(TAG, "sign-in failed: " + e);
            finish(pd, false, "Sign-in failed: " + e.getMessage());
        }
    }

    private static void finish(Pending pd, boolean ok, String msg) {
        try { pd.server.close(); } catch (Exception ignored) {}
        if (pending == pd) pending = null;
        RustendoService.stop(pd.app);
        UI.post(() -> { if (pd.done != null) pd.done.done(ok, msg); });
    }

    // ------------------------------------------------------------------ the game session
    private static long lastRefresh;
    private static final int SESSION_V = 4;   // 4: Rustendo (the server-signed id token, per-game servers, key pins)

    /** In the background, when the session is missing or old (Home's and a game's start): the game reads it when it signs in, some seconds later */
    static void refreshAsync(Context c) {
        Context app = c.getApplicationContext();
        if (!signedIn(app) || !enabled(app)) return;
        long now = System.currentTimeMillis(), at = p(app).getLong("session_at", 0);
        if (sessionFile(app).isFile() && now - at < 60 * 60 * 1000L && p(app).getInt("session_v", 1) >= SESSION_V) return;   // the id token lasts 3 h: an hour-old session still has most of it
        synchronized (Rustendo.class) { if (now - lastRefresh < 15000) return; lastRefresh = now; }
        new Thread(() -> { String why = fetchSession(app); if (why != null) Log.w(TAG, "session: " + why); }, "rustendo-session").start();
    }

    /** Asks the server for the game token, the account and the network settings and writes the session files. null: done; else why not (also kept for state()) */
    static synchronized String fetchSession(Context c) {
        String why = writeSession(c);
        if (why == null) p(c).edit().remove("session_error").apply();
        else p(c).edit().putString("session_error", why).apply();
        return why;
    }
    private static String writeSession(Context c) {
        String site = server(c);
        try {
            String access = accessToken(c);
            if (access == null) return "signed out";
            JSONObject me = new JSONObject(get(site + "/api/me", access));
            long pid = me.optLong("pid", 0);
            JSONObject t = new JSONObject(get(site + "/api/game/id-token", access));
            String token = t.optString("id_token", "");
            if (token.isEmpty() || pid == 0) return "Rustendo gave no game token";
            if (!token.matches("[A-Za-z0-9._\\-]{1,2000}")) return "Rustendo's game token is not one D2N can pass on";
            JSONObject net = new JSONObject(get(site + "/api/developers/network-config", access));
            String server = net.optString("server_host", ""), nat = net.optString("nat_host", ""), ca = net.optString("ca_pem", "");
            if (!host(server)) return "Rustendo gave no server address";
            File caFile = new File(dir(c), "ca.pem");
            if (!ca.isEmpty()) write(caFile, ca); else caFile.delete();
            String name = me.optString("username", t.optString("nickname", username(c)));
            long expires = System.currentTimeMillis() + t.optLong("expires_in", 3 * 3600) * 1000L;
            StringBuilder sb = new StringBuilder();
            sb.append("token=").append(token).append('\n').append("expires=").append(expires).append('\n').append("pid=").append(pid).append('\n');
            String account = me.optString("npln_account_id", t.optString("npln_account_id", ""));   // the account's baas_id: what NPLN games know the player by
            if (account.matches("[0-9a-fA-F]{1,16}")) sb.append("account=").append(account).append('\n');
            sb.append("username=").append(name.replaceAll("[\\r\\n]", " ")).append('\n').append("server=").append(server).append('\n');
            if (host(nat)) sb.append("nat=").append(nat).append('\n');
            if (caFile.isFile()) sb.append("ca=").append(caFile.getAbsolutePath()).append('\n');
            for (String[] g : GAME_CONFIG) {   // per-game servers, when the server names other ones for the game (server.<title id>=, nat.<title id>=)
                try {
                    JSONObject n = new JSONObject(get(site + "/api/developers/network-config?game=" + g[1], access));
                    String s = n.optString("server_host", ""), a = n.optString("nat_host", "");
                    if (host(s) && !s.equals(server)) sb.append("server.").append(g[0]).append('=').append(s).append('\n');
                    if (host(a) && !a.equals(nat)) sb.append("nat.").append(g[0]).append('=').append(a).append('\n');
                } catch (Exception e) {
                    Log.w(TAG, "network settings for " + g[1] + ": " + e.getMessage());
                }
            }
            String pins = pins(site);   // the game servers' key pins, checked by hle_nxssl.c; a server with none is checked against its CA
            if (!pins.isEmpty()) sb.append("pins=").append(pins).append('\n');
            String country = country(me);   // the player's flag in Mario Kart 8 Deluxe (hle_account.c LoadCachedNintendoAccountInfo)
            if (!country.isEmpty()) sb.append("country=").append(country).append('\n');
            write(sessionFile(c), sb.toString());
            p(c).edit().putLong("session_at", System.currentTimeMillis()).putInt("session_v", SESSION_V).putString("username", name).putLong("pid", pid)
                    .putString("friend_code", me.optString("friend_code", friendCode(c))).apply();
            return null;
        } catch (HttpError e) {
            if (e.code == 401) return "the sign-in expired or was revoked: sign in again";
            if (e.code == 429) return "Rustendo asks to wait a moment";
            String m = e.serverMessage.toLowerCase(Locale.ROOT);
            if (m.contains("mail")) return "confirm your account's e-mail address on the Rustendo website first: online play needs it";
            if (m.contains("scope") || e.code == 403 && m.isEmpty()) return "the Rustendo link lacks a permission: sign in again and allow all";
            if (m.contains("banned") || m.contains("suspended") || m.contains("locked")) return "Rustendo says the account is suspended";
            return "Rustendo answered " + e.code + (e.serverMessage.isEmpty() ? "" : " (" + e.serverMessage + ")");
        } catch (Exception e) {
            return "Rustendo could not be reached (" + e.getMessage() + ")";
        }
    }
    /** A host name or IPv4 address the session file can carry */
    private static boolean host(String s) { return s != null && s.matches("[A-Za-z0-9.\\-]{1,120}"); }
    /** The account's two-letter country, upper case (field country of /api/me or of its account), "" when none is set */
    private static String country(JSONObject me) {
        JSONObject a = me.optJSONObject("account");
        for (String v : new String[] {me.optString("country", ""), a == null ? "" : a.optString("country", "")})
            if (v.matches("[A-Za-z]{2}")) return v.toUpperCase(Locale.ROOT);
        return "";
    }
    /** GET /api/tls-pins (no token): the game servers' keys, base64 SHA-256 of their SubjectPublicKeyInfo, comma-separated; "" over http:// or when none */
    static String pins(String site) {
        if (!site.startsWith("https://")) return "";   // only an HTTPS answer is trusted (a self-hosted http:// server is checked against its CA instead)
        try {
            JSONArray a = new JSONObject(get(site + "/api/tls-pins", null)).optJSONArray("pins");
            StringBuilder b = new StringBuilder();
            for (int i = 0; a != null && i < a.length() && i < 8; i++) {
                String v = a.optString(i, "");
                if (!v.matches("[A-Za-z0-9+/]{43}=")) continue;
                if (b.length() > 0) b.append(',');
                b.append(v);
            }
            return b.toString();
        } catch (Exception e) {
            Log.w(TAG, "tls pins: " + e.getMessage());
            return "";
        }
    }

    /** A valid access token (refreshed when it has less than a minute left), or null when the account is no longer linked */
    // One refresh at a time across the app's processes (the launcher, the game's :game): a lock file in the app's files, and the token read again inside it
    private static final Object TOKEN_LOCK = new Object();
    static String accessToken(Context c) throws Exception {
        synchronized (TOKEN_LOCK) {
            try (java.io.RandomAccessFile f = new java.io.RandomAccessFile(new File(dir(c), "token.lock"), "rw"); java.nio.channels.FileLock l = f.getChannel().lock()) {
                SharedPreferences s = p(c);   // read under the lock: another process may have refreshed meanwhile
                String access = s.getString("access", "");
                if (!access.isEmpty() && s.getLong("access_until", 0) > System.currentTimeMillis() + 60000) return access;
                String refresh = s.getString("refresh", "");
                if (refresh.isEmpty()) return null;
                try {
                    saveTokens(c, new JSONObject(post(server(c) + "/oauth/token", "grant_type=refresh_token&refresh_token=" + enc(refresh) + "&client_id=" + enc(clientId(c)), null)));
                } catch (HttpError e) {
                    if (e.code == 400 || e.code == 401) {
                        String now = p(c).getString("refresh", "");
                        if (!now.isEmpty() && !now.equals(refresh)) { Log.w(TAG, "token: another refresh came first, its token is used"); return p(c).getString("access", ""); }
                        Log.w(TAG, "token: Rustendo refused the refresh (" + e.code + "): signed out");
                        signOut(c); return null;   // the link was revoked or expired (30 days unused): sign in again
                    }
                    throw e;
                }
                return p(c).getString("access", "");
            }
        }
    }
    private static void saveTokens(Context c, JSONObject t) throws Exception {
        String access = t.getString("access_token");
        SharedPreferences.Editor e = p(c).edit().putString("access", access).putLong("access_until", System.currentTimeMillis() + t.optLong("expires_in", 3600) * 1000L);
        String refresh = t.optString("refresh_token", "");
        if (!refresh.isEmpty()) e.putString("refresh", refresh);   // it rotates: keep the newest
        e.commit();
    }

    /** The signed-in player's Rustendo id (0 when signed out) */
    static long pid(Context c) { return p(c).getLong("pid", 0); }

    /** A call to the account API (path under /api) with the account's access token and an optional JSON body; the answer's text. HttpError on a refused call
     *  (401: signed out) — Friends.java */
    static String api(Context c, String method, String path, JSONObject body) throws Exception {
        String t = accessToken(c);
        if (t == null || t.isEmpty()) throw new HttpError(401, "");
        return json(method, server(c) + "/api" + path, body == null ? null : body.toString(), t);
    }
    /** A public call to the account API (no token): the answer's text */
    static String publicApi(Context c, String path) throws Exception { return json("GET", server(c) + "/api" + path, null, null); }
    static String json(String method, String url, String body, String bearer) throws Exception {
        return http(method, url, body, "application/json", bearer, 10000, 15000);
    }

    // ------------------------------------------------------------------ HTTP
    /** A refused call: its status and the server's {"error": "message"}, if it gave one (shown to the player; it never holds a token) */
    static final class HttpError extends Exception {
        final int code; final String serverMessage;
        HttpError(int code, String serverMessage) { super("HTTP " + code + (serverMessage.isEmpty() ? "" : ": " + serverMessage)); this.code = code; this.serverMessage = serverMessage; }
    }
    private static String get(String url, String bearer) throws Exception { return http("GET", url, null, null, bearer, 15000, 20000); }
    private static String post(String url, String form, String bearer) throws Exception { return http("POST", url, form, "application/x-www-form-urlencoded", bearer, 15000, 20000); }
    private static String http(String method, String url, String body, String type, String bearer, int connectMs, int readMs) throws Exception {
        HttpURLConnection h = (HttpURLConnection) new URL(url).openConnection();
        try {
            h.setRequestMethod(method);
            h.setConnectTimeout(connectMs);
            h.setReadTimeout(readMs);
            h.setRequestProperty("Accept", "application/json");
            h.setRequestProperty("User-Agent", "D2N");
            if (bearer != null) h.setRequestProperty("Authorization", "Bearer " + bearer);
            if (body != null) {
                h.setDoOutput(true);
                h.setRequestProperty("Content-Type", type);
                byte[] b = body.getBytes(StandardCharsets.UTF_8);
                h.setFixedLengthStreamingMode(b.length);
                try (OutputStream o = h.getOutputStream()) { o.write(b); }
            }
            int code = h.getResponseCode();
            if (code / 100 != 2) throw new HttpError(code, errorMessage(h));
            try (InputStream in = h.getInputStream()) { return new String(readAll(in), StandardCharsets.UTF_8); }
        } finally {
            h.disconnect();
        }
    }
    private static String errorMessage(HttpURLConnection h) {
        try (InputStream in = h.getErrorStream()) {
            if (in == null) return "";
            String m = new JSONObject(new String(readAll(in), StandardCharsets.UTF_8)).optString("error", "");
            return m.replaceAll("[\\r\\n]", " ").substring(0, Math.min(m.length(), 160));
        } catch (Exception e) {
            return "";
        }
    }

    // ------------------------------------------------------------------ small helpers
    private static byte[] random(int n) { byte[] b = new byte[n]; RNG.nextBytes(b); return b; }
    private static String b64(byte[] b) { return Base64.encodeToString(b, Base64.URL_SAFE | Base64.NO_PADDING | Base64.NO_WRAP); }
    private static String enc(String s) { try { return URLEncoder.encode(s, "UTF-8").replace("+", "%20"); } catch (Exception e) { return s; } }
    private static String param(String q, String k) {
        for (String kv : q.split("&")) {
            int i = kv.indexOf('=');
            if (i > 0 && kv.substring(0, i).equals(k)) try { return URLDecoder.decode(kv.substring(i + 1), "UTF-8"); } catch (Exception e) { return null; }
        }
        return null;
    }
    private static String readLine(InputStream in) throws Exception {
        ByteArrayOutputStream b = new ByteArrayOutputStream();
        for (int c; (c = in.read()) >= 0 && c != '\n' && b.size() < 8192;) if (c != '\r') b.write(c);
        return b.toString("UTF-8");
    }
    private static void reply(Socket s, int code, String text) throws Exception {
        String html = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width\"><title>D2N</title></head>"
                + "<body style=\"font-family:sans-serif;background:#111;color:#eee;text-align:center;padding-top:20%\"><h2>D2N</h2><p>"
                + text.replace("&", "&amp;").replace("<", "&lt;") + "</p></body></html>";
        byte[] body = html.getBytes(StandardCharsets.UTF_8);
        OutputStream o = s.getOutputStream();
        String status = code == 200 ? " OK" : code == 400 ? " Bad Request" : " Not Found";
        o.write(("HTTP/1.1 " + code + status + "\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " + body.length
                + "\r\nConnection: close\r\n\r\n").getBytes(StandardCharsets.US_ASCII));
        o.write(body);
        o.flush();
    }
    private static byte[] readAll(InputStream in) throws Exception {
        ByteArrayOutputStream b = new ByteArrayOutputStream();
        byte[] buf = new byte[8192];
        for (int n; (n = in.read(buf)) > 0;) b.write(buf, 0, n);
        return b.toByteArray();
    }
    private static void write(File f, String s) throws Exception {
        File tmp = new File(f.getPath() + ".tmp");
        try (FileOutputStream o = new FileOutputStream(tmp)) { o.write(s.getBytes(StandardCharsets.UTF_8)); }
        if (!tmp.renameTo(f)) throw new Exception("could not write " + f.getName());
    }
}
