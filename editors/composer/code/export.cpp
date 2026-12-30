#pragma once
// Export: the open simulation as a program, a DLL, a static library or an FMU, for use outside the composer.
// sec writes its C++ into a folder of our own, the build script that comes with that C++ makes each
// of them, as it would for anybody, and what they made is copied to where it was asked for. Part of
// app.cpp.

struct ExportKind { const char *id, *name, *mode, *busy; };
static const ExportKind export_kinds[EXPORT_KINDS] = {
    { "exe", "Program",        "exe",     "the program" },
    { "dll", OS_LIBRARY[1] == 'd' ? "DLL" : "Shared library", "dynamic", OS_LIBRARY[1] == 'd' ? "the DLL" : "the shared library" },
    { "lib", "Static library", "lib",     "the static library" },
    { "fmu", "FMU",            "fmu",     "the FMU" },
};
// The files of one: where the build script leaves it, and what it is called then.
struct ExportFile { std::string from, name; };
static std::vector<ExportFile> export_files( int kind, const std::string& name )
{
    const std::string out = "build/release/";
    if ( kind == 3 ) return { { out + "bin/", name + ".fmu" } };
#ifdef _WIN32
    if ( kind == 0 ) return { { out + "bin/", name + ".exe" } };
    if ( kind == 1 ) return { { out + "bin/", name + ".dll" }, { out + "lib/", name + "_dll.lib" }, { "", "se_sim.h" } };
    return { { out + "lib/", name + ".lib" }, { "", name + ".hpp" }, { "", "se_sim.h" } };
#else
    if ( kind == 0 ) return { { out + "bin/", name } };
    if ( kind == 1 ) return { { out + "lib/", "lib" + name + ".so" }, { "", "se_sim.h" } };
    return { { out + "lib/", "lib" + name + ".a" }, { "", name + ".hpp" }, { "", "se_sim.h" } };
#endif
}

struct ExportJob
{
    Arena arena;
    std::string sim, stdlib, to;
    Array<WorkText> copies;
    bool kinds[EXPORT_KINDS];
    // What came of it.
    std::string why, log, inputs, fmu;
    std::vector<std::string> made;
};
static void export_work( ExportJob *job )
{
    ExportState *x = &g_export;
    namespace fs = std::filesystem;
    char own[1024];
    os_temp_dir( own, sizeof own );
    const std::string dir = std::string( own ) + "/export";
    std::error_code ec;
    fs::remove_all( fs::u8path( dir ), ec );
    std::string name;
    if ( !sim_write( job->sim.c_str(), job->stdlib.c_str(), job->copies, dir.c_str(), &name, &job->inputs, &job->why, &job->log ) ) return;
    void *env = os_compiler();
    if ( !env ) { job->why = os_compiler_missing(); return; }
    fs::create_directories( fs::u8path( job->to ), ec );
    if ( ec ) { job->why = "Can't make the folder " + job->to + "."; return; }
    for ( int k = 0; k < EXPORT_KINDS; ++k )
    {
        if ( !job->kinds[k] ) continue;
        x->at = k;
        // An FMU that is there may have been made on the other system, and then the build adds to it.
        if ( k == 3 && fs::exists( fs::u8path( job->to + "/" + name + ".fmu" ), ec ) )
        {
            fs::create_directories( fs::u8path( dir + "/build/release/bin" ), ec );
            fs::copy_file( fs::u8path( job->to + "/" + name + ".fmu" ), fs::u8path( dir + "/build/release/bin/" + name + ".fmu" ), ec );
        }
        // A program and a DLL bring the C++ runtime along, so that they start on a computer without
        // it. A library is built the way a program that links it is by default.
        const bool whole = k < 2;           // an FMU always does
#ifdef _WIN32
        const std::string command = std::string( "powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File build.ps1 " ) + export_kinds[k].mode + ( whole ? " -StaticCrt" : "" );
#else
        const std::string command = "CXX=" + std::string( os_quoted( &job->arena, (const char *)env ).p ) + " sh ./build.sh " + export_kinds[k].mode + ( whole ? " --static-crt" : "" );
#endif
        Gather said = {};
        const int code = os_run( command.c_str(), dir.c_str(), env, &x->stop, gather, &said );
        push( &said.arena, &said.all, (char)0 );
        job->log += said.all.v;
        const std::string all = said.all.v;
        arena_free( &said.arena );
        if ( x->stop ) return;
        if ( code )
        {
            size_t at = all.find( "error" );
            const size_t from = at == std::string::npos ? 0 : all.rfind( '\n', at ) == std::string::npos ? 0 : all.rfind( '\n', at ) + 1;
            job->why = std::string( "Building " ) + export_kinds[k].busy + " failed; the Log has all of it. " + all.substr( from, min_of( all.find_first_of( "\r\n", from ) - from, (size_t)400 ) );
            return;
        }
        if ( const size_t at = all.rfind( ".fmu (" ); k == 3 && at != std::string::npos )
        {
            const size_t from = at + strlen( ".fmu (" );
            job->fmu = all.substr( from, all.find( ')', from ) - from );
            for ( auto [is, says] : { std::pair( "win64", "Windows" ), std::pair( "linux64", "Linux" ) } )
                if ( const size_t i = job->fmu.find( is ); i != std::string::npos ) job->fmu.replace( i, strlen( is ), says );
        }
        for ( const ExportFile& f : export_files( k, name ) )
        {
            fs::copy_file( fs::u8path( dir + "/" + f.from + f.name ), fs::u8path( job->to + "/" + f.name ), fs::copy_options::overwrite_existing, ec );
            if ( ec ) { job->why = "Can't write " + f.name + " in " + job->to + ". It may be in use, or the folder read-only."; return; }
            if ( std::find( job->made.begin(), job->made.end(), f.name ) == job->made.end() ) job->made.push_back( f.name );
        }
    }
}
static void export_thread( void *arg )
{
    ExportJob *job = (ExportJob *)arg;
    try { export_work( job ); }
    catch ( const std::exception& e ) { job->why = e.what(); }
    char own[1024];
    os_temp_dir( own, sizeof own );
    std::error_code ec;
    std::filesystem::remove_all( std::filesystem::u8path( std::string( own ) + "/export" ), ec );
    g_export.done = job;
    os_wake();
}

static bool can_export() { const Doc *d = g_app.doc; return d && !d->untitled && !d->library && !d->unreadable && !g_app.loading; }
static bool export_any() { for ( bool k : g_export.kinds ) if ( k ) return true; return false; }
static void export_begin()
{
    App *a = &g_app;
    ExportState *x = &g_export;
    // What Run would run.
    if ( !can_export() || !sim_ready() ) return;
    a->adding = a->finding = false;
    x->open = true;
    x->why[0] = 0;
    x->made = {};
    if ( strcmp( x->of, g_sim.file->path.p ) )
    {
        snprintf( x->of, sizeof x->of, "%s", g_sim.file->path.p );
        const std::string sim = x->of;
        snprintf( x->where, sizeof x->where, "%s/export", sim.substr( 0, sim.find_last_of( '/' ) ).c_str() );
    }
    if ( !export_any() ) x->kinds[0] = true;
}
static void export_start()
{
    ExportState *x = &g_export;
    namespace fs = std::filesystem;
    x->why[0] = 0;
    x->made = {};
    if ( x->busy || !g_sim.file ) return;
    const std::string to = tidy_dir( x->where );
    std::error_code ec;
    std::string wrong;
    if ( to.empty() || !fs::u8path( to ).is_absolute() ) wrong = "The folder has to be a whole path. Browse finds one.";
    else if ( fs::exists( fs::u8path( to ), ec ) && !is_folder( to ) ) wrong = to + " is a file, not a folder.";
    else if ( const std::string lib = g_app.stdlib; same_dir( to, lib ) || is_inside( to, lib ) ) wrong = "That is inside the standard library. Pick another folder.";
    snprintf( x->why, sizeof x->why, "%s", wrong.c_str() );
    if ( !wrong.empty() ) return;
    ExportJob *job = new ExportJob();
    job->sim = g_sim.file->path.p;
    job->stdlib = g_app.stdlib;
    job->to = to;
    job->copies = open_texts( &job->arena );        // as it is on the screen, saved or not
    memcpy( job->kinds, x->kinds, sizeof job->kinds );
    x->stop = false;
    x->busy = true;
    x->at = -1;
    state_save();
    os_thread( export_thread, job );
}
static void export_adopt()
{
    ExportState *x = &g_export;
    ExportJob *job = x->done;
    if ( !job ) return;
    x->done = nullptr;
    x->busy = false;
    arena_reset( &x->arena );
    x->made = {};
    for ( const std::string& f : job->made ) push( &x->arena, &x->made, str_copy( &x->arena, f.c_str(), (int)f.size() ) );
    snprintf( x->to, sizeof x->to, "%s", job->to.c_str() );
    snprintf( x->inputs, sizeof x->inputs, "%s", job->inputs.c_str() );
    snprintf( x->fmu, sizeof x->fmu, "%s", job->fmu.c_str() );
    snprintf( x->why, sizeof x->why, "%s", x->stop ? "Stopped." : job->why.c_str() );
    if ( !x->stop && !job->why.empty() && !job->log.empty() ) app_log( 2, "%s", job->log.c_str() );
    for ( const std::string& f : job->made ) app_log( 0, "exported %s/%s", job->to.c_str(), f.c_str() );
    arena_free( &job->arena );
    delete job;
}

static void export_page( Box *canvas )
{
    ExportState *x = &g_export;
    export_adopt();
    if ( !x->open ) return;
    if ( !g_sim.file && !x->busy ) { x->open = false; return; }
    g_ui.tip_hold = true;
    g_ui.tip_held_at = g_ui.mouse;
    if ( x->busy ) g_ui.animating = true;
    bool go = false;
    auto leave = [&] { if ( x->busy ) x->stop = true; else x->open = false; g_ui.focus = 0; };
    for ( int i = 0; i < os_event_count(); ++i )
    {
        const OS_Event *e = os_event( i );
        if ( e->kind != EV_KEY ) continue;
        if ( e->key == KEY_ESC ) { leave(); if ( !x->open ) return; }
        if ( e->key == KEY_ENTER ) go = true;
    }
    // While its text can't be read it is called what its file is.
    const std::string name = g_sim.view.name.n ? g_sim.view.name.p : g_sim.file ? stem_of( g_sim.file->path ).p : "";
    const float w = S( 600 ), label = S( 96 ), h = S( 250 + ( EXPORT_KINDS + 1 ) * ( T().row_height + 2 ) );
    ui_push( canvas );
    Box *box = ui_box( BOX_FLOAT | BOX_SHADOW | BOX_COLUMN | BOX_CLICK, px( w ), sum_size(), ui_key( "export page" ) );
    box->fill = T().tooltip_bg;
    box->border = T().panel_line;
    box->radius = S( T().ui_radius );
    box->pad = S( 16 );
    const Rect v = g_canvas.view;
    box->at = float_at( ( v.x0 + v.x1 - w ) * 0.5f, ( v.y0 + v.y1 - h ) * 0.4f, w, h );
    ui_push( box );
    const float inner = w - 2 * box->pad;
    ui_label( str_fmt( ui_arena(), "Export %s", name.c_str() ), T().text )->font = FONT_BOLD;
    ui_gap( S( 8 ) );

    ui_push( ui_box( 0, fill(), sum_size() ) );
    ui_push( ui_box( BOX_COLUMN, px( label ), fill() ) );
    ui_label( str( "Make" ), T().text_muted );
    ui_pop();
    ui_push( ui_box( BOX_COLUMN, fill(), sum_size(), ui_key( "export kinds" ) ) );
    const char *uses[EXPORT_KINDS] = { "runs by itself, or for another program with --pipe", "for programs in C, C#, Python, LabVIEW and others", "to link into a C++ or C program", "for Simulink, OpenModelica and others that import FMI 2.0" };
    for ( int k = 0; k < EXPORT_KINDS; ++k )
        if ( choice_row( export_kinds[k].id, str( export_kinds[k].name ), str_fmt( ui_arena(), "%s: %s", export_files( k, name )[0].name.c_str(), uses[k] ), x->kinds[k], false, !x->busy ) ) { x->kinds[k] = !x->kinds[k]; x->why[0] = 0; x->made = {}; }
    ui_pop();
    ui_pop();
    ui_gap( S( 8 ) );

    ui_push( ui_box( 0, fill(), sum_size(), ui_key( "export where row" ) ) );
    Box *l = ui_label( str( "Folder" ), T().text_muted );
    l->size[0] = px( label );
    if ( x->busy ) { Box *b = ui_label( str( x->where ), T().text ); b->size[0] = fill(); }
    else
    {
        if ( ui_field( "export where", x->where, sizeof x->where, "a folder" ) ) { x->why[0] = 0; x->made = {}; }
        ui_space( S( 6 ) );
        if ( ui_button( "Browse" ) )
        {
            char picked[1024];
            if ( os_folder_dialog( tidy_dir( x->where ).c_str(), picked, sizeof picked ) ) { snprintf( x->where, sizeof x->where, "%s", tidy_dir( picked ).c_str() ); x->why[0] = 0; x->made = {}; }
            else dialog_refused();
        }
    }
    ui_pop();

    const bool any = export_any();
    if ( !x->busy && !x->made.count && !x->why[0] )
    {
        // What is there of an earlier one is replaced, and that is said first.
        Str old = {};
        for ( int k = 0; k < EXPORT_KINDS; ++k )
            if ( const std::string f = tidy_dir( x->where ) + "/" + export_files( k, name )[0].name; x->kinds[k] && x->where[0] && os_file_stamp( f.c_str() ) ) old = old.n ? str_fmt( ui_arena(), "%s, %s", old.p, export_files( k, name )[0].name.c_str() ) : str_fmt( ui_arena(), "%s", export_files( k, name )[0].name.c_str() );
        ui_push( ui_box( 0, fill(), px( S( T().row_height ) ) ) );
        ui_space( label );
        ui_label( old.n ? str_fmt( ui_arena(), "replaces %s there", old.p ) : str( "made if it isn't there" ), T().text_muted )->font_size = S( T().small_size );
        ui_pop();
    }
    ui_gap( S( 8 ) );
    if ( x->why[0] ) { ui_prose( str( x->why ), inner, T().warn ); ui_gap( S( 6 ) ); }
    if ( x->made.count )
    {
        Str all = {};
        for ( int i = 0; i < x->made.count; ++i ) all = i ? str_fmt( ui_arena(), "%s, %s", all.p, x->made[i].p ) : x->made[i];
        ui_prose( str_fmt( ui_arena(), "Made %s.", all.p ), inner, T().text );
        if ( x->kinds[3] && x->fmu[0] ) ui_prose( str_fmt( ui_arena(), "The FMU runs on %s. Exporting to this folder on another system adds that one to it.", x->fmu ), inner, T().text_muted );
        // Not an FMU: its host gives it all of its inputs.
        if ( x->inputs[0] && ( x->kinds[0] || x->kinds[1] || x->kinds[2] ) ) ui_prose( str_fmt( ui_arena(), "It reads its inputs from %s, so that file has to be there on another computer, or be named with --inputs.", x->inputs ), inner, T().text_muted );
        ui_gap( S( 6 ) );
    }

    ui_push( ui_box( 0, fill(), sum_size(), ui_key( "export buttons" ) ) );
    if ( x->busy )
    {
        int count = 0, nth = 0;
        for ( int k = 0; k < EXPORT_KINDS; ++k ) { count += x->kinds[k]; if ( k <= x->at ) nth += x->kinds[k]; }
        ui_label( x->stop ? str( "Stopping" ) : x->at < 0 ? str( "Writing its C++" ) : str_fmt( ui_arena(), "Building %s, %d of %d", export_kinds[x->at].busy, nth, count ), T().accent );
        ui_fill();
        if ( ui_button( "Stop", "Esc", false, !x->stop ) ) x->stop = true;
    }
    else
    {
        ui_label( str( "Enter: export. Esc: close" ), T().text_muted )->font_size = S( T().small_size );
        ui_fill();
        if ( x->made.count && ui_button( "Show folder" ) ) os_open_in_editor( x->to );
        if ( ui_button( "Export", nullptr, any && x->where[0], any && x->where[0] ) ) go = true;
        if ( ui_button( "Close" ) ) leave();
    }
    ui_pop();
    ui_pop();
    ui_pop();
    if ( go && any && x->open && !x->busy ) { g_ui.focus = 0; export_start(); }
}
