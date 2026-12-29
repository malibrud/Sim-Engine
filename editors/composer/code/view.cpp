#pragma once
// What the drawing shows and from where: the camera, the hover, the selection, and the one
// scale and offset that turn the grid units of graph.h into pixels.
#include "graph.h"
#include "place.cpp"
#include "ui.cpp"

enum WireStyle { WIRE_ROUNDED, WIRE_CURVED, WIRE_SQUARE, WIRE_STYLES };
enum GridStyle { GRID_DOTS, GRID_LINES, GRID_NONE, GRID_STYLES };
static const char *WIRE_NAMES[] = { "Wires: rounded", "Wires: curved", "Wires: square" };
static const char *GRID_NAMES[] = { "Grid: dots", "Grid: lines", "Grid: off" };

static const float MIN_ZOOM = 0.004f;
static const float NAMES_ONLY = 9.5f;       // pixels per unit below which a block is only its name

struct Camera { V2 at; float zoom; };       // `at`: the grid point in the middle of the view
// A stretch of a wire. `from`: how far along the wire it begins, which is where its dashes count from.
struct PathPart { Array<V2> pts; Array<bool> square; float from; };     // square: a corner on a branch, not to be rounded
struct WirePath
{
    PathPart whole;                         // for hit tests and highlights
    PathPart own;                           // without what an earlier wire of its net draws
    PathPart trunk, tail;                   // a dashed line: what it shares with a solid one, and the rest
    Rect box;
};
struct Dot { V2 at; int net; int group; bool setting; };        // group: whose edge it sits on, or -1 for a branch
struct End { int item, port; bool output; };        // of a wire: a port. No item: nowhere
// An end that is not there yet: an input, output or setting that the wire would make. A state is
// added in the same way, though no wire goes to it.
enum { NO_ITEM = -1, NEW_SETTING = -2, NEW_INPUT = -3, NEW_OUTPUT = -4, NEW_STATE = -5 };
static bool is_new( End e ) { return e.item <= NEW_SETTING; }
static bool is_end( End e ) { return e.item != NO_ITEM; }
static ItemKind new_kind( End e ) { return e.item == NEW_SETTING ? ITEM_SETTING : e.item == NEW_INPUT ? ITEM_INPUT : e.item == NEW_STATE ? ITEM_STATE : ITEM_OUTPUT; }
static End new_end( ItemKind kind ) { return { kind == ITEM_SETTING ? NEW_SETTING : kind == ITEM_INPUT ? NEW_INPUT : kind == ITEM_STATE ? NEW_STATE : NEW_OUTPUT, 0, kind != ITEM_OUTPUT }; }
static const char *kind_word( ItemKind kind ) { return kind == ITEM_SETTING ? "setting" : kind == ITEM_INPUT ? "input" : kind == ITEM_OUTPUT ? "output" : kind == ITEM_STATE ? "state" : kind == ITEM_METHOD ? "method" : "block"; }
struct Canvas
{
    const Doc *built_for;                   // `paths` and `dots` belong to this doc and style
    int       built_style, built_drawn;
    bool      stale;                        // the text has changed since, and a new drawing is on its way
    Arena     arena;
    WirePath *paths;
    Array<Dot> dots;                        // a net's dots are next to each other

    Camera cam, to;
    bool   anchored;                        // a wheel zoom keeps `anchor_world` under `anchor`
    V2     anchor, anchor_world;
    Rect   view;
    bool   panning;

    int    wire_style, grid_style;
    bool   hints = true;                    // the keys and mouse, listed in the corner
    float  hints_seen;                      // 0..1: they go when a block or a group is there
    int    hot_item, hot_port, hot_wire, hot_group;     // -1: none; a port is index*2, +1 for an output
    bool   hot_value;                                   // on the value of that setting, which can be typed over
    bool   hot_units;                                   // on the units below its name, the same
    int    hot_slot, hot_state;                         // the row of a setting or a state
    End    hot_end;                                     // the port a drag from here would draw a wire from
    int    sel_item, sel_wire, sel_group;               // one of them at most
    Array<int> many;                        // the blocks, when more than one is selected; then `sel_item` is -1
    Arena  many_arena;
    float  fade;                            // 0..1 as the unselected part dims

    // A press of the left button, until it comes up.
    int    press_item, press_group;         // the block it was on, or the title of the group, or -1
    End    press_end;                       // or the port
    V2     press_world;
    enum { PRESS_NONE, PRESS_PAN, PRESS_MOVE, PRESS_COPY, PRESS_BOX, PRESS_WIRE, PRESS_SPENT } press;
    Arena  move_arena;
    Array<int> moving;                      // the blocks being dragged,
    Array<V2>  moving_from;                 // where they were,
    V2     moved_by;                        // and how far they are from there: whole squares
    bool   by_title;                        // it is the group `press_group` that is dragged, and its blocks stay in it
    int    drop_group;                      // the group they are over, or -1,
    int    drop_home;                       // and the one the block under the mouse came from
    bool   drop_new;                        // they are not the same, so letting go changes what is in them
    bool   copied;                          // copies were just put down
    bool   carried;                         // a wire is in the hand with no button down, until the next click on a port
    End    wire_end;                        // what the wire in the hand is held by at its other end,
    End    wire_drop;                       // and where it would go now
    End    wire_not;                        // a setting it is over and can't go to, not being one itself
    V2     wire_drop_at;                    // where that is, when it is new
    bool   wire_clear;                      // it is over empty canvas
    bool   heads;                           // the lists on the edge can be added to
    int    wire_lifted;                     // the one it was taken from, or -1 for a new one
    bool   wire_kept;                       // let go, and shown there until the drawing has it
    Str    ghost;                           // the type of a block on its way here from the list, or empty
    int    ghost_pkg;
    V2     ghost_at;                        // where its corner would go
};
static Canvas g_canvas;

static float unit_px( float zoom ) { return T().grid_px * g_ui.scale * zoom; }
static V2 to_screen( V2 p ) { return rect_mid( g_canvas.view ) + ( p - g_canvas.cam.at ) * unit_px( g_canvas.cam.zoom ); }
static V2 to_world( V2 p )  { return ( p - rect_mid( g_canvas.view ) ) * ( 1 / unit_px( g_canvas.cam.zoom ) ) + g_canvas.cam.at; }
static Rect screen_rect( Rect r )           // on whole pixels, so that edges are sharp
{
    V2 a = to_screen( { r.x0, r.y0 } ), b = to_screen( { r.x1, r.y1 } );
    return { floorf( a.x ), floorf( a.y ), floorf( b.x ), floorf( b.y ) };
}
static Rect item_rect( const Item& i )   { return { i.x, i.y, i.x + i.w, i.y + i.h }; }
static Rect group_rect( const Group& g ) { return { g.x, g.y, g.x + g.w, g.y + g.h }; }

// Says which group it is in the next drawing too: the titles around it and its own. Two groups in
// different places may have the same one.
static Str group_key( Arena *to, const Doc *d, int group )
{
    Str key = d->groups[group].label;
    for ( int g = d->groups[group].parent; g >= 0; g = d->groups[g].parent ) key = str_fmt( ui_arena(), "%s\n%s", d->groups[g].label.p, key.p );
    return str_copy( to, key.p, key.n );
}
static int group_by_key( const Doc *d, const char *key )
{
    for ( int g = 0; g < d->groups.count; ++g ) if ( !strcmp( group_key( ui_arena(), d, g ).p, key ) ) return g;
    return -1;
}

static void canvas_select( int item, int wire = -1, int group = -1 )
{
    g_canvas.sel_item  = item;
    g_canvas.sel_wire  = wire;
    g_canvas.sel_group = group;
    g_canvas.many.count = 0;
}
static bool canvas_picked( int item )
{
    if ( item == g_canvas.sel_item ) return true;
    for ( int i = 0; i < g_canvas.many.count; ++i ) if ( g_canvas.many[i] == item ) return true;
    return false;
}
// Selects this block as well, or no longer.
static void canvas_toggle( int item )
{
    Canvas *c = &g_canvas;
    if ( !c->many.count && c->sel_item >= 0 ) push( &c->many_arena, &c->many, c->sel_item );
    c->sel_item = c->sel_wire = c->sel_group = -1;
    int at = 0;
    while ( at < c->many.count && c->many[at] != item ) ++at;
    if ( at == c->many.count ) push( &c->many_arena, &c->many, item );
    else c->many[at] = c->many[--c->many.count];
    if ( c->many.count == 1 ) canvas_select( c->many[0] );
}
static void canvas_clear_selection() { canvas_select( -1 ); }
static void canvas_cool()
{
    Canvas *c = &g_canvas;
    c->hot_item = c->hot_port = c->hot_wire = c->hot_group = c->hot_slot = c->hot_state = -1;
    c->hot_value = c->hot_units = false;
    c->hot_end = { -1, 0, false };
}
static void canvas_reset()
{
    canvas_cool();
    canvas_clear_selection();
    g_canvas.built_for = nullptr;
    g_canvas.wire_kept = false;
    if ( g_canvas.press == Canvas::PRESS_NONE ) { g_canvas.press_item = g_canvas.press_group = -1; g_canvas.press_end = { -1, 0, false }; }    // numbers from the old drawing
}
// `side` keeps that many pixels free at the left and right, for names written outside.
static void canvas_frame_rect( Rect r, float max_zoom, bool jump, float side = 0 )
{
    Canvas *c = &g_canvas;
    if ( rect_w( c->view ) < 10 || rect_h( c->view ) < 10 ) return;
    float base = unit_px( 1 );
    float z = min_of( max_of( rect_w( c->view ) - 2 * side, 50.f ) / ( ( rect_w( r ) + 3 ) * base ), rect_h( c->view ) / ( ( rect_h( r ) + 3 ) * base ) );
    c->to = { rect_mid( r ), clamp_of( z, MIN_ZOOM, max_zoom ) };
    c->anchored = false;
    if ( jump ) c->cam = c->to;
}
static void canvas_show_item( const Doc *d, int item )
{
    Canvas *c = &g_canvas;
    canvas_select( item );
    c->to = { rect_mid( item_rect( d->items[item] ) ), clamp_of( c->cam.zoom, 0.8f, 1.6f ) };
    c->anchored = false;
}
static void canvas_show_group( const Doc *d, int group )
{
    canvas_select( -1, -1, group );
    if ( d->groups[group].w ) canvas_frame_rect( group_rect( d->groups[group] ), 1.5f, false );     // one with nothing in it is not drawn
}
