#include "pc_textures.h"

#include "level.h"
#include "points.h"
#include "scene.h"

#include <stdlib.h>
#include <string.h>

typedef struct uv_rect {
    u8   page;
    u16  clut;
    u16  u0, v0, u1, v1;
    u32  faces;
    bool semi;
} uv_rect;

typedef struct rect_list {
    uv_rect *data;
    u32      count;
    u32      cap;
} rect_list;

static bool rect_list_add(rect_list *rl, u8 page, u16 clut,
                          u16 u0, u16 v0, u16 u1, u16 v1, bool semi)
{
    u32 i;

    for (i = 0; i < rl->count; i++) {
        uv_rect *r = &rl->data[i];
        if (r->page == page && r->clut == clut &&
            r->u0 == u0 && r->v0 == v0 && r->u1 == u1 && r->v1 == v1) {
            r->faces++;
            if (semi)
                r->semi = true;
            return true;
        }
    }

    if (rl->count == rl->cap) {
        u32 ncap = rl->cap ? rl->cap * 2u : 256u;
        uv_rect *grown = (uv_rect *)realloc(rl->data,
                                            (size_t)ncap * sizeof(uv_rect));
        if (!grown)
            return false;
        rl->data = grown;
        rl->cap = ncap;
    }

    rl->data[rl->count].page  = page;
    rl->data[rl->count].clut  = clut;
    rl->data[rl->count].u0    = u0;
    rl->data[rl->count].v0    = v0;
    rl->data[rl->count].u1    = u1;
    rl->data[rl->count].v1    = v1;
    rl->data[rl->count].faces = 1u;
    rl->data[rl->count].semi  = semi;
    rl->count++;
    return true;
}

static bool rects_overlap(const uv_rect *a, const uv_rect *b)
{
    u16 x0 = a->u0 > b->u0 ? a->u0 : b->u0;
    u16 x1 = a->u1 < b->u1 ? a->u1 : b->u1;
    u16 y0 = a->v0 > b->v0 ? a->v0 : b->v0;
    u16 y1 = a->v1 < b->v1 ? a->v1 : b->v1;
    return x1 >= x0 && y1 >= y0;
}

static void merge_overlapping_rects(rect_list *rl)
{
    bool changed = true;

    while (changed) {
        u32 i, j;
        changed = false;
        for (i = 0; i < rl->count; i++) {
            for (j = i + 1u; j < rl->count; j++) {
                uv_rect *a = &rl->data[i];
                uv_rect *b = &rl->data[j];
                if (a->page != b->page || a->clut != b->clut)
                    continue;
                if (!rects_overlap(a, b))
                    continue;

                if (b->u0 < a->u0) a->u0 = b->u0;
                if (b->v0 < a->v0) a->v0 = b->v0;
                if (b->u1 > a->u1) a->u1 = b->u1;
                if (b->v1 > a->v1) a->v1 = b->v1;
                a->faces += b->faces;
                if (b->semi)
                    a->semi = true;

                rl->data[j] = rl->data[rl->count - 1u];
                rl->count--;
                changed = true;
                break;
            }
            if (changed)
                break;
        }
    }
}

static int cmp_uv_rect(const void *pa, const void *pb)
{
    const uv_rect *a = (const uv_rect *)pa;
    const uv_rect *b = (const uv_rect *)pb;
    if (a->page != b->page) return (int)a->page - (int)b->page;
    if (a->clut != b->clut) return (int)a->clut - (int)b->clut;
    if (a->u0 != b->u0)     return (int)a->u0 - (int)b->u0;
    if (a->v0 != b->v0)     return (int)a->v0 - (int)b->v0;
    return 0;
}

/* Compute Q2 multiple-of-16 dimension for a raw PSX crop span. */
static void choose_wal_axis(u16 u0, u16 u1, u16 *out_wal, bool *out_tile,
                            u16 *out_snap_u1)
{
    u16 raw = (u16)(u1 - u0 + 1u);
    u16 rem;

    *out_tile = false;
    *out_snap_u1 = u1;

    if (raw == 8u) {
        *out_wal = 16u;
        *out_tile = true;
        return;
    }

    rem = (u16)(raw & 15u);
    if (rem == 0u) {
        *out_wal = raw;
        return;
    }

    /* 1-2 px shy of a multiple of 16 (e.g. 63 -> 64, 31 -> 32): pull extra
     * texels from the page when they fit cleanly inside 0..255. */
    if (raw >= 14u && rem >= 14u) {
        u16 target = (u16)((raw + 15u) & ~15u);
        u16 want_u1 = (u16)(u0 + target - 1u);
        if (want_u1 <= 255u)
            *out_snap_u1 = want_u1;
        *out_wal = target;
        return;
    }

    *out_wal = (u16)((raw + 15u) & ~15u);
    if (*out_wal < 16u)
        *out_wal = 16u;
}

bool pc_textures_write_common(const char *outdir, const pc_palette *pal)
{
    u8 px[16 * 16];
    char path[1024];
    bool ok = true;

    memset(px, 0, sizeof(px));
    snprintf(path, sizeof(path), "%s/textures/common/nodraw.wal", outdir);
    ok &= pc_write_wal(path, "common/nodraw", 16, 16, px, pal,
                       PC_SURF_NODRAW, 0, 0);

    /* Dark indigo-purple fallback sky colour matching PSX atmosphere. */
    memset(px, pc_palette_match_rgb(pal, 24, 18, 42), sizeof(px));
    snprintf(path, sizeof(path), "%s/textures/common/sky.wal", outdir);
    ok &= pc_write_wal(path, "common/sky", 16, 16, px, pal,
                       PC_SURF_SKY, 0, 0);

    memset(px, pc_palette_match_rgb(pal, 180, 40, 40), sizeof(px));
    snprintf(path, sizeof(path), "%s/textures/common/clip.wal", outdir);
    ok &= pc_write_wal(path, "common/clip", 16, 16, px, pal,
                       PC_SURF_NODRAW, PC_CONTENTS_PLAYERCLIP, 0);

    return ok;
}

bool pc_texbank_build_map(pc_map_texbank *out, disc *d, const char *map,
                          const char *outdir, const pc_palette *pal,
                          FILE *csv)
{
    q2_vram_section vs;
    u8 *pages[PC_MAX_TEX_PAGES];
    rect_list rl;
    u32 z, i;

    memset(out, 0, sizeof(*out));
    memset(pages, 0, sizeof(pages));
    memset(&rl, 0, sizeof(rl));

    snprintf(out->map_upper, sizeof(out->map_upper), "%s", map);
    pc_strtolower(out->map_lower, sizeof(out->map_lower), map);

    if (q2_vram_load(&vs, d, map) != Q2_OK)
        return false;

    /* 1. Walk every zone and gather all world poly UV rectangles. */
    for (z = 0; z < 16u; z++) {
        char zpath[256];
        q2_buf buf;
        q2_zone_file zf;
        q2_scene sc;
        u32 node;

        snprintf(zpath, sizeof(zpath), "Q2DATA/LEVELS/%s/ZONE%u.DAT", map, z);
        if (disc_read_file(d, zpath, &buf) != Q2_OK)
            continue;
        if (q2_zone_open(&zf, &buf) != Q2_OK) {
            q2_buf_free(&buf);
            continue;
        }
        if (q2_scene_parse(&sc, &zf) == Q2_OK) {
            for (node = 0; node < sc.node_count; node++) {
                q2_mapmod_rec rec;
                u32 p;

                if (!q2_scene_get_mapmod(&sc, node, &rec))
                    continue;
                if (rec.num_polys == 0 || !rec.uv)
                    continue;
                if (q2_mapmod_rec_is_sealing(&rec))
                    continue;

                for (p = 0; p < rec.num_polys; p++) {
                    q2_mapmod_poly poly;
                    u32 clut, page;
                    const u8 *uv;
                    u16 u0 = 255, v0 = 255, u1 = 0, v1 = 0;
                    u32 c;

                    if (!q2_mapmod_get_poly(&rec, p, &poly))
                        continue;
                    if (poly.uv_idx >= rec.uv_count)
                        continue;
                    clut = q2_mapmod_clut_index(poly.clut);
                    page = (u32)(poly.tpage & 0x1Fu);
                    if (clut == 0 || page >= vs.texpage_count ||
                        page >= PC_MAX_TEX_PAGES)
                        continue;

                    uv = rec.uv + (size_t)poly.uv_idx * 8u;
                    for (c = 0; c < 4u; c++) {
                        u16 uu = uv[c * 2u + 0u];
                        u16 vv = uv[c * 2u + 1u];
                        if (uu < u0) u0 = uu;
                        if (uu > u1) u1 = uu;
                        if (vv < v0) v0 = vv;
                        if (vv > v1) v1 = vv;
                    }
                    rect_list_add(&rl, (u8)page, (u16)clut, u0, v0, u1, v1,
                                  (poly.clut & 3u) != 0);
                }
            }
        }
        q2_zone_close(&zf);
    }

    merge_overlapping_rects(&rl);
    if (rl.count > 1u)
        qsort(rl.data, rl.count, sizeof(uv_rect), cmp_uv_rect);

    /* 2. Decode needed pages on demand and emit each .wal texture. */
    if (rl.count > 0) {
        out->items = (pc_world_tex *)calloc(rl.count, sizeof(pc_world_tex));
        out->cap = rl.count;
    }

    for (i = 0; i < rl.count && out->items; i++) {
        const uv_rect *r = &rl.data[i];
        u16 clut_entries[Q2_VRAM_CLUT4_ENTRIES];
        u8 clut_q2[Q2_VRAM_CLUT4_ENTRIES];
        u16 wal_w, wal_h, snap_u1, snap_v1;
        bool tile_x, tile_y;
        u16 crop_w, crop_h;
        u8 *px;
        u32 x, y, trans_px = 0;
        u64 h;
        u32 prev;
        bool dup = false;
        pc_world_tex *wt;

        if (!pages[r->page]) {
            size_t need = q2_vram_decoded_size(&vs, r->page);
            size_t got = 0;
            if (need == (size_t)Q2_VRAM_TEXPAGE_W * Q2_VRAM_TEXPAGE_H) {
                pages[r->page] = (u8 *)malloc(need);
                if (pages[r->page] &&
                    (q2_vram_decode(&vs, r->page, pages[r->page], need, &got) != Q2_OK ||
                     got != need)) {
                    free(pages[r->page]);
                    pages[r->page] = NULL;
                }
            }
        }
        if (!pages[r->page])
            continue;
        if (!q2_vram_get_clut4(&vs, r->clut, clut_entries))
            continue;

        pc_palette_map_clut(pal, clut_entries, Q2_VRAM_CLUT4_ENTRIES, clut_q2);

        choose_wal_axis(r->u0, r->u1, &wal_w, &tile_x, &snap_u1);
        choose_wal_axis(r->v0, r->v1, &wal_h, &tile_y, &snap_v1);
        crop_w = (u16)(snap_u1 - r->u0 + 1u);
        crop_h = (u16)(snap_v1 - r->v0 + 1u);

        px = (u8 *)malloc((size_t)wal_w * wal_h);
        if (!px)
            continue;

        for (y = 0; y < wal_h; y++) {
            u32 sy_rel = tile_y ? (y % crop_h) : (y < crop_h ? y : (u32)(crop_h - 1u));
            u32 sy = (u32)r->v0 + sy_rel;
            const u8 *src_row = pages[r->page] + (size_t)sy * Q2_VRAM_TEXPAGE_W;
            for (x = 0; x < wal_w; x++) {
                u32 sx_rel = tile_x ? (x % crop_w) : (x < crop_w ? x : (u32)(crop_w - 1u));
                u32 sx = (u32)r->u0 + sx_rel;
                u8 nib = (u8)((src_row[sx >> 1] >> ((sx & 1u) * 4u)) & 0x0Fu);
                u8 qidx = clut_q2[nib];
                px[(size_t)y * wal_w + x] = qidx;
                if (qidx == PC_TRANSPARENT_INDEX)
                    trans_px++;
            }
        }

        wt = &out->items[out->count];
        wt->page = r->page;
        wt->clut = r->clut;
        wt->u0 = r->u0;
        wt->v0 = r->v0;
        wt->u1 = r->u1;
        wt->v1 = r->v1;
        wt->raw_w = (u16)(r->u1 - r->u0 + 1u);
        wt->raw_h = (u16)(r->v1 - r->v0 + 1u);
        wt->wal_w = wal_w;
        wt->wal_h = wal_h;
        wt->tile_x = tile_x;
        wt->tile_y = tile_y;
        wt->semi = r->semi;
        wt->has_alpha = (trans_px * 20u >= (u32)wal_w * wal_h) &&
                        (trans_px < (u32)wal_w * wal_h); /* 5%..99% cutout */
        wt->surf_flags = 0;
        if (wt->semi)
            wt->surf_flags |= PC_SURF_TRANS33;
        else if (wt->has_alpha)
            wt->surf_flags |= PC_SURF_TRANS66;
        /* For opaque walls (and 100%-blank zero-CLUT panels), replace index 255
         * with Q2 black so stray 0x0000 texels never render salmon-pink. */
        if ((wt->surf_flags & (PC_SURF_TRANS33 | PC_SURF_TRANS66)) == 0 ||
            trans_px == (u32)wal_w * wal_h) {
            u8 black_idx = pal->bgr555_lut[0];
            u32 k, total = (u32)wal_w * wal_h;
            for (k = 0; k < total; k++) {
                if (px[k] == PC_TRANSPARENT_INDEX)
                    px[k] = black_idx;
            }
        }
        wt->faces = r->faces;

        /* Hash dimensions + flags + pixel bytes for deduplication. */
        {
            u32 meta[3] = { wal_w, wal_h, wt->surf_flags };
            h = pc_fnv1a64(meta, sizeof(meta));
            h ^= pc_fnv1a64(px, (size_t)wal_w * wal_h);
        }
        wt->hash = h;

        for (prev = 0; prev < out->count; prev++) {
            if (out->items[prev].hash == h &&
                out->items[prev].wal_w == wal_w &&
                out->items[prev].wal_h == wal_h &&
                out->items[prev].surf_flags == wt->surf_flags) {
                snprintf(wt->texname, sizeof(wt->texname), "%s",
                         out->items[prev].texname);
                dup = true;
                out->deduped++;
                break;
            }
        }

        if (!dup) {
            char wal_path[1024];
            snprintf(wt->texname, sizeof(wt->texname), "%s/p%02uc%03u_%03u_%03u",
                     out->map_lower, (unsigned)r->page, (unsigned)r->clut,
                     (unsigned)r->u0, (unsigned)r->v0);
            snprintf(wal_path, sizeof(wal_path), "%s/textures/%s.wal",
                     outdir, wt->texname);
            if (pc_write_wal(wal_path, wt->texname, wal_w, wal_h, px, pal,
                             wt->surf_flags, 0, 0)) {
                out->emitted++;
                if (csv) {
                    fprintf(csv, "%s,%s,p%02u_c%03u,%u,%u,%u,%u,%u,%u,0x%x,%u\n",
                            out->map_lower, wt->texname,
                            (unsigned)r->page, (unsigned)r->clut,
                            (unsigned)r->u0, (unsigned)r->v0,
                            (unsigned)wt->raw_w, (unsigned)wt->raw_h,
                            (unsigned)wal_w, (unsigned)wal_h,
                            (unsigned)wt->surf_flags, (unsigned)wt->faces);
                }
            }
        }

        free(px);
        out->count++;
    }

    for (i = 0; i < PC_MAX_TEX_PAGES; i++)
        free(pages[i]);
    free(rl.data);
    q2_vram_free(&vs);
    return true;
}

void pc_texbank_free(pc_map_texbank *tb)
{
    if (!tb)
        return;
    free(tb->items);
    memset(tb, 0, sizeof(*tb));
}

const pc_world_tex *pc_texbank_find(const pc_map_texbank *tb,
                                    u8 page, u16 clut,
                                    u16 u0, u16 v0, u16 u1, u16 v1)
{
    u32 i;
    if (!tb)
        return NULL;
    for (i = 0; i < tb->count; i++) {
        const pc_world_tex *wt = &tb->items[i];
        if (wt->page == page && wt->clut == clut &&
            wt->u0 <= u0 && wt->u1 >= u1 &&
            wt->v0 <= v0 && wt->v1 >= v1)
            return wt;
    }
    return NULL;
}
