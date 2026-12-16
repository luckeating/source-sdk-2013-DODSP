"""Cut Dark Messiah's book frame (art/book.png, 713 x 990, 52 px border) into pieces the page stretches.

Why: Ultralight 1.3 draws CSS border-image edges in `round`/`repeat` mode through the middle of the box,
so the UI never uses tiled border-image. Every piece here is drawn with background-size 100% 100%.

Edge layout (source pixels, measured: plain runs where every column/row is identical):
  top/bottom:  [0..256 corner+flare] [plain] [320..392 centre knot] [plain] [456..713 flare+corner]
  left/right:  [52..261 flare]       [plain] [347..640 centre group] [plain] [729..938 flare]
Plain pieces are 8 px copies of one clean column/row, so stretching them is exact.
usage: python slice_book.py <book.png> <out dir>
"""
import os, sys
from PIL import Image

def main(src, out):
    im = Image.open(src).convert('RGBA'); W, H = im.size; B = 52
    assert (W, H) == (713, 990), (W, H)
    os.makedirs(out, exist_ok=True)
    def save(name, box): im.crop(box).save(os.path.join(out, name + '.png'))
    def plain_h(name, x, y0, y1):   # one column, widened to 8 px
        col = im.crop((x, y0, x + 1, y1)); col.resize((8, y1 - y0), Image.NEAREST).save(os.path.join(out, name + '.png'))
    def plain_v(name, y, x0, x1):
        row = im.crop((x0, y, x1, y + 1)); row.resize((x1 - x0, 8), Image.NEAREST).save(os.path.join(out, name + '.png'))
    for side, y0, y1 in (('t', 0, B), ('b', H - B, H)):
        save(side + '1', (0, y0, 256, y1)); save(side + '2', (320, y0, 392, y1)); save(side + '3', (456, y0, W, y1))
        plain_h(side + 'p', 270, y0, y1)
        save(side + 'c1', (0, y0, B, y1)); save(side + 'c3', (W - B, y0, W, y1))   # plain corners for small frames
    for side, x0, x1 in (('l', 0, B), ('r', W - B, W)):
        save(side + '1', (x0, B, x1, 261)); save(side + '2', (x0, 347, x1, 640)); save(side + '3', (x0, 729, x1, H - B))
        plain_v(side + 'p', 300, x0, x1)
    save('c', (B, B, W - B, H - B))

if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
