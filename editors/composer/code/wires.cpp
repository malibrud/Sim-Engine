#pragma once
// The shape of the wires: from the steps the layout gives to points, what wires of one net
// share, the dots where they part, and drawing the result solid or dashed.
#include "view.cpp"

static const float SAME = 1e-3f;            // grid units: closer than this is the same place

static void add_point( Arena *a, Array<V2> *pts, V2 p )
{
    if ( pts->count )
    {
        V2 q = ( *pts )[pts->count - 1];
        if ( manhattan( q, p ) < SAME ) return;
        // Extend a straight run instead of adding to it, so corners are real corners.
        if ( pts->count > 1 )
        {
            V2 o = ( *pts )[pts->count - 2];
            bool flat = fabsf( o.y - q.y ) < SAME && fabsf( q.y - p.y ) < SAME && ( q.x - o.x ) * ( p.x - q.x ) > 0;
            bool tall = fabsf( o.x - q.x ) < SAME && fabsf( q.x - p.x ) < SAME && ( q.y - o.y ) * ( p.y - q.y ) > 0;
            if ( flat || tall ) { ( *pts )[pts->count - 1] = p; return; }
        }
    }
    push( a, pts, p );
}
static void build_points( Arena *a, const Array<Step>& steps, bool curved, WirePath *p )
{
    Array<V2> *pts = &p->whole.pts;
    for ( int k = 0; k < steps.count; ++k )
    {
        Step s = steps[k];
        if ( curved && k + 1 < steps.count && steps[k + 1].g0 == s.g0 )
        {
            // Two steps in one gap keep square corners apart. A curve needs only one.
            Step n = steps[++k];
            s.y1 = n.y1;
            s.x1 = n.x1;
        }
        bool turn = ( s.xt - s.x0 ) * ( s.x1 - s.xt ) < 0;
        add_point( a, pts, { s.x0, s.y0 } );
        if ( s.y0 != s.y1 && ( !curved || turn ) )
        {
            add_point( a, pts, { s.xt, s.y0 } );
            add_point( a, pts, { s.xt, s.y1 } );
        }
        else if ( s.y0 != s.y1 )
        {
            bool back = s.x1 < s.x0;
            float from = back ? s.g1 : s.g0, to = back ? s.g0 : s.g1;
            for ( int i = 0; i <= 16; ++i )
            {
                float t = i / 16.f, e = t * t * ( 3 - 2 * t );
                add_point( a, pts, { from + ( to - from ) * t, s.y0 + ( s.y1 - s.y0 ) * e } );
            }
        }
        add_point( a, pts, { s.x1, s.y1 } );
    }
    for ( int i = 0; i < pts->count; ++i )
    {
        V2 q = ( *pts )[i];
        p->box = i ? Rect{ min_of( p->box.x0, q.x ), min_of( p->box.y0, q.y ), max_of( p->box.x1, q.x ), max_of( p->box.y1, q.y ) } : Rect{ q.x, q.y, q.x, q.y };
    }
}

// Where a wire stops running along another: at `at`, which is past `points` of its own points.
struct Parting { int points; V2 at; };
// Two wires that leave the same port. Drawing a shared stretch twice would double its soft
// edges and make it look heavier than the rest.
static Parting parting_of( const Array<V2>& mine, const Array<V2>& other )
{
    int k = 0;
    while ( k < mine.count && k < other.count && manhattan( mine[k], other[k] ) < SAME ) ++k;
    if ( !k || k == mine.count || k == other.count ) return { k, k ? mine[k - 1] : V2{} };
    V2 a = mine[k] - mine[k - 1], b = other[k] - mine[k - 1];
    if ( fabsf( a.x * b.y - a.y * b.x ) > SAME || a.x * b.x + a.y * b.y <= 0 ) return { k, mine[k - 1] };
    // They go on in one line for a while.
    float la = sqrtf( a.x * a.x + a.y * a.y ), lb = sqrtf( b.x * b.x + b.y * b.y );
    return { k, mine[k - 1] + a * ( min_of( la, lb ) / la ) };
}
static bool parts_later( const Array<V2>& pts, Parting a, Parting b )
{
    if ( a.points != b.points || !a.points ) return a.points > b.points;
    return a.points < pts.count && manhattan( pts[a.points], a.at ) < manhattan( pts[a.points], b.at );
}
// The wire from `from` on.
static PathPart rest_of( Arena *a, const Array<V2>& pts, Parting from )
{
    PathPart out = {};
    for ( int i = 1; i < from.points; ++i ) out.from += manhattan( pts[i], pts[i - 1] );
    if ( from.points ) out.from += manhattan( from.at, pts[from.points - 1] );
    push( a, &out.pts, from.at );
    for ( int i = max_of( from.points, 1 ); i < pts.count; ++i ) push( a, &out.pts, pts[i] );
    return out;
}

// The wires of each net, as lists through `next`. Both count from one, so that zero ends a list.
struct NetWires { int *first, *next; };

// What each wire draws itself: what is left after the wires of its net that came before it.
static void split_shared( Arena *a, const Doc *d, WirePath *paths, NetWires nets )
{
    for ( int w = 0; w < d->wires.count; ++w )
    {
        WirePath *p = &paths[w];
        const Array<V2>& pts = p->whole.pts;
        const Wire& x = d->wires[w];
        Parting any = { 0, pts.count ? pts[0] : V2{} }, solid = any;
        for ( int o = nets.first[x.net]; o; o = nets.next[o - 1] )
        {
            Parting at = parting_of( pts, paths[o - 1].whole.pts );
            if ( parts_later( pts, at, any ) ) any = at;
            if ( x.sets && !d->wires[o - 1].sets && parts_later( pts, at, solid ) ) solid = at;
        }
        if ( any.points < pts.count ) p->own = rest_of( a, pts, any );
        if ( x.sets && pts.count )
        {
            for ( int i = 0; i < solid.points; ++i ) push( a, &p->trunk.pts, pts[i] );
            if ( solid.points ) push( a, &p->trunk.pts, solid.at );
            p->tail = rest_of( a, pts, solid );
        }
        nets.next[w] = nets.first[x.net];
        nets.first[x.net] = w + 1;
    }
}

// Where a wire passes through the edge of a rectangle. Returns how many times it does.
static int edge_crossings( const Array<V2>& pts, Rect r, V2 *at )
{
    int n = 0;
    for ( int i = 1; i < pts.count; ++i )
    {
        V2 a = pts[i - 1], b = pts[i];
        for ( int side = 0; side < 4; ++side )
        {
            bool tall = side < 2;               // the left and right edges
            float e = side == 0 ? r.x0 : side == 1 ? r.x1 : side == 2 ? r.y0 : r.y1;
            float p = tall ? a.x : a.y, q = tall ? b.x : b.y;
            if ( ( p < e ) == ( q < e ) ) continue;
            float t = ( e - p ) / ( q - p ), o = tall ? a.y + ( b.y - a.y ) * t : a.x + ( b.x - a.x ) * t;
            if ( o < ( tall ? r.y0 : r.x0 ) || o > ( tall ? r.y1 : r.x1 ) ) continue;
            *at = tall ? V2{ e, o } : V2{ o, e };
            ++n;
        }
    }
    return n;
}
static bool in_group( const Doc *d, int item, int group )
{
    for ( int g = d->items[item].group; g >= 0; g = d->groups[g].parent ) if ( g == group ) return true;
    return false;
}

// Whether lines of a net leave the point at step `t`'s turn and height `y` in three directions or more.
static bool branches_at( const Array<Step>& net, const Step& t, float y )
{
    bool up = false, down = false, left = false, right = false;
    for ( int j = 0; j < net.count; ++j )
    {
        const Step& o = net[j];
        bool bent = o.y0 != o.y1;
        bool here = bent && o.xt == t.xt;
        up   |= here && min_of( o.y0, o.y1 ) < y && max_of( o.y0, o.y1 ) >= y;
        down |= here && max_of( o.y0, o.y1 ) > y && min_of( o.y0, o.y1 ) <= y;
        auto run = [&]( float a, float b, float at )
        {
            if ( at != y || max_of( a, b ) < t.xt - 0.01f || min_of( a, b ) > t.xt + 0.01f ) return;
            left  |= min_of( a, b ) < t.xt - 0.01f;
            right |= max_of( a, b ) > t.xt + 0.01f;
        };
        run( o.x0, o.xt, o.y0 );
        run( o.xt, o.x1, o.y1 );
    }
    return up + down + left + right >= 3;
}
// A dot where a wire parts from itself, without which a fan-out reads as a crossing, and one
// where it goes through the edge of a group.
static void add_dots( Canvas *c, const Doc *d, int net, NetWires nets )
{
    if ( !nets.first[net] ) return;
    bool setting = d->items[d->wires[nets.first[net] - 1].src].kind == ITEM_SETTING;
    int from = c->dots.count;
    auto add = [&]( V2 at, int group )
    {
        for ( int i = from; i < c->dots.count; ++i ) if ( c->dots[i].group == group && manhattan( c->dots[i].at, at ) < SAME ) return;
        push( &c->arena, &c->dots, Dot{ at, net, group, setting } );
    };
    Array<Step> steps = {};
    for ( int w = nets.first[net]; w; w = nets.next[w - 1] )
        for ( int k = 0; k < d->wires[w - 1].steps.count; ++k ) push( ui_arena(), &steps, d->wires[w - 1].steps[k] );
    for ( int i = 0; i < steps.count && c->wire_style != WIRE_CURVED; ++i )
    {
        const Step& t = steps[i];
        if ( t.y0 == t.y1 ) continue;
        for ( float y : { t.y0, t.y1 } ) if ( branches_at( steps, t, y ) ) add( { t.xt, y }, -1 );
    }
    for ( int w = nets.first[net]; w; w = nets.next[w - 1] )
        for ( int g = 0; g < d->groups.count; ++g )
        {
            const Wire& x = d->wires[w - 1];
            V2 at = {};
            if ( in_group( d, x.src, g ) != in_group( d, x.dst, g ) && edge_crossings( c->paths[w - 1].whole.pts, group_rect( d->groups[g] ), &at ) ) add( at, g );
        }
}
// A rounded corner would leave the line before it got to the branch, and the dot would float
// beside it. Corners on a branch stay square.
static void mark_square( Canvas *c, PathPart *part, int dots_from )
{
    for ( int i = 0; i < part->pts.count; ++i )
    {
        bool square = false;
        for ( int k = dots_from; k < c->dots.count && !square; ++k )
            square = c->dots[k].group < 0 && manhattan( c->dots[k].at, part->pts[i] ) < SAME;
        push( &c->arena, &part->square, square );
    }
}

static void canvas_build( const Doc *d )
{
    Canvas *c = &g_canvas;
    if ( c->built_for == d && c->built_style == c->wire_style && c->built_drawn == d->drawn ) return;
    c->built_for = d;
    c->built_drawn = d->drawn;
    c->built_style = c->wire_style;
    arena_reset( &c->arena );
    c->dots  = {};
    c->paths = push_array<WirePath>( &c->arena, d->wires.count );
    NetWires nets = { push_array<int>( &c->arena, d->net_count ), push_array<int>( &c->arena, d->wires.count ) };
    for ( int w = 0; w < d->wires.count; ++w ) build_points( &c->arena, d->wires[w].steps, c->wire_style == WIRE_CURVED, &c->paths[w] );
    split_shared( &c->arena, d, c->paths, nets );
    for ( int n = 0; n < d->net_count; ++n )
    {
        int from = c->dots.count;
        add_dots( c, d, n, nets );
        for ( int w = nets.first[n]; w; w = nets.next[w - 1] )
        {
            WirePath *p = &c->paths[w - 1];
            for ( PathPart *part : { &p->whole, &p->own, &p->trunk, &p->tail } ) mark_square( c, part, from );
        }
    }
}

// ─── Drawing ─────────────────────────────────────────────────────────────────

// Lays a line down piece by piece. Dashes are counted from the wire's own beginning, so two
// wires that share a stretch agree on where they fall.
struct WirePen
{
    float width;
    Color color;
    bool  dashed;
    float period;
    double along;           // pixels from the wire's beginning to `corner`
    V2    corner;

    void line( V2 a, V2 b ) const
    {
        if ( !dashed ) { d_line( a, b, width, color ); return; }
        V2 d = b - a;
        float l = sqrtf( d.x * d.x + d.y * d.y ), on = period * 0.55f;
        if ( l < 0.01f || !rect_touch( rect_grow( rect_of( a, b ), width + 1 ), g_canvas.view ) ) return;
        double s = along + manhattan( a, corner );
        for ( float t = (float)( floor( s / period ) * period - s ); t < l; t += period )
        {
            float t0 = max_of( t, 0.f ), t1 = min_of( t + on, l );
            if ( t1 > t0 ) d_line( a + d * ( t0 / l ), a + d * ( t1 / l ), width, color );
        }
    }
    void turn( V2 at ) { along += manhattan( at, corner ); corner = at; }
};
static void draw_wire( const PathPart& path, float width, Color color, bool dashed = false )
{
    const Array<V2>& pts = path.pts;
    if ( pts.count < 2 ) return;
    Canvas *c = &g_canvas;
    float u = unit_px( c->cam.zoom );
    float r = c->wire_style == WIRE_ROUNDED ? T().wire_radius * g_ui.scale * min_of( c->cam.zoom, 1.5f ) : 0;
    V2 prev = to_screen( pts[0] );
    WirePen pen = { width, color, dashed, clamp_of( u * 0.5f, 5 * g_ui.scale, 14 * g_ui.scale ), path.from * (double)u, prev };
    for ( int i = 1; i < pts.count; ++i )
    {
        V2 at = to_screen( pts[i] );
        if ( r < 1.5f || i + 1 == pts.count || path.square[i] ) { pen.line( prev, at ); pen.turn( at ); prev = at; continue; }
        V2 a = pts[i - 1], b = pts[i], n = pts[i + 1];
        float la = manhattan( a, b ) * u, lb = manhattan( b, n ) * u;
        float k = min_of( r, min_of( la, lb ) * 0.5f );
        V2 da = { ( b.x - a.x ) * u / la, ( b.y - a.y ) * u / la }, db = { ( n.x - b.x ) * u / lb, ( n.y - b.y ) * u / lb };
        V2 from = at - da * k, to = at + db * k;
        pen.line( prev, from );
        prev = from;
        for ( int s = 1, parts = k > 10 ? 8 : 5; s <= parts; ++s )
        {
            float t = (float)s / parts, m = 1 - t;
            V2 v = from * ( m * m ) + at * ( 2 * m * t ) + to * ( t * t );
            if ( s == parts / 2 + 1 ) pen.turn( at );
            pen.line( prev, v );
            prev = v;
        }
    }
}

static float dist_to_seg( V2 p, V2 a, V2 b )
{
    V2 d = b - a;
    float l = d.x * d.x + d.y * d.y;
    float t = l > 0 ? clamp_of( ( ( p.x - a.x ) * d.x + ( p.y - a.y ) * d.y ) / l, 0.f, 1.f ) : 0;
    V2 q = a + d * t - p;
    return sqrtf( q.x * q.x + q.y * q.y );
}
static float dist_to_wire( V2 p, const WirePath& path )
{
    float best = 1e9f;
    for ( int i = 1; i < path.whole.pts.count; ++i ) best = min_of( best, dist_to_seg( p, path.whole.pts[i - 1], path.whole.pts[i] ) );
    return best;
}
