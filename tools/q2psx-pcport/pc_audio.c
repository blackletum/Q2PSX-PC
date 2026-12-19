#include "pc_audio.h"

#include "leveltable.h"
#include "musictable.h"
#include "vag.h"
#include "xa.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static bool extract_map_name(const char *path, char *out, size_t cap)
{
    const char *p = strstr(path, "/LEVELS/");
    const char *q;
    size_t n;
    if (!p)
        return false;
    p += 8;
    q = strchr(p, '/');
    if (!q)
        return false;
    n = (size_t)(q - p);
    if (n == 0 || n + 1 > cap)
        return false;
    memcpy(out, p, n);
    out[n] = '\0';
    return true;
}

/* Strip trailing 11k / 22k rate suffix (e.g. wep_blastf1a22k -> wep_blastf1a). */
static void strip_rate_suffix(char *s)
{
    size_t len = strlen(s);
    if (len > 3u) {
        const char *tail = s + len - 3u;
        if (strcmp(tail, "11k") == 0 || strcmp(tail, "22k") == 0)
            s[len - 3u] = '\0';
    }
}

/* Map PSX VAG name to retail PC Quake II sound/ relative path (no leading sound/). */
static void map_sound_path(const char *raw_name, char *out, size_t cap)
{
    char clean[64];
    const char *rest;

    pc_strtolower(clean, sizeof(clean), raw_name ? raw_name : "unnamed");
    pc_sanitize_name(clean);
    strip_rate_suffix(clean);

    if (strncmp(clean, "wep_", 4) == 0) {
        snprintf(out, cap, "weapons/%s.wav", clean + 4);
        return;
    }
    if (strncmp(clean, "itm_", 4) == 0) {
        snprintf(out, cap, "items/%s.wav", clean + 4);
        return;
    }
    if (strncmp(clean, "msc_", 4) == 0) {
        snprintf(out, cap, "misc/%s.wav", clean + 4);
        return;
    }
    if (strncmp(clean, "amb_", 4) == 0) {
        rest = clean + 4;
        if (strcmp(rest, "butn2") == 0)
            snprintf(out, cap, "switches/butn2.wav");
        else
            snprintf(out, cap, "world/%s.wav", rest);
        return;
    }
    if (strncmp(clean, "pt1__", 5) == 0) {
        snprintf(out, cap, "plats/pt1_%s.wav", clean + 5);
        return;
    }
    if (strncmp(clean, "pla_", 4) == 0) {
        snprintf(out, cap, "player/%s.wav", clean + 4);
        return;
    }
    if (strncmp(clean, "fem_", 4) == 0) {
        snprintf(out, cap, "player/female/%s.wav", clean + 4);
        return;
    }
    if (strncmp(clean, "mal_", 4) == 0) {
        rest = clean + 4;
        if (strncmp(rest, "pn", 2) == 0)
            snprintf(out, cap, "player/male/pain%s.wav", rest + 2);
        else
            snprintf(out, cap, "player/male/%s.wav", rest);
        return;
    }
    if (strncmp(clean, "sol_", 4) == 0) {
        snprintf(out, cap, "soldier/sol%s.wav", clean + 4);
        return;
    }
    if (strncmp(clean, "inf_", 4) == 0) {
        snprintf(out, cap, "infantry/inf%s.wav", clean + 4);
        return;
    }
    if (strncmp(clean, "ber_", 4) == 0) {
        rest = clean + 4;
        if (strcmp(rest, "attack") == 0 || strcmp(rest, "sight") == 0)
            snprintf(out, cap, "berserk/%s.wav", rest);
        else
            snprintf(out, cap, "berserk/ber%s.wav", rest);
        return;
    }
    if (strncmp(clean, "chk_", 4) == 0) {
        snprintf(out, cap, "chick/chk%s.wav", clean + 4);
        return;
    }
    if (strncmp(clean, "fly_", 4) == 0) {
        snprintf(out, cap, "flyer/fly%s.wav", clean + 4);
        return;
    }
    if (strncmp(clean, "gld_", 4) == 0) {
        snprintf(out, cap, "gladiator/%s.wav", clean + 4);
        return;
    }
    if (strncmp(clean, "gun_", 4) == 0) {
        rest = clean + 4;
        if (strcmp(rest, "death1") == 0 || strcmp(rest, "sight1") == 0)
            snprintf(out, cap, "gunner/%s.wav", rest);
        else
            snprintf(out, cap, "gunner/gun%s.wav", rest);
        return;
    }
    if (strncmp(clean, "hov_", 4) == 0) {
        snprintf(out, cap, "hover/hov%s.wav", clean + 4);
        return;
    }
    if (strncmp(clean, "med_", 4) == 0) {
        rest = clean + 4;
        if (strcmp(rest, "idle") == 0)
            snprintf(out, cap, "medic/idle.wav");
        else
            snprintf(out, cap, "medic/med%s.wav", rest);
        return;
    }
    if (strncmp(clean, "par_", 4) == 0) {
        snprintf(out, cap, "parasite/par%s.wav", clean + 4);
        return;
    }
    if (strncmp(clean, "tnk_", 4) == 0) {
        rest = clean + 4;
        if (strncmp(rest, "atck", 4) == 0)
            snprintf(out, cap, "tank/tnk%s.wav", rest);
        else
            snprintf(out, cap, "tank/%s.wav", rest);
        return;
    }
    if (strncmp(clean, "bhv_", 4) == 0) {
        snprintf(out, cap, "bosshovr/%s.wav", clean + 4);
        return;
    }
    if (strncmp(clean, "btk_", 4) == 0) {
        snprintf(out, cap, "bosstank/%s.wav", clean + 4);
        return;
    }
    if (strncmp(clean, "bs3_", 4) == 0) {
        rest = clean + 4;
        if (strcmp(rest, "xfire") == 0 || strcmp(rest, "step1") == 0)
            snprintf(out, cap, "boss3/%s.wav", rest);
        else
            snprintf(out, cap, "boss3/bs3%s.wav", rest);
        return;
    }
    if (strncmp(clean, "mak_", 4) == 0) {
        snprintf(out, cap, "makron/%s.wav", clean + 4);
        return;
    }
    if (strncmp(clean, "insane", 6) == 0) {
        snprintf(out, cap, "insane/%s.wav", clean);
        return;
    }
    if (strncmp(clean, "ara_", 4) == 0) {
        snprintf(out, cap, "arachner/%s.wav", clean + 4);
        return;
    }
    if (strncmp(clean, "bli_", 4) == 0) {
        snprintf(out, cap, "blitz/%s.wav", clean + 4);
        return;
    }
    if (strncmp(clean, "str_", 4) == 0) {
        snprintf(out, cap, "strider/%s.wav", clean + 4);
        return;
    }

    snprintf(out, cap, "psx/%s.wav", clean);
}

typedef struct sound_choice {
    char  rel_path[96];
    char  src_map[32];
    char  src_name[32];
    u32   rate;
    u32   samples;
    s16  *pcm;
} sound_choice;

bool pc_sounds_export_all(disc *d, const char *outdir, FILE *csv,
                          pc_audio_stats *stats)
{
    sound_choice *choices = NULL;
    u32 count = 0, cap = 0, i;
    int f, nf = disc_file_count(d);

    for (f = 0; f < nf; f++) {
        const disc_file *file = disc_file_at(d, f);
        const char *base = strrchr(file->path, '/');
        char map[32], map_lower[32];
        q2_sound_bank bank;
        u32 si;

        base = base ? base + 1 : file->path;
        if (strcmp(base, "COMMON.DAT") != 0)
            continue;
        if (!extract_map_name(file->path, map, sizeof(map)))
            continue;
        pc_strtolower(map_lower, sizeof(map_lower), map);

        if (q2_sound_bank_load(&bank, d, map) != Q2_OK)
            continue;

        for (si = 0; si < bank.count; si++) {
            q2_vag vag;
            char rel[96];
            u32 sample_cap, got;
            s16 *pcm;
            u32 existing = count;

            if (!q2_sound_bank_get(&bank, si, &vag))
                continue;
            sample_cap = (vag.data_size / SPU_BLOCK_SIZE) * SPU_SAMPLES_PER_BLOCK;
            if (!sample_cap)
                continue;

            map_sound_path(vag.name[0] ? vag.name : "unnamed", rel, sizeof(rel));

            for (i = 0; i < count; i++) {
                if (strcmp(choices[i].rel_path, rel) == 0) {
                    existing = i;
                    break;
                }
            }

            /* Already have an equal or higher sample-rate copy? Skip decode. */
            if (existing < count &&
                (choices[existing].rate > vag.sample_rate ||
                 (choices[existing].rate == vag.sample_rate &&
                  choices[existing].samples >= sample_cap))) {
                if (stats)
                    stats->sounds_deduped++;
                continue;
            }

            pcm = (s16 *)malloc((size_t)sample_cap * sizeof(s16));
            if (!pcm)
                continue;
            got = q2_spu_adpcm_decode(vag.body, vag.data_size, pcm, sample_cap);
            if (!got) {
                free(pcm);
                continue;
            }

            if (existing < count) {
                free(choices[existing].pcm);
                choices[existing].pcm = pcm;
                choices[existing].samples = got;
                choices[existing].rate = vag.sample_rate;
                snprintf(choices[existing].src_map, sizeof(choices[0].src_map), "%s", map_lower);
                snprintf(choices[existing].src_name, sizeof(choices[0].src_name), "%s", vag.name);
                if (stats)
                    stats->sounds_deduped++;
            } else {
                if (count == cap) {
                    u32 ncap = cap ? cap * 2u : 256u;
                    sound_choice *g = (sound_choice *)realloc(choices, (size_t)ncap * sizeof(*g));
                    if (!g) {
                        free(pcm);
                        continue;
                    }
                    choices = g;
                    cap = ncap;
                }
                snprintf(choices[count].rel_path, sizeof(choices[0].rel_path), "%s", rel);
                snprintf(choices[count].src_map, sizeof(choices[0].src_map), "%s", map_lower);
                snprintf(choices[count].src_name, sizeof(choices[0].src_name), "%s", vag.name);
                choices[count].rate = vag.sample_rate;
                choices[count].samples = got;
                choices[count].pcm = pcm;
                count++;
            }
        }
        q2_sound_bank_free(&bank);
    }

    for (i = 0; i < count; i++) {
        char path[1024];
        snprintf(path, sizeof(path), "%s/sound/%s", outdir, choices[i].rel_path);
        if (pc_write_wav16(path, choices[i].pcm, choices[i].samples, 1, choices[i].rate)) {
            if (stats)
                stats->sounds_written++;
            if (csv) {
                fprintf(csv, "%s,%s,sound/%s,%u,%u,%.2f\n",
                        choices[i].src_map, choices[i].src_name,
                        choices[i].rel_path, (unsigned)choices[i].rate,
                        (unsigned)choices[i].samples,
                        (double)choices[i].samples / (double)choices[i].rate);
            }
        }
        free(choices[i].pcm);
    }

    free(choices);
    return true;
}

/* Linearly resample 37800 Hz stereo PCM to 44100 Hz stereo PCM (exact 6:7 ratio!). */
static u32 resample_37800_to_44100(const s16 *in_pcm, u32 in_frames,
                                   s16 *out_pcm, u32 out_cap)
{
    /* 44100 / 37800 = 7 / 6 exactly! */
    u32 out_frames = (u32)(((u64)in_frames * 7u) / 6u);
    u32 i;

    if (out_frames > out_cap)
        out_frames = out_cap;
    for (i = 0; i < out_frames; i++) {
        u64 num = (u64)i * 6u;
        u32 idx = (u32)(num / 7u);
        u32 frac = (u32)(num % 7u);
        u32 idx1 = (idx + 1u < in_frames) ? (idx + 1u) : (in_frames - 1u);
        int ch;
        for (ch = 0; ch < 2; ch++) {
            s32 a = in_pcm[idx * 2u + (u32)ch];
            s32 b = in_pcm[idx1 * 2u + (u32)ch];
            out_pcm[i * 2u + (u32)ch] = (s16)(a + ((b - a) * (s32)frac) / 7);
        }
    }
    return out_frames;
}

bool pc_music_export_all(disc *d, const q2_build_id *id, const char *outdir,
                         FILE *csv, pc_audio_stats *stats)
{
    char letter;
    u32 track_id = 2u; /* musictable.h: ids 2..21 are QUAKE_A..E ch 0..3 */
    u64 seen_hashes[24];
    u32 seen_count = 0;
    int t, nt = disc_track_count(d);

    for (letter = 'A'; letter <= 'E'; letter++) {
        u8 ch;
        for (ch = 0; ch < XAI_CHANNEL_COUNT; ch++, track_id++) {
            q2_xa_track track;
            q2_xa_decoder dec;
            s16 *raw = NULL;
            u32 raw_frames = 0, raw_cap = 0;
            s16 chunk[XA_FRAMES_PER_SECTOR * XA_CHANNELS];
            u32 cursor = 0, got;
            u64 h;
            u32 k;
            bool dup = false;
            char path[1024];

            if (q2_xa_track_open(&track, d, letter, ch) != Q2_OK)
                continue;

            q2_xa_decoder_reset(&dec);
            while ((got = q2_xa_track_read(&track, &dec, &cursor, chunk,
                                           (u32)Q2PSX_ARRAY_COUNT(chunk))) > 0) {
                u32 fcount = got / 2u;
                if (raw_frames + fcount > raw_cap) {
                    u32 ncap = raw_cap ? raw_cap * 2u : 262144u;
                    while (ncap < raw_frames + fcount)
                        ncap *= 2u;
                    {
                        s16 *g = (s16 *)realloc(raw, (size_t)ncap * 2u * sizeof(s16));
                        if (!g) {
                            free(raw);
                            raw = NULL;
                            break;
                        }
                        raw = g;
                        raw_cap = ncap;
                    }
                }
                memcpy(raw + (size_t)raw_frames * 2u, chunk,
                       (size_t)fcount * 2u * sizeof(s16));
                raw_frames += fcount;
            }
            if (!raw || raw_frames == 0) {
                free(raw);
                continue;
            }

            h = pc_fnv1a64(raw, (size_t)raw_frames * 2u * sizeof(s16));
            for (k = 0; k < seen_count; k++) {
                if (seen_hashes[k] == h) {
                    dup = true;
                    break;
                }
            }
            if (!dup && seen_count < 24u)
                seen_hashes[seen_count++] = h;

            /* Write standard 44100 Hz 16-bit stereo WAV named trackNN.wav so
             * Quake II source ports (Yamagi/Q2Pro) can play track ids directly! */
            {
                u32 out_cap = (u32)(((u64)raw_frames * 7u) / 6u) + 8u;
                s16 *resampled = (s16 *)malloc((size_t)out_cap * 2u * sizeof(s16));
                if (resampled) {
                    u32 out_frames = resample_37800_to_44100(raw, raw_frames,
                                                             resampled, out_cap);
                    snprintf(path, sizeof(path), "%s/music/track%02u.wav",
                             outdir, (unsigned)track_id);
                    if (pc_write_wav16(path, resampled, out_frames * 2u, 2, 44100u)) {
                        if (stats)
                            stats->music_written++;
                        if (csv) {
                            fprintf(csv, "music,QUAKE_%c_ch%u,music/track%02u.wav,44100,%u,%.2f%s\n",
                                    letter, (unsigned)ch, (unsigned)track_id,
                                    (unsigned)out_frames,
                                    (double)out_frames / 44100.0,
                                    dup ? " (duplicate_stream)" : "");
                        }
                    }
                    free(resampled);
                }
            }
            free(raw);
        }
    }

    /* Export Red Book CD-DA audio tracks (e.g., track 2 bonus soundtrack). */
    for (t = 0; t < nt; t++) {
        const cd_track *tr = disc_track(d, t);
        pc_wav_stream ws;
        char path[1024];
        u32 s;

        if (!tr || tr->type != CD_TRACK_AUDIO)
            continue;
        snprintf(path, sizeof(path), "%s/music/cdda_track%02d.wav",
                 outdir, tr->number);
        if (!pc_wav_open(&ws, path, 2, 44100u))
            continue;
        for (s = 0; s < tr->length_sectors; s++) {
            u8 raw[2352];
            if (disc_read_raw_sector(d, tr->start_lba + s, raw) != Q2_OK)
                break;
            pc_wav_write_raw_le16(&ws, raw, sizeof(raw));
        }
        pc_wav_close(&ws);
        if (stats)
            stats->cdda_written++;
        if (csv) {
            fprintf(csv, "cdda,track%02d,music/cdda_track%02d.wav,44100,%u,%.2f\n",
                    tr->number, tr->number, (unsigned)(ws.samples / 2u),
                    (double)ws.samples / (2.0 * 44100.0));
        }
    }

    /* Write per-level retail music playlist manifest from leveltable.h. */
    if (id) {
        q2_level_table lt;
        if (q2_level_table_load(&lt, d, id) == Q2_OK) {
            char ppath[1024];
            FILE *fp;
            snprintf(ppath, sizeof(ppath), "%s/music/playlists.txt", outdir);
            pc_mkdir_parent(ppath);
            fp = fopen(ppath, "w");
            if (fp) {
                u32 li;
                fprintf(fp, "# Quake II PSX retail music playlists (track02.wav .. track21.wav)\n");
                fprintf(fp, "# map         display          tracks (loops)\n");
                for (li = 0; li < lt.count; li++) {
                    const q2_level_entry *e = &lt.entries[li];
                    char low[32];
                    int cur = -1, step, tid;
                    if (e->is_placeholder || !e->directory[0])
                        continue;
                    pc_strtolower(low, sizeof(low), e->directory);
                    fprintf(fp, "%-12s  %-15s ", low, e->display);
                    for (step = 0; step < 7; step++) {
                        tid = q2_level_playlist_next(e, &cur);
                        if (tid < 0)
                            break;
                        fprintf(fp, "%s%02d", step ? "," : "", tid);
                    }
                    fprintf(fp, "\n");
                }
                fclose(fp);
            }
            q2_level_table_free(&lt);
        }
    }

    return true;
}
