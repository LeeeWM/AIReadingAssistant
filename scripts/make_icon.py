#!/usr/bin/env python3
"""Generate the ReadingAssistant application icon.

Single source of truth for the icon artwork: the geometry and palette below are
drawn in a 1024x1024 design space, supersampled, and downsampled with Lanczos so
every size is smooth. Small sizes get their own optical variant (thicker shapes,
no fine detail) instead of being blurry rescales of the big one.

Outputs (both committed):
  src/app/app.ico                                       16..256 multi-size icon
  docs/design-brief/images/round2/icon-preview.png      dark/light preview sheet

Usage:
  python scripts/make_icon.py                 # rebuild the .ico and the preview
  python scripts/make_icon.py --preview-only  # only refresh the preview sheet
  python scripts/make_icon.py --sizes 16,32   # preview columns (default: 16..256)

Only Pillow + numpy are used (no SVG renderer, no network); re-color the icon by
editing PALETTE and rerunning.
"""

from __future__ import annotations

import argparse
import io
import struct
from dataclasses import dataclass
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
ICO_PATH = ROOT / "src" / "app" / "app.ico"
PREVIEW_PATH = ROOT / "docs" / "design-brief" / "images" / "round2" / "icon-preview.png"

# Sizes compiled into the .ico, so Windows can pick a native size for the tray
# (16/20/24/32 at 100-200% DPI) and for the taskbar/window (32/48).
ICO_SIZES = (16, 20, 24, 32, 40, 48, 64, 128, 256)
PREVIEW_SIZES = (16, 24, 32, 48, 128, 256)

# Design space. Every coordinate below is a fraction of this box.
DESIGN = 1024.0

# Taskbar colours the preview sheet is drawn on (Windows 11 light / dark).
PREVIEW_BACKGROUNDS = (
    ("dark taskbar  #202020", (32, 32, 32)),
    ("light taskbar #f3f3f3", (243, 243, 243)),
)


# ----------------------------------------------------------------------------
# Palette: edit here to re-color the icon, then rerun the script.
# ----------------------------------------------------------------------------
@dataclass(frozen=True)
class Palette:
    tile_top: tuple[int, int, int] = (0x1F, 0x8A, 0x6C)  # emerald, lit side
    tile_bottom: tuple[int, int, int] = (0x0B, 0x35, 0x2A)  # deep green, shadow side
    tile_rim: tuple[int, int, int] = (0xC4, 0xF6, 0xE6)  # hairline inside the tile edge
    tile_rim_alpha: float = 0.30
    # Each page is an (outer, gutter) pair: the paper is lit at its outer edge and
    # falls into shade towards the binding.
    page_left: tuple[tuple[int, int, int], tuple[int, int, int]] = (
        (0xC0, 0xF6, 0xE5), (0x9E, 0xE9, 0xD0))
    page_right: tuple[tuple[int, int, int], tuple[int, int, int]] = (
        (0x97, 0xE5, 0xCA), (0x74, 0xD4, 0xB6))
    shadow: tuple[int, int, int] = (0x04, 0x18, 0x13)  # contact shadow under the book
    lens_ring: tuple[int, int, int] = (0xF4, 0xFE, 0xFA)  # magnifier ring, lit side
    lens_ring_end: tuple[int, int, int] = (0xC6, 0xF0, 0xE2)  # magnifier ring, shade side


PALETTE = Palette()


# ----------------------------------------------------------------------------
# Small geometry helpers (design units, y grows downwards).
# ----------------------------------------------------------------------------
def quad(p0, ctrl, p1, steps=32):
    """Sample the quadratic Bezier p0 -> ctrl -> p1 as a polygon."""
    out = []
    for i in range(steps + 1):
        t = i / steps
        u = 1.0 - t
        out.append((
            u * u * p0[0] + 2 * u * t * ctrl[0] + t * t * p1[0],
            u * u * p0[1] + 2 * u * t * ctrl[1] + t * t * p1[1],
        ))
    return out


# ----------------------------------------------------------------------------
# Compositing (float RGBA, Porter-Duff "over").
# ----------------------------------------------------------------------------
def _blend(dst: np.ndarray, color, alpha: np.ndarray) -> None:
    """Composite a colour with the given coverage array over dst (in place).

    `color` is either an (r, g, b) tuple or an (h, w, 3) array in 0..255.
    """
    a = np.clip(alpha, 0.0, 1.0).astype(np.float32)
    da = dst[..., 3]
    out_a = a + da * (1.0 - a)
    safe = np.where(out_a > 1e-6, out_a, 1.0)
    if isinstance(color, np.ndarray) and color.ndim == 3:
        rgb = color / 255.0
        for channel in range(3):
            dst[..., channel] = (rgb[..., channel] * a + dst[..., channel] * da * (1.0 - a)) / safe
    else:
        for channel, value in enumerate(color[:3]):
            dst[..., channel] = (value / 255.0 * a + dst[..., channel] * da * (1.0 - a)) / safe
    dst[..., 3] = out_a


def _gradient(shape, top, bottom, diagonal=0.30) -> np.ndarray:
    """RGB (0..255) gradient across the design box: `top` at the top-left corner,
    `bottom` at the bottom-right, so the tile is lit from one side instead of
    banded."""
    h, w = shape
    yy = np.linspace(0.0, 1.0, h, dtype=np.float32)[:, None]
    xx = np.linspace(0.0, 1.0, w, dtype=np.float32)[None, :]
    t = np.clip((1.0 - diagonal) * yy + diagonal * xx, 0.0, 1.0)[..., None]
    return (np.asarray(top, dtype=np.float32) * (1.0 - t)
            + np.asarray(bottom, dtype=np.float32) * t)


def _ramp(shape, color_at_x, x0: float, x1: float) -> np.ndarray:
    """RGB ramp `color_at_x` as a horizontal gradient between design x0 and x1,
    used to shade a page from its lit outer edge into the gutter."""
    _, w = shape
    xx = np.linspace(0.0, DESIGN, w, dtype=np.float32)[None, :]
    t = np.clip((xx - x0) / (x1 - x0), 0.0, 1.0)[..., None]
    start = np.asarray(color_at_x[0], dtype=np.float32)
    end = np.asarray(color_at_x[1], dtype=np.float32)
    row = start * (1.0 - t) + end * t
    return np.repeat(row, shape[0], axis=0)


# ----------------------------------------------------------------------------
# Coverage masks: rasterize paths on the (supersampled) canvas.
# ----------------------------------------------------------------------------
def _mask(size, draw_fn) -> np.ndarray:
    img = Image.new("L", (size, size), 0)
    draw_fn(ImageDraw.Draw(img), size / DESIGN)
    return np.asarray(img, dtype=np.float32) / 255.0


def _rounded_mask(size, inset: float, radius: float):
    def draw(d: ImageDraw.ImageDraw, s: float):
        d.rounded_rectangle([inset * s, inset * s, (DESIGN - inset) * s, (DESIGN - inset) * s],
                            radius=radius * s, fill=255)

    return _mask(size, draw)


def _polygon_mask(size, polygons):
    def draw(d: ImageDraw.ImageDraw, s: float):
        for points in polygons:
            d.polygon([(x * s, y * s) for x, y in points], fill=255)

    return _mask(size, draw)


# ----------------------------------------------------------------------------
# The artwork.
# ----------------------------------------------------------------------------
@dataclass(frozen=True)
class Style:
    """Per-size-class optical adjustments (all fractions of the 1024 design box).

    Enlarging a stroke or dropping a detail for the 16/32px renders is a matter of
    editing one number here, not of rescaling the artwork.
    """

    page_gap: float  # half-gap between the two pages at the gutter
    ring_width: float  # magnifier ring thickness
    handle_width: float
    rim_width: float  # hairline inside the tile edge (0 = off)
    lens_center: tuple[float, float]  # lens centre
    lens_radius: float  # lens outer radius (before the ring is added)
    handle_end: tuple[float, float]  # far end of the magnifier handle
    draw_book: bool = True  # keep the book behind the magnifier
    shadow_alpha: float = 0.0  # contact shadow under the book (0 = off)


# 16/20/24px: the book drops out and the magnifier grows, so the silhouette stays
# readable in a taskbar row. 32/40px: chunky magnifier over a simplified book.
# 48px+: full artwork with the page shading, contact shadow and tile rim light.
STYLES = {
    "tiny": Style(page_gap=0.060, ring_width=0.098, handle_width=0.112, rim_width=0.0,
                  lens_center=(0.448, 0.432), lens_radius=0.262, handle_end=(0.840, 0.816),
                  draw_book=False),
    "small": Style(page_gap=0.030, ring_width=0.078, handle_width=0.088, rim_width=0.0,
                   lens_center=(0.600, 0.392), lens_radius=0.190, handle_end=(0.856, 0.648)),
    "full": Style(page_gap=0.020, ring_width=0.052, handle_width=0.062, rim_width=0.014,
                  lens_center=(0.616, 0.390), lens_radius=0.186, handle_end=(0.862, 0.636),
                  shadow_alpha=0.34),
}


def style_for(px: int) -> Style:
    if px <= 24:
        return STYLES["tiny"]
    if px <= 40:
        return STYLES["small"]
    return STYLES["full"]


# Tile: rounded square with a small transparent margin.
TILE_INSET = 0.024 * DESIGN
TILE_RADIUS = 0.225 * DESIGN

# Open book, mirrored across the gutter at x = DESIGN / 2. The outer edges slant
# outwards towards the bottom (it lies flat in perspective), the gutter is a
# valley, and the contours bow so the pages read as paper, not as a slab.
BOOK_OUTER_X_TOP = 0.196 * DESIGN
BOOK_OUTER_X_BOTTOM = 0.166 * DESIGN
BOOK_OUTER_TOP = 0.398 * DESIGN
BOOK_OUTER_BOTTOM = 0.700 * DESIGN
BOOK_INNER_TOP = 0.482 * DESIGN
BOOK_INNER_BOTTOM = 0.792 * DESIGN
BOOK_SAG_TOP = 0.030 * DESIGN
BOOK_SAG_BOTTOM = 0.036 * DESIGN


def _page_points(mirror: bool, gap: float):
    """One page of the open book as a closed polygon."""
    spine_x = DESIGN / 2 + (gap if mirror else -gap)
    outer_top_x = BOOK_OUTER_X_TOP if mirror else DESIGN - BOOK_OUTER_X_TOP
    outer_bottom_x = BOOK_OUTER_X_BOTTOM if mirror else DESIGN - BOOK_OUTER_X_BOTTOM

    inner_top = (spine_x, BOOK_INNER_TOP)
    inner_bottom = (spine_x, BOOK_INNER_BOTTOM)
    outer_top = (outer_top_x, BOOK_OUTER_TOP)
    outer_bottom = (outer_bottom_x, BOOK_OUTER_BOTTOM)
    top_ctrl = ((spine_x + outer_top_x) / 2,
                (BOOK_INNER_TOP + BOOK_OUTER_TOP) / 2 - BOOK_SAG_TOP)
    bottom_ctrl = ((spine_x + outer_bottom_x) / 2,
                   (BOOK_INNER_BOTTOM + BOOK_OUTER_BOTTOM) / 2 + BOOK_SAG_BOTTOM)

    return quad(inner_top, top_ctrl, outer_top) + quad(outer_bottom, bottom_ctrl, inner_bottom)


def render(px: int, palette: Palette = PALETTE) -> Image.Image:
    """Render the icon at `px` pixels (square), fully antialiased."""
    style = style_for(px)
    ss = 8 if px <= 64 else 4
    size = px * ss

    canvas = np.zeros((size, size, 4), dtype=np.float32)

    # 1. Tile: rounded square filled with the emerald-to-deep-green gradient.
    tile = _rounded_mask(size, TILE_INSET, TILE_RADIUS)
    tile_rgb = _gradient((size, size), palette.tile_top, palette.tile_bottom)
    canvas[..., :3] = tile_rgb / 255.0
    canvas[..., 3] = tile

    # 2. Rim light: a hairline just inside the tile edge, fading towards the bottom.
    if style.rim_width > 0:
        w = style.rim_width * DESIGN
        inner = _rounded_mask(size, TILE_INSET + w, TILE_RADIUS - w)
        rim = np.clip(tile - inner, 0.0, 1.0)
        fade = np.linspace(1.0, 0.10, size, dtype=np.float32)[:, None]
        _blend(canvas, palette.tile_rim, tile * rim * fade * palette.tile_rim_alpha)

    # 3. The open book: two pages, mirror images across the gutter. A soft contact
    #    shadow lifts the book off the tile, and each page is shaded towards the
    #    gutter so the paper looks curved instead of flat.
    if style.draw_book:
        gap = style.page_gap * DESIGN
        pages = [_page_points(mirror, gap) for mirror in (True, False)]
        if style.shadow_alpha > 0:
            shifted = [[(x + 0.010 * DESIGN, y + 0.018 * DESIGN) for x, y in page]
                       for page in pages]
            shadow = _polygon_mask(size, shifted) * tile
            _blend(canvas, palette.shadow, shadow * style.shadow_alpha)
        for page_points, colors in zip(pages, (palette.page_left, palette.page_right)):
            page = _polygon_mask(size, [page_points]) * tile
            outer_x = BOOK_OUTER_X_TOP if page_points[0][0] < DESIGN / 2 \
                else DESIGN - BOOK_OUTER_X_TOP
            _blend(canvas, _ramp((size, size), colors, outer_x, DESIGN / 2), page)

    # 4. Magnifier: the lens shows the tile through it (as if cut out of the book),
    #    then the ring and the handle are drawn on top with a slight gradient, so
    #    the metal reads as one lit object instead of a flat sticker.
    cx, cy = style.lens_center[0] * DESIGN, style.lens_center[1] * DESIGN
    r = style.lens_radius * DESIGN
    ring_w = style.ring_width * DESIGN
    handle_w = style.handle_width * DESIGN
    end = (style.handle_end[0] * DESIGN, style.handle_end[1] * DESIGN)

    def lens_disc(d: ImageDraw.ImageDraw, sc: float):
        d.ellipse([(cx - r) * sc, (cy - r) * sc, (cx + r) * sc, (cy + r) * sc], fill=255)

    _blend(canvas, tile_rgb, _mask(size, lens_disc) * tile)

    metal = _gradient((size, size), palette.lens_ring, palette.lens_ring_end, diagonal=0.55)

    def lens_ring(d: ImageDraw.ImageDraw, sc: float):
        rr = r + ring_w / 2
        d.ellipse([(cx - rr) * sc, (cy - rr) * sc, (cx + rr) * sc, (cy + rr) * sc],
                  outline=255, width=max(1, int(round(ring_w * sc))))

    _blend(canvas, metal, _mask(size, lens_ring) * tile)

    # Handle: starts on the ring, runs to `handle_end`, round-capped at both ends.
    dx, dy = end[0] - cx, end[1] - cy
    length = (dx * dx + dy * dy) ** 0.5
    ux, uy = dx / length, dy / length
    start = (cx + ux * (r + ring_w * 0.4), cy + uy * (r + ring_w * 0.4))
    cap = handle_w / 2

    def lens_handle(d: ImageDraw.ImageDraw, sc: float):
        d.line([start[0] * sc, start[1] * sc, end[0] * sc, end[1] * sc],
               fill=255, width=max(1, int(round(handle_w * sc))))
        for hx, hy in (start, end):
            d.ellipse([(hx - cap) * sc, (hy - cap) * sc,
                       (hx + cap) * sc, (hy + cap) * sc], fill=255)

    _blend(canvas, metal, _mask(size, lens_handle) * tile)

    # 5. Back to 8-bit RGBA and down to the target size with Lanczos.
    out = Image.fromarray((np.clip(canvas, 0.0, 1.0) * 255.0 + 0.5).astype(np.uint8))
    if size != px:
        out = out.resize((px, px), Image.LANCZOS)
    return out


# ----------------------------------------------------------------------------
# .ico writer: BMP entries for the small sizes, PNG for 256, written by hand so
# the per-size renders above are used instead of a resize of one master.
# ----------------------------------------------------------------------------
def _dib_entry(img: Image.Image) -> bytes:
    """32-bit bottom-up BITMAPINFOHEADER + XOR pixels + 1bpp AND mask."""
    w, h = img.size
    pixels = np.asarray(img.convert("RGBA"), dtype=np.uint8)
    header = struct.pack("<IiiHHIIiiII", 40, w, h * 2, 1, 32, 0, 0, 0, 0, 0, 0)
    xor = b"".join(pixels[y][:, [2, 1, 0, 3]].tobytes() for y in range(h - 1, -1, -1))
    stride = ((w + 31) // 32) * 4  # AND mask rows are 4-byte aligned
    and_rows = []
    for y in range(h - 1, -1, -1):
        alpha = pixels[y][:, 3]
        bits = bytearray(stride)
        for x in range(w):
            if alpha[x] < 128:  # transparent pixel for 1bpp consumers
                bits[x // 8] |= 0x80 >> (x % 8)
        and_rows.append(bytes(bits))
    return header + xor + b"".join(and_rows)


def _png_entry(img: Image.Image) -> bytes:
    buf = io.BytesIO()
    img.save(buf, format="PNG", optimize=True)
    data = buf.getvalue()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise RuntimeError("PNG encoding failed")
    return data


def write_ico(path: Path, images: dict[int, Image.Image]) -> None:
    entries = []
    for size in sorted(images):
        blob = _png_entry(images[size]) if size >= 256 else _dib_entry(images[size])
        entries.append((size, blob))
    offset = 6 + 16 * len(entries)
    directory = b""
    payload = b""
    for size, blob in entries:
        width = 0 if size >= 256 else size
        directory += struct.pack("<BBBBHHII", width, width, 0, 0, 1, 32, len(blob), offset)
        payload += blob
        offset += len(blob)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(struct.pack("<HHH", 0, 1, len(entries)) + directory + payload)


# ----------------------------------------------------------------------------
# Preview sheet: every size at its real pixel size on dark and light taskbars.
# ----------------------------------------------------------------------------
def build_preview(sizes=PREVIEW_SIZES, palette: Palette = PALETTE, scale: int = 2) -> Image.Image:
    rendered = {s: render(s, palette) for s in sizes}
    pad, gap, label_w = 22, 26, 152
    row_h = max(sizes) + gap + 18
    width = label_w + sum(s + gap for s in sizes) + pad
    height = pad + len(PREVIEW_BACKGROUNDS) * row_h + pad
    sheet = Image.new("RGB", (width * scale, height * scale), (26, 28, 27))
    draw = ImageDraw.Draw(sheet)

    y = pad
    for _, bg in PREVIEW_BACKGROUNDS:
        dark_bg = sum(bg) < 384
        draw.rectangle([0, (y - 10) * scale, width * scale, (y + row_h - gap) * scale], fill=bg)
        x = label_w
        for size in sizes:
            icon = rendered[size].resize((size * scale, size * scale), Image.NEAREST)
            sheet.paste(icon, (x * scale, (y + max(0, (max(sizes) - size) // 2)) * scale), icon)
            draw.text((x * scale, (y + max(sizes) + 6) * scale), f"{size}px",
                      fill=(160, 172, 168) if dark_bg else (96, 110, 106))
            x += size + gap
        y += row_h
    return sheet


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate the ReadingAssistant icon.")
    parser.add_argument("--preview-only", action="store_true",
                        help="only rebuild the preview sheet, leave app.ico untouched")
    parser.add_argument("--sizes", default="",
                        help="comma separated sizes for the preview sheet")
    args = parser.parse_args()

    if not args.preview_only:
        images = {size: render(size) for size in ICO_SIZES}
        write_ico(ICO_PATH, images)
        print(f"wrote {ICO_PATH.relative_to(ROOT)} ({', '.join(str(s) for s in ICO_SIZES)}; "
              f"{ICO_PATH.stat().st_size} bytes)")

    sizes = tuple(int(v) for v in args.sizes.split(",") if v.strip()) or PREVIEW_SIZES
    sheet = build_preview(sizes)
    PREVIEW_PATH.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(PREVIEW_PATH)
    print(f"wrote {PREVIEW_PATH.relative_to(ROOT)} ({sheet.width}x{sheet.height})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
