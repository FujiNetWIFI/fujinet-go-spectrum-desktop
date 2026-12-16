#!/usr/bin/env python3
"""Render the desktop icon set from the shared FujiNet Go launcher art.

The artwork (data/icons/src/fujinet-go-spectrum-foreground.png) is the exact
same transparent FujiNet mark the other desktop apps use -- byte-identical
to the siblings' copies -- composited over this product's own background,
so the whole family reads as one product line while each target still gets
a distinct badge.

The ZX Spectrum's (the user's brief, 2026-12-16: charcoal grey, the Spectrum
rainbow, a contrasting FujiNet mark):

  * Background #2E3034, a charcoal grey.
  * The Spectrum's rainbow flash across the bottom-right corner: four
    diagonal stripes, red #D8261C, yellow #F2C200, green #3E9C35, cyan
    #00A8D8 (the colours zxsession.h's ZX_SKIN_RAINBOW_* draw the cases' flash
    with).
  * The family mark recoloured through a two-stop gradient on its
    brightness: the white discs and lines stay a warm white #F4F4F0, the
    black centre disc becomes the rainbow's cyan, which is also the UI accent
    (ZXSESSION_ACCENT_RGB in core/include/zxsession.h).

Everything else about the composite (rounded-square mask, corner radius,
foreground zoom, output sizes) matches the sibling repos' own
tools/icons/make-icons.py exactly.

The results are committed (data/icons/hicolor/..., data/icons/*.icns,
frontends/windows/app.ico) so building the project needs no image tooling;
re-run this only when the artwork or background colour changes:

    python3 tools/icons/make-icons.py
"""

import sys
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[2]
FOREGROUND = ROOT / "data/icons/src/fujinet-go-spectrum-foreground.png"
OUTDIR = ROOT / "data/icons/hicolor"
ICNS_OUT = ROOT / "data/icons/fujinet-go-spectrum.icns"
ICO_OUT = ROOT / "frontends/windows/app.ico"

BACKGROUND = (0x2E, 0x30, 0x34, 0xFF)    # #2E3034, charcoal grey
MARK = (0xF4, 0xF4, 0xF0)                # the lines and discs, a warm white
PLATE = (0x00, 0xA8, 0xD8)               # the centre disc: the rainbow's cyan
STRIPES = ((0xD8, 0x26, 0x1C), (0xF2, 0xC2, 0x00), (0x3E, 0x9C, 0x35), (0x00, 0xA8, 0xD8))
STRIPE_W = 0.07                          # a stripe's width along the bottom edge
STRIPE_X0 = 0.50                         # where the first (red) meets the bottom edge
MASTER = 1024                            # render big, downsample with LANCZOS
CORNER_RADIUS = 0.22                     # fraction of the edge
FOREGROUND_ZOOM = 1.18                   # Android's mask crops; compensate a little
SIZES = (16, 24, 32, 48, 64, 128, 192, 256, 512)
ICNS_SIZES = (32, 64, 128, 256, 512, 1024)  # every size macOS's icns TOC references


def render_master() -> Image.Image:
    art = Image.open(FOREGROUND).convert("RGBA")
    # Recolour by brightness (the alpha channel is the mark's shape and must
    # not change): white -> MARK, black -> PLATE.
    r, g, b, a = art.split()
    lum = Image.merge("RGB", (r, g, b)).convert("L")
    chans = [lum.point(lambda v, lo=PLATE[i], hi=MARK[i]: int(lo + (hi - lo) * v / 255))
             for i in range(3)]
    art = Image.merge("RGBA", (*chans, a))

    # Rounded-square background on a transparent canvas, drawn at 4x and
    # downsampled so the corners are antialiased.
    scale = 4
    big = Image.new("RGBA", (MASTER * scale, MASTER * scale), (0, 0, 0, 0))
    draw = ImageDraw.Draw(big)
    draw.rounded_rectangle(
        (0, 0, MASTER * scale - 1, MASTER * scale - 1),
        radius=int(MASTER * scale * CORNER_RADIUS),
        fill=BACKGROUND,
    )
    # The rainbow: 45-degree bands from the bottom edge up to the right edge,
    # clipped to the rounded square below (the mask keeps the corner round).
    edge = MASTER * scale
    width = STRIPE_W * edge
    for i, colour in enumerate(STRIPES):
        start = STRIPE_X0 * edge + i * width * 1.15
        draw.polygon([(start, edge), (start + width, edge),
                      (edge, start + width), (edge, start)], fill=colour + (0xFF,))
    mask = Image.new("L", (edge, edge), 0)
    ImageDraw.Draw(mask).rounded_rectangle(
        (0, 0, edge - 1, edge - 1), radius=int(edge * CORNER_RADIUS), fill=255)
    big.putalpha(Image.composite(big.getchannel("A"), Image.new("L", (edge, edge), 0), mask))
    icon = big.resize((MASTER, MASTER), Image.LANCZOS)

    art_size = int(MASTER * FOREGROUND_ZOOM)
    art = art.resize((art_size, art_size), Image.LANCZOS)
    offset = (MASTER - art_size) // 2
    overlay = Image.new("RGBA", (MASTER, MASTER), (0, 0, 0, 0))
    overlay.paste(art, (offset, offset), art)

    # Keep the foreground inside the rounded silhouette.
    composed = Image.alpha_composite(icon, overlay)
    composed.putalpha(Image.composite(composed.getchannel("A"),
                                      Image.new("L", (MASTER, MASTER), 0),
                                      icon.getchannel("A")))
    return composed


def main() -> int:
    if not FOREGROUND.exists():
        print(f"missing artwork: {FOREGROUND}", file=sys.stderr)
        return 1

    master = render_master()
    for size in SIZES:
        out = OUTDIR / f"{size}x{size}" / "apps" / "fujinet-go-spectrum.png"
        out.parent.mkdir(parents=True, exist_ok=True)
        master.resize((size, size), Image.LANCZOS).save(out, optimize=True)
        print(f"wrote {out.relative_to(ROOT)}")

    # Pillow's ICNS writer works on any platform (no iconutil needed): it
    # just packs PNGs into the icns TOC. Pass every non-master size in
    # explicitly, LANCZOS-downsampled from the 1024 master like the hicolor
    # set above, so nothing gets a blurry re-resize from a smaller source.
    variants = [master.resize((size, size), Image.LANCZOS)
                for size in ICNS_SIZES if size != master.width]
    master.save(ICNS_OUT, format="ICNS", append_images=variants)
    print(f"wrote {ICNS_OUT.relative_to(ROOT)}")

    # The Windows .rc-embedded icon (frontends/windows/resource.rc's own
    # IDI_APPICON). Pillow's ICO writer packs whichever sizes are passed as
    # the `sizes` kwarg, resampling from `master` itself -- matching the
    # sibling repos' own app.ico (16x16 and 32x32, both 32bpp).
    ICO_OUT.parent.mkdir(parents=True, exist_ok=True)
    master.save(ICO_OUT, format="ICO", sizes=[(16, 16), (32, 32)])
    print(f"wrote {ICO_OUT.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
