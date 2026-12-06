# Builds display_holder.FCStd: a parametric PartDesign model of a holder for the
# Waveshare ESP32-S3-Touch-LCD-2.1, mounting it behind a metal plate with an
# undersized round hole (glass against the back of the plate).
#
# The FCStd is the thing to edit. Every dimension lives in the "Params"
# spreadsheet; the sketches are fully constrained, with their constraints
# bound to those cells, and the solids are Revolution/Pad/Pocket features.
# Change a cell, press Recompute, and both bodies follow. Rerun this script
# only to start over from these defaults or to re-export the print files:
#
#   /Applications/FreeCAD.app/Contents/Resources/bin/freecadcmd \
#       -c "exec(open('hardware/display_holder.py').read())"
#
# Parts:
#   Ring    - flange fixed to the back of the plate; its bore centres the 75 mm
#             cover glass; three posts carry the bracket.
#   Bracket - spider screwed to the display's four M2 standoffs, then to the
#             posts. The posts are PRELOAD short, so tightening it presses the
#             glass on the plate.
#
# Coordinates: Z = 0 is the back face of the plate; +Z points into the
# enclosure. Seen from behind, +X right, +Y up. Angles are degrees from +X.
#
# If ref/ESP32-S3-Touch-LCD-2_1_asm.stp exists (Waveshare's model, see
# README.md), the display is added as a reference and checked for collisions.

import math
import os

import FreeCAD as App
import Part
import Sketcher
from FreeCAD import Vector as V

# (alias, value or "=formula", note). Formulas may use earlier aliases.
PARAMS = [
    ("Display", None, None),
    ("CurvedGlass", 0, "0 = ESP32-S3-Touch-LCD-2.1 (flat glass), 1 = 2.1B (2.5D curved glass)"),
    ("GlassD", "=CurvedGlass == 1 ? 71.8 : 75.0", "cover glass OD. Flat 75.0, curved 71.8"),
    ("ViewD", "=CurvedGlass == 1 ? 54.08 : 53.88", "viewable area; the plate hole must be at least this"),
    ("GlassFlatD", "=CurvedGlass == 1 ? 66.0 : 75.0", "flat part of the glass face; the plate hole must be under this"),
    ("GlassToStandoff", "=CurvedGlass == 1 ? 10.81 : 9.51", "glass face to the ends of the M2 standoffs"),
    ("ComponentDepth", "=CurvedGlass == 1 ? 10.20 : 8.90", "deepest component behind the glass face, excl. standoffs"),
    ("StandoffTopX", 29.5, "upper standoffs at (+/-X, Y)"),
    ("StandoffTopY", 13.64, ""),
    ("StandoffBotX", 18.0, "lower standoffs at (+/-X, Y)"),
    ("StandoffBotY", -27.06, ""),
    ("Fit", None, None),
    ("FrontGap", 0.0, "gasket between glass and plate (0 = glass on metal)"),
    ("BoreClearance", 0.5, "bore = GlassD + this"),
    ("Preload", 0.2, "posts this much short, so the bracket presses the glass on"),
    ("Ring", None, None),
    ("FlangeT", 3.0, "flange thickness (glass is ~2.2 deep at full diameter)"),
    ("FlangeOD", 104.0, ""),
    ("BoreChamfer", 0.6, "lead-in on the back edge of the bore"),
    ("MountR", 48.0, "radius of the plate-fixing holes"),
    ("MountAng1", 90.0, "kept clear of posts and USB-C plugs"),
    ("MountAng2", 200.0, ""),
    ("MountAng3", 340.0, ""),
    ("MountHoleD", 3.4, "M3 clearance"),
    ("PostR", 42.5, "post centre radius"),
    ("PostAng1", 20.0, "gaps between USB-C, buttons/switch, I2C/UART headers"),
    ("PostAng2", 160.0, ""),
    ("PostAng3", 270.0, ""),
    ("PostD", 9.0, ""),
    ("PostHoleD", 4.0, "M3 heat-set insert (2.5 for M3 self-tapping)"),
    ("PostHoleDepth", 6.0, ""),
    ("Bracket", None, None),
    ("BracketT", 3.0, ""),
    ("BossH", 1.0, "raised pads on the standoffs, for component clearance"),
    ("BossD", 6.0, ""),
    ("BarW", 8.0, ""),
    ("PostPadD", 11.0, "bracket pad over each post"),
    ("StandoffHoleD", 2.4, "M2 clearance; M2 x 6 screws"),
    ("PostScrewD", 3.4, "M3 clearance; M3 x 8 screws"),
    ("Dome", None, None),
    ("DomeWall", 2.4, "alternative to Bracket: same screws, covers the back"),
    ("DomeClearance", 6.0, "space between the standoff ends and the inside of the crown"),
    ("DomeShoulderR", 16.0, "radius of the rounded shoulder (meets the crown at 45 deg)"),
    ("DomeSideGap", 0.5, "posts to the inside of the skirt"),
    ("DomeRimGap", 0.5, "flange to the bottom of the skirt"),
    ("UsbAng1", 223.6, "USB-C cable notches (both ports)"),
    ("UsbAng2", 316.4, ""),
    ("UsbNotchW", 14.0, "fits a typical USB-C plug overmold"),
    ("UsbNotchH", 8.0, "from the bottom of the skirt"),
    ("NutNotchW", 10.0, "clearance for nuts on the plate-fixing holes"),
    ("NutNotchH", 4.0, ""),
    ("M3HeadD", 6.5, "counterbore for the M3 heads"),
    ("M2HeadD", 4.4, "counterbore for the M2 heads"),
    ("ScrewGrip", 3.0, "material left under each screw head; M2 x 6 and M3 x 8 as for Bracket"),
    ("Derived", None, None),
    ("BoreD", "=GlassD + BoreClearance", ""),
    ("ZStandoff", "=FrontGap + GlassToStandoff", "standoff ends = boss faces"),
    ("ZBracket", "=ZStandoff + BossH", "front face of the bracket plate"),
    ("PostTop", "=ZBracket - Preload", ""),
    ("ComponentClearance", "=ZBracket - FrontGap - ComponentDepth", "check: > 0"),
    ("DomeRo", "=PostR + PostD / 2 + DomeSideGap + DomeWall", "outer radius of the skirt"),
    ("DomeTopZ", "=ZStandoff + DomeClearance + DomeWall", "outside of the crown"),
    ("DomeShoulderZ", "=DomeTopZ - DomeShoulderR * sin(45)", "where the shoulder meets the skirt"),
    ("DomeRimZ", "=FlangeT + DomeRimGap", "bottom of the skirt"),
    ("DomeCheck", "=DomeShoulderZ - DomeRimZ", "check: > 0, else increase DomeClearance or reduce DomeShoulderR"),
]

HERE = (os.path.dirname(os.path.abspath(__file__)) if "__file__" in dir()
        else os.path.join(os.getcwd(), "hardware"))
# Waveshare's models: (CurvedGlass value, file, z of the glass face in the STEP frame).
DISPLAYS = {
    "flat": (0, os.path.join(HERE, "ref", "ESP32-S3-Touch-LCD-2_1_asm.stp"), 3.40),
    "curved": (1, os.path.join(HERE, "ref", "ESP32-S3-Touch-LCD-2.1B_3d.stp"), 4.70),
}
FCSTD = os.path.join(HERE, "display_holder.FCStd")


# ------------------------------------------------------------------ helpers
class Sk:
    """Sketch builder: geometry plus constraints whose values are expressions."""

    def __init__(self, doc, body, name, plane, z_expr=None):
        self.sk = body.newObject("Sketcher::SketchObject", name)
        support = "AttachmentSupport" if hasattr(self.sk, "AttachmentSupport") else "Support"
        setattr(self.sk, support, (plane, [""]))
        self.sk.MapMode = "FlatFace"
        if z_expr:
            self.sk.setExpression(".AttachmentOffset.Base.z", z_expr)
        self.doc = doc

    def ev(self, expr):
        return self.doc.Params.evalExpression(expr)

    def con(self, kind, *args, expr=None):
        """Add a constraint; if expr is given, the last arg is its initial value."""
        i = self.sk.addConstraint(Sketcher.Constraint(kind, *args))
        if expr is not None:
            self.sk.setExpression(f"Constraints[{i}]", expr)
        return i

    def place(self, g, pos, x_expr, y_expr):
        """Fix point (g, pos) at (x_expr, y_expr) relative to the origin."""
        self.con("DistanceX", -1, 1, g, pos, self.ev(x_expr), expr=x_expr)
        self.con("DistanceY", -1, 1, g, pos, self.ev(y_expr), expr=y_expr)

    def circle(self, x_expr, y_expr, d_expr):
        x, y, d = self.ev(x_expr), self.ev(y_expr), self.ev(d_expr)
        g = self.sk.addGeometry(Part.Circle(V(x, y, 0), V(0, 0, 1), d / 2))
        self.con("Diameter", g, d, expr=d_expr)
        self.place(g, 3, x_expr, y_expr)
        return g

    def polar_circle(self, r_expr, ang_expr, d_expr):
        return self.circle(f"{r_expr} * cos({ang_expr})", f"{r_expr} * sin({ang_expr})", d_expr)

    def slot(self, p1, p2, w_expr):
        """Rounded slot between centre points p1 and p2, each an (x_expr, y_expr)."""
        x1, y1, x2, y2 = (self.ev(e) for e in (*p1, *p2))
        r = self.ev(w_expr) / 2
        an = math.atan2(y2 - y1, x2 - x1) + math.pi / 2      # left normal
        nx, ny = r * math.cos(an), r * math.sin(an)
        sk = self.sk
        a1 = sk.addGeometry(Part.ArcOfCircle(Part.Circle(V(x1, y1, 0), V(0, 0, 1), r), an, an + math.pi))
        a2 = sk.addGeometry(Part.ArcOfCircle(Part.Circle(V(x2, y2, 0), V(0, 0, 1), r), an - math.pi, an))
        l1 = sk.addGeometry(Part.LineSegment(V(x1 + nx, y1 + ny, 0), V(x2 + nx, y2 + ny, 0)))
        l2 = sk.addGeometry(Part.LineSegment(V(x2 - nx, y2 - ny, 0), V(x1 - nx, y1 - ny, 0)))
        self.con("Tangent", l1, 1, a1, 1)
        self.con("Tangent", l1, 2, a2, 2)
        self.con("Tangent", l2, 1, a2, 1)
        self.con("Tangent", l2, 2, a1, 2)
        self.con("Equal", a1, a2)
        self.con("Radius", a1, r, expr=f"({w_expr}) / 2")
        self.place(a1, 3, *p1)
        self.place(a2, 3, *p2)

    def polyline(self, pts):
        """Closed polygon; returns geometry ids of its edges (pts[i] -> pts[i+1])."""
        n = len(pts)
        gs = [self.sk.addGeometry(Part.LineSegment(V(*pts[i], 0), V(*pts[(i + 1) % n], 0)))
              for i in range(n)]
        for i in range(n):
            self.con("Coincident", gs[i], 2, gs[(i + 1) % n], 1)
        return gs


def plane(body, role):
    return next(f for f in body.Origin.OriginFeatures if f.Role == role)


def feature(body, kind, name, profile, **exprs):
    f = body.newObject(f"PartDesign::{kind}", name)
    f.Profile = profile.sk
    for prop, e in exprs.items():
        f.setExpression(prop, e)
    profile.sk.Visibility = False
    return f


P = "Params."


def post(i):
    return (f"{P}PostR * cos({P}PostAng{i})", f"{P}PostR * sin({P}PostAng{i})")


STANDOFFS = [(f"{P}StandoffTopX", f"{P}StandoffTopY"), (f"-{P}StandoffTopX", f"{P}StandoffTopY"),
             (f"{P}StandoffBotX", f"{P}StandoffBotY"), (f"-{P}StandoffBotX", f"{P}StandoffBotY")]


# ------------------------------------------------------------------- model
def make_params(doc):
    sh = doc.addObject("Spreadsheet::Sheet", "Params")
    sh.set("A1", "Parameter"); sh.set("B1", "Value (mm / deg)"); sh.set("C1", "Note")
    sh.setStyle("A1:C1", "bold")
    row = 2
    for alias, value, note in PARAMS:
        if value is None:
            sh.set(f"A{row}", alias)
            sh.setStyle(f"A{row}", "bold")
        else:
            sh.set(f"A{row}", alias)
            sh.set(f"B{row}", str(value))
            sh.setAlias(f"B{row}", alias)
            if note:
                sh.set(f"C{row}", note)
        row += 1
    sh.setColumnWidth("A", 160); sh.setColumnWidth("C", 420)
    doc.recompute()
    return sh


def make_ring(doc):
    body = doc.addObject("PartDesign::Body", "Ring")

    # Flange: half cross-section on XZ, revolved about Z. Sketch Y = global Z.
    s = Sk(doc, body, "FlangeProfile", plane(body, "XZ_Plane"))
    rb, ro, t, c = (s.ev(P + a) for a in ("BoreD / 2", "FlangeOD / 2", "FlangeT", "BoreChamfer"))
    A, B, C, D, E = s.polyline([(rb, 0), (ro, 0), (ro, t), (rb + c, t), (rb, t - c)])
    s.con("Horizontal", A); s.con("Horizontal", C)
    s.con("Vertical", B); s.con("Vertical", E)
    s.con("PointOnObject", A, 1, -1)                                      # on the plate face
    s.con("DistanceX", -1, 1, A, 1, rb, expr=f"{P}BoreD / 2")
    s.con("DistanceX", -1, 1, B, 1, ro, expr=f"{P}FlangeOD / 2")
    s.con("DistanceY", B, 1, B, 2, t, expr=f"{P}FlangeT")
    s.con("DistanceX", E, 1, D, 1, c, expr=f"{P}BoreChamfer")           # chamfer, horizontal leg
    s.con("DistanceY", E, 1, C, 1, c, expr=f"{P}BoreChamfer")           # chamfer, vertical leg
    rev = body.newObject("PartDesign::Revolution", "Flange")
    rev.Profile = s.sk
    rev.ReferenceAxis = (s.sk, ["V_Axis"])
    rev.Angle = 360
    s.sk.Visibility = False

    s = Sk(doc, body, "PostSketch", plane(body, "XY_Plane"))
    for i in (1, 2, 3):
        s.polar_circle(f"{P}PostR", f"{P}PostAng{i}", f"{P}PostD")
    feature(body, "Pad", "Posts", s, Length=f"{P}PostTop")

    s = Sk(doc, body, "InsertHoleSketch", plane(body, "XY_Plane"), z_expr=f"{P}PostTop")
    for i in (1, 2, 3):
        s.polar_circle(f"{P}PostR", f"{P}PostAng{i}", f"{P}PostHoleD")
    feature(body, "Pocket", "InsertHoles", s, Length=f"{P}PostHoleDepth")

    s = Sk(doc, body, "MountHoleSketch", plane(body, "XY_Plane"), z_expr=f"{P}FlangeT")
    for i in (1, 2, 3):
        s.polar_circle(f"{P}MountR", f"{P}MountAng{i}", f"{P}MountHoleD")
    f = feature(body, "Pocket", "MountHoles", s)
    f.Type = "ThroughAll"
    return body


def make_bracket(doc):
    body = doc.addObject("PartDesign::Body", "Bracket")
    xy = plane(body, "XY_Plane")
    top = f"{P}ZBracket"

    s = Sk(doc, body, "TopBarSketch", xy, z_expr=top)
    s.slot(post(2), post(1), f"{P}BarW")
    feature(body, "Pad", "TopBar", s, Length=f"{P}BracketT")

    s = Sk(doc, body, "BottomBarSketch", xy, z_expr=top)
    s.slot(STANDOFFS[3], STANDOFFS[2], f"{P}BarW")
    feature(body, "Pad", "BottomBar", s, Length=f"{P}BracketT")

    s = Sk(doc, body, "SpineSketch", xy, z_expr=top)
    s.slot(("0", f"{P}StandoffTopY"), post(3), f"{P}BarW")
    feature(body, "Pad", "Spine", s, Length=f"{P}BracketT")

    s = Sk(doc, body, "PostPadSketch", xy, z_expr=top)
    for i in (1, 2, 3):
        s.circle(*post(i), f"{P}PostPadD")
    feature(body, "Pad", "PostPads", s, Length=f"{P}BracketT")

    s = Sk(doc, body, "BossSketch", xy, z_expr=f"{P}ZStandoff")
    for x, y in STANDOFFS:
        s.circle(x, y, f"{P}BossD")
    feature(body, "Pad", "Bosses", s, Length=f"{P}BossH + {P}BracketT")

    s = Sk(doc, body, "ScrewHoleSketch", xy, z_expr=f"{P}ZBracket + {P}BracketT")
    for x, y in STANDOFFS:
        s.circle(x, y, f"{P}StandoffHoleD")
    for i in (1, 2, 3):
        s.circle(*post(i), f"{P}PostScrewD")
    f = feature(body, "Pocket", "ScrewHoles", s)
    f.Type = "ThroughAll"
    return body


def dome_profile(s, bottom_expr, radius_expr, top_expr):
    """Half section on XZ (sketch Y = global Z), closed along the axis: a floor at
    bottom_expr, a vertical skirt tangent to the shoulder arc (centred at
    (DomeRo - DomeShoulderR, DomeShoulderZ)), and the crown at top_expr."""
    ev = s.ev
    cx_e, cz_e = f"{P}DomeRo - {P}DomeShoulderR", f"{P}DomeShoulderZ"
    cx, cz, r, zb, zt = ev(cx_e), ev(cz_e), ev(radius_expr), ev(bottom_expr), ev(top_expr)
    phi = math.asin(min(1.0, (zt - cz) / r))
    ex = cx + r * math.cos(phi)
    sk = s.sk
    bot = sk.addGeometry(Part.LineSegment(V(0, zb, 0), V(cx + r, zb, 0)))
    skirt = sk.addGeometry(Part.LineSegment(V(cx + r, zb, 0), V(cx + r, cz, 0)))
    arc = sk.addGeometry(Part.ArcOfCircle(Part.Circle(V(cx, cz, 0), V(0, 0, 1), r), 0, phi))
    top = sk.addGeometry(Part.LineSegment(V(ex, zt, 0), V(0, zt, 0)))
    axis = sk.addGeometry(Part.LineSegment(V(0, zt, 0), V(0, zb, 0)))
    s.con("Coincident", bot, 2, skirt, 1)
    s.con("Tangent", skirt, 2, arc, 1)
    s.con("Coincident", arc, 2, top, 1)
    s.con("Coincident", top, 2, axis, 1)
    s.con("Coincident", axis, 2, bot, 1)
    s.con("Horizontal", bot); s.con("Horizontal", top); s.con("Vertical", skirt)
    s.con("PointOnObject", axis, 1, -2); s.con("PointOnObject", axis, 2, -2)
    s.con("DistanceY", -1, 1, bot, 1, zb, expr=bottom_expr)
    s.con("DistanceY", -1, 1, top, 1, zt, expr=top_expr)
    s.con("Radius", arc, r, expr=radius_expr)
    s.con("DistanceX", -1, 1, arc, 3, cx, expr=cx_e)
    s.con("DistanceY", -1, 1, arc, 3, cz, expr=cz_e)


def shoulder_trim_profile(s):
    """The region outside the shoulder arc and below the crown, to trim the post
    bosses flush with the outside of the dome."""
    ev = s.ev
    cx_e, cz_e, r_e = f"{P}DomeRo - {P}DomeShoulderR", f"{P}DomeShoulderZ", f"{P}DomeShoulderR"
    cx, cz, r, zt = ev(cx_e), ev(cz_e), ev(r_e), ev(f"{P}DomeTopZ")
    xo_e = f"{P}DomeRo + 20"
    xo = ev(xo_e)
    sk = s.sk
    arc = sk.addGeometry(Part.ArcOfCircle(Part.Circle(V(cx, cz, 0), V(0, 0, 1), r), 0, math.pi / 4))
    ex = cx + r * math.cos(math.pi / 4)
    top = sk.addGeometry(Part.LineSegment(V(ex, zt, 0), V(xo, zt, 0)))
    right = sk.addGeometry(Part.LineSegment(V(xo, zt, 0), V(xo, cz, 0)))
    bot = sk.addGeometry(Part.LineSegment(V(xo, cz, 0), V(cx + r, cz, 0)))
    s.con("Coincident", arc, 2, top, 1)
    s.con("Coincident", top, 2, right, 1)
    s.con("Coincident", right, 2, bot, 1)
    s.con("Coincident", bot, 2, arc, 1)
    s.con("Horizontal", top); s.con("Horizontal", bot); s.con("Vertical", right)
    s.con("Radius", arc, r, expr=r_e)
    s.con("DistanceX", -1, 1, arc, 3, cx, expr=cx_e)
    s.con("DistanceY", -1, 1, arc, 3, cz, expr=cz_e)
    s.con("DistanceY", -1, 1, top, 1, zt, expr=f"{P}DomeTopZ")
    s.con("DistanceY", -1, 1, bot, 1, cz, expr=cz_e)
    s.con("DistanceX", -1, 1, right, 1, xo, expr=xo_e)


def revolve(body, kind, name, s):
    f = body.newObject(f"PartDesign::{kind}", name)
    f.Profile = s.sk
    f.ReferenceAxis = (s.sk, ["V_Axis"])
    f.Angle = 360
    s.sk.Visibility = False
    return f


def make_dome(doc):
    """Alternative to the bracket: a cover with the same screw interface."""
    body = doc.addObject("PartDesign::Body", "Dome")
    xz, xy = plane(body, "XZ_Plane"), plane(body, "XY_Plane")

    s = Sk(doc, body, "ShellProfile", xz)
    dome_profile(s, f"{P}DomeRimZ", f"{P}DomeShoulderR", f"{P}DomeTopZ")
    revolve(body, "Revolution", "Shell", s)

    s = Sk(doc, body, "CavityProfile", xz)
    dome_profile(s, f"{P}DomeRimZ - 1", f"{P}DomeShoulderR - {P}DomeWall",
                 f"{P}DomeTopZ - {P}DomeWall")
    revolve(body, "Groove", "Cavity", s)

    # Bosses run up to the crown plane; the shoulder trim cuts them flush outside.
    s = Sk(doc, body, "PostBossSketch", xy, z_expr=f"{P}ZBracket")
    for i in (1, 2, 3):
        s.circle(*post(i), f"{P}PostPadD")
    feature(body, "Pad", "PostBosses", s, Length=f"{P}DomeTopZ - {P}ZBracket")

    s = Sk(doc, body, "StandoffBossSketch", xy, z_expr=f"{P}ZStandoff")
    for x, y in STANDOFFS:
        s.circle(x, y, f"{P}BossD")
    feature(body, "Pad", "StandoffBosses", s, Length=f"{P}DomeTopZ - {P}ZStandoff")

    s = Sk(doc, body, "ShoulderTrimProfile", xz)
    shoulder_trim_profile(s)
    revolve(body, "Groove", "ShoulderTrim", s)

    s = Sk(doc, body, "M3CounterboreSketch", xy, z_expr=f"{P}DomeTopZ")
    for i in (1, 2, 3):
        s.circle(*post(i), f"{P}M3HeadD")
    feature(body, "Pocket", "M3Counterbores", s,
            Length=f"{P}DomeTopZ - {P}ZBracket - {P}ScrewGrip")

    s = Sk(doc, body, "M2CounterboreSketch", xy, z_expr=f"{P}DomeTopZ")
    for x, y in STANDOFFS:
        s.circle(x, y, f"{P}M2HeadD")
    feature(body, "Pocket", "M2Counterbores", s,
            Length=f"{P}DomeTopZ - {P}ZStandoff - {P}ScrewGrip")

    s = Sk(doc, body, "DomeScrewHoleSketch", xy, z_expr=f"{P}DomeTopZ")
    for x, y in STANDOFFS:
        s.circle(x, y, f"{P}StandoffHoleD")
    for i in (1, 2, 3):
        s.circle(*post(i), f"{P}PostScrewD")
    feature(body, "Pocket", "DomeScrewHoles", s).Type = "ThroughAll"

    # Notches up from the rim: radial slots through the skirt.
    r_in, r_out = f"{P}DomeRo - {P}DomeWall - 2", f"{P}DomeRo + 2"

    def radial(s, ang, w):
        s.slot((f"{r_in} * cos({ang})", f"{r_in} * sin({ang})"),
               (f"{r_out} * cos({ang})", f"{r_out} * sin({ang})"), w)

    s = Sk(doc, body, "UsbNotchSketch", xy, z_expr=f"{P}DomeRimZ")
    for i in (1, 2):
        radial(s, f"{P}UsbAng{i}", f"{P}UsbNotchW")
    f = feature(body, "Pocket", "UsbNotches", s, Length=f"{P}UsbNotchH")
    f.Reversed = True

    s = Sk(doc, body, "NutNotchSketch", xy, z_expr=f"{P}DomeRimZ")
    for i in (1, 2, 3):
        radial(s, f"{P}MountAng{i}", f"{P}NutNotchW")
    f = feature(body, "Pocket", "NutNotches", s, Length=f"{P}NutNotchH")
    f.Reversed = True
    return body


def load_display(path):
    """A Waveshare STEP flipped glass-down (glass face still at -z_front), or None."""
    if not os.path.exists(path):
        return None
    m = App.Matrix()
    m.rotateY(math.pi)            # the STEP has the glass facing +Z
    return Part.read(path).transformed(m)


def overlap(part, display):
    vol, pb = 0.0, part.BoundBox
    for s in display.Solids:
        if s.BoundBox.intersect(pb):
            try:
                vol += part.common(s).Volume
            except Exception:
                pass
    return vol


def check(doc):
    ok = True
    for o in doc.Objects:
        if o.TypeId == "Sketcher::SketchObject":
            dof = o.solve()
            if dof != 0 or not o.FullyConstrained:
                print(f"!! {o.Name}: solve={dof} fully constrained={o.FullyConstrained}")
                ok = False
        if "Invalid" in o.State or "Error" in o.State:
            print(f"!! {o.Name}: {o.State}")
            ok = False
    for b in (doc.Ring, doc.Bracket, doc.Dome):
        print(f"{b.Name}: volume {b.Shape.Volume / 1000:.2f} cm^3, solids {len(b.Shape.Solids)}, "
              f"valid {b.Shape.isValid()}")
        ok &= len(b.Shape.Solids) == 1 and b.Shape.isValid()
    print(f"component clearance {doc.Params.ComponentClearance:.2f} mm")
    print("all sketches fully constrained, features OK" if ok else "!! problems above")
    return ok


def export(doc, variant):
    import MeshPart
    out = os.path.join(HERE, "out", variant)
    os.makedirs(out, exist_ok=True)
    # Bracket and dome print with their flat backs on the bed.
    for body, flip in ((doc.Ring, False), (doc.Bracket, True), (doc.Dome, True)):
        shp = body.Shape.copy()
        if flip:
            shp.rotate(V(0, 0, 0), V(1, 0, 0), 180)
        shp.translate(V(0, 0, -shp.BoundBox.ZMin))
        name = body.Name.lower()
        shp.exportStep(os.path.join(out, f"{name}.step"))
        MeshPart.meshFromShape(Shape=shp, LinearDeflection=0.02, AngularDeflection=0.2) \
            .write(os.path.join(out, f"{name}.stl"))
    print("wrote", out)


def main():
    doc = App.newDocument("display_holder")
    make_params(doc)
    ring, bracket, dome = make_ring(doc), make_bracket(doc), make_dome(doc)
    dome.Visibility = False            # alternative to the bracket; toggle with Space
    doc.recompute()

    # References, outside the bodies. Each display follows FrontGap; only the one
    # matching CurvedGlass is shown.
    refs = {}
    for variant, (flag, path, z_front) in DISPLAYS.items():
        shape = load_display(path)
        if shape is None:
            print(f"(no {path}; skipping the {variant} reference)")
            continue
        d = doc.addObject("Part::Feature", f"Display_{variant}_reference")
        d.Shape = shape
        d.setExpression(".Placement.Base.z", f"{z_front} + {P}FrontGap")
        d.Visibility = flag == 0
        refs[variant] = d
    pl = doc.addObject("Part::Feature", "Plate_reference")
    pl.Shape = Part.makeCylinder(65, 1.5, V(0, 0, -1.5)).cut(Part.makeCylinder(27.5, 5, V(0, 0, -3)))
    doc.recompute()

    # Check and export each variant, then leave the document on the flat one.
    for variant, (flag, _, _) in DISPLAYS.items():
        doc.Params.set("CurvedGlass", str(flag))
        doc.recompute()
        print(f"--- {variant} (CurvedGlass = {flag})")
        check(doc)
        if variant in refs:
            for b in (ring, bracket, dome):
                v = overlap(b.Shape, refs[variant].Shape)
                print(f"{b.Name}: overlap with display = {v:.3f} mm^3")
        print(f"Dome: overlap with ring = {dome.Shape.common(ring.Shape).Volume:.3f} mm^3, "
              f"check {doc.Params.DomeCheck:.2f} (> 0)")
        export(doc, variant)
    doc.Params.set("CurvedGlass", "0")
    doc.recompute()

    if App.GuiUp:
        import FreeCADGui as Gui
        ring.ViewObject.ShapeColor = (0.85, 0.45, 0.15)
        bracket.ViewObject.ShapeColor = (0.2, 0.5, 0.85)
        dome.ViewObject.ShapeColor = (0.25, 0.65, 0.45)
        pl.ViewObject.ShapeColor = (0.7, 0.7, 0.72)
        pl.ViewObject.Transparency = 60
        for d in refs.values():
            d.ViewObject.Transparency = 40
        Gui.SendMsgToActiveView("ViewFit")

    doc.saveAs(FCSTD)


main()
