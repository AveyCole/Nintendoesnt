import sys
from PIL import Image, ImageDraw, ImageFilter
S = 1024
out_ico, out_png = sys.argv[1], sys.argv[2]
CYAN = (52, 190, 237); CYAN_D = (20, 140, 200); GRAY = (120, 128, 140)

img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
# soft shadow
sh = Image.new("RGBA", (S, S), (0, 0, 0, 0))
ImageDraw.Draw(sh).rounded_rectangle((70, 90, S - 70, S - 50), 200, fill=(0, 0, 0, 110))
img.alpha_composite(sh.filter(ImageFilter.GaussianBlur(28)))
# tile: white -> light gray gradient with cyan rim
tile = Image.new("RGBA", (S, S), (0, 0, 0, 0))
grad = Image.new("RGBA", (S, S))
gd = ImageDraw.Draw(grad)
for y in range(S):
    t = y / S; c = int(255 - 30 * t)
    gd.line((0, y, S, y), fill=(c, c, min(255, c + 4), 255))
mask = Image.new("L", (S, S), 0)
ImageDraw.Draw(mask).rounded_rectangle((60, 60, S - 60, S - 60), 190, fill=255)
tile.paste(grad, (0, 0), mask)
ImageDraw.Draw(tile).rounded_rectangle((60, 60, S - 60, S - 60), 190, outline=CYAN, width=34)
img.alpha_composite(tile)

d = ImageDraw.Draw(img)
relay = (S // 2, 400)
left, right = (285, 700), (S - 285, 700)
# links (arcs drawn as thick lines with dots)
for p in (left, right):
    d.line((p, relay), fill=CYAN, width=44)
# signal waves above relay
for r, w in ((150, 30), (215, 26)):
    d.arc((relay[0] - r, relay[1] - r, relay[0] + r, relay[1] + r), 220, 320, fill=CYAN_D, width=w)
# relay node
R = 92
d.ellipse((relay[0] - R, relay[1] - R, relay[0] + R, relay[1] + R), fill=CYAN, outline=(255, 255, 255), width=18)
# two consoles: upright rounded slabs with a disc-slot line
for (cx, cy) in (left, right):
    w, h = 120, 230
    box = (cx - w // 2, cy - h // 2, cx + w // 2, cy + h // 2)
    d.rounded_rectangle(box, 34, fill=(250, 250, 252), outline=GRAY, width=14)
    d.line((cx, cy - h // 2 + 45, cx, cy + h // 2 - 45), fill=CYAN, width=12)

img.resize((256, 256), Image.LANCZOS).save(out_png)
img.save(out_ico, sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
