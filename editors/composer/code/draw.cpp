#pragma once
// Appends shapes to the frame. Runs of the same kind under the same clip are merged as they
// are added, so callers draw in whatever order reads best.
#include "font.cpp"

struct DrawLists
{
    Arena arena;
    Array<R_Rect> rects;
    Array<R_Seg>  segs;
    Array<R_Run>  runs;
    Rect  clips[32];
    int   clip_count;
};
static DrawLists g_draw;

static void d_begin( int w, int h )
{
    arena_reset( &g_draw.arena );
    g_draw.rects = {};
    g_draw.segs  = {};
    g_draw.runs  = {};
    g_draw.clips[0] = { 0, 0, (float)w, (float)h };
    g_draw.clip_count = 1;
}
static Rect d_clip() { return g_draw.clips[g_draw.clip_count - 1]; }
static void d_push_clip( Rect r )
{
    Rect c = rect_clip( d_clip(), r );
    if ( g_draw.clip_count == 32 ) os_fatal( "boxes that clip are nested too deep" );
    g_draw.clips[g_draw.clip_count++] = c;
}
static void d_pop_clip() { --g_draw.clip_count; }

static void d_run( bool segs, int first )
{
    Rect clip = d_clip();
    if ( g_draw.runs.count )
    {
        R_Run *r = &g_draw.runs[g_draw.runs.count - 1];
        if ( r->segs == segs && !memcmp( &r->clip, &clip, sizeof clip ) ) { ++r->count; return; }
    }
    push( &g_draw.arena, &g_draw.runs, R_Run{ segs, first, 1, clip } );
}
static void d_rect_ex( R_Rect r )
{
    if ( !rect_touch( rect_grow( r.dst, r.soft + 1 ), d_clip() ) ) return;
    push( &g_draw.arena, &g_draw.rects, r );
    d_run( false, g_draw.rects.count - 1 );
}
static void d_rect( Rect r, Color c, float radius = 0 )
{
    if ( c & 0xff ) d_rect_ex( { r, {}, c, 0, radius, 0, 0, 0 } );
}
static void d_box( Rect r, Color fill, Color border, float radius, float width ) { d_rect_ex( { r, {}, fill, border, radius, width, 0, 0 } ); }
static void d_shadow( Rect r, Color c, float radius, float soft )
{
    if ( ( c & 0xff ) && soft > 0 ) d_rect_ex( { r, {}, c, 0, radius, 0, soft, 0 } );
}
static void d_line( V2 a, V2 b, float width, Color c )
{
    Rect box = { min_of( a.x, b.x ), min_of( a.y, b.y ), max_of( a.x, b.x ), max_of( a.y, b.y ) };
    if ( !( c & 0xff ) || !rect_touch( rect_grow( box, width + 1 ), d_clip() ) ) return;
    push( &g_draw.arena, &g_draw.segs, R_Seg{ a, b, c, width * 0.5f } );
    d_run( true, g_draw.segs.count - 1 );
}

// `pos` is the left end of the baseline. Any size works: glyphs are cached at whole pixel
// sizes and stretched the last fraction, so zooming does not rasterize every step.
static float d_text( FontId font, float size, V2 pos, Color color, Str s )
{
    int raster = clamp_of( (int)( size + 0.5f ), 4, 96 );
    float k = size / raster;
    bool exact = fabsf( k - 1 ) < 0.001f;
    float x = pos.x, y = floorf( pos.y + 0.5f );
    Rect clip = d_clip();
    for ( int i = 0; i < s.n; )
    {
        u32 cp = utf8_next( s, &i );
        if ( x > clip.x1 ) break;
        float adv = font_advance( font, cp ) * size;
        if ( cp > 32 && x + adv + size > clip.x0 )
        {
            int sub = exact ? (int)( ( x - floorf( x ) ) * 4 ) & 3 : 0;
            Glyph *g = font_glyph( font, raster, cp, sub );
            if ( g && !g->empty )
            {
                float gx = exact ? floorf( x ) : x;
                Rect dst = { gx + g->x0 * k, y + g->y0 * k, gx + g->x1 * k, y + g->y1 * k };
                d_rect_ex( { dst, g->uv, color, 0, 0, 0, 0, 1 } );
            }
        }
        x += adv;
    }
    return x - pos.x;
}
// Vertically centred in `r`, cut with an ellipsis when it does not fit.
enum Align { ALIGN_LEFT, ALIGN_CENTER, ALIGN_RIGHT };
static void d_text_in( FontId font, float size, Rect r, Color color, Str s, Align align = ALIGN_LEFT )
{
    Font *f = &g_font.fonts[font];
    float base = ( r.y0 + r.y1 ) * 0.5f + ( f->ascent + f->descent ) * size * 0.5f;
    float w = text_width( font, size, s ), room = rect_w( r );
    if ( w > room + 0.5f )
    {
        Str dots = str( "..." );
        float left = room - text_width( font, size, dots ), used = 0;
        int n = 0;
        while ( n < s.n )
        {
            int next = n;
            float a = font_advance( font, utf8_next( s, &next ) ) * size;
            if ( used + a > left ) break;
            used += a;
            n = next;
        }
        d_text( font, size, { r.x0, base }, color, { s.p, n } );
        if ( left > 0 ) d_text( font, size, { r.x0 + used, base }, color, dots );
        return;
    }
    float x = align == ALIGN_LEFT ? r.x0 : align == ALIGN_RIGHT ? r.x1 - w : ( r.x0 + r.x1 - w ) * 0.5f;
    d_text( font, size, { x, base }, color, s );
}
