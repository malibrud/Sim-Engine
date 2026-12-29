#pragma once
// New project: one page over the drawing that asks for a name, a folder and libraries, and writes a
// folder with a model, a simulation, its settings and `se.roots`. Part of app.cpp.

static std::string tidy_dir( const char *typed )
{
    std::string s = typed;
    std::replace( s.begin(), s.end(), '\\', '/' );
    if ( s[0] == '~' && ( s.size() == 1 || s[1] == '/' ) ) s = os_home_dir() + s.substr( 1 );
    while ( s.size() > 1 && s.back() == '/' && s[s.size() - 2] != ':' ) s.pop_back();
    return s;
}
// CartModel is cart_model: a package is named after its folder, and those are in lower case.
static std::string package_of( const char *name )
{
    std::string out;
    for ( const char *c = name; *c; ++c )
    {
        if ( isupper( (unsigned char)*c ) && c > name && ( islower( (unsigned char)c[-1] ) || isdigit( (unsigned char)c[-1] ) ) ) out += '_';
        out += (char)tolower( (unsigned char)*c );
    }
    return out;
}
static bool is_folder( const std::string& dir ) { std::error_code ec; return std::filesystem::is_directory( std::filesystem::u8path( dir ), ec ); }
static bool add_library( const std::string& dir, bool on )
{
    ProjectState *p = &g_project;
    for ( int i = 0; i < p->lib_count; ++i )
        if ( same_dir( p->libs[i].dir, dir ) ) { p->libs[i].on |= on; return true; }
    if ( p->lib_count == PROJECT_LIBS || dir.size() >= sizeof p->libs[0].dir ) return false;
    snprintf( p->libs[p->lib_count].dir, sizeof p->libs[0].dir, "%s", dir.c_str() );
    p->libs[p->lib_count++].on = on;
    return true;
}

static void project_begin()
{
    App *a = &g_app;
    ProjectState *p = &g_project;
    a->adding = a->finding = false;
    p->open = p->fresh = true;
    p->name[0] = p->why[0] = 0;
    p->empty = false;
    // One that is gone is not offered, and those of the project that is open are.
    int kept = 0;
    for ( int i = 0; i < p->lib_count; ++i ) if ( is_folder( p->libs[i].dir ) ) p->libs[kept++] = p->libs[i];
    p->lib_count = kept;
    if ( const Doc *d = a->doc; d && !d->untitled && !d->library )
    {
        const std::string project = freeze_project( d );
        for ( const se::RootsFile::Entry& e : se::read_roots( std::filesystem::u8path( project + "/se.roots" ) ).roots )
            if ( const std::string dir = dir_text( e.dir ); dir != project && !is_inside( dir, project ) && !is_stdlib( dir ) ) add_library( dir, true );
        if ( !is_folder( p->where ) ) snprintf( p->where, sizeof p->where, "%s", project.substr( 0, project.find_last_of( '/' ) ).c_str() );
    }
    if ( is_folder( p->where ) ) return;
    const std::string home = os_home_dir(), documents = home + "/Documents";
    snprintf( p->where, sizeof p->where, "%s", ( is_folder( documents ) ? documents : home ).c_str() );
}

// What is in the way of making it, or empty.
static std::string project_wrong( const std::string& where, const std::string& dir, const std::string& package )
{
    namespace fs = std::filesystem;
    const ProjectState *p = &g_project;
    if ( !edit::is_name( p->name ) ) return "The name is the model's too, so it takes letters, digits and _ only, and does not begin with a digit.";
    // Read as the compiler would, so that a word the language keeps for itself is found out.
    if ( const edit::Parsed q = edit::parse( "package " + package + ";\nnode " + p->name + " {\n    structure {\n    }\n}\n", p->name ); !q.node || package == "se" || package == "std" || !edit::is_name( package ) )
        return std::string( "The language has a meaning of its own for " ) + p->name + " or " + package + ". Pick another name.";
    if ( !fs::u8path( where ).is_absolute() ) return "The location has to be a whole path. Browse finds one.";
    if ( !is_folder( where ) ) return "There is no folder " + where + ".";
    std::error_code ec;
    if ( fs::exists( fs::u8path( dir ), ec ) && ( !is_folder( dir ) || !fs::is_empty( fs::u8path( dir ), ec ) || ec ) ) return dir + " is there already, and has something in it. Pick another name or location.";
    if ( const std::string lib = g_app.stdlib; same_dir( where, lib ) || is_inside( where, lib ) ) return "That is inside the standard library. Pick another location.";
    for ( int i = 0; i < p->lib_count; ++i )
    {
        const ProjectLib& l = p->libs[i];
        if ( l.on && fs::exists( fs::u8path( std::string( l.dir ) + "/" + package ), ec ) ) return std::string( l.dir ) + " has a folder \"" + package + "\" too, and the two would clash. Pick another name.";
        if ( l.on && ( same_dir( l.dir, where ) || is_inside( where, l.dir ) ) ) return "That is inside " + std::string( l.dir ) + ", one of its libraries. Pick another location.";
    }
    return "";
}
// The files of it, by their place in its folder. The model is the first.
struct ProjectFile { std::string path, text; };
static std::vector<ProjectFile> project_files( const std::string& dir, const std::string& package )
{
    namespace fs = std::filesystem;
    const ProjectState *p = &g_project;
    const std::string name = p->name;
    std::string roots = "# The folders that nodes are found in, one a line. The standard library is always there.\n.\n";
    for ( int i = 0; i < p->lib_count; ++i )
    {
        if ( !p->libs[i].on ) continue;
        // From here if there is a way, so that the two can move together.
        const std::string rel = fs::u8path( p->libs[i].dir ).lexically_relative( fs::u8path( dir ) ).generic_u8string();
        roots += ( rel.empty() ? std::string( p->libs[i].dir ) : rel ) + "\n";
    }
    std::string model = "package " + package + ";\n\n", record;
    if ( p->empty ) model += "node " + name + " {\n    structure {\n    }\n}\n";
    else
    {
        model += "use se.sig.src.Step;\nuse se.sig.ct.SecondOrderLowpass;\n\n"
                 "// A step that goes through a filter, to have something that runs. Make it into your own.\n"
                 "node " + name + " {\n    outputs {\n        y: double(m);\n    }\n\n    structure {\n"
                 "        node step: Step(m) { t_step = 1 (s); };\n"
                 "        node filter: SecondOrderLowpass(m) { wn = 2 (rad/s); z = 0.3; };\n\n"
                 "        step.y --> filter.x;\n        filter.y --> self.y;\n    }\n}\n";
        record = "        y;\n        step.y;\n";
    }
    return {
        { package + "/" + name + ".se", model },
        { name + ".sim", "sim " + name + " {\n    root: " + package + "." + name + ";\n\n    step:     1 (ms);\n    solver:   rk4;\n    duration: 10 (s);\n\n    settings: \"" + name + ".settings\";\n\n    record: {\n" + record + "    }\n}\n" },
        { name + ".settings", "// Values for a run of " + name + ", in place of the model's own.\n" },
        { "se.roots", roots },
    };
}
static bool project_make()
{
    App *a = &g_app;
    ProjectState *p = &g_project;
    namespace fs = std::filesystem;
    const std::string where = tidy_dir( p->where ), package = package_of( p->name ), dir = where + ( where.back() == '/' ? "" : "/" ) + p->name;
    std::string wrong = project_wrong( where, dir, package );
    const std::vector<ProjectFile> files = project_files( dir, package );
    if ( wrong.empty() && ( dir + "/" + files[0].path ).size() >= sizeof a->path ) wrong = "That path is too long.";
    if ( wrong.empty() )
    {
        std::error_code ec;
        const bool was = is_folder( dir );
        fs::create_directories( fs::u8path( dir + "/" + package ), ec );
        size_t made = 0;
        while ( made < files.size() && os_write_file( ( dir + "/" + files[made].path ).c_str(), files[made].text.data(), files[made].text.size() ) ) ++made;
        if ( made < files.size() )
        {
            wrong = "Couldn't write in " + dir + ". The folder may be read-only, or the disk full.";
            // What it made, and no more: `remove` leaves a folder with anything else in it.
            for ( size_t i = 0; i <= made; ++i ) fs::remove( fs::u8path( dir + "/" + files[i].path ), ec );
            fs::remove( fs::u8path( dir + "/" + package ), ec );
            if ( !was ) fs::remove( fs::u8path( dir ), ec );
        }
    }
    snprintf( p->why, sizeof p->why, "%s", wrong.c_str() );
    if ( !wrong.empty() ) return false;
    snprintf( p->where, sizeof p->where, "%s", where.c_str() );
    p->open = false;
    g_ui.focus = 0;
    state_save();                           // the libraries and the location, for the next one
    app_log( 0, "made the project %s", dir.c_str() );
    doc_open( ( dir + "/" + files[0].path ).c_str(), true );
    // Of an empty one there is only to say that it can't run. Run finds it when there is something.
    if ( p->empty ) sim_close();
    else sim_open( ( dir + "/" + files[1].path ).c_str(), false );
    return true;
}

// A line that is one of some, or on or off.
static bool choice_row( const char *id, Str text, Str more, bool on, bool round, bool enabled = true )
{
    Box *row = ui_box( enabled ? BOX_CLICK | BOX_HOT | BOX_CLIP : BOX_CLIP, fill(), px( S( T().row_height ) ), ui_key( id, g_ui.top->key ) );
    row->radius = S( T().ui_radius );
    const Signal s = ui_signal( row );
    ui_push( row );
    ui_space( S( 6 ) );
    ui_push( ui_box( BOX_COLUMN, px( S( 13 ) ), px( S( T().row_height ) ) ) );
    ui_gap( floorf( ( S( T().row_height ) - S( 13 ) ) * 0.5f ) );
    Box *mark = ui_box( 0, px( S( 13 ) ), px( S( 13 ) ) );
    mark->radius = round ? S( 6.5f ) : S( 3 );
    mark->border = on ? T().accent : T().text_muted;
    if ( on ) mark->fill = color_fade( T().accent, enabled ? 0.9f : 0.4f );
    ui_pop();
    ui_space( S( 8 ) );
    ui_label( text, T().text );
    if ( more.n )
    {
        ui_space( S( 10 ) );
        Box *b = ui_label( more, T().text_muted );
        b->font_size = S( T().small_size );
        b->size[0] = fill();                // as much of it as there is room for
    }
    ui_pop();
    return s.clicked;
}
static void project_page( Box *canvas )
{
    App *a = &g_app;
    ProjectState *p = &g_project;
    if ( !p->open ) return;
    g_ui.tip_hold = true;
    g_ui.tip_held_at = g_ui.mouse;
    const char *ids[] = { "project name", "project where" };
    char *bufs[] = { p->name, p->where };
    auto go = [&]( int k ) { g_ui.focus = ui_key( ids[k] ); g_ui.caret = (int)strlen( bufs[k] ); g_ui.all = bufs[k][0] != 0; };
    if ( p->fresh ) { go( 0 ); p->fresh = false; }
    bool make = false;
    for ( int i = 0; i < os_event_count(); ++i )
    {
        const OS_Event *e = os_event( i );
        if ( e->kind != EV_KEY ) continue;
        if ( e->key == KEY_ESC ) { p->open = false; g_ui.focus = 0; return; }
        if ( e->key == KEY_TAB ) go( g_ui.focus == ui_key( ids[0] ) );
        if ( e->key == KEY_ENTER ) make = true;
    }
    const float w = S( 600 ), label = S( 96 ), h = S( 300 + ( p->lib_count + 5 ) * ( T().row_height + 2 ) );
    ui_push( canvas );
    Box *box = ui_box( BOX_FLOAT | BOX_SHADOW | BOX_COLUMN | BOX_CLICK, px( w ), sum_size(), ui_key( "project page" ) );
    box->fill = T().tooltip_bg;
    box->border = T().panel_line;
    box->radius = S( T().ui_radius );
    box->pad = S( 16 );
    const Rect v = g_canvas.view;
    box->at = float_at( ( v.x0 + v.x1 - w ) * 0.5f, ( v.y0 + v.y1 - h ) * 0.4f, w, h );
    ui_push( box );
    ui_label( str( "New project" ), T().text )->font = FONT_BOLD;
    ui_gap( S( 8 ) );
    auto name_it = [&]( const char *what ) { Box *l = ui_label( str( what ), T().text_muted ); l->size[0] = px( label ); };
    // Beside more than one line, at the first.
    auto name_all = [&]( const char *what ) { ui_push( ui_box( BOX_COLUMN, px( label ), fill() ) ); name_it( what ); ui_pop(); };

    ui_push( ui_box( 0, fill(), sum_size() ) );
    name_it( "Name" );
    if ( ui_field( ids[0], p->name, sizeof p->name, "like Cart; the model has it too" ) ) p->why[0] = 0;
    ui_pop();
    ui_gap( S( 6 ) );
    char picked[1024];
    ui_push( ui_box( 0, fill(), sum_size(), ui_key( "project where row" ) ) );
    name_it( "Location" );
    if ( ui_field( ids[1], p->where, sizeof p->where, "a folder" ) ) p->why[0] = 0;
    ui_space( S( 6 ) );
    if ( ui_button( "Browse" ) )
    {
        if ( os_folder_dialog( tidy_dir( p->where ).c_str(), picked, sizeof picked ) ) { snprintf( p->where, sizeof p->where, "%s", tidy_dir( picked ).c_str() ); p->why[0] = 0; }
        else dialog_refused();
    }
    ui_pop();
    if ( p->name[0] )
    {
        ui_push( ui_box( 0, fill(), sum_size() ) );
        ui_space( label );
        const std::string package = package_of( p->name );
        Box *b = ui_label( str_fmt( ui_arena(), "makes the folder %s there, with the model in %s/%s.se", p->name, package.c_str(), p->name ), T().text_muted );
        b->font_size = S( T().small_size );
        b->size[0] = fill();
        ui_pop();
    }
    ui_gap( S( 10 ) );

    ui_push( ui_box( 0, fill(), sum_size() ) );
    name_all( "Libraries" );
    ui_push( ui_box( BOX_COLUMN, fill(), sum_size(), ui_key( "project libraries" ) ) );
    choice_row( "standard", str( "Standard library" ), str( "always there" ), true, false, false );
    for ( int i = 0; i < p->lib_count; ++i )
    {
        // Its own name first: where it is may be too long to show.
        const char *dir = p->libs[i].dir, *slash = strrchr( dir, '/' );
        const bool named = slash && slash[1];
        if ( choice_row( dir, str( named ? slash + 1 : dir ), named ? str_fmt( ui_arena(), "in %.*s", max_of( (int)( slash - dir ), 1 ), dir ) : Str{}, p->libs[i].on, false ) ) { p->libs[i].on = !p->libs[i].on; p->why[0] = 0; }
    }
    ui_push( ui_box( 0, fill(), sum_size(), ui_key( "project add row" ) ) );
    if ( ui_button( "Add folder...", "A folder with nodes of your own, for this project to use", false, p->lib_count < PROJECT_LIBS ) )
    {
        if ( !os_folder_dialog( tidy_dir( p->where ).c_str(), picked, sizeof picked ) ) dialog_refused();
        else if ( const std::string dir = tidy_dir( picked ); !is_stdlib( dir ) ) { add_library( dir, true ); p->why[0] = 0; }
    }
    ui_pop();
    ui_pop();
    ui_pop();
    ui_gap( S( 10 ) );

    ui_push( ui_box( 0, fill(), sum_size() ) );
    name_all( "Start with" );
    ui_push( ui_box( BOX_COLUMN, fill(), sum_size(), ui_key( "project start" ) ) );
    if ( choice_row( "example", str( "A small example that runs" ), str( "a step through a filter" ), !p->empty, true ) ) p->empty = false;
    if ( choice_row( "empty", str( "An empty model" ), {}, p->empty, true ) ) p->empty = true;
    ui_pop();
    ui_pop();
    ui_gap( S( 8 ) );

    if ( p->why[0] ) { ui_prose( str( p->why ), w - 2 * box->pad, T().warn ); ui_gap( S( 6 ) ); }
    ui_push( ui_box( 0, fill(), sum_size(), ui_key( "project buttons" ) ) );
    ui_label( str( "Enter: create. Esc: cancel" ), T().text_muted )->font_size = S( T().small_size );
    ui_fill();
    const bool ready = p->name[0] && p->where[0];
    if ( ui_button( "Create", nullptr, ready, ready ) ) make = true;
    if ( ui_button( "Cancel" ) ) { p->open = false; g_ui.focus = 0; }
    ui_pop();
    ui_pop();
    ui_pop();
    if ( make && ready && p->open && !a->loading && !project_make() && !edit::is_name( p->name ) ) go( 0 );
}
