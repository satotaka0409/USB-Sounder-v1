from PIL import Image
im = Image.open(r"C:\proj\USB-Sounder-v1\Circuit\_mj180_0.png")
w, h = im.size
print(w, h)
crops = {
    "tl": (80, 80, 1200, 1100),
    "tm": (1100, 80, 2300, 1100),
    "tr": (2200, 80, 3300, 1100),
    "bl": (80, 1050, 1500, 1750),
    "bm": (1400, 1050, 2500, 1800),
}
for name, box in crops.items():
    im.crop(box).save(rf"C:\proj\USB-Sounder-v1\Circuit\_mj_{name}.png")
    print(name, box)
