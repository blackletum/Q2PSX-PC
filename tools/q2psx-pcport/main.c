/*
 * q2psx-pcport — Build a retail PC Quake II asset pack from a PlayStation
 *                Quake II disc (PAL SLES-01534 or NTSC SLUS-00757).
 *
 * Output tree (standard Quake II mod / baseq2 layout):
 *   <outdir>/textures/<map>/*.wal   4-mip retail Quake II world textures
 *   <outdir>/textures/common/*.wal  nodraw / sky / clip helper textures
 *   <outdir>/models/.../tris.md2    IDP2 v8 animated models + .pcx skins
 *   <outdir>/players/.../tris.md2   player models + team skins + _i.pcx icons
 *   <outdir>/pics/*.pcx             conchars, HUD numerals, icons, backdrops
 *   <outdir>/pics/psx/*.pcx         standalone screens, logos, menus, sheets
 *   <outdir>/sprites/*.sp2 + *.pcx  IDS2 v2 sprites
 *   <outdir>/sound/.../*.wav        deduplicated 16-bit mono PCM sounds
 *   <outdir>/music/*.wav            44100 Hz stereo CD-XA & CD-DA soundtrack
 *   <outdir>/video/*.cin            retail Quake II 14 fps Huffman cinematics
 *   <outdir>/maps/src/*.map         Valve 220 Quake II map sources (for qbsp)
 *   <outdir>/maps.lst               map list for Quake II menus / servers
 *   <outdir>/manifest/*.csv         full PSX -> PC provenance manifests
 */
#include "disc.h"
#include "ident.h"
#include "leveltable.h"
#include "pc_audio.h"
#include "pc_bsplight.h"
#include "pc_cin.h"
#include "pc_maps.h"
#include "pc_models.h"
#include "pc_pal.h"
#include "pc_pics.h"
#include "pc_textures.h"
#include "q2psx.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const k_palette_guesses[] = {
    "C:/Program Files (x86)/Steam/steamapps/common/Quake 2/baseq2/pak0.pak",
    "C:/Program Files (x86)/Steam/steamapps/common/Quake II/baseq2/pak0.pak",
    "C:/Program Files (x86)/Steam/steamapps/common/Quake 2/rerelease/baseq2/pak0.pak",
    "C:/quake2/baseq2/pak0.pak",
    "/usr/share/games/quake2/baseq2/pak0.pak"
};

static bool wants_part(const char *what, const char *part)
{
    if (!what || strcmp(what, "all") == 0)
        return true;
    return strstr(what, part) != NULL;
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

static FILE *open_csv(const char *outdir, const char *name, const char *header)
{
    char path[1024];
    FILE *fp;
    snprintf(path, sizeof(path), "%s/manifest/%s", outdir, name);
    pc_mkdir_parent(path);
    fp = fopen(path, "w");
    if (fp && header)
        fprintf(fp, "%s\n", header);
    return fp;
}

static void write_maps_lst(disc *d, const q2_build_id *id, const char *outdir)
{
    char path[1024];
    FILE *fp;
    q2_level_table lt;
    u32 i;

    if (!id || q2_level_table_load(&lt, d, id) != Q2_OK)
        return;

    snprintf(path, sizeof(path), "%s/maps.lst", outdir);
    pc_mkdir_parent(path);
    fp = fopen(path, "w");
    if (fp) {
        for (i = 0; i < lt.count; i++) {
            const q2_level_entry *e = &lt.entries[i];
            char low[32], check[128];
            if (e->is_placeholder || !e->directory[0] || e->game_kind == 0)
                continue;
            snprintf(check, sizeof(check), "Q2DATA/LEVELS/%s/COMMON.DAT", e->directory);
            if (!disc_find(d, check))
                continue;
            pc_strtolower(low, sizeof(low), e->directory);
            fprintf(fp, "%s \"%s\"\n", low, e->display[0] ? e->display : e->directory);
        }
        fclose(fp);
    }
    q2_level_table_free(&lt);
}

static void usage(void)
{
    fprintf(stderr,
            "usage: q2psx-pcport <disc> <outdir> [options]\n"
            "\n"
            "options:\n"
            "  --palette <path>  Quake II pak0.pak, colormap.pcx, or 768-byte .lmp\n"
            "  --what <list>     all, or comma list of:\n"
            "                    textures,models,pics,sounds,music,cinematics,maps,bake-light\n"
            "  --map <NAME>      convert/bake only one map\n"
            "  --light-scale <F> scale factor for PSX Gouraud -> BSP lightmap (default 1.0)\n");
}

int main(int argc, char **argv)
{
    const char *disc_path = NULL;
    const char *outdir = NULL;
    const char *pal_path = NULL;
    const char *what = "all";
    const char *only_map = NULL;
    double light_scale = 1.0;
    bool need_palette = true;
    disc *d = NULL;
    q2_build_id bid;
    const q2_build_id *id_ptr = NULL;
    pc_palette pal;
    q2_result rc;
    int i;
    u32 total_wal = 0, total_wal_dedup = 0;
    pc_model_stats mstats;
    pc_pics_stats pstats;
    pc_audio_stats astats;
    pc_cin_stats cstats;
    pc_map_stats mapstats;
    pc_bsplight_stats lstats;

    memset(&mstats, 0, sizeof(mstats));
    memset(&pstats, 0, sizeof(pstats));
    memset(&astats, 0, sizeof(astats));
    memset(&cstats, 0, sizeof(cstats));
    memset(&mapstats, 0, sizeof(mapstats));
    memset(&lstats, 0, sizeof(lstats));

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--palette") == 0 && i + 1 < argc) {
            pal_path = argv[++i];
        } else if (strcmp(argv[i], "--what") == 0 && i + 1 < argc) {
            what = argv[++i];
        } else if (strcmp(argv[i], "--map") == 0 && i + 1 < argc) {
            only_map = argv[++i];
        } else if (strcmp(argv[i], "--light-scale") == 0 && i + 1 < argc) {
            light_scale = atof(argv[++i]);
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            usage();
            return 0;
        } else if (!disc_path) {
            disc_path = argv[i];
        } else if (!outdir) {
            outdir = argv[i];
        } else {
            fprintf(stderr, "q2psx-pcport: unexpected argument: %s\n", argv[i]);
            usage();
            return 2;
        }
    }

    if (!disc_path || !outdir) {
        usage();
        return 2;
    }

    need_palette = !(strcmp(what, "bake-light") == 0);
    if (need_palette) {
        if (!pal_path) {
            size_t g;
            for (g = 0; g < Q2PSX_ARRAY_COUNT(k_palette_guesses); g++) {
                FILE *test = fopen(k_palette_guesses[g], "rb");
                if (test) {
                    fclose(test);
                    pal_path = k_palette_guesses[g];
                    break;
                }
            }
        }
        if (!pal_path || !pc_palette_load(&pal, pal_path)) {
            fprintf(stderr, "q2psx-pcport: cannot load Quake II palette%s%s\n"
                            "Pass --palette pointing at baseq2/pak0.pak or pics/colormap.pcx\n",
                    pal_path ? ": " : "", pal_path ? pal_path : "");
            return 1;
        }
        printf("palette : %s\n", pal_path);
    }

    rc = disc_open(&d, disc_path);
    if (rc != Q2_OK) {
        fprintf(stderr, "q2psx-pcport: cannot open %s: %s\n",
                disc_path, q2_result_str(rc));
        return 1;
    }

    memset(&bid, 0, sizeof(bid));
    if (q2_identify(d, &bid) == Q2_OK) {
        id_ptr = &bid;
        printf("disc    : %s (%s)\n", disc_describe(d), bid.serial);
    } else {
        printf("disc    : %s (unidentified build)\n", disc_describe(d));
    }
    printf("outdir  : %s\n\n", outdir);
    pc_mkdir_p(outdir);

    /* 1. World textures (.wal) and map sources (.map) */
    if (wants_part(what, "textures") || wants_part(what, "maps")) {
        FILE *tex_csv = open_csv(outdir, "textures.csv",
                                 "map,texname,source,u,v,raw_w,raw_h,wal_w,wal_h,flags,faces");
        FILE *map_csv = wants_part(what, "maps")
                        ? open_csv(outdir, "maps.csv",
                                   "map,display,mode,raw_quads,brushes,movers,lights,monsters,items,spawns")
                        : NULL;
        int f, nf = disc_file_count(d);

        printf("=== Textures (.wal)%s ===\n",
               wants_part(what, "maps") ? " & Maps (.map)" : "");
        pc_textures_write_common(outdir, &pal);

        for (f = 0; f < nf; f++) {
            const disc_file *file = disc_file_at(d, f);
            const char *base = strrchr(file->path, '/');
            char map[32];
            pc_map_texbank tb;

            base = base ? base + 1 : file->path;
            if (strcmp(base, "COMMON.DAT") != 0)
                continue;
            if (!extract_map_name(file->path, map, sizeof(map)))
                continue;
            if (only_map && !pc_ieq(map, only_map))
                continue;

            if (pc_texbank_build_map(&tb, d, map, outdir, &pal, tex_csv)) {
                total_wal += tb.emitted;
                total_wal_dedup += tb.deduped;
                if (wants_part(what, "maps"))
                    pc_map_export_one(d, id_ptr, map, &tb, outdir, map_csv, &mapstats);
                pc_texbank_free(&tb);
            }
        }

        if (wants_part(what, "maps"))
            write_maps_lst(d, id_ptr, outdir);

        if (tex_csv) fclose(tex_csv);
        if (map_csv) fclose(map_csv);
        printf("  total: %u .wal written (%u deduped), %u .map files (%u brushes)\n\n",
               (unsigned)total_wal, (unsigned)total_wal_dedup,
               (unsigned)mapstats.maps_written, (unsigned)mapstats.merged_brushes);
    }

    /* 2. Models (.md2 + .pcx skins) */
    if (wants_part(what, "models")) {
        FILE *csv = open_csv(outdir, "models.csv",
                             "source_map,psx_name,pc_path,verts,tris,frames,skin_size,kind");
        printf("=== Models (.md2 + .pcx) ===\n");
        pc_models_export_all(d, id_ptr, outdir, &pal, only_map, csv, &mstats);
        if (csv) fclose(csv);
        printf("  total: %u .md2 models (%u frames, %u tris), %u .pcx skins (%u dupes skipped, %u failed)\n\n",
               (unsigned)mstats.exported_md2, (unsigned)mstats.total_frames,
               (unsigned)mstats.total_tris, (unsigned)mstats.exported_skins,
               (unsigned)mstats.skipped_dupes, (unsigned)mstats.failed);
    }

    /* 3. Pics (.pcx) & Sprites (.sp2) */
    if (wants_part(what, "pics")) {
        FILE *csv = open_csv(outdir, "pics.csv",
                             "source_map,pc_path,source_img,width,height,kind");
        printf("=== Pics (.pcx) & Sprites (.sp2) ===\n");
        pc_pics_export_all(d, id_ptr, outdir, &pal, csv, &pstats);
        if (csv) fclose(csv);
        printf("  total: %u HUD/UI pics, %u standalone PSX pics (%u deduped), %u .sp2 sprites\n\n",
               (unsigned)pstats.hud_pics, (unsigned)pstats.standalone_pics,
               (unsigned)pstats.deduped, (unsigned)pstats.sprites);
    }

    /* 4. Sound effects (.wav) */
    if (wants_part(what, "sounds")) {
        FILE *csv = open_csv(outdir, "sounds.csv",
                             "source_map,psx_name,pc_path,sample_rate,samples,seconds");
        printf("=== Sounds (.wav) ===\n");
        pc_sounds_export_all(d, outdir, csv, &astats);
        if (csv) fclose(csv);
        printf("  total: %u deduplicated .wav sounds (%u duplicates collapsed)\n\n",
               (unsigned)astats.sounds_written, (unsigned)astats.sounds_deduped);
    }

    /* 5. Music (CD-XA + CD-DA .wav + playlists.txt) */
    if (wants_part(what, "music")) {
        FILE *csv = open_csv(outdir, "music.csv",
                             "kind,source,pc_path,sample_rate,frames,seconds");
        printf("=== Music (.wav) ===\n");
        pc_music_export_all(d, id_ptr, outdir, csv, &astats);
        if (csv) fclose(csv);
        printf("  total: %u XA tracks + %u CD-DA tracks\n\n",
               (unsigned)astats.music_written, (unsigned)astats.cdda_written);
    }

    /* 6. Cinematics (.cin) */
    if (wants_part(what, "cinematics")) {
        FILE *csv = open_csv(outdir, "cinematics.csv",
                             "source_stx,pc_path,resolution,fps,frames,seconds,bytes");
        printf("=== Cinematics (.cin) ===\n");
        pc_cin_export_all(d, outdir, csv, &cstats);
        if (csv) fclose(csv);
        printf("  total: %u .cin films (%u frames, %.1f MB)\n\n",
               (unsigned)cstats.films_written, (unsigned)cstats.total_frames,
               (double)cstats.total_bytes / (1024.0 * 1024.0));
    }

    /* 7. Bake PSX MapMod Gouraud lighting directly into compiled .bsp maps */
    if (strstr(what, "bake-light") != NULL) {
        int f, nf = disc_file_count(d);
        printf("=== Baking PSX MapMod Gouraud Lightmaps (scale=%.3f) ===\n", light_scale);
        for (f = 0; f < nf; f++) {
            const disc_file *file = disc_file_at(d, f);
            const char *base = strrchr(file->path, '/');
            char map[32];
            base = base ? base + 1 : file->path;
            if (strcmp(base, "COMMON.DAT") != 0)
                continue;
            if (!extract_map_name(file->path, map, sizeof(map)))
                continue;
            if (only_map && !pc_ieq(map, only_map))
                continue;
            pc_bsplight_bake_map(d, map, outdir, light_scale, &lstats);
        }
        printf("  total: %u .bsp baked (%u failed), %u/%u faces lit, %.1f MB lighting, %.2f%% exact luxels\n\n",
               (unsigned)lstats.bsps_baked, (unsigned)lstats.bsps_failed,
               (unsigned)lstats.lit_faces, (unsigned)lstats.total_faces,
               (double)lstats.total_light_bytes / (1024.0 * 1024.0),
               lstats.total_luxels ? (100.0 * (double)lstats.exact_luxels / (double)lstats.total_luxels) : 100.0);
    }

    disc_close(d);
    return 0;
}
