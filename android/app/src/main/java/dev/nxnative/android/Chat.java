package dev.nxnative.android;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.SharedPreferences;
import android.os.Handler;
import android.os.Looper;
import android.text.InputType;
import android.view.Gravity;
import android.view.ViewGroup;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.security.SecureRandom;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** D2N: private messages between friends, on DEN's chat server (the same as DEN's, so D2N and DEN players talk to each other). The phone identifies itself with
 *  its account's player id and a random secret made once and kept on the phone ("pid.secret" as a bearer); the server only lets friends write to each other (the
 *  list this phone publishes). Endpoints: POST /v1/friends, GET /v1/unread, GET /v1/messages?with=&after=, POST /v1/send, POST /v1/read.
 *  Off since the move to Rustendo (ON): the chat server proves a player id with a Nextendo sign-in (X-Nextendo-Token), and Nextendo closed; Rustendo's player ids
 *  are another numbering, so they could meet a number a Nextendo player already holds there. It comes back once the chat server checks a Rustendo sign-in */
final class Chat {
    private Chat() {}

    /** Messages on or off (see above): off, nothing is sent to the chat server and no chat opens */
    static final boolean ON = false;

    private static final String BASE = "https://2-29-6-216.sslip.io";
    private static final Handler UI = new Handler(Looper.getMainLooper());

    static final class Reply { final int code; final JSONObject json; Reply(int code, JSONObject json) { this.code = code; this.json = json; } }

    private static String credential(Context c) {
        long pid = Rustendo.pid(c);
        if (pid <= 0) return "";
        SharedPreferences p = c.getApplicationContext().getSharedPreferences("d2n_chat", Context.MODE_PRIVATE);
        String secret = p.getString("secret", null);
        if (secret == null || secret.length() < 32) {
            byte[] b = new byte[32];
            new SecureRandom().nextBytes(b);
            StringBuilder sb = new StringBuilder();
            for (byte x : b) sb.append(String.format("%02x", x));
            secret = sb.toString();
            p.edit().putString("secret", secret).apply();
        }
        return pid + "." + secret;
    }

    /** One call (blocking); code 0 when the server could not be reached, 401 when signed out */
    static Reply request(Context c, String method, String path, JSONObject body) {
        if (!ON) return new Reply(0, null);
        Reply r = request(c, method, path, body, null);
        // 401: this player's number is already held by another device (DEN, or D2N on another phone). With Nextendo the sign-in proved the number once
        // (X-Nextendo-Token); the chat server has no such check for Rustendo yet, so no token of the player's is sent to it
        return r;
    }
    private static Reply request(Context c, String method, String path, JSONObject body, String nextendoToken) {
        String token = credential(c);
        if (token.isEmpty()) return new Reply(401, null);
        HttpURLConnection h = null;
        try {
            h = (HttpURLConnection) new URL(BASE + path).openConnection();
            h.setRequestMethod(method);
            h.setConnectTimeout(8000);
            h.setReadTimeout(8000);
            h.setRequestProperty("Authorization", "Bearer " + token);
            if (nextendoToken != null) h.setRequestProperty("X-Nextendo-Token", nextendoToken);
            h.setRequestProperty("Accept", "application/json");
            if (body != null) {
                h.setDoOutput(true);
                h.setRequestProperty("Content-Type", "application/json");
                try (OutputStream o = h.getOutputStream()) { o.write(body.toString().getBytes(StandardCharsets.UTF_8)); }
            }
            int code = h.getResponseCode();
            InputStream in = code / 100 == 2 ? h.getInputStream() : h.getErrorStream();
            String text = in == null ? "" : new String(in.readAllBytes(), StandardCharsets.UTF_8);
            JSONObject j = null;
            try { j = new JSONObject(text); } catch (Exception ignored) {}
            return new Reply(code, j);
        } catch (Exception e) {
            return new Reply(0, null);
        } finally {
            if (h != null) h.disconnect();
        }
    }

    /** Tells the chat server who this player's friends are (blocking) */
    static void publishFriends(Context c, List<Friends.Friend> friends) {
        if (!ON) return;
        try {
            JSONArray a = new JSONArray();
            for (Friends.Friend f : friends) a.put(f.pid);
            request(c, "POST", "/v1/friends", new JSONObject().put("friends", a));
        } catch (Exception ignored) {}
    }

    /** Unread messages by friend (blocking) */
    static Map<Long, Integer> unread(Context c) {
        Map<Long, Integer> out = new HashMap<>();
        Reply r = request(c, "GET", "/v1/unread", null);
        JSONArray a = r.json == null ? null : r.json.optJSONArray("unread");
        if (a != null) for (int i = 0; i < a.length(); i++) { JSONObject e = a.optJSONObject(i); if (e != null) out.put(e.optLong("pid"), e.optInt("count")); }
        return out;
    }

    /** The conversation with one friend: messages every 3 s while it is open, a box to write in */
    /** The friend whose chat window is open (0: none): ChatNotify leaves that friend's messages to the window */
    static volatile long openPid;

    static void open(Activity a, long pid, String name, Runnable onClose) {
        if (!ON) return;
        openPid = pid;
        ChatNotify.cancel(a, pid);
        int pad = Ui.dp(a, 16);
        LinearLayout col = new LinearLayout(a);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setPadding(pad, Ui.dp(a, 8), pad, 0);
        LinearLayout list = new LinearLayout(a);
        list.setOrientation(LinearLayout.VERTICAL);
        ScrollView scroll = new ScrollView(a);
        scroll.addView(list);
        TextView status = Ui.small(a, Tx.s(R.string.d2n_chat_loading));
        col.addView(status);
        // The messages take about a third of the screen's height, so the box to write in stays visible in landscape (a handheld's 1080p screen is ~430 dp tall)
        int screenDp = (int) (a.getResources().getDisplayMetrics().heightPixels / a.getResources().getDisplayMetrics().density);
        col.addView(scroll, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, Ui.dp(a, Math.max(90, Math.min(280, screenDp * 30 / 100)))));
        LinearLayout input = Ui.row(a);
        input.setGravity(Gravity.CENTER_VERTICAL);
        EditText box = new EditText(a);
        box.setHint(Tx.s(R.string.d2n_chat_hint));
        box.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_SENTENCES);
        box.setSingleLine();
        box.setImeOptions(android.view.inputmethod.EditorInfo.IME_ACTION_SEND);
        input.addView(box, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        col.addView(input, Ui.fill());

        final long[] last = {0};
        final boolean[] alive = {true}, busy = {false};
        final java.util.Set<Long> shownIds = new java.util.HashSet<>();   // the messages this window already shows (a sent one at once: the poll brings it again with its ID)
        Runnable[] poll = new Runnable[1];
        poll[0] = () -> {
            if (!alive[0] || busy[0]) return;
            busy[0] = true;
            new Thread(() -> {
                Reply r = request(a, "GET", "/v1/messages?with=" + pid + "&after=" + last[0], null);
                a.runOnUiThread(() -> {
                    busy[0] = false;
                    if (!alive[0]) return;
                    JSONArray m = r.json == null ? null : r.json.optJSONArray("messages");
                    if (r.code != 200 || m == null) { status.setText(Tx.s(R.string.d2n_chat_error_code, r.code)); }
                    else {
                        status.setText("");
                        long newest = last[0];
                        for (int i = 0; i < m.length(); i++) {
                            JSONObject e = m.optJSONObject(i);
                            if (e == null || e.optLong("id") <= last[0]) continue;
                            newest = Math.max(newest, e.optLong("id"));
                            if (!shownIds.add(e.optLong("id"))) continue;   // already shown (sent from this window)
                            bubble(a, list, e.optString("text"), e.optBoolean("from_me"));
                        }
                        if (newest > last[0]) {
                            last[0] = newest;
                            final long upTo = newest;
                            scroll.post(() -> scroll.fullScroll(ScrollView.FOCUS_DOWN));
                            new Thread(() -> { try { request(a, "POST", "/v1/read", new JSONObject().put("with", pid).put("up_to", upTo)); } catch (Exception ignored) {} }).start();
                        }
                        if (list.getChildCount() == 0) status.setText(Tx.s(R.string.d2n_chat_empty));
                    }
                    UI.postDelayed(poll[0], 3000);
                });
            }, "d2n-chat").start();
        };

        Runnable send = () -> {
            String text = box.getText().toString().trim();
            if (text.isEmpty()) return;
            box.setText("");
            status.setText(Tx.s(R.string.d2n_chat_sending));
            new Thread(() -> {
                Reply r;
                try { r = request(a, "POST", "/v1/send", new JSONObject().put("to", pid).put("text", text)); } catch (Exception e) { r = new Reply(0, null); }
                final int code = r.code;
                final long id = r.json == null ? 0 : r.json.optLong("id");
                a.runOnUiThread(() -> {
                    status.setText(code / 100 == 2 ? "" : Tx.s(R.string.d2n_chat_error_code, code));
                    if (code / 100 == 2 && (id <= 0 || shownIds.add(id))) bubble(a, list, text, true);   // shown at once, unless the poll already brought it
                    scroll.post(() -> scroll.fullScroll(ScrollView.FOCUS_DOWN));
                });
            }).start();
        };
        LinearLayout.LayoutParams sl = Ui.wrap(); sl.setMarginStart(Ui.dp(a, 6));
        input.addView(Ui.button(a, Tx.s(R.string.d2n_chat_send), Ui.Kind.PRIMARY, v -> send.run()), sl);
        // Send on the keyboard's Send key only once: an Enter key gives a down and an up event (two sends, the duplicate messages)
        box.setOnEditorActionListener((v, id, e) -> {
            if (e != null && e.getAction() != android.view.KeyEvent.ACTION_DOWN) return true;
            send.run();
            return true;
        });
        AlertDialog d = new PadFocus.Builder(a).setTitle(name).setView(col)
                .setNegativeButton(Tx.s(R.string.d2n_close), null).create();
        d.setOnDismissListener(x -> { alive[0] = false; if (openPid == pid) openPid = 0; UI.removeCallbacks(poll[0]); if (onClose != null) onClose.run(); });
        if (d.getWindow() != null) d.getWindow().setSoftInputMode(android.view.WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
        d.show();
        poll[0].run();
    }

    private static void bubble(Context c, LinearLayout list, String text, boolean mine) {
        TextView t = Ui.text(c, text, 15, mine ? R.color.bn_on_banana : R.color.bn_text, 400);
        int p = Ui.dp(c, 10);
        t.setPadding(p, Ui.dp(c, 6), p, Ui.dp(c, 6));
        t.setBackground(Ui.round(Ui.col(c, mine ? R.color.bn_banana : R.color.bn_tint), Ui.dp(c, 14), 0, 0));
        LinearLayout.LayoutParams lp = Ui.wrap();
        lp.gravity = mine ? Gravity.END : Gravity.START;
        lp.topMargin = Ui.dp(c, 4);
        t.setMaxWidth(Ui.dp(c, 260));
        list.addView(t, lp);
    }
}
