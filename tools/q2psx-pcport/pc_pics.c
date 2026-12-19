#include "pc_pics.h"

#include "hudtables.h"
#include "icontable.h"
#include "vram.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define SP2_IDENT      0x32534449u /* "IDS2" */
#define SP2_VERSION    2u
#define SUBCLUT_4BPP_MAX 8u

static u32 clut8_distinct_subs(const u16 entries[Q2_VRAM_CLUT8_ENTRIES])
{
    u32 i, j, distinct = 0;
    for (i = 0; i < 16u; i++) {
        bool dup = false;
        for (j = 0; j < i; j++) {
            if (memcmp(&entries[i * 16u], &entries[j * 16u], 16u * sizeof(u16)) == 0) {
                dup = true;
                break;
            }
        }
        if (!dup)
            distinct++;
    }
    return distinct;
}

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

/* Decode a named 4bpp standalone VRAM image to expanded 1-byte-per-texel indices (0..15). */
static u8 *decode_standalone_4bpp(disc *d, const char *map, const char *img_name,
                                  u32 *out_w, u32 *out_h)
{
    q2_vram_section vs;
    u32 i;
    u8 *result = NULL;

    if (q2_vram_load(&vs, d, map) != Q2_OK)
        return NULL;

    for (i = vs.texpage_count; i < vs.image_count; i++) {
        const q2_vram_image *img = &vs.images[i];
        size_t need, got = 0;
        u8 *raw;
        u32 texw, x, y;

        if (!img->name || !pc_ieq(img->name, img_name))
            continue;
        need = q2_vram_decoded_size(&vs, i);
        if (!need || need != (size_t)img->width * img->height)
            break;
        raw = (u8 *)malloc(need);
        if (!raw)
            break;
        if (q2_vram_decode(&vs, i, raw, need, &got) != Q2_OK || got != need) {
            free(raw);
            break;
        }
        texw = (u32)img->width * 2u;
        result = (u8 *)malloc((size_t)texw * img->height);
        if (result) {
            for (y = 0; y < img->height; y++) {
                const u8 *row = raw + (size_t)y * img->width;
                for (x = 0; x < texw; x++)
                    result[(size_t)y * texw + x] =
                        (u8)((row[x >> 1] >> ((x & 1u) * 4u)) & 0x0Fu);
            }
            *out_w = texw;
            *out_h = img->height;
        }
        free(raw);
        break;
    }

    q2_vram_free(&vs);
    return result;
}

/* Map a 4bpp tile using a built-in HUD palette id, keeping index 0 (or BGR555 0) transparent. */
static void map_hud_palette(const q2_hud_tables *hud, u32 pal_id,
                            const pc_palette *pal, u8 out_q2[16])
{
    const q2_hud_palette *hp = q2_hud_palette_get(hud, pal_id);
    u32 i;

    if (!hp) {
        out_q2[0] = (u8)PC_TRANSPARENT_INDEX;
        for (i = 1u; i < 16u; i++) {
            u8 g = (u8)(i * 17u);
            out_q2[i] = pc_palette_match_rgb(pal, g, g, g);
        }
        return;
    }
    for (i = 0; i < 16u; i++) {
        u16 c = hp->entry[i];
        /* In PSX HUD palettes, colour 0x0000 (or RGB 0,0,0 with no STP) is transparent. */
        if (c == 0u || (i == 0u && (c & 0x7FFFu) == 0u))
            out_q2[i] = (u8)PC_TRANSPARENT_INDEX;
        else
            out_q2[i] = pc_palette_map_psx15(pal, c);
    }
}

/* Build retail Quake II 128x128 pics/conchars.pcx from chars.lbm + hudtables. */
static bool export_conchars_and_sprites(disc *d, const q2_hud_tables *hud,
                                        const char *outdir, const pc_palette *pal,
                                        FILE *csv, pc_pics_stats *stats)
{
    u32 cw = 0, ch = 0;
    u8 *chars = decode_standalone_4bpp(d, "BASE1", "chars.lbm", &cw, &ch);
    u8 conchars[128 * 128];
    u8 pal_norm[16], pal_alt[16];
    char path[1024];
    u32 c;

    if (!chars || cw < 256u || ch < 128u) {
        free(chars);
        return false;
    }

    map_hud_palette(hud, Q2_HUD_PALETTE_FONT, pal, pal_norm);
    /* Build classic Quake II green high-bit console font palette (rows 8..15)
     * from the primary PSX font ramp so highlighted HUD/menu text matches PC Q2. */
    {
        const q2_hud_palette *hp = q2_hud_palette_get(hud, Q2_HUD_PALETTE_FONT);
        u32 i;
        for (i = 0; i < 16u; i++) {
            u16 col = hp ? hp->entry[i] : 0u;
            if (!hp || col == 0u || (i == 0u && (col & 0x7FFFu) == 0u)) {
                pal_alt[i] = (u8)PC_TRANSPARENT_INDEX;
            } else {
                u32 r = pc_expand5((u16)(col));
                u32 g = pc_expand5((u16)(col >> 5));
                u32 b = pc_expand5((u16)(col >> 10));
                u32 lum = (r * 30u + g * 59u + b * 11u) / 100u;
                u32 gr = (lum * 30u) / 100u;
                u32 gg = (lum * 105u) / 100u;
                u32 gb = (lum * 25u) / 100u;
                if (gg > 255u) gg = 255u;
                pal_alt[i] = pc_palette_match_rgb(pal, (u8)gr, (u8)gg, (u8)gb);
            }
        }
    }
    memset(conchars, (int)PC_TRANSPARENT_INDEX, sizeof(conchars));

    /* ASCII 32..123 -> normal (rows 2..7) and high-bit green/alt (rows 10..15). */
    for (c = 0; c < Q2_HUD_GLYPH_COUNT; c++) {
        u32 code = Q2_HUD_GLYPH_FIRST + c;
        u32 u = hud->glyph[c].u;
        u32 v_raw = hud->glyph[c].v;
        u32 v;
        u32 gx = (code & 15u) * 8u;
        u32 gy = (code >> 4) * 8u;
        u32 gy_alt = ((code + 128u) >> 4) * 8u;
        u32 x, y;

        /* '@' (64) is mapped to (0,0) blank in PSX markup; skip if v < 128. */
        if (v_raw < 128u)
            continue;
        v = v_raw - 128u;
        if (u + 8u > cw || v + 8u > ch)
            continue;

        for (y = 0; y < 8u; y++) {
            for (x = 0; x < 8u; x++) {
                u8 nib = chars[(v + y) * cw + (u + x)];
                conchars[(gy + y) * 128u + (gx + x)] = pal_norm[nib];
                conchars[(gy_alt + y) * 128u + (gx + x)] = pal_alt[nib];
            }
        }
    }

    /* Export the authentic 16x16 PSX crosshair sprite at (u=0, v=0x88 -> row 8)
     * in chars.lbm (see src/game/hud.c:503). */
    {
        u8 ch1[16 * 16];
        u32 x, y;
        for (y = 0; y < 16u; y++) {
            for (x = 0; x < 16u; x++) {
                u8 nib = chars[(8u + y) * cw + x];
                ch1[y * 16u + x] = pal_norm[nib];
            }
        }
        snprintf(path, sizeof(path), "%s/pics/ch1.pcx", outdir);
        if (pc_write_pcx8(path, 16, 16, ch1, pal->rgb)) {
            stats->hud_pics++;
            if (csv)
                fprintf(csv, "base1,pics/ch1.pcx,chars.lbm,16,16,crosshair\n");
        }
    }

    snprintf(path, sizeof(path), "%s/pics/conchars.pcx", outdir);
    if (pc_write_pcx8(path, 128, 128, conchars, pal->rgb)) {
        stats->hud_pics++;
        if (csv)
            fprintf(csv, "base1,pics/conchars.pcx,chars.lbm,128,128,font\n");
    }

    /* Build retail Quake II sprites/s_flare.sp2 from chars.lbm's 8 glow/box tiles. */
    {
        u8 pal_box[16];
        u8 sp2_hdr[12];
        u8 sp2_frames[Q2_HUD_BOX_LEVELS][80];
        u32 nframes = 0;
        u32 b;
        FILE *fp;

        map_hud_palette(hud, Q2_HUD_PALETTE_BOX, pal, pal_box);
        for (b = 0; b < Q2_HUD_BOX_LEVELS; b++) {
            u32 u = hud->box[b].u;
            u32 v_raw = hud->box[b].v;
            u32 v, x, y;
            u8 tile[16 * 16];
            char rel[64];

            if (v_raw < 128u)
                continue;
            v = v_raw - 128u;
            if (u + 16u > cw || v + 16u > ch)
                continue;

            for (y = 0; y < 16u; y++) {
                for (x = 0; x < 16u; x++) {
                    u8 nib = chars[(v + y) * cw + (u + x)];
                    tile[y * 16u + x] = pal_box[nib];
                }
            }
            snprintf(rel, sizeof(rel), "sprites/s_flare_%u.pcx", (unsigned)nframes);
            snprintf(path, sizeof(path), "%s/%s", outdir, rel);
            if (pc_write_pcx8(path, 16, 16, tile, pal->rgb)) {
                memset(sp2_frames[nframes], 0, 80);
                pc_put_le32(sp2_frames[nframes] + 0, 16u);
                pc_put_le32(sp2_frames[nframes] + 4, 16u);
                pc_put_le32(sp2_frames[nframes] + 8, 8u);
                pc_put_le32(sp2_frames[nframes] + 12, 8u);
                snprintf((char *)(sp2_frames[nframes] + 16), 64, "%s", rel);
                nframes++;
            }
        }
        if (nframes > 0) {
            snprintf(path, sizeof(path), "%s/sprites/s_flare.sp2", outdir);
            pc_mkdir_parent(path);
            fp = fopen(path, "wb");
            if (fp) {
                pc_put_le32(sp2_hdr + 0, SP2_IDENT);
                pc_put_le32(sp2_hdr + 4, SP2_VERSION);
                pc_put_le32(sp2_hdr + 8, nframes);
                fwrite(sp2_hdr, 1, sizeof(sp2_hdr), fp);
                fwrite(sp2_frames, 80, nframes, fp);
                fclose(fp);
                stats->sprites++;
                if (csv)
                    fprintf(csv, "base1,sprites/s_flare.sp2,chars.lbm,16,16,sprite_%u_frames\n",
                            (unsigned)nframes);
            }
        }
    }

    free(chars);
    return true;
}

/* Retail baseq2 HUD pic names keyed by icontable rect index (== item effect id). */
typedef struct hud_icon_route {
    u32         rect_index;
    const char *pic_name;
    u32         override_pal; /* 0 = use rect->id, nonzero = retail statusbar palette */
} hud_icon_route;

static const hud_icon_route k_hud_icons[] = {
    {  1, "w_blaster",         0 },
    {  2, "w_shotgun",         0 },
    {  3, "w_sshotgun",        0 },
    {  4, "w_machinegun",      0 },
    {  5, "w_chaingun",        0 },
    {  6, "w_hgrenade",        0 },
    {  7, "w_glauncher",       0 },
    {  8, "w_rlauncher",       0 },
    {  9, "w_hyperblaster",    0 },
    { 10, "w_railgun",         0 },
    { 11, "w_bfg",             0 },
    { 17, "k_ambomb",          0 },
    { 18, "a_shells",          0 },
    { 19, "a_bullets",         0 },
    { 20, "a_grenades",        0 },
    { 21, "a_rockets",         0 },
    { 22, "a_cells",           0 },
    { 23, "a_slugs",           0 },
    { 26, "i_bodyarmor",       0 },
    { 27, "i_combatarmor",     0 },
    { 28, "i_jacketarmor",     0 },
    { 29, "i_armorshard",      0 },
    { 30, "i_powershield",     0 },
    { 31, "i_powerscreen",     0 },
    { 32, "p_megahealth",      0 },
    { 33, "p_adrenaline",      0 },
    { 34, "i_health",         38 }, /* statusbar.h: health cross uses palette 38 */
    { 35, "i_largehealth",     0 },
    { 36, "i_stimpack",        0 },
    { 37, "i_pack",            0 },
    { 38, "p_bandolier",       0 },
    { 39, "p_silencer",        0 },
    { 40, "p_quad",            0 },
    { 41, "p_invulnerability", 0 },
    { 42, "p_envirosuit",      0 },
    { 43, "p_rebreather",      0 },
    { 44, "k_bluekey",         0 },
    { 45, "k_redkey",          0 },
    { 46, "k_security",        0 },
    { 48, "k_comhead",         0 },
    { 50, "k_purplepyramid",   0 },
    { 51, "k_pyramid",         0 },
    { 52, "k_datacd",          0 },
    { 53, "k_dataspin",        0 },
    { 54, "k_greenkey",        0 },
    { 55, "k_yellowkey",       0 },
    { 56, "k_whitekey",        0 }
};

static bool export_hud_sheet(disc *d, const q2_hud_tables *hud,
                             const q2_icon_tables *icons, const char *outdir,
                             const pc_palette *pal, FILE *csv,
                             pc_pics_stats *stats)
{
    u32 sw = 0, sh = 0;
    u8 *sheet = decode_standalone_4bpp(d, "BASE1", "qk_menu.lbm", &sw, &sh);
    u8 pal_num[16], pal_anum[16];
    char path[1024];
    u32 digit;
    size_t i;

    if (!sheet || sw < 256u || sh < 216u) {
        free(sheet);
        return false;
    }

    /* 1. Large HUD numerals (num_0..9, num_minus, anum_0..9, anum_minus). */
    map_hud_palette(hud, 8u, pal, pal_num);  /* statusbar.h: normal cyan-white */
    map_hud_palette(hud, 7u, pal, pal_anum); /* statusbar.h: alert red */

    for (digit = 0; digit < 11u; digit++) {
        u32 u = (digit < 10u) ? (digit * 24u) : 0u;
        u32 v = (digit < 10u) ? 168u : 192u;
        u8 px_n[24 * 24], px_a[24 * 24];
        u32 x, y;
        char stem[16];

        if (u + 24u > sw || v + 24u > sh)
            continue;
        for (y = 0; y < 24u; y++) {
            for (x = 0; x < 24u; x++) {
                u8 nib = sheet[(v + y) * sw + (u + x)];
                px_n[y * 24u + x] = pal_num[nib];
                px_a[y * 24u + x] = pal_anum[nib];
            }
        }
        if (digit < 10u)
            snprintf(stem, sizeof(stem), "%u", (unsigned)digit);
        else
            snprintf(stem, sizeof(stem), "minus");

        snprintf(path, sizeof(path), "%s/pics/num_%s.pcx", outdir, stem);
        if (pc_write_pcx8(path, 24, 24, px_n, pal->rgb)) {
            stats->hud_pics++;
            if (csv)
                fprintf(csv, "base1,pics/num_%s.pcx,qk_menu.lbm,24,24,hud_numeral\n", stem);
        }
        snprintf(path, sizeof(path), "%s/pics/anum_%s.pcx", outdir, stem);
        if (pc_write_pcx8(path, 24, 24, px_a, pal->rgb)) {
            stats->hud_pics++;
            if (csv)
                fprintf(csv, "base1,pics/anum_%s.pcx,qk_menu.lbm,24,24,hud_numeral_alert\n", stem);
        }
    }

    /* 2. Named HUD icons from icontable.h. */
    for (i = 0; i < Q2PSX_ARRAY_COUNT(k_hud_icons); i++) {
        const q2_icon_rect *r = q2_icon_rect_get(icons, k_hud_icons[i].rect_index);
        u8 ipal[16];
        u8 *px;
        u32 pal_id, x, y;

        if (!r || r->w < 4u || r->h < 4u)
            continue;
        if ((u32)r->u + r->w > sw || (u32)r->v + r->h > sh)
            continue;

        pal_id = k_hud_icons[i].override_pal ? k_hud_icons[i].override_pal : (u32)r->id;
        map_hud_palette(hud, pal_id, pal, ipal);

        px = (u8 *)malloc((size_t)r->w * r->h);
        if (!px)
            continue;
        for (y = 0; y < r->h; y++)
            for (x = 0; x < r->w; x++)
                px[y * r->w + x] = ipal[sheet[((u32)r->v + y) * sw + ((u32)r->u + x)]];

        snprintf(path, sizeof(path), "%s/pics/%s.pcx", outdir, k_hud_icons[i].pic_name);
        if (pc_write_pcx8(path, r->w, r->h, px, pal->rgb)) {
            stats->hud_pics++;
            if (csv) {
                fprintf(csv, "base1,pics/%s.pcx,qk_menu.lbm[%u],%u,%u,hud_icon\n",
                        k_hud_icons[i].pic_name, (unsigned)k_hud_icons[i].rect_index,
                        (unsigned)r->w, (unsigned)r->h);
            }
        }
        free(px);
    }

    free(sheet);
    return true;
}

/* ------------------------------------------------------------------------- */
/* Standalone VRAM screens & sheets across all 49 maps (deduplicated)        */
/* ------------------------------------------------------------------------- */
typedef struct pic_seen_rec {
    u64  hash;
    char name[64];
} pic_seen_rec;

static bool seen_has_hash(const pic_seen_rec *arr, u32 count, u64 h)
{
    u32 i;
    for (i = 0; i < count; i++)
        if (arr[i].hash == h)
            return true;
    return false;
}

static bool seen_has_name(const pic_seen_rec *arr, u32 count, const char *name)
{
    u32 i;
    for (i = 0; i < count; i++)
        if (strcmp(arr[i].name, name) == 0)
            return true;
    return false;
}

static void clean_lbm_stem(const char *raw, char *out, size_t cap)
{
    char tmp[64];
    char *p;

    pc_strtolower(tmp, sizeof(tmp), raw ? raw : "unnamed");
    p = strstr(tmp, ".lbm");
    if (p)
        *p = '\0';
    pc_sanitize_name(tmp);
    snprintf(out, cap, "%s", tmp);
}

bool pc_pics_export_all(disc *d, const q2_build_id *id, const char *outdir,
                        const pc_palette *pal, FILE *csv,
                        pc_pics_stats *stats)
{
    q2_hud_tables hud;
    q2_icon_tables icons;
    bool have_hud = false, have_icons = false;
    pic_seen_rec *seen = NULL;
    u32 seen_count = 0, seen_cap = 0;
    bool wrote_conback = false, wrote_quit = false, wrote_loading = false;
    int f, nf = disc_file_count(d);

    memset(&hud, 0, sizeof(hud));
    memset(&icons, 0, sizeof(icons));
    if (stats)
        memset(stats, 0, sizeof(*stats));

    if (id && q2_hud_tables_load(&hud, d, id) == Q2_OK)
        have_hud = true;
    if (id && q2_icon_tables_load(&icons, d, id) == Q2_OK)
        have_icons = true;

    if (have_hud)
        export_conchars_and_sprites(d, &hud, outdir, pal, csv, stats);
    if (have_hud && have_icons)
        export_hud_sheet(d, &hud, &icons, outdir, pal, csv, stats);

    /* Walk all 49 maps for standalone VRAM images (screens, logos, menus). */
    for (f = 0; f < nf; f++) {
        const disc_file *file = disc_file_at(d, f);
        const char *base = strrchr(file->path, '/');
        char map[32], map_lower[32];
        q2_vram_section vs;
        u32 i;

        base = base ? base + 1 : file->path;
        if (strcmp(base, "COMMON.DAT") != 0)
            continue;
        if (!extract_map_name(file->path, map, sizeof(map)))
            continue;
        pc_strtolower(map_lower, sizeof(map_lower), map);

        if (q2_vram_load(&vs, d, map) != Q2_OK)
            continue;

        for (i = vs.texpage_count; i < vs.image_count; i++) {
            const q2_vram_image *img = &vs.images[i];
            u16 entries[Q2_VRAM_CLUT8_ENTRIES];
            u8 *raw;
            size_t need, got = 0;
            char stem[64];

            need = q2_vram_decoded_size(&vs, i);
            if (!need || need != (size_t)img->width * img->height)
                continue;
            raw = (u8 *)malloc(need);
            if (!raw)
                continue;
            if (q2_vram_decode(&vs, i, raw, need, &got) != Q2_OK || got != need ||
                !q2_vram_get_clut8(&vs, i - vs.texpage_count, entries)) {
                free(raw);
                continue;
            }

            clean_lbm_stem(img->name, stem, sizeof(stem));

            if (clut8_distinct_subs(entries) <= SUBCLUT_4BPP_MAX) {
                u32 texw = (u32)img->width * 2u;
                u32 texh = img->height;
                u8 *px = (u8 *)malloc((size_t)texw * texh);
                u32 sub;

                if (px) {
                    for (sub = 0; sub < 16u; sub++) {
                        bool dup_sub = false, flat = true;
                        u32 j, x, y;
                        u8 q2map[16];
                        u64 h;
                        char name[64], final_name[64], path[1024];

                        for (j = 0; j < sub; j++) {
                            if (memcmp(&entries[sub * 16u], &entries[j * 16u],
                                       16u * sizeof(u16)) == 0) {
                                dup_sub = true;
                                break;
                            }
                        }
                        if (dup_sub)
                            continue;
                        for (j = 1u; j < 16u; j++) {
                            if (entries[sub * 16u + j] != entries[sub * 16u]) {
                                flat = false;
                                break;
                            }
                        }
                        if (flat)
                            continue;

                        pc_palette_map_clut_opaque(pal, &entries[sub * 16u], 16u, q2map);
                        for (y = 0; y < texh; y++) {
                            const u8 *srow = raw + (size_t)y * img->width;
                            for (x = 0; x < texw; x++) {
                                u8 nib = (u8)((srow[x >> 1] >> ((x & 1u) * 4u)) & 0x0Fu);
                                px[(size_t)y * texw + x] = q2map[nib];
                            }
                        }

                        {
                            u32 meta[2] = { texw, texh };
                            h = pc_fnv1a64(meta, sizeof(meta)) ^
                                pc_fnv1a64(px, (size_t)texw * texh);
                        }
                        if (seen_has_hash(seen, seen_count, h)) {
                            stats->deduped++;
                            continue;
                        }

                        snprintf(name, sizeof(name), "%s_c%u", stem, (unsigned)sub);
                        snprintf(final_name, sizeof(final_name), "%s", name);
                        if (seen_has_name(seen, seen_count, final_name))
                            snprintf(final_name, sizeof(final_name), "%s_%s", name, map_lower);
                        {
                            u32 k = 2;
                            while (seen_has_name(seen, seen_count, final_name))
                                snprintf(final_name, sizeof(final_name), "%s_%s_%u",
                                         name, map_lower, (unsigned)k++);
                        }

                        if (seen_count == seen_cap) {
                            u32 ncap = seen_cap ? seen_cap * 2u : 128u;
                            pic_seen_rec *g = (pic_seen_rec *)realloc(seen, (size_t)ncap * sizeof(*g));
                            if (g) { seen = g; seen_cap = ncap; }
                        }
                        if (seen_count < seen_cap) {
                            seen[seen_count].hash = h;
                            snprintf(seen[seen_count].name, sizeof(seen[0].name), "%s", final_name);
                            seen_count++;
                        }

                        snprintf(path, sizeof(path), "%s/pics/psx/%s.pcx", outdir, final_name);
                        if (pc_write_pcx8(path, texw, texh, px, pal->rgb)) {
                            stats->standalone_pics++;
                            if (csv)
                                fprintf(csv, "%s,pics/psx/%s.pcx,%s,%u,%u,standalone_4bpp\n",
                                        map_lower, final_name, img->name,
                                        (unsigned)texw, (unsigned)texh);
                        }
                    }
                    free(px);
                }
            } else {
                u32 w = img->width, h_img = img->height;
                u8 *px = (u8 *)malloc((size_t)w * h_img);
                u8 q2map[256];
                u32 k;
                u64 h;
                char final_name[64], path[1024];

                if (px) {
                    pc_palette_map_clut_opaque(pal, entries, 256u, q2map);
                    for (k = 0; k < w * h_img; k++)
                        px[k] = q2map[raw[k]];

                    {
                        u32 meta[2] = { w, h_img };
                        h = pc_fnv1a64(meta, sizeof(meta)) ^
                            pc_fnv1a64(px, (size_t)w * h_img);
                    }
                    if (seen_has_hash(seen, seen_count, h)) {
                        stats->deduped++;
                    } else {
                        snprintf(final_name, sizeof(final_name), "%s", stem);
                        if (seen_has_name(seen, seen_count, final_name))
                            snprintf(final_name, sizeof(final_name), "%s_%s", stem, map_lower);
                        {
                            u32 n = 2;
                            while (seen_has_name(seen, seen_count, final_name))
                                snprintf(final_name, sizeof(final_name), "%s_%s_%u",
                                         stem, map_lower, (unsigned)n++);
                        }
                        if (seen_count == seen_cap) {
                            u32 ncap = seen_cap ? seen_cap * 2u : 128u;
                            pic_seen_rec *g = (pic_seen_rec *)realloc(seen, (size_t)ncap * sizeof(*g));
                            if (g) { seen = g; seen_cap = ncap; }
                        }
                        if (seen_count < seen_cap) {
                            seen[seen_count].hash = h;
                            snprintf(seen[seen_count].name, sizeof(seen[0].name), "%s", final_name);
                            seen_count++;
                        }

                        snprintf(path, sizeof(path), "%s/pics/psx/%s.pcx", outdir, final_name);
                        if (pc_write_pcx8(path, w, h_img, px, pal->rgb)) {
                            stats->standalone_pics++;
                            if (csv)
                                fprintf(csv, "%s,pics/psx/%s.pcx,%s,%u,%u,standalone_8bpp\n",
                                        map_lower, final_name, img->name,
                                        (unsigned)w, (unsigned)h_img);
                        }

                        /* Also populate standard retail Quake II UI backdrop pics! */
                        if (!wrote_conback && strcmp(stem, "background3") == 0) {
                            snprintf(path, sizeof(path), "%s/pics/conback.pcx", outdir);
                            if (pc_write_pcx8(path, w, h_img, px, pal->rgb)) {
                                wrote_conback = true;
                                stats->hud_pics++;
                                if (csv)
                                    fprintf(csv, "%s,pics/conback.pcx,%s,%u,%u,ui_backdrop\n",
                                            map_lower, img->name, (unsigned)w, (unsigned)h_img);
                            }
                        } else if (!wrote_quit && strcmp(stem, "legal") == 0) {
                            snprintf(path, sizeof(path), "%s/pics/quit.pcx", outdir);
                            if (pc_write_pcx8(path, w, h_img, px, pal->rgb)) {
                                wrote_quit = true;
                                stats->hud_pics++;
                                if (csv)
                                    fprintf(csv, "%s,pics/quit.pcx,%s,%u,%u,ui_backdrop\n",
                                            map_lower, img->name, (unsigned)w, (unsigned)h_img);
                            }
                        } else if (!wrote_loading && strcmp(stem, "wipteam1") == 0) {
                            snprintf(path, sizeof(path), "%s/pics/loading.pcx", outdir);
                            if (pc_write_pcx8(path, w, h_img, px, pal->rgb)) {
                                wrote_loading = true;
                                stats->hud_pics++;
                                if (csv)
                                    fprintf(csv, "%s,pics/loading.pcx,%s,%u,%u,ui_backdrop\n",
                                            map_lower, img->name, (unsigned)w, (unsigned)h_img);
                            }
                        }
                    }
                    free(px);
                }
            }

            free(raw);
        }
        q2_vram_free(&vs);
    }

    free(seen);
    if (have_hud)
        q2_hud_tables_free(&hud);
    if (have_icons)
        q2_icon_tables_free(&icons);
    return true;
}
