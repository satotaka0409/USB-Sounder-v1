import fitz
doc = fitz.open(r"C:\proj\USB-Sounder-v1\Circuit\_mj180.pdf")
page = doc[0]
d = page.get_text("dict")
items = []
for b in d["blocks"]:
    if b.get("type") != 0:
        continue
    for l in b["lines"]:
        text = "".join(s["text"] for s in l["spans"]).strip()
        if not text:
            continue
        x0, y0, x1, y1 = l["bbox"]
        items.append((round(y0, 1), round(x0, 1), text))
for y, x, t in sorted(items):
    print(f"{x:7.1f} {y:7.1f}  {t}")
