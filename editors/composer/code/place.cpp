#pragma once
// The drawing when the author has placed the blocks: a `layout` section, or a drag. Blocks stay
// where they were put. This works out what follows from that: a place for any block without
// one, the boxes of the groups, the composite's edge with its ports and settings, and a path
// for every wire. It runs again each time a dragged block reaches another square, so it has to
// be quick, and what it draws depends on the positions alone, never on how they came about.
#include "layout.cpp"
#include "os.h"

namespace follow
{
using namespace layout;

static Rect item_box( const Item& i ) { return { i.x, i.y, i.x + i.w, i.y + i.h }; }
static Rect rect_join( Rect a, Rect b ) { return { min_of( a.x0, b.x0 ), min_of( a.y0, b.y0 ), max_of( a.x1, b.x1 ), max_of( a.y1, b.y1 ) }; }
static const Rect NOWHERE = { 1e9f, 1e9f, -1e9f, -1e9f };

static V2 source_of( const Doc *d, const Wire& w ) { const Item& s = d->items[w.src]; return { s.x + s.w, s.y + item_port_y( &s, w.src_port, true ) }; }
static V2 target_of( const Doc *d, const Wire& w ) { const Item& t = d->items[w.dst]; return { t.x, t.y + item_port_y( &t, wire_port( w ), false ) }; }

// ─── Blocks nobody placed ────────────────────────────────────────────────────

// One written by hand since the last drag. It goes beside something it is wired to, or below
// everything, in the first free spot downwards.
static void find_place( Doc *d, Item *it, int index )
{
    V2 at = { 0, 0 };
    bool any = false;
    float bottom = -1e9f;
    for ( int i = 0; i < d->items.count; ++i )
    {
        const Item& o = d->items[i];
        if ( o.kind != ITEM_BLOCK || !o.placed ) continue;
        if ( !any || o.x < at.x ) at.x = o.x;
        bottom = max_of( bottom, o.y + o.h );
        any = true;
    }
    at.y = any ? bottom + 2 : 0;
    for ( int w = 0, found = 0; w < d->wires.count && !found; ++w )
    {
        const Wire& x = d->wires[w];
        const Item &s = d->items[x.src], &t = d->items[x.dst];
        found = 1;
        if ( x.dst == index && s.kind == ITEM_BLOCK && s.placed )      at = { s.x + s.w + 4, s.y };
        else if ( x.src == index && t.kind == ITEM_BLOCK && t.placed ) at = { t.x - it->w - 4, t.y };
        else found = 0;
    }
    it->x = floorf( at.x );
    it->y = floorf( at.y );
    for ( bool clash = true; clash; )
    {
        clash = false;
        for ( int i = 0; i < d->items.count && !clash; ++i )
        {
            const Item& o = d->items[i];
            if ( i == index || o.kind != ITEM_BLOCK || !o.placed || !rect_touch( rect_grow( item_box( *it ), 1 ), item_box( o ) ) ) continue;
            it->y = o.y + o.h + 1;
            clash = true;
        }
    }
    it->placed = true;
}

// ─── What follows from the blocks ────────────────────────────────────────────

// A constant sits just left of the port it feeds.
static void place_values( Doc *d )
{
    for ( int w = 0; w < d->wires.count; ++w )
    {
        Item *v = &d->items[d->wires[w].src];
        if ( v->kind != ITEM_VALUE ) continue;
        V2 to = target_of( d, d->wires[w] );
        v->y = floorf( to.y );
        for ( float gap = 2; gap >= 1; --gap )
        {
            v->x = to.x - gap - v->w;
            bool clash = false;
            for ( int i = 0; i < d->items.count && !clash; ++i ) clash = d->items[i].kind == ITEM_BLOCK && rect_touch( item_box( *v ), item_box( d->items[i] ) );
            if ( !clash ) break;
        }
    }
}

static void box_groups( Doc *d )
{
    Rect *box = push_array<Rect>( &d->routes, d->groups.count );
    for ( int g = 0; g < d->groups.count; ++g ) box[g] = NOWHERE;
    for ( int i = 0; i < d->items.count; ++i ) if ( d->items[i].group >= 0 ) box[d->items[i].group] = rect_join( box[d->items[i].group], item_box( d->items[i] ) );
    for ( int g = d->groups.count - 1; g >= 0; --g )        // a group comes after the one it is in
    {
        Group *G = &d->groups[g];
        // Not while a block is dragged out of it, or there would be no way out.
        if ( d->held && d->held[g] ) { if ( G->w && G->parent >= 0 ) box[G->parent] = rect_join( box[G->parent], { G->x, G->y, G->x + G->w, G->y + G->h } ); continue; }
        if ( box[g].x1 < box[g].x0 ) { G->x = G->y = G->w = G->h = 0; continue; }       // nothing in it: not drawn
        Rect r = { box[g].x0 - 2, box[g].y0 - GROUP_TOP, box[g].x1 + 2, box[g].y1 + GROUP_BOTTOM };
        G->x = r.x0; G->y = r.y0; G->w = rect_w( r ); G->h = rect_h( r );
        if ( G->parent >= 0 ) box[G->parent] = rect_join( box[G->parent], r );
    }
}

// Down one side of the composite: the names in the order of what they are wired to, the settings
// above the inputs.
struct Row { int item, band; float want; bool pulled; };
static void stack_side( Doc *d, bool left )
{
    Array<Row> rows = {};
    for ( int i = 0; i < d->items.count; ++i )
    {
        const Item& it = d->items[i];
        if ( left ? it.kind != ITEM_INPUT && it.kind != ITEM_SETTING : it.kind != ITEM_OUTPUT ) continue;
        Row r = { i, it.kind != ITEM_SETTING ? 0 : it.out[0].wires ? WIRED : LOOSE, 0, false };
        float sum = 0, near_ = 1e9f;
        int n = 0;
        for ( int pass = 0; pass < 2; ++pass )
            for ( int w = 0; w < d->wires.count; ++w )
            {
                const Wire& x = d->wires[w];
                if ( ( left ? x.src : x.dst ) != i ) continue;
                int other = left ? x.dst : x.src;
                if ( d->items[other].kind != ITEM_BLOCK ) continue;     // that one has no place yet either
                float y = ( left ? target_of( d, x ) : source_of( d, x ) ).y - 0.5f;
                if ( !pass ) { sum += y; ++n; }
                // Level with one of them, so that one wire at least is straight.
                else if ( fabsf( y - sum / n ) < fabsf( near_ - sum / n ) ) near_ = y;
            }
        if ( n ) { r.want = near_; r.pulled = true; }
        push( &d->routes, &rows, r );
    }
    if ( !rows.count ) return;
    for ( int i = 1; i < rows.count; ++i )
        for ( int j = i; j > 0 && ( rows[j].band != rows[j - 1].band ? rows[j].band < rows[j - 1].band : rows[j].want < rows[j - 1].want ); --j ) swap_of( rows[j], rows[j - 1] );
    Array<layout::EdgeRow> at = {};
    for ( int i = 0; i < rows.count; ++i ) push( &d->routes, &at, layout::EdgeRow{ rows[i].want, rows[i].band < 0, rows[i].pulled } );
    layout::bunch_edge( &d->routes, at );
    for ( int i = 0; i < rows.count; ++i ) d->items[rows[i].item].y = at[i].y;
}

static Rect blocks_bounds( const Doc *d )
{
    Rect all = NOWHERE;
    for ( int i = 0; i < d->items.count; ++i ) if ( d->items[i].kind == ITEM_BLOCK || d->items[i].kind == ITEM_VALUE ) all = rect_join( all, item_box( d->items[i] ) );
    for ( int g = 0; g < d->groups.count; ++g ) if ( d->groups[g].w ) { const Group& G = d->groups[g]; all = rect_join( all, { G.x, G.y, G.x + G.w, G.y + G.h } ); }
    return all.x1 < all.x0 ? Rect{ -9, -4, 9, 4 } : all;         // with none yet, room for the first
}
static void place_edge( Doc *d )
{
    Rect all = blocks_bounds( d );
    int left = 0, right = 0;
    for ( int i = 0; i < d->items.count; ++i )
    {
        const Item& it = d->items[i];
        if ( it.kind == ITEM_OUTPUT ) ++right;
        else if ( it.kind == ITEM_INPUT || it.kind == ITEM_SETTING ) left += it.out[0].wires > 0;
    }
    // Room for each of them to turn on a track of its own.
    d->frame.x0 = floorf( all.x0 ) - 3 - ceilf( min_of( left, 16 ) * TRACK );
    d->frame.x1 = ceilf( all.x1 ) + 3 + ceilf( min_of( right, 16 ) * TRACK );
    stack_side( d, true );
    stack_side( d, false );
    for ( int i = 0; i < d->items.count; ++i )
    {
        Item *it = &d->items[i];
        if ( it->kind == ITEM_INPUT || it->kind == ITEM_SETTING ) it->x = d->frame.x0 - it->w;
        if ( it->kind == ITEM_OUTPUT ) it->x = d->frame.x1;
        all = rect_join( all, { all.x0, it->y, all.x1, it->y + it->h } );
    }
    d->frame.y0 = all.y0;
    d->frame.y1 = all.y1;
}

// ─── Wires ───────────────────────────────────────────────────────────────────
// Each wire is a cheapest path over a grid of half squares, which is how far apart parallel
// wires run. A path pays for its length, for each corner, and for each other wire it crosses.
// Lines already drawn are walls to anything that would run along them, so two signals never
// share a stretch. The wires of one signal grow a tree: each starts anywhere on what is there.
// A wire stays out of the groups it has no end in, however long the way around: inside one it
// would read as part of it. And it keeps off the titles of the groups it does go into.

enum { COST_STEP = 2, COST_BEND = 11, COST_CROSS = 9, COST_HUG = 3, COST_BORDER = 40, COST_UNDER = 30, COST_STRANGER = 4000, COST_TITLE = 200, COST_BY_TITLE = 40 };
enum CellFlag : u8 { CELL_WALL = 1, CELL_HUG_FLAT = 2, CELL_HUG_TALL = 4, CELL_EDGE = 8, CELL_VALUE = 16, CELL_TITLE = 32, CELL_BY_TITLE = 64 };
enum { FLAT, TALL };                    // which way a path runs through a cell
const int NO_NET = -1;

// Where a group's title is at 100%. Zoomed out it is drawn larger than the rest, up to about
// twice as wide, so wires would rather not pass there either.
static Rect title_box( const Group& g, float scale = 1 )
{
    float w = text_width( FONT_BOLD, layout::GROUP_SIZE, g.label ) * scale;
    return { g.x + 0.5f, g.y + 0.5f, min_of( g.x + 1 + w, g.x + g.w - 0.5f ), g.y + 1.5f };
}

struct Router
{
    Doc   *d;
    Arena  a;
    int    x0, y0, w, h;                // the grid, in half squares
    u8    *flags;
    short *group;                       // the innermost group a cell is in, or -1
    int   *line[2];                     // whose line runs through a cell, flat and tall
    int   *parent;                      // toward the source, for cells of the net being drawn
    int   *index;                       // and where in the tree they are: after their parent
    int   *tree;                        // the net those belong to
    bool  *home;                        // by group: whether the wire being drawn has an end in it
    // The search. A state is a cell and a direction; `seen` says which search its entry is from.
    int   *cost, *from;
    u32   *seen, search;
    struct Open { int state, next; };
    Array<Open> open;
    Array<int> bucket;                  // by estimated total: the head of a list through `open`

    int cell( V2 p ) const { return ( (int)floorf( p.y * 2 + 0.25f ) - y0 ) * w + (int)floorf( p.x * 2 + 0.25f ) - x0; }
    V2  at( int c ) const  { return { ( c % w + x0 ) * 0.5f, ( c / w + y0 ) * 0.5f }; }
};

template<typename F> static void each_cell( Router *R, Rect r, F fn )
{
    int x0 = max_of( (int)ceilf( r.x0 * 2 ) - R->x0, 0 ), x1 = min_of( (int)floorf( r.x1 * 2 ) - R->x0, R->w - 1 );
    int y0 = max_of( (int)ceilf( r.y0 * 2 ) - R->y0, 0 ), y1 = min_of( (int)floorf( r.y1 * 2 ) - R->y0, R->h - 1 );
    for ( int y = y0; y <= y1; ++y ) for ( int x = x0; x <= x1; ++x ) fn( y * R->w + x );
}

static bool router_open( Router *R, Doc *d )
{
    // Room above and below for wires that go around.
    float room = 3 + ceilf( min_of( d->net_count, 24 ) * TRACK );
    R->d  = d;
    R->x0 = (int)( d->frame.x0 * 2 );
    R->y0 = (int)( ( d->frame.y0 - room ) * 2 );
    R->w  = (int)( d->frame.x1 * 2 ) - R->x0 + 1;
    R->h  = (int)( ( d->frame.y1 + room ) * 2 ) - R->y0 + 1;
    if ( (i64)R->w * R->h > 6000000 ) return false;         // a block a mile away: straight lines will do
    int n = R->w * R->h;
    R->flags = push_array<u8>( &R->a, n );
    R->group = push_array<short>( &R->a, n );
    R->tree = push_array<int>( &R->a, n );
    R->parent = push_array<int>( &R->a, n );
    R->index = push_array<int>( &R->a, n );
    R->home = push_array<bool>( &R->a, d->groups.count );
    for ( int k = 0; k < 2; ++k ) { R->line[k] = push_array<int>( &R->a, n ); memset( R->line[k], 0xff, sizeof( int ) * n ); }
    memset( R->group, 0xff, sizeof( short ) * n );
    memset( R->tree, 0xff, sizeof( int ) * n );
    R->cost = push_array<int>( &R->a, n * 2 );
    R->from = push_array<int>( &R->a, n * 2 );
    R->seen = push_array<u32>( &R->a, n * 2 );
    for ( int g = 0; g < d->groups.count; ++g )             // a group comes before those inside it
    {
        const Group& G = d->groups[g];
        if ( !G.w ) continue;
        Rect r = { G.x, G.y, G.x + G.w, G.y + G.h };
        each_cell( R, r, [&]( int c ) { R->group[c] = (short)g; } );
        for ( Rect side : { Rect{ r.x0, r.y0, r.x0, r.y1 }, Rect{ r.x1, r.y0, r.x1, r.y1 }, Rect{ r.x0, r.y0, r.x1, r.y0 }, Rect{ r.x0, r.y1, r.x1, r.y1 } } )
            each_cell( R, side, [&]( int c ) { R->flags[c] |= CELL_EDGE; } );
        if ( !G.label.n ) continue;
        each_cell( R, title_box( G, 2 ), [&]( int c ) { R->flags[c] |= CELL_BY_TITLE; } );
        each_cell( R, title_box( G ), [&]( int c ) { R->flags[c] |= CELL_TITLE; } );
    }
    for ( int i = 0; i < d->items.count; ++i )
    {
        Rect r = item_box( d->items[i] );
        each_cell( R, { r.x0 - 0.5f, r.y0, r.x1 + 0.5f, r.y1 }, [&]( int c ) { R->flags[c] |= CELL_HUG_TALL; } );
        each_cell( R, { r.x0, r.y0 - 0.5f, r.x1, r.y1 + 0.5f }, [&]( int c ) { R->flags[c] |= CELL_HUG_FLAT; } );
    }
    // A constant is drawn over whatever passes, and in a narrow gap there may be no way but
    // behind it. Everything else is a wall.
    for ( int i = 0; i < d->items.count; ++i ) each_cell( R, item_box( d->items[i] ), [&]( int c ) { R->flags[c] |= d->items[i].kind == ITEM_VALUE ? CELL_VALUE : CELL_WALL; } );
    for ( float x : { d->frame.x0, d->frame.x1 } ) each_cell( R, { x, -1e6f, x, 1e6f }, [&]( int c ) { R->flags[c] |= CELL_WALL; } );
    // The way in to every port is kept for its own wire. Others may cross it, not turn on it.
    for ( int w = 0; w < d->wires.count; ++w )
    {
        int s = R->cell( source_of( d, d->wires[w] ) ) + 1, t = R->cell( target_of( d, d->wires[w] ) ) - 1;
        for ( int c : { s, t } ) if ( R->line[FLAT][c] == NO_NET ) R->line[FLAT][c] = d->wires[w].net;
    }
    return true;
}

static void open_push( Router *R, int state, int cost, int from, int guess )
{
    if ( R->seen[state] == R->search && R->cost[state] <= cost ) return;
    R->seen[state] = R->search;
    R->cost[state] = cost;
    R->from[state] = from;
    int f = cost + guess;
    while ( R->bucket.count <= f ) push( &R->a, &R->bucket, -1 );
    push( &R->a, &R->open, Router::Open{ state, R->bucket[f] } );
    R->bucket[f] = R->open.count - 1;
}

// The groups a wire may be in: around its two items, and any that lie over its two ends.
static void find_home( Router *R, const Wire& w, int from, int to )
{
    const Doc *d = R->d;
    for ( int g = 0; g < d->groups.count; ++g ) R->home[g] = false;
    for ( int in : { d->items[w.src].group, d->items[w.dst].group, (int)R->group[from], (int)R->group[to] } )
        for ( int g = in; g >= 0; g = d->groups[g].parent ) R->home[g] = true;
}

// Joins the cell `to` to the tree of `net`, which already holds the source. False: no way there.
static bool grow_tree( Router *R, int net, Array<int> *tree, int source, int to )
{
    const int gx = to % R->w, gy = to / R->w, step[2][2] = { { 1, -1 }, { R->w, -R->w } };
    auto guess = [&]( int c, int way )
    {
        int dx = gx - c % R->w, dy = gy - c / R->w;
        int bends = way == TALL ? ( dx > 0 ? 1 : 3 ) : dy || dx < 0 ? 2 : 0;
        return ( abs( dx ) + abs( dy ) ) * COST_STEP + bends * COST_BEND;
    };
    // Two settings in one expression set the same thing, so their lines meet in front of it.
    const int meet = R->line[FLAT][to - 1] != net ? to - 1 : -1;
    ++R->search;
    R->open.count = 0;
    for ( int i = 0; i < R->bucket.count; ++i ) R->bucket[i] = -1;
    // What is there of the tree may go through a group that is home to an earlier wire and not to
    // this one. From there on it is no place to branch off, unless nothing else will do.
    auto stranger = [&]( int c ) { return R->group[c] >= 0 && !R->home[R->group[c]]; };
    bool *through = push_array<bool>( &R->a, tree->count );
    for ( int i = 0; i < tree->count; ++i )
    {
        int c = ( *tree )[i];
        R->index[c] = i;
        through[i] = stranger( c ) || ( c != source && through[R->index[R->parent[c]]] );
        if ( c == source ) { open_push( R, c * 2 + FLAT, 0, -1, guess( c, FLAT ) ); continue; }
        if ( R->flags[c] & CELL_WALL ) continue;            // another port the tree ends at
        for ( int way = 0; way < 2; ++way ) open_push( R, c * 2 + way, through[i] ? COST_STRANGER : 0, -1, guess( c, way ) );
    }
    for ( int f = 0; f < R->bucket.count; )
    {
        int e = R->bucket[f];
        if ( e < 0 ) { ++f; continue; }
        R->bucket[f] = R->open[e].next;
        int state = R->open[e].state, c = state >> 1, way = state & 1, cost = R->cost[state];
        if ( cost + guess( c, way ) < f ) continue;         // a cheaper way here was found since
        if ( c == to )
        {
            // Back to the tree, noting which way the source is.
            int first = tree->count;
            for ( int s = state; R->from[s] >= 0; s = R->from[s] )
            {
                int k = s >> 1, p = R->from[s] >> 1;
                if ( R->tree[k] != net ) { R->tree[k] = net; R->parent[k] = p; push( &R->a, tree, k ); }
                R->line[s & 1][k] = net;
                R->line[s & 1][p] = net;
            }
            std::reverse( tree->v + first, tree->v + tree->count );
            return true;
        }
        for ( int next_way = 0; next_way < 2; ++next_way )
        {
            bool bend = next_way != way;
            // A corner touches the lines both ways, so nobody else's may be there.
            if ( bend && c != meet && ( ( R->line[FLAT][c] != NO_NET && R->line[FLAT][c] != net ) || ( R->line[TALL][c] != NO_NET && R->line[TALL][c] != net ) ) ) continue;
            for ( int k = 0; k < 2; ++k )
            {
                int n = c + step[next_way][k], x = c % R->w;
                if ( next_way == FLAT ? x + ( k ? -1 : 1 ) < 0 || x + ( k ? -1 : 1 ) >= R->w : n < 0 || n >= R->w * R->h ) continue;
                if ( R->flags[n] & CELL_WALL && n != to ) continue;
                if ( R->tree[n] == net && n != to ) continue;               // the search began there too
                if ( n == to && ( next_way != FLAT || k ) ) continue;        // a port is entered from its left
                int along = R->line[next_way][n], across = R->line[1 - next_way][n];
                if ( along != NO_NET && along != net && n != meet && c != meet ) continue;
                int add = COST_STEP + ( bend ? COST_BEND : 0 );
                if ( across != NO_NET && across != net ) add += COST_CROSS;
                if ( R->flags[n] & ( next_way == FLAT ? CELL_HUG_FLAT : CELL_HUG_TALL ) && n != to ) add += COST_HUG;
                if ( R->flags[n] & CELL_VALUE ) add += COST_UNDER;
                if ( R->flags[n] & ( CELL_TITLE | CELL_BY_TITLE ) ) add += R->flags[n] & CELL_TITLE ? COST_TITLE : COST_BY_TITLE;
                if ( R->flags[n] & R->flags[c] & CELL_EDGE ) add += COST_HUG;
                if ( R->group[n] != R->group[c] ) add += stranger( n ) ? COST_STRANGER : COST_BORDER;
                open_push( R, n * 2 + next_way, cost + add, state, guess( n, next_way ) );
            }
        }
    }
    return false;
}

// Corners to the steps the drawing works with: along, up or down, along.
static void add_steps( Arena *a, Wire *w, const Array<V2>& p )
{
    w->steps = {};
    if ( p.count < 4 ) { push( a, &w->steps, Step{ p[0].x, p[0].y, p[0].x, p[p.count - 1].x, p[p.count - 1].y, p[0].x, p[p.count - 1].x } ); return; }
    for ( int k = 1; k + 2 < p.count; k += 2 )
    {
        Step s;
        s.xt = p[k].x;
        s.y0 = p[k].y;
        s.y1 = p[k + 1].y;
        s.x0 = k == 1 ? p[0].x : ( p[k - 1].x + p[k].x ) * 0.5f;
        s.x1 = k + 3 == p.count ? p[k + 2].x : ( p[k + 1].x + p[k + 2].x ) * 0.5f;
        s.g0 = max_of( min_of( s.x0, s.x1 ), s.xt - 1.5f );
        s.g1 = min_of( max_of( s.x0, s.x1 ), s.xt + 1.5f );
        push( a, &w->steps, s );
    }
}

// Where there is no way through: past whatever is there. Blocks on top of each other do this.
static void straight( Doc *d, Wire *w )
{
    V2 a = source_of( d, *w ), b = target_of( d, *w );
    Array<V2> p = {};
    push( &d->routes, &p, a );
    if ( b.x >= a.x + 1 && a.y != b.y )
    {
        float x = floorf( a.x + b.x ) * 0.5f;
        push( &d->routes, &p, V2{ x, a.y } );
        push( &d->routes, &p, V2{ x, b.y } );
    }
    else if ( b.x < a.x + 1 )
    {
        float y = floorf( a.y + b.y ) * 0.5f;
        for ( V2 q : { V2{ a.x + 1, a.y }, V2{ a.x + 1, y }, V2{ b.x - 1, y }, V2{ b.x - 1, b.y } } ) push( &d->routes, &p, q );
    }
    push( &d->routes, &p, b );
    add_steps( &d->routes, w, p );
}

static void route_wires( Doc *d )
{
    for ( int w = 0; w < d->wires.count; ++w ) d->wires[w].steps = {};
    d->astray = 0;
    Router R = {};
    if ( !router_open( &R, d ) )
    {
        for ( int w = 0; w < d->wires.count; ++w ) straight( d, &d->wires[w] );
        arena_free( &R.a );
        return;
    }
    // Short ones first: they have the least choice. Within a signal the same, and lines to
    // settings last, so that they branch off a signal's line and not the other way about.
    struct Job { int wire, net; float length, net_length; };
    Array<Job> jobs = {};
    float *net_length = push_array<float>( &R.a, d->net_count );
    for ( int w = 0; w < d->wires.count; ++w )
    {
        const Wire& x = d->wires[w];
        V2 a = source_of( d, x ), b = target_of( d, x );
        float l = manhattan( a, b ) + ( b.x < a.x ? 20 : 0 ) + ( a.y == b.y ? 0 : 4 );
        net_length[x.net] = max_of( net_length[x.net], l );
        push( &R.a, &jobs, Job{ w, x.net, l + ( x.sets ? 1e6f : 0 ), 0 } );
    }
    for ( int i = 0; i < jobs.count; ++i ) jobs[i].net_length = net_length[jobs[i].net];
    std::sort( jobs.v, jobs.v + jobs.count, []( const Job& a, const Job& b )
    {
        if ( a.net != b.net ) return a.net_length != b.net_length ? a.net_length < b.net_length : a.net < b.net;
        return a.length != b.length ? a.length < b.length : a.wire < b.wire;
    } );
    float top = d->frame.y0, bottom = d->frame.y1;
    Array<int> tree = {};
    for ( int j = 0; j < jobs.count; ++j )
    {
        Wire *w = &d->wires[jobs[j].wire];
        int from = R.cell( source_of( d, *w ) ), to = R.cell( target_of( d, *w ) );
        if ( !j || jobs[j - 1].net != jobs[j].net )
        {
            tree = {};
            push( &R.a, &tree, from );
            R.tree[from] = w->net;
            R.parent[from] = -1;
        }
        find_home( &R, *w, from, to );
        if ( R.tree[to] != w->net && !grow_tree( &R, w->net, &tree, from, to ) ) { straight( d, w ); ++d->astray; continue; }
        Array<V2> back = {}, corners = {};
        for ( int c = to; c >= 0; c = R.parent[c] )
        {
            V2 p = R.at( c );
            if ( back.count > 1 )
            {
                V2 o = back[back.count - 2], q = back[back.count - 1];
                if ( ( o.x == q.x && q.x == p.x ) || ( o.y == q.y && q.y == p.y ) ) { back[back.count - 1] = p; continue; }
            }
            push( &R.a, &back, p );
        }
        for ( int i = back.count - 1; i >= 0; --i )
        {
            push( &R.a, &corners, back[i] );
            top = min_of( top, back[i].y );
            bottom = max_of( bottom, back[i].y );
        }
        add_steps( &d->routes, w, corners );
    }
    d->frame.y0 = floorf( top );
    d->frame.y1 = ceilf( bottom );
    arena_free( &R.a );
}

// ─── Overlaps ────────────────────────────────────────────────────────────────
// Allowed, since blocks are dragged across each other all the time, but a reader would take one
// for part of the other.

static bool group_has( const Doc *d, int g, int inner )     // or is it
{
    while ( inner >= 0 && inner != g ) inner = d->groups[inner].parent;
    return inner == g;
}
static bool boxes_clash( Rect a, Rect b ) { return rect_touch( rect_grow( a, -0.05f ), rect_grow( b, -0.05f ) ); }
static bool blocks_clash( const Doc *d, int i, int j )
{
    const Item &a = d->items[i], &b = d->items[j];
    return i != j && a.kind == ITEM_BLOCK && b.kind == ITEM_BLOCK && boxes_clash( item_box( a ), item_box( b ) );
}
static Rect box_of( const Group& g ) { return { g.x, g.y, g.x + g.w, g.y + g.h }; }
static bool groups_clash( const Doc *d, int g, int h )
{
    if ( d->held && d->held[g] != d->held[h] ) return false;
    return d->groups[g].w && d->groups[h].w && !group_has( d, g, h ) && !group_has( d, h, g ) && boxes_clash( box_of( d->groups[g] ), box_of( d->groups[h] ) );
}
static bool block_strays( const Doc *d, int i, int g )      // into a group it is not in
{
    const Item& it = d->items[i];
    // On its way out, the box will give way. And a group carried whole is in the one it is held over.
    if ( d->held && d->held[g] && ( group_has( d, g, it.from_group ) || ( it.group >= 0 && !d->held[it.group] ) ) ) return false;
    return it.kind == ITEM_BLOCK && d->groups[g].w && !group_has( d, g, it.group ) && boxes_clash( item_box( it ), box_of( d->groups[g] ) );
}
static void mark_overlaps( Doc *d )
{
    for ( int i = 0; i < d->items.count; ++i ) d->items[i].overlaps = false;
    for ( int g = 0; g < d->groups.count; ++g ) d->groups[g].overlaps = false;
    for ( int i = 0; i < d->items.count; ++i )
    {
        if ( d->items[i].kind != ITEM_BLOCK ) continue;
        for ( int j = i + 1; j < d->items.count; ++j ) if ( blocks_clash( d, i, j ) ) d->items[i].overlaps = d->items[j].overlaps = true;
        for ( int g = 0; g < d->groups.count; ++g ) if ( block_strays( d, i, g ) ) d->items[i].overlaps = true;
    }
    for ( int g = 0; g < d->groups.count; ++g )
        for ( int h = g + 1; h < d->groups.count; ++h ) if ( groups_clash( d, g, h ) ) d->groups[g].overlaps = d->groups[h].overlaps = true;
}
}  // namespace follow

// Everything but the blocks, from where the blocks are.
void doc_follow( Doc *d, bool quick )
{
    using namespace follow;
    double t0 = os_time();
    if ( !quick ) arena_reset( &d->routes );
    const Rect frame = d->frame;
    for ( int i = 0; i < d->items.count; ++i )
    {
        Item *it = &d->items[i];
        if ( it->kind == ITEM_BLOCK && !it->placed ) find_place( d, it, i );
    }
    place_values( d );
    box_groups( d );
    place_edge( d );
    if ( quick )
    {
        for ( int w = 0; w < d->wires.count; ++w )
        {
            const Array<Step>& s = d->wires[w].steps;
            V2 a = source_of( d, d->wires[w] ), b = target_of( d, d->wires[w] );
            if ( !s.count || s[0].x0 != a.x || s[0].y0 != a.y || s[s.count - 1].x1 != b.x || s[s.count - 1].y1 != b.y ) straight( d, &d->wires[w] );
        }
    }
    else route_wires( d );
    d->frame.y0 -= layout::GROUP_TOP;
    d->frame.y1 += layout::GROUP_BOTTOM;
    if ( quick ) { d->frame.y0 = min_of( d->frame.y0, frame.y0 ); d->frame.y1 = max_of( d->frame.y1, frame.y1 ); }
    d->bounds = d->frame;
    for ( int i = 0; i < d->items.count; ++i ) { Rect r = follow::item_box( d->items[i] ); d->bounds.x0 = min_of( d->bounds.x0, r.x0 ); d->bounds.x1 = max_of( d->bounds.x1, r.x1 ); }
    layout::room_for_heads( d );
    mark_overlaps( d );
    d->placed = true;
    ++d->drawn;
    if ( !quick ) d->layout_ms = ( os_time() - t0 ) * 1000;
}

void doc_layout( Doc *d )
{
    if ( d->leaf ) { doc_layout_leaf( d ); return; }
    bool placed = false, inside = false;
    for ( int i = 0; i < d->items.count; ++i )
    {
        placed |= d->items[i].placed;
        inside |= d->items[i].kind == ITEM_BLOCK || d->items[i].kind == ITEM_VALUE;
    }
    placed |= !inside;                      // nothing to arrange
    if ( !placed || !d->composite ) { doc_layout_auto( d ); return; }
    for ( int i = 0; i < d->items.count; ++i ) layout::item_size( &d->items[i] );
    doc_follow( d );
}
