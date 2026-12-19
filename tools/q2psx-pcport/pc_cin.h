/*
 * pc_cin.h — Convert PSX .STX cinematics (MDEC + CD-XA) into genuine retail
 *            PC Quake II .cin files (320x240, 14 fps, 22050 Hz 16-bit stereo
 *            PCM, per-frame 256-colour palette, conditional Huffman coded).
 */
#ifndef Q2PSX_PCPORT_CIN_H
#define Q2PSX_PCPORT_CIN_H

#include "disc.h"
#include "pc_pal.h"
#include "q2psx.h"

#include <stdio.h>

typedef struct pc_cin_stats {
    u32 films_written;
    u32 total_frames;
    u64 total_bytes;
} pc_cin_stats;

bool pc_cin_export_all(disc *d, const char *outdir, FILE *csv,
                       pc_cin_stats *stats);

#endif /* Q2PSX_PCPORT_CIN_H */
