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
    for ( int raised = 1; raised >= 0; --raised )           // from the top one down, as they are drawn
        for ( int i = d->items.count - 1; i >= 0 && c->hot_item < 0; --i )
            if ( d->items[i].raised == !!raised && rect_has( rect_grow( item_rect( d->items[i] ), 4 / u ), world ) ) c->hot_item = i;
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
        if ( rect_has( title, world ) && ( c->hot_group < 0 || d->groups[g].raised >= d->groups[c->hot_group].raised ) ) c->hot_group = g;
    }
    // The title is what the group is held by, so a wire that passes there does not get in the way.
    if ( c->hot_group >= 0 ) c->hot_wire = -1;
}

// The innermost group around a point, or -1.
static int group_at( const Doc *d, V2 world )
{
    int in = -1;
    for ( int g = 0; g < d->groups.count; ++g )             // a group comes before those inside it
        if ( rect_has( group_rect( d->groups[g] ), world ) ) in = g;
    return in;
}

static void move_camera( const Box *box, const Signal& s, bool pan )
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
    if ( pan )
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

// ─── Dragging blocks ─────────────────────────────────────────────────────────

// What is dragged comes to the top, and stays there until something else is.
static void begin_move( Doc *d )
{
    Canvas *c = &g_canvas;
    arena_reset( &c->move_arena );
    c->moving = {};
    c->moving_from = {};
    c->moved_by = {};
    for ( int g = 0; g < d->groups.count; ++g ) d->groups[g].raised = c->press_item < 0 && follow::group_has( d, c->press_group, g );
    for ( int i = 0; i < d->items.count; ++i )
    {
        Item& it = d->items[i];
        it.raised = false;
        if ( it.kind != ITEM_BLOCK ) continue;
        // All of the selection when the press was on part of it, else that one block.
        bool take = c->press_item < 0 ? in_group( d, i, c->press_group ) : i == c->press_item || ( c->many.count && canvas_picked( c->press_item ) && canvas_picked( i ) );
        if ( !take ) continue;
        it.raised = true;
        push( &c->move_arena, &c->moving, i );
        push( &c->move_arena, &c->moving_from, V2{ it.x, it.y } );
    }
}
// Follows the mouse in whole squares. From the first one on, every block has a place of its own.
static void keep_moving( Doc *d )
{
    Canvas *c = &g_canvas;
    g_ui.cursor = CURSOR_MOVE;
    V2 by = to_world( g_ui.mouse ) - c->press_world;
    by = { floorf( by.x + 0.5f ), floorf( by.y + 0.5f ) };
    if ( by.x == c->moved_by.x && by.y == c->moved_by.y ) return;
    c->moved_by = by;
    for ( int i = 0; i < d->items.count; ++i ) d->items[i].placed |= d->items[i].kind == ITEM_BLOCK;
    for ( int i = 0; i < c->moving.count; ++i )
    {
        Item *it = &d->items[c->moving[i]];
        it->x = c->moving_from[i].x + by.x;
        it->y = c->moving_from[i].y + by.y;
    }
    // All of it while that is quick, or else in part until it is put down.
    doc_follow( d, d->placed && d->layout_ms > 40 );
}
static bool canvas_moving() { return g_canvas.press == Canvas::PRESS_MOVE; }
// Lets go without keeping it. The caller puts the drawing back.
static void canvas_drop_move()
{
    g_canvas.press = Canvas::PRESS_SPENT;
}
static Rect box_picked() { return rect_of( g_canvas.press_world, to_world( g_ui.mouse ) ); }
static bool in_box( const Item& it, Rect box ) { return it.kind == ITEM_BLOCK && rect_touch( box, item_rect( it ) ); }
static void end_box( const Doc *d )
{
    Rect r = box_picked();
    for ( int i = 0; i < d->items.count; ++i )
        if ( in_box( d->items[i], r ) && !canvas_picked( i ) ) canvas_toggle( i );
}

// What a press turns into once the mouse has moved: carrying blocks, a box around some, or
// carrying the whole drawing. Returns true when blocks were put down somewhere else.
static bool follow_press( Doc *d, const Signal& s, bool editable )
{
    Canvas *c = &g_canvas;
    if ( s.dragging && c->press == Canvas::PRESS_NONE )
    {
        bool left = g_ui.active_button == MOUSE_LEFT, on_blocks = c->press_item >= 0 || c->press_group >= 0;
        c->press = left && ( os_mods() & MOD_SHIFT ) && c->press_item < 0 ? Canvas::PRESS_BOX : left && on_blocks && editable ? Canvas::PRESS_MOVE : Canvas::PRESS_PAN;
        if ( c->press == Canvas::PRESS_MOVE ) begin_move( d );
    }
    if ( s.down )
    {
        if ( c->press == Canvas::PRESS_MOVE ) keep_moving( d );
        return false;
    }
    if ( c->press == Canvas::PRESS_MOVE ) { g_ui.tip_hold = true; g_ui.tip_held_at = g_ui.mouse; }
    bool moved = c->press == Canvas::PRESS_MOVE && ( c->moved_by.x != 0 || c->moved_by.y != 0 );
    if ( c->press == Canvas::PRESS_BOX ) end_box( d );
    c->press = Canvas::PRESS_NONE;
    return moved;
}

struct CanvasAsk { int open; bool moved; };     // an item to open or -1; blocks to write down
static CanvasAsk canvas_input( Doc *d, const Box *box, bool editable )
{
    Canvas *c = &g_canvas;
    Signal s = ui_signal( box );
    bool moved = follow_press( d, s, editable && d->composite && !d->unreadable );
    move_camera( box, s, s.dragging && c->press == Canvas::PRESS_PAN );
    canvas_cool();
    if ( s.hover && !s.dragging ) find_hot( d, to_world( g_ui.mouse ) );
    if ( s.pressed )
    {
        c->press_world = to_world( g_ui.mouse );
        c->press_item  = c->hot_item >= 0 && d->items[c->hot_item].kind == ITEM_BLOCK ? c->hot_item : -1;
        c->press_group = c->hot_item >= 0 ? -1 : c->hot_group;
    }
    if ( s.clicked && ( os_mods() & ( MOD_CTRL | MOD_SHIFT ) ) )
    {
        if ( c->hot_item >= 0 && d->items[c->hot_item].kind == ITEM_BLOCK ) canvas_toggle( c->hot_item );
    }
    else if ( s.clicked )
    {
        // The empty part of a group is the group.
        if ( c->hot_item >= 0 )      canvas_select( c->hot_item );
        else if ( c->hot_wire >= 0 ) canvas_select( -1, c->hot_wire );
        else                         canvas_select( -1, -1, group_at( d, to_world( g_ui.mouse ) ) );
    }
    canvas_tip( d );
    return { s.double_clicked ? c->hot_item : -1, moved };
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
static void draw_frames( const Doc *d, float others )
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
    for ( int raised = 0; raised < 2; ++raised )
        for ( int g = 0; g < d->groups.count; ++g )
        {
            const Group& G = d->groups[g];
            Rect r = screen_rect( group_rect( G ) );
            if ( G.raised != !!raised || !rect_touch( r, c->view ) || !G.w ) continue;
            float line = max_of( 1.f, floorf( g_ui.scale ) );
            d_box( r, T().group_bg, c->sel_group == g ? T().select : G.overlaps ? color_fade( T().warn, others ) : c->hot_group == g ? T().text_muted : T().group_line, round, G.overlaps ? line * 2 : line );
            label( r, T().group_text, G.label );
        }
}

// What the reader is looking at: an item, or part of one, or several, or a wire.
struct Focus
{
    int   item, wire;           // -1: none. `item` only when it is a single one
    bool *has;                  // by item: whether it is one of them
};
// INSIDE: from one of several to another. It shows, in its own color, so that what comes in and
// what goes out of all of them together stands out.
enum Lit { LIT_NO, LIT_INSIDE, LIT_IN, LIT_OUT, LIT_SELF };
// What is in the hand comes first, then what is selected, then what is under the mouse.
static Focus focus_of( const Doc *d )
{
    const Canvas *c = &g_canvas;
    Focus f = { -1, c->sel_wire >= 0 ? c->sel_wire : c->hot_wire, push_array<bool>( ui_arena(), d->items.count ) };
    int group = -1;
    if ( canvas_moving() )
    {
        for ( int i = 0; i < c->moving.count; ++i ) f.has[c->moving[i]] = true;
        if ( c->moving.count == 1 ) f.item = c->moving[0];
        f.wire = -1;
    }
    else if ( c->press == Canvas::PRESS_BOX )               // what letting go now would select
    {
        Rect r = box_picked();
        for ( int i = 0; i < d->items.count; ++i ) f.has[i] = canvas_picked( i ) || in_box( d->items[i], r );
        f.wire = -1;
    }
    else if ( c->many.count )      for ( int i = 0; i < c->many.count; ++i ) f.has[c->many[i]] = true;
    else if ( c->sel_item >= 0 )   f.item = c->sel_item;
    else if ( c->sel_group >= 0 )  group = c->sel_group;
    else if ( c->sel_wire >= 0 )   return f;
    else if ( c->hot_item >= 0 )   f.item = c->hot_item;
    else                           group = c->hot_group;
    if ( f.item >= 0 ) f.has[f.item] = true;
    for ( int i = 0; group >= 0 && i < d->items.count; ++i ) f.has[i] = in_group( d, i, group );
    return f;
}
static Lit wire_lit( const Wire& x, int index, Focus f )
{
    const Canvas *c = &g_canvas;
    if ( index == f.wire ) return LIT_SELF;
    bool in = f.has[x.dst], out = f.has[x.src];
    if ( f.item < 0 ) return in && out ? LIT_INSIDE : in ? LIT_IN : out ? LIT_OUT : LIT_NO;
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
            if ( ( lit > LIT_INSIDE ) != ( pass == 1 ) ) continue;
            if ( lit ) attention[x.src] = attention[x.dst] = ATT_NEAR;
            const WirePath& p = c->paths[w];
            if ( p.whole.pts.count < 2 || !rect_touch( rect_grow( screen_rect( p.box ), 8 ), c->view ) ) continue;
            Color plain = d->items[x.src].kind == ITEM_SETTING ? T().wire_setting : T().wire;
            Color color = x.bad_units ? T().error : lit == LIT_SELF ? T().select : lit == LIT_IN ? T().wire_in : lit == LIT_OUT ? T().wire_out : plain;
            if ( lit ) push( ui_arena(), &lit_wires, LitWire{ w, color } );
            else color = color_fade( color, others );
            float thick = lit > LIT_INSIDE ? width * 1.5f : width;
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

// What the mouse and the keys do, quietly in the lower left corner. Part of the grid: wires
// go over it, and it makes way for blocks and groups.
static void draw_hints( const Doc *d )
{
    Canvas *c = &g_canvas;
    struct Hint { const char *keys, *what; bool editing; };
    static const Hint HINTS[] = {
        { "Wheel",        "zoom" },
        { "Drag",         "pan" },
        { "Drag a block", "move it, or a group by its title", true },
        { "Click",        "select, trace its wires" },
        { "Ctrl+click",   "select one more" },
        { "Shift+drag",   "select with a box" },
        { "Double-click", "go inside, Backspace back" },
        { "Esc",          "cancel a drag, or clear", true },
        { "Ctrl+Z",       "undo, Ctrl+Shift+Z redo", true },
        { "F",            "fit all" },
        { "H",            "hide this" },
    };
    bool editing = d->composite && !d->library;
    float size = S( T().small_size - 1 ), row = floorf( size * 1.55f ), gap = S( 12 ), pad = S( 8 ), keys = 0, what = 0;
    int rows = 0;
    for ( const Hint& h : HINTS )
    {
        if ( h.editing && !editing ) continue;
        keys = max_of( keys, text_width( FONT_UI, size, str( h.keys ) ) );
        what = max_of( what, text_width( FONT_UI, size, str( h.what ) ) );
        ++rows;
    }
    Rect r = { c->view.x0 + pad, c->view.y1 - pad * 3 - rows * row, c->view.x0 + pad * 3 + keys + gap + what, c->view.y1 - pad };
    bool room = rect_w( r ) < rect_w( c->view ) * 0.6f && r.y1 - r.y0 < ( c->view.y1 - c->view.y0 ) * 0.6f;
    bool free = c->hints && room;
    for ( int i = 0; free && i < d->items.count; ++i )  free = !rect_touch( r, screen_rect( item_rect( d->items[i] ) ) );
    for ( int g = 0; free && g < d->groups.count; ++g ) free = !rect_touch( r, screen_rect( group_rect( d->groups[g] ) ) );
    c->hints_seen = ui_toward( c->hints_seen, free ? 1.f : 0.f );
    if ( c->hints_seen < 0.01f ) return;
    d_rect( r, color_fade( T().canvas_bg, c->hints_seen ) );                             // no dots between the letters
    float y = r.y0 + pad;
    for ( const Hint& h : HINTS )
    {
        if ( h.editing && !editing ) continue;
        float x = r.x0 + pad;
        d_text_in( FONT_UI, size, { x, y, x + keys + 1, y + row }, color_fade( T().text_muted, 0.85f * c->hints_seen ), str( h.keys ) );
        d_text_in( FONT_UI, size, { x + keys + gap, y, r.x1, y + row }, color_fade( T().text_muted, 0.55f * c->hints_seen ), str( h.what ) );
        y += row;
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
    draw_hints( d );

    // While blocks are carried the rest stays lit: it is what they are being lined up with.
    bool selected = ( c->sel_item >= 0 || c->sel_wire >= 0 || c->sel_group >= 0 || c->many.count || c->press == Canvas::PRESS_BOX ) && !canvas_moving();
    Focus focus = focus_of( d );
    c->fade = ui_toward( c->fade, selected ? 1.f : 0.f );
    float others = 1 - ( 1 - T().fade_others ) * c->fade;
    draw_frames( d, others );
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
    for ( int i = 0; i < d->items.count; ++i ) if ( focus.has[i] ) attention[i] = ATT_NEAR;
    for ( int raised = 0; raised < 2; ++raised )
        for ( int i = 0; i < d->items.count; ++i ) if ( d->items[i].raised == !!raised ) draw_item( d, i, attention[i] ? 1.f : others, attention[i] );
    if ( d->composite ) draw_edge_headings( d, others );
    if ( c->press == Canvas::PRESS_BOX ) d_box( screen_rect( box_picked() ), color_fade( T().select, 0.08f ), T().select, 0, max_of( 1.f, floorf( g_ui.scale ) ) );
}
