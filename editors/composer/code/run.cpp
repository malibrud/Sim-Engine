#pragma once
// Building and running a simulation, away from the drawing. A worker thread puts the model together
// (study.cpp), has the C++ compiler make a library of it, and starts this same program again as the
// host of that library, so that a model that crashes or never ends takes nothing with it. What the
// host reads from the model it prints, and the worker puts it where the curves are drawn from.
//
// A value that changes needs no compiler: the library is there, and is given the new values.
#include "study.cpp"

// ─── The host: `composer --run-model LIBRARY` ────────────────────────────────
// It is told by lines on its input. First the values for the run, then where to go to: `G` to the end,
// `T time` to there and wait, and on the way `P` to wait right away. `X speed time`: from that time on
// so many seconds of the model take one of the clock's, and before it, or when 0, as few as they can.
// It may be told again at any time.

struct RunHead { char magic[8]; int channels, rows, thinned, pad; double dt, end; };
enum : char { SAY_HEAD = 'H', SAY_ROWS = 'R', SAY_LOG = 'L', SAY_PAUSED = 'P', SAY_GOING = 'G', SAY_LATE = 'B', SAY_STOPPED = 'S', SAY_FAILED = 'F', SAY_DONE = 'D' };
static void say( char kind, const void *p, int n )
{
    fwrite( &kind, 1, 1, stdout );
    fwrite( &n, sizeof n, 1, stdout );
    fwrite( p, 1, (size_t)n, stdout );
}
static void say_text( char kind, const char *s ) { say( kind, s, (int)strlen( s ) ); }
struct Told { Arena arena; Array<char> buf; int at; };
// The next line, without its end. Null when there is none yet, or for good when `*over`.
static char *told_line( Told *t, bool wait, bool *over )
{
    for ( ;; )
    {
        for ( int i = t->at; i < t->buf.count; ++i )
            if ( t->buf[i] == '\n' ) { char *line = t->buf.v + t->at; t->buf.v[i] = 0; t->at = i + 1; return line; }
        memmove( t->buf.v, t->buf.v + t->at, (size_t)( t->buf.count - t->at ) );
        t->buf.count -= t->at;
        t->at = 0;
        char part[4096];
        const int n = os_input( part, sizeof part, wait );
        if ( n < 0 ) *over = true;
        if ( n <= 0 ) return nullptr;
        for ( int i = 0; i < n; ++i ) push( &t->arena, &t->buf, part[i] );
    }
}
static int run_model( const char *library )
{
    // No line is thinner than a pixel, so past this many rows more would only take longer.
    const u64 MOST_ROWS = 100000;
    os_binary_out();
    void *lib = os_library( library );
    if ( !lib ) { say_text( SAY_FAILED, "The model was built but could not be loaded." ); return 1; }
    typedef struct se_sim se_sim;
    #define MODEL_CALL( type, name, ... ) type ( *name )( __VA_ARGS__ ) = ( type ( * )( __VA_ARGS__ ) )os_symbol( lib, "se_" #name ); if ( !name ) { say_text( SAY_FAILED, "The model was built without se_" #name "." ); return 1; }
    MODEL_CALL( double, step_seconds, void )
    MODEL_CALL( se_sim *, create, void )
    MODEL_CALL( int, load_settings, se_sim *, const char *, const char * )
    MODEL_CALL( int, set, se_sim *, const char *, double, int )
    MODEL_CALL( int, set_text, se_sim *, const char *, const char *, int )
    MODEL_CALL( void, record_clear, se_sim * )
    MODEL_CALL( int, log_file, se_sim *, const char * )
    MODEL_CALL( int, init, se_sim * )
    MODEL_CALL( const char *, error, se_sim * )
    MODEL_CALL( void, tick, se_sim * )
    MODEL_CALL( int, done, se_sim * )
    MODEL_CALL( double, time, se_sim * )
    MODEL_CALL( u64, tick_count, se_sim * )
    MODEL_CALL( int, channel_handle, se_sim *, const char * )
    MODEL_CALL( int, read_many, se_sim *, const int *, int, double * )
    MODEL_CALL( void, log_capture, se_sim *, int )
    MODEL_CALL( const char *, log_next, se_sim * )
    MODEL_CALL( int, log_line_level, se_sim * )
    MODEL_CALL( const char *, log_line_path, se_sim * )
    MODEL_CALL( double, log_line_time, se_sim * )
    MODEL_CALL( int, finish, se_sim * )
    #undef MODEL_CALL
    Arena a = {};
    Told told = {};
    bool over = false;
    se_sim *s = create();
    if ( !s ) { say_text( SAY_FAILED, "There is not enough memory for the model." ); return 1; }
    log_capture( s, 1 );
    log_file( s, "" );              // the panel shows what it says, and nothing is written over
    record_clear( s );
    Array<int> handles = {};
    Array<Str> channels = {};
    u64 every = 1;
    bool ok = true;
    int said = 0;
    double until = INFINITY;        // below 0: wait where it is
    double speed = 0, paced_from = 0, clock = -1, at_clock = 0;     // `clock`: when it was `at_clock` in the model; below 0: to be set anew
    auto go = [&]( const char *line )
    {
        if ( *line == 'X' )
        {
            char *rest;
            speed = max_of( strtod( line + 1, &rest ), 0.0 );
            paced_from = strtod( rest, nullptr );
            clock = -1;
        }
        else until = *line == 'T' ? strtod( line + 1, nullptr ) : *line == 'P' ? -1 : INFINITY;
    };
    for ( ;; )
    {
        char *line = told_line( &told, true, &over );
        if ( !line ) return 1;
        if ( *line == 'G' || *line == 'T' ) { go( line ); break; }
        if ( *line == 'X' ) { go( line ); continue; }
        if ( !ok ) continue;
        char *rest = strlen( line ) > 2 ? line + 2 : line;
        char *value = *line == 's' || *line == 'c' || *line == 'u' || *line == 'n' ? nullptr : strchr( rest, ' ' );
        if ( value ) *value++ = 0;
        if ( *line == 'v' && value ) ok = set( s, rest, strtod( value, nullptr ), 0 ) != 0;
        if ( *line == 'd' && value ) ok = set( s, rest, strtod( value, nullptr ), 1 ) != 0;
        if ( *line == 't' && value ) ok = set_text( s, rest, value, 0 ) != 0;
        if ( *line == 's' ) ok = load_settings( s, rest, "the simulation" ) != 0;
        if ( *line == 'n' ) every = max_of( strtoull( rest, nullptr, 10 ), (unsigned long long)1 );
        if ( *line == 'c' ) push( &a, &channels, str_copy( &a, rest, (int)strlen( rest ) ) );
    }
    ok = ok && init( s );
    if ( !ok ) { const char *why = error( s ); say_text( SAY_FAILED, why && *why ? why : "The model refused to start." ); return 1; }
    for ( int i = 0; i < channels.count; ++i )
    {
        const int h = channel_handle( s, channels[i].p );
        if ( h < 0 ) { say_text( SAY_FAILED, error( s ) ); return 1; }
        push( &a, &handles, h );
    }
    const u64 ticks = tick_count( s ), thin = 1 + ( ticks / every ) / MOST_ROWS;
    every *= thin;
    RunHead head = { "sim-run", channels.count, (int)( ticks / every ) + 1, (int)thin, 0, step_seconds() * every, step_seconds() * ticks };
    say( SAY_HEAD, &head, sizeof head );
    const int block = 256, n = max_of( channels.count, 1 );
    float *rows = push_array<float>( &a, block * n );
    double *row = push_array<double>( &a, n ), sent = os_time(), heard = sent, late = 0;
    int have = 0;
    u64 got = 0;
    auto flush = [&]()
    {
        if ( have ) say( SAY_ROWS, rows, have * channels.count * (int)sizeof( float ) );
        have = 0;
        // The queue keeps only so many, and the panel has room for few.
        while ( const char *t = log_next( s ) )
            if ( log_line_level( s ) >= 3 && ++said <= 200 ) { char l[1200]; snprintf( l, sizeof l, "%c%s at %.6g s: %s", log_line_level( s ) >= 4 ? 'E' : 'W', log_line_path( s ), log_line_time( s ), t ); say_text( SAY_LOG, l ); }
        if ( os_time() - sent > ( speed > 0 ? 0.015 : 0.03 ) )
        {
            if ( speed > 0 ) say( SAY_LATE, &late, sizeof late );
            fflush( stdout );
            sent = os_time();
        }
    };
    auto listen = [&]() { for ( char *line; ( line = told_line( &told, false, &over ) ) != nullptr; ) go( line ); heard = os_time(); };
    for ( u64 k = 0; !done( s ) && !over; ++k )
    {
        // Between two rows it may have to wait, and now and then it listens.
        if ( k % every == 0 )
        {
            if ( os_time() - heard > 0.002 ) listen();
            bool waited = false;
            while ( got * head.dt > until + head.dt * 0.5 && !over )
            {
                flush();
                if ( !waited ) say( SAY_PAUSED, "", 0 );
                waited = true;
                fflush( stdout );
                if ( const char *line = told_line( &told, true, &over ) ) go( line );
            }
            if ( waited ) { say( SAY_GOING, "", 0 ); fflush( stdout ); clock = -1; }
            if ( over ) break;
        }
        // To the clock. No step is left out: one that is late is done at once, and so is what follows,
        // until it has caught up.
        const double t = k * step_seconds();
        late = 0;
        while ( speed > 0 && t >= paced_from && !over )
        {
            if ( clock < 0 ) { clock = os_time(); at_clock = t; }
            const double early = clock + ( t - at_clock ) / speed - os_time();
            late = max_of( -early, 0.0 );
            if ( early <= 0 ) break;
            if ( os_time() - sent > 0.015 ) flush();
            os_sleep( min_of( early, 0.001 ) );
            listen();
        }
        if ( over ) break;
        tick( s );
        if ( k % every ) continue;
        if ( channels.count ) read_many( s, handles.v, handles.count, row );
        for ( int i = 0; i < channels.count; ++i ) rows[have * channels.count + i] = (float)row[i];
        ++got;
        if ( ++have == block || os_time() - sent > ( speed > 0 ? 0.015 : 0.03 ) ) flush();
    }
    flush();
    const char *why = error( s );
    if ( why && *why ) say_text( SAY_STOPPED, str_fmt( &a, "It stopped at %.6g s: %s", time( s ), why ).p );
    finish( s );
    flush();
    say( SAY_DONE, "", 0 );
    fflush( stdout );
    return 0;
}

// ─── The worker ──────────────────────────────────────────────────────────────

struct RunJob
{
    Arena arena;
    char  sim[1024], stdlib[1024];
    Array<WorkText> copies;
    bool  run;                      // whatever has changed. Otherwise only when just values have
    bool  ran;                      // there has been a run of this simulation before
};
enum RunPhase { RUN_IDLE, RUN_CHECKING, RUN_BUILDING, RUN_RUNNING };
struct Runner
{
    volatile bool busy;
    volatile bool stop, drop;       // end the run; `drop`: for another one, so nothing is to be said about it
    volatile bool quit;             // end whatever it is, the program closes
    volatile RunPhase phase;
    volatile double began;          // when the run did
    volatile bool paused;
    volatile double until;          // how far it is to go: INFINITY to the end, below 0 no further
    volatile int asked;             // counts up with every change of that, or of the two below
    volatile bool paced;            // in real time,
    volatile double from;           // but only from here on. INFINITY: not this one
    volatile double late;           // how far it is behind the clock
    // From the worker to the drawing, each taken with run_take.
    SimCheck *volatile checked;
    RunData  *volatile data;
    volatile bool stale;            // what the curves show is not what the text says any more

    // The worker's own.
    char  dir[1024];
    Built built;                    // which program the library in `dir` is of
    int   number;                   // and the one its name ends in
    u64   ran;                      // the values of the last run that got to its end
    bool  has;
};
static Runner g_run;

template <typename T> static T *run_take( T *volatile *from ) { T *t = *from; *from = nullptr; return t; }

struct Receive { RunData *d; Array<char> buf; Arena arena; double since, waited, paused; bool shown; Str orders; int told; char line[160]; };
static void run_until( double t ) { g_run.until = t; ++g_run.asked; }
static Str run_tell( void *user )
{
    Receive *r = (Receive *)user;
    if ( r->orders.n ) { const Str all = r->orders; r->orders = {}; return all; }
    const int asked = g_run.asked;
    if ( asked == r->told ) return {};
    const bool first = !r->told;
    r->told = asked;
    const double t = g_run.until;
    int n = snprintf( r->line, sizeof r->line, "X %d %.17g\n", g_run.paced ? 1 : 0, g_run.from );
    n += t < 0 && !first ? snprintf( r->line + n, sizeof r->line - n, "P\n" ) : t < INFINITY ? snprintf( r->line + n, sizeof r->line - n, "T %.17g\n", t ) : snprintf( r->line + n, sizeof r->line - n, "G\n" );
    return { r->line, n };
}
static void receive( void *user, const char *p, int n )
{
    Receive *r = (Receive *)user;
    for ( int i = 0; i < n; ++i ) push( &r->arena, &r->buf, p[i] );
    int at = 0;
    RunData *d = r->d;
    for ( int size; r->buf.count - at >= 5; at += 5 + size )
    {
        const char *q = r->buf.v + at;
        memcpy( &size, q + 1, sizeof size );
        if ( size < 0 || r->buf.count - at < 5 + size ) break;
        const char *body = q + 5;
        const Str text = str_copy( &d->arena, body, *q == SAY_ROWS || *q == SAY_HEAD ? 0 : size );
        if ( *q == SAY_HEAD )
        {
            RunHead h;
            memcpy( &h, body, sizeof h );
            d->dt = h.dt;
            d->end = h.end;
            d->thinned = h.thinned;
            d->v = push_array<float>( &d->arena, h.rows * max_of( h.channels, 1 ) );
            d->cap = h.rows;
        }
        if ( *q == SAY_ROWS && d->paths.count )
        {
            const int rows = min_of( size / ( d->paths.count * (int)sizeof( float ) ), d->cap - d->rows );
            memcpy( d->v + (size_t)d->rows * d->paths.count, body, (size_t)rows * d->paths.count * sizeof( float ) );
            d->rows = d->rows + rows;
            // A short run is shown when it is done, in place of the last one. A long one as it goes.
            if ( !r->shown && !g_run.data && ( os_time() - r->since > 0.3 || ( g_run.paced && g_run.from <= d->rows * d->dt ) ) ) { r->shown = true; g_run.data = d; }
            if ( r->shown ) os_wake();
        }
        if ( *q == SAY_PAUSED )
        {
            // Now is the time to look at it, however short it was.
            r->paused = os_time();
            if ( !r->shown )
            {
                while ( g_run.data && !g_run.quit && !g_run.stop ) os_sleep( 0.001 );
                if ( !g_run.data ) { r->shown = true; g_run.data = d; }
            }
            if ( g_run.until < 0 ) g_run.until = max_of( d->rows - 1, 0 ) * d->dt;     // where that was, for another run to go to
            g_run.paused = true;
            os_wake();
        }
        if ( *q == SAY_GOING ) { r->waited += os_time() - r->paused; g_run.paused = false; }
        if ( *q == SAY_LATE )    { double by; memcpy( &by, body, sizeof by ); g_run.late = by; }
        if ( *q == SAY_LOG )     push( &d->arena, &d->log, text );
        if ( *q == SAY_STOPPED ) d->stopped = text;
        if ( *q == SAY_FAILED )  d->failed = text;
    }
    memmove( r->buf.v, r->buf.v + at, (size_t)( r->buf.count - at ) );
    r->buf.count -= at;
}

// The library out of the C++ in `dir`. Its name is a new one each time, since the last may be in use.
static bool compile( const BuildNeeds& needs, int number, Str *why, Arena *a )
{
    void *env = os_compiler();
    if ( !env ) { *why = str( "To run a model the composer needs a C++ compiler: Visual Studio with \"Desktop development with C++\"." ); return false; }
    Str flags = {}, links = {};
    for ( int i = 0; i < needs.flags.count; ++i ) flags = str_fmt( a, "%s %s", flags.n ? flags.p : "", needs.flags[i].p );
    for ( int i = 0; i < needs.links.count; ++i ) links = str_fmt( a, "%s %s.lib", links.n ? links.p : "", needs.links[i].p );
    // /O1: a third of the time of a run without it, for half a second more here.
    const Str command = str_fmt( a, "cmd /d /s /c \"cl /nologo /std:c++20 /EHsc /permissive- /utf-8 /MD /O1 /MP /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /LD /DSE_BUILD_DLL%s model.cpp model_c.cpp /Fe:model%d.dll /link /INCREMENTAL:NO%s\"",
                                 flags.n ? flags.p : "", number, links.n ? links.p : "" );
    Gather said = {};
    const int code = os_run( command.p, g_run.dir, env, &g_run.quit, gather, &said );
    push( &said.arena, &said.all, (char)0 );
    if ( code ) *why = str_copy( a, said.all.v, said.all.count - 1 );
    arena_free( &said.arena );
    return code == 0;
}
static void runner_thread( void *arg )
{
    RunJob *job = (RunJob *)arg;
    Runner *r = &g_run;
    BuildNeeds needs = {};
    bool emitted = false;
    if ( !r->dir[0] ) os_temp_dir( r->dir, sizeof r->dir );
    // First only what it is, which is quick and is wanted by the panel whatever comes of it.
    SimCheck *c = sim_check( job->sim, job->stdlib, job->copies, nullptr, nullptr, nullptr, nullptr );
    const bool ok = c->ok, same = r->has && c->shape == r->built.shape, whole = same && c->links == r->built.links;
    const Built now = { c->shape, c->links };
    const u64 orders = hash_bytes( c->orders.p, (size_t)c->orders.n, c->shape ^ ( c->links * 31 ) );
    const bool wanted = ok && ( job->run || ( job->ran && same && orders != r->ran ) );
    const Str keep = str_copy( &job->arena, c->orders.p ? c->orders.p : "", c->orders.n );
    Array<Str> picked = {}, units = {};
    for ( int i = 0; i < c->picked.count; ++i ) push( &job->arena, &picked, str_copy( &job->arena, c->picked[i].p, c->picked[i].n ) );
    r->stale = job->ran && !wanted && !( ok && same && orders == r->ran );
    r->checked = c;                 // the drawing's from here on
    os_wake();
    if ( wanted )
    {
        RunData *d = (RunData *)calloc( 1, sizeof( RunData ) );
        for ( const char *p = keep.p; p && *p; p = strchr( p, '\n' ) ? strchr( p, '\n' ) + 1 : nullptr )
            if ( *p == 'u' ) push( &job->arena, &units, Str{ p + 2, (int)strcspn( p + 2, "\n" ) } );
        for ( int i = 0; i < picked.count; ++i )
        {
            push( &d->arena, &d->paths, str_copy( &d->arena, picked[i].p, picked[i].n ) );
            push( &d->arena, &d->units, str_copy( &d->arena, units[i].p, units[i].n ) );
        }
        const double t0 = os_time();
        bool built = whole;
        if ( !whole )
        {
            r->phase = RUN_BUILDING;
            r->has = false;
            check_free( sim_check( job->sim, job->stdlib, job->copies, r->dir, nullptr, &needs, &emitted ) );
            if ( !emitted ) d->failed = str( "The program of the model could not be written." );
            else built = compile( needs, ++r->number, &d->failed, &d->arena );
            if ( built ) { r->built = now; r->has = true; }
            for ( int i = 1; built && i < r->number; ++i )
            {
                char old[1200];
                snprintf( old, sizeof old, "%s/model%d.dll", r->dir, i );
                remove( old );
            }
            d->build_took = os_time() - t0;
        }
        bool stopped = r->stop, shown = false;
        if ( built && !stopped )
        {
            r->phase = RUN_RUNNING;
            const double t1 = os_time();
            char exe[1024], dir[1024];
            os_exe_path( exe, sizeof exe );
            snprintf( dir, sizeof dir, "%s", job->sim );
            if ( char *slash = strrchr( dir, '/' ) ) *slash = 0;
            // The folder of an untitled one may not be there, and it reads nothing from it then.
            const Str command = str_fmt( &job->arena, "\"%s\" --run-model \"%s/model%d.dll\"", exe, r->dir, r->number );
            Receive in = { d };
            in.since = t1;
            in.orders = keep;
            r->began = t1;
            r->late = 0;
            r->ran = 0;
            if ( !r->asked ) r->asked = 1;
            int code = os_run( command.p, dir, nullptr, &r->stop, receive, &in, run_tell );
            if ( code == OS_NO_START ) code = os_run( command.p, r->dir, nullptr, &r->stop, receive, &in, run_tell );
            arena_free( &in.arena );
            stopped = code == OS_STOPPED;
            shown = in.shown;
            d->took = os_time() - t1 - in.waited;
            r->paused = false;
            if ( code && !stopped && !d->failed.n ) d->failed = str_fmt( &d->arena, code == OS_NO_START ? "The run could not be started." : "The model crashed at %.6g s (0x%08x).", d->rows * d->dt, (unsigned)code );
            // One that you stopped is not begun again by itself. One that a change stopped is.
            if ( !stopped || !r->drop ) r->ran = orders;
        }
        if ( stopped && !r->drop ) d->stopped = str_fmt( &d->arena, "You stopped it at %.6g s.", d->rows * d->dt );
        r->stale = stopped && r->drop;
        d->done = true;
        if ( shown ) {}
        else if ( stopped && ( r->drop || !d->rows ) ) { arena_free( &d->arena ); free( d ); }
        else
        {
            while ( r->data && !r->quit ) os_sleep( 0.001 );
            r->data = d;
        }
    }
    arena_free( &needs.arena );
    arena_free( &job->arena );
    free( job );
    r->phase = RUN_IDLE;
    r->busy = false;
    os_wake();
}
static void data_free( RunData *d ) { if ( d ) { arena_free( &d->arena ); free( d ); } }
