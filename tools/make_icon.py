"""Draws the app icon at every size and writes assets/app.ico (PNG frames).

Same mark as ui::app_mark (src/manager/ui/theme_frames.cpp): a dark disc, a double gold ring, a small gem on top and
an original tree drawn from six curves (kTree). The curve data below is copied from there; change both together.
Run: python tools/make_icon.py [--preview out.png]     (needs Pillow)
"""
import io, struct, sys
from PIL import Image, ImageDraw, ImageFilter

# (x[4], y[4], width) in units of the mark's radius; the last three are drawn mirrored as well.
TREE = [
    ([0, 0, 0, 0], [0.66, 0.40, 0.20, -0.10], 0.085),
    ([0, 0, 0, 0], [-0.10, -0.28, -0.44, -0.58], 0.040),
    ([-0.58, -0.40, 0.40, 0.58], [-0.10, -0.66, -0.66, -0.10], 0.075),
    ([0, -0.14, -0.34, -0.50], [0.16, 0.04, 0.00, -0.12], 0.050),
    ([0, -0.06, -0.17, -0.27], [-0.02, -0.20, -0.30, -0.42], 0.045),
    ([0, -0.10, -0.22, -0.36], [0.66, 0.72, 0.74, 0.68], 0.050),
]
GOLD = (0xF1, 0xD9, 0x8F, 255)
ACCENT = (0xD9, 0xB6, 0x5A, 255)
PRESS = (0xA8, 0x88, 0x3C, 255)
DISC = (0x0F, 0x0B, 0x08, 255)


def bezier(p, n=40):
    out = []
    for i in range(n + 1):
        t = i / n
        a, b, c, d = (1 - t) ** 3, 3 * t * (1 - t) ** 2, 3 * t * t * (1 - t), t ** 3
        out.append((a * p[0][0] + b * p[1][0] + c * p[2][0] + d * p[3][0], a * p[0][1] + b * p[1][1] + c * p[2][1] + d * p[3][1]))
    return out


def stroke(d, pts, width, color):
    d.line(pts, fill=color, width=max(1, round(width)), joint="curve")
    r = max(1, round(width)) / 2
    for x, y in (pts[0], pts[-1]):
        d.ellipse((x - r, y - r, x + r, y + r), fill=color)


def tree_layer(S, c, r, widen, color):
    im = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    for i, (xs, ys, w) in enumerate(TREE):
        for sign in (1, -1):
            if i < 3 and sign < 0:
                continue
            pts = bezier([(c + sign * x * r, c + y * r) for x, y in zip(xs, ys)])
            stroke(d, pts, max(1.0, w * r * widen), color)
    return im


def render(size):
    S = size * 4
    c, r = S / 2, S / 2 * 0.94
    im = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.ellipse((c - r * 0.90, c - r * 0.90, c + r * 0.90, c + r * 0.90), fill=DISC)
    d.ellipse((c - r * 0.90, c - r * 0.90, c + r * 0.90, c + r * 0.90), outline=GOLD, width=max(2, round(r * 0.075)))
    d.ellipse((c - r * 0.78, c - r * 0.78, c + r * 0.78, c + r * 0.78), outline=PRESS, width=max(1, round(r * 0.03)))
    glow = tree_layer(S, c, r, 2.6, ACCENT[:3] + (70,)).filter(ImageFilter.GaussianBlur(r * 0.05))
    im.alpha_composite(glow)
    im.alpha_composite(tree_layer(S, c, r, 1.0, GOLD))
    g = max(2.0, r * 0.07) * 1.4
    gx, gy = c, c - r * 0.90
    d = ImageDraw.Draw(im)
    d.polygon([(gx, gy - g), (gx + g, gy), (gx, gy + g), (gx - g, gy)], fill=GOLD)
    return im.resize((size, size), Image.LANCZOS)


def main():
    sizes = [16, 24, 32, 48, 64, 128, 256]
    frames = []
    for s in sizes:
        buf = io.BytesIO()
        render(s).save(buf, "PNG")
        frames.append(buf.getvalue())
    out = bytearray(struct.pack("<HHH", 0, 1, len(sizes)))
    offset = 6 + 16 * len(sizes)
    for s, f in zip(sizes, frames):
        out += struct.pack("<BBBBHHII", 0 if s >= 256 else s, 0 if s >= 256 else s, 0, 0, 1, 32, len(f), offset)
        offset += len(f)
    for f in frames:
        out += f
    with open("assets/app.ico", "wb") as fh:
        fh.write(out)
    if "--preview" in sys.argv:
        render(256).save(sys.argv[sys.argv.index("--preview") + 1])


main()
