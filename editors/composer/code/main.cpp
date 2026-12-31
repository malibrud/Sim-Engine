#pragma once
#include "app.cpp"

// composer [file.se | file.se-sim]
//
// The rest are for looking at the program from a script, with no visible window:
//   --shot out.bmp   draw one settled frame to a file and exit
//   --bench N        pan and zoom for N frames, print the frame times and exit
//   --show           with --bench: in a visible window, paced by the display
//   --drag N         in the real window and loop: drag the canvas for N frames, print how far
//                    the picture is behind the mouse, and exit
//   --hover X,Y      rest the mouse there first, for a picture of a tooltip
//   --run            run the simulation first, for a picture of its curves
//   --size WxH  --theme NAME  --wires N  --grid N  --select NAME  --zoom Z  --log  --library
int main( int argc, char **argv )
{
    if ( argc == 3 && !strcmp( argv[1], "--run-model" ) ) return run_model( argv[2] );
    const char *file = nullptr, *shot = nullptr, *theme = nullptr, *select = nullptr;
    int w = 1500, h = 940, bench = 0, drag = 0, wires = -1, grid = -1;
    float zoom = 0;
    V2 hover = { -1, -1 };
    bool show = false, log = false, library = false, run = false;
    for ( int i = 1; i < argc; ++i )
    {
        auto is = [&]( const char *name ) { return !strcmp( argv[i], name ); };
        bool more = i + 1 < argc;
        if ( is( "--shot" ) && more )        shot = argv[++i];
        else if ( is( "--bench" ) && more )  bench = atoi( argv[++i] );
        else if ( is( "--drag" ) && more )   drag = atoi( argv[++i] );
        else if ( is( "--size" ) && more )   { if ( sscanf( argv[++i], "%dx%d", &w, &h ) != 2 ) return 2; }
        else if ( is( "--theme" ) && more )  theme = argv[++i];
        else if ( is( "--wires" ) && more )  wires = atoi( argv[++i] );
        else if ( is( "--grid" ) && more )   grid = atoi( argv[++i] );
        else if ( is( "--select" ) && more ) select = argv[++i];
        else if ( is( "--hover" ) && more )  { if ( sscanf( argv[++i], "%f,%f", &hover.x, &hover.y ) != 2 ) return 2; }
        else if ( is( "--zoom" ) && more )   zoom = strtof( argv[++i], nullptr );
        else if ( is( "--show" ) )           show = true;
        else if ( is( "--log" ) )            log = true;
        else if ( is( "--run" ) )            run = true;
        else if ( is( "--library" ) )        library = true;
        else if ( is( "--settings" ) )       g_sim.all = true;
        else if ( argv[i][0] != '-' )        file = argv[i];
        else { fprintf( stderr, "composer: unknown option %s\n", argv[i] ); return 2; }
    }
    App *a = &g_app;
    bool script = shot || bench;
    if ( !app_init() ) return 1;
    if ( !script && !drag ) state_load();
    if ( theme ) snprintf( a->theme_name, sizeof a->theme_name, "%s", theme );
    if ( wires >= 0 ) g_canvas.wire_style = clamp_of( wires, 0, WIRE_STYLES - 1 );
    if ( grid >= 0 )  g_canvas.grid_style = clamp_of( grid, 0, GRID_STYLES - 1 );
    if ( log )        a->panels[PANEL_LOG].open = true;
    if ( library )    a->show_library = true;

    if ( !os_window_open( "Composer", w, h, !script, app_frame ) ) os_fatal( "cannot open a window" );
    if ( !r_init( os_window_handle() ) ) os_fatal( "cannot start " R_NAME );
    theme_load( a->theme_name, true );
    if ( file ) doc_open( file, false );
    else doc_start();
    if ( select ) snprintf( a->keep_sel, sizeof a->keep_sel, "%s", select );

    if ( script )
    {
        a->vsync = false;
        g_os.fake_input = true;                 // wherever the real mouse is, it is not part of this
        g_os.fake_mouse = { -10, -10 };
        double give_up = os_time() + 60;
        while ( ( a->loading || !a->doc ) && os_time() < give_up ) { os_poll( 5 ); app_frame(); }
        for ( int i = 0; i < 5; ++i ) app_frame();
        if ( run ) for ( sim_run(); ( g_sim.run_due || g_run.busy || g_run.data ) && os_time() < give_up; ) { os_poll( 5 ); app_frame(); }
        if ( zoom > 0 )
        {
            if ( g_canvas.sel_item >= 0 ) canvas_show_item( a->doc, g_canvas.sel_item );
            if ( g_canvas.sel_group >= 0 ) canvas_show_group( a->doc, g_canvas.sel_group );
            g_canvas.to.zoom = zoom;
            g_canvas.cam = g_canvas.to;
        }
        if ( hover.x >= 0 ) g_os.fake_mouse = hover;
        double settle_by = os_time() + 3;
        for ( int i = 0; i < 3 || ( g_ui.animating && os_time() < settle_by ); ++i ) app_frame();
        if ( bench )
        {
            Array<float> ms = {};
            Arena keep = {};
            Camera home = g_canvas.cam;
            if ( show ) { a->vsync = true; os_window_show(); }
            double prev = os_time();
            for ( int i = 0; i < bench; ++i )
            {
                float t = (float)i / bench * 6.2832f;
                g_canvas.cam.zoom = home.zoom * expf( 1.2f * ( 1 - cosf( t * 3 ) ) );
                g_canvas.cam.at = { home.at.x + sinf( t ) * rect_w( a->doc->bounds ) * 0.3f, home.at.y + cosf( t * 2 ) * rect_h( a->doc->bounds ) * 0.2f };
                g_canvas.to = g_canvas.cam;
                double t0 = os_time();
                if ( show ) { r_wait(); os_poll( 0 ); }
                app_frame();
                double now = os_time();
                push( &keep, &ms, (float)( ( now - ( show ? prev : t0 ) ) * 1000 ) );
                prev = now;
            }
            for ( int i = 1; i < ms.count; ++i ) for ( int j = i; j > 0 && ms[j] < ms[j - 1]; --j ) swap_of( ms[j], ms[j - 1] );
            printf( "%d items, %d wires: load %.1f ms, layout %.1f ms\n", a->doc->items.count, a->doc->wires.count, a->doc->load_ms, a->doc->layout_ms );
            printf( show ? "from frame to frame: median %.2f ms, 99%% %.2f ms, worst %.2f ms\n" : "frame, build + submit: median %.2f ms, 99%% %.2f ms, worst %.2f ms\n", ms[ms.count / 2], ms[ms.count * 99 / 100], ms[ms.count - 1] );
        }
        if ( shot ) { snprintf( a->shot, sizeof a->shot, "%s", shot ); app_frame(); }
        for ( int i = 0; i < a->log.count; ++i ) if ( a->log[i].level ) printf( "%s\n", a->log[i].text.p );
        sim_quit();
        return a->doc ? 0 : 1;
    }

    app_frame();
    os_window_show();
    int dragged = 0;
    int settle = 3;                 // a click can change what the next frame shows
    while ( !a->quit )
    {
        // Nothing moving: sleep until there is input, waking now and then to look at the
        // files being watched.
        os_poll( settle > 0 || g_ui.animating ? 0 : 200 );
        static V2 last_mouse;
        V2 m = os_mouse();
        u64 theme_was = a->theme_time;
        watch_files();
        bool due = os_event_count() || g_ui.animating || a->loaded || g_freeze.done || g_run.checked || g_run.data || ( g_sim.data && !g_sim.data->done ) || theme_was != a->theme_time || m.x != last_mouse.x || m.y != last_mouse.y || g_ui.active;
        if ( due ) settle = 3;
        last_mouse = m;
        if ( settle <= 0 ) continue;
        --settle;
        if ( drag && a->doc && !a->loading )
        {
            g_os.fake_input = r_probe.on = true;
            float t = dragged * 0.05f;
            g_os.fake_mouse = { 700 + 250 * sinf( t ), 450 + 150 * cosf( t ) };
            if ( dragged == 2 ) add_event( EV_MOUSE_DOWN )->key = MOUSE_LEFT;
            if ( ++dragged > drag ) break;
        }
        // Wait for the display first and read the input after, so what is drawn is current. A
        // frame takes a fraction of the time there is for it, and once drawn it only waits; so
        // that waiting is done before the mouse is read. Half the time is kept in hand, and
        // when the display was not waited for, frames are running late or just starting.
        if ( r_wait() ) os_sleep( os_refresh_period() * 0.5 - a->cpu_worst * 0.001 );
        os_poll( 0 );
        app_frame();
    }
    if ( drag )
    {
        auto line = []( const char *what, Array<float> v )
        {
            if ( !v.count ) { printf( "%s: nothing measured\n", what ); return; }
            std::sort( v.v, v.v + v.count );
            printf( "%-34s median %6.2f ms, 99%% %6.2f ms, worst %6.2f ms  (%d)\n", what, v[v.count / 2], v[v.count * 99 / 100], v[v.count - 1], v.count );
        };
        line( "mouse read to picture shown:", r_probe.lag_ms );
        line( "GPU, one frame:", r_probe.gpu_ms );
        line( "waiting for the display:", r_probe.wait_ms );
        printf( "CPU, one frame: %.2f ms; window %dx%d\n", a->cpu_ms, g_r.width, g_r.height );
        return 0;
    }
    while ( g_freeze.busy && !g_freeze.done ) os_sleep( 0.01 );      // not half of the copies
    state_save();
    sim_quit();
    return 0;
}
