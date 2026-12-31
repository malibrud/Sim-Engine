#pragma once
// The Simulate panel: what a simulation and the files it includes say, on the left, and the curves of the
// last run on the right. Part of app.cpp. The files are the master here too: whatever is typed goes
// into their text, and what is shown is read back from it.
#include "tools.cpp"

static const char *file_part( const char *path ) { const char *slash = strrchr( path, '/' ); return slash ? slash + 1 : path; }
static u64 text_stamp( const WorkFile *f ) { return f ? hash_bytes( &f->text.p, sizeof f->text.p, (u64)f->text.n + 7 ) : 1; }

// ─── Opening and making ──────────────────────────────────────────────────────

static void sim_forget_run()
{
    SimState *s = &g_sim;
    s->ran = s->run_due = false;
    run_until( INFINITY );
    s->from = s->to = 0;
    if ( g_run.busy && g_run.phase == RUN_RUNNING ) g_run.drop = g_run.stop = true;
    if ( s->data && s->data->done ) data_free( s->data );
    s->data = nullptr;              // one that is still being filled is let go of; there is at most one
    g_run.stale = false;
}
static void sim_close()
{
    SimState *s = &g_sim;
    sim_forget_run();
    s->file = nullptr;
    s->files = {};
    s->view = {};
    s->seen = s->checked = 0;
    s->editing = 0;
    s->sims_for[0] = 0;
    check_free( s->check );
    s->check = nullptr;
    sim_overlay();
}
// Reads the texts again when one has changed: the simulation's, or one that it includes.
static u64 sim_stamp()
{
    u64 now = text_stamp( g_sim.file );
    for ( int i = 1; i < g_sim.files.count; ++i ) now = now * 31 + text_stamp( g_sim.files[i] );
    return now;
}
static void sim_read()
{
    SimState *s = &g_sim;
    if ( !s->file || sim_stamp() == s->seen ) return;
    arena_reset( &s->view_arena );
    s->files = {};
    auto full = []( const char *path ) { char out[1100]; os_full_path( path, out, sizeof out ); return std::string( out ); };
    s->view = sim_view( &s->view_arena, s->file->path.p, s->file->text, [&]( const std::string& path, std::string& text )
    {
        const WorkFile *f = file_open( full( path.c_str() ).c_str() );
        if ( f ) text = edit::text_of( f->text );
        return f != nullptr;
    } );
    for ( int i = 0; i < s->view.files.count; ++i ) push( &s->view_arena, &s->files, i ? file_named( full( s->view.files[i].p ).c_str() ) : s->file );
    s->seen = sim_stamp();
    sim_overlay();
}
// The file that a line is in, and its name.
static WorkFile *sim_file( int i ) { return i < g_sim.files.count ? g_sim.files[i] : g_sim.file; }
static const char *sim_file_name( int i ) { return file_part( sim_file( i )->path.p ); }
static void show_sim_panel()
{
    App *a = &g_app;
    if ( a->panels[PANEL_SIM].open ) return;
    a->panels[PANEL_SIM].open = true;
    float *size = &a->side_size[a->panels[PANEL_SIM].side];
    *size = max_of( *size, a->panels[PANEL_SIM].side == SIDE_BOTTOM ? 330.f : 420.f );
    state_save();
}
static bool sim_use( WorkFile *f )
{
    sim_close();
    g_sim.file = f;
    sim_read();
    show_sim_panel();
    return true;
}
// Opens it in the panel, and what it runs in the drawing.
static bool sim_open( const char *path_in, bool remember )
{
    App *a = &g_app;
    char path[1024];
    os_full_path( path_in, path, sizeof path );
    WorkFile *f = file_open( path );
    if ( !f ) { snprintf( a->notice, sizeof a->notice, "Can't read %s.", path ); return false; }
    sim_use( f );
    a->notice[0] = 0;
    const Str root = g_sim.view.root.n ? sim_root_file( ui_arena(), path, g_sim.view.root, a->stdlib, open_texts( ui_arena() ) ) : Str{};
    if ( !root.n )
    {
        if ( g_sim.view.root.n ) snprintf( a->notice, sizeof a->notice, "%s runs %s, which is in no folder at or above it.", file_part( path ), g_sim.view.root.p );
        else if ( g_sim.view.ok && !g_sim.view.why.n ) snprintf( a->notice, sizeof a->notice, "%s names no model, so it can't run by itself. Other simulations include it.", file_part( path ) );
        else snprintf( a->notice, sizeof a->notice, "%s can't be read yet. %s", file_part( path ), g_sim.view.why.p );
        if ( !a->doc && !a->loading ) doc_start();
        return true;
    }
    if ( !os_same_path( root.p, a->path ) ) doc_open( root.p, remember, "" );
    a->inside[0] = 0;
    return true;
}
static Str doc_node( const Doc *d ) { return d->package.n ? str_fmt( ui_arena(), "%s.%s", d->package.p, d->name.p ) : d->name; }
// The simulations there are of the open node, looked up once for each.
static const Array<Str>& sims_here()
{
    SimState *s = &g_sim;
    const Doc *d = g_app.doc;
    if ( d && strcmp( s->sims_for, d->path.p ) )
    {
        snprintf( s->sims_for, sizeof s->sims_for, "%s", d->path.p );
        arena_reset( &s->sims_arena );
        s->sims = d->untitled || !d->root.n || d->library ? Array<Str>{} : sims_of( &s->sims_arena, d->root.p, doc_node( d ) );
    }
    return s->sims;
}
// One for the open composite: ten seconds at a millisecond a step, with its outputs recorded, or
// when it has none those of its blocks. It has no file until it is saved.
static void sim_new()
{
    App *a = &g_app;
    const Doc *d = a->doc;
    if ( !d || d->library || d->unreadable ) return;
    Str picks = {};
    int count = 0;
    auto pick = [&]( Str at, const Port& p )
    {
        if ( count >= 6 || str_has_nocase( p.type, str( "buffer" ) ) || str_has_nocase( p.type, str( "string" ) ) ) return;
        ++count;
        picks = str_fmt( ui_arena(), "%s        %s%s%s%s;\n", picks.n ? picks.p : "", at.n ? at.p : "", at.n ? "." : "", p.name.p, p.scalar ? "" : ".**" );
    };
    for ( int i = 0; i < d->items.count; ++i ) if ( d->items[i].kind == ITEM_OUTPUT && d->items[i].in.count ) { Port p = d->items[i].in[0]; p.name = d->items[i].name; pick( {}, p ); }
    if ( !count ) for ( int i = 0; i < d->items.count; ++i ) for ( int o = 0; d->items[i].kind == ITEM_BLOCK && o < d->items[i].out.count; ++o ) pick( d->items[i].name, d->items[i].out[o] );
    char dir[1024], path[1300], name[160];
    snprintf( dir, sizeof dir, "%s", d->path.p );
    if ( char *slash = strrchr( dir, '/' ) ) *slash = 0;
    snprintf( name, sizeof name, "%.140s", d->name.p );
    for ( int n = 2;; ++n )
    {
        snprintf( path, sizeof path, "%s/%s.se-sim", dir, name );
        if ( !os_file_stamp( path ) && !file_named( path ) ) break;
        snprintf( name, sizeof name, "%.140s%d", d->name.p, n );
    }
    const Str text = str_fmt( ui_arena(), "sim %s {\n    sim.root     = %s;\n    sim.step     = 1 (ms);\n    sim.solver   = rk4;\n    sim.duration = 10 (s);\n\n    record {\n%s    }\n}\n", name, doc_node( d ).p, picks.n ? picks.p : "" );
    sim_use( file_new( path, d->untitled && a->file ? a->file->beside.p : dir, text ) );
    a->inside[0] = 0;
}
// With no simulation open, opens the one there is of this composite, or a new one. False: there are more.
static bool sim_ready()
{
    App *a = &g_app;
    show_sim_panel();
    if ( !g_sim.file && a->doc )
    {
        const Array<Str>& sims = sims_here();
        if ( sims.count > 1 ) { snprintf( a->notice, sizeof a->notice, "%s has %d simulations. Pick one in the Simulate panel.", a->doc->name.p, sims.count ); return false; }
        if ( sims.count ) sim_open( str_copy( ui_arena(), sims[0].p, sims[0].n ).p, false );
        else sim_new();
    }
    return g_sim.file != nullptr;
}
static void sim_run( double until = INFINITY )
{
    run_until( until );
    if ( sim_ready() ) g_sim.run_due = true;
}

// ─── Every frame ─────────────────────────────────────────────────────────────

// Of every text a run could depend on. While it is not `checked`, there is something to do.
static u64 sim_texts()
{
    u64 now = text_stamp( g_sim.file );
    for ( const WorkFile *f = g_files; f; f = f->next ) now = now * 1099511628211ull + text_stamp( f );
    return now;
}
static void sim_update()
{
    SimState *s = &g_sim;
    if ( SimCheck *c = run_take( &g_run.checked ) )
    {
        // Of a simulation that is not open any more, it says nothing.
        if ( s->file ) { check_free( s->check ); s->check = c; if ( !c->ok && c->log.n ) app_log( 2, "%s", c->log.p ); sim_overlay(); }
        else check_free( c );
    }
    if ( RunData *d = run_take( &g_run.data ) )
    {
        if ( !s->file || !s->ran ) { if ( d->done ) data_free( d ); }
        else
        {
            const bool same = s->data && s->data->end == d->end;
            data_free( s->data );
            s->data = d;
            if ( !same ) s->from = s->to = 0;       // the part of the time that was picked stays while values are tried
        }
    }
    if ( !s->file ) return;
    sim_read();
    const u64 now = sim_texts();
    if ( now == s->checked && !s->run_due ) return;
    if ( canvas_busy() ) return;
    if ( g_run.busy )
    {
        // Another value while it runs, or Run again: that run is of no use any more. If it was waiting
        // somewhere, the next one goes there and waits too.
        if ( g_run.phase == RUN_RUNNING && !g_run.stop )
        {
            // One in real time catches up to where this one was, and goes on from there with the clock.
            if ( s->data && !s->data->done ) s->resume = max_of( (double)g_run.from, s->data->rows * s->data->dt );
            else s->resume = g_run.from;
            g_run.drop = g_run.stop = true;
        }
        g_ui.animating = true;
        return;
    }
    RunJob *job = (RunJob *)calloc( 1, sizeof( RunJob ) );
    snprintf( job->sim, sizeof job->sim, "%s", s->file->path.p );
    snprintf( job->stdlib, sizeof job->stdlib, "%s", g_app.stdlib );
    job->copies = open_texts( &job->arena );
    job->run = s->run_due;
    job->ran = s->ran;
    s->ran = s->ran || s->run_due;
    g_run.from = s->run_due ? 0 : s->resume;
    s->resume = INFINITY;           // when it is over, a value that changes shows all of it at once
    s->run_due = false;
    s->checked = now;
    g_run.stop = g_run.drop = false;
    g_run.phase = RUN_CHECKING;
    g_run.busy = true;
    os_thread( runner_thread, job );
}
static void sim_quit()
{
    g_run.quit = g_run.drop = g_run.stop = g_export.stop = true;
    for ( double end = os_time() + 5; ( g_run.busy || ( g_export.busy && !g_export.done ) ) && os_time() < end; ) os_sleep( 0.01 );
    if ( !g_run.dir[0] && g_export.of[0] ) os_temp_dir( g_run.dir, sizeof g_run.dir );     // an export has one too
    if ( g_run.dir[0] ) os_temp_clean( g_run.dir );
}
static void sim_watch()
{
    sim_read();                     // file_check has put what is on the disk in the texts already
}
// The composite got its name and package when it was saved, and the simulation names it.
static void sim_renamed( Str from, Str to, WorkFile *model )
{
    SimState *s = &g_sim;
    s->sims_for[0] = 0;
    Str text;
    if ( !s->file || !str_eq( s->view.root, from ) || !edit_sim_root( &s->file->arena, s->file->text, to, &text ) ) return;
    s->file->text = text;
    if ( !s->file->untitled ) return;
    s->file->saved = text;
    // It is offered beside its model from now on.
    char path[1100];
    snprintf( path, sizeof path, "%s", model->path.p );
    if ( char *dot = strrchr( path, '.' ) ) snprintf( dot, 9, ".se-sim" );
    if ( os_file_stamp( path ) || file_named( path ) ) return;
    s->file->path = str_copy( &s->file->arena, path, (int)strlen( path ) );
    if ( char *slash = strrchr( path, '/' ) ) *slash = 0;
    s->file->beside = str_copy( &s->file->arena, path, (int)strlen( path ) );
}
static bool save_sim_first( WorkFile *f )
{
    App *a = &g_app;
    char picked[1024], path[1024];
    auto refuse = [&]( Str why ) { snprintf( a->notice, sizeof a->notice, "%s Not saved.", why.p ); return false; };
    if ( f == g_sim.file && !g_sim.view.root.n ) return refuse( str( "The simulation has no node to run." ) );
    if ( f == g_sim.file && g_sim.view.root.n > 9 && !memcmp( g_sim.view.root.p, "untitled.", 9 ) ) return refuse( str( "Save the model first: the simulation names it." ) );
    if ( !os_save_dialog( f->beside.p, stem_of( f->path ).p, picked, sizeof picked, true ) ) return dialog_refused();
    os_full_path( picked, path, sizeof path );
    const Str name = stem_of( str( path ) );
    if ( !is_sim_path( path ) || !edit::is_name( name.p ) ) return refuse( str_fmt( ui_arena(), "The simulation is named after its file, so \"%s\" won't do: letters, digits and _ only, then .se-sim.", file_part( path ) ) );
    if ( WorkFile *other = file_named( path ); other && other != f ) return refuse( str_fmt( ui_arena(), "%s is open here already. Pick another name.", file_part( path ) ) );
    if ( f == g_sim.file && !sim_root_file( ui_arena(), path, g_sim.view.root, a->stdlib, open_texts( ui_arena() ) ).n ) return refuse( str_fmt( ui_arena(), "%s is not found from there. Pick a folder in its project.", g_sim.view.root.p ) );
    Str text = f->text;
    if ( !str_eq( name, stem_of( f->path ) ) && !edit_sim_name( &f->arena, f->text, name, &text ) ) return refuse( str( "It could not be renamed." ) );
    if ( !os_replace_file( path, text.p, (size_t)text.n ) ) return refuse( str_fmt( ui_arena(), "Couldn't write %s. The folder may be read-only.", path ) );
    f->text = f->saved = text;
    f->path = str_copy( &f->arena, path, (int)strlen( path ) );
    f->stamp = os_file_stamp( path );
    f->untitled = false;
    g_sim.seen = 0;
    g_sim.sims_for[0] = 0;
    app_log( 0, "saved %s", path );
    return true;
}

// ─── Values given for the run ────────────────────────────────────────────────

static const SimSlot *sim_slot( Str path )
{
    const SimCheck *c = g_sim.check;
    for ( int i = 0; c && i < c->slots.count; ++i ) if ( str_eq( c->slots[i].path, path ) ) return &c->slots[i];
    return nullptr;
}
static Str with_unit( Str value, Str unit ) { return unit.n ? str_fmt( ui_arena(), "%s %s", value.p, unit.p ) : value; }
// Marks the settings in the drawing that the simulation gives another value.
static void sim_overlay()
{
    App *a = &g_app;
    Doc *d = a->doc;
    if ( !d ) return;
    const SimView& v = g_sim.view;
    const bool in_it = g_sim.file && a->inside[0] != '?';
    for ( int i = 0; i < d->items.count; ++i )
        for ( int k = 0; k < d->items[i].slots.count; ++k )
        {
            const Item& it = d->items[i];
            Port *p = &d->items[i].slots.v[k];
            p->over = p->over_note = {};
            if ( !in_it || it.kind != ITEM_BLOCK || it.whole ) continue;
            const Str path = str_fmt( ui_arena(), "%s%s%s.%s", a->inside, a->inside[0] ? "." : "", it.name.p, p->name.p );
            for ( int n = 0; n < v.values.count; ++n )
            {
                const SimValue& s = v.values[n];
                if ( !s.counts || s.path.n < path.n || memcmp( s.path.p, path.p, path.n ) || ( s.path.n > path.n && s.path.p[path.n] != '.' ) ) continue;
                const SimSlot *slot = sim_slot( s.path );
                const char *field = s.path.n > path.n ? s.path.p + path.n + 1 : "";
                const Str bare = value_bare( s.value ), one = str_fmt( ui_arena(), "%s%s%.*s", field, *field ? " " : "", (int)strcspn( bare.p, *bare.p == '"' ? "" : " " ), bare.p );
                p->over = p->over.n ? str_fmt( &d->arena, "%s, %s", p->over.p, one.p ) : str_copy( &d->arena, one.p, one.n );
                p->over_note = str_fmt( &d->arena, "%s%s%s%s is %s for this run, from %s.%s%s%s", p->over_note.n ? p->over_note.p : "", p->over_note.n ? " " : "", *field ? "." : "", *field ? field : "It", bare.p,
                                        sim_file_name( s.file ), slot && slot->model.n ? " The model has " : "", slot && slot->model.n ? slot->model.p : "", slot && slot->model.n ? "." : "" );
            }
        }
}
// The line that says what a setting is for the run, of the files it is made of, or null. `below`: the one
// that would count without that.
static const SimValue *sim_given( Str path, const SimValue *below = nullptr )
{
    const SimView& v = g_sim.view;
    for ( int i = below ? (int)( below - v.values.v ) + 1 : 0; i < v.values.count; ++i )
        if ( ( !below || v.values[i].file > below->file ) && study::covers( v.values[i].path.p, path.p ) ) return &v.values[i];
    return nullptr;
}
static const SimValue *sim_own( Str path )
{
    const SimView& v = g_sim.view;
    for ( int i = 0; i < v.values.count; ++i ) if ( !v.values[i].file && str_eq( v.values[i].path, path ) ) return &v.values[i];
    return nullptr;
}
// Gives a setting a value for this run, in the open simulation and never in a file it includes, which
// others may too. With nothing typed its line goes. False, and nothing changed, when it does not read.
static bool sim_set( Str path, const char *typed )
{
    const SimValue *own = sim_own( path ), *given = sim_given( path );
    const SimSlot *slot = sim_slot( path );
    if ( !own && !*typed ) return true;
    WorkFile *f = g_sim.file;
    Str text;
    if ( !edit_run_value( &f->arena, f->text, path, value_typed( typed ), slot ? slot->linked : given && given->detach, &text ) ) return false;
    if ( str_eq( text, f->text ) ) return true;
    file_change( f, EDIT_MODEL, text, {}, *typed ? str_fmt( &f->arena, "%s to %s for the run", path.p, typed ) : str_fmt( &f->arena, "taking %s off the run's values", path.p ) );
    return true;
}
static bool sim_set_entry( const char *key, const char *typed )
{
    WorkFile *f = g_sim.file;
    Str text;
    if ( !*typed || !edit_sim_entry( &f->arena, f->text, key, value_typed( typed ), &text ) ) return false;
    if ( !str_eq( text, f->text ) ) file_change( f, EDIT_MODEL, text, {}, str_fmt( &f->arena, "the %s to %s", key, typed ) );
    return true;
}
static void sim_pick( Str path, bool add )
{
    WorkFile *f = g_sim.file;
    Str text;
    if ( edit_pick( &f->arena, f->text, path, add, &text ) ) file_change( f, EDIT_MODEL, text, {}, str_fmt( &f->arena, add ? "recording %s" : "not recording %s", path.p ) );
    else snprintf( g_app.notice, sizeof g_app.notice, "%s could not be %s here.", path.p, add ? "added" : "taken out" );
}

// ─── The panel ───────────────────────────────────────────────────────────────

static Box *small_label( Str s, Color c, float pad = 0 ) { Box *b = ui_label( s, c, pad ); b->font_size = S( T().small_size ); return b; }
static void sim_section( const char *title, Str beside, float width )
{
    ui_gap( S( 8 ) );
    ui_push( ui_box( 0, px( width ), px( S( T().row_height ) ) ) );
    Box *b = small_label( str( title ), T().text_muted );
    b->font = FONT_BOLD;
    if ( beside.n ) { ui_space( S( 10 ) ); small_label( beside, T().text_muted ); }
    ui_pop();
}
static TextField g_sim_field;
static void begin_sim_edit( u64 of, Str now )
{
    g_sim.editing = of;
    g_sim_field = {};
    g_ui.focus = ui_key( "sim value" );
    g_ui.caret = now.n;
    g_ui.all = now.n > 0;
}
// A value that a click makes a field of. Returns what was typed, once.
static const char *sim_value_cell( u64 of, Str now, Color color, float width )
{
    SimState *s = &g_sim;
    if ( s->editing != of )
    {
        Box *b = ui_box( BOX_CLICK | BOX_HOT | BOX_CLIP, px( width ), px( S( T().row_height ) ), of );
        b->text = now;
        b->color = color;
        b->pad = S( 7 );
        b->radius = S( T().ui_radius );
        const Signal sig = ui_signal( b );
        if ( sig.hover ) { g_ui.cursor = CURSOR_TEXT; tip_line( TONE_PLAIN, str( "Click to change it. It runs again at once" ) ); }
        if ( sig.clicked ) begin_sim_edit( of, now );
        return nullptr;
    }
    const bool done = text_field( &g_sim_field, "sim value", of, now.p ? now.p : "", {}, "a value", width );
    if ( done ) { s->editing = 0; return g_sim_field.text; }
    if ( g_ui.focus != ui_key( "sim value" ) ) s->editing = 0;
    return nullptr;
}
// Part of a name, and below it what has that in it. Returns the one that was picked.
static Str sim_finder( const char *id, char *typed, int cap, const char *hint, const Array<Str>& names, float width )
{
    Str picked = {};
    ui_push( ui_box( 0, px( width ), sum_size() ) );
    ui_field( id, typed, cap, hint );
    ui_pop();
    if ( !typed[0] ) return picked;
    bool enter = false;
    for ( int i = 0; g_ui.focus == ui_key( id ) && i < os_event_count(); ++i ) enter |= os_event( i )->kind == EV_KEY && os_event( i )->key == KEY_ENTER;
    const int MOST = 8;
    int shown = 0, more = 0;
    for ( int i = 0; i < names.count; ++i )
    {
        if ( !str_has_nocase( names[i], str( typed ) ) ) continue;
        if ( shown == MOST ) { ++more; continue; }
        Box *b = ui_box( BOX_CLICK | BOX_HOT, px( width ), px( S( T().row_height - 2 ) ), ui_key( names[i].p, ui_key( id ) ) );
        b->text = names[i];
        b->pad = S( 7 );
        b->radius = S( T().ui_radius );
        if ( !shown ) b->fill = color_fade( T().accent, 0.14f );
        if ( ui_signal( b ).clicked || ( enter && !shown ) ) picked = names[i];
        ++shown;
    }
    if ( !shown ) small_label( str( "Nothing has that in its name." ), T().warn, S( 7 ) );
    if ( more ) small_label( str_fmt( ui_arena(), "and %d more", more ), T().text_muted, S( 7 ) );
    if ( picked.n ) typed[0] = 0;
    return picked;
}
// The problem the compiler has with one line of a file, of those it wrote "(name:line)" behind.
static bool problem_at( Str problem, const WorkFile *f, int line ) { return f && strstr( problem.p, str_fmt( ui_arena(), "(%s:%d)", file_part( f->path.p ), line ).p ) != nullptr; }

// Shows a setting's block in the drawing, selected, with all there is to say about it in Details.
static void sim_show( const SimSlot& slot )
{
    App *a = &g_app;
    const char *owner = slot.owner.p, *dot = strrchr( owner, '.' );
    const bool top = !slot.owner.n;
    const Str inside = dot ? str_copy( ui_arena(), owner, (int)( dot - owner ) ) : str( "" );
    const Str name = top ? str_copy( ui_arena(), slot.path.p, (int)strcspn( slot.path.p, "." ) ) : str( dot ? dot + 1 : owner );
    const ItemKind kind = top ? ITEM_SETTING : ITEM_BLOCK;
    const Str file = top ? g_sim.check->root_path : slot.placed_in;
    if ( !file.n || a->loading ) return;
    a->panels[PANEL_DETAILS].open = true;
    if ( a->doc && os_same_path( a->path, file.p ) && !strcmp( a->inside, inside.p ) )
    {
        for ( int i = 0; i < a->doc->items.count; ++i )
            if ( a->doc->items[i].kind == kind && str_eq( a->doc->items[i].name, name ) ) { canvas_select( i ); canvas_show_item( a->doc, i ); }
        return;
    }
    a->keep_kind = kind;
    copy_text( a->keep_sel, name.p );
    doc_open( file.p, true, inside.p );
}
static bool sim_unfolded( u64 key ) { for ( int i = 0; i < g_sim.unfolded_count; ++i ) if ( g_sim.unfolded[i] == key ) return true; return false; }
static void sim_unfold( u64 key )
{
    SimState *s = &g_sim;
    for ( int i = 0; i < s->unfolded_count; ++i ) if ( s->unfolded[i] == key ) { s->unfolded[i] = s->unfolded[--s->unfolded_count]; return; }
    if ( s->unfolded_count == (int)( sizeof s->unfolded / sizeof s->unfolded[0] ) ) s->unfolded_count = 0;
    s->unfolded[s->unfolded_count++] = key;
}
// Without the part of the name that the heading above says already.
static const char *below( Str path, Str owner ) { return owner.n && path.n > owner.n && !memcmp( path.p, owner.p, owner.n ) && path.p[owner.n] == '.' ? path.p + owner.n + 1 : path.p; }
static Str sim_off_tip( const SimValue *under )
{
    return under ? str_fmt( ui_arena(), "Take it out of this simulation, so that %s counts, from %s", value_bare( under->value ).p, sim_file_name( under->file ) ) : str( "Take it out, so that the model's own value counts" );
}
// Every setting there is: its value, and the file that gives it.
static void sim_all( float width )
{
    SimState *s = &g_sim;
    const SimCheck *c = s->check;
    const SimView& v = s->view;
    ui_push( ui_box( 0, px( width ), sum_size() ) );
    ui_field( "find a setting", s->find, sizeof s->find, "Find: part of a setting's name" );
    ui_pop();
    const float h = S( T().row_height ), mark = S( 16 ), off = S( 20 ), value_w = floorf( width * 0.27f ), from_w = floorf( width * 0.27f ), name_w = width - mark - off - value_w - from_w;
    const char *group = nullptr;
    int shown = 0;
    for ( int r = 0; r < c->rows.count; ++r )
    {
        const SimRow& row = c->rows[r];
        const SimSlot *slot = row.slot >= 0 ? &c->slots[row.slot] : nullptr;
        if ( s->find[0] && ( !slot || !str_has_nocase( slot->path, str( s->find ) ) ) ) continue;
        ++shown;
        if ( !group || strcmp( group, row.owner.p ) )
        {
            group = row.owner.p;
            ui_gap( S( 5 ) );
            Box *b = small_label( row.owner.n ? row.owner : v.root, T().text_muted, S( 2 ) );
            b->font = FONT_BOLD;
        }
        const u64 key = slot ? ui_key( slot->path.p, ui_key( "all of" ) ) : ui_key( row.owner.p, ui_key( "starts of" ) );
        const bool open = s->find[0] || !row.kids || sim_unfolded( key );
        const int skip = open ? 0 : row.kids;
        const float in = s->find[0] ? 0 : S( 12 ) * row.depth;
        ui_push( ui_box( 0, px( width ), px( h ) ) );
        Box *fold = ui_box( row.kids && !s->find[0] ? BOX_CLICK | BOX_HOT | BOX_CENTER : 0, px( mark + in ), px( h ), ui_key( "fold", key ) );
        if ( row.kids && !s->find[0] )
        {
            fold->text = str( open ? "-" : "+" );
            fold->color = T().text_muted;
            const Signal sig = ui_signal( fold );
            if ( sig.hover ) tip_line( TONE_PLAIN, slot ? str_fmt( ui_arena(), "%d %s it", row.kids, row.kids == 1 ? "follows" : "follow" ) : str( "What its states begin at" ) );
            if ( sig.clicked ) sim_unfold( key );
        }
        if ( !slot )
        {
            ui_label( str_fmt( ui_arena(), "starting values, %d", row.kids ), T().text_muted, S( 2 ) );
            ui_pop();
            r += skip;
            continue;
        }
        const SimValue *given = sim_given( slot->path ), *under = given ? sim_given( slot->path, given ) : nullptr;
        const bool whole = given && !str_eq( given->path, slot->path );         // a line for the record that this is a part of
        const bool follows = slot->follows.n && !given;
        const Str now = given && !whole ? value_bare( given->value ) : with_unit( slot->value, slot->unit );
        const Str file = given ? str( sim_file_name( given->file ) ) : str( file_part( slot->given_in.p ? slot->given_in.p : "" ) );
        const Str whence = follows ? str_fmt( ui_arena(), "follows %s", below( slot->follows, row.owner ) ) : file;
        // In words, for the name and for the file.
        Str says = follows ? str_fmt( ui_arena(), "%s follows %s, as %s says.", slot->path.p, slot->follows.p, file.p ) : str_fmt( ui_arena(), "%s is %s, from %s.", slot->path.p, now.p, file.p );
        if ( under ) says = str_fmt( ui_arena(), "%s Without that it is %s, from %s.", says.p, value_bare( under->value ).p, sim_file_name( under->file ) );
        else if ( given && slot->follows.n ) says = str_fmt( ui_arena(), "%s Without that it follows %s.", says.p, slot->follows.p );
        else if ( given && slot->model.n ) says = str_fmt( ui_arena(), "%s Without that it is %s, from %s.", says.p, with_unit( slot->model, slot->unit ).p, file_part( slot->model_in.p ? slot->model_in.p : "" ) );
        Box *name = ui_box( BOX_CLICK | BOX_HOT | BOX_CLIP, px( max_of( name_w - in, S( 40 ) ) ), px( h ), ui_key( "show", key ) );
        name->text = str( below( slot->path, row.owner ) );
        name->pad = S( 2 );
        name->radius = S( T().ui_radius );
        name->color = given ? T().warn : follows ? T().text_muted : slot->state ? T().text_state : T().text;
        const Signal sig = ui_signal( name );
        if ( sig.hover ) { tip_line( TONE_PLAIN, says ); tip_line( TONE_PLAIN, str( "Click to see it in the drawing" ) ); }
        const bool show = sig.clicked;
        const char *typed = nullptr;
        if ( slot->structural )
        {
            Box *b = ui_box( BOX_CLIP, px( value_w ), px( h ), ui_key( "fixed", key ) );
            b->text = now;
            b->color = T().text_muted;
            b->pad = S( 7 );
            if ( ui_signal( b ).hover ) tip_line( TONE_PLAIN, str( "It decides how much of something there is, so only the model can say it" ) );
        }
        else typed = sim_value_cell( key, now, given ? T().warn : follows ? T().text_muted : T().text_value, value_w );
        Box *from = ui_box( BOX_CLIP, px( from_w ), px( h ), ui_key( "from", key ) );
        from->text = whence;
        from->font_size = S( T().small_size );
        from->color = given ? T().warn : T().text_muted;
        from->pad = S( 4 );
        if ( ui_signal( from ).hover ) tip_line( TONE_PLAIN, says );
        bool out = false;
        if ( given && !given->file && !whole )
        {
            Box *x = ui_box( BOX_CLICK | BOX_HOT | BOX_CENTER, px( off ), px( h ), ui_key( "off", key ) );
            x->text = str( "x" );
            x->color = T().text_muted;
            const Signal gone = ui_signal( x );
            if ( gone.hover ) tip_line( TONE_PLAIN, sim_off_tip( under ) );
            out = gone.clicked;
        }
        ui_pop();
        for ( int p = 0; given && p < c->problems.count; ++p )
            if ( problem_at( c->problems[p], sim_file( given->file ), given->line ) ) { ui_push( ui_box( BOX_COLUMN, px( width ), sum_size() ) ); ui_prose( c->problems[p], width - S( 8 ), T().warn, S( T().small_size ) ); ui_pop(); }
        r += skip;
        // What is above has changed the text, and with it what this list is made of.
        if ( out ) { sim_set( slot->path, "" ); break; }
        if ( typed && *typed && strcmp( typed, now.p ) )
        {
            if ( !sim_set( slot->path, typed ) ) snprintf( g_app.notice, sizeof g_app.notice, "%s stays as it was. %s", slot->path.p, value_unread( typed ) );
            break;
        }
        if ( show ) { sim_show( *slot ); break; }
    }
    if ( !shown ) small_label( str( "Nothing has that in its name." ), T().warn, S( 7 ) );
}

static void sim_values( float width )
{
    SimState *s = &g_sim;
    const SimView& v = s->view;
    int given = 0;
    for ( int i = 0; i < v.values.count; ++i ) given += v.values[i].counts;
    // What it includes, and how many simulations a change in there would reach.
    Str beside = {};
    for ( int i = 1; i < s->files.count; ++i )
    {
        const int others = s->check && i < s->check->used_by.count ? s->check->used_by[i] : 0;
        beside = str_fmt( ui_arena(), "%s%s%s%s", beside.n ? beside.p : "includes ", i > 1 ? ", " : "", sim_file_name( i ), file_dirty( s->files[i] ) ? " *" : "" );
        if ( others > 1 ) beside = str_fmt( ui_arena(), "%s (in %d sims)", beside.p, others );
    }
    const SimCheck *c = s->check;
    if ( !c || c->rows.count )              // none: it is still being looked at
    {
        ui_gap( S( 8 ) );
        ui_push( ui_box( 0, px( width ), px( S( T().row_height ) ) ) );
        small_label( str( "SETTINGS" ), T().text_muted )->font = FONT_BOLD;
        ui_space( S( 10 ) );
        const bool was = s->all;
        if ( ui_button( str_fmt( ui_arena(), "Changed %d", given ).p, "Those that have a value for this run", !s->all ) ) s->all = false;
        if ( ui_button( "All", str_fmt( ui_arena(), "Every setting, with its value and the file that gives it: %d to set, and below them those that follow one", c ? c->settable : 0 ).p, s->all ) ) s->all = true;
        if ( was != s->all ) { s->editing = 0; state_save(); }
        ui_pop();
        if ( beside.n ) small_label( beside, T().text_muted, S( 2 ) );
        if ( s->all && c ) sim_all( width );
        if ( s->all ) return;
    }
    else
    {
        sim_section( "VALUES FOR THIS RUN", beside, width );
        if ( s->all && !c->ok ) ui_prose( str( "All of the settings are here again once what is wrong is put right." ), width, T().text_muted, S( T().small_size ) );
    }
    const float cell = floorf( width * 0.36f ), off = S( 26 );
    for ( int i = 0; i < v.values.count; ++i )
    {
        const SimValue& one = v.values[i];
        if ( !one.counts ) continue;
        const SimSlot *slot = sim_slot( one.path );
        const u64 key = ui_key( one.path.p, ui_key( "sim value of" ) );
        if ( s->edit_next && !strcmp( s->edit_path, one.path.p ) ) { s->edit_next = false; begin_sim_edit( key, value_bare( one.value ) ); }
        const WorkFile *f = sim_file( one.file );
        const SimValue *under = sim_given( one.path, &one );
        Str bad = {};
        for ( int p = 0; s->check && p < s->check->problems.count; ++p ) if ( problem_at( s->check->problems[p], f, one.line ) ) bad = s->check->problems[p];
        ui_push( ui_box( 0, px( width ), px( S( T().row_height + 2 ) ) ) );
        Box *name = ui_box( BOX_CLIP, px( width - cell - off ), px( S( T().row_height ) ) );
        name->text = one.path;
        name->pad = S( 2 );
        const char *typed = sim_value_cell( key, value_bare( one.value ), bad.n ? T().warn : T().text_value, cell );
        if ( typed && *typed && !sim_set( one.path, typed ) ) snprintf( g_app.notice, sizeof g_app.notice, "%s stays as it was. %s", one.path.p, value_unread( typed ) );
        bool out = false;
        if ( !one.file )
        {
            Box *x = ui_box( BOX_CLICK | BOX_HOT | BOX_CENTER, px( off ), px( S( T().row_height ) ), ui_key( one.path.p, ui_key( "sim value off" ) ) );
            x->text = str( "x" );
            x->color = T().text_muted;
            const Signal sig = ui_signal( x );
            if ( sig.hover ) tip_line( TONE_PLAIN, sim_off_tip( under ) );
            out = sig.clicked;
        }
        ui_pop();
        if ( bad.n ) { ui_push( ui_box( BOX_COLUMN, px( width ), sum_size() ) ); ui_prose( bad, width - S( 8 ), T().warn, S( T().small_size ) ); ui_pop(); }
        else
        {
            const char *in = one.file ? str_fmt( ui_arena(), "from %s; ", sim_file_name( one.file ) ).p : "";
            const Str says = under                    ? str_fmt( ui_arena(), "%s%s has %s", in, sim_file_name( under->file ), value_bare( under->value ).p )
                             : slot && slot->follows.n ? str_fmt( ui_arena(), "%scut off from %s; the model has %s", in, slot->follows.p, slot->model.n ? slot->model.p : "none" )
                             : slot && slot->model.n   ? str_fmt( ui_arena(), "%sthe model has %s", in, with_unit( slot->model, slot->unit ).p )
                                                       : one.file ? str_fmt( ui_arena(), "from %s", sim_file_name( one.file ) ) : Str{};
            if ( says.n ) small_label( says, T().text_muted, S( 14 ) );
        }
        if ( out ) { sim_set( one.path, "" ); break; }
    }
    if ( !s->check || !s->check->slots.count ) return;
    Array<Str> names = {};
    for ( int i = 0; s->add_value[0] && i < s->check->slots.count; ++i )
    {
        bool there = s->check->slots[i].structural;
        for ( int k = 0; k < v.values.count; ++k ) there |= str_eq( v.values[k].path, s->check->slots[i].path );
        if ( !there ) push( ui_arena(), &names, s->check->slots[i].path );
    }
    if ( const Str picked = sim_finder( "add a run value", s->add_value, sizeof s->add_value, "Add a value: part of a setting's name", names, width ); picked.n )
    {
        // With the value it has now, to be typed over.
        const SimSlot *slot = sim_slot( picked );
        if ( sim_set( picked, with_unit( slot->value, slot->unit ).p ) ) { snprintf( s->edit_path, sizeof s->edit_path, "%s", picked.p ); s->edit_next = true; }
    }
}
static void sim_records( float width )
{
    SimState *s = &g_sim;
    const SimView& v = s->view;
    sim_section( "RECORDED", s->check && s->check->picked.count ? str_fmt( ui_arena(), "%d curve%s", s->check->picked.count, s->check->picked.count == 1 ? "" : "s" ) : Str{}, width );
    const float off = S( 26 );
    for ( int i = 0; i < v.picks.count; ++i )
    {
        const SimPick& p = v.picks[i];
        ui_push( ui_box( 0, px( width ), px( S( T().row_height - 2 ) ) ) );
        Box *name = ui_box( BOX_CLIP, px( width - off ), px( S( T().row_height - 2 ) ) );
        name->text = p.remove ? str_fmt( ui_arena(), "not %s", p.path.p ) : p.path;
        name->pad = S( 2 );
        bool out = false;
        {
            Box *x = ui_box( BOX_CLICK | BOX_HOT | BOX_CENTER, px( off ), px( S( T().row_height - 2 ) ), ui_key( p.path.p, ui_key( "sim pick off" ) ) );
            x->text = str( "x" );
            x->color = T().text_muted;
            const Signal sig = ui_signal( x );
            if ( sig.hover ) tip_line( TONE_PLAIN, p.remove ? str( "Record it again" ) : p.file ? str_fmt( ui_arena(), "Stop recording it here. %s goes on naming it for the others", sim_file_name( p.file ) ) : str( "Stop recording it" ) );
            out = sig.clicked;
        }
        ui_pop();
        if ( out ) { sim_pick( p.path, p.remove ); break; }
    }
    if ( !s->check || !s->check->channels.count ) return;
    Array<Str> names = {};
    for ( int i = 0; s->add_pick[0] && i < s->check->channels.count; ++i )
    {
        bool there = false;
        for ( int k = 0; k < s->check->picked.count; ++k ) there |= str_eq( s->check->picked[k], s->check->channels[i].path );
        if ( !there ) push( ui_arena(), &names, s->check->channels[i].path );
    }
    if ( const Str picked = sim_finder( "add a channel", s->add_pick, sizeof s->add_pick, "Add a curve: part of an output's name", names, width ); picked.n ) sim_pick( picked, true );
}
static void sim_setup( float width )
{
    SimState *s = &g_sim;
    const SimView& v = s->view;
    ui_push( ui_box( 0, px( width ), px( S( T().row_height + 4 ) ) ) );
    Box *name = ui_label( str_fmt( ui_arena(), "%s%s", s->file->untitled ? v.name.p : file_part( s->file->path.p ), file_dirty( s->file ) ? " *" : "" ), T().text, S( 2 ) );
    name->font = FONT_BOLD;
    if ( s->file->untitled ) small_label( str( "not saved" ), T().text_muted, S( 6 ) );
    else small_label( v.root.n ? str_fmt( ui_arena(), "runs %s", v.root.p ) : str( "a piece that others include" ), T().text_muted, S( 6 ) );
    ui_fill();
    if ( s->file->untitled && ui_button( "Save as", "Asks for its name and folder" ) ) save( s->file );
    if ( ui_button( "Close", "Leaves the simulation. What has changed in it stays, and is asked about at the end" ) ) { ui_pop(); sim_close(); return; }
    ui_pop();
    if ( v.why.n ) { ui_prose( v.why, width, T().warn ); if ( !v.ok ) return; }
    const char *keys[3] = { "duration", "step", "solver" };
    const Str now[3] = { v.duration.n ? value_bare( v.duration ) : str( "none" ), v.step.n ? value_bare( v.step ) : str( "none" ), v.solver };
    ui_push( ui_box( 0, px( width ), px( S( T().row_height + 4 ) ) ) );
    for ( int i = 0; i < 3; ++i )
    {
        small_label( str( keys[i] ), T().text_muted, S( 2 ) );
        if ( i == 2 )
        {
            if ( ui_button( now[i].p, "Euler, RK2 or RK4: click for the next" ) ) sim_set_entry( "solver", str_eq( v.solver, str( "rk4" ) ) ? "euler" : str_eq( v.solver, str( "euler" ) ) ? "rk2" : "rk4" );
            continue;
        }
        const char *typed = sim_value_cell( ui_key( keys[i], ui_key( "sim entry" ) ), now[i], T().text_value, floorf( width * 0.18f ) );
        if ( typed && !sim_set_entry( keys[i], typed ) ) snprintf( g_app.notice, sizeof g_app.notice, "The %s stays as it was. It is a time, like 20 s or 1 ms.", keys[i] );
        ui_space( S( 6 ) );
    }
    ui_pop();
    for ( int i = 0, shown = 0; s->check && i < s->check->problems.count && shown < 6; ++i )
    {
        // One about a value is said below the value.
        bool below = false;
        for ( int k = 0; k < v.values.count; ++k ) below |= v.values[k].counts && problem_at( s->check->problems[i], sim_file( v.values[k].file ), v.values[k].line );
        if ( below ) continue;
        if ( !shown++ ) ui_gap( S( 4 ) );
        ui_prose( s->check->problems[i], width, T().warn, S( T().small_size ) );
    }
    for ( int i = 0; s->check && i < min_of( s->check->notes.count, 4 ); ++i ) ui_prose( s->check->notes[i], width, T().text_muted, S( T().small_size ) );
    sim_values( width );
    sim_records( width );
    ui_gap( S( 8 ) );
}
// With none open: the ones there are, and a new one.
static void sim_none( float width )
{
    App *a = &g_app;
    if ( !a->doc ) return;
    const Array<Str>& sims = sims_here();
    ui_gap( S( 4 ) );
    if ( a->doc->library ) { ui_prose( str( "Open a model of your own to run it. The library's nodes run inside one." ), width, T().text_muted ); return; }
    ui_prose( sims.count ? str_fmt( ui_arena(), "%s has %s. Open one, or make another.", a->doc->name.p, sims.count == 1 ? "a simulation" : "simulations" )
                         : str_fmt( ui_arena(), "%s has no simulation yet. Run makes one: 10 s at 1 ms a step.", a->doc->name.p ), width, T().text_muted );
    ui_gap( S( 4 ) );
    Str open = {};
    for ( int i = 0; i < sims.count; ++i )
    {
        Box *b = ui_box( BOX_CLICK | BOX_HOT, px( width ), px( S( T().row_height ) ), ui_key( sims[i].p, ui_key( "sim file" ) ) );
        b->text = str( file_part( sims[i].p ) );
        b->color = T().accent;
        b->pad = S( 7 );
        b->radius = S( T().ui_radius );
        if ( ui_signal( b ).clicked ) open = sims[i];
    }
    ui_push( ui_box( 0, px( width ), px( S( T().row_height + 6 ) ) ) );
    if ( ui_button( "New simulation", "10 s at 1 ms a step. It gets its file when it is saved" ) ) sim_new();
    ui_pop();
    if ( open.n ) sim_open( str_copy( ui_arena(), open.p, open.n ).p, true );
}
// In the toolbar, in a frame of their own: always the same buttons, whatever is open.
static void run_buttons()
{
    App *a = &g_app;
    const bool on = g_run.busy && g_run.phase >= RUN_BUILDING, can = a->doc && !a->doc->library && !a->doc->unreadable;
    // One that is over in a moment does not flash up as another button.
    const bool running = g_run.busy && g_run.phase == RUN_RUNNING, paused = running && g_run.paused, stop = running && ( paused || os_time() - g_run.began > 0.2 );
    const RunData *d = g_sim.data;
    Box *frame = ui_box( 0, sum_size(), px( tool_height() + S( 6 ) ) );
    frame->fill = T().field_bg;
    frame->border = T().panel_line;
    frame->radius = S( T().ui_radius + 3 );
    frame->pad = S( 3 );
    ui_push( frame );
    Tool run = { "run", stop ? ICON_STOP : ICON_RUN, stop ? "End the run here" : "Ctrl+R: run the simulation. After that, a value that changes runs it again", WORDS_STAY };
    run.word = stop ? "Stop" : "Run";
    run.least = max_of( tool_word( "Stop" ), tool_word( "Run" ) );
    run.off = !on && !can && !g_sim.file;
    run.fill = run.off ? 0 : color_fade( stop ? T().warn : T().wire_out, on && !running ? 0.15f : 0.32f );
    if ( tool_button( run ) )
    {
        if ( stop ) g_run.stop = true;
        else if ( !on ) sim_run();
    }
    Tool hold = { "Pause", paused ? ICON_RUN : ICON_PAUSE, paused ? "Go on from here" : "Hold the run where it is", WORDS_LAST, false, !stop };
    if ( paused ) hold.word = "Continue";
    if ( tool_button( hold ) ) run_until( paused ? INFINITY : -1 );
    if ( tool_button( { "Step", ICON_STEP, "On by one row of the curves, and wait there. With nothing running, it begins a run that waits at the start", WORDS_LAST, false, !( paused || ( !on && ( can || g_sim.file ) ) ) } ) )
    {
        if ( paused && d ) run_until( d->rows * d->dt );
        else sim_run( 0 );
    }
    if ( tool_button( { "Real time", ICON_CLOCK, "On: a second of the model takes a second, and the curves grow as it goes. Off: as fast as it can. Also while it runs", WORDS_LAST, g_run.paced } ) )
    {
        g_run.paced = !g_run.paced;
        ++g_run.asked;
        state_save();
    }
    ui_pop();
}
// How the run is doing, after everything that must not move when it says something else.
static void run_says()
{
    const bool on = g_run.busy && g_run.phase >= RUN_BUILDING, running = g_run.busy && g_run.phase == RUN_RUNNING;
    const bool paused = running && g_run.paused, stop = running && ( paused || os_time() - g_run.began > 0.2 );
    const RunData *d = g_sim.data;
    if ( paused && d ) small_label( str_fmt( ui_arena(), "paused at %.6g s", max_of( d->rows - 1, 0 ) * d->dt ), T().accent );
    else if ( on )
    {
        if ( stop && g_run.paced && d && !d->done )
        {
            small_label( str_fmt( ui_arena(), "%.1f s", max_of( d->rows - 1, 0 ) * d->dt ), T().accent );
            if ( g_run.late > 0.1 ) small_label( str_fmt( ui_arena(), "   %.1f s behind", g_run.late ), T().warn );
        }
        else if ( stop || !running ) small_label( str( stop ? "Running" : "Building" ), T().text_muted );
        g_ui.animating = true;
    }
    else if ( g_sim.file && g_sim.ran && g_run.stale ) small_label( str( "changed since the last run" ), T().warn );
    else if ( d && d->done && !d->failed.n && d->rows ) small_label( str_fmt( ui_arena(), "%.3g s in %.2g s", ( d->rows - 1 ) * d->dt, d->took ), T().text_muted );
}
static void sim_panel( float width )
{
    SimState *s = &g_sim;
    // Two columns: across the bottom there is room for both, at a side they go one above the other.
    const float pad = S( T().pad );
    const bool wide = g_app.panels[PANEL_SIM].side == SIDE_BOTTOM;
    const float left = wide ? s->all && s->file ? clamp_of( floorf( width * 0.46f ), S( 380 ), S( 680 ) ) : clamp_of( floorf( width * 0.36f ), S( 300 ), S( 520 ) ) : width;
    ui_push( ui_box( wide ? 0 : BOX_COLUMN, fill(), fill() ) );
    Box *list = ui_box( BOX_COLUMN | BOX_SCROLL | BOX_CLIP, wide ? px( left ) : fill(), wide ? fill() : pct( 0.5f ), ui_key( "sim setup" ) );
    list->pad = pad;
    ui_push( list );
    const float inner = left - 2 * pad - S( 6 );
    if ( s->file ) sim_setup( inner );
    else sim_none( inner );
    ui_pop();
    ui_box( 0, wide ? px( max_of( 1.f, S( 1 ) ) ) : fill(), wide ? fill() : px( max_of( 1.f, S( 1 ) ) ) )->fill = T().panel_line;
    curves_panel( wide ? width - left : width );
    ui_pop();
}
