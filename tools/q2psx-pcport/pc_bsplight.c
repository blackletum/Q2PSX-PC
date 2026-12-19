#include "pc_bsplight.h"

#include "events.h"
#include "level.h"
#include "mover.h"
#include "pc_pal.h"
#include "points.h"
#include "scene.h"
#include "userfuncs.h"
#include "vram.h"
#include "worldscale.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WORLD_SCALE_INV        0.1
#define IBSP_IDENT             0x50534249u /* "IBSP" */
#define IBSP_VERSION           38u
#define IBSP_LUMPS             19u
#define LUMP_PLANES            1u
#define LUMP_VERTEXES          2u
#define LUMP_TEXINFO           5u
#define LUMP_FACES             6u
#define LUMP_LIGHTING          7u
#define LUMP_EDGES             11u
#define LUMP_SURFEDGES         12u
#define LUMP_MODELS            13u
#define RETAIL_MAX_LIGHTING    0x200000u   /* 2 MiB retail quake2.exe limit */

#define GRID_CELL_SIZE         64.0
#define GRID_HASH_SIZE         32768u
#define GRID_HASH_MASK         (GRID_HASH_SIZE - 1u)
#define MAX_FACE_VERTS         128u

/* ------------------------------------------------------------------------- */
/* 3D vector & little-endian helpers                                         */
/* ------------------------------------------------------------------------- */
typedef struct v3 {
    double x, y, z;
} v3;

static v3 v3_sub(v3 a, v3 b) { v3 r = { a.x - b.x, a.y - b.y, a.z - b.z }; return r; }
static v3 v3_add(v3 a, v3 b) { v3 r = { a.x + b.x, a.y + b.y, a.z + b.z }; return r; }
static v3 v3_scale(v3 a, double s) { v3 r = { a.x * s, a.y * s, a.z * s }; return r; }
static double v3_dot(v3 a, v3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static v3 v3_cross(v3 a, v3 b)
{
    v3 r = {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
    return r;
}
static double v3_len2(v3 a) { return v3_dot(a, a); }
static double v3_len(v3 a) { return sqrt(v3_len2(a)); }

static double snap_psx_coord(s32 v)
{
    s32 snapped = q2_world_snap(v, Q2_WORLD_GRID_UNIT);
    s32 diff = v - snapped;
    if (diff >= -2 && diff <= 2)
        return (double)snapped * WORLD_SCALE_INV;
    return (double)v * WORLD_SCALE_INV;
}

static v3 psx_to_q2(s32 px, s32 py, s32 pz, const double shift[3])
{
    v3 r;
    r.x =  snap_psx_coord(pz) - shift[0];
    r.y = -snap_psx_coord(px) - shift[1];
    r.z = -snap_psx_coord(py) - shift[2];
    return r;
}

static u16 rd_u16(const u8 *p)
{
    return (u16)((u16)p[0] | ((u16)p[1] << 8));
}

static s16 rd_s16(const u8 *p)
{
    return (s16)rd_u16(p);
}

static u32 rd_u32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static s32 rd_s32(const u8 *p)
{
    return (s32)rd_u32(p);
}

static float rd_f32(const u8 *p)
{
    u32 u = rd_u32(p);
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

/* ------------------------------------------------------------------------- */
/* PSX MapMod Gouraud triangle + 3D spatial hash grid                        */
/* ------------------------------------------------------------------------- */
typedef struct psx_tri {
    v3     v[3];
    double col[3][3];   /* per-corner RGB in 0..255 */
    v3     normal;      /* unit outward normal (into room) */
    double dist;        /* dot(normal, v[0]) */
    v3     centroid;
    double mn[3], mx[3];
    bool   is_mover;
} psx_tri;

typedef struct tri_grid {
    s32  head[GRID_HASH_SIZE];
    s32 *next;
    u32 *tri_idx;
    s32 *cell_x;
    s32 *cell_y;
    s32 *cell_z;
    u32  entry_count;
    u32  entry_cap;
} tri_grid;

static u32 grid_hash(s32 cx, s32 cy, s32 cz)
{
    u32 h = (u32)cx * 73856093u ^ (u32)cy * 19349663u ^ (u32)cz * 83492791u;
    return h & GRID_HASH_MASK;
}

static void grid_init(tri_grid *g)
{
    u32 i;
    memset(g, 0, sizeof(*g));
    for (i = 0; i < GRID_HASH_SIZE; i++)
        g->head[i] = -1;
}

static void grid_free(tri_grid *g)
{
    free(g->next);
    free(g->tri_idx);
    free(g->cell_x);
    free(g->cell_y);
    free(g->cell_z);
    memset(g, 0, sizeof(*g));
}

static bool grid_add_entry(tri_grid *g, s32 cx, s32 cy, s32 cz, u32 tidx)
{
    u32 bucket;
    if (g->entry_count == g->entry_cap) {
        u32 ncap = g->entry_cap ? g->entry_cap * 2u : 16384u;
        s32 *n_next = (s32 *)realloc(g->next, (size_t)ncap * sizeof(s32));
        u32 *n_tidx = (u32 *)realloc(g->tri_idx, (size_t)ncap * sizeof(u32));
        s32 *n_cx   = (s32 *)realloc(g->cell_x, (size_t)ncap * sizeof(s32));
        s32 *n_cy   = (s32 *)realloc(g->cell_y, (size_t)ncap * sizeof(s32));
        s32 *n_cz   = (s32 *)realloc(g->cell_z, (size_t)ncap * sizeof(s32));
        if (!n_next || !n_tidx || !n_cx || !n_cy || !n_cz) {
            if (n_next) g->next = n_next;
            if (n_tidx) g->tri_idx = n_tidx;
            if (n_cx)   g->cell_x = n_cx;
            if (n_cy)   g->cell_y = n_cy;
            if (n_cz)   g->cell_z = n_cz;
            return false;
        }
        g->next = n_next;
        g->tri_idx = n_tidx;
        g->cell_x = n_cx;
        g->cell_y = n_cy;
        g->cell_z = n_cz;
        g->entry_cap = ncap;
    }
    bucket = grid_hash(cx, cy, cz);
    g->tri_idx[g->entry_count] = tidx;
    g->cell_x[g->entry_count] = cx;
    g->cell_y[g->entry_count] = cy;
    g->cell_z[g->entry_count] = cz;
    g->next[g->entry_count] = g->head[bucket];
    g->head[bucket] = (s32)g->entry_count;
    g->entry_count++;
    return true;
}

static void grid_insert_tri(tri_grid *g, const psx_tri *t, u32 tidx)
{
    s32 x0 = (s32)floor((t->mn[0] - 4.0) / GRID_CELL_SIZE);
    s32 y0 = (s32)floor((t->mn[1] - 4.0) / GRID_CELL_SIZE);
    s32 z0 = (s32)floor((t->mn[2] - 4.0) / GRID_CELL_SIZE);
    s32 x1 = (s32)floor((t->mx[0] + 4.0) / GRID_CELL_SIZE);
    s32 y1 = (s32)floor((t->mx[1] + 4.0) / GRID_CELL_SIZE);
    s32 z1 = (s32)floor((t->mx[2] + 4.0) / GRID_CELL_SIZE);
    s32 cx, cy, cz;

    /* Clamp extreme spans defensively so pathological triangles stay fast. */
    if (x1 - x0 > 12) x1 = x0 + 12;
    if (y1 - y0 > 12) y1 = y0 + 12;
    if (z1 - z0 > 12) z1 = z0 + 12;

    for (cz = z0; cz <= z1; cz++) {
        for (cy = y0; cy <= y1; cy++) {
            for (cx = x0; cx <= x1; cx++) {
                grid_add_entry(g, cx, cy, cz, tidx);
            }
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Exact closest point + clamped barycentric weights on a 3D triangle        */
/* (Christer Ericson, Real-Time Collision Detection, Section 5.1.5)          */
/* ------------------------------------------------------------------------- */
static double closest_pt_tri(v3 p, v3 a, v3 b, v3 c,
                             double *out_w0, double *out_w1, double *out_w2)
{
    v3 ab = v3_sub(b, a);
    v3 ac = v3_sub(c, a);
    v3 ap = v3_sub(p, a);
    double d1 = v3_dot(ab, ap);
    double d2 = v3_dot(ac, ap);
    v3 bp, cp, q;
    double d3, d4, d5, d6, vc, vb, va;

    if (d1 <= 0.0 && d2 <= 0.0) {
        *out_w0 = 1.0; *out_w1 = 0.0; *out_w2 = 0.0;
        return v3_len2(v3_sub(p, a));
    }

    bp = v3_sub(p, b);
    d3 = v3_dot(ab, bp);
    d4 = v3_dot(ac, bp);
    if (d3 >= 0.0 && d4 <= d3) {
        *out_w0 = 0.0; *out_w1 = 1.0; *out_w2 = 0.0;
        return v3_len2(v3_sub(p, b));
    }

    vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0) {
        double v = (d1 - d3 != 0.0) ? d1 / (d1 - d3) : 0.0;
        *out_w0 = 1.0 - v; *out_w1 = v; *out_w2 = 0.0;
        q = v3_add(a, v3_scale(ab, v));
        return v3_len2(v3_sub(p, q));
    }

    cp = v3_sub(p, c);
    d5 = v3_dot(ab, cp);
    d6 = v3_dot(ac, cp);
    if (d6 >= 0.0 && d5 <= d6) {
        *out_w0 = 0.0; *out_w1 = 0.0; *out_w2 = 1.0;
        return v3_len2(v3_sub(p, c));
    }

    vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0) {
        double w = (d2 - d6 != 0.0) ? d2 / (d2 - d6) : 0.0;
        *out_w0 = 1.0 - w; *out_w1 = 0.0; *out_w2 = w;
        q = v3_add(a, v3_scale(ac, w));
        return v3_len2(v3_sub(p, q));
    }

    va = d3 * d6 - d5 * d4;
    if (va <= 0.0 && (d4 - d3) >= 0.0 && (d5 - d6) >= 0.0) {
        double denom = (d4 - d3) + (d5 - d6);
        double w = (denom != 0.0) ? (d4 - d3) / denom : 0.0;
        *out_w0 = 0.0; *out_w1 = 1.0 - w; *out_w2 = w;
        q = v3_add(b, v3_scale(v3_sub(c, b), w));
        return v3_len2(v3_sub(p, q));
    }

    {
        double denom = va + vb + vc;
        double v, w, u;
        if (fabs(denom) < 1e-12) {
            *out_w0 = 1.0 / 3.0; *out_w1 = 1.0 / 3.0; *out_w2 = 1.0 / 3.0;
            q = v3_scale(v3_add(v3_add(a, b), c), 1.0 / 3.0);
            return v3_len2(v3_sub(p, q));
        }
        v = vb / denom;
        w = vc / denom;
        u = 1.0 - v - w;
        *out_w0 = u; *out_w1 = v; *out_w2 = w;
        q = v3_add(v3_add(v3_scale(a, u), v3_scale(b, v)), v3_scale(c, w));
        return v3_len2(v3_sub(p, q));
    }
}

static v3 closest_pt_seg(v3 p, v3 a, v3 b)
{
    v3 ab = v3_sub(b, a);
    double len2 = v3_len2(ab);
    double t;
    if (len2 < 1e-12)
        return a;
    t = v3_dot(v3_sub(p, a), ab) / len2;
    if (t < 0.0) t = 0.0;
    else if (t > 1.0) t = 1.0;
    return v3_add(a, v3_scale(ab, t));
}

/* ------------------------------------------------------------------------- */
/* Extract all PSX MapMod Gouraud triangles for a map or single zone         */
/* ------------------------------------------------------------------------- */
static bool push_psx_tri(psx_tri **arr, u32 *count, u32 *cap,
                         v3 a, v3 b, v3 c,
                         const u8 ca[3], const u8 cb[3], const u8 cc[3],
                         bool is_mover)
{
    /* CW as viewed from room -> outward normal = (c - a) x (b - a). */
    v3 n = v3_cross(v3_sub(c, a), v3_sub(b, a));
    double ln = v3_len(n);
    psx_tri *t;
    int k;

    if (ln < 1e-3)
        return false;
    n = v3_scale(n, 1.0 / ln);

    if (*count == *cap) {
        u32 ncap = *cap ? (*cap) * 2u : 4096u;
        psx_tri *g = (psx_tri *)realloc(*arr, (size_t)ncap * sizeof(psx_tri));
        if (!g)
            return false;
        *arr = g;
        *cap = ncap;
    }

    t = &(*arr)[*count];
    t->v[0] = a; t->v[1] = b; t->v[2] = c;
    for (k = 0; k < 3; k++) {
        t->col[0][k] = (double)ca[k];
        t->col[1][k] = (double)cb[k];
        t->col[2][k] = (double)cc[k];
    }
    t->normal = n;
    t->dist = v3_dot(n, a);
    t->centroid = v3_scale(v3_add(v3_add(a, b), c), 1.0 / 3.0);
    t->mn[0] = a.x; t->mx[0] = a.x;
    t->mn[1] = a.y; t->mx[1] = a.y;
    t->mn[2] = a.z; t->mx[2] = a.z;
    for (k = 1; k < 3; k++) {
        if (t->v[k].x < t->mn[0]) t->mn[0] = t->v[k].x;
        if (t->v[k].x > t->mx[0]) t->mx[0] = t->v[k].x;
        if (t->v[k].y < t->mn[1]) t->mn[1] = t->v[k].y;
        if (t->v[k].y > t->mx[1]) t->mx[1] = t->v[k].y;
        if (t->v[k].z < t->mn[2]) t->mn[2] = t->v[k].z;
        if (t->v[k].z > t->mx[2]) t->mx[2] = t->v[k].z;
    }
    t->is_mover = is_mover;
    (*count)++;
    return true;
}

typedef struct qhash_set {
    u64 *keys;
    u32  mask;
} qhash_set;

static bool qhash_init(qhash_set *s, u32 pow2_size)
{
    s->keys = (u64 *)calloc(pow2_size, sizeof(u64));
    s->mask = pow2_size - 1u;
    return s->keys != NULL;
}

static bool qhash_insert(qhash_set *s, u64 key)
{
    u32 idx;
    if (key == 0) key = 1;
    idx = (u32)(key & s->mask);
    while (s->keys[idx] != 0) {
        if (s->keys[idx] == key)
            return false;
        idx = (idx + 1u) & s->mask;
    }
    s->keys[idx] = key;
    return true;
}

static u64 quad_geom_hash_oriented(const s32 pts[4][3], v3 n)
{
    s32 tmp[5][3];
    int i, j;
    memcpy(tmp, pts, sizeof(s32) * 12u);
    for (i = 0; i < 4; i++) {
        for (j = i + 1; j < 4; j++) {
            if (tmp[j][0] < tmp[i][0] ||
                (tmp[j][0] == tmp[i][0] && tmp[j][1] < tmp[i][1]) ||
                (tmp[j][0] == tmp[i][0] && tmp[j][1] == tmp[i][1] && tmp[j][2] < tmp[i][2])) {
                s32 sw[3];
                memcpy(sw, tmp[i], sizeof(sw));
                memcpy(tmp[i], tmp[j], sizeof(sw));
                memcpy(tmp[j], sw, sizeof(sw));
            }
        }
    }
    tmp[4][0] = (n.x > 0.1) ? 1 : (n.x < -0.1 ? -1 : 0);
    tmp[4][1] = (n.y > 0.1) ? 1 : (n.y < -0.1 ? -1 : 0);
    tmp[4][2] = (n.z > 0.1) ? 1 : (n.z < -0.1 ? -1 : 0);
    return pc_fnv1a64(tmp, sizeof(tmp));
}

static bool extract_psx_triangles(disc *d, const char *map, s32 zone_filter,
                                  psx_tri **out_tris, u32 *out_count)
{
    char common_path[256];
    q2_buf common_buf;
    q2_common_file cf;
    q2_events common_ev;
    q2_userfuncs uf;
    bool have_common_ev = false, have_uf = false;
    double mn[3] = { 1e9, 1e9, 1e9 }, mx[3] = { -1e9, -1e9, -1e9 };
    double shift[3] = { 0.0, 0.0, 0.0 };
    u32 raw_quads = 0, z;
    psx_tri *tris = NULL;
    u32 tri_count = 0, tri_cap = 0;
    qhash_set seen_quads;

    *out_tris = NULL;
    *out_count = 0;

    snprintf(common_path, sizeof(common_path), "Q2DATA/LEVELS/%s/COMMON.DAT", map);
    if (disc_read_file(d, common_path, &common_buf) != Q2_OK)
        return false;
    if (q2_common_open(&cf, &common_buf) != Q2_OK) {
        q2_buf_free(&common_buf);
        return false;
    }
    have_common_ev = (q2_events_parse_common(&common_ev, &cf) == Q2_OK);
    have_uf = (q2_userfuncs_parse(&uf, &cf) == Q2_OK);

    /* Pass 1: exact same world bounds & centering shift as pc_maps.c. */
    for (z = 0; z < 16u; z++) {
        char zpath[256];
        q2_buf zbuf;
        q2_zone_file zf;
        q2_points pts;
        q2_scene sc;
        u32 node;

        if (zone_filter >= 0 && (s32)z != zone_filter)
            continue;
        snprintf(zpath, sizeof(zpath), "Q2DATA/LEVELS/%s/ZONE%u.DAT", map, z);
        if (disc_read_file(d, zpath, &zbuf) != Q2_OK)
            continue;
        if (q2_zone_open(&zf, &zbuf) != Q2_OK) {
            q2_buf_free(&zbuf);
            continue;
        }
        if (q2_points_parse(&pts, &zf) == Q2_OK &&
            q2_scene_parse(&sc, &zf) == Q2_OK) {
            for (node = 0; node < sc.node_count && node < pts.group_count; node++) {
                q2_scene_node sn;
                q2_mapmod_rec rec;
                const q2_point_group *grp = &pts.groups[node];
                u32 p;

                if (!q2_scene_get_node(&sc, node, &sn) ||
                    !q2_scene_get_mapmod(&sc, node, &rec))
                    continue;
                if (rec.num_polys == 0 || q2_mapmod_rec_is_sealing(&rec))
                    continue;
                for (p = 0; p < rec.num_polys; p++) {
                    q2_mapmod_poly poly;
                    u32 c;
                    if (!q2_mapmod_get_poly(&rec, p, &poly))
                        continue;
                    if (q2_mapmod_clut_index(poly.clut) == 0)
                        continue;
                    for (c = 0; c < 4u; c++) {
                        q2_point pt;
                        v3 q;
                        if (poly.vtx[c] >= grp->count ||
                            !q2_points_get(&pts, grp->first + poly.vtx[c], &pt))
                            continue;
                        q = psx_to_q2(pt.x + sn.origin[0],
                                      pt.y + sn.origin[1],
                                      pt.z + sn.origin[2], shift);
                        if (q.x < mn[0]) mn[0] = q.x;
                        if (q.x > mx[0]) mx[0] = q.x;
                        if (q.y < mn[1]) mn[1] = q.y;
                        if (q.y > mx[1]) mx[1] = q.y;
                        if (q.z < mn[2]) mn[2] = q.z;
                        if (q.z > mx[2]) mx[2] = q.z;
                    }
                    raw_quads++;
                }
            }
            q2_points_free(&pts);
        }
        q2_zone_close(&zf);
    }

    if (raw_quads < 16u) {
        q2_common_close(&cf);
        return false;
    }

    {
        double max_abs = 0.0;
        int k;
        for (k = 0; k < 3; k++) {
            if (fabs(mn[k]) > max_abs) max_abs = fabs(mn[k]);
            if (fabs(mx[k]) > max_abs) max_abs = fabs(mx[k]);
        }
        if (max_abs > 3900.0) {
            for (k = 0; k < 3; k++) {
                double mid = (mn[k] + mx[k]) * 0.5;
                shift[k] = floor((mid / 16.0) + 0.5) * 16.0;
            }
        }
    }

    if (!qhash_init(&seen_quads, 131072u)) {
        q2_common_close(&cf);
        return false;
    }

    /* Pass 2: Extract visible MapMod quads with exact per-corner Gouraud RGB. */
    for (z = 0; z < 16u; z++) {
        char zpath[256];
        q2_buf zbuf;
        q2_zone_file zf;
        q2_points pts;
        q2_scene sc;
        q2_events zev;
        bool have_zev = false;
        q2_mover_set zmov;
        bool have_zmov = false;
        u8 *node_is_mover = NULL;
        u32 node, mi;

        if (zone_filter >= 0 && (s32)z != zone_filter)
            continue;
        snprintf(zpath, sizeof(zpath), "Q2DATA/LEVELS/%s/ZONE%u.DAT", map, z);
        if (disc_read_file(d, zpath, &zbuf) != Q2_OK)
            continue;
        if (q2_zone_open(&zf, &zbuf) != Q2_OK) {
            q2_buf_free(&zbuf);
            continue;
        }
        if (q2_points_parse(&pts, &zf) != Q2_OK ||
            q2_scene_parse(&sc, &zf) != Q2_OK) {
            q2_points_free(&pts);
            q2_zone_close(&zf);
            continue;
        }

        memset(&zmov, 0, sizeof(zmov));
        if (have_common_ev) {
            q2_uf_operands ops;
            have_zev = (q2_events_parse_zone(&zev, &zf) == Q2_OK);
            ops.base_a = common_ev.data;
            ops.base_b = have_zev ? zev.data : NULL;
            ops.b_size = have_zev ? zev.size : 0;
            if (q2_movers_build(&zmov, &common_ev, &ops) == Q2_OK) {
                if (have_uf)
                    q2_movers_build_calls(&zmov, &common_ev, &uf, &ops, &sc);
                have_zmov = (zmov.count > 0);
            }
        }

        node_is_mover = (u8 *)calloc(sc.node_count + 1u, 1u);
        if (node_is_mover && have_zmov) {
            for (mi = 0; mi < zmov.count; mi++) {
                const q2_mover *m = &zmov.movers[mi];
                u32 pk;
                if (!m->blocks_player || m->is_button || m->silent ||
                    m->part_count == 0 || m->target == 0)
                    continue;
                for (pk = 0; pk < m->part_count && pk < Q2_MOVER_MAX_PARTS; pk++) {
                    if (m->node[pk] >= 0 && (u32)m->node[pk] < sc.node_count)
                        node_is_mover[m->node[pk]] = 1u;
                }
            }
        }

        for (node = 0; node < sc.node_count && node < pts.group_count; node++) {
            q2_scene_node sn;
            q2_mapmod_rec rec;
            const q2_point_group *grp = &pts.groups[node];
            bool is_mover = (node_is_mover && node_is_mover[node] != 0);
            u32 p;

            if (!q2_scene_get_node(&sc, node, &sn) ||
                !q2_scene_get_mapmod(&sc, node, &rec))
                continue;
            if (rec.num_polys == 0 || !rec.uv || q2_mapmod_rec_is_sealing(&rec))
                continue;

            for (p = 0; p < rec.num_polys; p++) {
                q2_mapmod_poly poly;
                s32 raw_pts[4][3];
                v3 qpts[4], qn;
                u8 qcol[4][3];
                u32 c;
                bool ok = true;
                bool added0, added1;

                if (!q2_mapmod_get_poly(&rec, p, &poly))
                    continue;
                if (poly.uv_idx >= rec.uv_count)
                    continue;
                if (q2_mapmod_clut_index(poly.clut) == 0)
                    continue;

                for (c = 0; c < 4u; c++) {
                    q2_point pt;
                    if (poly.vtx[c] >= grp->count ||
                        !q2_points_get(&pts, grp->first + poly.vtx[c], &pt)) {
                        ok = false;
                        break;
                    }
                    raw_pts[c][0] = pt.x + sn.origin[0];
                    raw_pts[c][1] = pt.y + sn.origin[1];
                    raw_pts[c][2] = pt.z + sn.origin[2];
                    qpts[c] = psx_to_q2(raw_pts[c][0], raw_pts[c][1],
                                        raw_pts[c][2], shift);
                    if (rec.rgb && poly.col[c] < rec.rgb_count) {
                        const u8 *rgb = rec.rgb + (size_t)poly.col[c] * 3u;
                        qcol[c][0] = rgb[0];
                        qcol[c][1] = rgb[1];
                        qcol[c][2] = rgb[2];
                    } else {
                        qcol[c][0] = qcol[c][1] = qcol[c][2] = 128u;
                    }
                }
                if (!ok)
                    continue;

                qn = v3_cross(v3_sub(qpts[2], qpts[0]), v3_sub(qpts[1], qpts[0]));
                if (v3_len(qn) < 1e-3)
                    qn = v3_cross(v3_sub(qpts[3], qpts[0]), v3_sub(qpts[2], qpts[0]));
                if (v3_len(qn) > 1e-3)
                    qn = v3_scale(qn, 1.0 / v3_len(qn));

                if (!qhash_insert(&seen_quads, quad_geom_hash_oriented(raw_pts, qn)))
                    continue;

                added0 = push_psx_tri(&tris, &tri_count, &tri_cap,
                                      qpts[0], qpts[1], qpts[2],
                                      qcol[0], qcol[1], qcol[2], is_mover);
                added1 = push_psx_tri(&tris, &tri_count, &tri_cap,
                                      qpts[0], qpts[2], qpts[3],
                                      qcol[0], qcol[2], qcol[3], is_mover);
                if (!added0 && !added1) {
                    /* Fallback diagonal for degenerate quads where v0 == v2. */
                    push_psx_tri(&tris, &tri_count, &tri_cap,
                                 qpts[0], qpts[1], qpts[3],
                                 qcol[0], qcol[1], qcol[3], is_mover);
                    push_psx_tri(&tris, &tri_count, &tri_cap,
                                 qpts[1], qpts[2], qpts[3],
                                 qcol[1], qcol[2], qcol[3], is_mover);
                }
            }
        }

        free(node_is_mover);
        if (have_zmov)
            q2_movers_free(&zmov);
        q2_points_free(&pts);
        q2_zone_close(&zf);
    }

    free(seen_quads.keys);
    q2_common_close(&cf);

    *out_tris = tris;
    *out_count = tri_count;
    return tri_count > 0;
}

/* ------------------------------------------------------------------------- */
/* Sample PSX Gouraud colour at a 3D luxel point on a BSP face               */
/* ------------------------------------------------------------------------- */
static int sample_psx_luxel(const psx_tri *tris, u32 tri_count,
                            const tri_grid *grid,
                            v3 p, v3 face_n, bool face_is_mover,
                            v3 face_centroid, double out_rgb[3])
{
    s32 base_cx = (s32)floor(p.x / GRID_CELL_SIZE);
    s32 base_cy = (s32)floor(p.y / GRID_CELL_SIZE);
    s32 base_cz = (s32)floor(p.z / GRID_CELL_SIZE);
    int tier;

    /* Tier 0: exact coplanar match in cell (radius 0, dot > 0.85, |plane| < 3.5)
     * Tier 1: relaxed same-facing match in 3x3x3 cells (dot > 0.50, |plane| < 18)
     * Tier 2: nearest triangle in 5x5x5 cells (any orientation) */
    for (tier = 0; tier < 3; tier++) {
        int rad = (tier == 0) ? 0 : (tier == 1 ? 1 : 2);
        double min_dot = (tier == 0) ? 0.85 : (tier == 1 ? 0.50 : -2.0);
        double max_perr = (tier == 0) ? 3.5 : (tier == 1 ? 18.0 : 1e9);
        double best_score = 1e30;
        double best_d2 = 1e30;
        double best_w[3] = { 1.0, 0.0, 0.0 };
        s32 best_ti = -1;
        s32 dz, dy, dx;

        for (dz = -rad; dz <= rad; dz++) {
            for (dy = -rad; dy <= rad; dy++) {
                for (dx = -rad; dx <= rad; dx++) {
                    s32 cx = base_cx + dx;
                    s32 cy = base_cy + dy;
                    s32 cz = base_cz + dz;
                    u32 bucket = grid_hash(cx, cy, cz);
                    s32 e = grid->head[bucket];

                    while (e >= 0) {
                        if (grid->cell_x[e] == cx &&
                            grid->cell_y[e] == cy &&
                            grid->cell_z[e] == cz) {
                            u32 ti = grid->tri_idx[e];
                            const psx_tri *t = &tris[ti];
                            double nd = v3_dot(t->normal, face_n);
                            if (nd >= min_dot) {
                                double perr = fabs(v3_dot(t->normal, p) - t->dist);
                                if (perr <= max_perr) {
                                    double w0, w1, w2;
                                    double d2 = closest_pt_tri(p, t->v[0], t->v[1], t->v[2],
                                                               &w0, &w1, &w2);
                                    double score = d2 + perr * perr * 0.25;
                                    if (t->is_mover != face_is_mover)
                                        score += 64.0;
                                    score += 1e-6 * v3_len2(v3_sub(t->centroid, face_centroid));
                                    if (score < best_score) {
                                        best_score = score;
                                        best_d2 = d2;
                                        best_ti = (s32)ti;
                                        best_w[0] = w0;
                                        best_w[1] = w1;
                                        best_w[2] = w2;
                                    }
                                }
                            }
                        }
                        e = grid->next[e];
                    }
                }
            }
        }

        /* Accept Tier 0 only when genuinely close (<= 4 units from triangle);
         * otherwise check 3x3x3 neighborhood before settling. */
        if (best_ti >= 0 && (tier > 0 || best_d2 <= 16.0)) {
            const psx_tri *t = &tris[best_ti];
            int k;
            for (k = 0; k < 3; k++) {
                out_rgb[k] = best_w[0] * t->col[0][k] +
                             best_w[1] * t->col[1][k] +
                             best_w[2] * t->col[2][k];
            }
            return tier;
        }
    }

    /* Ultimate global nearest fallback so no luxel is ever unlit. */
    {
        u32 ti;
        double best_d2 = 1e30;
        double best_w[3] = { 1.0, 0.0, 0.0 };
        s32 best_ti = -1;
        for (ti = 0; ti < tri_count; ti++) {
            const psx_tri *t = &tris[ti];
            double w0, w1, w2;
            double d2 = closest_pt_tri(p, t->v[0], t->v[1], t->v[2], &w0, &w1, &w2);
            if (d2 < best_d2) {
                best_d2 = d2;
                best_ti = (s32)ti;
                best_w[0] = w0; best_w[1] = w1; best_w[2] = w2;
            }
        }
        if (best_ti >= 0) {
            const psx_tri *t = &tris[best_ti];
            int k;
            for (k = 0; k < 3; k++) {
                out_rgb[k] = best_w[0] * t->col[0][k] +
                             best_w[1] * t->col[1][k] +
                             best_w[2] * t->col[2][k];
            }
            return 2;
        }
    }

    out_rgb[0] = out_rgb[1] = out_rgb[2] = 96.0;
    return 2;
}

/* ------------------------------------------------------------------------- */
/* Clamp a 3D luxel point to the convex BSP face polygon & nudge inward      */
/* ------------------------------------------------------------------------- */
static v3 clamp_point_to_face(v3 p, const v3 *verts, const v3 *inward, u32 nv,
                              v3 centroid)
{
    bool outside = false;
    double min_margin = 1e9;
    u32 k;
    v3 q = p;

    for (k = 0; k < nv; k++) {
        double m = v3_dot(v3_sub(p, verts[k]), inward[k]);
        if (m < 0.0)
            outside = true;
        if (m < min_margin)
            min_margin = m;
    }

    if (outside) {
        double best_d2 = 1e30;
        for (k = 0; k < nv; k++) {
            v3 cand = closest_pt_seg(p, verts[k], verts[(k + 1u) % nv]);
            double d2 = v3_len2(v3_sub(p, cand));
            if (d2 < best_d2) {
                best_d2 = d2;
                q = cand;
            }
        }
        /* Nudge slightly inward from boundary so adjacent dark/bright faces
         * never bleed across shared edges. */
        {
            v3 to_c = v3_sub(centroid, q);
            double dist_c = v3_len(to_c);
            if (dist_c > 1e-4) {
                double step = dist_c * 0.15;
                if (step > 0.25) step = 0.25;
                q = v3_add(q, v3_scale(to_c, step / dist_c));
            }
        }
    } else if (min_margin < 0.05) {
        v3 to_c = v3_sub(centroid, q);
        double dist_c = v3_len(to_c);
        if (dist_c > 1e-4) {
            double step = dist_c * 0.10;
            if (step > 0.12) step = 0.12;
            q = v3_add(q, v3_scale(to_c, step / dist_c));
        }
    }

    return q;
}

/* ------------------------------------------------------------------------- */
/* Bake PSX Gouraud lighting into one compiled IBSP v38 file                 */
/* ------------------------------------------------------------------------- */
bool pc_bsplight_bake_file(disc *d, const char *map, s32 zone_filter,
                           const char *bsp_path, double light_scale,
                           pc_bsplight_stats *stats)
{
    FILE *fp = NULL;
    long fsize_l;
    size_t fsize;
    u8 *bsp = NULL;
    u32 lump_ofs[IBSP_LUMPS], lump_len[IBSP_LUMPS];
    u32 num_planes, num_verts, num_texinfo, num_faces, num_edges, num_surfedges, num_models;
    u32 world_face_end;
    const u8 *planes_p, *verts_p, *texinfo_p, *edges_p, *surfedges_p, *models_p;
    u8 *faces_out = NULL;
    u8 *light_out = NULL;
    u32 light_len = 0, light_cap = 0;
    psx_tri *tris = NULL;
    u32 tri_count = 0;
    tri_grid grid;
    u32 fi, lit_faces = 0;
    u64 f_luxels = 0, f_exact = 0, f_relaxed = 0, f_fallback = 0;
    double rgb_sum = 0.0;
    bool ok = false;

    if (!d || !map || !bsp_path)
        return false;

    fp = fopen(bsp_path, "rb");
    if (!fp)
        return false;
    fseek(fp, 0, SEEK_END);
    fsize_l = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (fsize_l < (long)(8u + IBSP_LUMPS * 8u)) {
        fclose(fp);
        return false;
    }
    fsize = (size_t)fsize_l;
    bsp = (u8 *)malloc(fsize);
    if (!bsp || fread(bsp, 1, fsize, fp) != fsize) {
        fclose(fp);
        free(bsp);
        return false;
    }
    fclose(fp);

    if (rd_u32(bsp + 0) != IBSP_IDENT || rd_u32(bsp + 4) != IBSP_VERSION) {
        fprintf(stderr, "  bake-light: %s is not IBSP v38\n", bsp_path);
        free(bsp);
        return false;
    }

    for (fi = 0; fi < IBSP_LUMPS; fi++) {
        lump_ofs[fi] = rd_u32(bsp + 8u + fi * 8u);
        lump_len[fi] = rd_u32(bsp + 8u + fi * 8u + 4u);
        if ((size_t)lump_ofs[fi] + (size_t)lump_len[fi] > fsize) {
            fprintf(stderr, "  bake-light: %s corrupt lump %u\n", bsp_path, (unsigned)fi);
            free(bsp);
            return false;
        }
    }

    planes_p    = bsp + lump_ofs[LUMP_PLANES];
    verts_p     = bsp + lump_ofs[LUMP_VERTEXES];
    texinfo_p   = bsp + lump_ofs[LUMP_TEXINFO];
    edges_p     = bsp + lump_ofs[LUMP_EDGES];
    surfedges_p = bsp + lump_ofs[LUMP_SURFEDGES];
    models_p    = bsp + lump_ofs[LUMP_MODELS];

    num_planes    = lump_len[LUMP_PLANES] / 20u;
    num_verts     = lump_len[LUMP_VERTEXES] / 12u;
    num_texinfo   = lump_len[LUMP_TEXINFO] / 76u;
    num_faces     = lump_len[LUMP_FACES] / 20u;
    num_edges     = lump_len[LUMP_EDGES] / 4u;
    num_surfedges = lump_len[LUMP_SURFEDGES] / 4u;
    num_models    = lump_len[LUMP_MODELS] / 48u;

    world_face_end = num_faces;
    if (num_models > 0) {
        u32 ff = rd_u32(models_p + 40u);
        u32 nf = rd_u32(models_p + 44u);
        if (ff + nf <= num_faces)
            world_face_end = ff + nf;
    }

    if (!extract_psx_triangles(d, map, zone_filter, &tris, &tri_count)) {
        fprintf(stderr, "  bake-light: %s failed to extract PSX triangles\n", bsp_path);
        free(bsp);
        return false;
    }

    grid_init(&grid);
    for (fi = 0; fi < tri_count; fi++)
        grid_insert_tri(&grid, &tris[fi], fi);

    faces_out = (u8 *)malloc(lump_len[LUMP_FACES] ? lump_len[LUMP_FACES] : 1u);
    if (!faces_out)
        goto cleanup;
    if (lump_len[LUMP_FACES])
        memcpy(faces_out, bsp + lump_ofs[LUMP_FACES], lump_len[LUMP_FACES]);

    light_cap = 262144u;
    light_out = (u8 *)malloc(light_cap);
    if (!light_out)
        goto cleanup;

    for (fi = 0; fi < num_faces; fi++) {
        u8 *f = faces_out + (size_t)fi * 20u;
        u16 planenum  = rd_u16(f + 0);
        s16 side      = rd_s16(f + 2);
        s32 firstedge = rd_s32(f + 4);
        s16 numedges  = rd_s16(f + 8);
        s16 texinfo_i = rd_s16(f + 10);
        const u8 *ti;
        u32 tex_flags;
        v3 face_n, s_vec, t_vec, centroid = { 0, 0, 0 };
        double face_d, s_ofs, t_ofs;
        v3 fverts[MAX_FACE_VERTS], inward[MAX_FACE_VERTS];
        u32 nv, k;
        double min_s = 1e30, max_s = -1e30, min_t = 1e30, max_t = -1e30;
        int bmin_s, bmax_s, bmin_t, bmax_t, lw, lh;
        v3 row0 = { 0, 0, 0 }, row1 = { 0, 0, 0 }, row2 = { 0, 0, 0 };
        double det;
        bool det_ok;
        bool face_is_mover = (fi >= world_face_end);
        u32 need_bytes;
        int ix, iy;

        /* Default to unlit until proven lightmapped. */
        f[12] = 255u; f[13] = 255u; f[14] = 255u; f[15] = 255u;
        pc_put_le32(f + 16, (u32)-1);

        if (planenum >= num_planes || texinfo_i < 0 || (u32)texinfo_i >= num_texinfo ||
            numedges < 3 || firstedge < 0 ||
            (u32)firstedge + (u32)numedges > num_surfedges)
            continue;

        ti = texinfo_p + (size_t)texinfo_i * 76u;
        tex_flags = rd_u32(ti + 32u);
        if (tex_flags & (PC_SURF_SKY | PC_SURF_WARP | PC_SURF_NODRAW))
            continue;

        s_vec.x = rd_f32(ti + 0);  s_vec.y = rd_f32(ti + 4);  s_vec.z = rd_f32(ti + 8);  s_ofs = rd_f32(ti + 12);
        t_vec.x = rd_f32(ti + 16); t_vec.y = rd_f32(ti + 20); t_vec.z = rd_f32(ti + 24); t_ofs = rd_f32(ti + 28);

        {
            const u8 *pl = planes_p + (size_t)planenum * 20u;
            face_n.x = rd_f32(pl + 0);
            face_n.y = rd_f32(pl + 4);
            face_n.z = rd_f32(pl + 8);
            face_d   = rd_f32(pl + 12);
            if (side != 0) {
                face_n.x = -face_n.x;
                face_n.y = -face_n.y;
                face_n.z = -face_n.z;
                face_d   = -face_d;
            }
        }

        nv = (u32)numedges;
        if (nv > MAX_FACE_VERTS)
            nv = MAX_FACE_VERTS;

        for (k = 0; k < nv; k++) {
            s32 se = rd_s32(surfedges_p + (size_t)(firstedge + (s32)k) * 4u);
            u32 ei = (se >= 0) ? (u32)se : (u32)(-se);
            u16 vi;
            const u8 *vp;
            double sv, tv;

            if (ei >= num_edges) {
                nv = 0;
                break;
            }
            vi = rd_u16(edges_p + (size_t)ei * 4u + (se >= 0 ? 0u : 2u));
            if (vi >= num_verts) {
                nv = 0;
                break;
            }
            vp = verts_p + (size_t)vi * 12u;
            fverts[k].x = rd_f32(vp + 0);
            fverts[k].y = rd_f32(vp + 4);
            fverts[k].z = rd_f32(vp + 8);
            centroid = v3_add(centroid, fverts[k]);

            sv = v3_dot(fverts[k], s_vec) + s_ofs;
            tv = v3_dot(fverts[k], t_vec) + t_ofs;
            if (sv < min_s) min_s = sv;
            if (sv > max_s) max_s = sv;
            if (tv < min_t) min_t = tv;
            if (tv > max_t) max_t = tv;
        }
        if (nv < 3u)
            continue;
        centroid = v3_scale(centroid, 1.0 / (double)nv);

        /* Exact Quake II lightmap grid dimensions (matching ref_gl/ref_soft/fnTech2). */
        bmin_s = (int)floor(min_s / 16.0);
        bmax_s = (int)ceil(max_s / 16.0);
        bmin_t = (int)floor(min_t / 16.0);
        bmax_t = (int)ceil(max_t / 16.0);
        lw = bmax_s - bmin_s + 1;
        lh = bmax_t - bmin_t + 1;
        if (lw < 1 || lh < 1 || lw > 256 || lh > 256)
            continue;

        /* Precompute inward edge normals in face plane for convex clamping. */
        for (k = 0; k < nv; k++) {
            v3 edge = v3_sub(fverts[(k + 1u) % nv], fverts[k]);
            v3 inw = v3_cross(edge, face_n);
            double il = v3_len(inw);
            if (il > 1e-6) {
                inw = v3_scale(inw, 1.0 / il);
                if (v3_dot(v3_sub(centroid, fverts[k]), inw) < 0.0)
                    inw = v3_scale(inw, -1.0);
            } else {
                inw.x = inw.y = inw.z = 0.0;
            }
            inward[k] = inw;
        }

        /* Precompute 3x3 inverse for [s_vec; t_vec; face_n] * P = [s-s_ofs; t-t_ofs; face_d]. */
        {
            v3 c0 = v3_cross(t_vec, face_n);
            v3 c1 = v3_cross(face_n, s_vec);
            v3 c2 = v3_cross(s_vec, t_vec);
            det = v3_dot(s_vec, c0);
            det_ok = (fabs(det) > 1e-9);
            if (det_ok) {
                double inv = 1.0 / det;
                row0 = v3_scale(c0, inv);
                row1 = v3_scale(c1, inv);
                row2 = v3_scale(c2, inv);
            }
        }

        need_bytes = (u32)(lw * lh * 3);
        if (light_len + need_bytes > light_cap) {
            u32 ncap = light_cap;
            u8 *g;
            while (ncap < light_len + need_bytes)
                ncap *= 2u;
            g = (u8 *)realloc(light_out, ncap);
            if (!g)
                goto cleanup;
            light_out = g;
            light_cap = ncap;
        }

        f[12] = 0u; f[13] = 255u; f[14] = 255u; f[15] = 255u;
        pc_put_le32(f + 16, light_len);
        lit_faces++;

        for (iy = 0; iy < lh; iy++) {
            double t_rhs = (double)(bmin_t + iy) * 16.0 - t_ofs;
            for (ix = 0; ix < lw; ix++) {
                double s_rhs = (double)(bmin_s + ix) * 16.0 - s_ofs;
                v3 p;
                double rgb[3];
                int tier, ch;
                u8 *dst = light_out + light_len + (size_t)(iy * lw + ix) * 3u;

                if (det_ok) {
                    p = v3_add(v3_add(v3_scale(row0, s_rhs), v3_scale(row1, t_rhs)),
                               v3_scale(row2, face_d));
                    p = clamp_point_to_face(p, fverts, inward, nv, centroid);
                } else {
                    p = centroid;
                }

                tier = sample_psx_luxel(tris, tri_count, &grid,
                                        p, face_n, face_is_mover, centroid, rgb);
                f_luxels++;
                if (tier == 0) f_exact++;
                else if (tier == 1) f_relaxed++;
                else f_fallback++;

                for (ch = 0; ch < 3; ch++) {
                    int val = (int)floor(rgb[ch] * light_scale + 0.5);
                    if (val < 0) val = 0;
                    if (val > 255) val = 255;
                    dst[ch] = (u8)val;
                    rgb_sum += (double)val;
                }
            }
        }
        light_len += need_bytes;
    }

    if (light_len > RETAIL_MAX_LIGHTING) {
        fprintf(stderr, "  bake-light: %s LUMP_LIGHTING %u bytes exceeds 2 MiB retail limit!\n",
                bsp_path, (unsigned)light_len);
        goto cleanup;
    }

    /* Rebuild IBSP v38 file in-memory with updated LUMP_FACES + LUMP_LIGHTING. */
    {
        u32 out_ofs[IBSP_LUMPS], out_len[IBSP_LUMPS];
        size_t total_out = 8u + IBSP_LUMPS * 8u;
        u8 *out_buf;
        u32 li;

        for (li = 0; li < IBSP_LUMPS; li++) {
            u32 len = (li == LUMP_LIGHTING) ? light_len : lump_len[li];
            total_out = (total_out + 3u) & ~(size_t)3u;
            out_ofs[li] = (u32)total_out;
            out_len[li] = len;
            total_out += len;
        }
        total_out = (total_out + 3u) & ~(size_t)3u;

        out_buf = (u8 *)calloc(1u, total_out);
        if (!out_buf)
            goto cleanup;

        pc_put_le32(out_buf + 0, IBSP_IDENT);
        pc_put_le32(out_buf + 4, IBSP_VERSION);
        for (li = 0; li < IBSP_LUMPS; li++) {
            const u8 *src;
            pc_put_le32(out_buf + 8u + li * 8u,      out_ofs[li]);
            pc_put_le32(out_buf + 8u + li * 8u + 4u, out_len[li]);
            if (out_len[li] == 0)
                continue;
            if (li == LUMP_FACES)
                src = faces_out;
            else if (li == LUMP_LIGHTING)
                src = light_out;
            else
                src = bsp + lump_ofs[li];
            memcpy(out_buf + out_ofs[li], src, out_len[li]);
        }

        fp = fopen(bsp_path, "wb");
        if (!fp || fwrite(out_buf, 1, total_out, fp) != total_out) {
            if (fp) fclose(fp);
            free(out_buf);
            fprintf(stderr, "  bake-light: failed to write %s\n", bsp_path);
            goto cleanup;
        }
        fclose(fp);
        free(out_buf);
    }

    {
        const char *base = strrchr(bsp_path, '/');
        const char *b2 = strrchr(bsp_path, '\\');
        double pct_exact = f_luxels ? (100.0 * (double)f_exact / (double)f_luxels) : 100.0;
        double mean_rgb = f_luxels ? (rgb_sum / (3.0 * (double)f_luxels)) : 0.0;
        if (b2 && (!base || b2 > base)) base = b2;
        base = base ? base + 1 : bsp_path;
        printf("  bake %-16s: %5u/%5u faces, %6.1f KB, %.1f%% exact (%llu/%llu), meanRGB=%.1f\n",
               base, (unsigned)lit_faces, (unsigned)num_faces,
               (double)light_len / 1024.0, pct_exact,
               (unsigned long long)f_exact, (unsigned long long)f_luxels,
               mean_rgb);
        fflush(stdout);
    }

    if (stats) {
        stats->bsps_baked++;
        stats->total_faces += num_faces;
        stats->lit_faces += lit_faces;
        stats->total_luxels += f_luxels;
        stats->exact_luxels += f_exact;
        stats->relaxed_luxels += f_relaxed;
        stats->fallback_luxels += f_fallback;
        stats->total_light_bytes += light_len;
    }
    ok = true;

cleanup:
    if (!ok && stats)
        stats->bsps_failed++;
    grid_free(&grid);
    free(tris);
    free(faces_out);
    free(light_out);
    free(bsp);
    return ok;
}

static bool file_exists(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp)
        return false;
    fclose(fp);
    return true;
}

u32 pc_bsplight_bake_map(disc *d, const char *map, const char *outdir,
                         double light_scale, pc_bsplight_stats *stats)
{
    char map_lower[32], bsp_path[1024];
    u32 baked = 0, z;

    pc_strtolower(map_lower, sizeof(map_lower), map);

    snprintf(bsp_path, sizeof(bsp_path), "%s/maps/%s.bsp", outdir, map_lower);
    if (file_exists(bsp_path)) {
        if (pc_bsplight_bake_file(d, map, -1, bsp_path, light_scale, stats))
            baked++;
    }

    for (z = 0; z < 16u; z++) {
        snprintf(bsp_path, sizeof(bsp_path), "%s/maps/%s_z%u.bsp",
                 outdir, map_lower, (unsigned)z);
        if (file_exists(bsp_path)) {
            if (pc_bsplight_bake_file(d, map, (s32)z, bsp_path, light_scale, stats))
                baked++;
        }
    }

    return baked;
}
