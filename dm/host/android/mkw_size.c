// SPDX-License-Identifier: MIT
// Mario Kart World (Switch 2), main 1.8.0 (build ID d00e4f399e411d0613aa8d26b1c02fef): its scenes drawn at a size below what its graphics scales give.
//
// The game sizes its scenes in main+0x471700 (the display manager's update, called from main+0x470410): when the operation mode or the graphics scale changes, main+0x471964
// takes the mode's base size (entry w10 of the table at this+0xd0, 0xa8 bytes each: ints at +4 / +8, handheld 1920x1080, console 2560x1440) times the scale's factors (floats at
// +0x84 / +0x88 of entry w12, w11 * 8 further: 1 for scale 0, 4/5 for scale 1, 2/3 for scale 2), so w8 = width, w10 = height, x11 = width | height << 32 (main+0x47199c), and
// main+0x4719a0 (`str x11,[x19,#0x10]`) stores it. The display manager then sorts it into a class (main+0x4719a4: 640x480 0, 720x480 1, 1280x720 2, 1600x900 3, 1920x1080 4,
// 2560x1440 5, 3840x2160 6, any other size 7, as the console's docked 2048x1152 and 1706x960 are) and later hands this+0x10 to the window's crop (main+0x47192c ->
// main+0x471938), which the scenes and the final composite follow. So the smallest size a Horizon answer gives is 1280x720 (handheld, scale 2).
//
// The gate sits on that store (patches.py OBS row, kind OBS_MKW_SIZE). With a graphics size (DM_GRAPHICS_SIZE: the launcher's Game resolution row 960x540, or the in-game panel's,
// dm_graphics_size) smaller than the game's pick on both sides, it gives w8, w10 and x11 that size, so the store, the class (7, a size of no class, as docked's) and the crop all
// follow it, as they would follow a smaller factor of the game's own; a size at or above the game's pick keeps the game's (the gate never draws more than the game chose).
// The registers are checked against each other (x11 = w8 | w10 << 32) before anything is written. Gate frame (entry.S dm_gate): x0..x30 at r[0..30]; a write to a register takes
// effect when the gate returns.
//
// Phone, 2026-12-01 (Retroid Pocket 5, D2N 1.0.11): the gate ran (1706x960 and 1280x720 -> 960x540) but the scenes stayed 1280x720: the window crop that followed was the
// game's size, and so were the targets made in between (1704x960, then 1280x720). With bit 18 of this+8 set (as there), main+0x471c5c takes the crop from the mode's entry,
// at +0x44 of entry [this+0x25f] (the mode index the update stored at main+0x47196c), not from this+0x10, and the size-change listeners the update calls at main+0x471a38
// made their targets of the same size. That entry field held the very size the update had just computed (1706x960, 1280x720). D2N 1.0.12 wrote the graphics size there
// too (only when it held exactly the game's pick): the Retroid Pocket 5 restarted during the first session with it (2026-12-02, no log of that run). Withdrawn in 1.0.13:
// the gate writes only the registers again, and the profile no longer offers 960x540, so nothing calls for a smaller size unless env.txt sets DM_GRAPHICS_SIZE. Open (not
// to be tried on a phone before it is understood): which of the game's sizes its targets, viewports and passes take, so that one change moves all of them together. The first
// calls of every run log the table (each entry's base, its +0x44 size and its factors) and the update's flags, read only, for that analysis.
#include "hle.h"
#include "dm.h"
#include <stdatomic.h>
#include <string.h>
#include <stdlib.h>

#define MKW_MAIN_BUILD "d00e4f399e411d0613aa8d26b1c02fef"
#define MKW_MAIN_BUILD_190 "f5d2aabbe31e639e38132f8d23aa5e3d"   // main 1.9.0: the same gates (patches.py), the same offsets (the functions an exact match)
enum { C_TABLE_DUMP = 0x2d8 };   // the boot gate's table (below), for the dump
enum { M_SIZE = 0x10, M_CROP = 0x228, M_OTHER = 0x230, M_INDEX = 0x25f, T_TABLE = 0xd0, T_STRIDE = 0xa8, E_BASE = 4, E_FIXED = 0x44, E_FACTORS = 0x84, NENT = 2 };   // two entries: the next field after them is +0x220 (the crop at +0x228)

static _Atomic int g_build_ok = -1;   // -1 not checked yet, 0 another build (the gate does nothing), 1 main 1.8.0 or 1.9.0
static _Atomic uint64_t g_logged;      // the last game size and result logged (gw, gh, w, h in 16 bits each): each new pair is logged once
static _Atomic int g_dumps;            // table dumps logged (the first few calls)

static uint32_t rd32(uint64_t a) { uint32_t v; memcpy(&v, (const void *)(uintptr_t)a, 4); return v; }
static float rdf(uint64_t a) { float v; memcpy(&v, (const void *)(uintptr_t)a, 4); return v; }

// The update's state and its table of modes, for the log (the first calls only)
static _Atomic uint64_t g_cfg_seen;
static void dump(uint64_t self, unsigned idx) {
    if (atomic_fetch_add(&g_dumps, 1) >= 4) return;
    LOG("mkw size: display manager %#llx: flags %#x %#x, index bytes %02x %02x %02x %02x %02x %02x (mode %u), size %ux%u, crop %ux%u, +0x230 %ux%u",
        (unsigned long long)self, rd32(self + 8), rd32(self + 0xc), *(uint8_t *)(uintptr_t)(self + 0x25e), *(uint8_t *)(uintptr_t)(self + 0x25f), *(uint8_t *)(uintptr_t)(self + 0x260),
        *(uint8_t *)(uintptr_t)(self + 0x261), *(uint8_t *)(uintptr_t)(self + 0x262), *(uint8_t *)(uintptr_t)(self + 0x263), idx, rd32(self + M_SIZE), rd32(self + M_SIZE + 4),
        rd32(self + M_CROP), rd32(self + M_CROP + 4), rd32(self + M_OTHER), rd32(self + M_OTHER + 4));
    for (unsigned i = 0; i < NENT; i++) {
        uint64_t e = self + T_TABLE + (uint64_t)i * T_STRIDE;
        LOG("mkw size:   mode %u: base %dx%d, +0x44 %ux%u, factors %.4f %.4f  %.4f %.4f  %.4f %.4f  %.4f %.4f", i, (int)rd32(e + E_BASE), (int)rd32(e + E_BASE + 4), rd32(e + E_FIXED),
            rd32(e + E_FIXED + 4), rdf(e + E_FACTORS), rdf(e + E_FACTORS + 4), rdf(e + E_FACTORS + 8), rdf(e + E_FACTORS + 12), rdf(e + E_FACTORS + 16), rdf(e + E_FACTORS + 20),
            rdf(e + E_FACTORS + 24), rdf(e + E_FACTORS + 28));
        char hex[T_STRIDE * 9 / 4 + 8]; int o = 0;   // the whole entry, 32-bit words, to find where its base and fixed size come from
        for (unsigned k = 0; k < T_STRIDE; k += 4) o += snprintf(hex + o, sizeof hex - (size_t)o, "%08x ", rd32(e + k));
        LOG("mkw size:   mode %u words: %s", i, hex);
    }
    uint64_t cfg = g_cfg_seen;   // the config table now (the boot gate's, if it ran): still the values it left?
    if (cfg) {
        char t[400]; int o = 0;
        for (unsigned k = 0; k < 12; k++) o += snprintf(t + o, sizeof t - (size_t)o, "%ux%u ", rd32(cfg + C_TABLE_DUMP + k * 8), rd32(cfg + C_TABLE_DUMP + k * 8 + 4));
        LOG("mkw size:   config table now: %s", t);
    }
}

static int build_ok(void) {
    int v = g_build_ok;
    if (v < 0) {
        v = 0;
        for (int i = 0; i < g_nmod; i++) if (!g_mod[i].nro && !strcmp(g_mod[i].name, "main") && (!strcmp(g_mod[i].build_id, MKW_MAIN_BUILD) || !strcmp(g_mod[i].build_id, MKW_MAIN_BUILD_190))) v = 1;
        if (!v) LOG("[RED] mkw size: the gate ran outside main 1.8.0 / 1.9.0 (%s, %s); the game's own size", MKW_MAIN_BUILD, MKW_MAIN_BUILD_190);
        g_build_ok = v;
    }
    return v;
}

static void mkw_size_gate(uint64_t *r, int param) {
    (void)param;
    if (!build_ok()) return;
    uint64_t self = r[19];
    if (self && !(self & 7)) dump(self, *(const uint8_t *)(uintptr_t)(self + M_INDEX));   // read only, the first calls of a run
    int w, h;
    dm_graphics_size(&w, &h);
    if (!w || !h) return;
    uint64_t gw = r[8], gh = r[10];
    if (gw > 0xffff || gh > 0xffff || r[11] != (gw | gh << 32)) return;   // not the site's registers: nothing written
    int smaller = (uint64_t)w < gw && (uint64_t)h < gh;
    uint64_t key = gw << 48 | gh << 32 | (uint64_t)(uint16_t)w << 16 | (uint16_t)h;
    if (atomic_exchange(&g_logged, key) != key) {
        if (smaller) LOG("mkw size: scene %llux%llu -> %dx%d (graphics size)", (unsigned long long)gw, (unsigned long long)gh, w, h);
        else LOG("mkw size: scene %llux%llu kept (graphics size %dx%d is not smaller)", (unsigned long long)gw, (unsigned long long)gh, w, h);
    }
    if (!smaller) return;
    r[8] = (uint32_t)w;   // w8 and w10 (32-bit values: the upper halves clear), the class's inputs
    r[10] = (uint32_t)h;
    r[11] = (uint64_t)(uint32_t)w | (uint64_t)(uint32_t)h << 32;   // x11, what the store writes to this+0x10 (the mode entry's +0x44 is left as it is: see the top)
}

// The game's own resolution tiers (found 2026-12-04). main+0xb879f0, a virtual function that fills the gsys system config at boot (x1, then x19: the resource paths at +0,
// +0x70 ... +0x230, then the sizes from +0x2a0), reads game::GamePerformanceGraphicsConfigGParam (its getters main+0xb87ef0 ... main+0xb88590, each a field or its parent's):
// heights, capped at 2160, each stored with a width of (height / 9) * 16 as one width | height << 32 pair. The pairs make a table at config+0x2d8, two tiers (Middle, then Low:
// +0x30) of three screen splits (one, two, four: +0x10) of two sizes (the screen, then the 3D scene: +8). Their defaults are Middle 3840x2160 screen and 2560x1440 scene, Low
// 1920x1080 for both; the display manager's mode bases (the table above: console 2560x1440, handheld 1920x1080) are the Middle and Low one-screen scene sizes, and its scales
// (1, 4/5, 2/3) multiply them. The getters have no other caller than that function (and the GParam's own serializer), so the scene sizes reach the game only through this table.
//
// The gate sits right after the last store into the table (main+0xb87e88, `mov x8,#0x40000000400`, position independent), so it sees every pair the game picked. It logs them,
// and with DM_MKW_SCENE_PCT between 50 and 99 it scales the six scene sizes (never the screen sizes) by that percent, a height rounded down to a multiple of 18 and a width of
// (height / 9) * 16 as the game computes it: 75 gives a handheld base of 1440x810, so 960x540 at the game's smallest scale. Everything the game sizes from these bases is then
// made from the smaller size by the game itself, as if the parameter file had said so (unlike the store gate above, which changes one result after the bases were set).
// Phone, 2026-12-04 (Retroid Pocket 5, D2N 1.3.0, DM_MKW_SCENE_PCT=75): the gate ran and the game's real values are Middle 2560x1440 screen and scene, Low 1920x1080 for both
// (two screens: scene 1600x900); the six scenes went to 75 %, but the display manager's bases stayed 2560x1440 / 1920x1080 and the scenes 1280x720: the bases do not come from
// the scene sizes. They equal the screen sizes, so DM_MKW_SCREEN_PCT (the same rule) scales those too, to test whether they are the source; the dump below logs each mode entry's
// words and the config table as it is then, and this gate the fixed sizes at +0x2a0 / +0x2a8 / +0x2b0 (1280x720, 1920x1080, 1280x720 written by the same function).
enum { C_TABLE = 0x2d8, C_TIER = 0x30, C_SPLIT = 0x10, C_SCENE = 8 };

static int pct_env(const char *name) {
    const char *e = getenv(name);
    int v = e ? atoi(e) : 100;
    return v >= 50 && v < 100 ? v : 100;
}
static int scene_pct(void) { return pct_env("DM_MKW_SCENE_PCT"); }
static int screen_pct(void) { return pct_env("DM_MKW_SCREEN_PCT"); }


// One size pair scaled by pct percent, the way the game makes a pair from a height: the new pair, or 0 for a pair that is not one of the game's
static uint64_t scene_scaled(uint64_t pair, int pct) {
    uint32_t w = (uint32_t)pair, h = (uint32_t)(pair >> 32);
    if (!h || h > 2160 || w != h / 9 * 16) return 0;
    uint32_t nh = h * (uint32_t)pct / 100 / 18 * 18;
    if (nh < 360) nh = 360;
    if (nh >= h) return 0;
    return (uint64_t)(nh / 9 * 16) | (uint64_t)nh << 32;
}

static void mkw_gfxcfg_gate(uint64_t *r, int param) {
    (void)param;
    if (!build_ok()) return;
    uint64_t cfg = r[19];
    if (!cfg || (cfg & 7)) return;
    static const char *const tier[2] = { "middle", "low" }, *const split[3] = { "one screen", "two screens", "four screens" };
    int pct = scene_pct(), spct = screen_pct();
    g_cfg_seen = cfg;
    uint64_t fixed[3];
    memcpy(fixed, (const void *)(uintptr_t)(cfg + 0x2a0), sizeof fixed);
    LOG("mkw size: config %#llx: fixed sizes +0x2a0 %ux%u, +0x2a8 %ux%u, +0x2b0 %ux%u", (unsigned long long)cfg, (uint32_t)fixed[0], (uint32_t)(fixed[0] >> 32),
        (uint32_t)fixed[1], (uint32_t)(fixed[1] >> 32), (uint32_t)fixed[2], (uint32_t)(fixed[2] >> 32));
    for (int t = 0; t < 2; t++)
        for (int s = 0; s < 3; s++) {
            uint64_t a = cfg + C_TABLE + (uint64_t)t * C_TIER + (uint64_t)s * C_SPLIT, screen, scene;
            memcpy(&screen, (const void *)(uintptr_t)a, 8);
            memcpy(&scene, (const void *)(uintptr_t)(a + C_SCENE), 8);
            uint64_t n = pct < 100 ? scene_scaled(scene, pct) : 0, ns = spct < 100 ? scene_scaled(screen, spct) : 0;
            if (n) memcpy((void *)(uintptr_t)(a + C_SCENE), &n, 8);
            if (ns) memcpy((void *)(uintptr_t)a, &ns, 8);
            if (n || ns)
                LOG("mkw size: %s tier, %s: screen %ux%u -> %ux%u (%d %%), scene %ux%u -> %ux%u (%d %%)", tier[t], split[s], (uint32_t)screen, (uint32_t)(screen >> 32),
                    (uint32_t)(ns ? ns : screen), (uint32_t)((ns ? ns : screen) >> 32), spct, (uint32_t)scene, (uint32_t)(scene >> 32), (uint32_t)(n ? n : scene),
                    (uint32_t)((n ? n : scene) >> 32), pct);
            else
                LOG("mkw size: %s tier, %s: screen %ux%u, scene %ux%u", tier[t], split[s], (uint32_t)screen, (uint32_t)(screen >> 32), (uint32_t)scene, (uint32_t)(scene >> 32));
        }
}

// The light rig limits (found 2026-12-04). main+0xb88c60 makes a renderer at boot and passes it, as options (main+0xb88c20: key, value), the four limits of the same GParam:
// MaxPointLightRig (+0x3c), MaxPointLightRigObject (+0x40), MaxSpotLightRig (+0x44), MaxSpotLightRigObject (+0x48), each `ldr w2,[x0]` right after its getter. They are the
// only other fields of the GParam the game reads (LODDistanceRatio and the foliage limit are never read at run time in 1.8.0). A gate sits on the instruction after each load
// (`add x0,x22,#0x18`, position independent; which limit in the parameter bits 8 up): it logs the value and, with DM_MKW_LIGHT_PCT between 25 and 99, gives the renderer that
// percent of it (rounded down, at least 1). Lights are drawn, not simulated: nothing a race or an online session shares depends on them. The traffic counts (Object
// sub-config) are left alone on purpose: traffic cars take part in races, and a count of one's own could put an online race out of step with the others'.
static const char *const g_light_names[4] = { "point light rigs", "point light rigs on objects", "spot light rigs", "spot light rigs on objects" };

static int light_pct(void) {
    const char *e = getenv("DM_MKW_LIGHT_PCT");
    int v = e ? atoi(e) : 100;
    return v >= 25 && v < 100 ? v : 100;
}

static uint32_t light_scaled(uint32_t v, int pct) {
    if (pct >= 100 || v == 0 || v > 4096) return v;   // the game's own, or not a count
    uint32_t n = v * (uint32_t)pct / 100;
    return n ? n : 1;
}

static void mkw_lights_gate(uint64_t *r, int param) {
    if (!build_ok()) return;
    int which = param & 3;
    uint32_t v = (uint32_t)r[2], n = light_scaled(v, light_pct());
    if (n != v) {
        r[2] = n;   // w2, the option's value (a 32-bit write clears the upper half, as the load did)
        LOG("mkw lights: %s %u -> %u (DM_MKW_LIGHT_PCT)", g_light_names[which], v, n);
    } else
        LOG("mkw lights: %s %u", g_light_names[which], v);
}

__attribute__((constructor)) static void mkw_size_attach(void) {
    gate_obs_set(OBS_MKW_SIZE, mkw_size_gate);
    gate_obs_set(OBS_MKW_GFXCFG, mkw_gfxcfg_gate);
    gate_obs_set(OBS_MKW_LIGHTS, mkw_lights_gate);
}
