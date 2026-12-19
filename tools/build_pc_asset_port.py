#!/usr/bin/env python3
"""Build a complete retail PC Quake II asset pack from a PSX Quake II disc.

Runs `q2psx-pcport` to convert textures (.wal), animated models (.md2 + .pcx),
HUD/font/screen pics (.pcx), sprites (.sp2), sounds (.wav), music (.wav),
cinematics (.cin), and Valve-220 map sources (.map), then compiles every retail
.map into IBSP v38 .bsp via ericw-tools (`qbsp -q2bsp` -> `vis`), bakes the
authentic PSX MapMod Gouraud vertex lighting directly into `LUMP_LIGHTING` via
`q2psx-pcport --what bake-light`, validates every output binary against retail
Quake II v3.20 limits, and writes `maps.lst`, `manifest/bsp_verify.csv`,
`README.txt`, and `q2psx/pak0..pak2.pak`.
"""
from __future__ import annotations

import argparse
import concurrent.futures
import csv
import os
import shutil
import struct
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

BASEQ2_GUESSES = [
    Path(r"C:\Program Files (x86)\Steam\steamapps\common\Quake 2\baseq2"),
    Path(r"C:\Program Files (x86)\Steam\steamapps\common\Quake II\baseq2"),
    Path(r"C:\Program Files (x86)\Steam\steamapps\common\Quake 2\rerelease\baseq2"),
    Path(r"C:\quake2\baseq2"),
    Path("/usr/share/games/quake2/baseq2"),
]

TOOL_DIRS = [
    Path(r"C:\_quake-env"),
]

# Retail Quake II v3.20 IBSP v38 hard limits (from qfiles.h)
Q2_BSP_LIMITS = {
    "models":      (13, 48, 1024),
    "planes":      (1,  20, 65536),
    "vertexes":    (2,  12, 65536),
    "nodes":       (4,  28, 65536),
    "texinfos":    (5,  76, 8192),
    "faces":       (6,  20, 65536),
    "leafs":       (8,  28, 65536),
    "leaffaces":   (9,   2, 65536),
    "leafbrushes": (10,  2, 65536),
    "edges":       (11,  4, 128000),
    "surfedges":   (12,  4, 256000),
    "brushes":     (14, 12, 8192),
    "brushsides":  (15,  4, 65536),
    "areas":       (17,  8, 256),
    "areaportals": (18,  8, 1024),
}


def find_pcport_exe() -> Path:
    candidates = [
        ROOT / "build-msvc" / "bin" / "Release" / "q2psx-pcport.exe",
        ROOT / "build-msvc" / "bin" / "RelWithDebInfo" / "q2psx-pcport.exe",
        ROOT / "build" / "bin" / "Release" / "q2psx-pcport.exe",
        ROOT / "build" / "bin" / "q2psx-pcport.exe",
        ROOT / "build" / "bin" / "q2psx-pcport",
    ]
    for p in candidates:
        if p.is_file():
            return p
    raise FileNotFoundError(
        "q2psx-pcport binary not found; build target `q2psx-pcport` first"
    )


def find_baseq2(explicit: str | None) -> Path:
    if explicit:
        p = Path(explicit)
        if p.is_file():
            return p.parent
        if p.is_dir():
            return p
    for p in BASEQ2_GUESSES:
        if (p / "pak0.pak").is_file():
            return p
    raise FileNotFoundError(
        "Retail Quake II baseq2/pak0.pak not found; pass --baseq2 <dir>"
    )


def find_bsp_tool(name: str) -> Path | None:
    hit = shutil.which(name)
    if hit:
        return Path(hit)
    for d in TOOL_DIRS:
        for ext in (".exe", ""):
            cand = d / f"{name}{ext}"
            if cand.is_file():
                return cand
    return None


def verify_bsp(bsp_path: Path) -> dict:
    data = bsp_path.read_bytes()
    ident, version = struct.unpack_from("<4si", data, 0)
    if ident != b"IBSP" or version != 38:
        raise ValueError(f"{bsp_path.name}: bad header {ident!r} v{version}")
    lumps = [struct.unpack_from("<ii", data, 8 + i * 8) for i in range(19)]
    info = {
        "name": bsp_path.stem,
        "bytes": len(data),
        "entdata": lumps[0][1],
        "visdata": lumps[3][1],
        "lightdata": lumps[7][1],
        "overflows": [],
    }
    for k, (idx, stride, limit) in Q2_BSP_LIMITS.items():
        cnt = lumps[idx][1] // stride
        info[k] = cnt
        if cnt > limit:
            info["overflows"].append(f"{k}={cnt}>{limit}")
    if info["entdata"] > 0x40000:
        info["overflows"].append(f"entdata={info['entdata']}>{0x40000}")
    if info["lightdata"] > 0x200000:
        info["overflows"].append(f"lightdata={info['lightdata']}>{0x200000}")
    if info["visdata"] <= 0:
        info["overflows"].append("visdata=0 (leaked?)")
    return info


def compile_one_map(
    map_path: Path,
    outdir: Path,
    baseq2: Path,
    qbsp: Path,
    vis: Path | None,
    light: Path | None,
    skip_light: bool,
) -> tuple[str, bool, float, dict | None, str]:
    t0 = time.monotonic()
    stem = map_path.stem
    bsp_path = outdir / "maps" / f"{stem}.bsp"
    bsp_path.parent.mkdir(parents=True, exist_ok=True)

    # 1. qbsp -q2bsp
    cmd_bsp = [
        str(qbsp), "-q2bsp", "-quiet", "-nolog",
        "-gamedir", str(outdir),
        "-basedir", str(baseq2),
        str(map_path), str(bsp_path),
    ]
    r = subprocess.run(cmd_bsp, capture_output=True, text=True)
    if r.returncode != 0 or not bsp_path.is_file():
        return stem, False, time.monotonic() - t0, None, f"qbsp failed ({r.returncode}): {r.stdout[-400:]} {r.stderr[-400:]}"

    # 2. vis
    if vis is not None:
        cmd_vis = [str(vis), "-quiet", "-nolog", str(bsp_path)]
        rv = subprocess.run(cmd_vis, capture_output=True, text=True)
        if rv.returncode != 0:
            return stem, False, time.monotonic() - t0, None, f"vis failed ({rv.returncode}): {rv.stdout[-400:]}"

    # 3. light (2x2 supersampled Embree raytraced shadows + colored PSX point/sun lights)
    if light is not None and not skip_light:
        cmd_lit = [
            str(light), "-quiet", "-nolog",
            "-threads", "2",
            "-extra",
            "-bounce", "0",
            "-gamedir", str(outdir),
            "-basedir", str(baseq2),
            str(bsp_path),
        ]
        rl = subprocess.run(cmd_lit, capture_output=True, text=True)
        if rl.returncode != 0:
            return stem, False, time.monotonic() - t0, None, f"light failed ({rl.returncode}): {rl.stdout[-400:]}"

    # Clean up transient compiler sidecars in maps/
    for suffix in (".prt", ".log", ".pts", ".texinfo.json"):
        sidecar = bsp_path.with_suffix(suffix)
        if sidecar.exists():
            try:
                sidecar.unlink()
            except OSError:
                pass
        # ericw-tools writes `<stem>.texinfo.json` next to `.bsp`
        sidecar2 = bsp_path.parent / f"{stem}{suffix}"
        if sidecar2.exists():
            try:
                sidecar2.unlink()
            except OSError:
                pass

    info = verify_bsp(bsp_path)
    dt = time.monotonic() - t0
    return stem, (len(info["overflows"]) == 0), dt, info, ""


def verify_all_assets(outdir: Path) -> dict:
    summary = {
        "wal": 0, "wal_bad": 0,
        "md2": 0, "md2_bad": 0, "md2_frames": 0, "md2_tris": 0,
        "pcx": 0, "pcx_bad": 0,
        "sp2": 0, "sp2_bad": 0,
        "wav_sound": 0, "wav_music": 0, "wav_bad": 0,
        "cin": 0, "cin_bad": 0,
        "bsp": 0, "bsp_bad": 0,
    }

    for p in (outdir / "textures").rglob("*.wal"):
        summary["wal"] += 1
        d = p.read_bytes()
        if len(d) < 100:
            summary["wal_bad"] += 1
            continue
        w, h, o0, o1, o2, o3 = struct.unpack_from("<6I", d, 32)
        expected = 100 + w * h + (w // 2) * (h // 2) + (w // 4) * (h // 4) + (w // 8) * (h // 8)
        if w < 16 or h < 16 or (w % 16) or (h % 16) or len(d) != expected or o0 != 100:
            summary["wal_bad"] += 1

    for sub in ("models", "players"):
        root = outdir / sub
        if not root.is_dir():
            continue
        for p in root.rglob("*.md2"):
            summary["md2"] += 1
            d = p.read_bytes()
            if len(d) < 68:
                summary["md2_bad"] += 1
                continue
            hdr = struct.unpack_from("<17i", d, 0)
            ident, ver, sw, sh, fsz, nsk, nxyz, nst, ntri, ngl, nfr = hdr[:11]
            ofs_end = hdr[16]
            if (ident != 0x32504449 or ver != 8 or ofs_end != len(d) or
                    nxyz > 2048 or ntri > 4096 or nfr > 512 or nsk > 32 or nfr < 1):
                summary["md2_bad"] += 1
            else:
                summary["md2_frames"] += nfr
                summary["md2_tris"] += ntri
                # Verify every referenced skin PCX exists and matches (sw, sh).
                ofs_skins = hdr[11]
                for si in range(nsk):
                    raw_s = d[ofs_skins + si * 64 : ofs_skins + (si + 1) * 64]
                    srel = raw_s.split(b"\0", 1)[0].decode("ascii", errors="ignore")
                    sp = outdir / srel
                    if not sp.is_file():
                        summary["md2_bad"] += 1
                        break
                    sd = sp.read_bytes()
                    xmin, ymin, xmax, ymax = struct.unpack_from("<4H", sd, 4)
                    if (xmax - xmin + 1) != sw or (ymax - ymin + 1) != sh:
                        summary["md2_bad"] += 1
                        break

    for p in outdir.rglob("*.pcx"):
        summary["pcx"] += 1
        d = p.read_bytes()
        if len(d) < 128 + 769 or d[0] != 0x0A or d[1] != 5 or d[3] != 8 or d[-769] != 0x0C:
            summary["pcx_bad"] += 1

    if (outdir / "sprites").is_dir():
        for p in (outdir / "sprites").rglob("*.sp2"):
            summary["sp2"] += 1
            d = p.read_bytes()
            if len(d) < 12:
                summary["sp2_bad"] += 1
                continue
            ident, ver, nf = struct.unpack_from("<4sii", d, 0)
            if ident != b"IDS2" or ver != 2 or len(d) != 12 + nf * 80:
                summary["sp2_bad"] += 1

    for folder, key in (("sound", "wav_sound"), ("music", "wav_music")):
        root = outdir / folder
        if not root.is_dir():
            continue
        for p in root.rglob("*.wav"):
            summary[key] += 1
            with p.open("rb") as f:
                h = f.read(44)
            if len(h) < 44 or h[:4] != b"RIFF" or h[8:12] != b"WAVE":
                summary["wav_bad"] += 1

    if (outdir / "video").is_dir():
        for p in (outdir / "video").glob("*.cin"):
            summary["cin"] += 1
            if not verify_cin_file(p):
                summary["cin_bad"] += 1

    if (outdir / "maps").is_dir():
        for p in (outdir / "maps").glob("*.bsp"):
            summary["bsp"] += 1
            try:
                info = verify_bsp(p)
                if info["overflows"]:
                    summary["bsp_bad"] += 1
            except Exception:
                summary["bsp_bad"] += 1

    return summary


def verify_cin_file(path: Path) -> bool:
    """Decode frame 0 and check EOF sentinel of a retail Quake II .cin file."""
    with path.open("rb") as f:
        hdr = f.read(20)
        if len(hdr) != 20:
            return False
        w, h, srate, swidth, schans = struct.unpack("<5i", hdr)
        if w <= 0 or h <= 0 or srate != 22050 or swidth != 2 or schans != 2:
            return False
        huff = f.read(65536)
        if len(huff) != 65536:
            return False
        # Build trees identically to cl_cin.c Huff1TableInit
        hnodes = []
        numhnodes = []
        for prev in range(256):
            counts = list(huff[prev * 256:(prev + 1) * 256]) + [0] * 256
            used = [False] * 512
            nodes = [[-1, -1] for _ in range(512)]
            n = 256
            while n < 511:
                best, a = 99999999, -1
                for i in range(n):
                    if not used[i] and counts[i] and counts[i] < best:
                        best, a = counts[i], i
                if a == -1:
                    break
                used[a] = True
                best, b = 99999999, -1
                for i in range(n):
                    if not used[i] and counts[i] and counts[i] < best:
                        best, b = counts[i], i
                if b == -1:
                    break
                used[b] = True
                nodes[n][0] = a
                nodes[n][1] = b
                counts[n] = counts[a] + counts[b]
                n += 1
            hnodes.append(nodes)
            numhnodes.append(n)
        # Walk all frames verifying structure, and full-decode frame 0 & 10
        fi = 0
        while True:
            raw_cmd = f.read(4)
            if len(raw_cmd) < 4:
                return False
            cmd = struct.unpack("<i", raw_cmd)[0]
            if cmd == 2:
                return fi > 0
            if cmd == 1:
                if len(f.read(768)) != 768:
                    return False
            elif cmd != 0:
                return False
            clen = struct.unpack("<i", f.read(4))[0]
            cdata = f.read(clen)
            if len(cdata) != clen or clen < 4:
                return False
            outlen = struct.unpack("<i", cdata[:4])[0]
            if outlen != w * h:
                return False
            if fi in (0, 10):
                prev = 0
                bitpos = 0
                inpos = 0
                curbyte = 0
                inp = cdata[4:]
                nodenum = numhnodes[0] - 1
                idx = 0
                while idx < outlen:
                    if nodenum < 256:
                        idx += 1
                        prev = nodenum
                        nodenum = numhnodes[prev] - 1
                        continue
                    if (bitpos & 7) == 0:
                        if inpos >= len(inp):
                            return False
                        curbyte = inp[inpos]
                        inpos += 1
                    bit = (curbyte >> (bitpos & 7)) & 1
                    bitpos += 1
                    nodenum = hnodes[prev][nodenum][bit]
            abytes = (((fi + 1) * srate // 14) - (fi * srate // 14)) * swidth * schans
            if len(f.read(abytes)) != abytes:
                return False
            fi += 1


def write_readme(outdir: Path, disc_path: Path, baseq2: Path, summary: dict,
                 bsp_rows: list[dict]) -> None:
    lines = [
        "Quake II PSX -> Retail PC Quake II Asset Pack",
        "=============================================",
        "",
        f"Generated from : {disc_path.name}",
        f"Palette source : {baseq2 / 'pak0.pak'}",
        "Produced by    : tools/q2psx-pcport + tools/build_pc_asset_port.py",
        "",
        "Directory layout (standard retail Quake II mod / baseq2 structure)",
        "------------------------------------------------------------------",
        f"  textures/<map>/*.wal      {summary['wal']:5d}  4-mip Quake II WAL textures (8bpp Q2 palette)",
        f"  models/.../tris.md2       {summary['md2']:5d}  IDP2 v8 animated models ({summary['md2_frames']} frames, {summary['md2_tris']} tris)",
        "  players/<name>/tris.md2          player models + 4 team skins + 32x32 _i.pcx icons",
        f"  pics/*.pcx, pics/psx/     {summary['pcx']:5d}  all 8bpp RLE PCX files (conchars, HUD, skins, screens)",
        f"  sprites/*.sp2             {summary['sp2']:5d}  IDS2 v2 sprites + PCX frames",
        f"  sound/.../*.wav           {summary['wav_sound']:5d}  deduplicated 16-bit mono PCM SFX (prefers 22050 Hz)",
        f"  music/*.wav               {summary['wav_music']:5d}  44100 Hz 16-bit stereo CD-XA & CD-DA soundtrack",
        f"  video/*.cin               {summary['cin']:5d}  320x240 14 fps Huffman + 22050 Hz stereo cinematics",
        f"  maps/*.bsp                {summary['bsp']:5d}  compiled retail IBSP v38 maps (qbsp + vis + PSX Gouraud lightmaps)",
        "  maps/src/*.map                   Valve 220 map sources (plus maps/src/combined/ for split levels)",
        "  maps.lst                         map rotation list for Quake II",
        "  manifest/*.csv                   full PSX -> PC asset provenance tables",
        "  q2psx/pak0.pak..pak2.pak         ready-to-drop retail PACK archives (core, video, music)",
        "",
        "How to load in retail PC Quake II (v3.20 / fnTech2 / Q2Pro / Yamagi)",
        "--------------------------------------------------------------------",
        "1. Copy or junction `q2psx/` into `<Quake2>/q2psx/` (next to `baseq2/`).",
        "2. Launch retail Quake II:  quake2.exe +set game q2psx",
        "   Or launch fnTech2:       fntech2.exe +set com_gameProfile q2 +set game q2psx",
        "3. Open the console (~) and try:",
        "     map base0          (or base1_z0, matrix1, thevat, tims, lab_z0, waste4, ...)",
        "     map ntro.cin       (or map end.cin, map rogue.cin)",
        "",
        "Notes on retail compatibility",
        "-----------------------------",
        "- All .wal textures are multiples of 16 with 4 RGB-filtered mip levels in",
        "  Quake II's 256-colour palette (index 255 preserved for PSX transparency).",
        "- All .md2 models use IDP2 v8 with CW triangle winding, Quake II anorms,",
        "  OpenGL glcmds strips, repacked per-model .pcx skin atlases, Block C/D",
        "  animations at 10 Hz (<= 512 frames), and baked vmtables view-weapon clips.",
        "- All .cin films are 320x240 letterboxed (preserving 4:3 framing), 14 fps,",
        "  22050 Hz 16-bit stereo PCM, per-frame luminance-sorted 256-colour palettes,",
        "  and Quake II conditional Huffman coding.",
        "- Lightmaps are baked directly from PlayStation MapMod's offline Gouraud",
        "  vertex RGB tables (matching the console's 0..255 -> 0..2x lighting scale,",
        "  so fnTech2 default `gl_modulate 2` and retail `ref_gl` with `gl_modulate 2`",
        "  reproduce the PSX lighting, colour gradients, and entity tinting).",
        "- Maps exceeding retail quake2.exe's 8192 brush / 65536 brushside limits are",
        "  automatically split into retail-compliant per-zone .bsp maps (`<map>_z0`..)",
        "  while preserving the full merged `.map` under `maps/src/combined/`.",
        "",
        f"Verification summary (0 bad expected across all categories)",
        "-----------------------------------------------------------",
        f"  WAL bad : {summary['wal_bad']}",
        f"  MD2 bad : {summary['md2_bad']}",
        f"  PCX bad : {summary['pcx_bad']}",
        f"  SP2 bad : {summary['sp2_bad']}",
        f"  WAV bad : {summary['wav_bad']}",
        f"  CIN bad : {summary['cin_bad']}",
        f"  BSP bad : {summary['bsp_bad']}",
        "",
        f"Compiled BSP maps ({len(bsp_rows)} total)",
        "-----------------------------------------------------------",
        f"  {'map':14s} {'brushes':>7s} {'sides':>7s} {'faces':>7s} {'planes':>7s} {'models':>6s} {'lightKB':>8s}",
    ]
    for r in sorted(bsp_rows, key=lambda x: x["name"]):
        lines.append(
            f"  {r['name']:14s} {r['brushes']:7d} {r['brushsides']:7d} "
            f"{r['faces']:7d} {r['planes']:7d} {r['models']:6d} {r['lightdata']//1024:7d}K"
        )
    (outdir / "README.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")


MAX_FILES_IN_PACK = 4096
MAX_PAK_NAME = 55
MAX_PAK_BYTES = 0x7FFFFFF0  # stay safely inside signed 32-bit offsets


def write_pak(pak_path: Path, entries: list[tuple[str, Path]]) -> dict:
    """Write a retail Quake II PACK archive and verify all v3.20 constraints."""
    if not entries:
        raise ValueError(f"{pak_path.name}: no entries to pack")
    if len(entries) > MAX_FILES_IN_PACK:
        raise ValueError(f"{pak_path.name}: {len(entries)} files > {MAX_FILES_IN_PACK} limit")

    pak_path.parent.mkdir(parents=True, exist_ok=True)
    dir_entries: list[tuple[bytes, int, int]] = []
    with pak_path.open("wb") as fp:
        fp.write(b"\x00" * 12)  # placeholder header
        for rel, src in entries:
            rel_low = rel.replace("\\", "/").lower()
            name_bytes = rel_low.encode("ascii")
            if len(name_bytes) > MAX_PAK_NAME:
                raise ValueError(f"{pak_path.name}: path too long ({len(name_bytes)} > {MAX_PAK_NAME}): {rel_low}")
            pos = fp.tell()
            data = src.read_bytes()
            fp.write(data)
            end = fp.tell()
            if end > MAX_PAK_BYTES:
                raise ValueError(f"{pak_path.name}: exceeds 2 GiB signed PAK limit")
            dir_entries.append((name_bytes.ljust(56, b"\x00"), pos, len(data)))

        dir_ofs = fp.tell()
        for name56, pos, length in dir_entries:
            fp.write(struct.pack("<56sii", name56, pos, length))
        dir_len = fp.tell() - dir_ofs
        total_size = fp.tell()
        if total_size > MAX_PAK_BYTES:
            raise ValueError(f"{pak_path.name}: exceeds 2 GiB signed PAK limit")
        fp.seek(0)
        fp.write(struct.pack("<4sii", b"PACK", dir_ofs, dir_len))

    return {
        "name": pak_path.name,
        "files": len(dir_entries),
        "bytes": total_size,
    }


def verify_pak(pak_path: Path) -> tuple[int, int]:
    """Validate PACK header, directory bounds, entry names, and v3.20 limits."""
    fsize = pak_path.stat().st_size
    if fsize < 12 or fsize > MAX_PAK_BYTES:
        raise ValueError(f"{pak_path.name}: invalid size {fsize}")
    with pak_path.open("rb") as fp:
        ident, dir_ofs, dir_len = struct.unpack("<4sii", fp.read(12))
        if ident != b"PACK" or dir_len <= 0 or (dir_len % 64) != 0:
            raise ValueError(f"{pak_path.name}: bad PACK header")
        if dir_ofs < 12 or dir_ofs + dir_len > fsize:
            raise ValueError(f"{pak_path.name}: directory out of bounds")
        nfiles = dir_len // 64
        if nfiles > MAX_FILES_IN_PACK:
            raise ValueError(f"{pak_path.name}: {nfiles} > MAX_FILES_IN_PACK")
        fp.seek(dir_ofs)
        raw_dir = fp.read(dir_len)
        for i in range(nfiles):
            name56, pos, length = struct.unpack_from("<56sii", raw_dir, i * 64)
            if 0 not in name56:
                raise ValueError(f"{pak_path.name}: non-NUL-terminated entry {i}")
            if pos < 12 or length < 0 or pos + length > dir_ofs:
                raise ValueError(f"{pak_path.name}: entry {i} out of bounds")
    return nfiles, fsize


def package_mod(outdir: Path, mod_name: str = "q2psx") -> list[dict]:
    """Package runtime assets into retail Quake II pak0/pak1/pak2 archives."""
    pkg_dir = outdir / mod_name
    pkg_dir.mkdir(parents=True, exist_ok=True)

    core_entries: list[tuple[str, Path]] = []
    cin_entries: list[tuple[str, Path]] = []
    music_entries: list[tuple[str, Path]] = []

    core_roots = ("textures", "models", "players", "pics", "sprites", "sound")
    for sub in core_roots:
        root = outdir / sub
        if not root.is_dir():
            continue
        for p in sorted(root.rglob("*")):
            if p.is_file():
                core_entries.append((p.relative_to(outdir).as_posix(), p))

    maps_dir = outdir / "maps"
    if maps_dir.is_dir():
        for p in sorted(maps_dir.glob("*.bsp")):
            core_entries.append((p.relative_to(outdir).as_posix(), p))

    maps_lst = outdir / "maps.lst"
    if maps_lst.is_file():
        core_entries.append(("maps.lst", maps_lst))
        shutil.copy2(maps_lst, pkg_dir / "maps.lst")

    vid_dir = outdir / "video"
    if vid_dir.is_dir():
        for p in sorted(vid_dir.glob("*.cin")):
            cin_entries.append((p.relative_to(outdir).as_posix(), p))

    mus_dir = outdir / "music"
    if mus_dir.is_dir():
        for p in sorted(mus_dir.rglob("*")):
            if p.is_file():
                music_entries.append((p.relative_to(outdir).as_posix(), p))

    results: list[dict] = []
    pak_idx = 0
    for entries, label in (
        (core_entries, "core assets + maps"),
        (cin_entries, "cinematics"),
        (music_entries, "music"),
    ):
        if not entries:
            continue
        pak_path = pkg_dir / f"pak{pak_idx}.pak"
        info = write_pak(pak_path, entries)
        nfiles, fsize = verify_pak(pak_path)
        info["label"] = label
        results.append(info)
        print(f"  {pak_path.name:10s} OK  {nfiles:4d} files  {fsize / (1024 * 1024):6.1f} MB  ({label})",
              flush=True)
        pak_idx += 1

    readme = outdir / "README.txt"
    if readme.is_file():
        shutil.copy2(readme, pkg_dir / "README.txt")

    return results


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--disc", default=str(ROOT / ".install" / "disc" / "game.cue"))
    ap.add_argument("--out", default=str(ROOT / "pc-asset-port"))
    ap.add_argument("--baseq2", default=None, help="Path to retail Quake II baseq2 directory")
    ap.add_argument("--what", default="all", help="Subset passed to q2psx-pcport")
    ap.add_argument("--map", default=None, help="Convert/compile only one map")
    ap.add_argument("--skip-export", action="store_true", help="Skip q2psx-pcport, only compile maps & verify")
    ap.add_argument("--skip-bsp", action="store_true", help="Skip BSP compilation")
    ap.add_argument("--skip-light", action="store_true", help="Skip lightmap baking pass")
    ap.add_argument("--q2-light", action="store_true",
                    help="Use ericw-tools light.exe instead of authentic PSX MapMod Gouraud lightmaps")
    ap.add_argument("--light-scale", type=float, default=1.0,
                    help="Scale multiplier for PSX Gouraud -> BSP lightmap baking (default: 1.0)")
    ap.add_argument("--no-package", action="store_true", help="Skip building pak0/pak1/pak2.pak mod archives")
    ap.add_argument("--mod-name", default="q2psx", help="Packaged mod subfolder name under --out (default: q2psx)")
    ap.add_argument("--jobs", type=int, default=max(1, min(6, (os.cpu_count() or 4) // 2)),
                    help="Parallel BSP compile workers")
    args = ap.parse_args()

    disc_path = Path(args.disc).resolve()
    outdir = Path(args.out).resolve()
    baseq2 = find_baseq2(args.baseq2)
    pal_pak = baseq2 / "pak0.pak"

    if not args.skip_export:
        exe = find_pcport_exe()
        cmd = [
            str(exe), str(disc_path), str(outdir),
            "--palette", str(pal_pak),
            "--what", args.what,
        ]
        if args.map:
            cmd += ["--map", args.map]
        print(f"=== Running {exe.name} ===", flush=True)
        r = subprocess.run(cmd)
        if r.returncode != 0:
            return r.returncode

    bsp_rows: list[dict] = []
    if not args.skip_bsp and (args.what == "all" or "maps" in args.what):
        qbsp = find_bsp_tool("qbsp")
        vis = find_bsp_tool("vis")
        light = find_bsp_tool("light")
        if not qbsp:
            print("WARNING: ericw-tools qbsp not found; skipping BSP compilation", file=sys.stderr)
        else:
            src_dir = outdir / "maps" / "src"
            map_files = sorted(src_dir.glob("*.map"))
            if args.map:
                low = args.map.lower()
                map_files = [p for p in map_files if p.stem == low or p.stem.startswith(low + "_z")]

            print(f"=== Compiling {len(map_files)} maps to IBSP v38 ({args.jobs} workers) ===", flush=True)
            failures = 0
            use_ericw_light = args.q2_light and not args.skip_light
            with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as ex:
                futs = {
                    ex.submit(compile_one_map, mp, outdir, baseq2, qbsp, vis, light, not use_ericw_light): mp
                    for mp in map_files
                }
                for done_i, fut in enumerate(concurrent.futures.as_completed(futs), 1):
                    stem, ok, dt, info, err = fut.result()
                    if ok and info:
                        bsp_rows.append(info)
                        print(
                            f"  [{done_i:2d}/{len(map_files)}] {stem:12s} OK  "
                            f"{info['brushes']:4d} br  {info['brushsides']:5d} bs  "
                            f"{info['faces']:5d} fc  {info['lightdata']//1024:4d}KB lm  ({dt:.1f}s)",
                            flush=True,
                        )
                    else:
                        failures += 1
                        ov = info["overflows"] if info else [err]
                        print(f"  [{done_i:2d}/{len(map_files)}] {stem:12s} FAIL ({dt:.1f}s): {ov}",
                              file=sys.stderr, flush=True)

            # Bake authentic PSX MapMod Gouraud lighting directly into LUMP_LIGHTING
            if not args.skip_light and not args.q2_light:
                exe = find_pcport_exe()
                cmd_bake = [
                    str(exe), str(disc_path), str(outdir),
                    "--what", "bake-light",
                    "--light-scale", f"{args.light_scale:.4f}",
                ]
                if args.map:
                    cmd_bake += ["--map", args.map]
                print(f"=== Baking PSX MapMod Gouraud lightmaps ({exe.name}) ===", flush=True)
                rb = subprocess.run(cmd_bake)
                if rb.returncode != 0:
                    return rb.returncode
                # Refresh verified BSP stats after lighting bake
                refreshed: list[dict] = []
                for row in bsp_rows:
                    bp = outdir / "maps" / f"{row['name']}.bsp"
                    if bp.is_file():
                        info = verify_bsp(bp)
                        refreshed.append(info)
                        if info["overflows"]:
                            failures += 1
                            print(f"  POST-BAKE OVERFLOW {row['name']}: {info['overflows']}",
                                  file=sys.stderr, flush=True)
                bsp_rows = refreshed

            # Write bsp_verify.csv and update maps.lst with every compiled BSP
            man_dir = outdir / "manifest"
            man_dir.mkdir(parents=True, exist_ok=True)
            with (man_dir / "bsp_verify.csv").open("w", newline="", encoding="utf-8") as f:
                w = csv.writer(f)
                w.writerow(["map", "bytes", "models", "planes", "vertexes", "nodes",
                            "texinfos", "faces", "leafs", "brushes", "brushsides",
                            "lightdata", "visdata", "entdata", "overflows"])
                for r in sorted(bsp_rows, key=lambda x: x["name"]):
                    w.writerow([
                        r["name"], r["bytes"], r["models"], r["planes"], r["vertexes"],
                        r["nodes"], r["texinfos"], r["faces"], r["leafs"], r["brushes"],
                        r["brushsides"], r["lightdata"], r["visdata"], r["entdata"],
                        ";".join(r["overflows"]),
                    ])

            # Rewrite maps.lst from manifest/maps.csv matching actual compiled BSPs
            display_by_stem = {}
            maps_csv = man_dir / "maps.csv"
            if maps_csv.is_file():
                with maps_csv.open("r", encoding="utf-8") as f:
                    for row in csv.DictReader(f):
                        display_by_stem[row["map"]] = row["display"]
            compiled_bsps = sorted((outdir / "maps").glob("*.bsp"))
            with (outdir / "maps.lst").open("w", encoding="utf-8") as f:
                for bsp in compiled_bsps:
                    disp = display_by_stem.get(bsp.stem, bsp.stem)
                    f.write(f'{bsp.stem} "{disp}"\n')

            if failures:
                print(f"\nWARNING: {failures} map(s) failed or exceeded retail limits!", file=sys.stderr)

    print("\n=== Verifying all generated retail Quake II assets ===", flush=True)
    summary = verify_all_assets(outdir)
    if not bsp_rows and (outdir / "maps").is_dir():
        for bp in sorted((outdir / "maps").glob("*.bsp")):
            try:
                bsp_rows.append(verify_bsp(bp))
            except Exception:
                pass
    write_readme(outdir, disc_path, baseq2, summary, bsp_rows)

    for k, v in summary.items():
        print(f"  {k:14s}: {v}")
    bad_total = (summary["wal_bad"] + summary["md2_bad"] + summary["pcx_bad"] +
                 summary["sp2_bad"] + summary["wav_bad"] + summary["cin_bad"] +
                 summary["bsp_bad"])
    if bad_total > 0:
        print(f"\nFAILED: {bad_total} invalid asset(s) detected!", file=sys.stderr)
        return 1
    print("\nALL RETAIL ASSETS VERIFIED OK!")

    if not args.no_package:
        print(f"\n=== Packaging retail Quake II mod ({outdir / args.mod_name}) ===", flush=True)
        package_mod(outdir, args.mod_name)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
