// libfwimport's JNI: dev.nxnative.android.MiiFirmware (static natives), the optional Mii heads import. Each call returns 0 on success, -1 with lastError() set.
//   static native int    keys(String prodKeysPath);                  // the player's own prod.keys, held in memory only (nximport_keys)
//   static native int    firmware(String firmwareZipOrDir, String outDir);   // the shared fonts into outDir, MiiModel into outDir/../miimodel (nximport_firmware_fonts)
//   static native String lastError();
#include <jni.h>
#include "nximport.h"

static const char *cstr(JNIEnv *env, jstring s) { return s ? (*env)->GetStringUTFChars(env, s, NULL) : NULL; }
static void cfree(JNIEnv *env, jstring s, const char *c) { if (s && c) (*env)->ReleaseStringUTFChars(env, s, c); }

JNIEXPORT jint JNICALL Java_dev_nxnative_android_MiiFirmware_keys(JNIEnv *env, jclass cls, jstring path) {
    (void)cls; const char *p = cstr(env, path); int rc = p ? nximport_keys(p) : -1; cfree(env, path, p); return rc;
}

JNIEXPORT jint JNICALL Java_dev_nxnative_android_MiiFirmware_firmware(JNIEnv *env, jclass cls, jstring src, jstring out) {
    (void)cls; const char *s = cstr(env, src), *o = cstr(env, out); int rc = s && o ? nximport_firmware_fonts(s, o) : -1;
    cfree(env, src, s); cfree(env, out, o); return rc;
}

JNIEXPORT jstring JNICALL Java_dev_nxnative_android_MiiFirmware_lastError(JNIEnv *env, jclass cls) {
    (void)cls; const char *e = nximport_last_error(); return (*env)->NewStringUTF(env, e ? e : "");
}
