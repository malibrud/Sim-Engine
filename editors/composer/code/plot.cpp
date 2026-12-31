#pragma once
// The curves of a run. Channels with the same unit from the same place share a plot, and all plots
// share one stretch of time: the mouse reads all of them at once, and a drag across one of them
// zooms every one.
#include "details.cpp"

struct Plot { int first, count; Str place, unit; };         // `first` and `count` into `order`
struct Plots { Array<Plot> list; Array<int> order; };

static Str place_of( Str path )                     // `wash.aout` of `wash.aout.x`
{
    int n = path.n;
    while ( n > 0 && path.p[n - 1] != '.' ) --n;
    return { path.p, max_of( n - 1, 0 ) };
}
static Str last_part( Str path ) { const Str at = place_of( path ); return at.n ? Str{ path.p + at.n + 1, path.n - at.n - 1 } : path; }
static Plots plots_of( Arena *a, const RunData *d )
{
    const int MOST = 6;             // colors that can be told apart
    Plots out = {};
    bool *done = push_array<bool>( a, d->paths.count );
    for ( int i = 0; i < d->paths.count; ++i )
    {
        if ( done[i] ) continue;
        Plot p = { out.order.count, 0, place_of( d->paths[i] ), d->units[i] };
        for ( int k = i; k < d->paths.count && p.count < MOST; ++k )
            if ( !done[k] && str_eq( place_of( d->paths[k] ), p.place ) && str_eq( d->units[k], p.unit ) ) { done[k] = true; push( a, &out.order, k ); ++p.count; }
        push( a, &out.list, p );
    }
    return out;
}
static Color curve_color( int i )
{
    const Color all[6] = { T().pkg_math, T().select, T().pkg_sig, T().pkg_net, T().text_state, T().text_type };
    return all[i % 6];
}
// 1, 2 or 5 times a power of ten, so that about `want` of them cover `span`.
static double tick_step( double span, int want )
{
    if ( !( span > 0 ) ) return 1;
    const double raw = span / max_of( want, 1 ), base = pow( 10, floor( log10( raw ) ) ), f = raw / base;
    return base * ( f <= 1.5 ? 1 : f <= 3.5 ? 2 : f <= 7.5 ? 5 : 10 );
}
static Str tick_text( double v, double step )
{
    if ( fabs( v ) < step * 1e-6 ) v = 0;
    const int digits = clamp_of( (int)-floor( log10( step ) + 1e-9 ), 0, 12 );
    if ( fabs( v ) >= 1e6 || ( v != 0 && step < 1e-4 ) ) return str_fmt( ui_arena(), "%.3g", v );
    return str_fmt( ui_arena(), "%.*f", digits, v );
}

struct PlotLook { const RunData *d; const int *order; Plot plot; bool faded; };
static Rect plot_inside( Rect r ) { return { r.x0 + S( 46 ), r.y0 + S( 24 ), r.x1 - S( 10 ), r.y1 - S( 18 ) }; }
static double time_from() { return g_sim.from; }
static double time_to() { return g_sim.to > g_sim.from ? g_sim.to : g_sim.data ? g_sim.data->end : 1; }
static void plot_draw( Box *b )
{
    const PlotLook& k = *(const PlotLook *)b->user;
    const RunData *d = k.d;
    const int n = d->paths.count, rows = d->rows;
    const Rect r = b->rect, in = plot_inside( r );
    if ( rect_w( in ) < 20 || rect_h( in ) < 10 ) return;
    const double t0 = time_from(), t1 = max_of( time_to(), t0 + 1e-12 );
    const int first = clamp_of( (int)floor( t0 / d->dt ), 0, max_of( rows - 1, 0 ) ), last = clamp_of( (int)ceil( t1 / d->dt ), 0, max_of( rows - 1, 0 ) );
    // The heights are those of what is in sight.
    double lo = INFINITY, hi = -INFINITY;
    for ( int c = 0; c < k.plot.count; ++c )
        for ( int i = first; i <= last && i < rows; ++i ) { const float v = d->v[(size_t)i * n + k.order[k.plot.first + c]]; if ( isfinite( v ) ) { lo = min_of( lo, (double)v ); hi = max_of( hi, (double)v ); } }
    if ( !( lo <= hi ) ) { lo = -1; hi = 1; }
    if ( hi - lo <= max_of( fabs( hi ), fabs( lo ) ) * 1e-6 ) { const double by = fabs( hi ) < 1e-9 ? 1.0 : fabs( hi ) * 0.1; lo -= by; hi += by; }
    const double room = ( hi - lo ) * 0.06;
    lo -= room;
    hi += room;
    auto x_of = [&]( double t ) { return in.x0 + (float)( ( t - t0 ) / ( t1 - t0 ) ) * rect_w( in ); };
    auto y_of = [&]( double v ) { return in.y1 - (float)( ( v - lo ) / ( hi - lo ) ) * rect_h( in ); };
    const float thin = max_of( 1.f, floorf( g_ui.scale ) ), size = S( T().small_size - 1.5f );
    d_rect( in, T().field_bg );
    const double ys = tick_step( hi - lo, max_of( (int)( rect_h( in ) / S( 26 ) ), 2 ) ), xs = tick_step( t1 - t0, max_of( (int)( rect_w( in ) / S( 60 ) ), 2 ) );
    for ( double v = ceil( lo / ys ) * ys; v <= hi; v += ys )
    {
        const float y = floorf( y_of( v ) );
        d_rect( { in.x0, y, in.x1, y + thin }, fabs( v ) < ys * 1e-6 ? T().panel_line : color_fade( T().panel_line, 0.55f ) );
        d_text_in( FONT_UI, size, { r.x0, y - S( 8 ), in.x0 - S( 5 ), y + S( 8 ) }, T().text_muted, tick_text( v, ys ), ALIGN_RIGHT );
    }
    for ( double t = ceil( t0 / xs - 1e-9 ) * xs; t <= t1 * ( 1 + 1e-9 ); t += xs )
    {
        const float x = floorf( x_of( t ) );
        d_rect( { x, in.y0, x + thin, in.y1 }, color_fade( T().panel_line, 0.55f ) );
        d_text_in( FONT_UI, size, { x - S( 30 ), in.y1 + S( 1 ), x + S( 30 ), r.y1 }, T().text_muted, tick_text( t, xs ), ALIGN_CENTER );
    }
    const float width = max_of( 1.4f * g_ui.scale, 1.f ), fade = k.faded ? 0.4f : 1.f;
    d_push_clip( rect_grow( in, thin ) );
    for ( int c = k.plot.count; c-- > 0; )          // the first on top
    {
        const int at = k.order[k.plot.first + c];
        const Color color = color_fade( curve_color( c ), fade );
        auto value = [&]( int i ) { return d->v[(size_t)i * n + at]; };
        const double per = ( last - first + 1 ) / max_of( (double)rect_w( in ), 1.0 );
        V2 prev = {};
        bool have = false;
        auto to = [&]( V2 p ) { if ( have ) d_line( prev, p, width, color ); prev = p; have = true; };
        if ( per <= 2 )
            for ( int i = first; i <= last && i < rows; ++i ) { if ( !isfinite( value( i ) ) ) { have = false; continue; } to( { x_of( i * d->dt ), y_of( value( i ) ) } ); }
        else
            // More of them than pixels: from the lowest to the highest in each, so that no peak is lost.
            for ( int x = 0; x < (int)rect_w( in ); ++x )
            {
                const int from = first + (int)( x * per ), end = min_of( first + (int)( ( x + 1 ) * per ) + 1, rows );
                int low = -1, high = -1;
                for ( int i = from; i < end; ++i ) if ( isfinite( value( i ) ) ) { if ( low < 0 || value( i ) < value( low ) ) low = i; if ( high < 0 || value( i ) > value( high ) ) high = i; }
                if ( low < 0 ) { have = false; continue; }
                to( { in.x0 + x, y_of( value( min_of( low, high ) ) ) } );
                if ( low != high ) to( { in.x0 + x + 0.5f, y_of( value( max_of( low, high ) ) ) } );
            }
    }
    const int row = g_sim.at >= 0 && rows ? clamp_of( (int)floor( g_sim.at / d->dt + 0.5 ), 0, rows - 1 ) : -1;
    if ( row >= 0 )
    {
        const float x = floorf( x_of( row * d->dt ) );
        d_rect( { x, in.y0, x + thin, in.y1 }, color_fade( T().text, 0.45f ) );
        for ( int c = 0; c < k.plot.count; ++c )
        {
            const float v = d->v[(size_t)row * n + k.order[k.plot.first + c]], h = S( 3 );
            if ( isfinite( v ) ) d_rect( { x - h, y_of( v ) - h, x + h, y_of( v ) + h }, curve_color( c ), h );
        }
    }
    if ( g_sim.dragging ) { const float a = x_of( g_sim.drag_from ), z = x_of( g_sim.at ); d_rect( { min_of( a, z ), in.y0, max_of( a, z ), in.y1 }, color_fade( T().accent, 0.2f ) ); }
    d_pop_clip();
    if ( row >= 0 )                 // the time, over the axis
    {
        const Str t = str_fmt( ui_arena(), "%.5g s", row * d->dt );
        const float half = text_width( FONT_UI, size, t ) * 0.5f + S( 4 ), x = clamp_of( x_of( row * d->dt ), in.x0 + half, in.x1 - half );
        const Rect at = { x - half, in.y1 + S( 1 ), x + half, r.y1 };
        d_rect( at, T().panel_line, S( 3 ) );
        d_text_in( FONT_UI, size, at, T().text, t, ALIGN_CENTER );
    }
    // The place, then each name in the color of its curve, with its value where the mouse is.
    float x = r.x0 + S( 10 );
    const float text = S( T().small_size );
    auto word = [&]( FontId font, Color color, Str s )
    {
        if ( x < r.x1 ) d_text_in( font, text, { x, r.y0 + S( 3 ), r.x1, r.y0 + S( 22 ) }, color, s );
        x += text_width( font, text, s ) + S( 7 );
    };
    // Where the values would not fit, they are said with fewer digits, and then without the place.
    const char *digits = "%.5g";
    auto whole = [&]( bool place )
    {
        float w = place && k.plot.place.n ? text_width( FONT_UI, text, k.plot.place ) + S( 7 ) : 0;
        for ( int c = 0; c < k.plot.count; ++c )
        {
            const int at = k.order[k.plot.first + c];
            w += text_width( FONT_BOLD, text, last_part( d->paths[at] ) ) + text_width( FONT_UI, text, str_fmt( ui_arena(), digits, d->v[(size_t)row * n + at] ) ) + S( 14 );
        }
        return w;
    };
    if ( row >= 0 && whole( true ) > rect_w( r ) - S( 12 ) ) digits = "%.3g";
    if ( k.plot.place.n && ( row < 0 || whole( true ) <= rect_w( r ) - S( 12 ) ) ) word( FONT_UI, T().text_muted, k.plot.place );
    for ( int c = 0; c < k.plot.count; ++c )
    {
        const int at = k.order[k.plot.first + c];
        word( FONT_BOLD, curve_color( c ), last_part( d->paths[at] ) );
        if ( row >= 0 ) word( FONT_UI, T().text, str_fmt( ui_arena(), digits, d->v[(size_t)row * n + at] ) );
    }
    if ( k.plot.unit.n && !str_eq( k.plot.unit, str( "-" ) ) ) word( FONT_UI, T().text_unit, k.plot.unit );
}

static void curves_panel( float width )
{
    SimState *s = &g_sim;
    Box *area = ui_box( BOX_COLUMN, fill(), fill() );
    ui_push( area );
    const RunData *d = s->data;
    const float pad = S( T().pad );
    auto note = [&]( Str text, Color c ) { ui_push( ui_box( BOX_COLUMN, fill(), sum_size() ) ); ui_gap( S( 4 ) ); ui_push( ui_box( 0, fill(), sum_size() ) ); ui_space( pad ); ui_push( ui_box( BOX_COLUMN, px( width - 2 * pad ), sum_size() ) ); ui_prose( text, width - 2 * pad, c ); ui_pop(); ui_pop(); ui_pop(); };
    s->at = -1;
    const bool busy = g_run.busy && g_run.phase >= RUN_BUILDING;
    if ( d && d->done && d->failed.n )
    {
        note( d->failed, T().warn );
        ui_pop();
        return;
    }
    if ( !d || !d->rows || !d->paths.count )
    {
        if ( s->file && s->check && !s->check->ok )  note( str( "It can't run yet. What is in the way is on the left." ), T().warn );
        else if ( busy )                             note( str( g_run.phase == RUN_BUILDING ? "Building the model..." : "Running..." ), T().text_muted );
        else if ( d && d->done && !d->paths.count )  note( str( "It ran, and nothing was recorded. Add a curve on the left." ), T().text_muted );
        else if ( s->file && s->view.ok && !s->view.root.n ) note( str( "Open a simulation that includes it to see curves." ), T().text_muted );
        else if ( s->file )                          note( str( "Press Run, or Ctrl+R, to see its curves here." ), T().text_muted );
        ui_pop();
        return;
    }
    if ( g_run.stale && s->ran && !busy ) note( s->check && !s->check->ok ? str( "These are the curves from before. It can't run yet: what is in the way is on the left." ) : str( "These curves are from before the last change. Run to see the new ones." ), T().warn );
    if ( d->done && d->stopped.n ) note( d->stopped, T().warn );
    for ( int i = 0; d->done && i < min_of( d->log.count, 3 ); ++i ) note( { d->log[i].p + 1, d->log[i].n - 1 }, T().warn );
    if ( d->done && d->log.count > 3 ) note( str_fmt( ui_arena(), "and %d more like that.", d->log.count - 3 ), T().warn );
    // As many beside each other as leave each a fair width, and tall enough to read, or else it scrolls.
    const Plots plots = plots_of( ui_arena(), d );
    const int count = plots.list.count;
    Box *list = ui_box( BOX_COLUMN | BOX_SCROLL | BOX_CLIP, fill(), fill(), ui_key( "curves" ) );
    ui_push( list );
    const float room = list->state ? g_app.side_size[g_app.panels[PANEL_SIM].side] * g_ui.scale - S( T().row_height + 4 ) : 200;
    int across = 1;
    for ( const int most = max_of( (int)( width / S( 250 ) ), 1 ); across < min_of( most, count ) && floorf( room / ( ( count + across - 1 ) / across ) ) < S( 150 ); ) ++across;
    const int down = ( count + across - 1 ) / across;
    const float tall = max_of( floorf( room / down ), S( 120 ) );
    for ( int y = 0; y < down; ++y )
    {
        ui_push( ui_box( 0, fill(), px( tall ) ) );
        for ( int x = 0; x < across; ++x )
        {
            const int i = y * across + x;
            Box *b = ui_box( i < count ? BOX_CLICK : 0, px( floorf( ( width - S( 10 ) ) / across ) ), fill(), i < count ? ui_key( "plot", i + 1 ) : 0 );
            if ( i >= count ) continue;
            PlotLook *look = push_array<PlotLook>( ui_arena(), 1 );
            *look = { d, plots.order.v, plots.list[i], g_run.stale };
            b->user = look;
            b->draw = plot_draw;
            const Signal sig = ui_signal( b );
            if ( !sig.hover && !sig.down ) continue;
            for ( int h = 0; h < g_ui.hits.count; ++h )
            {
                if ( g_ui.hits[h].key != b->key ) continue;
                const Rect in = plot_inside( g_ui.hits[h].rect );
                const double t = time_from() + ( time_to() - time_from() ) * clamp_of( ( g_ui.mouse.x - in.x0 ) / max_of( rect_w( in ), 1.f ), 0.f, 1.f );
                s->at = (float)t;
                if ( sig.pressed ) { s->drag_from = (float)t; s->dragging = false; }
                if ( sig.dragging ) s->dragging = true;
            }
        }
        ui_pop();
    }
    ui_pop();
    ui_pop();
    if ( s->dragging && !g_ui.active )
    {
        s->dragging = false;
        const float a = min_of( s->drag_from, s->at ), z = max_of( s->drag_from, s->at );
        if ( s->at >= 0 && z - a > d->dt * 2 ) { s->from = a; s->to = z; }
    }
    if ( g_ui.double_clicked && s->at >= 0 ) s->from = s->to = 0;
}
