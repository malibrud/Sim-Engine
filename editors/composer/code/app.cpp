#pragma once
// The program: open documents on a second thread, lay out the panels, run a frame.
#include "details.cpp"

enum PanelId { PANEL_BROWSER, PANEL_DETAILS, PANEL_LOG, PANEL_COUNT };
enum Side { SIDE_LEFT, SIDE_RIGHT, SIDE_BOTTOM, SIDE_COUNT };
struct Panel { const char *title, *tip; Side side; bool open; };

struct Visit { char path[1024]; Camera cam; };
struct App
{
    Doc   *doc;
    Doc   *volatile loaded;             // handed over by the loader thread
    volatile bool loading;
    char   path[1024], wanted[1024];
    u64    file_time;
    bool   keep_view, fit_next;
    char   keep_sel[256];
    Visit  back[64];
    int    back_count;

    char   themes_dir[1024], stdlib[1024], theme_name[64];
    u64    theme_time;
    double watch_at;
    char   theme_bad[256];

    Panel  panels[PANEL_COUNT];
    float  side_size[SIDE_COUNT];
    char   filter[128];
    bool   show_library, quit;

    Arena  log_arena;
    struct Line { Str text; int level; };
    Array<Line> log;
    int    log_seen;

    double last_frame, cpu_ms, cpu_worst, worst_at;
    char   shot[1024];
    bool   vsync;
};
static App g_app;

static void app_log( int level, const char *fmt, ... )
{
    char buf[2048];
    va_list va;
    va_start( va, fmt );
    vsnprintf( buf, sizeof buf, fmt, va );
    va_end( va );
    for ( char *line = buf; *line; )
    {
        char *end = strchr( line, '\n' );
        int n = end ? (int)( end - line ) : (int)strlen( line );
        push( &g_app.log_arena, &g_app.log, App::Line{ str_copy( &g_app.log_arena, line, n ), level } );
        line += n + ( end ? 1 : 0 );
    }
}

// ─── Theme ───────────────────────────────────────────────────────────────────

static void theme_load( const char *name, bool quiet )
{
    App *a = &g_app;
    char path[1200];
    snprintf( path, sizeof path, "%s/%s.theme", a->themes_dir, name );
    Str text;
    a->theme_time = os_file_stamp( path );
    snprintf( a->theme_name, sizeof a->theme_name, "%s", name );
    if ( !os_read_file( ui_arena(), path, &text ) ) { app_log( 1, "theme: cannot read %s", path ); return; }
    Theme t;
    char bad[256] = "";
    int errors = theme_parse( &t, text, bad, sizeof bad );
    g_ui.theme = t;
    if ( os_window_handle() ) os_window_dark( t.dark > 0 );
    if ( errors ) app_log( 1, "theme: %s: %d line%s not understood, first: %s", name, errors, errors == 1 ? "" : "s", bad );
    else if ( !quiet ) app_log( 0, "theme: reloaded %s", name );
}

// ─── What is remembered between runs ─────────────────────────────────────────

static void state_path( char *out, int cap )
{
    char dir[1024];
    os_exe_dir( dir, sizeof dir );
    snprintf( out, cap, "%s/composer.state", dir );
}
static void state_save()
{
    App *a = &g_app;
    char path[1100], text[2048];
    int n = snprintf( text, sizeof text, "theme %s\nwires %d\ngrid %d\nlibrary %d\nsides %g %g %g\n", a->theme_name, g_canvas.wire_style,
                      g_canvas.grid_style, a->show_library, a->side_size[0], a->side_size[1], a->side_size[2] );
    for ( int i = 0; i < PANEL_COUNT; ++i ) n += snprintf( text + n, sizeof text - n, "panel %d %d %d\n", i, a->panels[i].side, a->panels[i].open );
    state_path( path, sizeof path );
    os_write_file( path, text, n );
}
static void state_load()
{
    App *a = &g_app;
    char path[1100];
    state_path( path, sizeof path );
    Str s;
    if ( !os_read_file( ui_arena(), path, &s ) ) return;
    for ( const char *p = s.p; p && *p; p = strchr( p, '\n' ) ? strchr( p, '\n' ) + 1 : nullptr )
    {
        int i, x, y;
        float f[3];
        char name[64];
        if ( sscanf( p, "theme %63s", name ) == 1 ) snprintf( a->theme_name, sizeof a->theme_name, "%s", name );
        if ( sscanf( p, "wires %d", &i ) == 1 ) g_canvas.wire_style = clamp_of( i, 0, WIRE_STYLES - 1 );
        if ( sscanf( p, "grid %d", &i ) == 1 )  g_canvas.grid_style = clamp_of( i, 0, GRID_STYLES - 1 );
        if ( sscanf( p, "library %d", &i ) == 1 ) a->show_library = i != 0;
        if ( sscanf( p, "sides %f %f %f", f, f + 1, f + 2 ) == 3 ) for ( int k = 0; k < 3; ++k ) a->side_size[k] = clamp_of( f[k], 120.f, 900.f );
        if ( sscanf( p, "panel %d %d %d", &i, &x, &y ) == 3 && i >= 0 && i < PANEL_COUNT ) { a->panels[i].side = (Side)clamp_of( x, 0, SIDE_COUNT - 1 ); a->panels[i].open = y != 0; }
    }
}

// ─── Documents ───────────────────────────────────────────────────────────────

static void loader_thread( void *arg )
{
    char *path = (char *)arg;
    Doc *d = doc_load( path, g_app.stdlib );
    free( path );
    g_app.loaded = d;
    os_wake();
}
static void doc_request( const char *path )
{
    App *a = &g_app;
    if ( a->loading ) { snprintf( a->wanted, sizeof a->wanted, "%s", path ); return; }
    a->loading = true;
    a->wanted[0] = 0;
    a->file_time = os_file_stamp( path );
    char *copy = (char *)malloc( strlen( path ) + 1 );
    memcpy( copy, path, strlen( path ) + 1 );
    os_thread( loader_thread, copy );
}
static void doc_open( const char *path, bool remember )
{
    App *a = &g_app;
    if ( remember && a->path[0] && strcmp( a->path, path ) )
    {
        if ( a->back_count == 64 ) memmove( a->back, a->back + 1, sizeof( Visit ) * --a->back_count );
        Visit *v = &a->back[a->back_count++];
        snprintf( v->path, sizeof v->path, "%s", a->path );
        v->cam = g_canvas.to;
    }
    snprintf( a->path, sizeof a->path, "%s", path );
    a->keep_view = false;
    doc_request( path );
}
static void go_back()
{
    App *a = &g_app;
    if ( !a->back_count ) return;
    Visit *v = &a->back[--a->back_count];
    doc_open( v->path, false );
    g_canvas.cam = g_canvas.to = v->cam;
    a->keep_view = true;
}
// Takes a finished load, keeping what the reader was looking at when it is the same file.
static void doc_adopt()
{
    App *a = &g_app;
    Doc *d = a->loaded;
    if ( !d ) return;
    a->loaded = nullptr;
    a->loading = false;
    if ( a->wanted[0] )
    {
        char next[1024];
        memcpy( next, a->wanted, sizeof next );
        doc_free( d );
        doc_request( next );
        return;
    }
    bool same = a->doc && str_eq( a->doc->path, d->path );
    if ( d->unreadable && same && a->doc->items.count )
    {
        // Mid-edit text often does not parse. The last good drawing stays up.
        a->doc->unreadable = true;
        app_log( 2, "%s", d->log.p );
        doc_free( d );
        return;
    }
    char sel[256] = "";
    int sel_kind = -1;
    if ( same && g_canvas.sel_item >= 0 )
    {
        snprintf( sel, sizeof sel, "%s", a->doc->items[g_canvas.sel_item].name.p );
        sel_kind = a->doc->items[g_canvas.sel_item].kind;       // a block may share a setting's name
    }
    const int A_GROUP = -2;                                     // no item's kind
    if ( same && g_canvas.sel_group >= 0 )
    {
        snprintf( sel, sizeof sel, "%s", a->doc->groups[g_canvas.sel_group].label.p );
        sel_kind = A_GROUP;
    }
    if ( a->keep_sel[0] ) { snprintf( sel, sizeof sel, "%s", a->keep_sel ); a->keep_sel[0] = 0; sel_kind = -1; }
    doc_free( a->doc );
    a->doc = d;
    canvas_reset();
    for ( int i = 0; sel[0] && i < d->items.count; ++i ) if ( !strcmp( d->items[i].name.p, sel ) && ( sel_kind == -1 || d->items[i].kind == sel_kind ) ) canvas_select( i );
    for ( int i = 0; sel[0] && sel_kind < 0 && g_canvas.sel_item < 0 && i < d->groups.count; ++i ) if ( !strcmp( d->groups[i].label.p, sel ) ) canvas_select( -1, -1, i );
    if ( !same && !a->keep_view ) a->fit_next = true;
    a->keep_view = false;
    app_log( 0, "%s: %d items, %d wires; read in %.1f ms, laid out in %.1f ms", d->name.p, d->items.count, d->wires.count, d->load_ms, d->layout_ms );
    if ( d->log.n ) app_log( d->errors ? 2 : 1, "%s", d->log.p );
    char title[600];
    snprintf( title, sizeof title, "%s - Composer", d->name.p );
    os_window_title( title );
}
static void watch_files()
{
    App *a = &g_app;
    double now = os_time();
    if ( now < a->watch_at ) return;
    a->watch_at = now + 0.2;
    char path[1200];
    snprintf( path, sizeof path, "%s/%s.theme", a->themes_dir, a->theme_name );
    u64 t = os_file_stamp( path );
    if ( t && t != a->theme_time ) theme_load( a->theme_name, false );
    if ( a->path[0] && !a->loading )
    {
        t = os_file_stamp( a->path );
        if ( t && t != a->file_time ) doc_request( a->path );
    }
}

// ─── Panels ──────────────────────────────────────────────────────────────────

static void column_scope( float pad )
{
    Box *b = ui_box( BOX_COLUMN, fill(), sum_size() );
    b->pad = pad;
    ui_push( b );
}

static void browser_panel( float )
{
    App *a = &g_app;
    column_scope( S( T().pad ) );
    ui_field( "filter", a->filter, sizeof a->filter, "Filter nodes" );
    ui_pop();
    Box *list = ui_box( BOX_COLUMN | BOX_SCROLL | BOX_CLIP, fill(), fill(), ui_key( "browser list" ) );
    ui_push( list );
    const Doc *d = a->doc;
    Str last = {};
    int shown = 0;
    for ( int i = 0; d && i < d->catalog.count; ++i )
    {
        const CatalogEntry& e = d->catalog[i];
        if ( e.library && !a->show_library && !a->filter[0] && !str_eq( e.package, d->package ) ) continue;
        if ( a->filter[0] && !str_has_nocase( e.name, str( a->filter ) ) && !str_has_nocase( e.package, str( a->filter ) ) ) continue;
        ++shown;
        if ( !str_eq( e.package, last ) )
        {
            last = e.package;
            ui_gap( S( 4 ) );
            Box *h = ui_label( e.package.n ? e.package : str( "(no package)" ), T().text_muted, S( T().pad ) );
            h->font_size = S( T().small_size );
        }
        bool open = str_eq( e.path, d->path );
        Box *row = ui_box( BOX_CLICK | BOX_HOT, fill(), px( S( T().row_height ) ), ui_key( e.path.p, 77 ) );
        if ( open ) row->fill = color_fade( T().accent, 0.18f );
        Signal s = ui_signal( row );
        ui_push( row );
        ui_space( S( T().pad + 4 ) );
        Box *mark = ui_box( 0, px( S( 9 ) ), px( S( 9 ) ) );
        Color tint = pkg_color( e.pkg );
        mark->radius = S( 2 );
        if ( e.composite ) mark->fill = tint;       // filled: opens as a drawing
        else mark->border = tint;
        ui_space( S( 7 ) );
        Box *name = ui_label( e.name, e.composite ? T().text : color_mix( T().text, T().text_muted, 0.6f ) );
        name->size[0] = fill();
        ui_pop();
        if ( s.hover ) tip_line( TONE_PLAIN, e.brief );
        if ( s.clicked && !open ) doc_open( e.path.p, true );
    }
    if ( !shown ) ui_label( str( d ? "Nothing matches." : "Open a .se file to begin." ), T().text_muted, S( T().pad * 2 ) );
    ui_gap( S( 10 ) );
    ui_pop();
    column_scope( S( T().pad ) );
    if ( ui_button( a->show_library ? "Hide library" : "Show library", "The standard library's nodes", a->show_library ) ) { a->show_library = !a->show_library; state_save(); }
    ui_pop();
}

static void log_panel( float )
{
    App *a = &g_app;
    Box *b = ui_box( BOX_COLUMN | BOX_SCROLL | BOX_CLIP, fill(), fill(), ui_key( "log" ) );
    b->pad = S( T().pad );
    if ( a->log_seen != a->log.count ) { b->state->scroll_to = 1e9f; a->log_seen = a->log.count; }
    ui_push( b );
    for ( int i = max_of( 0, a->log.count - 400 ); i < a->log.count; ++i )
    {
        Box *l = ui_box( 0, fill(), px( S( 18 ) ) );
        l->text = a->log[i].text;
        l->font = FONT_MONO;
        l->font_size = S( T().mono_size - 0.5f );
        l->color = a->log[i].level == 2 ? color_mix( T().text, T().error, 0.55f ) : a->log[i].level == 1 ? T().warn : T().text_muted;
    }
    ui_pop();
}

typedef void PanelFn( float width );
static PanelFn *const PANEL_FN[PANEL_COUNT] = { browser_panel, []( float width ) { if ( DetailsAsk ask = details_panel( g_app.doc, width ); ask.open.n ) doc_open( ask.open.p, true ); }, log_panel };

// The button that moves a panel to the next side. It shows where the panel is now.
static void dock_icon( Box *b )
{
    Side side = (Side)(intptr_t)b->user;
    float w = S( 14 ), h = S( 11 ), x = floorf( ( b->rect.x0 + b->rect.x1 - w ) * 0.5f ), y = floorf( ( b->rect.y0 + b->rect.y1 - h ) * 0.5f );
    d_box( { x, y, x + w, y + h }, 0, T().text_muted, S( 2 ), max_of( 1.f, S( 1 ) ) );
    Rect in = { x, y, x + w, y + h };
    if ( side == SIDE_LEFT ) in.x1 = x + S( 5 );
    if ( side == SIDE_RIGHT ) in.x0 = x + w - S( 5 );
    if ( side == SIDE_BOTTOM ) in.y0 = y + h - S( 5 );
    d_rect( in, T().text_muted, S( 2 ) );
}

static int open_on( Side side )
{
    int n = 0;
    for ( const Panel& p : g_app.panels ) n += p.open && p.side == side;
    return n;
}
static void dock( Side side )
{
    App *a = &g_app;
    int count = open_on( side ), at = 0;
    if ( !count ) return;
    bool bottom = side == SIDE_BOTTOM;
    float size = S( a->side_size[side] );
    auto splitter = [&]()
    {
        Box *s = ui_box( BOX_CLICK | BOX_HOT, bottom ? fill() : px( S( 5 ) ), bottom ? px( S( 5 ) ) : fill(), ui_key( "splitter", side + 1 ) );
        s->fill = T().window_bg;
        Signal sig = ui_signal( s );
        if ( sig.hover || sig.down ) g_ui.cursor = bottom ? CURSOR_SIZE_Y : CURSOR_SIZE_X;
        if ( sig.dragging )
        {
            float d = bottom ? -sig.drag.y : side == SIDE_LEFT ? sig.drag.x : -sig.drag.x;
            a->side_size[side] = clamp_of( a->side_size[side] + d / g_ui.scale, 120.f, 900.f );
        }
        if ( sig.down && g_ui.moved && !os_button_down( MOUSE_LEFT ) ) state_save();
    };
    if ( side != SIDE_LEFT ) splitter();
    Box *box = ui_box( bottom ? 0 : BOX_COLUMN, bottom ? fill() : px( size ), bottom ? px( size ) : fill() );
    ui_push( box );
    for ( int i = 0; i < PANEL_COUNT; ++i )
    {
        Panel *p = &a->panels[i];
        if ( !p->open || p->side != side ) continue;
        if ( at++ ) { Box *gap = ui_box( 0, bottom ? px( S( 5 ) ) : fill(), bottom ? fill() : px( S( 5 ) ) ); gap->fill = T().window_bg; }
        Box *panel = ui_box( BOX_COLUMN | BOX_CLIP, bottom ? pct( 1.f / count ) : fill(), bottom ? fill() : pct( 1.f / count ), ui_key( p->title ) );
        panel->fill = T().panel_bg;
        ui_push( panel );
        Box *head = ui_box( 0, fill(), px( S( T().row_height + 4 ) ), ui_key( "head", i + 1 ) );
        head->fill = T().panel_header;
        ui_push( head );
        Box *t = ui_label( str( p->title ), T().text_muted, S( T().pad + 2 ) );
        t->font = FONT_BOLD;
        t->font_size = S( T().small_size );
        ui_fill();
        Box *move = ui_box( BOX_CLICK | BOX_HOT, px( S( 26 ) ), px( S( 22 ) ), ui_key( "move", i + 1 ) );
        move->draw = dock_icon;
        move->user = (void *)(intptr_t)side;
        move->radius = S( T().ui_radius );
        Signal ms = ui_signal( move );
        if ( ms.hover ) tip_line( TONE_PLAIN, str( "Move this panel to the next side" ) );
        if ( ms.clicked ) { p->side = (Side)( ( p->side + 1 ) % SIDE_COUNT ); state_save(); }
        if ( ui_button( "x", "Close; the toolbar brings it back" ) ) { p->open = false; state_save(); }
        ui_space( S( 3 ) );
        ui_pop();
        float width = bottom ? rect_w( { 0, 0, g_ui.root->size[0].value, 0 } ) / count : size;
        PANEL_FN[i]( width );
        ui_pop();
    }
    ui_pop();
    if ( side == SIDE_LEFT ) splitter();
}

static void toolbar()
{
    App *a = &g_app;
    Box *bar = ui_box( 0, fill(), px( S( T().row_height + 14 ) ), ui_key( "toolbar" ) );
    bar->fill = T().panel_bg;
    ui_push( bar );
    ui_space( S( 6 ) );
    char path[1024];
    if ( ui_button( "Open", "Ctrl+O, or drop a .se file on the window" ) && os_open_dialog( path, sizeof path ) ) doc_open( path, true );
    if ( ui_button( "Back", "Alt+Left or Backspace", false, a->back_count > 0 ) ) go_back();
    ui_space( S( 10 ) );
    if ( a->doc )
    {
        ui_label( str_fmt( ui_arena(), "%s%s", a->doc->package.p, a->doc->package.n ? " /" : "" ), T().text_muted );
        ui_space( S( 6 ) );
        ui_label( a->doc->name, T().text )->font = FONT_BOLD;
        if ( a->doc->unreadable )
        {
            ui_space( S( 12 ) );
            ui_label( str( "The text doesn't parse yet; showing the last good drawing" ), T().warn );
        }
    }
    ui_fill();
    if ( ui_button( "Fit", "F: the whole drawing. With a selection, Z zooms to it" ) && a->doc ) canvas_frame_rect( a->doc->bounds, 1.5f, false, S( 60 ) );
    if ( ui_button( WIRE_NAMES[g_canvas.wire_style], "W: rounded, curved, square" ) ) { g_canvas.wire_style = ( g_canvas.wire_style + 1 ) % WIRE_STYLES; state_save(); }
    if ( ui_button( GRID_NAMES[g_canvas.grid_style], "G: dots, lines, off" ) ) { g_canvas.grid_style = ( g_canvas.grid_style + 1 ) % GRID_STYLES; state_save(); }
    bool dark = !strcmp( a->theme_name, "dark" );
    if ( ui_button( dark ? "Dark" : "Light", "T: switch theme. Edit themes/*.theme to change one; it reloads when saved" ) ) { theme_load( dark ? "light" : "dark", true ); state_save(); }
    ui_space( S( 10 ) );
    for ( Panel& p : a->panels ) if ( ui_button( p.title, p.tip, p.open ) ) { p.open = !p.open; state_save(); }
    ui_space( S( 6 ) );
    ui_pop();
}

static void status_bar()
{
    App *a = &g_app;
    Box *bar = ui_box( 0, fill(), px( S( T().row_height ) ) );
    bar->fill = T().panel_bg;
    ui_push( bar );
    ui_space( S( T().pad + 2 ) );
    auto cell = [&]( Str s, Color c ) { Box *b = ui_label( s, c ); b->font_size = S( T().small_size ); return b; };
    if ( a->doc )
    {
        int blocks = 0, open = 0, bad = 0;
        for ( int i = 0; i < a->doc->items.count; ++i )
        {
            const Item& it = a->doc->items[i];
            blocks += it.kind == ITEM_BLOCK;
            for ( int p = 0; ( it.kind == ITEM_BLOCK || it.kind == ITEM_OUTPUT ) && a->doc->composite && p < it.in.count; ++p ) open += !it.in[p].wires;
        }
        for ( int w = 0; w < a->doc->wires.count; ++w ) bad += a->doc->wires[w].bad_units;
        cell( str_fmt( ui_arena(), "%d blocks, %d wires", blocks, a->doc->wires.count ), T().text_muted );
        if ( open ) { ui_space( S( 16 ) ); cell( str_fmt( ui_arena(), "%d input%s to connect", open, open == 1 ? "" : "s" ), T().warn ); }
        if ( bad )  { ui_space( S( 16 ) ); cell( str_fmt( ui_arena(), "%d wire%s that do%s fit", bad, bad == 1 ? "" : "s", bad == 1 ? "esn't" : "n't" ), T().error ); }
    }
    ui_fill();
    cell( str_fmt( ui_arena(), g_canvas.cam.zoom < 0.1f ? "%.1f%%" : "%.0f%%", g_canvas.cam.zoom * 100 ), T().text_muted );
    ui_space( S( 16 ) );
    cell( str_fmt( ui_arena(), "%.2f ms a frame, worst %.2f", a->cpu_ms, a->cpu_worst ), a->cpu_worst > 8 ? T().warn : T().text_muted );
    ui_space( S( T().pad + 2 ) );
    ui_pop();
}

static void hotkeys()
{
    App *a = &g_app;
    for ( int i = 0; i < os_event_count(); ++i )
    {
        OS_Event *e = os_event( i );
        if ( e->kind == EV_CLOSE ) a->quit = true;
        if ( e->kind == EV_BACK ) go_back();
        if ( e->kind == EV_DROP_FILE ) doc_open( e->path, true );
        if ( e->kind != EV_KEY ) continue;
        char path[1024];
        if ( e->mods & MOD_CTRL )
        {
            if ( e->key == 'O' && os_open_dialog( path, sizeof path ) ) doc_open( path, true );
            if ( e->key == 'F' ) { a->panels[PANEL_BROWSER].open = true; g_ui.focus = ui_key( "filter" ); g_ui.caret = 1000; }
            continue;
        }
        if ( g_ui.focus ) continue;
        switch ( e->key )
        {
            case 'F': if ( a->doc ) canvas_frame_rect( a->doc->bounds, 1.5f, false, S( 60 ) ); break;
            case 'Z': if ( a->doc && g_canvas.sel_item >= 0 ) canvas_show_item( a->doc, g_canvas.sel_item ); break;
            case 'W': g_canvas.wire_style = ( g_canvas.wire_style + 1 ) % WIRE_STYLES; state_save(); break;
            case 'G': g_canvas.grid_style = ( g_canvas.grid_style + 1 ) % GRID_STYLES; state_save(); break;
            case 'T': theme_load( strcmp( a->theme_name, "dark" ) ? "dark" : "light", true ); state_save(); break;
            case KEY_ESC: canvas_clear_selection(); break;
            case KEY_BACKSPACE: go_back(); break;
            case KEY_F5: if ( a->path[0] ) doc_request( a->path ); break;
            default: break;
        }
    }
}

// ─── The frame ───────────────────────────────────────────────────────────────

static void app_frame()
{
    App *a = &g_app;
    double t0 = os_time();
    float dt = clamp_of( (float)( t0 - a->last_frame ), 0.001f, 0.05f );
    a->last_frame = t0;
    int w, h;
    os_window_size( &w, &h );
    if ( w <= 0 || h <= 0 ) { os_events_clear(); return; }

    doc_adopt();
    font_begin_frame();
    d_begin( w, h );
    bool released = ui_begin( w, h, os_window_scale(), dt );
    hotkeys();
    toolbar();
    ui_box( 0, fill(), px( S( 1 ) ) )->fill = T().panel_line;
    ui_push( ui_box( 0, fill(), fill() ) );
    dock( SIDE_LEFT );
    ui_push( ui_box( BOX_COLUMN, fill(), fill() ) );
    Box *canvas = ui_box( BOX_CLICK | BOX_WHEEL | BOX_CLIP, fill(), fill(), ui_key( "canvas" ) );
    canvas->fill = T().canvas_bg;
    canvas->draw = canvas_draw;
    canvas->user = a->doc;
    if ( a->doc )
    {
        if ( a->fit_next && rect_w( g_canvas.view ) > 10 ) { a->fit_next = false; canvas_frame_rect( a->doc->bounds, 1.5f, true, S( 60 ) ); }
        canvas_build( a->doc );
        int open = canvas_input( a->doc, canvas );
        if ( open >= 0 && a->doc->items[open].path.n && a->doc->composite ) doc_open( a->doc->items[open].path.p, true );
    }
    dock( SIDE_BOTTOM );
    ui_pop();
    dock( SIDE_RIGHT );
    ui_pop();
    ui_box( 0, fill(), px( S( 1 ) ) )->fill = T().panel_line;
    status_bar();
    ui_end( released );
    os_events_clear();

    R_Frame f = {};
    f.width = w;
    f.height = h;
    f.read_at = t0;
    f.clear = T().window_bg;
    f.text_gamma = T().text_gamma;
    f.rects = g_draw.rects.v; f.rect_count = g_draw.rects.count;
    f.segs = g_draw.segs.v;   f.seg_count = g_draw.segs.count;
    f.runs = g_draw.runs.v;   f.run_count = g_draw.runs.count;
    // The work of a frame, without the wait for the display.
    double ms = ( os_time() - t0 ) * 1000;
    a->cpu_ms = a->cpu_ms * 0.9 + ms * 0.1;
    if ( ms > a->cpu_worst || t0 > a->worst_at + 3 ) { a->cpu_worst = ms; a->worst_at = t0; }
    r_frame( &f, a->shot[0] ? a->shot : nullptr, a->vsync );
    a->shot[0] = 0;
    if ( g_font.full ) g_ui.animating = true;
}

static bool app_init()
{
    App *a = &g_app;
    char dir[1024], path[1200];
    os_exe_dir( dir, sizeof dir );
    snprintf( a->themes_dir, sizeof a->themes_dir, "%s/../themes", dir );
    const char *names[FONT_COUNT] = { "DroidSans.ttf", "Roboto-Medium.ttf", "Cousine-Regular.ttf" };
    for ( int i = 0; i < FONT_COUNT; ++i )
    {
        snprintf( path, sizeof path, "%s/../fonts/%s", dir, names[i] );
        if ( !font_load( (FontId)i, path ) ) { fprintf( stderr, "composer: cannot load %s\n", path ); return false; }
    }
    // The toolchain's stdlib: the first `stdlib/se` at or above the program.
    for ( char *p = dir; p; )
    {
        snprintf( path, sizeof path, "%s/stdlib/se/math/Sum.se", dir );
        if ( os_file_stamp( path ) ) { snprintf( a->stdlib, sizeof a->stdlib, "%s/stdlib", dir ); break; }
        p = strrchr( dir, '/' );
        if ( p ) *p = 0;
    }
    a->panels[PANEL_BROWSER] = { "Nodes", "The project's nodes and the library", SIDE_LEFT, true };
    a->panels[PANEL_DETAILS] = { "Details", "About the selection", SIDE_RIGHT, true };
    a->panels[PANEL_LOG]     = { "Log", "What the compiler said, and load times", SIDE_BOTTOM, false };
    a->side_size[SIDE_LEFT] = 230;
    a->side_size[SIDE_RIGHT] = 340;
    a->side_size[SIDE_BOTTOM] = 170;
    a->vsync = true;
    snprintf( a->theme_name, sizeof a->theme_name, "dark" );
    g_canvas.cam = g_canvas.to = { { 0, 0 }, 1 };
    canvas_reset();
    return true;
}
