/*
 * pc_maps.h — Convert PSX Quake II multi-zone maps into retail Quake II
 *             Valve-220 .map source files (coplanar-merged extruded brushes,
 *             exact UV axes, func_door movers, lights, spawns, monsters, items)
 *             ready for qbsp -q2bsp -> vis -> light compilation.
 */
#ifndef Q2PSX_PCPORT_MAPS_H
#define Q2PSX_PCPORT_MAPS_H

#include "disc.h"
#include "ident.h"
#include "pc_pal.h"
#include "pc_textures.h"
#include "q2psx.h"

#include <stdio.h>

typedef struct pc_map_stats {
    u32 maps_written;
    u32 raw_quads;
    u32 merged_brushes;
    u32 mover_entities;
    u32 light_entities;
    u32 monster_entities;
    u32 item_entities;
    u32 spawn_entities;
} pc_map_stats;

/* Emit `<outdir>/maps/src/<map_lower>.map` for one playable map, using `tb`
 * for exact .wal texture names and UV crop geometry. Skips non-playable stub
 * maps (front-end/logo stubs with <= 4 quads). */
bool pc_map_export_one(disc *d, const q2_build_id *id, const char *map,
                       const pc_map_texbank *tb, const char *outdir,
                       FILE *csv, pc_map_stats *stats);

#endif /* Q2PSX_PCPORT_MAPS_H */
