#pragma once
// The graphics backend for Linux: OpenGL 3.3 through GLX. The same two shapes, the same shaders and
// the same single frame in flight as render_d3d11.cpp.
#include "render.h"
#include "os.h"
#include <GL/glext.h>

// libGL promises the names of an ancient version only. The rest are asked for.
#define GL_CALLS( X ) \
    X( PFNGLCREATESHADERPROC, CreateShader ) X( PFNGLSHADERSOURCEPROC, ShaderSource ) X( PFNGLCOMPILESHADERPROC, CompileShader ) \
    X( PFNGLGETSHADERIVPROC, GetShaderiv ) X( PFNGLGETSHADERINFOLOGPROC, GetShaderInfoLog ) X( PFNGLDELETESHADERPROC, DeleteShader ) \
    X( PFNGLCREATEPROGRAMPROC, CreateProgram ) X( PFNGLATTACHSHADERPROC, AttachShader ) X( PFNGLLINKPROGRAMPROC, LinkProgram ) \
    X( PFNGLGETPROGRAMIVPROC, GetProgramiv ) X( PFNGLGETPROGRAMINFOLOGPROC, GetProgramInfoLog ) X( PFNGLUSEPROGRAMPROC, UseProgram ) \
    X( PFNGLGETUNIFORMLOCATIONPROC, GetUniformLocation ) X( PFNGLUNIFORM1IPROC, Uniform1i ) X( PFNGLUNIFORM1FPROC, Uniform1f ) X( PFNGLUNIFORM2FPROC, Uniform2f ) \
    X( PFNGLGENBUFFERSPROC, GenBuffers ) X( PFNGLBINDBUFFERPROC, BindBuffer ) X( PFNGLBUFFERDATAPROC, BufferData ) X( PFNGLBUFFERSUBDATAPROC, BufferSubData ) \
    X( PFNGLGENVERTEXARRAYSPROC, GenVertexArrays ) X( PFNGLBINDVERTEXARRAYPROC, BindVertexArray ) X( PFNGLENABLEVERTEXATTRIBARRAYPROC, EnableVertexAttribArray ) \
    X( PFNGLVERTEXATTRIBPOINTERPROC, VertexAttribPointer ) X( PFNGLVERTEXATTRIBIPOINTERPROC, VertexAttribIPointer ) X( PFNGLVERTEXATTRIBDIVISORPROC, VertexAttribDivisor ) \
    X( PFNGLDRAWARRAYSINSTANCEDPROC, DrawArraysInstanced ) X( PFNGLBLENDFUNCSEPARATEPROC, BlendFuncSeparate ) \
    X( PFNGLGENFRAMEBUFFERSPROC, GenFramebuffers ) X( PFNGLBINDFRAMEBUFFERPROC, BindFramebuffer ) X( PFNGLFRAMEBUFFERRENDERBUFFERPROC, FramebufferRenderbuffer ) \
    X( PFNGLBLITFRAMEBUFFERPROC, BlitFramebuffer ) X( PFNGLGENRENDERBUFFERSPROC, GenRenderbuffers ) X( PFNGLBINDRENDERBUFFERPROC, BindRenderbuffer ) X( PFNGLRENDERBUFFERSTORAGEPROC, RenderbufferStorage ) \
    X( PFNGLGENQUERIESPROC, GenQueries ) X( PFNGLBEGINQUERYPROC, BeginQuery ) X( PFNGLENDQUERYPROC, EndQuery ) X( PFNGLGETQUERYOBJECTUI64VPROC, GetQueryObjectui64v ) X( PFNGLGETQUERYOBJECTIVPROC, GetQueryObjectiv )
#define X( type, name ) static type gl##name##_;
GL_CALLS( X )
#undef X

static const char *RECT_VS = R"(#version 330 core
uniform vec2 view;
layout( location = 0 ) in vec4 dst;
layout( location = 1 ) in vec4 uv;
layout( location = 2 ) in uvec2 col;
layout( location = 3 ) in vec4 k;
out vec2 p; out vec2 at;
flat out vec2 half_size; flat out vec4 fill; flat out vec4 border; flat out vec4 kk;
vec4 unpack( uint c ) { return vec4( c >> 24, ( c >> 16 ) & 255u, ( c >> 8 ) & 255u, c & 255u ) / 255.0; }
void main()
{
    vec2 c = vec2( gl_VertexID & 1, gl_VertexID >> 1 );
    float grow = k.w > 0.0 ? 0.0 : k.z + 0.5;
    half_size = ( dst.zw - dst.xy ) * 0.5;
    vec2 off = ( c * 2.0 - 1.0 ) * ( half_size + grow ), q = ( dst.zw + dst.xy ) * 0.5 + off;
    gl_Position = vec4( q.x / view.x * 2.0 - 1.0, 1.0 - q.y / view.y * 2.0, 0.0, 1.0 );
    p = off; at = mix( uv.xy, uv.zw, c );
    fill = unpack( col.x ); border = unpack( col.y ); kk = k;
}
)";
static const char *RECT_FS = R"(#version 330 core
uniform sampler2D atlas;
uniform float text_gamma;
in vec2 p; in vec2 at;
flat in vec2 half_size; flat in vec4 fill; flat in vec4 border; flat in vec4 kk;
out vec4 color;
float box( vec2 v, vec2 h, float r )
{
    vec2 q = abs( v ) - h + r;
    return length( max( q, 0.0 ) ) + min( max( q.x, q.y ), 0.0 ) - r;
}
void main()
{
    if ( kk.w > 0.0 )
    {
        color = vec4( fill.rgb, fill.a * pow( texture( atlas, at ).r, text_gamma ) );
        return;
    }
    float d = box( p, half_size, min( kk.x, min( half_size.x, half_size.y ) ) );
    float outer = kk.z > 0.0 ? 1.0 - smoothstep( -kk.z, kk.z, d ) : clamp( 0.5 - d, 0.0, 1.0 );
    float inner = kk.y > 0.0 ? clamp( 0.5 - ( d + kk.y ), 0.0, 1.0 ) : 1.0;
    float ba = border.a * ( 1.0 - inner ), fa = fill.a * inner, a = ba + fa;
    color = vec4( ( border.rgb * ba + fill.rgb * fa ) / max( a, 1e-5 ), a * outer );
}
)";
static const char *SEG_VS = R"(#version 330 core
uniform vec2 view;
layout( location = 0 ) in vec4 ab;
layout( location = 1 ) in uint col;
layout( location = 2 ) in float hw;
out vec2 p; flat out vec2 k; flat out vec4 tint;
vec4 unpack( uint c ) { return vec4( c >> 24, ( c >> 16 ) & 255u, ( c >> 8 ) & 255u, c & 255u ) / 255.0; }
void main()
{
    vec2 d = ab.zw - ab.xy;
    float len = length( d );
    d = len > 1e-4 ? d / len : vec2( 1.0, 0.0 );
    float r = hw + 1.0;
    p = vec2( ( gl_VertexID & 1 ) != 0 ? len + r : -r, ( gl_VertexID >> 1 ) != 0 ? r : -r );
    vec2 q = ab.xy + d * p.x + vec2( -d.y, d.x ) * p.y;
    gl_Position = vec4( q.x / view.x * 2.0 - 1.0, 1.0 - q.y / view.y * 2.0, 0.0, 1.0 );
    k = vec2( len, hw ); tint = unpack( col );
}
)";
static const char *SEG_FS = R"(#version 330 core
in vec2 p; flat in vec2 k; flat in vec4 tint;
out vec4 color;
void main()
{
    vec2 q = vec2( p.x - clamp( p.x, 0.0, k.x ), p.y );
    // Below one pixel a line keeps its width and fades instead, so thin wires stay even.
    float hw = max( k.y, 0.5 );
    color = vec4( tint.rgb, tint.a * clamp( hw + 0.5 - length( q ), 0.0, 1.0 ) * min( k.y * 2.0, 1.0 ) );
}
)";

struct R_State
{
    GLXContext context;
    PFNGLXWAITFORSBCOMLPROC    wait_shown;      // null where the driver can't tell
    PFNGLXSWAPINTERVALEXTPROC  interval_ext;
    PFNGLXSWAPINTERVALMESAPROC interval_mesa;
    int      interval;                          // what it was last set to, -1 before
    bool     waited, swapped;
    double   turn;                              // when the display last wanted a frame
    double   read_at;                           // of the frame last shown, for the probe
    GLuint   program[2], array[2], buf[2], atlas;
    GLint    view[2], gamma;
    GLsizeiptr cap[2];
    GLuint   beside, beside_color;              // a picture of its own, for when no window shows it
    int      beside_w, beside_h;
    GLuint   query[8];
    bool     asked[8];
    int      query_next;
    int      width, height;
};
static R_State g_r;
R_Probe r_probe;

static GLuint program( const char *vs, const char *fs )
{
    const GLuint p = glCreateProgram_();
    char why[2048];
    GLint ok;
    for ( int i = 0; i < 2; ++i )
    {
        const GLuint s = glCreateShader_( i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER );
        glShaderSource_( s, 1, i ? &fs : &vs, nullptr );
        glCompileShader_( s );
        glGetShaderiv_( s, GL_COMPILE_STATUS, &ok );
        if ( !ok ) { glGetShaderInfoLog_( s, sizeof why, nullptr, why ); os_fatal( why ); }
        glAttachShader_( p, s );
        glDeleteShader_( s );
    }
    glLinkProgram_( p );
    glGetProgramiv_( p, GL_LINK_STATUS, &ok );
    if ( !ok ) { glGetProgramInfoLog_( p, sizeof why, nullptr, why ); os_fatal( why ); }
    return p;
}

bool r_init( void *window )
{
    Display *d = g_os.display;
    const Window w = (Window)(uintptr_t)window;
    XWindowAttributes at;
    if ( !XGetWindowAttributes( d, w, &at ) ) return false;
    // The configuration that goes with the window there is.
    const int want[] = { GLX_X_RENDERABLE, 1, GLX_DRAWABLE_TYPE, GLX_WINDOW_BIT, GLX_RENDER_TYPE, GLX_RGBA_BIT, GLX_DOUBLEBUFFER, 1, 0 };
    int n = 0;
    GLXFBConfig *all = glXChooseFBConfig( d, DefaultScreen( d ), want, &n ), pick = nullptr;
    for ( int i = 0; i < n && !pick; ++i )
    {
        int visual = 0, samples = 0;
        glXGetFBConfigAttrib( d, all[i], GLX_VISUAL_ID, &visual );
        glXGetFBConfigAttrib( d, all[i], GLX_SAMPLES, &samples );
        if ( (VisualID)visual == XVisualIDFromVisual( at.visual ) && samples < 2 ) pick = all[i];
    }
    if ( all ) XFree( all );
    auto get = []( const char *name ) { return glXGetProcAddressARB( (const GLubyte *)name ); };
    const auto create = (PFNGLXCREATECONTEXTATTRIBSARBPROC)get( "glXCreateContextAttribsARB" );
    if ( !pick || !create ) return false;
    const int version[] = { GLX_CONTEXT_MAJOR_VERSION_ARB, 3, GLX_CONTEXT_MINOR_VERSION_ARB, 3, GLX_CONTEXT_PROFILE_MASK_ARB, GLX_CONTEXT_CORE_PROFILE_BIT_ARB, 0 };
    g_r.context = create( d, pick, nullptr, 1, version );
    if ( !g_r.context || !glXMakeCurrent( d, w, g_r.context ) ) return false;
    #define X( type, name ) if ( ( gl##name##_ = (type)get( "gl" #name ) ) == nullptr ) return false;
    GL_CALLS( X )
    #undef X
    // An address comes back for a name that the driver does not have, too, so its list decides.
    const char *has = glXQueryExtensionsString( d, DefaultScreen( d ) );
    if ( has && strstr( has, "GLX_OML_sync_control" ) )  g_r.wait_shown = (PFNGLXWAITFORSBCOMLPROC)get( "glXWaitForSbcOML" );
    if ( has && strstr( has, "GLX_EXT_swap_control" ) )  g_r.interval_ext = (PFNGLXSWAPINTERVALEXTPROC)get( "glXSwapIntervalEXT" );
    if ( has && strstr( has, "GLX_MESA_swap_control" ) ) g_r.interval_mesa = (PFNGLXSWAPINTERVALMESAPROC)get( "glXSwapIntervalMESA" );
    g_r.interval = -1;

    g_r.program[0] = program( RECT_VS, RECT_FS );
    g_r.program[1] = program( SEG_VS, SEG_FS );
    for ( int i = 0; i < 2; ++i ) g_r.view[i] = glGetUniformLocation_( g_r.program[i], "view" );
    g_r.gamma = glGetUniformLocation_( g_r.program[0], "text_gamma" );
    glUseProgram_( g_r.program[0] );
    glUniform1i_( glGetUniformLocation_( g_r.program[0], "atlas" ), 0 );
    glGenVertexArrays_( 2, g_r.array );
    glGenBuffers_( 2, g_r.buf );
    glGenQueries_( 8, g_r.query );
    for ( int i = 0; i < 2; ++i )
    {
        glBindVertexArray_( g_r.array[i] );
        for ( GLuint k = 0; k < ( i ? 3u : 4u ); ++k ) { glEnableVertexAttribArray_( k ); glVertexAttribDivisor_( k, 1 ); }
    }
    glDisable( GL_DEPTH_TEST );
    glDisable( GL_CULL_FACE );
    glDisable( GL_DITHER );
    glEnable( GL_SCISSOR_TEST );
    glEnable( GL_BLEND );
    glBlendFuncSeparate_( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA );
    glGenTextures( 1, &g_r.atlas );
    glBindTexture( GL_TEXTURE_2D, g_r.atlas );
    glPixelStorei( GL_UNPACK_ALIGNMENT, 1 );
    void *empty = calloc( ATLAS_SIZE, ATLAS_SIZE );
    glTexImage2D( GL_TEXTURE_2D, 0, GL_R8, ATLAS_SIZE, ATLAS_SIZE, 0, GL_RED, GL_UNSIGNED_BYTE, empty );
    free( empty );
    glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR );
    glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
    glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
    glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
    return glGetError() == GL_NO_ERROR;
}

bool r_wait()
{
    if ( g_r.waited ) return false;
    g_r.waited = true;
    const double t0 = os_time();
    double shown = 0;
    if ( g_r.swapped )
    {
        // Until the last frame is on the display, so that no older ones queue up ahead.
        int64_t ust = 0, msc = 0, sbc = 0;
        if ( g_r.wait_shown && g_r.wait_shown( g_os.display, g_os.window, 0, &ust, &msc, &sbc ) ) shown = ust * 1e-6;
        else glFinish();
        if ( fabs( shown - os_time() ) > 1 ) shown = os_time();     // counted from something else
    }
    // A driver that waits for no display, as a software one, would have a drawing that moves take
    // all of a processor. So the clock stands in for it.
    const double due = g_r.turn + os_refresh_period() * 0.98;
    for ( double now; g_r.swapped && ( now = os_time() ) < due; ) os_sleep( due - now );
    g_r.turn = os_time();
    if ( r_probe.on )
    {
        push( &r_probe.arena, &r_probe.wait_ms, (float)( ( g_r.turn - t0 ) * 1000 ) );
        if ( shown > 0 && g_r.read_at > 0 ) push( &r_probe.arena, &r_probe.lag_ms, (float)( ( shown - g_r.read_at ) * 1000 ) );
    }
    return g_r.turn - t0 > 0.0005;
}

void r_atlas_write( int x, int y, int w, int h, const u8 *pixels )
{
    glTexSubImage2D( GL_TEXTURE_2D, 0, x, y, w, h, GL_RED, GL_UNSIGNED_BYTE, pixels );
}

static void upload( int i, const void *data, size_t size )
{
    if ( !size ) return;
    glBindBuffer_( GL_ARRAY_BUFFER, g_r.buf[i] );
    if ( (GLsizeiptr)size > g_r.cap[i] ) g_r.cap[i] = (GLsizeiptr)max_of( size * 3 / 2, (size_t)1 << 18 );
    // A new store each time: the last frame may still be drawing from the old one.
    glBufferData_( GL_ARRAY_BUFFER, g_r.cap[i], nullptr, GL_STREAM_DRAW );
    glBufferSubData_( GL_ARRAY_BUFFER, 0, (GLsizeiptr)size, data );
}
// Instances from `first` on. Version 3.3 has no other way to say where to begin.
static void point_at( int kind, int first )
{
    const int stride = kind ? sizeof( R_Seg ) : sizeof( R_Rect );
    auto at = [&]( size_t offset ) { return (const void *)( (size_t)first * stride + offset ); };
    glBindBuffer_( GL_ARRAY_BUFFER, g_r.buf[kind] );
    if ( kind )
    {
        glVertexAttribPointer_( 0, 4, GL_FLOAT, GL_FALSE, stride, at( offsetof( R_Seg, a ) ) );
        glVertexAttribIPointer_( 1, 1, GL_UNSIGNED_INT, stride, at( offsetof( R_Seg, color ) ) );
        glVertexAttribPointer_( 2, 1, GL_FLOAT, GL_FALSE, stride, at( offsetof( R_Seg, half_width ) ) );
        return;
    }
    glVertexAttribPointer_( 0, 4, GL_FLOAT, GL_FALSE, stride, at( offsetof( R_Rect, dst ) ) );
    glVertexAttribPointer_( 1, 4, GL_FLOAT, GL_FALSE, stride, at( offsetof( R_Rect, uv ) ) );
    glVertexAttribIPointer_( 2, 2, GL_UNSIGNED_INT, stride, at( offsetof( R_Rect, fill ) ) );
    glVertexAttribPointer_( 3, 4, GL_FLOAT, GL_FALSE, stride, at( offsetof( R_Rect, radius ) ) );
}

// The frame just drawn, as a 32-bit BMP. For looking at the program from a script.
static void write_shot( const char *path, int w, int h )
{
    const size_t size = (size_t)w * h * 4;
    u8 *out = (u8 *)calloc( 1, 54 + size );
    auto put = [&]( int at, u32 v ) { memcpy( out + at, &v, 4 ); };
    out[0] = 'B';
    out[1] = 'M';
    put( 2, (u32)( 54 + size ) );
    put( 10, 54 );
    put( 14, 40 );
    put( 18, (u32)w );
    put( 22, (u32)h );                      // rows from the bottom up, as they come
    put( 26, 1 | 32 << 16 );
    put( 34, (u32)size );
    glPixelStorei( GL_PACK_ALIGNMENT, 1 );
    glReadPixels( 0, 0, w, h, GL_BGRA, GL_UNSIGNED_BYTE, out + 54 );
    os_write_file( path, out, 54 + size );
    free( out );
}

void r_frame( const R_Frame *f, const char *shot_path, bool vsync )
{
    if ( f->width <= 0 || f->height <= 0 ) return;
    // What a window that is not on the screen holds is anybody's guess, so then it is drawn aside.
    const bool on_screen = g_os.mapped, aside = !on_screen || shot_path;
    if ( vsync && on_screen ) r_wait();
    g_r.waited = false;
    g_r.width = f->width;
    g_r.height = f->height;
    if ( aside && ( g_r.beside_w != f->width || g_r.beside_h != f->height ) )
    {
        if ( !g_r.beside ) { glGenFramebuffers_( 1, &g_r.beside ); glGenRenderbuffers_( 1, &g_r.beside_color ); }
        glBindRenderbuffer_( GL_RENDERBUFFER, g_r.beside_color );
        glRenderbufferStorage_( GL_RENDERBUFFER, GL_RGBA8, f->width, f->height );
        glBindFramebuffer_( GL_FRAMEBUFFER, g_r.beside );
        glFramebufferRenderbuffer_( GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, g_r.beside_color );
        g_r.beside_w = f->width;
        g_r.beside_h = f->height;
    }
    glBindFramebuffer_( GL_FRAMEBUFFER, aside ? g_r.beside : 0 );

    const int q = g_r.query_next;
    if ( r_probe.on )
    {
        GLint ready = 0;
        GLuint64 ns = 0;
        if ( g_r.asked[q] ) glGetQueryObjectiv_( g_r.query[q], GL_QUERY_RESULT_AVAILABLE, &ready );
        if ( ready ) { glGetQueryObjectui64v_( g_r.query[q], GL_QUERY_RESULT, &ns ); push( &r_probe.arena, &r_probe.gpu_ms, (float)( ns * 1e-6 ) ); }
        glBeginQuery_( GL_TIME_ELAPSED, g_r.query[q] );
        g_r.asked[q] = true;
        g_r.query_next = ( q + 1 ) % 8;
    }
    upload( 0, f->rects, (size_t)f->rect_count * sizeof( R_Rect ) );
    upload( 1, f->segs, (size_t)f->seg_count * sizeof( R_Seg ) );
    glViewport( 0, 0, f->width, f->height );
    glScissor( 0, 0, f->width, f->height );
    float clear[4];
    for ( int i = 0; i < 4; ++i ) clear[i] = ( ( f->clear >> ( 24 - 8 * i ) ) & 255 ) / 255.f;
    glClearColor( clear[0], clear[1], clear[2], clear[3] );
    glClear( GL_COLOR_BUFFER_BIT );
    for ( int i = 0; i < 2; ++i )
    {
        glUseProgram_( g_r.program[i] );
        glUniform2f_( g_r.view[i], (float)f->width, (float)f->height );
        if ( !i ) glUniform1f_( g_r.gamma, f->text_gamma );
    }
    int bound = -1;
    for ( int i = 0; i < f->run_count; ++i )
    {
        const R_Run *run = &f->runs[i];
        const int kind = run->segs ? 1 : 0;
        const int x0 = (int)floorf( run->clip.x0 ), y0 = (int)floorf( run->clip.y0 ), x1 = (int)ceilf( run->clip.x1 ), y1 = (int)ceilf( run->clip.y1 );
        if ( !run->count || x1 <= x0 || y1 <= y0 ) continue;
        if ( kind != bound ) { glUseProgram_( g_r.program[kind] ); glBindVertexArray_( g_r.array[kind] ); bound = kind; }
        point_at( kind, run->first );
        glScissor( x0, f->height - y1, x1 - x0, y1 - y0 );      // counted from the bottom here
        glDrawArraysInstanced_( GL_TRIANGLE_STRIP, 0, 4, run->count );
    }
    if ( shot_path ) write_shot( shot_path, f->width, f->height );
    if ( r_probe.on ) glEndQuery_( GL_TIME_ELAPSED );
    if ( !on_screen ) { glFinish(); return; }
    if ( aside )
    {
        glBindFramebuffer_( GL_DRAW_FRAMEBUFFER, 0 );
        glScissor( 0, 0, f->width, f->height );
        glBlitFramebuffer_( 0, 0, f->width, f->height, 0, 0, f->width, f->height, GL_COLOR_BUFFER_BIT, GL_NEAREST );
    }
    if ( g_r.interval != ( vsync ? 1 : 0 ) )
    {
        g_r.interval = vsync ? 1 : 0;
        if ( g_r.interval_ext ) g_r.interval_ext( g_os.display, g_os.window, g_r.interval );
        else if ( g_r.interval_mesa ) g_r.interval_mesa( (unsigned)g_r.interval );
    }
    glXSwapBuffers( g_os.display, g_os.window );
    g_r.swapped = true;
    g_r.read_at = f->read_at;
}
