import fitz
for name in ("_mj519a", "_mj519b"):
    doc = fitz.open(rf"C:\proj\USB-Sounder-v1\Circuit\{name}.pdf")
    print(name, "pages", doc.page_count, "rot", doc[0].rotation, "rect", doc[0].rect)
    for i, page in enumerate(doc):
        pix = page.get_pixmap(matrix=fitz.Matrix(3, 3), alpha=False)
        out = rf"C:\proj\USB-Sounder-v1\Circuit\{name}_{i}.png"
        pix.save(out)
        print(" ", out, pix.width, pix.height)
        if i >= 2:
            break
