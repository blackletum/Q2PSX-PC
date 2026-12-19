/*
 * pc_bsplight.h — Bake authentic PSX MapMod Gouraud vertex lighting directly
 *                 into compiled retail Quake II IBSP v38 LUMP_LIGHTING.
 *
 * PlayStation Quake II lights static world geometry (and door/lift movers)
 * offline into per-quad corner RGB tables inside each MapMod record (where
 * 128 = 1.0x neutral and 255 = ~2.0x overbright via `(tex * rgb) >> 7`).
 * Retail Quake II's LUMP_LIGHTING uses the exact same 0..255 -> 0.0x..2.0x
 * encoding (at standard gl_modulate 2 / ref_gl intensity 2 / ref_soft
 * colormap). Sampling the original PSX MapMod triangles at every BSP luxel
 * reproduces the console's exact coloured lighting, shadow gradients, and
 * R_LightPoint entity/viewmodel tinting across all compiled maps.
 */
#ifndef Q2PSX_PCPORT_BSPLIGHT_H
#define Q2PSX_PCPORT_BSPLIGHT_H

#include "disc.h"
#include "q2psx.h"

typedef struct pc_bsplight_stats {
    u32 bsps_baked;
    u32 bsps_failed;
    u32 total_faces;
    u32 lit_faces;
    u64 total_luxels;
    u64 exact_luxels;
    u64 relaxed_luxels;
    u64 fallback_luxels;
    u64 total_light_bytes;
} pc_bsplight_stats;

/* Bake PSX MapMod Gouraud lighting for `map` (zone_filter == -1 for combined
 * multi-zone .bsp, or >= 0 for a single-zone `_z<n>.bsp`) into `bsp_path`
 * in-place. `light_scale` scales raw PSX 0..255 RGB (1.0 = exact 1:1). */
bool pc_bsplight_bake_file(disc *d, const char *map, s32 zone_filter,
                           const char *bsp_path, double light_scale,
                           pc_bsplight_stats *stats);

/* Discover and bake all compiled `<outdir>/maps/<map>.bsp` and
 * `<outdir>/maps/<map>_z<0..15>.bsp` files for `map`. */
u32 pc_bsplight_bake_map(disc *d, const char *map, const char *outdir,
                         double light_scale, pc_bsplight_stats *stats);

#endif /* Q2PSX_PCPORT_BSPLIGHT_H */
