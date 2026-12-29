#pragma once
// Types and small helpers every other file uses. Nothing here knows about the OS, the GPU
// or the model language.
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t  u8;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int64_t  i64;

template<typename T> T    min_of( T a, T b )         { return a < b ? a : b; }
template<typename T> T    max_of( T a, T b )         { return a > b ? a : b; }
template<typename T> T    clamp_of( T v, T lo, T hi ) { return v < lo ? lo : v > hi ? hi : v; }
template<typename T> void swap_of( T& a, T& b )      { T t = a; a = b; b = t; }

// ─── Geometry ────────────────────────────────────────────────────────────────

struct V2 { float x, y; };
inline V2 operator+( V2 a, V2 b )    { return { a.x + b.x, a.y + b.y }; }
inline V2 operator-( V2 a, V2 b )    { return { a.x - b.x, a.y - b.y }; }
inline V2 operator*( V2 a, float s ) { return { a.x * s, a.y * s }; }

// The length of the way from one to the other along the axes, which is how wires go.
inline float manhattan( V2 a, V2 b ) { return fabsf( a.x - b.x ) + fabsf( a.y - b.y ); }

struct Rect { float x0, y0, x1, y1; };
inline float rect_w( Rect r )              { return r.x1 - r.x0; }
inline float rect_h( Rect r )              { return r.y1 - r.y0; }
inline V2    rect_mid( Rect r )            { return { ( r.x0 + r.x1 ) * 0.5f, ( r.y0 + r.y1 ) * 0.5f }; }
inline Rect  rect_of( V2 a, V2 b )         { return { min_of( a.x, b.x ), min_of( a.y, b.y ), max_of( a.x, b.x ), max_of( a.y, b.y ) }; }
inline Rect  rect_around( V2 p, float d )  { return { p.x - d * 0.5f, p.y - d * 0.5f, p.x + d * 0.5f, p.y + d * 0.5f }; }
inline Rect  rect_grow( Rect r, float d )  { return { r.x0 - d, r.y0 - d, r.x1 + d, r.y1 + d }; }
inline bool  rect_has( Rect r, V2 p )      { return p.x >= r.x0 && p.x < r.x1 && p.y >= r.y0 && p.y < r.y1; }
inline bool  rect_touch( Rect a, Rect b )  { return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1; }
inline Rect  rect_clip( Rect a, Rect b )
{
    Rect r = { max_of( a.x0, b.x0 ), max_of( a.y0, b.y0 ), min_of( a.x1, b.x1 ), min_of( a.y1, b.y1 ) };
    if ( r.x1 < r.x0 ) r.x1 = r.x0;
    if ( r.y1 < r.y0 ) r.y1 = r.y0;
    return r;
}

// ─── Color: 0xRRGGBBAA, as it is written in a theme file ─────────────────────

typedef u32 Color;
inline Color color_fade( Color c, float a )
{
    u32 alpha = (u32)( ( c & 0xff ) * clamp_of( a, 0.f, 1.f ) + 0.5f );
    return ( c & 0xffffff00 ) | alpha;
}
inline Color color_mix( Color a, Color b, float t )
{
    t = clamp_of( t, 0.f, 1.f );
    Color out = 0;
    for ( int s = 0; s < 32; s += 8 )
    {
        float x = (float)( ( a >> s ) & 0xff ), y = (float)( ( b >> s ) & 0xff );
        out |= (u32)( x + ( y - x ) * t + 0.5f ) << s;
    }
    return out;
}

// ─── Arena ───────────────────────────────────────────────────────────────────
// Everything with a shared lifetime (a frame, an open document) comes from one arena and is
// freed at once. Blocks are chained, so pointers never move.

struct ArenaBlock { ArenaBlock *prev; size_t cap, used; };
struct Arena      { ArenaBlock *top; };

inline void *arena_push( Arena *a, size_t size )
{
    size = ( size + 15 ) & ~(size_t)15;
    if ( !a->top || a->top->used + size > a->top->cap )
    {
        size_t cap = max_of( size, (size_t)256 * 1024 );
        ArenaBlock *b = (ArenaBlock *)malloc( sizeof( ArenaBlock ) + 16 + cap );
        b->prev = a->top;
        b->cap  = cap;
        b->used = 0;
        a->top  = b;
    }
    u8 *base = (u8 *)( ( (uintptr_t)( a->top + 1 ) + 15 ) & ~(uintptr_t)15 );
    void *p = base + a->top->used;
    a->top->used += size;
    memset( p, 0, size );
    return p;
}
template<typename T> T *push_array( Arena *a, int count ) { return (T *)arena_push( a, sizeof( T ) * max_of( count, 1 ) ); }     // zeroed
inline void arena_free( Arena *a )
{
    while ( a->top ) { ArenaBlock *b = a->top; a->top = b->prev; free( b ); }
}
// Back to empty, keeping one block so a per-frame arena stops calling malloc.
inline void arena_reset( Arena *a )
{
    while ( a->top && a->top->prev ) { ArenaBlock *b = a->top; a->top = b->prev; free( b ); }
    if ( a->top ) a->top->used = 0;
}

// ─── Growable array in an arena. Plain data only. ────────────────────────────

template<typename T> struct Array
{
    T  *v;
    int count, cap;
    T&       operator[]( int i )       { return v[i]; }
    const T& operator[]( int i ) const { return v[i]; }
};
template<typename T> T *push( Arena *a, Array<T> *arr, T item )
{
    if ( arr->count == arr->cap )
    {
        int cap = arr->cap ? arr->cap * 2 : 8;
        T *v = (T *)arena_push( a, sizeof( T ) * cap );
        if ( arr->count ) memcpy( v, arr->v, sizeof( T ) * arr->count );
        arr->v   = v;
        arr->cap = cap;
    }
    arr->v[arr->count] = item;
    return &arr->v[arr->count++];
}

// ─── Strings: pointer and length, always zero terminated when from an arena ──

struct Str { const char *p; int n; };
inline Str  str( const char *s )     { return { s, s ? (int)strlen( s ) : 0 }; }
inline bool str_eq( Str a, Str b )   { return a.n == b.n && ( a.n == 0 || memcmp( a.p, b.p, a.n ) == 0 ); }
inline Str  str_copy( Arena *a, const char *p, int n )
{
    char *q = (char *)arena_push( a, (size_t)n + 1 );
    if ( n ) memcpy( q, p, n );
    return { q, n };
}
inline Str str_fmt( Arena *a, const char *fmt, ... )
{
    va_list va, vb;
    va_start( va, fmt );
    va_copy( vb, va );
    int n = vsnprintf( nullptr, 0, fmt, va );
    va_end( va );
    char *q = (char *)arena_push( a, (size_t)n + 1 );
    vsnprintf( q, (size_t)n + 1, fmt, vb );
    va_end( vb );
    return { q, n };
}
// Into an array, cut to what fits. Unlike snprintf it may be given a part of that same array.
template<int N> void copy_text( char ( &to )[N], const char *from )
{
    size_t n = from ? strlen( from ) : 0;
    n = min_of( n, (size_t)N - 1 );
    if ( n ) memmove( to, from, n );
    to[n] = 0;
}
inline int lower_of( int c ) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
inline bool str_has_nocase( Str s, Str part )
{
    for ( int i = 0; i + part.n <= s.n; ++i )
    {
        int k = 0;
        while ( k < part.n && lower_of( s.p[i + k] ) == lower_of( part.p[k] ) ) ++k;
        if ( k == part.n ) return true;
    }
    return false;
}
inline u64 hash_bytes( const void *p, size_t n, u64 seed = 14695981039346656037ull )
{
    const u8 *b = (const u8 *)p;
    for ( size_t i = 0; i < n; ++i ) seed = ( seed ^ b[i] ) * 1099511628211ull;
    return seed;
}

// One UTF-8 codepoint; advances *i. A bad byte comes back as itself.
inline u32 utf8_next( Str s, int *i )
{
    u8 c = (u8)s.p[( *i )++];
    int extra = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
    if ( !extra || *i + extra > s.n ) return c;
    u32 cp = c & ( 0x3f >> extra );
    for ( int k = 0; k < extra; ++k ) cp = ( cp << 6 ) | ( (u8)s.p[( *i )++] & 0x3f );
    return cp;
}
