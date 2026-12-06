// Mario Kart World scene size gate (android/mkw_size.c): no graphics size leaves the game's own; a smaller one is written into w8, w10 and x11 (the store's value); a size at or
// above the game's pick on either side keeps the game's; registers that do not belong together (x11 != w8 | w10 << 32) are left alone; another main build does nothing. Every
// build case runs in its own process (the build is checked once).
#include "../android/mkw_size.c"
#include <assert.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

static module_t test_modules[2];
module_t *g_mod = test_modules;
int g_nmod;
static void (*callbacks[OBS_MAX])(uint64_t *, int);
void gate_obs_set(int id, void (*fn)(uint64_t *, int)) { assert(id > 0 && id < OBS_MAX); callbacks[id] = fn; }
static int g_w, g_h;
void dm_graphics_size(int *w, int *h) { *w = g_w; *h = g_h; }

static void setup(const char *build) {
    g_nmod = 2;
    strcpy(g_mod[0].name, "main"); strcpy(g_mod[0].build_id, build);
    strcpy(g_mod[1].name, "subsdk0"); strcpy(g_mod[1].build_id, "746302f49f095cfca3d2188423c2bd77");
}

// One call of the gate with the game's size gw x gh in w8, w10 and x11 (as main+0x47199c leaves them): the three registers after it
static void run(uint64_t gw, uint64_t gh, uint64_t x11, uint64_t *w8, uint64_t *w10, uint64_t *o11) {
    uint64_t r[100];
    memset(r, 0, sizeof r);
    r[8] = gw; r[10] = gh; r[11] = x11;
    callbacks[OBS_MKW_SIZE](r, 0);
    *w8 = r[8]; *w10 = r[10]; *o11 = r[11];
}
#define PACK(w, h) ((uint64_t)(w) | (uint64_t)(h) << 32)

static void cases(void) {
    uint64_t a, b, c;
    setup(MKW_MAIN_BUILD);
    g_w = g_h = 0; run(1280, 720, PACK(1280, 720), &a, &b, &c); assert(a == 1280 && b == 720 && c == PACK(1280, 720));   // no graphics size: the game's own
    g_w = 960; g_h = 540; run(1280, 720, PACK(1280, 720), &a, &b, &c); assert(a == 960 && b == 540 && c == PACK(960, 540));   // 540p below handheld scale 2's 1280x720
    run(1920, 1080, PACK(1920, 1080), &a, &b, &c); assert(a == 960 && b == 540 && c == PACK(960, 540));   // below handheld scale 0's too
    run(2048, 1152, PACK(2048, 1152), &a, &b, &c); assert(a == 960 && b == 540 && c == PACK(960, 540));   // and console scale 1's
    g_w = 2560; g_h = 1440; run(2048, 1152, PACK(2048, 1152), &a, &b, &c); assert(a == 2048 && b == 1152 && c == PACK(2048, 1152));   // above the game's pick: kept
    g_w = 1280; g_h = 720; run(1280, 720, PACK(1280, 720), &a, &b, &c); assert(a == 1280 && b == 720 && c == PACK(1280, 720));   // equal: kept
    g_w = 960; g_h = 1200; run(1280, 720, PACK(1280, 720), &a, &b, &c); assert(a == 1280 && b == 720 && c == PACK(1280, 720));   // smaller on one side only: kept
    g_w = 960; g_h = 540; run(1280, 720, PACK(1280, 721), &a, &b, &c); assert(a == 1280 && b == 720 && c == PACK(1280, 721));   // x11 not w8 | w10 << 32: left alone
    run(0x100000500ull, 720, PACK(1280, 720), &a, &b, &c); assert(a == 0x100000500ull && b == 720 && c == PACK(1280, 720));   // a width over 16 bits: left alone
}

// The display manager (x19) with its mode table: the gate reads it (the log) and never writes the mode entry's size (+0x44), whatever the graphics size (1.0.12 did, and the
// Retroid Pocket 5 restarted); only the registers change, as without the table
static void entry(void) {
    setup(MKW_MAIN_BUILD);
    static _Alignas(16) unsigned char dm[0x400];
    memset(dm, 0, sizeof dm);
    dm[M_INDEX] = 1;
    uint64_t e1 = (uintptr_t)dm + T_TABLE + T_STRIDE, pick = PACK(1280, 720), v;
    memcpy((void *)(uintptr_t)(e1 + E_FIXED), &pick, 8);
    unsigned char before[sizeof dm]; memcpy(before, dm, sizeof dm);
    uint64_t r[100];
    memset(r, 0, sizeof r);
    r[8] = 1280; r[10] = 720; r[11] = pick; r[19] = (uintptr_t)dm;
    g_w = 960; g_h = 540;
    callbacks[OBS_MKW_SIZE](r, 0);
    memcpy(&v, (void *)(uintptr_t)(e1 + E_FIXED), 8);
    assert(r[11] == PACK(960, 540) && v == pick && !memcmp(before, dm, sizeof dm));   // the object untouched
    g_w = g_h = 0;
    r[8] = 1280; r[10] = 720; r[11] = pick;
    callbacks[OBS_MKW_SIZE](r, 0);
    assert(r[11] == pick && !memcmp(before, dm, sizeof dm));   // no graphics size: nothing written anywhere
}

static void other_build(void) {
    uint64_t a, b, c;
    setup("00000000000000000000000000000000");
    g_w = 960; g_h = 540; run(1280, 720, PACK(1280, 720), &a, &b, &c); assert(a == 1280 && b == 720 && c == PACK(1280, 720));
}

// The config table gate (main+0xb879f0's table at +0x2d8): the defaults the game would store (Middle 3840x2160 / 2560x1440, Low 1920x1080 / 1920x1080, each split alike)
static _Alignas(16) unsigned char g_cfg[0x400];
static void cfg_fill(void) {
    memset(g_cfg, 0xee, sizeof g_cfg);
    for (int t = 0; t < 2; t++)
        for (int s = 0; s < 3; s++) {
            uint64_t screen = t ? PACK(1920, 1080) : PACK(3840, 2160), scene = t ? PACK(1920, 1080) : PACK(2560, 1440);
            memcpy(g_cfg + C_TABLE + t * C_TIER + s * C_SPLIT, &screen, 8);
            memcpy(g_cfg + C_TABLE + t * C_TIER + s * C_SPLIT + C_SCENE, &scene, 8);
        }
}
static uint64_t cfg_at(int t, int s, int scene) { uint64_t v; memcpy(&v, g_cfg + C_TABLE + t * C_TIER + s * C_SPLIT + (scene ? C_SCENE : 0), 8); return v; }
static void cfg_run(void) { uint64_t r[100]; memset(r, 0, sizeof r); r[19] = (uintptr_t)g_cfg; callbacks[OBS_MKW_GFXCFG](r, 0); }

static void cfg_cases(void) {
    setup(MKW_MAIN_BUILD);
    unsigned char before[sizeof g_cfg];
    unsetenv("DM_MKW_SCENE_PCT"); cfg_fill(); memcpy(before, g_cfg, sizeof g_cfg); cfg_run(); assert(!memcmp(before, g_cfg, sizeof g_cfg));   // unset: read only
    setenv("DM_MKW_SCENE_PCT", "100", 1); cfg_run(); assert(!memcmp(before, g_cfg, sizeof g_cfg));
    setenv("DM_MKW_SCENE_PCT", "30", 1); cfg_run(); assert(!memcmp(before, g_cfg, sizeof g_cfg));    // out of range: the game's own
    setenv("DM_MKW_SCENE_PCT", "abc", 1); cfg_run(); assert(!memcmp(before, g_cfg, sizeof g_cfg));
    setenv("DM_MKW_SCENE_PCT", "75", 1); cfg_run();
    for (int s = 0; s < 3; s++) {
        assert(cfg_at(1, s, 1) == PACK(1440, 810) && cfg_at(0, s, 1) == PACK(1920, 1080));   // the scenes: handheld 1440x810 (960x540 at 2/3), console 1920x1080
        assert(cfg_at(1, s, 0) == PACK(1920, 1080) && cfg_at(0, s, 0) == PACK(3840, 2160));   // the screens untouched
    }
    for (size_t i = 0; i < sizeof g_cfg; i++) if (i < C_TABLE || i >= C_TABLE + 2 * C_TIER) assert(g_cfg[i] == 0xee);   // nothing outside the table
    cfg_fill(); setenv("DM_MKW_SCENE_PCT", "80", 1); cfg_run();
    assert(cfg_at(1, 0, 1) == PACK(1536, 864) && cfg_at(0, 0, 1) == PACK(2048, 1152));
    cfg_fill(); uint64_t odd = PACK(1921, 1080); memcpy(g_cfg + C_TABLE + C_TIER + C_SCENE, &odd, 8); setenv("DM_MKW_SCENE_PCT", "75", 1); cfg_run();
    assert(cfg_at(1, 0, 1) == odd && cfg_at(1, 1, 1) == PACK(1440, 810));   // a pair the game would not make: left alone
    cfg_fill(); setenv("DM_MKW_SCENE_PCT", "75", 1); setenv("DM_MKW_SCREEN_PCT", "75", 1); cfg_run();
    assert(cfg_at(1, 0, 0) == PACK(1440, 810) && cfg_at(1, 0, 1) == PACK(1440, 810) && cfg_at(0, 0, 0) == PACK(2880, 1620));   // DM_MKW_SCREEN_PCT: the screens too
    unsetenv("DM_MKW_SCENE_PCT"); cfg_fill(); cfg_run();
    assert(cfg_at(1, 0, 0) == PACK(1440, 810) && cfg_at(1, 0, 1) == PACK(1920, 1080));   // each on its own
    unsetenv("DM_MKW_SCREEN_PCT");
    assert(scene_scaled(PACK(640, 360), 50) == 0 && scene_scaled(PACK(1920, 1080), 50) == PACK(960, 540));   // never below 360 lines
}

static void cfg_other_build(void) {
    setup("00000000000000000000000000000000");
    unsigned char before[sizeof g_cfg];
    setenv("DM_MKW_SCENE_PCT", "75", 1); cfg_fill(); memcpy(before, g_cfg, sizeof g_cfg); cfg_run(); assert(!memcmp(before, g_cfg, sizeof g_cfg));
}

// The light rig limits: w2 (x2) after each load; unset the game's own, DM_MKW_LIGHT_PCT 25-99 lowers it (at least 1), other registers untouched
static uint64_t light_run(uint64_t v, int which) {
    uint64_t r[100]; for (int i = 0; i < 100; i++) r[i] = 0x1111u * (uint64_t)i;
    r[2] = v;
    callbacks[OBS_MKW_LIGHTS](r, which);
    for (int i = 0; i < 100; i++) if (i != 2) assert(r[i] == 0x1111u * (uint64_t)i);
    return r[2];
}
static void light_cases(void) {
    setup(MKW_MAIN_BUILD);
    unsetenv("DM_MKW_LIGHT_PCT"); assert(light_run(32, 0) == 32 && light_run(8, 3) == 8);
    setenv("DM_MKW_LIGHT_PCT", "100", 1); assert(light_run(32, 1) == 32);
    setenv("DM_MKW_LIGHT_PCT", "10", 1); assert(light_run(32, 1) == 32);    // out of range: the game's own
    setenv("DM_MKW_LIGHT_PCT", "50", 1); assert(light_run(32, 0) == 16 && light_run(7, 2) == 3 && light_run(1, 3) == 1 && light_run(0, 1) == 0);
    assert(light_run(5000, 0) == 5000);                                       // not a count: left alone
    setenv("DM_MKW_LIGHT_PCT", "25", 1); assert(light_run(3, 0) == 1);       // never below 1
    unsetenv("DM_MKW_LIGHT_PCT");
}
static void build_190(void) {   // main 1.9.0 (the same gates, patches.py): the callbacks act there too
    setup("f5d2aabbe31e639e38132f8d23aa5e3d");
    setenv("DM_MKW_LIGHT_PCT", "50", 1); assert(light_run(32, 0) == 16);
    unsetenv("DM_MKW_LIGHT_PCT");
}
static void light_other_build(void) {
    setup("00000000000000000000000000000000");
    setenv("DM_MKW_LIGHT_PCT", "50", 1); assert(light_run(32, 0) == 32);
}

static void in_child(void (*fn)(void), const char *what) {
    fflush(stdout);
    pid_t p = fork();
    if (!p) { fn(); _exit(0); }
    int st = 0; waitpid(p, &st, 0);
    if (!(p > 0 && WIFEXITED(st) && WEXITSTATUS(st) == 0)) { printf("FAIL t_mkw_size: %s\n", what); exit(1); }
}

int main(void) {
    assert(callbacks[OBS_MKW_SIZE]);
    in_child(cases, "main 1.8.0: sizes below the game's pick written, others kept");
    in_child(entry, "the display manager object is never written");
    in_child(other_build, "another main build: nothing written");
    assert(callbacks[OBS_MKW_GFXCFG]);
    in_child(cfg_cases, "config table: the scene sizes scaled by DM_MKW_SCENE_PCT, the screens and the rest untouched");
    in_child(cfg_other_build, "config table, another main build: nothing written");
    assert(callbacks[OBS_MKW_LIGHTS]);
    in_child(light_cases, "light rig limits: lowered by DM_MKW_LIGHT_PCT, nothing else written");
    in_child(light_other_build, "light rig limits, another main build: nothing written");
    in_child(build_190, "main 1.9.0: the gates act as on 1.8.0");
    printf("t_mkw_size: OK\n");
    return 0;
}
