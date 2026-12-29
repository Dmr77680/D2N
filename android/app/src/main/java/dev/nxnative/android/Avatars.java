package dev.nxnative.android;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Outline;
import android.os.Handler;
import android.os.Looper;
import android.util.LruCache;
import android.view.View;
import android.view.ViewOutlineProvider;
import android.widget.ImageView;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.security.MessageDigest;

/** D2N: Rustendo profile pictures, as the website draws them: GET <server>/icons/avatar/256/<token>, a 256x256 JPEG, no token needed, where the token is
 *  the base64url of {"b": background, "f": frame, "i": icon, "n": username} from the friend's avatar (Friends.java; the account service's own avatar_token).
 *  Kept in memory and in the app's cache folder under a hash of the token (no name on disk), fetched again after a day; one at a time */
final class Avatars {
    private Avatars() {}

    private static final LruCache<String, Bitmap> MEM = new LruCache<>(64);
    private static final Handler UI = new Handler(Looper.getMainLooper());
    private static final java.util.concurrent.ExecutorService ONE = java.util.concurrent.Executors.newSingleThreadExecutor();

    /** Shows the friend's picture in v (a circle); keeps v's placeholder when there is none */
    static void into(Context c, Friends.Friend f, ImageView v) {
        String token = f.avatar;
        v.setClipToOutline(true);
        v.setOutlineProvider(new ViewOutlineProvider() { @Override public void getOutline(View view, Outline o) { o.setOval(0, 0, view.getWidth(), view.getHeight()); } });
        v.setScaleType(ImageView.ScaleType.CENTER_CROP);
        v.setTag(token);
        if (token.isEmpty()) return;
        Bitmap b = MEM.get(token);
        if (b != null) { v.setImageBitmap(b); return; }
        Context app = c.getApplicationContext();
        ONE.execute(() -> {
            Bitmap got = load(app, token);
            if (got == null) return;
            MEM.put(token, got);
            UI.post(() -> { if (token.equals(v.getTag())) v.setImageBitmap(got); });
        });
    }

    private static Bitmap load(Context c, String token) {
        File dir = new File(c.getCacheDir(), "rustendo-avatars");
        dir.mkdirs();
        File f = new File(dir, hash(token) + ".jpg");
        if (f.isFile() && System.currentTimeMillis() - f.lastModified() < 86400000L) {
            Bitmap b = BitmapFactory.decodeFile(f.getPath());
            if (b != null) return b;
        }
        HttpURLConnection h = null;
        try {
            h = (HttpURLConnection) new URL(Rustendo.server(c) + "/icons/avatar/256/" + token).openConnection();
            h.setConnectTimeout(8000);
            h.setReadTimeout(10000);
            h.setRequestProperty("User-Agent", "D2N");
            if (h.getResponseCode() != 200) return f.isFile() ? BitmapFactory.decodeFile(f.getPath()) : null;
            byte[] data;
            try (InputStream in = h.getInputStream()) { data = in.readNBytes(2 << 20); }
            Bitmap b = BitmapFactory.decodeByteArray(data, 0, data.length);
            if (b == null) return null;
            try (FileOutputStream o = new FileOutputStream(f)) { o.write(data); }
            return b;
        } catch (Exception e) {
            return f.isFile() ? BitmapFactory.decodeFile(f.getPath()) : null;
        } finally {
            if (h != null) h.disconnect();
        }
    }

    private static String hash(String token) {
        try {
            byte[] d = MessageDigest.getInstance("SHA-256").digest(("d2n-avatar-" + token).getBytes());
            StringBuilder s = new StringBuilder();
            for (int i = 0; i < 12; i++) s.append(String.format("%02x", d[i]));
            return s.toString();
        } catch (Exception e) { return Integer.toHexString(token.hashCode()); }
    }
}
