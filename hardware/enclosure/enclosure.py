"""Two-part 3D-printed enclosure for the IR heat pump main board (PSU tab and sensor tab excluded).

Run with a Python that has build123d (pip install build123d):
    python enclosure.py [path/to/heatmpump.step]

Writes base and lid as STEP and print-oriented STL next to this script. Given the board STEP (KiCad export of the
panel), it also checks the enclosure against every main-board part and writes an assembly STEP with the board in it.

Coordinates are the KiCad board's: x to the right, "ky" = KiCad y (down the page), z up from the bottom of the PCB.
In 3D, y = -ky, which is what KiCad's STEP export uses, so the board STEP drops straight in.

Assembly: plug the cables in, lay the wires over the cable slot (connector edge), fit the lid and fit four
M3x16 screws through the lid corners into the base (self-tapping into the 2.5 mm pilot holes, or open them up to
4.0 mm for M3 heat-set inserts). The board is held by two M3x6 screws through its mounting holes into the standoffs.
"""

import sys
from pathlib import Path

from build123d import (Align, Axis, Box, Compound, Cylinder, Pos, RectangleRounded, export_step, export_stl,
                       extrude, fillet, import_step, Rot)

HERE = Path(__file__).resolve().parent

# ---------------------------------------------------------------------------------------------------------------
# Board facts (from ir-heatpump.kicad_pcb and the STEP)
# ---------------------------------------------------------------------------------------------------------------
PCB_T = 1.6
# Main board outline once the tabs are snapped off (the sensor tab leaves a notch top right)
MAIN_OUTLINE = [(98, 98), (148.35, 98), (148.35, 113.1), (164, 113.1), (164, 134), (98, 134)]
BOARD_HOLES = [(124.4, 115.0), (160.0, 119.0)]  # M3 mounting holes on the main board
USB = dict(x=142.4, z=2.78)                      # USB-C receptacle mouth centre (shell z 0.64..4.91)
EN_BTN = dict(x=129.37, z=5.1)                   # EN (reset) angled button plunger centre, tip at ky 96.76
SETUP_BTN = (129.2, 108.6)                       # BOOT/SETUP TL3342, top at z 3.14
SETUP_TOP = 3.14
LED = (119.9, 107.1)                             # green status LED D6, top at z 2.7
LED_TOP = 2.7
CONNECTOR_X = (99.2, 158.4)                      # KK headers J4 J2 J8 J6 along the bottom edge, top at z 13.3

# ---------------------------------------------------------------------------------------------------------------
# Enclosure parameters
# ---------------------------------------------------------------------------------------------------------------
WALL = 2.2
IN_X0, IN_X1 = 91.6, 164.6   # interior: ESP32 antenna overhang reaches x 92.39, board edge x 164
IN_K0, IN_K1 = 96.3, 135.3   # interior: EN plunger tip ky 96.76, board edge ky 134 (+ mouse-bite nubs)
IN_R = 0.8                   # interior corner radius
OUT_R = 2.0                  # outer corner radius

Z_FLOOR = -4.0               # top of the floor (THT pins reach z -2.4 under the board)
FLOOR_T = 2.0
Z_BOT = Z_FLOOR - FLOOR_T
Z_SPLIT = 15.5               # base / lid joint (KK headers 13.3, plugs ~17)
Z_CEIL = 23.0                # inside of the lid top (room for the mated plugs and the wire bend)
TOP_T = 2.0
Z_TOP = Z_CEIL + TOP_T

LIP_T, LIP_H, LIP_GAP = 1.2, 2.0, 0.2   # lid lip that drops inside the base wall

# Lid screws in corner lugs outside the box
LUG_D = 7.0
PILOT_D = 2.5                # M3 self-tapping; 4.0 for heat-set inserts
SCREW_D = 3.4
CBORE_D, CBORE_H = 6.4, 1.5  # M3 pan/cheese head; M3x16 then reaches 8 mm into the base

# Board supports
STANDOFF_D = 6.0
PEG_D = 4.0
PEGS = [(100.2, 100.2), (100.2, 132.8), (147.0, 106.0), (162.6, 132.6), (100.2, 116.0)]

# Mounting tabs on the short ends of the base
TAB_LEN, TAB_W, TAB_T, TAB_HOLE = 11.0, 16.0, 3.5, 4.4

# Cable slot in the lid wall over the connectors (wires leave sideways between base wall top and slot top)
SLOT_X = (CONNECTOR_X[0] - 0.5, CONNECTOR_X[1] + 0.5)
SLOT_TOP = 21.0

# USB-C opening: big enough for most plug overmolds
USB_W, USB_H, USB_R = 12.6, 7.2, 2.0
EN_HOLE_D = 4.2
EN_HOLE_RAISE = 0.5        # hole centre above the EN plunger centre

# Setup button: a flexing tongue in the lid with a post down to the switch
TONGUE = dict(x0=125.0, x1=141.0, k0=104.6, k1=112.6)   # anchored at x1
TONGUE_SLOT = 0.8
TONGUE_RECESS = 0.7          # tongue thinned from underneath (the lid prints top down), so it flexes
POST_D = 3.5
POST_GAP = 0.5               # post clears the switch by this much

# LED light guide: a tube down to the LED; fit a 3 mm clear rod, or leave open
LED_HOLE_D = 3.2
LED_TUBE_D = 4.8
LED_GAP = 1.0


# ---------------------------------------------------------------------------------------------------------------
def kbox(x0, x1, k0, k1, z0, z1):
    """Box from KiCad-style extents."""
    return Pos((x0 + x1) / 2, -(k0 + k1) / 2, (z0 + z1) / 2) * Box(x1 - x0, k1 - k0, z1 - z0)


def krrect(x0, x1, k0, k1, z0, z1, r):
    """Box with rounded vertical edges."""
    face = Pos((x0 + x1) / 2, -(k0 + k1) / 2, z0) * RectangleRounded(x1 - x0, k1 - k0, r)
    return extrude(face, amount=z1 - z0)


def kcyl(x, k, z0, z1, d):
    return Pos(x, -k, z0) * Cylinder(d / 2, z1 - z0, align=(Align.CENTER, Align.CENTER, Align.MIN))


OX0, OX1, OK0, OK1 = IN_X0 - WALL, IN_X1 + WALL, IN_K0 - WALL, IN_K1 + WALL
LUGS = [(OX0, OK0), (OX1, OK0), (OX0, OK1), (OX1, OK1)]


def make_base():
    base = krrect(OX0, OX1, OK0, OK1, Z_BOT, Z_SPLIT, OUT_R)
    for x, k in LUGS:
        base += kcyl(x, k, Z_BOT, Z_SPLIT, LUG_D)
    base -= krrect(IN_X0, IN_X1, IN_K0, IN_K1, Z_FLOOR, Z_SPLIT + 1, IN_R)

    # Mounting tabs, centred on the short ends
    kc = (OK0 + OK1) / 2
    for side in (-1, 1):
        xe = OX0 if side < 0 else OX1
        x0, x1 = (xe - TAB_LEN, xe + 1) if side < 0 else (xe - 1, xe + TAB_LEN)
        tab = krrect(x0, x1, kc - TAB_W / 2, kc + TAB_W / 2, Z_BOT, Z_BOT + TAB_T, 3.0)
        hx = xe + side * (TAB_LEN - TAB_W / 2 + 1.5)
        tab -= kcyl(hx, kc, Z_BOT - 1, Z_BOT + TAB_T + 1, TAB_HOLE)
        base += tab

    # Board standoffs (screwed) and support pegs
    for x, k in BOARD_HOLES:
        base += kcyl(x, k, Z_FLOOR - 0.5, 0, STANDOFF_D)
        base -= kcyl(x, k, Z_FLOOR - 1.0, 0.1, PILOT_D)
    for x, k in PEGS:
        base += kcyl(x, k, Z_FLOOR - 0.5, 0, PEG_D)

    # Lid screw pilots in the lugs
    for x, k in LUGS:
        base -= kcyl(x, k, Z_BOT + 2.0, Z_SPLIT + 0.1, PILOT_D)

    # USB-C and EN openings in the top wall (ky = IN_K0 side)
    usb = kbox(USB["x"] - USB_W / 2, USB["x"] + USB_W / 2, OK0 - 1, IN_K0 + 1,
               USB["z"] - USB_H / 2, USB["z"] + USB_H / 2)
    usb = fillet(usb.edges().filter_by(Axis.Y), USB_R)
    base -= usb
    base -= Pos(EN_BTN["x"], -(IN_K0 - WALL / 2), EN_BTN["z"] + EN_HOLE_RAISE) * Rot(90, 0, 0) * Cylinder(EN_HOLE_D / 2, WALL + 2)
    return base


def make_lid():
    lid = krrect(OX0, OX1, OK0, OK1, Z_SPLIT, Z_TOP, OUT_R)
    for x, k in LUGS:
        lid += kcyl(x, k, Z_SPLIT, Z_TOP, LUG_D)
    lid -= krrect(IN_X0, IN_X1, IN_K0, IN_K1, Z_SPLIT - 1, Z_CEIL, IN_R)

    # Lip that locates inside the base wall
    g = LIP_GAP
    lip = krrect(IN_X0 + g, IN_X1 - g, IN_K0 + g, IN_K1 - g, Z_SPLIT - LIP_H, Z_SPLIT + 0.5, max(IN_R - g, 0.3))
    lip -= krrect(IN_X0 + g + LIP_T, IN_X1 - g - LIP_T, IN_K0 + g + LIP_T, IN_K1 - g - LIP_T,
                  Z_SPLIT - LIP_H - 1, Z_SPLIT + 1, 0.3)
    lid += lip

    # Screw holes with counterbores from the top
    for x, k in LUGS:
        lid -= kcyl(x, k, Z_SPLIT - 1, Z_TOP + 1, SCREW_D)
        lid -= kcyl(x, k, Z_TOP - CBORE_H, Z_TOP + 1, CBORE_D)

    # Cable slot through the wall (and lip) on the connector edge
    slot = kbox(SLOT_X[0], SLOT_X[1], IN_K1 - LIP_T - 1, OK1 + 1, Z_SPLIT - LIP_H - 1, SLOT_TOP)
    slot = fillet(slot.edges().filter_by(Axis.Y).group_by(Axis.Z)[-1], 1.5)
    lid -= slot

    # Setup button: U-shaped slot leaves a tongue anchored at x1, thinned from underneath, with a post
    t = TONGUE
    s = TONGUE_SLOT
    lid -= kbox(t["x0"] - s, t["x1"], t["k0"] - s, t["k1"] + s, Z_CEIL - 1, Z_TOP + 1) - \
        kbox(t["x0"], t["x1"] + 1, t["k0"], t["k1"], Z_CEIL - 2, Z_TOP + 2)
    lid -= kbox(t["x0"], t["x1"] - 3.0, t["k0"], t["k1"], Z_CEIL - 1, Z_CEIL + TONGUE_RECESS)
    bx, bk = SETUP_BTN
    lid += kcyl(bx, bk, SETUP_TOP + POST_GAP, Z_CEIL + TONGUE_RECESS + 0.3, POST_D)
    lid -= kcyl(bx, bk, Z_TOP - 0.4, Z_TOP + 1, 2.0)  # shallow dimple marks the button

    # LED light guide
    lx, lk = LED
    lid += kcyl(lx, lk, LED_TOP + LED_GAP, Z_CEIL + 0.2, LED_TUBE_D)
    lid -= kcyl(lx, lk, LED_TOP + LED_GAP - 1, Z_TOP + 1, LED_HOLE_D)
    return lid


def board_parts(step_path):
    """Main-board parts from the KiCad STEP (PSU tab and sensor tab left out), plus the main PCB outline."""
    from build123d import Polyline, make_face
    asm = import_step(str(step_path))
    parts = []

    def walk(node):
        kids = list(getattr(node, "children", None) or [])
        if not kids:
            label = node.label or ""
            if "PCB" in label:
                return
            sh = node.located(node.global_location)
            bb = sh.bounding_box()
            cx, ck = (bb.min.X + bb.max.X) / 2, -(bb.min.Y + bb.max.Y) / 2
            if ck > 134.5:                     # PSU tab
                return
            if cx > 150.4 and ck < 113.1:      # sensor tab
                return
            parts.append((label, sh))
        for k in kids:
            walk(k)

    walk(asm)
    pts = [(x, -k) for x, k in MAIN_OUTLINE] + [(MAIN_OUTLINE[0][0], -MAIN_OUTLINE[0][1])]
    pcb = extrude(make_face(Polyline(*pts)), amount=PCB_T)
    return pcb, parts


def check(base, lid, pcb, parts):
    """Report any overlap between the enclosure and the board or its parts."""
    bad = 0
    for name, shape in [("PCB", pcb)] + parts:
        for pname, p in (("base", base), ("lid", lid)):
            v = (p & shape).volume
            if v > 0.01:
                bad += 1
                print(f"  CLASH {pname} x {name}: {v:.2f} mm^3")
    # Mated KK plugs: header footprint up to ~17 mm above the board
    plug = kbox(CONNECTOR_X[0], CONNECTOR_X[1], 127.4, 132.6, PCB_T, 17.1)
    v = (lid & plug).volume + (base & plug).volume
    if v > 0.01:
        bad += 1
        print(f"  CLASH enclosure x mated plugs: {v:.2f} mm^3")
    print("interference check:", "OK" if not bad else f"{bad} clash(es)")
    return bad


def main():
    base = make_base()
    lid = make_lid()
    print(f"base volume {base.volume / 1000:.1f} cm^3, lid volume {lid.volume / 1000:.1f} cm^3")
    bb = (base + lid).bounding_box()
    print(f"overall {bb.size.X:.1f} x {bb.size.Y:.1f} x {bb.size.Z:.1f} mm (incl. tabs)")

    export_step(base, str(HERE / "enclosure-base.step"))
    export_step(lid, str(HERE / "enclosure-lid.step"))
    # Print orientation: base on its floor, lid upside down on its top
    export_stl(Pos(0, 0, -Z_BOT) * base, str(HERE / "enclosure-base.stl"))
    export_stl(Pos(0, 0, Z_TOP) * Rot(180, 0, 0) * lid, str(HERE / "enclosure-lid.stl"))

    step = Path(sys.argv[1]) if len(sys.argv) > 1 else HERE.parent / "heatmpump.step"
    if step.exists():
        pcb, parts = board_parts(step)
        print(f"{len(parts)} main-board parts loaded")
        check(base, lid, pcb, parts)
        export_step(Compound([base, lid, pcb] + [s for _, s in parts]), str(HERE / "enclosure-assembly.step"))


if __name__ == "__main__":
    main()
