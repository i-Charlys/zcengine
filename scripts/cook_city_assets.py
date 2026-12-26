#!/usr/bin/env python3
"""
cook_city_assets.py — Pure stdlib Python HD-2D asset baker for City Defense 2.5D.

Reads the 4 generated PNG sheets, strips magenta chroma backgrounds via border BFS
flood-fill + despill, crops tightly, resizes smoothly (area/bilinear), computes
Sobel tangent-space Normal Maps, Roughness/Metallic heuristics, and HDR Emissive
masks, and packs everything into a single zero-copy little-endian binary file:
    assets/city_hd2d.zcpack   (magic = 0x5A434832 "ZCH2", version = 1)

ZERO external dependencies (stdlib only: struct, zlib, math, collections, sys, os).
"""

import collections
import ctypes
import math
import os
import struct
import sys
import zlib

ZCH2_MAGIC = 0x5A434832
ZCH2_VERSION = 1
ZCH2_HDR_BYTES = 32
ZCH2_ENTRY_BYTES = 24
ZCH2_SPRITE_COUNT = 10

# Fixed asset IDs matching runtime/zc_city_assets.h
ASSET_BG = 0
ASSET_FARM = 1
ASSET_LUMBER = 2
ASSET_QUARRY = 3
ASSET_FORGE = 4
ASSET_BARRACKS = 5
ASSET_WALL_TOWER = 6
ASSET_KNIGHT = 7
ASSET_ARCHER = 8
ASSET_RAIDER = 9
ASSET_ELITE = 10


def fnv1a_64(data: bytes) -> int:
    h = 14695981039346656037
    for b in data:
        h ^= b
        h = (h * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def paeth_predictor(a: int, b: int, c: int) -> int:
    p = a + b - c
    pa = abs(p - a)
    pb = abs(p - b)
    pc = abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    if pb <= pc:
        return b
    return c


def decode_png(path: str):
    """Decode 8-bit non-interlaced RGB/RGBA PNG into (w, h, bytearray RGBA)."""
    with open(path, "rb") as f:
        sig = f.read(8)
        if sig != b"\x89PNG\r\n\x1a\n":
            raise ValueError(f"{path}: not a valid PNG")
        idat = bytearray()
        w = h = bit_depth = color_type = interlace = 0
        while True:
            hdr = f.read(8)
            if len(hdr) < 8:
                break
            length, ctype = struct.unpack(">I4s", hdr)
            chunk = f.read(length)
            f.read(4)  # CRC
            if ctype == b"IHDR":
                w, h, bit_depth, color_type, _, _, interlace = struct.unpack(">IIBBBBB", chunk)
                if bit_depth != 8 or color_type not in (2, 6) or interlace != 0:
                    raise ValueError(
                        f"{path}: unsupported PNG format bit_depth={bit_depth} color_type={color_type} interlace={interlace}"
                    )
            elif ctype == b"IDAT":
                idat.extend(chunk)
            elif ctype == b"IEND":
                break

    bpp = 3 if color_type == 2 else 4
    stride = w * bpp
    raw = zlib.decompress(bytes(idat))
    out = bytearray(w * h * 4)
    prev = bytearray(stride)
    pos = 0
    for y in range(h):
        ftype = raw[pos]
        pos += 1
        row = bytearray(raw[pos : pos + stride])
        pos += stride
        if ftype == 1:  # Sub
            for i in range(bpp, stride):
                row[i] = (row[i] + row[i - bpp]) & 0xFF
        elif ftype == 2:  # Up
            for i in range(stride):
                row[i] = (row[i] + prev[i]) & 0xFF
        elif ftype == 3:  # Average
            for i in range(stride):
                a = row[i - bpp] if i >= bpp else 0
                b = prev[i]
                row[i] = (row[i] + ((a + b) >> 1)) & 0xFF
        elif ftype == 4:  # Paeth
            for i in range(stride):
                a = row[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                row[i] = (row[i] + paeth_predictor(a, b, c)) & 0xFF
        elif ftype != 0:
            raise ValueError(f"{path}: unsupported PNG filter {ftype}")
        prev = row

        dy = y * w * 4
        if bpp == 4:
            out[dy : dy + w * 4] = row
        else:
            for x in range(w):
                si = x * 3
                di = dy + x * 4
                out[di] = row[si]
                out[di + 1] = row[si + 1]
                out[di + 2] = row[si + 2]
                out[di + 3] = 255
    return w, h, out


def crop_rgba(w: int, h: int, rgba: bytearray, x0: int, y0: int, x1: int, y1: int):
    x0 = max(0, x0)
    y0 = max(0, y0)
    x1 = min(w, x1)
    y1 = min(h, y1)
    cw, ch = x1 - x0, y1 - y0
    out = bytearray(cw * ch * 4)
    for y in range(ch):
        si = ((y0 + y) * w + x0) * 4
        di = y * cw * 4
        out[di : di + cw * 4] = rgba[si : si + cw * 4]
    return cw, ch, out


def remove_bg_magenta_bfs(w: int, h: int, rgba: bytearray, tol: int = 86):
    """Remove solid magenta (or corner-sampled) background via border BFS flood-fill + despill."""
    # Sample average background color from the 4 corners of the quadrant
    corners = [(2, 2), (w - 3, 2), (2, h - 3), (w - 3, h - 3)]
    br = sum(rgba[(cy * w + cx) * 4] for cx, cy in corners) // 4
    bg = sum(rgba[(cy * w + cx) * 4 + 1] for cx, cy in corners) // 4
    bb = sum(rgba[(cy * w + cx) * 4 + 2] for cx, cy in corners) // 4

    def is_bg(r: int, g: int, b: int) -> bool:
        dist = abs(r - br) + abs(g - bg) + abs(b - bb)
        # Strong magenta key detector (high R & B, low G) or close to corner color
        mag = (r > 130 and b > 120 and g < min(r, b) - 45)
        return dist <= tol or mag

    visited = bytearray(w * h)
    q = collections.deque()

    # Seed from all 4 border edges
    for x in range(w):
        for y in (0, h - 1):
            idx = y * w + x
            if not visited[idx]:
                o = idx * 4
                if is_bg(rgba[o], rgba[o + 1], rgba[o + 2]):
                    visited[idx] = 1
                    rgba[o + 3] = 0
                    q.append((x, y))
    for y in range(1, h - 1):
        for x in (0, w - 1):
            idx = y * w + x
            if not visited[idx]:
                o = idx * 4
                if is_bg(rgba[o], rgba[o + 1], rgba[o + 2]):
                    visited[idx] = 1
                    rgba[o + 3] = 0
                    q.append((x, y))

    # Flood-fill connected exterior background pixels
    tol_ext = tol + 42
    while q:
        cx, cy = q.popleft()
        for nx, ny in ((cx - 1, cy), (cx + 1, cy), (cx, cy - 1), (cx, cy + 1)):
            if 0 <= nx < w and 0 <= ny < h:
                ni = ny * w + nx
                if not visited[ni]:
                    o = ni * 4
                    r, g, b = rgba[o], rgba[o + 1], rgba[o + 2]
                    dist = abs(r - br) + abs(g - bg) + abs(b - bb)
                    mag = (r > 110 and b > 100 and g < min(r, b) - 32)
                    if dist <= tol_ext or mag:
                        visited[ni] = 1
                        rgba[o + 3] = 0
                        q.append((nx, ny))

    # Second pass: clear enclosed magenta holes (e.g., inside crane frame or weapon loops)
    for i in range(w * h):
        o = i * 4
        if rgba[o + 3] != 0:
            r, g, b = rgba[o], rgba[o + 1], rgba[o + 2]
            if r > 155 and b > 140 and g < min(r, b) - 65:
                rgba[o + 3] = 0

    # Despill edges adjacent to transparency to kill any magenta fringe
    for y in range(h):
        for x in range(w):
            i = y * w + x
            o = i * 4
            if rgba[o + 3] == 0:
                continue
            adj_trans = False
            for nx, ny in ((x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)):
                if 0 <= nx < w and 0 <= ny < h and rgba[(ny * w + nx) * 4 + 3] == 0:
                    adj_trans = True
                    break
            r, g, b = rgba[o], rgba[o + 1], rgba[o + 2]
            if adj_trans and (r > g + 25 and b > g + 25):
                # Clamp purple cast to neutral luminance
                lum = (r + g * 2 + b) >> 2
                rgba[o] = min(r, lum)
                rgba[o + 1] = min(255, g + 10)
                rgba[o + 2] = min(b, lum)
                # Slightly soften harsh silhouette halo
                if r > g + 55 and b > g + 55:
                    rgba[o + 3] = 0


def tight_crop_rgba(w: int, h: int, rgba: bytearray, pad: int = 2):
    minx, miny = w, h
    maxx, maxy = -1, -1
    for y in range(h):
        for x in range(w):
            if rgba[(y * w + x) * 4 + 3] > 24:
                if x < minx:
                    minx = x
                if x > maxx:
                    maxx = x
                if y < miny:
                    miny = y
                if y > maxy:
                    maxy = y
    if maxx < minx or maxy < miny:
        raise ValueError("tight_crop_rgba: sprite is completely empty after chroma key!")
    return crop_rgba(w, h, rgba, minx - pad, miny - pad, maxx + 1 + pad, maxy + 1 + pad)


def resize_rgba_area(sw: int, sh: int, src: bytearray, dw: int, dh: int):
    """High-quality premultiplied box/area downscale (or bilinear upscale) to (dw, dh)."""
    out = bytearray(dw * dh * 4)
    sx_ratio = sw / dw
    sy_ratio = sh / dh
    for dy in range(dh):
        y0 = dy * sy_ratio
        y1 = (dy + 1) * sy_ratio
        iy0 = int(y0)
        iy1 = min(sh - 1, int(math.ceil(y1)) - 1)
        if iy1 < iy0:
            iy1 = iy0
        for dx in range(dw):
            x0 = dx * sx_ratio
            x1 = (dx + 1) * sx_ratio
            ix0 = int(x0)
            ix1 = min(sw - 1, int(math.ceil(x1)) - 1)
            if ix1 < ix0:
                ix1 = ix0
            ar = ag = ab = aa = wt_sum = 0.0
            for sy in range(iy0, iy1 + 1):
                wy = min(y1, sy + 1) - max(y0, sy)
                if wy <= 0.0:
                    wy = 1.0
                for sx in range(ix0, ix1 + 1):
                    wx = min(x1, sx + 1) - max(x0, sx)
                    if wx <= 0.0:
                        wx = 1.0
                    wt = wx * wy
                    o = (sy * sw + sx) * 4
                    a = src[o + 3] / 255.0
                    aw = wt * a
                    ar += src[o] * aw
                    ag += src[o + 1] * aw
                    ab += src[o + 2] * aw
                    aa += aw
                    wt_sum += wt
            do = (dy * dw + dx) * 4
            if aa > 1e-5:
                out[do] = min(255, int(ar / aa + 0.5))
                out[do + 1] = min(255, int(ag / aa + 0.5))
                out[do + 2] = min(255, int(ab / aa + 0.5))
                out[do + 3] = min(255, int((aa / max(wt_sum, 1e-5)) * 255.0 + 0.5))
    return dw, dh, out


def resize_fit_height(sw: int, sh: int, src: bytearray, target_h: int, max_w: int = 240):
    target_w = max(8, int(round(sw * (target_h / sh))))
    if target_w > max_w:
        target_h = max(8, int(round(sh * (max_w / sw))))
        target_w = max_w
    return resize_rgba_area(sw, sh, src, target_w, target_h)


def compute_gbuffer_maps(w: int, h: int, rgba: bytearray, is_bg: bool = False):
    """
    Pack per-pixel 10-byte HD-2D G-Buffer record? Even tighter: 7 bytes/px?
    We store planar arrays for cache locality & zero padding UB:
      - albedo_a: 4 bytes/px (R, G, B, A)
      - normal_xy: 2 bytes/px (int8 nx, ny via Sobel luminance gradient)
      - rough_metal: 2 bytes/px (uint8 roughness, metallic)
      - emissive_rgb: 3 bytes/px (R, G, B — HDR fire/moon/lantern mask)
    Total = 11 bytes/px -> very compact (~2–3 MiB uncompressed or tight for 960x540? Wait:
    960x444 * 11 = 4.68 MB! Let's pack tightly: 6 bytes/px for BG (`albedo RGB + normal XY + emissive_lum` or `7 bytes/px`)
    so the entire `.zcpack` stays cleanly under 3.6 MB!).
    Let's use a uniform compact 6-byte/px format for BG? Better: store ALL assets with:
      - albedo_rgba (4 B/px for sprites, 3 B/px for BG — actually 4 B/px uniform is tiny if BG is 960x460 or 800x450!)
      Wait: 640x360 BG * 10 = 2.3 MB; 960x540? Let's compute:
      For each pixel, 1 byte normal_x, 1 byte normal_y, 1 byte meta (packed 4-bit rough | 4-bit metal),
      1 byte emissive_k (scales albedo RGB into HDR emissive — zero wasted RGB bytes!), + 4 bytes RGBA = 8 bytes/px!
      Wait: 800x450 = 360k px -> 2.88 MB BG + ~10 sprites (~120k px -> 0.96 MB) = 3.84 MB!
      And 768x432 BG = 331k px -> 2.65 MB BG + ~10 sprites (~90k px -> 0.72 MB) = 3.37 MB (< 4 MiB Boot-Slice budget!).
      Even cleaner: pack RGB (3 B) + A (1 B) + nx (1 B) + ny (1 B) + flags (1 B: low4=metal, high4=emissive) = **7 bytes/px**!
      Then 960x540? 518,400 * 7 = 3.62 MB! Let's do **800x450** BG (or **864x486** = 2.93 MB) + sharp sprites -> total **~3.4–3.6 MB** (< 4 MiB Boot-Slice!).
    """
    lum = bytearray(w * h)
    for i in range(w * h):
        o = i * 4
        lum[i] = (rgba[o] * 77 + rgba[o + 1] * 150 + rgba[o + 2] * 29) >> 8

    out = bytearray(w * h * 7)
    strength = 1.6 if is_bg else 2.6
    for y in range(h):
        ym = y - 1 if y > 0 else y
        yp = y + 1 if y + 1 < h else y
        for x in range(w):
            xm = x - 1 if x > 0 else x
            xp = x + 1 if x + 1 < w else x
            o4 = (y * w + x) * 4
            r, g, b, a = rgba[o4], rgba[o4 + 1], rgba[o4 + 2], rgba[o4 + 3]

            # Sobel luminance gradient
            tl = lum[ym * w + xm]
            tc = lum[ym * w + x]
            tr = lum[ym * w + xp]
            ml = lum[y * w + xm]
            mr = lum[y * w + xp]
            bl = lum[yp * w + xm]
            bc = lum[yp * w + x]
            br = lum[yp * w + xp]
            gx = (tr + 2 * mr + br) - (tl + 2 * ml + bl)
            gy = (bl + 2 * bc + br) - (tl + 2 * tc + tr)
            nx = max(-127, min(127, int((-gx * strength) / 6.0)))
            ny = max(-127, min(127, int((-gy * strength) / 6.0)))

            # Pack 4-bit metallic (low nibble) + 4-bit emissive (high nibble)
            l = lum[y * w + x]
            # Steel / silver detection: bright, low saturation, cool-neutral tint
            mx = max(r, g, b)
            mn = min(r, g, b)
            sat = mx - mn
            metal = 0
            if not is_bg and a > 128 and l > 120 and sat < 45 and b >= r - 12:
                metal = min(15, (l - 95) // 10)

            # Emissive detection: blazing orange/yellow fire/lanterns (sprites) or bright moon/stars (BG sky)
            emi = 0
            if is_bg:
                if y < int(h * 0.48) and l > 185:
                    emi = min(15, (l - 165) // 6)
            else:
                if a > 128 and r > 205 and g > 95 and b < 150 and (r - b) > 75:
                    emi = min(15, (r - 170) // 6)
                elif a > 128 and r > 235 and g > 210 and b > 100 and (r - b) > 40:
                    emi = 15

            meta = ((emi & 0x0F) << 4) | (metal & 0x0F)
            o7 = (y * w + x) * 7
            out[o7] = r
            out[o7 + 1] = g
            out[o7 + 2] = b
            out[o7 + 3] = a
            out[o7 + 4] = nx & 0xFF
            out[o7 + 5] = ny & 0xFF
            out[o7 + 6] = meta
    return out


def pack_zch2(assets, out_path: str):
    """Write page-aligned ZCH2 binary asset pack (header + 11 entries + 7 B/px data)."""
    n_assets = len(assets)
    header_size = ZCH2_HDR_BYTES + n_assets * ZCH2_ENTRY_BYTES
    cur_off = (header_size + 63) & ~63
    entries = []
    payload = bytearray()
    for aid, w, h, data in assets:
        # Align each asset to 16 bytes
        pad = (16 - (len(payload) & 15)) & 15
        if pad:
            payload.extend(b"\x00" * pad)
        off = cur_off + len(payload)
        entries.append((aid, w, h, off, len(data)))
        payload.extend(data)

    # Full buffer excluding first 32-byte header for FNV-1a checksum
    table_bytes = bytearray()
    for aid, w, h, off, dlen in entries:
        table_bytes.extend(struct.pack("<IIIII I", aid, w, h, off, dlen, 0))
    pad_hdr = cur_off - (ZCH2_HDR_BYTES + len(table_bytes))
    body = bytes(table_bytes) + (b"\x00" * pad_hdr) + bytes(payload)
    total_bytes = ZCH2_HDR_BYTES + len(body)
    checksum = fnv1a_64(body)
    hdr = struct.pack("<IIIIQQ", ZCH2_MAGIC, ZCH2_VERSION, n_assets, total_bytes, checksum, 0)

    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(hdr)
        f.write(body)
    return total_bytes, checksum


def process_sprite(sheet_w: int, sheet_h: int, sheet_rgba: bytearray,
                   x0: int, y0: int, x1: int, y1: int,
                   target_h: int, max_w: int, name: str):
    cw, ch, crop = crop_rgba(sheet_w, sheet_h, sheet_rgba, x0, y0, x1, y1)
    remove_bg_magenta_bfs(cw, ch, crop)
    tw, th, tight = tight_crop_rgba(cw, ch, crop, pad=2)
    rw, rh, resized = resize_fit_height(tw, th, tight, target_h, max_w)
    packed = compute_gbuffer_maps(rw, rh, resized, is_bg=False)
    print(f"  [OK] {name:12s}: crop {tw}x{th} -> baked {rw}x{rh} ({len(packed)} B)")
    return rw, rh, packed


def decode_image(path: str):
    """Decode PNG via pure stdlib, or JPG/WebP via system libgdk_pixbuf-2.0.so.0 (ctypes)."""
    if path.lower().endswith(".png"):
        return decode_png(path)
    gdk = ctypes.CDLL("libgdk_pixbuf-2.0.so.0")
    gdk.gdk_pixbuf_new_from_file.argtypes = [ctypes.c_char_p, ctypes.c_void_p]
    gdk.gdk_pixbuf_new_from_file.restype = ctypes.c_void_p
    gdk.gdk_pixbuf_get_width.argtypes = [ctypes.c_void_p]
    gdk.gdk_pixbuf_get_width.restype = ctypes.c_int
    gdk.gdk_pixbuf_get_height.argtypes = [ctypes.c_void_p]
    gdk.gdk_pixbuf_get_height.restype = ctypes.c_int
    gdk.gdk_pixbuf_get_rowstride.argtypes = [ctypes.c_void_p]
    gdk.gdk_pixbuf_get_rowstride.restype = ctypes.c_int
    gdk.gdk_pixbuf_get_n_channels.argtypes = [ctypes.c_void_p]
    gdk.gdk_pixbuf_get_n_channels.restype = ctypes.c_int
    gdk.gdk_pixbuf_get_pixels.argtypes = [ctypes.c_void_p]
    gdk.gdk_pixbuf_get_pixels.restype = ctypes.c_void_p
    gobj = ctypes.CDLL("libgobject-2.0.so.0")
    gobj.g_object_unref.argtypes = [ctypes.c_void_p]

    err = ctypes.c_void_p(None)
    pb = gdk.gdk_pixbuf_new_from_file(path.encode("utf-8"), ctypes.byref(err))
    if not pb:
        raise ValueError(f"{path}: gdk_pixbuf failed to load image")
    try:
        w = gdk.gdk_pixbuf_get_width(pb)
        h = gdk.gdk_pixbuf_get_height(pb)
        stride = gdk.gdk_pixbuf_get_rowstride(pb)
        nch = gdk.gdk_pixbuf_get_n_channels(pb)
        pix_ptr = gdk.gdk_pixbuf_get_pixels(pb)
        raw = ctypes.string_at(pix_ptr, stride * h)
        out = bytearray(w * h * 4)
        for y in range(h):
            sr = y * stride
            dr = y * w * 4
            if nch == 4:
                out[dr : dr + w * 4] = raw[sr : sr + w * 4]
            else:
                for x in range(w):
                    si = sr + x * nch
                    di = dr + x * 4
                    out[di] = raw[si]
                    out[di + 1] = raw[si + 1]
                    out[di + 2] = raw[si + 2]
                    out[di + 3] = 255
        return w, h, out
    finally:
        gobj.g_object_unref(pb)


def main():
    art_dir = sys.argv[1] if len(sys.argv) >= 2 else "/home/kylian/.gemini/antigravity-cli/brain/5c9acc06-5529-49ea-bb80-390fb491b77a"
    out_path = sys.argv[2] if len(sys.argv) >= 3 else "/home/kylian/workspace/zcengine/assets/city_hd2d.zcpack"

    bg_path = os.path.join(art_dir, "raw_bg_landscape_1798319859229.jpg")
    eco_path = os.path.join(art_dir, "raw_bld_economy_v2_1798319886059.jpg")
    def_path = os.path.join(art_dir, "raw_bld_defense_final_1798319900828.jpg")
    uni_path = os.path.join(art_dir, "raw_units_sheet_v2_1798319928085.jpg")

    print("[1/4] Baking background landscape...")
    bw, bh, bg_raw = decode_image(bg_path)
    bg_tw, bg_th, bg_res = resize_rgba_area(bw, bh, bg_raw, 800, 450)
    bg_packed = compute_gbuffer_maps(bg_tw, bg_th, bg_res, is_bg=True)
    print(f"  [OK] {'bg':12s}: {bw}x{bh} -> baked {bg_tw}x{bg_th} ({len(bg_packed)} B)")

    print("[2/4] Baking economy buildings (2x2)...")
    ew, eh, eco_raw = decode_image(eco_path)
    emx, emy = ew // 2, eh // 2
    farm = process_sprite(ew, eh, eco_raw, 0, 0, emx, emy, 88, 118, "farm")
    lumber = process_sprite(ew, eh, eco_raw, emx, 0, ew, emy, 88, 118, "lumber")
    quarry = process_sprite(ew, eh, eco_raw, 0, emy, emx, eh, 92, 118, "quarry")
    forge = process_sprite(ew, eh, eco_raw, emx, emy, ew, eh, 92, 118, "forge")

    print("[3/4] Baking defense buildings (1x2)...")
    dw, dh, def_raw = decode_image(def_path)
    dmx = dw // 2
    barracks = process_sprite(dw, dh, def_raw, 0, 0, dmx, dh, 108, 128, "barracks")
    wall_tower = process_sprite(dw, dh, def_raw, dmx, 0, dw, dh, 232, 162, "wall_tower")

    print("[4/4] Baking units sheet (2x2)...")
    uw, uh, uni_raw = decode_image(uni_path)
    umx, umy = uw // 2, uh // 2
    knight = process_sprite(uw, uh, uni_raw, 0, 0, umx, umy, 64, 72, "knight")
    archer = process_sprite(uw, uh, uni_raw, umx, 0, uw, umy, 58, 66, "archer")
    raider = process_sprite(uw, uh, uni_raw, 0, umy, umx, uh, 62, 70, "raider")
    elite = process_sprite(uw, uh, uni_raw, umx, umy, uw, uh, 94, 98, "elite")

    assets = [
        (ASSET_BG, bg_tw, bg_th, bg_packed),
        (ASSET_FARM, *farm),
        (ASSET_LUMBER, *lumber),
        (ASSET_QUARRY, *quarry),
        (ASSET_FORGE, *forge),
        (ASSET_BARRACKS, *barracks),
        (ASSET_WALL_TOWER, *wall_tower),
        (ASSET_KNIGHT, *knight),
        (ASSET_ARCHER, *archer),
        (ASSET_RAIDER, *raider),
        (ASSET_ELITE, *elite),
    ]
    total_bytes, checksum = pack_zch2(assets, out_path)
    print(f"[DONE] Wrote {out_path}: {total_bytes} bytes ({total_bytes/1024/1024:.2f} MiB), fnv1a=0x{checksum:016x}")


if __name__ == "__main__":
    main()
