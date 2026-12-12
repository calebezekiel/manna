# usage: art_grid.py img out x0 y0 x1 y1 [scale] : crop with labeled grid every 50 px (source coords)
import sys
from PIL import Image, ImageDraw, ImageFont
img, out = sys.argv[1], sys.argv[2]; x0, y0, x1, y1 = map(int, sys.argv[3:7]); sc = float(sys.argv[7]) if len(sys.argv) > 7 else 0.5
c = Image.open(img).convert('RGB').crop((x0, y0, x1, y1)); c = c.resize((int(c.width * sc), int(c.height * sc)))
d = ImageDraw.Draw(c); f = ImageFont.load_default()
for x in range((x0 // 50 + 1) * 50, x1, 50):
    X = (x - x0) * sc; d.line([(X, 0), (X, c.height)], fill=(255, 0, 0) if x % 100 == 0 else (120, 0, 0), width=1)
    if x % 100 == 0: d.text((X + 2, 2), str(x), fill=(255, 255, 0), font=f)
for y in range((y0 // 50 + 1) * 50, y1, 50):
    Y = (y - y0) * sc; d.line([(0, Y), (c.width, Y)], fill=(0, 255, 0) if y % 100 == 0 else (0, 110, 0), width=1)
    if y % 100 == 0: d.text((2, Y + 2), str(y), fill=(0, 255, 255), font=f)
c.save(out)
