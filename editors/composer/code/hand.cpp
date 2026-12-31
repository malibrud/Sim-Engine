#pragma once
// A wire in the hand: one being drawn from a port, or one taken off the input it was on. What
// it holds on to, where it could go, and where it would go if it were let go now. A drag holds it
// for as long as the button is down. A click on a port carries it until the next one, so that the
// drawing can be panned and zoomed on the way. It changes nothing: app.cpp writes the result into
// the text.
#include "marks.cpp"

static bool canvas_wiring() { return g_canvas.press == Canvas::PRESS_WIRE || g_canvas.carried; }
static bool hand_shown() { return canvas_wiring() || g_canvas.wire_kept; }

static Port& port_of( const Doc *d, End e ) { static Port fresh; if ( is_new( e ) ) return fresh; const Item& it = d->items[e.item]; return e.output ? it.out.v[e.port] : e.port < 0 ? it.slots.v[-1 - e.port] : it.in.v[e.port]; }
// A block's settings are ends too, counted back from -1, as in the layout. This is where to count from.
static int  first_end( const Item& it, bool output ) { return output ? 0 : -it.slots.count; }
static bool goes_to( const Wire& w, End e ) { return w.dst == e.item && layout::wire_port( w ) == e.port; }
static bool is_setting( const Doc *d, End e ) { return e.item == NEW_SETTING || ( e.item >= 0 && d->items[e.item].kind == ITEM_SETTING ); }
// Only a setting can set a setting. Whether that lets the wire in the hand go there.
static bool may_join( const Doc *d, End e )
{
    const End held = g_canvas.wire_end, to = e.output ? held : e, from = e.output ? e : held;
    return to.port >= 0 || is_setting( d, from );
}
static bool same_end( End a, End b ) { return a.item == b.item && a.port == b.port && a.output == b.output; }
static V2 end_at( const Doc *d, End e )
{
    if ( is_new( e ) ) return same_end( e, g_canvas.wire_drop ) ? g_canvas.wire_drop_at : layout::edge_head( d, new_kind( e ) );
    const Item& it = d->items[e.item];
    return { e.output ? it.x + it.w : it.x, it.y + layout::item_port_y( &it, e.port, e.output ) };
}
// A constant belongs to the one wire it is written in, so nothing else starts there.
static bool can_hold( const Item& it ) { return it.kind < ITEM_VALUE; }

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
            for ( int k = first_end( it, out ); k < ( out ? it.out : it.in ).count; ++k )
            {
                End e = { i, k, !!out };
                if ( side != PORTS_ANY && !may_join( d, e ) ) continue;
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
    return e.output != c->wire_end.output && can_hold( d->items[e.item] ) && may_join( d, e ) && hand_fits( d, e ) ? CALL_FITS : CALL_NO;
}
static bool item_called( const Doc *d, int item )       // whether anything on it is
{
    const Item& it = d->items[item];
    for ( int out = 0; out < 2; ++out )
        for ( int k = first_end( it, out ); k < ( out ? it.out : it.in ).count; ++k ) if ( port_call( d, { item, k, !!out } ) > CALL_NO ) return true;
    return false;
}

static bool item_takes( const Doc *d, int item )        // whether anything on it is what the wire could go to
{
    const Item& it = d->items[item];
    bool out = !g_canvas.wire_end.output;
    for ( int k = first_end( it, out ); k < ( out ? it.out : it.in ).count; ++k )
    {
        End e = { item, k, out };
        if ( port_call( d, e ) == CALL_FITS || ( same_end( e, g_canvas.wire_drop ) && hand_fits( d, e ) ) ) return true;
    }
    return false;
}

// What is said beside the mouse: what is in the hand, and what it fits or what letting go does.
struct HandWords { Str what, where; bool bad; Str more; };
// The input that was clicked to take the wire in the hand, where a number can be typed instead.
static End hand_input( const Doc *d )
{
    const Canvas *c = &g_canvas;
    const End none = { NO_ITEM, 0, false };
    if ( !c->carried || c->wire_end.item < 0 ) return none;
    if ( c->wire_lifted >= 0 ) { const Wire& w = d->wires[c->wire_lifted]; return w.sets ? none : End{ w.dst, w.dst_port, false }; }
    return c->wire_end.output || c->wire_end.port < 0 || d->items[c->wire_end.item].missing ? none : c->wire_end;
}
static HandWords hand_words( const Doc *d )
{
    const Canvas *c = &g_canvas;
    const Port& held = port_of( d, c->wire_end );
    HandWords w = {};
    if ( is_new( c->wire_end ) )
    {
        const char *kind = kind_word( new_kind( c->wire_end ) );
        w.what = toned( TONE_PLAIN, str_fmt( ui_arena(), "a new %s", kind ) );
        if ( !is_end( c->wire_drop ) ) { w.where = str_fmt( ui_arena(), "drop it on %s, and it takes the name and type", c->wire_end.item == NEW_SETTING ? "a block's setting or input" : c->wire_end.output ? "a block's input" : "a block's output" ); return w; }
        const End to = c->wire_drop;
        w.where = str_fmt( ui_arena(), "%s %s", to.output ? "from" : "to", end_text( d, to.item, to.port, to.output ).p );
        for ( int i = 0; !to.output && i < d->wires.count; ++i )
            if ( const Wire& x = d->wires[i]; goes_to( x, to ) ) { w.where = str_fmt( ui_arena(), "%s, in place of %s", w.where.p, end_text( d, x.src, x.src_port, true ).p ); break; }
        return w;
    }
    w.what = tone_join( toned( TONE_PLAIN, end_text( d, c->wire_end.item, c->wire_end.port, c->wire_end.output ) ), member_text( {}, held.type, held.scalar ) );
    if ( is_new( c->wire_drop ) )
    {
        w.where = str_fmt( ui_arena(), held.whole_type.n ? "makes a new %s of %s" : "makes a new %s of %s, and asks for its type", kind_word( new_kind( c->wire_drop ) ), d->name.p );
        return w;
    }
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
        if ( const Setting *s = in.port < 0 ? setting_named( d->items[in.item].settings, port_of( d, in ).name ) : nullptr; s && s->given ) w.where = str_fmt( ui_arena(), "to %s, in place of %s", end_text( d, in.item, in.port, false ).p, s->value.p );
        for ( int i = 0; i < d->wires.count; ++i )
        {
            const Wire& x = d->wires[i];
            End from = to.output ? to : c->wire_end;
            if ( i == c->wire_lifted || !goes_to( x, in ) ) continue;
            if ( x.src == from.item && x.src_port == from.port ) w.where = str_fmt( ui_arena(), "goes to %s already", name );
            else w.where = str_fmt( ui_arena(), "to %s, in place of %s", end_text( d, in.item, in.port, false ).p, end_text( d, x.src, x.src_port, true ).p );
            break;
        }
        return w;
    }
    if ( c->wire_not.item >= 0 )
    {
        w.where = str_fmt( ui_arena(), "%s is a setting, which only a setting of %s can set", port_of( d, c->wire_not ).name.p, d->name.p );
        return w;
    }
    if ( c->press == Canvas::PRESS_WIRE && c->wire_lifted >= 0 && c->wire_clear ) { w.where = str( "let go here to remove it" ); return w; }
    bool out = !c->wire_end.output;
    int n = 0;
    for ( int i = 0; i < d->items.count; ++i )
        for ( int k = first_end( d->items[i], out ); k < ( out ? d->items[i].out : d->items[i].in ).count; ++k ) n += port_call( d, { i, k, out } ) == CALL_FITS;
    if ( hand_input( d ).item >= 0 ) w.more = str( "or type a number for it" );
    const char *kind = c->wire_end.port < 0 ? "setting" : out ? "output" : is_setting( d, c->wire_end ) ? "place" : "input";
    w.where = n ? str_fmt( ui_arena(), "fits %d %s%s", n, kind, n == 1 ? "" : "s" ) : str_fmt( ui_arena(), "fits no %s here", kind );
    return w;
}

// Takes hold of a port. An input that has a wire gives it up: the selected one, if there are two.
static void begin_wire( const Doc *d, End at )
{
    Canvas *c = &g_canvas;
    c->wire_end = at;
    c->wire_drop = c->wire_not = { -1, 0, false };
    c->wire_lifted = -1;
    c->wire_kept = false;
    for ( int w = 0; !at.output && w < d->wires.count; ++w )
    {
        const Wire& x = d->wires[w];
        if ( !goes_to( x, at ) || ( c->wire_lifted >= 0 && c->sel_wire != w ) ) continue;
        c->wire_lifted = w;
        c->wire_end = { x.src, x.src_port, true };
    }
}
// What it would make on the composite's edge: on the + of a list, or `past` the edge anywhere.
static End new_at( const Doc *d, V2 p, bool past )
{
    const Canvas *c = &g_canvas;
    const End none = { NO_ITEM, 0, false };
    if ( !c->heads || c->wire_end.item < 0 || d->items[c->wire_end.item].missing || ( c->wire_lifted >= 0 && !port_of( d, c->wire_end ).whole_type.n ) ) return none;
    const float reach = max_of( 1.f, 14 * g_ui.scale / unit_px( c->cam.zoom ) );
    auto on = [&]( ItemKind kind )
    {
        const V2 at = layout::edge_head( d, kind );
        return fabsf( p.y - at.y ) < reach && ( kind == ITEM_OUTPUT ? p.x > at.x - reach && p.x < at.x + 7 : p.x < at.x + reach && p.x > at.x - 7 );
    };
    if ( c->wire_lifted >= 0 && d->wires[c->wire_lifted].sets ) return none;
    const bool level = past && c->wire_lifted < 0 && p.y > d->frame.y0 - 2 && p.y < d->frame.y1 + 2;
    if ( c->wire_end.output ) return on( ITEM_OUTPUT ) || ( level && p.x > d->frame.x1 - 0.5f ) ? new_end( ITEM_OUTPUT ) : none;
    if ( on( ITEM_SETTING ) ) return new_end( ITEM_SETTING );
    if ( c->wire_end.port < 0 ) return level && p.x < d->frame.x0 + 0.5f ? new_end( ITEM_SETTING ) : none;
    return on( ITEM_INPUT ) || ( level && p.x < d->frame.x0 + 0.5f ) ? new_end( ITEM_INPUT ) : none;
}
// Where it would go now. Near a port is near enough, and so is its name, or anywhere on a block
// with only the one but the name of a port of the wrong kind.
static void aim_wire( const Doc *d, float reach, bool past )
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
        else if ( c->hot_slot >= 0 ) to = { c->hot_item, -1 - c->hot_slot, false };
        else if ( const int first = !out && is_setting( d, c->wire_end ) ? first_end( it, out ) : 0; ( out ? it.out : it.in ).count - first == 1 ) to = { c->hot_item, first, out };
        if ( to.item >= 0 && ( to.output != out || !may_join( d, to ) ) ) to = { NO_ITEM, 0, false };
    }
    if ( to.item < 0 && c->hot_item < 0 )
    {
        to = new_at( d, p, past );
        if ( is_new( to ) )
        {
            const V2 head = layout::edge_head( d, new_kind( to ) );
            c->wire_drop_at = { head.x, fabsf( p.y - head.y ) < 1 ? head.y : clamp_of( p.y, d->frame.y0 + 0.5f, d->frame.y1 - 0.5f ) };
        }
    }
    c->wire_not = { NO_ITEM, 0, false };
    if ( to.item == NO_ITEM && c->hot_item >= 0 && c->hot_slot >= 0 && side == PORTS_IN ) c->wire_not = { c->hot_item, -1 - c->hot_slot, false };
    c->wire_drop = to;
    c->wire_clear = c->hot_item < 0 && rect_has( c->view, g_ui.mouse );
}

// What letting go does. `to` with no item: the lifted wire goes.
struct WireAsk { bool any; int lifted; End from, to; };
static WireAsk end_wire( const Doc *d )
{
    Canvas *c = &g_canvas;
    WireAsk ask = { false, c->wire_lifted, c->wire_end, c->wire_drop };
    if ( !is_end( c->wire_drop ) )
    {
        ask.any = c->wire_lifted >= 0 && c->wire_clear;        // not on a block, where it may be a miss
    }
    else if ( c->wire_lifted >= 0 )
    {
        const Wire& x = d->wires[c->wire_lifted];
        ask.any = !goes_to( x, c->wire_drop );                // not where it was
    }
    else
    {
        if ( !c->wire_end.output ) swap_of( ask.from, ask.to );
        ask.any = true;
        for ( int w = 0; w < d->wires.count; ++w )
        {
            const Wire& x = d->wires[w];
            if ( !x.field.n && x.src == ask.from.item && x.src_port == ask.from.port && goes_to( x, ask.to ) ) ask.any = false;     // there already
        }
    }
    c->wire_kept = ask.any;         // stays in view until the new drawing is there
    return ask;
}
