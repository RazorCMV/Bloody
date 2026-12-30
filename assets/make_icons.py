"""Draws the two logos and writes them as .ico files next to this script."""
import os
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
S = 1024
RED, DARK_RED, INK, PALE = (240, 82, 91, 255), (150, 22, 34, 255), (25, 11, 13, 255), (244, 233, 231, 255)

def bezier(a, b, c, d, n=60):
    for i in range(n + 1):
        t = i / n
        u = 1 - t
        yield tuple(u**3 * a[k] + 3 * u * u * t * b[k] + 3 * u * t * t * c[k] + t**3 * d[k] for k in (0, 1))

def drop(cx, top, r):
    """A drop: a point at the top, round underneath."""
    cy = top + r * 1.75
    left = list(bezier((cx, top), (cx - r * 0.35, top + r * 0.6), (cx - r, cy - r * 0.6), (cx - r, cy)))
    under = list(bezier((cx - r, cy), (cx - r, cy + r * 1.33), (cx + r, cy + r * 1.33), (cx + r, cy)))
    right = [(2 * cx - x, y) for x, y in reversed(left)]
    return left + under + right

def shade(shape, top, bottom):
    """The shape `shape` draws, filled with a top-to-bottom gradient."""
    mask = Image.new("L", (S, S))
    shape(ImageDraw.Draw(mask))
    box = mask.getbbox()
    ramp = Image.new("RGBA", (S, S))
    d = ImageDraw.Draw(ramp)
    for y in range(box[1], box[3] + 1):
        t = (y - box[1]) / max(1, box[3] - box[1])
        d.line((0, y, S, y), fill=tuple(round(top[i] + (bottom[i] - top[i]) * t) for i in range(4)))
    out = Image.new("RGBA", (S, S))
    out.paste(ramp, (0, 0), mask)
    return out

LIGHT, DEEP = (255, 112, 112, 255), (178, 24, 44, 255)

def notes(small):
    """A drop with lines of writing in it, the whole drop centred in the square."""
    im = Image.new("RGBA", (S, S))
    r = 348 if small else 312
    top = (S - r * 2.75) / 2
    im.alpha_composite(shade(lambda d: d.polygon(drop(S / 2, top, r), fill=255), LIGHT, DEEP))
    d = ImageDraw.Draw(im)
    widths = (420, 280) if small else (390, 390, 250)
    tall, gap = (104, 70) if small else (66, 54)
    y = top + r * 1.75 + 30 - (len(widths) * tall + (len(widths) - 1) * gap) / 2
    left = S / 2 - widths[0] / 2
    for w in widths:
        d.rounded_rectangle((left, y, left + w, y + tall), radius=tall / 2, fill=PALE)
        y += tall + gap
    return im

def files(small):
    im = Image.new("RGBA", (S, S))
    m = 24 if small else 64
    back = lambda d: (d.rounded_rectangle((m, 130, 480, 460), radius=80, fill=255),
                      d.rounded_rectangle((m, 230, S - m, 700), radius=80, fill=255))
    front = lambda d: d.rounded_rectangle((m, 320, S - m, 900), radius=100, fill=255)
    im.alpha_composite(shade(back, (168, 30, 48, 255), (105, 12, 26, 255)))
    im.alpha_composite(shade(front, LIGHT, DEEP))
    r = 150 if small else 112
    ImageDraw.Draw(im).polygon(drop(S / 2, (320 + 900) / 2 - r * 2.75 / 2 - 10, r), fill=PALE)
    return im

SIZES = (16, 20, 24, 32, 40, 48, 64, 128, 256)
for name, art in (("bloodynotes", notes), ("bloodyfiles", files)):
    frames = [art(n <= 32).resize((n, n), Image.LANCZOS) for n in SIZES]
    frames[-1].save(os.path.join(HERE, name + ".ico"), sizes=[(n, n) for n in SIZES], append_images=frames[:-1])
    frames[-1].save(os.path.join(HERE, name + ".png"))
