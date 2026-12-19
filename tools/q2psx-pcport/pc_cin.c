#include "pc_cin.h"

#include "movie.h"
#include "stx.h"
#include "xa.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define CIN_W          320u
#define CIN_H          240u
#define CIN_PIXELS     (CIN_W * CIN_H)
#define CIN_FPS        14u
#define CIN_AUDIO_RATE 22050u
#define CIN_BAR_TOP    ((CIN_H - Q2_STX_HEIGHT) / 2u) /* 24 px top/bottom */

typedef struct cin_film_route {
    const char *disc_path;
    const char *out_name;
} cin_film_route;

static const cin_film_route k_films[] = {
    /* PAL (SLES-01534) */
    { "Q2DATA/MOVIES/TAKE1BP.STX",  "ntro.cin"  },
    { "Q2DATA/MOVIES/OUTRO1P.STX",  "end.cin"   },
    { "Q2DATA/MOVIES/ROGUEINP.STX", "rogue.cin" },
    /* NTSC (SLUS-00757) */
    { "Q2DATA/MOVIES/TAKE1B.STX",   "ntro.cin"  },
    { "Q2DATA/MOVIES/OUTRO1.STX",   "end.cin"   },
    { "Q2DATA/MOVIES/ROGUEIN1.STX", "rogue.cin" }
};

/* ------------------------------------------------------------------------- */
/* Fast 5-5-5 RGB Median-Cut 255-colour quantizer (index 0 reserved black)   */
/* ------------------------------------------------------------------------- */
typedef struct color_entry {
    u16 key;    /* 15-bit RGB555: (r5<<10)|(g5<<5)|b5 */
    u32 count;
} color_entry;

typedef struct mc_box {
    u32 start;
    u32 len;
    u32 pop;
    u8  rmin, rmax, gmin, gmax, bmin, bmax;
} mc_box;

static int cmp_r5(const void *pa, const void *pb)
{
    int a = (((const color_entry *)pa)->key >> 10) & 31;
    int b = (((const color_entry *)pb)->key >> 10) & 31;
    return a - b;
}

static int cmp_g5(const void *pa, const void *pb)
{
    int a = (((const color_entry *)pa)->key >> 5) & 31;
    int b = (((const color_entry *)pb)->key >> 5) & 31;
    return a - b;
}

static int cmp_b5(const void *pa, const void *pb)
{
    int a = ((const color_entry *)pa)->key & 31;
    int b = ((const color_entry *)pb)->key & 31;
    return a - b;
}

static void box_update(mc_box *bx, const color_entry *ents)
{
    u32 i;
    bx->rmin = bx->gmin = bx->bmin = 31;
    bx->rmax = bx->gmax = bx->bmax = 0;
    bx->pop = 0;
    for (i = 0; i < bx->len; i++) {
        u16 k = ents[bx->start + i].key;
        u8 r = (u8)((k >> 10) & 31u);
        u8 g = (u8)((k >> 5) & 31u);
        u8 b = (u8)(k & 31u);
        if (r < bx->rmin) bx->rmin = r;
        if (r > bx->rmax) bx->rmax = r;
        if (g < bx->gmin) bx->gmin = g;
        if (g > bx->gmax) bx->gmax = g;
        if (b < bx->bmin) bx->bmin = b;
        if (b > bx->bmax) bx->bmax = b;
        bx->pop += ents[bx->start + i].count;
    }
}

typedef struct pal_sort_rec {
    u8  r, g, b;
    u32 lum;
    u32 orig_idx;
} pal_sort_rec;

static int cmp_pal_lum(const void *pa, const void *pb)
{
    const pal_sort_rec *a = (const pal_sort_rec *)pa;
    const pal_sort_rec *b = (const pal_sort_rec *)pb;
    if (a->lum != b->lum)
        return (a->lum < b->lum) ? -1 : 1;
    return (int)a->orig_idx - (int)b->orig_idx;
}

/* Quantize one 320x192 RGB24 image into a 320x240 letterboxed indexed frame +
 * 768-byte RGB palette (index 0 = pure black, indices 1..255 sorted by luma). */
static void quantize_cin_frame(const u8 *rgb192, u8 *out_px240, u8 out_pal[768],
                               u32 hist[32768], color_entry ents[32768],
                               u8 lut[32768])
{
    u32 i, n_ents = 0, n_boxes = 1u;
    mc_box boxes[255];
    pal_sort_rec pre[255];
    u8 remap_box[256];

    memset(hist, 0, 32768u * sizeof(u32));
    for (i = 0; i < Q2_STX_WIDTH * Q2_STX_HEIGHT; i++) {
        u32 r5 = rgb192[i * 3u + 0u] >> 3;
        u32 g5 = rgb192[i * 3u + 1u] >> 3;
        u32 b5 = rgb192[i * 3u + 2u] >> 3;
        u32 key = (r5 << 10) | (g5 << 5) | b5;
        if (key != 0u)
            hist[key]++;
    }

    for (i = 1u; i < 32768u; i++) {
        if (hist[i] > 0) {
            ents[n_ents].key = (u16)i;
            ents[n_ents].count = hist[i];
            n_ents++;
        }
    }

    memset(out_pal, 0, 768);
    memset(lut, 0, 32768);

    if (n_ents == 0) {
        memset(out_px240, 0, CIN_PIXELS);
        return;
    }

    boxes[0].start = 0;
    boxes[0].len = n_ents;
    box_update(&boxes[0], ents);

    while (n_boxes < 255u) {
        u32 best = 0;
        u64 best_score = 0;
        u32 b;

        for (b = 0; b < n_boxes; b++) {
            u32 dr = boxes[b].rmax - boxes[b].rmin;
            u32 dg = boxes[b].gmax - boxes[b].gmin;
            u32 db = boxes[b].bmax - boxes[b].bmin;
            u32 span = dr;
            u64 score;
            if (boxes[b].len <= 1u)
                continue;
            if (dg > span) span = dg;
            if (db > span) span = db;
            score = (u64)span * (u64)boxes[b].pop;
            if (score > best_score) {
                best_score = score;
                best = b;
            }
        }
        if (best_score == 0)
            break;

        {
            mc_box *bx = &boxes[best];
            u32 dr = bx->rmax - bx->rmin;
            u32 dg = bx->gmax - bx->gmin;
            u32 db = bx->bmax - bx->bmin;
            u32 half = bx->pop / 2u;
            u32 acc = 0, split = 1u;

            if (dg >= dr && dg >= db)
                qsort(&ents[bx->start], bx->len, sizeof(color_entry), cmp_g5);
            else if (dr >= db)
                qsort(&ents[bx->start], bx->len, sizeof(color_entry), cmp_r5);
            else
                qsort(&ents[bx->start], bx->len, sizeof(color_entry), cmp_b5);

            for (split = 0; split + 1u < bx->len; split++) {
                acc += ents[bx->start + split].count;
                if (acc >= half) {
                    split++;
                    break;
                }
            }
            if (split == 0) split = 1u;
            if (split >= bx->len) split = bx->len - 1u;

            boxes[n_boxes].start = bx->start + split;
            boxes[n_boxes].len   = bx->len - split;
            bx->len              = split;
            box_update(bx, ents);
            box_update(&boxes[n_boxes], ents);
            n_boxes++;
        }
    }

    /* Compute mean RGB for each box and sort indices 1..n_boxes by luminance
     * so adjacent pixels have nearby indices across frames for tighter Huffman. */
    for (i = 0; i < n_boxes; i++) {
        u64 sr = 0, sg = 0, sb = 0, tot = 0;
        u32 j;
        for (j = 0; j < boxes[i].len; j++) {
            u16 k = ents[boxes[i].start + j].key;
            u32 c = ents[boxes[i].start + j].count;
            sr += (u64)pc_expand5((u16)(k >> 10)) * c;
            sg += (u64)pc_expand5((u16)(k >> 5))  * c;
            sb += (u64)pc_expand5((u16)(k))       * c;
            tot += c;
        }
        pre[i].r = (u8)(tot ? (sr / tot) : 0);
        pre[i].g = (u8)(tot ? (sg / tot) : 0);
        pre[i].b = (u8)(tot ? (sb / tot) : 0);
        pre[i].lum = 30u * pre[i].r + 59u * pre[i].g + 11u * pre[i].b;
        pre[i].orig_idx = i;
    }

    qsort(pre, n_boxes, sizeof(pal_sort_rec), cmp_pal_lum);
    memset(remap_box, 0, sizeof(remap_box));
    for (i = 0; i < n_boxes; i++) {
        u32 pal_idx = i + 1u;
        out_pal[pal_idx * 3u + 0u] = pre[i].r;
        out_pal[pal_idx * 3u + 1u] = pre[i].g;
        out_pal[pal_idx * 3u + 2u] = pre[i].b;
        remap_box[pre[i].orig_idx] = (u8)pal_idx;
    }

    for (i = 0; i < n_boxes; i++) {
        u32 j;
        u8 pidx = remap_box[i];
        for (j = 0; j < boxes[i].len; j++)
            lut[ents[boxes[i].start + j].key] = pidx;
    }

    /* Emit 320x240 letterboxed indexed frame (24 black rows top & bottom). */
    memset(out_px240, 0, CIN_W * CIN_BAR_TOP);
    for (i = 0; i < Q2_STX_WIDTH * Q2_STX_HEIGHT; i++) {
        u32 r5 = rgb192[i * 3u + 0u] >> 3;
        u32 g5 = rgb192[i * 3u + 1u] >> 3;
        u32 b5 = rgb192[i * 3u + 2u] >> 3;
        u32 key = (r5 << 10) | (g5 << 5) | b5;
        out_px240[CIN_W * CIN_BAR_TOP + i] = lut[key];
    }
    memset(out_px240 + CIN_W * (CIN_BAR_TOP + Q2_STX_HEIGHT), 0,
           CIN_W * (CIN_H - CIN_BAR_TOP - Q2_STX_HEIGHT));
}

/* ------------------------------------------------------------------------- */
/* Quake II exact conditional Huffman tree builder (matches cl_cin.c)        */
/* ------------------------------------------------------------------------- */
typedef struct huff_code {
    u64 bits;
    u8  len;
} huff_code;

static void walk_huff_codes(const int nodes[512][2], int node,
                            u64 bits, u8 depth, huff_code out[256])
{
    if (node < 256) {
        out[node].bits = bits;
        out[node].len  = depth;
        return;
    }
    walk_huff_codes(nodes, nodes[node][0], bits, (u8)(depth + 1u), out);
    walk_huff_codes(nodes, nodes[node][1], bits | (1ULL << depth),
                    (u8)(depth + 1u), out);
}

static void build_huff_row(const u8 row[256], huff_code out[256])
{
    int counts[512];
    bool used[512];
    int nodes[512][2];
    int n = 256, i;

    memset(out, 0, 256u * sizeof(huff_code));
    memset(counts, 0, sizeof(counts));
    memset(used, 0, sizeof(used));
    memset(nodes, 0, sizeof(nodes));

    for (i = 0; i < 256; i++)
        counts[i] = row[i];

    while (n < 511) {
        int a = -1, b = -1, best;

        best = 99999999;
        for (i = 0; i < n; i++) {
            if (!used[i] && counts[i] > 0 && counts[i] < best) {
                best = counts[i];
                a = i;
            }
        }
        if (a < 0)
            break;
        used[a] = true;

        best = 99999999;
        for (i = 0; i < n; i++) {
            if (!used[i] && counts[i] > 0 && counts[i] < best) {
                best = counts[i];
                b = i;
            }
        }
        if (b < 0)
            break;
        used[b] = true;

        nodes[n][0] = a;
        nodes[n][1] = b;
        counts[n] = counts[a] + counts[b];
        n++;
    }

    if (n > 256)
        walk_huff_codes(nodes, n - 1, 0ULL, 0u, out);
}

static bool convert_one_film(disc *d, const char *disc_path,
                             const char *out_path, const char *out_name,
                             FILE *csv, pc_cin_stats *stats)
{
    static q2_movie mv;
    static u8 rgb[Q2_STX_WIDTH * Q2_STX_HEIGHT * 3u];
    static u32 hist[32768];
    static color_entry ents[32768];
    static u8 lut[32768];
    const char *base = strrchr(disc_path, '/');
    u32 retail_limit;
    double src_fps;
    u32 out_frames_cap = 256u, out_frames = 0;
    u8 **frame_px = NULL;
    u8 (*frame_pal)[768] = NULL;
    s16 *audio_in = NULL, *audio_22k = NULL;
    u32 audio_in_frames = 0, audio_in_cap = 0, audio_22k_frames = 0;
    u64 *trans = NULL;
    u8 *huff_table = NULL;
    huff_code (*codes)[256] = NULL;
    u8 *comp_buf = NULL;
    FILE *fp = NULL;
    u32 fi, i;
    bool ok = false;

    base = base ? base + 1 : disc_path;
    if (!q2_movie_open(&mv, d, disc_path))
        return false;

    retail_limit = q2_movie_retail_length(base);
    if (retail_limit > 0)
        mv.frame_limit = retail_limit;
    src_fps = mv.fps > 1.0 ? mv.fps : 25.0;

    /* 1. Extract and resample all movie audio (37800 Hz -> 22050 Hz stereo). */
    {
        s16 chunk[XA_FRAMES_PER_SECTOR * XA_CHANNELS * 4u];
        u64 cap_samples = 0;
        if (retail_limit > 1u)
            cap_samples = (u64)((double)(retail_limit - 1u) / src_fps *
                                XA_SAMPLE_RATE) * XA_CHANNELS;
        for (;;) {
            u32 got = q2_movie_audio(&mv, chunk, (u32)Q2PSX_ARRAY_COUNT(chunk));
            u32 fgot;
            if (!got)
                break;
            if (cap_samples && (u64)audio_in_frames * 2u + got > cap_samples)
                got = (u32)(cap_samples - (u64)audio_in_frames * 2u);
            if (!got)
                break;
            fgot = got / 2u;
            if (audio_in_frames + fgot > audio_in_cap) {
                u32 ncap = audio_in_cap ? audio_in_cap * 2u : 262144u;
                while (ncap < audio_in_frames + fgot)
                    ncap *= 2u;
                {
                    s16 *g = (s16 *)realloc(audio_in, (size_t)ncap * 2u * sizeof(s16));
                    if (!g) goto cleanup;
                    audio_in = g;
                    audio_in_cap = ncap;
                }
            }
            memcpy(audio_in + (size_t)audio_in_frames * 2u, chunk,
                   (size_t)fgot * 2u * sizeof(s16));
            audio_in_frames += fgot;
            if (cap_samples && (u64)audio_in_frames * 2u >= cap_samples)
                break;
        }
    }

    /* Resample 37800 Hz -> 22050 Hz (exact 7/12 ratio!). */
    audio_22k_frames = (u32)(((u64)audio_in_frames * 7u) / 12u);
    audio_22k = (s16 *)calloc((size_t)(audio_22k_frames + 4096u) * 2u, sizeof(s16));
    if (!audio_22k)
        goto cleanup;
    for (i = 0; i < audio_22k_frames; i++) {
        u64 num = (u64)i * 12u;
        u32 idx = (u32)(num / 7u);
        u32 frac = (u32)(num % 7u);
        u32 idx1 = (idx + 1u < audio_in_frames) ? (idx + 1u) : (audio_in_frames - 1u);
        int ch;
        for (ch = 0; ch < 2; ch++) {
            s32 a = audio_in[idx * 2u + (u32)ch];
            s32 b = audio_in[idx1 * 2u + (u32)ch];
            audio_22k[i * 2u + (u32)ch] = (s16)(a + ((b - a) * (s32)frac) / 7);
        }
    }
    free(audio_in);
    audio_in = NULL;

    /* 2. Re-open movie cleanly for video decode & resample to 14 fps. */
    if (!q2_movie_open(&mv, d, disc_path))
        goto cleanup;
    if (retail_limit > 0)
        mv.frame_limit = retail_limit;

    frame_px = (u8 **)calloc(out_frames_cap, sizeof(u8 *));
    frame_pal = (u8 (*)[768])calloc(out_frames_cap, 768);
    if (!frame_px || !frame_pal)
        goto cleanup;

    {
        double src_time = 0.0;
        bool have_frame = false;

        /* Decode first source frame */
        while (!q2_movie_finished(&mv)) {
            if (q2_movie_advance(&mv, 1.0 / src_fps, rgb)) {
                have_frame = true;
                break;
            }
        }

        while (have_frame) {
            double target_t = (double)out_frames / (double)CIN_FPS;

            while (src_time + (0.5 / src_fps) < target_t && !q2_movie_finished(&mv)) {
                if (q2_movie_advance(&mv, 1.0 / src_fps, rgb))
                    src_time += 1.0 / src_fps;
            }

            if (out_frames == out_frames_cap) {
                u32 ncap = out_frames_cap * 2u;
                u8 **gpx = (u8 **)realloc(frame_px, (size_t)ncap * sizeof(u8 *));
                u8 (*gpal)[768] = (u8 (*)[768])realloc(frame_pal, (size_t)ncap * 768u);
                if (!gpx || !gpal) {
                    if (gpx) frame_px = gpx;
                    if (gpal) frame_pal = gpal;
                    goto cleanup;
                }
                frame_px = gpx;
                frame_pal = gpal;
                out_frames_cap = ncap;
            }

            frame_px[out_frames] = (u8 *)malloc(CIN_PIXELS);
            if (!frame_px[out_frames])
                goto cleanup;
            quantize_cin_frame(rgb, frame_px[out_frames], frame_pal[out_frames],
                               hist, ents, lut);
            out_frames++;

            if (q2_movie_finished(&mv))
                break;
        }
    }

    if (out_frames == 0)
        goto cleanup;

    /* 3. Compute 256x256 conditional transition frequencies across all frames. */
    trans = (u64 *)calloc(256u * 256u, sizeof(u64));
    huff_table = (u8 *)calloc(256u * 256u, 1);
    codes = (huff_code (*)[256])calloc(256u, 256u * sizeof(huff_code));
    if (!trans || !huff_table || !codes)
        goto cleanup;

    for (fi = 0; fi < out_frames; fi++) {
        const u8 *px = frame_px[fi];
        u32 prev = 0;
        for (i = 0; i < CIN_PIXELS; i++) {
            u32 cur = px[i];
            trans[prev * 256u + cur]++;
            prev = cur;
        }
    }

    for (i = 0; i < 256u; i++) {
        u64 max_c = 0;
        u32 j, nz = 0, last_nz = 0;

        for (j = 0; j < 256u; j++)
            if (trans[i * 256u + j] > max_c)
                max_c = trans[i * 256u + j];
        if (max_c == 0)
            continue;

        for (j = 0; j < 256u; j++) {
            u64 c = trans[i * 256u + j];
            if (c > 0) {
                u64 scaled = (c * 255u + max_c - 1u) / max_c;
                if (scaled < 1u) scaled = 1u;
                if (scaled > 255u) scaled = 255u;
                huff_table[i * 256u + j] = (u8)scaled;
                nz++;
                last_nz = j;
            }
        }
        /* Ensure at least two symbols per active row so Huff1TableInit always
         * constructs an internal root node (numhnodes >= 257). */
        if (nz == 1u)
            huff_table[i * 256u + (last_nz ^ 1u)] = 1u;

        build_huff_row(&huff_table[i * 256u], codes[i]);
    }

    /* 4. Write retail Quake II .cin file! */
    comp_buf = (u8 *)malloc(CIN_PIXELS * 4u + 64u);
    if (!comp_buf)
        goto cleanup;

    pc_mkdir_parent(out_path);
    fp = fopen(out_path, "wb");
    if (!fp)
        goto cleanup;

    {
        u8 hdr[20];
        pc_put_le32(hdr + 0,  CIN_W);
        pc_put_le32(hdr + 4,  CIN_H);
        pc_put_le32(hdr + 8,  CIN_AUDIO_RATE);
        pc_put_le32(hdr + 12, 2u); /* 16-bit */
        pc_put_le32(hdr + 16, 2u); /* stereo */
        fwrite(hdr, 1, sizeof(hdr), fp);
        fwrite(huff_table, 1, 256u * 256u, fp);
    }

    for (fi = 0; fi < out_frames; fi++) {
        const u8 *px = frame_px[fi];
        u8 cmd[4], len_buf[8];
        u32 prev = 0, out_pos = 0, bitpos = 0;
        u8 curbyte = 0;
        u32 a_start, a_end, a_count, a_idx;

        /* Command 1 = new 768-byte RGB palette follows */
        pc_put_le32(cmd, 1u);
        fwrite(cmd, 1, 4, fp);
        fwrite(frame_pal[fi], 1, 768, fp);

        for (i = 0; i < CIN_PIXELS; i++) {
            u32 cur = px[i];
            huff_code hc = codes[prev][cur];
            u8 b;
            for (b = 0; b < hc.len; b++) {
                if ((hc.bits >> b) & 1ULL)
                    curbyte |= (u8)(1u << (bitpos & 7u));
                bitpos++;
                if ((bitpos & 7u) == 0u) {
                    comp_buf[out_pos++] = curbyte;
                    curbyte = 0;
                }
            }
            prev = cur;
        }
        if (bitpos & 7u)
            comp_buf[out_pos++] = curbyte;

        pc_put_le32(len_buf + 0, out_pos + 4u); /* compressed lump length */
        pc_put_le32(len_buf + 4, CIN_PIXELS);   /* uncompressed pixel count */
        fwrite(len_buf, 1, 8, fp);
        fwrite(comp_buf, 1, out_pos, fp);

        /* Exact Quake II cl_cin.c per-frame PCM audio slice */
        a_start = (fi * CIN_AUDIO_RATE) / CIN_FPS;
        a_end   = ((fi + 1u) * CIN_AUDIO_RATE) / CIN_FPS;
        a_count = a_end - a_start;
        for (a_idx = 0; a_idx < a_count; a_idx++) {
            u32 s_i = a_start + a_idx;
            u8 frame_pcm[4] = { 0, 0, 0, 0 };
            if (s_i < audio_22k_frames) {
                pc_put_le16(frame_pcm + 0, (u16)audio_22k[s_i * 2u + 0u]);
                pc_put_le16(frame_pcm + 2, (u16)audio_22k[s_i * 2u + 1u]);
            }
            fwrite(frame_pcm, 1, 4, fp);
        }
    }

    /* EOF sentinel command = 2 */
    {
        u8 eof_cmd[4];
        pc_put_le32(eof_cmd, 2u);
        fwrite(eof_cmd, 1, 4, fp);
    }

    {
        long fsize = ftell(fp);
        if (fclose(fp) == 0) {
            fp = NULL;
            ok = true;
            if (stats) {
                stats->films_written++;
                stats->total_frames += out_frames;
                if (fsize > 0)
                    stats->total_bytes += (u64)fsize;
            }
            if (csv) {
                fprintf(csv, "%s,video/%s,%ux%u,%u,%u,%.2f,%ld\n",
                        base, out_name, (unsigned)CIN_W, (unsigned)CIN_H,
                        (unsigned)CIN_FPS, (unsigned)out_frames,
                        (double)out_frames / (double)CIN_FPS, fsize);
            }
            printf("  cinematic %-12s -> video/%-10s  %4u frames (%.1f s, %.1f MB)\n",
                   base, out_name, (unsigned)out_frames,
                   (double)out_frames / (double)CIN_FPS,
                   (double)(fsize > 0 ? fsize : 0) / (1024.0 * 1024.0));
            fflush(stdout);
        }
    }

cleanup:
    if (fp)
        fclose(fp);
    free(comp_buf);
    free(codes);
    free(huff_table);
    free(trans);
    free(audio_22k);
    free(audio_in);
    if (frame_px) {
        for (fi = 0; fi < out_frames; fi++)
            free(frame_px[fi]);
        free(frame_px);
    }
    free(frame_pal);
    return ok;
}

bool pc_cin_export_all(disc *d, const char *outdir, FILE *csv,
                       pc_cin_stats *stats)
{
    size_t i;

    if (stats)
        memset(stats, 0, sizeof(*stats));

    for (i = 0; i < Q2PSX_ARRAY_COUNT(k_films); i++) {
        char out_path[1024];
        if (!disc_find(d, k_films[i].disc_path))
            continue;
        snprintf(out_path, sizeof(out_path), "%s/video/%s",
                 outdir, k_films[i].out_name);
        convert_one_film(d, k_films[i].disc_path, out_path,
                         k_films[i].out_name, csv, stats);
    }

    return true;
}
