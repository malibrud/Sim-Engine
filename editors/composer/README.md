# Composer

A native tool for `.se` composites: it draws them, and is on the way to authoring them. It is a
prototype. So far it changes where the blocks are and the wires between them.

```powershell
.\build.ps1                                                     # build\composer.exe
.\build\composer.exe ..\..\examples\washout\Classical.se
.\build.ps1 test
```

| | |
|---|---|
| Drag, wheel, Shift+wheel | pan, zoom at the mouse, pan sideways |
| Drag a block, or a group by its title | move it, in whole grid squares; Esc puts it back |
| Click, Esc | select a block, wire or group, clear |
| Ctrl+click, Shift+drag | add a block to the selection, select those in a box |
| Ctrl+Z, Ctrl+Shift+Z, Ctrl+S | undo, redo (Ctrl+Y too), save |
| Double-click | go inside a block |
| Backspace, Alt+Left | go back |
| F, Z | fit everything, go to the selection |
| Drag from a port | draw a wire, or take the one on an input somewhere else |
| Click a port | the same, carried to the next click, with pan and zoom on the way |
| Delete | take the selected wire out |
| W, G, T, H | wire style, grid, theme, the list of keys in the corner |
| Ctrl+O, Ctrl+F | open, filter the node list |

The open `.se` file and the theme reload when they are saved. Every color, size and speed is
in `themes/*.theme`. The button in a panel's title moves it to the next side of the window.

`code/all.cpp` is the whole program as one translation unit. Each file includes what it builds on:

| | |
|---|---|
| `load.cpp`, `prose.cpp` | reads a `.se` file into the plain structs of `graph.h`. With `edit.cpp`, all that knows about `sec`, whose front end it compiles in |
| `edit.cpp` | changes to the text of a model, found with `sec`'s parser |
| `files.cpp` | the working copies: unsaved changes, undo, saving, a file changed on disk |
| `layout.cpp` | places blocks and routes wires by itself, in grid units |
| `place.cpp` | the same drawing when the author has placed the blocks: routes the wires around them |
| `view.cpp` | the camera, the hover and the selection; grid units to pixels |
| `marks.cpp` | what everything below shares: package colors, the marks for ports, settings and states, and how a value, unit and type are written |
| `hand.cpp` | the wire in the hand: what it holds on to, and where it fits |
| `node.cpp`, `wires.cpp`, `canvas.cpp` | the drawing: one block, the wires, and the whole with its mouse input |
| `card.cpp`, `tips.cpp`, `details.cpp` | the card for a block, the smaller tooltips, the Details panel |
| `app.cpp` | documents, the other panels, the frame |
| `ui.cpp`, `draw.cpp`, `font.cpp`, `theme.cpp` | the immediate-mode core and what it draws with |
| `render_d3d11.cpp`, `os_win32.cpp` | what a Linux port replaces |

Fonts: Roboto and Droid Sans (Apache 2.0), Cousine (SIL OFL 1.1). `third_party/stb_truetype.h`
is Sean Barrett's (MIT or public domain).

## Moving blocks

The first drag, or the first change to a wire, writes a `layout` section (SPECIFICATION.md §6.9.4)
with a line for every block, so from then on only what is dragged moves. *Reset layout* takes the section out again. The
composite's own ports and settings (each kind one tight list under a heading), and the boxes of
the groups, follow the blocks. Wires are routed again as a block moves, around blocks and around
any group they have no end in and the titles of the groups they do enter; in a drawing where that
takes too long for one frame, the ones on the moving block are drawn roughly until it is put down.

What was dragged last is on top. Blocks and groups may overlap, and a block may sit on a group it
is not part of: they get an orange outline, and Details says what is in the way.

Nothing reaches the disk before a save, and a save changes only the lines an edit touched. Each
file keeps its unsaved changes and its history while others are open. If a file changes on disk
while there are unsaved changes to it, a bar asks which to keep, and undo goes back to the other.
The standard library is read-only.

## Wiring

A wire is drawn from an output to an input or the other way, the composite's own inputs, outputs
and settings included. While it is in the hand, the blocks it fits something on are outlined, the
ports it fits have a tag, and the rest fades. A label at the mouse says what is in the hand, how
many ports it fits, and over one of them what letting go would do. Orange means only that until
the wire is let go: other open inputs and overlaps are not marked. A port it does not fit is
connected all the same, and drawn red until one end or the other is changed. An input takes one
wire, so a new one replaces what was there. Dragging from an input that has a wire takes that
wire off it: to another input, or away when let go over empty canvas. Let go on a block with no
port for it there, it stays where it was. Esc puts it back.

Where the two ends do not fit on the screen together, click a port instead of dragging from it.
The wire then stays in the hand with no button down: drag to pan, wheel to zoom, F to fit, and
click the port it goes to. Any other click leaves it in the hand, and so does one on a block too
far out to show its ports. Esc, or the port it came from, puts it back. Opening another file does
too. The wheel also zooms while a wire is dragged.

In the text a new wire is a line of its own, below the last wire into the same block, or else the
last one out of the block it comes from. One that moves or goes changes its own line where
nothing else hangs on it, and a chain is split where a link is taken out of the middle. Dashed
lines, a setting that takes its value from another, are still changed in the text only.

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
