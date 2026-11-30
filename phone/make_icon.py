"""Draws Signal's Desk icons: a blue speech bubble with three dots.

Writes icon_64x50.bmp, icon_25x20.bmp and their masks (24-bit BMPs, like the
other projects; SDK convention: mask black = icon, white = transparent).
Needs Pillow. Run: python make_icon.py
"""

from PIL import Image, ImageDraw

BLUE = (58, 118, 240)
WHITE = (255, 255, 255)
SCALE = 8   # draw big, then shrink, for smooth edges


def bubble(w, h):
    W, H = w * SCALE, h * SCALE
    shape = Image.new('L', (W, H), 0)
    d = ImageDraw.Draw(shape)
    m = W // 16
    body = (m, m, W - m, int(H * 0.78))
    d.rounded_rectangle(body, radius=(body[3] - body[1]) // 2, fill=255)
    tail_x = int(W * 0.28)
    d.polygon([(tail_x, body[3] - SCALE * 2), (tail_x + W // 8, body[3] - SCALE * 2),
               (tail_x - W // 14, H - m)], fill=255)
    shape = shape.resize((w, h), Image.LANCZOS)
    alpha = shape.point(lambda v: 255 if v >= 110 else 0)

    img = Image.new('RGB', (w, h), WHITE)
    img.paste(BLUE, mask=alpha)
    d = ImageDraw.Draw(img)
    cy = int(h * 0.78 / 2) + max(1, h // 25)
    r = max(1, w // 22)
    for i in (-1, 0, 1):
        cx = w // 2 + i * (w // 5)
        d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=WHITE)
    mask = alpha.point(lambda v: 0 if v else 255).convert('RGB')
    return img, mask


for w, h in ((64, 50), (25, 20)):
    img, mask = bubble(w, h)
    img.save('icon_%dx%d.bmp' % (w, h))
    mask.save('icon_%dx%d_mask.bmp' % (w, h))
print('ok')
