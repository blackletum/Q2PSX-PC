/*
 * pc_pics.h — Export retail Quake II pics/ (.pcx: conchars, HUD numerals,
 *             HUD icons, console background, standalone screens) and
 *             sprites/ (.sp2 + .pcx frames).
 */
#ifndef Q2PSX_PCPORT_PICS_H
#define Q2PSX_PCPORT_PICS_H

#include "disc.h"
#include "ident.h"
#include "pc_pal.h"
#include "q2psx.h"

#include <stdio.h>

typedef struct pc_pics_stats {
    u32 hud_pics;
    u32 standalone_pics;
    u32 sprites;
    u32 deduped;
} pc_pics_stats;

bool pc_pics_export_all(disc *d, const q2_build_id *id, const char *outdir,
                        const pc_palette *pal, FILE *csv,
                        pc_pics_stats *stats);

#endif /* Q2PSX_PCPORT_PICS_H */
