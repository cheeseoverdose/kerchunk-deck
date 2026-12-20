# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The Kerchunk Deck Authors
import glob, os, sys
from PIL import Image
d = sys.argv[1]
files = sorted(glob.glob(os.path.join(d, "*.ppm")))
ims = []
for f in files:
    im = Image.open(f)
    im.save(f[:-4] + ".png")
    os.remove(f)
    ims.append((os.path.basename(f)[:-4], im))
cols = 3
rows = (len(ims) + cols - 1) // cols
sheet = Image.new("RGB", (cols * 330, rows * 262), (40, 40, 40))
from PIL import ImageDraw
dr = ImageDraw.Draw(sheet)
for i, (n, im) in enumerate(ims):
    x, y = (i % cols) * 330 + 5, (i // cols) * 262 + 18
    sheet.paste(im, (x, y))
    dr.text((x, y - 14), n, fill=(255, 255, 255))
sheet.save(os.path.join(d, "contact_sheet.png"))
print("%d screens" % len(ims))
