#pragma once
// The program: open documents on a second thread, lay out the panels, run a frame.
#include "details.cpp"
#include "files.cpp"
#include "run.cpp"

enum PanelId { PANEL_BROWSER, PANEL_DETAILS, PANEL_LOG, PANEL_SIM, PANEL_COUNT };
enum Side { SIDE_LEFT, SIDE_RIGHT, SIDE_BOTTOM, SIDE_COUNT };
struct Panel { const char *title, *tip; Side side; bool open; };

struct Visit { char path[1024], inside[512]; Camera cam; };
struct NewBlock { char package[256], type[128]; int pkg; bool fresh; };       // `fresh`: a leaf that is still to be made
// An input, output or setting to be, and the other end of the wire that makes it, if one does.
// `sets`: the far end is a setting of a block. `state`: the kind, when it is a state of a leaf.
struct NewMember { ItemKind kind; char name[128], type[256], value[256], far_end[256]; bool sets; Str state; };
struct App
{
    Doc   *doc;
    Doc   *volatile loaded;             // handed over by the loader thread
    volatile bool loading;
    char   path[1024], wanted[1024];
    char   blank[1024];                 // the empty one it started with
    char   inside[512];                 // which block of the simulation this is: `wash.bw`, `` for what it runs, `?` when neither
    WorkFile *file;                     // the working copy of `path`; null when it cannot be read
    bool   closing;                     // asked to close, with changes not saved
    char   notice[1200];                // something that went wrong and has to be seen
    bool   keep_view, fit_next;
    char   keep_sel[256];               // what to select in the next drawing,
    ItemKind keep_kind;
    char   keep_group[1024];            // or the group: its key,
    Array<Str> keep_many;               // or these blocks, which are new and go on top

    // A block on its way in: held by the mouse from the list, or looked up by name.
    NewBlock held;
    bool   holding, held_spent;         // spent: let go with Esc while the button is still down
    bool   finding;
    char   find[128];
    int    find_pick;
    V2     find_at, find_world;
    // The name of a block being typed over it. `name_next`: as soon as the drawing has the block.
    bool   naming, name_next;
    char   name_of[256], name[256];
    ItemKind name_kind;
    char   name_group[1024];            // the key of the group, when it is the title of one
    // The value of a block's setting being typed over it.
    bool   giving, give_bad, give_due;
    bool   give_units;          // it is the units of the block, not the value of a setting
    bool   give_input;          // it is a value on an input: of a block, or of one of the composite's outputs, with no `give_name`
    char   give_why[400];       // what is wrong with it
    char   give_block[128], give_name[128], give[256], give_was[256];
    // An input, output or setting being typed in, in a box beside its list.
    NewMember fresh;
    bool   adding, add_bad;
    int    add_field;                   // which field is next to be typed in, and 1, or 0
    // Changes that wait until nothing is in the hand, since they replace the drawing.
    NewBlock add;
    V2     add_at;
    int    add_group;
    bool   add_due, name_due, units_due, member_due;
    char   units_of[128], units[256];
    NewMember member;                   // what to change on the edge; `far_end` is not used
    bool   new_type, new_value;
    // The node picked in the list, for Details to say what it is. `peek_path` empty: none.
    Doc   *peek;
    char   peek_path[1024];
    bool   peek_due;                    // to be read, or read again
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

// The page for a new project; project.cpp has the rest. Where the last one went and the libraries are remembered.
enum { PROJECT_LIBS = 12 };
struct ProjectLib { char dir[1024]; bool on; };
struct ProjectState
{
    bool open, fresh, empty;            // `empty`: it starts with nothing, not with the example
    char name[64], where[1024], why[2400];
    ProjectLib libs[PROJECT_LIBS];
    int  lib_count;
};
static ProjectState g_project;

// The page for an export, and the export that is going on; export.cpp has the rest.
enum { EXPORT_KINDS = 4 };              // a program, a DLL, a static library, an FMU
struct ExportJob;
struct ExportState
{
    bool open, busy;
    bool kinds[EXPORT_KINDS];           // remembered
    char of[1024], where[1024];         // the simulation that `where` was offered for
    char why[2400];
    volatile int  at;                   // which is being built; below 0: none yet
    volatile bool stop;
    ExportJob *volatile done;           // handed over by the thread
    Arena arena;
    Array<Str> made;                    // the files, and where they went
    char to[1024], inputs[1024];        // `inputs`: a file that the model will want
    char fmu[256];                      // the systems that the FMU runs on
};
static ExportState g_export;

// No file was picked: it was cancelled, or there was no dialog to pick one in.
static bool dialog_refused()
{
    if ( const char *why = os_dialog_missing() ) snprintf( g_app.notice, sizeof g_app.notice, "%s", why );
    return false;
}

// The open simulation: its files, what they say, and what came of them. sim_panel.cpp has the rest.
struct SimState
{
    WorkFile *file;                     // null: none is open
    Array<WorkFile *> files;            // it, and then what it includes, as in `view`
    Arena     view_arena;
    SimView   view;
    SimCheck *check;                    // of the text as it is, or of a moment ago
    RunData  *data;                     // what the curves show, or null
    u64       seen, checked;            // the texts that `view`, and the worker, were last given
    double    resume = INFINITY;        // from where the next run is to keep to the clock, if it is one in real time
    bool      run_due, ran;             // `ran`: once, so that from then on a value that changes runs it again
    char      sims_for[1024];           // which node `sims` are the simulations of
    Arena     sims_arena;
    Array<Str> sims;
    u64       editing;                  // the value that is being typed over, as a hash; 0: none
    bool      edit_next;                // the one below is to be, once it is there
    char      edit_path[256];
    char      add_value[128], add_pick[128];
    bool      all;                      // every setting is listed, and not only those that have a value for the run
    char      find[128];                // of all of them, those that have this in their name
    u64       unfolded[256];            // the rows that show what is under them, as hashes
    int       unfolded_count;
    float     from, to;                 // the part of the time that the curves show; both 0: all
    float     at;                       // the time under the mouse, or below 0
    bool      dragging;
    float     drag_from;
};
static SimState g_sim;
// The open model, the open simulation, and what that includes.
template <typename F> static void each_open( F&& fn )
{
    if ( g_app.file ) fn( g_app.file );
    if ( g_sim.file ) fn( g_sim.file );
    for ( int i = 1; i < g_sim.files.count; ++i ) if ( g_sim.files[i] != g_app.file ) fn( g_sim.files[i] );
}
static bool is_open( const WorkFile *f ) { bool any = false; each_open( [&]( const WorkFile *o ) { any |= o == f; } ); return any; }
static bool is_sim_path( const char *path ) { const size_t n = strlen( path ); return n > 7 && !strcmp( path + n - 7, ".se-sim" ); }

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
    copy_text( a->theme_name, name );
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
    snprintf( out, cap, "%s/composer%s.state", dir, g_os.fake_input ? ".test" : "" );       // the tests leave the user's own alone
}
static void state_save()
{
    App *a = &g_app;
    char path[1100];
    static char text[4096 + 1100 * ( PROJECT_LIBS + 1 )];
    int n = snprintf( text, sizeof text, "theme %s\nwires %d\ngrid %d\nhints %d\nlibrary %d\nrealtime %d\nallsettings %d\nsides %g %g %g\n", a->theme_name, g_canvas.wire_style,
                      g_canvas.grid_style, g_canvas.hints, a->show_library, g_run.paced, g_sim.all, a->side_size[0], a->side_size[1], a->side_size[2] );
    for ( int i = 0; i < PANEL_COUNT; ++i ) n += snprintf( text + n, sizeof text - n, "panel %d %d %d\n", i, a->panels[i].side, a->panels[i].open );
    n += snprintf( text + n, sizeof text - n, "export %d\n", (int)g_export.kinds[0] + 2 * g_export.kinds[1] + 4 * g_export.kinds[2] );
    if ( g_project.where[0] ) n += snprintf( text + n, sizeof text - n, "projects %s\n", g_project.where );
    for ( int i = 0; i < g_project.lib_count; ++i ) n += snprintf( text + n, sizeof text - n, "nodes %d %s\n", g_project.libs[i].on, g_project.libs[i].dir );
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
        ProjectState *to = &g_project;
        sscanf( p, "projects %1023[^\r\n]", to->where );
        if ( to->lib_count < PROJECT_LIBS && sscanf( p, "nodes %d %1023[^\r\n]", &i, to->libs[to->lib_count].dir ) == 2 ) to->libs[to->lib_count++].on = i != 0;
        if ( sscanf( p, "theme %63s", name ) == 1 ) copy_text( a->theme_name, name );
        if ( sscanf( p, "wires %d", &i ) == 1 ) g_canvas.wire_style = clamp_of( i, 0, WIRE_STYLES - 1 );
        if ( sscanf( p, "grid %d", &i ) == 1 )  g_canvas.grid_style = clamp_of( i, 0, GRID_STYLES - 1 );
        if ( sscanf( p, "hints %d", &i ) == 1 ) g_canvas.hints = i != 0;
        if ( sscanf( p, "library %d", &i ) == 1 ) a->show_library = i != 0;
        if ( sscanf( p, "export %d", &i ) == 1 ) for ( int k = 0; k < EXPORT_KINDS; ++k ) g_export.kinds[k] = i >> k & 1;
        if ( sscanf( p, "realtime %d", &i ) == 1 ) g_run.paced = i != 0;
        if ( sscanf( p, "allsettings %d", &i ) == 1 ) g_sim.all = i != 0;
        if ( sscanf( p, "sides %f %f %f", f, f + 1, f + 2 ) == 3 ) for ( int k = 0; k < 3; ++k ) a->side_size[k] = clamp_of( f[k], 120.f, 900.f );
        if ( sscanf( p, "panel %d %d %d", &i, &x, &y ) == 3 && i >= 0 && i < PANEL_COUNT ) { a->panels[i].side = (Side)clamp_of( x, 0, SIDE_COUNT - 1 ); a->panels[i].open = y != 0; }
    }
}

// ─── Documents ───────────────────────────────────────────────────────────────

// Every open file goes along, so that a composite shows what was changed in a block of it. The
// texts are the working copies', which stay where they are for as long as the program runs.
struct LoadJob { char path[1024]; Arena arena; Array<WorkText> copies; };
static void loader_thread( void *arg )
{
    LoadJob *job = (LoadJob *)arg;
    Doc *d = doc_load( job->path, g_app.stdlib, job->copies );
    arena_free( &job->arena );
    free( job );
    g_app.loaded = d;
    os_wake();
}
static void doc_request( const char *path )
{
    App *a = &g_app;
    if ( canvas_wiring() ) canvas_let_go();         // its ports are the old drawing's
    if ( a->loading ) { copy_text( a->wanted, path ); return; }
    a->loading = true;
    a->wanted[0] = 0;
    a->file = file_open( path );
    LoadJob *job = (LoadJob *)calloc( 1, sizeof( LoadJob ) );
    snprintf( job->path, sizeof job->path, "%s", path );
    job->copies = open_texts( &job->arena );
    os_thread( loader_thread, job );
}
static void end_peek() { g_app.peek_path[0] = 0; }
static void begin_peek( const char *path )
{
    App *a = &g_app;
    canvas_clear_selection();
    copy_text( a->peek_path, path );
    a->peek_due = true;
    a->panels[PANEL_DETAILS].open = true;           // or the click would do nothing to be seen
}
// Before the frame is built, since the boxes of the last one point into it.
static void peek_update()
{
    App *a = &g_app;
    const Canvas& c = g_canvas;
    if ( c.sel_item >= 0 || c.sel_wire >= 0 || c.sel_group >= 0 || c.many.count ) end_peek();
    if ( a->peek && !a->peek_path[0] ) { doc_free( a->peek ); a->peek = nullptr; }
    if ( !a->peek_path[0] || !a->peek_due ) return;
    a->peek_due = false;
    doc_free( a->peek );
    a->peek = doc_load( a->peek_path, a->stdlib, open_texts( ui_arena() ), true );
}
static bool sim_open( const char *path, bool remember );
static void doc_open( const char *path_in, bool remember, const char *inside = "?" )
{
    App *a = &g_app;
    end_peek();
    char path[1024];
    os_full_path( path_in, path, sizeof path );
    if ( is_sim_path( path ) ) { sim_open( path, remember ); return; }
    // The one it started with is nothing to come back to while it is empty.
    const bool blank = a->file && os_same_path( a->path, a->blank ) && !a->file->undo.count && !a->file->redo.count;
    if ( remember && !blank && a->path[0] && !os_same_path( a->path, path ) )
    {
        if ( a->back_count == 64 ) memmove( a->back, a->back + 1, sizeof( Visit ) * --a->back_count );
        Visit *v = &a->back[a->back_count++];
        snprintf( v->path, sizeof v->path, "%s", a->path );
        snprintf( v->inside, sizeof v->inside, "%s", a->inside );
        v->cam = g_canvas.to;
    }
    copy_text( a->path, path );
    copy_text( a->inside, inside );
    a->keep_view = false;
    doc_request( path );
}
// An empty composite with no file, or an empty leaf, in the project that is open, so that its nodes can be used too.
static void doc_new( bool leaf = false )
{
    App *a = &g_app;
    const Doc *d = a->doc;
    char root[1024], path[1200], beside[1024] = "", text[256];
    if ( d && !d->library && d->root.n )
    {
        snprintf( root, sizeof root, "%s", d->root.p );
        if ( a->file && a->file->untitled ) snprintf( beside, sizeof beside, "%s", a->file->beside.p );
        else snprintf( beside, sizeof beside, "%s", d->path.p );
        if ( char *slash = a->file && a->file->untitled ? nullptr : strrchr( beside, '/' ) ) *slash = 0;
    }
    else
    {
        os_exe_dir( root, sizeof root );                // a folder that is not there: only the library
        const size_t n = strlen( root );
        snprintf( root + n, sizeof root - n, "/none" );
    }
    char name[32] = "Untitled";
    for ( int n = 2;; ++n )
    {
        snprintf( path, sizeof path, "%s/untitled/%s.se", root, name );
        if ( !os_file_stamp( path ) && !file_named( path ) ) break;
        snprintf( name, sizeof name, "Untitled%d", n );
    }
    // The language wants a package, so it has one that stands in until there is a folder.
    snprintf( text, sizeof text, "package untitled;\n\nnode %s {\n%s}\n", name, leaf ? "" : "    structure {\n    }\n" );
    file_new( path, beside, str( text ) );
    doc_open( path, true );
}
// With no file to open: an empty one, so that the library is there and a block has somewhere to go.
static void doc_start()
{
    doc_new();
    snprintf( g_app.blank, sizeof g_app.blank, "%s", g_app.path );
}
static void go_back()
{
    App *a = &g_app;
    if ( !a->back_count ) return;
    Visit *v = &a->back[--a->back_count];
    doc_open( v->path, false, v->inside );
    g_canvas.cam = g_canvas.to = v->cam;
    a->keep_view = true;
}
static void type_name( Str name )
{
    App *a = &g_app;
    snprintf( a->name_of, sizeof a->name_of, "%s", name.p );
    snprintf( a->name, sizeof a->name, "%s", name.p );
    a->naming = true;
    g_ui.focus = ui_key( "block name" );
    g_ui.caret = name.n;
    g_ui.all = true;
}
// Its name is there to be typed over, on the block itself.
static void begin_naming( int item )
{
    App *a = &g_app;
    a->name_kind = a->doc->items[item].kind;
    a->name_group[0] = 0;
    type_name( a->doc->items[item].name );
}
static void begin_title( int group )
{
    App *a = &g_app;
    const Group& g = a->doc->groups[group];
    const Str key = group_key( ui_arena(), a->doc, group );
    if ( !g.w ) return;             // nothing in it, so it is not there to be typed on
    if ( g.label.n >= (int)sizeof a->name || key.n >= (int)sizeof a->name_group ) { snprintf( a->notice, sizeof a->notice, "That title is too long to change here." ); return; }
    snprintf( a->name_group, sizeof a->name_group, "%s", key.p );
    type_name( g.label );
}
static void sim_overlay();
// Takes a finished load, keeping what the reader was looking at when it is the same file.
static void doc_adopt()
{
    App *a = &g_app;
    Doc *d = a->loaded;
    if ( !d || canvas_busy() ) return;        // what is being carried is not taken out of the hand
    a->loaded = nullptr;
    a->loading = false;
    g_canvas.wire_kept = false;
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
        a->doc->roots_stamp = d->roots_stamp;
        app_log( 2, "%s", d->log.p );
        doc_free( d );
        return;
    }
    char sel[256] = "", sel_group[1024] = "";
    int sel_kind = -1;
    if ( same && g_canvas.sel_item >= 0 )
    {
        snprintf( sel, sizeof sel, "%s", a->doc->items[g_canvas.sel_item].name.p );
        sel_kind = a->doc->items[g_canvas.sel_item].kind;       // a block may share a setting's name
    }
    if ( same && g_canvas.sel_group >= 0 ) snprintf( sel_group, sizeof sel_group, "%s", group_key( ui_arena(), a->doc, g_canvas.sel_group ).p );
    const bool one_group = a->keep_group[0];        // of copies, it is their group that is selected
    if ( a->keep_group[0] ) { snprintf( sel_group, sizeof sel_group, "%s", a->keep_group ); a->keep_group[0] = sel[0] = 0; }
    if ( a->keep_many.count && !one_group ) sel[0] = sel_group[0] = 0;
    if ( a->keep_sel[0] )
    {
        snprintf( sel, sizeof sel, "%s", a->keep_sel );
        a->keep_sel[0] = 0;
        sel_kind = -1;
        for ( int i = 0; i < d->items.count; ++i ) if ( d->items[i].kind == a->keep_kind && !strcmp( d->items[i].name.p, sel ) ) sel_kind = a->keep_kind;
    }
    Arena keep = {};
    Array<Str> many = {};
    for ( int i = 0; same && i < g_canvas.many.count; ++i ) { Str n = a->doc->items[g_canvas.many[i]].name; push( &keep, &many, str_copy( &keep, n.p, n.n ) ); }
    if ( a->keep_many.count ) many = {};
    for ( int k = 0; k < a->keep_many.count; ++k )
    {
        push( &keep, &many, a->keep_many[k] );
        for ( int i = 0; i < d->items.count; ++i ) d->items[i].raised |= d->items[i].kind == ITEM_BLOCK && str_eq( d->items[i].name, a->keep_many[k] );
    }
    const bool on_top = !a->keep_many.count;
    a->keep_many = {};
    if ( !on_top && one_group )
    {
        many = {};
        const int top = group_by_key( d, sel_group );
        for ( int g = 0; top >= 0 && g < d->groups.count; ++g ) d->groups[g].raised = follow::group_has( d, top, g );
    }
    for ( int k = 0; same && on_top && k < a->doc->items.count; ++k )     // what is on top stays there
        for ( int i = 0; a->doc->items[k].raised && i < d->items.count; ++i ) d->items[i].raised |= d->items[i].kind == ITEM_BLOCK && str_eq( d->items[i].name, a->doc->items[k].name );
    for ( int k = 0; same && on_top && k < a->doc->groups.count; ++k )
        if ( int g = a->doc->groups[k].raised ? group_by_key( d, group_key( ui_arena(), a->doc, k ).p ) : -1; g >= 0 ) d->groups[g].raised = true;
    doc_free( a->doc );
    a->doc = d;
    const WorkFile *f = file_named( d->path.p );
    d->untitled = f && f->untitled;
    a->peek_due = true;             // it may have changed with the rest
    canvas_reset();
    sim_overlay();
    for ( int k = 0; k < many.count; ++k )
        for ( int i = 0; i < d->items.count; ++i ) if ( d->items[i].kind == ITEM_BLOCK && str_eq( d->items[i].name, many[k] ) ) canvas_toggle( i );
    arena_free( &keep );
    for ( int i = 0; sel[0] && i < d->items.count; ++i ) if ( !strcmp( d->items[i].name.p, sel ) && ( sel_kind == -1 || d->items[i].kind == sel_kind ) ) canvas_select( i );
    if ( int g = sel_group[0] ? group_by_key( d, sel_group ) : -1; g >= 0 ) canvas_select( -1, -1, g );
    if ( !same && !a->keep_view ) a->fit_next = true;
    if ( !same ) a->giving = a->naming = a->finding = a->holding = a->adding = a->add_due = false;
    if ( a->name_next && g_canvas.sel_item >= 0 ) begin_naming( g_canvas.sel_item );
    if ( a->name_next && g_canvas.sel_group >= 0 ) begin_title( g_canvas.sel_group );
    a->name_next = false;
    a->keep_view = false;
    app_log( 0, "%s: %d items, %d wires; read in %.1f ms, laid out in %.1f ms", d->name.p, d->items.count, d->wires.count, d->load_ms, d->layout_ms );
    if ( d->log.n ) app_log( d->errors ? 2 : 1, "%s", d->log.p );
    if ( d->roots_wrong.n ) app_log( 1, "%s", d->roots_wrong.p );
}

// ─── Changing the model ──────────────────────────────────────────────────────

static bool can_shape();
static bool can_edit() { const App *a = &g_app; return a->doc && a->file && !a->doc->library && !a->doc->unreadable; }

static Move place_of( Arena *to, const Item& it ) { return { str_copy( to, it.name.p, it.name.n ), (int)it.x, (int)it.y }; }
// `text` with a line for the place of every block, so that from then on nothing moves unless it
// is moved. `more`: those the drawing does not have yet. `gone`: those the text no longer has.
static bool with_places( Str text, Str *out, const Array<Move>& more = {}, const Array<Str>& gone = {} )
{
    const Doc *d = g_app.doc;
    Array<Move> all = {};
    for ( int i = 0; i < d->items.count; ++i )
    {
        bool there = d->items[i].kind == ITEM_BLOCK;
        for ( int k = 0; k < gone.count; ++k ) there = there && !str_eq( gone[k], d->items[i].name );
        if ( there ) push( ui_arena(), &all, place_of( ui_arena(), d->items[i] ) );
    }
    for ( int i = 0; i < more.count; ++i ) push( ui_arena(), &all, more[i] );
    if ( !all.count ) { *out = text; return true; }
    return edit_place( &g_app.file->arena, text, d->name, all, out );
}
// The number of a group in the text, by its titles: the drawing may be a step behind. -1: not there.
static int group_in_text( Str text, const Doc *d, int group )
{
    std::vector<std::string> path;
    for ( int g = group; g >= 0; g = d->groups[g].parent ) path.insert( path.begin(), edit::text_of( d->groups[g].label ) );
    const edit::Parsed p = edit::parse( edit::text_of( text ), edit::text_of( d->name ) );
    const size_t at = p.node && !path.empty() ? edit::group_with( *p.node, path ) : edit::NO_GROUP;
    return at == edit::NO_GROUP ? -1 : (int)at;
}
// `self.u` and a block `u` would be hard to tell apart.
static Array<Str> names_on_edge( const Doc *d )
{
    Array<Str> out = {};
    for ( int i = 0; i < d->items.count; ++i ) if ( d->items[i].kind != ITEM_BLOCK && d->items[i].kind != ITEM_VALUE ) push( ui_arena(), &out, d->items[i].name );
    return out;
}
static Array<Str> names_moving()
{
    Array<Str> out = {};
    for ( int i = 0; i < g_canvas.moving.count; ++i ) push( ui_arena(), &out, g_app.doc->items[g_canvas.moving[i]].name );
    return out;
}
// Copies were put down. They are what is selected then.
static void write_copies()
{
    App *a = &g_app;
    const Canvas *c = &g_canvas;
    const Doc *d = a->doc;
    Arena *keep = &a->file->arena;
    const Array<Str> blocks = names_moving();
    const int group = group_in_text( a->file->text, d, c->drop_group );
    Array<Str> made = {};
    Array<Move> there = {};
    Str text = {}, placed, title = {};
    const Str of = c->by_title ? d->groups[c->press_group].label : blocks[0];
    bool done = group >= 0 || c->drop_group < 0;
    if ( done && c->by_title ) done = edit_copy_group( keep, a->file->text, d->name, group_in_text( a->file->text, d, c->press_group ), blocks, group, names_on_edge( d ), &made, &title, &text );
    else if ( done )           done = edit_copy( keep, a->file->text, d->name, blocks, group, names_on_edge( d ), &made, &text );
    if ( !done )
    {
        snprintf( a->notice, sizeof a->notice, "%s could not be copied, so nothing was changed.", blocks.count == 1 || c->by_title ? of.p : "These blocks" );
        return;
    }
    for ( int i = 0; i < made.count; ++i ) push( ui_arena(), &there, Move{ made[i], (int)( c->moving_from[i].x + c->moved_by.x ), (int)( c->moving_from[i].y + c->moved_by.y ) } );
    if ( with_places( text, &placed, there ) ) text = placed;
    else app_log( 2, "Where the blocks are could not be written into %s, so they may move.", d->name.p );
    file_change( a->file, EDIT_MODEL, text, {}, blocks.count == 1 || c->by_title ? str_fmt( keep, "copying %s", of.p ) : str_fmt( keep, "copying %d blocks", blocks.count ) );
    a->keep_many = made;
    if ( c->by_title ) snprintf( a->keep_group, sizeof a->keep_group, "%s%s%s", c->drop_group >= 0 ? group_key( ui_arena(), d, c->drop_group ).p : "", c->drop_group >= 0 ? "\n" : "", title.p );
    doc_request( a->path );
}
// Blocks were put down somewhere, in another group maybe.
static void write_places()
{
    App *a = &g_app;
    const Canvas *c = &g_canvas;
    if ( c->copied ) { write_copies(); return; }
    if ( c->drop_new )
    {
        const Doc *d = a->doc;
        Arena *keep = &a->file->arena;
        const Array<Str> blocks = names_moving();
        const int group = group_in_text( a->file->text, d, c->drop_group );
        Str text, placed;
        if ( ( group < 0 && c->drop_group >= 0 ) || !edit_regroup( keep, a->file->text, d->name, blocks, group, &text ) || !with_places( text, &placed ) )
            snprintf( a->notice, sizeof a->notice, "%s can't go there, so nothing was moved. If a group among them has the title of one that is there, rename it first.", blocks.count == 1 ? blocks[0].p : "These blocks" );
        else
        {
            const char *what = blocks.count == 1 ? blocks[0].p : str_fmt( ui_arena(), "%d blocks", blocks.count ).p;
            const bool in = c->drop_group >= 0;
            file_change( a->file, EDIT_MODEL, placed, {}, str_fmt( keep, "moving %s %s %s", what, in ? "into" : "out of", d->groups[in ? c->drop_group : c->drop_home].label.p ) );
        }
        doc_request( a->path );
        return;
    }
    Array<Move> moved = {};
    for ( int i = 0; i < g_canvas.moving.count; ++i ) push( &a->file->arena, &moved, place_of( &a->file->arena, a->doc->items[g_canvas.moving[i]] ) );
    Str text;
    if ( !with_places( a->file->text, &text ) ) app_log( 2, "The move could not be written into %s, so it was put back.", a->doc->name.p );
    else if ( !str_eq( text, a->file->text ) ) file_change( a->file, EDIT_MOVE, text, moved );
    doc_request( a->path );
}
// An end of a wire as the text names it. The port is left out where the block has only the one.
static Str end_name( const Doc *d, End e )
{
    const Item& it = d->items[e.item];
    if ( it.kind == ITEM_SETTING ) return str_fmt( ui_arena(), "param.%s", it.name.p );
    if ( it.kind != ITEM_BLOCK )   return str_fmt( ui_arena(), "self.%s", it.name.p );
    if ( e.port < 0 )              return end_text( d, e.item, e.port, false );
    const Array<Port>& ports = e.output ? it.out : it.in;
    bool bare = it.missing ? str_eq( ports[e.port].name, str( "?" ) ) : ports.count == 1;
    return bare ? it.name : str_fmt( ui_arena(), "%s.%s", it.name.p, ports[e.port].name.p );
}
static void pull_member( const WireAsk& ask );
static int units_wanted( Str names )
{
    int n = names.n > 0;
    for ( int i = 0; i < names.n; ++i ) n += names.p[i] == ',';
    return n;
}
// Every open file, with `text` in place of the one being changed.
static Array<WorkText> copies_with( Str text ) { return open_texts( ui_arena(), g_app.file, text ); }
// The units that a wire has just settled go into the text along with it.
static Str with_units( Str text )
{
    App *a = &g_app;
    if ( !a->doc->units_due ) return text;
    Array<Settled> all = {};
    doc_settled( ui_arena(), a->path, a->stdlib, copies_with( text ), &all );
    for ( int i = 0; i < all.count; ++i )
    {
        Str out;
        if ( edit_units( &a->file->arena, text, a->doc->name, all[i].block, all[i].units, units_wanted( all[i].units ), &out ) ) { text = out; app_log( 0, "%s has units %s", all[i].block.p, all[i].units.p ); }
        else app_log( 2, "%s has units %s, which could not be written.", all[i].block.p, all[i].units.p );
    }
    return text;
}
// ─── Inputs, outputs and settings of the composite ───────────────────────────

// Everything in a node shares one set of names, but that a state and an output may have the same.
static bool name_in_use( const char *name, ItemKind by )
{
    const Doc *d = g_app.doc;
    auto apart = [&]( ItemKind k ) { return k == ITEM_VALUE || k == ITEM_METHOD || ( k == ITEM_STATE && by == ITEM_OUTPUT ) || ( k == ITEM_OUTPUT && by == ITEM_STATE ); };
    for ( int i = 0; i < d->items.count; ++i ) if ( !apart( d->items[i].kind ) && !strcmp( d->items[i].name.p, name ) ) return true;
    return false;
}
// The packages a type may come from, `also` the one of a type written in full.
static Array<Str> packages_known( const char *also )
{
    const Doc *d = g_app.doc;
    Array<Str> all = {};
    int end = 0, dot = 0;
    for ( ; isalnum( (unsigned char)also[end] ) || also[end] == '_' || also[end] == '.'; ++end ) if ( also[end] == '.' ) dot = end;
    if ( !strncmp( also, "se.", 3 ) && dot ) push( ui_arena(), &all, str_copy( ui_arena(), also, dot ) );
    for ( int i = 0; i < d->catalog.count; ++i )
        if ( const Str p = d->catalog[i].package; p.n && ( !all.count || !str_eq( all[all.count - 1], p ) ) ) push( ui_arena(), &all, p );
    return all;
}
// What is wrong with the value a setting has in `text`, or nothing.
static Str value_wrong( Str text, const char *block, const char *setting, bool state = false ) { const App *a = &g_app; return doc_value_wrong( ui_arena(), a->path, a->stdlib, copies_with( text ), str( block ), str( setting ), state ); }
// A value as the text has it, from one as it is typed: `10 mm` is `10 (mm)` there. After one number
// only a unit can come, so the parentheses say nothing that is not known. In braces each value has
// its own. Anything else, a formula too, stays as it is.
static Str value_typed( const char *typed )
{
    const char *p = typed;
    while ( *p == ' ' ) ++p;
    if ( *p == '{' )
    {
        if ( strchr( p, '"' ) ) return str( typed );
        Str all = {};
        for ( const char *from = p; *from; )
        {
            const int mark = (int)strspn( from, "{}, " );
            int name = mark + (int)strcspn( from + mark, "=,{}" );
            name = from[name] == '=' ? name + 1 : mark;
            const int n = (int)strcspn( from + name, ",{}" );
            const Str one = value_typed( str_copy( ui_arena(), from + name, n ).p );
            all = str_fmt( ui_arena(), "%s%.*s%s", all.p ? all.p : "", name, from, one.p ? one.p : "" );
            from += name + n;
        }
        return all;
    }
    if ( !isdigit( (unsigned char)p[strspn( p, "+-. " )] ) ) return str( typed );
    p += strspn( p, "+- " );
    char *end;
    strtod( p, &end );
    const char *unit = end;
    while ( *unit == ' ' ) ++unit;
    int n = (int)strlen( unit );
    while ( n && unit[n - 1] == ' ' ) --n;
    // `mm`, `%`, or `1/s` after a space
    if ( end == p || !( isalpha( (unsigned char)*unit ) || *unit == '%' || ( *unit == '1' && unit[1] == '/' && unit > end ) ) ) return str( typed );
    for ( int i = 0; i < n; ++i )
        if ( !isalnum( (unsigned char)unit[i] ) && !strchr( "*/^()% ", unit[i] ) && !( unit[i] == '-' && i && strchr( "^(", unit[i - 1] ) ) ) return str( typed );
    return str_fmt( ui_arena(), "%.*s (%.*s)", (int)( end - typed ), typed, n, unit );
}
// What is wrong with one that could not even be put there.
static const char *value_unread( const char *value )
{
    // `2 * 10 mm`: here it could be more than one thing
    for ( const char *c = value; *c; ++c )
        if ( isdigit( (unsigned char)*c ) && c[1] == ' ' && isalpha( (unsigned char)c[2] ) ) return "In a formula a unit goes in parentheses, like 2 * 150 (mm).";
    return "That does not read as a value. One looks like 9.8, 150 mm, 2 * pi or param.name.";
}
static bool still_reads( Str text ) { const App *a = &g_app; return doc_errors( a->path, a->stdlib, copies_with( text ) ) <= doc_errors( a->path, a->stdlib, copies_with( a->file->text ) ); }

// `lifted`: a wire that goes to it instead of where it went, or -1. False, and nothing changed,
// when its type or value is no good.
static bool write_member( NewMember m, int lifted, bool name_next )
{
    copy_text( m.value, value_typed( m.value ).p );
    App *a = &g_app;
    const Doc *d = a->doc;
    Arena *keep = &a->file->arena;
    Array<int> gone = {};
    for ( int w = 0; m.far_end[0] && m.kind != ITEM_OUTPUT && w < d->wires.count; ++w )
    {
        const Wire& x = d->wires[w];
        if ( !x.sets && !m.sets && !strcmp( end_name( d, { x.dst, x.dst_port, false } ).p, m.far_end ) ) push( ui_arena(), &gone, x.link );
    }
    Str text, alone, placed;
    const Array<Str> packages = packages_known( m.type );
    auto add = [&]( const char *far_end, Str *out ) { return edit_member_add( keep, a->file->text, d->name, m.kind, str( m.name ), str( m.type ), str( m.value ), packages, str( far_end ), gone, out, m.state ); };
    if ( !add( "", &alone ) || !still_reads( alone ) || ( m.value[0] && value_wrong( alone, "", m.name, m.kind == ITEM_STATE ).n ) ) return false;
    text = alone;
    if ( lifted >= 0 ) { if ( !edit_wires( keep, alone, d->name, {}, d->wires[lifted].link, {}, str_fmt( ui_arena(), "self.%s", m.name ), &text ) ) return false; }
    else if ( m.sets )
    {
        const char *dot = strchr( m.far_end, '.' );
        if ( !dot || !edit_give( keep, alone, d->name, str_copy( ui_arena(), m.far_end, (int)( dot - m.far_end ) ), str( dot + 1 ), str_fmt( ui_arena(), "param.%s", m.name ), &text ) ) return false;
    }
    else if ( m.far_end[0] && !add( m.far_end, &text ) ) return false;
    text = with_units( text );
    if ( with_places( text, &placed ) ) text = placed;
    file_change( a->file, EDIT_MODEL, text, {}, str_fmt( keep, "adding the %s %s", kind_word( m.kind ), m.name ) );
    snprintf( a->keep_sel, sizeof a->keep_sel, "%s", m.name );
    a->keep_kind = m.kind;
    a->name_next = name_next;
    doc_request( a->path );
    return true;
}
// By hand: a name and a type to be typed. `type` is empty when the port it is for has none yet.
static void begin_adding( ItemKind kind, const char *name, const char *far_end, bool sets = false, const char *value = "" )
{
    App *a = &g_app;
    a->fresh = { kind };
    copy_text( a->fresh.name, name );
    copy_text( a->fresh.far_end, far_end );
    copy_text( a->fresh.value, value );
    a->fresh.sets = sets;
    if ( kind == ITEM_STATE ) a->fresh.state = str( STATE_KINDS[0] );
    a->adding = true;
    a->add_bad = false;
    a->add_field = *name ? 2 : 1;
}
// From a wire between a port and the edge. It takes the port's name and type.
static void pull_member( const WireAsk& ask )
{
    App *a = &g_app;
    const Doc *d = a->doc;
    g_canvas.wire_kept = false;
    if ( a->loading ) return;
    const bool from = is_new( ask.from );
    const End other = from ? ask.to : ask.from;
    const Port& port = port_of( d, other );
    NewMember m = { new_kind( from ? ask.from : ask.to ) };
    snprintf( m.name, sizeof m.name, "%s", port.name.p );
    for ( int k = 2; name_in_use( m.name, m.kind ) || !edit::is_name( m.name ); ++k ) snprintf( m.name, sizeof m.name, "%s%d", edit::is_name( port.name.p ) ? port.name.p : kind_word( m.kind ), k );
    snprintf( m.far_end, sizeof m.far_end, "%s", end_name( d, other ).p );
    if ( other.port < 0 )
    {
        // The block goes on with the value it had, unless that is worked out from others inside it.
        m.sets = true;
        const Setting *s = setting_named( d->items[other.item].settings, port.name );
        if ( s && s->value.n < (int)sizeof m.value && !strpbrk( s->value.p ? s->value.p : "", "abcdfghijklmnopqrstuvwxyzABCDFGHIJKLMNOPQRSTUVWXYZ_" ) ) snprintf( m.value, sizeof m.value, "%s", s->value.n ? s->value.p : "" );
    }
    if ( !port.whole_type.n ) { begin_adding( m.kind, m.name, m.far_end, m.sets, m.value ); return; }
    snprintf( m.type, sizeof m.type, "%s", port.whole_type.p );
    if ( write_member( m, ask.lifted, true ) ) g_canvas.wire_kept = true;
    else snprintf( a->notice, sizeof a->notice, "The %s could not be written into %s, so nothing was changed.", kind_word( m.kind ), d->name.p );
}
// A type or a default that was typed in Details.
static void write_member_change()
{
    App *a = &g_app;
    const NewMember& m = a->member;
    Arena *keep = &a->file->arena;
    const Str type = str( m.type ), value = value_typed( m.value );
    Str text;
    if ( m.state.n )
    {
        if ( !edit_state_kind( keep, a->file->text, a->doc->name, str( m.name ), m.state, &text ) || !still_reads( text ) )
        {
            const bool flow = str_eq( m.state, str( "continuous" ) ), limits = str_eq( m.state, str( "finite" ) );
            const std::string where = edit::used_in( edit::text_of( a->file->text ), edit::text_of( a->doc->name ), ITEM_STATE, m.name );
            snprintf( a->notice, sizeof a->notice, "%s can't be %s%s, so it stays as it was.", m.name, m.state.p, flow ? " unless it is a plain number, like one in m/s" : limits ? " unless it has only so many values, like an int, a bool or a finite type" : where.empty() ? "" : str_fmt( ui_arena(), " while %s has code for it", where.c_str() ).p );
            return;
        }
        file_change( a->file, EDIT_MODEL, text, {}, str_fmt( keep, "making %s %s", m.name, m.state.p ) );
        doc_request( a->path );
        return;
    }
    if ( !edit_member_set( keep, a->file->text, a->doc->name, m.kind, str( m.name ), a->new_type ? &type : nullptr, a->new_value ? &value : nullptr, packages_known( m.type ), &text ) || !still_reads( text ) )
    {
        snprintf( g_value_why, sizeof g_value_why, "%s", value_unread( m.value ) );
        ( a->new_type ? g_type : g_value ).bad = true;
        return;
    }
    if ( const Str why = a->new_value && value.n ? value_wrong( text, "", m.name, m.kind == ITEM_STATE ) : Str{}; why.n )
    {
        snprintf( g_value_why, sizeof g_value_why, "%s", why.p );
        g_value.bad = true;
        return;
    }
    if ( str_eq( text, a->file->text ) ) return;
    file_change( a->file, EDIT_MODEL, with_units( text ), {}, str_fmt( keep, "the %s of %s", a->new_type ? "type" : m.kind == ITEM_STATE ? "start" : "default", m.name ) );
    doc_request( a->path );
}
static void delete_member( int item )
{
    App *a = &g_app;
    const Doc *d = a->doc;
    const Item& it = d->items[item];
    Arena *keep = &a->file->arena;
    Str text, placed;
    if ( it.kind == ITEM_METHOD ) { snprintf( a->notice, sizeof a->notice, "%s() is part of the code, so it goes in your editor. An empty one goes by itself with what it was for.", it.name.p ); return; }
    if ( !edit_member_remove( keep, a->file->text, d->name, it.kind, it.name, &text ) || !still_reads( text ) )
    {
        if ( const std::string where = edit::used_in( edit::text_of( a->file->text ), edit::text_of( d->name ), it.kind, edit::text_of( it.name ) ); !where.empty() )
        {
            snprintf( a->notice, sizeof a->notice, "%s is used in %s, so it stays. Take it out there first.", it.name.p, where.c_str() );
            return;
        }
        const char *what = nullptr;
        for ( int w = 0; w < d->wires.count && !what; ++w ) if ( d->wires[w].sets && d->wires[w].src == item ) what = reach_text( d, d->wires[w] ).p;
        for ( int u = 0; u < d->uses.count && !what; ++u )  if ( d->uses[u].from == item ) what = str_fmt( ui_arena(), "sets %s", d->items[d->uses[u].to].name.p ).p;
        if ( what ) snprintf( a->notice, sizeof a->notice, "%s %s, which would be left without a value, so it stays.", it.name.p, what );
        else snprintf( a->notice, sizeof a->notice, "%s could not be taken out of %s, so nothing was changed.", it.name.p, d->name.p );
        return;
    }
    if ( with_places( text, &placed ) ) text = placed;
    file_change( a->file, EDIT_MODEL, text, {}, str_fmt( keep, "deleting the %s %s", kind_word( it.kind ), it.name.p ) );
    canvas_clear_selection();
    doc_request( a->path );
}

// A wire more, one that goes somewhere else, or one less. An input takes one wire, so the one
// that is there makes way. The blocks stay where they are: arranged by the program they would
// be arranged anew for every wire, so their places go into the text in the same step.
static void write_wire( const WireAsk& ask )
{
    App *a = &g_app;
    if ( is_new( ask.from ) || is_new( ask.to ) ) { pull_member( ask ); return; }
    const Doc *d = a->doc;
    Arena *keep = &a->file->arena;
    if ( a->loading ) { g_canvas.wire_kept = false; return; }       // the wires are numbered as in a text that is no more
    // A block's setting is not wired in the text but given a value, in the braces after the block.
    const Wire *was = ask.lifted >= 0 ? &d->wires[ask.lifted] : nullptr;
    const bool sets = ask.to.item >= 0 && ask.to.port < 0, unset = was && was->sets;
    auto give = [&]( Str in, End e, Str value, Str *out ) { return edit_give( keep, in, d->name, d->items[e.item].name, port_of( d, e ).name, value, out ); };
    Str base = a->file->text, value = {};
    if ( was || sets )
    {
        const End source = was ? End{ was->src, was->src_port, true } : ask.from;
        value = str_fmt( ui_arena(), "%s%s", end_name( d, source ).p, was && was->field.n ? was->field.p : "" );
    }
    if ( unset )
    {
        const Setting *s = setting_named( d->items[was->dst].settings, wire_end( d, *was ).name );
        if ( ask.to.item >= 0 && !sets && s && !str_eq( s->value, value ) )
        {
            g_canvas.wire_kept = false;
            snprintf( a->notice, sizeof a->notice, "An input can't take %s, only a setting as it is, so nothing was changed.", s->value.p );
            return;
        }
        if ( s ) value = s->value;
    }
    Array<int> gone = {};
    int link = was && !unset ? was->link : -1;
    for ( int w = 0; ask.to.item >= 0 && w < d->wires.count; ++w )
    {
        const Wire& x = d->wires[w];
        if ( w != ask.lifted && !x.sets && x.dst == ask.to.item && x.dst_port == ask.to.port ) push( ui_arena(), &gone, x.link );
    }
    Str from = unset ? value : was ? Str{} : end_name( d, ask.from ), to = ask.to.item >= 0 ? end_name( d, ask.to ) : Str{}, text = {}, what;
    if ( ask.lifted < 0 )   what = str_fmt( keep, "connecting %s to %s", from.p, to.p );
    else if ( to.n )        what = str_fmt( keep, "moving a wire to %s", to.p );
    else                    what = str_fmt( keep, "taking out %s", wire_text( d, d->wires[ask.lifted] ).p );
    bool done = !unset || give( base, { was->dst, layout::wire_port( *was ), false }, {}, &base );
    if ( done && sets )     done = ( link < 0 || edit_wires( keep, base, d->name, {}, link, {}, {}, &base ) ) && give( base, ask.to, value, &text );
    else if ( done && unset && !to.n ) text = base;
    else if ( done )        done = edit_wires( keep, base, d->name, gone, link, from, to, &text );
    if ( !done )
    {
        g_canvas.wire_kept = false;
        snprintf( a->notice, sizeof a->notice, "The wire could not be written into %s, so nothing was changed.", d->name.p );
        return;
    }
    text = with_units( text );
    Str placed;
    if ( with_places( text, &placed ) ) text = placed;
    else app_log( 2, "Where the blocks are could not be written into %s, so they may move.", d->name.p );
    file_change( a->file, EDIT_MODEL, text, {}, what );
    doc_request( a->path );
}
// A block more, with its corner there. It is selected, and its name is next. `made`: the file of its
// type, when that is a new leaf.
static bool write_block( const NewBlock& type, V2 at, int group, WorkFile *made = nullptr )
{
    App *a = &g_app;
    const Doc *d = a->doc;
    Arena *keep = &a->file->arena;
    const Array<Str> avoid = names_on_edge( d );
    Str text, name, placed;
    if ( !edit_add( keep, a->file->text, d->name, str( type.package ), str( type.type ), group, avoid, &name, &text ) )
    {
        snprintf( a->notice, sizeof a->notice, "%s could not be written into %s, so nothing was changed.", type.type, d->name.p );
        return false;
    }
    if ( doc_in_itself( a->path, a->stdlib, copies_with( text ) ) )
    {
        snprintf( a->notice, sizeof a->notice, "%s has %s inside it, so it can't go into %s.", type.type, d->name.p, d->name.p );
        return false;
    }
    if ( made && !still_reads( text ) )
    {
        snprintf( a->notice, sizeof a->notice, "A node here can't be called %s, so nothing was changed. The name may mean something else in %s.", type.type, d->name.p );
        return false;
    }
    // Two in a row at the same spot, and the second would hide the first.
    for ( int i = 0; i < d->items.count; ++i )
        if ( d->items[i].kind == ITEM_BLOCK && d->items[i].x == at.x && d->items[i].y == at.y ) { at = at + V2{ 2, 2 }; i = -1; }
    Array<Move> there = {};
    push( ui_arena(), &there, Move{ name, (int)at.x, (int)at.y } );
    if ( with_places( text, &placed, there ) ) text = placed;
    else app_log( 2, "Where the blocks are could not be written into %s, so they may move.", d->name.p );
    file_change( a->file, EDIT_MODEL, text, {}, str_fmt( keep, made ? "making the leaf %s" : "adding %s", made ? type.type : name.p ) );
    a->file->undo[a->file->undo.count - 1].made = made;
    snprintf( a->keep_sel, sizeof a->keep_sel, "%s", name.p );
    a->keep_kind = ITEM_BLOCK;
    a->name_next = true;
    doc_request( a->path );
    return true;
}
// Where a leaf of this name goes: beside the open composite, whose package it shares.
static Str leaf_path( const char *name )
{
    const char *path = g_app.path, *slash = strrchr( path, '/' );
    return str_fmt( ui_arena(), "%.*s/%s.se", slash ? (int)( slash - path ) : 0, path, name );
}
static bool leaf_there( const char *name ) { const Str path = leaf_path( name ); return os_file_stamp( path.p ) || file_named( path.p ); }
// A leaf that does not exist yet, and a block of it. Its file is written when the composite is saved.
static bool save_first( WorkFile *f );
static void write_leaf( NewBlock type, V2 at, int group )
{
    App *a = &g_app;
    if ( leaf_there( type.type ) ) { snprintf( a->notice, sizeof a->notice, "There is a %s.se beside this composite already, so nothing was changed. Pick another name.", type.type ); return; }
    const Str package = a->doc->package;            // it may have just got one
    snprintf( type.package, sizeof type.package, "%s", package.n ? package.p : "" );
    WorkFile *made = file_make( leaf_path( type.type ).p, str_fmt( ui_arena(), "%s%s%snode %s {\n}\n", package.n ? "package " : "", package.n ? package.p : "", package.n ? ";\n\n" : "", type.type ) );
    if ( !write_block( type, at, group, made ) ) file_drop( made );
}
// The blocks that are selected in a group of their own, or a group around the one that is.
static void group_selected()
{
    App *a = &g_app;
    const Doc *d = a->doc;
    if ( !d || !can_edit() || !d->composite || canvas_busy() || a->loading ) return;
    Array<Str> blocks = {};
    for ( int i = 0; i < d->items.count; ++i )
        if ( d->items[i].kind == ITEM_BLOCK && ( g_canvas.sel_group >= 0 ? in_group( d, i, g_canvas.sel_group ) : canvas_picked( i ) ) ) push( ui_arena(), &blocks, d->items[i].name );
    if ( !blocks.count ) { snprintf( a->notice, sizeof a->notice, "Select the blocks for a group first: hold Shift and drag a box around them." ); return; }
    Arena *keep = &a->file->arena;
    Str label = str( "Group" ), text, placed;
    for ( int k = 2, g = 0; g < d->groups.count; ++g ) if ( str_eq( d->groups[g].label, label ) ) { label = str_fmt( ui_arena(), "Group %d", k++ ); g = -1; }
    if ( !edit_group( keep, a->file->text, d->name, blocks, label, &text ) )
    {
        snprintf( a->notice, sizeof a->notice, "These can't be one group. If there are two groups of the same title among them, rename one first." );
        return;
    }
    if ( with_places( text, &placed ) ) text = placed;
    file_change( a->file, EDIT_MODEL, text, {}, blocks.count == 1 ? str_fmt( keep, "grouping %s", blocks[0].p ) : str_fmt( keep, "grouping %d blocks", blocks.count ) );
    // It is selected, and its title is next. Its key has the groups around it, which the text knows.
    const edit::Parsed p = edit::parse( edit::text_of( text ), edit::text_of( d->name ) );
    std::string key;
    for ( size_t g = 0; g < p.node->structure.groups.size(); ++g )
        if ( p.node->structure.groups[g].label == label.p ) for ( const std::string& s : edit::group_path( *p.node, g ) ) key += ( key.empty() ? "" : "\n" ) + s;
    snprintf( a->keep_group, sizeof a->keep_group, "%s", key.c_str() );
    canvas_clear_selection();
    a->name_next = true;
    doc_request( a->path );
}
// The box goes and its blocks stay, selected, so that the same keys make it again.
static void ungroup_selected()
{
    App *a = &g_app;
    const Doc *d = a->doc;
    const int group = g_canvas.sel_group;
    if ( !d || !can_edit() || !d->composite || canvas_busy() || a->loading ) return;
    if ( group < 0 ) { snprintf( a->notice, sizeof a->notice, "Select a group first: click its title, or an empty part of it." ); return; }
    Arena *keep = &a->file->arena;
    Str text, placed;
    if ( !edit_ungroup( keep, a->file->text, d->name, group, &text ) )
    {
        snprintf( a->notice, sizeof a->notice, "%s can't be taken away. If a group in it has the title of one outside, rename that first.", d->groups[group].label.p );
        return;
    }
    if ( with_places( text, &placed ) ) text = placed;
    file_change( a->file, EDIT_MODEL, text, {}, str_fmt( keep, "ungrouping %s", d->groups[group].label.p ) );
    canvas_clear_selection();
    for ( int i = 0; i < d->items.count; ++i ) if ( d->items[i].kind == ITEM_BLOCK && in_group( d, i, group ) ) canvas_toggle( i );
    doc_request( a->path );
}
// Whether another group beside it has the title being typed.
static bool title_taken()
{
    const App *a = &g_app;
    const Doc *d = a->doc;
    const int group = group_by_key( d, a->name_group );
    for ( int g = 0; group >= 0 && g < d->groups.count; ++g ) if ( g != group && d->groups[g].parent == d->groups[group].parent && !strcmp( d->groups[g].label.p, a->name ) ) return true;
    return false;
}
static void write_title()
{
    App *a = &g_app;
    const int group = group_by_key( a->doc, a->name_group );
    Str text;
    if ( group < 0 || !strcmp( a->name, a->name_of ) ) return;
    if ( !edit_group_title( &a->file->arena, a->file->text, a->doc->name, group, str( a->name ), &text ) )
    {
        snprintf( a->notice, sizeof a->notice, "%s can't be called \"%s\", so it keeps its title.", a->name_of, a->name );
        return;
    }
    file_change( a->file, EDIT_MODEL, text, {}, str_fmt( &a->file->arena, "renaming %s to %s", a->name_of, a->name ) );
    // What finds it, and those in it, in the next drawing.
    a->doc->groups[group].label = str_copy( &a->file->arena, a->name, (int)strlen( a->name ) );
    doc_request( a->path );
}
static void write_name()
{
    App *a = &g_app;
    if ( a->name_group[0] ) { write_title(); return; }
    if ( !strcmp( a->name, a->name_of ) ) return;
    Str text;
    Arena *keep = &a->file->arena;
    const bool block = a->name_kind == ITEM_BLOCK;
    if ( block ? !edit_rename( keep, a->file->text, a->doc->name, str( a->name_of ), str( a->name ), &text )
               : !edit_member_rename( keep, a->file->text, a->doc->name, a->name_kind, str( a->name_of ), str( a->name ), &text ) || !still_reads( text ) )
    {
        snprintf( a->notice, sizeof a->notice, "%s can't be called \"%s\", so it keeps its name.", a->name_of, a->name );
        return;
    }
    file_change( a->file, EDIT_MODEL, text, {}, str_fmt( keep, "renaming %s to %s", a->name_of, a->name ) );
    // On top or not, and where its Details were: by name, so under the new one.
    for ( int i = 0; i < a->doc->items.count; ++i )
        if ( a->doc->items[i].kind == a->name_kind && !strcmp( a->doc->items[i].name.p, a->name_of ) ) { a->keep_kind = a->name_kind; if ( g_canvas.sel_item == i ) snprintf( a->keep_sel, sizeof a->keep_sel, "%s", a->name ); a->doc->items[i].name = str_copy( keep, a->name, (int)strlen( a->name ) ); }
    doc_request( a->path );
}
static const Item *block_named( const char *name )
{
    const Doc *d = g_app.doc;
    for ( int i = 0; i < d->items.count; ++i ) if ( d->items[i].kind == ITEM_BLOCK && !strcmp( d->items[i].name.p, name ) ) return &d->items[i];
    return nullptr;
}
// The units typed for a block, in Details or on it. False, and nothing changed, when they are none.
static bool write_units( const char *block, const char *units )
{
    App *a = &g_app;
    const Item *it = block_named( block );
    if ( !it ) return true;
    Arena *keep = &a->file->arena;
    Str text, placed;
    if ( !edit_units( keep, a->file->text, a->doc->name, str( block ), str( units ), units_wanted( it->unit_names ), &text ) ) return false;
    if ( str_eq( text, a->file->text ) ) return true;
    text = with_units( text );
    // A value in a unit of its own, `10 (mm)`, may not do any more. The wires show that by themselves.
    for ( int i = 0; i < it->settings.count; ++i )
    {
        const Setting& s = it->settings[i];
        if ( !s.given || value_wrong( a->file->text, block, s.name.p ).n ) continue;
        const Str why = value_wrong( text, block, s.name.p );
        if ( !why.n || !memcmp( why.p, "param.", 6 ) ) continue;
        const char *hint = strstr( why.p, " The units of " );
        snprintf( a->notice, sizeof a->notice, "%s.%s needs another value now. %.*s", block, s.name.p, hint ? (int)( hint - why.p ) : why.n, why.p );
        break;
    }
    if ( with_places( text, &placed ) ) text = placed;
    file_change( a->file, EDIT_MODEL, text, {}, str_fmt( keep, "the units of %s", block ) );
    doc_request( a->path );
    return true;
}
// The value typed for a block's setting. False, nothing changed and `give_why` said, when it is no good.
// A value on an input. It goes by the text and not by the drawing, which may be of a moment ago.
static bool write_put( Str value )
{
    App *a = &g_app;
    Arena *keep = &a->file->arena;
    const bool edge = !a->give_name[0];
    const Str to = edge ? str_fmt( ui_arena(), "self.%s", a->give_block ) : str_fmt( ui_arena(), "%s.%s", a->give_block, a->give_name );
    int others = 0;
    for ( int i = 0; i < a->doc->items.count; ++i )
        if ( const Item& it = a->doc->items[i]; edge ? it.kind == ITEM_OUTPUT : it.kind == ITEM_BLOCK && !strcmp( it.name.p, a->give_block ) ) others += edge ? 1 : it.in.count;
    Str text, placed;
    snprintf( a->give_why, sizeof a->give_why, "%s", "That does not read as a value for an input. One looks like 9.8, 150 mm or param.name." );
    if ( !edit_put( keep, a->file->text, a->doc->name, to, others == 1, value, &text ) ) return false;
    if ( value.n )
    {
        const Str why = doc_input_wrong( ui_arena(), a->path, a->stdlib, copies_with( text ), str( edge ? "" : a->give_block ), str( edge ? a->give_block : a->give_name ) );
        if ( why.n ) { snprintf( a->give_why, sizeof a->give_why, "%s", why.p ); return false; }
    }
    if ( value.n && !still_reads( text ) ) return false;
    a->give_why[0] = 0;
    text = with_units( text );
    if ( with_places( text, &placed ) ) text = placed;
    file_change( a->file, EDIT_MODEL, text, {}, value.n ? str_fmt( keep, "putting %s on %s", a->give, to.p + ( edge ? 5 : 0 ) ) : str_fmt( keep, "taking %s off %s", a->give_was, to.p + ( edge ? 5 : 0 ) ) );
    doc_request( a->path );
    return true;
}
static bool write_value()
{
    App *a = &g_app;
    const Str value = a->give_units ? str( a->give ) : value_typed( a->give );
    if ( str_eq( value, a->give_units ? str( a->give_was ) : value_typed( a->give_was ) ) ) return true;
    if ( a->give_units )
    {
        if ( write_units( a->give_block, a->give ) ) return true;
        snprintf( a->give_why, sizeof a->give_why, "%s", units_bad( *block_named( a->give_block ), a->give ).p );
        return false;
    }
    if ( a->give_input ) return write_put( value );
    Arena *keep = &a->file->arena;
    Str text, placed;
    if ( !edit_give( keep, a->file->text, a->doc->name, str( a->give_block ), str( a->give_name ), value, &text ) || !still_reads( text ) )
    {
        snprintf( a->give_why, sizeof a->give_why, "%s", value_unread( a->give ) );
        return false;
    }
    const Str why = a->give[0] ? value_wrong( text, a->give_block, a->give_name ) : Str{};
    snprintf( a->give_why, sizeof a->give_why, "%s", why.n ? why.p : "" );
    if ( why.n ) return false;
    text = with_units( text );
    if ( with_places( text, &placed ) ) text = placed;
    file_change( a->file, EDIT_MODEL, text, {}, a->give[0] ? str_fmt( keep, "setting %s.%s to %s", a->give_block, a->give_name, a->give ) : str_fmt( keep, "%s.%s going back to its default", a->give_block, a->give_name ) );
    doc_request( a->path );
    return true;
}
// Blocks with their wires and places. The others stay where they are.
static void delete_blocks()
{
    App *a = &g_app;
    const Doc *d = a->doc;
    Arena *keep = &a->file->arena;
    Array<Str> gone = {};
    for ( int i = 0; i < d->items.count; ++i ) if ( d->items[i].kind == ITEM_BLOCK && canvas_picked( i ) ) push( ui_arena(), &gone, d->items[i].name );
    if ( !gone.count ) return;
    Str text, placed;
    if ( !edit_remove( keep, a->file->text, d->name, gone, &text ) )
    {
        snprintf( a->notice, sizeof a->notice, "%s could not be taken out of %s, so nothing was changed.", gone.count == 1 ? gone[0].p : "The blocks", d->name.p );
        return;
    }
    if ( with_places( text, &placed, {}, gone ) ) text = placed;
    file_change( a->file, EDIT_MODEL, text, {}, gone.count == 1 ? str_fmt( keep, "deleting %s", gone[0].p ) : str_fmt( keep, "deleting %d blocks", gone.count ) );
    canvas_clear_selection();
    doc_request( a->path );
}
static void delete_selected()
{
    App *a = &g_app;
    int wire = g_canvas.sel_wire, item = g_canvas.sel_item;
    if ( !can_shape() || canvas_busy() || a->loading ) return;
    if ( g_canvas.many.count || ( item >= 0 && a->doc->items[item].kind == ITEM_BLOCK ) ) { delete_blocks(); return; }
    if ( item >= 0 && a->doc->items[item].kind != ITEM_VALUE ) { delete_member( item ); return; }
    for ( int w = 0; item >= 0 && w < a->doc->wires.count; ++w ) if ( a->doc->wires[w].src == item ) wire = w;      // a value goes with its wire
    if ( g_canvas.sel_group >= 0 ) { ungroup_selected(); return; }
    if ( wire < 0 ) return;
    write_wire( { true, wire, {}, { -1, 0, false } } );
}
static void reset_layout()
{
    App *a = &g_app;
    Str text;
    if ( !can_edit() || !edit_unplace( &a->file->arena, a->file->text, a->doc->name, &text ) ) return;
    file_change( a->file, EDIT_RESET_LAYOUT, text );
    a->fit_next = true;
    doc_request( a->path );
}
static const char *edit_name( const Edit& e )
{
    switch ( e.kind )
    {
        case EDIT_MOVE:         return e.moves.count == 1 ? str_fmt( ui_arena(), "moving %s", e.moves[0].name.p ).p : str_fmt( ui_arena(), "moving %d blocks", e.moves.count ).p;
        case EDIT_MODEL:        return e.what.p;
        case EDIT_RESET_LAYOUT: return "resetting the layout";
        case EDIT_OUTSIDE:      return "the change made outside the composer";
        case EDIT_KEEP_MINE:    return "keeping your version";
        default:                return "using the file's version";
    }
}
// Undo takes back the last thing done, whether to the model or to its simulation.
static WorkFile *history_file( bool back )
{
    WorkFile *best = nullptr;
    u64 when = 0;
    each_open( [&]( WorkFile *f )
    {
        const Array<Edit>& steps = back ? f->undo : f->redo;
        const u64 w = steps.count ? steps[steps.count - 1].when : 0;
        if ( w && ( !best || ( back ? w > when : w < when ) ) ) { best = f; when = w; }
    } );
    return best;
}
static void history( bool back )
{
    App *a = &g_app;
    WorkFile *f = history_file( back );
    if ( canvas_busy() ) return;
    a->giving = a->give_due = a->naming = a->name_due = a->adding = false;
    if ( !f ) return;
    const Array<Edit>& steps = back ? f->undo : f->redo;
    const Edit e = steps[steps.count - 1];
    app_log( 0, "%s %s", back ? "undid" : "redid", edit_name( e ) );
    if ( e.kind == EDIT_RESET_LAYOUT ) a->fit_next = true;
    file_step( f, back );
    if ( e.made && !file_named( e.made->path.p ) )      // the leaf is gone again, so there is no going to it
    {
        int n = 0;
        for ( int i = 0; i < a->back_count; ++i ) if ( !os_same_path( a->back[i].path, e.made->path.p ) ) a->back[n++] = a->back[i];
        a->back_count = n;
        if ( os_same_path( a->peek_path, e.made->path.p ) ) end_peek();
    }
    if ( f == a->file ) doc_request( a->path );
}
static bool save( WorkFile *f );
static Str stem_of( Str path )
{
    const char *slash = strrchr( path.p, '/' ), *from = slash ? slash + 1 : path.p, *dot = strrchr( from, '.' );
    return str_copy( ui_arena(), from, dot ? (int)( dot - from ) : (int)strlen( from ) );
}
// The first save asks where. Whatever would leave a file that can't be used is refused before
// anything is written, and the work stays as it was.
static void sim_renamed( Str from, Str to, WorkFile *model );
// The nodes that `text`, to be saved at `path`, has blocks of and that have no file yet. They are
// written first, or the file would name something that is not there.
static bool save_needed( const char *path, Str text )
{
    App *a = &g_app;
    Array<WorkText> have = {};
    Array<WorkFile *> fresh = {};
    Array<Str> missing = {};
    push( ui_arena(), &have, WorkText{ str( path ), text } );
    for ( WorkFile *f = g_files; f; f = f->next )
    {
        if ( os_same_path( f->path.p, path ) ) continue;
        if ( f->unwritten && f->path.n > 3 && !strcmp( f->path.p + f->path.n - 3, ".se" ) ) push( ui_arena(), &fresh, f );
        else push( ui_arena(), &have, WorkText{ f->path, f->text } );
    }
    if ( !fresh.count ) return true;
    doc_missing( ui_arena(), path, a->stdlib, have, &missing );
    for ( int i = 0; i < fresh.count; ++i )
        for ( int k = 0; k < missing.count; ++k )
            if ( str_eq( stem_of( fresh[i]->path ), missing[k] ) && !save( fresh[i] ) ) return false;
    return true;
}
static bool save_first( WorkFile *f )
{
    App *a = &g_app;
    char picked[1024], path[1024], old[1024];
    const Str was = stem_of( f->path );
    const Str was_node = str_fmt( ui_arena(), "untitled.%s", was.p );
    if ( !os_save_dialog( f->beside.p, was.p, picked, sizeof picked ) ) return dialog_refused();
    os_full_path( picked, path, sizeof path );
    const Str name = stem_of( str( path ) );
    auto refuse = [&]( Str why ) { snprintf( a->notice, sizeof a->notice, "%s Not saved.", why.p ); return false; };
    const size_t n = strlen( path );
    if ( !edit::is_name( name.p ) || n < 3 || strcmp( path + n - 3, ".se" ) )
        return refuse( str_fmt( ui_arena(), "The file is named after the node, so \"%s\" won't do: letters, digits and _ only, then .se.", strrchr( path, '/' ) ? strrchr( path, '/' ) + 1 : path ) );
    if ( WorkFile *other = file_named( path ); other && other != f ) return refuse( str_fmt( ui_arena(), "%s.se is open here already. Pick another name.", name.p ) );
    const size_t lib = strlen( a->stdlib );
    char head[1024];
    snprintf( head, sizeof head, "%s", path );
    if ( lib && n > lib && path[lib] == '/' ) { head[lib] = 0; if ( os_same_path( head, a->stdlib ) ) return refuse( str( "The standard library is read-only. Pick another folder." ) ); }
    if ( in_frozen_copy( path ) ) return refuse( str( "The frozen copies are read-only. Pick another folder." ) );

    // Its project: the folder its stand-in package is in.
    char root[1024];
    snprintf( root, sizeof root, "%s", f->path.p );
    for ( int i = 0; i < 2; ++i ) if ( char *slash = strrchr( root, '/' ) ) *slash = 0;
    const Str package = package_for( ui_arena(), path, root );
    if ( !package.n ) return refuse( str( "The folder names the package, so it needs a name with letters, digits and _ only. Pick another folder." ) );

    Str text;
    if ( !edit_title( ui_arena(), f->text, was, name, package, &text ) ) return refuse( str_fmt( ui_arena(), "It could not be renamed to %s.", name.p ) );
    Array<WorkText> before = {}, after = {};
    for ( const WorkFile *w = g_files; w; w = w->next )
    {
        push( ui_arena(), &before, WorkText{ w->path, w->text, w->unwritten } );
        push( ui_arena(), &after, w == f ? WorkText{ str( path ), text } : WorkText{ w->path, w->text, w->unwritten } );
    }
    Array<Str> had = {}, has = {};
    doc_missing( ui_arena(), f->path.p, a->stdlib, before, &had );
    if ( !doc_missing( ui_arena(), path, a->stdlib, after, &has ) ) return refuse( str_fmt( ui_arena(), "%s.%s can't be found from that folder. Pick another.", package.p, name.p ) );
    for ( int i = 0; i < has.count; ++i )
    {
        bool known = false;
        for ( int k = 0; k < had.count; ++k ) known |= str_eq( had[k], has[i] );
        if ( !known ) return refuse( str_fmt( ui_arena(), "%s is not found from there. Pick a folder inside %s.", has[i].p, root ) );
    }
    if ( doc_in_itself( path, a->stdlib, after ) ) return refuse( str_fmt( ui_arena(), "It has %s inside it, so it can't be %s.", name.p, name.p ) );

    if ( !save_needed( path, text ) ) return false;
    snprintf( old, sizeof old, "%s", f->path.p );
    if ( !file_settle_name( f, path, was, name, package ) ) return refuse( str_fmt( ui_arena(), "Couldn't write %s. The folder may be read-only.", path ) );
    app_log( 0, "saved %s", path );
    for ( int i = 0; i < a->back_count; ++i ) if ( os_same_path( a->back[i].path, old ) ) snprintf( a->back[i].path, sizeof a->back[i].path, "%s", path );
    // The drawing is of the same thing, so what is selected and in view stays.
    if ( a->doc && str_eq( a->doc->path, str( old ) ) )
    {
        a->doc->path = f->path;
        a->doc->name = str_copy( &f->arena, name.p, name.n );
        a->doc->untitled = false;
    }
    if ( os_same_path( a->path, old ) ) copy_text( a->path, path );
    sim_renamed( was_node, str_fmt( ui_arena(), "%s.%s", package.p, name.p ), f );
    doc_request( a->path );                 // the list of nodes has one more, whichever is open
    return true;
}
static bool is_sim( const WorkFile *f ) { return is_sim_path( f->path.p ); }
static bool save_sim_first( WorkFile *f );
static bool save( WorkFile *f )
{
    App *a = &g_app;
    if ( f->untitled ) return is_sim( f ) ? save_sim_first( f ) : save_first( f );
    if ( !is_sim( f ) && !save_needed( f->path.p, f->text ) ) return false;
    SaveResult r = file_save( f );
    if ( r == SAVE_OK ) app_log( 0, "saved %s", f->path.p );
    if ( r == SAVE_FAILED ) snprintf( a->notice, sizeof a->notice, "Couldn't save %s. It may be read-only, or open in another program. Your changes are still here.", f->path.p );
    if ( r == SAVE_CONFLICT && !is_open( f ) ) doc_open( f->path.p, true );      // where the question is asked
    return r == SAVE_OK;
}
// The model, and what has changed in its simulation. One that was only made to run is not asked about.
static void save_all()
{
    App *a = &g_app;
    if ( a->file && ( a->file->untitled || file_dirty( a->file ) ) && !save( a->file ) ) return;
    bool stop = false;
    each_open( [&]( WorkFile *f ) { stop = stop || ( f != a->file && file_dirty( f ) && !save( f ) ); } );
}
static bool any_dirty() { bool any = false; each_open( [&]( const WorkFile *f ) { any |= file_dirty( f ); } ); return any; }
static int unsaved()
{
    int n = 0;
    for ( const WorkFile *f = g_files; f; f = f->next ) n += file_dirty( f );
    return n;
}
static void close_program()
{
    if ( unsaved() ) g_app.closing = true;
    else g_app.quit = true;
}
static void title_update()
{
    App *a = &g_app;
    static char shown[600];
    char title[600];
    snprintf( title, sizeof title, "%s%s%sComposer", any_dirty() ? "*" : "", a->doc ? a->doc->name.p : "", a->doc ? " - " : "" );
    if ( !strcmp( title, shown ) ) return;
    memcpy( shown, title, sizeof shown );
    os_window_title( title );
}
static void sim_watch();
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
    if ( canvas_busy() ) return;
    if ( a->path[0] && !a->file && os_file_stamp( a->path ) ) doc_request( a->path );       // it has appeared
    for ( WorkFile *f = g_files; f; f = f->next )
        if ( Str was = f->text; file_check( f ) && f == a->file && !str_eq( was, f->text ) ) doc_request( a->path );
    // The folders its nodes come from, or which they are.
    if ( const char *slash = a->doc && !a->loading ? strrchr( a->doc->path.p, '/' ) : nullptr )
        if ( roots_near( std::string( a->doc->path.p, slash ) ).stamp != a->doc->roots_stamp ) { g_sim.checked = 0; doc_request( a->path ); }
    sim_watch();
}

// ─── Panels ──────────────────────────────────────────────────────────────────

// ─── New blocks and names ────────────────────────────────────────────────────

static bool can_add() { return can_edit() && g_app.doc->composite; }
static bool can_shape() { return can_edit() && has_edge( g_app.doc ); }       // it has inputs, outputs and settings to change
static NewBlock block_of( const CatalogEntry& e )
{
    NewBlock b = {};
    snprintf( b.package, sizeof b.package, "%s", e.package.p ? e.package.p : "" );
    snprintf( b.type, sizeof b.type, "%s", e.name.p );
    b.pkg = e.pkg;
    return b;
}
static void ask_add( const NewBlock& type, V2 world )
{
    App *a = &g_app;
    a->add = type;
    a->add_at = ghost_spot( world );
    a->add_group = group_at( a->doc, world );
    a->add_due = true;
}
// The one from the list follows the mouse, and stays where the button comes up over the drawing.
static void follow_held( bool released )
{
    App *a = &g_app;
    Canvas *c = &g_canvas;
    c->ghost = {};
    if ( !g_ui.active ) a->holding = a->held_spent = false;
    if ( !a->holding ) return;
    g_ui.cursor = CURSOR_MOVE;
    if ( rect_has( c->view, g_ui.mouse ) && can_add() )
    {
        V2 world = to_world( g_ui.mouse );
        if ( released ) ask_add( a->held, world );
        else
        {
            c->ghost     = str( a->held.type );
            c->ghost_pkg = a->held.pkg;
            c->ghost_at  = ghost_spot( world );
            c->hot_group = group_at( a->doc, world );       // the one it would be part of
        }
    }
    if ( released ) a->holding = false;
}

static void open_find()
{
    App *a = &g_app;
    a->finding = true;
    a->find[0] = 0;
    a->find_pick = 0;
    a->find_at = rect_has( g_canvas.view, g_ui.mouse ) ? g_ui.mouse : rect_mid( g_canvas.view );
    a->find_world = to_world( a->find_at );
    g_ui.focus = ui_key( "find block" );
    g_ui.caret = 0;
    g_ui.all = false;
}
// The nodes whose name begins with what was typed, then those with it further in, then packages.
// What a new leaf would be called, going by what was typed. Empty when that is no name, or there is
// a node of that name to be had. A type begins with a capital, or its blocks could not have its name.
static Str leaf_wanted( const Doc *d, const char *typed )
{
    if ( !isalpha( (unsigned char)typed[0] ) || !edit::is_name( typed ) ) return {};
    const Str name = str_fmt( ui_arena(), "%c%s", toupper( (unsigned char)typed[0] ), typed + 1 );
    for ( int i = 0; i < d->catalog.count; ++i ) if ( d->catalog[i].name.n == name.n && str_has_nocase( d->catalog[i].name, name ) ) return {};
    return name.n == d->name.n && str_has_nocase( d->name, name ) ? Str{} : name;
}
static const int FIND_MOST = 9;
static int find_nodes( const Doc *d, Str typed, int *out )
{
    int n = 0;
    for ( int pass = 0; pass < 3; ++pass )
        for ( int i = 0; i < d->catalog.count; ++i )
        {
            const CatalogEntry& e = d->catalog[i];
            if ( str_eq( e.path, d->path ) ) continue;
            bool in = str_has_nocase( e.name, typed ), first = in && typed.n <= e.name.n && str_has_nocase( { e.name.p, typed.n }, typed );
            if ( ( first ? 0 : in ? 1 : str_has_nocase( e.package, typed ) ? 2 : 3 ) != pass ) continue;
            if ( n < FIND_MOST ) out[n] = i;
            ++n;
        }
    return n;
}
// Space: type part of a name, and Enter puts the block where the mouse was. Below what is found, a
// new leaf of that name.
static void find_popup( Box *canvas )
{
    App *a = &g_app;
    if ( !a->finding ) return;
    const Doc *d = a->doc;
    if ( !can_add() ) { a->finding = false; return; }
    int found[FIND_MOST], n = find_nodes( d, str( a->find ), found ), shown = min_of( n, FIND_MOST );
    Str fresh = leaf_wanted( d, a->find );
    int rows = shown + ( fresh.n > 0 );
    a->find_pick = clamp_of( a->find_pick, 0, max_of( rows - 1, 0 ) );
    int take = -1;                          // which row
    for ( int i = 0; i < os_event_count(); ++i )
    {
        OS_Event *e = os_event( i );
        if ( e->kind != EV_KEY ) continue;
        if ( e->key == KEY_DOWN && rows ) a->find_pick = ( a->find_pick + 1 ) % rows;
        if ( e->key == KEY_UP && rows )   a->find_pick = ( a->find_pick + rows - 1 ) % rows;
        if ( e->key == KEY_ENTER && rows ) take = a->find_pick;
        if ( e->key == KEY_ESC ) { a->finding = false; g_ui.focus = 0; return; }
    }
    const float row = S( T().row_height ), w = S( 330 ), h = S( 7 ) * 2 + row + S( 6 ) + ( FIND_MOST + 2 ) * row + S( 38 );
    ui_push( canvas );
    Box *box = ui_box( BOX_FLOAT | BOX_SHADOW | BOX_COLUMN | BOX_CLICK, px( w ), sum_size(), ui_key( "find" ) );
    box->fill = T().tooltip_bg;
    box->border = T().panel_line;
    box->radius = S( T().ui_radius );
    box->pad = S( 7 );
    const Rect v = g_canvas.view;
    box->at = { floorf( clamp_of( a->find_at.x, v.x0 + 4, max_of( v.x0 + 4, v.x1 - w - 4 ) ) ), floorf( clamp_of( a->find_at.y, v.y0 + 4, max_of( v.y0 + 4, v.y1 - h - 4 ) ) ) };
    ui_push( box );
    if ( ui_field( "find block", a->find, sizeof a->find, "Add a block: part of its name" ) )
    {
        a->find_pick = 0;
        n = find_nodes( d, str( a->find ), found );
        shown = min_of( n, FIND_MOST );
        fresh = leaf_wanted( d, a->find );
        rows = shown + ( fresh.n > 0 );
        take = -1;
    }
    ui_gap( S( 6 ) );
    for ( int k = 0; k < shown; ++k )
    {
        const CatalogEntry& e = d->catalog[found[k]];
        Box *r = ui_box( BOX_CLICK | BOX_HOT, fill(), px( row ), ui_key( e.path.p, 78 ) );
        r->radius = S( T().ui_radius );
        if ( k == a->find_pick ) r->fill = color_fade( T().accent, 0.22f );
        if ( ui_signal( r ).pressed ) take = k;
        ui_push( r );
        ui_space( S( 6 ) );
        Box *mark = ui_box( 0, px( S( 9 ) ), px( S( 9 ) ) );
        mark->radius = S( 2 );
        ( e.composite ? mark->fill : mark->border ) = pkg_color( e.pkg );
        ui_space( S( 7 ) );
        ui_label( e.name, T().text );
        ui_fill();
        ui_label( e.package, T().text_muted, S( 6 ) )->font_size = S( T().small_size );
        ui_pop();
    }
    if ( n != shown || !rows ) ui_label( n ? str_fmt( ui_arena(), "and %d more", n - shown ) : str( "Nothing matches." ), T().text_muted, S( 6 ) )->font_size = S( T().small_size );
    if ( fresh.n )
    {
        Box *r = ui_box( BOX_CLICK | BOX_HOT, fill(), px( row ), ui_key( "new leaf row" ) );
        r->radius = S( T().ui_radius );
        if ( a->find_pick == shown ) r->fill = color_fade( T().accent, 0.22f );
        if ( ui_signal( r ).pressed ) take = shown;
        ui_push( r );
        ui_space( S( 6 ) );
        Box *plus = ui_label( str( "+" ), T().accent );
        plus->size[0] = px( S( 16 ) );
        ui_label( str_fmt( ui_arena(), "New leaf %s", fresh.p ), T().text );
        ui_fill();
        if ( !d->untitled ) ui_label( d->package, T().text_muted, S( 6 ) )->font_size = S( T().small_size );
        ui_pop();
    }
    if ( fresh.n && a->find_pick == shown )
    {
        ui_gap( S( 4 ) );
        const Str says = d->untitled ? str_fmt( ui_arena(), "This composite is saved first, so that %s.se has a folder to go in.", fresh.p ) : str_fmt( ui_arena(), "An empty node with code of its own. %s.se is written beside this file when you save.", fresh.p );
        ui_prose( says, w - 2 * box->pad, note_color(), S( T().small_size ) );
    }
    if ( a->find_pick < shown && d->catalog[found[a->find_pick]].brief.n )
    {
        ui_gap( S( 4 ) );
        ui_prose( d->catalog[found[a->find_pick]].brief, w - 2 * box->pad, note_color(), S( T().small_size ) );
    }
    ui_pop();
    ui_pop();
    if ( take >= 0 && take < shown ) ask_add( block_of( d->catalog[found[take]] ), a->find_world );
    if ( take >= shown && fresh.n )
    {
        NewBlock b = {};
        snprintf( b.package, sizeof b.package, "%s", d->package.p ? d->package.p : "" );
        snprintf( b.type, sizeof b.type, "%s", fresh.p );
        b.fresh = true;
        ask_add( b, a->find_world );
    }
    if ( take >= 0 || ( g_ui.focus != ui_key( "find block" ) && g_ui.active != box->key ) ) { a->finding = false; g_ui.focus = 0; }
}

static bool name_taken()
{
    const App *a = &g_app;
    return a->name_group[0] ? title_taken() : strcmp( a->name, a->name_of ) && name_in_use( a->name, a->name_kind );
}
static bool name_wrong() { const App *a = &g_app; return !( a->name_group[0] ? edit::is_title( a->name ) : edit::is_name( a->name ) ); }
static const char *NAME_BAD = "Letters, digits and _ only, and not a word of the language.", *NAME_TAKEN = "Something else here has this name.";
// Where a box that floats over the drawing is: on the screen, whole.
static V2 float_at( float x, float y, float w, float h )
{
    const Rect v = g_canvas.view;
    return { floorf( clamp_of( x, v.x0 + 4, max_of( v.x0 + 4, v.x1 - w - 4 ) ) ), floorf( clamp_of( y, v.y0 + 4, max_of( v.y0 + 4, v.y1 - h - 4 ) ) ) };
}
static const char *state_unfit( const NewMember& m )
{
    if ( m.value[0] ) return "It can't be added like this: its name, its type or what it starts at is not one the language takes.";
    if ( str_eq( m.state, str( "continuous" ) ) ) return "A continuous state is a plain number. Its unit looks like m/s, or - for none.";
    if ( str_eq( m.state, str( "finite" ) ) )     return "A finite state has only so many values. Its type is int, bool or a finite type.";
    return "It can't be added like this: its name or its type is not one the language takes.";
}
// The box that the + of a list opens: a name, a type, and for a setting a default. Tab goes from
// one to the next, Enter adds it, and Esc or a click elsewhere does not.
static void member_popup( Box *canvas )
{
    App *a = &g_app;
    if ( !a->adding ) return;
    if ( !can_shape() ) { a->adding = false; return; }
    NewMember *m = &a->fresh;
    const bool state = m->kind == ITEM_STATE, setting = m->kind == ITEM_SETTING || state;
    const char *ids[] = { "member name", "member type", "member value" };
    char *bufs[] = { m->name, m->type, m->value };
    const int count = setting ? 3 : 2;
    g_ui.tip_hold = true;
    g_ui.tip_held_at = g_ui.mouse;
    auto go = [&]( int k ) { g_ui.focus = ui_key( ids[k] ); g_ui.caret = (int)strlen( bufs[k] ); g_ui.all = bufs[k][0] != 0; };
    if ( a->add_field ) { go( a->add_field - 1 ); a->add_field = 0; }
    int now = -1;
    for ( int k = 0; k < count; ++k ) if ( g_ui.focus == ui_key( ids[k] ) ) now = k;
    bool done = false;
    for ( int i = 0; i < os_event_count(); ++i )
    {
        OS_Event *e = os_event( i );
        if ( e->kind != EV_KEY ) continue;
        if ( e->key == KEY_ESC ) { a->adding = false; g_ui.focus = 0; return; }
        if ( e->key == KEY_TAB ) { now = ( now + ( e->mods & MOD_SHIFT ? count - 1 : 1 ) ) % count; go( now ); }
        if ( e->key == KEY_ENTER ) done = true;
    }
    const float w = S( 360 );
    const u64 key = ui_key( "add member" );
    // A press outside of it. Its own rectangle is the one on the screen.
    for ( int i = 0; g_ui.pressed && i < g_ui.hits.count; ++i ) if ( g_ui.hits[i].key == key && !rect_has( g_ui.hits[i].rect, g_ui.press_at ) ) { a->adding = false; return; }
    const Rect by = edge_heading( a->doc, m->kind ).plus;
    ui_push( canvas );
    Box *box = ui_box( BOX_FLOAT | BOX_SHADOW | BOX_COLUMN | BOX_CLICK, px( w ), sum_size(), key );
    box->fill = T().tooltip_bg;
    box->border = T().panel_line;
    box->radius = S( T().ui_radius );
    box->pad = S( 10 );
    box->at = float_at( m->kind == ITEM_OUTPUT ? by.x0 - w - S( 8 ) : by.x1 + S( 8 ), by.y0 - S( 8 ), w, S( state ? 240.f : 210.f ) );
    ui_push( box );
    Box *head = ui_label( str_fmt( ui_arena(), "New %s%s%s", kind_word( m->kind ), m->far_end[0] ? ", wired to " : "", m->far_end ), T().text );
    head->font = FONT_BOLD;
    ui_gap( S( 6 ) );
    if ( state )
    {
        ui_push( ui_box( 0, fill(), sum_size(), ui_key( "new kind" ) ) );
        Box *l = ui_label( str( "Kind" ), T().text_muted );
        l->size[0] = px( S( 86 ) );
        l->font_size = S( T().small_size );
        if ( const char *to = state_kinds( m->state ) ) { m->state = str( to ); a->add_bad = false; go( m->name[0] ? 1 : 0 ); }
        ui_pop();
        ui_gap( S( 4 ) );
    }
    const char *labels[] = { "Name", "Unit or type", state ? "Starts at" : "Default" }, *hints[] = { "", state ? STATE_TYPE_HINT : "like m/s^2, - for no unit, math.Vec3(m)", state ? "0" : "none: set where it is used" };
    for ( int k = 0; k < count; ++k )
    {
        ui_push( ui_box( 0, fill(), sum_size() ) );
        Box *l = ui_label( str( labels[k] ), T().text_muted );
        l->size[0] = px( S( 86 ) );
        l->font_size = S( T().small_size );
        if ( ui_field( ids[k], bufs[k], k ? 256 : 128, hints[k] ) ) a->add_bad = false;
        ui_pop();
        ui_gap( S( 4 ) );
    }
    const bool taken = name_in_use( m->name, m->kind ), wrong = !edit::is_name( m->name );
    const char *say = taken ? NAME_TAKEN : wrong && m->name[0] ? NAME_BAD : a->add_bad ? state ? state_unfit( *m ) : setting && m->value[0] ? "It can't be added like this: its name, its type or its default is not one the language takes." : "It can't be added like this: its name or its type is not one the language takes." : nullptr;
    if ( say ) ui_prose( str( say ), w - 2 * box->pad, T().warn );
    ui_push( ui_box( 0, fill(), sum_size() ) );
    Box *keys = ui_label( str( "Tab: next. Enter: add. Esc: cancel" ), T().text_muted );
    keys->font_size = S( T().small_size );
    ui_fill();
    const bool ready = !taken && !wrong && m->type[0];
    if ( ui_button( "Add", nullptr, ready, ready ) ) done = true;
    ui_pop();
    ui_pop();
    ui_pop();
    if ( !done ) return;
    if ( taken || wrong ) { go( 0 ); return; }
    if ( !m->type[0] ) { go( 1 ); return; }
    if ( a->loading ) return;
    if ( !write_member( *m, -1, false ) ) { a->add_bad = true; return; }
    a->adding = false;
    g_ui.focus = 0;
}
// Over the head of the block, the name on the edge, or the title of the group. Enter or a click elsewhere keeps what was typed, Esc does not.
static void name_field( Box *canvas )
{
    App *a = &g_app;
    if ( !a->naming ) return;
    g_ui.tip_hold = true;                           // a card would cover what is being named
    g_ui.tip_held_at = g_ui.mouse;
    const int group = a->name_group[0] ? group_by_key( a->doc, a->name_group ) : -1;
    int item = 0;
    while ( group < 0 && item < a->doc->items.count && ( a->name_group[0] || a->doc->items[item].kind != a->name_kind || strcmp( a->doc->items[item].name.p, a->name_of ) ) ) ++item;
    const u64 key = ui_key( "block name" );
    if ( ( group < 0 && item == a->doc->items.count ) || !can_edit() ) { a->naming = false; return; }
    bool done = false;
    for ( int i = 0; g_ui.focus == key && i < os_event_count(); ++i )
    {
        OS_Event *e = os_event( i );
        if ( e->kind != EV_KEY ) continue;
        if ( e->key == KEY_ESC ) { a->naming = false; g_ui.focus = 0; return; }
        if ( e->key == KEY_ENTER ) done = true;
    }
    Rect r = screen_rect( group >= 0 ? group_rect( a->doc->groups[group] ) : item_rect( a->doc->items[item] ) );
    const float wide = group >= 0 ? S( 240 ) : max_of( S( 170 ), a->name_kind == ITEM_BLOCK ? rect_w( r ) : 0 );
    if ( group >= 0 )                               // part of a large one may be out of sight
    {
        const float u = unit_px( g_canvas.cam.zoom ), h = S( T().row_height + 2 );
        const V2 at = float_at( r.x0 + u * 0.8f - S( 7 ), r.y0 + u * 0.95f - h * 0.5f, wide, h );      // over the title
        r.x0 = at.x;
        r.y0 = at.y;
    }
    else if ( a->name_kind == ITEM_STATE )
    {
        const float h = S( T().row_height + 2 ), u = unit_px( g_canvas.cam.zoom );
        const V2 at = float_at( r.x0 + u * ( 0.5f + layout::STATE_MARK ) - S( 7 ), ( r.y0 + r.y1 - h ) * 0.5f, wide, h );
        r.x0 = at.x;
        r.y0 = at.y;
    }
    else if ( a->name_kind != ITEM_BLOCK )               // where its name is, outside the edge
    {
        const float gap = edge_gap( unit_px( g_canvas.cam.zoom ) ), h = S( T().row_height + 2 );
        const V2 at = float_at( a->name_kind == ITEM_OUTPUT ? r.x0 + gap : r.x1 - gap - wide, ( r.y0 + r.y1 - h ) * 0.5f, wide, h );
        r.x0 = at.x;
        r.y0 = at.y;
    }
    ui_push( canvas );
    Box *box = ui_box( BOX_FLOAT | BOX_SHADOW | BOX_COLUMN, px( wide ), sum_size() );
    box->fill = T().tooltip_bg;
    box->radius = S( T().ui_radius );
    box->at = { r.x0, r.y0 };
    ui_push( box );
    ui_field( "block name", a->name, sizeof a->name, group >= 0 ? "Title" : "Name" );
    const bool taken = name_taken(), wrong = name_wrong();
    if ( taken || ( wrong && a->name[0] ) ) ui_label( str( group >= 0 ? taken ? "A group beside it has this title." : "A title needs a letter or so." : taken ? NAME_TAKEN : NAME_BAD ), T().warn, S( 7 ) )->font_size = S( T().small_size );
    ui_pop();
    ui_pop();
    const bool left = g_ui.focus != key;
    if ( !left && ( !done || taken || wrong ) ) return;
    a->naming = false;
    g_ui.focus = 0;
    a->name_due = !taken && !wrong;
    if ( !a->name_due && a->name[0] ) snprintf( a->notice, sizeof a->notice, "%s can't be called \"%s\", so it keeps its %s.", a->name_of, a->name, group >= 0 ? "title" : "name" );
}
// A value that was typed and left, once nothing is in the hand.
static void write_left_value()
{
    App *a = &g_app;
    if ( !a->give_due ) return;
    a->give_due = false;
    if ( !write_value() ) snprintf( a->notice, sizeof a->notice, "%s%s%s stays as it was. %s", a->give_block, a->give_units || !a->give_name[0] ? "" : ".", a->give_units ? "" : a->give_name, a->give_why );
}
static void begin_giving( End at )
{
    App *a = &g_app;
    write_left_value();             // from one straight to the next
    const Item& it = a->doc->items[at.item];
    a->give_units = at.port >= 0;
    a->give_input = false;
    const Str name = a->give_units ? Str{} : port_of( a->doc, at ).name;
    const Setting *s = a->give_units ? nullptr : setting_named( it.settings, name );
    if ( s && s->given && s->value.n >= (int)sizeof a->give ) { snprintf( a->notice, sizeof a->notice, "That value is too long to change here. It is on line %d.", it.line ); return; }
    snprintf( a->give_block, sizeof a->give_block, "%s", it.name.p );
    snprintf( a->give_name, sizeof a->give_name, "%s", name.n ? name.p : "" );
    snprintf( a->give, sizeof a->give, "%s", a->give_units ? units_now( it ).p : s && s->given ? value_bare( s->value ).p : "" );
    memcpy( a->give_was, a->give, sizeof a->give );
    a->giving = true;
    a->give_bad = false;
    g_ui.focus = ui_key( "block value" );
    g_ui.caret = (int)strlen( a->give );
    g_ui.all = a->give[0] != 0;
}
// The value that is wired to an input as it is, or nothing.
static Str value_on( const Doc *d, End in )
{
    for ( int w = 0; w < d->wires.count; ++w ) if ( goes_to( d->wires[w], in ) && d->items[d->wires[w].src].kind == ITEM_VALUE ) return value_bare( d->items[d->wires[w].src].name );
    return {};
}
// A number, or text, for an input: over the one it has, or in place of what is wired there.
static void begin_putting( End in )
{
    App *a = &g_app;
    write_left_value();
    const Item& it = a->doc->items[in.item];
    const Str now = value_on( a->doc, in );
    if ( now.n >= (int)sizeof a->give ) { snprintf( a->notice, sizeof a->notice, "That value is too long to change here." ); return; }
    snprintf( a->give_block, sizeof a->give_block, "%s", it.name.p );
    snprintf( a->give_name, sizeof a->give_name, "%s", it.kind == ITEM_BLOCK ? it.in[in.port].name.p : "" );
    snprintf( a->give, sizeof a->give, "%s", now.n ? now.p : "" );
    memcpy( a->give_was, a->give, sizeof a->give );
    a->giving = a->give_input = true;
    a->give_units = a->give_bad = false;
    g_ui.focus = ui_key( "block value" );
    g_ui.caret = (int)strlen( a->give );
    g_ui.all = a->give[0] != 0;
}
// The next input of the block that has nothing wired to it, or -1.
static int next_open( const Item& it, int port, int step )
{
    for ( int n = 1; n < it.in.count; ++n )
        if ( const int k = ( port + n * step + n * it.in.count ) % it.in.count; !it.in[k].wires ) return k;
    return -1;
}
static void input_field( Box *canvas )
{
    App *a = &g_app;
    const Doc *d = a->doc;
    const u64 key = ui_key( "block value" );
    const ItemKind kind = a->give_name[0] ? ITEM_BLOCK : ITEM_OUTPUT;
    int item = 0, port = 0;
    while ( item < d->items.count && ( d->items[item].kind != kind || strcmp( d->items[item].name.p, a->give_block ) ) ) ++item;
    const int ports = item < d->items.count ? d->items[item].in.count : 0;
    while ( a->give_name[0] && port < ports && strcmp( d->items[item].in[port].name.p, a->give_name ) ) ++port;
    if ( port >= ports || !can_edit() ) { a->giving = false; return; }
    const Item& it = d->items[item];
    bool done = false;
    int step = 0;
    for ( int i = 0; g_ui.focus == key && i < os_event_count(); ++i )
    {
        OS_Event *e = os_event( i );
        if ( e->kind != EV_KEY ) continue;
        if ( e->key == KEY_ESC ) { a->giving = false; g_ui.focus = 0; return; }
        if ( e->key == KEY_ENTER ) done = true;
        if ( e->key == KEY_TAB ) { done = true; step = e->mods & MOD_SHIFT ? -1 : 1; }
    }
    // Left of the port, where the value is going to be.
    const Port& p = it.in[port];
    const V2 at = to_screen( end_at( d, { item, port, false } ) );
    const float wide = S( 190 ), h = S( T().row_height + 2 );
    ui_push( canvas );
    Box *box = ui_box( BOX_FLOAT | BOX_SHADOW | BOX_COLUMN, px( wide ), sum_size() );
    box->fill = T().tooltip_bg;
    box->radius = S( T().ui_radius );
    box->at = float_at( at.x - S( 12 ) - wide, at.y - h * 0.5f, wide, h + S( 24 ) );
    ui_push( box );
    if ( ui_field( "block value", a->give, sizeof a->give, "a number" ) ) a->give_bad = false;
    const int next = next_open( it, port, step ? step : 1 );
    if ( a->give_bad ) ui_prose( str( a->give_why ), wide - S( 8 ), T().warn );
    else ui_label( str_fmt( ui_arena(), "%s  %s%s", it.kind == ITEM_BLOCK ? p.name.p : it.name.p, untoned( member_text( {}, p.type, p.scalar ) ).p, next >= 0 ? "   Tab: next" : "" ), T().text_muted, S( 7 ) )->font_size = S( T().small_size );
    ui_pop();
    ui_pop();
    if ( g_ui.focus != key ) { a->giving = false; a->give_due = true; return; }
    if ( !done ) return;
    if ( !write_value() ) { a->give_bad = true; return; }
    a->giving = false;
    g_ui.focus = 0;
    if ( step && next >= 0 ) begin_putting( { item, next, false } );
}
// Over the value. Enter or a click elsewhere keeps what was typed, Tab does and goes to the next
// setting, Esc does not. Nothing at all is the default.
static void value_field( Box *canvas )
{
    App *a = &g_app;
    if ( !a->giving ) return;
    g_ui.tip_hold = true;
    g_ui.tip_held_at = g_ui.mouse;
    if ( a->give_input ) { input_field( canvas ); return; }
    const Doc *d = a->doc;
    const u64 key = ui_key( "block value" );
    int item = 0, slot = 0;
    while ( item < d->items.count && ( d->items[item].kind != ITEM_BLOCK || strcmp( d->items[item].name.p, a->give_block ) ) ) ++item;
    const int rows = item < d->items.count ? d->items[item].slots.count : 0;
    while ( !a->give_units && slot < rows && strcmp( d->items[item].slots[slot].name.p, a->give_name ) ) ++slot;
    if ( item == d->items.count || ( !a->give_units && slot == rows ) || !can_edit() ) { a->giving = false; return; }
    const Item& it = d->items[item];
    bool done = false;
    int next = 0;
    for ( int i = 0; g_ui.focus == key && i < os_event_count(); ++i )
    {
        OS_Event *e = os_event( i );
        if ( e->kind != EV_KEY ) continue;
        if ( e->key == KEY_ESC ) { a->giving = false; g_ui.focus = 0; return; }
        if ( e->key == KEY_ENTER ) done = true;
        if ( e->key == KEY_TAB ) { done = true; next = a->give_units ? rows : e->mods & MOD_SHIFT ? rows - 1 : 1; }
    }
    const Setting *s = a->give_units ? nullptr : setting_named( it.settings, str( a->give_name ) );
    const Rect r = a->give_units ? units_rect( it ) : value_rect( it, slot );
    const float wide = max_of( S( 190 ), rect_w( r ) ), h = S( T().row_height + 2 );
    ui_push( canvas );
    Box *box = ui_box( BOX_FLOAT | BOX_SHADOW | BOX_COLUMN, px( wide ), sum_size() );
    box->fill = T().tooltip_bg;
    box->radius = S( T().ui_radius );
    box->at = float_at( r.x0, ( r.y0 + r.y1 - h ) * 0.5f, wide, h + S( 24 ) );
    ui_push( box );
    const char *hint = a->give_units ? "like m/s^2, or - for none" : !s ? "" : s->required ? "needs a value" : str_fmt( ui_arena(), "default: %s", s->given ? "leave it empty" : value_bare( s->value ).p ).p;
    if ( ui_field( "block value", a->give, sizeof a->give, hint ) ) a->give_bad = false;
    if ( a->give_bad ) ui_prose( str( a->give_why ), wide - S( 8 ), T().warn );
    else if ( a->give_units ) ui_label( str_fmt( ui_arena(), "%s%s%s", it.unit_names.n > 2 ? "in this order: " : "the unit ", it.unit_names.p, rows ? "   Tab: first setting" : "" ), T().text_muted, S( 7 ) )->font_size = S( T().small_size );
    else if ( s )
    {
        Str unit = untoned( member_text( {}, s->type, s->scalar ) );
        ui_label( str_fmt( ui_arena(), "%s%s", unit.p, rows > 1 ? "   Tab: next" : "" ), T().text_muted, S( 7 ) )->font_size = S( T().small_size );
    }
    ui_pop();
    ui_pop();
    if ( g_ui.focus != key ) { a->giving = false; a->give_due = true; return; }
    if ( !done ) return;
    if ( !write_value() ) { a->give_bad = true; return; }
    a->giving = false;
    g_ui.focus = 0;
    if ( next ) begin_giving( { item, -1 - ( slot + next ) % rows, false } );
}
// What was asked for while something else was in the hand. In this order, since the first two go
// by the names of the blocks as they are.
static void write_what_waits()
{
    App *a = &g_app;
    if ( g_ui.active || canvas_busy() ) return;
    if ( !can_edit() ) { a->give_due = a->units_due = a->name_due = a->add_due = a->member_due = false; return; }
    if ( a->member_due ) { a->member_due = false; write_member_change(); }
    write_left_value();
    if ( a->units_due ) { a->units_due = false; if ( !write_units( a->units_of, a->units ) ) g_units.bad = true; }
    if ( a->name_due )  { a->name_due = false; write_name(); }
    if ( !a->add_due || a->loading ) return;
    // Its folder and package are the composite's. With the save done, it waits for the drawing.
    if ( a->add.fresh && a->file->untitled ) { a->add_due = save_first( a->file ); return; }
    a->add_due = false;
    if ( a->add.fresh ) write_leaf( a->add, a->add_at, a->add_group );
    else write_block( a->add, a->add_at, a->add_group );
}

#include "freeze.cpp"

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
    if ( d && d->roots_wrong.n )
    {
        column_scope( S( T().pad ) );
        ui_prose( d->roots_wrong, S( a->side_size[a->panels[PANEL_BROWSER].side] ) - S( T().pad * 4 ), T().warn );
        ui_pop();
    }
    Str last = {};
    int shown = 0;
    bool library = true;                    // shown as well when there is nothing else
    for ( int i = 0; d && i < d->catalog.count; ++i ) library = library && d->catalog[i].library;
    const bool only_library = library;
    library = library || a->show_library;
    for ( int i = 0; d && i < d->catalog.count; ++i )
    {
        const CatalogEntry& e = d->catalog[i];
        if ( e.library && !library && !a->filter[0] && !str_eq( e.package, d->package ) ) continue;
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
        if ( a->peek_path[0] && str_eq( e.path, str( a->peek_path ) ) ) row->border = T().select;
        Signal s = ui_signal( row );
        ui_push( row );
        ui_space( S( T().pad + 4 ) );
        Box *mark = ui_box( 0, px( S( 9 ) ), px( S( 9 ) ) );
        Color tint = pkg_color( e.pkg );
        mark->radius = S( 2 );
        if ( e.composite ) mark->fill = tint;       // filled: opens as a drawing
        else mark->border = tint;
        ui_space( S( 7 ) );
        const WorkFile *f = file_named( e.path.p );
        Box *name = ui_label( f && file_dirty( f ) ? str_fmt( ui_arena(), "%s *", e.name.p ) : e.name, e.composite ? T().text : color_mix( T().text, T().text_muted, 0.6f ) );
        name->size[0] = fill();
        ui_pop();
        if ( s.hover ) tip_line( TONE_PLAIN, e.brief );
        if ( s.hover && !open ) tip_line( TONE_QUIET, str( can_add() ? "Drag it onto the drawing to add one, double-click to open it" : "Double-click to open it" ) );
        if ( s.dragging && !open && !a->holding && !a->held_spent && can_add() ) { a->holding = true; a->held = block_of( e ); }
        if ( s.double_clicked && !open ) doc_open( e.path.p, true );
        else if ( s.clicked && !os_same_path( e.path.p, a->path ) ) begin_peek( e.path.p );
        else if ( s.clicked && open ) { canvas_clear_selection(); end_peek(); }     // the open one: Details is about it then
    }
    if ( !shown && !a->stdlib[0] && !a->filter[0] ) ui_prose( str( "The standard library was not found. It is the folder stdlib, beside the program or in a folder above it." ), S( a->side_size[a->panels[PANEL_BROWSER].side] ) - S( T().pad * 4 ), T().warn );
    else if ( !shown ) ui_label( str( d ? "Nothing matches." : "Open a .se file, or press New, to begin." ), T().text_muted, S( T().pad * 2 ) );
    ui_gap( S( 10 ) );
    ui_pop();
    column_scope( S( T().pad ) );
    // With only the library to show there is nothing to hide.
    if ( !only_library && ui_button( a->show_library ? "Hide library" : "Show library", "The standard library's nodes", a->show_library ) ) { a->show_library = !a->show_library; state_save(); }
    freeze_row();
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

// The author's editor opens the file, so what is here has to be in it. From then on each save there shows here.
static void edit_source( WorkFile *f )
{
    if ( !f || g_app.loading ) return;
    if ( ( f->untitled || file_dirty( f ) ) && !save( f ) ) return;
    os_open_in_editor( f->path.p );
}
static bool has_changes( const char *path ) { const WorkFile *f = file_named( path ); return f && file_dirty( f ); }
static void details_of( float width )
{
    App *a = &g_app;
    if ( a->doc ) a->doc->unsaved = a->file && file_dirty( a->file );
    const bool listed = a->peek && a->peek_path[0] && g_canvas.sel_item < 0;
    DetailsAsk ask = details_panel( listed ? a->peek : a->doc, a->doc && can_shape(), listed, width );
    if ( ask.source ) edit_source( a->file );
    if ( ask.edit.n && has_changes( ask.edit.p ) ) edit_source( file_named( ask.edit.p ) );
    else if ( ask.edit.n ) os_open_in_editor( ask.edit.p );
    if ( ask.rename )  begin_naming( ask.rename - 1 );
    if ( ask.group )   group_selected();
    if ( ask.ungroup ) ungroup_selected();
    if ( ask.title )   begin_title( g_canvas.sel_group );
    if ( ask.typed )
    {
        snprintf( a->units_of, sizeof a->units_of, "%s", a->doc->items[g_canvas.sel_item].name.p );
        snprintf( a->units, sizeof a->units, "%s", ask.units.p );
        a->units_due = true;
    }
    if ( ask.state_kind.n )
    {
        a->member = { ITEM_STATE };
        copy_text( a->member.name, a->doc->items[g_canvas.sel_item].name.p );
        a->member.state = ask.state_kind;
        a->member_due = true;
    }
    if ( ( ask.typed_type && strcmp( g_type.text, g_type.was ) ) || ( ask.typed_value && strcmp( g_value.text, g_value.was ) ) )
    {
        const Item& it = a->doc->items[g_canvas.sel_item];
        a->member = { it.kind };
        snprintf( a->member.name, sizeof a->member.name, "%s", it.name.p );
        snprintf( a->member.type, sizeof a->member.type, "%s", ask.type.n ? ask.type.p : "" );
        snprintf( a->member.value, sizeof a->member.value, "%s", ask.value.n ? ask.value.p : "" );
        a->new_type = ask.typed_type && strcmp( g_type.text, g_type.was );
        a->new_value = !a->new_type;
        a->member_due = true;
    }
    if ( ask.open.n ) doc_open( ask.open.p, true );
}
#include "sim_panel.cpp"
#include "project.cpp"
#include "export.cpp"

typedef void PanelFn( float width );
static PanelFn *const PANEL_FN[PANEL_COUNT] = { browser_panel, details_of, log_panel, sim_panel };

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
        // The bottom is between the two sides.
        float across = g_ui.root->size[0].value;
        for ( Side s : { SIDE_LEFT, SIDE_RIGHT } ) if ( open_on( s ) ) across -= S( a->side_size[s] ) + S( 5 );
        float width = bottom ? floorf( ( across - ( count - 1 ) * S( 5 ) ) / count ) : size;
        PANEL_FN[i]( width );
        ui_pop();
    }
    ui_pop();
    if ( side == SIDE_LEFT ) splitter();
}

static void open_dialog()
{
    char path[1024];
    if ( os_open_dialog( path, sizeof path ) || dialog_refused() ) doc_open( path, true );
}
static void next_wires()  { g_canvas.wire_style = ( g_canvas.wire_style + 1 ) % WIRE_STYLES; state_save(); }
static void next_grid()   { g_canvas.grid_style = ( g_canvas.grid_style + 1 ) % GRID_STYLES; state_save(); }
static void next_theme()  { theme_load( strcmp( g_app.theme_name, "dark" ) ? "dark" : "light", true ); state_save(); }
static void switch_keys() { g_canvas.hints = !g_canvas.hints; state_save(); }
static void toolbar()
{
    App *a = &g_app;
    const Doc *d = a->doc;
    Box *bar = ui_box( 0, fill(), px( tool_height() + S( 14 ) ), ui_key( "toolbar" ) );
    bar->fill = T().panel_bg;
    ui_push( bar );
    ui_space( S( 6 ) );
    Tool make = { "New", ICON_NEW, "A composite, a leaf or a whole project", WORDS_FIRST };
    make.menu = MENU_NEW;
    tool_button( make );
    if ( tool_button( { "Open", ICON_OPEN, "Ctrl+O, or drop a .se file on the window", WORDS_FIRST } ) ) open_dialog();
    const bool mine = d && !d->library && a->file;
    const WorkFile *undo = mine ? history_file( true ) : nullptr, *redo = mine ? history_file( false ) : nullptr;
    if ( tool_button( { "Save", ICON_SAVE, mine && a->file->untitled ? "Ctrl+S: asks for its name and folder" : "Ctrl+S: whatever has changed, the simulation's files too", WORDS_FIRST, false, !( mine && ( a->file->untitled || any_dirty() ) ) } ) ) save_all();
    if ( tool_button( { "Export", ICON_EXPORT, "The model as a program, a DLL or a static library", WORDS_FIRST, false, !can_export() || g_project.open } ) ) export_begin();
    ui_space( S( 8 ) );
    if ( tool_button( { "Undo", ICON_UNDO, undo ? str_fmt( ui_arena(), "Ctrl+Z: undo %s", edit_name( undo->undo[undo->undo.count - 1] ) ).p : nullptr, WORDS_NONE, false, !undo } ) ) history( true );
    if ( tool_button( { "Redo", ICON_REDO, redo ? str_fmt( ui_arena(), "Ctrl+Shift+Z or Ctrl+Y: redo %s", edit_name( redo->redo[redo->redo.count - 1] ) ).p : nullptr, WORDS_NONE, false, !redo } ) ) history( false );
    ui_space( S( 10 ) );
    run_buttons();
    ui_space( S( 10 ) );
    if ( tool_button( { "Back", ICON_BACK, "Alt+Left or Backspace", WORDS_NONE, false, a->back_count == 0 } ) ) go_back();
    ui_space( S( 6 ) );
    if ( d )
    {
        if ( !d->untitled && d->package.n )
        {
            ui_label( str_fmt( ui_arena(), "%s /", d->package.p ), T().text_muted );
            ui_space( S( 5 ) );
        }
        ui_label( a->file && file_dirty( a->file ) ? str_fmt( ui_arena(), "%s *", d->name.p ) : d->name, T().text )->font = FONT_BOLD;
        ui_space( S( 12 ) );
        if ( d->library ) { small_label( str( d->frozen ? "frozen copy, read-only" : "library, read-only" ), T().text_muted ); ui_space( S( 12 ) ); }
        if ( d->unreadable ) { small_label( str( "The text doesn't parse yet; showing the last good drawing" ), T().warn ); ui_space( S( 12 ) ); }
    }
    // Room is kept for this whether it has something to say or not, or the words would come and go with it.
    Box *says = ui_box( 0, sum_size(), fill() );
    ui_push( says );
    run_says();
    ui_pop();
    const float kept = max_of( S( 110 ) - tools_width( says ), 0.f );
    ui_fill();
    if ( tool_button( { "Fit", ICON_FIT, "F: the whole drawing. With a selection, Z zooms to it", WORDS_FIRST } ) && d ) canvas_frame_rect( d->bounds, 1.5f, false, S( 60 ) );
    ui_space( S( 8 ) );
    const char *icons[PANEL_COUNT] = {};
    icons[PANEL_BROWSER] = ICON_NODES;
    icons[PANEL_DETAILS] = ICON_DETAILS;
    icons[PANEL_SIM]     = ICON_SIMULATE;
    icons[PANEL_LOG]     = ICON_LOG;
    for ( int i = 0; i < PANEL_COUNT; ++i )
    {
        Panel *p = &a->panels[i];
        if ( tool_button( { p->title, icons[i], p->tip, WORDS_LAST, p->open } ) ) { p->open = !p->open; state_save(); }
        ui_space( S( 2 ) );
    }
    ui_space( S( 6 ) );
    Tool more = { "More", ICON_MORE, "Wires, grid, theme, the list of keys", WORDS_NONE };
    more.menu = MENU_MORE;
    tool_button( more );
    ui_space( S( 6 ) );
    ui_pop();
    tools_fit( bar, g_ui.root->size[0].value - kept );
}
static void tool_menus()
{
    App *a = &g_app;
    if ( menu_begin( MENU_NEW, 230 ) )
    {
        if ( menu_row( "Composite", "Ctrl+N", "An empty drawing. It gets its name and folder when it is first saved" ) ) doc_new();
        if ( menu_row( "Leaf", "Ctrl+Shift+N", "A node with code of its own. Its ports, settings and states are made here, its code in your editor" ) ) doc_new( true );
        if ( menu_row( "Project", "", "A folder with a model, a simulation and the libraries it uses" ) ) project_begin();
        menu_end();
    }
    if ( menu_begin( MENU_MORE, 210 ) )
    {
        if ( menu_row( "Wires", WIRE_NAMES[g_canvas.wire_style], "W: rounded, curved, square", true ) ) next_wires();
        if ( menu_row( "Grid", GRID_NAMES[g_canvas.grid_style], "G: dots, lines, off", true ) ) next_grid();
        if ( menu_row( "Theme", a->theme_name, "T: dark or light. Edit themes/*.theme to change one; it reloads when saved", true ) ) next_theme();
        if ( menu_row( "Key list", g_canvas.hints ? "on" : "off", "H: what the mouse and the keys do, in the corner of the drawing", true ) ) switch_keys();
        if ( menu_row( "Reset layout", "", "Back to the automatic arrangement: takes the layout section out", false, !a->doc || !a->doc->has_layout || !can_edit() ) ) reset_layout();
        menu_end();
    }
}

// Something to decide, across the top of the drawing. One at a time.
static void question_bar()
{
    App *a = &g_app;
    WorkFile *conflict = nullptr;
    each_open( [&]( WorkFile *f ) { if ( f->conflict && !conflict ) conflict = f; } );
    if ( !a->closing && !a->notice[0] && !conflict && !g_freeze.ask ) return;
    Box *bar = ui_box( BOX_CLICK, fill(), px( S( T().row_height + 12 ) ), ui_key( "question" ) );
    bar->fill = color_mix( T().panel_bg, T().warn, 0.18f );
    ui_push( bar );
    ui_space( S( T().pad + 4 ) );
    if ( a->notice[0] )
    {
        ui_label( str( a->notice ), T().text );
        ui_fill();
        if ( ui_button( "OK" ) ) a->notice[0] = 0;
    }
    else if ( a->closing )
    {
        Str names = {};
        int n = 0;
        for ( const WorkFile *f = g_files; f; f = f->next )
        {
            if ( !file_dirty( f ) ) continue;
            const char *slash = strrchr( f->path.p, '/' );
            names = n++ ? str_fmt( ui_arena(), "%s, %s", names.p, slash ? slash + 1 : f->path.p ) : str( slash ? slash + 1 : f->path.p );
        }
        if ( !n ) a->quit = true;
        ui_label( str_fmt( ui_arena(), "Not saved yet: %s", n ? names.p : "" ), T().text );
        ui_fill();
        if ( ui_button( n > 1 ? "Save all and close" : "Save and close", nullptr, true ) )
        {
            bool all = true;
            for ( WorkFile *f = g_files; f && all; f = f->next ) all = !file_dirty( f ) || save( f );
            a->closing = false;
            a->quit = all;
        }
        if ( ui_button( "Close without saving" ) ) a->quit = true;
        if ( ui_button( "Cancel", "Esc" ) ) a->closing = false;
    }
    else if ( !conflict ) freeze_question();
    else
    {
        ui_label( conflict == a->file ? str( "This file changed on disk, and you have changes here that aren't saved." ) : str_fmt( ui_arena(), "%s changed on disk, and you have changes to it here that aren't saved.", strrchr( conflict->path.p, '/' ) + 1 ), T().text );
        ui_fill();
        if ( ui_button( "Keep mine", "Yours stay, and the next save replaces the file's. Undo goes to the file's version" ) ) { file_settle( conflict, true ); doc_request( a->path ); }
        if ( ui_button( "Use the file's", "Shows what is on disk. Undo comes back to yours" ) ) { file_settle( conflict, false ); doc_request( a->path ); }
    }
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
        int blocks = 0, open = 0, bad = 0, lacks = 0;
        for ( int i = 0; i < a->doc->items.count; ++i )
        {
            const Item& it = a->doc->items[i];
            blocks += it.kind == ITEM_BLOCK;
            for ( int s = 0; s < it.slots.count; ++s ) lacks += it.slots[s].lacks;
            for ( int p = 0; ( it.kind == ITEM_BLOCK || it.kind == ITEM_OUTPUT ) && a->doc->composite && p < it.in.count; ++p ) open += !it.in[p].wires;
        }
        for ( int w = 0; w < a->doc->wires.count; ++w ) bad += a->doc->wires[w].bad_units;
        if ( a->doc->leaf )
        {
            int states = 0, methods = 0, empty = 0;
            for ( int i = 0; i < a->doc->items.count; ++i )
            {
                const Item& it = a->doc->items[i];
                states += it.kind == ITEM_STATE;
                methods += it.kind == ITEM_METHOD;
                empty += it.kind == ITEM_METHOD && !it.code;
            }
            cell( str_fmt( ui_arena(), "%d state%s, %d method%s", states, states == 1 ? "" : "s", methods, methods == 1 ? "" : "s" ), T().text_muted );
            if ( empty ) { ui_space( S( 16 ) ); cell( str_fmt( ui_arena(), "%d method%s to write", empty, empty == 1 ? "" : "s" ), T().warn ); }
        }
        else cell( str_fmt( ui_arena(), "%d blocks, %d wires", blocks, a->doc->wires.count ), T().text_muted );
        if ( open ) { ui_space( S( 16 ) ); cell( str_fmt( ui_arena(), "%d input%s to connect", open, open == 1 ? "" : "s" ), T().warn ); }
        if ( lacks ) { ui_space( S( 16 ) ); cell( str_fmt( ui_arena(), "%d setting%s to give a value", lacks, lacks == 1 ? "" : "s" ), T().warn ); }
        if ( a->doc->units_due ) { ui_space( S( 16 ) ); cell( str_fmt( ui_arena(), "%d block%s", a->doc->units_due, a->doc->units_due == 1 ? " needs units" : "s need units" ), T().warn ); }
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
        if ( e->kind == EV_CLOSE ) close_program();
        if ( e->kind == EV_BACK ) go_back();
        if ( e->kind == EV_DROP_FILE ) doc_open( e->path, true );
        if ( e->kind == EV_TEXT && e->text == ' ' && !g_ui.focus && !g_project.open && !g_export.open && !( e->mods & MOD_CTRL ) && !canvas_busy() && !a->holding && a->doc && can_add() )
        {
            e->text = 0xffff;                       // not into the field that this opens
            open_find();
        }
        // With an input in the hand, a number goes there. The box it opens takes the key itself.
        if ( e->kind == EV_TEXT && !g_ui.focus && a->doc && can_edit() && !a->loading && ( ( e->text >= '0' && e->text <= '9' ) || e->text == '-' || e->text == '+' || e->text == '.' || e->text == '"' ) )
            if ( const End in = hand_input( a->doc ); in.item >= 0 ) { canvas_let_go(); begin_putting( in ); }
        if ( e->kind != EV_KEY ) continue;
        if ( e->key == KEY_ESC && g_tools.menu ) { g_tools.menu = MENU_NONE; continue; }
        if ( e->mods & MOD_CTRL )
        {
            if ( e->key == 'S' && a->giving && write_value() ) { a->giving = false; g_ui.focus = 0; }
            if ( e->key == 'S' && a->naming && !name_taken() && !name_wrong() ) { a->naming = false; g_ui.focus = 0; write_name(); }
            if ( e->key == 'N' && !canvas_busy() ) doc_new( e->mods & MOD_SHIFT );
            if ( e->key == 'O' ) open_dialog();
            if ( e->key == 'S' ) save_all();
            if ( e->key == 'R' && !canvas_busy() ) sim_run();
            if ( e->key == 'Z' ) history( !( e->mods & MOD_SHIFT ) );
            if ( e->key == 'Y' ) history( false );
            if ( e->key == 'G' && !g_ui.focus ) e->mods & MOD_SHIFT ? ungroup_selected() : group_selected();
            if ( e->key == 'F' ) { a->panels[PANEL_BROWSER].open = true; g_ui.focus = ui_key( "filter" ); g_ui.caret = 1000; }
            continue;
        }
        if ( g_ui.focus || g_project.open || g_export.open ) continue;
        switch ( e->key )
        {
            case 'F': if ( a->doc ) canvas_frame_rect( a->doc->bounds, 1.5f, false, S( 60 ) ); break;
            case 'Z': if ( a->doc && g_canvas.sel_item >= 0 ) canvas_show_item( a->doc, g_canvas.sel_item ); break;
            case 'W': next_wires(); break;
            case 'G': next_grid(); break;
            case 'H': switch_keys(); break;
            case 'T': next_theme(); break;
            case KEY_F2:
                if ( a->doc && can_add() && !canvas_busy() && g_canvas.sel_group >= 0 ) begin_title( g_canvas.sel_group );
                if ( a->doc && can_shape() && !canvas_busy() && g_canvas.sel_item >= 0 && a->doc->items[g_canvas.sel_item].kind != ITEM_VALUE && a->doc->items[g_canvas.sel_item].kind != ITEM_METHOD ) begin_naming( g_canvas.sel_item );
                break;
            case KEY_ESC:
                if ( a->holding ) { a->holding = false; a->held_spent = true; }
                else if ( canvas_busy() ) { bool moving = canvas_moving(); canvas_let_go(); if ( moving ) doc_request( a->path ); }
                else if ( a->closing ) a->closing = false;
                else if ( g_freeze.ask ) g_freeze.ask = FREEZE_ASK_NONE;
                else { canvas_clear_selection(); end_peek(); }
                break;
            case KEY_DELETE: delete_selected(); break;
            case KEY_BACKSPACE: go_back(); break;
            case KEY_F5: if ( a->path[0] ) { if ( a->file ) file_check( a->file, true ); doc_request( a->path ); } break;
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
    freeze_adopt();
    peek_update();
    sim_update();
    title_update();
    font_begin_frame();
    d_begin( w, h );
    bool released = ui_begin( w, h, os_window_scale(), dt );
    hotkeys();
    toolbar();
    ui_box( 0, fill(), px( S( 1 ) ) )->fill = T().panel_line;
    question_bar();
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
        g_canvas.stale = a->loading;
        auto [open, moved, wired, add, give, put] = canvas_input( a->doc, canvas, can_edit() );
        if ( ui_signal( canvas ).clicked && !g_ui.moved ) end_peek();
        if ( moved ) write_places();
        if ( wired.any ) write_wire( wired );
        if ( is_new( add ) ) begin_adding( new_kind( add ), "", "" );
        if ( give.item >= 0 ) put ? begin_putting( give ) : begin_giving( give );
        follow_held( released );
        find_popup( canvas );
        member_popup( canvas );
        name_field( canvas );
        value_field( canvas );
        write_what_waits();
        if ( open >= 0 && a->doc->leaf && a->doc->items[open].kind == ITEM_METHOD )
        {
            // A double click does not save by itself. The button in Details says that it does.
            if ( !a->file->untitled && !file_dirty( a->file ) ) edit_source( a->file );
            else snprintf( a->notice, sizeof a->notice, "Your editor would not have what you changed here. Save first, with Ctrl+S or with Save and edit source in Details." );
        }
        if ( open >= 0 && a->doc->items[open].path.n && a->doc->composite )
        {
            const char *name = a->doc->items[open].name.p;
            doc_open( a->doc->items[open].path.p, true, a->inside[0] == '?' ? "?" : a->inside[0] ? str_fmt( ui_arena(), "%s.%s", a->inside, name ).p : name );
        }
    }
    project_page( canvas );
    export_page( canvas );
    dock( SIDE_BOTTOM );
    ui_pop();
    dock( SIDE_RIGHT );
    ui_pop();
    ui_box( 0, fill(), px( S( 1 ) ) )->fill = T().panel_line;
    status_bar();
    tool_menus();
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
    // The program is in a folder of the build's, somewhere under the one with its fonts and themes.
    os_exe_dir( dir, sizeof dir );
    for ( char *p = dir; p; )
    {
        snprintf( path, sizeof path, "%s/fonts/DroidSans.ttf", dir );
        if ( os_file_stamp( path ) ) break;
        p = strrchr( dir, '/' );
        if ( p ) *p = 0;
    }
    snprintf( a->themes_dir, sizeof a->themes_dir, "%s/themes", dir );
    const char *names[FONT_COUNT] = { "DroidSans.ttf", "Roboto-Medium.ttf", "Cousine-Regular.ttf" };
    for ( int i = 0; i < FONT_COUNT; ++i )
    {
        snprintf( path, sizeof path, "%s/fonts/%s", dir, names[i] );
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
    a->panels[PANEL_SIM]     = { "Simulate", "Run the model, and see its curves", SIDE_BOTTOM, false };
    a->panels[PANEL_LOG]     = { "Log", "What the compiler said, and load times", SIDE_BOTTOM, false };
    a->side_size[SIDE_LEFT] = 230;
    a->side_size[SIDE_RIGHT] = 340;
    a->side_size[SIDE_BOTTOM] = 330;
    a->vsync = true;
    snprintf( a->theme_name, sizeof a->theme_name, "dark" );
    g_canvas.cam = g_canvas.to = { { 0, 0 }, 1 };
    canvas_reset();
    return true;
}
