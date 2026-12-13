import fitz
doc = fitz.open(r"C:\proj\USB-Sounder-v1\Circuit\_mj180.pdf")
print("pages", doc.page_count)
for i, page in enumerate(doc):
    print("size", page.rect)
    pix = page.get_pixmap(matrix=fitz.Matrix(4, 4), alpha=False)
    out = rf"C:\proj\USB-Sounder-v1\Circuit\_mj180_{i}.png"
    pix.save(out)
    print("wrote", out, pix.width, pix.height)
