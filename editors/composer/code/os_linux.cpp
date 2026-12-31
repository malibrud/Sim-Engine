#pragma once
// Linux: a window and its input through Xlib, which on a Wayland desktop means XWayland. The rest
// is POSIX. Nothing here is a toolkit's: the two file dialogs are the desktop's own.
#include "os.h"
#include "portal_linux.cpp"

// Xlib has taken some very ordinary names. Three of them are types here too, and the rest are macros
// that go again once its headers have been read.
#define Cursor X_Cursor
#define Font   X_Font
#define Glyph  X_Glyph
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xresource.h>
#include <X11/Xutil.h>
#include <X11/XKBlib.h>
#include <X11/cursorfont.h>
#include <X11/extensions/Xrandr.h>
#include <GL/glx.h>
#undef Cursor
#undef Font
#undef Glyph
#undef None
#undef Bool
#undef Status
#undef Success
#undef Always
#undef True
#undef False

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <locale.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <sys/eventfd.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

struct OS_State
{
    Display *display;
    Window   window;
    XIM      im;
    XIC      ic;
    int      wake;                  // an eventfd: os_wake writes to it
    int      w, h, x, y;
    float    scale;
    double   period;                // of the display, 0 when it has to be asked again
    bool     shown, mapped, dirty;
    FrameFn *frame;
    Cursor   cursor;
    X_Cursor cursors[6];
    OS_Event events[256];
    int      event_count;
    bool     in_frame;
    // The mouse and the keys, as the events have told them.
    V2       mouse;
    bool     inside;
    unsigned state;                 // of the modifiers and the buttons
    Time     clicked_at;
    V2       clicked;
    // A file being dragged over the window: who has it, and whether it is one.
    Window   drag_from;
    bool     drag_file;
    const char *no_dialog;
    bool     fake_input;            // the tests move their own mouse
    V2       fake_mouse;
    int      fake_mods;
    char     fake_save[1024];       // and pick their own file; empty: Cancel
    char     edited[1024];          // and this is the last one their editor was asked to open
};
static OS_State g_os;

static Atom atom( const char *name ) { return XInternAtom( g_os.display, name, 0 ); }
static int  mods_of( unsigned state )
{
    return ( state & ControlMask ? MOD_CTRL : 0 ) | ( state & ShiftMask ? MOD_SHIFT : 0 ) | ( state & Mod1Mask ? MOD_ALT : 0 );
}
int os_mods() { return g_os.fake_input ? g_os.fake_mods : mods_of( g_os.state ); }

static OS_Event *add_event( OS_EventKind kind )
{
    // A full queue drops the oldest-but-newest slot rather than growing: 256 events in one
    // frame only happens when the app was stalled.
    int i = min_of( g_os.event_count, 255 );
    g_os.event_count = i + 1;
    OS_Event *e = &g_os.events[i];
    memset( e, 0, sizeof *e );
    e->kind = kind;
    e->mods = os_mods();
    return e;
}

static int key_from_sym( KeySym s )
{
    if ( s >= XK_a && s <= XK_z ) return 'A' + (int)( s - XK_a );
    if ( ( s >= XK_A && s <= XK_Z ) || ( s >= XK_0 && s <= XK_9 ) ) return (int)s;
    switch ( s )
    {
        case XK_Escape:    return KEY_ESC;
        case XK_Return:    case XK_KP_Enter:     return KEY_ENTER;
        case XK_Tab:       case XK_ISO_Left_Tab: return KEY_TAB;
        case XK_BackSpace: return KEY_BACKSPACE;
        case XK_Delete:    case XK_KP_Delete:    return KEY_DELETE;
        case XK_Left:      case XK_KP_Left:      return KEY_LEFT;
        case XK_Right:     case XK_KP_Right:     return KEY_RIGHT;
        case XK_Up:        case XK_KP_Up:        return KEY_UP;
        case XK_Down:      case XK_KP_Down:      return KEY_DOWN;
        case XK_Home:      case XK_KP_Home:      return KEY_HOME;
        case XK_End:       case XK_KP_End:       return KEY_END;
        case XK_Prior:     case XK_KP_Prior:     return KEY_PAGEUP;
        case XK_Next:      case XK_KP_Next:      return KEY_PAGEDOWN;
        case XK_F2:        return KEY_F2;
        case XK_F5:        return KEY_F5;
    }
    return KEY_NONE;
}
static void key_event( XKeyEvent *k )
{
    char text[128];
    KeySym sym = 0;
    int status = 0;
    int n = g_os.ic ? Xutf8LookupString( g_os.ic, k, text, sizeof text, &sym, &status ) : XLookupString( k, text, sizeof text, &sym, nullptr );
    if ( g_os.ic && status == XBufferOverflow ) n = 0;
    int key = key_from_sym( sym );
    // On a keyboard that is set to another alphabet, or that has the digits behind Shift, Ctrl+S
    // is still the key that has an S on it.
    for ( int group = 0; !key && group < 2; ++group )
        for ( int level = 0; !key && level < 2; ++level ) key = key_from_sym( XkbKeycodeToKeysym( g_os.display, (KeyCode)k->keycode, group, level ) );
    const int mods = mods_of( k->state );
    if ( key == KEY_LEFT && ( mods & MOD_ALT ) ) { add_event( EV_BACK ); return; }
    if ( key && !( mods & MOD_ALT ) ) add_event( EV_KEY )->key = key;
    if ( mods & ( MOD_CTRL | MOD_ALT ) ) return;
    const Str s = { text, n };
    for ( int i = 0; i < n; ) { const u32 c = utf8_next( s, &i ); if ( c >= 32 && c != 127 ) add_event( EV_TEXT )->text = c; }
}
// The modifier that `k` is itself. An event says what was held before it.
static unsigned own_modifier( XKeyEvent *k )
{
    switch ( XkbKeycodeToKeysym( g_os.display, (KeyCode)k->keycode, 0, 0 ) )
    {
        case XK_Control_L: case XK_Control_R: return ControlMask;
        case XK_Shift_L:   case XK_Shift_R:   return ShiftMask;
        case XK_Alt_L:     case XK_Alt_R:     return Mod1Mask;
    }
    return 0;
}

// What `from` has put into a property of the window. It is taken away with that.
static Str take_property( Arena *a, Atom property )
{
    Atom type;
    int  format;
    unsigned long n = 0, left = 0;
    unsigned char *p = nullptr;
    Str out = {};
    if ( XGetWindowProperty( g_os.display, g_os.window, property, 0, 1 << 22, 1, AnyPropertyType, &type, &format, &n, &left, &p ) == 0 && p && format == 8 ) out = str_copy( a, (const char *)p, (int)n );
    if ( p ) XFree( p );
    return out;
}
static void send( Window to, const char *type, long l1, long l2, long l3, long l4 )
{
    XEvent e = {};
    e.xclient.type = ClientMessage;
    e.xclient.window = to;
    e.xclient.message_type = atom( type );
    e.xclient.format = 32;
    e.xclient.data.l[0] = (long)g_os.window;
    e.xclient.data.l[1] = l1;
    e.xclient.data.l[2] = l2;
    e.xclient.data.l[3] = l3;
    e.xclient.data.l[4] = l4;
    XSendEvent( g_os.display, to, 0, 0, &e );
}
// Files dragged here from another program, by the protocol called XDND.
static void drag_event( XClientMessageEvent *m )
{
    const Atom kind = m->message_type, uris = atom( "text/uri-list" );
    if ( kind == atom( "XdndEnter" ) )
    {
        g_os.drag_from = (Window)m->data.l[0];
        g_os.drag_file = false;
        for ( int i = 2; i < 5; ++i ) if ( (Atom)m->data.l[i] == uris ) g_os.drag_file = true;
        if ( m->data.l[1] & 1 )     // more kinds than fit in here
        {
            Atom type;
            int  format;
            unsigned long n = 0, left = 0;
            unsigned char *p = nullptr;
            if ( XGetWindowProperty( g_os.display, g_os.drag_from, atom( "XdndTypeList" ), 0, 1024, 0, XA_ATOM, &type, &format, &n, &left, &p ) == 0 && p && format == 32 )
                for ( unsigned long i = 0; i < n; ++i ) if ( ( (Atom *)p )[i] == uris ) g_os.drag_file = true;
            if ( p ) XFree( p );
        }
    }
    else if ( kind == atom( "XdndPosition" ) ) send( (Window)m->data.l[0], "XdndStatus", g_os.drag_file ? 1 : 0, 0, 0, g_os.drag_file ? (long)atom( "XdndActionCopy" ) : 0 );
    else if ( kind == atom( "XdndLeave" ) ) g_os.drag_file = false;
    else if ( kind == atom( "XdndDrop" ) )
    {
        g_os.drag_from = (Window)m->data.l[0];
        if ( g_os.drag_file ) XConvertSelection( g_os.display, atom( "XdndSelection" ), uris, atom( "COMPOSER_DROP" ), g_os.window, (Time)m->data.l[2] );
        else send( g_os.drag_from, "XdndFinished", 0, 0, 0, 0 );
    }
}
// The first file in a list of URIs, which are lines of file:///a%20path.
static void dropped( Str s )
{
    int at = 0;
    while ( at < s.n && ( s.p[at] == '#' || s.n - at < 7 || memcmp( s.p + at, "file://", 7 ) ) )
    {
        while ( at < s.n && s.p[at] != '\n' ) ++at;
        ++at;
    }
    int end = at;
    while ( end < s.n && s.p[end] != '\r' && s.p[end] != '\n' ) ++end;
    char path[sizeof( OS_Event::path )];
    if ( at < s.n && uri_path( { s.p + at, end - at }, path, sizeof path ) ) memcpy( add_event( EV_DROP_FILE )->path, path, sizeof path );
}

static void window_event( XEvent *e )
{
    switch ( e->type )
    {
        case ClientMessage:
            if ( e->xclient.message_type == atom( "WM_PROTOCOLS" ) && (Atom)e->xclient.data.l[0] == atom( "WM_DELETE_WINDOW" ) ) add_event( EV_CLOSE );
            else drag_event( &e->xclient );
            break;
        case SelectionNotify:
            if ( e->xselection.selection != atom( "XdndSelection" ) ) break;
            {
                Arena a = {};
                const Str list = e->xselection.property ? take_property( &a, e->xselection.property ) : Str{};
                dropped( list );
                send( g_os.drag_from, "XdndFinished", list.n ? 1 : 0, list.n ? (long)atom( "XdndActionCopy" ) : 0, 0, 0 );
                g_os.drag_file = false;
                arena_free( &a );
            }
            break;
        case Expose: g_os.dirty = true; break;
        case ConfigureNotify:
            if ( e->xconfigure.width != g_os.w || e->xconfigure.height != g_os.h ) g_os.dirty = true;
            if ( e->xconfigure.x != g_os.x || e->xconfigure.y != g_os.y ) g_os.period = 0;      // it may be on another display now
            g_os.w = e->xconfigure.width;
            g_os.h = e->xconfigure.height;
            g_os.x = e->xconfigure.x;
            g_os.y = e->xconfigure.y;
            break;
        case MapNotify:     g_os.mapped = g_os.dirty = true; break;
        case UnmapNotify:   g_os.mapped = false; break;
        case MappingNotify: XRefreshKeyboardMapping( &e->xmapping ); break;
        case FocusIn:       if ( g_os.ic ) XSetICFocus( g_os.ic ); break;
        case FocusOut:
            if ( g_os.ic ) XUnsetICFocus( g_os.ic );
            g_os.state &= ~( ControlMask | ShiftMask | Mod1Mask );      // it may be let go of elsewhere
            break;
        case EnterNotify: case LeaveNotify:
            g_os.inside = e->type == EnterNotify;
            g_os.state = e->xcrossing.state;
            g_os.mouse = { (float)e->xcrossing.x, (float)e->xcrossing.y };
            break;
        case MotionNotify:
            g_os.state = e->xmotion.state;
            g_os.mouse = { (float)e->xmotion.x, (float)e->xmotion.y };
            g_os.inside = e->xmotion.x >= 0 && e->xmotion.y >= 0 && e->xmotion.x < g_os.w && e->xmotion.y < g_os.h;
            break;
        case KeyPress:
            g_os.state = e->xkey.state | own_modifier( &e->xkey );
            key_event( &e->xkey );
            break;
        case KeyRelease: g_os.state = e->xkey.state & ~own_modifier( &e->xkey ); break;
        case ButtonPress: case ButtonRelease:
        {
            const XButtonEvent& b = e->xbutton;
            const bool down = e->type == ButtonPress;
            g_os.mouse = { (float)b.x, (float)b.y };
            g_os.state = b.state;
            // A wheel is four buttons here, one press for each notch.
            if ( b.button >= 4 && b.button <= 7 )
            {
                if ( !down ) break;
                OS_Event *w = add_event( EV_WHEEL );
                if ( b.button < 6 ) w->wheel_y = b.button == 4 ? 1.f : -1.f;
                else                w->wheel_x = b.button == 7 ? 1.f : -1.f;
                break;
            }
            if ( b.button == 8 && down ) add_event( EV_BACK );
            if ( b.button > 3 ) break;
            const unsigned mask = b.button == 1 ? Button1Mask : b.button == 2 ? Button2Mask : Button3Mask;
            g_os.state = down ? b.state | mask : b.state & ~mask;
            add_event( down ? EV_MOUSE_DOWN : EV_MOUSE_UP )->key = b.button == 1 ? MOUSE_LEFT : b.button == 2 ? MOUSE_MIDDLE : MOUSE_RIGHT;
            if ( !down || b.button != 1 ) break;
            const bool twice = g_os.clicked_at && b.time - g_os.clicked_at < 500 && manhattan( g_os.mouse, g_os.clicked ) < 6 * g_os.scale;
            if ( twice ) add_event( EV_DOUBLE_CLICK );
            g_os.clicked_at = twice ? 0 : b.time;
            g_os.clicked = g_os.mouse;
            break;
        }
    }
}

// Xlib ends the program over any mistake, a window of another program that has just gone included.
static int x_error( Display *d, XErrorEvent *e )
{
    char text[256];
    XGetErrorText( d, e->error_code, text, sizeof text );
    fprintf( stderr, "composer: X11: %s (request %d)\n", text, e->request_code );
    return 0;
}
bool os_window_open( const char *title, int w, int h, bool visible, FrameFn *frame )
{
    signal( SIGPIPE, SIG_IGN );                 // a model's host that ends while it is told something
    setlocale( LC_CTYPE, "" );                  // for what is typed. Numbers keep their point
    if ( !XSupportsLocale() ) setlocale( LC_CTYPE, "C.UTF-8" );
    XSetLocaleModifiers( "" );
    Display *d = g_os.display = XOpenDisplay( nullptr );
    if ( !d ) return false;
    XSetErrorHandler( x_error );
    g_os.wake = eventfd( 0, EFD_NONBLOCK | EFD_CLOEXEC );
    const int screen = DefaultScreen( d );

    // The desktop says how large text is to be as a number of dots per inch, 96 being plain.
    g_os.scale = 1;
    XrmInitialize();
    if ( char *all = XResourceManagerString( d ) )
    {
        XrmDatabase db = XrmGetStringDatabase( all );
        char *type;
        XrmValue v;
        if ( XrmGetResource( db, "Xft.dpi", "Xft.Dpi", &type, &v ) && v.addr ) g_os.scale = clamp_of( (float)atof( v.addr ) / 96.f, 0.5f, 4.f );
        XrmDestroyDatabase( db );
    }
    w = (int)( w * g_os.scale );
    h = (int)( h * g_os.scale );
    if ( visible )
    {
        w = min_of( w, (int)( DisplayWidth( d, screen ) * 0.95f ) );
        h = min_of( h, (int)( DisplayHeight( d, screen ) * 0.92f ) );
    }
    XSetWindowAttributes at = {};
    at.background_pixmap = 0;                   // none: nothing flashes up before a frame is drawn
    at.bit_gravity = NorthWestGravity;
    at.event_mask = ExposureMask | StructureNotifyMask | FocusChangeMask | KeyPressMask | KeyReleaseMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask | EnterWindowMask | LeaveWindowMask;
    g_os.window = XCreateWindow( d, RootWindow( d, screen ), 0, 0, (unsigned)w, (unsigned)h, 0, CopyFromParent, InputOutput, nullptr, CWBackPixmap | CWBitGravity | CWEventMask, &at );
    if ( !g_os.window ) return false;
    g_os.w = w;
    g_os.h = h;
    g_os.frame = frame;

    Atom protocols[] = { atom( "WM_DELETE_WINDOW" ) };
    XSetWMProtocols( d, g_os.window, protocols, 1 );
    char name[] = "composer", kind[] = "Composer";
    XClassHint hint = { name, kind };
    XSetClassHint( d, g_os.window, &hint );
    const long pid = getpid(), dnd = 5;
    XChangeProperty( d, g_os.window, atom( "_NET_WM_PID" ), XA_CARDINAL, 32, PropModeReplace, (const unsigned char *)&pid, 1 );
    XChangeProperty( d, g_os.window, atom( "XdndAware" ), XA_ATOM, 32, PropModeReplace, (const unsigned char *)&dnd, 1 );
    os_window_title( title );

    XkbSetDetectableAutoRepeat( d, 1, nullptr );
    g_os.im = XOpenIM( d, nullptr, nullptr, nullptr );
    if ( g_os.im ) g_os.ic = XCreateIC( g_os.im, XNInputStyle, XIMPreeditNothing | XIMStatusNothing, XNClientWindow, g_os.window, XNFocusWindow, g_os.window, nullptr );
    if ( g_os.ic )
    {
        long more = 0;
        XGetICValues( g_os.ic, XNFilterEvents, &more, nullptr );
        XSelectInput( d, g_os.window, at.event_mask | more );
    }
    const unsigned shapes[] = { XC_left_ptr, XC_hand2, XC_xterm, XC_sb_h_double_arrow, XC_sb_v_double_arrow, XC_fleur };
    for ( int i = 0; i < 6; ++i ) g_os.cursors[i] = XCreateFontCursor( d, shapes[i] );
    XDefineCursor( d, g_os.window, g_os.cursors[0] );
    XFlush( d );
    return true;
}
void *os_window_handle() { return (void *)(uintptr_t)g_os.window; }
void  os_window_show()   { g_os.shown = true; XMapWindow( g_os.display, g_os.window ); XFlush( g_os.display ); }
void  os_window_title( const char *t )
{
    XChangeProperty( g_os.display, g_os.window, atom( "_NET_WM_NAME" ), atom( "UTF8_STRING" ), 8, PropModeReplace, (const unsigned char *)t, (int)strlen( t ) );
    XStoreName( g_os.display, g_os.window, t );
    XFlush( g_os.display );
}
void  os_window_size( int *w, int *h ) { *w = g_os.w; *h = g_os.h; }
void  os_window_dark( bool dark )
{
    const char *v = dark ? "dark" : "light";
    XChangeProperty( g_os.display, g_os.window, atom( "_GTK_THEME_VARIANT" ), atom( "UTF8_STRING" ), 8, PropModeReplace, (const unsigned char *)v, (int)strlen( v ) );
}
float os_window_scale() { return g_os.scale; }

void os_set_cursor( Cursor c )
{
    if ( c == g_os.cursor ) return;
    g_os.cursor = c;
    XDefineCursor( g_os.display, g_os.window, g_os.cursors[c] );
}
V2   os_mouse()           { return g_os.fake_input ? g_os.fake_mouse : g_os.mouse; }
bool os_mouse_in_window() { return g_os.fake_input || g_os.inside; }
bool os_button_down( int b ) { return ( g_os.state & ( b == MOUSE_LEFT ? Button1Mask : b == MOUSE_MIDDLE ? Button2Mask : Button3Mask ) ) != 0; }

void os_poll( int wait_ms )
{
    Display *d = g_os.display;
    if ( !XPending( d ) )                       // which also sends what has not been sent
    {
        pollfd on[2] = { { ConnectionNumber( d ), POLLIN, 0 }, { g_os.wake, POLLIN, 0 } };
        poll( on, 2, wait_ms );
        u64 n;
        if ( on[1].revents && read( g_os.wake, &n, sizeof n ) < 0 ) {}
    }
    while ( XPending( d ) )
    {
        XEvent e;
        XNextEvent( d, &e );
        if ( XFilterEvent( &e, 0 ) ) continue;  // the input method's, on the way to a letter
        if ( e.type == MappingNotify || e.xany.window == g_os.window ) window_event( &e );
    }
    // The window has another size, or something was over it.
    if ( g_os.dirty && g_os.mapped && g_os.frame && !g_os.in_frame )
    {
        g_os.dirty = false;
        g_os.in_frame = true;
        g_os.frame();
        g_os.in_frame = false;
    }
}
int       os_event_count()  { return g_os.event_count; }
OS_Event *os_event( int i ) { return &g_os.events[i]; }
void      os_events_clear() { g_os.event_count = 0; }
void      os_wake()         { const u64 one = 1; if ( write( g_os.wake, &one, sizeof one ) < 0 ) {} }

double os_time()
{
    timespec t;
    clock_gettime( CLOCK_MONOTONIC, &t );
    return (double)t.tv_sec + t.tv_nsec * 1e-9;
}
void os_sleep( double seconds )
{
    if ( seconds <= 0 ) return;
    seconds = min_of( seconds, 0.1 );
    timespec t = { 0, (long)( seconds * 1e9 ) };
    nanosleep( &t, nullptr );
}
double os_refresh_period()
{
    if ( g_os.period > 0 ) return g_os.period;
    g_os.period = 1 / 60.0;
    Display *d = g_os.display;
    int a, b, x = 0, y = 0;
    Window child;
    if ( !XRRQueryExtension( d, &a, &b ) ) return g_os.period;
    XTranslateCoordinates( d, g_os.window, DefaultRootWindow( d ), g_os.w / 2, g_os.h / 2, &x, &y, &child );
    XRRScreenResources *r = XRRGetScreenResourcesCurrent( d, DefaultRootWindow( d ) );
    double found = 0;
    for ( int i = 0; r && i < r->ncrtc; ++i )
    {
        XRRCrtcInfo *c = XRRGetCrtcInfo( d, r, r->crtcs[i] );
        if ( !c ) continue;
        const bool here = x >= c->x && y >= c->y && x < c->x + (int)c->width && y < c->y + (int)c->height;
        for ( int m = 0; c->mode && m < r->nmode; ++m )
        {
            const XRRModeInfo& mode = r->modes[m];
            if ( mode.id == c->mode && mode.dotClock && ( here || !found ) ) found = (double)mode.hTotal * mode.vTotal / mode.dotClock;
        }
        XRRFreeCrtcInfo( c );
    }
    if ( r ) XRRFreeScreenResources( r );
    if ( found > 0 ) g_os.period = clamp_of( found, 0.002, 0.05 );
    return g_os.period;
}

// ─── Files ───────────────────────────────────────────────────────────────────

void os_full_path( const char *path, char *out, int cap )
{
    char whole[2048] = "";
    if ( path[0] != '/' && !getcwd( whole, 1024 ) ) whole[0] = 0;
    const size_t n = strlen( whole );
    snprintf( whole + n, sizeof whole - n, "/%s", path );
    // By its text alone, for one that is not there yet.
    int to = 0;
    for ( const char *p = whole; *p; )
    {
        while ( *p == '/' ) ++p;
        const int len = (int)strcspn( p, "/" );
        if ( !len ) break;
        if ( len == 2 && p[0] == '.' && p[1] == '.' ) { while ( to > 0 && out[--to] != '/' ) {} }
        else if ( ( len != 1 || p[0] != '.' ) && to + len + 2 <= cap ) { out[to++] = '/'; memcpy( out + to, p, (size_t)len ); to += len; }
        p += len;
    }
    if ( !to ) out[to++] = '/';
    out[to] = 0;
}
bool os_same_path( const char *a, const char *b )
{
    char x[1024], y[1024];
    os_full_path( a, x, sizeof x );
    os_full_path( b, y, sizeof y );
    if ( !strcmp( x, y ) ) return true;
    struct stat s, t;                           // one of them by way of a link
    return !stat( x, &s ) && !stat( y, &t ) && s.st_dev == t.st_dev && s.st_ino == t.st_ino;
}
u64 os_file_stamp( const char *path )
{
    struct stat s;
    if ( stat( path, &s ) ) return 0;
    // The clock behind file times ticks every few milliseconds, so two quick saves can share a
    // time. The size tells most of those apart.
    const u64 time = (u64)s.st_mtim.tv_sec * 1000000000ull + (u64)s.st_mtim.tv_nsec;
    return ( time ^ ( (u64)s.st_size * 0x9e3779b97f4a7c15ull ) ) | 1;
}
bool os_read_file( Arena *a, const char *path, Str *out )
{
    const int f = open( path, O_RDONLY | O_CLOEXEC );
    if ( f < 0 ) return false;
    struct stat s;
    bool ok = !fstat( f, &s ) && S_ISREG( s.st_mode );
    if ( ok )
    {
        char *p = (char *)arena_push( a, (size_t)s.st_size + 1 );
        size_t have = 0;
        ssize_t got = 0;
        while ( have < (size_t)s.st_size && ( got = read( f, p + have, (size_t)s.st_size - have ) ) > 0 ) have += (size_t)got;
        ok = got >= 0;
        *out = { p, (int)have };
    }
    close( f );
    return ok;
}
static bool write_all( int f, const void *data, size_t n )
{
    const char *p = (const char *)data;
    while ( n )
    {
        const ssize_t put = write( f, p, n );
        if ( put < 0 && errno == EINTR ) continue;
        if ( put <= 0 ) return false;
        p += put;
        n -= (size_t)put;
    }
    return true;
}
bool os_write_file( const char *path, const void *data, size_t n )
{
    const int f = open( path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666 );
    if ( f < 0 ) return false;
    const bool ok = write_all( f, data, n );
    return close( f ) == 0 && ok;
}
// Written beside it and swapped in, so a full disk or a crash cannot leave half a model.
bool os_replace_file( const char *path, const void *data, size_t n )
{
    // Where a link leads, or it is the link that would be replaced.
    char real[PATH_MAX], beside[PATH_MAX + 16];
    struct stat s = {};
    const bool there = realpath( path, real ) && !stat( real, &s );
    if ( !there ) snprintf( real, sizeof real, "%s", path );
    if ( there && access( real, W_OK ) ) return false;
    snprintf( beside, sizeof beside, "%s.composer-tmp", real );
    const int f = open( beside, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666 );
    if ( f < 0 ) return false;
    bool ok = write_all( f, data, n );
    if ( there && fchmod( f, s.st_mode & 07777 ) ) {}       // a disk without permissions has none to keep
    ok = !fsync( f ) && ok;
    ok = !close( f ) && ok;
    if ( ok && !rename( beside, real ) ) return true;
    unlink( beside );
    return false;
}
void os_make_dir( const char *path ) { mkdir( path, 0777 ); }
void os_exe_path( char *out, int cap )
{
    const ssize_t n = readlink( "/proc/self/exe", out, (size_t)cap - 1 );
    out[max_of( n, (ssize_t)0 )] = 0;
}
std::string os_home_dir()
{
    const char *home = getenv( "HOME" );
    std::string s = home && *home == '/' ? home : "/";
    while ( s.size() > 1 && s.back() == '/' ) s.pop_back();
    return s;
}
void os_exe_dir( char *out, int cap )
{
    os_exe_path( out, cap );
    char *slash = strrchr( out, '/' );
    if ( slash ) *slash = 0;
}
void os_temp_dir( char *out, int cap )
{
    // A name that nobody can guess, since what is built in it is run.
    const char *temp = getenv( "TMPDIR" );
    snprintf( out, cap, "%s/sim-composer-XXXXXX", temp && *temp == '/' ? temp : "/tmp" );
    if ( !mkdtemp( out ) ) out[0] = 0;
}
void os_temp_clean( const char *dir )
{
    if ( !strstr( dir, "/sim-composer-" ) ) return;         // only ever one of ours
    DIR *d = opendir( dir );
    if ( !d ) return;
    while ( const dirent *e = readdir( d ) )
    {
        char one[1400];
        struct stat s;
        snprintf( one, sizeof one, "%s/%s", dir, e->d_name );
        if ( !lstat( one, &s ) && !S_ISDIR( s.st_mode ) ) unlink( one );
    }
    closedir( d );
    rmdir( dir );
}

// ─── Other programs ──────────────────────────────────────────────────────────

Str os_quoted( Arena *a, const char *s )
{
    int n = 2;
    for ( const char *c = s; *c; ++c ) n += *c == '\'' ? 4 : 1;
    char *q = (char *)arena_push( a, (size_t)n + 1 ), *to = q;
    *to++ = '\'';
    for ( const char *c = s; *c; ++c ) { if ( *c == '\'' ) { memcpy( to, "'\\''", 4 ); to += 4; } else *to++ = *c; }
    *to = '\'';
    return { q, n };
}
int os_run( const char *command, const char *dir, void *, volatile bool *stop, OutputFn *fn, void *user, TellFn *tell )
{
    int out[2] = { -1, -1 }, in[2] = { -1, -1 }, failed[2] = { -1, -1 };
    auto shut = []( int *f ) { if ( *f >= 0 ) close( *f ); *f = -1; };
    bool ok = !pipe2( out, O_CLOEXEC ) && !pipe2( failed, O_CLOEXEC ) && ( !tell || !pipe2( in, O_CLOEXEC ) );
    const pid_t self = getpid(), pid = ok ? fork() : -1;
    if ( pid == 0 )
    {
        // Between fork and exec only what is safe while other threads were in the middle of something.
        setpgid( 0, 0 );                        // a group of its own, so that what it starts can be ended with it
        prctl( PR_SET_PDEATHSIG, SIGKILL );
        signal( SIGPIPE, SIG_DFL );
        const int none = open( "/dev/null", O_RDONLY );
        if ( getppid() == self && !chdir( dir ) && dup2( tell ? in[0] : none, 0 ) == 0 && dup2( out[1], 1 ) == 1 && dup2( out[1], 2 ) == 2 )
            execl( "/bin/sh", "sh", "-c", command, (char *)nullptr );
        if ( write( failed[1], "x", 1 ) < 0 ) {}
        _exit( 127 );
    }
    shut( &out[1] );
    shut( &in[0] );
    shut( &failed[1] );
    char c;
    if ( pid > 0 && read( failed[0], &c, 1 ) == 1 ) { waitpid( pid, nullptr, 0 ); ok = false; }
    shut( &failed[0] );
    if ( pid < 0 || !ok ) { shut( &out[0] ); shut( &in[1] ); return OS_NO_START; }
    setpgid( pid, pid );                        // whichever of the two comes first
    char *buf = (char *)malloc( 1 << 16 );
    fcntl( out[0], F_SETFL, O_NONBLOCK );
    int status = 0;
    bool stopped = false, open = true, ended = false;
    for ( ;; )
    {
        if ( stop && *stop ) { stopped = true; break; }
        // It reads all it is told at the start before it says anything, so neither waits for the other.
        if ( const Str say = tell && !ended ? tell( user ) : Str{}; say.n ) write_all( in[1], say.p, (size_t)say.n );
        pollfd on = { out[0], POLLIN, 0 };
        if ( open ) poll( &on, 1, 1 );
        else os_sleep( 0.001 );
        ssize_t got = 0;
        if ( open && on.revents ) got = read( out[0], buf, 1 << 16 );
        if ( got > 0 ) { fn( user, buf, (int)got ); continue; }
        if ( open && on.revents && got == 0 ) open = false;
        // Once it has ended, and what it wrote just before that has been read.
        if ( ended ) break;
        ended = waitpid( pid, &status, WNOHANG ) == pid;
    }
    if ( stopped )
    {
        kill( -pid, SIGKILL );
        if ( !ended ) waitpid( pid, &status, 0 );
    }
    free( buf );
    shut( &out[0] );
    shut( &in[1] );
    return stopped ? OS_STOPPED : WIFSIGNALED( status ) ? 128 + WTERMSIG( status ) : WEXITSTATUS( status );
}
const char *os_crash_name( int code ) { return code > 128 ? strsignal( code - 128 ) : "it ended by itself"; }
struct Gather { Arena arena; Array<char> all; };
static void gather( void *user, const char *p, int n ) { Gather *g = (Gather *)user; for ( int i = 0; i < n; ++i ) push( &g->arena, &g->all, p[i] ); }

static bool on_path( const char *name )
{
    const char *p = getenv( "PATH" );
    for ( p = p ? p : "/usr/bin:/bin"; ; ++p )
    {
        const int n = (int)strcspn( p, ":" );
        char one[1200];
        snprintf( one, sizeof one, "%.*s/%s", n, p, name );
        if ( n && !access( one, X_OK ) ) return true;
        p += n;
        if ( !*p ) return false;
    }
}
const char *os_compiler_missing() { return "To run a model the composer needs a C++ compiler: install g++ or clang++, or name one in CXX."; }
void *os_compiler()
{
    const char *own = getenv( "CXX" );
    if ( own && *own ) return (void *)own;
    for ( const char *name : { "c++", "g++", "clang++" } ) if ( on_path( name ) ) return (void *)name;
    return nullptr;
}
Str os_build_command( Arena *a, void *compiler, const char *flags, const Array<Str>& links, const char *out )
{
    Str libs = str( "" );
    for ( int i = 0; i < links.count; ++i ) libs = str_fmt( a, "%s %s", libs.p, links[i].p );
    const char *cxx = (const char *)compiler;
    // The two at the same time. The flags are those of a generated build.sh, but for the last bit of speed.
    const Str each = str_fmt( a, "%s -std=c++20 -O1 -DNDEBUG -fPIC -fvisibility=hidden -DSE_BUILD_DLL %s", cxx, flags );
    return str_fmt( a, "%s -c model.cpp -o model.o & first=$!; %s -c model_c.cpp -o model_c.o; second=$?; wait $first && [ $second = 0 ] && %s -shared -o %s model.o model_c.o%s -lpthread -ldl", each.p, each.p, cxx, out, libs.p );
}

// ─── The desktop ─────────────────────────────────────────────────────────────

// The answer of a dialog, which is another program. Frames wait for it, as they do on Windows.
static bool ask( const char *command, char *out, int cap )
{
    Gather said = {};
    const bool was = g_os.in_frame;
    g_os.in_frame = true;
    const int code = os_run( command, "/", nullptr, nullptr, gather, &said );
    g_os.in_frame = was;
    push( &said.arena, &said.all, (char)0 );
    // What a toolkit has to complain about comes along with it. The answer is the line that is a path.
    const char *path = said.all.v;
    while ( *path && *path != '/' ) { path += strcspn( path, "\n" ); if ( *path ) ++path; }
    if ( out ) snprintf( out, cap, "%.*s", (int)strcspn( path, "\n" ), path );
    arena_free( &said.arena );
    return code == 0 && ( !out || *out );
}
static bool has_programs() { return on_path( "zenity" ) || on_path( "kdialog" ); }

// The desktop's dialog, and where there is none to be had PORTAL_NONE, for one of the programs to
// be tried. One that did not answer is not waited for again if there is a program.
static PortalAnswer ask_desktop( FileAsk ask, char *out, int cap )
{
    g_os.no_dialog = nullptr;
    ask.parent = g_os.window;
    const PortalAnswer got = g_portal_stuck && has_programs() ? PORTAL_NONE : portal_ask( ask, out, cap, &g_os.no_dialog );
    if ( got == PORTAL_NONE && !has_programs() ) g_os.no_dialog = "There is no file dialog here: install xdg-desktop-portal-gtk, or zenity.";
    return got;
}
static int is_press( Display *, XEvent *e, XPointer ) { return e->type == KeyPress || e->type == ButtonPress; }
// What was clicked and typed here while a dialog was up was not meant for the drawing.
static void forget_presses()
{
    XEvent e;
    XSync( g_os.display, 0 );
    while ( XCheckIfEvent( g_os.display, &e, is_press, nullptr ) ) {}
}

const char *os_dialog_missing() { return g_os.no_dialog; }
bool os_open_dialog( char *out, int cap )
{
    FileAsk f = {};
    f.title = "Open";
    f.filters[0] = { "Models and simulations (*.se, *.se-sim)", "*.se *.se-sim" };
    f.filters[1] = { "All files", "*" };
    const PortalAnswer got = ask_desktop( f, out, cap );
    bool ok = got == PORTAL_PICKED;
    if ( got == PORTAL_NONE && has_programs() )
        ok = ask( on_path( "zenity" ) ? "exec zenity --file-selection --title=Open --file-filter='Models and simulations (*.se, *.se-sim) | *.se *.se-sim' --file-filter='All files | *'"
                                      : "exec kdialog --title Open --getopenfilename . '*.se *.se-sim|Models and simulations (*.se, *.se-sim)'", out, cap );
    forget_presses();
    return ok;
}
bool os_folder_dialog( const char *dir, char *out, int cap )
{
    if ( g_os.fake_input ) { snprintf( out, cap, "%s", g_os.fake_save ); return out[0] != 0; }
    Arena a = {};
    FileAsk f = {};
    f.folder = true;
    f.title = "Pick a folder";
    f.dir = dir;
    const PortalAnswer got = ask_desktop( f, out, cap );
    bool ok = got == PORTAL_PICKED;
    if ( got == PORTAL_NONE && has_programs() )
        ok = ask( on_path( "zenity" ) ? str_fmt( &a, "exec zenity --file-selection --directory --title='Pick a folder' --filename=%s", os_quoted( &a, str_fmt( &a, "%s/", dir ).p ).p ).p
                                      : str_fmt( &a, "exec kdialog --title 'Pick a folder' --getexistingdirectory %s", os_quoted( &a, dir ).p ).p, out, cap );
    arena_free( &a );
    forget_presses();
    // An old portal does not know of folders, and has a file picked. It is the one that is in.
    struct stat is;
    if ( ok && !stat( out, &is ) && !S_ISDIR( is.st_mode ) ) if ( char *slash = strrchr( out, '/' ) ) slash[slash == out] = 0;
    return ok;
}

// Written without its ending, a name is not the file that the dialog looked for.
static bool add_ending( char *path, int cap, const char *end )
{
    const char *file = strrchr( path, '/' );
    if ( !file || strchr( file, '.' ) ) return false;
    strncat( path, end, (size_t)cap - strlen( path ) - 1 );
    return true;
}
static bool save_by_program( Arena *a, const char *from, const char *what, const char *end, char *out, int cap )
{
    if ( !has_programs() ) return false;
    const bool zenity = on_path( "zenity" );
    const Str path = os_quoted( a, from );
    const Str command = zenity ? str_fmt( a, "exec zenity --file-selection --save --confirm-overwrite --title=Save --filename=%s --file-filter='%s | *%s'", path.p, what, end )
                               : str_fmt( a, "exec kdialog --title Save --getsavefilename %s '*%s|%s'", path.p, end, what );
    if ( !ask( command.p, out, cap ) ) return false;
    if ( !add_ending( out, cap, end ) || !os_file_stamp( out ) ) return true;
    const Str text = os_quoted( a, str_fmt( a, "%s is there already. Replace it?", strrchr( out, '/' ) + 1 ).p );
    return ask( str_fmt( a, zenity ? "exec zenity --question --no-markup --text=%s" : "exec kdialog --yesno %s", text.p ).p, nullptr, 0 );
}
bool os_save_dialog( const char *dir, const char *name, char *out, int cap, bool sim )
{
    if ( g_os.fake_input ) { snprintf( out, cap, "%s", g_os.fake_save ); return out[0] != 0; }
    Arena a = {};
    const char *end = sim ? ".se-sim" : ".se", *what = sim ? "Simulations (*.se-sim)" : "Model files (*.se)";
    const Str whole = str_fmt( &a, "%s%s", name, *name && !strchr( name, '.' ) ? end : "" );
    FileAsk f = {};
    f.save = true;
    f.title = "Save";
    f.dir = dir;
    f.name = whole.p;
    f.filters[0] = { what, sim ? "*.se-sim" : "*.se" };
    PortalAnswer got;
    // The desktop has no question of ours to ask. With the whole name filled in, it asks its own.
    while ( ( got = ask_desktop( f, out, cap ) ) == PORTAL_PICKED && add_ending( out, cap, end ) && os_file_stamp( out ) )
    {
        const char *file = strrchr( out, '/' );
        f.dir = str_copy( &a, out, max_of( (int)( file - out ), 1 ) ).p;
        f.name = str_fmt( &a, "%s", file + 1 ).p;
        f.title = str_fmt( &a, "%s is there already: Save to replace it", f.name ).p;
    }
    const bool ok = got == PORTAL_NONE ? save_by_program( &a, str_fmt( &a, "%s%s%s", dir, *dir ? "/" : "", whole.p ).p, what, end, out, cap ) : got == PORTAL_PICKED;
    arena_free( &a );
    forget_presses();
    return ok;
}
void os_clipboard_get( Arena *a, Str *out )
{
    *out = {};
    Display *d = g_os.display;
    const Atom to = atom( "COMPOSER_PASTE" );
    XConvertSelection( d, atom( "CLIPBOARD" ), atom( "UTF8_STRING" ), to, g_os.window, CurrentTime );
    // The program that has it answers, or is stuck, and then there is nothing to paste.
    XEvent e;
    for ( const double end = os_time() + 0.5; os_time() < end; )
    {
        if ( XCheckTypedWindowEvent( d, g_os.window, SelectionNotify, &e ) )
        {
            if ( e.xselection.property == to ) *out = take_property( a, to );
            return;
        }
        pollfd on = { ConnectionNumber( d ), POLLIN, 0 };
        poll( &on, 1, 10 );
    }
}
void os_open_in_editor( const char *path )
{
    if ( g_os.fake_input ) { snprintf( g_os.edited, sizeof g_os.edited, "%s", path ); return; }
    // Forked twice, so that nobody has to wait for it.
    const pid_t pid = fork();
    if ( pid > 0 ) waitpid( pid, nullptr, 0 );
    if ( pid ) return;
    if ( fork() == 0 )
    {
        setsid();
        signal( SIGPIPE, SIG_DFL );
        execlp( "xdg-open", "xdg-open", path, (char *)nullptr );
    }
    _exit( 0 );
}

struct ThreadStart { ThreadFn *fn; void *arg; };
static void *thread_main( void *p )
{
    ThreadStart t = *(ThreadStart *)p;
    free( p );
    t.fn( t.arg );
    return nullptr;
}
void os_thread( ThreadFn *fn, void *arg )
{
    ThreadStart *t = (ThreadStart *)malloc( sizeof( ThreadStart ) );
    t->fn = fn;
    t->arg = arg;
    pthread_attr_t at;
    pthread_attr_init( &at );
    pthread_attr_setstacksize( &at, 8 << 20 );
    pthread_attr_setdetachstate( &at, PTHREAD_CREATE_DETACHED );
    pthread_t id;
    if ( pthread_create( &id, &at, thread_main, t ) ) free( t );
    pthread_attr_destroy( &at );
}
int os_input( char *out, int cap, bool wait )
{
    pollfd on = { 0, POLLIN, 0 };
    if ( !wait && poll( &on, 1, 0 ) <= 0 ) return 0;
    const ssize_t got = read( 0, out, (size_t)cap );
    return got > 0 ? (int)got : -1;
}
void  os_binary_out() {}
void *os_library( const char *path ) { return dlopen( path, RTLD_NOW | RTLD_LOCAL ); }
void *os_symbol( void *library, const char *name ) { return dlsym( library, name ); }

void os_fatal( const char *message )
{
    fprintf( stderr, "composer: %s\n", message );
    exit( 1 );
}
