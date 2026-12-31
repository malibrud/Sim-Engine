#pragma once
// The buttons of the toolbar: a picture and a word, in the style of EnginPlot's. When the window has
// no room for all of the words, some go, and then the rest. And the menus that two of them open.
#include "plot.cpp"

// Strokes in a box 18 wide and high. M starts a line and L carries it on; O is a circle by center and
// radius, R a rectangle by corner and size, B a solid one.
static const char ICON_NEW[]      = "M10 2L3.5 2L3.5 16L14.5 16L14.5 6.5L10 2L10 6.5L14.5 6.5";
static const char ICON_OPEN[]     = "M2 15L2 3L7 3L9 5L16 5L16 15L2 15M2 8.5L16 8.5";
static const char ICON_SAVE[]     = "M2.5 2.5L12.5 2.5L15.5 5.5L15.5 15.5L2.5 15.5L2.5 2.5M5.5 2.5L5.5 6.5L11.5 6.5L11.5 2.5M5.5 15.5L5.5 10.5L12.5 10.5L12.5 15.5";
static const char ICON_EXPORT[]   = "M9 11L9 2M5.5 5.5L9 2L12.5 5.5M2 11L2 16L16 16L16 11";
static const char ICON_UNDO[]     = "M6 3L2.5 6.5L6 10M2.5 6.5L11 6.5L13.8 7.6L15.2 10L14.6 12.8L12.4 14.6L8 14.8";
static const char ICON_REDO[]     = "M12 3L15.5 6.5L12 10M15.5 6.5L7 6.5L4.2 7.6L2.8 10L3.4 12.8L5.6 14.6L10 14.8";
static const char ICON_BACK[]     = "M15 9L3 9M8 4L3 9L8 14";
static const char ICON_RUN[]      = "M5 3L14.5 9L5 15L5 3";
static const char ICON_STOP[]     = "B4.5 4.5 9 9";
static const char ICON_PAUSE[]    = "M6 3.5L6 14.5M12 3.5L12 14.5";
static const char ICON_STEP[]     = "M4 3.5L11.5 9L4 14.5L4 3.5M14.5 3.5L14.5 14.5";
static const char ICON_CLOCK[]    = "O9 9 7M9 5L9 9L12 11";
static const char ICON_FIT[]      = "M2 6L2 2L6 2M12 2L16 2L16 6M16 12L16 16L12 16M6 16L2 16L2 12";
static const char ICON_NODES[]    = "M2.8 3.5L2.8 14.5M2.8 3.5L4 3.5M7 3.5L16 3.5M2.8 9L7 9M10 9L16 9M2.8 14.5L7 14.5M10 14.5L16 14.5";
static const char ICON_DETAILS[]  = "R2 2.5 14 13M10.5 2.5L10.5 15.5M12.5 6L14 6M12.5 9L14 9";
static const char ICON_SIMULATE[] = "M2 2L2 16L16 16M4.5 12L6.5 6L9 11L11.5 5L15 9";
static const char ICON_LOG[]      = "R2 2.5 14 13M5 6L7.5 8.5L5 11M9.5 11.5L13 11.5";
static const char ICON_MORE[]     = "B2 8 2.5 2.5B7.8 8 2.5 2.5B13.6 8 2.5 2.5";

// Strokes meet at their ends, so the color has to be opaque or the joints show.
static void draw_icon( const char *p, V2 corner, Color c )
{
    const float width = 1.4f * g_ui.scale;
    V2 at = {};
    while ( *p )
    {
        const char op = *p++;
        float v[4] = {};
        for ( int i = 0, n = op == 'R' || op == 'B' ? 4 : op == 'O' ? 3 : 2; i < n; ++i )
        {
            char *end;
            v[i] = strtof( p, &end ) * g_ui.scale;
            p = end;
        }
        const V2 to = corner + V2{ v[0], v[1] };
        if ( op == 'L' ) d_line( at, to, width, c );
        if ( op == 'R' ) d_box( rect_grow( { to.x, to.y, to.x + v[2], to.y + v[3] }, width * 0.5f ), 0, c, 1.5f * g_ui.scale, width );
        if ( op == 'B' ) d_rect( { to.x, to.y, to.x + v[2], to.y + v[3] }, c );
        if ( op == 'O' ) d_box( rect_grow( { to.x, to.y, to.x, to.y }, v[2] + width * 0.5f ), 0, c, v[2] + width * 0.5f, width );
        at = to;
    }
}

enum ToolMenu { MENU_NONE, MENU_NEW, MENU_MORE, MENU_COUNT };
// Which words go first. A button that never has one says so in its tip alone.
enum ToolWords { WORDS_FIRST, WORDS_LAST, WORDS_STAY, WORDS_NONE, WORDS_COUNT };
struct Tool
{
    const char *id, *icon, *tip;
    ToolWords words;
    bool on, off;               // `off`: it does nothing now
    const char *word;           // when that is not its `id`
    Color fill;
    ToolMenu menu;              // the one it opens
    float least;                // the word is at least this wide, so that another one does not move the rest
};
static struct
{
    ToolMenu menu;
    Rect  menu_by[MENU_COUNT];  // where their buttons are
    int   level;                // how many kinds of words are gone
    float words[WORDS_COUNT];   // how wide they are, this frame
} g_tools;

static float tool_word( const char *s ) { return ceilf( text_width( FONT_UI, S( T().small_size ), str( s ) ) ); }
static float tool_height() { return S( T().row_height + 6 ); }
static void draw_tool( Box *b )
{
    const Tool *t = (const Tool *)b->user;
    const float y = floorf( ( b->rect.y0 + b->rect.y1 ) * 0.5f ), x = b->rect.x0 + S( 8 );
    draw_icon( t->icon, { floorf( x ), floorf( y - S( 9 ) ) }, b->color );
    if ( t->words != WORDS_NONE && t->words >= g_tools.level ) d_text_in( FONT_UI, S( T().small_size ), { x + S( 24 ), b->rect.y0, b->rect.x1, b->rect.y1 }, b->color, str( t->word ? t->word : t->id ) );
    if ( !t->menu ) return;
    g_tools.menu_by[t->menu] = b->rect;
    if ( t->menu == MENU_MORE ) return;
    const V2 at = { b->rect.x1 - S( 11 ), y };
    d_line( { at.x - S( 3 ), at.y - S( 1.5f ) }, { at.x, at.y + S( 1.5f ) }, S( 1.4f ), b->color );
    d_line( { at.x, at.y + S( 1.5f ) }, { at.x + S( 3 ), at.y - S( 1.5f ) }, S( 1.4f ), b->color );
}
static bool tool_button( const Tool& tool )
{
    Tool *t = (Tool *)arena_push( ui_arena(), sizeof( Tool ) );
    *t = tool;
    float w = S( 34 );
    if ( t->menu == MENU_NEW ) w += S( 9 );
    if ( t->words != WORDS_NONE )
    {
        const float word = S( 6 ) + max_of( tool_word( t->word ? t->word : t->id ), t->least );
        g_tools.words[t->words] += word;
        if ( t->words >= g_tools.level ) w += word;
    }
    Box *b = ui_box( t->off ? 0 : BOX_CLICK | BOX_HOT, px( w ), px( tool_height() ), ui_key( t->id, ui_key( "toolbar" ) ) );
    b->radius = S( T().ui_radius + 1 );
    b->draw = draw_tool;
    b->user = t;
    b->color = t->off ? color_mix( T().panel_bg, T().text_muted, 0.5f ) : T().text;
    b->fill = t->fill ? t->fill : t->on || ( t->menu && g_tools.menu == t->menu ) ? color_fade( T().accent, 0.22f ) : 0;
    const Signal s = ui_signal( b );
    if ( s.hover && ( t->words == WORDS_NONE || t->words < g_tools.level ) ) tip_line( TONE_PLAIN, str( t->word ? t->word : t->id ) );
    if ( s.hover && t->tip ) tip_line( TONE_PLAIN, str( t->tip ) );
    if ( s.clicked && !t->off && t->menu ) g_tools.menu = t->menu;
    return s.clicked && !t->off;
}

// What the boxes of the bar take, without those that fill what is left.
static float tools_width( const Box *b )
{
    float w = 2 * b->pad;
    for ( const Box *c = b->first; c; c = c->next )
        w += c->size[0].kind == SZ_PX ? c->size[0].value : c->size[0].kind == SZ_TEXT ? text_width( c->font, c->font_size, c->text ) + 2 * c->size[0].value : c->size[0].kind == SZ_SUM ? tools_width( c ) : 0;
    return w;
}
// Once all of the bar is there: which words the next frame has room for.
static void tools_fit( const Box *bar, float room )
{
    float w = tools_width( bar );
    for ( int k = 0; k < g_tools.level; ++k ) w += g_tools.words[k];        // with all of them
    int level = 0;
    while ( level < WORDS_STAY && w > room ) w -= g_tools.words[level++];
    if ( level != g_tools.level ) g_ui.animating = true;
    g_tools.level = level;
    for ( float& k : g_tools.words ) k = 0;
}

// ─── Their menus ─────────────────────────────────────────────────────────────

// Over everything, so it comes after everything. A press beside it closes it and does no more.
static bool menu_begin( ToolMenu menu, float w )
{
    if ( g_tools.menu != menu ) return false;
    ui_push( g_ui.root );
    Box *shade = ui_box( BOX_FLOAT | BOX_CLICK | BOX_WHEEL, px( g_ui.root->size[0].value ), px( g_ui.root->size[1].value ), ui_key( "menu shade" ) );
    if ( ui_signal( shade ).pressed ) g_tools.menu = MENU_NONE;
    const Rect by = g_tools.menu_by[menu];
    Box *box = ui_box( BOX_FLOAT | BOX_SHADOW | BOX_COLUMN | BOX_CLICK, px( S( w ) ), sum_size(), ui_key( "menu" ) );
    box->fill = T().tooltip_bg;
    box->border = T().panel_line;
    box->radius = S( T().ui_radius );
    box->pad = S( 5 );
    box->at = { floorf( min_of( by.x0, g_ui.root->size[0].value - S( w ) - S( 6 ) ) ), by.y1 + S( 5 ) };
    ui_push( box );
    return true;
}
static void menu_end() { ui_pop(); ui_pop(); }
// `says` is at its right-hand end: what it is set to, or its key. One that is `set` leaves the menu open.
static bool menu_row( const char *name, const char *says, const char *tip, bool set = false, bool off = false )
{
    Box *b = ui_box( off ? 0 : BOX_CLICK | BOX_HOT, fill(), px( S( T().row_height + 2 ) ), ui_key( name, ui_key( "menu" ) ) );
    b->radius = S( T().ui_radius );
    const Signal s = ui_signal( b );
    if ( s.hover && tip ) tip_line( TONE_PLAIN, str( tip ) );
    ui_push( b );
    ui_label( str( name ), off ? color_fade( T().text_muted, 0.5f ) : T().text, S( 8 ) );
    ui_fill();
    ui_label( str( says ), T().text_muted, S( 8 ) )->font_size = S( T().small_size );
    ui_pop();
    if ( s.clicked && !off && !set ) g_tools.menu = MENU_NONE;
    return s.clicked && !off;
}
