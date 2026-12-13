import pcbnew

pcb = r"C:\proj\USB-Sounder-v1\Circuit\USB-Sounder-v1.kicad_pcb"
board = pcbnew.LoadBoard(pcb)

def mm(v):
    return pcbnew.ToMM(v)

def um(v):
    return int(pcbnew.FromMM(v))

def box_of(fp):
    bb = fp.GetBoundingBox(False, False)
    return (mm(bb.GetLeft()), mm(bb.GetTop()), mm(bb.GetRight()), mm(bb.GetBottom()))

def hit(a, b, gap=0.0):
    return not (a[2] + gap <= b[0] or b[2] + gap <= a[0] or a[3] + gap <= b[1] or b[3] + gap <= a[1])

def move(fp, dx):
    fp.SetPosition(pcbnew.VECTOR2I(fp.GetPosition().x + um(dx), fp.GetPosition().y))

fps = {fp.GetReference(): fp for fp in board.GetFootprints()}

# J3 to the right of SW1, bottom edge unchanged.
sw, j3 = box_of(fps["SW1"]), box_of(fps["J3"])
move(fps["J3"], (sw[2] + 0.5) - j3[0])

# D10, D1 clear J3 to the right. D12 clears D10. L2 clears D1. D3 clears L2. C28 clears D3.
# C2 and C9 sit in the pocket under D1 and above D10.
shifts = {
    "D10": 25.64 - box_of(fps["D10"])[0],
    "D12": 33.26 - box_of(fps["D12"])[0],
    "D1": 25.64 - box_of(fps["D1"])[0],
    "L2": 33.24 - box_of(fps["L2"])[0],
    "D3": 37.29 - box_of(fps["D3"])[0],
    "C28": 47.56 - box_of(fps["C28"])[0],
    "C2": 25.64 - box_of(fps["C2"])[0],
    "C9": 27.64 - box_of(fps["C9"])[0],
}
for ref, dx in shifts.items():
    move(fps[ref], dx)
# C2 / C9 drop into the gap above D10.
for ref, top in (("C2", 90.40), ("C9", 90.40)):
    fp = fps[ref]
    dy = top - box_of(fp)[1]
    fp.SetPosition(pcbnew.VECTOR2I(fp.GetPosition().x, fp.GetPosition().y + um(dy)))

j9 = fps["J9"]
jb = box_of(j9)
limit = 99.5 - jb[2]
for fp in board.GetFootprints():
    if fp.GetReference() in ("J9", "J3") or fp.GetLayer() != j9.GetLayer():
        continue
    ob = box_of(fp)
    if ob[3] <= jb[1] or ob[1] >= jb[3]:
        continue
    if ob[0] >= jb[2] - 0.01:
        limit = min(limit, ob[0] - 0.5 - jb[2])
move(j9, max(limit, 0))

for ref in ("J3", "D10", "D12", "D1", "L2", "D3", "C28", "C2", "C9", "J9"):
    print(ref, tuple(round(v, 2) for v in box_of(fps[ref])))

front = [(fp.GetReference(), box_of(fp)) for fp in board.GetFootprints() if fp.GetLayer() == pcbnew.F_Cu]
bad = []
for i, (ra, ba) in enumerate(front):
    for rb, bb in front[i + 1:]:
        if hit(ba, bb):
            bad.append((ra, rb))
outside = [ref for ref, b in front if b[0] < -0.01 or b[1] < -0.01 or b[2] > 100.01 or b[3] > 100.01]
nvia = sum(1 for t in board.GetTracks() if t.GetClass() == "PCB_VIA")
print("vias", nvia, "overlaps", bad, "outside", outside)
if bad or outside:
    raise SystemExit(1)

ok = pcbnew.ZONE_FILLER(board).Fill(board.Zones())
pcbnew.SaveBoard(pcb, board)
print("saved", ok)
