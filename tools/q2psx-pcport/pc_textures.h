/*
 * pc_textures.h — Cut PSX 256x256 4bpp VRAM pages into retail Quake II .wal
 *                 textures using actual world polygon UV rectangles.
 */
#ifndef Q2PSX_PCPORT_TEXTURES_H
#define Q2PSX_PCPORT_TEXTURES_H

#include "disc.h"
#include "pc_pal.h"
#include "q2psx.h"
#include "vram.h"

#include <stdio.h>

#define PC_MAX_TEX_PAGES 32

typedef struct pc_world_tex {
    u8   page;
    u16  clut;
    u16  u0, v0, u1, v1;    /* merged source rectangle on 256x256 page      */
    u16  raw_w, raw_h;      /* u1 - u0 + 1, v1 - v0 + 1                     */
    u16  wal_w, wal_h;      /* emitted .wal size (multiples of 16, >= 16)   */
    bool tile_x, tile_y;    /* true if 8px pattern was tiled 2x into 16     */
    bool semi;              /* any poly using this crop had PSX ABE set     */
    bool has_alpha;         /* >= 5% transparent texels (index 255)         */
    u32  surf_flags;        /* Quake II SURF_* flags written into .wal      */
    u32  faces;             /* world poly count referencing this crop       */
    u64  hash;              /* content hash for per-map deduplication       */
    char texname[32];       /* e.g. "base1/p00c016_000_064"                 */
} pc_world_tex;

typedef struct pc_map_texbank {
    char          map_upper[32];
    char          map_lower[32];
    pc_world_tex *items;
    u32           count;
    u32           cap;
    u32           emitted;
    u32           deduped;
} pc_map_texbank;

/* Write textures/common/{nodraw,sky,clip}.wal used by compiled .map files. */
bool pc_textures_write_common(const char *outdir, const pc_palette *pal);

/* Scan all zones of `map`, extract & emit all world .wal textures under
 * `<outdir>/textures/<map_lower>/`, and populate `out` for map UV lookup.
 * If `csv` is non-NULL, appends provenance rows. */
bool pc_texbank_build_map(pc_map_texbank *out, disc *d, const char *map,
                          const char *outdir, const pc_palette *pal,
                          FILE *csv);

void pc_texbank_free(pc_map_texbank *tb);

/* Find the emitted world texture covering `(page, clut, u0..u1, v0..v1)`. */
const pc_world_tex *pc_texbank_find(const pc_map_texbank *tb,
                                    u8 page, u16 clut,
                                    u16 u0, u16 v0, u16 u1, u16 v1);

#endif /* Q2PSX_PCPORT_TEXTURES_H */
