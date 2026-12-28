#pragma once
// The card that comes up for a block. It is the block again with room to explain itself: the same
// sections in the same order, the same marks on the same edges, and beside each member what the
// block has no room for.
#include "marks.cpp"

// Text wrapped to `w`, `most` lines at the longest. Returns the height it took.
static float wrapped( FontId font, float size, float x, float y, float w, Color color, Str s, int most, Align align, bool draw )
{
    float line_h = floorf( size * 1.4f );
    int lines = 0;
    for ( int i = 0; i < s.n && lines < most; ++lines )
    {
        int end = i, k = i;
        while ( k < s.n )
        {
            int word = k;
            while ( word < s.n && s.p[word] == ' ' ) ++word;
            while ( word < s.n && s.p[word] != ' ' ) ++word;
            if ( end > i && text_width( font, size, { s.p + i, word - i } ) > w ) break;
            end = k = word;
        }
        if ( lines + 1 == most ) end = s.n;         // the rest, cut off with dots if it must be
        if ( draw ) d_text_in( font, size, { x, y + lines * line_h, x + w, y + ( lines + 1 ) * line_h }, color, { s.p + i, end - i }, align );
        i = end;
        while ( i < s.n && s.p[i] == ' ' ) ++i;
    }
    return lines * line_h;
}

// What a card says about one member, on a tile of its own so that it is plain what belongs to what.
struct CardMember
{
    Str name;
    Str what;           // toned, beside the name: its value, unit and type
    Str more;           // toned, on a line of its own
    Str brief;
    Str state;          // for a state, its kind, which is its mark
};
// One pass over a card. It is gone through twice: to measure it, then to draw it.
struct Card
{
    float x, y, w;
    bool  draw;
    float tiny, body, row, line, pad;

    void text( FontId f, float size, float x0, float x1, float h, Color c, Str s, Align a = ALIGN_LEFT ) const { if ( draw ) d_text_in( f, size, { x0, y, x1, y + h }, c, s, a ); }
    void rect( Rect r, Color c, float radius = 0 ) const { if ( draw ) d_rect( r, c, radius ); }
    void divide()
    {
        y += S( 8 );
        rect( { x + line, y, x + w - line, y + line }, color_fade( T().block_line, 0.7f ) );
        y += S( 6 );
    }
    void title( Rect col, const char *s, Align a )
    {
        text( FONT_BOLD, tiny, col.x0 + S( 7 ), col.x1 - S( 7 ), row, T().text_muted, str( s ), a );
        y += row + S( 2 );
    }
    // Returns the height of its middle line, where a mark on the card's edge goes.
    float member( Rect col, const CardMember& m, Align a )
    {
        float x0 = col.x0 + S( 7 ), x1 = col.x1 - S( 7 ), top = y, mid = y + S( 2 ) + row * 0.5f, note_h = floorf( tiny * 1.4f );
        if ( m.state.n ) x0 += S( 20 );
        Color note = note_color();
        float h = row + S( 4 ) + ( m.more.n ? note_h : 0 ) + ( m.brief.n ? wrapped( FONT_UI, tiny, 0, 0, x1 - x0, note, m.brief, 2, a, false ) + S( 1 ) : 0 );
        if ( draw )
        {
            d_rect( { col.x0, top, col.x1, top + h }, color_fade( T().text, 0.055f ), S( 4 ) );
            if ( m.state.n ) draw_state_mark( { col.x0 + S( 15 ), mid }, m.state, T().text_state, S( 21 ) );
            // Inward from the edge its mark is on: the name, then the rest in reading order.
            Rect r = { x0, top + S( 2 ), x1, top + S( 2 ) + row };
            d_text_in( FONT_BOLD, body, r, T().block_text, m.name, a );
            float name = text_width( FONT_BOLD, body, m.name ) + S( 8 );
            ( a == ALIGN_RIGHT ? r.x1 : r.x0 ) += a == ALIGN_RIGHT ? -name : name;
            d_toned( FONT_UI, tiny, r, m.what, a );
        }
        y = top + S( 1 ) + row;
        if ( m.more.n && draw ) d_toned( FONT_UI, tiny, { x0, y, x1, y + note_h }, m.more, a );
        if ( m.more.n ) y += note_h;
        if ( m.brief.n ) wrapped( FONT_UI, tiny, x0, y, x1 - x0, note, m.brief, 2, a, draw );
        y = top + h + S( 5 );
        return mid;
    }
    void rest( Rect col, int count, Align a )
    {
        text( FONT_UI, tiny, col.x0 + S( 7 ), col.x1 - S( 7 ), row, T().text_muted, str_fmt( ui_arena(), "and %d more", count ), a );
        y += row;
    }
};
static Card card_pen( float x, float y, float w, bool draw ) { return { x, y, w, draw, S( T().small_size ), S( T().ui_size - 0.5f ), S( 20 ), max_of( 1.f, S( 1 ) ), S( 14 ) }; }
static const int CARD_MOST = 8;         // members in a section, before "and 3 more"

static void card_header( Card *c, const Item& it )
{
    float y0 = c->y, head = S( 52 ), r = S( T().ui_radius ), x0 = c->x + c->line, x1 = c->x + c->w - c->line, right = c->x + c->w - c->pad;
    Color tint = pkg_color( it.pkg );
    c->rect( { x0, y0 + c->line, x1, y0 + head }, T().block_header, r );
    c->rect( { x0, y0 + head - r, x1, y0 + head }, T().block_header );
    c->rect( { x0, y0 + head, x1, y0 + head + 2 * c->line }, tint );
    c->y = y0 + S( 5 );
    c->text( FONT_BOLD, S( T().ui_size + 1.5f ), c->x + c->pad, right, S( 22 ), T().block_text, it.name );
    // The package sits on its own color, so the two are learned together.
    c->y = y0 + S( 28 );
    float at = c->x + c->pad, h = S( 18 );
    NodeName n = node_name( it.full_type );
    if ( n.package.n )
    {
        float chip = text_width( FONT_UI, c->tiny, n.package ) + S( 12 );
        c->rect( { at, c->y, at + chip, c->y + h }, tint, S( 3 ) );
        c->text( FONT_UI, c->tiny, at + S( 6 ), at + chip, h, T().pkg_text, n.package );
        at += chip + S( 7 );
    }
    c->text( FONT_UI, c->tiny, at, right, h, tint, n.name );
    c->text( FONT_UI, c->tiny, at + text_width( FONT_UI, c->tiny, n.name ) + S( 6 ), right, h, it.units_due ? T().warn : T().type_text, it.units );
    c->y = y0 + head + 2 * c->line + S( 8 );
}
static void card_about( Card *c, const Item& it )
{
    float x0 = c->x + c->pad, x1 = c->x + c->w - c->pad;
    // What it does here, and then what it is anywhere.
    if ( it.role_about.n ) c->y += wrapped( FONT_UI, c->body, x0, c->y, x1 - x0, T().text, it.role_about, 6, ALIGN_LEFT, c->draw ) + S( 5 );
    if ( it.about.n ) c->y += wrapped( FONT_UI, c->body, x0, c->y, x1 - x0, it.role_about.n ? note_color() : T().text, it.about, 6, ALIGN_LEFT, c->draw );
    else if ( !it.role_about.n ) { c->text( FONT_UI, c->body, x0, x1, c->row, T().text_muted, str( "No description in the source yet." ) ); c->y += c->row; }
    if ( it.formula.n ) c->y += S( 5 );
    for ( int i = 0; i < it.formula.n; )
    {
        int e = i;
        while ( e < it.formula.n && it.formula.p[e] != '\n' ) ++e;
        c->text( FONT_MONO, S( T().mono_size - 0.5f ), x0 + c->pad, x1, c->row, T().text, { it.formula.p + i, e - i } );
        c->y += c->row;
        i = e + 1;
    }
}
static void card_settings( Card *c, const Item& it, Rect col )
{
    c->title( col, "SETTINGS", ALIGN_LEFT );
    for ( int i = 0; i < it.settings.count; ++i )
    {
        if ( i == CARD_MOST ) { c->rest( col, it.settings.count - i, ALIGN_LEFT ); break; }
        const Setting& s = it.settings[i];
        bool lacks = setting_lacks( it, s );
        float mid = c->member( col, { s.name, setting_text( it, s ), {}, s.brief, {} }, ALIGN_LEFT );
        if ( c->draw ) draw_square( { c->x, mid }, lacks ? T().warn : T().setting, lacks, S( 9 ) );
    }
}
static void card_inputs( Card *c, const Item& it, Rect col )
{
    c->title( col, "INPUTS", ALIGN_LEFT );
    for ( int i = 0; i < it.in.count; ++i )
    {
        if ( i == CARD_MOST ) { c->rest( col, it.in.count - i, ALIGN_LEFT ); break; }
        const Port& p = it.in[i];
        bool open = !it.whole && !p.wires;
        float mid = c->member( col, { p.name, member_text( {}, p.type, p.scalar ), open ? toned( TONE_WARN, str( "needs a source" ) ) : Str{}, p.brief, {} }, ALIGN_LEFT );
        if ( c->draw ) draw_port( { c->x, mid }, open ? T().warn : T().port, open, S( 8 ) );
    }
}
// Those that come from states alone, or the others.
static void card_outputs( Card *c, const Item& it, Rect col, bool held )
{
    c->title( col, "OUTPUTS", ALIGN_RIGHT );
    int shown = 0, all = held_outputs( it );
    if ( !held ) all = it.out.count - all;
    for ( int i = 0; i < it.out.count; ++i )
    {
        const Port& p = it.out[i];
        if ( p.held != held ) continue;
        if ( shown++ == CARD_MOST ) { c->rest( col, all - CARD_MOST, ALIGN_RIGHT ); break; }
        // Being beside the inputs says that it depends on them, unless it is only on some.
        Str more = p.partial ? output_kind( p ) : Str{};
        float mid = c->member( col, { p.name, member_text( {}, p.type, p.scalar ), more, p.brief, {} }, ALIGN_RIGHT );
        if ( c->draw ) draw_port( { c->x + c->w, mid }, T().port, false, S( 8 ) );
    }
}
static void card_states( Card *c, const Item& it, Rect col )
{
    c->title( col, "STATES", ALIGN_LEFT );
    if ( it.states_inside )
    {
        c->text( FONT_UI, c->tiny, col.x0 + S( 7 ), col.x1, c->row, T().text_state, it.inside_note );
        c->y += c->row;
    }
    for ( int i = 0; i < it.states.count; ++i )
    {
        if ( i == CARD_MOST ) { c->rest( col, it.states.count - i, ALIGN_LEFT ); break; }
        const State& s = it.states[i];
        c->member( col, { s.name, tone_join( member_text( {}, s.type, s.scalar ), toned( TONE_STATE, s.kind ) ), start_text( s ), s.brief, s.kind }, ALIGN_LEFT );
    }
}

static float node_card( const void *about, float x, float y, float w, bool draw )
{
    const Item& it = *(const Item *)about;
    Card c = card_pen( x, y, w, draw );
    card_header( &c, it );
    card_about( &c, it );

    const float gap = S( 10 ), mid = x + w * 0.5f;
    const Rect whole = { x + gap, 0, x + w - gap, 0 };
    // Two lists side by side, or one with the whole width when the other has nothing in it.
    auto pair = [&]( bool left, bool right, auto&& draw_left, auto&& draw_right )
    {
        if ( !left && !right ) return;
        c.divide();
        float top = c.y, bottom = top;
        if ( left )  { draw_left( Rect{ whole.x0, 0, right ? mid - gap * 0.5f : whole.x1, 0 } ); bottom = c.y; c.y = top; }
        if ( right ) { draw_right( Rect{ left ? mid + gap * 0.5f : whole.x0, 0, whole.x1, 0 } ); bottom = max_of( bottom, c.y ); }
        c.y = bottom;
    };
    int held = held_outputs( it );
    if ( it.settings.count ) { c.divide(); card_settings( &c, it, whole ); }
    pair( it.in.count > 0, it.out.count > held, [&]( Rect col ) { card_inputs( &c, it, col ); }, [&]( Rect col ) { card_outputs( &c, it, col, false ); } );
    pair( it.states.count || it.states_inside, held > 0, [&]( Rect col ) { card_states( &c, it, col ); }, [&]( Rect col ) { card_outputs( &c, it, col, true ); } );

    if ( it.composite || it.more )
    {
        c.divide();
        float x0 = x + c.pad, x1 = x + w - c.pad;
        if ( it.more ) c.text( FONT_UI, c.tiny, x0, x1, c.row, T().accent, str( "More in Details: click the block" ) );
        if ( it.composite ) c.text( FONT_UI, c.tiny, x0, x1, c.row, T().text_muted, str_fmt( ui_arena(), it.more ? "%d blocks inside: double-click" : "Made of %d blocks. Double-click to look inside.", it.inside ), it.more ? ALIGN_RIGHT : ALIGN_LEFT );
        c.y += c.row;
    }
    return c.y + S( 8 ) - y;
}
