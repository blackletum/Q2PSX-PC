#include "pc_pal.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#  include <direct.h>
#  define pc_mkdir_one(p) _mkdir(p)
#else
#  include <sys/stat.h>
#  include <sys/types.h>
#  define pc_mkdir_one(p) mkdir((p), 0755)
#endif

/* ------------------------------------------------------------------------- */
/* Quake II 162-entry icosphere normal table (anorms.h, GPL-2.0)              */
/* ------------------------------------------------------------------------- */
const float pc_q2_anorms[PC_Q2_NUM_ANORMS][3] = {
    {-0.525731f,  0.000000f,  0.850651f}, {-0.442863f,  0.238856f,  0.864188f},
    {-0.295242f,  0.000000f,  0.955423f}, {-0.309017f,  0.500000f,  0.809017f},
    {-0.162460f,  0.262866f,  0.951056f}, { 0.000000f,  0.000000f,  1.000000f},
    { 0.000000f,  0.850651f,  0.525731f}, {-0.147621f,  0.716567f,  0.681718f},
    { 0.147621f,  0.716567f,  0.681718f}, { 0.000000f,  0.525731f,  0.850651f},
    { 0.309017f,  0.500000f,  0.809017f}, { 0.525731f,  0.000000f,  0.850651f},
    { 0.295242f,  0.000000f,  0.955423f}, { 0.442863f,  0.238856f,  0.864188f},
    { 0.162460f,  0.262866f,  0.951056f}, {-0.681718f,  0.147621f,  0.716567f},
    {-0.809017f,  0.309017f,  0.500000f}, {-0.587785f,  0.425325f,  0.688191f},
    {-0.850651f,  0.525731f,  0.000000f}, {-0.864188f,  0.442863f,  0.238856f},
    {-0.716567f,  0.681718f,  0.147621f}, {-0.688191f,  0.587785f,  0.425325f},
    {-0.500000f,  0.809017f,  0.309017f}, {-0.238856f,  0.864188f,  0.442863f},
    {-0.425325f,  0.688191f,  0.587785f}, {-0.716567f,  0.681718f, -0.147621f},
    {-0.500000f,  0.809017f, -0.309017f}, {-0.525731f,  0.850651f,  0.000000f},
    { 0.000000f,  0.850651f, -0.525731f}, {-0.238856f,  0.864188f, -0.442863f},
    { 0.000000f,  0.955423f, -0.295242f}, {-0.262866f,  0.951056f, -0.162460f},
    { 0.000000f,  1.000000f,  0.000000f}, { 0.000000f,  0.955423f,  0.295242f},
    {-0.262866f,  0.951056f,  0.162460f}, { 0.238856f,  0.864188f,  0.442863f},
    { 0.262866f,  0.951056f,  0.162460f}, { 0.500000f,  0.809017f,  0.309017f},
    { 0.238856f,  0.864188f, -0.442863f}, { 0.262866f,  0.951056f, -0.162460f},
    { 0.500000f,  0.809017f, -0.309017f}, { 0.850651f,  0.525731f,  0.000000f},
    { 0.716567f,  0.681718f,  0.147621f}, { 0.716567f,  0.681718f, -0.147621f},
    { 0.525731f,  0.850651f,  0.000000f}, { 0.425325f,  0.688191f,  0.587785f},
    { 0.864188f,  0.442863f,  0.238856f}, { 0.688191f,  0.587785f,  0.425325f},
    { 0.809017f,  0.309017f,  0.500000f}, { 0.681718f,  0.147621f,  0.716567f},
    { 0.587785f,  0.425325f,  0.688191f}, { 0.955423f,  0.295242f,  0.000000f},
    { 1.000000f,  0.000000f,  0.000000f}, { 0.951056f,  0.162460f,  0.262866f},
    { 0.850651f, -0.525731f,  0.000000f}, { 0.955423f, -0.295242f,  0.000000f},
    { 0.864188f, -0.442863f,  0.238856f}, { 0.951056f, -0.162460f,  0.262866f},
    { 0.809017f, -0.309017f,  0.500000f}, { 0.681718f, -0.147621f,  0.716567f},
    { 0.850651f,  0.000000f,  0.525731f}, { 0.864188f,  0.442863f, -0.238856f},
    { 0.809017f,  0.309017f, -0.500000f}, { 0.951056f,  0.162460f, -0.262866f},
    { 0.525731f,  0.000000f, -0.850651f}, { 0.681718f,  0.147621f, -0.716567f},
    { 0.681718f, -0.147621f, -0.716567f}, { 0.850651f,  0.000000f, -0.525731f},
    { 0.809017f, -0.309017f, -0.500000f}, { 0.864188f, -0.442863f, -0.238856f},
    { 0.951056f, -0.162460f, -0.262866f}, { 0.147621f,  0.716567f, -0.681718f},
    { 0.309017f,  0.500000f, -0.809017f}, { 0.425325f,  0.688191f, -0.587785f},
    { 0.442863f,  0.238856f, -0.864188f}, { 0.587785f,  0.425325f, -0.688191f},
    { 0.688191f,  0.587785f, -0.425325f}, {-0.147621f,  0.716567f, -0.681718f},
    {-0.309017f,  0.500000f, -0.809017f}, { 0.000000f,  0.525731f, -0.850651f},
    {-0.525731f,  0.000000f, -0.850651f}, {-0.442863f,  0.238856f, -0.864188f},
    {-0.295242f,  0.000000f, -0.955423f}, {-0.162460f,  0.262866f, -0.951056f},
    { 0.000000f,  0.000000f, -1.000000f}, { 0.295242f,  0.000000f, -0.955423f},
    { 0.162460f,  0.262866f, -0.951056f}, {-0.442863f, -0.238856f, -0.864188f},
    {-0.309017f, -0.500000f, -0.809017f}, {-0.162460f, -0.262866f, -0.951056f},
    { 0.000000f, -0.850651f, -0.525731f}, {-0.147621f, -0.716567f, -0.681718f},
    { 0.147621f, -0.716567f, -0.681718f}, { 0.000000f, -0.525731f, -0.850651f},
    { 0.309017f, -0.500000f, -0.809017f}, { 0.442863f, -0.238856f, -0.864188f},
    { 0.162460f, -0.262866f, -0.951056f}, { 0.238856f, -0.864188f, -0.442863f},
    { 0.500000f, -0.809017f, -0.309017f}, { 0.425325f, -0.688191f, -0.587785f},
    { 0.716567f, -0.681718f, -0.147621f}, { 0.688191f, -0.587785f, -0.425325f},
    { 0.587785f, -0.425325f, -0.688191f}, { 0.000000f, -0.955423f, -0.295242f},
    { 0.000000f, -1.000000f,  0.000000f}, { 0.262866f, -0.951056f, -0.162460f},
    { 0.000000f, -0.850651f,  0.525731f}, { 0.000000f, -0.955423f,  0.295242f},
    { 0.238856f, -0.864188f,  0.442863f}, { 0.262866f, -0.951056f,  0.162460f},
    { 0.500000f, -0.809017f,  0.309017f}, { 0.716567f, -0.681718f,  0.147621f},
    { 0.525731f, -0.850651f,  0.000000f}, {-0.238856f, -0.864188f, -0.442863f},
    {-0.500000f, -0.809017f, -0.309017f}, {-0.262866f, -0.951056f, -0.162460f},
    {-0.850651f, -0.525731f,  0.000000f}, {-0.716567f, -0.681718f, -0.147621f},
    {-0.716567f, -0.681718f,  0.147621f}, {-0.525731f, -0.850651f,  0.000000f},
    {-0.500000f, -0.809017f,  0.309017f}, {-0.238856f, -0.864188f,  0.442863f},
    {-0.262866f, -0.951056f,  0.162460f}, {-0.864188f, -0.442863f,  0.238856f},
    {-0.809017f, -0.309017f,  0.500000f}, {-0.688191f, -0.587785f,  0.425325f},
    {-0.681718f, -0.147621f,  0.716567f}, {-0.442863f, -0.238856f,  0.864188f},
    {-0.587785f, -0.425325f,  0.688191f}, {-0.309017f, -0.500000f,  0.809017f},
    {-0.147621f, -0.716567f,  0.681718f}, {-0.425325f, -0.688191f,  0.587785f},
    {-0.162460f, -0.262866f,  0.951056f}, { 0.442863f, -0.238856f,  0.864188f},
    { 0.162460f, -0.262866f,  0.951056f}, { 0.309017f, -0.500000f,  0.809017f},
    { 0.147621f, -0.716567f,  0.681718f}, { 0.000000f, -0.525731f,  0.850651f},
    { 0.425325f, -0.688191f,  0.587785f}, { 0.587785f, -0.425325f,  0.688191f},
    { 0.688191f, -0.587785f,  0.425325f}, {-0.955423f,  0.295242f,  0.000000f},
    {-0.951056f,  0.162460f,  0.262866f}, {-1.000000f,  0.000000f,  0.000000f},
    {-0.850651f,  0.000000f,  0.525731f}, {-0.955423f, -0.295242f,  0.000000f},
    {-0.951056f, -0.162460f,  0.262866f}, {-0.864188f,  0.442863f, -0.238856f},
    {-0.951056f,  0.162460f, -0.262866f}, {-0.809017f,  0.309017f, -0.500000f},
    {-0.864188f, -0.442863f, -0.238856f}, {-0.951056f, -0.162460f, -0.262866f},
    {-0.809017f, -0.309017f, -0.500000f}, {-0.681718f,  0.147621f, -0.716567f},
    {-0.681718f, -0.147621f, -0.716567f}, {-0.850651f,  0.000000f, -0.525731f},
    {-0.688191f,  0.587785f, -0.425325f}, {-0.587785f,  0.425325f, -0.688191f},
    {-0.425325f,  0.688191f, -0.587785f}, {-0.425325f, -0.688191f, -0.587785f},
    {-0.587785f, -0.425325f, -0.688191f}, {-0.688191f, -0.587785f, -0.425325f}
};

u8 pc_q2_nearest_anorm(float nx, float ny, float nz)
{
    u8 best = 0;
    float best_dot = -2.0f;
    u32 i;

    for (i = 0; i < PC_Q2_NUM_ANORMS; i++) {
        float d = nx * pc_q2_anorms[i][0]
                + ny * pc_q2_anorms[i][1]
                + nz * pc_q2_anorms[i][2];
        if (d > best_dot) {
            best_dot = d;
            best = (u8)i;
        }
    }
    return best;
}

/* ------------------------------------------------------------------------- */
/* Little-endian helpers & strings                                            */
/* ------------------------------------------------------------------------- */
void pc_put_le16(u8 *p, u16 v)
{
    p[0] = (u8)(v & 0xFFu);
    p[1] = (u8)((v >> 8) & 0xFFu);
}

void pc_put_le32(u8 *p, u32 v)
{
    p[0] = (u8)(v & 0xFFu);
    p[1] = (u8)((v >> 8) & 0xFFu);
    p[2] = (u8)((v >> 16) & 0xFFu);
    p[3] = (u8)((v >> 24) & 0xFFu);
}

void pc_put_f32(u8 *p, float v)
{
    u32 bits;
    memcpy(&bits, &v, sizeof(bits));
    pc_put_le32(p, bits);
}

static u32 rd_le32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

void pc_mkdir_p(const char *path)
{
    char tmp[1024];
    size_t i;

    if (!path || !*path)
        return;
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (i = 0; tmp[i]; i++) {
        if ((tmp[i] == '/' || tmp[i] == '\\') && i > 0) {
            if (i == 2 && tmp[1] == ':')
                continue;
            char saved = tmp[i];
            tmp[i] = '\0';
            pc_mkdir_one(tmp);
            tmp[i] = saved;
        }
    }
    pc_mkdir_one(tmp);
}

void pc_mkdir_parent(const char *filepath)
{
    char tmp[1024];
    char *slash;

    if (!filepath)
        return;
    snprintf(tmp, sizeof(tmp), "%s", filepath);
    slash = strrchr(tmp, '/');
    {
        char *bs = strrchr(tmp, '\\');
        if (bs && (!slash || bs > slash))
            slash = bs;
    }
    if (slash) {
        *slash = '\0';
        pc_mkdir_p(tmp);
    }
}

void pc_sanitize_name(char *s)
{
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (!isalnum(c) && c != '-' && c != '_' && c != '.')
            *s = '_';
    }
}

void pc_strtolower(char *dst, size_t cap, const char *src)
{
    size_t i = 0;
    if (!cap)
        return;
    while (src && src[i] && i + 1 < cap) {
        dst[i] = (char)tolower((unsigned char)src[i]);
        i++;
    }
    dst[i] = '\0';
}

bool pc_ieq(const char *a, const char *b)
{
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return false;
        a++;
        b++;
    }
    return *a == *b;
}

u64 pc_fnv1a64(const void *data, size_t len)
{
    const u8 *p = (const u8 *)data;
    u64 h = 14695981039346656037ULL;
    size_t i;

    for (i = 0; i < len; i++) {
        h ^= (u64)p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

/* ------------------------------------------------------------------------- */
/* Quake II palette loader + BGR555 LUT                                       */
/* ------------------------------------------------------------------------- */
u8 pc_palette_match_rgb(const pc_palette *pal, u8 r, u8 g, u8 b)
{
    u32 best_i = 0;
    u32 best_d = 0xFFFFFFFFu;
    u32 i;

    for (i = 0; i < 255u; i++) {
        int dr = (int)r - (int)pal->rgb[i * 3 + 0];
        int dg = (int)g - (int)pal->rgb[i * 3 + 1];
        int db = (int)b - (int)pal->rgb[i * 3 + 2];
        u32 d = (u32)(dr * dr + dg * dg + db * db);
        if (d < best_d) {
            best_d = d;
            best_i = i;
            if (d == 0)
                break;
        }
    }
    return (u8)best_i;
}

static bool extract_pcx_palette(const u8 *buf, size_t sz, u8 out_rgb[768])
{
    if (sz < 769 || buf[0] != 0x0Au || buf[3] != 8u)
        return false;
    if (buf[sz - 769] != 0x0Cu)
        return false;
    memcpy(out_rgb, buf + (sz - 768), 768);
    return true;
}

static bool load_raw_palette(const char *path, u8 out_rgb[768])
{
    FILE *fp = fopen(path, "rb");
    u8 hdr[12];
    long fsz;

    if (!fp)
        return false;

    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return false;
    }
    fsz = ftell(fp);
    if (fsz < 12 || fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        return false;
    }

    if (fsz == 768) {
        bool ok = (fread(out_rgb, 1, 768, fp) == 768);
        fclose(fp);
        return ok;
    }

    if (fread(hdr, 1, 12, fp) != 12) {
        fclose(fp);
        return false;
    }

    if (memcmp(hdr, "PACK", 4) == 0) {
        u32 dir_ofs = rd_le32(hdr + 4);
        u32 dir_len = rd_le32(hdr + 8);
        u32 count = dir_len / 64u;
        u8 *dir = (u8 *)malloc(dir_len);
        u32 i;
        bool ok = false;

        if (!dir) {
            fclose(fp);
            return false;
        }
        if (fseek(fp, (long)dir_ofs, SEEK_SET) == 0 &&
            fread(dir, 1, dir_len, fp) == dir_len) {
            for (i = 0; i < count; i++) {
                const u8 *e = dir + (size_t)i * 64u;
                char name[57];
                size_t k;

                memcpy(name, e, 56);
                name[56] = '\0';
                for (k = 0; name[k]; k++) {
                    if (name[k] == '\\')
                        name[k] = '/';
                    else
                        name[k] = (char)tolower((unsigned char)name[k]);
                }
                if (strcmp(name, "pics/colormap.pcx") == 0) {
                    u32 pos = rd_le32(e + 56);
                    u32 len = rd_le32(e + 60);
                    u8 *pcx = (u8 *)malloc(len);
                    if (pcx) {
                        if (fseek(fp, (long)pos, SEEK_SET) == 0 &&
                            fread(pcx, 1, len, fp) == len)
                            ok = extract_pcx_palette(pcx, len, out_rgb);
                        free(pcx);
                    }
                    break;
                }
            }
        }
        free(dir);
        fclose(fp);
        return ok;
    }

    /* Otherwise assume standalone 8bpp PCX file. */
    {
        u8 *buf = (u8 *)malloc((size_t)fsz);
        bool ok = false;
        if (buf) {
            if (fseek(fp, 0, SEEK_SET) == 0 &&
                fread(buf, 1, (size_t)fsz, fp) == (size_t)fsz)
                ok = extract_pcx_palette(buf, (size_t)fsz, out_rgb);
            free(buf);
        }
        fclose(fp);
        return ok;
    }
}

bool pc_palette_load(pc_palette *out, const char *path)
{
    u32 c;

    if (!out || !path)
        return false;
    memset(out, 0, sizeof(*out));
    if (!load_raw_palette(path, out->rgb))
        return false;

    for (c = 0; c < 32768u; c++) {
        u8 r = pc_expand5((u16)(c));
        u8 g = pc_expand5((u16)(c >> 5));
        u8 b = pc_expand5((u16)(c >> 10));
        out->bgr555_lut[c] = pc_palette_match_rgb(out, r, g, b);
    }
    return true;
}

void pc_palette_map_clut(const pc_palette *pal, const u16 *clut, u32 count,
                         u8 *out_indices)
{
    u32 i;
    for (i = 0; i < count; i++)
        out_indices[i] = pc_palette_map_psx15(pal, clut[i]);
}

void pc_palette_map_clut_opaque(const pc_palette *pal, const u16 *clut,
                                u32 count, u8 *out_indices)
{
    u32 i;
    for (i = 0; i < count; i++)
        out_indices[i] = pc_palette_map_psx15_opaque(pal, clut[i]);
}

/* ------------------------------------------------------------------------- */
/* 8-bit RLE PCX writer                                                       */
/* ------------------------------------------------------------------------- */
bool pc_write_pcx8(const char *path, u32 w, u32 h, const u8 *px,
                   const u8 rgb_pal[768])
{
    u8 hdr[128];
    u32 bpl = w + (w & 1u);
    u8 *row_buf;
    u8 *rle_buf;
    FILE *fp;
    u32 y;
    const u8 marker = 0x0Cu;

    if (!path || !px || !rgb_pal || w == 0 || h == 0 || w > 65535u || h > 65535u)
        return false;

    pc_mkdir_parent(path);
    fp = fopen(path, "wb");
    if (!fp)
        return false;

    memset(hdr, 0, sizeof(hdr));
    hdr[0] = 0x0Au;
    hdr[1] = 5u;
    hdr[2] = 1u;
    hdr[3] = 8u;
    pc_put_le16(hdr + 4, 0);
    pc_put_le16(hdr + 6, 0);
    pc_put_le16(hdr + 8, (u16)(w - 1u));
    pc_put_le16(hdr + 10, (u16)(h - 1u));
    pc_put_le16(hdr + 12, 72);
    pc_put_le16(hdr + 14, 72);
    hdr[65] = 1u;
    pc_put_le16(hdr + 66, (u16)bpl);
    pc_put_le16(hdr + 68, 1);
    pc_put_le16(hdr + 70, (u16)w);
    pc_put_le16(hdr + 72, (u16)h);

    if (fwrite(hdr, 1, sizeof(hdr), fp) != sizeof(hdr)) {
        fclose(fp);
        return false;
    }

    row_buf = (u8 *)malloc(bpl);
    rle_buf = (u8 *)malloc((size_t)bpl * 2u);
    if (!row_buf || !rle_buf) {
        free(row_buf);
        free(rle_buf);
        fclose(fp);
        return false;
    }

    for (y = 0; y < h; y++) {
        u32 i = 0, o = 0;
        memcpy(row_buf, px + (size_t)y * w, w);
        if (w & 1u)
            row_buf[w] = row_buf[w - 1u];

        while (i < bpl) {
            u8 val = row_buf[i];
            u32 run = 1u;
            while (i + run < bpl && row_buf[i + run] == val && run < 63u)
                run++;
            if (run > 1u || val >= 0xC0u)
                rle_buf[o++] = (u8)(0xC0u | run);
            rle_buf[o++] = val;
            i += run;
        }
        if (fwrite(rle_buf, 1, o, fp) != o) {
            free(row_buf);
            free(rle_buf);
            fclose(fp);
            return false;
        }
    }

    free(row_buf);
    free(rle_buf);

    if (fwrite(&marker, 1, 1, fp) != 1 ||
        fwrite(rgb_pal, 1, 768, fp) != 768) {
        fclose(fp);
        return false;
    }
    return fclose(fp) == 0;
}

/* ------------------------------------------------------------------------- */
/* Quake II WAL writer (4 RGB-filtered mip levels)                            */
/* ------------------------------------------------------------------------- */
static void downsample_mip(const u8 *src, u32 sw, u32 sh, u8 *dst,
                           const pc_palette *pal)
{
    u32 dw = sw / 2u;
    u32 dh = sh / 2u;
    u32 x, y;

    for (y = 0; y < dh; y++) {
        for (x = 0; x < dw; x++) {
            u8 c[4];
            u32 r = 0, g = 0, b = 0, opaque = 0, k;

            c[0] = src[(y * 2u + 0u) * sw + (x * 2u + 0u)];
            c[1] = src[(y * 2u + 0u) * sw + (x * 2u + 1u)];
            c[2] = src[(y * 2u + 1u) * sw + (x * 2u + 0u)];
            c[3] = src[(y * 2u + 1u) * sw + (x * 2u + 1u)];

            for (k = 0; k < 4u; k++) {
                if (c[k] != PC_TRANSPARENT_INDEX) {
                    r += pal->rgb[c[k] * 3u + 0u];
                    g += pal->rgb[c[k] * 3u + 1u];
                    b += pal->rgb[c[k] * 3u + 2u];
                    opaque++;
                }
            }
            if (opaque < 2u) {
                dst[y * dw + x] = (u8)PC_TRANSPARENT_INDEX;
            } else {
                dst[y * dw + x] = pc_palette_match_rgb(
                    pal,
                    (u8)((r + opaque / 2u) / opaque),
                    (u8)((g + opaque / 2u) / opaque),
                    (u8)((b + opaque / 2u) / opaque));
            }
        }
    }
}

bool pc_write_wal(const char *path, const char *texname, u32 w, u32 h,
                  const u8 *px, const pc_palette *pal,
                  u32 flags, u32 contents, u32 value)
{
    u8 hdr[100];
    u8 *m1, *m2, *m3;
    u32 sz0, sz1, sz2, sz3;
    u32 o0, o1, o2, o3;
    FILE *fp;
    bool ok;

    if (!path || !texname || !px || !pal || w < 8u || h < 8u ||
        (w & 7u) != 0 || (h & 7u) != 0)
        return false;

    sz0 = w * h;
    sz1 = (w / 2u) * (h / 2u);
    sz2 = (w / 4u) * (h / 4u);
    sz3 = (w / 8u) * (h / 8u);

    m1 = (u8 *)malloc(sz1);
    m2 = (u8 *)malloc(sz2);
    m3 = (u8 *)malloc(sz3);
    if (!m1 || !m2 || !m3) {
        free(m1);
        free(m2);
        free(m3);
        return false;
    }

    downsample_mip(px, w, h, m1, pal);
    downsample_mip(m1, w / 2u, h / 2u, m2, pal);
    downsample_mip(m2, w / 4u, h / 4u, m3, pal);

    o0 = 100u;
    o1 = o0 + sz0;
    o2 = o1 + sz1;
    o3 = o2 + sz2;

    memset(hdr, 0, sizeof(hdr));
    snprintf((char *)hdr, 32, "%s", texname);
    pc_put_le32(hdr + 32, w);
    pc_put_le32(hdr + 36, h);
    pc_put_le32(hdr + 40, o0);
    pc_put_le32(hdr + 44, o1);
    pc_put_le32(hdr + 48, o2);
    pc_put_le32(hdr + 52, o3);
    /* animname[32] at +56..+87 left empty */
    pc_put_le32(hdr + 88, flags);
    pc_put_le32(hdr + 92, contents);
    pc_put_le32(hdr + 96, value);

    pc_mkdir_parent(path);
    fp = fopen(path, "wb");
    if (!fp) {
        free(m1);
        free(m2);
        free(m3);
        return false;
    }

    ok = (fwrite(hdr, 1, sizeof(hdr), fp) == sizeof(hdr) &&
          fwrite(px, 1, sz0, fp) == sz0 &&
          fwrite(m1, 1, sz1, fp) == sz1 &&
          fwrite(m2, 1, sz2, fp) == sz2 &&
          fwrite(m3, 1, sz3, fp) == sz3);

    free(m1);
    free(m2);
    free(m3);
    if (fclose(fp) != 0)
        ok = false;
    return ok;
}

/* ------------------------------------------------------------------------- */
/* 16-bit PCM WAV writer                                                      */
/* ------------------------------------------------------------------------- */
static void make_wav_header(u8 h[44], u32 samples, u16 channels, u32 rate)
{
    u32 data_bytes = samples * 2u;

    memcpy(h, "RIFF", 4);
    pc_put_le32(h + 4, 36u + data_bytes);
    memcpy(h + 8, "WAVEfmt ", 8);
    pc_put_le32(h + 16, 16u);
    pc_put_le16(h + 20, 1u);
    pc_put_le16(h + 22, channels);
    pc_put_le32(h + 24, rate);
    pc_put_le32(h + 28, rate * (u32)channels * 2u);
    pc_put_le16(h + 32, (u16)(channels * 2u));
    pc_put_le16(h + 34, 16u);
    memcpy(h + 36, "data", 4);
    pc_put_le32(h + 40, data_bytes);
}

bool pc_wav_open(pc_wav_stream *w, const char *path, u16 channels, u32 rate)
{
    u8 hdr[44];

    if (!w || !path)
        return false;
    pc_mkdir_parent(path);
    w->fp = fopen(path, "wb");
    if (!w->fp)
        return false;
    w->samples = 0;
    w->channels = channels;
    w->rate = rate;
    make_wav_header(hdr, 0, channels, rate);
    if (fwrite(hdr, 1, sizeof(hdr), w->fp) != sizeof(hdr)) {
        fclose(w->fp);
        w->fp = NULL;
        return false;
    }
    return true;
}

void pc_wav_write_samples(pc_wav_stream *w, const s16 *pcm, u32 count)
{
    u8 stage[4096];
    u32 done = 0;

    while (done < count) {
        u32 n = count - done;
        u32 i;
        if (n > (u32)(sizeof(stage) / 2u))
            n = (u32)(sizeof(stage) / 2u);
        for (i = 0; i < n; i++)
            pc_put_le16(stage + i * 2u, (u16)pcm[done + i]);
        fwrite(stage, 1, (size_t)n * 2u, w->fp);
        done += n;
    }
    w->samples += count;
}

void pc_wav_write_raw_le16(pc_wav_stream *w, const u8 *bytes, u32 byte_len)
{
    fwrite(bytes, 1, byte_len, w->fp);
    w->samples += byte_len / 2u;
}

bool pc_wav_close(pc_wav_stream *w)
{
    u8 hdr[44];
    bool ok = true;

    if (!w || !w->fp)
        return false;
    make_wav_header(hdr, w->samples, w->channels, w->rate);
    if (fseek(w->fp, 0, SEEK_SET) != 0 ||
        fwrite(hdr, 1, sizeof(hdr), w->fp) != sizeof(hdr))
        ok = false;
    if (fclose(w->fp) != 0)
        ok = false;
    w->fp = NULL;
    return ok;
}

bool pc_write_wav16(const char *path, const s16 *pcm, u32 sample_count,
                    u16 channels, u32 sample_rate)
{
    pc_wav_stream w;
    if (!pc_wav_open(&w, path, channels, sample_rate))
        return false;
    pc_wav_write_samples(&w, pcm, sample_count);
    return pc_wav_close(&w);
}
