#pragma once
// What comes up beside the mouse: a card for a block, and for anything smaller a few lines that
// say what the drawing does not. The Details panel has the rest.
#include "card.cpp"

// ─── Naming the ends of wires ────────────────────────────────────────────────

// The wire as it would be written in the source.
static Str wire_text( const Doc *d, const Wire& w )
{
    const Item &s = d->items[w.src], &t = d->items[w.dst];
    const char *field = w.field.n ? w.field.p : "";
    if ( w.sets ) return str_fmt( ui_arena(), "%s.%s = param.%s%s", t.name.p, t.slots[w.dst_port].name.p, s.name.p, field );
    const char *from = s.kind == ITEM_INPUT ? "self." : s.kind == ITEM_SETTING ? "param." : "", *to = t.kind == ITEM_OUTPUT ? "self." : "";
    return str_fmt( ui_arena(), "%s%s%s  -->  %s%s", from, end_text( d, w.src, w.src_port, true ).p, field, to, end_text( d, w.dst, w.dst_port, false ).p );
}

// "to" lines for everything one output feeds, `first` (a wire, or -1) at the top.
static void tip_readers( const Doc *d, int item, int port, int first )
{
    const int MOST = 5;
    int count = 0;
    auto line = [&]( Str s ) { if ( count++ < MOST ) tip_line( TONE_QUIET, s ); };
    if ( first >= 0 ) line( reach_text( d, d->wires[first] ) );
    for ( int i = 0; first < 0 && i < d->uses.count; ++i )
        if ( d->uses[i].from == item ) line( use_text( d, d->uses[i] ) );
    for ( int w = 0; w < d->wires.count; ++w )
        if ( w != first && d->wires[w].src == item && d->wires[w].src_port == port ) line( reach_text( d, d->wires[w] ) );
    if ( count > MOST ) tip_line( TONE_QUIET, str_fmt( ui_arena(), "and %d more", count - MOST ) );
}
static void tip_sources( const Doc *d, int item, int port )
{
    for ( int w = 0; w < d->wires.count; ++w )
    {
        const Wire& x = d->wires[w];
        if ( !x.sets && x.dst == item && x.dst_port == port ) tip_line( TONE_QUIET, str_fmt( ui_arena(), "from %s", end_text( d, x.src, x.src_port, true ).p ) );
    }
}

// ─── One tooltip for each kind of thing ──────────────────────────────────────

static void slot_tip( const Doc *d, int item, int slot )
{
    const Item& it = d->items[item];
    const Port& p = it.slots[slot];
    for ( int i = 0; i < it.settings.count; ++i )
    {
        const Setting& s = it.settings[i];
        // A value that is another setting's expression says less than the lines below.
        if ( str_eq( s.name, p.name ) ) tip_line( TONE_PLAIN, member_text( s.real.n && strstr( s.real.p, "param." ) ? Str{} : s.real, p.type, p.scalar ) );
    }
    tip_line( TONE_PLAIN, p.brief );
    if ( p.over.n ) tip_line( TONE_WARN, p.over_note );
    if ( p.lacks ) tip_line( TONE_WARN, str( "needs a value" ) );
    else if ( !p.given && !it.whole ) tip_line( TONE_QUIET, str( "its default" ) );
    for ( int w = 0; w < d->wires.count; ++w )
    {
        const Wire& x = d->wires[w];
        if ( x.sets && x.dst == item && x.dst_port == slot ) tip_line( TONE_QUIET, str_fmt( ui_arena(), "set by %s%s", d->items[x.src].name.p, x.field.n ? x.field.p : "" ) );
    }
    if ( g_canvas.hot_value ) tip_line( TONE_QUIET, str( "Click to type a value" ) );
    for ( int i = 0; it.whole && i < d->uses.count; ++i )
        if ( d->uses[i].from == slot ) tip_line( TONE_QUIET, str_fmt( ui_arena(), "sets %s", it.slots[d->uses[i].to].name.p ) );
}
static void method_tip( const Doc *d, const Item& it )
{
    tip_line( TONE_PLAIN, str( method_about( it.name ) ) );
    tip_line( TONE_PLAIN, it.brief );
    if ( !it.code ) tip_line( TONE_WARN, str( "it has no code yet" ) );
    if ( g_canvas.heads ) tip_line( TONE_QUIET, str( d->untitled || d->unsaved ? "Save it, then double-click to write its code in your editor" : "Double-click to write its code in your editor" ) );
}
static void state_tip( const State& s )
{
    tip_line( TONE_PLAIN, member_text( {}, s.type, s.scalar ) );
    tip_line( TONE_PLAIN, s.brief );
    Str kind = toned( TONE_STATE, str_fmt( ui_arena(), "%s state", s.kind.p ) );
    tip_line( TONE_PLAIN, tone_join( kind, start_text( s ) ) );
}
static void port_tip( const Doc *d, int item, int port, bool output )
{
    const Item& it = d->items[item];
    const Port& p = ( output ? it.out : it.in )[port];
    tip_line( TONE_PLAIN, member_text( {}, p.type, p.scalar ) );
    tip_line( TONE_PLAIN, p.brief );
    if ( !output )
    {
        tip_sources( d, item, port );
        if ( !p.wires && d->composite ) tip_line( TONE_WARN, str( "needs a source" ) );
        return;
    }
    // With one input and no states there is nothing to tell apart.
    if ( p.held || ( p.direct.n && ( it.states.count || it.states_inside || it.in.count > 1 ) ) ) tip_line( TONE_PLAIN, output_kind( p ) );
    tip_readers( d, item, port, -1 );
}
static void block_tip( const Item& it )
{
    if ( it.missing ) tip_line( TONE_WARN, str_fmt( ui_arena(), "%s: there is no node called %s", it.name.p, it.type.p ) );
    else tip_show_card( node_card, &it, S( 460 ) );
}
static void edge_tip( const Doc *d, int item )
{
    const Item& it = d->items[item];
    if ( unit_px( g_canvas.cam.zoom ) < 14 * g_ui.scale ) tip_line( TONE_PLAIN, it.name );
    if ( it.kind == ITEM_VALUE ) return;
    if ( it.kind != ITEM_SETTING ) tip_line( TONE_PLAIN, member_text( {}, it.type, it.scalar ) );
    else if ( const Setting *s = setting_named( d->settings, it.name ) )
    {
        if ( !s->value.n ) tip_line( TONE_PLAIN, str_fmt( ui_arena(), "set where %s is used", d->name.p ) );
        tip_line( TONE_PLAIN, member_text( s->value, s->type, s->scalar ) );
    }
    tip_line( TONE_PLAIN, it.brief );
    if ( it.kind == ITEM_OUTPUT ) tip_sources( d, item, 0 );
    else tip_readers( d, item, 0, -1 );
    if ( it.unused ) tip_line( TONE_WARN, str( d->leaf ? "no code uses it yet" : "nothing uses it" ) );
    if ( d->leaf && it.kind == ITEM_OUTPUT && !it.in[0].wires ) tip_line( TONE_WARN, str( "no code writes it yet" ) );
}
static void wire_tip( const Doc *d, int wire )
{
    const Wire& w = d->wires[wire];
    const Port &a = d->items[w.src].out[w.src_port], &b = wire_end( d, w );
    tip_line( TONE_PLAIN, str_fmt( ui_arena(), "%s    %s", end_text( d, w.src, w.src_port, true ).p, member_text( {}, a.type, a.scalar ).p ) );
    if ( w.bad_units ) tip_line( TONE_WARN, str_fmt( ui_arena(), "doesn't fit %s, which takes %s", end_text( d, w.dst, w.dst_port, false ).p, member_text( {}, b.type, b.scalar ).p ) );
    tip_readers( d, w.src, w.src_port, wire );
}

static void group_tip( const Group& g )
{
    tip_line( TONE_PLAIN, g.brief );
    if ( g.doc.n > g.brief.n + 4 ) tip_line( TONE_QUIET, str( "More in Details: click the group" ) );
}

static void canvas_tip( const Doc *d )
{
    const Canvas *c = &g_canvas;
    if ( is_new( c->hot_end ) )
    {
        const ItemKind kind = new_kind( c->hot_end );
        tip_line( TONE_PLAIN, str_fmt( ui_arena(), "Click to add %s %s", kind == ITEM_SETTING || kind == ITEM_STATE ? "a" : "an", kind_word( kind ) ) );
        if ( d->leaf ) return;
        tip_line( TONE_QUIET, str_fmt( ui_arena(), "Or drag from here to %s, and it takes the name and type", kind == ITEM_OUTPUT ? "a block's output" : kind == ITEM_SETTING ? "a block's setting or input" : "a block's input" ) );
    }
    else if ( c->hot_item >= 0 )
    {
        const Item& it = d->items[c->hot_item];
        V2 lo = to_screen( { it.x, it.y } ), hi = to_screen( { it.x + it.w, it.y + it.h } );
        g_ui.tip_by = { lo.x, lo.y, hi.x, hi.y };
        if ( c->hot_units )
        {
            tip_line( TONE_PLAIN, str_fmt( ui_arena(), "The unit%s it works in, %s", it.unit_names.n > 2 ? "s" : "", it.unit_names.p ) );
            tip_line( TONE_QUIET, str( it.units_due ? "Click to type, or let its first wire settle it" : "Click to type another" ) );
        }
        else if ( c->hot_slot >= 0 )      slot_tip( d, c->hot_item, c->hot_slot );
        else if ( c->hot_state >= 0 )     state_tip( it.states[c->hot_state] );
        else if ( c->hot_port >= 0 )      port_tip( d, c->hot_item, c->hot_port / 2, c->hot_port & 1 );
        else if ( it.kind == ITEM_BLOCK ) block_tip( it );
        else if ( it.kind == ITEM_STATE )  state_tip( it.states[0] );
        else if ( it.kind == ITEM_METHOD ) method_tip( d, it );
        else                              edge_tip( d, c->hot_item );
    }
    else if ( c->hot_wire >= 0 )  wire_tip( d, c->hot_wire );
    else if ( c->hot_group >= 0 ) group_tip( d->groups[c->hot_group] );
}
