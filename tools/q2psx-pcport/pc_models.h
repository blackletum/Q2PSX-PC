/*
 * pc_models.h — Convert PSX CastList models (with Block C/D animations and
 *               vmtables view-weapon animations) into retail Quake II .md2
 *               (IDP2 v8) + repacked 8bpp Q2-palette .pcx skins.
 */
#ifndef Q2PSX_PCPORT_MODELS_H
#define Q2PSX_PCPORT_MODELS_H

#include "disc.h"
#include "ident.h"
#include "pc_pal.h"
#include "q2psx.h"

#include <stdio.h>

typedef struct pc_model_stats {
    u32 exported_md2;
    u32 exported_skins;
    u32 total_frames;
    u32 total_tris;
    u32 skipped_dupes;
    u32 failed;
} pc_model_stats;

/* Scan all 49 maps (or `only_map` if non-NULL), deduplicate models across the
 * disc into canonical retail Quake II paths (`models/.../tris.md2`,
 * `players/.../tris.md2`), repack each model's multi-page/CLUT skin patches
 * into a single .pcx atlas, and emit animated IDP2 v8 .md2 files. */
bool pc_models_export_all(disc *d, const q2_build_id *id, const char *outdir,
                          const pc_palette *pal, const char *only_map,
                          FILE *csv, pc_model_stats *stats);

#endif /* Q2PSX_PCPORT_MODELS_H */
