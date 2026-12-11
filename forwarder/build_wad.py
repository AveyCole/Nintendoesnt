#!/usr/bin/env python3
"""
Nintendoesn't Wii Home Menu Forwarder Channel WAD Builder (Title ID: NDNT)
--------------------------------------------------------------------------
Builds a brick-safe, IOS58 + AHBPROT Wii Channel Forwarder WAD using a
proven SifJar Wii System Menu banner layout (untouched BRLYT/BRLAN/sound)
with fresh OG Wii System Menu artwork and our compiled nintendoesnt_forwarder.dol.
"""

import hashlib
import os
import struct
import sys
from Crypto.Cipher import AES
from PIL import Image, ImageDraw, ImageFont

WII_COMMON_KEY = bytes.fromhex("ebe42a225e8593e448d9c5457381aaf7")
NDNT_TID = bytes.fromhex("000100014e444e54")  # 00010001-NDNT
IOS58_TID = 0x000000010000003A


def align(n: int, a: int) -> int:
    return (n + a - 1) & ~(a - 1)


def lz10_dec(src: bytes) -> bytes:
    if src[:4] == b"LZ77":
        src = src[4:]
    assert src[0] == 0x10, f"Not LZ10: {src[:4]}"
    out_len = src[1] | (src[2] << 8) | (src[3] << 16)
    out = bytearray()
    p = 4
    while len(out) < out_len and p < len(src):
        flags = src[p]
        p += 1
        for b in range(7, -1, -1):
            if len(out) >= out_len:
                break
            if flags & (1 << b):
                d1, d2 = src[p], src[p + 1]
                p += 2
                cnt = (d1 >> 4) + 3
                disp = (((d1 & 0xF) << 8) | d2) + 1
                for _ in range(cnt):
                    out.append(out[-disp])
            else:
                out.append(src[p])
                p += 1
    return bytes(out)


def encode_rgb5a3_tpl_pixels(img: Image.Image) -> bytes:
    """Convert PIL RGBA image into Wii GX RGB5A3 (fmt=5) 4x4 tiled pixel bytes."""
    im = img.convert("RGBA")
    w, h = im.size
    px = im.load()
    bw = align(w, 4)
    bh = align(h, 4)
    out = bytearray((bw * bh) * 2)
    pos = 0
    for ty in range(0, bh, 4):
        for tx in range(0, bw, 4):
            for dy in range(4):
                yy = ty + dy
                for dx in range(4):
                    xx = tx + dx
                    if xx < w and yy < h:
                        r, g, b, a = px[xx, yy]
                    else:
                        r, g, b, a = 0, 0, 0, 0
                    if a >= 0xE0:
                        # Opaque RGB555 with MSB=1
                        val = 0x8000 | ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)
                    else:
                        # Translucent ARGB3444 with MSB=0
                        val = ((a >> 5) << 12) | ((r >> 4) << 8) | ((g >> 4) << 4) | (b >> 4)
                    out[pos] = (val >> 8) & 0xFF
                    out[pos + 1] = val & 0xFF
                    pos += 2
    return bytes(out)


def load_font(size: int, bold: bool = True):
    candidates = [
        r"C:\Windows\Fonts\segoeuib.ttf" if bold else r"C:\Windows\Fonts\segoeui.ttf",
        r"C:\Windows\Fonts\arialbd.ttf" if bold else r"C:\Windows\Fonts\arial.ttf",
        r"C:\Windows\Fonts\calibrib.ttf",
    ]
    for c in candidates:
        if os.path.exists(c):
            return ImageFont.truetype(c, size)
    return ImageFont.load_default()


def draw_iso_cube(dr: ImageDraw.ImageDraw, cx: int, cy: int, r: int):
    """Draw a crisp isometric GameCube IPL indigo cube with glowing lavender edges."""
    dx = int(r * 0.866)
    dy = int(r * 0.5)
    top = [(cx, cy - r), (cx + dx, cy - dy), (cx, cy), (cx - dx, cy - dy)]
    left = [(cx - dx, cy - dy), (cx, cy), (cx, cy + r), (cx - dx, cy + dy)]
    right = [(cx + dx, cy - dy), (cx + dx, cy + dy), (cx, cy + r), (cx, cy)]
    dr.polygon(top, fill=(138, 120, 248, 255), outline=(218, 212, 255, 255))
    dr.polygon(left, fill=(84, 64, 198, 255), outline=(196, 186, 255, 255))
    dr.polygon(right, fill=(56, 40, 148, 255), outline=(172, 162, 245, 255))


def make_wii_bg(w: int, h: int, footer_text: str = "") -> Image.Image:
    im = Image.new("RGBA", (w, h), (9, 7, 26, 255))
    dr = ImageDraw.Draw(im)
    # Deep GameCube IPL cosmic indigo gradient
    for y in range(h):
        t = y / max(1, h - 1)
        r = int(8 + 20 * (1.0 - abs(t - 0.55) * 1.6))
        g = int(6 + 15 * (1.0 - abs(t - 0.55) * 1.6))
        b = int(24 + 48 * (1.0 - abs(t - 0.55) * 1.6))
        dr.line([(0, y), (w, y)], fill=(max(5, r), max(4, g), max(16, b), 255))
    # Subtle indigo perspective grid on lower floor
    tray_y = int(h * 0.66)
    dr.rectangle([0, tray_y, w, tray_y + (2 if h > 200 else 1)], fill=(124, 106, 238, 160))
    for i in range(-5, 6):
        tx = w // 2 + int(i * w * 0.08)
        bx = w // 2 + int(i * w * 0.19)
        dr.line([(tx, tray_y), (bx, h)], fill=(104, 88, 214, 90), width=1)
    for r in range(1, 5):
        gy = tray_y + int(((r / 5.0) ** 2) * (h - tray_y))
        dr.line([(0, gy), (w, gy)], fill=(104, 88, 214, 85), width=1)
    # Soft indigo aura in center
    cx, cy = w // 2, int(h * 0.44)
    rx, ry = int(w * 0.32), int(h * 0.28)
    for k in range(7, 0, -1):
        sc = k / 7.0
        alpha = int(30 * (1.0 - sc) + 8)
        dr.ellipse([cx - int(rx * sc), cy - int(ry * sc), cx + int(rx * sc), cy + int(ry * sc)],
                   fill=(118, 96, 244, alpha))
    if footer_text:
        fnt = load_font(22 if h > 200 else 10, bold=True)
        bbox = dr.textbbox((0, 0), footer_text, font=fnt)
        tw = bbox[2] - bbox[0]
        dr.text(((w - tw) // 2, int(h * 0.80)), footer_text, font=fnt, fill=(196, 206, 248, 255))
    return im


def make_wii_logo(w: int, h: int, small: bool = False) -> Image.Image:
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    dr = ImageDraw.Draw(im)
    pad = 4 if not small else 2
    rad = 18 if not small else 10
    dr.rounded_rectangle([pad, pad, w - pad - 1, h - pad - 1], radius=rad,
                         fill=(20, 16, 56, 240), outline=(162, 146, 255, 255), width=3 if not small else 2)
    if not small:
        draw_iso_cube(dr, 38, 52, 22)
        f1 = load_font(23, bold=True)
        f2 = load_font(14, bold=True)
        dr.text((68, 28), "Nintendoesn't", font=f1, fill=(244, 245, 255, 255))
        dr.text((68, 60), "GAMECUBE IPL", font=f2, fill=(132, 228, 255, 255))
        dr.rounded_rectangle([54, 92, w - 54, 118], radius=10, fill=(96, 74, 224, 255), outline=(196, 188, 255, 255), width=1)
        f3 = load_font(13, bold=True)
        lbl = "ORBIT RING + BBA"
        tb = dr.textbbox((0, 0), lbl, font=f3)
        dr.text(((w - (tb[2] - tb[0])) // 2, 97), lbl, font=f3, fill=(255, 255, 255, 255))
    else:
        draw_iso_cube(dr, 20, 22, 11)
        f1 = load_font(12, bold=True)
        f2 = load_font(9, bold=True)
        dr.text((36, 14), "NDNT", font=f1, fill=(244, 245, 255, 255))
        dr.text((12, 36), "Nintendoesn't", font=f2, fill=(132, 228, 255, 255))
    return im


def make_hbc_icon_png(out_path: str):
    """Refresh 128x48 HBC icon.png to match the GameCube IPL Indigo + Spinning Cube identity!"""
    w, h = 128, 48
    im = make_wii_bg(w, h)
    dr = ImageDraw.Draw(im)
    dr.rounded_rectangle([2, 2, w - 3, h - 3], radius=8, outline=(156, 140, 255, 255), width=2)
    draw_iso_cube(dr, 18, 24, 12)
    f1 = load_font(13, bold=True)
    f2 = load_font(9, bold=True)
    dr.text((34, 9), "Nintendoesn't", font=f1, fill=(244, 245, 255, 255))
    dr.text((34, 26), "GC IPL RING v4", font=f2, fill=(132, 228, 255, 255))
    im.convert("RGB").save(out_path, "PNG")


def patch_u8_tpls(u8_bytes: bytes, replacements: dict) -> bytes:
    """Patch TPL pixel buffers in-place inside an uncompressed U8 archive."""
    buf = bytearray(u8_bytes)
    magic, root_off, hdr_sz, data_off = struct.unpack(">4sIII", buf[:16])
    assert magic == b"U\xaa8-"
    num_nodes = struct.unpack(">I", buf[root_off + 8 : root_off + 12])[0]
    str_off = root_off + num_nodes * 12

    for n in range(num_nodes):
        noff = root_off + n * 12
        t_name, do, sz = struct.unpack(">III", buf[noff : noff + 12])
        if (t_name >> 24) != 0:
            continue
        np = str_off + (t_name & 0xFFFFFF)
        name = buf[np : buf.find(b"\x00", np)].decode("ascii", "ignore")
        if name in replacements:
            tpl = buf[do : do + sz]
            ioff = struct.unpack(">I", tpl[12:16])[0]
            h, w, fmt, pix_off = struct.unpack(">HHII", tpl[ioff : ioff + 12])
            assert fmt == 5, f"Expected RGB5A3 (5), got {fmt}"
            new_img = replacements[name].resize((w, h), Image.Resampling.LANCZOS)
            pix = encode_rgb5a3_tpl_pixels(new_img)
            assert pix_off + len(pix) <= sz, f"TPL overflow for {name}: {pix_off+len(pix)} > {sz}"
            buf[do + pix_off : do + pix_off + len(pix)] = pix
            print(f"  [Banner] Patched {name} ({w}x{h} RGB5A3, {len(pix)} bytes)")
    return bytes(buf)


def wrap_imd5(payload: bytes) -> bytes:
    md5 = hashlib.md5(payload).digest()
    hdr = b"IMD5" + struct.pack(">I", len(payload)) + (b"\x00" * 8) + md5
    return hdr + payload


def rebuild_u8_three_files(banner_bin: bytes, icon_bin: bytes, sound_bin: bytes) -> bytes:
    """Build exact standard Wii opening.bnr outer U8 with /meta/{banner.bin,icon.bin,sound.bin}."""
    names = [b"", b"meta", b"banner.bin", b"icon.bin", b"sound.bin"]
    str_tbl = bytearray()
    name_offs = []
    for nm in names:
        name_offs.append(len(str_tbl))
        str_tbl.extend(nm + b"\x00")

    root_off = 0x20
    num_nodes = 5
    nodes_sz = num_nodes * 12
    hdr_sz = nodes_sz + len(str_tbl)
    data_off = align(root_off + hdr_sz, 0x20)

    off_banner = data_off
    off_icon = align(off_banner + len(banner_bin), 0x20)
    off_sound = align(off_icon + len(icon_bin), 0x20)

    out = bytearray(off_sound + len(sound_bin))
    struct.pack_into(">4sIII", out, 0, b"U\xaa8-", root_off, hdr_sz, data_off)

    # Nodes: (type<<24 | name_off, data_off_or_parent, size_or_next)
    node_defs = [
        (0x01000000 | name_offs[0], 0, 5),               # root
        (0x01000000 | name_offs[1], 0, 5),               # meta
        (0x00000000 | name_offs[2], off_banner, len(banner_bin)),
        (0x00000000 | name_offs[3], off_icon, len(icon_bin)),
        (0x00000000 | name_offs[4], off_sound, len(sound_bin)),
    ]
    for idx, (a, b, c) in enumerate(node_defs):
        struct.pack_into(">III", out, root_off + idx * 12, a, b, c)
    out[root_off + nodes_sz : root_off + nodes_sz + len(str_tbl)] = str_tbl

    out[off_banner : off_banner + len(banner_bin)] = banner_bin
    out[off_icon : off_icon + len(icon_bin)] = icon_bin
    out[off_sound : off_sound + len(sound_bin)] = sound_bin
    return bytes(out)


def fakesign_blob(blob: bytearray, pad_off: int) -> bytes:
    """Trucha fakesign Ticket or TMD: zero RSA sig and brute-force 2 bytes so SHA-1[0] == 0."""
    blob[0x04:0x104] = b"\x00" * 0x100
    for n in range(0x10000):
        struct.pack_into(">H", blob, pad_off, n)
        if hashlib.sha1(blob[0x140:]).digest()[0] == 0:
            return bytes(blob)
    raise RuntimeError("Fakesign failed")


def build_ndnt_wad(base_wad_path: str, fwd_dol_path: str, out_wad_path: str, icon_png_path: str):
    raw = open(base_wad_path, "rb").read()
    hdr_sz, wtype, cert_sz, res, tik_sz, tmd_sz, data_sz, foot_sz = struct.unpack(">I4sIIIIII", raw[:32])

    off = align(hdr_sz, 64)
    cert = raw[off : off + cert_sz]; off += align(cert_sz, 64)
    tik_orig = raw[off : off + tik_sz]; off += align(tik_sz, 64)
    tmd_orig = raw[off : off + tmd_sz]; off += align(tmd_sz, 64)
    data_orig = raw[off : off + data_sz]

    orig_tid = tik_orig[0x1DC:0x1E4]
    orig_key = AES.new(WII_COMMON_KEY, AES.MODE_CBC, orig_tid + b"\x00" * 8).decrypt(tik_orig[0x1BF:0x1CF])

    contents = []
    doff = 0
    for i in range(3):
        rec = tmd_orig[0x1E4 + i * 36 : 0x1E4 + (i + 1) * 36]
        cid, idx, ctype, csize = struct.unpack(">IHHQ", rec[:16])
        enc_len = align(csize, 16)
        dec = AES.new(orig_key, AES.MODE_CBC, struct.pack(">H", idx) + b"\x00" * 14).decrypt(
            data_orig[doff : doff + enc_len]
        )[:csize]
        contents.append(dec)
        doff += align(enc_len, 64)

    # 1. Customize Content[0] (opening.bnr: IMET + U8(banner.bin, icon.bin, sound.bin))
    c0 = contents[0]
    imet_off = c0.find(b"IMET")
    u8_off = c0.find(b"U\xaa8-")
    assert imet_off == 0x80 and u8_off == 0x640

    # Extract banner.bin, icon.bin, sound.bin from outer U8
    outer_u8 = c0[u8_off:]
    _, root_off, _, _ = struct.unpack(">4sIII", outer_u8[:16])
    num_nodes = struct.unpack(">I", outer_u8[root_off + 8 : root_off + 12])[0]
    str_off = root_off + num_nodes * 12
    parts = {}
    for n in range(num_nodes):
        t_name, do, sz = struct.unpack(">III", outer_u8[root_off + n * 12 : root_off + (n + 1) * 12])
        if (t_name >> 24) == 0:
            np = str_off + (t_name & 0xFFFFFF)
            nm = outer_u8[np : outer_u8.find(b"\x00", np)].decode("ascii", "ignore")
            parts[nm] = outer_u8[do : do + sz]

    banner_u8 = lz10_dec(parts["banner.bin"][32:])
    icon_u8 = lz10_dec(parts["icon.bin"][32:])
    sound_bin = parts["sound.bin"]

    # Generate OG Wii System Menu channel art!
    banner_u8_new = patch_u8_tpls(
        banner_u8,
        {
            "BannerBack.tpl": make_wii_bg(832, 456, "GAMECUBE 3D COVER FLOW  +  BBA ONLINE"),
            "WadderMain.tpl": make_wii_logo(242, 142, small=False),
        },
    )
    icon_u8_new = patch_u8_tpls(
        icon_u8,
        {
            "IconBack.tpl": make_wii_bg(170, 96),
            "WadderMainSmall.tpl": make_wii_logo(98, 58, small=True),
        },
    )

    banner_bin_new = wrap_imd5(banner_u8_new)
    icon_bin_new = wrap_imd5(icon_u8_new)
    outer_u8_new = rebuild_u8_three_files(banner_bin_new, icon_bin_new, sound_bin)

    # Rebuild IMET header (0x640 bytes) with updated sizes, "Nintendoesn't" title, & fresh MD5
    imet_blk = bytearray(c0[:u8_off])
    struct.pack_into(">III", imet_blk, imet_off + 0x10, len(icon_bin_new), len(banner_bin_new), len(sound_bin))
    # All 10 Wii language title slots (84 bytes UTF-16BE each, starting at imet_off + 0x1C)
    title_u16 = "Nintendoesn't".encode("utf-16-be").ljust(84, b"\x00")[:84]
    for lang in range(10):
        slot_off = imet_off + 0x1C + lang * 84
        imet_blk[slot_off : slot_off + 84] = title_u16
    # Zero MD5 field at imet_off + 0x5B0 (last 16 bytes of 0x600 IMET struct starting at 0x40)
    # Standard Wii IMET hash covers 0x40..0x640 (0x600 bytes) with 0x630..0x640 zeroed!
    imet_blk[0x630:0x640] = b"\x00" * 16
    imet_md5 = hashlib.md5(imet_blk[0x40:0x640]).digest()
    imet_blk[0x630:0x640] = imet_md5

    new_c0 = bytes(imet_blk) + outer_u8_new
    new_c1 = contents[1]  # Official proven Wii NAND Loader
    new_c2 = open(fwd_dol_path, "rb").read()  # Our compiled IOS58 + AHBPROT Forwarder DOL!
    new_contents = [new_c0, new_c1, new_c2]

    # 2. Build Ticket with Title ID = NDNT and fresh encrypted Title Key
    new_title_key = hashlib.sha1(b"Nintendoesnt-NDNT-v3").digest()[:16]
    enc_tkey = AES.new(WII_COMMON_KEY, AES.MODE_CBC, NDNT_TID + b"\x00" * 8).encrypt(new_title_key)

    tik = bytearray(tik_orig)
    tik[0x1BF:0x1CF] = enc_tkey
    tik[0x1DC:0x1E4] = NDNT_TID
    tik_signed = fakesign_blob(tik, 0x1F2)

    # 3. Build TMD with Title ID = NDNT, IOS58 (0x3A), AHBPROT (0x03), updated content records
    tmd = bytearray(tmd_orig)
    struct.pack_into(">Q", tmd, 0x184, IOS58_TID)
    tmd[0x18C:0x194] = NDNT_TID
    struct.pack_into(">I", tmd, 0x1D8, 0x00000003)  # AHBPROT + DVD access!
    struct.pack_into(">HH", tmd, 0x1DE, 3, 1)       # 3 contents, boot_index = 1 (NAND loader)

    enc_data = bytearray()
    for i, cdata in enumerate(new_contents):
        sha1 = hashlib.sha1(cdata).digest()
        rec_off = 0x1E4 + i * 36
        struct.pack_into(">IHHQ", tmd, rec_off, i, i, 0x0001, len(cdata))
        tmd[rec_off + 16 : rec_off + 36] = sha1

        padded_len = align(len(cdata), 16)
        padded = cdata + (b"\x00" * (padded_len - len(cdata)))
        iv = struct.pack(">H", i) + b"\x00" * 14
        enc = AES.new(new_title_key, AES.MODE_CBC, iv).encrypt(padded)
        enc_data.extend(enc)
        if len(enc) % 64:
            enc_data.extend(b"\x00" * (64 - (len(enc) % 64)))

    tmd_signed = fakesign_blob(tmd, 0x1D4)

    # 4. Pack final WAD
    wad_hdr = struct.pack(
        ">I4sIIIIII",
        0x20, b"Is\x00\x00", len(cert), 0, len(tik_signed), len(tmd_signed), len(enc_data), 0
    )
    out_wad = bytearray()
    for sec in (wad_hdr, cert, tik_signed, tmd_signed, enc_data):
        out_wad.extend(sec)
        rem = len(sec) % 64
        if rem:
            out_wad.extend(b"\x00" * (64 - rem))

    with open(out_wad_path, "wb") as f:
        f.write(out_wad)
    print(f"[WAD] Built {out_wad_path} ({len(out_wad):,} bytes) | TID=NDNT | IOS58 | AHBPROT=0x03")

    if icon_png_path:
        make_hbc_icon_png(icon_png_path)
        print(f"[PNG] Updated OG Wii HBC icon -> {icon_png_path}")


if __name__ == "__main__":
    base = sys.argv[1]
    dol = sys.argv[2]
    out_wad = sys.argv[3]
    icon_png = sys.argv[4] if len(sys.argv) > 4 else ""
    build_ndnt_wad(base, dol, out_wad, icon_png)
