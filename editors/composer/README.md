# Composer

A native viewer for `.se` composites, and the start of a tool for authoring them. It is a
prototype: it reads and draws, and does not change a file.

```powershell
.\build.ps1                                                     # build\composer.exe
.\build\composer.exe ..\..\examples\washout\Classical.se
.\build.ps1 test
```

| | |
|---|---|
| Drag, wheel, Shift+wheel | pan, zoom at the mouse, pan sideways |
| Click, Esc | select a block, wire or group, clear |
| Double-click | go inside a block |
| Backspace, Alt+Left | go back |
| F, Z | fit everything, go to the selection |
| W, G, T | wire style, grid, theme |
| Ctrl+O, Ctrl+F | open, filter the node list |

The open `.se` file and the theme reload when they are saved. Every color, size and speed is
in `themes/*.theme`. The button in a panel's title moves it to the next side of the window.

`code/all.cpp` is the whole program as one translation unit. Each file includes what it builds on:

| | |
|---|---|
| `load.cpp`, `prose.cpp` | reads a `.se` file into the plain structs of `graph.h`. The only file that knows about `sec`, whose front end it compiles in |
| `layout.cpp` | places blocks and routes wires, in grid units |
| `view.cpp` | the camera, the hover and the selection; grid units to pixels |
| `marks.cpp` | what everything below shares: package colors, the marks for ports, settings and states, and how a value, unit and type are written |
| `node.cpp`, `wires.cpp`, `canvas.cpp` | the drawing: one block, the wires, and the whole with its mouse input |
| `card.cpp`, `tips.cpp`, `details.cpp` | the card for a block, the smaller tooltips, the Details panel |
| `app.cpp` | documents, the other panels, the frame |
| `ui.cpp`, `draw.cpp`, `font.cpp`, `theme.cpp` | the immediate-mode core and what it draws with |
| `render_d3d11.cpp`, `os_win32.cpp` | what a Linux port replaces |

Fonts: Roboto and Droid Sans (Apache 2.0), Cousine (SIL OFL 1.1). `third_party/stb_truetype.h`
is Sean Barrett's (MIT or public domain).

## What it reads from comments

A trial, in the composer only: the language still counts only `///` as documentation. With no
`///`, the `//` block above a node, or the one that opens its file, is taken as its
documentation, and the `//` beside or above a port, setting, state, block or group as its own.
What a composite says about a block comes first, then what the node says about itself. A click
on the empty part of a group shows its comment in Details, over a list of its blocks.

- The first paragraph is the summary. The card shows it, and any equations (lines indented by
  four or more that contain `=`), up to six lines.
- The Details panel opens with that paragraph and has the rest under NOTES, below the settings,
  ports and states: paragraphs, `- ` lists, `TERM   what it means` tables,
  indented equations and samples, and `# Heading` lines.

## Measuring the feel

`composer FILE --drag 240` drags the canvas in the real window and loop, and prints how long
after the mouse was read each picture reached the display. At 60 Hz expect about 35 ms, two
display frames. More than 45 means frames are queueing: every frame shown must have waited its
turn in `r_wait`, or all the later ones run behind.
