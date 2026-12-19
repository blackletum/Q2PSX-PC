#include "pc_maps.h"

#include "classtable.h"
#include "collision.h"
#include "entity.h"
#include "events.h"
#include "itemtable.h"
#include "level.h"
#include "leveltable.h"
#include "mover.h"
#include "points.h"
#include "population.h"
#include "scene.h"
#include "userfuncs.h"
#include "worldscale.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MAX_POLY_VERTS 16u
#define WORLD_SCALE_INV 0.1

/* ------------------------------------------------------------------------- */
/* Small 3D / 2D vector helpers                                              */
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
static double v3_len(v3 a) { return sqrt(v3_dot(a, a)); }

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

static v3 clean_unit(v3 n)
{
    double ln;
    if (fabs(n.x) < 1e-4) n.x = 0.0;
    if (fabs(n.y) < 1e-4) n.y = 0.0;
    if (fabs(n.z) < 1e-4) n.z = 0.0;
    ln = v3_len(n);
    if (ln > 1e-6)
        n = v3_scale(n, 1.0 / ln);
    return n;
}

static int psx_yaw_to_q2_deg(s32 psx_yaw)
{
    double deg = fmod(-(double)psx_yaw * (360.0 / 4096.0), 360.0);
    if (deg < 0.0)
        deg += 360.0;
    return (int)floor(deg + 0.5) % 360;
}

/* ------------------------------------------------------------------------- */
/* Face representation (planar convex polygon + Valve 220 UV projection)     */
/* ------------------------------------------------------------------------- */
typedef struct map_poly {
    v3     pts[MAX_POLY_VERTS]; /* CW order as viewed from inside room */
    u32    npts;
    v3     normal;              /* unit outward normal pointing into room */
    double dist;                /* dot(normal, pts[0]) */
    v3     u_axis;              /* unit Valve 220 U axis */
    v3     v_axis;              /* unit Valve 220 V axis */
    double u_scale;
    double v_scale;
    double u_off;
    double v_off;
    u32    wal_w, wal_h;
    bool   can_tile;            /* raw_w == wal_w && raw_h == wal_h */
    u32    surf_flags;
    u32    light_value;         /* SURF_LIGHT intensity (0 = non-emissive) */
    s32    mover_id;            /* -1 = worldspawn, >= 0 = mover group */
    char   texname[32];
    u64    merge_key;           /* fast coplanar/UV-compatibility key */
    bool   merged;
} map_poly;

typedef struct mover_info {
    s32  zone;
    u32  mover_index;
    s16  nodes[Q2_MOVER_MAX_PARTS];
    u32  part_count;
    u8   axis;
    s16  target;
    s16  speed;
    u16  wait_reset;
    s32  partner_global; /* -1 if single leaf */
    bool is_lift;
} mover_info;

/* Compute Valve 220 UV projection from 3 non-collinear vertices and target UVs. */
static void compute_valve220_uv(const v3 p[3], const double uv[3][2],
                                v3 normal, u32 wal_w, u32 wal_h,
                                v3 *out_ua, double *out_us, double *out_uo,
                                v3 *out_va, double *out_vs, double *out_vo)
{
    v3 e1 = v3_sub(p[1], p[0]);
    v3 e2 = v3_sub(p[2], p[0]);
    v3 cr = v3_cross(e1, e2);
    double denom = v3_dot(cr, normal);
    v3 gu = { 0, 0, 0 }, gv = { 0, 0, 0 };
    double lu, lv;

    if (fabs(denom) > 1e-6) {
        v3 d1 = v3_scale(v3_cross(e2, normal), 1.0 / denom);
        v3 d2 = v3_scale(v3_cross(normal, e1), 1.0 / denom);
        gu = v3_add(v3_scale(d1, uv[1][0] - uv[0][0]),
                    v3_scale(d2, uv[2][0] - uv[0][0]));
        gv = v3_add(v3_scale(d1, uv[1][1] - uv[0][1]),
                    v3_scale(d2, uv[2][1] - uv[0][1]));
    }

    /* Fallback orthogonal tangent basis in plane when gradient is degenerate. */
    {
        v3 up = (fabs(normal.z) < 0.9) ? (v3){ 0, 0, 1 } : (v3){ 1, 0, 0 };
        v3 t1 = v3_cross(up, normal);
        double lt1 = v3_len(t1);
        v3 t2;
        if (lt1 > 1e-6) t1 = v3_scale(t1, 1.0 / lt1);
        else            t1 = (v3){ 1, 0, 0 };
        t2 = v3_cross(normal, t1);

        lu = v3_len(gu);
        if (lu > 1e-5 && lu < 100.0) {
            *out_ua = clean_unit(v3_scale(gu, 1.0 / lu));
            *out_us = 1.0 / lu;
            /* Snap scales within 2% of canonical Q2 powers (0.5, 1.0, 2.0). */
            if (fabs(*out_us - 1.0) < 0.025)      *out_us = 1.0;
            else if (fabs(*out_us - 0.5) < 0.015) *out_us = 0.5;
            else if (fabs(*out_us - 2.0) < 0.05)  *out_us = 2.0;
            *out_uo = uv[0][0] - v3_dot(*out_ua, p[0]) / (*out_us);
        } else {
            *out_ua = clean_unit(t1);
            *out_us = 1.0;
            *out_uo = uv[0][0];
        }

        lv = v3_len(gv);
        if (lv > 1e-5 && lv < 100.0) {
            *out_va = clean_unit(v3_scale(gv, 1.0 / lv));
            *out_vs = 1.0 / lv;
            if (fabs(*out_vs - 1.0) < 0.025)      *out_vs = 1.0;
            else if (fabs(*out_vs - 0.5) < 0.015) *out_vs = 0.5;
            else if (fabs(*out_vs - 2.0) < 0.05)  *out_vs = 2.0;
            *out_vo = uv[0][1] - v3_dot(*out_va, p[0]) / (*out_vs);
        } else {
            *out_va = clean_unit(t2);
            *out_vs = 1.0;
            *out_vo = uv[0][1];
        }
    }

    if (wal_w > 0) {
        *out_uo = fmod(*out_uo, (double)wal_w);
        if (*out_uo < 0.0) *out_uo += (double)wal_w;
    }
    if (wal_h > 0) {
        *out_vo = fmod(*out_vo, (double)wal_h);
        if (*out_vo < 0.0) *out_vo += (double)wal_h;
    }
}

static u64 compute_merge_key(const map_poly *mp)
{
    s32 key[7];
    key[0] = mp->mover_id;
    key[1] = (s32)mp->surf_flags;
    key[2] = (s32)floor(mp->normal.x * 64.0 + 0.5);
    key[3] = (s32)floor(mp->normal.y * 64.0 + 0.5);
    key[4] = (s32)floor(mp->normal.z * 64.0 + 0.5);
    key[5] = (s32)floor(mp->dist + 0.5);
    key[6] = (s32)mp->light_value;
    return pc_fnv1a64(key, sizeof(key)) ^ pc_fnv1a64(mp->texname, strlen(mp->texname));
}

static bool pts_near(v3 a, v3 b, double eps)
{
    double dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return (dx * dx + dy * dy + dz * dz) <= eps * eps;
}

static double wrap_diff(double a, double b, double period)
{
    double d = fabs(a - b);
    if (period > 0.0 && d > period * 0.5)
        d = fabs(d - period);
    return d;
}

static bool polys_uv_compatible(const map_poly *a, const map_poly *b)
{
    if (a->merge_key != b->merge_key)
        return false;
    if (a->mover_id != b->mover_id || a->surf_flags != b->surf_flags ||
        a->light_value != b->light_value)
        return false;
    if (strcmp(a->texname, b->texname) != 0)
        return false;
    if (v3_dot(a->normal, b->normal) < 0.999)
        return false;
    if (fabs(a->dist - b->dist) > 0.5)
        return false;
    if (!a->can_tile || !b->can_tile)
        return false;
    if (v3_dot(a->u_axis, b->u_axis) < 0.99 ||
        v3_dot(a->v_axis, b->v_axis) < 0.99)
        return false;
    if (fabs(a->u_scale - b->u_scale) > 0.08 ||
        fabs(a->v_scale - b->v_scale) > 0.08)
        return false;
    if (wrap_diff(a->u_off, b->u_off, (double)a->wal_w) > 3.5 ||
        wrap_diff(a->v_off, b->v_off, (double)a->wal_h) > 3.5)
        return false;
    return true;
}

/* Try merging two coplanar CW polygons sharing a reversed edge into one convex
 * polygon (<= MAX_POLY_VERTS, max span <= 256 so Q2 lightmaps stay crisp). */
static bool try_merge_polys(map_poly *a, const map_poly *b)
{
    u32 ia, ib, k;
    v3 merged[MAX_POLY_VERTS * 2u];
    v3 clean[MAX_POLY_VERTS * 2u];
    u32 nm = 0, nc = 0;
    double mn[3] = { 1e9, 1e9, 1e9 }, mx[3] = { -1e9, -1e9, -1e9 };
    bool found_edge = false;
    u32 ea = 0, eb = 0;

    for (ia = 0; ia < a->npts && !found_edge; ia++) {
        v3 a0 = a->pts[ia];
        v3 a1 = a->pts[(ia + 1u) % a->npts];
        for (ib = 0; ib < b->npts; ib++) {
            v3 b0 = b->pts[ib];
            v3 b1 = b->pts[(ib + 1u) % b->npts];
            if (pts_near(a0, b1, 0.75) && pts_near(a1, b0, 0.75)) {
                ea = ia;
                eb = ib;
                found_edge = true;
                break;
            }
        }
    }
    if (!found_edge)
        return false;

    /* Splice A from ea+1 around to ea, then B from eb+1 around to eb. */
    for (k = 1u; k < a->npts; k++)
        merged[nm++] = a->pts[(ea + k) % a->npts];
    for (k = 1u; k < b->npts; k++)
        merged[nm++] = b->pts[(eb + k) % b->npts];

    /* Collapse duplicate and collinear vertices while verifying CW convexity. */
    for (k = 0; k < nm; k++) {
        v3 prev = merged[(k + nm - 1u) % nm];
        v3 cur  = merged[k];
        v3 next = merged[(k + 1u) % nm];
        v3 e1, e2, cr;
        double turn;

        if (pts_near(cur, prev, 0.25))
            continue;
        e1 = v3_sub(cur, prev);
        e2 = v3_sub(next, cur);
        cr = v3_cross(e2, e1); /* CW in plane => dot(e2 x e1, N) >= 0 */
        turn = v3_dot(cr, a->normal);

        /* Reject concave vertex. */
        if (turn < -0.5)
            return false;
        /* Drop collinear intermediate vertex (dot(e1,e2) > 0 and |cross| ~ 0). */
        if (fabs(turn) <= 0.5 && v3_dot(e1, e2) > 0.0)
            continue;

        clean[nc++] = cur;
    }

    if (nc < 3u || nc > 10u)
        return false;

    /* Verify final polygon convexity & keep dimensions within 256 units so
     * Quake II lightmap surface extents remain well within limits. */
    for (k = 0; k < nc; k++) {
        v3 p0 = clean[k];
        v3 p1 = clean[(k + 1u) % nc];
        v3 p2 = clean[(k + 2u) % nc];
        double turn = v3_dot(v3_cross(v3_sub(p2, p1), v3_sub(p1, p0)), a->normal);
        if (turn < -0.25)
            return false;
        if (p0.x < mn[0]) mn[0] = p0.x;
        if (p0.x > mx[0]) mx[0] = p0.x;
        if (p0.y < mn[1]) mn[1] = p0.y;
        if (p0.y > mx[1]) mx[1] = p0.y;
        if (p0.z < mn[2]) mn[2] = p0.z;
        if (p0.z > mx[2]) mx[2] = p0.z;
    }
    if (mx[0] - mn[0] > 256.0 || mx[1] - mn[1] > 256.0 || mx[2] - mn[2] > 256.0)
        return false;

    memcpy(a->pts, clean, nc * sizeof(v3));
    a->npts = nc;
    return true;
}

typedef struct poly_sort_ref {
    u64 key;
    u32 idx;
} poly_sort_ref;

static int cmp_poly_ref(const void *pa, const void *pb)
{
    u64 a = ((const poly_sort_ref *)pa)->key;
    u64 b = ((const poly_sort_ref *)pb)->key;
    if (a < b) return -1;
    if (a > b) return 1;
    return 0;
}

static void merge_coplanar_polys(map_poly *polys, u32 count)
{
    poly_sort_ref *refs;
    u32 i, start;

    if (count < 2u)
        return;

    refs = (poly_sort_ref *)malloc((size_t)count * sizeof(poly_sort_ref));
    if (!refs)
        return;
    for (i = 0; i < count; i++) {
        refs[i].key = polys[i].merge_key;
        refs[i].idx = i;
    }
    qsort(refs, count, sizeof(poly_sort_ref), cmp_poly_ref);

    start = 0;
    while (start < count) {
        u32 end = start + 1u;
        bool changed = true;

        while (end < count && refs[end].key == refs[start].key)
            end++;

        while (changed && (end - start) > 1u) {
            u32 a_i, b_i;
            changed = false;
            for (a_i = start; a_i < end; a_i++) {
                map_poly *pa = &polys[refs[a_i].idx];
                if (pa->merged)
                    continue;
                for (b_i = a_i + 1u; b_i < end; b_i++) {
                    map_poly *pb = &polys[refs[b_i].idx];
                    if (pb->merged)
                        continue;
                    if (!polys_uv_compatible(pa, pb))
                        continue;
                    if (try_merge_polys(pa, pb)) {
                        pb->merged = true;
                        changed = true;
                    }
                }
            }
        }
        start = end;
    }

    free(refs);
}

/* ------------------------------------------------------------------------- */
/* Brush emission in Quake II Valve 220 .map syntax                          */
/* ------------------------------------------------------------------------- */
static void fmt_pt(char *buf, size_t cap, v3 p)
{
    snprintf(buf, cap, "( %.2f %.2f %.2f )", p.x, p.y, p.z);
}

static void emit_extruded_brush(FILE *fp, const map_poly *mp, double thick,
                                u32 content_flags)
{
    char s0[64], s1[64], s2[64];
    v3 back[MAX_POLY_VERTS];
    u32 i;
    u32 front_cont = content_flags;
    u32 side_surf = PC_SURF_NODRAW;

    for (i = 0; i < mp->npts; i++)
        back[i] = v3_sub(mp->pts[i], v3_scale(mp->normal, thick));

    if (mp->surf_flags & (PC_SURF_TRANS33 | PC_SURF_TRANS66))
        front_cont |= PC_CONTENTS_WINDOW;

    fprintf(fp, "{\n");

    /* 1. Front visible face (CW as viewed from room -> outward normal = +N) */
    fmt_pt(s0, sizeof(s0), mp->pts[0]);
    fmt_pt(s1, sizeof(s1), mp->pts[1]);
    fmt_pt(s2, sizeof(s2), mp->pts[2]);
    fprintf(fp, " %s %s %s %s [ %.5f %.5f %.5f %.3f ] [ %.5f %.5f %.5f %.3f ] 0 %.5f %.5f %u %u %u\n",
            s0, s1, s2, mp->texname,
            mp->u_axis.x, mp->u_axis.y, mp->u_axis.z, mp->u_off,
            mp->v_axis.x, mp->v_axis.y, mp->v_axis.z, mp->v_off,
            mp->u_scale, mp->v_scale,
            (unsigned)front_cont, (unsigned)mp->surf_flags,
            (unsigned)mp->light_value);

    /* 2. Back hidden face (reversed -> outward normal = -N) */
    fmt_pt(s0, sizeof(s0), back[0]);
    fmt_pt(s1, sizeof(s1), back[2]);
    fmt_pt(s2, sizeof(s2), back[1]);
    fprintf(fp, " %s %s %s common/nodraw [ 1 0 0 0 ] [ 0 -1 0 0 ] 0 1 1 %u %u 0\n",
            s0, s1, s2, (unsigned)front_cont, (unsigned)side_surf);

    /* 3. Side hidden faces (p0=P[i], p1=back[i], p2=P[j] -> normal = N x E) */
    {
        v3 emitted_n[MAX_POLY_VERTS];
        double emitted_d[MAX_POLY_VERTS];
        u32 emitted_c = 0;

        for (i = 0; i < mp->npts; i++) {
            u32 j = (i + 1u) % mp->npts;
            v3 edge = v3_sub(mp->pts[j], mp->pts[i]);
            v3 sn = v3_cross(mp->normal, edge);
            double sl = v3_len(sn);
            double sd;
            bool dup_plane = false;
            u32 k;

            if (sl < 0.25)
                continue;
            sn = v3_scale(sn, 1.0 / sl);
            sd = v3_dot(sn, mp->pts[i]);
            for (k = 0; k < emitted_c; k++) {
                if (v3_dot(sn, emitted_n[k]) > 0.9995 && fabs(sd - emitted_d[k]) < 0.1) {
                    dup_plane = true;
                    break;
                }
            }
            if (dup_plane)
                continue;
            emitted_n[emitted_c] = sn;
            emitted_d[emitted_c] = sd;
            emitted_c++;

            fmt_pt(s0, sizeof(s0), mp->pts[i]);
            fmt_pt(s1, sizeof(s1), back[i]);
            fmt_pt(s2, sizeof(s2), mp->pts[j]);
            fprintf(fp, " %s %s %s common/nodraw [ 1 0 0 0 ] [ 0 -1 0 0 ] 0 1 1 %u %u 0\n",
                    s0, s1, s2, (unsigned)front_cont, (unsigned)side_surf);
        }
    }

    fprintf(fp, "}\n");
}

static void emit_box_brush(FILE *fp, double x0, double y0, double z0,
                           double x1, double y1, double z1,
                           const char *tex, u32 cont, u32 surf)
{
    fprintf(fp, "{\n");
    fprintf(fp, " ( %.1f %.1f %.1f ) ( %.1f %.1f %.1f ) ( %.1f %.1f %.1f ) %s [ 1 0 0 0 ] [ 0 -1 0 0 ] 0 1 1 %u %u 0\n",
            x0, y0, z1, x0, y1, z1, x1, y1, z1, tex, (unsigned)cont, (unsigned)surf);
    fprintf(fp, " ( %.1f %.1f %.1f ) ( %.1f %.1f %.1f ) ( %.1f %.1f %.1f ) %s [ 1 0 0 0 ] [ 0 -1 0 0 ] 0 1 1 %u %u 0\n",
            x0, y0, z0, x1, y0, z0, x1, y1, z0, tex, (unsigned)cont, (unsigned)surf);
    fprintf(fp, " ( %.1f %.1f %.1f ) ( %.1f %.1f %.1f ) ( %.1f %.1f %.1f ) %s [ 0 1 0 0 ] [ 0 0 -1 0 ] 0 1 1 %u %u 0\n",
            x1, y0, z0, x1, y0, z1, x1, y1, z1, tex, (unsigned)cont, (unsigned)surf);
    fprintf(fp, " ( %.1f %.1f %.1f ) ( %.1f %.1f %.1f ) ( %.1f %.1f %.1f ) %s [ 0 1 0 0 ] [ 0 0 -1 0 ] 0 1 1 %u %u 0\n",
            x0, y0, z0, x0, y1, z0, x0, y1, z1, tex, (unsigned)cont, (unsigned)surf);
    fprintf(fp, " ( %.1f %.1f %.1f ) ( %.1f %.1f %.1f ) ( %.1f %.1f %.1f ) %s [ 1 0 0 0 ] [ 0 0 -1 0 ] 0 1 1 %u %u 0\n",
            x0, y1, z0, x1, y1, z0, x1, y1, z1, tex, (unsigned)cont, (unsigned)surf);
    fprintf(fp, " ( %.1f %.1f %.1f ) ( %.1f %.1f %.1f ) ( %.1f %.1f %.1f ) %s [ 1 0 0 0 ] [ 0 0 -1 0 ] 0 1 1 %u %u 0\n",
            x0, y0, z0, x0, y0, z1, x1, y0, z1, tex, (unsigned)cont, (unsigned)surf);
    fprintf(fp, "}\n");
}

/* ------------------------------------------------------------------------- */
/* PSX creature/item -> retail PC Quake II entity classname mappings         */
/* ------------------------------------------------------------------------- */
static const char *map_monster_classname(u32 class_id, const char *psx_name)
{
    switch (class_id) {
    case 19: return "monster_soldier_light";
    case 18: return "monster_soldier";
    case 20: return "monster_soldier_ss";
    case 12: return "monster_infantry";
    case  8: return "monster_flyer";
    case 17: return "monster_parasite";
    case  1: return "monster_berserk";
    case  9: return "monster_gladiator";
    case 10: return "monster_gunner";
    case 25: return "monster_tank_commander";
    case 15: return "monster_medic";
    case 11: return "monster_hover";
    case  5: return "monster_chick";
    case  6: return "monster_flipper";
    case 34: return "misc_insane";
    case 24: return "monster_supertank";
    case  2: return "monster_boss2";
    case 13: return "monster_jorg";
    case 14: return "monster_makron";
    case 27: return "monster_commander_body";
    /* PSX-exclusive monsters map to closest retail PC Q2 archetype so maps
     * load cleanly without unknown-entity errors in vanilla quake2.exe. */
    case 28: return "monster_gladiator";      /* Arachner */
    case 29: return "monster_hover";          /* Blitz */
    case 31: return "monster_gunner";         /* Flamer */
    case 32: return "monster_supertank";      /* Strider */
    default: break;
    }
    if (psx_name && pc_ieq(psx_name, "Soldier")) return "monster_soldier";
    return NULL;
}

static const char *map_item_classname(const char *model_name)
{
    if (!model_name || !*model_name) return NULL;
    if (pc_ieq(model_name, "Adrenal P"))    return "item_adrenaline";
    if (pc_ieq(model_name, "Body P"))       return "item_armor_body";
    if (pc_ieq(model_name, "Combat P"))     return "item_armor_combat";
    if (pc_ieq(model_name, "Jacket P"))     return "item_armor_jacket";
    if (pc_ieq(model_name, "Shard P"))      return "item_armor_shard";
    if (pc_ieq(model_name, "Bandol P"))     return "item_bandolier";
    if (pc_ieq(model_name, "!Breather P"))  return "item_breather";
    if (pc_ieq(model_name, "Enviro P"))     return "item_enviro";
    if (pc_ieq(model_name, "Stimpack P"))   return "item_health_small";
    if (pc_ieq(model_name, "Medi P"))       return "item_health";
    if (pc_ieq(model_name, "Large Medi P")) return "item_health_large";
    if (pc_ieq(model_name, "Mega Medi P"))  return "item_health_mega";
    if (pc_ieq(model_name, "Invulner P"))   return "item_invulnerability";
    if (pc_ieq(model_name, "Pack P"))       return "item_pack";
    if (pc_ieq(model_name, "Screen P"))     return "item_power_screen";
    if (pc_ieq(model_name, "Shield P"))     return "item_power_shield";
    if (pc_ieq(model_name, "Quaddamage P")) return "item_quad";
    if (pc_ieq(model_name, "Silence P"))    return "item_silencer";
    if (pc_ieq(model_name, "Barrel P"))     return "misc_explobox";
    if (pc_ieq(model_name, "Bullets P"))    return "ammo_bullets";
    if (pc_ieq(model_name, "Cells P"))      return "ammo_cells";
    if (pc_ieq(model_name, "Grenade P"))    return "ammo_grenades";
    if (pc_ieq(model_name, "Rockets P"))    return "ammo_rockets";
    if (pc_ieq(model_name, "Shells P"))     return "ammo_shells";
    if (pc_ieq(model_name, "Slugs P"))      return "ammo_slugs";
    if (pc_ieq(model_name, "Bfg P"))        return "weapon_bfg";
    if (pc_ieq(model_name, "Chaingun P"))   return "weapon_chaingun";
    if (pc_ieq(model_name, "Glaunch P"))    return "weapon_grenadelauncher";
    if (pc_ieq(model_name, "Hyperbl P"))    return "weapon_hyperblaster";
    if (pc_ieq(model_name, "Machgun P"))    return "weapon_machinegun";
    if (pc_ieq(model_name, "Railgun P"))    return "weapon_railgun";
    if (pc_ieq(model_name, "Rocketl P"))    return "weapon_rocketlauncher";
    if (pc_ieq(model_name, "Shotgun P"))    return "weapon_shotgun";
    if (pc_ieq(model_name, "Sshotgun P"))   return "weapon_supershotgun";
    if (pc_ieq(model_name, "Bluekey P"))    return "key_blue_key";
    if (pc_ieq(model_name, "Redkey P"))     return "key_red_key";
    if (pc_ieq(model_name, "Pass P"))       return "key_pass";
    if (pc_ieq(model_name, "Nuke P"))       return "key_power_cube";
    if (pc_ieq(model_name, "Head P"))       return "key_commander_head";
    if (pc_ieq(model_name, "Pkeyred P"))    return "key_pyramid";
    if (pc_ieq(model_name, "Pkeypurp P"))   return "key_pyramid";
    if (pc_ieq(model_name, "Datacd P"))     return "key_data_cd";
    if (pc_ieq(model_name, "Datasp P"))     return "key_data_spinner";
    if (pc_ieq(model_name, "Greenkey P"))   return "key_pass";
    if (pc_ieq(model_name, "Yellowkey P"))  return "key_power_cube";
    if (pc_ieq(model_name, "Whitekey P"))   return "key_data_cd";
    return NULL;
}

/* ------------------------------------------------------------------------- */
/* Hash set for deduplicating identical quads across zones                   */
/* ------------------------------------------------------------------------- */
typedef struct qhash_set {
    u64 *keys;
    u32  mask;
    u32  count;
} qhash_set;

static bool qhash_init(qhash_set *s, u32 pow2_size)
{
    s->keys = (u64 *)calloc(pow2_size, sizeof(u64));
    s->mask = pow2_size - 1u;
    s->count = 0;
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
    s->count++;
    return true;
}

static u64 quad_geom_hash(const s32 pts[4][3])
{
    /* Sort the 4 vertices lexicographically so identical faces in overlapping
     * zones hash identically regardless of cyclic vertex start. */
    s32 tmp[4][3];
    int i, j;
    memcpy(tmp, pts, sizeof(tmp));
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
    return pc_fnv1a64(tmp, sizeof(tmp));
}

/* Add a planar triangle or quad to `polys` array. */
static bool add_map_poly(map_poly **arr, u32 *count, u32 *cap,
                         const v3 *pts, const double uv[4][2], u32 npts,
                         const pc_world_tex *wt, u32 surf_flags,
                         u32 light_value, s32 mover_id)
{
    v3 n;
    double ln;
    v3 p3[3];
    double uv3[3][2];
    map_poly *mp;
    u32 i;

    if (npts < 3u || npts > 4u || !wt)
        return false;

    /* Outward room-facing normal: CW order -> (pts[2]-pts[0]) x (pts[1]-pts[0]). */
    n = v3_cross(v3_sub(pts[2], pts[0]), v3_sub(pts[1], pts[0]));
    ln = v3_len(n);
    if (ln < 0.25) {
        if (npts == 4u) {
            n = v3_cross(v3_sub(pts[3], pts[0]), v3_sub(pts[2], pts[0]));
            ln = v3_len(n);
        }
        if (ln < 0.25)
            return false;
    }
    n = clean_unit(v3_scale(n, 1.0 / ln));

    /* Find 3 well-conditioned vertices for UV projection. */
    p3[0] = pts[0]; uv3[0][0] = uv[0][0]; uv3[0][1] = uv[0][1];
    p3[1] = pts[1]; uv3[1][0] = uv[1][0]; uv3[1][1] = uv[1][1];
    p3[2] = pts[2]; uv3[2][0] = uv[2][0]; uv3[2][1] = uv[2][1];
    if (npts == 4u && fabs(v3_dot(v3_cross(v3_sub(p3[1], p3[0]), v3_sub(p3[2], p3[0])), n)) < 0.25) {
        p3[1] = pts[2]; uv3[1][0] = uv[2][0]; uv3[1][1] = uv[2][1];
        p3[2] = pts[3]; uv3[2][0] = uv[3][0]; uv3[2][1] = uv[3][1];
    }

    if (*count == *cap) {
        u32 ncap = *cap ? (*cap) * 2u : 1024u;
        map_poly *g = (map_poly *)realloc(*arr, (size_t)ncap * sizeof(map_poly));
        if (!g)
            return false;
        *arr = g;
        *cap = ncap;
    }

    mp = &(*arr)[*count];
    memset(mp, 0, sizeof(*mp));
    for (i = 0; i < npts; i++)
        mp->pts[i] = pts[i];
    mp->npts = npts;
    mp->normal = n;
    mp->dist = v3_dot(n, pts[0]);
    mp->wal_w = wt->wal_w;
    mp->wal_h = wt->wal_h;
    mp->can_tile = (wt->raw_w == wt->wal_w && wt->raw_h == wt->wal_h);
    mp->surf_flags = surf_flags;
    mp->light_value = light_value;
    mp->mover_id = mover_id;
    snprintf(mp->texname, sizeof(mp->texname), "%s", wt->texname);

    compute_valve220_uv(p3, uv3, n, wt->wal_w, wt->wal_h,
                        &mp->u_axis, &mp->u_scale, &mp->u_off,
                        &mp->v_axis, &mp->v_scale, &mp->v_off);
    mp->merge_key = compute_merge_key(mp);
    (*count)++;
    return true;
}

#define RETAIL_BRUSH_SPLIT_LIMIT 5000u

/* ------------------------------------------------------------------------- */
/* Core map exporter (zone_filter == -1 merges all zones; >= 0 emits 1 zone) */
/* Returns the emitted brush count (or 0 on failure/stub).                   */
/* ------------------------------------------------------------------------- */
static u32 export_map_slice(disc *d, const q2_build_id *id, const char *map,
                            const pc_map_texbank *tb, const char *outdir,
                            s32 zone_filter, bool to_combined_dir,
                            FILE *csv, pc_map_stats *stats,
                            u32 *out_zone_count)
{
    char common_path[256], map_lower[32], map_stem[48], out_path[1024];
    q2_buf common_buf;
    q2_common_file cf;
    q2_events common_ev;
    q2_userfuncs uf;
    bool have_common_ev = false, have_uf = false;
    double mn[3] = { 1e9, 1e9, 1e9 }, mx[3] = { -1e9, -1e9, -1e9 };
    double shift[3] = { 0.0, 0.0, 0.0 };
    u32 raw_quads = 0, zones_found = 0;
    u32 z;
    map_poly *polys = NULL;
    u32 poly_count = 0, poly_cap = 0;
    mover_info *movers = NULL;
    u32 mover_count = 0, mover_cap = 0;
    qhash_set seen_quads;
    FILE *fp = NULL;
    u32 world_brushes = 0, mover_brushes = 0, emitted_movers = 0;
    u32 n_lights = 0, n_monsters = 0, n_items = 0, n_spawns = 0;
    bool is_dm = false;
    char display_name[48];
    int lead_track = 2;
    v3 fallback_spawn = { 0, 0, 0 };
    bool have_fallback_spawn = false;

    pc_strtolower(map_lower, sizeof(map_lower), map);
    if (zone_filter >= 0)
        snprintf(map_stem, sizeof(map_stem), "%s_z%d", map_lower, (int)zone_filter);
    else
        snprintf(map_stem, sizeof(map_stem), "%s", map_lower);
    snprintf(display_name, sizeof(display_name), "%s", map);

    if (out_zone_count)
        *out_zone_count = 0;

    /* Query display name, game kind (campaign vs DM) & music track from leveltable. */
    if (id) {
        q2_level_table lt;
        if (q2_level_table_load(&lt, d, id) == Q2_OK) {
            const q2_level_entry *le = q2_level_find(&lt, map);
            if (le) {
                int cur = -1, tid;
                if (le->display[0]) {
                    if (zone_filter >= 0)
                        snprintf(display_name, sizeof(display_name), "%s (Zone %d)",
                                 le->display, (int)zone_filter);
                    else
                        snprintf(display_name, sizeof(display_name), "%s", le->display);
                }
                is_dm = (le->game_kind >= 2u);
                tid = q2_level_playlist_next(le, &cur);
                if (tid >= 2)
                    lead_track = tid;
            }
            q2_level_table_free(&lt);
        }
    }

    snprintf(common_path, sizeof(common_path), "Q2DATA/LEVELS/%s/COMMON.DAT", map);
    if (disc_read_file(d, common_path, &common_buf) != Q2_OK)
        return 0;
    if (q2_common_open(&cf, &common_buf) != Q2_OK) {
        q2_buf_free(&common_buf);
        return 0;
    }

    have_common_ev = (q2_events_parse_common(&common_ev, &cf) == Q2_OK);
    have_uf = (q2_userfuncs_parse(&uf, &cf) == Q2_OK);

    /* Pass 1: Measure map/zone bounds (in PC Q2 coords) and count raw quads. */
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
        zones_found++;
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

    if (out_zone_count)
        *out_zone_count = zones_found;

    /* Skip non-playable stub maps (QFRONT, QLOGOS, QENDMIS*, etc. have 2 quads). */
    if (raw_quads < 16u) {
        q2_common_close(&cf);
        return 0;
    }

    /* Center any map whose coordinates exceed Quake II's safe +-3900 range
     * (BIGGUN, JAIL2, MATRIX3), snapping shift to a multiple of 16 units. */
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
                mn[k] -= shift[k];
                mx[k] -= shift[k];
            }
        }
    }

    if (!qhash_init(&seen_quads, 131072u)) {
        q2_common_close(&cf);
        return 0;
    }

    /* Pass 2: Extract all unique visible faces and detect door/lift movers. */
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
        s32 *node_mover = NULL;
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
        /* Grab a walkable SecondaryCol cell centroid as fallback player spawn. */
        if (!have_fallback_spawn) {
            q2_collision coll;
            if (q2_collision_parse(&coll, &zf, Q2_COLL_SECONDARY) == Q2_OK &&
                coll.node_count > 0) {
                u32 cn;
                for (cn = 0; cn < coll.node_count; cn++) {
                    q2_coll_node nd;
                    if (q2_collision_get_node(&coll, cn, &nd) &&
                        !(nd.first_plane & Q2_COLL_SOLID)) {
                        s32 cx = (nd.bbox_min[0] + nd.bbox_max[0]) / 2;
                        s32 cy = (nd.bbox_min[1] + nd.bbox_max[1]) / 2;
                        s32 cz = (nd.bbox_min[2] + nd.bbox_max[2]) / 2;
                        fallback_spawn = psx_to_q2(cx, cy, cz, shift);
                        have_fallback_spawn = true;
                        break;
                    }
                }
            }
        }
        if (q2_points_parse(&pts, &zf) != Q2_OK ||
            q2_scene_parse(&sc, &zf) != Q2_OK) {
            q2_points_free(&pts);
            q2_zone_close(&zf);
            continue;
        }

        /* Build mover table for this zone to identify doors & lifts. */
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

        node_mover = (s32 *)malloc((size_t)(sc.node_count + 1u) * sizeof(s32));
        if (node_mover) {
            for (node = 0; node < sc.node_count; node++)
                node_mover[node] = -1;

            if (have_zmov) {
                u32 base_m = mover_count;
                for (mi = 0; mi < zmov.count; mi++) {
                    const q2_mover *m = &zmov.movers[mi];
                    u32 pk;
                    mover_info info;

                    /* Skip purely visual pistons/buttons that don't block corridors. */
                    if (!m->blocks_player || m->is_button || m->silent ||
                        m->part_count == 0 || m->target == 0)
                        continue;

                    memset(&info, 0, sizeof(info));
                    info.zone = (s32)z;
                    info.mover_index = mi;
                    info.part_count = m->part_count;
                    for (pk = 0; pk < m->part_count && pk < Q2_MOVER_MAX_PARTS; pk++)
                        info.nodes[pk] = m->node[pk];
                    info.axis = m->axis;
                    info.target = m->target;
                    info.speed = m->speed;
                    info.wait_reset = m->wait_reset;
                    info.partner_global = -1;
                    info.is_lift = (m->prim != Q2_MOVER_PRIM_OPCODE);

                    if (mover_count == mover_cap) {
                        u32 ncap = mover_cap ? mover_cap * 2u : 64u;
                        mover_info *g = (mover_info *)realloc(movers, (size_t)ncap * sizeof(*g));
                        if (!g) break;
                        movers = g;
                        mover_cap = ncap;
                    }
                    movers[mover_count] = info;
                    for (pk = 0; pk < info.part_count; pk++) {
                        if (info.nodes[pk] >= 0 && (u32)info.nodes[pk] < sc.node_count &&
                            node_mover[info.nodes[pk]] < 0)
                            node_mover[info.nodes[pk]] = (s32)mover_count;
                    }
                    mover_count++;
                }

                /* Link MOVER_C double-door partners into shared Quake II teams. */
                for (mi = base_m; mi < mover_count; mi++) {
                    const q2_mover *m = &zmov.movers[movers[mi].mover_index];
                    if (m->partner >= 0) {
                        u32 mj;
                        for (mj = base_m; mj < mover_count; mj++) {
                            if (movers[mj].mover_index == (u32)m->partner) {
                                movers[mi].partner_global = (s32)mj;
                                break;
                            }
                        }
                    }
                }
            }
        }

        for (node = 0; node < sc.node_count && node < pts.group_count; node++) {
            q2_scene_node sn;
            q2_mapmod_rec rec;
            const q2_point_group *grp = &pts.groups[node];
            s32 mid = node_mover ? node_mover[node] : -1;
            u32 p;

            if (!q2_scene_get_node(&sc, node, &sn) ||
                !q2_scene_get_mapmod(&sc, node, &rec))
                continue;
            if (rec.num_polys == 0 || !rec.uv || q2_mapmod_rec_is_sealing(&rec))
                continue;

            for (p = 0; p < rec.num_polys; p++) {
                q2_mapmod_poly poly;
                s32 raw_pts[4][3];
                v3 qpts[4];
                double quv[4][2];
                const u8 *uvp;
                u32 clut, page, c;
                u16 u0 = 255, v0 = 255, u1 = 0, v1 = 0;
                const pc_world_tex *wt;
                u32 surf_flags;
                bool ok = true;

                if (!q2_mapmod_get_poly(&rec, p, &poly))
                    continue;
                if (poly.uv_idx >= rec.uv_count)
                    continue;
                clut = q2_mapmod_clut_index(poly.clut);
                page = (u32)(poly.tpage & 0x1Fu);
                if (clut == 0)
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
                }
                if (!ok)
                    continue;

                /* Deduplicate identical quads across zones (DM ZONE0==ZONE1 and
                 * overlapping campaign airlocks). */
                if (!qhash_insert(&seen_quads, quad_geom_hash(raw_pts)))
                    continue;

                uvp = rec.uv + (size_t)poly.uv_idx * 8u;
                for (c = 0; c < 4u; c++) {
                    u16 uu = uvp[c * 2u + 0u];
                    u16 vv = uvp[c * 2u + 1u];
                    if (uu < u0) u0 = uu;
                    if (uu > u1) u1 = uu;
                    if (vv < v0) v0 = vv;
                    if (vv > v1) v1 = vv;
                }

                wt = pc_texbank_find(tb, (u8)page, (u16)clut, u0, v0, u1, v1);
                if (!wt)
                    continue;

                /* Map vertex i -> rotated UV corner (3 - flags - i) & 3 and
                 * scale PSX inclusive [0..raw-1] range cleanly to [0..span]. */
                {
                    double su = (wt->raw_w > 1u)
                        ? ((double)(wt->raw_w == wt->wal_w ? wt->wal_w : wt->raw_w) /
                           (double)(wt->raw_w - 1u))
                        : 1.0;
                    double sv = (wt->raw_h > 1u)
                        ? ((double)(wt->raw_h == wt->wal_h ? wt->wal_h : wt->raw_h) /
                           (double)(wt->raw_h - 1u))
                        : 1.0;
                    for (c = 0; c < 4u; c++) {
                        u32 uc = (3u - poly.flags - c) & 3u;
                        quv[c][0] = ((double)uvp[uc * 2u + 0u] - (double)wt->u0) * su;
                        quv[c][1] = ((double)uvp[uc * 2u + 1u] - (double)wt->v0) * sv;
                    }
                }

                surf_flags = wt->surf_flags;
                if (poly.clut & 3u)
                    surf_flags |= PC_SURF_TRANS33;

                /* Detect genuinely emissive PSX light fixtures / lava panels from
                 * MapMod's baked Gouraud RGB (128 = 1.0x neutral, >=215 = bright
                 * overbright glow) and emit SURF_LIGHT for real Q2 radiosity. */
                {
                    u32 light_value = 0;
                    if (rec.rgb && mid < 0) {
                        double max_sum = 0.0;
                        u32 valid_c = 0;
                        for (c = 0; c < 4u; c++) {
                            if (poly.col[c] < rec.rgb_count) {
                                const u8 *rgb = rec.rgb + (size_t)poly.col[c] * 3u;
                                u8 mxv = rgb[0];
                                if (rgb[1] > mxv) mxv = rgb[1];
                                if (rgb[2] > mxv) mxv = rgb[2];
                                max_sum += (double)mxv;
                                valid_c++;
                            }
                        }
                        if (valid_c == 4u) {
                            double avg_mx = max_sum * 0.25;
                            double area = 0.5 * (
                                v3_len(v3_cross(v3_sub(qpts[1], qpts[0]), v3_sub(qpts[2], qpts[0]))) +
                                v3_len(v3_cross(v3_sub(qpts[2], qpts[0]), v3_sub(qpts[3], qpts[0]))));
                            if (avg_mx >= 225.0 && area > 16.0 && area <= 3072.0) {
                                surf_flags |= PC_SURF_LIGHT;
                                light_value = (u32)(140.0 + (avg_mx - 225.0) * 5.0);
                            }
                        }
                    }

                /* Check planarity of vertex 3 relative to plane(0,1,2). */
                {
                    v3 n0 = v3_cross(v3_sub(qpts[2], qpts[0]), v3_sub(qpts[1], qpts[0]));
                    double ln0 = v3_len(n0);
                    bool planar = true;
                    if (ln0 > 0.25) {
                        double d3 = fabs(v3_dot(v3_sub(qpts[3], qpts[0]),
                                                v3_scale(n0, 1.0 / ln0)));
                        if (d3 > 0.5)
                            planar = false;
                    } else {
                        planar = false;
                    }

                    /* Also split if quad is degenerate (2 identical verts) or non-convex. */
                    if (planar) {
                        u32 k;
                        v3 nu = v3_scale(n0, 1.0 / ln0);
                        for (k = 0; k < 4u; k++) {
                            v3 p0 = qpts[k];
                            v3 p1 = qpts[(k + 1u) % 4u];
                            v3 p2 = qpts[(k + 2u) % 4u];
                            if (pts_near(p0, p1, 0.25) ||
                                v3_dot(v3_cross(v3_sub(p2, p1), v3_sub(p1, p0)), nu) < 0.0) {
                                planar = false;
                                break;
                            }
                        }
                    }

                    if (planar) {
                        add_map_poly(&polys, &poly_count, &poly_cap,
                                     qpts, quv, 4u, wt, surf_flags, light_value, mid);
                    } else {
                        /* Split along PSX world fan diagonal (0,1,2) + (0,2,3). */
                        v3 t1[3] = { qpts[0], qpts[1], qpts[2] };
                        double u1a[4][2] = {
                            { quv[0][0], quv[0][1] },
                            { quv[1][0], quv[1][1] },
                            { quv[2][0], quv[2][1] },
                            { 0, 0 }
                        };
                        v3 t2[3] = { qpts[0], qpts[2], qpts[3] };
                        double u2a[4][2] = {
                            { quv[0][0], quv[0][1] },
                            { quv[2][0], quv[2][1] },
                            { quv[3][0], quv[3][1] },
                            { 0, 0 }
                        };
                        add_map_poly(&polys, &poly_count, &poly_cap,
                                     t1, u1a, 3u, wt, surf_flags, light_value, mid);
                        add_map_poly(&polys, &poly_count, &poly_cap,
                                     t2, u2a, 3u, wt, surf_flags, light_value, mid);
                    }
                }
                }
            }
        }

        free(node_mover);
        if (have_zmov)
            q2_movers_free(&zmov);
        q2_points_free(&pts);
        q2_zone_close(&zf);
    }

    free(seen_quads.keys);

    /* Merge coplanar adjacent tiled faces into larger convex brushes. */
    merge_coplanar_polys(polys, poly_count);

    /* Count surviving brushes; if a merged multi-zone map exceeds retail
     * quake2.exe's safe brush budget, save the combined map under
     * maps/src/combined/ so the caller can emit per-zone retail .bsp maps! */
    {
        u32 active = 6u, i;
        for (i = 0; i < poly_count; i++)
            if (!polys[i].merged)
                active++;
        if (zone_filter < 0 && zones_found > 1u && active > RETAIL_BRUSH_SPLIT_LIMIT)
            to_combined_dir = true;
    }

    /* Write Valve 220 Quake II .map file. */
    if (to_combined_dir)
        snprintf(out_path, sizeof(out_path), "%s/maps/src/combined/%s.map", outdir, map_stem);
    else
        snprintf(out_path, sizeof(out_path), "%s/maps/src/%s.map", outdir, map_stem);
    pc_mkdir_parent(out_path);
    fp = fopen(out_path, "wb");
    if (!fp) {
        free(polys);
        free(movers);
        q2_common_close(&cf);
        return 0;
    }

    fprintf(fp, "// Game: Quake 2\n");
    fprintf(fp, "// Format: Valve\n");
    fprintf(fp, "// Converted from Quake II PSX (%s) by q2psx-pcport\n", map);
    fprintf(fp, "{\n");
    fprintf(fp, "\"classname\" \"worldspawn\"\n");
    fprintf(fp, "\"message\" \"%s\"\n", display_name);
    fprintf(fp, "\"sky\" \"unit1_\"\n");
    fprintf(fp, "\"sounds\" \"%d\"\n", lead_track);
    /* Quake II _minlight is on a 0.0..1.0 scale (NOT Quake 1's 0..255)!
     * Keep a moody dark shadow floor while subtle Stroggos twilight sunlight /
     * sky dome light illuminates open-air canyons and rooftops only. */
    fprintf(fp, "\"_minlight\" \"0.14\"\n");
    fprintf(fp, "\"_sunlight\" \"85\"\n");
    fprintf(fp, "\"_sunlight_color\" \"0.88 0.70 0.92\"\n");
    fprintf(fp, "\"_sun_mangle\" \"225 -65 0\"\n");
    fprintf(fp, "\"_sun2\" \"45\"\n");
    fprintf(fp, "\"_sun2_color\" \"0.48 0.40 0.70\"\n");
    fprintf(fp, "\"_sun2_mangle\" \"45 -55 0\"\n");

    /* Sealed outer sky box (6 structural brushes) so every map has 0 leaks.
     * Bottom brush uses opaque nodraw so sky light never leaks up through grates. */
    {
        double x0 = floor((mn[0] - 64.0) / 16.0) * 16.0;
        double y0 = floor((mn[1] - 64.0) / 16.0) * 16.0;
        double z0 = floor((mn[2] - 64.0) / 16.0) * 16.0;
        double x1 = ceil((mx[0] + 64.0) / 16.0) * 16.0;
        double y1 = ceil((mx[1] + 64.0) / 16.0) * 16.0;
        double z1 = ceil((mx[2] + 64.0) / 16.0) * 16.0;
        const double T = 32.0;

        if (x0 < -4048.0) x0 = -4048.0;
        if (y0 < -4048.0) y0 = -4048.0;
        if (z0 < -4048.0) z0 = -4048.0;
        if (x1 >  4048.0) x1 =  4048.0;
        if (y1 >  4048.0) y1 =  4048.0;
        if (z1 >  4048.0) z1 =  4048.0;

        emit_box_brush(fp, x0, y0, z0 - T, x1, y1, z0, "common/nodraw", 0, PC_SURF_NODRAW);
        emit_box_brush(fp, x0, y0, z1, x1, y1, z1 + T, "common/sky", 0, PC_SURF_SKY);
        emit_box_brush(fp, x0 - T, y0, z0 - T, x0, y1, z1 + T, "common/sky", 0, PC_SURF_SKY);
        emit_box_brush(fp, x1, y0, z0 - T, x1 + T, y1, z1 + T, "common/sky", 0, PC_SURF_SKY);
        emit_box_brush(fp, x0 - T, y0 - T, z0 - T, x1 + T, y0, z1 + T, "common/sky", 0, PC_SURF_SKY);
        emit_box_brush(fp, x0 - T, y1, z0 - T, x1 + T, y1 + T, z1 + T, "common/sky", 0, PC_SURF_SKY);
        world_brushes += 6u;
    }

    /* Emit static worldspawn detail brushes (solid collision + shadows, fast VIS). */
    {
        u32 i;
        for (i = 0; i < poly_count; i++) {
            const map_poly *mp = &polys[i];
            double thick;
            if (mp->merged || mp->mover_id >= 0)
                continue;
            thick = (mp->surf_flags & (PC_SURF_TRANS33 | PC_SURF_TRANS66)) ? 2.0 : 4.0;
            emit_extruded_brush(fp, mp, thick, PC_CONTENTS_DETAIL);
            world_brushes++;
        }
    }
    fprintf(fp, "}\n");

    /* Emit door / lift mover entities as interactive func_door brush models. */
    {
        u32 mi;
        for (mi = 0; mi < mover_count; mi++) {
            u32 i, mcount = 0;
            int angle = -1;
            int speed;
            int wait_s;

            for (i = 0; i < poly_count; i++)
                if (!polys[i].merged && polys[i].mover_id == (s32)mi)
                    mcount++;
            if (mcount == 0)
                continue;

            /* PSX axis -> Quake II door move angle:
             * axis 0 (PSX X = Q2 -Y): target > 0 => 270, target < 0 => 90
             * axis 1 (PSX Y = Q2 -Z): target < 0 => -1 (up), target > 0 => -2 (down)
             * axis 2 (PSX Z = Q2 +X): target > 0 => 0, target < 0 => 180 */
            if (movers[mi].axis == 1)
                angle = (movers[mi].target <= 0) ? -1 : -2;
            else if (movers[mi].axis == 0)
                angle = (movers[mi].target >= 0) ? 270 : 90;
            else
                angle = (movers[mi].target >= 0) ? 0 : 180;

            speed = abs((int)movers[mi].speed) * 4;
            if (speed < 60) speed = 100;
            if (speed > 400) speed = 400;
            wait_s = (movers[mi].wait_reset == Q2_MOVER_WAIT_NEVER)
                     ? -1
                     : (int)(movers[mi].wait_reset / Q2_MOVER_TIMEBASE);
            if (wait_s == 0) wait_s = 3;

            fprintf(fp, "{\n");
            fprintf(fp, "\"classname\" \"func_door\"\n");
            fprintf(fp, "\"angle\" \"%d\"\n", angle);
            fprintf(fp, "\"speed\" \"%d\"\n", speed);
            fprintf(fp, "\"wait\" \"%d\"\n", wait_s);
            fprintf(fp, "\"lip\" \"8\"\n");
            if (movers[mi].partner_global >= 0) {
                u32 team_id = (mi < (u32)movers[mi].partner_global)
                              ? mi : (u32)movers[mi].partner_global;
                fprintf(fp, "\"team\" \"door_%u\"\n", (unsigned)team_id);
            }
            for (i = 0; i < poly_count; i++) {
                if (!polys[i].merged && polys[i].mover_id == (s32)mi) {
                    emit_extruded_brush(fp, &polys[i], 2.0, 0);
                    mover_brushes++;
                }
            }
            fprintf(fp, "}\n");
            emitted_movers++;
        }
    }

    /* Emit StartPos -> info_player_start / info_player_deathmatch. */
    {
        q2_start_pos_list sp;
        bool emitted_sp_start = false;
        if (q2_start_pos_parse(&sp, &cf) == Q2_OK) {
            u32 i;
            for (i = 0; i < sp.count; i++) {
                q2_start_pos p;
                v3 pos;
                int yaw;
                const char *cls;
                if (!q2_start_pos_get(&sp, i, &p))
                    continue;
                pos = psx_to_q2(p.x, p.y, p.z, shift);
                if (zone_filter >= 0 && p.zone != (s16)zone_filter) {
                    if (pos.x < mn[0] - 32.0 || pos.x > mx[0] + 32.0 ||
                        pos.y < mn[1] - 32.0 || pos.y > mx[1] + 32.0 ||
                        pos.z < mn[2] - 32.0 || pos.z > mx[2] + 32.0)
                        continue;
                }
                pos.z += 16.0; /* clear Q2 player mins.z (-24) above PSX floor */
                yaw = psx_yaw_to_q2_deg(p.angle);
                if (is_dm) {
                    cls = "info_player_deathmatch";
                } else if (!emitted_sp_start) {
                    cls = "info_player_start";
                    emitted_sp_start = true;
                } else {
                    cls = "info_player_coop";
                }
                fprintf(fp, "{\n");
                fprintf(fp, "\"classname\" \"%s\"\n", cls);
                fprintf(fp, "\"origin\" \"%.0f %.0f %.0f\"\n", pos.x, pos.y, pos.z);
                fprintf(fp, "\"angle\" \"%d\"\n", yaw);
                if (!is_dm && p.name[0])
                    fprintf(fp, "\"targetname\" \"%s\"\n", p.name);
                fprintf(fp, "}\n");
                n_spawns++;
            }
            /* DM maps still need one info_player_start so `map <dm>` works in SP! */
            if (is_dm && sp.count > 0) {
                q2_start_pos p;
                if (q2_start_pos_get(&sp, 0, &p)) {
                    v3 pos = psx_to_q2(p.x, p.y, p.z, shift);
                    pos.z += 16.0;
                    fprintf(fp, "{\n");
                    fprintf(fp, "\"classname\" \"info_player_start\"\n");
                    fprintf(fp, "\"origin\" \"%.0f %.0f %.0f\"\n", pos.x, pos.y, pos.z);
                    fprintf(fp, "\"angle\" \"%d\"\n", psx_yaw_to_q2_deg(p.angle));
                    fprintf(fp, "}\n");
                    emitted_sp_start = true;
                    n_spawns++;
                }
            }
        }
        /* Ensure every zone map has a valid info_player_start inside walkable space. */
        if (!emitted_sp_start && !is_dm && have_fallback_spawn) {
            fprintf(fp, "{\n");
            fprintf(fp, "\"classname\" \"info_player_start\"\n");
            fprintf(fp, "\"origin\" \"%.0f %.0f %.0f\"\n",
                    fallback_spawn.x, fallback_spawn.y, fallback_spawn.z);
            fprintf(fp, "\"angle\" \"0\"\n");
            fprintf(fp, "}\n");
            n_spawns++;
        }
    }

    /* Emit COMMON.DAT Lights -> Quake II colored point light entities. */
    {
        q2_light_list ll;
        if (q2_lights_parse(&ll, &cf) == Q2_OK) {
            u32 i;
            for (i = 0; i < ll.count; i++) {
                q2_light l;
                v3 pos;
                double intensity;
                double r, g, b, mx_c;

                if (!q2_light_get(&ll, i, &l))
                    continue;
                pos = psx_to_q2(l.x, l.y, l.z, shift);
                if (pos.x < mn[0] - 64.0 || pos.x > mx[0] + 64.0 ||
                    pos.y < mn[1] - 64.0 || pos.y > mx[1] + 64.0 ||
                    pos.z < mn[2] - 64.0 || pos.z > mx[2] + 64.0)
                    continue;

                /* Nudge lights sitting flush inside an extruded 4-unit wall brush
                 * slightly into the room so they never get swallowed by solid geometry. */
                {
                    u32 j;
                    for (j = 0; j < poly_count; j++) {
                        const map_poly *mp = &polys[j];
                        double sd;
                        double pmn[3] = { 1e9, 1e9, 1e9 }, pmx[3] = { -1e9, -1e9, -1e9 };
                        u32 k;
                        if (mp->merged || mp->mover_id >= 0)
                            continue;
                        sd = v3_dot(mp->normal, pos) - mp->dist;
                        if (sd < -5.5 || sd > 3.0)
                            continue;
                        for (k = 0; k < mp->npts; k++) {
                            if (mp->pts[k].x < pmn[0]) pmn[0] = mp->pts[k].x;
                            if (mp->pts[k].x > pmx[0]) pmx[0] = mp->pts[k].x;
                            if (mp->pts[k].y < pmn[1]) pmn[1] = mp->pts[k].y;
                            if (mp->pts[k].y > pmx[1]) pmx[1] = mp->pts[k].y;
                            if (mp->pts[k].z < pmn[2]) pmn[2] = mp->pts[k].z;
                            if (mp->pts[k].z > pmx[2]) pmx[2] = mp->pts[k].z;
                        }
                        if (pos.x >= pmn[0] - 4.0 && pos.x <= pmx[0] + 4.0 &&
                            pos.y >= pmn[1] - 4.0 && pos.y <= pmx[1] + 4.0 &&
                            pos.z >= pmn[2] - 4.0 && pos.z <= pmx[2] + 4.0) {
                            pos = v3_add(pos, v3_scale(mp->normal, 6.0 - sd));
                            break;
                        }
                    }
                }

                r = (double)l.r / 255.0;
                g = (double)l.g / 255.0;
                b = (double)l.b / 255.0;
                mx_c = r;
                if (g > mx_c) mx_c = g;
                if (b > mx_c) mx_c = b;
                if (mx_c < 0.05) {
                    r = g = b = 1.0;
                    mx_c = 0.5;
                } else {
                    r /= mx_c; g /= mx_c; b /= mx_c;
                }

                /* Scale PSX finite-radius lights for Quake II inverse-square
                 * radiosity (wait=0.85 keeps rich shadows without blowing out). */
                intensity = (double)l.radius * WORLD_SCALE_INV * 1.65 * (0.45 + 0.55 * mx_c);
                if (intensity < 100.0) intensity = 100.0;
                if (intensity > 480.0) intensity = 480.0;

                fprintf(fp, "{\n");
                fprintf(fp, "\"classname\" \"light\"\n");
                fprintf(fp, "\"origin\" \"%.0f %.0f %.0f\"\n", pos.x, pos.y, pos.z);
                fprintf(fp, "\"light\" \"%.0f\"\n", intensity);
                fprintf(fp, "\"wait\" \"0.85\"\n");
                fprintf(fp, "\"_color\" \"%.3f %.3f %.3f\"\n", r, g, b);
                fprintf(fp, "}\n");
                n_lights++;
            }
        }
    }

    /* Emit Population -> monsters, path_corners, and item pickups. */
    {
        q2_population pop;
        q2_class_table ct;
        q2_item_table it;
        bool have_ct = (id && q2_class_table_load(&ct, d, id) == Q2_OK);
        bool have_it = (id && q2_item_table_load(&it, d, id) == Q2_OK);
        const q2_item_table *itp = have_it ? &it : q2_item_table_builtin();

        if (q2_population_parse(&pop, &cf) == Q2_OK) {
            u32 g;
            for (g = 0; g < pop.group_count; g++) {
                q2_pop_group grp;
                u32 slot;
                if (!q2_pop_get_group(&pop, g, &grp))
                    continue;

                if (q2_pop_group_is_path(&grp)) {
                    q2_pop_path pp;
                    for (slot = 0; q2_pop_get_path(&pop, &grp, slot, &pp); slot++) {
                        v3 pos = psx_to_q2(pp.x, pp.y, pp.z, shift);
                        if (zone_filter >= 0 &&
                            (pos.x < mn[0] - 64.0 || pos.x > mx[0] + 64.0 ||
                             pos.y < mn[1] - 64.0 || pos.y > mx[1] + 64.0 ||
                             pos.z < mn[2] - 64.0 || pos.z > mx[2] + 64.0))
                            continue;
                        pos.z += 16.0;
                        fprintf(fp, "{\n");
                        fprintf(fp, "\"classname\" \"path_corner\"\n");
                        fprintf(fp, "\"origin\" \"%.0f %.0f %.0f\"\n", pos.x, pos.y, pos.z);
                        fprintf(fp, "\"targetname\" \"pc_%u\"\n", (unsigned)pp.targetname);
                        if (pp.target != 0xFFFFu)
                            fprintf(fp, "\"target\" \"pc_%u\"\n", (unsigned)pp.target);
                        if (pp.wait & 0xFFu)
                            fprintf(fp, "\"wait\" \"%.1f\"\n", (double)(pp.wait & 0xFFu) / 10.0);
                        fprintf(fp, "}\n");
                    }
                } else {
                    q2_pop_spawn sp;
                    for (slot = 0; q2_pop_get_spawn(&pop, &grp, slot, &sp); slot++) {
                        const q2_class_entry *ce = have_ct ? q2_class_find(&ct, sp.class_id) : NULL;
                        const char *cls = map_monster_classname(sp.class_id, ce ? ce->name : NULL);
                        v3 pos;
                        u32 sf = 0;
                        if (!cls)
                            continue;
                        pos = psx_to_q2(sp.x, sp.y, sp.z, shift);
                        if (zone_filter >= 0 &&
                            (pos.x < mn[0] - 64.0 || pos.x > mx[0] + 64.0 ||
                             pos.y < mn[1] - 64.0 || pos.y > mx[1] + 64.0 ||
                             pos.z < mn[2] - 64.0 || pos.z > mx[2] + 64.0))
                            continue;
                        pos.z += 24.0;
                        if (sp.flags & Q2_POP_SPAWN_NOT_EASY)   sf |= 256u;
                        if (sp.flags & Q2_POP_SPAWN_NOT_MEDIUM) sf |= 512u;
                        if (sp.flags & Q2_POP_SPAWN_NOT_HARD)   sf |= 1024u;
                        fprintf(fp, "{\n");
                        fprintf(fp, "\"classname\" \"%s\"\n", cls);
                        fprintf(fp, "\"origin\" \"%.0f %.0f %.0f\"\n", pos.x, pos.y, pos.z);
                        fprintf(fp, "\"angle\" \"%d\"\n", psx_yaw_to_q2_deg((s32)sp.angle));
                        if (sf)
                            fprintf(fp, "\"spawnflags\" \"%u\"\n", (unsigned)sf);
                        if (sp.link != Q2_POP_LINK_NONE)
                            fprintf(fp, "\"target\" \"pc_%u\"\n", (unsigned)sp.link);
                        fprintf(fp, "}\n");
                        n_monsters++;
                    }
                }

                {
                    q2_pop_place pl;
                    for (slot = 0; q2_pop_get_place(&pop, &grp, slot, &pl); slot++) {
                        const q2_item_def *idef = q2_item_find(itp, (s32)pl.id);
                        const char *cls = idef ? map_item_classname(idef->model) : NULL;
                        v3 pos;
                        u32 sf = 0;
                        if (!cls)
                            continue;
                        pos = psx_to_q2(pl.x, pl.y, pl.z, shift);
                        if (zone_filter >= 0 &&
                            (pos.x < mn[0] - 64.0 || pos.x > mx[0] + 64.0 ||
                             pos.y < mn[1] - 64.0 || pos.y > mx[1] + 64.0 ||
                             pos.z < mn[2] - 64.0 || pos.z > mx[2] + 64.0))
                            continue;
                        pos.z += 16.0;
                        if (pl.angle_flags & Q2_POP_PLACE_NOT_EASY)   sf |= 256u;
                        if (pl.angle_flags & Q2_POP_PLACE_NOT_MEDIUM) sf |= 512u;
                        if (pl.angle_flags & Q2_POP_PLACE_NOT_HARD)   sf |= 1024u;
                        fprintf(fp, "{\n");
                        fprintf(fp, "\"classname\" \"%s\"\n", cls);
                        fprintf(fp, "\"origin\" \"%.0f %.0f %.0f\"\n", pos.x, pos.y, pos.z);
                        fprintf(fp, "\"angle\" \"%d\"\n",
                                psx_yaw_to_q2_deg((s32)Q2_POP_PLACE_ANGLE(pl.angle_flags)));
                        if (sf)
                            fprintf(fp, "\"spawnflags\" \"%u\"\n", (unsigned)sf);
                        fprintf(fp, "}\n");
                        n_items++;
                    }
                }
            }
        }
        if (have_ct)
            q2_class_table_free(&ct);
    }

    fclose(fp);
    free(polys);
    free(movers);
    q2_common_close(&cf);

    if (!to_combined_dir) {
        if (stats) {
            stats->maps_written++;
            stats->raw_quads += raw_quads;
            stats->merged_brushes += world_brushes + mover_brushes;
            stats->mover_entities += emitted_movers;
            stats->light_entities += n_lights;
            stats->monster_entities += n_monsters;
            stats->item_entities += n_items;
            stats->spawn_entities += n_spawns;
        }

        if (csv) {
            fprintf(csv, "%s,%s,%s,%u,%u,%u,%u,%u,%u,%u\n",
                    map_stem, display_name, is_dm ? "dm" : "sp",
                    (unsigned)raw_quads, (unsigned)(world_brushes + mover_brushes),
                    (unsigned)emitted_movers, (unsigned)n_lights,
                    (unsigned)n_monsters, (unsigned)n_items, (unsigned)n_spawns);
        }

        printf("  map %-11s -> %5u brushes (from %5u quads), %2u doors, %3u lights, %2u mobs, %2u items\n",
               map_stem, (unsigned)(world_brushes + mover_brushes),
               (unsigned)raw_quads, (unsigned)emitted_movers,
               (unsigned)n_lights, (unsigned)n_monsters, (unsigned)n_items);
        fflush(stdout);
    } else {
        printf("  map %-11s -> %5u brushes (> %u retail limit; saved combined + splitting %u zones)\n",
               map_stem, (unsigned)(world_brushes + mover_brushes),
               (unsigned)RETAIL_BRUSH_SPLIT_LIMIT, (unsigned)zones_found);
        fflush(stdout);
    }

    return world_brushes + mover_brushes;
}

bool pc_map_export_one(disc *d, const q2_build_id *id, const char *map,
                       const pc_map_texbank *tb, const char *outdir,
                       FILE *csv, pc_map_stats *stats)
{
    u32 zones_found = 0;
    u32 combined_brushes;

    combined_brushes = export_map_slice(d, id, map, tb, outdir, -1, false,
                                        csv, stats, &zones_found);
    if (combined_brushes == 0)
        return false;

    if (zones_found > 1u && combined_brushes > RETAIL_BRUSH_SPLIT_LIMIT) {
        u32 z;
        for (z = 0; z < 16u; z++) {
            char zpath[256];
            snprintf(zpath, sizeof(zpath), "Q2DATA/LEVELS/%s/ZONE%u.DAT", map, z);
            if (!disc_find(d, zpath))
                continue;
            export_map_slice(d, id, map, tb, outdir, (s32)z, false,
                             csv, stats, NULL);
        }
    }

    return true;
}
