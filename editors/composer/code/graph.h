#pragma once
// One composite as the editor sees it: plain structs, all in one arena, no compiler types.
// load.cpp fills it in from sec's front end, layout.cpp or place.cpp places it, canvas.cpp draws it.
// Positions and sizes are in grid units: one unit is the height of one port row.
#include "base.h"

enum ItemKind
{
    ITEM_BLOCK,         // an instance
    ITEM_INPUT,         // one of the composite's own inputs, at the left edge
    ITEM_OUTPUT,        // one of its outputs, at the right edge
    ITEM_SETTING,       // one of its settings, at the left edge above the inputs
    ITEM_VALUE,         // a literal used as a wire source, beside its reader
};
enum PkgKind { PKG_PROJECT, PKG_MATH, PKG_SIG, PKG_KIN, PKG_NET };

struct Port
{
    Str  name, type, doc;      // `brief`, here and below: one sentence, for a tooltip
    Str  brief;
    bool scalar;        // here and below: `type` is only a unit, not the name of a type
    int  wires;         // how many wires touch it
    bool held;          // an output that comes from states alone, so no input reaches it within a pass
    Str  direct;        // an output's other kind: the inputs it depends on directly, "x, w"
    bool partial;       // and there are others it does not
    int  kind;          // its type, for `ports_fit`; 0: not known
    int  row;           // which row of the block it is on, from the first setting's. Set by the layout.
};
struct Setting
{
    Str  name, value, type, brief;
    Str  real, from;    // `param.headPos` followed to what it holds, and the setting it came from
    bool given, required, scalar;
};
struct State { Str name, type, kind, initial, brief; bool scalar; };
struct Item
{
    ItemKind kind;
    Str  name;          // "tiltCalc", "ain", "grav", "0.0 (m)"
    Str  type;          // "TiltCalc", or the port's type
    Str  full_type;     // "washout.TiltCalc"
    Str  units;         // "(m/s^2)"
    Str  doc, brief;
    Str  path;          // the defining file, for opening it
    int  line;          // where it is written in this composite
    int  group;         // index, or -1
    PkgKind pkg;
    bool composite, missing, scalar;
    bool whole;         // the open node itself: nothing is wired to it, and a setting may well be unset
    bool unused;        // a setting that nothing reads
    bool placed;        // x and y are the author's
    bool raised;        // dragged last, so drawn over the others
    bool overlaps;      // on another block, or in the box of a group it is not in
    Array<Port>    in, out;
    Array<Port>    slots;       // the settings with a row on the block: those a setting of the composite reaches, or all of a leaf's
    Array<Setting> settings;
    Array<State>   states;
    Str  role;                  // what this composite says about its use of the block, whole
    Str  role_about;            // and its opening paragraph, for the card
    Str  about, formula;        // for the card: the summary and the equations out of `doc`
    bool more;                  // the comments say more than those do
    int  inside;                // how many blocks a composite is made of
    int  states_inside;         // and how many states they hold between them
    Str  inside_note;           // which its block says in place of the states: "6 states inside"
    int  port_rows, state_rows; // the rows of the two sections under the settings. Set by the layout.
    float x, y, w, h;
};
// One crossing of the space between two columns: along y0 to xt, down to y1, along to x1.
// [g0, g1] is the free space, which is where a curve is allowed to bend.
struct Step { float x0, y0, xt, x1, y1, g0, g1; };
struct Wire
{
    int src, src_port, dst, dst_port;
    int net;            // wires with one source port share it
    int line;
    int link;           // which of the connections in the text, counted from the top; -1 when `sets`
    bool bad_units;
    bool sets;          // from a setting to a setting: `dst_port` counts `slots`, and it is drawn dashed
    Str  field;         // ".z" where only that much of a setting is used
    Array<Step> steps;
};
// A setting named in the default of another setting of the open node. Both are on its edge, so
// no line is drawn. These are items of a composite, or slots of a leaf.
struct Use { int from, to; };
struct Group { Str label, doc, brief; int parent; float x, y, w, h; bool raised, overlaps; };

struct CatalogEntry { Str name, package, path, brief; PkgKind pkg; bool composite, library; };

struct Doc
{
    Arena arena;
    Str   path, name, package;
    bool  composite;
    bool  unreadable;       // the text does not parse; `log` says where
    bool  library;          // part of the standard library, which the composer does not change
    bool  has_layout;       // the text has a `layout` section
    bool  placed;           // the author has placed the blocks, and the rest follows them
    int   astray;           // wires with no way around the blocks, drawn straight
    int   drawn;            // counts up when anything has moved
    Arena routes;           // what doc_follow makes, new each time
    Item  self;             // the open node as others see it. A leaf is also the one item in `items`
    Array<Item>    items;
    Array<Wire>    wires;
    Array<Use>     uses;
    Array<Group>   groups;
    Array<Setting> settings;
    Array<CatalogEntry> catalog;
    int   net_count;
    int   kinds;            // how many types its ports have between them,
    bool *fits;             // and which goes into which: [from * kinds + to]
    Rect  frame;            // the composite's own edge, where its settings, inputs and outputs sit
    Rect  bounds;
    Str   log;              // what the compiler said, as it says it
    int   errors, warnings;
    double load_ms, layout_ms;
};

// Whether a wire from one port to the other is one sec would accept, as far as is known.
inline bool ports_fit( const Doc *d, const Port& from, const Port& to ) { return !from.kind || !to.kind || d->fits[( from.kind - 1 ) * d->kinds + to.kind - 1]; }
// Where a wire lands: an input of a block or of the composite's far edge, or a setting's row.
inline Port& wire_end( const Doc *d, const Wire& w ) { const Item& to = d->items[w.dst]; return w.sets ? to.slots.v[w.dst_port] : to.in.v[w.dst_port]; }

// `copies`: the files whose text is not to be read from the disk, with what to read instead.
struct WorkText { Str path, text; };
Doc *doc_load( const char *path, const char *stdlib, Array<WorkText> copies = {} );
void doc_free( Doc *d );
void doc_layout( Doc *d );
// After moving blocks: everything else. `quick`: a wire that still fits stays, one that does not
// is drawn past whatever is in the way.
void doc_follow( Doc *d, bool quick = false );
