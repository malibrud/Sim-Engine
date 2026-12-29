#pragma once
// How an item of the drawing looks: a block, a name on the composite's edge, or a literal.
#include "hand.cpp"

// What a block or a wire at the edge of attention gets. FEEDS and FED: at the far end of a line
// that is not drawn, between two settings on the edge, so the name takes the line's color.
enum Attention : u8 { ATT_NONE, ATT_NEAR, ATT_FED, ATT_FEEDS };

struct ItemLook
{
    int   index;                // which item
    float u;                    // pixels in a grid unit
    float line;                 // a border's width
    float port;                 // a port's size
    float fade;                 // 1, or less when something else is selected
    bool  sel, hot;
    Color mark;                 // the color to pick it out in, or 0
    Color dim( Color c ) const { return color_fade( c, fade ); }
};
// While a wire is in the hand: a tag around a port it fits and the port's name, in the color of the wire.
static bool tagged( Call call, End e ) { return call == CALL_FITS || ( call == CALL_HERE && same_end( e, g_canvas.wire_drop ) ); }
static void draw_tag( const Doc *d, End e, Call call, Rect r )
{
    Color color = call == CALL_HERE && !hand_fits( d, e ) ? T().error : T().select;
    d_box( r, color_fade( color, call == CALL_HERE ? 0.5f : 0.24f ), color, rect_h( r ) * 0.5f, max_of( 1.f, floorf( 1.4f * g_ui.scale ) ) );
}
static float port_px() { return clamp_of( T().port_size * g_ui.scale * g_canvas.cam.zoom, 2.f, 14.f * g_ui.scale ); }

static void draw_value( const Item& it, Rect r, const ItemLook& k )
{
    Rect p = { r.x0, r.y0 + floorf( k.u * 0.08f ), r.x1, r.y1 - floorf( k.u * 0.08f ) };
    float round = rect_h( p ) * 0.5f;
    d_rect( p, T().canvas_bg, round );
    d_box( p, k.dim( T().pill_bg ), k.dim( k.sel ? T().select : k.hot ? T().text_muted : T().pill_line ), round, k.sel ? k.line * 2 : k.line );
    if ( k.u > 7 ) d_text_in( FONT_UI, k.u * layout::PORT_SIZE, p, k.dim( T().pill_text ), it.name, ALIGN_CENTER );
}

// What sits on the composite's edge is what a reader looks for first, so zoomed out the names
// stay at a size that can be read, and the marks at one that tells a square from a dot.
static float edge_text( float u ) { return max_of( u * layout::PORT_SIZE, 11.5f * g_ui.scale ); }
static float edge_gap( float u )  { return max_of( u * 0.5f, 9 * g_ui.scale ); }
static bool  edge_named( float u ) { return u > 5 * g_ui.scale; }

static Str   edge_word( ItemKind kind ) { return str( kind == ITEM_SETTING ? "SETTINGS" : kind == ITEM_INPUT ? "INPUTS" : kind == ITEM_STATE ? "STATES" : kind == ITEM_METHOD ? "METHODS" : "OUTPUTS" ); }
static Color edge_color( ItemKind kind ) { return kind == ITEM_SETTING ? T().setting : kind == ITEM_INPUT ? T().edge_input : kind == ITEM_STATE ? T().text_state : kind == ITEM_METHOD ? T().text_muted : T().edge_output; }

// A mark, and the name outside it.
static void draw_edge_item( const Doc *d, const Item& it, Rect r, const ItemLook& k )
{
    bool out = it.kind == ITEM_OUTPUT, setting = it.kind == ITEM_SETTING;
    float u = k.u, edge = out ? r.x0 : r.x1, mid = ( r.y0 + r.y1 ) * 0.5f, gap = edge_gap( u );
    float size = edge_text( u ), w = text_width( FONT_UI, size, it.name ) + 2;
    Rect t = { out ? edge + gap : edge - gap - w, mid - size, out ? edge + gap + w : edge - gap, mid + size };
    Rect row = { t.x0 - u * 0.2f, r.y0, t.x1 + u * 0.2f, r.y1 };
    End end = { k.index, 0, !out };
    Call call = port_call( d, end );
    if ( k.sel ) d_box( row, k.dim( T().hover ), T().select, u * 0.2f, k.line );
    else if ( call ? call == CALL_HERE && !tagged( call, end ) : k.hot ) d_rect( row, T().hover, u * 0.2f );
    Color text = k.mark ? k.mark : it.unused && !call ? T().warn : k.hot || k.sel || call > CALL_NO ? T().block_text : T().edge_text;
    if ( !edge_named( u ) ) return;
    if ( tagged( call, end ) )
    {
        float half = size * 0.8f, end_gap = size * 0.5f;
        draw_tag( d, end, call, { out ? edge - half : t.x0 - end_gap, mid - half, out ? t.x1 + end_gap : edge + half, mid + half } );
    }
    d_text_in( FONT_UI, size, t, k.dim( text ), it.name, out ? ALIGN_LEFT : ALIGN_RIGHT );
    float mark = max_of( k.port, 8 * g_ui.scale ) * ( call == CALL_HERE || same_end( end, g_canvas.hot_end ) ? 1.4f : 1 );
    // Opaque even when dimmed: the edge runs behind it.
    bool open = it.unused || ( out && !it.in[0].wires );
    Color color = color_mix( T().canvas_bg, call > CALL_NO ? T().select : open && !call ? T().warn : edge_color( it.kind ), k.fade );
    if ( setting ) draw_square( { edge, mid }, color, open, mark );
    else draw_port( { edge, mid }, color, open, mark );
}

// A row in the box of a leaf: a state with its mark, or a method, `derivative( u )`. What it is goes on the right.
static void draw_leaf_row( const Item& it, Rect r, const ItemLook& k )
{
    const float u = k.u, size = u * layout::PORT_SIZE;
    if ( k.sel ) d_box( r, k.dim( T().hover ), T().select, u * 0.2f, k.line );
    else if ( k.hot ) d_rect( r, T().hover );
    if ( u < NAMES_ONLY * g_ui.scale * 0.6f ) return;
    const Color text = k.mark ? k.mark : k.hot || k.sel ? T().block_text : T().port_text;
    float x = r.x0 + u * 0.5f;
    auto word = [&]( Str s, Color c ) { d_text_in( FONT_UI, size, { x, r.y0, r.x1, r.y1 }, k.dim( c ), s ); x += text_width( FONT_UI, size, s ); };
    const bool empty = it.kind == ITEM_METHOD && !it.code;
    if ( it.kind == ITEM_STATE )
    {
        draw_state_mark( { x + u * 0.27f, ( r.y0 + r.y1 ) * 0.5f }, it.states[0].kind, k.dim( T().text_state ), u );
        x += u * layout::STATE_MARK;
        word( it.name, text );
    }
    else
    {
        word( it.writes.n ? str_fmt( ui_arena(), "%s %s", it.name.p, it.writes.p ) : it.name, text );
        word( str_fmt( ui_arena(), "(%s)", it.type.n ? it.type.p : "" ), k.mark ? k.mark : T().text_muted );
    }
    d_text_in( FONT_UI, u * layout::TYPE_SIZE, { x, r.y0, r.x1 - u * 0.5f, r.y1 }, k.dim( empty ? T().warn : T().text_muted ), it.note, ALIGN_RIGHT );
}

// Over each list on the edge: what it is, in the color of the marks below, and where it can be
// added to, a + on the edge. An empty list shows only then. On the screen.
struct EdgeHeading { Rect text, plus, all; float size; bool shown; };
static EdgeHeading edge_heading( const Doc *d, ItemKind kind )
{
    const float u = unit_px( g_canvas.cam.zoom ), gap = edge_gap( u );
    EdgeHeading h = {};
    h.size = min_of( edge_text( u ) * 1.08f, u * 1.6f );
    h.shown = g_canvas.heads;
    for ( int i = 0; i < d->items.count; ++i ) h.shown |= d->items[i].kind == kind;
    const V2 at = to_screen( layout::edge_head( d, kind ) );
    const float w = text_width( FONT_BOLD, h.size, edge_word( kind ) ) + 2, x = floorf( at.x ), y = floorf( at.y ), half = floorf( clamp_of( u * 0.42f, 6 * g_ui.scale, 11 * g_ui.scale ) );
    const float out = max_of( gap, half + 5 * g_ui.scale );
    if ( kind == ITEM_STATE || kind == ITEM_METHOD )        // in the box, over its rows
    {
        const float from = x + floorf( u * 0.5f );
        h.shown = true;
        h.text = { from, y - h.size, from + w, y + h.size };
        h.plus = { h.text.x1 + 4 * g_ui.scale, y - half, h.text.x1 + 4 * g_ui.scale + 2 * half + 1, y + half + 1 };
        h.all  = rect_grow( follow::rect_join( { h.text.x0, y - h.size * 0.7f, h.text.x1, y + h.size * 0.7f }, h.plus ), 2 * g_ui.scale );
        return h;
    }
    h.text = kind == ITEM_OUTPUT ? Rect{ x + out, y - h.size, x + out + w, y + h.size } : Rect{ x - out - w, y - h.size, x - out, y + h.size };
    h.plus = { x - half, y - half, x + half + 1, y + half + 1 };
    h.all  = rect_grow( follow::rect_join( { h.text.x0, y - h.size * 0.7f, h.text.x1, y + h.size * 0.7f }, h.plus ), 2 * g_ui.scale );
    return h;
}
static void draw_plus( Rect r, Color color, bool square, bool lit )
{
    const float line = max_of( 1.f, floorf( 1.4f * g_ui.scale ) ), arm = floorf( rect_w( r ) * 0.24f );
    const V2 mid = { floorf( ( r.x0 + r.x1 ) * 0.5f ), floorf( ( r.y0 + r.y1 ) * 0.5f ) };
    d_box( r, lit ? color : T().canvas_bg, color, square ? 2 * g_ui.scale : rect_w( r ) * 0.5f, line );
    const Color ink = lit ? T().canvas_bg : color;
    const float a = floorf( line * 0.5f ), b = line - a;
    d_rect( { mid.x - arm, mid.y - a, mid.x + arm + 1, mid.y + b }, ink );
    d_rect( { mid.x - a, mid.y - arm, mid.x + b, mid.y + arm + 1 }, ink );
}
static void draw_edge_headings( const Doc *d, float fade )
{
    if ( !edge_named( unit_px( g_canvas.cam.zoom ) ) ) return;
    for ( ItemKind kind : { ITEM_SETTING, ITEM_INPUT, ITEM_OUTPUT, ITEM_STATE, ITEM_METHOD } )
    {
        const EdgeHeading h = edge_heading( d, kind );
        if ( !h.shown || ( kind >= ITEM_STATE && !d->leaf ) ) continue;
        const End e = new_end( kind );
        const bool held = hand_shown() && ( same_end( e, g_canvas.wire_end ) || same_end( e, g_canvas.wire_drop ) ), lit = held || same_end( e, g_canvas.hot_end );
        const Color color = held ? T().select : edge_color( kind );
        d_text_in( FONT_BOLD, h.size, h.text, color_fade( color, held ? 1 : fade ), edge_word( kind ), kind == ITEM_OUTPUT || kind >= ITEM_STATE ? ALIGN_LEFT : ALIGN_RIGHT );
        if ( g_canvas.heads && kind != ITEM_METHOD ) draw_plus( h.plus, color_mix( T().canvas_bg, color, lit ? 1 : max_of( fade, 0.5f ) ), kind == ITEM_SETTING, lit );
    }
}

// Where a block's units are, on the screen.
static Rect units_rect( const Item& it )
{
    const float x = it.x + 0.95f + text_width( FONT_UI, layout::TYPE_SIZE, it.type );
    return screen_rect( { x, it.y + 0.95f, x + text_width( FONT_UI, layout::TYPE_SIZE, it.units ), it.y + 1.75f } );
}
// The name, the type and its units, over the line in the package's color.
static void draw_block_header( const Item& it, Rect r, Rect in, float round, const ItemLook& k )
{
    float u = k.u, head = floorf( r.y0 + u * 1.85f ), pad = u * 0.7f;
    Color tint = k.dim( pkg_color( it.pkg ) );
    d_rect( { in.x0, in.y0, in.x1, head }, k.dim( T().block_header ), max_of( 0.f, round - ( in.x0 - r.x0 ) ) );
    d_rect( { in.x0, head - round, in.x1, head }, k.dim( T().block_header ) );
    float stripe = max_of( 1.f, floorf( T().header_stripe * g_ui.scale * min_of( g_canvas.cam.zoom, 1.5f ) ) );
    if ( T().header_stripe > 0 ) d_rect( { in.x0, head, in.x1, head + max_of( 1.f, floorf( stripe * 0.5f ) ) }, tint );
    d_text_in( FONT_BOLD, u * layout::NAME_SIZE, { r.x0 + pad, r.y0 + u * 0.12f, r.x1, r.y0 + u * 1.05f }, k.dim( T().block_text ), it.name );
    Rect type = { r.x0 + pad, r.y0 + u * 0.95f, r.x1, r.y0 + u * 1.75f };
    d_text_in( FONT_UI, u * layout::TYPE_SIZE, type, tint, it.type );
    if ( !it.units.n ) return;
    type.x0 += text_width( FONT_UI, u * layout::TYPE_SIZE, it.type ) + u * 0.25f;
    if ( k.hot && g_canvas.hot_units ) d_box( rect_grow( units_rect( it ), u * 0.1f ), T().field_bg, T().accent, u * 0.15f, max_of( 1.f, floorf( g_ui.scale ) ) );
    d_text_in( FONT_UI, u * layout::TYPE_SIZE, type, k.dim( it.units_due ? T().warn : T().type_text ), it.units );
}

// Where the value of a setting is on a block, on the screen.
static Rect value_rect( const Item& it, int slot )
{
    const float y = it.y + 2 + slot;
    return screen_rect( { it.x + layout::value_from( it.slots[slot] ), y + 0.1f, it.x + it.w - 0.4f, y + 0.9f } );
}
// Settings, inputs beside outputs, states, with a line between one kind and the next. Each member
// is on the row the layout gave it.
static void draw_block_rows( const Doc *d, const Item& it, Rect r, Rect in, const ItemLook& k )
{
    const Canvas *c = &g_canvas;
    const float u = k.u, pad = u * 0.7f;
    const int states_at = it.slots.count + it.port_rows;
    auto middle = [&]( float at ) { return r.y0 + u * ( 2.5f + at ); };
    auto divide = [&]( int at )
    {
        float y = floorf( middle( at - 0.5f ) );
        d_rect( { in.x0, y, in.x1, y + max_of( 1.f, floorf( g_ui.scale ) ) }, k.dim( T().block_line ) );
    };
    auto name = [&]( int at, Str s, bool lit, float indent = 0, Align align = ALIGN_LEFT, Call call = CALL_NONE )
    {
        float y0 = middle( (float)at ) - u * 0.5f, y1 = middle( (float)at ) + u * 0.5f;
        if ( lit ) d_rect( { in.x0, y0, in.x1, y1 }, T().hover );
        Color color = k.dim( lit || call > CALL_NO ? T().block_text : T().port_text );
        d_text_in( FONT_UI, u * layout::PORT_SIZE, { r.x0 + pad + indent, y0, r.x1 - pad, y1 }, call == CALL_NO ? color_fade( color, T().fade_others ) : color, s, align );
    };

    if ( it.slots.count && it.port_rows + it.state_rows ) divide( it.slots.count );
    if ( it.port_rows && it.state_rows ) divide( states_at );
    for ( int i = 0; i < it.slots.count; ++i )
    {
        bool lit = k.hot && c->hot_slot == i;
        for ( int n = 0; it.whole && k.hot && c->hot_slot >= 0 && n < d->uses.count; ++n ) lit |= d->uses[n].from == c->hot_slot && d->uses[n].to == i;
        // Filled when it is given a value here, and not when it goes by its default or has none.
        const Port& p = it.slots[i];
        const End end = { k.index, -1 - i, false };
        const Call call = it.whole ? CALL_NONE : port_call( d, end );
        if ( tagged( call, end ) )
        {
            const float half = u * 0.44f, mid = middle( (float)i );
            draw_tag( d, end, call, { r.x0 - half, mid - half, r.x0 + pad + text_width( FONT_UI, u * layout::PORT_SIZE, p.name ) + u * 0.4f, mid + half } );
        }
        if ( call ) lit = call == CALL_HERE && !tagged( call, end );
        Color color = call > CALL_NO ? T().select : k.dim( p.lacks && !call ? T().warn : T().setting );
        if ( call == CALL_NO ) color = color_fade( color, T().fade_others );
        name( i, p.name, lit, 0, ALIGN_LEFT, call );
        const Rect at = value_rect( it, i );
        if ( k.hot && c->hot_value && c->hot_slot == i ) d_box( rect_grow( at, u * 0.1f ), T().field_bg, T().accent, u * 0.15f, max_of( 1.f, floorf( g_ui.scale ) ) );
        const Color tone = p.lacks ? T().warn : p.given ? T().text_value : color_mix( T().block_bg, T().text_value, 0.5f );
        if ( p.over.n )
        {
            const Str whole = str_fmt( ui_arena(), "%s for this run", p.over.p );
            const float size = u * layout::VALUE_SIZE;
            d_text_in( FONT_UI, size, at, call == CALL_NO ? color_fade( k.dim( T().warn ), T().fade_others ) : k.dim( T().warn ), text_width( FONT_UI, size, whole ) <= rect_w( at ) ? whole : p.over, ALIGN_RIGHT );
        }
        else if ( p.say.n ) d_text_in( FONT_UI, u * layout::VALUE_SIZE, at, call == CALL_NO ? color_fade( k.dim( tone ), T().fade_others ) : k.dim( tone ), p.say, ALIGN_RIGHT );
        draw_square( { r.x0, middle( (float)i ) }, color, !p.given && !it.whole, call == CALL_HERE || same_end( end, c->hot_end ) ? k.port * 1.4f : k.port );
    }
    for ( int side = 0; side < 2; ++side )
    {
        const Array<Port>& list = side ? it.out : it.in;
        for ( int p = 0; p < list.count; ++p )
        {
            // On a node opened by itself nothing is wired, and nothing is missing.
            bool open = !list[p].wires && !it.whole;
            End end = { k.index, p, !!side };
            Call call = port_call( d, end );
            if ( tagged( call, end ) )
            {
                float half = u * 0.44f, mid = middle( (float)list[p].row ), w = pad + text_width( FONT_UI, u * layout::PORT_SIZE, list[p].name ) + u * 0.4f;
                draw_tag( d, end, call, { side ? r.x1 - w : r.x0 - half, mid - half, side ? r.x1 + half : r.x0 + w, mid + half } );
            }
            bool lit = call ? call == CALL_HERE && !tagged( call, end ) : k.hot && c->hot_port == p * 2 + side;
            Color color = call > CALL_NO ? T().select : k.dim( open && !side && !call ? T().warn : T().port );
            if ( call == CALL_NO ) color = color_fade( color, T().fade_others );
            name( list[p].row, list[p].name, lit, 0, side ? ALIGN_RIGHT : ALIGN_LEFT, call );
            draw_port( { side ? r.x1 : r.x0, middle( (float)list[p].row ) }, color, open, call == CALL_HERE || same_end( end, c->hot_end ) ? k.port * 1.4f : k.port );
        }
    }
    if ( it.states_inside )
        d_text_in( FONT_UI, u * layout::TYPE_SIZE, { r.x0 + pad, middle( states_at - 0.5f ), r.x1 - pad, middle( states_at + 0.5f ) }, k.dim( T().text_state ), it.inside_note );
    for ( int i = 0; i < it.states.count; ++i )
    {
        name( states_at + i, it.states[i].name, k.hot && c->hot_state == i, u * layout::STATE_MARK );
        draw_state_mark( { r.x0 + pad + u * 0.27f, middle( (float)states_at + i ) }, it.states[i].kind, k.dim( T().text_state ), u );
    }
}

static void draw_block( const Doc *d, const Item& it, Rect r, const ItemLook& k )
{
    float u = k.u, zoom = g_canvas.cam.zoom;
    float round = T().block_radius * g_ui.scale * min_of( zoom, 1.6f ), soft = T().block_shadow * g_ui.scale * min_of( zoom, 1.2f );
    // A wire in the hand fits something on it: an outline with a gap, which nothing else has.
    if ( hand_shown() && item_takes( d, k.index ) )
    {
        float line = max_of( 2.f, floorf( 2 * g_ui.scale ) ), gap = line + clamp_of( u * 0.15f, 1.f, 4 * g_ui.scale ), inner = it.composite ? max_of( 2.f, u * 0.14f ) : 0;
        d_box( { r.x0 - gap, r.y0 - gap, r.x1 + gap + inner, r.y1 + gap + inner }, 0, T().select, round + gap, line );
    }
    if ( u > 6 ) d_shadow( { r.x0, r.y0 + soft * 0.35f, r.x1, r.y1 + soft * 0.35f }, k.dim( T().shadow ), round, soft );
    // Opaque first, so a dimmed block still hides the wires behind it.
    if ( it.composite )         // a second edge behind it: there is something inside
    {
        float o = max_of( 2.f, u * 0.14f );
        Rect b = { r.x0 + o, r.y0 + o, r.x1 + o, r.y1 + o };
        d_rect( b, T().canvas_bg, round );
        d_box( b, k.dim( T().block_header ), k.dim( T().block_line ), round, k.line );
    }
    bool warn = ( it.missing || it.overlaps ) && !hand_shown();         // orange is for the wire then
    float border = k.sel || k.mark || ( it.overlaps && warn ) ? k.line * 2 : k.line;
    Color edge = k.sel ? T().select : k.mark ? k.mark : warn ? T().warn : k.hot ? T().text_muted : T().block_line;
    d_rect( r, T().canvas_bg, round );
    d_box( r, k.dim( T().block_bg ), k.dim( edge ), round, border );
    Rect in = rect_grow( r, -border );
    if ( u >= NAMES_ONLY * g_ui.scale )
    {
        draw_block_header( it, r, in, round, k );
        draw_block_rows( d, it, r, in, k );
        return;
    }
    // Too small to read as a block: the name alone, as large as fits.
    Rect name = { in.x0 + max_of( 2.f, u * 0.25f ), r.y0, in.x1, r.y1 };
    d_rect( { in.x0, in.y0, name.x0, in.y1 }, k.dim( pkg_color( it.pkg ) ) );
    float size = min_of( 12 * g_ui.scale, min_of( rect_h( r ) * 0.7f, rect_w( name ) * 0.92f / max_of( text_width( FONT_UI, 1, it.name ), 0.1f ) ) );
    if ( size > 5 ) d_text_in( FONT_UI, size, name, k.dim( T().block_text ), it.name, ALIGN_CENTER );
}

static void draw_item( const Doc *d, int index, float fade, Attention attention )
{
    const Canvas *c = &g_canvas;
    const Item& it = d->items[index];
    ItemLook k = {};
    k.index = index;
    k.u = unit_px( c->cam.zoom );
    Rect r = screen_rect( item_rect( it ) );
    if ( !rect_touch( rect_grow( r, k.u ), c->view ) ) return;
    k.line = max_of( 1.f, floorf( T().block_border * g_ui.scale + 0.5f ) );
    k.port = port_px();
    k.fade = fade;
    k.sel  = canvas_picked( index ) && !hand_shown();
    for ( int i = 0; c->press == Canvas::PRESS_MOVE && i < c->moving.count; ++i ) k.sel |= c->moving[i] == index;
    k.hot  = c->hot_item == index;
    k.mark = attention == ATT_FED ? T().wire_out : attention == ATT_FEEDS ? T().wire_in : 0;
    if ( it.kind == ITEM_BLOCK )      draw_block( d, it, r, k );
    else if ( it.kind == ITEM_VALUE ) draw_value( it, r, k );
    else if ( it.kind >= ITEM_STATE ) draw_leaf_row( it, r, k );
    else                              draw_edge_item( d, it, r, k );
}
