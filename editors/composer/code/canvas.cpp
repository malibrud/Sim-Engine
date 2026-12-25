#pragma once
// The drawing as a whole: hit tests, pan and zoom, and what is drawn in which order.
#include "node.cpp"
#include "tips.cpp"
#include "wires.cpp"

// ─── Input ───────────────────────────────────────────────────────────────────

// The setting, port or state of a block on the row under the mouse.
static void find_hot_row( const Item& it, V2 world )
{
    Canvas *c = &g_canvas;
    int row = (int)floorf( world.y - it.y - 2 ), left = -1, right = -1;
    if ( row < 0 ) return;
    if ( row < it.slots.count ) { c->hot_slot = row; return; }
    for ( int p = 0; p < it.in.count; ++p )  if ( it.in[p].row == row )  left  = p * 2;
    for ( int p = 0; p < it.out.count; ++p ) if ( it.out[p].row == row ) right = p * 2 + 1;
    int state = row - it.slots.count - it.port_rows;
    if ( state >= it.states.count ) state = -1;
    // An output shares its row with an input or a state: whichever half the mouse is in.
    if ( right >= 0 && ( ( left < 0 && state < 0 ) || world.x > it.x + it.w * 0.5f ) ) c->hot_port = right;
    else if ( state >= 0 ) c->hot_state = state;
    else c->hot_port = left;
}
static void find_hot( const Doc *d, V2 world )
{
    Canvas *c = &g_canvas;
    canvas_cool();
    float u = unit_px( c->cam.zoom );
    for ( int i = d->items.count - 1; i >= 0 && c->hot_item < 0; --i )
        if ( rect_has( rect_grow( item_rect( d->items[i] ), 4 / u ), world ) ) c->hot_item = i;
    if ( c->hot_item >= 0 )
    {
        const Item& it = d->items[c->hot_item];
        if ( it.kind == ITEM_BLOCK && u >= NAMES_ONLY * g_ui.scale ) find_hot_row( it, world );
    }
    else
    {
        float best = 6 * g_ui.scale / u;
        for ( int w = 0; w < d->wires.count; ++w )
        {
            if ( !rect_has( rect_grow( c->paths[w].box, best ), world ) ) continue;
            float dist = dist_to_wire( world, c->paths[w] );
            if ( dist < best ) { best = dist; c->hot_wire = w; }
        }
    }
    for ( int g = 0; g < d->groups.count; ++g )
    {
        Rect title = group_rect( d->groups[g] );
        title.y1 = title.y0 + 1.6f;
        if ( rect_has( title, world ) ) c->hot_group = g;
    }
}

// The innermost group around a point, or -1.
static int group_at( const Doc *d, V2 world )
{
    int in = -1;
    for ( int g = 0; g < d->groups.count; ++g )             // a group comes before those inside it
        if ( rect_has( group_rect( d->groups[g] ), world ) ) in = g;
    return in;
}

static void move_camera( const Box *box, const Signal& s )
{
    Canvas *c = &g_canvas;
    if ( g_ui.wheel_hot == box->key && ( g_ui.wheel_y != 0 || g_ui.wheel_x != 0 ) )
    {
        bool shift = os_mods() & MOD_SHIFT;
        if ( shift || g_ui.wheel_x != 0 )
        {
            c->to.at.x += ( g_ui.wheel_x - ( shift ? g_ui.wheel_y : 0 ) ) * 90 * g_ui.scale / unit_px( c->cam.zoom );
            c->anchored = false;
        }
        else
        {
            c->anchor = g_ui.mouse;
            c->anchor_world = to_world( g_ui.mouse );
            c->to.zoom = clamp_of( c->to.zoom * powf( 1.2f, g_ui.wheel_y ), MIN_ZOOM, 6.f );
            c->anchored = true;
        }
    }
    // Panning follows the hand exactly: no easing between the mouse and the drawing.
    if ( s.dragging )
    {
        c->cam.at = c->cam.at - s.drag * ( 1 / unit_px( c->cam.zoom ) );
        c->to = c->cam;
        c->anchored = false;
        g_ui.cursor = CURSOR_MOVE;
    }
    c->cam.zoom = expf( ui_toward( logf( c->cam.zoom ), logf( c->to.zoom ), 0.0005f ) );
    if ( c->anchored ) c->to.at = c->cam.at = c->anchor_world - ( c->anchor - rect_mid( c->view ) ) * ( 1 / unit_px( c->cam.zoom ) );
    else c->cam.at = { ui_toward( c->cam.at.x, c->to.at.x, 0.002f ), ui_toward( c->cam.at.y, c->to.at.y, 0.002f ) };
}

// Returns an item to open, or -1.
static int canvas_input( const Doc *d, const Box *box )
{
    Canvas *c = &g_canvas;
    Signal s = ui_signal( box );
    move_camera( box, s );
    canvas_cool();
    if ( s.hover && !s.dragging ) find_hot( d, to_world( g_ui.mouse ) );
    if ( s.clicked )
    {
        // The empty part of a group is the group.
        if ( c->hot_item >= 0 )      canvas_select( c->hot_item );
        else if ( c->hot_wire >= 0 ) canvas_select( -1, c->hot_wire );
        else                         canvas_select( -1, -1, group_at( d, to_world( g_ui.mouse ) ) );
    }
    canvas_tip( d );
    return s.double_clicked ? c->hot_item : -1;
}

// ─── Drawing ─────────────────────────────────────────────────────────────────

static void draw_grid()
{
    Canvas *c = &g_canvas;
    if ( c->grid_style == GRID_NONE ) return;
    // One mark every 1, 2, 4... units, whichever keeps them a comfortable distance apart.
    float step = 1, u = unit_px( c->cam.zoom );
    while ( step * u < 16 * g_ui.scale ) step *= 2;
    V2 a = to_world( { c->view.x0, c->view.y0 } ), b = to_world( { c->view.x1, c->view.y1 } );
    float x0 = floorf( a.x / step ) * step, y0 = floorf( a.y / step ) * step;
    if ( c->grid_style == GRID_LINES )
    {
        for ( float x = x0; x <= b.x; x += step ) { float s = floorf( to_screen( { x, 0 } ).x ); d_rect( { s, c->view.y0, s + 1, c->view.y1 }, T().grid ); }
        for ( float y = y0; y <= b.y; y += step ) { float s = floorf( to_screen( { 0, y } ).y ); d_rect( { c->view.x0, s, c->view.x1, s + 1 }, T().grid ); }
        return;
    }
    float r = max_of( 1.f, floorf( T().grid_dot_size * g_ui.scale + 0.5f ) );
    for ( float y = y0; y <= b.y; y += step )
        for ( float x = x0; x <= b.x; x += step )
        {
            V2 p = to_screen( { x, y } );
            p = { floorf( p.x - r * 0.5f + 0.5f ), floorf( p.y - r * 0.5f + 0.5f ) };
            d_rect( { p.x, p.y, p.x + r, p.y + r }, T().grid_dot );
        }
}

// The composite's own edge, and the groups in it.
static void draw_frames( const Doc *d )
{
    Canvas *c = &g_canvas;
    float u = unit_px( c->cam.zoom ), round = T().block_radius * g_ui.scale * 1.5f;
    auto label = [&]( Rect r, Color color, Str s )      // readable when zoomed out, as long as it fits its box
    {
        float size = min_of( max_of( u * layout::GROUP_SIZE, 11 * g_ui.scale ), max_of( u * 1.5f, 6.f ) );
        if ( size > 5 ) d_text_in( FONT_BOLD, size, { r.x0 + u * 0.8f, r.y0 + u * 0.2f, r.x1 - u * 0.3f, r.y0 + u * 1.7f }, color, s );
    };
    if ( d->composite )
    {
        Rect r = screen_rect( d->frame );
        d_box( r, T().frame_bg, T().frame_line, round, max_of( 1.f, floorf( T().block_border * 1.5f * g_ui.scale + 0.5f ) ) );
        label( r, T().block_text, d->name );
    }
    for ( int g = 0; g < d->groups.count; ++g )
    {
        Rect r = screen_rect( group_rect( d->groups[g] ) );
        if ( !rect_touch( r, c->view ) ) continue;
        d_box( r, T().group_bg, c->sel_group == g ? T().select : c->hot_group == g ? T().text_muted : T().group_line, round, max_of( 1.f, floorf( g_ui.scale ) ) );
        label( r, T().group_text, d->groups[g].label );
    }
}

// What the reader is looking at: an item, or part of one, or a wire.
struct Focus { int item, wire; };
enum Lit { LIT_NO, LIT_IN, LIT_OUT, LIT_SELF };
static Lit wire_lit( const Wire& x, int index, Focus f )
{
    const Canvas *c = &g_canvas;
    if ( index == f.wire ) return LIT_SELF;
    if ( f.item < 0 ) return LIT_NO;
    bool in = x.dst == f.item, out = x.src == f.item;
    if ( c->hot_item == f.item && c->hot_slot >= 0 )        // a row under the mouse narrows it
    {
        in  = in && x.sets && x.dst_port == c->hot_slot;
        out = false;
    }
    else if ( c->hot_item == f.item && c->hot_port >= 0 )
    {
        bool output = c->hot_port & 1;
        in  = in && !x.sets && !output && x.dst_port == c->hot_port / 2;
        out = out && output && x.src_port == c->hot_port / 2;
    }
    return in ? LIT_IN : out ? LIT_OUT : LIT_NO;
}

struct LitWire { int wire; Color color; };
// The lit ones over the rest. Marks the items at their ends, and returns them.
static Array<LitWire> draw_wires( const Doc *d, Focus focus, float width, float others, Attention *attention )
{
    Canvas *c = &g_canvas;
    Array<LitWire> lit_wires = {};
    for ( int pass = 0; pass < 2; ++pass )
        for ( int w = 0; w < d->wires.count; ++w )
        {
            const Wire& x = d->wires[w];
            Lit lit = wire_lit( x, w, focus );
            if ( ( lit != LIT_NO ) != ( pass == 1 ) ) continue;
            if ( lit ) attention[x.src] = attention[x.dst] = ATT_NEAR;
            const WirePath& p = c->paths[w];
            if ( p.whole.pts.count < 2 || !rect_touch( rect_grow( screen_rect( p.box ), 8 ), c->view ) ) continue;
            Color plain = d->items[x.src].kind == ITEM_SETTING ? T().wire_setting : T().wire;
            Color color = x.bad_units ? T().error : lit == LIT_SELF ? T().select : lit == LIT_IN ? T().wire_in : lit == LIT_OUT ? T().wire_out : plain;
            if ( lit ) push( ui_arena(), &lit_wires, LitWire{ w, color } );
            else color = color_fade( color, others );
            float thick = lit ? width * 1.5f : width;
            if ( !lit && !x.bad_units ) draw_wire( p.own, thick, color, x.sets );
            else if ( !x.sets ) draw_wire( p.whole, thick, color );
            else
            {
                draw_wire( p.trunk, thick, color );
                draw_wire( p.tail, thick, color, true );
            }
        }
    return lit_wires;
}

static void draw_dots( const Doc *d, const Array<LitWire>& lit, float width, float others )
{
    Canvas *c = &g_canvas;
    float port = port_px();
    for ( int i = 0; i < c->dots.count; ++i )
    {
        const Dot& dot = c->dots[i];
        V2 p = to_screen( dot.at );
        if ( !rect_has( rect_grow( c->view, port ), p ) ) continue;
        // Opaque even when dimmed, so the line does not show through. A branch on a lit wire
        // takes the wire's color; one on the edge of a group looks like the edge of a block.
        bool branch = dot.group < 0;
        Color plain = branch ? dot.setting ? T().wire_setting : T().wire : dot.setting ? T().setting : T().port;
        Color color = color_mix( T().canvas_bg, plain, others );
        for ( int k = 0; k < lit.count; ++k )
            if ( d->wires[lit[k].wire].net == dot.net && dist_to_wire( dot.at, c->paths[lit[k].wire] ) < 0.02f ) color = branch ? lit[k].color : plain;
        if ( !branch && dot.setting ) draw_square( p, color, false, port );
        else draw_port( p, color, false, branch ? width * 3.4f : port );
    }
}

static void canvas_draw( Box *b )
{
    Canvas *c = &g_canvas;
    const Doc *d = (const Doc *)b->user;
    c->view = b->rect;
    draw_grid();
    if ( !d || !d->items.count ) return;
    canvas_build( d );
    draw_frames( d );

    bool selected = c->sel_item >= 0 || c->sel_wire >= 0;
    Focus focus = { c->sel_item >= 0 ? c->sel_item : c->sel_wire < 0 ? c->hot_item : -1, c->sel_wire >= 0 ? c->sel_wire : c->hot_wire };
    c->fade = ui_toward( c->fade, selected ? 1.f : 0.f );
    float others = 1 - ( 1 - T().fade_others ) * c->fade;
    float width = clamp_of( T().wire_width * g_ui.scale * powf( c->cam.zoom, 0.6f ), 0.6f, 5.f * g_ui.scale );

    Attention *attention = push_array<Attention>( ui_arena(), d->items.count );
    Array<LitWire> lit = draw_wires( d, focus, width, others, attention );
    if ( unit_px( c->cam.zoom ) > 7 ) draw_dots( d, lit, width, others );
    // There is no line between two settings on the edge.
    for ( int i = 0; focus.item >= 0 && d->composite && c->hot_port < 0 && i < d->uses.count; ++i )
    {
        if ( d->uses[i].from == focus.item ) attention[d->uses[i].to] = ATT_FED;
        if ( d->uses[i].to == focus.item )   attention[d->uses[i].from] = ATT_FEEDS;
    }
    if ( focus.item >= 0 ) attention[focus.item] = ATT_NEAR;
    for ( int i = 0; i < d->items.count; ++i ) draw_item( d, i, attention[i] ? 1.f : others, attention[i] );
}
