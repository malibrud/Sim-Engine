#pragma once
// The Details panel: everything about the selection, or about the open node when nothing is
// selected. It reads down in the order of the block and its card, and with the same marks, but
// has the room for whole comments and for where each wire goes.
#include "canvas.cpp"

static const float GUTTER = 18;             // left of every row, for its mark

static void section_title( const char *s )
{
    ui_gap( S( 8 ) );
    ui_box( 0, fill(), px( max_of( 1.f, S( 1 ) ) ) )->fill = color_fade( T().block_line, 0.7f );
    ui_gap( S( 4 ) );
    Box *b = ui_label( str( s ), T().text_muted );
    b->font = FONT_BOLD;
    b->font_size = S( T().small_size );
}
static void indented_prose( Str s, float width, Color color )
{
    float in = S( GUTTER );
    ui_push( ui_box( 0, px( width ), sum_size() ) );
    ui_space( in );
    ui_push( ui_box( BOX_COLUMN, px( width - in ), sum_size() ) );
    ui_prose( s, width - in, color, S( T().small_size ) );
    ui_pop();
    ui_pop();
}

enum MarkKind { MARK_NONE, MARK_SETTING, MARK_PORT, MARK_STATE };
struct DetailRow
{
    MarkKind mark;
    bool open;              // needs something, so its mark is hollow
    Str  name, what;        // `what` is toned
    Str  state;             // for MARK_STATE: which kind
    Str  brief;
};
static void detail_row( const DetailRow& row, float width )
{
    ui_gap( S( 2 ) );
    Box *b = ui_box( 0, px( width ), px( S( 22 ) ) );
    DetailRow *keep = push_array<DetailRow>( ui_arena(), 1 );
    *keep = row;
    b->user = keep;
    b->draw = []( Box *box )
    {
        const DetailRow& d = *(const DetailRow *)box->user;
        Rect r = box->rect;
        V2 at = { r.x0 + S( 7 ), ( r.y0 + r.y1 ) * 0.5f };
        if ( d.mark == MARK_SETTING ) draw_square( at, d.open ? T().warn : T().setting, d.open, S( 9 ) );
        if ( d.mark == MARK_PORT )    draw_port( at, d.open ? T().warn : T().port, d.open, S( 8 ) );
        if ( d.mark == MARK_STATE )   draw_state_mark( at, d.state, T().text_state, S( 18 ) );
        r.x0 += S( GUTTER );
        float size = S( T().ui_size - 0.5f );
        d_text_in( FONT_BOLD, size, r, T().text, d.name );
        r.x0 += max_of( floorf( rect_w( r ) * 0.3f ), text_width( FONT_BOLD, size, d.name ) + S( 10 ) );
        d_toned( FONT_UI, S( T().small_size + 0.5f ), r, d.what );
    };
    if ( row.brief.n ) indented_prose( row.brief, width, note_color() );
}
// A line that goes somewhere when it is clicked, lighting `wire` (or -1) on the way.
static void link_row( const Doc *d, u64 id, Str text, Color color, int to, int wire, float width )
{
    Box *row = ui_box( BOX_CLICK | BOX_HOT, px( width ), px( S( 20 ) ), ui_key( "link", id + 1 ) );
    row->radius = S( 3 );
    ui_push( row );
    ui_space( S( GUTTER ) );
    Box *l = ui_label( text, color );
    l->font_size = S( T().ui_size - 0.5f );
    l->size[0] = fill();
    ui_pop();
    Signal s = ui_signal( row );
    if ( s.hover )
    {
        g_ui.cursor = CURSOR_HAND;
        if ( wire >= 0 ) g_canvas.hot_wire = wire;
    }
    if ( s.clicked ) canvas_show_item( d, to );
}

static void setting_row( const Item& it, const Setting& s, float width )
{
    DetailRow row = { MARK_SETTING, setting_lacks( it, s ), s.name, setting_text( it, s ), {}, s.brief };
    // A value too long for the row goes under it, whole.
    bool longer = s.real.n && toned_width( FONT_UI, S( T().small_size + 0.5f ), row.what ) > ( width - S( GUTTER ) ) * 0.68f;
    if ( longer ) { row.what = tone_join( member_text( {}, s.type, s.scalar ), setting_origin( it, s ) ); row.brief = {}; }
    detail_row( row, width );
    if ( longer ) indented_prose( s.real, width, T().text_value );
    if ( longer && s.brief.n ) indented_prose( s.brief, width, note_color() );
}
static void setting_rows( const Item& it, float width )
{
    if ( it.settings.count ) section_title( "SETTINGS" );
    for ( int i = 0; i < it.settings.count; ++i ) setting_row( it, it.settings[i], width );
}
// `item` is the block's place in the drawing, or -1 for the open node, which has no wires.
static void input_rows( const Doc *d, const Item& it, int item, float width )
{
    if ( it.in.count ) section_title( "INPUTS" );
    for ( int p = 0; p < it.in.count; ++p )
    {
        const Port& port = it.in[p];
        bool open = !it.whole && !port.wires;
        Str what = member_text( {}, port.type, port.scalar );
        detail_row( { MARK_PORT, open, port.name, open ? tone_join( what, toned( TONE_WARN, str( "needs a source" ) ) ) : what, {}, port.brief }, width );
        for ( int w = 0; item >= 0 && w < d->wires.count; ++w )
        {
            const Wire& x = d->wires[w];
            if ( x.sets || x.dst != item || x.dst_port != p ) continue;
            link_row( d, w * 2, str_fmt( ui_arena(), "from %s%s", end_text( d, x.src, x.src_port, true ).p, x.field.n ? x.field.p : "" ), x.bad_units ? T().error : T().wire_in, x.src, w, width );
        }
    }
}
// Under an output: algebraic, or state-only. Too many inputs for one line are wrapped.
static void kind_row( const Port& port, float width )
{
    if ( toned_width( FONT_UI, S( T().small_size + 0.5f ), output_kind( port ) ) > width - S( GUTTER ) )
    {
        indented_prose( str_fmt( ui_arena(), "algebraic, directly from %s", port.direct.p ), width, note_color() );
        return;
    }
    Box *b = ui_box( 0, px( width ), px( S( 19 ) ) );
    b->user = (void *)output_kind( port ).p;
    b->draw = []( Box *box )
    {
        Rect r = box->rect;
        r.x0 += S( GUTTER );
        d_toned( FONT_UI, S( T().small_size + 0.5f ), r, str( (const char *)box->user ) );
    };
}
static void output_rows( const Doc *d, const Item& it, int item, bool held, float width )
{
    int count = held_outputs( it );
    if ( held ? count : it.out.count > count ) section_title( held ? "OUTPUTS, state-only" : "OUTPUTS" );
    for ( int p = 0; p < it.out.count; ++p )
    {
        const Port& port = it.out[p];
        if ( port.held != held ) continue;
        detail_row( { MARK_PORT, false, port.name, member_text( {}, port.type, port.scalar ), {}, {} }, width );
        kind_row( port, width );
        if ( port.brief.n ) indented_prose( port.brief, width, note_color() );
        for ( int w = 0; item >= 0 && w < d->wires.count; ++w )
        {
            const Wire& x = d->wires[w];
            if ( x.src == item && x.src_port == p ) link_row( d, w * 2 + 1, reach_text( d, x ), x.bad_units ? T().error : T().wire_out, x.dst, w, width );
        }
    }
}
static void state_rows( const Item& it, float width )
{
    if ( it.states.count || it.states_inside ) section_title( "STATES" );
    if ( it.states_inside )
    {
        Box *l = ui_label( it.inside_note, T().text_state, S( GUTTER ) );
        l->font_size = S( T().small_size + 0.5f );
    }
    for ( int i = 0; i < it.states.count; ++i )
    {
        const State& s = it.states[i];
        Str kind = tone_join( member_text( {}, s.type, s.scalar ), toned( TONE_STATE, s.kind ) );
        detail_row( { MARK_STATE, false, s.name, tone_join( kind, start_text( s ) ), s.kind, s.brief }, width );
    }
}
// The groups directly inside `parent`, or inside the open node when that is -1.
static void group_rows( const Doc *d, int parent, float width )
{
    bool titled = false;
    for ( int g = 0; g < d->groups.count; ++g )
    {
        if ( d->groups[g].parent != parent ) continue;
        if ( !titled ) section_title( "GROUPS" );
        titled = true;
        Box *row = ui_box( BOX_CLICK | BOX_HOT, px( width ), px( S( T().row_height ) ), ui_key( "group", g + 1 ) );
        row->text = d->groups[g].label;
        row->pad = S( GUTTER );
        Signal s = ui_signal( row );
        if ( s.hover ) { g_canvas.hot_group = g; g_ui.cursor = CURSOR_HAND; }
        if ( s.clicked ) canvas_show_group( d, g );
        if ( d->groups[g].brief.n ) indented_prose( d->groups[g].brief, width, note_color() );
    }
}

static void heading( Str name, Str under, float width )
{
    Box *h = ui_label( name, T().text );
    h->font = FONT_BOLD;
    h->font_size = S( T().ui_size + 4 );
    h->size[0] = px( width );
    h->size[1] = px( S( 28 ) );
    ui_label( under, T().text_muted )->size[0] = px( width );
}

struct DetailsAsk { Str open; };        // a file the reader asked to see
// A block, or the open node itself when `item` is -1.
// Why there is an orange line around a block or a group.
static void overlap_rows( const Doc *d, int item, int group, float width )
{
    auto say = [&]( const char *how, Str name ) { ui_prose( str_fmt( ui_arena(), how, name.p ), width, T().warn ); };
    for ( int i = 0; item >= 0 && i < d->items.count; ++i )   if ( follow::blocks_clash( d, item, i ) ) say( "Overlaps %s.", d->items[i].name );
    for ( int g = 0; item >= 0 && g < d->groups.count; ++g )  if ( follow::block_strays( d, item, g ) ) say( "Sits on the group %s, but is not part of it.", d->groups[g].label );
    for ( int g = 0; group >= 0 && g < d->groups.count; ++g ) if ( follow::groups_clash( d, group, g ) ) say( "Overlaps the group %s.", d->groups[g].label );
}
static DetailsAsk block_details( const Doc *d, const Item& it, int item, float width )
{
    DetailsAsk ask = {};
    if ( it.missing ) { heading( it.name, str_fmt( ui_arena(), "there is no node called %s", it.type.p ), width ); return ask; }
    // The head of the card, so that it is known for the same thing.
    Box *head = ui_box( 0, px( width ), px( S( 56 ) ) );
    head->user = (void *)&it;
    head->draw = []( Box *b )
    {
        Card c = card_pen( b->rect.x0, b->rect.y0, rect_w( b->rect ), true );
        card_header( &c, *(const Item *)b->user );
    };
    ui_gap( S( 8 ) );
    ui_push( ui_box( 0, sum_size(), sum_size(), ui_key( "open row" ) ) );
    if ( !it.whole && ui_button( it.composite ? "Look inside" : "View node", "Or double-click the block" ) ) ask.open = it.path;
    if ( ui_button( "Edit source", it.path.p ) ) os_open_in_editor( it.path.p );
    ui_pop();

    // What a node is for comes first. The rest of its comment can be long, so it goes last, and
    // the members are where they can be found.
    Str notes, lead = prose_lead( it.doc, &notes );
    ui_gap( S( 6 ) );
    if ( it.overlaps ) { overlap_rows( d, item, -1, width ); ui_gap( S( 6 ) ); }
    if ( it.role.n ) { ui_prose( it.role, width, T().text ); ui_gap( S( 6 ) ); }
    if ( lead.n && it.role.n ) ui_prose( lead, width, note_color() );
    else if ( lead.n ) ui_prose( lead, width, T().text );
    else if ( !it.role.n ) ui_label( str( "No description in the source yet." ), T().text_muted );
    setting_rows( it, width );
    input_rows( d, it, item, width );
    output_rows( d, it, item, false, width );
    state_rows( it, width );
    output_rows( d, it, item, true, width );
    if ( item < 0 ) group_rows( d, -1, width );
    if ( notes.n ) { section_title( "NOTES" ); ui_prose( notes, width, T().text ); }
    return ask;
}
// An input, output or setting of the open composite, or a literal.
static void edge_details( const Doc *d, int item, float width )
{
    const Item& it = d->items[item];
    const char *what = it.kind == ITEM_INPUT ? "input" : it.kind == ITEM_OUTPUT ? "output" : "setting";
    heading( it.name, it.kind == ITEM_VALUE ? str( "constant" ) : str_fmt( ui_arena(), "%s of %s", what, d->name.p ), width );
    if ( it.doc.n ) { ui_gap( S( 8 ) ); ui_prose( it.doc, width, T().text ); }
    if ( const Setting *known = it.kind == ITEM_SETTING ? setting_named( d->settings, it.name ) : nullptr )
    {
        Setting s = *known;
        s.brief = {};           // it is in the comment above
        section_title( "VALUE" );
        setting_row( d->self, s, width );
    }
    else if ( it.kind != ITEM_VALUE )
    {
        section_title( "TYPE" );
        detail_row( { MARK_PORT, it.kind == ITEM_OUTPUT && !it.in[0].wires, it.name, member_text( {}, it.type, it.scalar ), {}, {} }, width );
        for ( int p = 0; it.kind == ITEM_OUTPUT && p < d->self.out.count; ++p )
            if ( str_eq( d->self.out[p].name, it.name ) ) kind_row( d->self.out[p], width );
    }
    // Everything it reaches: other settings of this node, then blocks.
    section_title( it.kind == ITEM_OUTPUT ? "COMES FROM" : "USED BY" );
    int count = 0;
    for ( int i = 0; it.kind == ITEM_SETTING && i < d->uses.count; ++i )
        if ( d->uses[i].from == item ) { link_row( d, ( 1ull << 32 ) + i, str_fmt( ui_arena(), "sets %s", d->items[d->uses[i].to].name.p ), T().wire_out, d->uses[i].to, -1, width ); ++count; }
    for ( int w = 0; w < d->wires.count; ++w )
    {
        const Wire& x = d->wires[w];
        if ( x.src == item ) link_row( d, w * 2 + 1, reach_text( d, x ), x.bad_units ? T().error : T().wire_out, x.dst, w, width );
        else if ( x.dst == item ) link_row( d, w * 2, end_text( d, x.src, x.src_port, true ), x.bad_units ? T().error : T().wire_in, x.src, w, width );
        else continue;
        ++count;
    }
    if ( !count ) ui_label( str( it.kind == ITEM_OUTPUT ? "needs a source" : "nothing uses it" ), T().warn, S( GUTTER ) );
}
static void group_details( const Doc *d, int group, float width )
{
    const Group& g = d->groups[group];
    heading( g.label, str_fmt( ui_arena(), "group in %s", g.parent < 0 ? d->name.p : d->groups[g.parent].label.p ), width );
    ui_gap( S( 6 ) );
    if ( g.overlaps ) { overlap_rows( d, -1, group, width ); ui_gap( S( 6 ) ); }
    if ( g.doc.n ) ui_prose( g.doc, width, T().text );
    else ui_label( str( "No description in the source yet." ), T().text_muted );
    group_rows( d, group, width );
    bool titled = false;
    for ( int i = 0; i < d->items.count; ++i )
    {
        const Item& it = d->items[i];
        if ( it.kind != ITEM_BLOCK || it.group != group ) continue;
        if ( !titled ) section_title( "BLOCKS" );
        titled = true;
        link_row( d, ( 2ull << 32 ) + i, str_fmt( ui_arena(), "%s: %s", it.name.p, it.type.p ), T().text, i, -1, width );
        Str say = it.role_about.n ? it.role_about : it.brief;
        if ( say.n ) indented_prose( say, width, note_color() );
    }
}
static void many_details( const Doc *d, float width )
{
    const Array<int>& many = g_canvas.many;
    heading( str_fmt( ui_arena(), "%d blocks", many.count ), str( "Drag one and they all go" ), width );
    section_title( "SELECTED" );
    for ( int i = 0; i < many.count; ++i )
    {
        const Item& it = d->items[many[i]];
        link_row( d, ( 2ull << 32 ) + many[i], str_fmt( ui_arena(), "%s: %s", it.name.p, it.type.p ), T().text, many[i], -1, width );
    }
}
static void wire_details( const Doc *d, int wire, float width )
{
    const Wire& w = d->wires[wire];
    const Port &p = d->items[w.src].out[w.src_port], &q = wire_end( d, w );
    heading( str( "Wire" ), str_fmt( ui_arena(), "line %d", w.line ), width );
    ui_gap( S( 6 ) );
    ui_prose( wire_text( d, w ), width, T().text );
    detail_row( { MARK_NONE, false, str( "carries" ), member_text( {}, p.type, p.scalar ), {}, {} }, width );
    if ( w.bad_units ) detail_row( { MARK_NONE, false, str( "doesn't fit" ), member_text( {}, q.type, q.scalar ), {}, {} }, width );
}

static DetailsAsk details_panel( const Doc *d, float width )
{
    DetailsAsk ask = {};
    int item = g_canvas.sel_item, wire = g_canvas.sel_wire, group = g_canvas.sel_group;
    Box *b = ui_box( BOX_COLUMN | BOX_SCROLL | BOX_CLIP, fill(), fill(), ui_key( "details", d ? hash_bytes( d->path.p, d->path.n, group >= 0 ? -100 - group : item + 100 ) : 0 ) );
    b->pad = S( T().pad + 2 );
    ui_push( b );
    width -= 2 * b->pad + S( 4 );
    if ( !d )            ui_label( str( "Nothing open." ), T().text_muted );
    else if ( g_canvas.many.count ) many_details( d, width );
    else if ( item >= 0 && d->items[item].kind != ITEM_BLOCK ) edge_details( d, item, width );
    else if ( item >= 0 && d->composite ) ask = block_details( d, d->items[item], item, width );
    else if ( wire >= 0 )        wire_details( d, wire, width );
    else if ( group >= 0 )       group_details( d, group, width );
    else if ( d->self.name.n )   ask = block_details( d, d->self, -1, width );
    else heading( d->name, str( "does not parse yet" ), width );
    ui_gap( S( 20 ) );
    ui_pop();
    return ask;
}
