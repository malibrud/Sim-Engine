#pragma once
// A wire in the hand: one being drawn from a port, or one taken off the input it was on. What
// it holds on to, where it could go, and where it would go if it were let go now. A drag holds it
// for as long as the button is down. A click on a port carries it until the next one, so that the
// drawing can be panned and zoomed on the way. It changes nothing: app.cpp writes the result into
// the text.
#include "marks.cpp"

static bool canvas_wiring() { return g_canvas.press == Canvas::PRESS_WIRE || g_canvas.carried; }
static bool hand_shown() { return canvas_wiring() || g_canvas.wire_kept; }

static Port& port_of( const Doc *d, End e ) { const Item& it = d->items[e.item]; return e.output ? it.out.v[e.port] : it.in.v[e.port]; }
static V2 end_at( const Doc *d, End e )
{
    const Item& it = d->items[e.item];
    return { e.output ? it.x + it.w : it.x, it.y + layout::item_port_y( &it, e.port, e.output ) };
}
static bool same_end( End a, End b ) { return a.item == b.item && a.port == b.port && a.output == b.output; }
// A constant belongs to the one wire it is written in, so nothing else starts there.
static bool can_hold( const Item& it ) { return it.kind != ITEM_VALUE; }

// The port nearest to a point within `reach`: any, or only outputs or only inputs. What is
// covered by the item `top` is out of reach.
enum PortSide : u8 { PORTS_ANY, PORTS_IN, PORTS_OUT };
static End port_near( const Doc *d, V2 p, float reach, int top, PortSide side = PORTS_ANY )
{
    End best = { -1, 0, false };
    for ( int i = 0; i < d->items.count; ++i )
    {
        const Item& it = d->items[i];
        if ( ( top >= 0 && top != i ) || !can_hold( it ) || !rect_has( rect_grow( item_rect( it ), reach ), p ) ) continue;
        for ( int out = 0; out < 2; ++out )
        {
            if ( side == ( out ? PORTS_IN : PORTS_OUT ) ) continue;
            for ( int k = 0; k < ( out ? it.out : it.in ).count; ++k )
            {
                End e = { i, k, !!out };
                V2 by = end_at( d, e ) - p;
                float dist = sqrtf( by.x * by.x + by.y * by.y );
                if ( dist < reach ) { reach = dist; best = e; }
            }
        }
    }
    return best;
}

// How a port looks while a wire is in the hand.
enum Call : u8 { CALL_NONE, CALL_NO, CALL_FITS, CALL_HERE };
static bool hand_fits( const Doc *d, End to )
{
    const Canvas *c = &g_canvas;
    if ( c->wire_lifted >= 0 && d->wires[c->wire_lifted].field.n ) return true;     // one field of a setting: sec will say
    return c->wire_end.output ? ports_fit( d, port_of( d, c->wire_end ), port_of( d, to ) ) : ports_fit( d, port_of( d, to ), port_of( d, c->wire_end ) );
}
static Call port_call( const Doc *d, End e )
{
    const Canvas *c = &g_canvas;
    if ( !hand_shown() ) return CALL_NONE;
    if ( same_end( e, c->wire_end ) || same_end( e, c->wire_drop ) ) return CALL_HERE;
    return e.output != c->wire_end.output && can_hold( d->items[e.item] ) && hand_fits( d, e ) ? CALL_FITS : CALL_NO;
}
static bool item_called( const Doc *d, int item )       // whether anything on it is
{
    const Item& it = d->items[item];
    for ( int out = 0; out < 2; ++out )
        for ( int k = 0; k < ( out ? it.out : it.in ).count; ++k ) if ( port_call( d, { item, k, !!out } ) > CALL_NO ) return true;
    return false;
}

static bool item_takes( const Doc *d, int item )        // whether anything on it is what the wire could go to
{
    const Item& it = d->items[item];
    bool out = !g_canvas.wire_end.output;
    for ( int k = 0; k < ( out ? it.out : it.in ).count; ++k )
    {
        End e = { item, k, out };
        if ( port_call( d, e ) == CALL_FITS || ( same_end( e, g_canvas.wire_drop ) && hand_fits( d, e ) ) ) return true;
    }
    return false;
}

// What is said beside the mouse: what is in the hand, and what it fits or what letting go does.
struct HandWords { Str what, where; bool bad; };
static HandWords hand_words( const Doc *d )
{
    const Canvas *c = &g_canvas;
    const Port& held = port_of( d, c->wire_end );
    HandWords w = {};
    w.what = tone_join( toned( TONE_PLAIN, end_text( d, c->wire_end.item, c->wire_end.port, c->wire_end.output ) ), member_text( {}, held.type, held.scalar ) );
    if ( c->wire_drop.item >= 0 )
    {
        End to = c->wire_drop;
        const char *name = end_text( d, to.item, to.port, to.output ).p;
        w.bad = !hand_fits( d, to );
        if ( w.bad )
        {
            const Port& p = port_of( d, to );
            w.where = str_fmt( ui_arena(), "doesn't fit %s, which %s %s", name, to.output ? "gives" : "takes", untoned( member_text( {}, p.type, p.scalar ) ).p );
            return w;
        }
        w.where = str_fmt( ui_arena(), "%s %s", to.output ? "from" : "to", name );
        // An input has one wire, so the one that is there would go.
        End in = to.output ? c->wire_end : to;
        for ( int i = 0; i < d->wires.count; ++i )
        {
            const Wire& x = d->wires[i];
            End from = to.output ? to : c->wire_end;
            if ( i == c->wire_lifted || x.sets || x.dst != in.item || x.dst_port != in.port ) continue;
            if ( x.src == from.item && x.src_port == from.port ) w.where = str_fmt( ui_arena(), "goes to %s already", name );
            else w.where = str_fmt( ui_arena(), "to %s, in place of %s", end_text( d, in.item, in.port, false ).p, end_text( d, x.src, x.src_port, true ).p );
            break;
        }
        return w;
    }
    if ( c->press == Canvas::PRESS_WIRE && c->wire_lifted >= 0 && c->wire_clear ) { w.where = str( "let go here to remove it" ); return w; }
    bool out = !c->wire_end.output;
    int n = 0;
    for ( int i = 0; i < d->items.count; ++i )
        for ( int k = 0; k < ( out ? d->items[i].out : d->items[i].in ).count; ++k ) n += port_call( d, { i, k, out } ) == CALL_FITS;
    const char *kind = out ? "output" : "input";
    w.where = n ? str_fmt( ui_arena(), "fits %d %s%s", n, kind, n == 1 ? "" : "s" ) : str_fmt( ui_arena(), "fits no %s here", kind );
    return w;
}

// Takes hold of a port. An input that has a wire gives it up: the selected one, if there are two.
static void begin_wire( const Doc *d, End at )
{
    Canvas *c = &g_canvas;
    c->wire_end = at;
    c->wire_drop = { -1, 0, false };
    c->wire_lifted = -1;
    c->wire_kept = false;
    for ( int w = 0; !at.output && w < d->wires.count; ++w )
    {
        const Wire& x = d->wires[w];
        if ( x.sets || x.dst != at.item || x.dst_port != at.port || ( c->wire_lifted >= 0 && c->sel_wire != w ) ) continue;
        c->wire_lifted = w;
        c->wire_end = { x.src, x.src_port, true };
    }
}
// Where it would go now. Near a port is near enough, and so is its name, or anywhere on a block
// with only the one but the name of a port of the wrong kind.
static void aim_wire( const Doc *d, float reach )
{
    Canvas *c = &g_canvas;
    V2 p = to_world( g_ui.mouse );
    PortSide side = c->wire_end.output ? PORTS_IN : PORTS_OUT;
    End to = port_near( d, p, reach, c->hot_item, side );
    if ( to.item < 0 && c->hot_item >= 0 && can_hold( d->items[c->hot_item] ) )
    {
        const Item& it = d->items[c->hot_item];
        bool out = side == PORTS_OUT;
        if ( c->hot_port >= 0 ) { if ( ( c->hot_port & 1 ) == out ) to = { c->hot_item, c->hot_port / 2, out }; }
        else if ( ( out ? it.out : it.in ).count == 1 ) to = { c->hot_item, 0, out };
    }
    c->wire_drop = to;
    c->wire_clear = c->hot_item < 0 && rect_has( c->view, g_ui.mouse );
}

// What letting go does. `to` with no item: the lifted wire goes.
struct WireAsk { bool any; int lifted; End from, to; };
static WireAsk end_wire( const Doc *d )
{
    Canvas *c = &g_canvas;
    WireAsk ask = { false, c->wire_lifted, c->wire_end, c->wire_drop };
    if ( c->wire_drop.item < 0 )
    {
        ask.any = c->wire_lifted >= 0 && c->wire_clear;        // not on a block, where it may be a miss
    }
    else if ( c->wire_lifted >= 0 )
    {
        const Wire& x = d->wires[c->wire_lifted];
        ask.any = x.dst != c->wire_drop.item || x.dst_port != c->wire_drop.port;                // not where it was
    }
    else
    {
        if ( !c->wire_end.output ) swap_of( ask.from, ask.to );
        ask.any = true;
        for ( int w = 0; w < d->wires.count; ++w )
        {
            const Wire& x = d->wires[w];
            if ( !x.sets && !x.field.n && x.src == ask.from.item && x.src_port == ask.from.port && x.dst == ask.to.item && x.dst_port == ask.to.port ) ask.any = false;     // there already
        }
    }
    c->wire_kept = ask.any;         // stays in view until the new drawing is there
    return ask;
}
