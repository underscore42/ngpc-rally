from PIL import Image, ImageDraw
import glob, os, sys
fs = sorted(glob.glob('out/*.ppm'))
if len(sys.argv) > 2: fs = fs[int(sys.argv[2]):int(sys.argv[3])]
cols = 4; sc = 2
ims = [Image.open(f).resize((160*sc, 152*sc), Image.NEAREST) for f in fs]
rows = (len(ims) + cols - 1) // cols
sheet = Image.new('RGB', (cols*(160*sc+4), rows*(152*sc+16)), (40, 40, 40))
d = ImageDraw.Draw(sheet)
for i, (f, im) in enumerate(zip(fs, ims)):
    x = (i % cols)*(160*sc+4); y = (i // cols)*(152*sc+16)
    sheet.paste(im, (x+2, y+2)); d.text((x+4, y+152*sc+3), os.path.basename(f), fill=(255, 255, 0))
sheet.save(sys.argv[1] if len(sys.argv) > 1 else 'sheet.png')
print(len(fs))
