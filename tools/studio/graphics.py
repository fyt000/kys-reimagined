import cv2
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

from tools.studio.lettering import font

W = 1920
H = 1080
GOLD = "#f5d794"
CREAM = "#fff5dc"
MIST = "#bbdfdb"
INK = (8, 16, 21)
G = (231, 196, 125)
KAI = "kai"


def sat(t):
    return min(1.0, max(0.0, t))


def soft(t):
    t = sat(t)
    return t * t * (3 - 2 * t)


def phase(t, a, b, rise=12, fall=12):
    return soft((t - a) / rise) * soft((b - t) / fall)


def ease(t):
    return 1 - (1 - sat(t)) ** 3.25


def rgba(im):
    return im.convert("RGBA")


def new(w, h, color=(0, 0, 0, 0)):
    return Image.new("RGBA", (int(w), int(h)), color)


def crop_alpha(im):
    return im.crop(im.getbbox())


def resize(im, w, h):
    return im.resize((round(w), round(h)), Image.Resampling.LANCZOS)


def center(im, b, x, y):
    im.alpha_composite(b, dest=(round(x - b.width * 0.5), round(y - b.height * 0.5)))


def shadow(im, r=5, dx=1, dy=4, strength=0.88, c=(2, 8, 11)):
    m = int(max(r * 3 + abs(dx) + 2, r * 3 + abs(dy) + 2))
    s = new(im.width + 2 * m, im.height + 2 * m, c + (0,))
    a = Image.new("L", s.size)
    a.paste(im.getchannel("A"), (m + dx, m + dy))
    a = a.filter(ImageFilter.GaussianBlur(r))
    s.putalpha(a.point(lambda v: round(min(255, v * strength))))
    s.alpha_composite(im, dest=(m, m))
    return s


def text_art(txt, size=46, ft="serif", weight=600, tracking=2, color=CREAM, stroke=0, accent=()):
    fontface = font(ft, round(size * 2), weight)
    body = new(int(size * (len(txt) + 5) * 2 + tracking * len(txt) * 2), int(size * 4.3))
    draw = ImageDraw.Draw(body)
    x = size
    for i, ch in enumerate(txt):
        col = (
            GOLD
            if any(key in txt and txt.index(key) <= i < txt.index(key) + len(key) for key in accent)
            else color
        )
        draw.text(
            (round(x), size * 2),
            ch,
            font=fontface,
            fill=col,
            anchor="lm",
            stroke_width=int(stroke * 2),
            stroke_fill="#192021",
        )
        x += fontface.getlength(ch) + tracking * 2
    img = crop_alpha(body)
    return resize(img, max(1, img.width / 2), max(1, img.height / 2))


def cvim(im):
    return np.ascontiguousarray(np.asarray(rgba(im))[:, :, [2, 1, 0, 3]])


def imgcv(x):
    return Image.fromarray(cv2.cvtColor(x, cv2.COLOR_BGRA2RGBA if x.shape[2] == 4 else cv2.COLOR_BGR2RGB))


def tex(im):
    # Store premultiplied color plus a matching inverse matte for frame blending.
    ar = cvim(im) if not isinstance(im, np.ndarray) else im
    col = ar[:, :, :3].copy()
    matte = np.repeat(ar[:, :, 3:4], 3, axis=2)
    return cv2.multiply(col, matte, scale=1 / 255), 255 - matte


def paste(x, buf, px, py, fade=1, scale=1):
    if fade <= 0.001:
        return
    color, inv = buf
    h, w = color.shape[:2]
    if abs(scale - 1) > 0.0006:
        shape = (max(1, round(w * scale)), max(1, round(h * scale)))
        color = cv2.resize(color, shape, interpolation=cv2.INTER_CUBIC)
        inv = cv2.resize(inv, shape, interpolation=cv2.INTER_LINEAR)
        h, w = color.shape[:2]
    ix, iy = round(px - w * 0.5), round(py - h * 0.5)
    x0 = max(0, ix)
    y0 = max(0, iy)
    x1 = min(ix + w, x.shape[1])
    y1 = min(iy + h, x.shape[0])
    if x1 <= x0 or y1 <= y0:
        return
    region = x[y0:y1, x0:x1]
    cut = np.s_[y0 - iy : y1 - iy, x0 - ix : x1 - ix]
    result = cv2.add(cv2.multiply(region, inv[cut], scale=1 / 255), color[cut])
    if fade >= 0.999:
        region[:] = result
    else:
        cv2.addWeighted(region, 1 - fade, result, fade, 0, dst=region)


def gradient(w, h, f, c=(4, 14, 18)):
    xx, yy = np.meshgrid(np.linspace(0, 1, w, dtype="f"), np.linspace(0, 1, h, dtype="f"))
    a = Image.fromarray(np.uint8(np.clip(f(xx, yy) * 255, 0, 255)))
    im = new(w, h, tuple(c) + (255,))
    im.putalpha(a)
    return im


def smoothline(draw, x, y, w, col=(233, 196, 130), alpha=205, reverse=False):
    for i in range(w):
        u = i / (w - 1)
        if reverse:
            u = 1 - u
        draw.point((x + i, y), fill=(*col, int(alpha * u**0.71)))


def diamond(d, x, y, w=6, fill=(*G, 237)):
    d.polygon([(x - w, y), (x, y - round(w * 0.7)), (x + w, y), (x, y + round(w * 0.7))], fill=fill)


def ruled(im, dist=32, span=100):
    panel = new(im.width + dist * 2 + span * 2 + 12, im.height + 16)
    center(panel, im, panel.width / 2, panel.height / 2)
    d = ImageDraw.Draw(panel)
    for i in (0, 1):
        y = panel.height // 2
        smoothline(d, 0 if i == 0 else panel.width - span, y, span, alpha=203, reverse=i == 1)
        diamond(d, span + 4 if i == 0 else panel.width - span - 5, y, 6)
    return panel
