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

static void method_link( const Doc *d, int item, int id, Color color, float width ) { link_row( d, ( 3ull << 32 ) + id, str_fmt( ui_arena(), "%s()", d->items[item].name.p ), color, item, -1, width ); }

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

// A file to see, an item (its number and 1) to name anew, the blocks selected to be a group or the
// group selected to be none or to get another title, new units for the block selected, or a
// new type or default for what is selected on the edge.
// `source`: the text of the open node is to be written in the editor. `edit`: that of a block's, at this path.
// `state_kind`: what a state is to be.
struct DetailsAsk { bool source; Str edit; Str state_kind; Str open; int rename; bool group, ungroup, title; bool typed; Str units; bool typed_type, typed_value; Str type, value; };
// A block, or the open node itself when `item` is -1.
// Why there is an orange line around a block or a group.
static void overlap_rows( const Doc *d, int item, int group, float width )
{
    auto say = [&]( const char *how, Str name ) { ui_prose( str_fmt( ui_arena(), how, name.p ), width, T().warn ); };
    for ( int i = 0; item >= 0 && i < d->items.count; ++i )   if ( follow::blocks_clash( d, item, i ) ) say( "Overlaps %s.", d->items[i].name );
    for ( int g = 0; item >= 0 && g < d->groups.count; ++g )  if ( follow::block_strays( d, item, g ) ) say( "Sits on the group %s, but is not part of it.", d->groups[g].label );
    for ( int g = 0; group >= 0 && g < d->groups.count; ++g ) if ( follow::groups_clash( d, group, g ) ) say( "Overlaps the group %s.", d->groups[g].label );
}
// The units a block is given, which can be typed. They count when Enter is pressed or the field is
// left, and are there as before after Esc.
struct TextField { u64 of; char text[256], was[256]; bool focus, bad; };
static TextField g_units, g_type, g_value;
static char g_value_why[400];       // what is wrong with the one in g_value
static u64 field_owner( const Doc *d, const Item& it ) { return hash_bytes( it.name.p, it.name.n, hash_bytes( d->path.p, d->path.n, it.kind + 1 ) ); }
// `now`: what the text has. Returns true when something else is to be written.
static bool text_field( TextField *f, const char *id, u64 of, const char *said, Str label, const char *hint, float width )
{
    const u64 key = ui_key( id );
    char now[256] = "";
    snprintf( now, sizeof now, "%s", said );
    if ( f->of != of || ( strcmp( f->was, now ) && g_ui.focus != key ) || ( !f->bad && !f->focus && g_ui.focus != key ) )
    {
        *f = { of };
        memcpy( f->text, now, sizeof now );
        memcpy( f->was, now, sizeof now );
    }
    bool done = false;
    for ( int i = 0; g_ui.focus == key && i < os_event_count(); ++i )
    {
        OS_Event *e = os_event( i );
        if ( e->kind != EV_KEY ) continue;
        if ( e->key == KEY_ENTER ) { done = true; g_ui.focus = 0; }
        if ( e->key == KEY_ESC ) { memcpy( f->text, f->was, sizeof f->text ); f->bad = f->focus = false; g_ui.focus = 0; }
    }
    ui_push( ui_box( 0, px( width ), sum_size() ) );
    if ( label.n ) { ui_label( label, T().text_muted ); ui_space( S( 8 ) ); }
    if ( ui_field( id, f->text, sizeof f->text, hint ) ) f->bad = false;
    ui_pop();
    if ( f->focus && g_ui.focus != key ) done = done || strcmp( f->text, f->was );
    f->focus = g_ui.focus == key;
    return done;
}
// What to say to units that are none.
static Str units_bad( const Item& it, const char *typed )
{
    for ( const char *angle : { "deg", "rpm", "rev" } )
        if ( strstr( typed, angle ) ) return str_fmt( ui_arena(), "A block works in rad. A value can still be typed in %s, like 5 %s.", angle, angle );
    int want = 1;
    for ( int i = 0; i < it.unit_names.n; ++i ) want += it.unit_names.p[i] == ',';
    return want == 1 ? str( "That is not a unit. They look like m/s^2, or - for none." ) : str_fmt( ui_arena(), "It takes %d units with commas between: %s. They look like m/s^2, or - for none.", want, it.unit_names.p );
}
// What the text has for them, or the wires settled.
static Str units_now( const Item& it ) { return it.units.n > 2 && it.units.p[0] == '(' ? str_copy( ui_arena(), it.units.p + 1, it.units.n - 2 ) : str( "" ); }
static bool units_field( const Doc *d, const Item& it, float width )
{
    TextField *f = &g_units;
    const char *now = units_now( it ).p;
    section_title( "UNITS" );
    const bool done = text_field( f, "units", field_owner( d, it ), now, it.unit_names, it.unit_names.n > 2 ? "like m, 1/s" : "like m/s^2, or - for none", width );
    if ( f->bad ) ui_prose( units_bad( it, f->text ), width, T().warn );
    else if ( it.units_due && !strchr( now, '?' ) && now[0] ) ui_prose( str( "Worked out from its wires, but not in the text yet. Enter puts it there." ), width, T().warn );
    else if ( it.units_due ) ui_prose( str( now[0] ? "The ? is still to be settled, by a wire or here." : "Settled by the first wire that says what they are, or here." ), width, T().warn );
    return done;
}
// The editor reads the file, so what is only here has to be there first.
static bool has_changes( const char *path );        // that are not saved
static bool source_button( const Doc *d )
{
    if ( d->untitled ) return ui_button( "Save and edit source", "It needs a file for your editor to open: asks for its name and folder" );
    if ( d->unsaved )  return ui_button( "Save and edit source", "What you changed here is saved first, so that your editor has it too" );
    return ui_button( "Edit source", d->path.p );
}
// `listed`: it was picked in the list of nodes, and is not what the drawing shows.
static DetailsAsk block_details( const Doc *d, const Item& it, int item, bool editable, bool listed, float width )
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
    if ( listed && ui_button( "Open", "Or double-click it in the list" ) ) ask.open = it.path;
    if ( !it.whole && ui_button( it.composite ? "Look inside" : "View node", "Or double-click the block" ) ) ask.open = it.path;
    if ( item < 0 && !listed && !d->library ) ask.source = source_button( d );
    else if ( has_changes( it.path.p ) ? ui_button( "Save and edit source", "What you changed in it is saved first, so that your editor has it too" ) : ui_button( "Edit source", it.path.p ) ) ask.edit = it.path;
    if ( item >= 0 && editable && ui_button( "Rename", "F2" ) ) ask.rename = item + 1;
    ui_pop();
    if ( item >= 0 && editable && it.unit_names.n && units_field( d, it, width ) ) { ask.typed = true; ask.units = str( g_units.text ); }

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
static const char *TYPE_HINT  = "like m/s^2, - for no unit, or math.Vec3(m)";
static const char *TYPE_BAD   = "There is no such unit or type here. A unit looks like m/s^2, or - for none, and a type like math.Vec3(m).";
static const char *VALUE_HINT = "none: set where it is used";
static const char *STATE_TYPE_HINT = "like m/s, int, bool, or a finite type";
static const char *STATE_KINDS[] = { "continuous", "discrete", "finite" };
// A button for each kind of state, the one it is lit. Returns another when that is pressed.
static const char *state_kinds( Str now )
{
    static const char *TIPS[] = { "It flows: derivative() says how fast it changes, and the solver does the rest", "It jumps once a step, in next(), and holds the outputs in between",
                                  "The state of a state machine, a gear or a mode: it jumps in next()" };
    const char *to = nullptr;
    for ( int k = 0; k < 3; ++k ) if ( ui_button( STATE_KINDS[k], TIPS[k], str_eq( now, str( STATE_KINDS[k] ) ) ) && !str_eq( now, str( STATE_KINDS[k] ) ) ) to = STATE_KINDS[k];
    return to;
}
// An input, output or setting of the open node, a state of a leaf, or a literal.
static DetailsAsk edge_details( const Doc *d, int item, bool editable, float width )
{
    DetailsAsk ask = {};
    const Item& it = d->items[item];
    const char *what = it.kind == ITEM_INPUT ? "input" : it.kind == ITEM_OUTPUT ? "output" : it.kind == ITEM_STATE ? "state" : "setting";
    heading( it.name, it.kind == ITEM_VALUE ? str( "constant" ) : str_fmt( ui_arena(), "%s of %s", what, d->name.p ), width );
    if ( it.doc.n ) { ui_gap( S( 8 ) ); ui_prose( it.doc, width, T().text ); }
    editable = editable && it.kind != ITEM_VALUE && it.text_type.n;
    if ( editable )
    {
        ui_gap( S( 8 ) );
        ui_push( ui_box( 0, sum_size(), sum_size(), ui_key( "open row" ) ) );
        if ( ui_button( "Rename", "F2" ) ) ask.rename = item + 1;
        ui_pop();
        if ( it.kind == ITEM_STATE )
        {
            section_title( "KIND" );
            ui_push( ui_box( 0, sum_size(), sum_size(), ui_key( "kind row" ) ) );
            if ( const char *to = state_kinds( it.states[0].kind ) ) ask.state_kind = str( to );
            ui_pop();
        }
        section_title( "UNIT OR TYPE" );
        if ( text_field( &g_type, "type", field_owner( d, it ), it.text_type.p, {}, it.kind == ITEM_STATE ? STATE_TYPE_HINT : TYPE_HINT, width ) ) { ask.typed_type = true; ask.type = str( g_type.text ); }
        if ( g_type.bad ) ui_prose( str( TYPE_BAD ), width, T().warn );
    }
    const Setting *known = it.kind == ITEM_SETTING ? setting_named( d->settings, it.name ) : nullptr;
    const bool fits = known && known->value.n < (int)sizeof g_value.text - 1;
    if ( editable && fits )
    {
        section_title( "DEFAULT" );
        if ( text_field( &g_value, "value", field_owner( d, it ), known->value.n ? value_bare( known->value ).p : "", {}, VALUE_HINT, width ) ) { ask.typed_value = true; ask.value = str( g_value.text ); }
        if ( g_value.bad ) ui_prose( str( g_value_why ), width, T().warn );
    }
    const State *state = it.kind == ITEM_STATE ? &it.states.v[0] : nullptr;
    if ( editable && state && state->initial.n < (int)sizeof g_value.text - 1 )
    {
        section_title( "STARTS AT" );
        if ( text_field( &g_value, "value", field_owner( d, it ), state->initial.n ? value_bare( state->initial ).p : "", {}, "0", width ) ) { ask.typed_value = true; ask.value = str( g_value.text ); }
        if ( g_value.bad ) ui_prose( str( g_value_why ), width, T().warn );
    }
    if ( known && !( editable && fits ) )
    {
        Setting s = *known;
        s.brief = {};           // it is in the comment above
        section_title( "VALUE" );
        setting_row( d->self, s, width );
    }
    else if ( !known && it.kind != ITEM_VALUE && !state )
    {
        if ( !editable ) section_title( "TYPE" );
        if ( !editable ) detail_row( { MARK_PORT, it.kind == ITEM_OUTPUT && !it.in[0].wires, it.name, member_text( {}, it.type, it.scalar ), {}, {} }, width );
        for ( int p = 0; it.kind == ITEM_OUTPUT && p < d->self.out.count; ++p )
            if ( str_eq( d->self.out[p].name, it.name ) ) kind_row( d->self.out[p], width );
    }
    // Everything it reaches: other settings of this node, then blocks.
    int count = 0;
    if ( state )
    {
        section_title( "WRITTEN BY" );
        for ( int i = 0; i < d->uses.count; ++i ) if ( d->uses[i].to == item ) { method_link( d, d->uses[i].from, i, T().wire_in, width ); ++count; }
        if ( !count ) ui_label( str( "no code writes it yet" ), T().warn, S( GUTTER ) );
        count = 0;
    }
    section_title( it.kind == ITEM_OUTPUT ? d->leaf ? "WRITTEN BY" : "COMES FROM" : "USED BY" );
    for ( int i = 0; i < d->uses.count; ++i )
    {
        const Use& u = d->uses[i];
        const bool out = u.from == item;
        if ( !out && ( u.to != item || it.kind != ITEM_OUTPUT ) ) continue;
        if ( const int other = out ? u.to : u.from; d->items[other].kind == ITEM_METHOD ) method_link( d, other, d->uses.count + i, out ? T().wire_out : T().wire_in, width );
        else link_row( d, ( 1ull << 32 ) + i, use_text( d, u ), T().wire_out, other, -1, width );
        ++count;
    }
    for ( int w = 0; w < d->wires.count; ++w )
    {
        const Wire& x = d->wires[w];
        if ( x.src == item ) link_row( d, w * 2 + 1, reach_text( d, x ), x.bad_units ? T().error : T().wire_out, x.dst, w, width );
        else if ( x.dst == item ) link_row( d, w * 2, end_text( d, x.src, x.src_port, true ), x.bad_units ? T().error : T().wire_in, x.src, w, width );
        else continue;
        ++count;
    }
    if ( !count ) ui_label( str( d->leaf ? it.kind == ITEM_OUTPUT ? "no code writes it yet" : "no code uses it yet" : it.kind == ITEM_OUTPUT ? "needs a source" : "nothing uses it" ), T().warn, S( GUTTER ) );
    return ask;
}
// What the code of a method has to work with, by the names it goes by there. That is what the
// author wants beside the editor.
static DetailsAsk method_details( const Doc *d, int item, bool editable, float width )
{
    DetailsAsk ask = {};
    const Item& it = d->items[item];
    const Str name = it.name;
    auto is = [&]( const char *s ) { return str_eq( name, str( s ) ); };
    heading( str_fmt( ui_arena(), "%s%s%s(%s)", name.p, it.writes.n ? " " : "", it.writes.n ? it.writes.p : "", it.type.n ? it.type.p : "" ), str_fmt( ui_arena(), "method of %s, %s", d->name.p, it.note.p ), width );
    ui_gap( S( 8 ) );
    ui_prose( str( method_about( name ) ), width, T().text );
    if ( it.doc.n ) { ui_gap( S( 6 ) ); ui_prose( it.doc, width, note_color() ); }
    if ( editable )
    {
        ui_gap( S( 8 ) );
        ui_push( ui_box( 0, sum_size(), sum_size(), ui_key( "open row" ) ) );
        ask.source = source_button( d );
        ui_pop();
    }
    auto row = [&]( MarkKind mark, const char *word, const Item& of, Str what ) { detail_row( { mark, false, str_fmt( ui_arena(), "%s.%s", word, of.name.p ), what, of.kind == ITEM_STATE ? of.states[0].kind : Str{}, {} }, width ); };
    auto in_list = [&]( Str list, Str s )
    {
        for ( int from = 0, at = 0; at <= list.n; ++at )
            if ( at == list.n || list.p[at] == ',' ) { if ( str_eq( { list.p + from, at - from }, s ) ) return true; from = at + 2; }
        return false;
    };
    const bool run_end = is( "final" ), starts = is( "init" );
    if ( !run_end ) section_title( "TO WRITE" );
    int count = 0;
    for ( int i = 0; !run_end && i < d->items.count; ++i )
    {
        const Item& of = d->items[i];
        const bool state = of.kind == ITEM_STATE, flows = state && str_eq( of.states[0].kind, str( "continuous" ) );
        if ( is( "output" ) && of.kind == ITEM_OUTPUT && ( !it.writes.n || in_list( it.writes, of.name ) ) ) row( MARK_PORT, "out", of, member_text( {}, of.type, of.scalar ) );
        else if ( is( "derivative" ) && flows ) row( MARK_STATE, "der", of, toned( TONE_UNIT, of.states[0].rate ) );
        else if ( is( "next" ) && state )       row( MARK_STATE, "next", of, tone_join( member_text( {}, of.type, of.scalar ), toned( TONE_QUIET, str( flows ? "only if it jumps" : "" ) ) ) );
        else if ( starts && state )             row( MARK_STATE, "state", of, member_text( {}, of.type, of.scalar ) );
        else continue;
        ++count;
    }
    if ( !count && !run_end ) ui_label( str( "nothing" ), T().text_muted, S( GUTTER ) );
    section_title( "TO READ" );
    count = 0;
    bool left_out = false;
    for ( ItemKind kind : { ITEM_SETTING, ITEM_INPUT, ITEM_STATE } )
        for ( int i = 0; i < d->items.count; ++i )
        {
            const Item& of = d->items[i];
            if ( of.kind != kind || ( kind == ITEM_STATE && starts ) ) continue;
            if ( kind == ITEM_INPUT && !in_list( it.type, of.name ) ) { left_out = true; continue; }
            row( kind == ITEM_SETTING ? MARK_SETTING : kind == ITEM_INPUT ? MARK_PORT : MARK_STATE, kind == ITEM_SETTING ? "param" : kind == ITEM_INPUT ? "in" : "state", of, member_text( {}, kind == ITEM_SETTING && of.out.count ? of.out.v[0].type : of.type, kind == ITEM_SETTING && of.out.count ? of.out.v[0].scalar : of.scalar ) );
            ++count;
        }
    if ( !count ) ui_label( str( "nothing" ), T().text_muted, S( GUTTER ) );
    if ( left_out && !starts && !run_end )
    {
        ui_gap( S( 6 ) );
        ui_prose( str( is( "output" ) ? "An input is there once it is named between the parentheses, output(u). The output then depends on it directly, which a loop in the model must not do all the way round."
                                      : "An input is there once it is named between the parentheses." ), width, note_color() );
    }
    return ask;
}
static DetailsAsk group_details( const Doc *d, int group, bool editable, float width )
{
    DetailsAsk ask = {};
    const Group& g = d->groups[group];
    heading( g.label, str_fmt( ui_arena(), "group in %s", g.parent < 0 ? d->name.p : d->groups[g.parent].label.p ), width );
    if ( editable )
    {
        ui_gap( S( 8 ) );
        ui_push( ui_box( 0, sum_size(), sum_size(), ui_key( "group row" ) ) );
        if ( g.w && ui_button( "Rename", "F2" ) ) ask.title = true;
        ui_space( S( 4 ) );
        if ( ui_button( "Ungroup", "Ctrl+Shift+G or Delete: the box goes, its blocks stay" ) ) ask.ungroup = true;
        ui_pop();
    }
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
    return ask;
}
static DetailsAsk many_details( const Doc *d, bool editable, float width )
{
    DetailsAsk ask = {};
    const Array<int>& many = g_canvas.many;
    heading( str_fmt( ui_arena(), "%d blocks", many.count ), str( "Drag one and they all go" ), width );
    if ( editable )
    {
        ui_gap( S( 8 ) );
        ui_push( ui_box( 0, sum_size(), sum_size(), ui_key( "group row" ) ) );
        if ( ui_button( "Group", "Ctrl+G: a box with a title around them" ) ) ask.group = true;
        ui_pop();
    }
    section_title( "SELECTED" );
    for ( int i = 0; i < many.count; ++i )
    {
        const Item& it = d->items[many[i]];
        link_row( d, ( 2ull << 32 ) + many[i], str_fmt( ui_arena(), "%s: %s", it.name.p, it.type.p ), T().text, many[i], -1, width );
    }
    return ask;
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

static DetailsAsk details_panel( const Doc *d, bool editable, bool listed, float width )
{
    DetailsAsk ask = {};
    int item = g_canvas.sel_item, wire = g_canvas.sel_wire, group = g_canvas.sel_group;
    Box *b = ui_box( BOX_COLUMN | BOX_SCROLL | BOX_CLIP, fill(), fill(), ui_key( "details", d ? hash_bytes( d->path.p, d->path.n, group >= 0 ? -100 - group : item + 100 ) : 0 ) );
    b->pad = S( T().pad + 2 );
    ui_push( b );
    width -= 2 * b->pad + S( 4 );
    if ( !d )            ui_label( str( "Nothing open." ), T().text_muted );
    else if ( g_canvas.many.count ) ask = many_details( d, editable, width );
    else if ( item >= 0 && d->items[item].kind == ITEM_METHOD ) ask = method_details( d, item, editable, width );
    else if ( item >= 0 && d->items[item].kind != ITEM_BLOCK ) ask = edge_details( d, item, editable, width );
    else if ( item >= 0 && d->composite ) ask = block_details( d, d->items[item], item, editable, false, width );
    else if ( wire >= 0 )        wire_details( d, wire, width );
    else if ( group >= 0 )       ask = group_details( d, group, editable, width );
    else if ( d->self.name.n )   ask = block_details( d, d->self, -1, false, listed, width );
    else heading( d->name, str( "does not parse yet" ), width );
    ui_gap( S( 20 ) );
    ui_pop();
    return ask;
}
