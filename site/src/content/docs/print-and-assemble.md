---
title: Print and assemble
description: Print the default case and sled, then attach Canary to the robot.
section: Start
order: 2
---

These are the default 3D-print files for the Canary case and for the sled that mounts it on the
robot. Print them, or use the mock board to design your own.

Canary is light: the board, case and sled together weigh about 1 ounce (28 g), not counting the
zip ties, screws and USB cable.

[Dimensioned part drawing (PDF)](/hardware/canary-drawing.pdf): the case on its sled, with the
mounting-hole spacing and the overall size, in inches.

## 3D-printed parts

The files are STEP, which PrusaSlicer, Bambu Studio and OrcaSlicer open directly. For a slicer that
needs STL, import the STEP into your CAD tool and export STL from there.

- [Canary Case](/hardware/canary-case.step). Four M2 socket head screws, 6 mm long, attach the
  case to the [board](https://www.waveshare.com/wiki/RP2350-Touch-AMOLED-1.64).
- [Canary Case Sled](/hardware/canary-case-sled.step). Two #8-32 screws on 2.5 in centers mount the
  sled to the robot. Three small zip ties hold the case to the sled and keep the USB-C cable in
  place.
- [Mock AMOLED 1.64](/hardware/mock-amoled164.step). A stand-in for the board, for designing your
  own case or mount.

## Assemble

1. Optional: push a MicroSD card into the MicroSD (TF) slot on the board, then add a dab of hot
   glue so it stays seated.

   ![The Canary board's component side, with a yellow arrow pointing to the MicroSD (TF) slot](/media/images/microsd-slot.png)
2. Snap the case onto the board.
3. Fasten the case to the board with the four M2 × 6 mm screws. Snug is enough: overtightening
   can spin the standoffs off the board.
4. Fasten the sled to the robot with the two #8-32 screws.
5. Attach the case to the sled with three small zip ties, which also hold the USB-C cable.
