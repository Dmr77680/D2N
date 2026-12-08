package dev.nxnative.android;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.widget.Toast;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * The optional Mii heads import. Mario Kart 8 Deluxe draws Mii heads from the console's MiiModel system data, which is firmware content the app does not carry
 * (the host mounts a blank stand-in instead: Mii bodies without heads). A player who wants the real heads gives his own console's prod.keys and firmware .zip
 * once; libfwimport (dm/fwimport, Peanuts Native's firmware reader) writes the MiiModel files into files/firmware/miimodel, which GameActivity passes as
 * DM_MII_MODEL. The keys are read into the native reader's memory for the import only: a picked file that is not on the phone's storage is copied into the
 * cache and removed at once, and no copy is kept. Offered when Mario Kart 8 Deluxe starts without the files (with "Don't show again") and in Settings > Advanced.
 */
final class MiiFirmware {
    private MiiFirmware() {}

    static final int PICK_KEYS = 7301, PICK_FIRMWARE = 7302;
    private static final String MK8D = "0100152000022000";
    private static final String PREF_NEVER = "mii_firmware_never";

    private static native int keys(String prodKeysPath);
    private static native int firmware(String firmwareZipOrDir, String outDir);
    private static native String lastError();

    private static boolean loaded, triedLoad;
    private static synchronized boolean load() {
        if (!triedLoad) { triedLoad = true; try { System.loadLibrary("fwimport"); loaded = true; } catch (UnsatisfiedLinkError e) { loaded = false; } }
        return loaded;
    }

    /** files/firmware/miimodel: where the import writes the MiiModel files (the reader puts them beside its fonts folder, files/firmware/fonts) */
    static File dir(Context c) { return new File(new File(c.getFilesDir(), "firmware"), "miimodel"); }
    private static File fontsDir(Context c) { return new File(new File(c.getFilesDir(), "firmware"), "fonts"); }

    /** Whether the imported files are there (the host needs six; ShapeHigh.dat is the last the reader writes into the folder it then renames into place) */
    static boolean present(Context c) { return new File(dir(c), "ShapeHigh.dat").isFile(); }

    /** The games that draw Mii heads from the Switch's MiiModel */
    static boolean wants(String titleId) { return MK8D.equalsIgnoreCase(titleId); }

    /**
     * Before such a game starts without the files: a message that offers the import. Returns false when there is nothing to ask (the game starts at once);
     * true when the message is shown, and then go runs for Later and Don't show again (Add opens the pickers and the game is started again afterwards)
     */
    static boolean prompt(MainActivity a, String titleId, Runnable go) {
        if (!wants(titleId) || present(a) || Prefs.of(a).getBoolean(PREF_NEVER, false)) return false;
        new PadFocus.Builder(a).setTitle(Tx.s(R.string.mii_title)).setMessage(Tx.s(R.string.mii_prompt_text))
                .setPositiveButton(Tx.s(R.string.mii_add), (d, w) -> start(a))
                .setNeutralButton(Tx.s(R.string.mii_never), (d, w) -> { Prefs.of(a).edit().putBoolean(PREF_NEVER, true).apply(); go.run(); })
                .setNegativeButton(Tx.s(R.string.mii_later), (d, w) -> go.run())
                .show();
        return true;
    }

    /** The import: first the prod.keys file, then the firmware .zip */
    static void start(Activity a) {
        if (!load()) { Toast.makeText(a, Tx.s(R.string.mii_unavailable), Toast.LENGTH_LONG).show(); return; }
        if (GameImport.haveKeys(a) && keys(GameImport.keysFile(a).getPath()) == 0) {   // the keys the NSP / XCI import kept: the firmware only
            Toast.makeText(a, Tx.s(R.string.mii_pick_firmware), Toast.LENGTH_LONG).show();
            a.startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), PICK_FIRMWARE);
            return;
        }
        Toast.makeText(a, Tx.s(R.string.mii_pick_keys), Toast.LENGTH_LONG).show();
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
        a.startActivityForResult(i, PICK_KEYS);
    }

    /** MainActivity.onActivityResult: true when the result was one of the import's pickers */
    static boolean activityResult(Activity a, int request, int result, Intent data) {
        if (request != PICK_KEYS && request != PICK_FIRMWARE) return false;
        Uri u = result == Activity.RESULT_OK && data != null ? data.getData() : null;
        if (u == null) return true;
        if (request == PICK_KEYS) pickedKeys(a, u);
        else pickedFirmware(a, u);
        return true;
    }

    private static void pickedKeys(Activity a, Uri u) {
        new Thread(() -> {
            File tmp = new File(a.getCacheDir(), "mii_import.keys");
            String err = null;
            try {
                String local = PathUtil.documentToPath(u);
                String path = local != null && new File(local).isFile() ? local : copy(a, u, tmp, 1L << 20).getPath();
                if (keys(path) != 0) err = lastError();
            } catch (IOException | RuntimeException e) { err = e.getMessage(); }
            finally { tmp.delete(); }   // the keys are not kept: only the reader's memory holds them, for this import
            String why = err;
            a.runOnUiThread(() -> {
                if (why != null) { error(a, Tx.s(R.string.mii_keys_bad, why)); return; }
                Toast.makeText(a, Tx.s(R.string.mii_pick_firmware), Toast.LENGTH_LONG).show();
                Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
                a.startActivityForResult(i, PICK_FIRMWARE);
            });
        }, "mii-keys").start();
    }

    private static void pickedFirmware(Activity a, Uri u) {
        Toast.makeText(a, Tx.s(R.string.mii_reading), Toast.LENGTH_LONG).show();
        new Thread(() -> {
            File tmp = new File(a.getCacheDir(), "mii_import_firmware.zip");
            String err = null;
            try {
                String local = PathUtil.documentToPath(u);
                String path = local != null && new File(local).exists() ? local : copy(a, u, tmp, 8L << 30).getPath();
                File out = fontsDir(a);
                if (!out.isDirectory() && !out.mkdirs()) throw new IOException("cannot create " + out.getName());
                if (firmware(path, out.getPath()) != 0) err = lastError();
                else if (!present(a)) err = Tx.s(R.string.mii_no_mii);
            } catch (IOException | RuntimeException e) { err = e.getMessage(); }
            finally { tmp.delete(); }
            String why = err;
            a.runOnUiThread(() -> {
                if (why != null) error(a, Tx.s(R.string.mii_failed, why));
                else new PadFocus.Builder(a).setTitle(Tx.s(R.string.mii_title)).setMessage(Tx.s(R.string.mii_done)).setPositiveButton(android.R.string.ok, null).show();
                if (a instanceof MainActivity) ((MainActivity) a).miiChanged();
            });
        }, "mii-firmware").start();
    }

    /** A picked file the reader cannot open by path (a cloud or Downloads provider): copied into the cache, at most max bytes */
    private static File copy(Activity a, Uri u, File to, long max) throws IOException {
        try (InputStream in = a.getContentResolver().openInputStream(u); OutputStream o = new FileOutputStream(to)) {
            if (in == null) throw new IOException("the picker gave no file");
            byte[] buf = new byte[1 << 20]; int n; long total = 0;
            while ((n = in.read(buf)) > 0) { o.write(buf, 0, n); total += n; if (total > max) throw new IOException("that file is too large"); }
        } catch (IOException e) { to.delete(); throw e; }
        return to;
    }

    private static void error(Activity a, String text) {
        new PadFocus.Builder(a).setTitle(Tx.s(R.string.mii_title)).setMessage(text).setPositiveButton(android.R.string.ok, null).show();
    }
}
