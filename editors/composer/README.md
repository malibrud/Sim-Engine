# Composer

A native tool for `.se` composites: it draws them, and is on the way to authoring them. It is a
prototype. So far it adds, names, moves, wires, groups and deletes blocks, and the composite's
own inputs, outputs and settings, and it runs the model and draws its curves. Of a leaf it makes
everything but the code, which is written in your own editor.

```powershell
.\build.ps1                                                     # build\composer.exe
.\build\composer.exe ..\..\examples\washout\Classical.se
.\build.ps1 test
```

On Linux:

    ./build.sh            # build/linux/composer; also debug, test and run FILE, as with build.ps1

It uses X11 and OpenGL 3.3 and no toolkit; on a Wayland desktop it runs through XWayland. To build it takes
g++ or clang++ and the headers of X11, Xrandr and OpenGL (on Ubuntu `libx11-dev libxrandr-dev libgl-dev`).
The Open and Save dialogs are the desktop's own, asked for from `xdg-desktop-portal`, which Ubuntu and
Omarchy come with; where it has none, `zenity` or `kdialog` is used if installed. Without any, a file
can still be named on the command line or dropped on the window. The size of text follows `Xft.dpi`, read at the start.
The picture is the same as on Windows, but for a rounding of the colors that no eye can see.

Under WSL it draws in software unless told to use the graphics card:

    LD_LIBRARY_PATH=/usr/lib/wsl/lib GALLIUM_DRIVER=d3d12 ./build/linux/composer FILE

| | |
|---|---|
| Drag, wheel, Shift+wheel | pan, zoom at the mouse, pan sideways |
| Drag a block, or a group by its title | move it, in whole grid squares; Esc puts it back. A block let go over a group joins it |
| Ctrl+drag a block or a group's title | copy it, or all that are selected; let go of Ctrl before Esc, which with it is Windows' own |
| Click, Esc | select a block, wire or group, clear |
| Ctrl+click, Shift+drag | add a block to the selection, select those in a box |
| Ctrl+Z, Ctrl+Shift+Z, Ctrl+S | undo, redo (Ctrl+Y too), save |
| Double-click | go inside a block, or open a node in the Nodes list |
| Click in Nodes | read about a node in Details, without leaving the drawing |
| Backspace, Alt+Left | go back |
| F, Z | fit everything, go to the selection |
| Drag from a port | draw a wire, or take the one on an input somewhere else |
| Drag from a block's port to the edge | make an input or output of the composite, wired to it |
| + on the edge | add an input, output or setting: click and type it in, or drag to a block's port. In a leaf, a state too |
| Click a port | the same as a drag from it, carried to the next click, with pan and zoom on the way |
| Click an input, then type | put a number on it, with no block or setting to make it; Tab goes on to the next open input |
| Drag from Nodes, Space | add a block: from the list, or by part of its name, at the mouse. Space makes a new leaf too |
| Ctrl+G, Ctrl+Shift+G | put a group around the selected blocks, take the selected group away |
| F2 | rename the selected block, group, input, output, setting or state |
| Delete | take out what is selected: blocks, a wire, an input, output or setting; of a group only the box |
| W, G, T, H | wire style, grid, theme, the list of keys in the corner |
| Ctrl+R | run the simulation |
| Double-click a method of a leaf | open the file in your editor |
| Ctrl+N, Ctrl+Shift+N | a new composite, a new leaf |
| Ctrl+O, Ctrl+F | open, filter the node list |

The toolbar's words go when the window has no room for them, and its icons stay. The three dots have what is
set once and left: wires, grid, theme and the list of keys.

The open `.se` file and the theme reload when they are saved. Every color, size and speed is
in `themes/*.theme`. The button in a panel's title moves it to the next side of the window.

`code/all.cpp` is the whole program as one translation unit, and `code/engine.cpp` is `sec` as another,
which is compiled only when something in `src/` has changed. Each file includes what it builds on:

| | |
|---|---|
| `load.cpp`, `prose.cpp` | reads a `.se` file into the plain structs of `graph.h`. With `edit.cpp` and `study.cpp`, all that knows about `sec` |
| `edit.cpp` | changes to the text of a model, found with `sec`'s parser |
| `scan.cpp` | finds braces and names in that text, past comments and strings, also in the C++ of a leaf |
| `study.cpp` | reads and changes `.se-sim` files, puts the model together, and tells a new value from a new program |
| `run.cpp` | the worker that builds and runs a model, and the hidden process that hosts it |
| `sim_panel.cpp`, `plot.cpp` | the Simulate panel, and its curves |
| `tools.cpp` | the toolbar's icons, buttons and menus |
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
| `os_win32.cpp`, `os_linux.cpp` | the window, its input, files and other programs, behind `os.h` |
| `roots.cpp` | the folders nodes are looked for in, from `se.roots` or `se.frozen` |
| `project.cpp` | the page for a new project |
| `export.cpp` | the page for an export, and the thread that builds it |
| `freeze.cpp` | freezing a project, with the code of `sec` that does it |
| `portal_linux.cpp` | the desktop's file dialog, over D-Bus |
| `render_d3d11.cpp`, `render_gl.cpp` | the two shapes everything is drawn with, behind `render.h` |

Fonts: Roboto and Droid Sans (Apache 2.0), Cousine (SIL OFL 1.1). `third_party/stb_truetype.h`
is Sean Barrett's (MIT or public domain).

## Moving blocks

The first drag, or the first change to a block or a wire, writes a `layout` section (SPECIFICATION.md §6.9.4)
with a line for every block, so from then on only what is dragged moves. *Reset layout*, under the three dots, takes the section out again. The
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

## Nodes from other folders

A project can use nodes from folders outside it, such as your own collection. List them in a file named
`se.roots` at the top of the project, one a line, relative to that file:

    # se.roots
    .
    ../my-nodes

It is the file that `sec` reads, so what the composer finds the compiler finds too. The `.` is the project's
own folder, which has to be in the list. The nodes appear in the Nodes list and can be opened and changed
like the project's own. The nearest `se.roots` at or above the open file counts, so a node opened from
`my-nodes` finds what that folder's own `se.roots` lists, not the project's. The list is read again when the file changes, and
what `sec` would refuse in it is said at the top of the Nodes list.

## Freezing a project

*Freeze libraries*, under the Nodes list, copies the standard library and every folder that `se.roots` lists
outside the project into its `frozen` folder. From then on the project is drawn, run and built from the
copies, and a change to a library no longer reaches it. The project's own nodes stay as they are. The copies are read-only here.

*Update* copies the libraries again as they are now, and *Unfreeze* goes back to the live ones. Both ask first,
and again if a copy was changed by hand. It is the same as `sec --freeze` and `sec --unfreeze` (SPECIFICATION.md §2.1a), so
either can undo the other.

## Starting a new project

*Project*, under *New*, asks for a name, a location, the libraries to use besides the standard one, and whether to start from a small
example that runs or from nothing. For `Cart` it makes a folder

    Cart/
        se.roots            the libraries
        Cart.se-sim         10 s, at 1 ms a step, with no values of its own yet
        cart/Cart.se        the model

and opens the model. The libraries and the location are offered again the next time. Nothing that is there is
written over: a folder with something in it is refused, and so is a name that the language keeps for itself or that a library
has a package of.

## Exporting a model

*Export* makes the open simulation into something to use without the composer. Tick what is wanted:

| | Windows | Linux | |
|---|---|---|---|
| Program | `Cart.exe` | `Cart` | runs by itself, writing its recording; with `--pipe`, another program runs it over standard input and output |
| DLL, or shared library | `Cart.dll`, `Cart_dll.lib`, `se_sim.h` | `libCart.so`, `se_sim.h` | for C, C#, Python, LabVIEW and anything else that calls C |
| Static library | `Cart.lib`, `Cart.hpp`, `se_sim.h` | `libCart.a`, `Cart.hpp`, `se_sim.h` | to link into a C++ or C program |
| FMU | `Cart.fmu` | `Cart.fmu` | for Simulink, OpenModelica, FMPy and other programs that import FMI 2.0 co-simulation |

They go in the folder `export` beside the simulation unless another is picked, and replace what an earlier export left there.
What is on the screen is what is exported, saved or not, with the values that the simulation gives built in. The program takes the
same options as one that `sec` made (`Cart --help`).

From Python, the package in [python/](../../python/README.md) loads the DLL or shared library.

The program and the DLL bring the C++ runtime with them, so they start on a computer that has no compiler. On Windows the
static library is built with `/MD`, and so is a program that links it by default.

An FMU runs on the system it was made on. Exported again on the other one, into the same folder and with the model
unchanged, it runs on both. The program that imports it sets the parameters, gives the inputs and keeps the time, so the
simulation's recording, log file and inputs file are left out of it. The specification's section 14.5 has the details.

## Starting a new composite

*New* opens an empty one called `Untitled` at once. It belongs to the project that was open, so that
project's nodes can be used in it from the start; with none open, or a library node, there is only
the library. Started without a file, the program opens with one. It has no file until it is saved. The first save asks for a name and a folder: the
node takes the file's name, and its package comes from the folder, counted from where the package
paths of the files beside it begin, or from the top of the project. The history is kept.

A save that would leave something unusable is refused, with the reason: a name the language does
not allow, or a folder from which the blocks in it can't be found.

## Writing a leaf

A leaf is a node with code of its own instead of blocks. *Leaf* under *New*, or Ctrl+Shift+N, opens an empty
one, which is saved the way a composite is. One of the project's leaves opens the same way: settings
and inputs on the left edge, outputs on the right, and inside a box with its states and its methods.
A leaf of the library is shown as the block it is.

The + of a list adds to it, F2 renames and Delete removes, as on a composite. A state also has a kind,
*continuous*, *discrete* or *finite*, and what it starts at. `int` alone is taken as `int(-)`, a number
with no unit, and a bool starts at 0 or 1.

The composer puts in the methods the language then requires, with nothing in them: `output()` for
the outputs, `derivative()` for continuous states, `next()` for the others. An empty one builds, and
gives zeros, so the leaf can be put in a model before it is written. Until there is something between
its braces, the composer also keeps its list of inputs: all of them for `derivative()` and `next()`, and
for `output()` all of them too, or none once there is a state. An empty one goes when nothing needs it.

A method with anything in it, even a comment, is the author's. Then only names change in it: a new
name for an input, output, setting or state is put in wherever the code has `in.`, `out.`, `param.`, `state.`,
`der.` or `next.` in front of the old one. What the code still uses can't be deleted, and the message
says where it is. A new input has to be put in the parentheses by hand.

*Edit source*, or a double-click on a method, opens the file in the program that `.se` files open with. With unsaved
changes the button says *Save and edit source* and does that, and a double-click only says so. Each save in
the editor shows here at once. Details of a method lists what it has to write and what it can read, by the
names they have in the code. Orange is what is left to do: a method to be written, an output
that no code writes, a setting or an input that no code uses. These are found by name, not by running the C++.

`vars`, `native`, helper functions, output groups, `init()` and `final()` are written in the editor. The composer
shows such methods and leaves the rest as it is.

## Adding, naming and deleting blocks

A click on a node in the Nodes list shows in Details what it does, with its settings, ports and
states, and the drawing stays as it is. A double-click opens it.

Drag a node from the Nodes list onto the drawing, or press Space over it, type part of a name and
press Enter. The block goes where the mouse is, and into the group that is there. It is named
after its type, `sum`, then `sum2`, and the name can be typed over right away: Enter or a click
elsewhere keeps what was typed, Esc keeps the first one. F2 does the same later. A new name goes
into the block's wires and its line in `layout` too.

In the text the block is a line of its own below the last one, in its group or outside all of
them, and a `use` is added if nothing there covers its package. Delete takes a block out with its
settings, its wires and its place, and a comment beside it; one above it stays. Each of these is
one undo step. A composite can't be put into itself, or into anything it has inside it.

Most library nodes work in any unit, which is said where they are used: `math.Sum (m)`. A new block
does not say it yet and *needs units*, in orange. Its first wire settles them: they are worked out
from the port at the other end, through other blocks that need them too, and written in the same
step. They stay when that wire goes. The text has room for all of a block's units or none, so one
that needs two shows `(m, ?)` until both are known. To type them, or change them, click them below
the block's name; Details has a field for them too. A plain number the block was given stays as it is
and is in the new unit from then on. Wires that no longer fit turn red, and a value in a unit of its
own that no longer fits is said at the top. Opening a file never writes any.

### A leaf that does not exist yet

Below what Space finds is *New leaf*, with what was typed as its name, unless there is a node called
that already. The first letter is made a capital. It makes an empty leaf and a block of it, so a
missing part gets its place first and its ports and code later: a double-click on the block opens it.
When nothing else matches, Enter takes it.

The leaf goes beside the composite and in its package. Like any change it is in no file until the
composite is saved, and then the leaf's file is written first. It is in the Nodes list and in
simulations before that. A composite that has no file yet is saved first, since the leaf needs a folder.

Making the leaf is one undo step, with its block. Undo takes both away, but not a leaf that has
been changed since or that has a file by then: that one stays in the Nodes list.

## Groups

A group is a box with a title around some of the blocks. It is for the reader only: nothing about
the simulation or its names changes. Select the blocks, by Ctrl+click or a box with Shift+drag, and
press Ctrl+G or *Group* in Details. The title can be typed right away, and later with F2.

The new group is made inside the innermost one that has all of the blocks, and takes them out of
any further in. A group with every block of it selected goes in whole, and with a group selected
instead of blocks, the new one goes around it. Two groups side by side can't have the same title.

Ctrl+Shift+G, Delete or *Ungroup* takes the box away. Its blocks stay where they are and are then
what is selected. Each of these is one undo step.

To put a block into a group, drag it there. To take it out, drag it out. What counts is where the
mouse is when it is let go: over a group, which lights up, or over none. The box a block is in holds
still while it is dragged, and if it is let go with the mouse still inside, the box grows or shrinks
to fit. The new place and the new group are one undo step. Several selected blocks go together, and
a group that has all of its blocks among them goes whole. A group left with no blocks goes away. A
group dragged by its title keeps its blocks and stays in the group it is in.

In the text the `node` lines move into the braces of the `group`, with the comments right above and
beside them, to where the first of them was. The wires stay where they are written. When a group
goes, a comment about it stays as a paragraph of its own.

## Copying blocks and groups

Hold Ctrl and drag a block: it stays, and a copy goes where the mouse lets go, into the group there
if there is one. The copy has the same units and settings and a new name (`sum2`), and nothing is
wired to it. Several selected blocks are copied together, with the wires between them but not the
groups around them. A comment about the block stays with the original.

Hold Ctrl and drag a group by its title to copy all of it: the box, the groups in it, the blocks, the
comments inside and the wires between the blocks. The copy keeps the title unless a group beside it
has the same one, and is `Front 2` then. It goes into the group under the mouse, or, while the mouse
is still over the original, beside that.

## Inputs, outputs and settings

Each list on the composite's edge has a heading with a **+** on the edge itself, also while the list
is empty. There are three ways to add to one, each of them one undo step:

- Click the +, and type a name and a unit or type: `m/s^2`, `-` for no unit, `math.Vec3(m)`. A
  setting can have a default too. The package gets a `use` if it has none yet.
- Drag from the + to a block's port. The new one takes the port's name and type and is wired to it.
- Drag from a block's port to the edge, or past it: the left for an input, the right for an output,
  and the + of the settings for a setting. Where the block still needs units, the box asks for the
  type, and that settles the block as well.

One that came from a port can be named right away, as a new block can. Details has its unit or type,
and a setting's default. A type that nothing here has is refused, but one that no longer fits a wire
is not: the wire turns red. A new name goes wherever the old one was in this file. Deleting takes
the wires along, but a setting that a block or another setting gets its value from stays, with the
reason. Other files that use the composite are not changed: a port renamed here is not found there.

## Settings of a block

Each block has a row for every one of its settings, above its inputs. The square is filled when the
block is given a value for it, hollow when it goes by its default, and orange when it has neither
and needs one. A wire from one of the composite's settings to such a row sets it. It is drawn
dashed, and in the text it is not a wire but a value in the braces after the block:
`node noise: src.WhiteNoise (m) { sigma = param.amp; };`. It is taken off, moved and deleted like any
wire, and the first one can settle the block's units. Only a setting can set a setting, so nothing
else goes there. Dragging from the row to the left edge makes a new setting of the composite, with
the value the block had.

The value is at the right of the row, dim when it is the default, "computed" when the block works it
out from others, and "?" when it needs one. Click it to type another: Enter or a click elsewhere
keeps it, Tab keeps it and goes on to the next setting, Esc does not. Left empty, the setting goes by
its default again. A number is in the setting's own unit, which the box says, or can have one of its
own, `5 deg` or `10 Hz` for one in rad/s: the text gets the parentheses it needs, `5 (deg)`. Only in a formula are they
typed, `2 * 5 (deg)`. A value that the setting can't have is refused, and the box says what is wrong with
it. Typed as `param.amp`, it is a wire.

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

An input that is to have a fixed number needs no block for it: click the input, and type. The first digit
or minus sign puts the wire down and opens a box at the port. Enter or a click elsewhere keeps the number,
Tab keeps it and goes on to the block's next input with nothing on it, and Esc does not. As for a setting,
the number is in the input's own unit or has one of its own, `5 deg`, and one that the input can't have is
refused with the reason. It takes the place of a wire that was there. An output of the composite can have
one too. In the drawing the number is a pill beside the port: click it to type another, or empty the
box, or press Delete, to take it off. An input for text takes it in quotes. A record, such as a
vector, has no one number, and gets a setting instead. In the text it is `0 --> merge.x;`.

In the text a new wire is a line of its own, below the last wire into the same block, or else the
last one out of the block it comes from. One that moves or goes changes its own line where
nothing else hangs on it, and a chain is split where a link is taken out of the middle.

## Simulating

Open a `.se-sim` file like a model: the drawing shows the node it runs, and the Simulate panel has the
simulation on the left and the curves on the right. *Run*, or Ctrl+R, with only a model open takes the
simulation there is of it, or makes one: 10 s at 1 ms a step, recording the model's outputs, or
those of its first blocks. That one has no file until *Save as* gives it one. A
`.se-sim` that names no model is a piece for others to include, and says so when it is opened.

The left column is what the simulation and the files it includes say. A value typed there goes into the
open simulation, and never into a file it includes, which others may share: the panel says how many do.
Each value has beside it what would count without it, from an included file or from the model itself. Below
are the recorded channels. Click a value to change it, x takes the simulation's own line out, and part of a name
finds more. One that an included file records is stopped with a line of the simulation's own, `-name;`. In
the drawing, a setting that the simulation gives another value says so in orange. A value typed on a
block goes into the model, as always. Undo goes back over all of the files in the order things were
done, and Save writes those that have changed, with their comments as they were.

*Changed* lists those values. *All* lists every setting of the model instead, block by block, with its value
and the file that gives it: the simulation, a file it includes, the composite that sets it on the block, or the block's
own `.se`. A setting that follows another one is folded under that one, and + shows it. A block's starting
values are folded too. A value typed here goes into the simulation too, x takes it out
again, and a click on the name shows the block in the drawing. The mouse over a row says what the value would be without
the one for the run. A setting that decides the size of something can't be changed here, only in the model.

After the first run, another value runs it again at once, as does another duration or curve. Anything
that needs the compiler waits for Run: blocks, wires, the step, the solver, and settings that decide the
size of something. The curves are dimmed until then. A header in one of a node's `include_dir` folders, or
a library file it links, counts too: Run builds the model again when one has changed.

*Stop* ends a run, *Pause* holds it where it is and *Continue* goes on. *Step* goes on by one row of the
curves; with nothing running, it begins a run that waits at the start. A setting can't change in the
middle of a run (SPECIFICATION.md §6.2b). Typed while one is held, the new value counts from the start: the run is
done over with it, and held at the same time.

With *Real time* on, a second of the model takes a second, and the curves grow as it goes. It can be
switched while a run is under way. No step is left out: a model that is too slow falls behind, which the
top bar says, and catches up when it can. Time spent paused doesn't count. A value typed on the way goes
back over the run as fast as it can to where it was, and on from there with the clock; typed when the run is over, all of the new
run is there at once.

Channels from the same place with the same unit share a plot, and all plots share the time. The mouse
reads every one of them, a drag across a plot zooms all of them, a double click shows it all again. The
curves have the rows that `every` in the simulation asks for, and at most 100,000.

The model is built with `sec`'s code generator and the C++ compiler (Visual Studio, or on Linux g++ or clang++) as a library with the C
interface of SPECIFICATION.md §14.2, in the folder for temporary files, and is taken away at the end. A
second, hidden process of the composer loads it and runs it, so a model that crashes or never ends does not take unsaved work
with it. The two talk over a pipe: the values go one way, with where to run to, and the rows come back. The recording and log files that the simulation names are not written. Text
channels have no curve, and an input that nothing drives stays at 0; the panel says so.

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
