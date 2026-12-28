#pragma once
// What the program needs from the operating system. One implementation per platform:
// os_win32.cpp now, an X11 one later. Paths and text are UTF-8 on this side of the line.
#include "base.h"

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
bool   os_open_dialog( char *out, int cap );
bool   os_save_dialog( const char *dir, const char *name, char *out, int cap );      // asks before one that is there is replaced
void   os_clipboard_get( Arena *a, Str *out );
void   os_open_in_editor( const char *path );
typedef void ThreadFn( void *arg );
void   os_thread( ThreadFn *fn, void *arg );
void   os_fatal( const char *message );
