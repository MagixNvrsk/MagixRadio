# Radio Mundial — case with DAC and battery («backpack»)

**Printed and tested.** Build guide: [backpack build](https://adriancubasalvarez.github.io/radio-mundial/manual/backpack.html).

A deeper back cover for the [small case](../compact/) that holds a **PCM5102A DAC
with a line-out jack** and a **battery**. The front is **unchanged**: the backpack
replaces the flat back cover and uses the same 4 screw holes.

![Inside, with the battery (blue) and the DAC (purple)](img/backpack_with_battery.png)

| File | What it is |
|---|---|
| `backpack_dac.step` / `.stl` / `.3mf` | The backpack, in print orientation (bottom on the bed) |
| `backpack_dac_assembly.step` | The same part in the front's coordinates, to check the assembly in CAD |
| `backpack_dac.py` | Parametric model (CadQuery): every size is a variable at the top |
| `render_views.py` | Renders the views in `img/` |

**Inside** (from the USB-C side):
- **DAC:** WCMCU-5102 (32.5 × 24 mm) in a low frame, with its jack at the bottom end (the feet side), flush against the wall on the USB-C side, so every cable comes out on the same side. Round **10 mm** hole, so the plug's 8 mm rubber body goes in, centred 20 mm above the inside of the bottom wall and 4 mm above the bottom of the board (measured on the first print).
- **Round light tube** (Ø30 mm) behind the board's RGB LED (46 mm from the USB-C edge of the board), with **19 holes of 4 mm** in rings (like the original back cover, but fewer and bigger), all inside the tube: the LED still shows through the back.
- **Battery:** 2 × 18650 **in parallel** (1S, 68 × 38 × 22 mm, with 1 mm clearance), lying between the light tube and the speaker-side wall. The tube and the side wall stop it lengthwise, and small stops above and below keep it in place.
- **Battery switch:** a small rocker switch (body 20 × 13 mm, 23 mm deep) lying sideways in the back, above the light tube. It cuts the battery's + wire: switched off, nothing drains the battery, but USB-C cannot charge it either. Snap-in, 20.4 × 13.4 mm hole. If it has a light, leave its third pin unconnected.
- **Centring rim:** the same 2 mm rim as the original back cover, which goes into the front. It sits on a 3.2 mm ledge around the opening (flat on top, 45° underneath, no supports). The opening is 119.6 × 54.6 mm: put the battery in slightly tilted, speaker end first.
- **Two rear feet:** low wedges (0.1 to 1 mm) in the same 5° plane as the front's feet: the four feet sit flat on the table and the radio leans back 5°, like the original case. Centre of gravity checked with the battery: it does not tip over.

**Size:** the whole radio is about 130 × 69 × 44.5 mm (front 17 mm + backpack 27.5 mm).

**Holding the parts:** **two zip ties** (up to 4.8 mm wide) around the battery: each one goes under a small bridge on each side of the battery (4 bridges inside, nothing shows outside). The DAC: a few dots of hot glue on the long edges of the board, not on the jack or the pins. No hot glue on the battery.

**Screws:** 4 × M3 × 10 mm from the back, in counterbores open towards the corner (5 mm of the screw goes into the front).

**Print:** PETG, bottom of the backpack on the bed, open side up, no supports.

**History:** the first print (21 Nov) was mirrored; the second one fixed the feet, the jack hole and added the centring rim; the jack hole was then widened to 10 mm for thick plugs.

Wiring: [`dac-kit`](../../dac-kit/) (PDF guide).

Rebuild: `python backpack_dac.py` and `python render_views.py` (needs CadQuery).

License: **CC BY-NC-SA 4.0**.

