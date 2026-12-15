"""Preview images of the enclosure (and the board) as PNGs, with a tiny software renderer (numpy only).

    python render_preview.py preview
"""
import sys, zlib, struct, math
from pathlib import Path
import numpy as np
sys.path.insert(0, str(Path(__file__).resolve().parent))
import enclosure as E
from build123d import Pos, Rot

def tess(shape, tol=0.08):
    v, t = shape.tessellate(tol, 0.3)
    return np.array([[p.X, p.Y, p.Z] for p in v], float), np.array(t, int)

def png(path, img):
    h, w, _ = img.shape
    raw = b"".join(b"\x00" + img[y].tobytes() for y in range(h))
    def chunk(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                           + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))

def render(items, az, el, path, W=1100, H=760):
    a, e = math.radians(az), math.radians(el)
    fwd = np.array([math.cos(e)*math.sin(a), -math.cos(e)*math.cos(a), math.sin(e)])  # from target toward eye
    right = np.cross([0, 0, 1], fwd); right /= np.linalg.norm(right)
    up = np.cross(fwd, right)
    light = 0.55*fwd + 0.35*up + 0.25*right; light /= np.linalg.norm(light)
    meshes = [(tess(s), np.array(c, float)) for s, c in items]
    allv = np.vstack([m[0][0] for m in meshes])
    px, py = allv @ right, allv @ up
    scale = 0.9*min(W/(px.max()-px.min()), H/(py.max()-py.min()))
    cx, cy = (px.max()+px.min())/2, (py.max()+py.min())/2
    zb = np.full((H, W), -1e9); img = np.full((H, W, 3), 255.0)
    for (v, t), col in meshes:
        sx = (v @ right - cx)*scale + W/2; sy = H/2 - (v @ up - cy)*scale; sz = v @ fwd
        tri = v[t]
        n = np.cross(tri[:,1]-tri[:,0], tri[:,2]-tri[:,0]); ln = np.linalg.norm(n, axis=1); ln[ln == 0] = 1; n /= ln[:, None]
        shade = 0.35 + 0.65*np.abs(n @ light)
        for i, (i0, i1, i2) in enumerate(t):
            x = np.array([sx[i0], sx[i1], sx[i2]]); y = np.array([sy[i0], sy[i1], sy[i2]]); z = np.array([sz[i0], sz[i1], sz[i2]])
            x0, x1 = max(int(x.min()), 0), min(int(x.max())+1, W-1); y0, y1 = max(int(y.min()), 0), min(int(y.max())+1, H-1)
            if x0 > x1 or y0 > y1: continue
            d = (y[1]-y[2])*(x[0]-x[2]) + (x[2]-x[1])*(y[0]-y[2])
            if abs(d) < 1e-9: continue
            gx, gy = np.meshgrid(np.arange(x0, x1+1)+0.5, np.arange(y0, y1+1)+0.5)
            w0 = ((y[1]-y[2])*(gx-x[2]) + (x[2]-x[1])*(gy-y[2]))/d
            w1 = ((y[2]-y[0])*(gx-x[2]) + (x[0]-x[2])*(gy-y[2]))/d
            w2 = 1-w0-w1
            m = (w0 >= -1e-6) & (w1 >= -1e-6) & (w2 >= -1e-6)
            if not m.any(): continue
            zz = w0*z[0] + w1*z[1] + w2*z[2]
            sub = zb[y0:y1+1, x0:x1+1]
            m &= zz > sub
            sub[m] = zz[m]
            img[y0:y1+1, x0:x1+1][m] = col*shade[i]
    png(path, np.clip(img, 0, 255).astype(np.uint8))
    print("wrote", path)

base, lid = E.make_base(), E.make_lid()
pcb, parts = E.board_parts(E.HERE.parent / "heatmpump.step")
out = sys.argv[1]
BASE, LID, PCB, PART = (225,228,235), (120,170,225), (40,120,60), (70,70,75)
board = [(pcb, PCB)] + [(s, (200,160,60) if "Molex" in n else (230,230,230) if "USB" in n else PART) for n, s in parts]
# 1: exploded view from the front-right, lid lifted
render([(base, BASE), (Pos(0,0,28)*lid, LID)] + board, 35, 32, out + "/view-exploded.png")
# 2: closed, from the connector side (cable slot)
render([(base, BASE), (lid, LID)], 20, 22, out + "/view-connector-side.png")
# 3: closed, from the USB side (USB-C opening, EN pin hole)
render([(base, BASE), (lid, LID)], 200, 22, out + "/view-usb-side.png")
# 4: lid from below (button post, LED guide, lip)
render([(lid, LID)], 30, -55, out + "/view-lid-underside.png")
