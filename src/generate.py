from PIL import Image
w, h = 320, 240
im = Image.new('L', (w, h))
p = im.load()
for y in range(h):
    for x in range(w):
        p[x, y] = int(255*x/(w-1))
im.save('assets/sample_320x240.png')

print('wrote assets/sample_320x240.png')
