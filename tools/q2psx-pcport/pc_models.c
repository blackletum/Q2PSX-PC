#include "pc_models.h"

#include "level.h"
#include "model.h"
#include "trig.h"
#include "vmtables.h"
#include "vram.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MD2_IDENT          0x32504449u /* "IDP2" */
#define MD2_VERSION        8u
#define MD2_MAX_FRAMES     512u
#define MD2_MAX_VERTS      2048u
#define MD2_MAX_TRIS       4096u
#define MD2_MAX_SKINS      32u
#define MD2_SKIN_NAME_LEN  64u

/* ------------------------------------------------------------------------- */
/* Canonical PSX CastList model name -> retail PC Quake II model path        */
/* ------------------------------------------------------------------------- */
typedef struct model_route {
    const char *psx_name;
    const char *rel_dir;     /* relative to outdir, e.g. "models/monsters/soldier" */
    const char *skin_name;   /* e.g. "skin.pcx" or "red.pcx" */
    int         vm_weapon;   /* 1..11 for view models (* G), 0 otherwise */
    bool        is_player;   /* emit 32x32 *_i.pcx icon alongside skin */
} model_route;

static const model_route k_routes[] = {
    /* Monsters — exact retail baseq2 paths */
    { "Soldier",      "models/monsters/soldier",     "skin.pcx", 0, false },
    { "Infantry",     "models/monsters/infantry",    "skin.pcx", 0, false },
    { "Flyer",        "models/monsters/flyer",       "skin.pcx", 0, false },
    { "Parasite",     "models/monsters/parasite",    "skin.pcx", 0, false },
    { "Berserk",      "models/monsters/berserk",     "skin.pcx", 0, false },
    { "Gladiator",    "models/monsters/gladiatr",    "skin.pcx", 0, false },
    { "Gunner",       "models/monsters/gunner",      "skin.pcx", 0, false },
    { "Tankcomm",     "models/monsters/tank",        "skin.pcx", 0, false },
    { "Medic",        "models/monsters/medic",       "skin.pcx", 0, false },
    { "Hover",        "models/monsters/hover",       "skin.pcx", 0, false },
    { "Ironmaiden",   "models/monsters/bitch",       "skin.pcx", 0, false },
    { "Flipper",      "models/monsters/flipper",     "skin.pcx", 0, false },
    { "Insane",       "models/monsters/insane",      "skin.pcx", 0, false },
    { "Boss1",        "models/monsters/boss1",       "skin.pcx", 0, false },
    { "Boss2",        "models/monsters/boss2",       "skin.pcx", 0, false },
    { "Jorg",         "models/monsters/boss3/jorg",  "skin.pcx", 0, false },
    { "Rider",        "models/monsters/boss3/rider", "skin.pcx", 0, false },
    { "DeadComm",     "models/monsters/commandr",    "skin.pcx", 0, false },
    /* PSX-exclusive monsters & variants */
    { "Arachner",     "models/monsters/arachner",    "skin.pcx", 0, false },
    { "Strider",      "models/monsters/strider",     "skin.pcx", 0, false },
    { "Rider2",       "models/monsters/boss3/rider2","skin.pcx", 0, false },
    { "Rider3",       "models/monsters/boss3/rider3","skin.pcx", 0, false },
    { "RiderStand",   "models/monsters/boss3/rider_stand", "skin.pcx", 0, false },

    /* Players — grouped with team skins */
    { "Male",         "players/male",                "grunt.pcx",  0, true },
    { "Malered",      "players/male",                "red.pcx",    0, true },
    { "Malepurple",   "players/male",                "purple.pcx", 0, true },
    { "Maleaqua",     "players/male",                "aqua.pcx",   0, true },
    { "Male2",        "players/male2",               "grunt.pcx",  0, true },
    { "Male2red",     "players/male2",               "red.pcx",    0, true },
    { "Male2purple",  "players/male2",               "purple.pcx", 0, true },
    { "Male2aqua",    "players/male2",               "aqua.pcx",   0, true },
    { "Male4",        "players/male4",               "grunt.pcx",  0, true },
    { "Male4red",     "players/male4",               "red.pcx",    0, true },
    { "Male4purple",  "players/male4",               "purple.pcx", 0, true },
    { "Male4aqua",    "players/male4",               "aqua.pcx",   0, true },

    /* First-person view weapons (* G) — baked with vmtables animations */
    { "Blaster G",    "models/weapons/v_blast",      "skin.pcx",  1, false },
    { "Shotgun G",    "models/weapons/v_shotg",      "skin.pcx",  2, false },
    { "Supershot G",  "models/weapons/v_shotg2",     "skin.pcx",  3, false },
    { "Machinegun G", "models/weapons/v_machn",      "skin.pcx",  4, false },
    { "Chaingun G",   "models/weapons/v_chain",      "skin.pcx",  5, false },
    { "HandGren G",   "models/weapons/v_handgr",     "skin.pcx",  6, false },
    { "GrenLaunch G", "models/weapons/v_launch",     "skin.pcx",  7, false },
    { "RockLaunch G", "models/weapons/v_rocket",     "skin.pcx",  8, false },
    { "HyperBlast G", "models/weapons/v_hyperb",     "skin.pcx",  9, false },
    { "Railgun G",    "models/weapons/v_rail",       "skin.pcx", 10, false },
    { "Bfg G",        "models/weapons/v_bfg",        "skin.pcx", 11, false },

    /* World pickup weapons (* P) */
    { "Shotgun P",    "models/weapons/g_shotg",      "skin.pcx", 0, false },
    { "Sshotgun P",   "models/weapons/g_shotg2",     "skin.pcx", 0, false },
    { "Machgun P",    "models/weapons/g_machn",      "skin.pcx", 0, false },
    { "Chaingun P",   "models/weapons/g_chain",      "skin.pcx", 0, false },
    { "Glaunch P",    "models/weapons/g_launch",     "skin.pcx", 0, false },
    { "Rocketl P",    "models/weapons/g_rocket",     "skin.pcx", 0, false },
    { "Hyperbl P",    "models/weapons/g_hyperb",     "skin.pcx", 0, false },
    { "Railgun P",    "models/weapons/g_rail",       "skin.pcx", 0, false },
    { "Bfg P",        "models/weapons/g_bfg",        "skin.pcx", 0, false },

    /* Items — ammo, health, armor, powerups, keys */
    { "Adrenal P",    "models/items/adrenal",              "skin.pcx", 0, false },
    { "Bandol P",     "models/items/band",                 "skin.pcx", 0, false },
    { "Body P",       "models/items/armor/body",           "skin.pcx", 0, false },
    { "Combat P",     "models/items/armor/combat",         "skin.pcx", 0, false },
    { "Jacket P",     "models/items/armor/jacket",         "skin.pcx", 0, false },
    { "Shard P",      "models/items/armor/shard",          "skin.pcx", 0, false },
    { "Shield P",     "models/items/armor/shield",         "skin.pcx", 0, false },
    { "Bullets P",    "models/items/ammo/bullets/medium",  "skin.pcx", 0, false },
    { "Cells P",      "models/items/ammo/cells/medium",    "skin.pcx", 0, false },
    { "Grenade P",    "models/items/ammo/grenades/medium", "skin.pcx", 0, false },
    { "Rockets P",    "models/items/ammo/rockets/medium",  "skin.pcx", 0, false },
    { "Shells P",     "models/items/ammo/shells/medium",   "skin.pcx", 0, false },
    { "Slugs P",      "models/items/ammo/slugs/medium",    "skin.pcx", 0, false },
    { "Nuke P",       "models/items/ammo/nuke",            "skin.pcx", 0, false },
    { "Medi P",       "models/items/healing/medium",       "skin.pcx", 0, false },
    { "Large Medi P", "models/items/healing/large",        "skin.pcx", 0, false },
    { "Mega Medi P",  "models/items/mega_h",               "skin.pcx", 0, false },
    { "Enviro P",     "models/items/enviro",               "skin.pcx", 0, false },
    { "Invulner P",   "models/items/invulner",             "skin.pcx", 0, false },
    { "Pack P",       "models/items/pack",                 "skin.pcx", 0, false },
    { "Quaddamage P", "models/items/quaddama",             "skin.pcx", 0, false },
    { "Head P",       "models/items/c_head",               "skin.pcx", 0, false },
    { "Bluekey P",    "models/items/keys/key",             "skin.pcx", 0, false },
    { "Redkey P",     "models/items/keys/red_key",         "skin.pcx", 0, false },
    { "Pass P",       "models/items/keys/pass",            "skin.pcx", 0, false },
    { "Datacd P",     "models/items/keys/data_cd",         "skin.pcx", 0, false },
    { "Pkeyred P",    "models/items/keys/pyramid",         "skin.pcx", 0, false },
    { "Pkeypurp P",   "models/items/keys/pyramid_purple",  "skin.pcx", 0, false },
    { "Greenkey P",   "models/items/keys/green_key",       "skin.pcx", 0, false },
    { "Yellowkey P",  "models/items/keys/yellow_key",      "skin.pcx", 0, false },
    { "Whitekey P",   "models/items/keys/white_key",       "skin.pcx", 0, false },

    /* Projectiles, explosions, debris, gibs & objects */
    { "Rocket",       "models/objects/rocket",             "skin.pcx", 0, false },
    { "Grenade2",     "models/objects/grenade",            "skin.pcx", 0, false },
    { "Grenade3",     "models/objects/grenade2",           "skin.pcx", 0, false },
    { "Explosion",    "models/objects/r_explode",          "skin.pcx", 0, false },
    { "BFGBlast",     "models/objects/bfg_blast",          "skin.pcx", 0, false },
    { "Blackhole P",  "models/objects/black",              "skin.pcx", 0, false },
    { "Debris1",      "models/objects/debris1",            "skin.pcx", 0, false },
    { "Debris2",      "models/objects/debris2",            "skin.pcx", 0, false },
    { "Debris3",      "models/objects/debris3",            "skin.pcx", 0, false },
    { "Chest",        "models/objects/gibs/chest",         "skin.pcx", 0, false },
    { "Chest P",      "models/objects/gibs/chest_p",       "skin.pcx", 0, false },
    { "Gib meat",     "models/objects/gibs/sm_meat",       "skin.pcx", 0, false },
    { "HelpComputer", "models/objects/helpcomputer",       "skin.pcx", 0, false },
    { "Q2LOGO",       "models/objects/q2logo",             "skin.pcx", 0, false },
    { "q2title",      "models/objects/q2title",            "skin.pcx", 0, false },
    { "q2logowire",   "models/objects/q2logowire",         "skin.pcx", 0, false },
    { "joypadwire",   "models/objects/joypadwire",         "skin.pcx", 0, false },
    { "BigWall1",     "models/objects/bigwall1",           "skin.pcx", 0, false },
    { "BigWall2",     "models/objects/bigwall2",           "skin.pcx", 0, false },
    { "BigWall3",     "models/objects/bigwall3",           "skin.pcx", 0, false }
};

static void resolve_model_route(const char *psx_name, char *rel_dir, size_t dir_cap,
                                char *skin_name, size_t skin_cap,
                                int *out_vm, bool *out_player)
{
    size_t i;
    char clean[64];

    for (i = 0; i < Q2PSX_ARRAY_COUNT(k_routes); i++) {
        if (pc_ieq(psx_name, k_routes[i].psx_name)) {
            snprintf(rel_dir, dir_cap, "%s", k_routes[i].rel_dir);
            snprintf(skin_name, skin_cap, "%s", k_routes[i].skin_name);
            *out_vm = k_routes[i].vm_weapon;
            *out_player = k_routes[i].is_player;
            return;
        }
    }

    pc_strtolower(clean, sizeof(clean), psx_name);
    pc_sanitize_name(clean);

    /* Boss gib families */
    if (strncmp(clean, "bos1gib", 7) == 0 ||
        strncmp(clean, "bos2gib", 7) == 0 ||
        strncmp(clean, "jorggib", 7) == 0 ||
        strncmp(clean, "stridgib", 8) == 0) {
        snprintf(rel_dir, dir_cap, "models/objects/gibs/%s", clean);
    } else {
        snprintf(rel_dir, dir_cap, "models/objects/psx/%s", clean);
    }
    snprintf(skin_name, skin_cap, "skin.pcx");
    *out_vm = 0;
    *out_player = false;
}

/* ------------------------------------------------------------------------- */
/* Per-model texture patch atlas packer                                      */
/* ------------------------------------------------------------------------- */
typedef struct skin_patch {
    u8  page;
    u16 clut;
    u16 u0, v0, u1, v1;
    u16 w, h;
    u16 dst_x, dst_y;
} skin_patch;

static bool patch_overlap(const skin_patch *a, const skin_patch *b)
{
    u16 x0 = a->u0 > b->u0 ? a->u0 : b->u0;
    u16 x1 = a->u1 < b->u1 ? a->u1 : b->u1;
    u16 y0 = a->v0 > b->v0 ? a->v0 : b->v0;
    u16 y1 = a->v1 < b->v1 ? a->v1 : b->v1;
    return x1 >= x0 && y1 >= y0;
}

static int cmp_patch_height(const void *pa, const void *pb)
{
    const skin_patch *a = (const skin_patch *)pa;
    const skin_patch *b = (const skin_patch *)pb;
    if (b->h != a->h) return (int)b->h - (int)a->h;
    if (b->w != a->w) return (int)b->w - (int)a->w;
    if (a->u0 != b->u0) return (int)a->u0 - (int)b->u0;
    if (a->v0 != b->v0) return (int)a->v0 - (int)b->v0;
    if (a->page != b->page) return (int)a->page - (int)b->page;
    return (int)a->clut - (int)b->clut;
}

typedef struct skin_atlas {
    skin_patch *patches;
    u32         count;
    u32         width;
    u32         height;
    u8         *pixels;
} skin_atlas;

static void skin_atlas_free(skin_atlas *a)
{
    free(a->patches);
    free(a->pixels);
    memset(a, 0, sizeof(*a));
}

static bool build_model_atlas(skin_atlas *out, const q2_model *m,
                              const q2_vram_section *vs,
                              u8 *const *decoded_pages,
                              const pc_palette *pal)
{
    u32 f, i, j, cap = 64u;
    skin_patch *ps = (skin_patch *)calloc(cap, sizeof(skin_patch));
    u32 count = 0;
    bool changed;
    u32 max_w = 0, total_area = 0, target_w, cur_x, cur_y, row_h;

    memset(out, 0, sizeof(*out));
    if (!ps)
        return false;

    /* 1. Gather per-face UV bounding boxes keyed by (page, clut). */
    for (f = 0; f < m->hdr.num_faces; f++) {
        q2_model_face mf;
        u8 page;
        u16 clut;
        u16 u0 = 255, v0 = 255, u1 = 0, v1 = 0;
        u32 c;
        bool found = false;

        if (!q2_model_get_face(m, f, &mf))
            continue;
        page = (u8)q2_model_face_page(&mf);
        clut = (u16)q2_model_face_clut_index(&mf, vs->clut4_count_a);
        for (c = 0; c < 4u; c++) {
            if (mf.uv[c][0] < u0) u0 = mf.uv[c][0];
            if (mf.uv[c][0] > u1) u1 = mf.uv[c][0];
            if (mf.uv[c][1] < v0) v0 = mf.uv[c][1];
            if (mf.uv[c][1] > v1) v1 = mf.uv[c][1];
        }

        for (i = 0; i < count; i++) {
            if (ps[i].page == page && ps[i].clut == clut &&
                ps[i].u0 == u0 && ps[i].v0 == v0 &&
                ps[i].u1 == u1 && ps[i].v1 == v1) {
                found = true;
                break;
            }
        }
        if (found)
            continue;

        if (count == cap) {
            u32 ncap = cap * 2u;
            skin_patch *grown = (skin_patch *)realloc(ps, (size_t)ncap * sizeof(skin_patch));
            if (!grown) {
                free(ps);
                return false;
            }
            ps = grown;
            cap = ncap;
        }
        ps[count].page = page;
        ps[count].clut = clut;
        ps[count].u0 = u0;
        ps[count].v0 = v0;
        ps[count].u1 = u1;
        ps[count].v1 = v1;
        count++;
    }

    /* 2. Merge overlapping patches with the same (page, clut). */
    changed = true;
    while (changed) {
        changed = false;
        for (i = 0; i < count; i++) {
            for (j = i + 1u; j < count; j++) {
                if (ps[i].page != ps[j].page || ps[i].clut != ps[j].clut)
                    continue;
                if (!patch_overlap(&ps[i], &ps[j]))
                    continue;
                if (ps[j].u0 < ps[i].u0) ps[i].u0 = ps[j].u0;
                if (ps[j].v0 < ps[i].v0) ps[i].v0 = ps[j].v0;
                if (ps[j].u1 > ps[i].u1) ps[i].u1 = ps[j].u1;
                if (ps[j].v1 > ps[i].v1) ps[i].v1 = ps[j].v1;
                ps[j] = ps[count - 1u];
                count--;
                changed = true;
                break;
            }
            if (changed)
                break;
        }
    }

    if (count == 0) {
        free(ps);
        out->width = 16;
        out->height = 16;
        out->pixels = (u8 *)calloc(16 * 16, 1);
        return out->pixels != NULL;
    }

    for (i = 0; i < count; i++) {
        ps[i].w = (u16)(ps[i].u1 - ps[i].u0 + 1u);
        ps[i].h = (u16)(ps[i].v1 - ps[i].v0 + 1u);
        if ((u32)ps[i].w + 2u > max_w)
            max_w = (u32)ps[i].w + 2u;
        total_area += ((u32)ps[i].w + 2u) * ((u32)ps[i].h + 2u);
    }

    qsort(ps, count, sizeof(skin_patch), cmp_patch_height);

    /* Choose compact shelf width (multiple of 4, >= sqrt(area*1.25), >= max_w). */
    target_w = (u32)ceil(sqrt((double)total_area * 1.25));
    if (target_w < max_w)
        target_w = max_w;
    if (target_w < 32u)
        target_w = 32u;
    target_w = (target_w + 3u) & ~3u;
    if (target_w > 512u && max_w <= 512u)
        target_w = 512u;

    /* 3. Shelf-pack with 1px clamped border on all sides to prevent GL bleed. */
    cur_x = 0;
    cur_y = 0;
    row_h = 0;
    for (i = 0; i < count; i++) {
        u32 pw = (u32)ps[i].w + 2u;
        u32 ph = (u32)ps[i].h + 2u;
        if (cur_x > 0 && cur_x + pw > target_w) {
            cur_x = 0;
            cur_y += row_h;
            row_h = 0;
        }
        ps[i].dst_x = (u16)(cur_x + 1u);
        ps[i].dst_y = (u16)(cur_y + 1u);
        cur_x += pw;
        if (ph > row_h)
            row_h = ph;
    }

    out->width = target_w;
    out->height = ((cur_y + row_h) + 3u) & ~3u;
    if (out->height < 16u)
        out->height = 16u;
    out->patches = ps;
    out->count = count;
    out->pixels = (u8 *)calloc((size_t)out->width * out->height, 1);
    if (!out->pixels) {
        skin_atlas_free(out);
        return false;
    }

    /* 4. Blit each patch + 1px clamped border in Q2 palette indices. */
    for (i = 0; i < count; i++) {
        const skin_patch *sp = &ps[i];
        const u8 *src_page = (sp->page < 32u) ? decoded_pages[sp->page] : NULL;
        u16 clut_entries[Q2_VRAM_CLUT4_ENTRIES];
        u8 clut_q2[Q2_VRAM_CLUT4_ENTRIES];
        int dy, dx;

        if (!src_page)
            continue;
        if (!q2_vram_get_clut4(vs, sp->clut, clut_entries))
            continue;
        pc_palette_map_clut_opaque(pal, clut_entries, Q2_VRAM_CLUT4_ENTRIES, clut_q2);

        for (dy = -1; dy <= (int)sp->h; dy++) {
            int sy_clamped = dy < 0 ? 0 : (dy >= (int)sp->h ? (int)sp->h - 1 : dy);
            u32 sy = (u32)sp->v0 + (u32)sy_clamped;
            const u8 *srow = src_page + (size_t)sy * Q2_VRAM_TEXPAGE_W;
            u32 dst_row = (u32)((int)sp->dst_y + dy);

            for (dx = -1; dx <= (int)sp->w; dx++) {
                int sx_clamped = dx < 0 ? 0 : (dx >= (int)sp->w ? (int)sp->w - 1 : dx);
                u32 sx = (u32)sp->u0 + (u32)sx_clamped;
                u8 nib = (u8)((srow[sx >> 1] >> ((sx & 1u) * 4u)) & 0x0Fu);
                u32 dst_col = (u32)((int)sp->dst_x + dx);
                if (dst_col < out->width && dst_row < out->height)
                    out->pixels[(size_t)dst_row * out->width + dst_col] = clut_q2[nib];
            }
        }
    }

    return true;
}

static const skin_patch *atlas_find_patch(const skin_atlas *a, u8 page,
                                          u16 clut, u16 u, u16 v)
{
    u32 i;
    for (i = 0; i < a->count; i++) {
        const skin_patch *p = &a->patches[i];
        if (p->page == page && p->clut == clut &&
            u >= p->u0 && u <= p->u1 && v >= p->v0 && v <= p->v1)
            return p;
    }
    return NULL;
}

/* ------------------------------------------------------------------------- */
/* Frame sampling & MD2 serialization                                         */
/* ------------------------------------------------------------------------- */
typedef struct md2_frame_data {
    char   name[16];
    float *xyz;      /* [num_xyz * 3] in PC Quake II coords */
    float *nrm;      /* [num_xyz * 3] unit normals in PC Quake II coords */
} md2_frame_data;

typedef struct md2_st {
    s16 s, t;
} md2_st;

typedef struct md2_tri {
    u16 xyz[3];
    u16 st[3];
} md2_tri;

static void pose_model_vertices(const q2_model *m, const q2_model_pose *pose,
                                bool have_pose, const s16 *extra_rot,
                                const s32 *extra_t, float scale_inv,
                                float *out_xyz, float *out_nrm)
{
    u32 part, vcursor = 0;
    s16 id_rot[3][3];

    memset(id_rot, 0, sizeof(id_rot));
    id_rot[0][0] = id_rot[1][1] = id_rot[2][2] = (s16)Q2_ONE_12;

    for (part = 0; part < m->hdr.num_parts; part++) {
        q2_model_part p;
        s16 rot[3][3];
        s32 t[3] = { 0, 0, 0 };
        u32 v;

        if (!q2_model_get_part(m, part, &p))
            break;

        if (have_pose) {
            q2_quat_to_matrix(rot, pose[part].q);
            t[0] = pose[part].t[0];
            t[1] = pose[part].t[1];
            t[2] = pose[part].t[2];
        } else {
            memcpy(rot, id_rot, sizeof(rot));
        }

        for (v = 0; v < p.num_verts; v++) {
            u32 vi = vcursor + v;
            q2_model_vertex mv;
            s32 px, py, pz;
            s32 nx, ny, nz;
            float qx, qy, qz, qnx, qny, qnz, len;

            if (vi >= m->hdr.num_verts || !q2_model_get_vertex(m, vi, &mv))
                break;

            px = (((s32)rot[0][0] * mv.x + (s32)rot[0][1] * mv.y +
                   (s32)rot[0][2] * mv.z) >> Q2_FRAC_12) + t[0];
            py = (((s32)rot[1][0] * mv.x + (s32)rot[1][1] * mv.y +
                   (s32)rot[1][2] * mv.z) >> Q2_FRAC_12) + t[1];
            pz = (((s32)rot[2][0] * mv.x + (s32)rot[2][1] * mv.y +
                   (s32)rot[2][2] * mv.z) >> Q2_FRAC_12) + t[2];

            nx = ((s32)rot[0][0] * mv.nx + (s32)rot[0][1] * mv.ny +
                  (s32)rot[0][2] * mv.nz) >> Q2_FRAC_12;
            ny = ((s32)rot[1][0] * mv.nx + (s32)rot[1][1] * mv.ny +
                  (s32)rot[1][2] * mv.nz) >> Q2_FRAC_12;
            nz = ((s32)rot[2][0] * mv.nx + (s32)rot[2][1] * mv.ny +
                  (s32)rot[2][2] * mv.nz) >> Q2_FRAC_12;

            /* Optional view-weapon camera-space transform (vmtables). */
            if (extra_rot && extra_t) {
                s32 rpx = (((s32)extra_rot[0] * px + (s32)extra_rot[1] * py +
                            (s32)extra_rot[2] * pz) >> Q2_FRAC_12) + extra_t[0];
                s32 rpy = (((s32)extra_rot[3] * px + (s32)extra_rot[4] * py +
                            (s32)extra_rot[5] * pz) >> Q2_FRAC_12) + extra_t[1];
                s32 rpz = (((s32)extra_rot[6] * px + (s32)extra_rot[7] * py +
                            (s32)extra_rot[8] * pz) >> Q2_FRAC_12) + extra_t[2];
                s32 rnx = ((s32)extra_rot[0] * nx + (s32)extra_rot[1] * ny +
                           (s32)extra_rot[2] * nz) >> Q2_FRAC_12;
                s32 rny = ((s32)extra_rot[3] * nx + (s32)extra_rot[4] * ny +
                           (s32)extra_rot[5] * nz) >> Q2_FRAC_12;
                s32 rnz = ((s32)extra_rot[6] * nx + (s32)extra_rot[7] * ny +
                           (s32)extra_rot[8] * nz) >> Q2_FRAC_12;
                px = rpx; py = rpy; pz = rpz;
                nx = rnx; ny = rny; nz = rnz;
            }

            /* Proper (+1 det) rotation from PSX (right, down, fwd) to
             * PC Quake II (fwd, left, up): (pz, -px, -py) * scale_inv. */
            qx = (float)pz * scale_inv;
            qy = -(float)px * scale_inv;
            qz = -(float)py * scale_inv;

            qnx = (float)nz;
            qny = -(float)nx;
            qnz = -(float)ny;
            len = sqrtf(qnx * qnx + qny * qny + qnz * qnz);
            if (len > 1e-4f) {
                qnx /= len; qny /= len; qnz /= len;
            } else {
                qnx = 0.0f; qny = 0.0f; qnz = 1.0f;
            }

            out_xyz[vi * 3u + 0u] = qx;
            out_xyz[vi * 3u + 1u] = qy;
            out_xyz[vi * 3u + 2u] = qz;
            out_nrm[vi * 3u + 0u] = qnx;
            out_nrm[vi * 3u + 1u] = qny;
            out_nrm[vi * 3u + 2u] = qnz;
        }
        vcursor += p.num_verts;
    }
}

static void make_frame_name(char out[16], const char *prefix, u32 idx)
{
    char clean[16];
    size_t i = 0, len = 0;

    while (prefix && prefix[i] && len < 11u) {
        unsigned char c = (unsigned char)prefix[i++];
        if (isalnum(c) || c == '_')
            clean[len++] = (char)tolower(c);
    }
    if (len == 0) {
        memcpy(clean, "frame", 5);
        len = 5;
    }
    clean[len] = '\0';
    snprintf(out, 16, "%s%02u", clean, (unsigned)(idx % 100u));
}

static u32 add_st(md2_st *arr, u32 *count, u32 cap, s16 s, s16 t)
{
    u32 i;
    for (i = 0; i < *count; i++)
        if (arr[i].s == s && arr[i].t == t)
            return i;
    if (*count < cap) {
        u32 idx = (*count)++;
        arr[idx].s = s;
        arr[idx].t = t;
        return idx;
    }
    return 0;
}

static bool write_md2_file(const char *path, u32 skin_w, u32 skin_h,
                           const char (*skins)[MD2_SKIN_NAME_LEN], u32 num_skins,
                           u32 num_xyz, const md2_st *sts, u32 num_st,
                           const md2_tri *tris, u32 num_tris,
                           const md2_frame_data *frames, u32 num_frames)
{
    u32 framesize = 40u + num_xyz * 4u;
    u32 num_glcmds = num_tris * 10u + 1u; /* each tri: count(+3) + 3*(s,t,idx), plus 0 */
    u32 ofs_skins  = 68u;
    u32 ofs_st     = ofs_skins + num_skins * MD2_SKIN_NAME_LEN;
    u32 ofs_tris   = ofs_st + num_st * 4u;
    u32 ofs_frames = ofs_tris + num_tris * 12u;
    u32 ofs_glcmds = ofs_frames + num_frames * framesize;
    u32 ofs_end    = ofs_glcmds + num_glcmds * 4u;
    u8  hdr[68];
    FILE *fp;
    u32 i, v;

    pc_mkdir_parent(path);
    fp = fopen(path, "wb");
    if (!fp)
        return false;

    pc_put_le32(hdr + 0,  MD2_IDENT);
    pc_put_le32(hdr + 4,  MD2_VERSION);
    pc_put_le32(hdr + 8,  skin_w);
    pc_put_le32(hdr + 12, skin_h);
    pc_put_le32(hdr + 16, framesize);
    pc_put_le32(hdr + 20, num_skins);
    pc_put_le32(hdr + 24, num_xyz);
    pc_put_le32(hdr + 28, num_st);
    pc_put_le32(hdr + 32, num_tris);
    pc_put_le32(hdr + 36, num_glcmds);
    pc_put_le32(hdr + 40, num_frames);
    pc_put_le32(hdr + 44, ofs_skins);
    pc_put_le32(hdr + 48, ofs_st);
    pc_put_le32(hdr + 52, ofs_tris);
    pc_put_le32(hdr + 56, ofs_frames);
    pc_put_le32(hdr + 60, ofs_glcmds);
    pc_put_le32(hdr + 64, ofs_end);
    fwrite(hdr, 1, sizeof(hdr), fp);

    /* Skins */
    for (i = 0; i < num_skins; i++)
        fwrite(skins[i], 1, MD2_SKIN_NAME_LEN, fp);

    /* Texture coordinates */
    for (i = 0; i < num_st; i++) {
        u8 rec[4];
        pc_put_le16(rec + 0, (u16)sts[i].s);
        pc_put_le16(rec + 2, (u16)sts[i].t);
        fwrite(rec, 1, sizeof(rec), fp);
    }

    /* Triangles */
    for (i = 0; i < num_tris; i++) {
        u8 rec[12];
        pc_put_le16(rec + 0,  tris[i].xyz[0]);
        pc_put_le16(rec + 2,  tris[i].xyz[1]);
        pc_put_le16(rec + 4,  tris[i].xyz[2]);
        pc_put_le16(rec + 6,  tris[i].st[0]);
        pc_put_le16(rec + 8,  tris[i].st[1]);
        pc_put_le16(rec + 10, tris[i].st[2]);
        fwrite(rec, 1, sizeof(rec), fp);
    }

    /* Frames */
    for (i = 0; i < num_frames; i++) {
        float mn[3] = { 1e9f, 1e9f, 1e9f };
        float mx[3] = { -1e9f, -1e9f, -1e9f };
        float sc[3];
        u8 fhdr[40];

        for (v = 0; v < num_xyz; v++) {
            int k;
            for (k = 0; k < 3; k++) {
                float val = frames[i].xyz[v * 3u + (u32)k];
                if (val < mn[k]) mn[k] = val;
                if (val > mx[k]) mx[k] = val;
            }
        }
        for (v = 0; v < 3u; v++) {
            float span = mx[v] - mn[v];
            sc[v] = (span > 1e-4f) ? (span / 255.0f) : 1.0f;
        }

        memset(fhdr, 0, sizeof(fhdr));
        pc_put_f32(fhdr + 0,  sc[0]);
        pc_put_f32(fhdr + 4,  sc[1]);
        pc_put_f32(fhdr + 8,  sc[2]);
        pc_put_f32(fhdr + 12, mn[0]);
        pc_put_f32(fhdr + 16, mn[1]);
        pc_put_f32(fhdr + 20, mn[2]);
        snprintf((char *)(fhdr + 24), 16, "%s", frames[i].name);
        fwrite(fhdr, 1, sizeof(fhdr), fp);

        for (v = 0; v < num_xyz; v++) {
            u8 dv[4];
            int k;
            for (k = 0; k < 3; k++) {
                float q = (frames[i].xyz[v * 3u + (u32)k] - mn[k]) / sc[k];
                int qi = (int)floorf(q + 0.5f);
                if (qi < 0) qi = 0;
                if (qi > 255) qi = 255;
                dv[k] = (u8)qi;
            }
            dv[3] = pc_q2_nearest_anorm(frames[i].nrm[v * 3u + 0u],
                                        frames[i].nrm[v * 3u + 1u],
                                        frames[i].nrm[v * 3u + 2u]);
            fwrite(dv, 1, sizeof(dv), fp);
        }
    }

    /* GL commands (triangle strips of 3 vertices — exact CW order as tris). */
    for (i = 0; i < num_tris; i++) {
        u8 cmd[40];
        u32 k;
        pc_put_le32(cmd, 3u);
        for (k = 0; k < 3u; k++) {
            const md2_st *st = &sts[tris[i].st[k]];
            float s = ((float)st->s + 0.5f) / (float)skin_w;
            float t = ((float)st->t + 0.5f) / (float)skin_h;
            pc_put_f32(cmd + 4u + k * 12u + 0u, s);
            pc_put_f32(cmd + 4u + k * 12u + 4u, t);
            pc_put_le32(cmd + 4u + k * 12u + 8u, (u32)tris[i].xyz[k]);
        }
        fwrite(cmd, 1, sizeof(cmd), fp);
    }
    {
        u8 zero[4] = { 0, 0, 0, 0 };
        fwrite(zero, 1, sizeof(zero), fp);
    }

    return fclose(fp) == 0;
}

/* Write a 32x32 player skin preview icon (<skin>_i.pcx) by downsampling atlas. */
static void write_player_icon(const char *dir, const char *skin_name,
                              const skin_atlas *atlas, const pc_palette *pal)
{
    u8 icon[32 * 32];
    char stem[64], path[1024];
    char *dot;
    u32 x, y;

    snprintf(stem, sizeof(stem), "%s", skin_name);
    dot = strrchr(stem, '.');
    if (dot)
        *dot = '\0';
    snprintf(path, sizeof(path), "%s/%s_i.pcx", dir, stem);

    for (y = 0; y < 32u; y++) {
        u32 sy = (y * atlas->height) / 32u;
        for (x = 0; x < 32u; x++) {
            u32 sx = (x * atlas->width) / 32u;
            icon[y * 32u + x] = atlas->pixels[sy * atlas->width + sx];
        }
    }
    pc_write_pcx8(path, 32, 32, icon, pal->rgb);
}

/* ------------------------------------------------------------------------- */
/* Track exported models so each canonical model is written once (and player */
/* skin variants share their mesh cleanly).                                  */
/* ------------------------------------------------------------------------- */
typedef struct base_face_uv {
    u16 dst_s[4];
    u16 dst_t[4];
} base_face_uv;

typedef struct exported_entry {
    char          key[128]; /* rel_dir + "/" + skin_name */
    char          dir[96];
    u32           num_verts;
    u32           num_faces;
    u32           atlas_w;
    u32           atlas_h;
    base_face_uv *face_uvs; /* per-face destination UV quads for skin variants */
} exported_entry;

typedef struct export_registry {
    exported_entry *entries;
    u32             count;
    u32             cap;
} export_registry;

static bool reg_has_key(const export_registry *r, const char *key)
{
    u32 i;
    for (i = 0; i < r->count; i++)
        if (strcmp(r->entries[i].key, key) == 0)
            return true;
    return false;
}

static const exported_entry *reg_find_dir(const export_registry *r, const char *dir)
{
    u32 i;
    for (i = 0; i < r->count; i++)
        if (strcmp(r->entries[i].dir, dir) == 0 && r->entries[i].face_uvs)
            return &r->entries[i];
    return NULL;
}

static void reg_add(export_registry *r, const char *key, const char *dir,
                    u32 num_verts, u32 num_faces, u32 atlas_w, u32 atlas_h,
                    base_face_uv *face_uvs)
{
    if (r->count == r->cap) {
        u32 ncap = r->cap ? r->cap * 2u : 256u;
        exported_entry *g = (exported_entry *)realloc(r->entries,
                                                      (size_t)ncap * sizeof(*g));
        if (!g) {
            free(face_uvs);
            return;
        }
        r->entries = g;
        r->cap = ncap;
    }
    snprintf(r->entries[r->count].key, sizeof(r->entries[0].key), "%s", key);
    snprintf(r->entries[r->count].dir, sizeof(r->entries[0].dir), "%s", dir);
    r->entries[r->count].num_verts = num_verts;
    r->entries[r->count].num_faces = num_faces;
    r->entries[r->count].atlas_w   = atlas_w;
    r->entries[r->count].atlas_h   = atlas_h;
    r->entries[r->count].face_uvs  = face_uvs;
    r->count++;
}

static void raster_uv_tri(u8 *dst_px, u8 *written, u32 W, u32 H,
                          const u8 *src_page, const u8 clut_q2[16],
                          double x0, double y0, double x1, double y1,
                          double x2, double y2,
                          double u0, double v0, double u1, double v1,
                          double u2, double v2)
{
    double det = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
    int minx, maxx, miny, maxy, px, py;

    if (fabs(det) < 1e-4)
        return;

    minx = (int)floor(fmin(x0, fmin(x1, x2)));
    maxx = (int)ceil(fmax(x0, fmax(x1, x2)));
    miny = (int)floor(fmin(y0, fmin(y1, y2)));
    maxy = (int)ceil(fmax(y0, fmax(y1, y2)));
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx >= (int)W) maxx = (int)W - 1;
    if (maxy >= (int)H) maxy = (int)H - 1;

    for (py = miny; py <= maxy; py++) {
        for (px = minx; px <= maxx; px++) {
            double w0 = ((x1 - px) * (y2 - py) - (x2 - px) * (y1 - py)) / det;
            double w1 = ((x2 - px) * (y0 - py) - (x0 - px) * (y2 - py)) / det;
            double w2 = 1.0 - w0 - w1;
            if (w0 >= -1e-3 && w1 >= -1e-3 && w2 >= -1e-3) {
                int su = (int)floor(w0 * u0 + w1 * u1 + w2 * u2 + 0.5);
                int sv = (int)floor(w0 * v0 + w1 * v1 + w2 * v2 + 0.5);
                u8 nib;
                if (su < 0) su = 0;
                if (su > 255) su = 255;
                if (sv < 0) sv = 0;
                if (sv > 255) sv = 255;
                nib = (u8)((src_page[(size_t)sv * Q2_VRAM_TEXPAGE_W + ((size_t)su >> 1)] >>
                            ((su & 1) * 4)) & 0x0Fu);
                dst_px[(size_t)py * W + (size_t)px] = clut_q2[nib];
                written[(size_t)py * W + (size_t)px] = 1u;
            }
        }
    }
}

/* Bake a player team-skin variant directly into the base tris.md2's exact UV
 * layout so every skin in players/<dir>/ shares pixel-accurate UVs. */
static bool bake_variant_atlas(skin_atlas *out, const exported_entry *base,
                               const q2_model *m, const q2_vram_section *vs,
                               u8 *const *decoded_pages, const pc_palette *pal)
{
    u32 W = base->atlas_w, H = base->atlas_h;
    u32 nfaces = m->hdr.num_faces < base->num_faces ? m->hdr.num_faces : base->num_faces;
    u8 *written;
    u32 f, pass;

    memset(out, 0, sizeof(*out));
    out->width = W;
    out->height = H;
    out->pixels = (u8 *)malloc((size_t)W * H);
    written = (u8 *)calloc((size_t)W * H, 1);
    if (!out->pixels || !written) {
        free(written);
        skin_atlas_free(out);
        return false;
    }
    memset(out->pixels, (int)pal->bgr555_lut[0], (size_t)W * H);

    for (f = 0; f < nfaces; f++) {
        q2_model_face mf;
        const base_face_uv *bf = &base->face_uvs[f];
        u8 page;
        u16 clut;
        const u8 *src_page;
        u16 clut_entries[Q2_VRAM_CLUT4_ENTRIES];
        u8 clut_q2[Q2_VRAM_CLUT4_ENTRIES];
        u32 dx0 = W, dx1 = 0, dy0 = H, dy1 = 0, c;
        u32 su0 = 255, su1 = 0, sv0 = 255, sv1 = 0;

        if (!q2_model_get_face(m, f, &mf))
            continue;
        page = (u8)q2_model_face_page(&mf);
        clut = (u16)q2_model_face_clut_index(&mf, vs->clut4_count_a);
        src_page = (page < 32u) ? decoded_pages[page] : NULL;
        if (!src_page || !q2_vram_get_clut4(vs, clut, clut_entries))
            continue;
        pc_palette_map_clut_opaque(pal, clut_entries, Q2_VRAM_CLUT4_ENTRIES, clut_q2);

        for (c = 0; c < 4u; c++) {
            if (bf->dst_s[c] < dx0) dx0 = bf->dst_s[c];
            if (bf->dst_s[c] > dx1) dx1 = bf->dst_s[c];
            if (bf->dst_t[c] < dy0) dy0 = bf->dst_t[c];
            if (bf->dst_t[c] > dy1) dy1 = bf->dst_t[c];
            if (mf.uv[c][0] < su0) su0 = mf.uv[c][0];
            if (mf.uv[c][0] > su1) su1 = mf.uv[c][0];
            if (mf.uv[c][1] < sv0) sv0 = mf.uv[c][1];
            if (mf.uv[c][1] > sv1) sv1 = mf.uv[c][1];
        }

        /* Fallback bbox copy for degenerate/sliver UV faces. */
        if (dx0 <= dx1 && dy0 <= dy1 && dx1 < W && dy1 < H) {
            u32 py, px;
            for (py = dy0; py <= dy1; py++) {
                u32 sv = (dy1 > dy0) ? (sv0 + ((py - dy0) * (sv1 - sv0)) / (dy1 - dy0)) : sv0;
                const u8 *srow = src_page + (size_t)sv * Q2_VRAM_TEXPAGE_W;
                for (px = dx0; px <= dx1; px++) {
                    if (!written[(size_t)py * W + px]) {
                        u32 su = (dx1 > dx0) ? (su0 + ((px - dx0) * (su1 - su0)) / (dx1 - dx0)) : su0;
                        u8 nib = (u8)((srow[su >> 1] >> ((su & 1u) * 4u)) & 0x0Fu);
                        out->pixels[(size_t)py * W + px] = clut_q2[nib];
                        written[(size_t)py * W + px] = 1u;
                    }
                }
            }
        }

        /* Exact per-triangle UV mapping (handles rotated/flipped/shifted patches). */
        raster_uv_tri(out->pixels, written, W, H, src_page, clut_q2,
                      bf->dst_s[0], bf->dst_t[0], bf->dst_s[3], bf->dst_t[3],
                      bf->dst_s[1], bf->dst_t[1],
                      mf.uv[0][0], mf.uv[0][1], mf.uv[3][0], mf.uv[3][1],
                      mf.uv[1][0], mf.uv[1][1]);
        raster_uv_tri(out->pixels, written, W, H, src_page, clut_q2,
                      bf->dst_s[1], bf->dst_t[1], bf->dst_s[3], bf->dst_t[3],
                      bf->dst_s[2], bf->dst_t[2],
                      mf.uv[1][0], mf.uv[1][1], mf.uv[3][0], mf.uv[3][1],
                      mf.uv[2][0], mf.uv[2][1]);
    }

    /* Dilate 1px clamped border around baked patches to prevent GL seam bleed. */
    for (pass = 0; pass < 2u; pass++) {
        u8 *next_px = (u8 *)malloc((size_t)W * H);
        u8 *next_wr = (u8 *)malloc((size_t)W * H);
        u32 y, x;
        if (!next_px || !next_wr) {
            free(next_px);
            free(next_wr);
            break;
        }
        memcpy(next_px, out->pixels, (size_t)W * H);
        memcpy(next_wr, written, (size_t)W * H);
        for (y = 0; y < H; y++) {
            for (x = 0; x < W; x++) {
                int oy, ox;
                bool found = false;
                if (written[(size_t)y * W + x])
                    continue;
                for (oy = -1; oy <= 1 && !found; oy++) {
                    int ny = (int)y + oy;
                    if (ny < 0 || ny >= (int)H) continue;
                    for (ox = -1; ox <= 1; ox++) {
                        int nx = (int)x + ox;
                        if (nx < 0 || nx >= (int)W) continue;
                        if (written[(size_t)ny * W + (size_t)nx]) {
                            next_px[(size_t)y * W + x] = out->pixels[(size_t)ny * W + (size_t)nx];
                            next_wr[(size_t)y * W + x] = 1u;
                            found = true;
                            break;
                        }
                    }
                }
            }
        }
        memcpy(out->pixels, next_px, (size_t)W * H);
        memcpy(written, next_wr, (size_t)W * H);
        free(next_px);
        free(next_wr);
    }

    free(written);
    return true;
}

static void append_frame(md2_frame_data **arr, u32 *count, u32 *cap,
                         u32 num_xyz, const char *name,
                         const q2_model *m, const q2_model_pose *pose,
                         bool have_pose, const s16 *extra_rot,
                         const s32 *extra_t, float scale_inv)
{
    md2_frame_data *fd;

    if (*count >= MD2_MAX_FRAMES)
        return;
    if (*count == *cap) {
        u32 ncap = *cap ? (*cap) * 2u : 64u;
        md2_frame_data *g = (md2_frame_data *)realloc(*arr, (size_t)ncap * sizeof(*g));
        if (!g)
            return;
        *arr = g;
        *cap = ncap;
    }
    fd = &(*arr)[*count];
    memset(fd, 0, sizeof(*fd));
    snprintf(fd->name, sizeof(fd->name), "%s", name);
    fd->xyz = (float *)calloc((size_t)num_xyz * 3u, sizeof(float));
    fd->nrm = (float *)calloc((size_t)num_xyz * 3u, sizeof(float));
    if (!fd->xyz || !fd->nrm) {
        free(fd->xyz);
        free(fd->nrm);
        return;
    }
    pose_model_vertices(m, pose, have_pose, extra_rot, extra_t, scale_inv,
                        fd->xyz, fd->nrm);
    (*count)++;
}

static bool export_one_model(const q2_model *m, const char *map_lower,
                             const q2_vram_section *vs,
                             u8 *const *decoded_pages,
                             const q2_vm_tables *vmt, bool have_vmt,
                             const char *outdir, const pc_palette *pal,
                             export_registry *reg, FILE *csv,
                             pc_model_stats *stats)
{
    char rel_dir[96], skin_name[64], reg_key[128];
    char full_dir[1024], skin_path[1024], md2_path[1024];
    int vm_weapon = 0;
    bool is_player = false;
    const exported_entry *base_entry;
    skin_atlas atlas;
    base_face_uv *face_uvs = NULL;
    u16 *baked = NULL;
    md2_st *sts = NULL;
    md2_tri *tris = NULL;
    u32 num_st = 0, st_cap, num_tris = 0;
    md2_frame_data *frames = NULL;
    u32 num_frames = 0, frame_cap = 0;
    u32 f, i;
    char skins[MD2_MAX_SKINS][MD2_SKIN_NAME_LEN];
    u32 num_skins = 0;
    bool ok = false;

    if (m->hdr.num_verts == 0 || m->hdr.num_faces == 0 ||
        m->hdr.num_verts > MD2_MAX_VERTS)
        return false;

    resolve_model_route(m->hdr.name, rel_dir, sizeof(rel_dir),
                        skin_name, sizeof(skin_name), &vm_weapon, &is_player);
    snprintf(reg_key, sizeof(reg_key), "%s/%s", rel_dir, skin_name);

    if (reg_has_key(reg, reg_key)) {
        stats->skipped_dupes++;
        return true;
    }

    base_entry = reg_find_dir(reg, rel_dir);

    if (base_entry) {
        if (!bake_variant_atlas(&atlas, base_entry, m, vs, decoded_pages, pal)) {
            stats->failed++;
            return false;
        }
    } else {
        if (!build_model_atlas(&atlas, m, vs, decoded_pages, pal)) {
            stats->failed++;
            return false;
        }
        face_uvs = (base_face_uv *)calloc(m->hdr.num_faces, sizeof(base_face_uv));
    }

    snprintf(full_dir, sizeof(full_dir), "%s/%s", outdir, rel_dir);
    snprintf(skin_path, sizeof(skin_path), "%s/%s", full_dir, skin_name);
    if (!pc_write_pcx8(skin_path, atlas.width, atlas.height, atlas.pixels, pal->rgb)) {
        free(face_uvs);
        skin_atlas_free(&atlas);
        stats->failed++;
        return false;
    }
    stats->exported_skins++;
    if (is_player)
        write_player_icon(full_dir, skin_name, &atlas, pal);

    /* If another player team skin already emitted tris.md2 for this player
     * directory, only the UV-aligned skin (.pcx + _i.pcx) is needed. */
    if (base_entry) {
        reg_add(reg, reg_key, rel_dir, m->hdr.num_verts, m->hdr.num_faces,
                atlas.width, atlas.height, NULL);
        if (csv) {
            fprintf(csv, "%s,%s,%s/%s,%u,%u,0,%ux%u,skin_variant\n",
                    map_lower, m->hdr.name, rel_dir, skin_name,
                    (unsigned)m->hdr.num_verts, 0u,
                    (unsigned)atlas.width, (unsigned)atlas.height);
        }
        skin_atlas_free(&atlas);
        return true;
    }

    /* Bake storage vertex indices across parts (last-writer-wins). */
    baked = (u16 *)calloc((size_t)m->hdr.num_faces * 4u, sizeof(u16));
    st_cap = m->hdr.num_faces * 4u + 4u;
    sts = (md2_st *)calloc(st_cap, sizeof(md2_st));
    tris = (md2_tri *)calloc((size_t)m->hdr.num_faces * 2u, sizeof(md2_tri));
    if (!baked || !sts || !tris)
        goto cleanup;

    if (q2_model_bake_indices(m, baked) != Q2_OK)
        goto cleanup;

    /* Triangulate quads using PSX model diagonal 1-3, in Quake II MD2 CW
     * winding: (0, 3, 1) and (1, 3, 2). Skip degenerate triangles. */
    for (f = 0; f < m->hdr.num_faces; f++) {
        q2_model_face mf;
        u16 vidx[4];
        u16 stidx[4];
        u8 page;
        u16 clut;
        u32 c;

        if (!q2_model_get_face(m, f, &mf))
            continue;
        page = (u8)q2_model_face_page(&mf);
        clut = (u16)q2_model_face_clut_index(&mf, vs->clut4_count_a);

        for (c = 0; c < 4u; c++) {
            const skin_patch *sp;
            s16 s = 0, t = 0;
            vidx[c] = baked[f * 4u + c];
            sp = atlas_find_patch(&atlas, page, clut, mf.uv[c][0], mf.uv[c][1]);
            if (sp) {
                s = (s16)(sp->dst_x + (mf.uv[c][0] - sp->u0));
                t = (s16)(sp->dst_y + (mf.uv[c][1] - sp->v0));
            }
            if (face_uvs) {
                face_uvs[f].dst_s[c] = (u16)(s < 0 ? 0 : s);
                face_uvs[f].dst_t[c] = (u16)(t < 0 ? 0 : t);
            }
            stidx[c] = (u16)add_st(sts, &num_st, st_cap, s, t);
        }

        if (num_tris < MD2_MAX_TRIS &&
            vidx[0] != vidx[3] && vidx[3] != vidx[1] && vidx[1] != vidx[0]) {
            tris[num_tris].xyz[0] = vidx[0];
            tris[num_tris].xyz[1] = vidx[3];
            tris[num_tris].xyz[2] = vidx[1];
            tris[num_tris].st[0]  = stidx[0];
            tris[num_tris].st[1]  = stidx[3];
            tris[num_tris].st[2]  = stidx[1];
            num_tris++;
        }
        if (num_tris < MD2_MAX_TRIS &&
            vidx[1] != vidx[3] && vidx[3] != vidx[2] && vidx[2] != vidx[1]) {
            tris[num_tris].xyz[0] = vidx[1];
            tris[num_tris].xyz[1] = vidx[3];
            tris[num_tris].xyz[2] = vidx[2];
            tris[num_tris].st[0]  = stidx[1];
            tris[num_tris].st[1]  = stidx[3];
            tris[num_tris].st[2]  = stidx[2];
            num_tris++;
        }
    }

    if (num_tris == 0)
        goto cleanup;

    /* Collect animation frames. */
    if (vm_weapon > 0 && have_vmt) {
        /* First-person view weapon: bake vmtables RAISE / FIRE / IDLE / LOWER
         * keyframe sequences directly into MD2 frames. Scale 1/16 aligns the
         * PSX narrow-FOV view model comfortably inside PC Quake II's 90 deg FOV. */
        static const char *const state_names[Q2_VM_STATES] = {
            "raise", "fire", "idle", "lower"
        };
        q2_model_pose base_pose[Q2_MODEL_SCRATCH_MAX * 2];
        q2_model_anim base_clip;
        bool have_base = false;
        int st_idx;
        const float vm_scale = 1.0f / 16.0f;

        if (m->hdr.num_parts <= Q2PSX_ARRAY_COUNT(base_pose) &&
            q2_model_anim_count(m) > 0 && q2_model_anim_get(m, 0, &base_clip) &&
            q2_model_pose_at(m, &base_clip, 0, base_pose) == Q2_OK)
            have_base = true;

        for (st_idx = 0; st_idx < Q2_VM_STATES; st_idx++) {
            const q2_vm_clip *vc = q2_vm_clip_get(vmt, vm_weapon, (q2_vm_state)st_idx);
            u32 k, fidx = 1;
            if (!vc || vc->count == 0)
                continue;
            for (k = 0; k < vc->count; k++) {
                const q2_vm_key *key = &vc->key[k];
                const q2_vm_key *prev_k = (k > 0) ? &vc->key[k - 1u] : key;
                u32 sub_steps = (u32)(key->duration > 30 ? (key->duration / 30) : 1);
                u32 s;
                if (sub_steps > 4u)
                    sub_steps = 4u;
                for (s = 1u; s <= sub_steps; s++) {
                    s16 r[3], rm[3][3];
                    s32 tv[3];
                    int ax;
                    char fname[16];
                    for (ax = 0; ax < 3; ax++) {
                        r[ax] = (s16)(prev_k->r[ax] +
                                      ((s32)(key->r[ax] - prev_k->r[ax]) * (s32)s) / (s32)sub_steps);
                        tv[ax] = prev_k->t[ax] +
                                 ((s32)(key->t[ax] - prev_k->t[ax]) * (s32)s) / (s32)sub_steps;
                    }
                    q2_rotation_euler(rm, r[0], r[1], r[2]);
                    make_frame_name(fname, state_names[st_idx], fidx++);
                    append_frame(&frames, &num_frames, &frame_cap,
                                 m->hdr.num_verts, fname, m, base_pose,
                                 have_base, &rm[0][0], tv, vm_scale);
                }
            }
        }
    } else {
        /* Standard world/character/item model: decode Block D named moves or
         * Block C animation clips at Quake II's 10 Hz rate (3 PSX frames/step). */
        u32 move_count = q2_model_move_count(m);
        u32 clip_count = q2_model_anim_count(m);
        q2_model_pose pose[Q2_MODEL_SCRATCH_MAX * 2];
        const float world_scale = 0.1f; /* 1 / Q2_WORLD_SCALE */

        if (move_count > 0 && m->hdr.num_parts <= Q2PSX_ARRAY_COUNT(pose)) {
            u32 total_psx = 0, step = 3u, mi;
            for (mi = 0; mi < move_count; mi++) {
                q2_model_move mv;
                if (q2_model_move_get(m, mi, &mv))
                    total_psx += q2_model_move_frames(&mv);
            }
            while ((total_psx + step - 1u) / step + move_count > MD2_MAX_FRAMES)
                step++;

            for (mi = 0; mi < move_count && num_frames < MD2_MAX_FRAMES; mi++) {
                q2_model_move mv;
                u32 mframes, mf_i, fnum = 1;
                if (!q2_model_move_get(m, mi, &mv))
                    continue;
                mframes = q2_model_move_frames(&mv);
                for (mf_i = 0; mf_i < mframes && num_frames < MD2_MAX_FRAMES; mf_i += step) {
                    u32 pos = (u32)mv.start * 5u + mf_i * Q2_MODEL_TICKS_PER_FRAME;
                    q2_model_anim clip;
                    u32 within = 0;
                    bool clamped = false;
                    char fname[16];
                    if (q2_model_anim_at_position_held(m, pos, &clip, &within, &clamped) &&
                        q2_model_pose_at(m, &clip, within, pose) == Q2_OK) {
                        make_frame_name(fname, mv.name, fnum++);
                        append_frame(&frames, &num_frames, &frame_cap,
                                     m->hdr.num_verts, fname, m, pose, true,
                                     NULL, NULL, world_scale);
                    }
                }
            }
        } else if (clip_count > 0 && m->hdr.num_parts <= Q2PSX_ARRAY_COUNT(pose)) {
            u32 ci, total_psx = 0, step = 3u;
            for (ci = 0; ci < clip_count; ci++) {
                q2_model_anim cl;
                if (q2_model_anim_get(m, ci, &cl))
                    total_psx += cl.frames;
            }
            if (total_psx <= 32u)
                step = 1u;
            while ((total_psx + step - 1u) / step + clip_count > MD2_MAX_FRAMES)
                step++;

            for (ci = 0; ci < clip_count && num_frames < MD2_MAX_FRAMES; ci++) {
                q2_model_anim cl;
                u32 fi, fnum = 1;
                char cname[16];
                if (!q2_model_anim_get(m, ci, &cl))
                    continue;
                snprintf(cname, sizeof(cname), "clip%u_", (unsigned)ci);
                for (fi = 0; fi < cl.frames && num_frames < MD2_MAX_FRAMES; fi += step) {
                    char fname[16];
                    if (q2_model_pose_at(m, &cl, fi * Q2_MODEL_TICKS_PER_FRAME, pose) == Q2_OK) {
                        make_frame_name(fname, clip_count == 1u ? "frame" : cname, fnum++);
                        append_frame(&frames, &num_frames, &frame_cap,
                                     m->hdr.num_verts, fname, m, pose, true,
                                     NULL, NULL, world_scale);
                    }
                }
            }
        }
    }

    if (num_frames == 0) {
        append_frame(&frames, &num_frames, &frame_cap, m->hdr.num_verts,
                     "frame01", m, NULL, false, NULL, NULL, 0.1f);
    }

    /* Populate MD2 skin name table.
     * - Players expose all 4 team skins (grunt, red, purple, aqua).
     * - Retail Quake II m_soldier.c selects skinnum 0..5 across light/shotgun/ss
     *   and their pain states; other retail monsters select skinnum 0..1 (pain). */
    memset(skins, 0, sizeof(skins));
    if (is_player) {
        static const char *const team_skins[4] = {
            "grunt.pcx", "red.pcx", "purple.pcx", "aqua.pcx"
        };
        for (i = 0; i < 4u; i++)
            snprintf(skins[num_skins++], MD2_SKIN_NAME_LEN, "%s/%s",
                     rel_dir, team_skins[i]);
    } else if (strncmp(rel_dir, "models/monsters/", 16) == 0) {
        for (i = 0; i < 6u; i++)
            snprintf(skins[num_skins++], MD2_SKIN_NAME_LEN, "%s/%s",
                     rel_dir, skin_name);
    } else {
        snprintf(skins[num_skins++], MD2_SKIN_NAME_LEN, "%s/%s",
                 rel_dir, skin_name);
    }

    snprintf(md2_path, sizeof(md2_path), "%s/tris.md2", full_dir);
    ok = write_md2_file(md2_path, atlas.width, atlas.height,
                        skins, num_skins, m->hdr.num_verts,
                        sts, num_st, tris, num_tris, frames, num_frames);
    if (ok) {
        reg_add(reg, reg_key, rel_dir, m->hdr.num_verts, m->hdr.num_faces,
                atlas.width, atlas.height, face_uvs);
        face_uvs = NULL;
        stats->exported_md2++;
        stats->total_frames += num_frames;
        stats->total_tris += num_tris;
        if (csv) {
            fprintf(csv, "%s,%s,%s/tris.md2,%u,%u,%u,%ux%u,%s\n",
                    map_lower, m->hdr.name, rel_dir,
                    (unsigned)m->hdr.num_verts, (unsigned)num_tris,
                    (unsigned)num_frames,
                    (unsigned)atlas.width, (unsigned)atlas.height,
                    vm_weapon > 0 ? "viewweapon" :
                    (is_player ? "player" :
                     (num_frames > 1u ? "animated" : "static")));
        }
    } else {
        stats->failed++;
    }

cleanup:
    free(face_uvs);
    for (i = 0; i < num_frames; i++) {
        free(frames[i].xyz);
        free(frames[i].nrm);
    }
    free(frames);
    free(tris);
    free(sts);
    free(baked);
    skin_atlas_free(&atlas);
    return ok;
}

static void export_bank(const q2_model_bank *bank, const char *map_lower,
                        const q2_vram_section *vs, u8 *const *decoded_pages,
                        const q2_vm_tables *vmt, bool have_vmt,
                        const char *outdir, const pc_palette *pal,
                        export_registry *reg, FILE *csv, pc_model_stats *stats)
{
    u32 i;
    for (i = 0; i < bank->count; i++) {
        q2_model m;
        if (q2_model_get(bank, i, &m) != Q2_OK)
            continue;
        export_one_model(&m, map_lower, vs, decoded_pages, vmt, have_vmt,
                         outdir, pal, reg, csv, stats);
    }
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

bool pc_models_export_all(disc *d, const q2_build_id *id, const char *outdir,
                          const pc_palette *pal, const char *only_map,
                          FILE *csv, pc_model_stats *stats)
{
    q2_vm_tables vmt;
    bool have_vmt = false;
    export_registry reg;
    int f, nf = disc_file_count(d);

    memset(&reg, 0, sizeof(reg));
    memset(&vmt, 0, sizeof(vmt));
    if (stats)
        memset(stats, 0, sizeof(*stats));

    if (id && q2_vm_tables_load(&vmt, d, id) == Q2_OK)
        have_vmt = true;

    for (f = 0; f < nf; f++) {
        const disc_file *file = disc_file_at(d, f);
        const char *base = strrchr(file->path, '/');
        char map[32], map_lower[32], path[256];
        q2_vram_section vs;
        u8 *pages[32];
        u32 p, z;
        q2_buf buf;

        base = base ? base + 1 : file->path;
        if (strcmp(base, "COMMON.DAT") != 0)
            continue;
        if (!extract_map_name(file->path, map, sizeof(map)))
            continue;
        if (only_map && !pc_ieq(map, only_map))
            continue;

        pc_strtolower(map_lower, sizeof(map_lower), map);
        if (q2_vram_load(&vs, d, map) != Q2_OK)
            continue;

        memset(pages, 0, sizeof(pages));
        for (p = 0; p < vs.texpage_count && p < 32u; p++) {
            size_t need = q2_vram_decoded_size(&vs, p);
            size_t got = 0;
            if (need == (size_t)Q2_VRAM_TEXPAGE_W * Q2_VRAM_TEXPAGE_H) {
                pages[p] = (u8 *)malloc(need);
                if (pages[p] &&
                    (q2_vram_decode(&vs, p, pages[p], need, &got) != Q2_OK ||
                     got != need)) {
                    free(pages[p]);
                    pages[p] = NULL;
                }
            }
        }

        snprintf(path, sizeof(path), "Q2DATA/LEVELS/%s/COMMON.DAT", map);
        if (disc_read_file(d, path, &buf) == Q2_OK) {
            q2_common_file cf;
            if (q2_common_open(&cf, &buf) == Q2_OK) {
                q2_model_bank bank;
                if (q2_model_bank_from_common(&bank, &cf) == Q2_OK && bank.count)
                    export_bank(&bank, map_lower, &vs, pages, &vmt, have_vmt,
                                outdir, pal, &reg, csv, stats);
                q2_common_close(&cf);
            } else {
                q2_buf_free(&buf);
            }
        }

        for (z = 0; z < 16u; z++) {
            q2_zone_file zf;
            snprintf(path, sizeof(path), "Q2DATA/LEVELS/%s/ZONE%u.DAT", map, z);
            if (disc_read_file(d, path, &buf) != Q2_OK)
                continue;
            if (q2_zone_open(&zf, &buf) == Q2_OK) {
                q2_model_bank bank;
                if (q2_model_bank_from_zone(&bank, &zf) == Q2_OK && bank.count)
                    export_bank(&bank, map_lower, &vs, pages, &vmt, have_vmt,
                                outdir, pal, &reg, csv, stats);
                q2_zone_close(&zf);
            } else {
                q2_buf_free(&buf);
            }
        }

        for (p = 0; p < 32u; p++)
            free(pages[p]);
        q2_vram_free(&vs);
    }

    if (have_vmt)
        q2_vm_tables_free(&vmt);
    {
        u32 ri;
        for (ri = 0; ri < reg.count; ri++)
            free(reg.entries[ri].face_uvs);
    }
    free(reg.entries);
    return true;
}
