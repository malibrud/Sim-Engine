#pragma once
// Everything on screen is one of two shapes: a rounded rectangle (panels, borders, blocks,
// glyphs) or a line segment with round ends (wires, grid). A frame is two arrays of those
// plus a list of runs saying what to draw in what order. This is the whole surface a new
// graphics backend has to implement.
#include "base.h"

struct R_Rect
{
    Rect  dst;          // pixels
    Rect  uv;           // atlas texture coordinates; ignored unless `glyph` is 1
    Color fill, border;
    float radius, border_width;
    float soft;         // edge blur in pixels, for shadows
    float glyph;
};
struct R_Seg { V2 a, b; Color color; float half_width; };

struct R_Run { bool segs; int first, count; Rect clip; };
struct R_Frame
{
    int     width, height;
    double  read_at;    // when the input this frame shows was read, for r_probe
    Color   clear;
    float   text_gamma;
    R_Rect *rects;  int rect_count;
    R_Seg  *segs;   int seg_count;
    R_Run  *runs;   int run_count;
};

#ifdef _WIN32
#define R_NAME "Direct3D 11"
#else
#define R_NAME "OpenGL 3.3"
#endif
enum { ATLAS_SIZE = 2048 };
bool r_init( void *window );
bool r_wait();                          // blocks until the display wants another frame; false if it already did
void r_atlas_write( int x, int y, int w, int h, const u8 *pixels );
void r_frame( const R_Frame *f, const char *shot_path, bool vsync );

// Measuring, for `--drag`: how old the input was when its frame reached the display, and how
// long the GPU took over it.
struct R_Probe { bool on; Arena arena; Array<float> lag_ms, gpu_ms, wait_ms; };
extern R_Probe r_probe;
