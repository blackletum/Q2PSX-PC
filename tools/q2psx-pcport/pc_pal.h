/*
 * pc_pal.h — Quake II 256-colour palette, BGR555 LUT, and retail PC file
 *            writers (PCX, WAL, WAV, filesystem helpers).
 */
#ifndef Q2PSX_PCPORT_PAL_H
#define Q2PSX_PCPORT_PAL_H

#include "q2psx.h"

#include <stddef.h>
#include <stdio.h>

/* Quake II's transparent palette index in PCX / WAL / MD2 skins. */
#define PC_TRANSPARENT_INDEX 255u

/* Quake II surface / content flags (from qfiles.h, GPL-2.0). */
#define PC_SURF_LIGHT     0x00000001u
#define PC_SURF_SLICK     0x00000002u
#define PC_SURF_SKY       0x00000004u
#define PC_SURF_WARP      0x00000008u
#define PC_SURF_TRANS33   0x00000010u
#define PC_SURF_TRANS66   0x00000020u
#define PC_SURF_FLOWING   0x00000040u
#define PC_SURF_NODRAW    0x00000080u

#define PC_CONTENTS_SOLID      0x00000001u
#define PC_CONTENTS_WINDOW     0x00000002u
#define PC_CONTENTS_AUX        0x00000004u
#define PC_CONTENTS_LAVA       0x00000008u
#define PC_CONTENTS_SLIME      0x00000010u
#define PC_CONTENTS_WATER      0x00000020u
#define PC_CONTENTS_MIST       0x00000040u
#define PC_CONTENTS_PLAYERCLIP 0x00010000u
#define PC_CONTENTS_DETAIL     0x08000000u

typedef struct pc_palette {
    u8  rgb[768];            /* 256 x {r, g, b} from Quake II colormap.pcx   */
    u8  bgr555_lut[32768];   /* fast exact nearest index in 0..254 for 555   */
} pc_palette;

/* Load Quake II's 256-colour palette from pak0.pak, colormap.pcx, or a 768-byte
 * .lmp file, and precompute the 32,768-entry BGR555 -> Q2 index LUT. */
bool pc_palette_load(pc_palette *out, const char *path);

/* Exact nearest index in 0..254 for an 8-bit RGB colour (255 reserved). */
u8 pc_palette_match_rgb(const pc_palette *pal, u8 r, u8 g, u8 b);

/* Convert a 16-bit PSX BGR555 CLUT entry (0x0000 -> transparent index 255). */
Q2PSX_INLINE u8 pc_palette_map_psx15(const pc_palette *pal, u16 c)
{
    if (c == 0)
        return (u8)PC_TRANSPARENT_INDEX;
    return pal->bgr555_lut[c & 0x7FFFu];
}

/* Convert a 16-bit PSX BGR555 CLUT entry for opaque surfaces (0x0000 -> black). */
Q2PSX_INLINE u8 pc_palette_map_psx15_opaque(const pc_palette *pal, u16 c)
{
    return pal->bgr555_lut[c & 0x7FFFu];
}

/* Expand a 5-bit channel to 8-bit by replicating the high 3 bits into the low. */
Q2PSX_INLINE u8 pc_expand5(u16 v)
{
    return (u8)(((v & 0x1Fu) << 3) | ((v & 0x1Fu) >> 2));
}

/* Build a 16-entry or 256-entry index-remap table from PSX BGR555 CLUT words. */
void pc_palette_map_clut(const pc_palette *pal, const u16 *clut, u32 count,
                         u8 *out_indices);
void pc_palette_map_clut_opaque(const pc_palette *pal, const u16 *clut,
                                u32 count, u8 *out_indices);

/* Filesystem & hashing helpers. */
void pc_mkdir_p(const char *path);
void pc_mkdir_parent(const char *filepath);
void pc_sanitize_name(char *s);
void pc_strtolower(char *dst, size_t cap, const char *src);
bool pc_ieq(const char *a, const char *b);
u64  pc_fnv1a64(const void *data, size_t len);

/* Little-endian serialization helpers. */
void pc_put_le16(u8 *p, u16 v);
void pc_put_le32(u8 *p, u32 v);
void pc_put_f32(u8 *p, float v);

/* Write a retail Quake II 8-bit RLE PCX (v5, palette at tail after 0x0C). */
bool pc_write_pcx8(const char *path, u32 w, u32 h, const u8 *px,
                   const u8 rgb_pal[768]);

/* Write a retail Quake II .wal texture (4 RGB-filtered mip levels).
 * `w` and `h` MUST be multiples of 8 (multiples of 16 recommended). */
bool pc_write_wal(const char *path, const char *texname, u32 w, u32 h,
                  const u8 *px, const pc_palette *pal,
                  u32 flags, u32 contents, u32 value);

/* Write a standard 16-bit PCM RIFF/WAVE file. */
bool pc_write_wav16(const char *path, const s16 *pcm, u32 sample_count,
                    u16 channels, u32 sample_rate);

/* Streaming 16-bit PCM WAV writer for long music/CD-DA tracks. */
typedef struct pc_wav_stream {
    FILE *fp;
    u32   samples;
    u16   channels;
    u32   rate;
} pc_wav_stream;

bool pc_wav_open(pc_wav_stream *w, const char *path, u16 channels, u32 rate);
void pc_wav_write_samples(pc_wav_stream *w, const s16 *pcm, u32 count);
void pc_wav_write_raw_le16(pc_wav_stream *w, const u8 *bytes, u32 byte_len);
bool pc_wav_close(pc_wav_stream *w);

/* Quake II 162-entry MD2 vertex normal table (anorms.h). */
#define PC_Q2_NUM_ANORMS 162
extern const float pc_q2_anorms[PC_Q2_NUM_ANORMS][3];
u8 pc_q2_nearest_anorm(float nx, float ny, float nz);

#endif /* Q2PSX_PCPORT_PAL_H */
