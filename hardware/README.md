# Hardware

The 3D-print files for the Canary case and the sled that mounts it on a robot, a dimensioned
drawing, and a model of the board for designing your own.

| File | What it is |
| --- | --- |
| [canary-case.step](canary-case.step) | The case. Four M2 × 6 mm socket head screws hold it to the board. |
| [canary-case-sled.step](canary-case-sled.step) | The sled. Two #8-32 screws on 2.5 in centers mount it to the robot; three small zip ties hold the case to it and keep the USB-C cable in place. |
| [mock-amoled164.step](mock-amoled164.step) | A stand-in for the Waveshare RP2350-Touch-AMOLED-1.64 board, for designing your own case or mount. |
| [canary-drawing.pdf](canary-drawing.pdf) | A dimensioned drawing of the case on its sled, in inches: the mounting-hole spacing and diameter, and the overall size. |

The 3D files are STEP, which PrusaSlicer, Bambu Studio and OrcaSlicer open directly. For a slicer
that needs STL, import the STEP into your CAD tool and export STL from there.

How to put it together, with the optional MicroSD card, is on the site's
[Print and assemble](https://canary.jon-smith.dev/docs/print-and-assemble/) page. The files are
licensed like the rest of the project ([LICENSE](../LICENSE)).
