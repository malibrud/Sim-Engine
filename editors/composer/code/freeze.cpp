#pragma once
// Freezing the project that is open, and going back (SPECIFICATION 2.1a): the buttons under the list
// of nodes, the questions before copies are replaced or deleted, and the thread that does it, since
// a large library takes a while. Part of app.cpp.

enum FreezeAsk { FREEZE_ASK_NONE, FREEZE_ASK_UPDATE, FREEZE_ASK_UNFREEZE };
struct FreezeJob
{
    std::string start, top, stdlib;     // where the model is, the project if no file says, the live library
    bool on, force;
    se::FreezeResult result;
};
struct FreezeState
{
    FreezeAsk  ask;
    bool       busy;
    FreezeJob *volatile done;           // handed over by the thread
    char       changed[400];            // what was changed by hand in the copies; the question is then about that
};
static FreezeState g_freeze;

static void freeze_thread( void *arg )
{
    FreezeJob *job = (FreezeJob *)arg;
    namespace fs = std::filesystem;
    try
    {
        job->result = job->on ? se::freeze( fs::u8path( job->start ), fs::u8path( job->top ), fs::u8path( job->stdlib ), job->force )
                              : se::unfreeze( fs::u8path( job->start ), job->force );
    }
    catch ( const std::exception& e ) { job->result = {}; job->result.error = e.what(); }
    g_freeze.done = job;
    os_wake();
}
// The folder of the project's list, or else where its packages begin.
static std::string freeze_project( const Doc *d )
{
    const std::string path = d->path.p, file = roots_near( path.substr( 0, path.find_last_of( '/' ) ) ).file;
    return file.empty() ? std::string( d->root.p ) : file.substr( 0, file.find_last_of( '/' ) );
}
static bool can_freeze() { const Doc *d = g_app.doc; return d && !d->untitled && !d->library && d->root.n && !g_freeze.busy; }
static void freeze_begin( bool on, bool force )
{
    App *a = &g_app;
    g_freeze.ask = FREEZE_ASK_NONE;
    if ( !can_freeze() ) return;
    const std::string project = freeze_project( a->doc ), path = a->doc->path.p;
    // It copies what is on the disk, from what is listed outside the project.
    if ( on )
        for ( const se::RootsFile::Entry& e : se::read_roots( std::filesystem::u8path( project + "/se.roots" ) ).roots )
            for ( const WorkFile *f = g_files; f; f = f->next )
            {
                if ( f->untitled || !file_dirty( f ) || is_inside( f->path.p, project ) || !is_inside( f->path.p, dir_text( e.dir ) ) ) continue;
                snprintf( a->notice, sizeof a->notice, "%s has changes that aren't saved, and Freeze copies what is saved. Save it first.", strrchr( f->path.p, '/' ) + 1 );
                return;
            }
    g_freeze.busy = true;
    FreezeJob *job = new FreezeJob;
    job->start = path.substr( 0, path.find_last_of( '/' ) );
    job->top = project;
    job->stdlib = a->stdlib;
    job->on = on;
    job->force = force;
    os_thread( freeze_thread, job );
}
static void freeze_adopt()
{
    App *a = &g_app;
    FreezeJob *job = g_freeze.done;
    if ( !job ) return;
    g_freeze.done = nullptr;
    g_freeze.busy = false;
    const se::FreezeResult& r = job->result;
    if ( !r.changed.empty() && !r.ok )
    {
        for ( const std::string& c : r.changed ) app_log( 1, "frozen: %s", c.c_str() );
        const int more = (int)r.changed.size() - 1;
        snprintf( g_freeze.changed, sizeof g_freeze.changed, "%.200s%s", r.changed[0].c_str(), more ? str_fmt( ui_arena(), ", and %d more in the log", more ).p : "" );
        g_freeze.ask = job->on ? FREEZE_ASK_UPDATE : FREEZE_ASK_UNFREEZE;
    }
    else if ( !r.ok ) snprintf( a->notice, sizeof a->notice, "%s: %s.", job->on ? "Not frozen" : "Still frozen", r.error.c_str() );
    else
    {
        if ( job->on ) app_log( 0, "froze %s: %d files, %d KB", r.project.generic_u8string().c_str(), (int)r.files, (int)( ( r.bytes + 1023 ) / 1024 ) );
        else app_log( 0, "%s uses the live libraries again", r.project.generic_u8string().c_str() );
        for ( const std::string& s : r.copied ) app_log( 0, "  %s", s.c_str() );
        for ( const std::string& s : r.skipped ) app_log( 1, job->on ? "  left out %s" : "  could not delete all of %s", s.c_str() );
        a->watch_at = 0;                    // the drawing is read again at once
    }
    delete job;
}
static void freeze_ask( FreezeAsk what ) { g_freeze.ask = what; g_freeze.changed[0] = 0; }

// Under the list of nodes.
static void freeze_row()
{
    const Doc *d = g_app.doc;
    if ( !d || d->untitled || d->library || !d->root.n ) return;
    ui_push( ui_box( 0, fill(), px( S( T().row_height + 4 ) ), ui_key( "freeze row" ) ) );
    const bool can = can_freeze();
    if ( !d->frozen )
    {
        if ( ui_button( g_freeze.busy ? "Freezing..." : "Freeze libraries", "Copies the libraries into this project, which is then built from the copies: changes to the libraries no longer reach it", false, can ) ) freeze_begin( true, false );
    }
    else
    {
        ui_space( S( 9 ) );                 // as far in as the words on the button above
        ui_label( str( g_freeze.busy ? "Working..." : "Frozen" ), T().text_muted );
        ui_fill();
        if ( ui_button( "Update", "Copies the libraries again, as they are now", false, can ) ) freeze_ask( FREEZE_ASK_UPDATE );
        if ( ui_button( "Unfreeze", "Uses the live libraries again", false, can ) ) freeze_ask( FREEZE_ASK_UNFREEZE );
    }
    ui_pop();
}
// In the bar across the top. False: nothing to ask.
static bool freeze_question()
{
    if ( !g_freeze.ask ) return false;
    const bool on = g_freeze.ask == FREEZE_ASK_UPDATE, force = g_freeze.changed[0] != 0;
    if ( !can_freeze() ) { g_freeze.ask = FREEZE_ASK_NONE; return false; }
    Str say = str( on ? "Replace the frozen copies with the libraries as they are now?" : "Delete the frozen copies and use the libraries as they are now?" );
    if ( force ) say = str_fmt( ui_arena(), "Not as it was frozen: %s. That would be lost.", g_freeze.changed );
    ui_label( say, T().text );
    ui_fill();
    if ( ui_button( on ? force ? "Replace anyway" : "Replace" : force ? "Unfreeze anyway" : "Unfreeze them", nullptr, !force ) ) freeze_begin( on, force );
    if ( ui_button( "Cancel", "Esc" ) ) g_freeze.ask = FREEZE_ASK_NONE;
    return true;
}
