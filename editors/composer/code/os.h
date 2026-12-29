#pragma once
// What the program needs from the operating system. One implementation per platform:
// os_win32.cpp and os_linux.cpp. Paths and text are UTF-8 on this side of the line.
#include "base.h"
#include <string>

enum Key
{
    KEY_NONE, KEY_ESC, KEY_ENTER, KEY_TAB, KEY_BACKSPACE, KEY_DELETE,
    KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN, KEY_HOME, KEY_END, KEY_PAGEUP, KEY_PAGEDOWN,
    KEY_F2, KEY_F5, KEY_A = 'A', KEY_Z = 'Z', KEY_0 = '0', KEY_9 = '9',
};
enum { MOUSE_LEFT, MOUSE_MIDDLE, MOUSE_RIGHT };
enum { MOD_CTRL = 1, MOD_SHIFT = 2, MOD_ALT = 4 };
enum OS_EventKind
{
    EV_KEY, EV_TEXT, EV_MOUSE_DOWN, EV_MOUSE_UP, EV_DOUBLE_CLICK, EV_WHEEL, EV_DROP_FILE, EV_BACK, EV_CLOSE,
};
struct OS_Event
{
    OS_EventKind kind;
    int   key;          // Key, or the mouse button
    int   mods;
    u32   text;         // EV_TEXT: a codepoint
    float wheel_x, wheel_y;
    char  path[1024];   // EV_DROP_FILE
};
enum Cursor { CURSOR_ARROW, CURSOR_HAND, CURSOR_TEXT, CURSOR_SIZE_X, CURSOR_SIZE_Y, CURSOR_MOVE };

typedef void FrameFn();
bool  os_window_open( const char *title, int w, int h, bool visible, FrameFn *frame );
void *os_window_handle();
void  os_window_title( const char *title );
void  os_window_size( int *w, int *h );
void  os_window_dark( bool dark );
void  os_window_show();
float os_window_scale();                    // 1 at 96 dpi
void  os_set_cursor( Cursor c );
V2    os_mouse();
bool  os_mouse_in_window();
bool  os_button_down( int button );
int   os_mods();

// Collects waiting events. With nothing waiting it sleeps up to `wait_ms`.
void  os_poll( int wait_ms );
int   os_event_count();
OS_Event *os_event( int i );
void  os_events_clear();
void  os_wake();                            // from any thread: ends the sleep above

double os_time();                           // seconds
void      os_sleep( double seconds );       // to a fraction of a millisecond
double    os_refresh_period();              // seconds from one display frame to the next
bool   os_same_path( const char *a, const char *b );
u64    os_file_stamp( const char *path );    // changes when the file does; 0 when there is none
bool   os_read_file( Arena *a, const char *path, Str *out );
bool   os_write_file( const char *path, const void *data, size_t n );
bool   os_replace_file( const char *path, const void *data, size_t n );    // all of it or, on failure, none
void   os_full_path( const char *path, char *out, int cap );               // absolute, with /
void   os_exe_dir( char *out, int cap );
void   os_make_dir( const char *path );
std::string os_home_dir();                  // the user's own folder, with / and none at the end
bool   os_open_dialog( char *out, int cap );
bool   os_save_dialog( const char *dir, const char *name, char *out, int cap, bool sim = false );      // asks before one that is there is replaced
bool   os_folder_dialog( const char *dir, char *out, int cap );            // a folder; begins in `dir`
const char *os_dialog_missing();           // after one that was not answered: why there was none to answer, or null
void   os_clipboard_get( Arena *a, Str *out );
void   os_open_in_editor( const char *path );
typedef void ThreadFn( void *arg );
void   os_thread( ThreadFn *fn, void *arg );
void   os_fatal( const char *message );

// Other programs, and models that have been built.
#ifdef _WIN32
#define OS_PLATFORM "windows"
#define OS_LIBRARY  ".dll"
#define OS_EXEC     ""
#else
#define OS_PLATFORM "linux"
#define OS_LIBRARY  ".so"
#define OS_EXEC     "exec "      // before the command of one program: in the shell's place, not under it
#endif
// Runs one in the folder `dir` with no window, handing over what it prints as it comes. Returns its
// exit code, OS_NO_START, or OS_STOPPED once `*stop` is set, which ends it and what it started.
// From any thread. `env`: from os_compiler, or null for the program's own.
enum { OS_NO_START = -1000001, OS_STOPPED = -1000002 };
typedef void OutputFn( void *user, const char *p, int n );
// What to tell it, asked for every millisecond or so. Empty: nothing now.
typedef Str  TellFn( void *user );
int    os_run( const char *command, const char *dir, void *env, volatile bool *stop, OutputFn *fn, void *user, TellFn *tell = nullptr );
int    os_input( char *out, int cap, bool wait );   // what this program is told: how many bytes, 0 for none yet, below 0 once there will be no more
Str    os_quoted( Arena *a, const char *path );         // for a command
const char *os_crash_name( int code );      // what os_run came back with, for a program that crashed
void  *os_compiler();                       // the surroundings the C++ compiler wants; null when there is none. Slow the first time
const char *os_compiler_missing();          // what to say then
// Makes the library `out` of model.cpp and model_c.cpp, in the folder it is run in.
Str    os_build_command( Arena *a, void *compiler, const char *flags, const Array<Str>& links, const char *out );
void   os_exe_path( char *out, int cap );
void   os_temp_dir( char *out, int cap );   // a folder of this process, made here
void   os_temp_clean( const char *dir );    // takes it away, with the files in it
void   os_binary_out();                     // what this program prints is not text
void  *os_library( const char *path );      // null when it does not load
void  *os_symbol( void *library, const char *name );
