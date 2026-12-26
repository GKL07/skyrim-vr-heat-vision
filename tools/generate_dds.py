#!/usr/bin/env python3
"""Generate HeatVisionBeam.dds (uncompressed A8R8G8B8 DDS with mipmaps).

Creates a classic Superman-style glowing laser-beam texture:
  - U axis (horizontal): smooth radial beam falloff (white-hot core in center
    fading through blazing crimson to transparent soft outer halo).
  - V axis (vertical / along beam length): subtle high-energy plasma striations
    that tile seamlessly along the beam, with a slight taper at the very start.

Using uncompressed BGRA (A8R8G8B8) DDS guarantees 100% DX11/Skyrim VR
compatibility with zero compression banding on additive glow gradients.
"""

from __future__ import annotations

import argparse
import math
import random
import struct
import sys
from pathlib import Path


def generate_base_level(width: int, height: int) -> bytearray:
    buf = bytearray(width * height * 4)
    for y in range(height):
        v = y / float(height)
        # Subtle seamless energy ripple along beam length (tiles cleanly at v=0..1)
        ripple = (
            0.90
            + 0.06 * math.sin(v * math.tau * 3.0)
            + 0.04 * math.sin(v * math.tau * 7.0 + 1.1)
        )
        for x in range(width):
            # Distance from center across width (0 at center, 1 at edges)
            u = (x + 0.5) / float(width)
            d = abs(u * 2.0 - 1.0)

            # Blazing white-hot core + rich crimson halo
            core = math.exp(-((d / 0.22) ** 2.4))
            mid = math.exp(-((d / 0.52) ** 2.0))
            outer = max(0.0, 1.0 - d) ** 2.6

            # RGB (grayscale-white core tinted warm red/orange so BSEffectShaderProperty
            # emissiveColor can cleanly tint it to any color from HeatVisionVR.ini!)
            r = min(1.0, (core * 1.0 + mid * 0.95 + outer * 0.65) * ripple)
            g = min(1.0, (core * 0.92 + mid * 0.22 + outer * 0.05) * ripple)
            b = min(1.0, (core * 0.85 + mid * 0.10 + outer * 0.02) * ripple)
            a = min(1.0, (core * 1.0 + mid * 0.78 + outer * 0.45) * ripple)

            # Force clean zero alpha at the extreme left/right U edges (no seam)
            if x == 0 or x == width - 1:
                r = g = b = a = 0.0

            idx = (y * width + x) * 4
            # DDS A8R8G8B8 little-endian byte order: B, G, R, A
            buf[idx + 0] = int(round(b * 255.0))
            buf[idx + 1] = int(round(g * 255.0))
            buf[idx + 2] = int(round(r * 255.0))
            buf[idx + 3] = int(round(a * 255.0))
    return buf


def generate_mist(width: int, height: int) -> bytearray:
    """Seamless layers of turbulent vapor, with transparent outer edges."""
    rng = random.Random(637)
    grids = [[[rng.uniform(-1, 1) for _ in range(n)] for _ in range(n)] for n in (4, 8, 16, 32, 64)]

    def sample(grid, u, v):
        n = len(grid)
        x, y = (u % 1) * n, (v % 1) * n
        i, j = int(x), int(y)
        fx, fy = x - i, y - j
        fx, fy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
        a, b = grid[j], grid[(j + 1) % n]
        k = (i + 1) % n
        return (a[i] * (1 - fx) + a[k] * fx) * (1 - fy) + (b[i] * (1 - fx) + b[k] * fx) * fy

    buf = bytearray()
    for y in range(height):
        v = y / height
        for x in range(width):
            u = x / (width - 1)
            warp = u + 0.14 * sample(grids[0], u, v)
            density = sum(sample(g, warp, v) * 0.56 ** i for i, g in enumerate(grids))
            edge = (4 * u * (1 - u)) ** 1.8
            wisp = math.exp(-((density - 0.16) / 0.27) ** 2)
            alpha = edge * min(1, max(0, 0.34 + 0.44 * density + 0.38 * wisp))
            buf.extend((190, 228, 255, round(alpha * 255)))
    return buf


def downsample_box(src: bytearray, w: int, h: int) -> tuple[bytearray, int, int]:
    nw = max(1, w // 2)
    nh = max(1, h // 2)
    dst = bytearray(nw * nh * 4)
    for y in range(nh):
        y0 = min(h - 1, y * 2)
        y1 = min(h - 1, y * 2 + 1)
        for x in range(nw):
            x0 = min(w - 1, x * 2)
            x1 = min(w - 1, x * 2 + 1)
            i00 = (y0 * w + x0) * 4
            i10 = (y0 * w + x1) * 4
            i01 = (y1 * w + x0) * 4
            i11 = (y1 * w + x1) * 4
            di = (y * nw + x) * 4
            for c in range(4):
                dst[di + c] = (src[i00 + c] + src[i10 + c] + src[i01 + c] + src[i11 + c]) // 4
    return dst, nw, nh


def build_dds(width: int = 128, height: int = 256, *, mist: bool = False) -> bytes:
    mips: list[bytearray] = []
    cur = generate_mist(width, height) if mist else generate_base_level(width, height)
    cw, ch = width, height
    mips.append(cur)
    while cw > 1 or ch > 1:
        cur, cw, ch = downsample_box(cur, cw, ch)
        mips.append(cur)

    mip_count = len(mips)

    # DDS_HEADER (124 bytes)
    dw_size = 124
    # DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH | DDSD_PITCH | DDSD_PIXELFORMAT | DDSD_MIPMAPCOUNT
    dw_flags = 0x1 | 0x2 | 0x4 | 0x8 | 0x1000 | 0x20000
    dw_pitch = width * 4
    dw_depth = 0
    reserved1 = (0,) * 11

    # DDS_PIXELFORMAT (32 bytes): DDPF_ALPHAPIXELS | DDPF_RGB (0x41), 32-bit BGRA
    pf_size = 32
    pf_flags = 0x41
    pf_fourcc = 0
    pf_rgb_bits = 32
    pf_r_mask = 0x00FF0000
    pf_g_mask = 0x0000FF00
    pf_b_mask = 0x000000FF
    pf_a_mask = 0xFF000000

    # DDSCAPS_COMPLEX | DDSCAPS_MIPMAP | DDSCAPS_TEXTURE
    dw_caps = 0x8 | 0x400000 | 0x1000

    header = struct.pack(
        "<4s7I11I13I",
        b"DDS ",
        dw_size,
        dw_flags,
        height,
        width,
        dw_pitch,
        dw_depth,
        mip_count,
        *reserved1,
        pf_size,
        pf_flags,
        pf_fourcc,
        pf_rgb_bits,
        pf_r_mask,
        pf_g_mask,
        pf_b_mask,
        pf_a_mask,
        dw_caps,
        0,  # caps2
        0,  # caps3
        0,  # caps4
        0,  # reserved2
    )
    assert len(header) == 128, f"DDS header must be 128 bytes, got {len(header)}"
    return header + b"".join(mips)


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate HeatVisionBeam.dds")
    parser.add_argument(
        "-o",
        "--output",
        type=Path,
        default=Path("dist/Textures/Magic/HeatVisionVR/HeatVisionBeam.dds"),
        help="Output path for the generated .dds",
    )
    args = parser.parse_args()

    dds = build_dds(128, 256)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(dds)
    print(f"[OK] Wrote {args.output} ({len(dds)} bytes, 128x256 A8R8G8B8 with full mipchain)")
    mist = build_dds(128, 256, mist=True)
    mist_path = args.output.with_name("HeatVisionMist.dds")
    mist_path.write_bytes(mist)
    print(f"[OK] Wrote {mist_path} ({len(mist)} bytes, tiled vapor with full mipchain)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
