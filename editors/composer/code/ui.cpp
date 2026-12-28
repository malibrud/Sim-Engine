#pragma once
// The immediate-mode UI core, after Ryan Fleury's design. Code describes the whole interface
// every frame as a tree of boxes; each box says how it wants to be sized, a few passes settle
// the tree, and it is drawn and thrown away. What must outlive a frame (hover fades, scroll,
// focus) is kept in a small table by key.
//
// Input is tested against the boxes of the previous frame, which are the ones on screen.
#include "draw.cpp"
#include "theme.cpp"

enum SizeKind
{
    SZ_PX,          // value pixels
    SZ_TEXT,        // the text, plus `value` on each side
    SZ_PCT,         // a share of the parent
    SZ_SUM,         // whatever the children need
};
// `strict` is the share of the size a box keeps when its parent runs out of room.
struct Size { SizeKind kind; float value, strict; };
static Size px( float v, float strict = 1 )   { return { SZ_PX, v, strict }; }
static Size text_size( float pad )            { return { SZ_TEXT, pad, 1 }; }
static Size pct( float v, float strict = 0 )  { return { SZ_PCT, v, strict }; }
static Size sum_size()                        { return { SZ_SUM, 0, 1 }; }
static Size fill()                            { return pct( 1, 0 ); }

enum BoxFlags
{
    BOX_COLUMN    = 1 << 0,     // children stack downward; otherwise across
    BOX_CLICK     = 1 << 1,
    BOX_CLIP      = 1 << 2,
    BOX_SCROLL    = 1 << 3,     // vertical, and implies the wheel
    BOX_WHEEL     = 1 << 4,     // takes the wheel without scrolling itself
    BOX_HOT       = 1 << 5,     // tints under the mouse
    BOX_FLOAT     = 1 << 6,     // placed at `at`, outside the parent's flow
    BOX_CENTER    = 1 << 7,     // text centred
    BOX_SHADOW    = 1 << 8,
};

struct UI_State { u64 key; float hot, press, scroll, scroll_to; int frame; };
struct Box;
typedef void BoxDraw( Box *b );
struct Box
{
    Box  *parent, *first, *last, *next;
    u64   key;
    int   flags;
    Size  size[2];
    float want[2];
    Rect  rect;
    V2    at;
    Str   text;
    FontId font;
    float font_size;
    Color color, fill, border;
    float radius, pad;
    BoxDraw *draw;
    void *user;
    UI_State *state;
    float content;              // BOX_SCROLL: the children's total height
};
// Draws at `x`, `y`, or only measures. Returns its height.
typedef float CardFn( const void *about, float x, float y, float w, bool draw );
struct UI_Hit { u64 key; Rect rect; int flags; };
struct Signal { bool hover, down, pressed, clicked, double_clicked, right_clicked, dragging; V2 drag; };

struct UI
{
    Arena  arena[2];            // this frame's boxes and the last one's
    int    frame;
    Theme  theme;
    float  scale, dt;
    Box   *root, *top;
    UI_State states[4096];
    Array<UI_Hit> hits;
    V2     mouse, mouse_last, press_at;
    u64    hot, wheel_hot, active, focus;
    int    active_button;
    bool   moved;               // the pressed mouse has travelled far enough to be a drag
    bool   pressed, clicked, double_clicked, right_clicked;
    float  wheel_x, wheel_y;
    bool   animating;
    Cursor cursor;
    Str    tip;                 // what this frame's hover has to say; see tip_line
    CardFn *tip_card;           // or a drawing in place of the text; see tip_show_card
    const void *tip_about;
    float  tip_card_w;
    Rect   tip_by;              // the thing it is about, to sit below; empty for the mouse
    bool   tip_open;
    u64    tip_key, tip_shut;   // tip_shut: the one a click has dismissed
    bool   tip_hold;            // none until the mouse leaves `tip_held_at`: something was just put down there
    V2     tip_held_at;
    double tip_rest, tip_seen;  // when the mouse came to rest; when a tooltip was last up
    V2     tip_at;
    int    caret;
    bool   all;                 // all of the field in focus is selected: typing replaces it
};
static UI g_ui;

static float     S( float v )  { return floorf( v * g_ui.scale + 0.5f ); }
static Arena    *ui_arena()    { return &g_ui.arena[g_ui.frame & 1]; }
static const Theme& T()        { return g_ui.theme; }
static u64 ui_key( const char *s, u64 seed = 0 ) { return hash_bytes( s, strlen( s ), seed ? seed : 14695981039346656037ull ) | 1; }

static UI_State *ui_state( u64 key )
{
    u32 slot = (u32)( key >> 13 ) & 4095;
    UI_State *spare = nullptr;
    for ( int i = 0; i < 64; ++i, slot = ( slot + 1 ) & 4095 )
    {
        UI_State *s = &g_ui.states[slot];
        if ( s->key == key ) { s->frame = g_ui.frame; return s; }
        if ( !spare && ( !s->key || s->frame < g_ui.frame - 600 ) ) spare = s;
        if ( !s->key ) break;
    }
    if ( !spare ) spare = &g_ui.states[slot];
    *spare = {};
    spare->key = key;
    spare->frame = g_ui.frame;
    return spare;
}
// Moves toward a target at the theme's rate, and asks for more frames until it is there.
static float ui_toward( float v, float target, float snap = 0.004f )
{
    float k = T().anim_ms > 0 ? 1.f - expf( -g_ui.dt * 1000.f / T().anim_ms ) : 1.f;
    v += ( target - v ) * k;
    if ( fabsf( target - v ) < snap ) return target;
    g_ui.animating = true;
    return v;
}

static Box *ui_box( int flags, Size w, Size h, u64 key = 0 )
{
    Box *b = (Box *)arena_push( ui_arena(), sizeof( Box ) );
    b->flags = flags;
    b->size[0] = w;
    b->size[1] = h;
    b->key = key;
    b->font = FONT_UI;
    b->font_size = S( T().ui_size );
    b->color = T().text;
    b->parent = g_ui.top;
    if ( key ) b->state = ui_state( key );
    if ( b->parent )
    {
        if ( b->parent->last ) b->parent->last->next = b;
        else b->parent->first = b;
        b->parent->last = b;
    }
    return b;
}
static Box *ui_push( Box *b ) { g_ui.top = b; return b; }
static void ui_pop()          { g_ui.top = g_ui.top->parent; }

static Signal ui_signal( const Box *b )
{
    Signal s = {};
    if ( !b->key ) return s;
    s.hover          = g_ui.hot == b->key && ( !g_ui.active || g_ui.active == b->key );
    s.down           = g_ui.active == b->key;
    s.pressed        = s.down && g_ui.pressed;
    s.clicked        = g_ui.hot == b->key && g_ui.clicked && s.down;
    s.double_clicked = g_ui.hot == b->key && g_ui.double_clicked;
    s.right_clicked  = g_ui.hot == b->key && g_ui.right_clicked;
    s.dragging       = s.down && g_ui.moved;
    if ( s.dragging ) s.drag = g_ui.mouse - g_ui.mouse_last;
    return s;
}

// ─── Toned text ──────────────────────────────────────────────────────────────
// A line that changes color as it goes: a byte below TONE_END sets the tone of what follows.

enum Tone { TONE_PLAIN = 1, TONE_QUIET, TONE_WARN, TONE_VALUE, TONE_UNIT, TONE_TYPE, TONE_STATE, TONE_END };
static Color tone_color( Tone t )
{
    switch ( t )
    {
        case TONE_QUIET: return T().text_muted;
        case TONE_WARN:  return T().warn;
        case TONE_VALUE: return T().text_value;
        case TONE_UNIT:  return T().text_unit;
        case TONE_TYPE:  return T().text_type;
        case TONE_STATE: return T().text_state;
        default:         return T().text;
    }
}
static Str toned( Tone t, Str s ) { return s.n ? str_fmt( ui_arena(), "%c%.*s", t, s.n, s.p ) : Str{}; }
// Two toned parts with a space between them, or whichever there is.
static Str tone_join( Str a, Str b ) { return !a.n ? b : !b.n ? a : str_fmt( ui_arena(), "%.*s  %.*s", a.n, a.p, b.n, b.p ); }

// The next stretch in one tone. `tone` carries over from one call to the next.
static bool tone_next( Str s, int *i, Tone *tone, Str *run )
{
    while ( *i < s.n && s.p[*i] < TONE_END && s.p[*i] > 0 ) *tone = (Tone)s.p[( *i )++];
    int from = *i;
    while ( *i < s.n && ( s.p[*i] >= TONE_END || s.p[*i] < 0 ) ) ++*i;
    *run = { s.p + from, *i - from };
    return run->n > 0;
}
static Str untoned( Str s )
{
    char *out = (char *)arena_push( ui_arena(), (size_t)s.n + 1 );
    int n = 0;
    for ( int i = 0; i < s.n; ++i ) if ( !( s.p[i] > 0 && s.p[i] < TONE_END ) ) out[n++] = s.p[i];
    out[n] = 0;
    return { out, n };
}
static float toned_width( FontId font, float size, Str s )
{
    float w = 0;
    Tone tone = TONE_PLAIN;
    Str run;
    for ( int i = 0; tone_next( s, &i, &tone, &run ); ) w += text_width( font, size, run );
    return w;
}
static void d_toned( FontId font, float size, Rect r, Str s, Align align = ALIGN_LEFT )
{
    if ( align == ALIGN_RIGHT ) r.x0 = max_of( r.x0, r.x1 - toned_width( font, size, s ) );
    Tone tone = TONE_PLAIN;
    Str run;
    for ( int i = 0; r.x0 < r.x1 && tone_next( s, &i, &tone, &run ); )
    {
        d_text_in( font, size, r, tone_color( tone ), run );
        r.x0 += text_width( font, size, run );
    }
}

// ─── A frame ─────────────────────────────────────────────────────────────────

static bool ui_begin( int w, int h, float scale, float dt )
{
    g_ui.scale = scale;
    g_ui.dt = dt;
    g_ui.animating = false;
    g_ui.cursor = CURSOR_ARROW;
    g_ui.tip = {};
    g_ui.tip_by = {};
    g_ui.tip_card = nullptr;
    g_ui.mouse_last = g_ui.mouse;
    g_ui.mouse = os_mouse();
    g_ui.pressed = g_ui.clicked = g_ui.double_clicked = g_ui.right_clicked = false;
    g_ui.wheel_x = g_ui.wheel_y = 0;
    bool inside = os_mouse_in_window();

    g_ui.hot = g_ui.wheel_hot = 0;
    if ( inside || g_ui.active )
        for ( int i = 0; i < g_ui.hits.count; ++i )
        {
            const UI_Hit& hit = g_ui.hits[i];
            if ( !rect_has( hit.rect, g_ui.mouse ) ) continue;
            if ( hit.flags & BOX_CLICK ) g_ui.hot = hit.key;
            if ( hit.flags & ( BOX_SCROLL | BOX_WHEEL ) ) g_ui.wheel_hot = hit.key;
        }
    bool released = false;
    for ( int i = 0; i < os_event_count(); ++i )
    {
        OS_Event *e = os_event( i );
        if ( e->kind == EV_MOUSE_DOWN && !g_ui.active )
        {
            g_ui.active = g_ui.hot;
            g_ui.active_button = e->key;
            g_ui.press_at = g_ui.mouse_last = g_ui.mouse;
            g_ui.moved = false;
            g_ui.pressed = true;
            g_ui.focus = 0;
            g_ui.all = false;
        }
        if ( e->kind == EV_MOUSE_UP && e->key == g_ui.active_button ) released = true;
        if ( e->kind == EV_DOUBLE_CLICK ) g_ui.double_clicked = true;
        if ( e->kind == EV_WHEEL ) { g_ui.wheel_x += e->wheel_x; g_ui.wheel_y += e->wheel_y; }
    }
    V2 d = g_ui.mouse - g_ui.press_at;
    if ( g_ui.active && fabsf( d.x ) + fabsf( d.y ) > 4 * scale ) g_ui.moved = true;
    if ( released )
    {
        if ( g_ui.active_button == MOUSE_LEFT )  g_ui.clicked = !g_ui.moved;
        if ( g_ui.active_button == MOUSE_RIGHT ) g_ui.right_clicked = !g_ui.moved;
    }

    ++g_ui.frame;
    arena_reset( ui_arena() );
    g_ui.root = g_ui.top = nullptr;
    g_ui.root = ui_push( ui_box( BOX_COLUMN, px( (float)w ), px( (float)h ) ) );
    return released;
}

static void size_down( Box *b )             // from the text and the parent
{
    for ( int a = 0; a < 2; ++a )
    {
        Size s = b->size[a];
        if ( s.kind == SZ_PX )   b->want[a] = s.value;
        if ( s.kind == SZ_TEXT ) b->want[a] = ( a ? b->font_size * 1.35f : ceilf( text_width( b->font, b->font_size, b->text ) ) ) + 2 * s.value;
        if ( s.kind == SZ_PCT && b->parent ) b->want[a] = ( b->parent->want[a] - 2 * b->parent->pad ) * s.value;
    }
    for ( Box *c = b->first; c; c = c->next ) size_down( c );
}
static void size_up( Box *b )               // from the children
{
    for ( Box *c = b->first; c; c = c->next ) size_up( c );
    int along = b->flags & BOX_COLUMN ? 1 : 0;
    for ( int a = 0; a < 2; ++a )
    {
        if ( b->size[a].kind != SZ_SUM ) continue;
        float t = 0;
        for ( Box *c = b->first; c; c = c->next )
        {
            if ( c->flags & BOX_FLOAT || ( a != along && c->size[a].kind == SZ_PCT ) ) continue;
            t = a == along ? t + c->want[a] : max_of( t, c->want[a] );
        }
        b->want[a] = t + 2 * b->pad;
    }
}
static void place( Box *b )                 // make it fit, then position
{
    int along = b->flags & BOX_COLUMN ? 1 : 0, across = 1 - along;
    float room[2] = { rect_w( b->rect ) - 2 * b->pad, rect_h( b->rect ) - 2 * b->pad };
    float total = 0, slack = 0;
    for ( Box *c = b->first; c; c = c->next )
    {
        if ( c->flags & BOX_FLOAT ) continue;
        for ( int a = 0; a < 2; ++a ) if ( c->size[a].kind == SZ_PCT ) c->want[a] = room[a] * c->size[a].value;
        if ( !( ( b->flags & BOX_SCROLL ) && across == 1 ) ) c->want[across] = min_of( c->want[across], max_of( c->want[across] * c->size[across].strict, room[across] ) );
        total += c->want[along];
        slack += c->want[along] * ( 1 - c->size[along].strict );
    }
    float over = b->flags & BOX_SCROLL ? 0 : total - room[along];
    float give = over > 0 && slack > 0 ? min_of( over / slack, 1.f ) : 0;
    float scroll = 0;
    if ( b->flags & BOX_SCROLL && b->state )
    {
        b->content = total;
        UI_State *s = b->state;
        if ( g_ui.wheel_hot == b->key ) s->scroll_to -= g_ui.wheel_y * S( T().row_height ) * 3;
        s->scroll_to = clamp_of( s->scroll_to, 0.f, max_of( total - room[1], 0.f ) );
        s->scroll = ui_toward( s->scroll, s->scroll_to, 0.5f );
        scroll = floorf( s->scroll );
    }
    float at = ( along ? b->rect.y0 : b->rect.x0 ) + b->pad - ( along ? scroll : 0 );
    for ( Box *c = b->first; c; c = c->next )
    {
        if ( c->flags & BOX_FLOAT ) c->rect = { c->at.x, c->at.y, c->at.x + c->want[0], c->at.y + c->want[1] };
        else
        {
            c->want[along] -= c->want[along] * ( 1 - c->size[along].strict ) * give;
            float x = along ? b->rect.x0 + b->pad : at, y = along ? at : b->rect.y0 + b->pad;
            if ( !along && c->want[1] < room[1] ) y += floorf( ( room[1] - c->want[1] ) * 0.5f );   // rows centre their children
            c->rect = { floorf( x ), floorf( y ), floorf( x + c->want[0] ), floorf( y + c->want[1] ) };
            at += c->want[along];
        }
        place( c );
    }
}
static void draw_box( Box *b, Array<UI_Hit> *hits )
{
    Rect seen = rect_clip( b->rect, d_clip() );
    if ( b->key && ( b->flags & ( BOX_CLICK | BOX_SCROLL | BOX_WHEEL ) ) && rect_w( seen ) > 0 && rect_h( seen ) > 0 )
        push( ui_arena(), hits, UI_Hit{ b->key, seen, b->flags } );
    if ( rect_w( seen ) <= 0 && !( b->flags & BOX_FLOAT ) ) return;
    if ( b->flags & BOX_SHADOW ) d_shadow( { b->rect.x0, b->rect.y0 + S( 3 ), b->rect.x1, b->rect.y1 + S( 3 ) }, T().shadow, b->radius, S( 8 ) );
    if ( b->border ) d_box( b->rect, b->fill, b->border, b->radius, max_of( 1.f, floorf( g_ui.scale ) ) );
    else d_rect( b->rect, b->fill, b->radius );
    if ( b->state && ( b->flags & BOX_HOT ) )
    {
        b->state->hot   = ui_toward( b->state->hot, g_ui.hot == b->key && ( !g_ui.active || g_ui.active == b->key ) ? 1.f : 0.f );
        b->state->press = ui_toward( b->state->press, g_ui.active == b->key ? 1.f : 0.f );
        d_rect( b->rect, color_fade( T().hover, b->state->hot ), b->radius );
        d_rect( b->rect, color_fade( T().press, b->state->press ), b->radius );
    }
    bool clip = b->flags & ( BOX_CLIP | BOX_SCROLL );
    if ( clip ) d_push_clip( b->rect );
    if ( b->draw ) b->draw( b );
    if ( b->text.n )
    {
        float pad = b->size[0].kind == SZ_TEXT ? b->size[0].value : b->pad;
        Rect r = { b->rect.x0 + pad, b->rect.y0, b->rect.x1 - pad, b->rect.y1 };
        d_text_in( b->font, b->font_size, r, b->color, b->text, b->flags & BOX_CENTER ? ALIGN_CENTER : ALIGN_LEFT );
    }
    for ( Box *c = b->first; c; c = c->next ) draw_box( c, hits );
    float view = rect_h( b->rect );
    if ( b->flags & BOX_SCROLL && b->content > view + 1 )
    {
        float h = max_of( view * view / b->content, S( 24 ) ), t = b->state->scroll / ( b->content - view );
        float y = b->rect.y0 + ( view - h ) * t;
        d_rect( { b->rect.x1 - S( 6 ), y + 2, b->rect.x1 - S( 2 ), y + h - 2 }, color_fade( T().text_muted, 0.45f ), S( 2 ) );
    }
    if ( clip ) d_pop_clip();
}

// Adds to this frame's tooltip, wrapping long text.
static void tip_line( Tone tone, Str s )
{
    if ( !s.n ) return;
    char *out = (char *)arena_push( ui_arena(), (size_t)g_ui.tip.n + (size_t)s.n * 3 + 8 );
    int n = g_ui.tip.n, col = 0;
    if ( n ) { memcpy( out, g_ui.tip.p, n ); out[n++] = '\n'; }
    out[n++] = (char)tone;
    for ( int i = 0; i < s.n; ++i )
    {
        int word = i;
        while ( word < s.n && s.p[word] != ' ' ) ++word;
        if ( col && s.p[i] != ' ' && ( i == 0 || s.p[i - 1] == ' ' ) && col + word - i > 58 ) { out[n++] = '\n'; out[n++] = (char)tone; col = 0; }
        out[n++] = s.p[i];
        ++col;
    }
    out[n] = 0;
    g_ui.tip = { out, n };
}

// Shows a drawing instead. `about` is handed to it, and tells one from the next.
static void tip_show_card( CardFn *fn, const void *about, float w )
{
    g_ui.tip_card = fn;
    g_ui.tip_about = about;
    g_ui.tip_card_w = w;
}

// A tooltip waits for the mouse to rest, so none appear on the way across the drawing. Once
// one has been up, its neighbours answer at once.
static bool tip_due()
{
    double now = os_time();
    V2 m = g_ui.mouse - g_ui.tip_at;
    u64 key = g_ui.tip_card ? hash_bytes( &g_ui.tip_about, sizeof g_ui.tip_about ) : g_ui.tip.n ? hash_bytes( g_ui.tip.p, g_ui.tip.n ) : 0;
    if ( g_ui.active ) g_ui.tip_shut = key;             // a press is an answer in itself
    if ( key != g_ui.tip_shut && !g_ui.active ) g_ui.tip_shut = 0;
    if ( g_ui.tip_open ) g_ui.tip_seen = now;
    bool fresh = key != g_ui.tip_key;
    if ( fresh || fabsf( m.x ) + fabsf( m.y ) > S( 3 ) ) { g_ui.tip_rest = now; g_ui.tip_at = g_ui.mouse; }
    g_ui.tip_key = key;
    if ( g_ui.tip_hold && manhattan( g_ui.mouse, g_ui.tip_held_at ) > S( 6 ) ) g_ui.tip_hold = false;
    if ( !key || g_ui.active || g_ui.tip_shut || g_ui.tip_hold ) return g_ui.tip_open = false;
    if ( g_ui.tip_open && !fresh ) return true;
    g_ui.tip_open = now - g_ui.tip_seen < 0.3 || ( now - g_ui.tip_rest ) * 1000 >= T().tip_delay_ms;
    if ( !g_ui.tip_open ) g_ui.animating = true;        // come back to look at the clock
    return g_ui.tip_open;
}

// Beside the thing a card is about, wherever there is room: below, above, right, left.
static V2 card_spot( Rect by, float w, float h )
{
    float gap = S( 10 ), W = g_ui.root->want[0], H = g_ui.root->want[1];
    V2 at = { by.x0, by.y1 + gap };
    if ( at.y + h > H - gap )
    {
        if ( by.y0 - gap - h > gap )      at.y = by.y0 - gap - h;
        else if ( by.x1 + gap + w < W )   at = { by.x1 + gap, H - gap - h };
        else if ( by.x0 - gap - w > 0 )   at = { by.x0 - gap - w, H - gap - h };
        else                              at.y = H - gap - h;
    }
    return { floorf( clamp_of( at.x, gap, max_of( W - w - gap, gap ) ) ), floorf( max_of( at.y, gap ) ) };
}
// Below what a few lines describe, so that it and its wires stay in view, or below the mouse.
static V2 lines_spot( Rect by, float w, float h )
{
    float gap = S( 4 );
    bool attached = rect_h( by ) > 0;
    V2 at = attached ? V2{ by.x0, by.y1 + S( 8 ) } : V2{ g_ui.mouse.x + S( 14 ), g_ui.mouse.y + S( 18 ) };
    at.x = min_of( max_of( at.x, gap ), max_of( g_ui.root->want[0] - w - gap, 0.f ) );
    if ( at.y + h > g_ui.root->want[1] ) at.y = max_of( ( attached ? by.y0 : g_ui.mouse.y ) - h - S( 8 ), gap );
    return at;
}
static void ui_tooltip()
{
    if ( !tip_due() ) return;
    g_ui.top = g_ui.root;
    Box *b = ui_box( BOX_FLOAT | BOX_SHADOW, {}, {} );
    b->fill = T().tooltip_bg;
    b->border = T().panel_line;
    b->radius = S( T().ui_radius );
    float w, h;
    if ( g_ui.tip_card )
    {
        w = g_ui.tip_card_w;
        h = g_ui.tip_card( g_ui.tip_about, 0, 0, w, false );
        b->at = card_spot( g_ui.tip_by, w, h );
        b->draw = []( Box *c ) { g_ui.tip_card( g_ui.tip_about, c->rect.x0, c->rect.y0, rect_w( c->rect ), true ); };
    }
    else
    {
        // The lines were wrapped as they were added.
        static auto each_line = []( auto&& fn )
        {
            for ( int i = 0, n = 0; i < g_ui.tip.n; ++i, ++n )
            {
                int from = i;
                while ( i < g_ui.tip.n && g_ui.tip.p[i] != '\n' ) ++i;
                fn( n, Str{ g_ui.tip.p + from, i - from } );
            }
        };
        b->pad = S( 7 );
        w = h = 0;
        each_line( [&]( int n, Str line ) { w = max_of( w, toned_width( FONT_UI, S( T().small_size ), line ) ); h = ( n + 1 ) * S( 19 ); } );
        w = ceilf( w ) + 2 * b->pad;
        h += 2 * b->pad;
        b->at = lines_spot( g_ui.tip_by, w, h );
        b->draw = []( Box *c )
        {
            each_line( [&]( int n, Str line )
            {
                float y = c->rect.y0 + c->pad + n * S( 19 );
                d_toned( FONT_UI, S( T().small_size ), { c->rect.x0 + c->pad, y, c->rect.x1, y + S( 19 ) }, line );
            } );
        };
    }
    b->size[0] = px( w );
    b->size[1] = px( h );
}

static void ui_end( bool released )
{
    g_ui.root->want[0] = g_ui.root->size[0].value;
    g_ui.root->want[1] = g_ui.root->size[1].value;
    ui_tooltip();
    size_down( g_ui.root );
    size_up( g_ui.root );
    g_ui.root->rect = { 0, 0, g_ui.root->want[0], g_ui.root->want[1] };
    place( g_ui.root );
    Array<UI_Hit> hits = {};
    draw_box( g_ui.root, &hits );
    g_ui.hits = hits;
    if ( released ) g_ui.active = 0;
    os_set_cursor( g_ui.cursor );
}

// ─── Widgets ─────────────────────────────────────────────────────────────────

static Box *ui_label( Str s, Color color, float pad = 0 )
{
    Box *b = ui_box( 0, text_size( pad ), px( S( T().row_height ) ) );
    b->text = s;
    b->color = color;
    return b;
}
static void ui_space( float w ) { ui_box( 0, px( w ), px( 1 ) ); }
static void ui_gap( float h )   { ui_box( 0, px( 1 ), px( h ) ); }
static void ui_fill()           { ui_box( 0, fill(), px( 1 ) ); }

static bool ui_button( const char *label, const char *tip = nullptr, bool on = false, bool enabled = true )
{
    Box *b = ui_box( enabled ? BOX_CLICK | BOX_HOT | BOX_CENTER : BOX_CENTER, text_size( S( 9 ) ), px( S( T().row_height ) ), ui_key( label, g_ui.top->key ) );
    b->text = str( label );
    b->radius = S( T().ui_radius );
    if ( on ) b->fill = color_fade( T().accent, 0.22f );
    if ( !enabled ) b->color = color_fade( T().text_muted, 0.5f );
    Signal s = ui_signal( b );
    if ( s.hover && tip ) tip_line( TONE_PLAIN, str( tip ) );
    return s.clicked && enabled;
}

// A one-line text field. Returns true when the text changed.
static bool ui_field( const char *id, char *buf, int cap, const char *hint )
{
    u64 key = ui_key( id );
    Box *b = ui_box( BOX_CLICK | BOX_CLIP, fill(), px( S( T().row_height + 2 ) ), key );
    b->fill = T().field_bg;
    b->radius = S( T().ui_radius );
    b->font_size = S( T().ui_size );
    b->pad = S( 7 );
    Signal s = ui_signal( b );
    if ( s.hover ) g_ui.cursor = CURSOR_TEXT;
    int n = (int)strlen( buf );
    if ( s.pressed )
    {
        g_ui.focus = key;
        g_ui.caret = n;
    }
    bool focus = g_ui.focus == key, changed = false;
    b->border = focus ? T().accent : T().panel_line;
    g_ui.caret = focus ? clamp_of( g_ui.caret, 0, n ) : g_ui.caret;
    if ( focus )
        for ( int i = 0; i < os_event_count(); ++i )
        {
            OS_Event *e = os_event( i );
            char add[1024];
            int count = 0;
            if ( e->kind == EV_TEXT && e->text < 128 ) add[count++] = (char)e->text;
            if ( e->kind == EV_KEY && e->key == 'V' && ( e->mods & MOD_CTRL ) )
            {
                Str clip;
                os_clipboard_get( ui_arena(), &clip );
                for ( int k = 0; k < clip.n && count < 1023; ++k ) if ( clip.p[k] >= 32 && clip.p[k] < 127 ) add[count++] = clip.p[k];
            }
            const bool all = g_ui.all;
            if ( all && count > 0 ) { buf[0] = 0; n = g_ui.caret = 0; }
            count = min_of( count, cap - 1 - n );
            if ( count > 0 )
            {
                g_ui.all = false;
                memmove( buf + g_ui.caret + count, buf + g_ui.caret, n - g_ui.caret + 1 );
                memcpy( buf + g_ui.caret, add, count );
                g_ui.caret += count;
                n += count;
                changed = true;
            }
            if ( e->kind != EV_KEY ) continue;
            if ( e->key == 'A' && ( e->mods & MOD_CTRL ) ) { g_ui.all = n > 0; g_ui.caret = n; }
            if ( all && ( e->key == KEY_BACKSPACE || e->key == KEY_DELETE ) ) { buf[0] = 0; n = g_ui.caret = 0; changed = true; g_ui.all = false; continue; }
            if ( e->key == KEY_LEFT || e->key == KEY_RIGHT || e->key == KEY_HOME || e->key == KEY_END ) g_ui.all = false;
            int cut = -1;
            if ( e->key == KEY_LEFT )  g_ui.caret = max_of( g_ui.caret - 1, 0 );
            if ( e->key == KEY_RIGHT ) g_ui.caret = min_of( g_ui.caret + 1, n );
            if ( e->key == KEY_HOME )  g_ui.caret = 0;
            if ( e->key == KEY_END )   g_ui.caret = n;
            if ( e->key == KEY_BACKSPACE && g_ui.caret > 0 ) cut = --g_ui.caret;
            if ( e->key == KEY_DELETE && g_ui.caret < n ) cut = g_ui.caret;
            if ( cut >= 0 ) { memmove( buf + cut, buf + cut + 1, n - cut ); --n; changed = true; }
            if ( e->key == KEY_ESC ) { if ( n ) { buf[0] = 0; n = g_ui.caret = 0; changed = true; } else g_ui.focus = 0; }
        }
    b->text = n ? str_copy( ui_arena(), buf, n ) : str( hint );
    b->color = n ? T().text : T().text_muted;
    b->user = focus ? (void *)( intptr_t )( g_ui.all && n ? -1 : g_ui.caret + 1 ) : nullptr;
    b->draw = []( Box *f )
    {
        if ( !f->user ) return;
        int caret = (int)(intptr_t)f->user - 1;
        if ( caret < 0 )
        {
            float w = text_width( f->font, f->font_size, f->text );
            d_rect( { f->rect.x0 + f->pad - 1, f->rect.y0 + S( 4 ), f->rect.x0 + f->pad + w + 1, f->rect.y1 - S( 4 ) }, color_fade( T().accent, 0.4f ) );
            return;
        }
        float x = f->rect.x0 + f->pad + ( f->color == T().text ? text_width( f->font, f->font_size, { f->text.p, min_of( caret, f->text.n ) } ) : 0 );
        d_rect( { floorf( x ), f->rect.y0 + S( 5 ), floorf( x ) + max_of( 1.f, S( 1 ) ), f->rect.y1 - S( 5 ) }, T().accent );
    };
    return changed;
}

// Prose from a `///` comment: lines join into paragraphs and wrap to `width`; a line indented
// by four or more is an example and stays as written, in the fixed-width font.
static void ui_prose( Str s, float width, Color color, float size = 0 )
{
    if ( size == 0 ) size = S( T().ui_size - 0.5f );
    float line_h = floorf( size * 1.5f ), space = font_advance( FONT_UI, ' ' ) * size;
    Arena *a = ui_arena();
    auto emit = [&]( Str t, FontId font, float font_size, Color c, float in )
    {
        Box *b = ui_box( 0, px( width + in ), px( line_h ) );
        b->text = t;
        b->font = font;
        b->font_size = font_size;
        b->color = c;
        b->pad = in;
        return b;
    };
    char *line = (char *)arena_push( a, (size_t)s.n + 2 );
    int n = 0;
    float w = 0, in = 0;
    bool bullet = false, any = false, gap = false;
    auto flush = [&]()
    {
        if ( n )
        {
            Box *b = emit( str_copy( a, line, n ), FONT_UI, size, color, in );
            if ( bullet ) b->draw = []( Box *c ) { float r = S( 2 ), x = c->rect.x0 + c->pad - S( 8 ), y = ( c->rect.y0 + c->rect.y1 ) * 0.5f; d_rect( { x - r, y - r, x + r, y + r }, T().text_muted, r ); };
            bullet = false;
        }
        n = 0;
        w = 0;
    };
    auto words = [&]( Str t )
    {
        for ( int k = 0; k < t.n; )
        {
            char *to = line + n + ( n ? 1 : 0 );
            int len = 0;
            for ( ; k < t.n && t.p[k] != ' '; ++k ) if ( t.p[k] != '`' ) to[len++] = t.p[k];
            while ( k < t.n && t.p[k] == ' ' ) ++k;
            if ( !len ) continue;
            float ww = text_width( FONT_UI, size, { to, len } );
            if ( n && in + w + space + ww > width ) { char *from = to; flush(); memmove( line, from, len ); }
            else if ( n ) { line[n++] = ' '; w += space; }
            n += len;
            w += ww;
        }
    };
    // Equations and tables keep their columns, so they shrink to fit; past that they wrap.
    float mono = S( T().mono_size - 0.5f );
    auto code = [&]( Str t, float font_size )
    {
        int fits = max_of( (int)( width / ( font_advance( FONT_MONO, '0' ) * font_size ) ), 8 );
        for ( bool first = true; t.n; first = false )
        {
            int room = first ? fits : fits - 4, cut = t.n;
            if ( t.n > room )
            {
                cut = room;
                while ( cut > room / 2 && t.p[cut] != ' ' ) --cut;
                if ( t.p[cut] != ' ' ) cut = room;
            }
            emit( { t.p, cut }, FONT_MONO, font_size, T().text, first ? 0 : 4 * font_advance( FONT_MONO, '0' ) * font_size );
            while ( cut < t.n && t.p[cut] == ' ' ) ++cut;
            t = { t.p + cut, t.n - cut };
        }
    };
    ProseReader r = { s };
    ProseLine l;
    float code_size = 0;
    while ( prose_next( &r, &l ) )
    {
        if ( l.kind == PROSE_BLANK ) { flush(); gap = any; in = 0; code_size = 0; continue; }
        if ( l.kind != PROSE_TEXT && l.kind != PROSE_MORE ) flush();
        if ( l.kind == PROSE_TEXT && in ) { flush(); in = 0; }
        if ( gap ) ui_gap( S( l.kind == PROSE_HEADING ? 14.f : 7.f ) );
        else if ( any && l.kind == PROSE_CODE && code_size == 0 ) ui_gap( S( 4 ) );
        gap = false;
        any = true;
        switch ( l.kind )
        {
            case PROSE_HEADING: emit( l.text, FONT_BOLD, S( T().ui_size + 0.5f ), T().text, 0 ); in = 0; break;
            case PROSE_BULLET:  in = S( 14 ); bullet = true; words( l.text ); break;
            case PROSE_TERM:    emit( l.term, FONT_BOLD, size, color, 0 ); in = S( 14 ); words( l.text ); break;
            case PROSE_CODE:
                if ( code_size == 0 )
                {
                    // One size for the whole block, set by its longest line.
                    float widest = 0;
                    ProseReader ahead = r;
                    for ( ProseLine k = l; k.kind == PROSE_CODE; )
                    {
                        widest = max_of( widest, text_width( FONT_MONO, mono, k.text ) );
                        if ( !prose_next( &ahead, &k ) ) break;
                    }
                    code_size = mono * clamp_of( width / max_of( widest + 1, 1.f ), 0.8f, 1.f );
                }
                in = 0;
                code( l.text, code_size );
                break;
            default: words( l.text ); break;
        }
        if ( l.kind != PROSE_CODE ) code_size = 0;
    }
    flush();
}
