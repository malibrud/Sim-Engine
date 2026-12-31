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
    ITEM_STATE,         // a state of the open leaf, inside it. `states` has the one
    ITEM_METHOD,        // one of its methods: `name` is "output", `type` the inputs it takes, "u, v"
};
enum PkgKind { PKG_PROJECT, PKG_MATH, PKG_SIG, PKG_KIN, PKG_NET };

struct Port
{
    Str  name, type, doc;      // `brief`, here and below: one sentence, for a tooltip
    Str  brief;
    bool scalar;        // here and below: `type` is only a unit, not the name of a type
    bool open;          // its unit is still to be settled, by a wire or by hand: `type` has the node's name for it
    int  wires;         // how many wires touch it
    bool held;          // an output that comes from states alone, so no input reaches it within a pass
    Str  whole_type;    // for the text: `se.math.Vec3(m)`, `double(m)`. Empty while it is open, or not known
    Str  direct;        // an output's other kind: the inputs it depends on directly, "x, w"
    bool partial;       // and there are others it does not
    int  kind;          // its type, for `ports_fit`; 0: not known
    bool given, lacks;  // of a setting on a block: the block is given a value for it, or has none and needs one
    Str  say;           // and what its row says of the value. Empty where a line says it.
    Str  over;          // the value it has for the open simulation instead, when that gives it one,
    Str  over_note;     // and where that comes from, for the tooltip
    int  row;           // which row of the block it is on, from the first setting's. Set by the layout.
};
struct Setting
{
    Str  name, value, type, brief;
    Str  real, from;    // `param.headPos` followed to what it holds, and the setting it came from
    bool given, required, scalar;
};
struct State { Str name, type, kind, initial, brief; bool scalar; Str rate; };       // `rate`: the unit of its derivative
struct Item
{
    ItemKind kind;
    Str  name;          // "tiltCalc", "ain", "grav", "0.0 (m)"
    Str  type;          // "TiltCalc", or the port's type
    Str  full_type;     // "washout.TiltCalc"
    Str  text_type;     // one on the edge: its type as it can be typed, `m/s^2` or `math.Vec3(m)`
    Str  units;         // "(m/s^2)", with "?" for one nothing has settled, or "needs units"
    Str  unit_names;    // what the node calls them: "U, Gain"
    bool units_due;     // the text does not say them yet
    Str  doc, brief;
    Str  path;          // the defining file, for opening it
    int  line;          // where it is written in this composite
    int  group;         // index, or -1
    int  from_group;    // and before it was dragged, while the document has `held`
    PkgKind pkg;
    bool composite, missing, scalar;
    bool whole;         // the open node itself: nothing is wired to it, and a setting may well be unset
    bool unused;        // a setting that nothing reads. An input too, in a leaf
    int  code;          // a method: how many lines of code it has. 0: it is still to be written
    Str  writes;        // and which outputs, when it says so: "y, z"
    Str  note;          // what the row of a state or a method says on its right: "continuous", "3 lines"
    bool placed;        // x and y are the author's
    bool raised;        // dragged last, so drawn over the others
    bool overlaps;      // on another block, or in the box of a group it is not in
    Array<Port>    in, out;
    Array<Port>    slots;       // its settings again, each with a row on the block, and any it is given that it does not have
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
// no line is drawn. These are items of a composite, or slots of a leaf that is only shown. In a
// leaf that can be changed they also run to a method from what it reads, and on to what it writes.
struct Use { int from, to; };
struct Group { Str label, doc, brief; int parent; float x, y, w, h; bool raised, overlaps; };

struct CatalogEntry { Str name, package, path, brief; PkgKind pkg; bool composite, library; };

struct Doc
{
    Arena arena;
    Str   path, name, package;
    Str   root;             // the folder its package path begins in
    Str   roots_wrong;      // what sec would refuse or warn of in the project's `se.roots` or `se.frozen`, or nothing
    u64   roots_stamp;      // of that file and what it lists, 0 when there is none
    bool  untitled;         // it has no file yet
    bool  composite;
    bool  leaf;             // a leaf that can be changed: drawn from inside, its states and methods within its edge
    bool  unsaved;          // the text is not what is on the disk
    bool  unreadable;       // the text does not parse; `log` says where
    bool  library;          // of the standard library, or a frozen copy: the composer does not change it
    bool  frozen;           // its project is built from copies of the libraries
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
    bool *held;             // by group, while blocks are dragged: whether its box stays as it is
    int   net_count;
    int   units_due;        // how many blocks have units the text does not say
    int   kinds;            // how many types its ports have between them,
    bool *fits;             // and which goes into which: [from * kinds + to]
    Rect  frame;            // the composite's own edge, where its settings, inputs and outputs sit
    Rect  inner;            // in a leaf: the box with its states and methods,
    float states_at, methods_at;    // and where their headings are
    Rect  bounds;
    Str   log;              // what the compiler said, as it says it
    int   errors, warnings;
    double load_ms, layout_ms;
};

// Whether it is drawn with its own edge around it, which can be added to.
inline bool has_edge( const Doc *d ) { return d->composite || d->leaf; }
// Whether a wire from one port to the other is one sec would accept, as far as is known.
inline bool ports_fit( const Doc *d, const Port& from, const Port& to ) { return !from.kind || !to.kind || d->fits[( from.kind - 1 ) * d->kinds + to.kind - 1]; }
// Where a wire lands: an input of a block or of the composite's far edge, or a setting's row.
inline Port& wire_end( const Doc *d, const Wire& w ) { const Item& to = d->items[w.dst]; return w.sets ? to.slots.v[w.dst_port] : to.in.v[w.dst_port]; }

// `copies`: the files whose text is not to be read from the disk, with what to read instead.
// `unwritten`: there is no such file yet, though there will be.
struct WorkText { Str path, text; bool unwritten = false; };
// How many errors the front end finds with these texts, whatever they are.
int doc_errors( const char *path, const char *stdlib, Array<WorkText> copies );
// The units that wires settle, of the blocks whose units the text at `path` does not say. Only those
// with all of them settled, since the text has room for all or none.
struct Settled { Str block, units; };
void doc_settled( Arena *a, const char *path, const char *stdlib, Array<WorkText> copies, Array<Settled> *out );
// Whether a setting's value is one its type can have: of a block, or of the open node itself when
// `block` is empty, or what one of its states starts at. The front end only says so once a whole simulation is put together.
Str  doc_value_wrong( Arena *a, const char *path, const char *stdlib, Array<WorkText> copies, Str block, Str setting, bool state = false );
// The same of what is wired to an input as a value: of a block, or an output of the open node when `block` is empty.
Str  doc_input_wrong( Arena *a, const char *path, const char *stdlib, Array<WorkText> copies, Str block, Str port );
// The types of its blocks that no root has, each once. False when the node itself does not resolve.
bool doc_missing( Arena *a, const char *path, const char *stdlib, Array<WorkText> copies, Array<Str> *out );
// Whether the composite at `path`, one of `copies`, has itself somewhere inside, which nothing can build.
bool doc_in_itself( const char *path, const char *stdlib, Array<WorkText> copies );
// `about`: only what the node is, in `self`. No drawing and no catalog, so it is quick.
Doc *doc_load( const char *path, const char *stdlib, Array<WorkText> copies = {}, bool about = false );
void doc_free( Doc *d );
void doc_layout( Doc *d );
// After moving blocks: everything else. `quick`: a wire that still fits stays, one that does not
// is drawn past whatever is in the way.
void doc_follow( Doc *d, bool quick = false );
