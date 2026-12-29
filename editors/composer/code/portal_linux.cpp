#pragma once
// The desktop's own file dialog, asked for over D-Bus from the service that every desktop has for
// it, xdg-desktop-portal. libdbus is opened when a dialog is wanted: without it the composer runs
// all the same, and its headers are not needed to build.
#include "os.h"
#include <dlfcn.h>

// What is used of libdbus, as its headers have it. Nothing in the first two is looked into.
struct DBusConnection;
struct DBusMessage;
struct DBusError { const char *name, *message; unsigned flags; void *pad; };
struct DBusIter  { void *room[16]; };           // more than it takes
struct DBus
{
    void            ( *error_free )( DBusError * );
    DBusConnection *( *bus_get_private )( int bus, DBusError * );
    void            ( *bus_add_match )( DBusConnection *, const char *rule, DBusError * );
    void            ( *connection_set_exit_on_disconnect )( DBusConnection *, u32 );
    DBusMessage    *( *connection_send_with_reply_and_block )( DBusConnection *, DBusMessage *, int ms, DBusError * );
    u32             ( *connection_read_write )( DBusConnection *, int ms );
    DBusMessage    *( *connection_pop_message )( DBusConnection * );
    void            ( *connection_close )( DBusConnection * );
    void            ( *connection_unref )( DBusConnection * );
    DBusMessage    *( *message_new_method_call )( const char *to, const char *path, const char *interface, const char *method );
    void            ( *message_unref )( DBusMessage * );
    u32             ( *message_is_signal )( DBusMessage *, const char *interface, const char *name );
    u32             ( *message_has_path )( DBusMessage *, const char *path );
    u32             ( *message_iter_init )( DBusMessage *, DBusIter * );
    int             ( *message_iter_get_arg_type )( DBusIter * );
    void            ( *message_iter_get_basic )( DBusIter *, void *out );
    void            ( *message_iter_recurse )( DBusIter *, DBusIter *inside );
    u32             ( *message_iter_next )( DBusIter * );
    void            ( *message_iter_init_append )( DBusMessage *, DBusIter * );
    u32             ( *message_iter_append_basic )( DBusIter *, int type, const void *value );
    u32             ( *message_iter_open_container )( DBusIter *, int type, const char *signature, DBusIter *inside );
    u32             ( *message_iter_close_container )( DBusIter *, DBusIter *inside );
    u32             ( *validate_utf8 )( const char *, DBusError * );
};
static DBus g_dbus;

static bool dbus_load()
{
    static void *lib;
    if ( lib ) return true;
    void *l = dlopen( "libdbus-1.so.3", RTLD_NOW | RTLD_LOCAL );
    if ( !l ) return false;
    bool all = true;
#define GET( name ) all &= ( *(void **)&g_dbus.name = dlsym( l, "dbus_" #name ) ) != nullptr
    GET( error_free ); GET( bus_get_private ); GET( bus_add_match );
    GET( connection_set_exit_on_disconnect ); GET( connection_send_with_reply_and_block ); GET( connection_read_write );
    GET( connection_pop_message ); GET( connection_close ); GET( connection_unref );
    GET( message_new_method_call ); GET( message_unref ); GET( message_is_signal ); GET( message_has_path );
    GET( message_iter_init ); GET( message_iter_get_arg_type ); GET( message_iter_get_basic ); GET( message_iter_recurse ); GET( message_iter_next );
    GET( message_iter_init_append ); GET( message_iter_append_basic ); GET( message_iter_open_container ); GET( message_iter_close_container );
    GET( validate_utf8 );
#undef GET
    if ( all ) lib = l;
    else dlclose( l );
    return all;
}

// The path in file:///a%20path. False for a URI of another kind, and for a path too long for `out`.
static bool uri_path( Str uri, char *out, int cap )
{
    if ( uri.n < 7 || memcmp( uri.p, "file://", 7 ) ) return false;
    int at = 7, n = 0;
    while ( at < uri.n && uri.p[at] != '/' ) ++at;      // the name of a computer may be in between
    for ( ; at < uri.n; ++at )
    {
        unsigned c = (unsigned char)uri.p[at];
        if ( c == '%' && at + 2 < uri.n && sscanf( uri.p + at + 1, "%2x", &c ) == 1 ) at += 2;
        if ( !c || n >= cap - 1 ) return false;
        out[n++] = (char)c;
    }
    out[n] = 0;
    return n > 0;
}

// The options of a call are pairs of a name and a value, and a value says what type it has.
struct Option { DBusIter pair, value; };
static void option_begin( DBusIter *all, Option *o, const char *name, const char *type )
{
    g_dbus.message_iter_open_container( all, 'e', nullptr, &o->pair );
    g_dbus.message_iter_append_basic( &o->pair, 's', &name );
    g_dbus.message_iter_open_container( &o->pair, 'v', type, &o->value );
}
static void option_end( DBusIter *all, Option *o )
{
    g_dbus.message_iter_close_container( &o->pair, &o->value );
    g_dbus.message_iter_close_container( all, &o->pair );
}
static void option_text( DBusIter *all, const char *name, const char *text )
{
    Option o;
    option_begin( all, &o, name, "s" );
    g_dbus.message_iter_append_basic( &o.value, 's', &text );
    option_end( all, &o );
}

// `globs` has a space between one and the next.
struct FileFilter { const char *name, *globs; };
struct FileAsk
{
    bool          save, folder;                 // `folder`: one of those is asked for, not a file
    const char   *title, *dir, *name;           // the last two may be empty
    unsigned long parent;                       // the X window it belongs to
    FileFilter    filters[2];
};
static void add_filters( DBusIter *all, const FileAsk& ask )
{
    Option o;
    DBusIter list, one, globs, glob;
    option_begin( all, &o, "filters", "a(sa(us))" );
    g_dbus.message_iter_open_container( &o.value, 'a', "(sa(us))", &list );
    for ( const FileFilter& f : ask.filters )
    {
        if ( !f.name ) continue;
        g_dbus.message_iter_open_container( &list, 'r', nullptr, &one );
        g_dbus.message_iter_append_basic( &one, 's', &f.name );
        g_dbus.message_iter_open_container( &one, 'a', "(us)", &globs );
        for ( const char *p = f.globs; *p; )
        {
            char text[32];
            const char *t = text;
            const u32 is_glob = 0;
            const int n = (int)strcspn( p, " " );
            snprintf( text, sizeof text, "%.*s", n, p );
            g_dbus.message_iter_open_container( &globs, 'r', nullptr, &glob );
            g_dbus.message_iter_append_basic( &glob, 'u', &is_glob );
            g_dbus.message_iter_append_basic( &glob, 's', &t );
            g_dbus.message_iter_close_container( &globs, &glob );
            p += n;
            while ( *p == ' ' ) ++p;
        }
        g_dbus.message_iter_close_container( &one, &globs );
        g_dbus.message_iter_close_container( &list, &one );
    }
    g_dbus.message_iter_close_container( &o.value, &list );
    option_end( all, &o );
}
static DBusMessage *file_call( const FileAsk& ask )
{
    DBusMessage *m = g_dbus.message_new_method_call( "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.FileChooser", ask.save ? "SaveFile" : "OpenFile" );
    if ( !m ) return nullptr;
    char window[40];
    const char *parent = window;
    snprintf( window, sizeof window, "x11:%lx", ask.parent );
    DBusIter args, all;
    g_dbus.message_iter_init_append( m, &args );
    g_dbus.message_iter_append_basic( &args, 's', &parent );
    // libdbus ends the program over text that is not UTF-8, which the name of a file need not be.
    const char *title = g_dbus.validate_utf8( ask.title, nullptr ) ? ask.title : "Save";
    g_dbus.message_iter_append_basic( &args, 's', &title );
    g_dbus.message_iter_open_container( &args, 'a', "{sv}", &all );
    if ( ask.folder )
    {
        Option o;
        const u32 yes = 1;
        option_begin( &all, &o, "directory", "b" );
        g_dbus.message_iter_append_basic( &o.value, 'b', &yes );
        option_end( &all, &o );
    }
    else add_filters( &all, ask );
    if ( ask.name && *ask.name && g_dbus.validate_utf8( ask.name, nullptr ) ) option_text( &all, "current_name", ask.name );
    if ( ask.dir && *ask.dir )
    {
        Option o;
        DBusIter bytes;
        option_begin( &all, &o, "current_folder", "ay" );       // a path is bytes, with the 0 at its end
        g_dbus.message_iter_open_container( &o.value, 'a', "y", &bytes );
        for ( const char *p = ask.dir; ; ++p ) { g_dbus.message_iter_append_basic( &bytes, 'y', p ); if ( !*p ) break; }
        g_dbus.message_iter_close_container( &o.value, &bytes );
        option_end( &all, &o );
    }
    g_dbus.message_iter_close_container( &args, &all );
    return m;
}

// The answer: 0, 1 for cancelled or 2 for ended in some other way, and then named values, of which
// `uris` has the file.
static u32 file_answer( DBusMessage *m, char *uri, int cap )
{
    DBusIter args, all, pair, value, list;
    u32 code = 2;
    uri[0] = 0;
    if ( !g_dbus.message_iter_init( m, &args ) || g_dbus.message_iter_get_arg_type( &args ) != 'u' ) return code;
    g_dbus.message_iter_get_basic( &args, &code );
    if ( !g_dbus.message_iter_next( &args ) || g_dbus.message_iter_get_arg_type( &args ) != 'a' ) return code;
    for ( g_dbus.message_iter_recurse( &args, &all ); g_dbus.message_iter_get_arg_type( &all ) == 'e'; g_dbus.message_iter_next( &all ) )
    {
        const char *name = "", *first = "";
        g_dbus.message_iter_recurse( &all, &pair );
        g_dbus.message_iter_get_basic( &pair, &name );
        if ( strcmp( name, "uris" ) || !g_dbus.message_iter_next( &pair ) ) continue;
        g_dbus.message_iter_recurse( &pair, &value );
        if ( g_dbus.message_iter_get_arg_type( &value ) != 'a' ) continue;
        g_dbus.message_iter_recurse( &value, &list );
        if ( g_dbus.message_iter_get_arg_type( &list ) == 's' ) g_dbus.message_iter_get_basic( &list, &first );
        snprintf( uri, cap, "%s", first );
    }
    return code;
}

enum PortalAnswer { PORTAL_NONE, PORTAL_PICKED, PORTAL_CANCELLED };     // NONE: nobody there to ask
static bool g_portal_stuck;                     // it did not even say that it had heard

// Asks, and waits for the answer. `why` is set when that is not a file and nobody chose so.
static PortalAnswer portal_ask( const FileAsk& ask, char *out, int cap, const char **why )
{
    if ( !dbus_load() ) return PORTAL_NONE;
    // A connection of its own: when that closes, a dialog that is still up goes with it.
    DBusConnection *c = g_dbus.bus_get_private( 0, nullptr );
    if ( !c ) return PORTAL_NONE;
    g_dbus.connection_set_exit_on_disconnect( c, 0 );
    g_dbus.bus_add_match( c, "type='signal',interface='org.freedesktop.portal.Request',member='Response'", nullptr );
    g_dbus.bus_add_match( c, "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',arg0='org.freedesktop.portal.Desktop'", nullptr );

    // It says at once which request this is, and the answer comes as a signal from that. The first
    // time it may have to be started.
    PortalAnswer got = PORTAL_NONE;
    DBusError error = {};
    DBusMessage *call = file_call( ask ), *reply = call ? g_dbus.connection_send_with_reply_and_block( c, call, 10000, &error ) : nullptr;
    char request[256] = "";
    DBusIter at;
    if ( reply && g_dbus.message_iter_init( reply, &at ) && g_dbus.message_iter_get_arg_type( &at ) == 'o' )
    {
        const char *path;
        g_dbus.message_iter_get_basic( &at, &path );
        snprintf( request, sizeof request, "%s", path );
    }
    g_portal_stuck = error.name && ( strstr( error.name, ".NoReply" ) || strstr( error.name, ".Timeout" ) );
    if ( error.name ) g_dbus.error_free( &error );
    if ( reply ) g_dbus.message_unref( reply );
    if ( call ) g_dbus.message_unref( call );

    const double asked = os_time();
    for ( bool wait = request[0] != 0; wait; )
    {
        const bool there = g_dbus.connection_read_write( c, 200 );
        while ( DBusMessage *m = wait ? g_dbus.connection_pop_message( c ) : nullptr )
        {
            if ( g_dbus.message_is_signal( m, "org.freedesktop.portal.Request", "Response" ) && g_dbus.message_has_path( m, request ) )
            {
                static char uri[4096];
                const u32 code = file_answer( m, uri, sizeof uri );
                wait = false;
                got = code == 0 ? PORTAL_PICKED : PORTAL_CANCELLED;
                if ( code == 0 && !uri_path( str( uri ), out, cap ) )
                {
                    got = PORTAL_CANCELLED;
                    *why = "That file cannot be used: it is not on a disk of this computer, or its path is too long.";
                }
                // Closing the dialog's window is a 2 too, but nobody does that so soon: it did not open.
                if ( code > 1 && os_time() - asked < 0.3 ) got = PORTAL_NONE;
            }
            else if ( g_dbus.message_is_signal( m, "org.freedesktop.DBus", "NameOwnerChanged" ) && g_dbus.message_iter_init( m, &at ) )
            {
                const char *now = "-";
                g_dbus.message_iter_next( &at );
                if ( g_dbus.message_iter_next( &at ) && g_dbus.message_iter_get_arg_type( &at ) == 's' ) g_dbus.message_iter_get_basic( &at, &now );
                if ( !*now ) { wait = false; got = PORTAL_CANCELLED; *why = "The desktop's file dialog ended by itself."; }
            }
            g_dbus.message_unref( m );
        }
        if ( wait && !there ) { wait = false; got = PORTAL_CANCELLED; *why = "The desktop's file dialog ended by itself."; }
    }
    g_dbus.connection_close( c );
    g_dbus.connection_unref( c );
    return got;
}
