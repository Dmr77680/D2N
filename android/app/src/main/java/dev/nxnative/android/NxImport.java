package dev.nxnative.android;

/**
 * libfwimport's natives (dm/fwimport/fwimport_jni.c): Peanuts Native's importer (MIT), as Peanuts' dev.peanuts.importer.Native has them. Every int call returns 0
 * on success, -1 with lastError() set. Used by GameImport (an encrypted NSP / XCI made into a .nup with the player's own keys).
 */
final class NxImport {
    private NxImport() {}

    interface Progress { void on(String step, long done, long total); }   // called from the thread that called writeNup

    static native int keys(String prodKeysPath);
    static native String probe(String file);   // a JSON array of {title_id, app_id, kind (0 base, 1 update, 2 dlc), version, name, publisher, size, unpack, check}; null on failure
    static native int writeNup(String out, String[] inputs, String baseTitleId, long update, String[] without, Progress cb);   // update < 0: every update the inputs hold
    static native String lastError();
    static native void setThreads(int n);
    static native void cancel(boolean on);   // a running writeNup returns -1 within about a second

    private static boolean loaded, tried;
    static synchronized boolean load() {
        if (!tried) { tried = true; try { System.loadLibrary("fwimport"); loaded = true; } catch (UnsatisfiedLinkError e) { loaded = false; } }
        return loaded;
    }
}
