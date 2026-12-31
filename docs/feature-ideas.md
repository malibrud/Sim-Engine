# Feature ideas

A catalog of features that might come next. Nothing here is decided: each idea
is taken up on its own, and an idea moves into
[SPECIFICATION.md](../SPECIFICATION.md) only once it is designed. Where the
specification already records the gap, the entry points at it rather than
repeating it.

The [README's roadmap](../README.md#roadmap) lists what has been built.

---

## Modelling

These four extend what a model can say. Each is already an open item in the
specification's Appendix C.

1. **Read-only native data in `output()`.** A preloaded lookup table or
   interpolation map is pure and wants to be read in `output()`, but `native`
   members are confined to `init`/`next`/`final` (§6.7). It needs a read-only
   view of a native member. *Appendix C, "Read-only `native` access in
   `output()`".*

2. **Variadic ports and `output(*)`.** Wide `Sum`/`Mux`-style nodes without
   listing every input by hand. `output(*)` ("reads every input") waits on
   variadic ports, which are a topic of their own. *Appendix C, "`output(*)`".*

3. **Algebraic loop solving.** Tearing plus Newton, in place of rejecting every
   loop (§8.6). It only loosens a rule, and the loop analysis it needs already
   exists for the diagnostic. *Appendix C, "Algebraic loop solving".*

4. **More solvers.** More fixed-step integrators beyond `euler`/`rk2`/`rk4`
   (§9.5), and possibly a variable-step solver for offline runs, which a
   real-time model would never use. *Appendix C covers the fixed-step menu
   only.*

## Running and analysis

These are about what a host does with a compiled model. Snapshot comes first
because trim and batch runs build on it.

5. **State snapshot and restore.** `dump_state()` / `load_state()` on a
   generated `Sim`: every state, discrete state and clock, written and read
   back. Today a restart means constructing a new `Sim` (`sim = Sim{}`) and
   loading settings again; a snapshot would replace the parked `restart()` and
   allow checkpointing a long run, or resuming from a known instant.
   *Deferred 2026-12-05: no application for it yet.* If it is taken up, note
   that a `var` written in `next()` is state too (the `se.net` nodes keep
   `var.t_last` and `var.st` across ticks), so the four blocks alone are not
   a complete checkpoint.

6. **Trim and linearization.** Find an equilibrium (states whose derivatives
   are zero for given inputs), then extract the A/B/C/D matrices around it by
   perturbing states and inputs. Inside the generated model the continuous
   states and their derivatives are already flat `double` vectors (§15.5); the
   work is exposing them to a host, or doing the solve in the runtime.

7. **Batch runs.** Parameter sweeps and Monte Carlo over the layered settings
   format (§14). Settings files are already meant to be generated "by scripts
   and sweeps", so this is mostly a driver: a grid or distribution for a few
   settings, one run per point, a summary table. Snapshot (5) lets every run
   start from one trimmed state.

8. ~~**Live scope.**~~ Built as the web monitor (SPECIFICATION.md §14.3): the
   generated executable serves a live page of its run with `--monitor`, and
   drives it from the browser with `--debug`. Still open: a `limits` section in
   the settings format, so alarms outlive the page.

## Authoring and tooling

9. **Editor support.** The first half is built: a VS Code grammar for
   `.se`/`.sim`/`.settings` in [editors/vscode](../editors/vscode/README.md),
   with C++ highlighting in verbatim regions. Still open: a small language
   server that runs `sec` for diagnostics, hover (the `///` doc comments) and
   go-to-definition across roots.

10. **A canonical format.** Rewrite a `.se` file to a style guide: sections in a
    standard order, wires that form a signal path joined into chains, a maximum
    line length, aligned columns. Never automatic: a command in the composer,
    applied as one edit that can be undone, and the same thing in `sec` for a file
    edited by hand. The model, block positions and every comment must come through
    unchanged. It needs the style guide first, and a rule for which comments belong
    to which line.

14. **An icon for the composer.** Themed like the EnginPlot icon, so that the
    applications look like one family. It waits for that icon, which is being
    designed separately; what carries over (shape, colors, line weight) is taken
    from the finished one. It has to read at 16 pixels, and goes into the Windows
    program (title bar, taskbar, Explorer) and a Linux desktop entry.
    *Asked for 2026-12-30.*

## Parked

11. ~~**FMU export.**~~ Built (§14.5). Left out of it: saving and restoring a
    state, variable step sizes, FMI 3.0, and model exchange.

12. **Quantity kinds and frames.** Units check dimension, and dimension cannot
    tell apart quantities that share one: torque and energy (both N·m),
    altitude, range and wheel radius (all m), a shaft's
    speed and an oscillation (both rad/s), a temperature and a temperature difference. A *kind* tag on
    top of the unit would catch those at the wire, checked in the DSL and
    erased at the C++ boundary like units are (I3). Frames on vectors are the
    same idea for records: a body-frame `Vec3` wired where an inertial one is
    expected passes every unit check today, and the `se.kin` comments say so.
    If taken up, kinds and frames should be one mechanism, a tag on a type that
    a wire must match. The hard part is the subtyping rule: whether a `height`
    port takes a plain `length`, and the reverse. Typed C++ bodies (typedefs or
    single-value wrappers) were considered and set aside for the reasons in
    §4.4. *Discussed 2026-12-27, parked: not worth doing for one case such as
    temperature on its own.*

    A smaller step for torque and energy alone: let the spelling say which. `(J)`
    is energy and `(N*m)` is torque, and a wire between the two is refused, while
    `(kg*m^2/s^2)` says neither and goes into both, since an inertia times an
    angular acceleration comes out that way. It only helps where someone wrote
    `J`, and work computed as a force times a distance comes out in `(N*m)`, so it
    needs a way to say that this one is energy. Angle could tell them apart in
    principle, a torque being `J/rad`, but §4.5 drops angle beside a length so that
    lever arms work. *Discussed 2026-12-28, parked until a mix-up turns up.*
