"""Parametric enclosure for the ESP32 dot-matrix WiFi clock.

Run inside Blender (1 Blender unit = 1 mm). Builds two printable parts:

  * Shell       - front bezel + walls, printed front-face-down, no supports.
  * Rear cover  - carries the ESP32 and the display hold-down springs,
                  printed outer-face-down, no supports.

Axes (assembled): X = width (+X is the right side seen from the front),
Y = depth (0 = front face), Z = height (0 = cavity floor).

All measurements below are nominal values for the common parts; check them
against the real boards with calipers and adjust before printing.
"""

import math

import bmesh
import bpy
from mathutils import Matrix

# ----------------------------------------------------------------- parameters
# Display: MAX7219 "FC-16" 4-in-1 module
DISP_PCB_L = 128.0      # PCB length
DISP_PCB_H = 32.0       # PCB height
DISP_LED_L = 128.0      # 4 x 32 mm matrices
DISP_LED_H = 32.0
DISP_T = 12.5           # LED face to back of PCB
DISP_SOLDER = 1.8       # solder joints proud of the PCB back

# ESP32 DevKit V1 (30 pin, USB-C)
ESP_L = 51.5
ESP_END_CLEAR = 0.15    # gap between each board end and its stop
ESP_W = 28.3
ESP_PCB_T = 1.6
ESP_SHIELD_H = 3.1      # WROOM can above PCB
ESP_USB_H = 3.26        # USB-C shell above PCB
ESP_USB_W = 8.94
ESP_USB_OVERHANG = 1.5  # connector past the PCB edge

# Enclosure
WALL = 2.4
FRONT_T = 1.6           # front wall / window lip
COVER_T = 2.4
BAY = 21.0              # cable bay each side of the display
CAV_H = 33.0            # cavity height (display slides between floor and ceiling)
DEPTH = 45.9            # overall depth
CORNER_R = 3.0
FRONT_CHAMFER = 0.6
LED_OVERLAP = 0.5       # window lip covers this much of the LED face per side
DISP_END_CLEAR = 0.3    # gap between each PCB end and its end stop
DISP_V_CLEAR = 0.1      # gap between PCB edge and centring rail, top and bottom
CLEAR = 0.25            # general sliding clearance

# Derived
CAV_HW = DISP_PCB_L / 2 + BAY           # cavity half width (85.5)
OUT_HW = CAV_HW + WALL
Y_COVER = DEPTH - COVER_T               # inner face of the cover (44.0)
Y_DISP_BACK = FRONT_T + DISP_T          # back of display PCB (14.6)
Z_MID = CAV_H / 2
EMB = 0.3                               # how far features are sunk into walls
SCREW_X = -CAV_HW + 5.5                 # cover screws, left bay

# ESP32 placement (component side faces the cover, USB-C at +X wall)
ESP_Y_TOP = Y_COVER - 5.5               # component-side face of PCB (38.5)
ESP_Y_BOT = ESP_Y_TOP - ESP_PCB_T       # pin-side face (36.9)
ESP_X_USB = CAV_HW - 1.9                # PCB edge at the USB end (83.6)
ESP_X_ANT = ESP_X_USB - ESP_L           # PCB edge at the antenna end (31.8)
ESP_Z0 = Z_MID - ESP_W / 2
ESP_Z1 = Z_MID + ESP_W / 2

PREFIX = "ENC_"


# -------------------------------------------------------------------- helpers
def _new_obj(name, verts, faces, coll):
    me = bpy.data.meshes.new(name)
    me.from_pydata(verts, [], faces)
    bm = bmesh.new()
    bm.from_mesh(me)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bm.to_mesh(me)
    bm.free()
    ob = bpy.data.objects.new(name, me)
    coll.objects.link(ob)
    return ob


def loft(name, rings, coll):
    """Closed solid through a list of rings (each a list of xyz, same count)."""
    n = len(rings[0])
    verts = [p for r in rings for p in r]
    faces = []
    for k in range(len(rings) - 1):
        a, b = k * n, (k + 1) * n
        for i in range(n):
            j = (i + 1) % n
            faces.append((a + i, a + j, b + j, b + i))
    faces.append(tuple(reversed(range(n))))
    last = (len(rings) - 1) * n
    faces.append(tuple(range(last, last + n)))
    return _new_obj(name, verts, faces, coll)


def prism(name, pts, axis, a0, a1, coll):
    """Extrude a 2D polygon along an axis.
    axis 'x': pts are (y, z); 'y': pts are (x, z); 'z': pts are (x, y)."""
    def ring(a):
        if axis == "x":
            return [(a, p[0], p[1]) for p in pts]
        if axis == "y":
            return [(p[0], a, p[1]) for p in pts]
        return [(p[0], p[1], a) for p in pts]
    return loft(name, [ring(a0), ring(a1)], coll)


def box(name, x0, x1, y0, y1, z0, z1, coll):
    return prism(name, [(x0, y0), (x1, y0), (x1, y1), (x0, y1)], "z", z0, z1, coll)


def cyl_y(name, cx, cz, r, y0, y1, coll, seg=40):
    pts = [(cx + r * math.cos(2 * math.pi * i / seg),
            cz + r * math.sin(2 * math.pi * i / seg)) for i in range(seg)]
    return prism(name, pts, "y", y0, y1, coll)


def rrect(hw, hh, r, cx=0.0, cz=0.0, seg=10):
    pts = []
    for (sx, sz, a0) in ((1, 1, 0), (-1, 1, 90), (-1, -1, 180), (1, -1, 270)):
        ox, oz = cx + sx * (hw - r), cz + sz * (hh - r)
        for i in range(seg + 1):
            a = math.radians(a0 + 90 * i / seg)
            pts.append((ox + r * math.cos(a), oz + r * math.sin(a)))
    return pts


def mz(z):
    """Mirror a Z coordinate floor <-> ceiling."""
    return CAV_H - z


def temp_coll(name):
    c = bpy.data.collections.new(PREFIX + name)
    bpy.context.scene.collection.children.link(c)
    return c


def apply_bool(obj, operation, coll):
    """Boolean obj against every object in coll, then delete the operands."""
    if not coll.objects:
        bpy.data.collections.remove(coll)
        return
    mod = obj.modifiers.new("b", "BOOLEAN")
    mod.operation = operation
    mod.operand_type = "COLLECTION"
    mod.collection = coll
    mod.solver = "EXACT"
    dg = bpy.context.evaluated_depsgraph_get()
    dg.update()
    new_mesh = bpy.data.meshes.new_from_object(obj.evaluated_get(dg))
    old = obj.data
    obj.modifiers.remove(mod)
    obj.data = new_mesh
    new_mesh.name = obj.name
    bpy.data.meshes.remove(old)
    for o in list(coll.objects):
        me = o.data
        bpy.data.objects.remove(o)
        bpy.data.meshes.remove(me)
    bpy.data.collections.remove(coll)


def clean(obj):
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-5)
    bmesh.ops.dissolve_limit(bm, angle_limit=math.radians(0.5),
                             verts=bm.verts, edges=bm.edges)
    bmesh.ops.triangulate(bm, faces=bm.faces)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bm.to_mesh(obj.data)
    bm.free()
    obj.data.update()


def mesh_report(obj):
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    non_manifold = sum(1 for e in bm.edges if not e.is_manifold)
    vol = bm.calc_volume()
    bm.free()
    xs = [v.co.x for v in obj.data.vertices]
    ys = [v.co.y for v in obj.data.vertices]
    zs = [v.co.z for v in obj.data.vertices]
    return {
        "tris": len(obj.data.polygons),
        "non_manifold_edges": non_manifold,
        "volume_cm3": round(vol / 1000, 2),
        "size_mm": [round(max(xs) - min(xs), 2), round(max(ys) - min(ys), 2),
                    round(max(zs) - min(zs), 2)],
    }


def material(name, rgba):
    m = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    m.diffuse_color = rgba
    return m


# ---------------------------------------------------------------------- shell
def build_shell(coll):
    hh = CAV_H / 2 + WALL
    rings = []
    for y, inset in ((0.0, FRONT_CHAMFER), (FRONT_CHAMFER, 0.0), (DEPTH, 0.0)):
        rings.append([(x, y, z) for x, z in
                      rrect(OUT_HW - inset, hh - inset, CORNER_R - inset, 0, Z_MID)])
    shell = loft("Shell", rings, coll)

    # --- cavity and display window
    cut = temp_coll("cutA")
    box("cav", -CAV_HW, CAV_HW, FRONT_T, DEPTH + 1, 0, CAV_H, cut)
    win_hw = DISP_LED_L / 2 - LED_OVERLAP
    wz0 = Z_MID - (DISP_LED_H / 2 - LED_OVERLAP)
    wz1 = Z_MID + (DISP_LED_H / 2 - LED_OVERLAP)

    def win_ring(y, grow):
        return [(-win_hw - grow, y, wz0 - grow), (win_hw + grow, y, wz0 - grow),
                (win_hw + grow, y, wz1 + grow), (-win_hw - grow, y, wz1 + grow)]
    # 45 degree chamfer on the outside, 0.6 mm land that the LED faces rest on
    loft("win", [win_ring(-0.1, 1.1), win_ring(1.0, 0.0), win_ring(FRONT_T + 0.1, 0.0)], cut)
    apply_bool(shell, "DIFFERENCE", cut)

    # --- interior features
    add = temp_coll("addB")
    for sx in (1, -1):
        # display end stops (clear of the side header and its plugs)
        x0, x1 = sorted((sx * (DISP_PCB_L / 2 + DISP_END_CLEAR),
                         sx * (DISP_PCB_L / 2 + DISP_END_CLEAR + 1.6)))
        box("stop", x0, x1, FRONT_T - EMB, 9.0, -EMB, 6.0, add)
        box("stop", x0, x1, FRONT_T - EMB, 9.0, mz(6.0), CAV_H + EMB, add)
        # low rails that centre the display vertically
        x0, x1 = sorted((sx * 39.0, sx * 41.0))
        rail = (CAV_H - DISP_PCB_H) / 2 - DISP_V_CLEAR
        box("rail", x0, x1, FRONT_T - EMB, Y_DISP_BACK, -EMB, rail, add)
        box("rail", x0, x1, FRONT_T - EMB, Y_DISP_BACK, mz(rail), CAV_H + EMB, add)

    # screw bosses, left bay corners (floor + ceiling), 45 degree corbel underneath
    bx0, bx1, bh = -CAV_HW - EMB, -CAV_HW + 9.0, 6.8
    for flip in (False, True):
        f = mz if flip else (lambda z: z)
        z0, z1 = sorted((f(-EMB), f(bh)))
        box("boss", bx0, bx1, 34.0, Y_COVER, z0, z1, add)
        prism("boss_c", [(34.0 - bh - EMB, f(-EMB)), (34.0, f(-EMB)), (34.0, f(bh))],
              "x", bx0, bx1, add)

    # right wall: seat ledge + 45 degree retaining lip for the cover edge
    xw = CAV_HW + EMB
    lip = [(xw, Y_COVER - EMB), (CAV_HW - 1.2, Y_COVER + 1.2),
           (CAV_HW - 1.2, DEPTH), (xw, DEPTH)]
    seat = [(xw, Y_COVER - 1.5 - EMB), (CAV_HW - 1.2, Y_COVER - 0.2),
            (CAV_HW - 1.2, Y_COVER), (xw, Y_COVER)]
    # lips stay clear of the cover's USB-end hook posts (z 5.5-9.5) on the way in
    prism("lip", lip, "z", -EMB, 5.0, add)
    prism("lip", lip, "z", mz(5.0), CAV_H + EMB, add)
    prism("seat", seat, "z", -EMB, 4.0, add)
    prism("seat", seat, "z", mz(4.0), CAV_H + EMB, add)
    apply_bool(shell, "UNION", add)

    # --- holes
    cut = temp_coll("cutC")
    for cz in (3.4, mz(3.4)):
        cyl_y("pilot", SCREW_X, cz, 1.35, 35.0, DEPTH + 1, cut)     # M3 self-tapping
    usb_y = ESP_Y_TOP + ESP_USB_H / 2
    box("usb", CAV_HW - 0.3, OUT_HW + 1, usb_y - 4.0, Y_COVER - 0.1,
        Z_MID - 6.75, Z_MID + 6.75, cut)
    apply_bool(shell, "DIFFERENCE", cut)
    clean(shell)
    return shell


# ---------------------------------------------------------------------- cover
def build_cover(coll):
    xl = -CAV_HW + CLEAR
    xr = CAV_HW - 0.28
    # right edge is chamfered 45 degrees to tuck under the shell lip
    profile = [(xl, Y_COVER), (xr, Y_COVER), (xr - 1.2, Y_COVER + 1.2),
               (xr - 1.2, DEPTH), (xl, DEPTH)]
    cover = prism("RearCover", profile, "z", CLEAR, CAV_H - CLEAR, coll)

    add = temp_coll("addC")
    yb = Y_COVER + 0.2                                  # sink features into plate

    # stiffening ribs along both long edges; beside the ESP32 they guide its sides
    rib_z = ESP_Z0 - 0.35                               # 2.0
    box("rib", -75.0, 80.0, ESP_Y_BOT + 0.3, yb, 0.5, rib_z, add)
    box("rib", -75.0, 80.0, ESP_Y_BOT + 0.3, yb, mz(rib_z), mz(0.5), add)

    # pads the ESP32's tallest parts sit against
    box("pad_shield", ESP_X_ANT + 9.2, ESP_X_ANT + 21.2,
        ESP_Y_TOP + ESP_SHIELD_H, yb, Z_MID - 6, Z_MID + 6, add)
    box("pad_usb", ESP_X_USB - 5.1, ESP_X_USB - 0.3,
        ESP_Y_TOP + ESP_USB_H + 0.04, yb, Z_MID - 3, Z_MID + 3, add)

    catch_y = ESP_Y_BOT - 0.25                          # catch face
    # USB end: two rigid hooked posts beside the connector
    for zc in (7.5, mz(7.5)):
        box("usb_post", ESP_X_USB + ESP_END_CLEAR, ESP_X_USB + ESP_END_CLEAR + 1.2, catch_y - 1.0, yb,
            zc - 2.0, zc + 2.0, add)
        box("usb_catch", ESP_X_USB - 0.5, ESP_X_USB + ESP_END_CLEAR + 0.1, catch_y - 1.0, catch_y,
            zc - 2.0, zc + 2.0, add)
    # antenna end: rigid end stops + one flexible snap hook between them
    xs = ESP_X_ANT - ESP_END_CLEAR
    for z0, z1 in ((3.5, 7.0), (mz(7.0), mz(3.5))):
        box("ant_stop", xs - 1.5, xs, ESP_Y_BOT - 0.5, yb, z0, z1, add)
    box("ant_stem", xs - 1.2, xs, catch_y - 1.4, yb, Z_MID - 4.5, Z_MID + 4.5, add)
    prism("ant_catch", [(xs - 0.1, catch_y), (xs + 0.6, catch_y),
                        (xs + 0.6, catch_y - 0.4), (xs - 0.1, catch_y - 1.4)],
          "z", Z_MID - 4.5, Z_MID + 4.5, add)

    # spring fingers that press the display forward against the window lip
    tip_y = Y_DISP_BACK - 0.5                           # 0.5 mm preload
    for s in (-54.0, -22.0, 4.0):
        box("stem", s, s + 3.0, 24.0, yb, Z_MID - 4, Z_MID + 4, add)
        run = 26.0 - tip_y
        prism("arm", [(s + 1.3, 26.0), (s + 3.0, 26.0),
                      (s + 3.0 + run, tip_y), (s + 1.3 + run, tip_y)],
              "z", Z_MID - 4, Z_MID + 4, add)
    apply_bool(cover, "UNION", add)

    cut = temp_coll("cutD")
    for cz in (3.4, mz(3.4)):
        cyl_y("hole", SCREW_X, cz, 1.7, Y_COVER - 1, DEPTH + 1, cut)
    for side in (1, -1):
        for c in (58, 62, 66, 70, 74):
            x = side * c
            box("vent", x - 0.9, x + 0.9, Y_COVER - 1, DEPTH + 1, 8.5, 24.5, cut)
    apply_bool(cover, "DIFFERENCE", cut)
    clean(cover)
    return cover


# ------------------------------------------------------------ reference parts
def build_reference(coll):
    """Stand-ins for the real components, used for fit checks only."""
    parts = {}
    led = material(PREFIX + "led", (0.75, 0.1, 0.1, 1))
    pcb = material(PREFIX + "pcb", (0.1, 0.3, 0.7, 1))
    blk = material(PREFIX + "black", (0.05, 0.05, 0.05, 1))
    metal = material(PREFIX + "metal", (0.7, 0.7, 0.72, 1))

    def part(name, mat, *a):
        o = box("Ref_" + name, *a, coll)
        o.data.materials.append(mat)
        parts[name] = o
        return o

    zc = Z_MID
    part("display_leds", led, -DISP_LED_L / 2, DISP_LED_L / 2, FRONT_T, FRONT_T + 7.0,
         zc - DISP_LED_H / 2, zc + DISP_LED_H / 2)
    part("display_pcb", pcb, -DISP_PCB_L / 2, DISP_PCB_L / 2, Y_DISP_BACK - 1.6,
         Y_DISP_BACK, zc - DISP_PCB_H / 2, zc + DISP_PCB_H / 2)
    # matrix pin solder joints: two rows near the long edges, centre band is flat
    for i, zr in enumerate((zc - 12.0, zc + 12.0)):
        part("display_solder%d" % i, metal, -DISP_PCB_L / 2 + 2, DISP_PCB_L / 2 - 2,
             Y_DISP_BACK, Y_DISP_BACK + DISP_SOLDER, zr - 2.0, zr + 2.0)
    part("display_plugs", blk, DISP_PCB_L / 2, DISP_PCB_L / 2 + 14.0, Y_DISP_BACK - 4.2,
         Y_DISP_BACK - 1.6, zc - 6.35, zc + 6.35)

    part("esp_pcb", blk, ESP_X_ANT, ESP_X_USB, ESP_Y_BOT, ESP_Y_TOP, ESP_Z0, ESP_Z1)
    part("esp_shield", metal, ESP_X_ANT + 6.5, ESP_X_ANT + 24.5, ESP_Y_TOP,
         ESP_Y_TOP + ESP_SHIELD_H, zc - 8, zc + 8)
    part("esp_usb", metal, ESP_X_USB - 5.8, ESP_X_USB + ESP_USB_OVERHANG, ESP_Y_TOP,
         ESP_Y_TOP + ESP_USB_H, zc - ESP_USB_W / 2, zc + ESP_USB_W / 2)
    for i, zr in enumerate((ESP_Z0 + 1.45, ESP_Z1 - 1.45)):
        part("esp_header%d" % i, blk, ESP_X_ANT + 4.5, ESP_X_ANT + 44.6,
             ESP_Y_BOT - 8.5, ESP_Y_BOT, zr - 1.27, zr + 1.27)
    # jumper plugs on D14 / D12 / D13 / GND / VIN (last five pins at the USB end)
    part("esp_plugs", blk, ESP_X_ANT + 31.9, ESP_X_ANT + 44.6, ESP_Y_BOT - 16.5,
         ESP_Y_BOT - 2.5, ESP_Z0 + 0.18, ESP_Z0 + 2.72)
    usb_y = ESP_Y_TOP + ESP_USB_H / 2
    part("usb_cable_plug", blk, ESP_X_USB + ESP_USB_OVERHANG, OUT_HW + 18.0,
         usb_y - 3.25, usb_y + 3.25, zc - 6.2, zc + 6.2)
    return parts


def overlap_volume(a, b):
    """Volume (mm^3) shared by two objects."""
    mod = a.modifiers.new("chk", "BOOLEAN")
    mod.operation = "INTERSECT"
    mod.object = b
    mod.solver = "EXACT"
    dg = bpy.context.evaluated_depsgraph_get()
    dg.update()
    me = bpy.data.meshes.new_from_object(a.evaluated_get(dg))
    a.modifiers.remove(mod)
    bm = bmesh.new()
    bm.from_mesh(me)
    vol = abs(bm.calc_volume()) if bm.faces else 0.0
    bm.free()
    bpy.data.meshes.remove(me)
    return round(vol, 3)


# ----------------------------------------------------------------- print copies
def print_copy(src, name, matrix, coll):
    me = src.data.copy()
    me.name = name
    me.transform(matrix)
    xs = [v.co.x for v in me.vertices]
    ys = [v.co.y for v in me.vertices]
    zs = [v.co.z for v in me.vertices]
    me.transform(Matrix.Translation((-(max(xs) + min(xs)) / 2,
                                     -(max(ys) + min(ys)) / 2, -min(zs))))
    bm = bmesh.new()
    bm.from_mesh(me)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bm.to_mesh(me)
    bm.free()
    ob = bpy.data.objects.new(name, me)
    coll.objects.link(ob)
    return ob


# ------------------------------------------------------------------------ main
def purge():
    for o in [o for o in bpy.data.objects if o.users_collection and any(
            c.name.startswith("Enclosure") or c.name.startswith(PREFIX)
            for c in o.users_collection)]:
        me = o.data
        bpy.data.objects.remove(o)
        if me and me.users == 0:
            bpy.data.meshes.remove(me)
    for c in [c for c in bpy.data.collections
              if c.name.startswith("Enclosure") or c.name.startswith(PREFIX)]:
        bpy.data.collections.remove(c)


def build():
    scene = bpy.context.scene
    scene.unit_settings.system = "METRIC"
    scene.unit_settings.scale_length = 0.001
    scene.unit_settings.length_unit = "MILLIMETERS"
    purge()

    def coll(name):
        c = bpy.data.collections.new(name)
        scene.collection.children.link(c)
        return c

    c_parts = coll("Enclosure")
    c_ref = coll("Enclosure reference parts")
    c_print = coll("Enclosure print layout")

    shell = build_shell(c_parts)
    cover = build_cover(c_parts)
    shell.data.materials.append(material(PREFIX + "shell", (0.12, 0.12, 0.13, 1)))
    cover.data.materials.append(material(PREFIX + "cover", (0.85, 0.45, 0.1, 1)))
    refs = build_reference(c_ref)

    # print orientation: shell front face on the bed, cover outer face on the bed
    shell_p = print_copy(shell, "Print_Shell", Matrix.Rotation(math.radians(90), 4, "X"), c_print)
    cover_p = print_copy(cover, "Print_RearCover", Matrix.Rotation(math.radians(-90), 4, "X"), c_print)
    cover_p.location.y = 50.0
    c_print.hide_viewport = True

    clashes = {}
    for name, ref in refs.items():
        for enc in (shell, cover):
            v = overlap_volume(enc, ref)
            if v > 0.01:
                clashes["%s x %s" % (enc.name, name)] = v
    clashes["Shell x RearCover"] = overlap_volume(shell, cover)

    return {
        "shell": mesh_report(shell),
        "cover": mesh_report(cover),
        "print_shell": mesh_report(shell_p),
        "print_cover": mesh_report(cover_p),
        "clashes_mm3": clashes,
    }


result = build()
