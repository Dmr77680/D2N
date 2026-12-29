package dev.nxnative.android;

import android.app.Activity;
import android.app.AlertDialog;
import android.graphics.drawable.GradientDrawable;
import android.text.InputType;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.util.HashMap;
import java.util.Map;

/** D2N: the friends panel (home's dock): the player's friend code, requests to accept or decline, friends playing / online / offline with their unread
 *  messages, a tap to chat (Chat.java, while messages are on), a long press to remove, and a friend code to add */
final class FriendsUi {
    private FriendsUi() {}

    static void show(Activity a) {
        if (!Rustendo.signedIn(a)) { Toast.makeText(a, Tx.s(R.string.d2n_friends_sign_in), Toast.LENGTH_LONG).show(); return; }
        int pad = Ui.dp(a, 20);
        LinearLayout list = new LinearLayout(a);
        list.setOrientation(LinearLayout.VERTICAL);
        list.setPadding(pad, Ui.dp(a, 8), pad, Ui.dp(a, 8));
        ScrollView scroll = new ScrollView(a);
        scroll.addView(list);
        AlertDialog d = new PadFocus.Builder(a).setTitle(Tx.s(R.string.d2n_friends)).setView(scroll)
                .setPositiveButton(Tx.s(R.string.d2n_refresh), null)
                .setNeutralButton(Tx.s(R.string.d2n_add_friend), null)
                .setNegativeButton(Tx.s(R.string.d2n_close), null).create();
        Runnable[] refresh = new Runnable[1];
        refresh[0] = () -> load(a, d, list, refresh[0]);
        d.setOnShowListener(x -> {
            d.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> refresh[0].run());
            d.getButton(AlertDialog.BUTTON_NEUTRAL).setOnClickListener(v -> askCode(a, refresh[0]));
            refresh[0].run();
        });
        d.show();
    }

    private static void message(Activity a, LinearLayout list, String text) {
        list.removeAllViews();
        list.addView(Ui.body(a, text));
    }

    private static void load(Activity a, AlertDialog d, LinearLayout list, Runnable refresh) {
        message(a, list, Tx.s(R.string.d2n_loading));
        new Thread(() -> {
            Friends.Lists l = null; int err = 0;
            Map<Long, Integer> unread = new HashMap<>();
            try {
                l = Friends.fetch(a);
                Chat.publishFriends(a, l.friends);
                unread = Chat.unread(a);
            } catch (Rustendo.HttpError e) { err = e.code; } catch (Exception e) { err = -1; }
            final Friends.Lists fl = l; final int fe = err; final Map<Long, Integer> fu = unread;
            a.runOnUiThread(() -> {
                if (!d.isShowing()) return;
                if (fl == null) { message(a, list, Tx.s(fe == 401 || fe == 403 ? R.string.d2n_friends_sign_in : R.string.d2n_friends_failed)); return; }
                list.removeAllViews();
                String code = Rustendo.friendCode(a);
                if (!code.isEmpty()) Ui.add(list, Ui.small(a, Tx.s(R.string.d2n_my_code, code)), 0);
                if (!fl.requests.isEmpty()) {
                    Ui.add(list, Ui.text(a, Tx.s(R.string.d2n_requests, fl.requests.size()), 14, R.color.bn_leaf, 700), 12);
                    for (Friends.Friend f : fl.requests) Ui.add(list, requestRow(a, f, refresh), 6);
                }
                int online = 0; for (Friends.Friend f : fl.friends) if (f.status > 0) online++;
                Ui.add(list, Ui.text(a, Tx.s(R.string.d2n_friends_count, online, fl.friends.size()), 14, R.color.bn_leaf, 700), 12);
                if (fl.friends.isEmpty()) Ui.add(list, Ui.small(a, Tx.s(R.string.d2n_no_friends)), 6);
                for (Friends.Friend f : fl.friends) Ui.add(list, friendRow(a, f, fu.getOrDefault(f.pid, 0), refresh), 6);
                if (!fl.sent.isEmpty()) {
                    Ui.add(list, Ui.text(a, Tx.s(R.string.d2n_sent, fl.sent.size()), 14, R.color.bn_text_2, 700), 12);
                    for (Friends.Friend f : fl.sent) Ui.add(list, Ui.small(a, f.name), 4);
                }
            });
        }, "d2n-friends").start();
    }

    private static View dot(Activity a, int status) {
        View v = new View(a);
        GradientDrawable g = new GradientDrawable();
        g.setShape(GradientDrawable.OVAL);
        g.setColor(status == 2 ? 0xFF2EF08A : status == 1 ? 0xFF29CDEA : 0xFF8A8A92);
        g.setStroke(Ui.dp(a, 2), Ui.col(a, R.color.bn_tint));
        v.setBackground(g);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(Ui.dp(a, 10), Ui.dp(a, 10));
        lp.gravity = Gravity.CENTER_VERTICAL;
        lp.setMarginEnd(Ui.dp(a, 10));
        v.setLayoutParams(lp);
        return v;
    }

    private static View friendRow(Activity a, Friends.Friend f, int unread, Runnable refresh) {
        LinearLayout row = Ui.row(a);
        row.setGravity(Gravity.CENTER_VERTICAL);
        int p = Ui.dp(a, 10);
        row.setPadding(p, p, p, p);
        row.setBackground(Ui.round(Ui.col(a, R.color.bn_tint), Ui.dp(a, 12), 0, 0));
        // The friend's Rustendo picture with the status dot at its corner
        android.widget.FrameLayout pic = new android.widget.FrameLayout(a);
        android.widget.ImageView img = new android.widget.ImageView(a);
        img.setImageResource(R.drawable.ic_friends);
        img.setBackground(Ui.round(Ui.col(a, R.color.bn_card), Ui.dp(a, 999), 0, 0));
        pic.addView(img, new android.widget.FrameLayout.LayoutParams(Ui.dp(a, 40), Ui.dp(a, 40)));
        Avatars.into(a, f, img);
        View dt = dot(a, f.status);
        android.widget.FrameLayout.LayoutParams dl = new android.widget.FrameLayout.LayoutParams(Ui.dp(a, 12), Ui.dp(a, 12), Gravity.END | Gravity.BOTTOM);
        dt.setLayoutParams(dl);
        pic.addView(dt);
        LinearLayout.LayoutParams pl = new LinearLayout.LayoutParams(Ui.dp(a, 40), Ui.dp(a, 40));
        pl.setMarginEnd(Ui.dp(a, 12));
        row.addView(pic, pl);
        LinearLayout col = new LinearLayout(a);
        col.setOrientation(LinearLayout.VERTICAL);
        col.addView(Ui.text(a, f.name, 15, R.color.bn_text, 600));
        String st = f.status == 2 ? (f.game.isEmpty() ? Tx.s(R.string.d2n_playing) : Tx.s(R.string.d2n_playing_game, f.game)) : Tx.s(f.status == 1 ? R.string.d2n_online : R.string.d2n_offline);
        col.addView(Ui.small(a, st));
        row.addView(col, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        if (unread > 0) {
            TextView b = Ui.text(a, String.valueOf(unread), 12, R.color.bn_on_banana, 700);
            b.setPadding(Ui.dp(a, 8), Ui.dp(a, 2), Ui.dp(a, 8), Ui.dp(a, 2));
            b.setBackground(Ui.round(Ui.col(a, R.color.bn_banana), Ui.dp(a, 999), 0, 0));
            row.addView(b);
        }
        row.setFocusable(true);
        row.setClickable(true);
        row.setContentDescription(f.name + ", " + st);
        if (Chat.ON) row.setOnClickListener(v -> Chat.open(a, f.pid, f.name, refresh));   // a tap opens the chat while messages are on (Chat.ON)
        row.setOnLongClickListener(v -> {
            new PadFocus.Builder(a).setTitle(f.name).setMessage(Tx.s(R.string.d2n_remove_ask, f.name))
                    .setPositiveButton(Tx.s(R.string.d2n_remove), (x, w) -> act(a, "remove", f.pid, refresh))
                    .setNegativeButton(Tx.s(R.string.d2n_close), null).show();
            return true;
        });
        return row;
    }

    private static View requestRow(Activity a, Friends.Friend f, Runnable refresh) {
        LinearLayout row = Ui.row(a);
        row.setGravity(Gravity.CENTER_VERTICAL);
        android.widget.ImageView img = new android.widget.ImageView(a);
        img.setImageResource(R.drawable.ic_friends);
        LinearLayout.LayoutParams il = new LinearLayout.LayoutParams(Ui.dp(a, 32), Ui.dp(a, 32)); il.setMarginEnd(Ui.dp(a, 10));
        row.addView(img, il);
        Avatars.into(a, f, img);
        row.addView(Ui.text(a, f.name, 15, R.color.bn_text, 600), new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        row.addView(Ui.button(a, Tx.s(R.string.d2n_accept), Ui.Kind.PRIMARY, v -> act(a, "accept", f.pid, refresh)), Ui.wrap());
        LinearLayout.LayoutParams lp = Ui.wrap(); lp.setMarginStart(Ui.dp(a, 6));
        row.addView(Ui.button(a, Tx.s(R.string.d2n_decline), Ui.Kind.TONAL, v -> act(a, "decline", f.pid, refresh)), lp);
        return row;
    }

    private static void act(Activity a, String verb, long pid, Runnable refresh) {
        new Thread(() -> {
            boolean ok;
            try { Friends.act(a, verb, pid); ok = true; } catch (Exception e) { ok = false; }
            final boolean fok = ok;
            a.runOnUiThread(() -> { if (!fok) Toast.makeText(a, Tx.s(R.string.d2n_friends_failed), Toast.LENGTH_LONG).show(); refresh.run(); });
        }).start();
    }

    private static void askCode(Activity a, Runnable refresh) {
        EditText in = new EditText(a);
        in.setHint("SW-1234-5678-9012");
        in.setSingleLine();
        in.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_CHARACTERS);
        LinearLayout box = new LinearLayout(a);
        int p = Ui.dp(a, 24);
        box.setPadding(p, Ui.dp(a, 8), p, 0);
        box.addView(in, Ui.fill());
        new PadFocus.Builder(a).setTitle(Tx.s(R.string.d2n_add_friend)).setMessage(Tx.s(R.string.d2n_add_friend_help)).setView(box)
                .setPositiveButton(Tx.s(R.string.d2n_send_request), (x, w) -> {
                    String code = in.getText().toString().trim();
                    if (code.isEmpty()) return;
                    new Thread(() -> {
                        Integer r;
                        try { r = Friends.add(a, code); } catch (Exception e) { r = -1; }
                        final Integer fr = r;
                        a.runOnUiThread(() -> {
                            int msg = fr == null ? R.string.d2n_request_sent : fr == 404 ? R.string.d2n_code_unknown : fr == 400 ? R.string.d2n_code_own : fr == 409 ? R.string.d2n_list_full : R.string.d2n_friends_failed;
                            Toast.makeText(a, Tx.s(msg), Toast.LENGTH_LONG).show();
                            refresh.run();
                        });
                    }).start();
                })
                .setNegativeButton(Tx.s(R.string.d2n_close), null).show();
    }
}
