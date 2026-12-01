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

// The display manager (x19) with its mode table: mode 1's +0x44 holds the game's pick and takes the graphics size; one that holds another size is left alone
static void entry(void) {
    setup(MKW_MAIN_BUILD);
    static _Alignas(16) unsigned char dm[0x400];
    memset(dm, 0, sizeof dm);
    dm[M_INDEX] = 1;
    uint64_t e1 = (uintptr_t)dm + T_TABLE + T_STRIDE, pick = PACK(1280, 720), v;
    memcpy((void *)(uintptr_t)(e1 + E_FIXED), &pick, 8);
    uint64_t r[100];
    memset(r, 0, sizeof r);
    r[8] = 1280; r[10] = 720; r[11] = pick; r[19] = (uintptr_t)dm;
    g_w = 960; g_h = 540;
    callbacks[OBS_MKW_SIZE](r, 0);
    memcpy(&v, (void *)(uintptr_t)(e1 + E_FIXED), 8);
    assert(r[11] == PACK(960, 540) && v == PACK(960, 540));
    uint64_t other = PACK(1600, 900);
    memcpy((void *)(uintptr_t)(e1 + E_FIXED), &other, 8);
    r[8] = 1280; r[10] = 720; r[11] = pick;
    callbacks[OBS_MKW_SIZE](r, 0);
    memcpy(&v, (void *)(uintptr_t)(e1 + E_FIXED), 8);
    assert(r[11] == PACK(960, 540) && v == other);
    g_w = g_h = 0; memcpy((void *)(uintptr_t)(e1 + E_FIXED), &pick, 8);
    r[8] = 1280; r[10] = 720; r[11] = pick;
    callbacks[OBS_MKW_SIZE](r, 0);
    memcpy(&v, (void *)(uintptr_t)(e1 + E_FIXED), 8);
    assert(r[11] == pick && v == pick);   // no graphics size: nothing written
}

static void other_build(void) {
    uint64_t a, b, c;
    setup("00000000000000000000000000000000");
    g_w = 960; g_h = 540; run(1280, 720, PACK(1280, 720), &a, &b, &c); assert(a == 1280 && b == 720 && c == PACK(1280, 720));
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
    in_child(entry, "the mode entry's size (+0x44) written only when it holds the game's pick");
    in_child(other_build, "another main build: nothing written");
    printf("t_mkw_size: OK\n");
    return 0;
}
