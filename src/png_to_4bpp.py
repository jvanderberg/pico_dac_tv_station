#!/usr/bin/env python3
"""
PNG → 4bpp packed C array converter

- Converts an input PNG to 4-bit grayscale indices (0..15)
- Packs two pixels per byte: high nibble = left pixel, low nibble = right pixel
  (matches pack_px: (hi << 4) | lo used by the framebuffer)
- Outputs a C array (flat or [H][W/2]) with optional const/static qualifiers

Requires: Pillow (pip install pillow)

Examples:
  python tools/png_to_4bpp.py input.png --out image_4bpp.c --var image_4bpp 
  python tools/png_to_4bpp.py input.png --width 320 --height 240 --dither \
         --out image_320x240.c --var image_320x240 --style 2d
"""

import argparse
import os
import re
from typing import List, Tuple, Optional

try:
    from PIL import Image
except ImportError as e:
    raise SystemExit("Pillow is required: pip install pillow")


def sanitize_var(name: str) -> str:
    name = re.sub(r"\W+", "_", name)
    if not name or name[0].isdigit():
        name = "img_" + name
    return name


def split_luminance_and_alpha(img: Image.Image) -> Tuple[Image.Image, Optional[Image.Image]]:
    """
    Return (luminance_image, alpha_image_or_None).

    - If the PNG has an alpha channel, we use it.
    - Luminance is produced from the image using Pillow's conversion.
    """
    if img.mode in ("LA",):
        # Already luminance + alpha
        l, a = img.split()
        return l, a
    if img.mode in ("RGBA", "RGBa"):
        r, g, b, a = img.convert("RGBA").split()
        # Convert RGB to luminance
        l = Image.merge("RGB", (r, g, b)).convert("L")
        return l, a
    if img.mode == "P":
        # Convert palette to RGBA to get alpha if present
        rgba = img.convert("RGBA")
        r, g, b, a = rgba.split()
        l = Image.merge("RGB", (r, g, b)).convert("L")
        return l, a
    # Fallback: no alpha
    l = img.convert("L")
    return l, None


def quantize_4bpp_gray(img: Image.Image, dither: bool, alpha: Optional[Image.Image] = None) -> List[List[int]]:
    """Return 2D list of 4-bit values (0..15). Floyd–Steinberg dithering optional."""
    w, h = img.size
    # Create a working buffer of float luminance (0..255)
    px = img.load()
    buf = [[float(px[x, y]) for x in range(w)] for y in range(h)]
    mask = None
    if alpha is not None:
        a_px = alpha.load()
        # Treat alpha==0 as transparent; anything else as opaque
        mask = [[(a_px[x, y] == 0) for x in range(w)] for y in range(h)]

    def nearest_level(v: float) -> Tuple[int, float]:
        # Quantize to 16 levels; return level index and reconstructed 0..255 value
        lvl = int(round((v / 255.0) * 15.0))
        lvl = max(0, min(15, lvl))
        recon = (lvl * 255.0) / 15.0
        return lvl, recon

    out: List[List[int]] = [[0] * w for _ in range(h)]

    if not dither:
        for y in range(h):
            row = out[y]
            for x in range(w):
                if mask is not None and mask[y][x]:
                    row[x] = 0  # transparent -> black (level 0)
                else:
                    lvl, _ = nearest_level(buf[y][x])
                    row[x] = lvl
        return out

    # Floyd–Steinberg dithering
    for y in range(h):
        for x in range(w):
            if mask is not None and mask[y][x]:
                # Transparent: force black and do not propagate error into/through it.
                out[y][x] = 0
                continue
            old = buf[y][x]
            lvl, recon = nearest_level(old)
            out[y][x] = lvl
            err = old - recon
            # distribute error
            if x + 1 < w and not (mask and mask[y][x + 1]):
                buf[y][x + 1] += err * (7 / 16)
            if y + 1 < h:
                if x > 0 and not (mask and mask[y + 1][x - 1]):
                    buf[y + 1][x - 1] += err * (3 / 16)
                if not (mask and mask[y + 1][x]):
                    buf[y + 1][x] += err * (5 / 16)
                if x + 1 < w and not (mask and mask[y + 1][x + 1]):
                    buf[y + 1][x + 1] += err * (1 / 16)
    return out


def pack_nibbles(rows: List[List[int]]) -> List[List[int]]:
    """Pack two 4-bit pixels per byte. High nibble = left pixel, low nibble = right pixel."""
    h = len(rows)
    w = len(rows[0]) if h else 0
    packed: List[List[int]] = []
    for y in range(h):
        row = rows[y]
        out_row: List[int] = []
        x = 0
        while x < w:
            hi = row[x] & 0x0F
            lo = row[x + 1] & 0x0F if (x + 1) < w else 0
            out_row.append((hi << 4) | lo)
            x += 2
        packed.append(out_row)
    return packed


def emit_c_array(packed: List[List[int]], var: str, two_d: bool, const: bool, static: bool) -> str:
    h = len(packed)
    w_bytes = len(packed[0]) if h else 0
    qualifiers = []
    if static:
        qualifiers.append("static")
    if const:
        qualifiers.append("const")
    qual = (" ".join(qualifiers) + " ") if qualifiers else ""

    lines = []
    lines.append("/* 4bpp packed image: high nibble = left pixel, low nibble = right pixel */")
    if two_d:
        lines.append(f"{qual}uint8_t {var}[{h}][{w_bytes}] = {{")
        for y in range(h):
            row = ", ".join(f"0x{b:02X}" for b in packed[y])
            lines.append(f"    {{ {row} }},")
        lines.append("};\n")
    else:
        flat = [b for row in packed for b in row]
        lines.append(f"{qual}uint8_t {var}[{len(flat)}] = {{")
        # Wrap at 16 bytes per line
        for i in range(0, len(flat), 16):
            chunk = ", ".join(f"0x{b:02X}" for b in flat[i:i+16])
            lines.append(f"    {chunk},")
        lines.append("};\n")
    # Provide simple metadata as macros
    lines.append(f"#define {var.upper()}_HEIGHT {h}")
    lines.append(f"#define {var.upper()}_WIDTH_BYTES {w_bytes}")
    lines.append(f"#define {var.upper()}_WIDTH_PIXELS ({w_bytes}*2)")
    return "\n".join(lines) + "\n"


def main():
    ap = argparse.ArgumentParser(description="Convert PNG to 4bpp packed C array")
    ap.add_argument("input", help="Input PNG file")
    ap.add_argument("--out", "-o", help="Output .c/.h file (default: stdout)")
    ap.add_argument("--var", "-v", default=None, help="C variable name (default: derived from filename)")
    ap.add_argument("--width", type=int, default=None, help="Resize width in pixels (optional)")
    ap.add_argument("--height", type=int, default=None, help="Resize height in pixels (optional)")
    ap.add_argument("--dither", action="store_true", help="Enable Floyd–Steinberg dithering")
    ap.add_argument("--style", choices=["flat", "2d"], default="2d", help="C array style: flat or 2d")
    ap.add_argument("--no-const", dest="const", action="store_false", help="Do not mark array as const")
    ap.add_argument("--static", dest="static", action="store_true", help="Mark array as static")
    args = ap.parse_args()

    var = sanitize_var(args.var or os.path.splitext(os.path.basename(args.input))[0])

    img = Image.open(args.input)
    l_img, a_img = split_luminance_and_alpha(img)
    if args.width or args.height:
        # Preserve aspect if only one dimension provided
        w, h = l_img.size
        nw = args.width or int(round((args.height / h) * w))
        nh = args.height or int(round((args.width / w) * h))
        l_img = l_img.resize((nw, nh), Image.NEAREST)
        if a_img is not None:
            a_img = a_img.resize((nw, nh), Image.NEAREST)

    # Ensure even width for nibble packing; pad by 1 pixel if needed
    w, h = l_img.size
    if (w % 2) != 0:
        padded_l = Image.new("L", (w + 1, h), color=0)
        padded_l.paste(l_img, (0, 0))
        l_img = padded_l
        if a_img is not None:
            padded_a = Image.new("L", (w + 1, h), color=0)
            padded_a.paste(a_img, (0, 0))
            a_img = padded_a

    rows_4bpp = quantize_4bpp_gray(l_img, dither=args.dither, alpha=a_img)
    packed = pack_nibbles(rows_4bpp)
    c_src = emit_c_array(packed, var, two_d=(args.style == "2d"), const=args.const, static=args.static)

    if args.out:
        with open(args.out, "w") as f:
            f.write(c_src)
        print(f"Wrote {args.out} with variable '{var}' ({len(packed)}x{len(packed[0])} bytes)")
    else:
        print(c_src)


if __name__ == "__main__":
    main()
