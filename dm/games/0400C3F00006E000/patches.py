# Mario Kart World, Switch 2 (0400C3F00006E000): the rewriter's patches of this game's own builds. dm/tools/patch_nso.py loads every profile's patches.py and applies those of a module's
# NSO build ID ("Registered patches" there). This build has no cuts; its observation gates make the 3D cameras and the 2D layer follow the picture's shape.

# 1.8.0 main: the 3D cameras and the 2D layer follow the picture's shape (Game settings > Aspect ratio; dm/host/android/mkw_wide.c, GPL-3.0-or-later). Six observation gates, the kind in the
# parameter's bits from 5 up (0 camera aspect store, register in bits 0-4; 1 draw setup; 2 text setup; 3 projection rows). The callback does nothing unless the launcher set
# DM_VK_PICTURE_ASPECT to a shape other than 16:9. Every original word is position independent and checked by the rewriter. Sites and idea: adriadam10's mkw-recomp (MIT),
# recomp/patches-mkw-180.txt `aspect` set, found again by disassembly of this build (its bl / ldp sites move to the instruction before or after, a gate cannot relocate a branch)
_MKW_WIDE = 33   # OBS_MKW_WIDE in dm/host/dm.h
# 1.8.0 main: the scenes drawn below what the graphics scales give (Game settings > Resolution 960x540; dm/host/android/mkw_size.c). One observation gate on the store of the size
# the display manager just computed (w8 width, w10 height, x11 both); the callback does nothing unless the launcher set DM_GRAPHICS_SIZE smaller than the game's pick
_MKW_SIZE = 41   # OBS_MKW_SIZE in dm/host/dm.h
# 1.8.0 main: the game's own scene sizes (dm/host/android/mkw_size.c). One observation gate right after the boot code (main+0xb879f0) has filled the gsys config's table of
# screen and 3D sizes from GamePerformanceGraphicsConfigGParam; the callback logs them and, with DM_MKW_SCENE_PCT below 100, scales the 3D ones
_MKW_GFXCFG = 42   # OBS_MKW_GFXCFG in dm/host/dm.h
# 1.8.0 main: the four light rig limits passed to the renderer made at boot (main+0xb88c60; dm/host/android/mkw_size.c). A gate after each load of a limit into w2 (which one in
# the parameter bits 8 up); the callback logs it and, with DM_MKW_LIGHT_PCT below 100, lowers it
_MKW_LIGHTS = 43   # OBS_MKW_LIGHTS in dm/host/dm.h
OBS = {
  'd00e4f399e411d0613aa8d26b1c02fef': [
    (0x8a6d8, _MKW_WIDE | 8 << 8, 'bd00b100', 'layer camera aspect store (str s0,[x8,#0xb0], the viewport width over height); x8 the sead::PerspectiveProjection, s0 widened before the store'),
    (0x8a788, _MKW_WIDE | 11 << 8, 'bd00b160', 'the same store in the second copy of the loop (str s0,[x11,#0xb0]); x11 the projection'),
    (0x17f3c1c, _MKW_WIDE | 1 << 13, 'bd00df20', 'nn::ui2d draw constant-buffer setup, before its bl to DrawInfo\'s projection getter (main+0x17ed900); x0 pointed at a scaled copy of the 16:9 projection'),
    (0x1805f18, _MKW_WIDE | 2 << 13, 'a90d22c8', 'nn::ui2d text setup, before its bl to the same getter; x0 pointed at a scaled copy, pane in x21'),
    (0x17f5088, _MKW_WIDE | 3 << 13, '4f809027', 'view-projection product made on the CPU, after ldp q0,q4,[x21,#0x10]; q0 (x row) or q4 (y row) scaled'),
    (0xb87e88, _MKW_GFXCFG, 'b21603e8', 'gsys config fill: mov x8,#0x40000000400 right after the last store of the screen / 3D size table (x19 the config, table at +0x2d8)'),
    (0xb88d10, _MKW_LIGHTS | 0 << 8, '910062c0', 'renderer options: add x0,x22,#0x18 after ldr w2,[x0] of MaxPointLightRig (getter main+0xb88250)'),
    (0xb88d34, _MKW_LIGHTS | 1 << 8, '910062c0', 'the same after MaxPointLightRigObject (getter main+0xb88190)'),
    (0xb88d58, _MKW_LIGHTS | 2 << 8, '910062c0', 'the same after MaxSpotLightRig (getter main+0xb881f0)'),
    (0xb88d7c, _MKW_LIGHTS | 3 << 8, '910062c0', 'the same after MaxSpotLightRigObject (getter main+0xb88130)'),
    (0x4719a0, _MKW_SIZE, 'f9000a6b', 'display manager: str x11,[x19,#0x10], the scenes\' size just computed (w8 width, w10 height, x11 both; the class and the window crop follow it)'),
  ],
  # main 1.9.0: the same gates, carried by dm/tools/nso_fnmap.py from 1.8.0 (2026-12-06) and checked by disassembly: every instruction word identical, the functions an
  # exact match except the camera aspect stores' (0x7c800, 0.994 alike) and the rows read's (0x18361b0, 0.992), whose stores and registers are unchanged
  'f5d2aabbe31e639e38132f8d23aa5e3d': [
    (0x7c928, _MKW_WIDE | 8 << 8, 'bd00b100', 'layer camera aspect store (str s0,[x8,#0xb0], the viewport width over height); x8 the sead::PerspectiveProjection, s0 widened before the store'),
    (0x7c9d8, _MKW_WIDE | 11 << 8, 'bd00b160', 'the same store in the second copy of the loop (str s0,[x11,#0xb0]); x11 the projection'),
    (0x183511c, _MKW_WIDE | 1 << 13, 'bd00df20', 'nn::ui2d draw constant-buffer setup, before its bl to DrawInfo\'s projection getter (main+0x17ed900); x0 pointed at a scaled copy of the 16:9 projection'),
    (0x1847418, _MKW_WIDE | 2 << 13, 'a90d22c8', 'nn::ui2d text setup, before its bl to the same getter; x0 pointed at a scaled copy, pane in x21'),
    (0x1836588, _MKW_WIDE | 3 << 13, '4f809027', 'view-projection product made on the CPU, after ldp q0,q4,[x21,#0x10]; q0 (x row) or q4 (y row) scaled'),
    (0xc88238, _MKW_GFXCFG, 'b21603e8', 'gsys config fill: mov x8,#0x40000000400 right after the last store of the screen / 3D size table (x19 the config, table at +0x2d8)'),
    (0xc890c0, _MKW_LIGHTS | 0 << 8, '910062c0', 'renderer options: add x0,x22,#0x18 after ldr w2,[x0] of MaxPointLightRig (getter main+0xb88250)'),
    (0xc890e4, _MKW_LIGHTS | 1 << 8, '910062c0', 'the same after MaxPointLightRigObject (getter main+0xb88190)'),
    (0xc89108, _MKW_LIGHTS | 2 << 8, '910062c0', 'the same after MaxSpotLightRig (getter main+0xb881f0)'),
    (0xc8912c, _MKW_LIGHTS | 3 << 8, '910062c0', 'the same after MaxSpotLightRigObject (getter main+0xb88130)'),
    (0x5e3180, _MKW_SIZE, 'f9000a6b', 'display manager: str x11,[x19,#0x10], the scenes\' size just computed (w8 width, w10 height, x11 both; the class and the window crop follow it)'),
  ],
}

# How general each patch is and could be (dm/tools/docs_patches.py "Binding", listed in docs/agents/game-patches.md)
BINDING = [
    {'what': 'camera aspect and 2D layer: the 3D cameras and the UI follow the picture shape (Game settings > Aspect ratio)', 'now': 'build', 'goal': 'game', 'purpose': 'rendering',
     'why': 'sead::PerspectiveProjection and nn::ui2d::DrawInfo are the same in every title of this engine, but the five sites are fixed addresses of this build',
     'blocked': 'one build on hand; the aspect store and the getter calls could be found by function fingerprint'},
    {'what': 'scene size: the scenes drawn below the smallest size the graphics scales give (Game settings > Resolution, Phone 540p)', 'now': 'build', 'goal': 'game', 'purpose': 'rendering',
     'why': 'the size is computed from the display manager\'s own tables of mode bases and scale factors; the store is a fixed address of this build',
     'blocked': 'one build on hand; the store could be found by function fingerprint (the size classes 640x480 ... 3840x2160 compared right after it)'},
    {'what': 'scene size tiers: the 3D scene sizes of the game\'s own Middle / Low tiers scaled down at boot (DM_MKW_SCENE_PCT)', 'now': 'build', 'goal': 'game', 'purpose': 'rendering',
     'why': 'the table is filled once by a function of this build from GamePerformanceGraphicsConfigGParam; its address and the config offsets are this build\'s',
     'blocked': 'one build on hand; the function could be found by the resource paths it writes (Lib/gsys/gsys_resource..., Env/Default...)'},
    {'what': 'light rig limits: the renderer made at boot given fewer lights (DM_MKW_LIGHT_PCT)', 'now': 'build', 'goal': 'game', 'purpose': 'rendering',
     'why': 'four loads in one function of this build, right after the GParam getters',
     'blocked': 'one build on hand; the getters could be found from the GParam\'s serializer (field names)'},
]
