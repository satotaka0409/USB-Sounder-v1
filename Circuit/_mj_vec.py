import fitz
doc = fitz.open(r"C:\proj\USB-Sounder-v1\Circuit\_mj180.pdf")
page = doc[0]
print("rect", page.rect)
print("mediabox", page.mediabox)
print("cropbox", page.cropbox)
print("rotation", page.rotation)
drawings = page.get_drawings()
print("drawings", len(drawings))
# collect short segments
segs = []
for d in drawings:
    for item in d["items"]:
        if item[0] == "l":
            p1, p2 = item[1], item[2]
            segs.append((p1.x, p1.y, p2.x, p2.y))
        elif item[0] == "re":
            r = item[1]
            segs.append(("re", r.x0, r.y0, r.x1, r.y1))
print("segs", len(segs))
xs, ys = [], []
for s in segs:
    if s[0] == "re":
        xs += [s[1], s[3]]
        ys += [s[2], s[4]]
    else:
        xs += [s[0], s[2]]
        ys += [s[1], s[3]]
print("x", min(xs), max(xs), "y", min(ys), max(ys))
