# Radio Mundial Boombox: reference parts

**English**

These are **not the case**. They are helper solids to import into SolidWorks (or any CAD) and design the boombox case around them. The case has three sections: two speaker pods and a centre unit with the amplifier and screen.

![Section and 3D view](vista.png)

| File (`reference/`) | What it is | How to use it |
|---|---|---|
| `egg_cavity.step` | Inner volume of one speaker pod (egg shape) | Subtract it from your faceted outer body |
| `speaker_mockup.step` | Simplified 4" speaker (ePathChina PS1401S) | Check clearances with ribs and walls |
| `amplifier_block.step` | TPA3116D2 board as a bounding block | Lay out the centre unit |

STEP files are exact solids; the STL files are only for viewing.

**Common origin** (egg and speaker fit together automatically): the centre of the **outer face of the baffle**. Z runs along the speaker axis, positive towards the back. When the pod is printed baffle-down, Z is the print height.

**Egg cavity (default values):**
- 3.18 L gross, about **3.08 L net** after the speaker (before ribs and stuffing);
- Ø167 mm at the baffle and Ø180 mm at its widest (Z = 53);
- the back ends in a 45° tip at Z = 203, so it prints without supports.

**Sealed box, about 3 L net:** chosen from the Thiele-Small parameters of similar 4" coaxial speakers (Fs ≈ 107–119 Hz, Qts ≈ 0.64–0.93, Vas ≈ 2.1–2.4 L).

**Dimensions marked (\*) in `reference.py` are unverified:** they come from the seller's listing or were estimated from photos. The mounting hole diameter (`MOUNTING_DIAMETER`) is still a placeholder. Measure it, edit the value and run again:

```bash
python reference.py
```

It needs `pip install cadquery-ocp`. To make the pod shorter, raise `EGG_RADIUS` or lower `EGG_SEMI_AXIS`: the script prints the new volume.

