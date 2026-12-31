#pragma once
// The drawing as a whole: hit tests, pan and zoom, and what is drawn in which order.
#include "node.cpp"
#include "tips.cpp"
#include "wires.cpp"

// ─── Input ───────────────────────────────────────────────────────────────────

// How near the mouse has to be to a port to take hold of it, in grid units.
static float hold_reach() { return max_of( port_px() * 0.9f, 7 * g_ui.scale ) / unit_px( g_canvas.cam.zoom ); }
static bool on_mark( const Doc *d, End e )              // the mouse is, and not only on its name
{
    V2 by = end_at( d, e ) - to_world( g_ui.mouse );
    return sqrtf( by.x * by.x + by.y * by.y ) < hold_reach();
}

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
static void find_hot( const Doc *d, V2 world, bool editable )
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
    // A port can be taken hold of when it can be seen: on a block, its mark; on the edge, its name too.
    if ( !editable || c->stale || !edge_named( u ) ) return;
    if ( c->hot_item < 0 )
        for ( ItemKind kind : { ITEM_SETTING, ITEM_INPUT, ITEM_OUTPUT, ITEM_STATE } )
            if ( ( kind != ITEM_STATE || d->leaf ) && rect_has( edge_heading( d, kind ).all, to_screen( world ) ) ) { c->hot_end = new_end( kind ); c->hot_wire = c->hot_group = -1; return; }
    if ( !d->composite || ( c->hot_group >= 0 && c->hot_item < 0 ) ) return;        // a leaf has no wires
    if ( c->hot_item >= 0 && d->items[c->hot_item].kind != ITEM_BLOCK )
    {
        if ( can_hold( d->items[c->hot_item] ) ) c->hot_end = { c->hot_item, 0, d->items[c->hot_item].kind != ITEM_OUTPUT };
        return;
    }
    End port = port_near( d, world, hold_reach(), c->hot_item );
    c->hot_value = c->hot_slot >= 0 && port.item < 0 && rect_has( rect_grow( value_rect( d->items[c->hot_item], c->hot_slot ), 1 ), to_screen( world ) );
    if ( const Item *it = c->hot_item >= 0 ? &d->items[c->hot_item] : nullptr; it && it->unit_names.n && !it->missing )
        c->hot_units = port.item < 0 && rect_has( rect_grow( units_rect( *it ), 1 ), to_screen( world ) );
    if ( port.item >= 0 && ( u >= NAMES_ONLY * g_ui.scale || d->items[port.item].kind != ITEM_BLOCK ) ) c->hot_end = port;
}

// The innermost group around a point, or -1. Not one that is being carried itself.
static int group_at( const Doc *d, V2 world )
{
    int in = -1;
    for ( int g = 0; g < d->groups.count; ++g )             // a group comes before those inside it
        if ( ( !d->held || d->held[g] ) && rect_has( group_rect( d->groups[g] ), world ) ) in = g;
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
// Blocks belong to the group they are let go over: the one under the mouse, not under the block,
// so that it is plain which. Until then the boxes of the groups they are in hold still, or a box
// would follow its block and there would be no way out. A group dragged by its title keeps its
// blocks. With Ctrl held at the start the blocks stay and copies of them are what is carried, or a
// copy of the whole group when it was its title.

static bool canvas_moving() { return g_canvas.press == Canvas::PRESS_MOVE; }
static bool canvas_copying() { return g_canvas.press == Canvas::PRESS_COPY; }
static bool canvas_busy() { return canvas_moving() || canvas_copying() || canvas_wiring(); }       // something is in the hand

// What is dragged comes to the top, and stays there until something else is.
static void begin_move( Doc *d )
{
    Canvas *c = &g_canvas;
    arena_reset( &c->move_arena );
    c->moving = {};
    c->moving_from = {};
    c->moved_by = {};
    c->drop_new = false;
    c->by_title = c->press_item < 0;
    c->drop_group = c->drop_home = c->by_title ? -1 : d->items[c->press_item].group;
    d->held = nullptr;
    const bool copy = canvas_copying();
    if ( !copy ) for ( int g = 0; g < d->groups.count; ++g ) d->groups[g].raised = c->press_item < 0 && follow::group_has( d, c->press_group, g );
    for ( int i = 0; i < d->items.count; ++i )
    {
        Item& it = d->items[i];
        it.from_group = it.group;
        if ( !copy ) it.raised = false;
        if ( it.kind != ITEM_BLOCK ) continue;
        // All of the selection when the press was on part of it, else that one block.
        bool take = c->press_item < 0 ? in_group( d, i, c->press_group ) : i == c->press_item || ( c->many.count && canvas_picked( c->press_item ) && canvas_picked( i ) );
        if ( !take ) continue;
        if ( !copy ) it.raised = true;
        push( &c->move_arena, &c->moving, i );
        push( &c->move_arena, &c->moving_from, V2{ it.x, it.y } );
    }
    if ( c->by_title || copy ) return;
    // Of several blocks, a group they are all of goes along whole. A single one leaves its group.
    d->held = push_array<bool>( &c->move_arena, d->groups.count );
    for ( int g = 0; g < d->groups.count; ++g )
    {
        int in = 0, left = 0;
        for ( int i = 0; i < d->items.count; ++i ) if ( d->items[i].kind == ITEM_BLOCK && in_group( d, i, g ) ) ++( d->items[i].raised ? in : left );
        d->held[g] = !in || left || c->moving.count == 1;
    }
    while ( c->drop_home >= 0 && !d->held[c->drop_home] ) c->drop_home = d->groups[c->drop_home].parent;
    c->drop_group = c->drop_home;
}
// Follows the mouse in whole squares. From the first one on, every block has a place of its own.
static void keep_moving( Doc *d )
{
    Canvas *c = &g_canvas;
    g_ui.cursor = CURSOR_MOVE;
    V2 by = to_world( g_ui.mouse ) - c->press_world;
    by = { floorf( by.x + 0.5f ), floorf( by.y + 0.5f ) };
    int over = c->by_title && !canvas_copying() ? -1 : group_at( d, to_world( g_ui.mouse ) );
    // A copy of a group does not go into the group itself: still over that, it goes beside it.
    if ( c->by_title && over >= 0 && follow::group_has( d, c->press_group, over ) ) over = d->groups[c->press_group].parent;
    if ( by.x == c->moved_by.x && by.y == c->moved_by.y && over == c->drop_group ) return;
    c->moved_by = by;
    c->drop_group = over;
    c->drop_new = !c->by_title && over != c->drop_home;
    if ( canvas_copying() ) return;
    for ( int i = 0; i < d->items.count; ++i ) d->items[i].placed |= d->items[i].kind == ITEM_BLOCK;
    for ( int i = 0; i < c->moving.count; ++i )
    {
        Item *it = &d->items[c->moving[i]];
        it->x = c->moving_from[i].x + by.x;
        it->y = c->moving_from[i].y + by.y;
        if ( d->held && ( it->from_group < 0 || d->held[it->from_group] ) ) it->group = c->drop_new ? over : it->from_group;
    }
    // All of it while that is quick, or else in part until it is put down.
    doc_follow( d, d->placed && d->layout_ms > 40 );
}
// Lets go without keeping it. The caller puts moved blocks back.
static void canvas_let_go()
{
    g_canvas.press = Canvas::PRESS_SPENT;
    g_canvas.carried = false;
}
static Rect box_picked() { return rect_of( g_canvas.press_world, to_world( g_ui.mouse ) ); }
static bool in_box( const Item& it, Rect box ) { return it.kind == ITEM_BLOCK && rect_touch( box, item_rect( it ) ); }
static void end_box( const Doc *d )
{
    Rect r = box_picked();
    for ( int i = 0; i < d->items.count; ++i )
        if ( in_box( d->items[i], r ) && !canvas_picked( i ) ) canvas_toggle( i );
}

// A wire that is carried: a click on a port it can go to ends it, one on the port it came from
// puts it back, and any other is a miss. A click may connect only what can be seen: far out,
// where a block is but its name, it does nothing.
static void carry_wire( const Doc *d, const Signal& s, WireAsk *wired )
{
    Canvas *c = &g_canvas;
    float u = unit_px( c->cam.zoom );
    c->wire_drop = c->wire_not = { -1, 0, false };
    if ( !s.hover || s.dragging ) return;
    find_hot( d, to_world( g_ui.mouse ), false );
    aim_wire( d, hold_reach(), false );
    if ( c->wire_drop.item >= 0 && !( d->items[c->wire_drop.item].kind == ITEM_BLOCK ? u >= NAMES_ONLY * g_ui.scale : edge_named( u ) ) ) c->wire_drop = { -1, 0, false };
    if ( is_end( c->wire_drop ) ) g_ui.cursor = CURSOR_HAND;
    if ( !s.clicked ) return;
    if ( is_end( c->wire_drop ) ) *wired = end_wire( d );
    else if ( !on_mark( d, c->wire_end ) ) return;
    c->carried = false;
    g_ui.tip_hold = true;
    g_ui.tip_held_at = g_ui.mouse;
}

// What a press turns into once the mouse has moved: carrying blocks, a box around some, or
// carrying the whole drawing, or a wire from a port. Returns true when blocks were put down
// somewhere else, or copies of them, and in `wired` what to do about a wire.
static bool follow_press( Doc *d, const Signal& s, bool editable, WireAsk *wired )
{
    Canvas *c = &g_canvas;
    if ( s.dragging && c->press == Canvas::PRESS_NONE )
    {
        bool left = g_ui.active_button == MOUSE_LEFT, on_blocks = c->press_item >= 0 || c->press_group >= 0;
        c->press = c->carried ? Canvas::PRESS_PAN : left && editable && d->composite && is_end( c->press_end ) ? Canvas::PRESS_WIRE : left && ( os_mods() & MOD_SHIFT ) && c->press_item < 0 ? Canvas::PRESS_BOX : left && on_blocks && editable ? ( os_mods() & MOD_CTRL ? Canvas::PRESS_COPY : Canvas::PRESS_MOVE ) : Canvas::PRESS_PAN;
        if ( canvas_moving() || canvas_copying() ) begin_move( d );
        if ( c->press == Canvas::PRESS_WIRE ) begin_wire( d, c->press_end );
    }
    if ( s.down )
    {
        if ( canvas_moving() || canvas_copying() ) keep_moving( d );
        if ( c->press == Canvas::PRESS_WIRE )
        {
            find_hot( d, to_world( g_ui.mouse ), false );
            aim_wire( d, max_of( 12 * g_ui.scale / unit_px( c->cam.zoom ), 0.7f ), true );
            g_ui.cursor = CURSOR_HAND;
        }
        return false;
    }
    if ( c->press == Canvas::PRESS_WIRE ) *wired = end_wire( d );
    if ( canvas_moving() || canvas_copying() || c->press == Canvas::PRESS_WIRE ) { g_ui.tip_hold = true; g_ui.tip_held_at = g_ui.mouse; }
    c->copied = canvas_copying();
    d->held = nullptr;                      // the boxes fit their blocks again
    bool moved = ( canvas_moving() || canvas_copying() ) && ( c->moved_by.x != 0 || c->moved_by.y != 0 );
    if ( c->press == Canvas::PRESS_BOX ) end_box( d );
    c->press = Canvas::PRESS_NONE;
    return moved;
}

// An item to open or -1; blocks or a wire to write down; the list on the edge to add to, by hand;
// the setting of a block to type a value for.
// `give`: the setting of a block to type a value for, or, when it is no setting, the block to type units for.
// Or the input that a value is on, to type another.
struct CanvasAsk { int open; bool moved; WireAsk wired; End add, give; bool put = false; };
static CanvasAsk canvas_input( Doc *d, const Box *box, bool editable )
{
    Canvas *c = &g_canvas;
    Signal s = ui_signal( box );
    editable = c->heads = editable && has_edge( d ) && !d->unreadable;
    WireAsk wired = {};
    const End none = { NO_ITEM, 0, false };
    bool moved = follow_press( d, s, editable, &wired ), carried = c->carried;
    // The first click of a double one took hold of a port. It was the block that was meant.
    int inside = carried && s.double_clicked && c->press_end.item >= 0 && on_mark( d, c->press_end ) ? c->press_end.item : -1;
    if ( carried ) carry_wire( d, s, &wired );
    move_camera( box, s, s.dragging && c->press == Canvas::PRESS_PAN );
    canvas_cool();
    if ( s.hover && !s.dragging && !carried ) find_hot( d, to_world( g_ui.mouse ), editable );
    if ( is_end( c->hot_end ) ) g_ui.cursor = CURSOR_HAND;
    if ( c->hot_value || c->hot_units || ( editable && c->hot_item >= 0 && d->items[c->hot_item].kind == ITEM_VALUE ) ) g_ui.cursor = CURSOR_TEXT;
    if ( s.pressed )
    {
        c->press_world = to_world( g_ui.mouse );
        c->press_item  = c->hot_item >= 0 && d->items[c->hot_item].kind == ITEM_BLOCK ? c->hot_item : -1;
        c->press_group = c->hot_item >= 0 ? -1 : c->hot_group;
        c->press_end   = os_mods() & ( MOD_CTRL | MOD_SHIFT ) ? End{ -1, 0, false } : c->hot_end;
    }
    if ( carried ) return { inside, moved, wired, none, none };
    if ( s.clicked && is_new( c->press_end ) && same_end( c->press_end, c->hot_end ) ) return { -1, moved, wired, c->press_end, none };
    if ( s.clicked && c->press_end.item >= 0 && c->hot_end.item >= 0 && on_mark( d, c->press_end ) )
    {
        begin_wire( d, c->press_end );
        c->carried = true;
        return { -1, moved, wired, none, none };
    }
    if ( s.clicked && ( c->hot_value || c->hot_units ) && !( os_mods() & ( MOD_CTRL | MOD_SHIFT ) ) )
    {
        canvas_select( c->hot_item );
        return { -1, moved, wired, none, { c->hot_item, c->hot_units ? 0 : -1 - c->hot_slot, false } };
    }
    if ( s.clicked && editable && !d->leaf && c->hot_item >= 0 && d->items[c->hot_item].kind == ITEM_VALUE && !( os_mods() & ( MOD_CTRL | MOD_SHIFT ) ) )
    {
        canvas_select( c->hot_item );
        for ( int w = 0; w < d->wires.count; ++w ) if ( d->wires[w].src == c->hot_item ) return { -1, moved, wired, none, { d->wires[w].dst, d->wires[w].dst_port, false }, true };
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
    return { s.double_clicked ? c->hot_item : -1, moved, wired, none, none };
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

// The group that a block in the hand would go into, when that is not the one it is in.
static int drop_target()
{
    const Canvas *c = &g_canvas;
    if ( c->ghost.n ) return c->hot_group;
    return ( canvas_moving() && c->drop_new ) || canvas_copying() ? c->drop_group : -1;
}
// A title at the top of its box, readable when zoomed out, as long as it fits.
static void draw_title( Rect r, Color color, Str s )
{
    const float u = unit_px( g_canvas.cam.zoom ), size = min_of( max_of( u * layout::GROUP_SIZE, 11 * g_ui.scale ), max_of( u * 1.5f, 6.f ) );
    if ( size > 5 ) d_text_in( FONT_BOLD, size, { r.x0 + u * 0.8f, r.y0 + u * 0.2f, r.x1 - u * 0.3f, r.y0 + u * 1.7f }, color, s );
}
// The composite's own edge, and the groups in it.
static void draw_frames( const Doc *d, float others )
{
    Canvas *c = &g_canvas;
    float round = T().block_radius * g_ui.scale * 1.5f;
    if ( has_edge( d ) )
    {
        Rect r = screen_rect( d->frame );
        d_box( r, T().frame_bg, T().frame_line, round, max_of( 1.f, floorf( T().block_border * 1.5f * g_ui.scale + 0.5f ) ) );
        draw_title( r, T().block_text, d->name );
    }
    if ( d->leaf )
    {
        const Rect r = screen_rect( d->inner );
        const float line = max_of( 1.f, floorf( g_ui.scale ) ), y = to_screen( { 0, d->methods_at - 0.7f } ).y;
        d_box( r, T().block_bg, T().block_line, round * 0.7f, line );
        d_rect( { r.x0 + line, floorf( y ), r.x1 - line, floorf( y ) + line }, T().block_line );
    }
    for ( int raised = 0; raised < 2; ++raised )
        for ( int g = 0; g < d->groups.count; ++g )
        {
            const Group& G = d->groups[g];
            Rect r = screen_rect( group_rect( G ) );
            if ( G.raised != !!raised || !rect_touch( r, c->view ) || !G.w ) continue;
            float line = max_of( 1.f, floorf( g_ui.scale ) );
            bool hand = hand_shown(), overlaps = G.overlaps && !hand;       // orange is for the wire then
            if ( drop_target() == g )            // where what is in the hand would go
            {
                d_box( r, T().group_bg, T().select, round, line * 2 );
                d_box( r, color_fade( T().select, 0.08f ), 0, round, 0 );
                draw_title( r, T().block_text, G.label );
                continue;
            }
            d_box( r, T().group_bg, c->sel_group == g && !hand ? T().select : overlaps ? color_fade( T().warn, others ) : c->hot_group == g ? T().text_muted : T().group_line, round, overlaps ? line * 2 : line );
            draw_title( r, T().group_text, G.label );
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
    if ( hand_shown() ) { f.wire = -1; return f; }          // its own signal: see wire_lit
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
    // Where the signal in the hand goes already.
    if ( hand_shown() ) return c->wire_end.output && x.src == c->wire_end.item && x.src_port == c->wire_end.port ? LIT_OUT : LIT_NO;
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
            if ( ( lit > LIT_INSIDE ) != ( pass == 1 ) || ( hand_shown() && w == c->wire_lifted ) ) continue;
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
        if ( branch && hand_shown() && c->wire_lifted >= 0 && dot.net == d->wires[c->wire_lifted].net ) continue;     // it may have been its
        Color plain = branch ? dot.setting ? T().wire_setting : T().wire : dot.setting ? T().setting : T().port;
        Color color = color_mix( T().canvas_bg, plain, others );
        for ( int k = 0; k < lit.count; ++k )
            if ( d->wires[lit[k].wire].net == dot.net && dist_to_wire( dot.at, c->paths[lit[k].wire] ) < 0.02f ) color = branch ? lit[k].color : plain;
        if ( !branch && dot.setting ) draw_square( p, color, false, port );
        else draw_port( p, color, false, branch ? width * 3.4f : port );
    }
}

// The wire in the hand, along the grid like the others, from its port to the mouse or to the port
// it would go to.
static void draw_hand( const Doc *d, float width )
{
    const Canvas *c = &g_canvas;
    if ( !hand_shown() || ( c->wire_kept && !is_end( c->wire_drop ) ) ) return;
    V2 a = end_at( d, c->wire_end ), b = is_end( c->wire_drop ) ? end_at( d, c->wire_drop ) : to_world( g_ui.mouse );
    if ( !c->wire_end.output ) swap_of( a, b );
    Array<V2> p = {};
    auto to = [&]( float x, float y ) { push( ui_arena(), &p, V2{ x, y } ); };
    to( a.x, a.y );
    if ( b.x - a.x > 2 || fabsf( b.y - a.y ) < 0.01f )
    {
        float x = ( a.x + b.x ) * 0.5f;
        if ( fabsf( b.y - a.y ) >= 0.01f ) { to( x, a.y ); to( x, b.y ); }
    }
    else        // out, back between the two, and in
    {
        float y = ( a.y + b.y ) * 0.5f;
        to( a.x + 1, a.y ); to( a.x + 1, y ); to( b.x - 1, y ); to( b.x - 1, b.y );
    }
    to( b.x, b.y );
    PathPart path = { p, { push_array<bool>( ui_arena(), p.count ), p.count }, 0 };
    Color color = c->wire_drop.item >= 0 && !hand_fits( d, c->wire_drop ) ? T().error : T().select;
    draw_wire( path, width * 1.5f, color );
    if ( !is_end( c->wire_drop ) ) draw_port( to_screen( c->wire_end.output ? b : a ), color, false, port_px() );
    if ( !is_new( c->wire_drop ) ) return;
    // What it would make, as it would be there: a mark on the edge and the name outside.
    const V2 at = to_screen( end_at( d, c->wire_drop ) );
    const Str name = port_of( d, c->wire_end ).name;
    const float u = unit_px( c->cam.zoom ), size = edge_text( u ), gap = edge_gap( u ), w = text_width( FONT_UI, size, name ) + 2, mark = max_of( port_px(), 8 * g_ui.scale ) * 1.4f;
    if ( c->wire_drop.item == NEW_SETTING ) draw_square( at, T().select, false, mark );
    else draw_port( at, T().select, false, mark );
    if ( fabsf( c->wire_drop_at.y - layout::edge_head( d, new_kind( c->wire_drop ) ).y ) < 0.1f ) return;       // the heading is there
    const float x = c->wire_drop.item == NEW_OUTPUT ? at.x + gap : at.x - gap - w;
    d_text_in( FONT_UI, size, { x, at.y - size, x + w, at.y + size }, T().select, name );
}

// Below the mouse, and on the side away from the names of the ports it is going to.
static void draw_hand_words( const Doc *d )
{
    const Canvas *c = &g_canvas;
    if ( !canvas_wiring() || c->press == Canvas::PRESS_PAN || !rect_has( c->view, g_ui.mouse ) ) return;
    HandWords words = hand_words( d );
    float size = S( T().small_size ), row = S( 19 ), pad = S( 8 );
    float w = max_of( toned_width( FONT_UI, size, words.what ), max_of( text_width( FONT_UI, size, words.where ), text_width( FONT_UI, size, words.more ) ) ) + 2 * pad + 2, h = ( words.more.n ? 3 : 2 ) * row + pad;
    float x = c->wire_end.output ? g_ui.mouse.x - S( 16 ) - w : g_ui.mouse.x + S( 16 ), y = g_ui.mouse.y + S( 18 );
    x = floorf( clamp_of( x, c->view.x0 + pad, max_of( c->view.x0 + pad, c->view.x1 - pad - w ) ) );
    if ( y + h > c->view.y1 - pad ) y = g_ui.mouse.y - S( 18 ) - h;
    y = floorf( y );
    d_shadow( { x, y + S( 2 ), x + w, y + h + S( 2 ) }, T().shadow, S( T().ui_radius ), S( 6 ) );
    d_box( { x, y, x + w, y + h }, T().tooltip_bg, T().panel_line, S( T().ui_radius ), max_of( 1.f, floorf( g_ui.scale ) ) );
    y += pad * 0.5f;
    d_toned( FONT_UI, size, { x + pad, y, x + w, y + row }, words.what );
    d_text_in( FONT_UI, size, { x + pad, y + row, x + w, y + 2 * row }, words.bad ? T().error : T().select, words.where );
    if ( words.more.n ) d_text_in( FONT_UI, size, { x + pad, y + 2 * row, x + w, y + 3 * row }, T().text_muted, words.more );
}

// Beside the mouse: what letting go of blocks would do, besides putting them there.
static Str drop_words( const Doc *d )
{
    const Canvas *c = &g_canvas;
    if ( !canvas_copying() && !( canvas_moving() && c->drop_new ) ) return {};
    const char *into = c->drop_group >= 0 ? str_fmt( ui_arena(), "into %s", d->groups[c->drop_group].label.p ).p : "";
    if ( canvas_moving() ) return c->drop_group >= 0 ? str( into ) : str_fmt( ui_arena(), "out of %s", d->groups[c->drop_home].label.p );
    const Str what = c->by_title ? str_fmt( ui_arena(), "a copy of %s", d->groups[c->press_group].label.p ) : c->moving.count == 1 ? str_fmt( ui_arena(), "a copy of %s", d->items[c->moving[0]].name.p ) : str_fmt( ui_arena(), "%d copies", c->moving.count );
    return *into ? str_fmt( ui_arena(), "%s, %s", what.p, into ) : what;
}
static void draw_drop_words( const Doc *d )
{
    const Canvas *c = &g_canvas;
    const Str say = drop_words( d );
    if ( !say.n || !rect_has( c->view, g_ui.mouse ) ) return;
    const float size = S( T().small_size ), row = S( 19 ), pad = S( 8 ), w = text_width( FONT_UI, size, say ) + 2 * pad + 2, h = row + pad * 0.5f;
    const float x = floorf( min_of( g_ui.mouse.x + S( 16 ), max_of( c->view.x0 + pad, c->view.x1 - pad - w ) ) );
    float y = floorf( g_ui.mouse.y + S( 18 ) );
    if ( y + h > c->view.y1 - pad ) y = floorf( g_ui.mouse.y - S( 18 ) - h );
    d_box( { x, y, x + w, y + h }, T().tooltip_bg, T().panel_line, S( T().ui_radius ), max_of( 1.f, floorf( g_ui.scale ) ) );
    d_text_in( FONT_UI, size, { x + pad, y, x + w, y + h }, T().select, say );
}
// The copies on their way, over everything.
static void draw_copies( const Doc *d )
{
    const Canvas *c = &g_canvas;
    if ( !canvas_copying() || ( c->moved_by.x == 0 && c->moved_by.y == 0 ) ) return;
    for ( int g = 0; c->by_title && g < d->groups.count; ++g )
    {
        Rect r = group_rect( d->groups[g] );
        if ( !d->groups[g].w || !follow::group_has( d, c->press_group, g ) ) continue;
        r = screen_rect( { r.x0 + c->moved_by.x, r.y0 + c->moved_by.y, r.x1 + c->moved_by.x, r.y1 + c->moved_by.y } );
        d_box( r, T().group_bg, g == c->press_group ? T().select : T().group_line, T().block_radius * g_ui.scale * 1.5f, max_of( 1.f, floorf( ( g == c->press_group ? 2 : 1 ) * g_ui.scale ) ) );
        draw_title( r, T().block_text, d->groups[g].label );
    }
    for ( int i = 0; i < c->moving.count; ++i )
    {
        Item *it = &d->items.v[c->moving[i]];
        const Item was = *it;
        it->x += c->moved_by.x;
        it->y += c->moved_by.y;
        it->overlaps = false;
        draw_item( d, c->moving[i], 0.85f, ATT_NONE );
        if ( !c->by_title ) d_box( screen_rect( rect_grow( item_rect( *it ), 0.15f ) ), 0, T().select, T().block_radius * g_ui.scale * 1.3f, max_of( 1.f, floorf( 2 * g_ui.scale ) ) );
        *it = was;
    }
}

// What the mouse and the keys do, quietly in the lower left corner. Part of the grid: wires
// go over it, and it makes way for blocks and groups.
static void draw_hints( const Doc *d )
{
    Canvas *c = &g_canvas;
    enum Where : u8 { ALWAYS, IN_COMPOSITE, IN_LEAF, IN_BOTH };      // in what the hint is true
    struct Hint { const char *keys, *what; Where where; };
    static const Hint HINTS[] = {
        { "Wheel",        "zoom" },
        { "Drag",         "pan" },
        { "Drag a block", "move it, into a group or out; Ctrl+drag copies it, or a group by its title", IN_COMPOSITE },
        { "Drag a port",  "draw a wire, or take one off an input", IN_COMPOSITE },
        { "Drag to the edge", "make a port there an input or output", IN_COMPOSITE },
        { "+ on the edge", "add a setting, input or output: click, or drag to a block", IN_COMPOSITE },
        { "Click a +",    "add a setting, input, output or state", IN_LEAF },
        { "Click a value", "type over it, or over the units below a block's name", IN_COMPOSITE },
        { "Click a port", "carry a wire to the next click, or type a number for an input", IN_COMPOSITE },
        { "Click",        "select, trace its wires", IN_COMPOSITE },
        { "Click",        "select, and see what belongs with it", IN_LEAF },
        { "Ctrl+click",   "select one more, or Shift+drag a box around some", IN_COMPOSITE },
        { "Space",        "add a block, or drag one from Nodes", IN_COMPOSITE },
        { "Ctrl+G",       "group the selected blocks, Ctrl+Shift+G ungroup", IN_COMPOSITE },
        { "F2, Delete",   "rename what is selected, take it out", IN_BOTH },
        { "Double-click", "go inside, Backspace back", IN_COMPOSITE },
        { "Double-click a method", "write its code in your editor", IN_LEAF },
        { "Esc",          "cancel a drag, or clear", IN_BOTH },
        { "Ctrl+Z",       "undo, Ctrl+Shift+Z redo", IN_BOTH },
        { "F",            "fit all" },
        { "H",            "hide this" },
    };
    // Of a library node only what looks and does not touch.
    auto shown = [&]( const Hint& h )
    {
        if ( d->library || !has_edge( d ) ) return h.where == ALWAYS || ( h.where == IN_COMPOSITE && ( !strcmp( h.keys, "Click" ) || !strcmp( h.keys, "Double-click" ) || !strcmp( h.keys, "Ctrl+click" ) ) );
        return h.where == ALWAYS || h.where == IN_BOTH || ( h.where == IN_LEAF ) == d->leaf;
    };
    float size = S( T().small_size - 1 ), row = floorf( size * 1.55f ), gap = S( 12 ), pad = S( 8 ), keys = 0, what = 0;
    int rows = 0;
    for ( const Hint& h : HINTS )
    {
        if ( !shown( h ) ) continue;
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
        if ( !shown( h ) ) continue;
        float x = r.x0 + pad;
        d_text_in( FONT_UI, size, { x, y, x + keys + 1, y + row }, color_fade( T().text_muted, 0.85f * c->hints_seen ), str( h.keys ) );
        d_text_in( FONT_UI, size, { x + keys + gap, y, r.x1, y + row }, color_fade( T().text_muted, 0.55f * c->hints_seen ), str( h.what ) );
        y += row;
    }
}

// Where a corner goes that belongs to a block held by its name.
static V2 ghost_spot( V2 world ) { return { floorf( world.x - 0.5f ), floorf( world.y - 0.5f ) }; }
// A block that is not there yet. What ports it has is known once it is.
static void draw_ghost()
{
    const Canvas *c = &g_canvas;
    if ( !c->ghost.n ) return;
    float u = unit_px( c->cam.zoom );
    V2 at = to_screen( c->ghost_at );
    float size = max_of( u * layout::NAME_SIZE, 9 * g_ui.scale ), w = text_width( FONT_BOLD, size, c->ghost ) + u * 1.4f, h = max_of( u * 4, size * 2.4f );
    Rect r = { floorf( at.x ), floorf( at.y ), floorf( at.x + w ), floorf( at.y + h ) };
    float round = T().block_radius * g_ui.scale;
    d_box( r, color_fade( T().block_header, 0.85f ), T().select, round, max_of( 1.f, floorf( 2 * g_ui.scale ) ) );
    d_text_in( FONT_BOLD, size, { r.x0 + u * 0.7f, r.y0, r.x1, r.y0 + max_of( u * 1.85f, size * 1.2f ) }, T().block_text, c->ghost );
    float line = r.y0 + max_of( u * 1.85f, size * 1.2f );
    d_rect( { r.x0 + 2, floorf( line ), r.x1 - 2, floorf( line ) + max_of( 1.f, S( 1 ) ) }, pkg_color( (PkgKind)c->ghost_pkg ) );
}

static void canvas_draw( Box *b )
{
    Canvas *c = &g_canvas;
    const Doc *d = (const Doc *)b->user;
    c->view = b->rect;
    draw_grid();
    if ( !d ) return;
    if ( !d->items.count )
    {
        if ( has_edge( d ) )
        {
            draw_frames( d, 1 );
            draw_edge_headings( d, 1 );
        }
        if ( d->composite && !d->library )
        {
            const Str say = str( "Press Space to add a block, or drag one here from Nodes" );
            const float size = S( T().ui_size + 2 ), w = text_width( FONT_UI, size, say );
            const V2 mid = rect_mid( b->rect );
            if ( !c->ghost.n ) d_text_in( FONT_UI, size, { floorf( mid.x - w * 0.5f ), mid.y - size, mid.x + w, mid.y + size }, T().text_muted, say );
        }
        draw_ghost();
        return;
    }
    canvas_build( d );
    draw_hints( d );

    // While blocks are carried the rest stays lit: it is what they are being lined up with.
    bool selected = ( c->sel_item >= 0 || c->sel_wire >= 0 || c->sel_group >= 0 || c->many.count || c->press == Canvas::PRESS_BOX || hand_shown() ) && !canvas_moving() && !canvas_copying();
    Focus focus = focus_of( d );
    c->fade = ui_toward( c->fade, selected ? 1.f : 0.f );
    float others = 1 - ( 1 - T().fade_others ) * c->fade;
    draw_frames( d, others );
    float width = clamp_of( T().wire_width * g_ui.scale * powf( c->cam.zoom, 0.6f ), 0.6f, 5.f * g_ui.scale );

    Attention *attention = push_array<Attention>( ui_arena(), d->items.count );
    Array<LitWire> lit = draw_wires( d, focus, width, others, attention );
    if ( unit_px( c->cam.zoom ) > 7 ) draw_dots( d, lit, width, others );
    // There is no line between two settings on the edge.
    for ( int i = 0; focus.item >= 0 && has_edge( d ) && c->hot_port < 0 && i < d->uses.count; ++i )
    {
        if ( d->uses[i].from == focus.item ) attention[d->uses[i].to] = ATT_FED;
        if ( d->uses[i].to == focus.item )   attention[d->uses[i].from] = ATT_FEEDS;
    }
    for ( int i = 0; i < d->items.count; ++i ) if ( focus.has[i] ) attention[i] = ATT_NEAR;
    if ( hand_shown() ) for ( int i = 0; i < d->items.count; ++i ) attention[i] = item_called( d, i ) ? ATT_NEAR : ATT_NONE;
    for ( int raised = 0; raised < 2; ++raised )
        for ( int i = 0; i < d->items.count; ++i ) if ( d->items[i].raised == !!raised ) draw_item( d, i, attention[i] ? 1.f : others, attention[i] );
    if ( has_edge( d ) ) draw_edge_headings( d, others );
    draw_ghost();
    draw_copies( d );
    draw_drop_words( d );
    draw_hand( d, width );
    draw_hand_words( d );
    if ( c->press == Canvas::PRESS_BOX ) d_box( screen_rect( box_picked() ), color_fade( T().select, 0.08f ), T().select, 0, max_of( 1.f, floorf( g_ui.scale ) ) );
}
