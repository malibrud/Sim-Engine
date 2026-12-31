#pragma once
#include "os.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <fcntl.h>
#include <io.h>

struct OS_State
{
    HWND     window;
    FrameFn *frame;
    HCURSOR  cursor;
    OS_Event events[256];
    int      event_count;
    bool     in_frame;
    bool     fake_input;            // the tests move their own mouse
    V2       fake_mouse;
    int      fake_mods;
    char     fake_save[1024];       // and pick their own file; empty: Cancel
    char     edited[1024];          // and this is the last one their editor was asked to open
};
static OS_State g_os;

static void to_wide( const char *s, wchar_t *out, int cap )
{
    if ( !MultiByteToWideChar( CP_UTF8, 0, s, -1, out, cap ) ) out[0] = 0;
}
static void to_utf8( const wchar_t *s, char *out, int cap )
{
    if ( !WideCharToMultiByte( CP_UTF8, 0, s, -1, out, cap, nullptr, nullptr ) ) out[0] = 0;
}

int os_mods()
{
    if ( g_os.fake_input ) return g_os.fake_mods;
    int m = 0;
    if ( GetKeyState( VK_CONTROL ) < 0 ) m |= MOD_CTRL;
    if ( GetKeyState( VK_SHIFT ) < 0 )   m |= MOD_SHIFT;
    if ( GetKeyState( VK_MENU ) < 0 )    m |= MOD_ALT;
    return m;
}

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

static int key_from_vk( WPARAM vk )
{
    if ( ( vk >= 'A' && vk <= 'Z' ) || ( vk >= '0' && vk <= '9' ) ) return (int)vk;
    switch ( vk )
    {
        case VK_ESCAPE: return KEY_ESC;       case VK_RETURN: return KEY_ENTER;
        case VK_TAB:    return KEY_TAB;       case VK_BACK:   return KEY_BACKSPACE;
        case VK_DELETE: return KEY_DELETE;    case VK_LEFT:   return KEY_LEFT;
        case VK_RIGHT:  return KEY_RIGHT;     case VK_UP:     return KEY_UP;
        case VK_DOWN:   return KEY_DOWN;      case VK_HOME:   return KEY_HOME;
        case VK_END:    return KEY_END;       case VK_PRIOR:  return KEY_PAGEUP;
        case VK_NEXT:   return KEY_PAGEDOWN;  case VK_F5:     return KEY_F5;
        case VK_F2:     return KEY_F2;
    }
    return KEY_NONE;
}

static void button_event( OS_EventKind kind, int button )
{
    add_event( kind )->key = button;
    if ( kind == EV_MOUSE_UP ) { if ( !( GetKeyState( VK_LBUTTON ) < 0 || GetKeyState( VK_MBUTTON ) < 0 || GetKeyState( VK_RBUTTON ) < 0 ) ) ReleaseCapture(); }
    else SetCapture( g_os.window );
}

static LRESULT CALLBACK window_proc( HWND w, UINT msg, WPARAM wp, LPARAM lp )
{
    switch ( msg )
    {
        case WM_CLOSE:   add_event( EV_CLOSE ); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT:
            ValidateRect( w, nullptr );
            // Windows runs its own loop while a window edge is dragged, so frames have to
            // come from here for the content to follow the edge.
            if ( g_os.frame && !g_os.in_frame ) { g_os.in_frame = true; g_os.frame(); g_os.in_frame = false; }
            return 0;
        case WM_SIZE: InvalidateRect( w, nullptr, FALSE ); return 0;
        case WM_DPICHANGED:
        {
            RECT *r = (RECT *)lp;
            SetWindowPos( w, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE );
            return 0;
        }
        case WM_SETCURSOR:
            if ( LOWORD( lp ) == HTCLIENT ) { SetCursor( g_os.cursor ); return TRUE; }
            break;
        case WM_SYSKEYDOWN:
            if ( wp == VK_LEFT ) { add_event( EV_BACK ); return 0; }
            break;
        case WM_SYSCHAR: return 0;
        case WM_KEYDOWN: { int k = key_from_vk( wp ); if ( k ) add_event( EV_KEY )->key = k; return 0; }
        case WM_CHAR:    if ( wp >= 32 && wp != 127 ) add_event( EV_TEXT )->text = (u32)wp; return 0;
        case WM_LBUTTONDOWN:   button_event( EV_MOUSE_DOWN, MOUSE_LEFT );   return 0;
        case WM_LBUTTONUP:     button_event( EV_MOUSE_UP, MOUSE_LEFT );     return 0;
        case WM_LBUTTONDBLCLK: button_event( EV_MOUSE_DOWN, MOUSE_LEFT ); add_event( EV_DOUBLE_CLICK ); return 0;
        case WM_MBUTTONDOWN:   button_event( EV_MOUSE_DOWN, MOUSE_MIDDLE ); return 0;
        case WM_MBUTTONUP:     button_event( EV_MOUSE_UP, MOUSE_MIDDLE );   return 0;
        case WM_RBUTTONDOWN:   button_event( EV_MOUSE_DOWN, MOUSE_RIGHT );  return 0;
        case WM_RBUTTONUP:     button_event( EV_MOUSE_UP, MOUSE_RIGHT );    return 0;
        case WM_XBUTTONDOWN:   if ( HIWORD( wp ) == XBUTTON1 ) add_event( EV_BACK ); return TRUE;
        case WM_MOUSEWHEEL:    add_event( EV_WHEEL )->wheel_y = GET_WHEEL_DELTA_WPARAM( wp ) / 120.f; return 0;
        case WM_MOUSEHWHEEL:   add_event( EV_WHEEL )->wheel_x = GET_WHEEL_DELTA_WPARAM( wp ) / 120.f; return 0;
        case WM_DROPFILES:
        {
            wchar_t path[1024];
            if ( DragQueryFileW( (HDROP)wp, 0, path, 1024 ) ) to_utf8( path, add_event( EV_DROP_FILE )->path, 1024 );
            DragFinish( (HDROP)wp );
            return 0;
        }
    }
    return DefWindowProcW( w, msg, wp, lp );
}

bool os_window_open( const char *title, int w, int h, bool visible, FrameFn *frame )
{
    SetProcessDpiAwarenessContext( DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 );
    HINSTANCE inst = GetModuleHandleW( nullptr );
    WNDCLASSW wc = {};
    wc.style         = CS_DBLCLKS;
    wc.lpfnWndProc   = window_proc;
    wc.hInstance     = inst;
    wc.hCursor       = LoadCursorW( nullptr, IDC_ARROW );
    wc.hIcon         = LoadIconW( nullptr, IDI_APPLICATION );
    wc.lpszClassName = L"se_composer";
    if ( !RegisterClassW( &wc ) ) return false;

    wchar_t wide[256];
    to_wide( title, wide, 256 );
    float scale = GetDpiForSystem() / 96.f;
    RECT r = { 0, 0, (LONG)( w * scale ), (LONG)( h * scale ) };
    if ( visible )
    {
        RECT work;
        SystemParametersInfoW( SPI_GETWORKAREA, 0, &work, 0 );
        r.right  = min_of( r.right, (LONG)( ( work.right - work.left ) * 0.95f ) );
        r.bottom = min_of( r.bottom, (LONG)( ( work.bottom - work.top ) * 0.92f ) );
    }
    AdjustWindowRectExForDpi( &r, WS_OVERLAPPEDWINDOW, FALSE, 0, GetDpiForSystem() );
    g_os.cursor = wc.hCursor;
    g_os.window = CreateWindowExW( 0, wc.lpszClassName, wide, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                                   r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr );
    if ( !g_os.window ) return false;
    DragAcceptFiles( g_os.window, TRUE );
    g_os.frame = frame;
    return true;
}
void *os_window_handle() { return g_os.window; }
void  os_window_show()   { ShowWindow( g_os.window, SW_SHOW ); }
void  os_window_title( const char *t ) { wchar_t w[512]; to_wide( t, w, 512 ); SetWindowTextW( g_os.window, w ); }
void  os_window_size( int *w, int *h ) { RECT r; GetClientRect( g_os.window, &r ); *w = r.right; *h = r.bottom; }
void  os_window_dark( bool dark ) { BOOL on = dark; DwmSetWindowAttribute( g_os.window, 20 /* immersive dark mode */, &on, sizeof on ); }
float os_window_scale()  { return GetDpiForWindow( g_os.window ) / 96.f; }

void os_set_cursor( Cursor c )
{
    LPCWSTR id = c == CURSOR_HAND ? IDC_HAND : c == CURSOR_TEXT ? IDC_IBEAM : c == CURSOR_SIZE_X ? IDC_SIZEWE
               : c == CURSOR_SIZE_Y ? IDC_SIZENS : c == CURSOR_MOVE ? IDC_SIZEALL : IDC_ARROW;
    HCURSOR h = LoadCursorW( nullptr, id );
    if ( h == g_os.cursor ) return;
    g_os.cursor = h;
    if ( os_mouse_in_window() ) SetCursor( h );
}
V2 os_mouse()
{
    if ( g_os.fake_input ) return g_os.fake_mouse;
    POINT p;
    GetCursorPos( &p );
    ScreenToClient( g_os.window, &p );
    return { (float)p.x, (float)p.y };
}
bool os_mouse_in_window()
{
    if ( g_os.fake_input ) return true;
    POINT p;
    GetCursorPos( &p );
    if ( WindowFromPoint( p ) != g_os.window ) return false;
    ScreenToClient( g_os.window, &p );
    RECT r;
    GetClientRect( g_os.window, &r );
    return PtInRect( &r, p );
}
bool os_button_down( int b ) { return GetKeyState( b == MOUSE_LEFT ? VK_LBUTTON : b == MOUSE_MIDDLE ? VK_MBUTTON : VK_RBUTTON ) < 0; }

void os_poll( int wait_ms )
{
    if ( wait_ms > 0 ) MsgWaitForMultipleObjectsEx( 0, nullptr, wait_ms, QS_ALLINPUT, MWMO_INPUTAVAILABLE );
    MSG m;
    while ( PeekMessageW( &m, nullptr, 0, 0, PM_REMOVE ) )
    {
        TranslateMessage( &m );
        DispatchMessageW( &m );
    }
}
int       os_event_count()  { return g_os.event_count; }
OS_Event *os_event( int i ) { return &g_os.events[i]; }
void      os_events_clear() { g_os.event_count = 0; }
void      os_wake()         { PostMessageW( g_os.window, WM_NULL, 0, 0 ); }

double os_time()
{
    static LARGE_INTEGER freq;
    if ( !freq.QuadPart ) QueryPerformanceFrequency( &freq );
    LARGE_INTEGER t;
    QueryPerformanceCounter( &t );
    return (double)t.QuadPart / (double)freq.QuadPart;
}
void os_sleep( double seconds )
{
    static HANDLE timer = CreateWaitableTimerExW( nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS );
    if ( !timer || seconds <= 0 ) return;       // before Windows 10 1803: no fine timer, no sleep
    LARGE_INTEGER due;
    due.QuadPart = -(LONGLONG)( seconds * 1e7 );
    if ( SetWaitableTimer( timer, &due, 0, nullptr, nullptr, FALSE ) ) WaitForSingleObject( timer, 100 );
}
double os_refresh_period()
{
    DWM_TIMING_INFO t = {};
    t.cbSize = sizeof t;
    LARGE_INTEGER freq;
    QueryPerformanceFrequency( &freq );
    if ( FAILED( DwmGetCompositionTimingInfo( nullptr, &t ) ) || !t.qpcRefreshPeriod ) return 1 / 60.0;
    return clamp_of( (double)t.qpcRefreshPeriod / freq.QuadPart, 0.002, 0.05 );
}
bool os_same_path( const char *a, const char *b )
{
    char x[1024], y[1024];
    wchar_t p[1024], q[1024];
    os_full_path( a, x, sizeof x );
    os_full_path( b, y, sizeof y );
    to_wide( x, p, 1024 );
    to_wide( y, q, 1024 );
    return CompareStringOrdinal( p, -1, q, -1, TRUE ) == CSTR_EQUAL;
}
u64 os_file_stamp( const char *path )
{
    wchar_t w[1024];
    to_wide( path, w, 1024 );
    WIN32_FILE_ATTRIBUTE_DATA d;
    if ( !GetFileAttributesExW( w, GetFileExInfoStandard, &d ) ) return 0;
    // The clock behind file times ticks every few milliseconds, so two quick saves can share a
    // time. The size tells most of those apart.
    u64 time = ( (u64)d.ftLastWriteTime.dwHighDateTime << 32 ) | d.ftLastWriteTime.dwLowDateTime;
    return ( time ^ ( (u64)d.nFileSizeLow * 0x9e3779b97f4a7c15ull ) ) | 1;
}
bool os_read_file( Arena *a, const char *path, Str *out )
{
    wchar_t w[1024];
    to_wide( path, w, 1024 );
    HANDLE f = CreateFileW( w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr );
    if ( f == INVALID_HANDLE_VALUE ) return false;
    DWORD n = GetFileSize( f, nullptr ), got = 0;
    char *p = (char *)arena_push( a, (size_t)n + 1 );
    BOOL ok = ReadFile( f, p, n, &got, nullptr );
    CloseHandle( f );
    *out = { p, (int)got };
    return ok != 0;
}
bool os_write_file( const char *path, const void *data, size_t n )
{
    wchar_t w[1024];
    to_wide( path, w, 1024 );
    HANDLE f = CreateFileW( w, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr );
    if ( f == INVALID_HANDLE_VALUE ) return false;
    DWORD put = 0;
    BOOL ok = WriteFile( f, data, (DWORD)n, &put, nullptr );
    CloseHandle( f );
    return ok && put == n;
}
// Written beside it and swapped in, so a full disk or a crash cannot leave half a model.
bool os_replace_file( const char *path, const void *data, size_t n )
{
    char beside[1100];
    snprintf( beside, sizeof beside, "%s.composer-tmp", path );
    wchar_t to[1024], from[1100];
    to_wide( path, to, 1024 );
    to_wide( beside, from, 1100 );
    DWORD attr = GetFileAttributesW( to );
    if ( attr != INVALID_FILE_ATTRIBUTES && ( attr & FILE_ATTRIBUTE_READONLY ) ) return false;
    if ( !os_write_file( beside, data, n ) ) { DeleteFileW( from ); return false; }
    // ReplaceFile keeps the old file's attributes and permissions.
    if ( ReplaceFileW( to, from, nullptr, REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr ) ) return true;
    if ( MoveFileExW( from, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH ) ) return true;
    DeleteFileW( from );
    return false;
}
void os_full_path( const char *path, char *out, int cap )
{
    wchar_t w[1024], full[1024];
    to_wide( path, w, 1024 );
    if ( !GetFullPathNameW( w, 1024, full, nullptr ) ) { snprintf( out, cap, "%s", path ); return; }
    to_utf8( full, out, cap );
    for ( char *c = out; *c; ++c ) if ( *c == '\\' ) *c = '/';
}
void os_make_dir( const char *path ) { wchar_t w[1024]; to_wide( path, w, 1024 ); CreateDirectoryW( w, nullptr ); }
std::string os_home_dir()
{
    wchar_t w[1024];
    const DWORD n = GetEnvironmentVariableW( L"USERPROFILE", w, 1024 );
    if ( !n || n >= 1024 ) return "C:";
    char out[1024];
    to_utf8( w, out, sizeof out );
    for ( char *c = out; *c; ++c ) if ( *c == '\\' ) *c = '/';
    return out;
}
void os_exe_dir( char *out, int cap )
{
    wchar_t w[1024];
    GetModuleFileNameW( nullptr, w, 1024 );
    to_utf8( w, out, cap );
    for ( char *c = out; *c; ++c ) if ( *c == '\\' ) *c = '/';
    char *slash = strrchr( out, '/' );
    if ( slash ) *slash = 0;
}
// A dialog runs a loop of its own, and is asked for in the middle of a frame: no other may begin.
static bool file_dialog( BOOL ( WINAPI *ask )( OPENFILENAMEW * ), OPENFILENAMEW *o )
{
    const bool was = g_os.in_frame;
    g_os.in_frame = true;
    const bool ok = ask( o ) != 0;
    g_os.in_frame = was;
    return ok;
}
bool os_open_dialog( char *out, int cap )
{
    wchar_t path[1024] = L"";
    OPENFILENAMEW o = {};
    o.lStructSize = sizeof o;
    o.hwndOwner   = g_os.window;
    o.lpstrFilter = L"Models and simulations (*.se, *.se-sim)\0*.se;*.se-sim\0All files\0*.*\0";
    o.lpstrFile   = path;
    o.nMaxFile    = 1024;
    o.Flags       = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    if ( !file_dialog( GetOpenFileNameW, &o ) ) return false;
    to_utf8( path, out, cap );
    return true;
}
bool os_save_dialog( const char *dir, const char *name, char *out, int cap, bool sim )
{
    if ( g_os.fake_input ) { snprintf( out, cap, "%s", g_os.fake_save ); return out[0] != 0; }
    wchar_t path[1024] = L"", in[1024] = L"";
    to_wide( name, path, 1024 );
    to_wide( dir, in, 1024 );
    for ( wchar_t *c = in; *c; ++c ) if ( *c == '/' ) *c = '\\';
    OPENFILENAMEW o = {};
    o.lStructSize = sizeof o;
    o.hwndOwner   = g_os.window;
    o.lpstrFilter = sim ? L"Simulations (*.se-sim)\0*.se-sim\0" : L"Model files (*.se)\0*.se\0";
    o.lpstrDefExt = sim ? L"se-sim" : L"se";
    o.lpstrFile   = path;
    o.nMaxFile    = 1024;
    o.lpstrInitialDir = in[0] ? in : nullptr;
    o.Flags       = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
    if ( !file_dialog( GetSaveFileNameW, &o ) ) return false;
    to_utf8( path, out, cap );
    return true;
}
bool os_folder_dialog( const char *dir, char *out, int cap )
{
    if ( g_os.fake_input ) { snprintf( out, cap, "%s", g_os.fake_save ); return out[0] != 0; }
    const bool was = g_os.in_frame;
    g_os.in_frame = true;
    const HRESULT com = CoInitializeEx( nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE );
    IFileOpenDialog *ask = nullptr;
    IShellItem *item = nullptr;
    wchar_t *path = nullptr;
    bool ok = false;
    if ( SUCCEEDED( CoCreateInstance( __uuidof( FileOpenDialog ), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS( &ask ) ) ) )
    {
        wchar_t in[1024];
        to_wide( dir, in, 1024 );
        for ( wchar_t *c = in; *c; ++c ) if ( *c == '/' ) *c = '\\';
        ask->SetOptions( FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR );
        if ( in[0] && SUCCEEDED( SHCreateItemFromParsingName( in, nullptr, IID_PPV_ARGS( &item ) ) ) ) { ask->SetFolder( item ); item->Release(); item = nullptr; }
        if ( SUCCEEDED( ask->Show( g_os.window ) ) && SUCCEEDED( ask->GetResult( &item ) ) && SUCCEEDED( item->GetDisplayName( SIGDN_FILESYSPATH, &path ) ) )
        {
            to_utf8( path, out, cap );
            ok = true;
        }
        CoTaskMemFree( path );
        if ( item ) item->Release();
        ask->Release();
    }
    if ( SUCCEEDED( com ) ) CoUninitialize();
    g_os.in_frame = was;
    return ok;
}
const char *os_dialog_missing() { return nullptr; }
void os_clipboard_get( Arena *a, Str *out )
{
    *out = {};
    if ( !OpenClipboard( g_os.window ) ) return;
    if ( HANDLE h = GetClipboardData( CF_UNICODETEXT ) )
    {
        const wchar_t *w = (const wchar_t *)GlobalLock( h );
        int n = w ? WideCharToMultiByte( CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr ) : 0;
        if ( n > 0 )
        {
            char *p = (char *)arena_push( a, n );
            to_utf8( w, p, n );
            *out = { p, n - 1 };
        }
        GlobalUnlock( h );
    }
    CloseClipboard();
}
void os_open_in_editor( const char *path )
{
    if ( g_os.fake_input ) { snprintf( g_os.edited, sizeof g_os.edited, "%s", path ); return; }
    wchar_t w[1024];
    to_wide( path, w, 1024 );
    ShellExecuteW( g_os.window, L"open", w, nullptr, nullptr, SW_SHOWNORMAL );
}

struct ThreadStart { ThreadFn *fn; void *arg; };
static DWORD WINAPI thread_main( void *p )
{
    ThreadStart t = *(ThreadStart *)p;
    free( p );
    t.fn( t.arg );
    return 0;
}
void os_thread( ThreadFn *fn, void *arg )
{
    ThreadStart *t = (ThreadStart *)malloc( sizeof( ThreadStart ) );
    t->fn = fn;
    t->arg = arg;
    if ( HANDLE h = CreateThread( nullptr, 8 << 20, thread_main, t, 0, nullptr ) ) CloseHandle( h );
}
// ─── Other programs ──────────────────────────────────────────────────────────

int os_run( const char *command, const char *dir, void *env, volatile bool *stop, OutputFn *fn, void *user, TellFn *tell )
{
    wchar_t *line = (wchar_t *)calloc( 32768, sizeof( wchar_t ) ), in[1024];
    to_wide( command, line, 32768 );
    to_wide( dir, in, 1024 );
    SECURITY_ATTRIBUTES share = { sizeof share, nullptr, TRUE };
    HANDLE read = nullptr, write = nullptr, told = nullptr, telling = nullptr;
    // In a job, so that what it starts itself ends with it, and all of it with the composer.
    HANDLE job = CreateJobObjectW( nullptr, nullptr );
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit = {};
    limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject( job, JobObjectExtendedLimitInformation, &limit, sizeof limit );
    STARTUPINFOW start = {};
    start.cb = sizeof start;
    PROCESS_INFORMATION p = {};
    BOOL ok = CreatePipe( &read, &write, &share, 1 << 20 );
    if ( ok && tell && ( ok = CreatePipe( &told, &telling, &share, 1 << 20 ) ) != 0 ) SetHandleInformation( telling, HANDLE_FLAG_INHERIT, 0 );
    if ( ok )
    {
        SetHandleInformation( read, HANDLE_FLAG_INHERIT, 0 );
        start.hStdInput = told;
        start.dwFlags = STARTF_USESTDHANDLES;
        start.hStdOutput = start.hStdError = write;
        ok = CreateProcessW( nullptr, line, nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT, env, in, &start, &p );
    }
    free( line );
    if ( write ) CloseHandle( write );
    if ( told ) CloseHandle( told );
    if ( !ok ) { if ( telling ) CloseHandle( telling ); if ( read ) CloseHandle( read ); CloseHandle( job ); return OS_NO_START; }
    AssignProcessToJobObject( job, p.hProcess );
    ResumeThread( p.hThread );
    char *buf = (char *)malloc( 1 << 16 );
    DWORD code = 0;
    bool stopped = false;
    for ( ;; )
    {
        if ( stop && *stop ) { stopped = true; break; }
        // It reads all it is told at the start before it says anything, so neither waits for the other.
        if ( const Str say = tell ? tell( user ) : Str{}; say.n ) { DWORD sent = 0; WriteFile( telling, say.p, (DWORD)say.n, &sent, nullptr ); }
        DWORD waiting = 0, got = 0;
        const bool open = PeekNamedPipe( read, nullptr, 0, nullptr, &waiting, nullptr ) != 0;
        if ( waiting && ReadFile( read, buf, min_of( waiting, (DWORD)1 << 16 ), &got, nullptr ) && got ) { fn( user, buf, (int)got ); continue; }
        if ( !open || WaitForSingleObject( p.hProcess, 1 ) == WAIT_OBJECT_0 )
        {
            // Whatever it wrote just before it ended.
            while ( PeekNamedPipe( read, nullptr, 0, nullptr, &waiting, nullptr ) && waiting && ReadFile( read, buf, min_of( waiting, (DWORD)1 << 16 ), &got, nullptr ) && got ) fn( user, buf, (int)got );
            if ( WaitForSingleObject( p.hProcess, 1 ) == WAIT_OBJECT_0 ) break;
        }
    }
    if ( stopped ) { TerminateJobObject( job, 1 ); WaitForSingleObject( p.hProcess, 2000 ); }
    GetExitCodeProcess( p.hProcess, &code );
    free( buf );
    CloseHandle( read );
    if ( telling ) CloseHandle( telling );
    CloseHandle( p.hThread );
    CloseHandle( p.hProcess );
    CloseHandle( job );
    return stopped ? OS_STOPPED : (int)code;
}
Str os_quoted( Arena *a, const char *path ) { return str_fmt( a, "\"%s\"", path ); }
const char *os_crash_name( int code ) { static char s[16]; snprintf( s, sizeof s, "0x%08x", (unsigned)code ); return s; }
struct Gather { Arena arena; Array<char> all; };
static void gather( void *user, const char *p, int n ) { Gather *g = (Gather *)user; for ( int i = 0; i < n; ++i ) push( &g->arena, &g->all, p[i] ); }
void *os_compiler()
{
    static wchar_t *found;          // one thread at a time asks, the one that builds
    if ( found ) return found;
    wchar_t at[1024];
    char tool[1100], command[2400];
    if ( SearchPathW( nullptr, L"cl.exe", nullptr, 1024, at, nullptr ) && GetEnvironmentVariableW( L"INCLUDE", nullptr, 0 ) )
    {
        // Started from a developer's prompt, which has it all.
        const wchar_t *env = GetEnvironmentStringsW();
        size_t n = 0;
        while ( env[n] || env[n + 1] ) ++n;
        found = (wchar_t *)calloc( n + 2, sizeof( wchar_t ) );
        memcpy( found, env, ( n + 2 ) * sizeof( wchar_t ) );
        return found;
    }
    if ( !ExpandEnvironmentStringsW( L"%ProgramFiles(x86)%\\Microsoft Visual Studio\\Installer\\vswhere.exe", at, 1024 ) ) return nullptr;
    to_utf8( at, tool, sizeof tool );
    if ( !os_file_stamp( tool ) ) return nullptr;
    Gather where = {}, vars = {};
    snprintf( command, sizeof command, "\"%s\" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath -utf8", tool );
    os_run( command, "C:/", nullptr, nullptr, gather, &where );
    push( &where.arena, &where.all, (char)0 );
    where.all.v[strcspn( where.all.v, "\r\n" )] = 0;
    if ( where.all.v[0] )
    {
        // `/u` has cmd's own commands, `set` among them, write UTF-16.
        snprintf( command, sizeof command, "cmd /u /d /s /c \"call \"%s\\VC\\Auxiliary\\Build\\vcvars64.bat\" >nul 2>&1 && set\"", where.all.v );
        if ( os_run( command, "C:/", nullptr, nullptr, gather, &vars ) == 0 && vars.all.count > 100 )
        {
            const wchar_t *w = (const wchar_t *)vars.all.v;
            const int n = vars.all.count / 2;
            wchar_t *env = (wchar_t *)calloc( (size_t)n + 2, sizeof( wchar_t ) );
            int to = 0;
            for ( int i = 0; i < n; ++i )
            {
                if ( w[i] == L'\r' ) continue;
                if ( w[i] == L'\n' ) { if ( to && env[to - 1] ) env[to++] = 0; continue; }
                env[to++] = w[i];
            }
            found = env;
        }
    }
    arena_free( &where.arena );
    arena_free( &vars.arena );
    return found;
}
const char *os_compiler_missing() { return "To run a model the composer needs a C++ compiler: Visual Studio with \"Desktop development with C++\"."; }
Str os_build_command( Arena *a, void *, const char *flags, const Array<Str>& links, const char *out )
{
    Str libs = str( "" );
    for ( int i = 0; i < links.count; ++i ) libs = str_fmt( a, "%s %s", libs.p, links[i].p );
    // /O1: a third of the time of a run without it, for half a second more here.
    return str_fmt( a, "cmd /d /s /c \"cl /nologo /std:c++20 /EHsc /permissive- /utf-8 /MD /O1 /MP /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /LD /DSE_BUILD_DLL%s model.cpp model_c.cpp /Fe:%s /link /INCREMENTAL:NO%s\"", flags, out, libs.p );
}
void os_exe_path( char *out, int cap )
{
    wchar_t w[1024];
    GetModuleFileNameW( nullptr, w, 1024 );
    to_utf8( w, out, cap );
}
void os_temp_dir( char *out, int cap )
{
    wchar_t w[900];
    char temp[900];
    GetTempPathW( 900, w );
    to_utf8( w, temp, sizeof temp );
    for ( char *c = temp; *c; ++c ) if ( *c == '\\' ) *c = '/';
    snprintf( out, cap, "%ssim-composer-%lu", temp, GetCurrentProcessId() );
    to_wide( out, w, 900 );
    CreateDirectoryW( w, nullptr );
}
void os_temp_clean( const char *dir )
{
    char all[1100], one[1400];
    wchar_t w[1400];
    if ( !strstr( dir, "/sim-composer-" ) ) return;         // only ever one of ours
    snprintf( all, sizeof all, "%s/*", dir );
    to_wide( all, w, 1100 );
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileW( w, &f );
    for ( BOOL more = h != INVALID_HANDLE_VALUE; more; more = FindNextFileW( h, &f ) )
    {
        if ( f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ) continue;
        char name[300 * 3];
        to_utf8( f.cFileName, name, sizeof name );
        snprintf( one, sizeof one, "%s/%s", dir, name );
        to_wide( one, w, 1400 );
        DeleteFileW( w );
    }
    if ( h != INVALID_HANDLE_VALUE ) FindClose( h );
    to_wide( dir, w, 1400 );
    RemoveDirectoryW( w );
}
int os_input( char *out, int cap, bool wait )
{
    HANDLE in = GetStdHandle( STD_INPUT_HANDLE );
    DWORD waiting = 0, got = 0;
    if ( !wait && !PeekNamedPipe( in, nullptr, 0, nullptr, &waiting, nullptr ) ) return -1;
    if ( !wait && !waiting ) return 0;
    return ReadFile( in, out, (DWORD)cap, &got, nullptr ) && got ? (int)got : -1;
}
void os_binary_out() { _setmode( _fileno( stdout ), _O_BINARY ); }
void *os_library( const char *path )
{
    wchar_t w[1024];
    to_wide( path, w, 1024 );
    SetErrorMode( SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX );     // no box on the screen when a model crashes
    return (void *)LoadLibraryW( w );
}
void *os_symbol( void *library, const char *name ) { return (void *)GetProcAddress( (HMODULE)library, name ); }

void os_fatal( const char *message )
{
    wchar_t w[1024];
    to_wide( message, w, 1024 );
    MessageBoxW( g_os.window, w, L"Composer", MB_ICONERROR );
    ExitProcess( 1 );
}
