/*
 * pc_audio.h — Export deduplicated retail Quake II sound/ (.wav, preferring
 *              22050 Hz over 11025 Hz) and music/ (CD-XA resampled to 44100 Hz
 *              16-bit stereo WAV + Red Book CD-DA + playlists.txt).
 */
#ifndef Q2PSX_PCPORT_AUDIO_H
#define Q2PSX_PCPORT_AUDIO_H

#include "disc.h"
#include "ident.h"
#include "pc_pal.h"
#include "q2psx.h"

#include <stdio.h>

typedef struct pc_audio_stats {
    u32 sounds_written;
    u32 sounds_deduped;
    u32 music_written;
    u32 cdda_written;
} pc_audio_stats;

bool pc_sounds_export_all(disc *d, const char *outdir, FILE *csv,
                          pc_audio_stats *stats);

bool pc_music_export_all(disc *d, const q2_build_id *id, const char *outdir,
                         FILE *csv, pc_audio_stats *stats);

#endif /* Q2PSX_PCPORT_AUDIO_H */
