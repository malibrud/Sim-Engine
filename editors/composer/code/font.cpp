#pragma once
// Fonts, and the glyph cache behind them. One rasterizer and shipped font files on every
// platform, so text measures the same everywhere: block widths come from these numbers.
#include "os.h"
#include "render.h"

#ifdef _MSC_VER
#pragma warning( push, 0 )
#else
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "../third_party/stb_truetype.h"
#ifdef _MSC_VER
#pragma warning( pop )
#else
#pragma GCC diagnostic pop
#endif

enum FontId { FONT_UI, FONT_BOLD, FONT_MONO, FONT_COUNT };

struct Font
{
    stbtt_fontinfo info;
    float ascent, descent;      // fractions of the size
    float advance[128];         // likewise, for ASCII
    float per_px;               // font units to one pixel of size
};
struct Glyph { u64 key; float x0, y0, x1, y1; Rect uv; bool empty; };
struct FontState
{
    Font  fonts[FONT_COUNT];
    Glyph slots[1 << 15];
    int   used;
    int   shelf_x, shelf_y, shelf_h;
    bool  full;
};
static FontState g_font;

static bool font_load( FontId id, const char *path )
{
    static Arena keep;          // font files stay loaded for good
    Str data;
    Font *f = &g_font.fonts[id];
    if ( !os_read_file( &keep, path, &data ) || !stbtt_InitFont( &f->info, (const u8 *)data.p, 0 ) ) return false;
    f->per_px = stbtt_ScaleForPixelHeight( &f->info, 1.f );
    int a, d, gap;
    stbtt_GetFontVMetrics( &f->info, &a, &d, &gap );
    f->ascent  = a * f->per_px;
    f->descent = d * f->per_px;
    for ( int c = 0; c < 128; ++c )
    {
        int adv, lsb;
        stbtt_GetCodepointHMetrics( &f->info, c, &adv, &lsb );
        f->advance[c] = adv * f->per_px;
    }
    return true;
}

// Width at size 1. Reads only the font tables, so the loader thread may call it too.
static float font_advance( FontId id, u32 cp )
{
    Font *f = &g_font.fonts[id];
    if ( cp < 128 ) return f->advance[cp];
    int adv, lsb;
    stbtt_GetCodepointHMetrics( &f->info, (int)cp, &adv, &lsb );
    return adv * f->per_px;
}
static float text_width( FontId id, float size, Str s )
{
    float w = 0;
    for ( int i = 0; i < s.n; ) w += font_advance( id, utf8_next( s, &i ) );
    return w * size;
}

static void font_begin_frame()
{
    if ( !g_font.full ) return;
    memset( g_font.slots, 0, sizeof g_font.slots );
    g_font.used = g_font.shelf_x = g_font.shelf_y = g_font.shelf_h = 0;
    g_font.full = false;
}

// `sub` is a horizontal quarter-pixel shift, which keeps letter spacing even at small sizes.
static Glyph *font_glyph( FontId id, int size, u32 cp, int sub )
{
    u64 key = ( (u64)( id + 1 ) << 56 ) | ( (u64)size << 32 ) | ( (u64)sub << 24 ) | cp;
    u32 mask = ( 1 << 15 ) - 1, slot = (u32)( hash_bytes( &key, 8 ) >> 20 ) & mask;
    while ( g_font.slots[slot].key && g_font.slots[slot].key != key ) slot = ( slot + 1 ) & mask;
    Glyph *g = &g_font.slots[slot];
    if ( g->key ) return g;
    if ( g_font.full || g_font.used > (int)mask * 3 / 4 ) { g_font.full = true; return nullptr; }

    Font *f = &g_font.fonts[id];
    int index = stbtt_FindGlyphIndex( &f->info, (int)cp );
    float scale = f->per_px * size;
    int x0, y0, x1, y1;
    stbtt_GetGlyphBitmapBoxSubpixel( &f->info, index, scale, scale, sub * 0.25f, 0, &x0, &y0, &x1, &y1 );
    int w = x1 - x0, h = y1 - y0;
    if ( w > 0 && h > 0 && index )
    {
        if ( g_font.shelf_x + w + 1 > ATLAS_SIZE ) { g_font.shelf_y += g_font.shelf_h + 1; g_font.shelf_x = 0; g_font.shelf_h = 0; }
        if ( g_font.shelf_y + h + 1 > ATLAS_SIZE ) { g_font.full = true; return nullptr; }
        static u8 px[256 * 256];
        // One empty column and row on the far sides keep neighbours from bleeding in when scaled.
        int pw = min_of( w + 1, 256 ), ph = min_of( h + 1, 256 );
        memset( px, 0, (size_t)pw * ph );
        stbtt_MakeGlyphBitmapSubpixel( &f->info, px, min_of( w, 255 ), min_of( h, 255 ), pw, scale, scale, sub * 0.25f, 0, index );
        r_atlas_write( g_font.shelf_x, g_font.shelf_y, pw, ph, px );
        g->x0 = (float)x0; g->y0 = (float)y0; g->x1 = (float)x1; g->y1 = (float)y1;
        float k = 1.f / ATLAS_SIZE;
        g->uv = { g_font.shelf_x * k, g_font.shelf_y * k, ( g_font.shelf_x + w ) * k, ( g_font.shelf_y + h ) * k };
        g_font.shelf_x += w + 1;
        g_font.shelf_h = max_of( g_font.shelf_h, h );
    }
    else g->empty = true;
    g->key = key;
    ++g_font.used;
    return g;
}
