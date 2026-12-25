#pragma once
#include "render.h"
#include "os.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_3.h>

static const char *HLSL = R"(
cbuffer C : register( b0 ) { float2 view; float text_gamma; float pad; };
Texture2D    atlas : register( t0 );
SamplerState samp  : register( s0 );

float4 unpack( uint c ) { return float4( c >> 24, ( c >> 16 ) & 255, ( c >> 8 ) & 255, c & 255 ) / 255.0; }
float4 to_clip( float2 p ) { return float4( p.x / view.x * 2 - 1, 1 - p.y / view.y * 2, 0, 1 ); }

struct RectOut
{
    float4 pos : SV_Position;
    float2 p : P; float2 uv : UV;
    nointerpolation float2 half_size : H;
    nointerpolation float4 fill : F; nointerpolation float4 border : B;
    nointerpolation float4 k : K;
};
RectOut rect_vs( uint v : SV_VertexID, float4 dst : DST, float4 uv : TUV, uint2 col : COL, float4 k : KK )
{
    float2 c = float2( v & 1, v >> 1 );
    float grow = k.w > 0 ? 0 : k.z + 0.5;
    float2 half_size = ( dst.zw - dst.xy ) * 0.5, mid = ( dst.zw + dst.xy ) * 0.5;
    float2 off = ( c * 2 - 1 ) * ( half_size + grow );
    RectOut o;
    o.pos = to_clip( mid + off );
    o.p = off; o.uv = lerp( uv.xy, uv.zw, c ); o.half_size = half_size;
    o.fill = unpack( col.x ); o.border = unpack( col.y ); o.k = k;
    return o;
}
float box( float2 p, float2 h, float r )
{
    float2 q = abs( p ) - h + r;
    return length( max( q, 0 ) ) + min( max( q.x, q.y ), 0 ) - r;
}
float4 rect_ps( RectOut i ) : SV_Target
{
    if ( i.k.w > 0 )
    {
        float a = pow( atlas.Sample( samp, i.uv ).r, text_gamma );
        return float4( i.fill.rgb, i.fill.a * a );
    }
    float d = box( i.p, i.half_size, min( i.k.x, min( i.half_size.x, i.half_size.y ) ) );
    float outer = i.k.z > 0 ? 1 - smoothstep( -i.k.z, i.k.z, d ) : saturate( 0.5 - d );
    float inner = i.k.y > 0 ? saturate( 0.5 - ( d + i.k.y ) ) : 1;
    float ba = i.border.a * ( 1 - inner ), fa = i.fill.a * inner;
    float a = ba + fa;
    return float4( ( i.border.rgb * ba + i.fill.rgb * fa ) / max( a, 1e-5 ), a * outer );
}

struct SegOut { float4 pos : SV_Position; float2 p : P; nointerpolation float2 k : K; nointerpolation float4 color : F; };
SegOut seg_vs( uint v : SV_VertexID, float4 ab : AB, uint col : COL, float hw : HW )
{
    float2 d = ab.zw - ab.xy;
    float len = length( d );
    d = len > 1e-4 ? d / len : float2( 1, 0 );
    float r = hw + 1;
    float2 q = float2( ( v & 1 ) ? len + r : -r, ( v >> 1 ) ? r : -r );
    SegOut o;
    o.pos = to_clip( ab.xy + d * q.x + float2( -d.y, d.x ) * q.y );
    o.p = q; o.k = float2( len, hw ); o.color = unpack( col );
    return o;
}
float4 seg_ps( SegOut i ) : SV_Target
{
    float2 q = float2( i.p.x - clamp( i.p.x, 0, i.k.x ), i.p.y );
    // Below one pixel a line keeps its width and fades instead, so thin wires stay even.
    float hw = max( i.k.y, 0.5 );
    return float4( i.color.rgb, i.color.a * saturate( hw + 0.5 - length( q ) ) * min( i.k.y * 2, 1 ) );
}
)";

struct R_State
{
    ID3D11Device            *dev;
    ID3D11DeviceContext     *ctx;
    IDXGISwapChain2         *swap;
    HANDLE                   latency;
    bool                     waited;
    ID3D11RenderTargetView  *target;
    ID3D11VertexShader      *vs[2];
    ID3D11PixelShader       *ps[2];
    ID3D11InputLayout       *layout[2];
    ID3D11Buffer            *buf[2];
    int                      cap[2];
    ID3D11Buffer            *constants;
    ID3D11BlendState        *blend;
    ID3D11RasterizerState   *raster;
    ID3D11SamplerState      *sampler;
    ID3D11Texture2D         *atlas;
    ID3D11ShaderResourceView *atlas_view;
    int                      width, height;
};
static R_State g_r;
R_Probe r_probe;

// The ids and times of the last few frames, to match with what the display and the GPU
// report about them some frames later.
struct ProbeFrame { UINT id; double read_at; ID3D11Query *disjoint, *begin, *end; bool timing; };
static ProbeFrame g_probe[16];
static int        g_probe_next;

static ProbeFrame *probe_begin()
{
    ProbeFrame *p = &g_probe[g_probe_next++ % 16];
    if ( !p->begin )
    {
        D3D11_QUERY_DESC q = { D3D11_QUERY_TIMESTAMP_DISJOINT, 0 };
        g_r.dev->CreateQuery( &q, &p->disjoint );
        q.Query = D3D11_QUERY_TIMESTAMP;
        g_r.dev->CreateQuery( &q, &p->begin );
        g_r.dev->CreateQuery( &q, &p->end );
    }
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT j;
    UINT64 t0, t1;
    if ( p->timing && g_r.ctx->GetData( p->disjoint, &j, sizeof j, 0 ) == S_OK && g_r.ctx->GetData( p->begin, &t0, 8, 0 ) == S_OK
         && g_r.ctx->GetData( p->end, &t1, 8, 0 ) == S_OK && !j.Disjoint )
        push( &r_probe.arena, &r_probe.gpu_ms, (float)( ( t1 - t0 ) * 1000.0 / j.Frequency ) );
    p->timing = true;
    g_r.ctx->Begin( p->disjoint );
    g_r.ctx->End( p->begin );
    return p;
}
static void probe_shown()
{
    static UINT last;
    DXGI_FRAME_STATISTICS s;
    if ( FAILED( g_r.swap->GetFrameStatistics( &s ) ) || s.PresentCount == last ) return;
    last = s.PresentCount;
    LARGE_INTEGER freq;
    QueryPerformanceFrequency( &freq );
    for ( ProbeFrame& p : g_probe )
        if ( p.id == s.PresentCount && p.read_at > 0 )
            push( &r_probe.arena, &r_probe.lag_ms, (float)( ( (double)s.SyncQPCTime.QuadPart / freq.QuadPart - p.read_at ) * 1000 ) );
}

static ID3DBlob *compile( const char *entry, const char *target )
{
    ID3DBlob *code = nullptr, *err = nullptr;
    HRESULT hr = D3DCompile( HLSL, strlen( HLSL ), "composer.hlsl", nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err );
    if ( FAILED( hr ) ) os_fatal( err ? (const char *)err->GetBufferPointer() : "shader compile failed" );
    if ( err ) err->Release();
    return code;
}

bool r_init( void *window )
{
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    // WARP, the software renderer, is the fallback for a machine or session with no GPU.
    HRESULT hr = D3D11CreateDevice( nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, &level, 1, D3D11_SDK_VERSION, &g_r.dev, nullptr, &g_r.ctx );
    if ( FAILED( hr ) ) hr = D3D11CreateDevice( nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, &level, 1, D3D11_SDK_VERSION, &g_r.dev, nullptr, &g_r.ctx );
    if ( FAILED( hr ) ) return false;

    IDXGIDevice   *dxgi = nullptr;
    IDXGIAdapter  *adapter = nullptr;
    IDXGIFactory2 *factory = nullptr;
    g_r.dev->QueryInterface( IID_PPV_ARGS( &dxgi ) );
    dxgi->GetAdapter( &adapter );
    adapter->GetParent( IID_PPV_ARGS( &factory ) );
    DXGI_SWAP_CHAIN_DESC1 sd = {};
    sd.Format      = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc  = { 1, 0 };
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.Scaling     = DXGI_SCALING_NONE;
    sd.SwapEffect  = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sd.Flags       = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
    IDXGISwapChain1 *swap1 = nullptr;
    hr = factory->CreateSwapChainForHwnd( g_r.dev, (HWND)window, &sd, nullptr, nullptr, &swap1 );
    if ( FAILED( hr ) ) return false;
    factory->MakeWindowAssociation( (HWND)window, DXGI_MWA_NO_ALT_ENTER );
    swap1->QueryInterface( IID_PPV_ARGS( &g_r.swap ) );
    // One frame in flight: input is read, drawn and shown without older frames queued ahead.
    g_r.swap->SetMaximumFrameLatency( 1 );
    g_r.latency = g_r.swap->GetFrameLatencyWaitableObject();
    swap1->Release(); factory->Release(); adapter->Release(); dxgi->Release();

    const D3D11_INPUT_CLASSIFICATION inst = D3D11_INPUT_PER_INSTANCE_DATA;
    D3D11_INPUT_ELEMENT_DESC rect_in[] = {
        { "DST", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0,  inst, 1 },
        { "TUV", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, inst, 1 },
        { "COL", 0, DXGI_FORMAT_R32G32_UINT,        0, 32, inst, 1 },
        { "KK",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 40, inst, 1 },
    };
    D3D11_INPUT_ELEMENT_DESC seg_in[] = {
        { "AB",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0,  inst, 1 },
        { "COL", 0, DXGI_FORMAT_R32_UINT,           0, 16, inst, 1 },
        { "HW",  0, DXGI_FORMAT_R32_FLOAT,          0, 20, inst, 1 },
    };
    for ( int i = 0; i < 2; ++i )
    {
        ID3DBlob *vs = compile( i ? "seg_vs" : "rect_vs", "vs_5_0" ), *ps = compile( i ? "seg_ps" : "rect_ps", "ps_5_0" );
        g_r.dev->CreateVertexShader( vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &g_r.vs[i] );
        g_r.dev->CreatePixelShader( ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &g_r.ps[i] );
        g_r.dev->CreateInputLayout( i ? seg_in : rect_in, i ? 3 : 4, vs->GetBufferPointer(), vs->GetBufferSize(), &g_r.layout[i] );
        vs->Release(); ps->Release();
    }

    D3D11_BUFFER_DESC cb = { 16, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
    g_r.dev->CreateBuffer( &cb, nullptr, &g_r.constants );
    D3D11_BLEND_DESC bd = {};
    bd.RenderTarget[0] = { TRUE, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD,
                           D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL };
    g_r.dev->CreateBlendState( &bd, &g_r.blend );
    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.ScissorEnable = TRUE;
    g_r.dev->CreateRasterizerState( &rd, &g_r.raster );
    D3D11_SAMPLER_DESC smp = {};
    smp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    smp.AddressU = smp.AddressV = smp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    smp.MaxLOD = D3D11_FLOAT32_MAX;
    g_r.dev->CreateSamplerState( &smp, &g_r.sampler );
    D3D11_TEXTURE2D_DESC td = { ATLAS_SIZE, ATLAS_SIZE, 1, 1, DXGI_FORMAT_R8_UNORM, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0 };
    if ( FAILED( g_r.dev->CreateTexture2D( &td, nullptr, &g_r.atlas ) ) ) return false;
    g_r.dev->CreateShaderResourceView( g_r.atlas, nullptr, &g_r.atlas_view );
    return true;
}

bool r_wait()
{
    if ( g_r.waited ) return false;
    double t = os_time();
    WaitForSingleObjectEx( g_r.latency, 100, TRUE );
    g_r.waited = true;
    t = os_time() - t;
    if ( r_probe.on ) push( &r_probe.arena, &r_probe.wait_ms, (float)( t * 1000 ) );
    return t > 0.0005;
}

void r_atlas_write( int x, int y, int w, int h, const u8 *pixels )
{
    D3D11_BOX box = { (UINT)x, (UINT)y, 0, (UINT)( x + w ), (UINT)( y + h ), 1 };
    g_r.ctx->UpdateSubresource( g_r.atlas, 0, &box, pixels, w, 0 );
}

static void upload( int i, const void *data, int count, int stride )
{
    if ( !count ) return;
    if ( count > g_r.cap[i] )
    {
        if ( g_r.buf[i] ) g_r.buf[i]->Release();
        g_r.cap[i] = max_of( count * 3 / 2, 4096 );
        D3D11_BUFFER_DESC d = { (UINT)( g_r.cap[i] * stride ), D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
        if ( FAILED( g_r.dev->CreateBuffer( &d, nullptr, &g_r.buf[i] ) ) ) os_fatal( "out of video memory" );
    }
    D3D11_MAPPED_SUBRESOURCE m;
    if ( FAILED( g_r.ctx->Map( g_r.buf[i], 0, D3D11_MAP_WRITE_DISCARD, 0, &m ) ) ) return;
    memcpy( m.pData, data, (size_t)count * stride );
    g_r.ctx->Unmap( g_r.buf[i], 0 );
}

// The frame just drawn, as a 32-bit BMP. For looking at the program from a script.
static void write_shot( const char *path )
{
    ID3D11Texture2D *back = nullptr, *copy = nullptr;
    g_r.swap->GetBuffer( 0, IID_PPV_ARGS( &back ) );
    D3D11_TEXTURE2D_DESC d;
    back->GetDesc( &d );
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; d.MiscFlags = 0;
    g_r.dev->CreateTexture2D( &d, nullptr, &copy );
    g_r.ctx->CopyResource( copy, back );
    D3D11_MAPPED_SUBRESOURCE m;
    if ( SUCCEEDED( g_r.ctx->Map( copy, 0, D3D11_MAP_READ, 0, &m ) ) )
    {
        size_t row = (size_t)d.Width * 4, size = row * d.Height;
        u8 *out = (u8 *)malloc( 54 + size );
        BITMAPFILEHEADER fh = { 0x4d42, (DWORD)( 54 + size ), 0, 0, 54 };
        BITMAPINFOHEADER ih = { 40, (LONG)d.Width, -(LONG)d.Height, 1, 32, BI_RGB, (DWORD)size, 0, 0, 0, 0 };
        memcpy( out, &fh, 14 );
        memcpy( out + 14, &ih, 40 );
        for ( UINT y = 0; y < d.Height; ++y ) memcpy( out + 54 + y * row, (u8 *)m.pData + y * m.RowPitch, row );
        os_write_file( path, out, 54 + size );
        free( out );
        g_r.ctx->Unmap( copy, 0 );
    }
    copy->Release();
    back->Release();
}

void r_frame( const R_Frame *f, const char *shot_path, bool vsync )
{
    if ( f->width <= 0 || f->height <= 0 ) return;
    // One wait for every frame shown, wherever the frame came from. The display hands back a
    // turn for each one, so a frame that took none leaves a spare: from then on no wait
    // waits, and every frame queues behind another.
    if ( vsync ) r_wait();
    g_r.waited = false;
    ID3D11DeviceContext *c = g_r.ctx;
    if ( f->width != g_r.width || f->height != g_r.height || !g_r.target )
    {
        c->OMSetRenderTargets( 0, nullptr, nullptr );
        if ( g_r.target ) { g_r.target->Release(); g_r.target = nullptr; }
        g_r.swap->ResizeBuffers( 0, f->width, f->height, DXGI_FORMAT_UNKNOWN, DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT );
        ID3D11Texture2D *back = nullptr;
        g_r.swap->GetBuffer( 0, IID_PPV_ARGS( &back ) );
        g_r.dev->CreateRenderTargetView( back, nullptr, &g_r.target );
        back->Release();
        g_r.width  = f->width;
        g_r.height = f->height;
    }
    ProbeFrame *probe = r_probe.on ? probe_begin() : nullptr;
    upload( 0, f->rects, f->rect_count, sizeof( R_Rect ) );
    upload( 1, f->segs, f->seg_count, sizeof( R_Seg ) );
    D3D11_MAPPED_SUBRESOURCE m;
    c->Map( g_r.constants, 0, D3D11_MAP_WRITE_DISCARD, 0, &m );
    float k[4] = { (float)f->width, (float)f->height, f->text_gamma, 0 };
    memcpy( m.pData, k, 16 );
    c->Unmap( g_r.constants, 0 );

    float clear[4];
    for ( int i = 0; i < 4; ++i ) clear[i] = ( ( f->clear >> ( 24 - 8 * i ) ) & 255 ) / 255.f;
    c->ClearRenderTargetView( g_r.target, clear );
    c->OMSetRenderTargets( 1, &g_r.target, nullptr );
    D3D11_VIEWPORT vp = { 0, 0, (float)f->width, (float)f->height, 0, 1 };
    c->RSSetViewports( 1, &vp );
    c->RSSetState( g_r.raster );
    c->OMSetBlendState( g_r.blend, nullptr, 0xffffffff );
    c->IASetPrimitiveTopology( D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP );
    c->VSSetConstantBuffers( 0, 1, &g_r.constants );
    c->PSSetConstantBuffers( 0, 1, &g_r.constants );
    c->PSSetShaderResources( 0, 1, &g_r.atlas_view );
    c->PSSetSamplers( 0, 1, &g_r.sampler );
    int bound = -1;
    for ( int i = 0; i < f->run_count; ++i )
    {
        const R_Run *run = &f->runs[i];
        int kind = run->segs ? 1 : 0;
        if ( kind != bound )
        {
            UINT stride = kind ? sizeof( R_Seg ) : sizeof( R_Rect ), zero = 0;
            c->IASetInputLayout( g_r.layout[kind] );
            c->IASetVertexBuffers( 0, 1, &g_r.buf[kind], &stride, &zero );
            c->VSSetShader( g_r.vs[kind], nullptr, 0 );
            c->PSSetShader( g_r.ps[kind], nullptr, 0 );
            bound = kind;
        }
        D3D11_RECT sc = { (LONG)floorf( run->clip.x0 ), (LONG)floorf( run->clip.y0 ), (LONG)ceilf( run->clip.x1 ), (LONG)ceilf( run->clip.y1 ) };
        c->RSSetScissorRects( 1, &sc );
        c->DrawInstanced( 4, run->count, 0, run->first );
    }
    if ( shot_path ) write_shot( shot_path );
    if ( probe ) { c->End( probe->end ); c->End( probe->disjoint ); }
    g_r.swap->Present( vsync ? 1 : 0, 0 );
    if ( probe )
    {
        g_r.swap->GetLastPresentCount( &probe->id );
        probe->read_at = f->read_at;
        probe_shown();
    }
}
