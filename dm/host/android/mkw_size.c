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
// made their targets of the same size. That entry field held the very size the update had just computed (1706x960, 1280x720), so the gate now also writes the graphics
// size there, only when the field holds exactly the game's pick (else it is left alone, logged). The first calls log the table (each entry's base, its +0x44 size and its
// factors) and the update's flags, for what is still open: who writes that field, and whether the targets follow it.
#include "hle.h"
#include "dm.h"
#include <stdatomic.h>
#include <string.h>

#define MKW_MAIN_BUILD "d00e4f399e411d0613aa8d26b1c02fef"
enum { M_SIZE = 0x10, M_CROP = 0x228, M_OTHER = 0x230, M_INDEX = 0x25f, T_TABLE = 0xd0, T_STRIDE = 0xa8, E_BASE = 4, E_FIXED = 0x44, E_FACTORS = 0x84, NENT = 2 };   // two entries: the next field after them is +0x220 (the crop at +0x228)

static _Atomic int g_build_ok = -1;   // -1 not checked yet, 0 another build (the gate does nothing), 1 main 1.8.0
static _Atomic uint64_t g_logged;      // the last game size and result logged (gw, gh, w, h in 16 bits each): each new pair is logged once
static _Atomic int g_dumps;            // table dumps logged (the first few calls)

static uint32_t rd32(uint64_t a) { uint32_t v; memcpy(&v, (const void *)(uintptr_t)a, 4); return v; }
static uint64_t rd64(uint64_t a) { uint64_t v; memcpy(&v, (const void *)(uintptr_t)a, 8); return v; }
static float rdf(uint64_t a) { float v; memcpy(&v, (const void *)(uintptr_t)a, 4); return v; }

// The update's state and its table of modes, for the log (the first calls only)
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
    }
}

static int build_ok(void) {
    int v = g_build_ok;
    if (v < 0) {
        v = 0;
        for (int i = 0; i < g_nmod; i++) if (!g_mod[i].nro && !strcmp(g_mod[i].name, "main") && !strcmp(g_mod[i].build_id, MKW_MAIN_BUILD)) v = 1;
        if (!v) LOG("[RED] mkw size: the gate ran outside main 1.8.0 (%s); the game's own size", MKW_MAIN_BUILD);
        g_build_ok = v;
    }
    return v;
}

static void mkw_size_gate(uint64_t *r, int param) {
    (void)param;
    int w, h;
    dm_graphics_size(&w, &h);
    if (!w || !h || !build_ok()) return;
    uint64_t gw = r[8], gh = r[10];
    if (gw > 0xffff || gh > 0xffff || r[11] != (gw | gh << 32)) return;   // not the site's registers: nothing written
    int smaller = (uint64_t)w < gw && (uint64_t)h < gh;
    uint64_t key = gw << 48 | gh << 32 | (uint64_t)(uint16_t)w << 16 | (uint16_t)h;
    if (atomic_exchange(&g_logged, key) != key) {
        if (smaller) LOG("mkw size: scene %llux%llu -> %dx%d (graphics size)", (unsigned long long)gw, (unsigned long long)gh, w, h);
        else LOG("mkw size: scene %llux%llu kept (graphics size %dx%d is not smaller)", (unsigned long long)gw, (unsigned long long)gh, w, h);
    }
    uint64_t self = r[19], ent = 0;
    unsigned idx = 0;
    if (self && !(self & 7)) {
        idx = *(const uint8_t *)(uintptr_t)(self + M_INDEX);
        if (idx < NENT) ent = self + T_TABLE + (uint64_t)idx * T_STRIDE;
        dump(self, idx);
    }
    if (!smaller) return;
    uint64_t pick = gw | gh << 32, want = (uint64_t)(uint32_t)w | (uint64_t)(uint32_t)h << 32;
    r[8] = (uint32_t)w;   // w8 and w10 (32-bit values: the upper halves clear), the class's inputs
    r[10] = (uint32_t)h;
    r[11] = want;   // x11, what the store writes to this+0x10
    if (!ent) { LOG("[RED] mkw size: no mode entry (display manager %#llx, mode %u): only this+0x10 changed", (unsigned long long)self, idx); return; }
    uint64_t fixed = rd64(ent + E_FIXED);
    if (fixed == pick) { memcpy((void *)(uintptr_t)(ent + E_FIXED), &want, 8); LOG("mkw size: mode %u's size (+0x44) %llux%llu -> %dx%d", idx, (unsigned long long)gw, (unsigned long long)gh, w, h); }
    else if (fixed != want) LOG("[RED] mkw size: mode %u's +0x44 holds %ux%u, not the game's pick %llux%llu: left alone", idx, (unsigned)(fixed & 0xffffffff), (unsigned)(fixed >> 32),
                                (unsigned long long)gw, (unsigned long long)gh);
}

__attribute__((constructor)) static void mkw_size_attach(void) { gate_obs_set(OBS_MKW_SIZE, mkw_size_gate); }
