---
title: Custom pages
description: Show your own values on the board by publishing a page as JSON.
section: Pages
order: 2
---

A custom page is a grid of widgets that you design. Your robot program publishes it as JSON over
NetworkTables, and the board shows it straight away, with no firmware change.

## The fast way: the page builder

The [page builder](/builder/) lays out a page on a simulated board that runs the firmware's own
page code, so what you see is what the board draws. When you are done, you can:

- save the pages straight into your robot project's `src/main/deploy/pages` folder,
- copy or download the page JSON, or
- copy robot code (Java, C++ or Python) that publishes the pages.

![Dragging widgets onto the board in the page builder and pointing each at a topic](/media/gifs/page-builder.gif)

![Copying the page JSON and the robot code that publishes it](/media/gifs/builder-export.gif)

Each release also includes a package that installs the page builder and these docs on a
Systemcore, for use with no internet. In the [page builder](/builder/), use "Install the page
builder on a Systemcore" to download the package (a `.ipk` file). Open the Systemcore's own web page
in a browser (its address, `http://10.TE.AM.2/` for your team number) and drag the file onto it;
that is how the Systemcore installs packages. The builder then opens at
`http://<systemcore>:5804/` and the docs at `http://<systemcore>:5804/docs/`.

## How a page reaches the board

Your robot program writes each page's JSON to its own NetworkTables topic, `/Canary/Pages/<key>`.
The board reports whether it accepted the page on `/Canary/Status/Pages` (with several boards,
`/Canary/Devices/<id>/Status/Pages`). Custom pages are their
own group: swipe up or down from the built-in pages to reach them, and left or right to move
between them, in the order of their `order` field. To switch the board to a page from robot code,
write its key to `/Canary/ActivePage`. With
[more than one board](/docs/nt4-api/#more-than-one-canary), each also has its own page topics.

The full walkthrough, from an empty file to a page on the board with WPILib 2027 robot code in Java,
C++ and Python, is [Custom pages on
GitHub](https://github.com/j0n5m1th/canary/blob/master/docs/custom-pages.md).

The exact fields, limits and every widget kind are in the
[NT4 API reference](/docs/nt4-api/#custom-pages), and the [widget reference](/docs/widgets/) shows
what you can place. The page builder checks your page with the firmware's own parser and tells you
exactly what to fix, so start there rather than writing JSON by hand.

## Tips

- The recommended layout is an 8 by 4 grid in landscape and 4 by 8 in portrait. A page may use any
  grid up to 8 by 8 and up to 9 widgets, and the board turns with how it is held.
- The board holds at most 8 custom pages, and two visible pages cannot share an `order`.
- Every widget kind has a minimum size. The page builder marks a widget that is too small and can
  grow it to fit.
- Selectables, button groups, toggle switches, number sliders and command buttons write back to
  your robot.
- A command button runs a command you publish to NetworkTables, the same way a dashboard button
  does. There is no trigger to write. See [Command button](/docs/widgets/#command-button).
