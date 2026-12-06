# Display holder

Mounts the Waveshare ESP32-S3-Touch-LCD-2.1 behind a metal plate with a round
hole. The cover glass presses against the back of the plate, and the picture
shows through the hole.

It fits both versions of the display. Set `CurvedGlass` in the Params spreadsheet:

| | `CurvedGlass` | Glass | Glass face to standoff ends |
| --- | --- | --- | --- |
| ESP32-S3-Touch-LCD-2.1 | 0 (default) | Ø75.0, flat | 9.51 mm |
| ESP32-S3-Touch-LCD-2.1B | 1 | Ø71.8, 2.5D curved edge; flat out to about Ø66 | 10.81 mm |

The two versions use the same board, with the standoffs in the same places. The
switch changes the bore and the heights of the posts, bracket and dome.

![Plan view from behind](display_holder_plan.png)

- **Ring** (orange): fixed to the back of the plate. Its bore (`GlassD` + 0.5)
  centres the glass. Three posts at 20°, 160° and 270° stay clear of the USB-C ports, the
  buttons and switch, and the I2C/UART headers.
- **Bracket** (blue): screws into the display's four M2 standoffs, then onto the
  posts. The posts are 0.2 mm short (`Preload`), so tightening the bracket presses
  the glass against the plate.

- **Dome** (green, hidden by default): use it instead of the bracket. It screws
  to the same posts and standoffs with the same screws, and covers the back of
  the display. It's about 18 mm deep behind the plate. Notches in the skirt let
  out both USB-C cables and clear the nuts on the plate-fixing holes. With it on,
  the buttons, power switch, SD slot and headers can't be reached.

![Dome cross-sections](display_holder_dome.png)

The display can be removed from behind without taking the ring off the plate.

## Editing

Open `display_holder.FCStd` in FreeCAD. It's a PartDesign model:

- **Params** (spreadsheet): every dimension. Edit a value and press Recompute
  (Ctrl+R). The Derived rows (bore, post height, bracket Z) are computed from
  the rows above them.
- **Ring** body: `FlangeProfile` (a half cross-section with the bore chamfer)
  is revolved into `Flange`. Then `Posts` (pad), `InsertHoles` (pocket) and
  `MountHoles` (pocket, through all).
- **Bracket** body: pads `TopBar`, `BottomBar`, `Spine`, `PostPads` and
  `Bosses`, then the `ScrewHoles` pocket.
- **Dome** body: `ShellProfile` (skirt, shoulder arc and flat crown) is revolved
  into `Shell`, and `CavityProfile` is grooved out as `Cavity`. Then the post and
  standoff bosses are padded. `ShoulderTrim` cuts them flush with the outside.
  Last come the counterbores, the screw holes, and the `UsbNotches` and
  `NutNotches` pockets. Its parameters are in the Dome section of Params:
  `DomeClearance` sets the depth, for example to make room for a battery.
  `DomeCheck` must stay positive.

Every sketch is fully constrained, and its dimensions are expressions such as
`Params.PostR * cos(Params.PostAng1)`. You can also edit a sketch directly, but
if you overwrite one of these expressions, that dimension stops following the
spreadsheet.

`Display_flat_reference` and `Display_curved_reference` (Waveshare's models,
moved by `FrontGap`) and `Plate_reference` are there for checking fit. They
aren't parts to print. Show the display that matches `CurvedGlass` and hide the
other: select it and press Space.

## Files

| File | What |
| --- | --- |
| `display_holder.FCStd` | The parametric model. Edit this. |
| `display_holder.py` | Generates the FCStd from default values, checks it, and exports the print files |
| `out/flat/`, `out/curved/` | Print files for each version: `ring`, `bracket` and `dome`, as `.stl` and `.step`, already on the bed |
| `ref/ESP32-S3-Touch-LCD-2.1-drawing.pdf`, `ref/ESP32-S3-Touch-LCD-2.1B-drawing.pdf` | Waveshare's mechanical drawings |
| `ref/ESP32-S3-Touch-LCD-2_1_asm.stp` | Flat-glass 3D model (24 MB, git-ignored). It comes from [this zip](https://files.waveshare.com/wiki/ESP32-S3-Touch-LCD-2.1/ESP32-S3-Touch-LCD-2.1_structure.zip). |
| `ref/ESP32-S3-Touch-LCD-2.1B_3d.stp` | Curved-glass 3D model (24 MB, git-ignored). It comes from [this zip](https://files.waveshare.com/wiki/ESP32-S3-Touch-LCD-2.1/ESP32-S3-Touch-LCD-2.1B-Drawing.zip). |

After editing in FreeCAD, export the print files yourself: select the Ring or
Bracket body, then File > Export. Running the script instead starts over from
its default values and overwrites the FCStd:

```sh
/Applications/FreeCAD.app/Contents/Resources/bin/freecadcmd -c "exec(open('hardware/display_holder.py').read())"
```

It builds and checks both versions. It confirms every sketch is fully
constrained and, where the STEP files are present, reports the overlap of each
part with the display. Every overlap should be 0 mm³. It saves the FCStd with
`CurvedGlass` = 0.

## Plate

- Hole: at least the viewable area (Ø53.9 flat, Ø54.1 curved). Ø55–56 leaves
  margin for centring error and viewing angle. With the curved glass, keep the
  hole well under Ø66, so the plate rests on the flat part of the glass, not the
  curved edge. A small chamfer on the front edge helps with a thick plate.
- Glass sits on metal by default. To add a foam or felt gasket, set `FrontGap`
  to its thickness.
- Fixing: three M3 holes on a Ø96 circle at 90°, 200° and 340°. The 90° hole is
  at the top. Options: studs welded or pressed into the plate with nuts, bolts
  through the plate, or skip the holes and use epoxy/VHB on the flange. The flange
  can serve as a drilling template.

## Hardware

- 3× M3 heat-set inserts (Ø4 hole, 6 mm deep; set `PostHoleD` to 2.5 to use
  self-tapping screws instead)
- 3× M3×8 screws, bracket to posts
- 4× M2×6 screws, bracket to display standoffs

## Printing

- Ring: flange down, as exported. No supports.
- Bracket: flat back down, as exported. No supports.
- Dome: crown down, as exported. No supports. The counterbore floors are
  small bridges.
- PETG or ASA if the enclosure gets warm. 0.2 mm layers, 3+ perimeters.

## Assembly

1. Fix the ring to the plate, centred on the hole.
2. Screw the bracket to the back of the display (M2×6 into the standoffs).
3. Drop the display into the bore from behind, glass first, then screw the
   bracket to the posts.

With the dome instead: drop the display into the bore, glass first. Plug in the
USB-C cable and route it through its notch. Fit the dome, then drive the M2×6
screws through the crown into the standoffs. Last, drive the M3×8 screws
through the shoulder into the posts.

A right-angle USB-C cable keeps the plug close to the plate.
