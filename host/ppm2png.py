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
cw = max(im.width for _, im in ims) + 10
ch = max(im.height for _, im in ims) + 22
sheet = Image.new("RGB", (cols * cw, rows * ch), (40, 40, 40))
from PIL import ImageDraw
dr = ImageDraw.Draw(sheet)
for i, (n, im) in enumerate(ims):
    x, y = (i % cols) * cw + 5, (i // cols) * ch + 18
    sheet.paste(im, (x, y))
    dr.text((x, y - 14), n, fill=(255, 255, 255))
sheet.save(os.path.join(d, "contact_sheet.png"))
print("%d screens" % len(ims))
