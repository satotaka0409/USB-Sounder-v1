import fitz
doc = fitz.open(r"C:\proj\USB-Sounder-v1\Circuit\_mj180.pdf")
page = doc[0]
# unrotated space
for d in page.get_drawings():
    for item in d["items"]:
        if item[0] == "re":
            r = item[1]
            if 200 < r.x0 < 500 and 550 < r.y0 < 820:
                print(f"rect ({r.x0:.2f},{r.y0:.2f})-({r.x1:.2f},{r.y1:.2f}) w={r.width:.2f} h={r.height:.2f}")
        elif item[0] == "l":
            p1, p2 = item[1], item[2]
            if 220 < min(p1.x, p2.x) and max(p1.x, p2.x) < 480 and 580 < min(p1.y, p2.y) and max(p1.y, p2.y) < 820:
                dx, dy = abs(p2.x - p1.x), abs(p2.y - p1.y)
                if dx < 30 and dy < 30:
                    print(f"line ({p1.x:.2f},{p1.y:.2f})-({p2.x:.2f},{p2.y:.2f}) d=({dx:.2f},{dy:.2f})")
