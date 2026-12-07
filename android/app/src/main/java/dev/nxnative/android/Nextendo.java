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

/**
 * Banana-Den: the player's Nextendo Network account, for online play (the host's side is dm/host/hle_nextendo.c).
 *
 * Sign-in is OAuth 2.0 with PKCE in the phone's browser: the password is typed on nextendo.network, never here. The browser comes back to a one-shot server on
 * 127.0.0.1 (a loopback redirect, as DEN and mkwmp do), which NextendoService keeps alive while the browser is in front. The refresh token stays in the app's
 * private storage. Before a game starts, the launcher asks Nextendo for the game token (nx2) and the network settings (server, NAT host, CA) and writes them
 * to files/nextendo/session.txt and ca.pem; the game gets DM_NEXTENDO=1 and DM_NX_SESSION=<that file> (env). No token is ever logged.
 * The client id is a public PKCE client's: it has no secret, and it shows in the sign-in address anyway.
 */
final class Nextendo {
    static final String CLIENT_ID = "nxc_AyUWd4SXizod";
    static final String SITE = "https://nextendo.network";
    static final String API = SITE + "/api";
    static final String SCOPES = "identity friends presence game.matchmaking";
    private static final String TAG = "nextendo";
    private static final String PREFS = "nextendo";
    private static final SecureRandom RNG = new SecureRandom();
    private static final Handler UI = new Handler(Looper.getMainLooper());

    private Nextendo() {}

    // MODE_MULTI_PROCESS: the launcher and the game (process :game) both use the account, and its refresh token rotates at every refresh; with MODE_PRIVATE
    // each process kept its own copy in memory, so one refreshed with a token the other had already used, Nextendo answered 400, and the player was signed out
    @SuppressWarnings("deprecation")
    private static SharedPreferences p(Context c) { return c.getApplicationContext().getSharedPreferences(PREFS, Context.MODE_MULTI_PROCESS); }
    static boolean signedIn(Context c) { return !p(c).getString("refresh", "").isEmpty(); }
    static String username(Context c) { return p(c).getString("username", ""); }
    static String friendCode(Context c) { return p(c).getString("friend_code", ""); }
    static boolean enabled(Context c) { return p(c).getBoolean("enabled", true); }
    static void enabled(Context c, boolean on) { p(c).edit().putBoolean("enabled", on).apply(); }
    static File dir(Context c) { File d = new File(c.getFilesDir(), "nextendo"); d.mkdirs(); return d; }
    static File sessionFile(Context c) { return new File(dir(c), "session.txt"); }

    /** The game's environment lines: online on Nextendo when the player is signed in, has it on, and a session was written */
    static List<String> env(Context c) {
        if (!signedIn(c) || !enabled(c) || !sessionFile(c).isFile()) return Collections.emptyList();
        List<String> l = new ArrayList<>();
        l.add("DM_NEXTENDO=1");
        l.add("DM_NX_SESSION=" + sessionFile(c).getAbsolutePath());
        return l;
    }

    /** For the log: online on, or the first reason it is off (no token or account detail) */
    static String state(Context c) {
        if (!signedIn(c)) return "off: not signed in (Home > Nextendo > Sign in)";
        if (!enabled(c)) return "off: the Play online switch is off (Home > Nextendo)";
        File f = sessionFile(c);
        if (!f.isFile()) return "off: signed in as " + username(c) + ", but no session was written yet (Home refreshes it; open Home and wait a few seconds)";
        long age = (System.currentTimeMillis() - f.lastModified()) / 60000;
        return "on (DM_NEXTENDO=1), signed in as " + username(c) + ", session written " + age + " min ago";
    }

    static void signOut(Context c) {
        String refresh = p(c).getString("refresh", "");
        p(c).edit().remove("refresh").remove("access").remove("access_until").remove("username").remove("friend_code").remove("pid").remove("session_at").apply();
        sessionFile(c).delete();
        new File(dir(c), "ca.pem").delete();
        if (!refresh.isEmpty()) new Thread(() -> { try { post(API + "/oauth/revoke", "token=" + enc(refresh), null); } catch (Exception ignored) {} }, "nextendo-revoke").start();
    }

    // ------------------------------------------------------------------ sign-in
    interface Done { void done(boolean ok, String message); }
    static final class Pending { ServerSocket server; String verifier, state, redirect; Done done; Context app; boolean taken; }
    static volatile Pending pending;

    /** Opens the browser on Nextendo's sign-in page; done runs on the UI thread when the browser came back (or it failed) */
    static void signIn(Activity a, Done done) {
        new Thread(() -> {
            try {
                Pending pd = new Pending();
                pd.app = a.getApplicationContext();
                pd.done = done;
                pd.verifier = b64(random(32));
                pd.state = b64(random(16));
                String challenge = b64(MessageDigest.getInstance("SHA-256").digest(pd.verifier.getBytes(StandardCharsets.US_ASCII)));
                pd.server = new ServerSocket(0, 4, InetAddress.getByName("127.0.0.1"));
                pd.redirect = "http://127.0.0.1:" + pd.server.getLocalPort() + "/callback";
                String url = API + "/oauth/authorize?response_type=code&client_id=" + enc(CLIENT_ID) + "&redirect_uri=" + enc(pd.redirect)
                        + "&code_challenge=" + challenge + "&code_challenge_method=S256&scope=" + enc(SCOPES) + "&state=" + pd.state;
                Pending old = pending;
                if (old != null) try { old.server.close(); } catch (Exception ignored) {}
                pending = pd;
                UI.post(() -> {
                    try {
                        NextendoService.start(a);   // keeps the process running (and its callback server answering) while the browser is in front
                        a.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
                    } catch (Exception e) {
                        finish(pd, false, "No browser could open the sign-in page");
                    }
                });
            } catch (Exception e) {
                Log.w(TAG, "sign-in could not start: " + e);
                UI.post(() -> done.done(false, "Sign-in could not start: " + e.getMessage()));
            }
        }, "nextendo-signin").start();
    }

    /** NextendoService's thread: waits for the browser's return, trades the code for tokens, then fetches the first game session */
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
                    if (e != null) err = "Nextendo refused the sign-in (" + e + ")";
                    else if (c == null || !pd.state.equals(st)) err = "The sign-in answer was not valid";
                    else code = c;
                    reply(s, 200, err == null ? "Signed in to Nextendo. You can go back to Banana-DEN." : err);
                }
            }
            if (err != null) { finish(pd, false, err); return; }
            JSONObject t = new JSONObject(post(API + "/oauth/token", "grant_type=authorization_code&code=" + enc(code) + "&redirect_uri=" + enc(pd.redirect)
                    + "&client_id=" + enc(CLIENT_ID) + "&code_verifier=" + enc(pd.verifier), null));
            saveTokens(pd.app, t);
            try {
                JSONObject me = new JSONObject(get(API + "/oauth/userinfo", accessToken(pd.app)));
                p(pd.app).edit().putString("username", me.optString("display_name", me.optString("username", ""))).putString("friend_code", me.optString("friend_code", ""))
                        .putLong("pid", me.optLong("pid", 0)).apply();
            } catch (Exception e) { Log.w(TAG, "profile: " + e.getMessage()); }
            String why = fetchSession(pd.app);
            finish(pd, true, why == null ? "Signed in as " + username(pd.app) : "Signed in as " + username(pd.app) + ", but: " + why);
        } catch (Exception e) {
            Log.w(TAG, "sign-in failed: " + e);
            finish(pd, false, "Sign-in failed: " + e.getMessage());
        }
    }

    private static void finish(Pending pd, boolean ok, String msg) {
        try { pd.server.close(); } catch (Exception ignored) {}
        if (pending == pd) pending = null;
        NextendoService.stop(pd.app);
        UI.post(() -> { if (pd.done != null) pd.done.done(ok, msg); });
    }

    // ------------------------------------------------------------------ the game session
    private static long lastRefresh;

    /** In the background, when the session is missing or old (Home's and a game's start): the game reads it when it signs in, some seconds later */
    static void refreshAsync(Context c) {
        Context app = c.getApplicationContext();
        if (!signedIn(app) || !enabled(app)) return;
        long now = System.currentTimeMillis(), at = p(app).getLong("session_at", 0);
        if (sessionFile(app).isFile() && now - at < 60 * 60 * 1000L && p(app).getInt("session_v", 1) >= 3) return;   // the nx2 lasts a day: an hour-old session still has most of it (v2: with the NEX login token; v3: with the country)
        synchronized (Nextendo.class) { if (now - lastRefresh < 15000) return; lastRefresh = now; }
        new Thread(() -> { String why = fetchSession(app); if (why != null) Log.w(TAG, "session: " + why); }, "nextendo-session").start();
    }

    /** Asks Nextendo for the game token and the network settings and writes the session files. null: done; else why not */
    static synchronized String fetchSession(Context c) {
        try {
            String access = accessToken(c);
            if (access == null) return "signed out";
            JSONObject t = new JSONObject(post(API + "/nex-token", "", access));
            String token = t.optString("nex_token", "");
            long pid = t.optLong("pid", 0);
            if (token.isEmpty() || pid == 0) return "Nextendo gave no game token";
            String nnex = nexLoginToken(access);
            JSONObject net = new JSONObject(get(API + "/developers/network-config", access));
            String server = net.optString("server_host", ""), nat = net.optString("nat_host", ""), ca = net.optString("ca_pem", "");
            if (server.isEmpty()) return "Nextendo gave no server address";
            File caFile = new File(dir(c), "ca.pem");
            if (!ca.isEmpty()) write(caFile, ca);
            String name = t.optString("username", username(c));
            long expires = System.currentTimeMillis() + t.optLong("expires_in", 86400) * 1000L;
            StringBuilder sb = new StringBuilder();
            sb.append("token=").append(token).append('\n').append("expires=").append(expires).append('\n').append("pid=").append(pid).append('\n');
            if (nnex.matches("[\\x21-\\x7e]{1,2000}") && nnex.indexOf('"') < 0 && nnex.indexOf('\\') < 0) sb.append("nnex=").append(nnex).append('\n');
            String account = t.optString("npln_account_id", t.optString("account_hex", ""));
            if (account.matches("[0-9a-fA-F]{1,16}")) sb.append("account=").append(account).append('\n');
            sb.append("username=").append(name.replaceAll("[\\r\\n]", " ")).append('\n').append("server=").append(server).append('\n');
            if (!nat.isEmpty()) sb.append("nat=").append(nat).append('\n');
            if (caFile.isFile()) sb.append("ca=").append(caFile.getAbsolutePath()).append('\n');
            String country = accountCountry(access);   // the player's flag in Mario Kart 8 Deluxe (hle_account.c LoadCachedNintendoAccountInfo)
            if (!country.isEmpty()) sb.append("country=").append(country).append('\n');
            write(sessionFile(c), sb.toString());
            p(c).edit().putLong("session_at", System.currentTimeMillis()).putInt("session_v", 3).putString("username", name).putString("friend_code", t.optString("friend_code", friendCode(c))).apply();
            return null;
        } catch (HttpError e) {
            if (e.code == 403) return "the Nextendo link lacks a permission: sign in again";
            if (e.code == 429) return "Nextendo asks to wait a moment";
            return "Nextendo answered " + e.code;
        } catch (Exception e) {
            return "Nextendo could not be reached (" + e.getMessage() + ")";
        }
    }

    /**
     * The token a Switch 1 game's NEX login carries in its id token's nnex claim: DEN (web_service/nextendo_api.cpp FetchNexToken) asks
     * GET /api/nex-token for it each time; the session's token comes from POST. Empty when Nextendo gives none (the game then uses the session's token)
     */
    static String nexLoginToken(String access) {
        try {
            String body = get(API + "/nex-token", access).trim();
            if (!body.startsWith("{")) return body;
            JSONObject j = new JSONObject(body);
            for (String k : new String[] {"nex_token", "nx2", "nnex", "token", "access_token"}) { String v = j.optString(k, ""); if (!v.isEmpty()) return v; }
            JSONObject d = j.optJSONObject("data");
            if (d != null) for (String k : new String[] {"nex_token", "nx2", "nnex", "token"}) { String v = d.optString(k, ""); if (!v.isEmpty()) return v; }
        } catch (Exception e) {
            Log.w(TAG, "nnex: GET /nex-token: " + (e instanceof HttpError ? e.getMessage() : e.getClass().getSimpleName()));
        }
        return "";
    }

    /** The account's country, two upper-case letters, as DEN reads it (nextendo_api.cpp GetAccountCountry: GET /api/me, then /api/profile; the field country in
     *  account, user, profile or the answer itself); "" when none is set or the call fails. Never signs the player out */
    static String accountCountry(String access) {
        for (String path : new String[] {"/me", "/profile"}) {
            try {
                JSONObject j = new JSONObject(get(API + path, access));
                for (String key : new String[] {"account", "user", "profile", ""}) {
                    JSONObject src = key.isEmpty() ? j : j.optJSONObject(key);
                    String v = src == null ? "" : src.optString("country", "");
                    if (v.matches("[A-Za-z]{2}")) return v.toUpperCase(java.util.Locale.ROOT);
                }
            } catch (Exception e) {
                Log.w(TAG, "country: GET " + path + ": " + (e instanceof HttpError ? e.getMessage() : e.getClass().getSimpleName()));
            }
        }
        return "";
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
                    saveTokens(c, new JSONObject(post(API + "/oauth/token", "grant_type=refresh_token&refresh_token=" + enc(refresh) + "&client_id=" + enc(CLIENT_ID), null)));
                } catch (HttpError e) {
                    if (e.code == 400 || e.code == 401) {
                        String now = p(c).getString("refresh", "");
                        if (!now.isEmpty() && !now.equals(refresh)) { Log.w(TAG, "token: another refresh came first, its token is used"); return p(c).getString("access", ""); }
                        Log.w(TAG, "token: Nextendo refused the refresh (" + e.code + "): signed out");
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

    /** The signed-in player's Nextendo id (0 when signed out) */
    static long pid(Context c) { return p(c).getLong("pid", 0); }

    /** A call to Nextendo's API (path under /api) with the account's access token and an optional JSON body; the answer's text. HttpError on a refused call
     *  (401: signed out) — Friends.java */
    static String api(Context c, String method, String path, JSONObject body) throws Exception {
        String t = accessToken(c);
        if (t == null || t.isEmpty()) throw new HttpError(401);
        return json(method, API + path, body == null ? null : body.toString(), t);
    }
    static String json(String method, String url, String body, String bearer) throws Exception {
        HttpURLConnection h = (HttpURLConnection) new URL(url).openConnection();
        try {
            h.setRequestMethod(method);
            h.setConnectTimeout(10000);
            h.setReadTimeout(15000);
            h.setRequestProperty("Accept", "application/json");
            h.setRequestProperty("User-Agent", "D2N");
            if (bearer != null) h.setRequestProperty("Authorization", "Bearer " + bearer);
            if (body != null) {
                h.setDoOutput(true);
                h.setRequestProperty("Content-Type", "application/json");
                byte[] b = body.getBytes(StandardCharsets.UTF_8);
                h.setFixedLengthStreamingMode(b.length);
                try (OutputStream o = h.getOutputStream()) { o.write(b); }
            }
            int code = h.getResponseCode();
            if (code / 100 != 2) throw new HttpError(code);
            try (InputStream in = h.getInputStream()) { return new String(readAll(in), StandardCharsets.UTF_8); }
        } finally {
            h.disconnect();
        }
    }

    // ------------------------------------------------------------------ HTTP
    static final class HttpError extends Exception { final int code; HttpError(int code) { super("HTTP " + code); this.code = code; } }
    private static String get(String url, String bearer) throws Exception { return http("GET", url, null, bearer); }
    private static String post(String url, String form, String bearer) throws Exception { return http("POST", url, form, bearer); }
    private static String http(String method, String url, String form, String bearer) throws Exception {
        HttpURLConnection h = (HttpURLConnection) new URL(url).openConnection();
        try {
            h.setRequestMethod(method);
            h.setConnectTimeout(15000);
            h.setReadTimeout(20000);
            h.setRequestProperty("Accept", "application/json");
            h.setRequestProperty("User-Agent", "D2N");
            if (bearer != null) h.setRequestProperty("Authorization", "Bearer " + bearer);
            if (form != null) {
                h.setDoOutput(true);
                h.setRequestProperty("Content-Type", "application/x-www-form-urlencoded");
                byte[] b = form.getBytes(StandardCharsets.UTF_8);
                h.setFixedLengthStreamingMode(b.length);
                try (OutputStream o = h.getOutputStream()) { o.write(b); }
            }
            int code = h.getResponseCode();
            if (code / 100 != 2) throw new HttpError(code);
            try (InputStream in = h.getInputStream()) { return new String(readAll(in), StandardCharsets.UTF_8); }
        } finally {
            h.disconnect();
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
        String html = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width\"><title>Banana-DEN</title></head>"
                + "<body style=\"font-family:sans-serif;background:#111;color:#eee;text-align:center;padding-top:20%\"><h2>Banana-DEN</h2><p>"
                + text.replace("&", "&amp;").replace("<", "&lt;") + "</p></body></html>";
        byte[] body = html.getBytes(StandardCharsets.UTF_8);
        OutputStream o = s.getOutputStream();
        o.write(("HTTP/1.1 " + code + (code == 200 ? " OK" : " Not Found") + "\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " + body.length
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
