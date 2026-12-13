import fitz
doc = fitz.open(r"C:\proj\USB-Sounder-v1\Circuit\_mj519a.pdf")
page = doc[0]
d = page.get_text("dict")
for b in d["blocks"]:
    if b.get("type") != 0:
        continue
    for l in b["lines"]:
        text = "".join(s["text"] for s in l["spans"]).strip()
        if not text:
            continue
        x0, y0, x1, y1 = l["bbox"]
        if x0 > 400:
            print(f"{x0:7.1f} {y0:6.1f}  {text}")
