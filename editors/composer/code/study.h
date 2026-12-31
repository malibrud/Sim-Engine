#pragma once
// A simulation as the editor sees it: what its `.se-sim` file and the ones it includes say, what
// the compiler makes of them, and what a run gave. Plain structs, like graph.h.
#include "graph.h"

// One line that gives a value: `wash.grav.z = 9.81 (m/s^2);`. `file`: which of the view's files it
// is in. `counts`: no other line for the same setting wins over it.
struct SimValue { Str path, value; bool detach, counts; int file, line; };
struct SimPick  { Str path; bool remove; int file; };           // `path;` or `-path;` of a record section
struct SimView
{
    bool  ok;
    Str   why;                      // or why it does not read
    Str   name, root;               // of the simulation, and the node it runs; no root: a piece for others
    Str   step, solver, duration;   // as written; no duration when no file gives one
    Array<Str> files;               // the simulation, and then what it includes: each wins over those after it
    Array<SimValue> values;         // in the order of the files
    Array<SimPick>  picks;
};

// What the compiler makes of it. `value` is what the run starts with, `model` what it would be
// without the values given for the run.
struct SimSlot
{
    Str  path, unit, value, model, follows;
    bool linked, structural, state;
    Str  owner;                     // the block it belongs to; empty at the top
    Str  given_in, model_in;        // the file that `value` is in, and `model`
    Str  placed_in;                 // the file of the composite that the block is in
};
// The settings as a person would go through them: block by block, and what follows a setting below
// it. A row's `kids` are the rows after it that belong under it. `slot` -1: over a block's starting values.
struct SimRow     { int slot, depth, kids; Str owner; };
struct SimChannel { Str path, unit; };
struct SimCheck
{
    Arena arena;
    bool  ok;
    Array<Str> problems;            // each in one line,
    Str   log;                      // and all of it as the compiler says it
    Array<Str> notes;               // what is worth knowing though nothing is wrong
    Str   root_path;                // the file of the node it runs
    Array<SimSlot>    slots;
    Array<SimRow>     rows;
    int   settable;                 // the settings that follow no other
    Array<SimChannel> channels;     // everything that can be recorded
    Array<Str> picked;              // the channels that are
    Array<int> used_by;             // for each of the view's files, how many simulations it is part of
    u64   shape;                    // differs when the program would be another one
    u64   links;                    // or the way its settings hang together
    Str   orders;                   // every value of the run, for a program that is there already
};

// What a run gave, filled in from another thread while it is being drawn: `rows` counts up last.
struct RunData
{
    Arena arena;
    Array<Str> paths, units;
    int    cap;
    double dt, end;                 // between rows, and where it is to stop
    float *v;                       // rows * paths
    volatile int rows;
    volatile bool done;
    double took, build_took;        // seconds
    Str    stopped, failed;         // why it ended before its time
    Array<Str> log;                 // warnings and errors of the model
    int    thinned;                 // of so many recorded rows, one is kept
};
