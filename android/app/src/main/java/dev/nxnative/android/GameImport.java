package dev.nxnative.android;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.view.WindowManager;
import android.widget.Toast;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * An encrypted NSP or an XCI (also .nsz / .xcz) made into a .nup with the player's own keys, then added as every .nup (MainActivity.addImported): the first of
 * the two ways D2N reads such dumps (the direct way, which reads them where they are, comes later). As Peanuts Native's import step: libfwimport (dm/fwimport,
 * Peanuts' importer, MIT) writes the base, its update and its DLC found beside it in the same folder into one .nup next to the picked file (in the app's own
 * storage when that folder cannot be written to).
 *
 * The keys: the player's prod.keys, picked once and kept in the app's private storage (files/keys/prod.keys), so a later import (and the direct way, which needs
 * them at every start) does not ask again; the player agrees to it in the message. Settings can forget them (forgetKeys). They are never logged.
 */
final class GameImport {
    private GameImport() {}

    static final int PICK_KEYS = 7311;
    private static File pending;

    static File keysFile(Context c) { return new File(new File(c.getFilesDir(), "keys"), "prod.keys"); }
    static boolean haveKeys(Context c) { File k = keysFile(c); return k.isFile() && k.length() > 0; }
    static void forgetKeys(Context c) { keysFile(c).delete(); }

    private static String ext(File f) { String n = f.getName().toLowerCase(Locale.ROOT); int i = n.lastIndexOf('.'); return i < 0 ? "" : n.substring(i); }

    /** A file only the import reads: an XCI, or a compressed NSP / XCI (an encrypted NSP is told by the plain NSP reader's refusal, MainActivity.added) */
    static boolean only(File f) { String e = ext(f); return !f.isDirectory() && (e.equals(".xci") || e.equals(".nsz") || e.equals(".xcz")); }
    private static boolean dumpFile(File f) { String e = ext(f); return f.isFile() && (e.equals(".nsp") || e.equals(".xci") || e.equals(".nsz") || e.equals(".xcz")); }

    /** The offer: what the conversion does, what it keeps, then the keys (once) and the conversion */
    static void offer(MainActivity a, File game) {
        String text = Tx.s(R.string.imp_offer_text, game.getName()) + (haveKeys(a) ? "" : "\n\n" + Tx.s(R.string.imp_keys_kept));
        new PadFocus.Builder(a).setTitle(Tx.s(R.string.imp_title)).setMessage(text)
                .setPositiveButton(Tx.s(R.string.imp_convert), (d, w) -> {
                    if (!NxImport.load()) { Toast.makeText(a, Tx.s(R.string.mii_unavailable), Toast.LENGTH_LONG).show(); return; }
                    if (haveKeys(a)) { convert(a, game); return; }
                    pending = game;
                    Toast.makeText(a, Tx.s(R.string.mii_pick_keys), Toast.LENGTH_LONG).show();
                    a.startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), PICK_KEYS);
                })
                .setNegativeButton(Tx.s(R.string.common_cancel), null).show();
    }

    /** MainActivity.onActivityResult: true when it was the keys picker */
    static boolean activityResult(MainActivity a, int request, int result, Intent data) {
        if (request != PICK_KEYS) return false;
        Uri u = result == Activity.RESULT_OK && data != null ? data.getData() : null;
        File game = pending; pending = null;
        if (u == null || game == null) return true;
        new Thread(() -> {
            String err = null;
            File k = keysFile(a), tmp = new File(k.getPath() + ".tmp");
            try {
                File dir = k.getParentFile();
                if (dir != null && !dir.isDirectory() && !dir.mkdirs()) throw new IOException("cannot make the keys folder");
                try (InputStream in = a.getContentResolver().openInputStream(u); OutputStream o = new FileOutputStream(tmp)) {
                    if (in == null) throw new IOException("the picker gave no file");
                    byte[] b = new byte[64 << 10]; int n; long total = 0;
                    while ((n = in.read(b)) > 0) { o.write(b, 0, n); total += n; if (total > (1 << 20)) throw new IOException("that file is too large for a prod.keys"); }
                }
                if (NxImport.keys(tmp.getPath()) != 0) throw new IOException(NxImport.lastError());
                if (!tmp.renameTo(k)) throw new IOException("cannot keep the keys file");
            } catch (IOException | RuntimeException e) { err = e.getMessage(); }
            finally { tmp.delete(); }
            String why = err;
            a.runOnUiThread(() -> {
                if (why != null) { error(a, Tx.s(R.string.mii_keys_bad, why)); return; }
                convert(a, game);
            });
        }, "nx-import-keys").start();
        return true;
    }

    /** The conversion: the game's base, update and DLC (the picked file and the dumps beside it of the same game) into one .nup, with a progress message */
    private static void convert(MainActivity a, File picked) {
        android.widget.TextView msg = new android.widget.TextView(a);
        int pad = (int) (20 * a.getResources().getDisplayMetrics().density);
        msg.setPadding(pad, pad / 2, pad, 0);
        msg.setText(Tx.s(R.string.imp_reading));
        android.app.AlertDialog dlg = new PadFocus.Builder(a).setTitle(Tx.s(R.string.imp_title)).setView(msg).setCancelable(false)
                .setNegativeButton(Tx.s(R.string.common_cancel), (d, w) -> NxImport.cancel(true)).show();
        a.getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        new Thread(() -> {
            String err = null; File out = null; File game = picked;
            try {
                NxImport.cancel(false);
                if (NxImport.keys(keysFile(a).getPath()) != 0) throw new IOException(Tx.s(R.string.mii_keys_bad, NxImport.lastError()));
                // The picked file may be the game's, its update's or a DLC's (a picked folder's first encrypted NSP): every dump in its folder is read, the game is
                // the one that holds a base (kind 0) of the picked file's application, and its update and DLC are the dumps of that same application
                JSONArray mine = new JSONArray(orFail(NxImport.probe(game.getPath()), game));
                String app = null;
                for (int i = 0; i < mine.length(); i++) { String x = mine.getJSONObject(i).optString("app_id"); if (!x.isEmpty()) { app = x; break; } }
                if (app == null) throw new IOException(Tx.s(R.string.imp_no_game));
                File dir = game.getParentFile();
                List<File> files = new ArrayList<>(); files.add(game);
                File[] kids = dir == null ? null : dir.listFiles();
                if (kids != null) for (File f : kids) if (!f.equals(game) && dumpFile(f)) files.add(f);
                List<String> in = new ArrayList<>(); long size = 0; String base = null; File baseFile = null;
                for (File f : files) {
                    String p = f == game ? mine.toString() : NxImport.probe(f.getPath());
                    if (p == null) continue;
                    JSONArray ts = new JSONArray(p); boolean same = false;
                    for (int i = 0; i < ts.length(); i++) {
                        JSONObject t = ts.getJSONObject(i);
                        if (!app.equalsIgnoreCase(t.optString("app_id"))) continue;
                        same = true;
                        if (t.optInt("kind") == 0 && base == null) { base = t.optString("title_id"); baseFile = f; }
                    }
                    if (same) { in.add(f.getPath()); size += sizeOf(ts); }
                }
                if (base == null) throw new IOException(Tx.s(R.string.imp_no_base));
                game = baseFile;   // the .nup is named after the game's own file
                String name = game.getName(); int dot = name.lastIndexOf('.'); if (dot > 0) name = name.substring(0, dot);
                File where = dir != null && dir.canWrite() ? dir : a.getExternalFilesDir("imports");
                if (where == null) throw new IOException("no folder to write the .nup into");
                out = new File(where, name + ".nup");
                if (where.getUsableSpace() < size + (256L << 20)) throw new IOException(Tx.s(R.string.imp_no_room, gb(size + (256L << 20)), gb(where.getUsableSpace())));
                final int nfiles = in.size(); final long total = size;
                a.runOnUiThread(() -> msg.setText(Tx.s(R.string.imp_converting, nfiles, gb(total))));
                final long[] last = {0};
                int rc = NxImport.writeNup(out.getPath(), in.toArray(new String[0]), base, -1, new String[0], (step, done, all) -> {
                    long now = System.currentTimeMillis();
                    if (now - last[0] < 500 || all <= 0) return;
                    last[0] = now; int pct = (int) (done * 100 / all);
                    a.runOnUiThread(() -> msg.setText(Tx.s(R.string.imp_progress, pct, gb(done), gb(all))));
                });
                if (rc != 0) throw new IOException(NxImport.lastError());
                android.util.Log.i("nxnative", "import: " + nfiles + " dump file(s) of " + base + " made into " + out.getName());
            } catch (Exception e) { err = e.getMessage() != null ? e.getMessage() : e.getClass().getSimpleName(); }
            String why = err; File nup = out;
            a.runOnUiThread(() -> {
                a.getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                try { dlg.dismiss(); } catch (RuntimeException ignored) {}
                if (why != null) { error(a, Tx.s(R.string.imp_failed, why)); return; }
                Toast.makeText(a, Tx.s(R.string.imp_done, nup.getName()), Toast.LENGTH_LONG).show();
                a.addImported(nup);
            });
        }, "nx-import").start();
    }

    private static String orFail(String json, File f) throws IOException {
        if (json == null) throw new IOException(f.getName() + ": " + NxImport.lastError());
        return json;
    }
    private static long sizeOf(JSONArray ts) { long s = 0; for (int i = 0; i < ts.length(); i++) s += ts.optJSONObject(i) == null ? 0 : ts.optJSONObject(i).optLong("size"); return s; }
    private static String gb(long b) { return String.format(Locale.ROOT, "%.1f", b / 1073741824.0); }

    private static void error(Activity a, String text) {
        new PadFocus.Builder(a).setTitle(Tx.s(R.string.imp_title)).setMessage(text).setPositiveButton(android.R.string.ok, null).show();
    }
}
