#!/usr/bin/env python3
"""Generate a complete, wired Proteus 8.13 schematic project (diode_tester.pdsprj)
for the IC Diode Tester firmware (v1.18).

Preserves the exact Proteus 8.13 device/SPICE library cache and simulation options
from the seed project, and populates OBJECT DATA with all components, Virtual
Terminal (115200 baud), DC Ammeter, DC Voltmeter, wires, junctions, and net
terminals on an exact 100-mil (254,000 * 10nm) grid.
"""
import argparse
import os
from pathlib import Path
import struct
import zipfile

G = 254000  # 100 mil in Proteus 10nm units
HERE = Path(os.path.abspath(__file__)).parent
PDSPRJ = HERE / "diode_tester.pdsprj"
HEX_PATH = HERE / "diode_tester_v1.18.hex"


def pack_str(s: str) -> bytes:
    b = s.encode("ascii")
    assert len(b) < 255
    return b"\xff" + bytes([len(b)]) + b


def pack_label(
    text: str,
    kind: str,
    x: int,
    y: int,
    ang: int = 0,
    mir: int = 0,
    flags: int = 0x32,
    h: int = 0x5D048,
    vis: int = 1,
    font: str = "Default Font",
    extra_flag: int = 4,
) -> bytes:
    out = bytearray()
    out += pack_str(text)
    out += struct.pack("<iiHH", x * G, y * G, ang, mir)
    out += struct.pack("<HI", extra_flag, flags)
    out += struct.pack("<II", h, 0x000319C0)
    out += b"\x00\x00\x00\x00"
    out += bytes([vis, 0x20, 0xFF, 0x01 if vis else 0x00])
    out += font.encode("ascii") + b"\x00"
    out += kind.encode("ascii") + b"\x00"
    out += b"\x00\x00\x00\x00"
    return bytes(out)


def pack_component(
    sym: str,
    npins: int,
    ref: str,
    val: str,
    subckt: str,
    props: str,
    cx: int,
    cy: int,
    ang: int = 0,
    mir: int = 0,
    uid: int = 1,
    pin_wires: list = None,
    interactive: bool = False,
    ref_pos=None,
    val_pos=None,
    ref_vis: int = 1,
    val_vis: int = 1,
    prop_vis: int = 1,
    val_ang: int = 0,
    ref_ang: int = 0,
    props_in_label: bool = False,
    tag: int = 0x00,
) -> tuple:
    """Return (bytes, pin_slot_offsets_relative_to_start)."""
    rx, ry = ref_pos if ref_pos else (cx, cy + 2)
    vx, vy = val_pos if val_pos else (cx, cy - 2)
    sx, sy = cx, cy

    b = bytearray()
    b += bytes([tag])
    # Label 1: COMPONENT ID
    b += pack_label(ref, "COMPONENT ID", rx, ry, ref_ang, 0, 0x32, 0x0005D048, ref_vis, extra_flag=0)
    # Label 2: COMPONENT VALUE
    b += pack_label(val, "COMPONENT VALUE", vx, vy, val_ang, 0, 0x35, 0x0003E030, val_vis, extra_flag=4)
    # Label 3: SUBCKT NAME
    b += pack_label(subckt, "SUBCKT NAME", sx, sy, 0, 0, 0x31, 0x0003E030, 0, extra_flag=4)
    # Label 4: PROPERTIES
    b += pack_label(props if props_in_label else "", "PROPERTIES", sx, sy, 0, 0, 0x30, 0x0003E030, 1 if not props_in_label else prop_vis, extra_flag=4)
    b += struct.pack("<I", len(props))
    if not props_in_label:
        b += props.encode("ascii")
    b += struct.pack("<HB", npins, len(sym)) + sym.encode("ascii")
    b += struct.pack("<iiHHI", cx * G, cy * G, ang, mir, uid)
    b += b"\x00\x00\x00\x00" + (b"\x10" if interactive else b"\x00") + b"\x00\x00\x00\x00"
    slot_base = len(b)
    if pin_wires is None:
        pin_wires = [0] * npins
    assert len(pin_wires) == npins
    for w in pin_wires:
        b += struct.pack("<I", w)
    return bytes(b), slot_base


def pack_terminal(sym: str, label: str, x: int, y: int, ang: int = 0, mir: int = 0, wire_ptr: int = 0) -> tuple:
    tflag = 0x0009 if sym == "$TERDEFAULT" else 0x000D
    lx, ly = (x + 2, y) if (ang == 0 and mir == 1) else (x - 2, y)
    if sym == "$TERPOWER":
        lx, ly = x, y + 2
    elif sym == "$TERGROUND":
        lx, ly = x, y - 2
    b = bytearray()
    b += struct.pack("<BiiHHB", 0x10, x * G, y * G, ang, mir, len(sym))
    b += sym.encode("ascii")
    b += struct.pack("<HI", tflag, 0)
    b += pack_label(label, "TERMINAL LABEL", lx, ly, 0, 0, 0x34, 0x0003E030, 1, extra_flag=8)
    slot_off = len(b)
    b += struct.pack("<I", wire_ptr)
    return bytes(b), slot_off


def pack_wire(pts: list) -> bytes:
    b = bytearray()
    b += bytes.fromhex("001d00000000c09e00000040000001ffffff00ffffff00027f")
    b += b"WIRE\x00\x00\x00"
    b += struct.pack("<H", len(pts))
    for px, py in pts:
        b += struct.pack("<ii", px * G, py * G)
    return bytes(b)


def pack_junction(x: int, y: int, wires: list) -> bytes:
    w = (wires + [0, 0, 0, 0])[:4]
    return struct.pack("<Bii4I", 0x01, x * G, y * G, *w)


def rot_pt(dx: int, dy: int, ang: int, mir: int = 0) -> tuple:
    if mir:
        dx = -dx
    if ang == 0:
        return dx, dy
    if ang == 900:
        return -dy, dx
    if ang == 1800:
        return -dx, -dy
    if ang == 2700:
        return dy, -dx
    raise ValueError(ang)


class SchematicBuilder:
    def __init__(self, base_offset: int):
        self.base_offset = base_offset
        self.uid = 1
        self.objects = []    # logical items streamed in order
        self.comps = []
        self.terms = []
        self.wires_pts = []  # queued wire polylines
        self.wires = []      # populated in finalize() as (offset_in_dsn, pts)
        self.junctions = []  # list of (x, y)

    def add_comp(self, sym, npins, ref, val, subckt, props, cx, cy, ang=0, mir=0,
                 pin_local_coords=None, interactive=False, ref_pos=None, val_pos=None,
                 ref_vis=1, val_vis=1, prop_vis=1, val_ang=0, ref_ang=0, props_in_label=False, tag=0x00):
        uid = self.uid
        self.uid += 1
        raw, slot_rel = pack_component(
            sym, npins, ref, val, subckt, props, cx, cy, ang, mir, uid,
            interactive=interactive, ref_pos=ref_pos, val_pos=val_pos,
            ref_vis=ref_vis, val_vis=val_vis, prop_vis=prop_vis,
            val_ang=val_ang, ref_ang=ref_ang, props_in_label=props_in_label, tag=tag,
        )
        pins_world = []
        if pin_local_coords:
            for idx, (lx, ly) in pin_local_coords.items():
                dx, dy = rot_pt(lx, ly, ang, mir)
                pins_world.append((idx, cx + dx, cy + dy))
        self.comps.append(ref)
        self.objects.append(("comp", raw, slot_rel, ref, npins, sorted(pins_world, key=lambda t: t[0])))
        return uid

    def add_term(self, sym, label, x, y, ang=0, mir=0):
        # Wire attachment tip:
        # $TERDEFAULT: ang=0,mir=0 -> (x+1,y); ang=0,mir=1 -> (x-1,y)
        # $TERPOWER:   ang=0,mir=0 -> (x,y-1)
        # $TERGROUND:  ang=0,mir=0 -> (x,y+1)
        if sym == "$TERDEFAULT":
            tip = (x - 1 if mir else x + 1, y)
        elif sym == "$TERPOWER":
            tip = (x, y - 1)
        elif sym == "$TERGROUND":
            tip = (x, y + 1)
        else:
            raise ValueError(sym)
        raw, slot_rel = pack_terminal(sym, label, x, y, ang, mir)
        self.terms.append(label)
        self.objects.append(("term", raw, slot_rel, label, tip))

    def add_wire(self, pts):
        self.wires_pts.append(pts)

    def add_junction(self, x, y):
        self.junctions.append((x, y))
        self.objects.append(("junc", x, y))

    def finalize(self) -> bytes:
        # Match every object slot to its wire index; each wire must have exactly 2 owners.
        def match_wires(px, py):
            return [wid for wid, pts in enumerate(self.wires_pts) if pts[0] == (px, py) or pts[-1] == (px, py)]

        ref_counts = [0] * len(self.wires_pts)
        bound = []
        for obj in self.objects:
            kind = obj[0]
            if kind == "comp":
                _, raw, slot_rel, ref, npins, pins_world = obj
                slots = []
                for idx, px, py in pins_world:
                    hits = match_wires(px, py)
                    assert len(hits) == 1, f"{ref} pin[{idx}] at ({px},{py}) matched {len(hits)} wires"
                    slots.append((idx, hits[0]))
                    ref_counts[hits[0]] += 1
                bound.append(("comp", raw, slot_rel, slots))
            elif kind == "term":
                _, raw, slot_rel, label, (tx, ty) = obj
                hits = match_wires(tx, ty)
                assert len(hits) == 1, f"Terminal {label} at ({tx},{ty}) matched {len(hits)} wires"
                ref_counts[hits[0]] += 1
                bound.append(("term", raw, slot_rel, hits[0]))
            elif kind == "junc":
                _, jx, jy = obj
                hits = match_wires(jx, jy)
                assert 2 <= len(hits) <= 4, f"Junction ({jx},{jy}) hits={len(hits)}"
                for wid in hits:
                    ref_counts[wid] += 1
                bound.append(("junc", jx, jy, hits))

        for wid, cnt in enumerate(ref_counts):
            assert cnt == 2, f"Wire #{wid} {self.wires_pts[wid]} has {cnt} endpoints (expected 2)"

        # Proteus streams wires inline immediately after the 2nd object that references them.
        buf = bytearray(b"OBJECT DATA\x00")
        seen = set()
        patch_slots = {wid: [] for wid in range(len(self.wires_pts))}
        wire_offset = {}

        for item in bound:
            kind = item[0]
            obj_start = len(buf)
            to_emit = []
            if kind == "comp":
                _, raw, slot_rel, slots = item
                buf += raw
                for idx, wid in slots:
                    patch_slots[wid].append(obj_start + slot_rel + idx * 4)
                    if wid in seen:
                        to_emit.append(wid)
                    else:
                        seen.add(wid)
            elif kind == "term":
                _, raw, slot_rel, wid = item
                buf += raw
                patch_slots[wid].append(obj_start + slot_rel)
                if wid in seen:
                    to_emit.append(wid)
                else:
                    seen.add(wid)
            elif kind == "junc":
                _, jx, jy, hits = item
                buf += pack_junction(jx, jy, [0, 0, 0, 0])
                for slot_i, wid in enumerate(hits):
                    patch_slots[wid].append(obj_start + 9 + slot_i * 4)
                    if wid in seen:
                        to_emit.append(wid)
                    else:
                        seen.add(wid)

            for wid in to_emit:
                wire_offset[wid] = self.base_offset + len(buf)
                buf += pack_wire(self.wires_pts[wid])

        assert len(wire_offset) == len(self.wires_pts)
        for wid, slots in patch_slots.items():
            for slot_off in slots:
                struct.pack_into("<I", buf, slot_off, wire_offset[wid])

        self.wires = [(wire_offset[w], pts) for w, pts in enumerate(self.wires_pts)]
        buf += b"\xff"
        return bytes(buf)


def build(dut_mode: str = "1n4148", out_path: Path = PDSPRJ, no_meters: bool = False):
    # Read clean seed project (never re-read our own generated output)
    seed_path = HERE / "Project Backups" / "diode_tester [Autosaved].pdsprj"
    if not seed_path.exists():
        seed_path = Path(r"C:\Users\EL3ATTY\.gemini\antigravity\brain\9f60ff00-b6d7-4928-befe-5c23720b6291\scratch\diode_tester_orig.pdsprj")
    assert seed_path.exists(), f"Missing clean seed project: {seed_path}"
    with zipfile.ZipFile(seed_path, "r") as zin:
        entries = {name: zin.read(name) for name in zin.namelist()}

    empty_cdb_pds = HERE / "Project Backups" / "diode_tester [20261203, 19-12-24].pdsprj"
    if empty_cdb_pds.exists():
        with zipfile.ZipFile(empty_cdb_pds, "r") as zb:
            if "ROOT.CDB" in zb.namelist():
                entries["ROOT.CDB"] = zb.read("ROOT.CDB")
    dsn = entries["ROOT.DSN"]
    icf1 = dsn.find(b"ISIS CIRCUIT FILE")
    obj_start = dsn.find(b"OBJECT DATA", icf1)
    icf2 = dsn.find(b"ISIS CIRCUIT FILE", obj_start)
    assert obj_start != -1 and icf2 != -1

    prefix = dsn[:obj_start]
    suffix = dsn[icf2:]

    sb = SchematicBuilder(base_offset=len(prefix))

    # ---------------- 1. Microcontroller U1 (ATMEGA328P) ----------------
    u1_props = (
        "{PACKAGE=QFP80P900X900X120-32}\n"
        "{PRIMITIVE=DIGITAL,ATMEGA328P}\n"
        "{MODDLL=AVR2.DLL}\n"
        "{ITFMOD=AVR}\n"
        f"{{PROGRAM={str(HEX_PATH)}}}\n"
        "{TRACE_DEFAULT=1}\n"
        "{CODEGEN=AVRASM2}\n"
        "{CLKDIV8=1}\n"
        "{CKOUT=1}\n"
        "{RSTDISBL=1}\n"
        "{WDTON=1}\n"
        "{BOOTRST=1}\n"
        "{CKSEL=14}\n"
        "{BOOTSZ=0}\n"
        "{CLOCK=16MHz}\n"
        "{SUT=2}\n"
        "{MODDATA=1024,255}\n"
        "{DISASM_BIN=0}\n"
    )
    sb.add_comp(
        "ATMEGA328P", 29, "U1", "ATMEGA328P", "ATMEGA328P", u1_props,
        -44, 14, ang=0, mir=0,
        pin_local_coords={
            10: (0, 0),     # PD0/RXD
            9:  (0, -1),    # PD1/TXD
            24: (0, -10),   # AVCC
            1:  (26, -1),   # PB1/OC1A (D9)
            23: (26, -9),   # PC0/ADC0 (A0)
            17: (26, -15),  # PC6/RESET
        },
        ref_pos=(-44, 16), val_pos=(-44, -4), prop_vis=0,
    )
    sb.add_term("$TERDEFAULT", "RXD", -47, 14, ang=0, mir=0)
    sb.add_wire([(-44, 14), (-46, 14)])
    sb.add_term("$TERDEFAULT", "TXD", -47, 13, ang=0, mir=0)
    sb.add_wire([(-44, 13), (-46, 13)])
    sb.add_term("$TERPOWER", "VCC", -46, 6, ang=0, mir=0)
    sb.add_wire([(-44, 4), (-46, 4), (-46, 5)])

    sb.add_term("$TERDEFAULT", "PWM", -15, 13, ang=0, mir=1)
    sb.add_wire([(-18, 13), (-16, 13)])
    sb.add_term("$TERDEFAULT", "VF_OUT", -15, 5, ang=0, mir=1)
    sb.add_wire([(-18, 5), (-16, 5)])
    sb.add_term("$TERPOWER", "VCC", -16, 1, ang=0, mir=0)
    sb.add_wire([(-18, -1), (-16, -1), (-16, 0)])

    # ---------------- 2. Virtual Terminal VT1 (115200 8N1) ----------------
    vt_props = (
        "{PRIMITIVE=DIGITAL}\n"
        "{MODDLL=VTERM.DLL}\n"
        "{BAUDRATE=115200}\n"
        "{DATABITS=8}\n"
        "{PARITY=NONE}\n"
        "{STOPBITS=1}\n"
        "{XONXOFF=0}\n"
        "{SIGPOL=0}\n"
        "{CTLPOL=0}\n"
        "{TRACE=1}\n"
    )
    sb.add_comp(
        "$IVIRTUAL TERMINAL", 4, "", "", "$IVIRTUAL TERMINAL", vt_props,
        -30, -16, ang=0, mir=0,
        pin_local_coords={0: (-9, 3), 2: (-9, 1)},  # RXD, TXD
        interactive=True, ref_pos=(-30, -11), val_pos=(-30, -21), ref_vis=1, val_vis=1, prop_vis=0,
    )
    sb.add_term("$TERDEFAULT", "TXD", -42, -13, ang=0, mir=0)
    sb.add_wire([(-39, -13), (-41, -13)])
    sb.add_term("$TERDEFAULT", "RXD", -42, -15, ang=0, mir=0)
    sb.add_wire([(-39, -15), (-41, -15)])

    # ---------------- 3. PWM Filter + 10:1 Divider ----------------
    res_props = "{PRIMITIVE=ANALOG}\n{PRIMTYPE=RESISTOR}\n{PACKAGE=RES40}\n"
    cap_props = "{PRIMITIVE=ANALOGUE,CAPACITOR}\n{PACKAGE=CAP10}\n"

    sb.add_term("$TERDEFAULT", "PWM", -8, 16, ang=0, mir=0)
    sb.add_wire([(-7, 16), (-6, 16)])
    sb.add_comp("RES", 2, "R2", "10k", "RES", res_props, -4, 16, ang=0,
                pin_local_coords={0: (-2, 0), 1: (3, 0)}, ref_pos=(-4, 18), val_pos=(-4, 14), prop_vis=0)
    sb.add_wire([(-1, 16), (1, 16)])
    sb.add_wire([(1, 16), (3, 16)])
    sb.add_wire([(1, 16), (1, 13)])
    sb.add_junction(1, 16)
    sb.add_comp("CAP", 2, "C1", "470n", "CAP", cap_props, 1, 11, ang=900,
                pin_local_coords={0: (-2, 0), 1: (2, 0)}, ref_pos=(3, 12), val_pos=(3, 10), prop_vis=0, props_in_label=True)
    sb.add_wire([(1, 9), (1, 8)])
    sb.add_term("$TERGROUND", "", 1, 7, ang=0, mir=0)

    sb.add_comp("RES", 2, "R3", "10k", "RES", res_props, 5, 16, ang=0,
                pin_local_coords={0: (-2, 0), 1: (3, 0)}, ref_pos=(5, 18), val_pos=(5, 14), prop_vis=0)
    sb.add_wire([(8, 16), (10, 16)])
    sb.add_wire([(10, 16), (14, 16)])
    sb.add_wire([(10, 16), (10, 13)])
    sb.add_junction(10, 16)
    sb.add_comp("CAP", 2, "C2", "470n", "CAP", cap_props, 10, 11, ang=900,
                pin_local_coords={0: (-2, 0), 1: (2, 0)}, ref_pos=(12, 12), val_pos=(12, 10), prop_vis=0, props_in_label=True)
    sb.add_wire([(10, 9), (10, 8)])
    sb.add_term("$TERGROUND", "", 10, 7, ang=0, mir=0)

    sb.add_wire([(14, 16), (18, 16)])
    sb.add_wire([(14, 16), (14, 14)])
    sb.add_junction(14, 16)
    sb.add_comp("RES", 2, "R4", "2.2k", "RES", res_props, 14, 11, ang=900,
                pin_local_coords={0: (-2, 0), 1: (3, 0)}, ref_pos=(16, 12), val_pos=(16, 10), prop_vis=0)
    sb.add_wire([(14, 9), (14, 8)])
    sb.add_comp("RES", 2, "R5", "22", "RES", res_props, 14, 5, ang=900,
                pin_local_coords={0: (-2, 0), 1: (3, 0)}, ref_pos=(16, 6), val_pos=(16, 4), prop_vis=0)
    sb.add_wire([(14, 3), (14, 2)])
    sb.add_term("$TERGROUND", "", 14, 1, ang=0, mir=0)

    # ---------------- 4. Current Sink (U2:A + Q1 + R1) ----------------
    opamp_props = (
        "{SPICELIB=NATOA}\n"
        "{SPICEPINS=+IP,-IP,V+,V-,OP}\n"
        "{PACKAGE=DIL08}\n"
        "{PRIMITIVE=ANALOG,SUBCKT}\n"
        "{SPICEMODEL=LM358/NS}\n"
    )
    sb.add_comp(
        "LM358", 5, "U2:A", "LM358", "LM358", opamp_props,
        22, 15, ang=0,
        pin_local_coords={0: (-4, 1), 1: (-4, -1), 2: (4, 0), 3: (-1, 4), 4: (-1, -4)},
        ref_pos=(23, 18), val_pos=(23, 12), prop_vis=0,
    )
    sb.add_wire([(18, 14), (18, 7), (32, 7)])
    sb.add_wire([(26, 15), (28, 15)])
    sb.add_wire([(21, 19), (21, 20)])
    sb.add_term("$TERPOWER", "VCC", 21, 21, ang=0, mir=0)
    sb.add_wire([(21, 11), (21, 10)])
    sb.add_term("$TERGROUND", "", 21, 9, ang=0, mir=0)

    bjt_props = (
        "{SPICELIB=FAIRCHLD}\n"
        "{PACKAGE=TO92}\n"
        "{PRIMITIVE=ANALOGUE,NPN}\n"
        "{SPICEMODEL=2N3904}\n"
    )
    sb.add_comp(
        "2N3904", 3, "Q1", "2N3904", "2N3904", bjt_props,
        32, 12, ang=0,
        pin_local_coords={0: (-4, 3), 1: (0, 6), 2: (0, 0)},  # B, C, E
        ref_pos=(34, 16), val_pos=(34, 14), prop_vis=0,
    )
    sb.add_wire([(32, 12), (32, 7)])
    sb.add_wire([(32, 7), (32, 6)])
    sb.add_junction(32, 7)
    sb.add_comp("RES", 2, "R1", "324", "RES", res_props, 32, 3, ang=900,
                pin_local_coords={0: (-2, 0), 1: (3, 0)}, ref_pos=(34, 4), val_pos=(34, 2), prop_vis=0)
    sb.add_wire([(32, 1), (32, 0)])
    sb.add_term("$TERGROUND", "", 32, -1, ang=0, mir=0)

    sb.add_wire([(32, 18), (32, 19)])
    sb.add_wire([(32, 19), (32, 21)])
    sb.add_wire([(32, 19), (36, 19)])
    sb.add_junction(32, 19)
    sb.add_term("$TERDEFAULT", "K_NODE", 37, 19, ang=0, mir=1)

    # ---------------- 5. DUT Path (VCC -> AM1 -> DUT -> K_NODE) ----------------
    am_props = "{MODDLL=READOUT}\n{MODFILE=DCIMETER}\n{STATE=2}\n"
    dio_props = (
        "{PRIMITIVE=ANALOG,DIODE}\n"
        "{SPICELIB=DIODESINC}\n"
        "{PACKAGE=DO35}\n"
        "{SPICEMODEL=1N4148}\n"
    )
    if dut_mode == "7402in":
        if no_meters:
            sb.add_term("$TERPOWER", "VCC", 32, 32, ang=0, mir=0)
            sb.add_wire([(32, 30), (32, 31)])
        else:
            sb.add_comp(
                "$IDC AMMETER", 2, "", "", "$IDC AMMETER", am_props,
                32, 35, ang=2700,
                pin_local_coords={0: (-3, 0), 1: (3, 0)},  # + -> (32,38), - -> (32,32)
                interactive=True, ref_pos=(35, 36), val_pos=(35, 34), ref_vis=1, val_vis=1, prop_vis=0, props_in_label=True, tag=0x08,
            )
            sb.add_term("$TERPOWER", "VCC", 32, 41, ang=0, mir=0)
            sb.add_wire([(32, 38), (32, 40)])
            sb.add_wire([(32, 32), (32, 30)])
        sb.add_comp("RES", 2, "RDUT", "4.78k", "RES", res_props, 32, 28, ang=2700,
                    pin_local_coords={0: (-2, 0), 1: (3, 0)}, ref_pos=(35, 29), val_pos=(35, 27), prop_vis=0)
        sb.add_wire([(32, 25), (32, 24)])
    else:
        if no_meters:
            sb.add_term("$TERPOWER", "VCC", 32, 27, ang=0, mir=0)
            sb.add_wire([(32, 24), (32, 26)])
        else:
            sb.add_comp(
                "$IDC AMMETER", 2, "", "", "$IDC AMMETER", am_props,
                32, 28, ang=2700,
                pin_local_coords={0: (-3, 0), 1: (3, 0)},  # + -> (32,31), - -> (32,25)
                interactive=True, ref_pos=(35, 29), val_pos=(35, 27), ref_vis=1, val_vis=1, prop_vis=0, props_in_label=True, tag=0x08,
            )
            sb.add_term("$TERPOWER", "VCC", 32, 34, ang=0, mir=0)
            sb.add_wire([(32, 31), (32, 33)])
            sb.add_wire([(32, 25), (32, 24)])

    sb.add_comp(
        "1N4148", 2, "D1", "1N4148", "1N4148", dio_props,
        32, 23, ang=2700,
        pin_local_coords={0: (-1, 0), 1: (2, 0)},  # A -> (32,24), K -> (32,21)
        ref_pos=(34, 24), val_pos=(34, 22), prop_vis=0,
    )

    # ---------------- 6. Difference Amplifier + Voltmeter ----------------
    sb.add_comp(
        "LM358", 5, "U2:B", "LM358", "LM358", opamp_props,
        22, -15, ang=0,
        pin_local_coords={0: (-4, 1), 1: (-4, -1), 2: (4, 0), 3: (-1, 4), 4: (-1, -4)},
        ref_pos=(23, -12), val_pos=(23, -18), prop_vis=0,
    )
    sb.add_wire([(21, -11), (21, -10)])
    sb.add_term("$TERPOWER", "VCC", 21, -9, ang=0, mir=0)
    sb.add_wire([(21, -19), (21, -20)])
    sb.add_term("$TERGROUND", "", 21, -21, ang=0, mir=0)

    sb.add_wire([(18, -14), (14, -14)])
    sb.add_comp("RES", 2, "R6", "100k", "RES", res_props, 14, -9, ang=900,
                pin_local_coords={0: (-2, 0), 1: (3, 0)}, ref_pos=(16, -8), val_pos=(16, -10), prop_vis=0)
    sb.add_wire([(14, -6), (14, -5)])
    sb.add_term("$TERPOWER", "VCC", 14, -4, ang=0, mir=0)
    sb.add_wire([(14, -11), (14, -14)])

    sb.add_comp("RES", 2, "R7", "100k", "RES", res_props, 9, -14, ang=0,
                pin_local_coords={0: (-2, 0), 1: (3, 0)}, ref_pos=(9, -12), val_pos=(9, -16), prop_vis=0)
    sb.add_wire([(12, -14), (14, -14)])
    sb.add_wire([(7, -14), (4, -14), (4, -17)])
    sb.add_term("$TERGROUND", "", 4, -18, ang=0, mir=0)
    sb.add_junction(14, -14)

    sb.add_wire([(18, -16), (16, -16), (16, -19)])
    sb.add_comp("RES", 2, "R8", "100k", "RES", res_props, 11, -19, ang=0,
                pin_local_coords={0: (-2, 0), 1: (3, 0)}, ref_pos=(11, -17), val_pos=(11, -21), prop_vis=0)
    sb.add_wire([(14, -19), (16, -19)])
    sb.add_wire([(9, -19), (8, -19)])
    sb.add_term("$TERDEFAULT", "K_NODE", 7, -19, ang=0, mir=0)

    sb.add_comp("RES", 2, "R9", "100k", "RES", res_props, 22, -23, ang=0,
                pin_local_coords={0: (-2, 0), 1: (3, 0)}, ref_pos=(22, -21), val_pos=(22, -25), prop_vis=0)
    sb.add_wire([(16, -19), (16, -23), (20, -23)])
    sb.add_wire([(25, -23), (28, -23), (28, -15)])
    sb.add_junction(16, -19)

    sb.add_wire([(26, -15), (28, -15)])
    sb.add_wire([(28, -15), (32, -15)])
    sb.add_junction(28, -15)
    sb.add_junction(32, -15)
    if no_meters:
        sb.add_wire([(32, -15), (38, -15)])
    else:
        sb.add_wire([(32, -15), (36, -15)])
        sb.add_wire([(36, -15), (38, -15)])
        sb.add_junction(36, -15)
    sb.add_term("$TERDEFAULT", "VF_OUT", 39, -15, ang=0, mir=1)

    sb.add_comp("RES", 2, "R10", "1k", "RES", res_props, 32, -21, ang=900,
                pin_local_coords={0: (-2, 0), 1: (3, 0)}, ref_pos=(30, -20), val_pos=(30, -22), prop_vis=0)
    sb.add_wire([(32, -15), (32, -18)])
    sb.add_wire([(32, -23), (32, -24)])
    sb.add_term("$TERGROUND", "", 32, -25, ang=0, mir=0)

    if not no_meters:
        vm_props = "{LOAD=100M}\n{MODDLL=READOUT}\n{MODFILE=DCVMETER}\n{STATE=2}\n"
        sb.add_comp(
            "$IDC VOLTMETER", 2, "", "", "$IDC VOLTMETER", vm_props,
            36, -20, ang=0,
            pin_local_coords={0: (0, -3), 1: (0, 3)},  # - -> (36,-23), + -> (36,-17)
            interactive=True, ref_pos=(38, -19), val_pos=(38, -21), ref_vis=1, val_vis=1, prop_vis=0, tag=0x08,
        )
        sb.add_wire([(36, -15), (36, -17)])
        sb.add_wire([(36, -23), (36, -24)])
        sb.add_term("$TERGROUND", "", 36, -25, ang=0, mir=0)

    obj_data = sb.finalize()
    new_dsn = bytearray(prefix + obj_data + suffix)
    new_icf2 = len(prefix) + len(obj_data)
    struct.pack_into("<I", new_dsn, icf1 - 4, new_icf2 + 48)
    struct.pack_into("<I", new_dsn, new_icf2 + 63, icf1)
    struct.pack_into("<I", new_dsn, new_icf2 + 85, new_icf2)
    assert new_dsn[new_icf2 + 61 : new_icf2 + 63] == b"\x02\x00"
    new_dsn = bytes(new_dsn)

    # Rebuild zip preserving PROJECT.XML, SCRIPTS/PWRRAILS.DAT, ROOT.CDB, ROOT.DSN
    out_path.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out_path, "w", compression=zipfile.ZIP_DEFLATED) as zout:
        for name, data in entries.items():
            if name == "ROOT.DSN":
                zout.writestr(name, new_dsn)
            else:
                zout.writestr(name, data)

    print(f"Wrote {out_path}: {len(sb.comps)} components, {len(sb.terms)} terminals, {len(sb.wires)} wires, {len(sb.junctions)} junctions")
    print(f"ROOT.DSN size: {len(new_dsn)} B (OBJECT DATA {len(obj_data)} B)")


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--dut", choices=["1n4148", "7402in"], default="1n4148")
    ap.add_argument("--out", type=Path, default=PDSPRJ)
    ap.add_argument("--no-meters", action="store_true")
    args = ap.parse_args()
    build(args.dut, args.out, no_meters=args.no_meters)
