"""
Audio Guardian enclosure v6 (loose tolerances). Units mm.
Top view: X left -> right = PMOD end (left) -> USB end (right). Y bottom -> top = DA16600 side -> PMOD2 side.
RA6E2 component side UP, black female sockets on top facing up, perfboard (male pins down) plugs on as a shield.
OLED + mic mount in the lid (flush), held by screw-on clamp bridges. No foam.
Outputs: guardian_case_base_v6.step, guardian_case_lid_v6.step, guardian_case_clamps_v6.step
"""
import cadquery as cq
import os; os.makedirs("prev", exist_ok=True)

# ---- parts ----
board_L, board_W, board_t = 85.0, 53.0, 1.6
sock_h = 10.19                    # board face -> top of the black sockets (incl. PCB)
perf_L, perf_W, perf_t = 96.0, 60.0, 1.6
usb_from_top_edge = 20.9         # USB centre from PMOD2-side long edge (measured: 16.8 to USB edge, 28 from PMOD1 side)
da_W, da_overhang = 20.2, 4.0     # DA16600 width, how far it can hang past the board's long edge
oled_L, oled_W, glass_W, glass_t, oled_pcb_t = 35.45, 33.45, 22.94, 1.5, 1.2
mic_d, mic_t = 14.05, 1.6

# ---- case ----
wall, floor_t, lid_t = 2.0, 2.0, 2.5
mL, mR, mB, mT = 2.0, 2.0, 5.0, 2.0          # gaps around the perf (bottom side holds the DA overhang)
in_L, in_W = perf_L + mL + mR, perf_W + mB + mT
out_L, out_W = in_L + 2 * wall, in_W + 2 * wall
px0, py0 = wall + mL, wall + mB               # perf origin; board shares its PMOD end and DA-side edge
bx0, by0 = px0, py0

# heights above the inside floor
z_board_bot = 4.8                             # board underside on 4.8 mm pads (= DA16600 bumper height)
z_board_top = z_board_bot + board_t           # component face (up): sockets, USB, Pmods
z_sock = z_board_bot + sock_h
da_top = 11.08                                # DA16600 highest point above the board underside level
z_perf = z_sock + 2.54 + 0.5                  # male-header spacer + slack
z_perf_top = z_perf + perf_t
wire_room = 4.0                               # solder joints and wires on top of the perf
clamp_depth = 7.5                             # clamp hardware below the lid underside
lid_under = z_perf_top + wire_room + clamp_depth + 1.0
base_h = floor_t + lid_under

# lid-mounted parts (case X/Y)
oled_cx, oled_cy = px0 + 40.0, py0 + perf_W / 2
mic_cx, mic_cy = px0 + 82.0, py0 + perf_W / 2

# lid screws: 4 external bosses on the long walls
ear_d, ear_off = 8.0, 3.2
ears = [(x, y) for x in (22.0, out_L - 22.0) for y in (-ear_off, out_W + ear_off)]
m3_pilot, m3_clear = 2.5, 3.4

def box(x, y, z, dx, dy, dz):
    return cq.Workplane("XY").box(dx, dy, dz, centered=False).translate((x, y, z))

def cyl(x, y, z, d, h):
    return cq.Workplane("XY").circle(d / 2).extrude(h).translate((x, y, z))

def csink(x, y, top, d=m3_clear, d2=6.2, h=1.6):
    return cq.Workplane("XY").circle(d / 2).workplane(offset=h).circle(d2 / 2).loft().translate((x, y, top - h))

def base():
    b = box(0, 0, 0, out_L, out_W, base_h).cut(box(wall, wall, floor_t, in_L, in_W, base_h))
    for x, y in ears:                                       # outside screw bosses
        b = b.union(cyl(x, y, 0, ear_d, base_h)).cut(cyl(x, y, base_h - 10, m3_pilot, 11))
    # DA16600 slot: left (PMOD) wall, bottom side, tall and wide
    b = b.cut(box(-1, by0 - da_overhang - 1.5, floor_t, wall + 2, da_W + da_overhang + 3, z_board_bot + da_top + 2))
    # micro-USB: right wall, nearer the top (PMOD2) side; connector sits on the component face
    usb_y = by0 + board_W - usb_from_top_edge
    b = b.cut(box(out_L - wall - 1, usb_y - 8, floor_t + z_board_top - 3, wall + 2, 16, 12))
    # pads under the board corners
    for x in (bx0 + 3, bx0 + board_L - 3):
        for y in (by0 + 3, by0 + board_W - 3):
            b = b.union(box(x - 2.5, y - 2.5, floor_t - 0.01, 5, 5, z_board_bot + 0.01))
    return b

def lid():
    l = box(0, 0, 0, out_L, out_W, lid_t)
    for x, y in ears:
        l = l.union(cyl(x, y, 0, ear_d, lid_t))
        l = l.cut(cyl(x, y, -1, m3_clear, lid_t + 2)).cut(csink(x, y, lid_t))
    lip = box(wall + 0.4, wall + 0.4, -3, in_L - 0.8, in_W - 0.8, 3).cut(box(wall + 1.6, wall + 1.6, -4, in_L - 3.2, in_W - 3.2, 5))
    l = l.union(lip)
    # OLED: pocket so PCB top sits glass_t under the lid top -> glass flush; PCB back pokes 0.2 below
    pocket = lid_t - glass_t
    l = l.cut(box(oled_cx - oled_L / 2 - 0.5, oled_cy - oled_W / 2 - 0.5, -1, oled_L + 1, oled_W + 1, pocket + 1))
    l = l.cut(box(oled_cx - oled_L / 2 - 0.3, oled_cy - glass_W / 2 - 0.3, -1, oled_L + 0.6, glass_W + 0.6, lid_t + 2))
    # OLED clamp bosses, either short end, M3 self-tapping from below
    for s in (-1, 1):
        x = oled_cx + s * (oled_L / 2 + 4.5)
        l = l.union(cyl(x, oled_cy, -5, 7, 5.01)).cut(cyl(x, oled_cy, -6, m3_pilot, 6 + lid_t - 0.6))
    # mic: small seat ring around the sound hole (clears the pin tips), locating ring, clamp bosses
    l = l.union(cyl(mic_cx, mic_cy, -2, 5.6, 2.01).cut(cyl(mic_cx, mic_cy, -3, 4.0, 4)))
    l = l.union(cyl(mic_cx, mic_cy, -3, mic_d + 3.2, 3.01).cut(cyl(mic_cx, mic_cy, -4, mic_d + 0.6, 5)))
    for s in (-1, 1):
        x = mic_cx + s * (mic_d / 2 + 4.5)
        l = l.union(cyl(x, mic_cy, -5, 7, 5.01)).cut(cyl(x, mic_cy, -6, m3_pilot, 6 + lid_t - 0.6))
    l = l.cut(cyl(mic_cx, mic_cy, -4, 3.5, lid_t + 6)).cut(csink(mic_cx, mic_cy, lid_t, 3.5, 6.0, 1.2))
    return l

def clamps():
    """Two bridges, printed flat. Bar sits on the bosses (z=-5 in lid coords), fingers reach up to the board backs."""
    parts = []
    # OLED bridge: fingers press the PCB back near both short edges (PCB back at z=-0.2)
    span = oled_L + 9.0
    b = box(-span / 2 - 4, -4, -7.5, span + 8, 8, 2.5)
    for s in (-1, 1):
        b = b.union(box(s * (oled_L / 2 - 3) - 2, -8, -5, 4, 16, 4.9))       # finger up to z=-0.1
        b = b.cut(cyl(s * (oled_L / 2 + 4.5), 0, -9, m3_clear, 4))
    parts.append(b.translate((oled_cx, oled_cy, 0)))
    # mic bridge: fingers press the board back left/right of centre (back at z=-3.6), clear the pin rows
    span = mic_d + 9.0
    m = box(-span / 2 - 4, -4, -7.5, span + 8, 8, 2.5)
    for s in (-1, 1):
        m = m.union(box(s * (mic_d / 2 - 2.0) - 1.5, -2, -5, 3, 4, 1.5))         # finger up to z=-3.5
        m = m.cut(cyl(s * (mic_d / 2 + 4.5), 0, -9, m3_clear, 4))
    parts.append(m.translate((mic_cx, mic_cy, 0)))
    return parts

if __name__ == "__main__":
    b, l, c = base(), lid(), clamps()
    cq.exporters.export(b, "guardian_case_base_v6.step")
    cq.exporters.export(l, "guardian_case_lid_v6.step")
    cl = cq.Assembly()
    cl.add(c[0].translate((0, 0, 0)), name="oled clamp"); cl.add(c[1], name="mic clamp")
    cl.save("guardian_case_clamps_v6.step")
    for n, s in (("base", b), ("lid", l), ("c0", c[0]), ("c1", c[1])):
        cq.exporters.export(s, f"prev/v6_{n}.stl")
    print(f"outer {out_L:.1f} x {out_W:.1f} (+ears) x {base_h + lid_t:.1f}; board underside {z_board_bot}, "
          f"sockets {z_sock:.1f}, perf {z_perf:.1f}-{z_perf_top:.1f}, lid underside {lid_under:.1f}")
