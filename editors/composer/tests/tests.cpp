#pragma once
// Tests for the parts that can be right or wrong without anyone looking: loading, layout, and
// what a click does. The last group runs the real program in a hidden window with a mouse of
// its own.
#include "../code/app.cpp"

static int g_checks, g_failed;
#define CHECK( cond, ... ) do { ++g_checks; if ( !( cond ) ) { ++g_failed; printf( "FAILED %s:%d  %s  ", __FILE__, __LINE__, #cond ); printf( __VA_ARGS__ ); printf( "\n" ); } } while ( 0 )

static int item( const Doc *d, const char *name )
{
    for ( int i = 0; i < d->items.count; ++i ) if ( !strcmp( d->items[i].name.p, name ) ) return i;
    return -1;
}

// What makes a drawing correct, whatever it looks like.
static void check_layout( const Doc *d )
{
    for ( int i = 0; i < d->items.count; ++i )
    {
        const Item& a = d->items[i];
        CHECK( a.x == floorf( a.x ) && a.y == floorf( a.y ), "%s: %s is off the grid at %g, %g", d->name.p, a.name.p, a.x, a.y );
        for ( int j = i + 1; j < d->items.count; ++j ) CHECK( !rect_touch( item_rect( a ), item_rect( d->items[j] ) ), "%s: %s overlaps %s", d->name.p, a.name.p, d->items[j].name.p );
        for ( int g = 0; g < d->groups.count; ++g )
        {
            const Group& G = d->groups[g];
            bool member = false;
            for ( int up = a.group; up >= 0; up = d->groups[up].parent ) member |= up == g;
            Rect r = { G.x, G.y, G.x + G.w, G.y + G.h };
            if ( member ) CHECK( a.x >= r.x0 && a.y >= r.y0 && a.x + a.w <= r.x1 && a.y + a.h <= r.y1, "%s: %s sticks out of %s", d->name.p, a.name.p, G.label.p );
            else CHECK( !rect_touch( item_rect( a ), r ), "%s: %s sits on %s", d->name.p, a.name.p, G.label.p );
        }
    }
    // On the left edge the inputs are under the settings, with a heading's room between them.
    // Each kind is one list without holes.
    for ( ItemKind kind : { ITEM_SETTING, ITEM_INPUT, ITEM_OUTPUT } )
    {
        int n = 0;
        float lo = 1e9f, hi = -1e9f;
        for ( int i = 0; i < d->items.count; ++i ) if ( d->items[i].kind == kind ) { ++n; lo = min_of( lo, d->items[i].y ); hi = max_of( hi, d->items[i].y ); }
        CHECK( !n || hi - lo == 2 * ( n - 1 ), "%s: %d names of kind %d from %g to %g", d->name.p, n, kind, lo, hi );
    }
    float settings_end = -1e9f, inputs_from = 1e9f;
    for ( int i = 0; i < d->items.count; ++i )
    {
        const Item& it = d->items[i];
        if ( it.kind == ITEM_SETTING ) settings_end = max_of( settings_end, it.y + it.h );
        if ( it.kind == ITEM_INPUT )   inputs_from = min_of( inputs_from, it.y );
    }
    CHECK( inputs_from - settings_end >= layout::KINDS_GAP, "%s: the settings end at %g, the inputs start at %g", d->name.p, settings_end, inputs_from );
    int style = g_canvas.wire_style;
    g_canvas.wire_style = WIRE_SQUARE;
    g_canvas.built_for = nullptr;
    canvas_build( d );
    for ( int w = 0; w < d->wires.count; ++w )
    {
        const Wire& x = d->wires[w];
        const Array<V2>& p = g_canvas.paths[w].whole.pts;
        CHECK( p.count >= 2, "%s: wire %d has no path", d->name.p, w );
        if ( p.count < 2 ) continue;
        const Item &s = d->items[x.src], &t = d->items[x.dst];
        V2 from = { s.x + s.w, s.y + layout::item_port_y( &s, x.src_port, true ) }, to = { t.x, t.y + layout::item_port_y( &t, layout::wire_port( x ), false ) };
        V2 a = p[0], b = p[p.count - 1];
        CHECK( fabsf( a.x - from.x ) + fabsf( a.y - from.y ) < 0.01f, "%s: %s starts at %g,%g not %g,%g", d->name.p, s.name.p, a.x, a.y, from.x, from.y );
        CHECK( fabsf( b.x - to.x ) + fabsf( b.y - to.y ) < 0.01f, "%s: wire to %s ends at %g,%g not %g,%g", d->name.p, t.name.p, b.x, b.y, to.x, to.y );
        for ( int k = 1; k < p.count; ++k )
        {
            V2 q = p[k - 1], r = p[k];
            CHECK( fabsf( q.x - r.x ) < 0.01f || fabsf( q.y - r.y ) < 0.01f, "%s: a slanted wire from %s to %s", d->name.p, s.name.p, t.name.p );
            Rect run = { min_of( q.x, r.x ) - 0.01f, min_of( q.y, r.y ) - 0.01f, max_of( q.x, r.x ) + 0.01f, max_of( q.y, r.y ) + 0.01f };
            for ( int i = 0; i < d->items.count; ++i )
                if ( !d->placed || d->items[i].kind != ITEM_VALUE ) CHECK( !rect_touch( run, rect_grow( item_rect( d->items[i] ), -0.05f ) ), "%s: the wire from %s to %s runs under %s", d->name.p, s.name.p, t.name.p, d->items[i].name.p );
        }
    }
    // No wire runs through a group's title.
    for ( int g = 0; g < d->groups.count; ++g )
        for ( int w = 0; w < d->wires.count; ++w )
        {
            if ( !d->groups[g].label.n ) continue;
            const Array<V2>& p = g_canvas.paths[w].whole.pts;
            Rect title = follow::title_box( d->groups[g] );
            for ( int k = 1; k < p.count; ++k )
            {
                Rect run = { min_of( p[k - 1].x, p[k].x ), min_of( p[k - 1].y, p[k].y ), max_of( p[k - 1].x, p[k].x ), max_of( p[k - 1].y, p[k].y ) };
                CHECK( !rect_touch( rect_grow( run, 0.01f ), rect_grow( title, -0.05f ) ), "%s: the wire on line %d runs through the title of %s", d->name.p, d->wires[w].line, d->groups[g].label.p );
            }
        }
    // A signal goes through a group's edge in one place, and only if it has an end inside.
    for ( int g = 0; g < d->groups.count; ++g )
    {
        const Group& G = d->groups[g];
        for ( int n = 0; n < d->net_count; ++n )
        {
            bool any = false;
            V2 first = {};
            for ( int w = 0; w < d->wires.count; ++w )
            {
                if ( d->wires[w].net != n ) continue;
                V2 at = {};
                int times = edge_crossings( g_canvas.paths[w].whole.pts, { G.x, G.y, G.x + G.w, G.y + G.h }, &at );
                int want = in_group( d, d->wires[w].src, g ) != in_group( d, d->wires[w].dst, g );
                // Placed by hand, a wire may leave its own group and come back.
                CHECK( d->placed && ( in_group( d, d->wires[w].src, g ) || in_group( d, d->wires[w].dst, g ) ) ? ( times & 1 ) == want : times == want, "%s: the wire on line %d goes through the edge of %s %d times, not %d", d->name.p, d->wires[w].line, G.label.p, times, want );
                if ( !want ) continue;
                CHECK( d->placed || !any || fabsf( at.x - first.x ) + fabsf( at.y - first.y ) < 0.01f, "%s: %s has two ways through for the wire on line %d", d->name.p, G.label.p, d->wires[w].line );
                any = true;
                first = at;
            }
            int dots = 0;
            for ( int i = 0; i < g_canvas.dots.count; ++i ) dots += g_canvas.dots[i].net == n && g_canvas.dots[i].group == g;
            CHECK( d->placed ? dots >= (int)any : dots == (int)any, "%s: %d dots on the edge of %s for one signal", d->name.p, dots, G.label.p );
        }
    }
    // Different signals may cross but never share a stretch: that reads as one wire.
    struct Run { float at, lo, hi; int net, wire; bool tall; };
    Array<Run> runs = {};
    Arena scratch = {};
    for ( int w = 0; w < d->wires.count; ++w )
        for ( int k = 1; k < g_canvas.paths[w].whole.pts.count; ++k )
        {
            V2 q = g_canvas.paths[w].whole.pts[k - 1], r = g_canvas.paths[w].whole.pts[k];
            bool tall = fabsf( q.x - r.x ) < 0.01f;
            push( &scratch, &runs, tall ? Run{ q.x, min_of( q.y, r.y ), max_of( q.y, r.y ), d->wires[w].net, w, true }
                                        : Run{ q.y, min_of( q.x, r.x ), max_of( q.x, r.x ), d->wires[w].net, w, false } );
        }
    int shared = 0;
    for ( int i = 0; i < runs.count; ++i )
        for ( int j = i + 1; j < runs.count; ++j )
        {
            const Run &a = runs[i], &b = runs[j];
            // Two settings in one expression do meet, at the setting they both help to set.
            const Wire &p = d->wires[a.wire], &q = d->wires[b.wire];
            if ( p.sets && q.sets && p.dst == q.dst && p.dst_port == q.dst_port ) continue;
            if ( a.net == b.net || a.tall != b.tall || fabsf( a.at - b.at ) > 0.05f || min_of( a.hi, b.hi ) - max_of( a.lo, b.lo ) < 0.05f ) continue;
            if ( ++shared <= 3 ) printf( "  %s: the wires on lines %d and %d share a stretch at %s=%g\n", d->name.p, d->wires[a.wire].line, d->wires[b.wire].line, a.tall ? "x" : "y", a.at );
        }
    CHECK( !shared, "%s: %d shared stretches", d->name.p, shared );
    arena_free( &scratch );
    g_canvas.wire_style = style;
    g_canvas.built_for = nullptr;
}

static const char *g_repo;
static char g_lib[1024];
// Someone may have saved a layout in a file of the repo. The tests start from the text without.
static Str text_unplaced( Arena *a, const char *path, Str node )
{
    Str text = {}, out = {};
    CHECK( os_read_file( a, path, &text ), "%s", path );
    return edit_unplace( a, text, node, &out ) ? out : text;
}
static Doc *open_repo( const char *rel )
{
    char path[1200];
    snprintf( path, sizeof path, "%s/%s", g_repo, rel );
    Doc *d = doc_load( path, g_lib );
    if ( !d->placed ) return d;
    Arena a = {};
    Array<WorkText> copy = {};
    push( &a, &copy, WorkText{ str( path ), text_unplaced( &a, path, d->name ) } );
    doc_free( d );
    d = doc_load( path, g_lib, copy );
    CHECK( !d->placed, "%s still has a layout", path );
    arena_free( &a );
    return d;
}

static void test_classical()
{
    Doc *d = open_repo( "examples/washout/Classical.se" );
    CHECK( !d->unreadable && d->errors == 0, "%s", d->log.p );
    CHECK( d->composite && d->groups.count == 7, "groups %d", d->groups.count );
    int blocks = 0;
    for ( int i = 0; i < d->items.count; ++i ) blocks += d->items[i].kind == ITEM_BLOCK;
    CHECK( blocks == 33, "blocks %d", blocks );
    for ( int i = 0; i < d->items.count; ++i )
        for ( int p = 0; p < d->items[i].in.count; ++p ) CHECK( d->items[i].in[p].wires == 1, "%s.%s has %d", d->items[i].name.p, d->items[i].in[p].name.p, d->items[i].in[p].wires );
    for ( int w = 0; w < d->wires.count; ++w ) CHECK( !d->wires[w].bad_units, "wire %d on line %d", w, d->wires[w].line );
    int t = item( d, "tiltCalc" );
    CHECK( t >= 0 && !strcmp( d->items[t].full_type.p, "washout.TiltCalc" ), "tiltCalc" );
    CHECK( d->items[t].settings.count == 1 && d->items[t].settings[0].given, "tiltCalc.G" );
    const Item& head = d->items[item( d, "toHead" )];
    CHECK( strstr( head.about.p, "Carry an acceleration" ) && strstr( head.formula.p, "aout = ain + wd x r" ), "toHead: %s / %s", head.about.p, head.formula.p );
    CHECK( strstr( head.settings[0].brief.p, "lever arm" ) && !strcmp( head.settings[0].from.p, "headPos" ) && head.settings[0].real.p[0] == '{', "toHead.r: %s, %s from %s", head.settings[0].brief.p, head.settings[0].real.p, head.settings[0].from.p );
    CHECK( !strcmp( head.in[1].brief.p, "body angular rate" ), "toHead.w: %s", head.in[1].brief.p );
    // toDatum's equations come after its second paragraph, and there is more below them.
    const Item& datum = d->items[item( d, "toDatum" )];
    CHECK( strstr( datum.formula.p, "pout = p - (R r - r)\nvout" ) && strstr( datum.formula.p, "aout = a - R" ) && datum.more, "toDatum: %s", datum.formula.p );
    CHECK( strstr( datum.doc.p, "THE AXES ARE MIXED" ) && strstr( datum.doc.p, "exactly." ), "the whole comment: %s", datum.doc.p );
    CHECK( d->self.doc.n > 1000, "Classical's own comment is %d long", d->self.doc.n );
    const Item& q = d->items[item( d, "rotQ" )];
    CHECK( q.states.count == 4 && !strcmp( q.states[0].initial.p, "1.0" ) && strstr( q.states[0].brief.p, "no rotation" ), "rotQ has %d states", q.states.count );
    int s = item( d, "sf" );
    CHECK( !strcmp( d->items[s].in[0].type.p, "Vec3 (m/s^2)" ), "sf.a is %s", d->items[s].in[0].type.p );
    // Four blocks read grav and a fifth is set by it. It is drawn once, on the composite's
    // edge, above the inputs.
    int grav = 0;
    float highest = 1e9f, left = 1e9f;
    for ( int i = 0; i < d->items.count; ++i )
    {
        const Item& it = d->items[i];
        grav += !strcmp( it.name.p, "grav" );
        if ( it.kind == ITEM_INPUT ) highest = min_of( highest, it.y );
        if ( it.kind == ITEM_BLOCK ) left = min_of( left, it.x );
    }
    CHECK( grav == 1, "grav is drawn %d times", grav );
    const Item& g = d->items[item( d, "grav" )];
    CHECK( g.kind == ITEM_SETTING && g.group == -1 && g.out[0].wires == 5 && g.y + g.h <= highest && g.x + g.w < left, "grav: group %d, %d wires, at %g,%g", g.group, g.out[0].wires, g.x, g.y );
    // Every setting is up there with it, and a dashed line goes to each setting it sets.
    auto sets = [&]( const char *from, const char *to, const char *name )
    {
        for ( int i = 0; i < d->wires.count; ++i )
        {
            const Wire& w = d->wires[i];
            if ( w.sets && w.src == item( d, from ) && w.dst == item( d, to ) && !strcmp( wire_end( d, w ).name.p, name ) ) return true;
        }
        return false;
    };
    int on_edge = 0, dashed = 0;
    for ( int i = 0; i < d->wires.count; ++i ) dashed += d->wires[i].sets;
    CHECK( dashed == 11, "%d settings set by a setting", dashed );
    for ( int i = 0; i < d->items.count; ++i )
    {
        const Item& it = d->items[i];
        if ( it.kind != ITEM_SETTING ) continue;
        ++on_edge;
        CHECK( it.x + it.w == d->frame.x0 && it.y + it.h <= highest && !it.unused, "%s is at %g,%g", it.name.p, it.x, it.y );
    }
    CHECK( on_edge == 9 && d->settings.count == 9, "%d of %d settings", on_edge, d->settings.count );
    CHECK( sets( "rotLeak", "rotQ", "wc" ) && sets( "headPos", "toHead", "r" ) && sets( "headPos", "toDatum", "r" ), "whole settings" );
    CHECK( sets( "grav", "tiltCalc", "G" ) && !sets( "rotGain", "rotQ", "wc" ), "a field of a setting" );
    doc_free( d );
    d = open_repo( "examples/washout/Ditch.se" );
    int half = 0;
    for ( int i = 0; i < d->uses.count; ++i ) half += d->uses[i].from == item( d, "half" );
    for ( int i = 0; i < d->wires.count; ++i ) half += d->wires[i].sets && d->wires[i].src == item( d, "half" );
    CHECK( half == 6 && item( d, "pitchRate" ) >= 0, "half is in %d settings: alone, and in a sum", half );
    doc_free( d );
    // On a leaf node, a setting worked out from others.
    d = open_repo( "stdlib/se/sig/dt/LowPass2.se" );
    auto derives = [&]( const char *from, const char *to )
    {
        const Array<Port>& s = d->items[0].slots;
        for ( int i = 0; i < d->uses.count; ++i ) if ( !strcmp( s[d->uses[i].from].name.p, from ) && !strcmp( s[d->uses[i].to].name.p, to ) ) return true;
        return false;
    };
    CHECK( d->items.count == 1 && derives( "wn", "a2" ) && derives( "zeta", "a1" ) && !derives( "zeta", "a2" ), "LowPass2: %d uses", d->uses.count );
    check_layout( d );
    doc_free( d );
}

// Outputs that come from states alone, and the ones an input reaches within a pass.
static void test_dependence()
{
    auto out = []( const char *file, const char *block, const char *name, bool held, const char *direct )
    {
        Doc *d = open_repo( file );
        int i = *block ? item( d, block ) : 0, p = 0;
        if ( i < 0 || !d->items.count ) { CHECK( false, "%s has no %s", file, block ); doc_free( d ); return; }
        const Item& it = d->items[i];
        while ( p < it.out.count && strcmp( it.out[p].name.p, name ) ) ++p;
        CHECK( p < it.out.count && it.out[p].held == held && !strcmp( it.out[p].direct.n ? it.out[p].direct.p : "", direct ), "%s %s.%s: held %d, direct on '%s'", file, block, name, p < it.out.count && it.out[p].held, p < it.out.count && it.out[p].direct.n ? it.out[p].direct.p : "" );
        // Beside the states or beside the inputs, to match, and no two outputs on one row.
        if ( p < it.out.count ) CHECK( ( it.out[p].row >= it.slots.count + it.port_rows ) == held, "%s is on row %d", name, it.out[p].row );
        for ( int a = 0; a < it.out.count; ++a ) for ( int b = 0; b < a; ++b ) CHECK( it.out[a].row != it.out[b].row, "%s: two outputs on row %d", file, it.out[a].row );
        doc_free( d );
    };
    out( "stdlib/se/sig/ct/Integrator.se", "", "y", true, "" );
    out( "stdlib/se/sig/ct/FirstOrderSystem.se", "", "y", false, "x" );             // states, and the input too
    out( "stdlib/se/sig/src/Constant.se", "", "y", false, "" );                       // neither
    out( "tests/emit/lib/ogrp/Ogrp.se", "gb", "w_out", false, "w_in" );               // one group's inputs, not the other's
    out( "examples/washout/Classical.se", "rotQ", "q", true, "" );
    out( "examples/washout/Classical.se", "rotLocalFilt", "vout", false, "vin" );   // through a composite
    Doc *d = open_repo( "examples/washout/Classical.se" );
    CHECK( d->items[item( d, "rotLocalFilt" )].states_inside == 6, "rotLocalFilt holds %d states", d->items[item( d, "rotLocalFilt" )].states_inside );
    auto says = [&]( const Port& p, const char *what ) { Str s = output_kind( p ); CHECK( strstr( s.p, what ), "%s is said to be %s", p.name.p, s.p ); };
    says( d->items[item( d, "rotQ" )].out[0], "state-only" );
    says( d->items[item( d, "aTilt" )].out[0], "algebraic" );
    says( d->items[item( d, "aTilt" )].out[0], "directly from a, b" );
    doc_free( d );
}

static void test_member_notes()
{
    // The second line of data's note is directly above status, and is not about it.
    Doc *d = open_repo( "stdlib/se/net/UdpReceiver.se" );
    CHECK( d->items.count == 1 && d->items[0].slots.count == d->settings.count && d->items[0].out.count == 4, "UdpReceiver" );
    const Array<Port>& out = d->items[0].out;
    CHECK( strstr( out[0].brief.p, "typical Ethernet MTU" ) && !out[1].brief.n && strstr( out[2].brief.p, "this step" ), "data: %s, status: %.*s", out[0].brief.p, out[1].brief.n, out[1].brief.p );
    doc_free( d );
}

static void test_types()
{
    TypeParts t = type_parts( str( "Vec3 (m/s^2)" ), false );
    CHECK( str_eq( t.type, str( "Vec3" ) ) && str_eq( t.unit, str( "m/s^2" ) ) && !t.unitless, "%.*s|%.*s", t.type.n, t.type.p, t.unit.n, t.unit.p );
    t = type_parts( str( "Quat" ), false );
    CHECK( str_eq( t.type, str( "Quat" ) ) && !t.unit.n && !t.unitless, "a type that takes no unit" );
    t = type_parts( str( "rad/s" ), true );
    CHECK( !t.type.n && str_eq( t.unit, str( "rad/s" ) ), "a number" );
    t = type_parts( str( "buffer(1500)" ), false );
    CHECK( str_eq( t.type, str( "buffer(1500)" ) ) && !t.unit.n, "a size is not a unit" );
    CHECK( type_parts( str( "-" ), true ).unitless && type_parts( str( "Vec3 (-)" ), false ).unitless, "no unit" );
    Str v = {}, u = {};
    CHECK( value_parts( str( "3.1 (rad/s)" ), &v, &u ) && str_eq( v, str( "3.1" ) ) && str_eq( u, str( "rad/s" ) ), "%.*s|%.*s", v.n, v.p, u.n, u.p );
    CHECK( value_parts( str( "{ 1.0, 0.0 } (m)" ), &v, &u ) && str_eq( u, str( "m" ) ), "a vector" );
    for ( const char *whole : { "1.0", "param.x", "sin(1.0)", "2 * (3 + 1)", "1.0 (m) + 2.0 (m)", "{ 1.0 (m), 2.0 (m) }" } )
        CHECK( !value_parts( str( whole ), &v, &u ), "%s is not a number and its unit", whole );
}

static void test_prose()
{
    const char *text = "One line\nand its end.\n\n    a = b\n      + c\n\n  - first\n    goes on\n  - second\n\n  OPEN      connected\n            still\n\n# Limits\nnone\n- not a list\n\n  e = ( 1,   0 )\n";
    const ProseKind want[] = { PROSE_TEXT, PROSE_TEXT, PROSE_BLANK, PROSE_CODE, PROSE_CODE, PROSE_BLANK, PROSE_BULLET, PROSE_MORE, PROSE_BULLET, PROSE_BLANK, PROSE_TERM, PROSE_MORE, PROSE_BLANK,
                               PROSE_HEADING, PROSE_TEXT, PROSE_TEXT, PROSE_BLANK, PROSE_CODE };
    ProseReader r = { str( text ) };
    ProseLine l;
    int n = 0, count = sizeof want / sizeof *want;
    for ( ; prose_next( &r, &l ); ++n )
    {
        CHECK( n < count && l.kind == want[n], "line %d is %d: %.*s", n, l.kind, l.text.n, l.text.p );
        if ( n == 4 )  CHECK( str_eq( l.text, str( "  + c" ) ), "an equation keeps its shape: %.*s", l.text.n, l.text.p );
        if ( n == 10 ) CHECK( str_eq( l.term, str( "OPEN" ) ) && str_eq( l.text, str( "connected" ) ), "term %.*s", l.term.n, l.term.p );
    }
    CHECK( n == count, "%d lines", n );

    Str rest, lead = prose_lead( str( "\nWhat it is.\n\n    y = x\n\nWhy.\n\nMore.\n" ), &rest );
    CHECK( strstr( lead.p, "y = x" ) < lead.p + lead.n && !strncmp( rest.p, "Why.", 4 ), "the lead ends at: %.10s", rest.p );
    lead = prose_lead( str( "Only this." ), &rest );
    CHECK( lead.n == 10 && !rest.n, "all of it is the lead" );
}

static void test_every_file()
{
    Doc *all = open_repo( "examples/washout/Classical.se" );
    int seen = 0;
    for ( int i = 0; i < all->catalog.count; ++i )
    {
        Doc *d = doc_load( all->catalog[i].path.p, g_lib );
        // One library file is still in an older syntax. It must be reported, not drawn.
        bool old = strstr( d->path.p, "WnZetaToPoly" ) != nullptr;
        CHECK( d->unreadable == old && ( old || d->items.count > 0 ), "%s: %s", d->path.p, d->log.p );
        check_layout( d );
        doc_free( d );
        ++seen;
    }
    CHECK( seen > 60, "only %d files found", seen );
    printf( "laid out %d files\n", seen );
    doc_free( all );
}

// ─── Blocks placed by hand ───────────────────────────────────────────────────

static void put_down( Doc *d )
{
    for ( int i = 0; i < d->items.count; ++i ) d->items[i].placed = d->items[i].kind == ITEM_BLOCK;
    doc_follow( d );
}
// Every composite there is, with its blocks where the automatic layout has them, and then with
// some of them pulled about: the drawing has to stay correct.
static void test_placed()
{
    Doc *all = open_repo( "examples/washout/Classical.se" );
    int seen = 0, astray = 0, wires = 0, stacked = 0;
    double worst = 0;
    u32 r = 99;
    auto rnd = [&]( int k ) { r = r * 1664525 + 1013904223; return (int)( ( r >> 8 ) % k ); };
    for ( int i = 0; i < all->catalog.count; ++i )
    {
        if ( !all->catalog[i].composite ) continue;
        Doc *d = doc_load( all->catalog[i].path.p, g_lib );
        put_down( d );
        check_layout( d );
        for ( int round = 0; round < 4; ++round )
        {
            for ( int k = 0; k < d->items.count; ++k )
            {
                Item *it = &d->items[k];
                if ( it->kind != ITEM_BLOCK || it->group >= 0 || rnd( 3 ) ) continue;
                V2 was = { it->x, it->y };
                it->x += rnd( 21 ) - 10;
                it->y += rnd( 21 ) - 10;
                bool clash = false;
                for ( int o = 0; o < d->items.count; ++o ) clash |= o != k && d->items[o].kind == ITEM_BLOCK && rect_touch( rect_grow( item_rect( *it ), 3 ), item_rect( d->items[o] ) );
                for ( int g = 0; g < d->groups.count; ++g ) clash |= rect_touch( rect_grow( item_rect( *it ), 3 ), group_rect( d->groups[g] ) );
                if ( clash ) { it->x = was.x; it->y = was.y; }
            }
            doc_follow( d );
            worst = max_of( worst, d->layout_ms );
            check_layout( d );
            astray += d->astray;
            wires += d->wires.count;
        }
        // The groups in other places, one under the other: every wire goes around those that are
        // none of its business.
        for ( int round = 0; d->groups.count > 1 && round < 6; ++round )
        {
            float y = 0;
            for ( int k = 0; k <= d->groups.count; ++k )
            {
                int g = k < d->groups.count ? ( k * 5 + round ) % d->groups.count : -1;     // -1: the blocks in none
                if ( g >= 0 && d->groups[g].parent >= 0 ) continue;
                Rect box = { 1e9f, 1e9f, -1e9f, -1e9f };
                auto mine = [&]( int j ) { return d->items[j].kind == ITEM_BLOCK && ( g < 0 ? d->items[j].group < 0 : in_group( d, j, g ) ); };
                for ( int j = 0; j < d->items.count; ++j ) if ( mine( j ) ) box = follow::rect_join( box, item_rect( d->items[j] ) );
                if ( box.x1 < box.x0 ) continue;
                V2 by = { (float)rnd( 60 ) - floorf( box.x0 ), y - floorf( box.y0 ) };
                for ( int j = 0; j < d->items.count; ++j ) if ( mine( j ) ) { d->items[j].x += by.x; d->items[j].y += by.y; }
                y += ceilf( box.y1 - box.y0 ) + 14;
            }
            doc_follow( d );
            worst = max_of( worst, d->layout_ms );
            check_layout( d );
            astray += d->astray;
            wires += d->wires.count;
            ++stacked;
        }
        doc_free( d );
        ++seen;
    }
    CHECK( stacked > 0, "no groups to stack" );
    CHECK( seen > 15 && !astray, "%d composites, %d of %d wires found no way", seen, astray, wires );
    printf( "placed %d composites by hand, slowest %.1f ms\n", seen, worst );
    doc_free( all );
    // Blocks on top of each other, and one a mile away: drawn anyhow, in little time.
    Doc *d = open_repo( "examples/washout/Classical.se" );
    put_down( d );
    for ( int k = 0; k < d->items.count; ++k ) if ( d->items[k].kind == ITEM_BLOCK ) d->items[k].x = d->items[k].y = 0;
    doc_follow( d );
    for ( int w = 0; w < d->wires.count; ++w ) CHECK( d->wires[w].steps.count, "wire %d", w );
    d->items[item( d, "rotQ" )].x = 900000;
    doc_follow( d );
    for ( int w = 0; w < d->wires.count; ++w ) CHECK( d->wires[w].steps.count, "wire %d", w );
    doc_free( d );
}

static Array<Move> moves_of( Arena *a, std::initializer_list<Move> list )
{
    Array<Move> out = {};
    for ( const Move& m : list ) push( a, &out, m );
    return out;
}
static void test_edits()
{
    Arena a = {};
    Str out = {};
    auto place = [&]( const char *text, std::initializer_list<Move> list ) { out = {}; return edit_place( &a, str( text ), str( "A" ), moves_of( &a, list ), &out ); };
    auto same = [&]( const char *want ) { CHECK( str_eq( out, str( want ) ), "got:\n%s", out.n ? out.p : "(nothing)" ); };
    const Move one = { str( "one" ), 4, 2 }, second = { str( "second" ), -14, 120 };
    const char *bare = "package tmp;\n\n// About A.\nnode A {\n    structure {\n        node one: X;    // a note\n        node second: X;\n    }\n}\n// after\n";
    CHECK( place( bare, { one, second } ), "a new section" );
    const char *placed = "package tmp;\n\n// About A.\nnode A {\n    structure {\n        node one: X;    // a note\n        node second: X;\n    }\n\n    layout {\n        one    at    4,    2;\n        second at  -14,  120;\n    }\n}\n// after\n";
    same( placed );
    CHECK( edit_unplace( &a, str( placed ), str( "A" ), &out ), "and out again" );
    same( bare );
    // Only the numbers that differ, in the columns they were in.
    CHECK( place( placed, { { str( "one" ), 14, 2 }, second } ), "a move" );
    same( "package tmp;\n\n// About A.\nnode A {\n    structure {\n        node one: X;    // a note\n        node second: X;\n    }\n\n    layout {\n        one    at   14,    2;\n        second at  -14,  120;\n    }\n}\n// after\n" );
    CHECK( place( placed, { one, second } ), "no move" );
    same( placed );
    // Someone's own way of writing it, a stale line and a comment, all kept.
    const char *own = "package tmp; node A {\r\n\tstructure {\r\n\t\tnode one: X;\r\n\t\tnode second: X;\r\n\t}\r\n\tlayout {   // mine\r\n\t\tgone at 1,1;\r\n\t\tone at 9,9;  // here\r\n\t}\r\n}\r\n";
    CHECK( place( own, { { str( "one" ), 100, 9 }, second } ), "someone else's" );
    same( "package tmp; node A {\r\n\tstructure {\r\n\t\tnode one: X;\r\n\t\tnode second: X;\r\n\t}\r\n\tlayout {   // mine\r\n\t\tgone at 1,1;\r\n\t\tone at 100,9;  // here\r\n\t\tsecond at  -14,  120;\r\n\t}\r\n}\r\n" );
    CHECK( place( "package tmp; node A { structure { node one: X; } }", { one } ), "all on one line" );
    CHECK( place( "package tmp; node A { structure { node one: X; } layout { } }", { one } ), "an empty section on one line" );
    CHECK( place( "package tmp; node A { structure { node one: X; } layout { one at 1, 1; one at 7, 7; } }", { one } ), "one placed twice" );
    CHECK( edit_unplace( &a, str( "package tmp; node A { structure { node one: X; } layout { one at 1, 1; } }" ), str( "A" ), &out ), "out of one line" );
    same( "package tmp; node A { structure { node one: X; }  }" );
    // Another node in the file is not the one being edited.
    CHECK( place( "package tmp; node B { structure { node one: X; } }\nnode A {\n    structure { node one: X; }\n}\n", { one } ), "the second node" );
    same( "package tmp; node B { structure { node one: X; } }\nnode A {\n    structure { node one: X; }\n\n    layout {\n        one at    4,    2;\n    }\n}\n" );
    CHECK( !place( "package tmp; node A { structure { node one: ", { one } ) && !place( "package tmp; node B { structure { } }", { one } ), "text that does not parse, or has no A" );
    arena_free( &a );

    // Every composite there is: in, moved, out, and the text is what it was.
    Doc *all = open_repo( "examples/washout/Classical.se" );
    for ( int i = 0; i < all->catalog.count; ++i )
    {
        if ( !all->catalog[i].composite ) continue;
        Arena b = {};
        Str in = {}, back = {};
        Doc *d = doc_load( all->catalog[i].path.p, g_lib );
        Str text = text_unplaced( &b, all->catalog[i].path.p, d->name );
        Array<Move> to = {};
        for ( int k = 0; k < d->items.count; ++k ) if ( d->items[k].kind == ITEM_BLOCK ) push( &b, &to, Move{ d->items[k].name, (int)d->items[k].x, (int)d->items[k].y } );
        CHECK( edit_place( &b, text, d->name, to, &in ) && edit_unplace( &b, in, d->name, &back ), "%s", d->path.p );
        CHECK( str_eq( back, text ), "%s is not as it was", d->path.p );
        Array<WorkText> copy = {};
        push( &b, &copy, WorkText{ all->catalog[i].path, in } );
        Doc *e = doc_load( all->catalog[i].path.p, g_lib, copy );
        CHECK( e->placed && e->errors == 0 && e->warnings == d->warnings, "%s: %s", d->path.p, e->log.p );
        for ( int k = 0; k < d->items.count; ++k ) if ( d->items[k].kind == ITEM_BLOCK ) CHECK( d->items[k].x == e->items[k].x && d->items[k].y == e->items[k].y, "%s moved", d->items[k].name.p );
        doc_free( e );
        doc_free( d );
        arena_free( &b );
    }
    doc_free( all );
}

static void write_text( const char *path, const char *text ) { CHECK( os_write_file( path, text, strlen( text ) ), "cannot write %s", path ); }
static char g_tmp[1024];
// Every save gets the same time, the worst case for noticing one.
static void same_time( const char *path )
{
    HANDLE f = CreateFileA( path, FILE_WRITE_ATTRIBUTES, 0, nullptr, OPEN_EXISTING, 0, nullptr );
    FILETIME t = { 0, 31000000 };
    CHECK( SetFileTime( f, nullptr, nullptr, &t ), "set the time of %s", path );
    CloseHandle( f );
}

// A wire more, one less, one that goes elsewhere: in the text.
static void test_wire_edits()
{
    Arena a = {};
    Str out = {};
    auto node = [&]( const char *wires ) { return str_fmt( &a, "package tmp;\nnode A {\n    structure {\n        node a: X; node b: X; node c: X; node d: X;\n%s    }\n}\n", wires ); };
    auto edit = [&]( Str text, std::initializer_list<int> gone, int link, const char *from, const char *to )
    {
        Array<int> g = {};
        for ( int k : gone ) push( &a, &g, k );
        out = {};
        return edit_wires( &a, text, str( "A" ), g, link, str( from ), str( to ), &out );
    };
    auto turns = [&]( const char *was, std::initializer_list<int> gone, int link, const char *from, const char *to, const char *want )
    {
        CHECK( edit( node( was ), gone, link, from, to ), "refused: %s", was );
        CHECK( str_eq( out, node( want ) ), "from\n%sgot\n%s", was, out.n ? out.p : "(nothing)" );
    };
    const char *chain = "        a --> b --> c --> d;   // the path\n";
    // New ones: below the last into the same block, or out of the same block, or below them all.
    turns( "", {}, -1, "a.x", "b", "\n        a.x --> b;\n" );
    turns( "        a --> b.p;\n        a --> c;\n", {}, -1, "d", "b.q", "        a --> b.p;\n        d --> b.q;\n        a --> c;\n" );
    turns( "        a --> b;\n        c --> self.z;\n", {}, -1, "a", "d", "        a --> b;\n        a --> d;\n        c --> self.z;\n" );
    turns( "        a --> b;    b --> c;  // two\n                    c --> d.x;\n\n        // about\n", {}, -1, "param.g", "d.y", "        a --> b;    b --> c;  // two\n                    c --> d.x;\n        param.g --> d.y;\n\n        // about\n" );
    turns( "        group \"G\" {\n            a --> b;\n        }\n", {}, -1, "self.q", "b.k", "        group \"G\" {\n            a --> b;\n            self.q --> b.k;\n        }\n" );
    turns( "        group \"G\" { a --> b; }\n", {}, -1, "self.q", "b.k", "        group \"G\" { a --> b; self.q --> b.k; }\n" );
    turns( "        a --> b; c -->\n            d;\n", {}, -1, "c", "b.k", "        a --> b; c --> b.k; c -->\n            d;\n" );
    // Gone: a line, part of a line, one of several, and out of a chain at each place.
    turns( "        a --> b;   // its own comment\n        c --> d;\n", {}, 0, "", "", "        c --> d;\n" );
    turns( "        // one\n\n        a --> b;\n\n        // two\n", {}, 0, "", "", "        // one\n\n        // two\n" );
    turns( "        a --> b;   c --> d;\n", {}, 0, "", "", "        c --> d;\n" );
    turns( "        a --> b;   c --> d;\n", {}, 1, "", "", "        a --> b;\n" );
    turns( "        a --> b, c, d;\n", {}, 0, "", "", "        a --> c, d;\n" );
    turns( "        a --> b, c, d;\n", {}, 1, "", "", "        a --> b, d;\n" );
    turns( "        a --> b, c, d;\n", {}, 2, "", "", "        a --> b, c;\n" );
    turns( chain, {}, 0, "", "", "        b --> c --> d;   // the path\n" );
    turns( chain, {}, 1, "", "", "        a --> b;\n        c --> d;   // the path\n" );
    turns( chain, {}, 2, "", "", "        a --> b --> c;   // the path\n" );
    turns( "        a --> b --> c, d;\n", {}, 1, "", "", "        a --> b --> d;\n" );
    turns( chain, { 0, 1, 2 }, -1, "", "", "" );
    // Elsewhere: in its place when nothing else hangs on it.
    turns( "        a --> b;   // note\n", {}, 0, "", "c.x", "        a --> c.x;   // note\n" );
    turns( "        a --> b;   // note\n", {}, 0, "d.y", "", "        d.y --> b;   // note\n" );
    turns( chain, {}, 0, "self.u", "", "        self.u --> b --> c --> d;   // the path\n" );
    turns( chain, {}, 2, "", "self.y", "        a --> b --> c --> self.y;   // the path\n" );
    turns( chain, {}, 1, "", "self.y", "        a --> b;\n        b --> self.y;\n        c --> d;   // the path\n" );
    turns( chain, {}, 1, "self.u", "", "        a --> b;\n        c --> d;   // the path\n        self.u --> c;\n" );
    turns( "        a --> b, c;\n", {}, 1, "d", "", "        a --> b;\n        d --> c;\n" );
    // Onto an input that has a wire, which goes: numbered after and before the one that moves.
    turns( "        a --> b;\n        c --> d;\n", { 1 }, 0, "", "d", "        a --> d;\n" );
    turns( "        a --> b;\n        c --> d;\n", { 0 }, 1, "", "b", "        c --> b;\n" );
    // Constants, text and comments with arrows and semicolons in them.
    turns( "        0.5 (m/s) --> b.x;  \"a;b --> c\" /* ; */ --> c.s;\n", {}, 0, "", "d.x", "        0.5 (m/s) --> d.x;  \"a;b --> c\" /* ; */ --> c.s;\n" );
    turns( "        0.5 (m/s) --> b.x;  \"a;b --> c\" /* ; */ --> c.s;\n", {}, 1, "", "", "        0.5 (m/s) --> b.x;\n" );
    turns( "        \"a;b --> c\" /* ; */ --> c.s;\n", {}, 0, "", "d.s", "        \"a;b --> c\" /* ; */ --> d.s;\n" );
    CHECK( edit( str( "package tmp;\r\nnode A {\r\n\tstructure {\r\n\t\ta --> b --> c;\r\n\t}\r\n}\r\n" ), {}, 1, "", "" ) && !strstr( out.p, "c;" ), "tabs and CRLF" );
    CHECK( edit( str( "package tmp; node A { structure { node a: X; node b: X; } }" ), {}, -1, "a", "b" ) && str_eq( out, str( "package tmp; node A { structure { node a: X; node b: X; a --> b; } }" ) ), "on one line: %s", out.p );
    CHECK( !edit( node( chain ), {}, 7, "", "" ) && !edit( node( chain ), { 1 }, 1, "", "d" ) && !edit( node( chain ), {}, -1, "a", "" ) && !edit( node( chain ), {}, -1, "a b", "c" ), "what makes no sense is refused" );

    // Every link of every composite: out, and in again. The rest of the drawing is as it was.
    Doc *all = open_repo( "examples/washout/Classical.se" );
    int tried = 0;
    for ( int i = 0; i < all->catalog.count; ++i )
    {
        if ( !all->catalog[i].composite ) continue;
        Arena b = {};
        Str text = {};
        CHECK( os_read_file( &b, all->catalog[i].path.p, &text ), "%s", all->catalog[i].path.p );
        Doc *d = doc_load( all->catalog[i].path.p, g_lib );
        for ( int w = 0; w < d->wires.count; ++w )
        {
            if ( d->wires[w].link < 0 ) continue;
            Str less = {}, again = {};
            edit::Parsed p = edit::parse( edit::text_of( text ), edit::text_of( d->name ) );
            std::vector<std::string> links = edit::links_of( *p.node );
            std::string l = links[d->wires[w].link];
            size_t arrow = l.rfind( " --> " );
            CHECK( edit_wires( &b, text, d->name, {}, d->wires[w].link, {}, {}, &less ), "%s: %s would not go", d->name.p, l.c_str() );
            std::string src = l.substr( 0, arrow ), dst = l.substr( arrow + 5 );
            CHECK( edit_wires( &b, less, d->name, {}, -1, str( src.c_str() ), str( dst.c_str() ), &again ), "%s: %s would not come back", d->name.p, l.c_str() );
            ++tried;
        }
        doc_free( d );
        arena_free( &b );
    }
    CHECK( tried > 200, "%d links", tried );
    doc_free( all );
    arena_free( &a );
}

static Str text_on_disk( const char *path )
{
    static Arena keep;
    Str s = {};
    os_read_file( &keep, path, &s );
    return s;
}
static void test_files()
{
    char path[1200];
    snprintf( path, sizeof path, "%s/Work.se", g_tmp );
    write_text( path, "\xef\xbb\xbf""one" );
    WorkFile *f = file_open( path );
    CHECK( f && str_eq( f->text, str( "one" ) ) && !file_dirty( f ) && file_open( path ) == f, "open" );
    if ( !f ) return;
    file_change( f, EDIT_MOVE, str( "two" ) );
    file_change( f, EDIT_MOVE, str( "three" ) );
    CHECK( file_dirty( f ) && str_eq( text_on_disk( path ), str( "\xef\xbb\xbf""one" ) ), "nothing is written before a save" );
    CHECK( file_step( f, true ) && file_step( f, true ) && !file_step( f, true ) && !file_dirty( f ), "undone, it is clean" );
    CHECK( file_step( f, false ) && str_eq( f->text, str( "two" ) ), "redone once" );
    CHECK( file_save( f ) == SAVE_OK && !file_dirty( f ) && str_eq( text_on_disk( path ), str( "\xef\xbb\xbf""two" ) ), "saved, with its mark" );
    CHECK( file_step( f, true ) && file_dirty( f ), "back past a save is a change" );
    file_change( f, EDIT_MOVE, str( "four" ) );
    CHECK( !f->redo.count, "a new edit ends what could be redone" );
    CHECK( file_save( f ) == SAVE_OK, "saved" );

    write_text( path, "outside" );
    CHECK( file_check( f, true ) && str_eq( f->text, str( "outside" ) ) && !file_dirty( f ) && !f->conflict, "nothing of ours: just read again" );
    CHECK( file_step( f, true ) && str_eq( f->text, str( "four" ) ) && file_step( f, false ), "which can be undone" );

    // Changed on both sides.
    for ( bool mine : { true, false } )
    {
        file_change( f, EDIT_MOVE, str( mine ? "mine" : "mine 2" ) );
        write_text( path, mine ? "theirs" : "theirs 2" );
        CHECK( file_save( f ) == SAVE_CONFLICT && str_eq( text_on_disk( path ), str( mine ? "theirs" : "theirs 2" ) ), "a save does not write over it" );
        write_text( path, "theirs again" );
        CHECK( file_check( f, true ) && f->conflict && str_eq( f->text, str( mine ? "mine" : "mine 2" ) ), "ours is still there" );
        file_settle( f, mine );
        CHECK( str_eq( f->text, str( mine ? "mine" : "theirs again" ) ) && file_dirty( f ) == mine, "chosen: %s", f->text.p );
        CHECK( file_step( f, true ) && str_eq( f->text, str( mine ? "theirs again" : "mine 2" ) ) && file_step( f, false ), "undo goes to the other: %s", f->text.p );
        CHECK( file_save( f ) == SAVE_OK && str_eq( text_on_disk( path ), f->text ), "and a save works again" );
    }
    SetFileAttributesA( path, FILE_ATTRIBUTE_READONLY );
    file_change( f, EDIT_MOVE, str( "five" ) );
    CHECK( file_save( f ) == SAVE_FAILED && file_dirty( f ), "a read-only file" );
    SetFileAttributesA( path, FILE_ATTRIBUTE_NORMAL );
    CHECK( file_save( f ) == SAVE_OK, "no longer" );
    CHECK( !file_open( "no/such/file.se" ), "no such file" );
}

static void test_unfinished()
{
    char path[1200];
    snprintf( path, sizeof path, "%s/Half.se", g_tmp );
    // Feedback, a missing definition, a unit mismatch, an input with nothing on it.
    write_text( path,
        "package tmp;\nuse se.math;\n"
        "node Half {\n"
        "    inputs { u: double(m); v: double(s); }\n"
        "    outputs { y: double(m); }\n"
        "    structure {\n"
        "        node add: math.Sum (m);\n"
        "        node back: math.Sum (m);\n"
        "        node ghost: Nowhere;\n"
        "        self.u --> add.a;\n"
        "        self.v --> back.a;\n"
        "        add --> back.b;\n"
        "        back --> add.b;\n"
        "        back --> self.y;\n"
        "        add --> ghost.left;\n"
        "    }\n"
        "}\n" );
    Doc *d = doc_load( path, g_lib );
    CHECK( !d->unreadable, "%s", d->log.p );
    CHECK( d->errors > 0, "the missing node should be reported" );
    int ghost = item( d, "ghost" ), bad = 0;
    CHECK( ghost >= 0 && d->items[ghost].missing && d->items[ghost].in.count == 1, "ghost keeps the port its wire names" );
    for ( int w = 0; w < d->wires.count; ++w ) bad += d->wires[w].bad_units;
    CHECK( bad == 1, "%d wires marked as not fitting", bad );
    check_layout( d );
    put_down( d );
    check_layout( d );
    doc_free( d );

    write_text( path, "package tmp;\nnode Half { structure { node a: " );
    d = doc_load( path, g_lib );
    CHECK( d->unreadable && d->log.n > 0, "cut-off text is unreadable" );
    doc_free( d );
    d = doc_load( "no/such/file.se", g_lib );
    CHECK( d->unreadable, "a missing file is reported, not a crash" );
    doc_free( d );
}

// A generated drawing of 1,000 blocks, for speed. Also left in build\ for --bench.
static void test_big()
{
    char path[1200];
    snprintf( path, sizeof path, "%s/Big.se", g_tmp );
    static char text[400000];
    int n = snprintf( text, sizeof text, "package tmp;\nuse se.math;\nnode Big {\n    inputs { u: double(-); }\n    outputs { y: double(-); }\n    structure {\n" );
    u32 r = 12345;
    auto rnd = [&]( int k ) { r = r * 1664525 + 1013904223; return (int)( ( r >> 8 ) % k ); };
    for ( int g = 0; g < 40; ++g )
    {
        n += snprintf( text + n, sizeof text - n, "        group \"Stage %d\" {\n", g );
        for ( int i = 0; i < 25; ++i ) n += snprintf( text + n, sizeof text - n, "            node n%d: math.Sum (-);\n", g * 25 + i );
        n += snprintf( text + n, sizeof text - n, "        }\n" );
    }
    for ( int i = 0; i < 1000; ++i )
        for ( int k = 0; k < 2; ++k )
        {
            int from = i - 1 - ( rnd( 10 ) ? rnd( 6 ) : rnd( 120 ) );
            if ( from < 0 ) n += snprintf( text + n, sizeof text - n, "        self.u --> n%d.%c;\n", i, 'a' + k );
            else n += snprintf( text + n, sizeof text - n, "        n%d --> n%d.%c;\n", from, i, 'a' + k );
        }
    n += snprintf( text + n, sizeof text - n, "        n999 --> self.y;\n    }\n}\n" );
    write_text( path, text );
    Doc *d = doc_load( path, g_lib );
    CHECK( d->errors == 0 && d->items.count == 1002, "%d items: %.300s", d->items.count, d->log.p );
    check_layout( d );
    printf( "1,000 blocks, %d wires: read in %.0f ms, laid out in %.0f ms\n", d->wires.count, d->load_ms, d->layout_ms );
    double automatic = d->layout_ms;
    put_down( d );
    double whole = d->layout_ms, t0 = os_time();
    d->items[item( d, "n500" )].x += 1;
    doc_follow( d, true );
    printf( "with a layout: all of it %.0f ms, one block moved %.1f ms, %d wires astray\n", whole, ( os_time() - t0 ) * 1000, d->astray );
    d->layout_ms = automatic;
    doc_free( d );
}

static void test_theme()
{
    Theme t;
    char bad[256] = "";
    CHECK( theme_parse( &t, str( "wire = #102030 // note\n// only a note\n\nui_size = 17\n" ), bad, 256 ) == 0, "%s", bad );
    CHECK( t.wire == 0x102030ff && t.ui_size == 17, "values" );
    CHECK( theme_parse( &t, str( "wire = red\nnothing = 1\nui_size\n" ), bad, 256 ) == 3 && !strncmp( bad, "wire", 4 ), "bad lines: %s", bad );
    const char *names[] = { "dark", "light" };
    for ( const char *name : names )
    {
        char path[1200];
        snprintf( path, sizeof path, "%s/editors/composer/themes/%s.theme", g_repo, name );
        Arena a = {};
        Str s = {};
        CHECK( os_read_file( &a, path, &s ) && theme_parse( &t, s, bad, 256 ) == 0, "%s: %s", name, bad );
        for ( const ThemeField& f : THEME_TABLE ) CHECK( strstr( s.p, f.name ), "%s.theme does not mention %s", name, f.name );
        arena_free( &a );
    }
}

// ─── The program itself, driven by hand ──────────────────────────────────────

static void frames( int n = 1 ) { while ( n-- ) app_frame(); }
static void settle() { frames( 2 ); for ( double end = os_time() + 3; g_ui.animating && os_time() < end; ) app_frame(); }
static void wait_doc() { double end = os_time() + 20; do { os_poll( 2 ); app_frame(); } while ( g_app.loading && os_time() < end ); settle(); }
static void move( V2 p ) { g_os.fake_mouse = p; frames( 2 ); }
static void button( OS_EventKind k, int b ) { add_event( k )->key = b; app_frame(); }
static void click( V2 p ) { move( p ); button( EV_MOUSE_DOWN, MOUSE_LEFT ); button( EV_MOUSE_UP, MOUSE_LEFT ); settle(); }
static void press_key( int k ) { add_event( EV_KEY )->key = k; app_frame(); settle(); }
static V2 middle( Rect r ) { return { ( r.x0 + r.x1 ) * 0.5f, ( r.y0 + r.y1 ) * 0.5f }; }
static V2 item_at( const char *name ) { return to_screen( middle( item_rect( g_app.doc->items[item( g_app.doc, name )] ) ) ); }
static V2 box_at( u64 key )
{
    for ( int i = g_ui.hits.count - 1; i >= 0; --i ) if ( g_ui.hits[i].key == key ) return middle( g_ui.hits[i].rect );
    CHECK( false, "no such box on screen" );
    return {};
}

static void test_editing();
static void test_wiring();
static void picture( const char *name );
static void test_program()
{
    App *a = &g_app;
    g_os.fake_input = true;
    g_os.fake_mouse = { -10, -10 };
    a->vsync = false;
    CHECK( os_window_open( "test", 1500, 900, false, app_frame ) && r_init( os_window_handle() ), "window" );
    theme_load( "dark", true );
    char path[1200];
    snprintf( path, sizeof path, "%s/examples/washout/Classical.se", g_repo );
    doc_open( path, false );
    wait_doc();
    CHECK( a->doc && !strcmp( a->doc->name.p, "Classical" ), "opened" );

    // Fitted: the whole drawing is inside the view.
    V2 lo = to_screen( { a->doc->bounds.x0, a->doc->bounds.y0 } ), hi = to_screen( { a->doc->bounds.x1, a->doc->bounds.y1 } );
    CHECK( lo.x >= g_canvas.view.x0 && hi.x <= g_canvas.view.x1 && lo.y >= g_canvas.view.y0 && hi.y <= g_canvas.view.y1, "fits" );

    click( item_at( "rotQ" ) );
    CHECK( g_canvas.sel_item == item( a->doc, "rotQ" ), "a click selects" );
    press_key( KEY_ESC );
    CHECK( g_canvas.sel_item == -1, "Esc clears" );

    // The lines under a port in the Details panel go to the other end of its wires.
    click( item_at( "rotQ" ) );
    int wire = 0;
    while ( wire < a->doc->wires.count && ( a->doc->wires[wire].sets || a->doc->wires[wire].dst != g_canvas.sel_item ) ) ++wire;
    click( box_at( ui_key( "link", wire * 2 + 1 ) ) );
    CHECK( g_canvas.sel_item == item( a->doc, "rotLocalFilt" ), "a link goes to where rotQ.w comes from" );
    press_key( KEY_ESC );
    press_key( 'F' );

    // A click on the empty part of a group selects it, and its blocks are listed in Details.
    int tilt = 0;
    while ( tilt < a->doc->groups.count && strcmp( a->doc->groups[tilt].label.p, "Tilt Coordination Channel" ) ) ++tilt;
    CHECK( tilt < a->doc->groups.count && strstr( a->doc->groups[tilt].doc.p, "qTilt" ), "a group's comment, whole" );
    const Group& channel = a->doc->groups[tilt];
    click( to_screen( { channel.x + 1, channel.y + 0.8f } ) );
    CHECK( g_canvas.sel_group == tilt && g_canvas.sel_item == -1, "a click selects a group" );
    click( box_at( ui_key( "link", ( 2ull << 32 ) + item( a->doc, "xyAccel" ) + 1 ) ) );
    CHECK( g_canvas.sel_item == item( a->doc, "xyAccel" ) && g_canvas.sel_group == -1, "and its list leads to a block" );
    press_key( KEY_ESC );
    press_key( 'F' );

    // What a composite says beside a block, in an ordinary comment too.
    const Item& lean = a->doc->items[item( a->doc, "aTilt" )];
    CHECK( strstr( lean.role.p, "a + g_lean" ), "beside it: %s", lean.role.p );
    CHECK( strstr( a->doc->items[item( a->doc, "tiltCalc" )].role.p, "The lean inverts" ), "above it" );
    CHECK( !a->doc->items[item( a->doc, "xyAccel" )].role.n, "the group's comment is not its first block's" );

    // The wheel zooms about the mouse: what is under it stays there.
    V2 at = item_at( "tiltCalc" );
    move( at );
    V2 before = to_world( at );
    float zoom = g_canvas.cam.zoom;
    add_event( EV_WHEEL )->wheel_y = 5;
    app_frame();
    settle();
    V2 after = to_world( at );
    CHECK( g_canvas.cam.zoom > zoom * 2, "zoomed" );
    CHECK( fabsf( before.x - after.x ) + fabsf( before.y - after.y ) < 0.05f, "moved by %g, %g", after.x - before.x, after.y - before.y );

    // A drag carries the drawing exactly as far as the mouse went, and selects nothing.
    V2 grab = { g_canvas.view.x0 + 20, g_canvas.view.y0 + 20 }, start = item_at( "tiltCalc" );
    move( grab );
    button( EV_MOUSE_DOWN, MOUSE_LEFT );
    for ( int i = 1; i <= 10; ++i ) { g_os.fake_mouse = { grab.x + i * 12.f, grab.y - i * 5.f }; app_frame(); }
    app_frame();
    V2 now = item_at( "tiltCalc" );
    button( EV_MOUSE_UP, MOUSE_LEFT );
    settle();
    CHECK( fabsf( now.x - start.x - 120 ) < 1.5f && fabsf( now.y - start.y + 50 ) < 1.5f, "dragged %g, %g", now.x - start.x, now.y - start.y );
    CHECK( g_canvas.sel_item == -1, "a drag is not a click" );
    CHECK( fabsf( item_at( "tiltCalc" ).x - now.x ) < 1.5f, "it stays where it was let go" );

    // Tooltips: nothing on the way past, then what the drawing does not say.
    canvas_show_item( a->doc, item( a->doc, "tiltLocalFilt" ) );
    g_canvas.sel_item = -1;
    settle();
    auto tip = [&]( V2 p ) { g_os.fake_mouse = p; frames( 3 ); return g_ui.tip.n ? g_ui.tip.p : ""; };
    auto spot = [&]( const char *name, float x, float y ) { const Item& it = a->doc->items[item( a->doc, name )]; return to_screen( { it.x + x, it.y + y } ); };
    g_os.fake_mouse = { -10, -10 };
    settle();
    double until = os_time() + 0.35;                    // past the grace after an earlier one
    while ( os_time() < until ) app_frame();
    const char *t = tip( spot( "tiltLocalFilt", 1, 1 ) );
    CHECK( g_ui.tip_card != nullptr, "a block gets a card: %s", t );
    CHECK( !g_ui.tip_open, "not before the mouse rests" );
    settle();
    CHECK( g_ui.tip_open, "then it shows" );
    t = tip( spot( "tiltCalc", 1, 2.5f ) );
    CHECK( strstr( t, "set by grav.z" ) && !strstr( t, "param." ), "a setting on a block: %s", t );
    t = tip( spot( "tiltCalc", 1, 3.5f ) );
    CHECK( g_ui.tip_open && strstr( t, "from tiltLocalFilt.vout" ), "a neighbour answers at once: %s", t );
    button( EV_MOUSE_DOWN, MOUSE_LEFT );
    button( EV_MOUSE_UP, MOUSE_LEFT );
    settle();
    CHECK( !g_ui.tip_open, "a click puts it away" );
    press_key( KEY_ESC );
    t = tip( spot( "tiltLocalFilt", a->doc->items[item( a->doc, "tiltLocalFilt" )].w + 1, 2.5f ) );
    CHECK( strstr( t, "tiltLocalFilt.vout" ) && strstr( t, "Vec2" ) && strstr( t, "m/s^2" ) && !strchr( t, '(' ) && strstr( t, "to tiltCalc.acc" ), "a wire: %s", t );
    canvas_show_item( a->doc, item( a->doc, "gVeh" ) );
    g_canvas.sel_item = -1;
    settle();
    t = tip( spot( "gVeh", 2, 1 ) );
    CHECK( g_ui.tip_card && g_ui.tip_about == &a->doc->items[item( a->doc, "gVeh" )], "gVeh's card: %s", t );
    // Every card fits the window it is shown in, wherever its block is.
    for ( int i = 0; i < a->doc->items.count; ++i )
    {
        if ( a->doc->items[i].kind != ITEM_BLOCK ) continue;
        float h = node_card( &a->doc->items[i], 0, 0, S( 460 ), false );
        CHECK( h > 60 && h < 860, "%s's card is %g high", a->doc->items[i].name.p, h );
    }
    // The states of a block are on it wherever it stands, below its ports.
    canvas_show_item( a->doc, item( a->doc, "rotQ" ) );
    g_canvas.sel_item = -1;
    settle();
    const Item& rotQ = a->doc->items[item( a->doc, "rotQ" )];
    CHECK( rotQ.h == 2.f + rotQ.slots.count + rotQ.in.count + rotQ.states.count, "rotQ is %g high", rotQ.h );
    t = tip( spot( "rotQ", 1, rotQ.h - 0.5f ) );
    CHECK( g_canvas.hot_state == rotQ.states.count - 1 && strstr( t, "continuous state" ) && strstr( t, "starts at" ), "a state on a block: %s", t );
    t = tip( spot( "rotQ", rotQ.w - 1, 2.5f + rotQ.out[0].row ) );
    CHECK( g_canvas.hot_port == 1 && strstr( t, "state-only" ), "an output beside a state: %s", t );
    canvas_show_item( a->doc, item( a->doc, "grav" ) );
    g_canvas.sel_item = -1;
    settle();
    t = tip( spot( "grav", 1, 0.5f ) );
    CHECK( strstr( t, "9.8" ) && strstr( t, "to gVeh.v" ), "a setting's value and readers: %s", t );

    // Into a composite and back, to the same view.
    press_key( 'F' );
    Camera cam = g_canvas.cam;
    move( item_at( "tiltLocalFilt" ) );
    button( EV_MOUSE_DOWN, MOUSE_LEFT );
    button( EV_MOUSE_UP, MOUSE_LEFT );
    button( EV_MOUSE_DOWN, MOUSE_LEFT );
    add_event( EV_DOUBLE_CLICK );
    app_frame();
    button( EV_MOUSE_UP, MOUSE_LEFT );
    wait_doc();
    CHECK( !strcmp( a->doc->name.p, "SecondOrderLowpass2" ), "inside: %s", a->doc->name.p );
    press_key( KEY_BACKSPACE );
    wait_doc();
    CHECK( !strcmp( a->doc->name.p, "Classical" ), "back" );
    CHECK( fabsf( g_canvas.cam.zoom - cam.zoom ) < 0.01f && fabsf( g_canvas.cam.at.x - cam.at.x ) < 0.1f, "to the same view" );

    // The same with the mouse on a port, where the first click takes hold of a wire.
    canvas_show_item( a->doc, item( a->doc, "tiltLocalFilt" ) );
    settle();
    const Item& filt = a->doc->items[item( a->doc, "tiltLocalFilt" )];
    move( to_screen( end_at( a->doc, { item( a->doc, "tiltLocalFilt" ), 0, true } ) ) - V2{ 2, 0 } );
    CHECK( g_canvas.hot_end.item >= 0 && filt.out.count, "on its port" );
    button( EV_MOUSE_DOWN, MOUSE_LEFT );
    button( EV_MOUSE_UP, MOUSE_LEFT );
    CHECK( canvas_wiring(), "one click" );
    add_event( EV_MOUSE_DOWN )->key = MOUSE_LEFT;
    add_event( EV_DOUBLE_CLICK );
    app_frame();
    button( EV_MOUSE_UP, MOUSE_LEFT );
    wait_doc();
    CHECK( !strcmp( a->doc->name.p, "SecondOrderLowpass2" ) && !canvas_wiring(), "two go inside: %s", a->doc->name.p );
    press_key( KEY_BACKSPACE );
    wait_doc();
    press_key( KEY_ESC );
    press_key( 'F' );
    CHECK( !strcmp( a->doc->name.p, "Classical" ) && !a->file->undo.count, "and nothing was changed" );

    // A wire in the hand in a real drawing, for the eye.
    canvas_show_item( a->doc, item( a->doc, "tiltLocalFilt" ) );
    g_canvas.sel_item = -1;
    settle();
    click( to_screen( end_at( a->doc, { item( a->doc, "tiltLocalFilt" ), 0, true } ) ) - V2{ 1, 0 } );
    CHECK( canvas_wiring(), "taken hold of" );
    press_key( 'F' );
    move( rect_mid( g_canvas.view ) + V2{ 60, 90 } );
    settle();
    picture( "carry-dark" );
    theme_load( "light", true );
    settle();
    picture( "carry-light" );
    theme_load( "dark", true );
    press_key( KEY_ESC );
    CHECK( !canvas_wiring() && !a->file->undo.count, "put back" );

    // The filter field takes keys, and hotkeys stay quiet while it has them.
    click( box_at( ui_key( "filter" ) ) );
    int style = g_canvas.wire_style;
    for ( const char *c = "tiltw"; *c; ++c ) { add_event( EV_KEY )->key = *c - 32; add_event( EV_TEXT )->text = *c; app_frame(); }
    CHECK( !strcmp( a->filter, "tiltw" ) && g_canvas.wire_style == style, "typed \"%s\"", a->filter );
    press_key( KEY_BACKSPACE );
    CHECK( !strcmp( a->filter, "tilt" ) && !strcmp( a->doc->name.p, "Classical" ), "backspace edits the field" );
    press_key( KEY_ESC );
    press_key( KEY_ESC );
    CHECK( !a->filter[0] && !g_ui.focus, "Esc empties it, then leaves it" );

    // Every panel on every side, with the window small enough to run out of room.
    for ( int s = 0; s < 27; ++s )
    {
        for ( int p = 0, k = s; p < PANEL_COUNT; ++p, k /= 3 ) { a->panels[p].side = (Side)( k % 3 ); a->panels[p].open = true; }
        settle();
        CHECK( rect_w( g_canvas.view ) > 100 && rect_h( g_canvas.view ) > 100, "arrangement %d leaves the drawing %g x %g", s, rect_w( g_canvas.view ), rect_h( g_canvas.view ) );
    }

    // A save elsewhere: the selection holds, and text that does not parse keeps the drawing.
    snprintf( path, sizeof path, "%s/Live.se", g_tmp );
    const char *good = "package tmp;\nuse se.math;\nnode Live {\n    inputs { u: double(-); }\n    outputs { y: double(-); }\n    structure {\n        node one: math.Sum (-);\n        self.u --> one.a, one.b;\n        one --> self.y;\n    }\n}\n";
    write_text( path, good );
    same_time( path );
    doc_open( path, false );
    wait_doc();
    g_canvas.sel_item = item( a->doc, "one" );
    // The same for a group, whose comment may be what was being written.
    write_text( path, "package tmp;\nuse se.math;\nnode Live {\n    inputs { u: double(-); }\n    outputs { y: double(-); }\n    structure {\n        // What it is for.\n        group \"Both\" {\n            node one: math.Sum (-);     // twice u\n        }\n        self.u --> one.a, one.b;\n        one --> self.y;\n    }\n}\n" );
    for ( int again = 0; again < 2; ++again )
    {
        same_time( path );
        a->watch_at = 0;
        watch_files();
        if ( !a->loading ) doc_open( path, false );
        wait_doc();
        CHECK( a->doc->groups.count == 1 && strstr( a->doc->groups[0].doc.p, "What it is for" ), "an ordinary comment above a group" );
        CHECK( strstr( a->doc->items[item( a->doc, "one" )].role.p, "twice u" ), "and one beside a block in it" );
        if ( again ) CHECK( g_canvas.sel_group == 0 && g_canvas.sel_item == -1, "a selected group survives a reload" );
        canvas_select( -1, -1, 0 );
    }
    canvas_select( item( a->doc, "one" ) );
    write_text( path, "package tmp;\nnode Live { structure { node" );
    same_time( path );
    a->watch_at = 0;
    watch_files();
    CHECK( a->loading, "a save is noticed" );
    wait_doc();
    CHECK( a->doc->unreadable && item( a->doc, "one" ) >= 0, "the last good drawing stays" );
    write_text( path, good );
    same_time( path );
    a->watch_at = 0;
    watch_files();
    CHECK( a->loading, "a save is noticed" );
    wait_doc();
    CHECK( !a->doc->unreadable && g_canvas.sel_item == item( a->doc, "one" ), "the selection survives a reload" );
}

// ─── Editing, by hand ────────────────────────────────────────────────────────

static void press_with( int mods, int k ) { g_os.fake_mods = mods; press_key( k ); g_os.fake_mods = 0; }
static void drag_from( V2 p, float dx, float dy )      // in grid squares, and still held at the end
{
    move( p );
    button( EV_MOUSE_DOWN, MOUSE_LEFT );
    float u = unit_px( g_canvas.cam.zoom );
    for ( int i = 1; i <= 8; ++i ) { g_os.fake_mouse = { p.x + dx * u * i / 8, p.y + dy * u * i / 8 }; app_frame(); }
}
static void let_go() { button( EV_MOUSE_UP, MOUSE_LEFT ); app_frame(); wait_doc(); }
static V2 block_xy( const char *name ) { const Item& it = g_app.doc->items[item( g_app.doc, name )]; return { it.x, it.y }; }

// Wires by hand, in a composite written for it. `NAME` is a picture for the eye, in build\tmp.
static void picture( const char *name ) { snprintf( g_app.shot, sizeof g_app.shot, "%s/%s.png", g_tmp, name ); app_frame(); }
static End end_of( const char *name, const char *port, bool output )
{
    const Doc *d = g_app.doc;
    int i = item( d, name );
    const Array<Port>& ports = output ? d->items[i].out : d->items[i].in;
    for ( int p = 0; p < ports.count; ++p ) if ( !strcmp( ports[p].name.p, port ) ) return { i, p, output };
    CHECK( false, "no %s.%s", name, port );
    return { i, 0, output };
}
static V2 port_at( const char *name, const char *port, bool output ) { return to_screen( end_at( g_app.doc, end_of( name, port, output ) ) ); }
static void drag_to( V2 from, V2 to )
{
    move( from );
    button( EV_MOUSE_DOWN, MOUSE_LEFT );
    for ( int i = 1; i <= 8; ++i ) { g_os.fake_mouse = from + ( to - from ) * ( i / 8.f ); app_frame(); }
}
static void test_wiring()
{
    App *a = &g_app;
    char path[1200];
    snprintf( path, sizeof path, "%s/Hand.se", g_tmp );
    write_text( path,
        "package tmp;\nuse se.math;\n"
        "node Hand {\n"
        "    settings { k: double(m) = 1; }\n"
        "    inputs { u: double(m); v: double(s); }\n"
        "    outputs { y: double(m); }\n"
        "    structure {\n"
        "        node one: math.Sum (m);\n"
        "        node two: math.Sum (m);\n"
        "        node three: math.Sum (m);\n"
        "\n"
        "        self.u --> one.a;   // in\n"
        "        one --> two.a, three.a;\n"
        "        two --> self.y;\n"
        "    }\n"
        "    layout {\n"
        "        one   at  0,  0;\n"
        "        two   at 20,  0;\n"
        "        three at 20, 14;\n"
        "    }\n"
        "}\n" );
    doc_open( path, false );
    wait_doc();
    press_key( 'F' );
    const Str original = a->file->text;
    V2 nowhere = to_screen( { a->doc->items[item( a->doc, "one" )].x + 2, a->doc->items[item( a->doc, "three" )].y + 5 } );
    auto holds = [&]( const char *line, const char *when ) { CHECK( strstr( a->file->text.p, line ), "%s: no \"%s\" in\n%s", when, line, a->file->text.p ); };
    auto lacks = [&]( const char *line, const char *when ) { CHECK( !strstr( a->file->text.p, line ), "%s: \"%s\" in\n%s", when, line, a->file->text.p ); };
    auto undo = [&]( const char *when )
    {
        press_with( MOD_CTRL, 'Z' );
        wait_doc();
        CHECK( str_eq( a->file->text, original ), "%s, undone in one step:\n%s", when, a->file->text.p );
    };

    // From an output to an input, and what lights up on the way.
    move( port_at( "two", "y", true ) );
    CHECK( same_end( g_canvas.hot_end, end_of( "two", "y", true ) ), "a port under the mouse can be taken hold of" );
    int wires = a->doc->wires.count;
    drag_to( port_at( "two", "y", true ), nowhere );
    CHECK( canvas_wiring() && g_canvas.wire_lifted < 0 && g_canvas.wire_drop.item < 0, "a wire in the hand" );
    CHECK( port_call( a->doc, end_of( "three", "b", false ) ) == CALL_FITS && port_call( a->doc, end_of( "three", "y", true ) ) == CALL_NO, "inputs light up, outputs do not" );
    CHECK( item_called( a->doc, item( a->doc, "y" ) ) && !item_called( a->doc, item( a->doc, "u" ) ) && !item_called( a->doc, item( a->doc, "k" ) ), "the same on the edge" );
    settle();
    auto says = [&]( const char *where, bool bad = false ) { HandWords w = hand_words( a->doc ); CHECK( !strcmp( w.where.p, where ) && w.bad == bad, "it says \"%s\", not \"%s\"", w.where.p, where ); };
    says( "fits 7 inputs" );
    CHECK( strstr( hand_words( a->doc ).what.p, "two" ), "what is in the hand: %s", hand_words( a->doc ).what.p );
    CHECK( item_takes( a->doc, item( a->doc, "three" ) ) && item_takes( a->doc, item( a->doc, "y" ) ) && !item_takes( a->doc, item( a->doc, "u" ) ), "what it fits is outlined" );
    picture( "wire-new" );
    let_go();
    CHECK( str_eq( a->file->text, original ) && !a->file->undo.count, "let go over nothing, nothing comes of it" );
    drag_to( port_at( "two", "y", true ), port_at( "three", "b", false ) + V2{ 6, 3 } );
    CHECK( same_end( g_canvas.wire_drop, end_of( "three", "b", false ) ), "near is near enough" );
    settle();
    says( "to three.b" );
    picture( "wire-aimed" );
    button( EV_MOUSE_UP, MOUSE_LEFT );
    CHECK( hand_shown(), "it stays in view until the drawing has it" );
    wait_doc();
    holds( "        one --> two.a, three.a;\n        two --> three.b;\n        two --> self.y;\n", "below the last into that block" );
    CHECK( a->doc->wires.count == wires + 1 && !hand_shown() && a->file->undo.count == 1, "%d wires", a->doc->wires.count );
    CHECK( !strcmp( edit_name( a->file->undo[0] ), "connecting two to three.b" ), "%s", edit_name( a->file->undo[0] ) );
    undo( "a new wire" );

    // The other way about, from the composite's own edge, and from a setting.
    drag_to( port_at( "two", "b", false ), port_at( "one", "y", true ) );
    let_go();
    holds( "        one --> two.b;\n", "from the input back" );
    undo( "from the input back" );
    drag_to( item_at( "u" ), port_at( "two", "b", false ) );
    let_go();
    holds( "        self.u --> two.b;\n", "from the edge" );
    undo( "from the edge" );
    drag_to( port_at( "two", "b", false ), item_at( "k" ) );
    let_go();
    holds( "        param.k --> two.b;\n", "a setting" );
    undo( "a setting" );
    drag_to( port_at( "two", "b", false ), port_at( "two", "a", false ) );
    CHECK( g_canvas.wire_drop.item < 0, "an input is not for an input" );
    let_go();
    drag_to( item_at( "y" ), port_at( "two", "y", true ) );      // lifted, and put back where it was
    let_go();
    CHECK( str_eq( a->file->text, original ), "nothing changed:\n%s", a->file->text.p );

    // One that does not fit is connected, and is red.
    drag_to( item_at( "v" ), port_at( "two", "b", false ) );
    CHECK( port_call( a->doc, end_of( "three", "b", false ) ) == CALL_NO && !hand_fits( a->doc, g_canvas.wire_drop ), "seconds do not go into metres" );
    settle();
    says( "doesn't fit two.b, which takes m", true );
    CHECK( !item_takes( a->doc, item( a->doc, "one" ) ) && !item_takes( a->doc, item( a->doc, "two" ) ), "no block takes seconds" );
    picture( "wire-red" );
    let_go();
    holds( "        self.v --> two.b;\n", "one that does not fit" );
    int bad = 0;
    for ( int w = 0; w < a->doc->wires.count; ++w ) bad += a->doc->wires[w].bad_units;
    CHECK( bad == 1, "%d red", bad );
    undo( "one that does not fit" );

    // Onto an input that has one: that one goes.
    drag_to( item_at( "v" ), nowhere );
    says( "fits no input here" );
    picture( "wire-none" );
    let_go();
    drag_to( item_at( "u" ), port_at( "two", "a", false ) );
    says( "to two.a, in place of one" );
    let_go();
    holds( "        one --> three.a;\n", "in its place" );
    holds( "        self.u --> two.a;\n", "in its place" );
    undo( "in its place" );

    // Off its input: to another, or away.
    drag_to( port_at( "three", "a", false ), port_at( "three", "b", false ) );
    CHECK( g_canvas.wire_lifted >= 0 && same_end( g_canvas.wire_end, end_of( "one", "y", true ) ), "taken off its input" );
    let_go();
    holds( "        one --> two.a, three.b;\n", "moved, in its line" );
    undo( "moved" );
    drag_to( port_at( "three", "a", false ), nowhere );
    settle();
    says( "let go here to remove it" );
    picture( "wire-off" );
    let_go();
    holds( "        one --> two.a;\n", "taken off" );
    undo( "taken off" );
    drag_to( port_at( "three", "a", false ), to_screen( block_xy( "one" ) + V2{ 3, 1 } ) );
    let_go();
    CHECK( str_eq( a->file->text, original ), "let go on a block, where it might be a miss, it stays:\n%s", a->file->text.p );
    drag_to( port_at( "three", "a", false ), nowhere );
    press_key( KEY_ESC );
    CHECK( !canvas_wiring() && !hand_shown(), "Esc drops it" );
    let_go();
    CHECK( str_eq( a->file->text, original ), "and nothing changed" );

    // Between ports that are never on the screen together: picked up with a click, and carried.
    auto on_screen = [&]( V2 p ) { return rect_has( g_canvas.view, p ); };
    auto wheel = [&]( V2 at, float by ) { move( at ); add_event( EV_WHEEL )->wheel_y = by; app_frame(); settle(); };
    wheel( port_at( "one", "y", true ), 7 );
    CHECK( !on_screen( port_at( "three", "b", false ) ), "too close to see the other end" );
    click( port_at( "one", "y", true ) );
    CHECK( canvas_wiring() && g_canvas.press == Canvas::PRESS_NONE && g_canvas.sel_item < 0, "in the hand, no button down" );
    for ( int i = 0; i < 40 && !on_screen( port_at( "three", "b", false ) + V2{ -60, 60 } ); ++i )
    {
        V2 mid = rect_mid( g_canvas.view );
        drag_to( mid + V2{ 100, 60 }, mid - V2{ 100, 60 } );
        let_go();
    }
    CHECK( canvas_wiring() && !on_screen( port_at( "one", "y", true ) ) && on_screen( port_at( "three", "b", false ) ), "panned, and still in the hand" );
    settle();
    picture( "wire-carried" );
    click( port_at( "three", "b", false ) + V2{ -60, 60 } );
    CHECK( canvas_wiring() && str_eq( a->file->text, original ), "a miss leaves it there" );
    click( port_at( "three", "b", false ) );
    wait_doc();
    CHECK( !canvas_wiring(), "and out of the hand" );
    holds( "        one --> three.b;\n", "carried" );
    undo( "carried" );
    press_key( 'F' );
    settle();

    // Zoomed out on the way, where a click on a block is not one on a port.
    click( port_at( "one", "y", true ) );
    wheel( item_at( "two" ), -12 );
    picture( "wire-far" );
    CHECK( canvas_wiring() && unit_px( g_canvas.cam.zoom ) < NAMES_ONLY * g_ui.scale, "far out" );
    click( item_at( "two" ) );
    CHECK( canvas_wiring() && g_canvas.sel_item < 0 && str_eq( a->file->text, original ), "nothing is connected unseen" );
    press_key( 'F' );
    click( port_at( "two", "b", false ) );
    wait_doc();
    holds( "        one --> two.b;\n", "after zooming" );
    undo( "after zooming" );

    // Taken off an input with a click, put back, moved, and dropped.
    click( port_at( "three", "a", false ) );
    CHECK( canvas_wiring() && g_canvas.wire_lifted >= 0, "lifted" );
    click( port_at( "three", "a", false ) );
    CHECK( !canvas_wiring() && str_eq( a->file->text, original ), "put back" );
    click( port_at( "three", "a", false ) );
    click( nowhere );
    CHECK( canvas_wiring(), "a click on nothing does not take it out" );
    click( port_at( "three", "b", false ) );
    wait_doc();
    holds( "        one --> two.a, three.b;\n", "moved by clicks" );
    undo( "moved by clicks" );
    click( port_at( "one", "y", true ) );
    click( port_at( "one", "y", true ) );
    CHECK( !canvas_wiring(), "the port it came from puts it back" );
    click( port_at( "one", "y", true ) );
    press_key( KEY_ESC );
    CHECK( !canvas_wiring() && !hand_shown(), "and so does Esc" );
    click( port_at( "one", "y", true ) );
    press_key( KEY_F5 );
    wait_doc();
    CHECK( !canvas_wiring() && !a->loading, "and a new drawing" );
    click( item_at( "u" ) );
    CHECK( !canvas_wiring() && g_canvas.sel_item == item( a->doc, "u" ), "a name on the edge is still selected by a click" );
    press_key( KEY_ESC );
    click( port_at( "u", "u", true ) );
    CHECK( canvas_wiring(), "and its mark takes hold" );
    click( port_at( "two", "b", false ) );
    wait_doc();
    holds( "        self.u --> two.b;\n", "from the edge by clicks" );
    undo( "from the edge by clicks" );

    // Delete: only the one that is selected, of all that its signal goes to.
    int to_three = -1;
    for ( int w = 0; w < a->doc->wires.count; ++w ) if ( a->doc->wires[w].dst == item( a->doc, "three" ) ) to_three = w;
    const Array<V2>& pts = g_canvas.paths[to_three].whole.pts;
    click( to_screen( ( pts[pts.count - 1] + pts[pts.count - 2] ) * 0.5f ) );
    CHECK( g_canvas.sel_wire == to_three, "selected: %d, not %d", g_canvas.sel_wire, to_three );
    press_key( KEY_DELETE );
    wait_doc();
    holds( "        one --> two.a;\n", "deleted" );
    lacks( "three.a", "deleted" );
    undo( "deleted" );
    press_key( KEY_DELETE );
    CHECK( str_eq( a->file->text, original ) && !a->notice[0], "nothing selected, nothing deleted" );

    // A block is still held anywhere but at its ports, and the text is as good as any.
    drag_from( item_at( "two" ), 0, 2 );
    CHECK( canvas_moving(), "a block" );
    press_key( KEY_ESC );
    let_go();
    file_save( a->file );
    CHECK( str_eq( text_on_disk( path ), original ), "the file" );

    // With no layout the program arranges the blocks. The first wire keeps them where they are, in
    // the same step, however else they would be arranged with it.
    snprintf( path, sizeof path, "%s/Loose.se", g_tmp );
    write_text( path,
        "package tmp;\nuse se.math;\n"
        "node Loose {\n"
        "    inputs { u: double(m); }\n"
        "    outputs { y: double(m); }\n"
        "    structure {\n"
        "        node one: math.Sum (m);\n"
        "        node two: math.Sum (m);\n"
        "        node three: math.Sum (m);\n"
        "    }\n"
        "}\n" );
    doc_open( path, false );
    wait_doc();
    press_key( 'F' );
    const Str loose = a->file->text;
    const char *names[] = { "one", "two", "three" };
    V2 was[3];
    for ( int i = 0; i < 3; ++i ) was[i] = block_xy( names[i] );
    auto still = [&]( const char *when ) { for ( int i = 0; i < 3; ++i ) { V2 p = block_xy( names[i] ); CHECK( p.x == was[i].x && p.y == was[i].y, "%s: %s went by %g, %g", when, names[i], p.x - was[i].x, p.y - was[i].y ); } };
    CHECK( !a->doc->placed, "arranged by the program" );
    drag_to( port_at( "three", "y", true ), port_at( "one", "a", false ) );
    let_go();
    holds( "        three --> one.a;\n", "the first wire" );
    CHECK( a->doc->has_layout && a->file->undo.count == 1, "and the places, in one step:\n%s", a->file->text.p );
    still( "the first wire" );
    drag_to( port_at( "one", "y", true ), port_at( "two", "a", false ) );
    let_go();
    still( "the second" );
    press_with( MOD_CTRL, 'Z' );
    wait_doc();
    press_with( MOD_CTRL, 'Z' );
    wait_doc();
    CHECK( str_eq( a->file->text, loose ) && !a->doc->has_layout, "undone:\n%s", a->file->text.p );
    still( "undone" );
}

static void test_editing()
{
    App *a = &g_app;
    for ( int p = 0; p < PANEL_COUNT; ++p ) { a->panels[p].side = (Side)p; a->panels[p].open = p != PANEL_LOG; }
    char dir[1100], path[1200], from[1200];
    snprintf( dir, sizeof dir, "%s/washout", g_tmp );
    CreateDirectoryA( dir, nullptr );
    // A copy of the whole package, so that nothing here can reach the real one.
    WIN32_FIND_DATAA found;
    snprintf( from, sizeof from, "%s/examples/washout/*.se", g_repo );
    HANDLE h = FindFirstFileA( from, &found );
    do
    {
        snprintf( from, sizeof from, "%s/examples/washout/%s", g_repo, found.cFileName );
        snprintf( path, sizeof path, "%s/%s", dir, found.cFileName );
        SetFileAttributesA( path, FILE_ATTRIBUTE_NORMAL );
        CHECK( CopyFileA( from, path, FALSE ), "%s", path );
    }
    while ( FindNextFileA( h, &found ) );
    FindClose( h );
    snprintf( path, sizeof path, "%s/Classical.se", dir );
    static Arena keep;
    const Str original = text_unplaced( &keep, path, str( "Classical" ) );
    CHECK( os_write_file( path, original.p, original.n ), "%s", path );
    doc_open( path, false );
    wait_doc();
    press_key( 'F' );
    CHECK( a->file && !a->doc->placed && can_edit(), "open, laid out by the program" );

    // One block goes where the hand puts it. The rest, and the view, stay.
    V2 was = block_xy( "gVeh" ), other = block_xy( "toDatum" );
    Camera cam = g_canvas.cam;
    drag_from( item_at( "gVeh" ), 3, -7 );
    CHECK( canvas_moving() && block_xy( "gVeh" ).x == was.x + 3 && block_xy( "gVeh" ).y == was.y - 7, "it follows: %g, %g", block_xy( "gVeh" ).x - was.x, block_xy( "gVeh" ).y - was.y );
    let_go();
    CHECK( !g_ui.tip_open, "its card does not come up over where it was put" );
    V2 now = block_xy( "gVeh" );
    CHECK( a->doc->placed && a->doc->has_layout && now.x == was.x + 3 && now.y == was.y - 7, "and stays: %g, %g", now.x, now.y );
    CHECK( block_xy( "toDatum" ).x == other.x && block_xy( "toDatum" ).y == other.y, "nothing else moved" );
    CHECK( g_canvas.cam.at.x == cam.at.x && g_canvas.cam.zoom == cam.zoom && g_canvas.sel_item < 0, "nor did the view, or what is selected" );
    CHECK( file_dirty( a->file ) && str_eq( text_on_disk( path ), original ), "the file is as it was until a save" );
    for ( int i = 0; i < a->doc->items.count; ++i ) CHECK( a->doc->items[i].kind != ITEM_BLOCK || strstr( a->file->text.p, a->doc->items[i].name.p ), "a line for %s", a->doc->items[i].name.p );

    // Let go with Esc: as if it had not been picked up.
    Str text = a->file->text;
    drag_from( item_at( "gVeh" ), 5, 5 );
    press_key( KEY_ESC );
    let_go();
    CHECK( str_eq( a->file->text, text ) && block_xy( "gVeh" ).x == now.x, "Esc puts it back" );
    drag_from( item_at( "gVeh" ), 0.2f, 0.2f );
    let_go();
    CHECK( str_eq( a->file->text, text ) && a->file->undo.count == 1, "less than half a square is no move" );

    // A group by its title, with everything in it.
    int tilt = 0;
    while ( strcmp( a->doc->groups[tilt].label.p, "Tilt Coordination Channel" ) ) ++tilt;
    V2 calc = block_xy( "tiltCalc" ), quat = block_xy( "tiltQuat" );
    press_key( KEY_ESC );
    // Its wires light up under the mouse, when it is selected, and all the way through a drag.
    auto group_lit = [&]( const char *when )
    {
        Focus f = focus_of( a->doc );
        int in = 0, out = 0, inside = 0;
        for ( int w = 0; w < a->doc->wires.count; ++w )
        {
            const Wire& x = a->doc->wires[w];
            bool from = in_group( a->doc, x.src, tilt ), to = in_group( a->doc, x.dst, tilt );
            Lit lit = wire_lit( x, w, f );
            CHECK( lit == ( from && to ? LIT_INSIDE : to ? LIT_IN : from ? LIT_OUT : LIT_NO ), "%s, line %d: %d", when, x.line, lit );
            in += lit == LIT_IN; out += lit == LIT_OUT; inside += lit == LIT_INSIDE;
        }
        CHECK( in && out && inside, "%s: %d in, %d out, %d inside", when, in, out, inside );
    };
    V2 title = to_screen( { a->doc->groups[tilt].x + 3, a->doc->groups[tilt].y + 0.8f } );
    move( title );
    settle();
    group_lit( "under the mouse" );
    click( title );
    move( { g_canvas.view.x0 + 20, g_canvas.view.y0 + 20 } );
    settle();
    CHECK( g_canvas.sel_group == tilt, "selected" );
    group_lit( "selected" );
    drag_from( title, 0, 9 );
    group_lit( "carried" );
    let_go();
    press_key( KEY_ESC );
    CHECK( block_xy( "tiltCalc" ).y == calc.y + 9 && block_xy( "tiltQuat" ).y == quat.y + 9 && block_xy( "gVeh" ).y == now.y, "a group moves whole" );
    CHECK( a->file->undo.count == 2 && a->file->undo[1].moves.count > 3, "as one step" );

    // Several at once: Ctrl adds to the selection, and dragging one takes the others along.
    click( item_at( "tiltCalc" ) );
    g_os.fake_mods = MOD_CTRL;
    click( item_at( "toDatum" ) );
    g_os.fake_mods = 0;
    CHECK( g_canvas.many.count == 2 && g_canvas.sel_item < 0, "%d selected", g_canvas.many.count );
    drag_from( item_at( "toDatum" ), 2, 2 );
    let_go();
    CHECK( block_xy( "toDatum" ).x == other.x + 2 && block_xy( "tiltCalc" ).y == calc.y + 11, "both moved" );
    CHECK( g_canvas.many.count == 2 && canvas_picked( item( a->doc, "tiltCalc" ) ), "and are still selected" );
    press_key( KEY_ESC );
    CHECK( !g_canvas.many.count, "Esc lets them go" );
    // A box around some, with Shift.
    const Item& q = a->doc->items[item( a->doc, "rotQ" )];
    canvas_show_item( a->doc, item( a->doc, "rotQ" ) );
    canvas_clear_selection();
    settle();
    g_os.fake_mods = MOD_SHIFT;
    drag_from( to_screen( { q.x - 0.7f, q.y - 0.7f } ), q.w + 1.4f, q.h + 1.4f );
    // The wires light up while the box is being drawn, as they will once it is let go.
    auto lit_at = [&]( int block )
    {
        Focus f = focus_of( a->doc );
        int n = 0;
        for ( int w = 0; w < a->doc->wires.count; ++w )
        {
            const Wire& x = a->doc->wires[w];
            Lit lit = wire_lit( x, w, f );
            if ( x.src == block || x.dst == block ) { CHECK( lit == ( x.dst == block ? LIT_IN : LIT_OUT ), "line %d: %d", x.line, lit ); ++n; }
            else CHECK( lit == LIT_NO, "line %d: %d", x.line, lit );
        }
        CHECK( n > 1, "%d wires", n );
    };
    lit_at( item( a->doc, "rotQ" ) );
    let_go();
    move( { g_canvas.view.x1 - 20, g_canvas.view.y0 + 20 } );
    lit_at( item( a->doc, "rotQ" ) );
    g_os.fake_mods = 0;
    CHECK( g_canvas.sel_item == item( a->doc, "rotQ" ), "a box around one" );
    press_key( KEY_ESC );

    press_key( 'F' );

    settle();
    CHECK( g_canvas.hints_seen > 0.9f, "the keys, in the corner while it is empty: %g", g_canvas.hints_seen );
    press_key( 'H' );
    settle();
    CHECK( g_canvas.hints_seen < 0.1f, "hidden" );
    press_key( 'H' );
    const Item& head = a->doc->items[item( a->doc, "toHead" )];
    g_canvas.to.at = { head.x + ( g_canvas.view.x1 - g_canvas.view.x0 ) / 2 / unit_px( 1 ) - 6, head.y - ( g_canvas.view.y1 - g_canvas.view.y0 ) / 2 / unit_px( 1 ) + 8 };
    g_canvas.to.zoom = 1;
    settle();
    CHECK( g_canvas.hints_seen < 0.1f, "out of the way of a block: %g", g_canvas.hints_seen );
    press_key( 'F' );
    settle();
    CHECK( g_canvas.hints_seen > 0.9f, "and back" );

    // All the way back, and forward again.
    Str last = a->file->text;
    for ( int i = 0; i < 3; ++i ) { press_with( MOD_CTRL, 'Z' ); wait_doc(); }
    CHECK( str_eq( a->file->text, original ) && !file_dirty( a->file ) && !a->doc->placed, "undone, the text is what it was" );
    for ( int i = 0; i < 3; ++i ) { press_with( MOD_CTRL, 'Y' ); wait_doc(); }
    CHECK( str_eq( a->file->text, last ) && block_xy( "toDatum" ).x == other.x + 2, "and redone" );
    press_with( MOD_CTRL, 'Z' );
    wait_doc();
    press_with( MOD_CTRL | MOD_SHIFT, 'Z' );
    wait_doc();
    CHECK( str_eq( a->file->text, last ), "with Ctrl+Shift+Z too" );
    press_with( MOD_CTRL, 'S' );
    CHECK( !file_dirty( a->file ) && str_eq( text_on_disk( path ), last ), "saved" );
    a->watch_at = 0;
    watch_files();
    CHECK( !a->loading, "our own save is not somebody else's" );

    // Unsaved changes wait while the reader is elsewhere, and are there again after.
    drag_from( item_at( "rotQ" ), 0, 4 );
    let_go();
    Str mine = a->file->text;
    snprintf( from, sizeof from, "%s/PulseX.se", dir );
    doc_open( from, true );
    wait_doc();
    CHECK( !strcmp( a->doc->name.p, "PulseX" ) && !file_dirty( a->file ) && unsaved() == 1, "another file" );
    press_key( KEY_BACKSPACE );
    wait_doc();
    CHECK( str_eq( a->file->text, mine ) && file_dirty( a->file ), "back to the changes" );

    // Saved by someone else meanwhile.
    write_text( path, original.p );
    a->watch_at = 0;
    a->file->stamp = 0;
    watch_files();
    settle();
    CHECK( a->file->conflict && str_eq( a->file->text, mine ), "it asks" );
    press_with( MOD_CTRL, 'S' );
    CHECK( str_eq( text_on_disk( path ), original ), "and does not save over it" );
    auto on_bar = [&]( const char *label ) { return ui_key( label, ui_key( "question" ) ); };
    click( box_at( on_bar( "Use the file's" ) ) );
    wait_doc();
    CHECK( !a->file->conflict && !file_dirty( a->file ) && !a->doc->placed, "theirs" );
    press_with( MOD_CTRL, 'Z' );
    wait_doc();
    CHECK( str_eq( a->file->text, mine ) && a->doc->placed, "and undo comes back to mine" );

    // The layout goes, and the text is the original's again.
    click( box_at( ui_key( "Reset layout", ui_key( "toolbar" ) ) ) );
    wait_doc();
    CHECK( str_eq( a->file->text, original ) && !a->doc->has_layout, "reset" );
    press_with( MOD_CTRL, 'Z' );
    wait_doc();

    // One block on another: allowed, marked, and the one dragged is on top, so it can be taken off
    // again. It is before the other in the file, which would put it underneath.
    press_key( KEY_ESC );
    press_key( 'F' );
    auto marked = [&]() { int n = 0; for ( int i = 0; i < a->doc->items.count; ++i ) n += a->doc->items[i].overlaps; for ( int g = 0; g < a->doc->groups.count; ++g ) n += a->doc->groups[g].overlaps; return n; };
    auto it = [&]( const char *name ) -> const Item& { return a->doc->items[item( a->doc, name )]; };
    CHECK( !marked() && item( a->doc, "rotLocalFilt" ) < item( a->doc, "rotQ" ), "%d overlaps to begin with", marked() );
    V2 filt = block_xy( "rotLocalFilt" ), under = block_xy( "rotQ" );
    drag_from( item_at( "rotLocalFilt" ), under.x + 1 - filt.x, under.y + 1 - filt.y );
    CHECK( it( "rotLocalFilt" ).raised && it( "rotQ" ).overlaps, "marked while it is carried" );
    let_go();
    CHECK( it( "rotLocalFilt" ).raised && !it( "rotQ" ).raised && it( "rotLocalFilt" ).overlaps && it( "rotQ" ).overlaps && marked() == 2, "%d marked", marked() );
    move( item_at( "rotLocalFilt" ) );
    CHECK( g_canvas.hot_item == item( a->doc, "rotLocalFilt" ), "the one on top is under the mouse" );
    drag_from( item_at( "rotLocalFilt" ), filt.x - under.x - 1, filt.y - under.y - 1 );
    let_go();
    CHECK( block_xy( "rotLocalFilt" ).x == filt.x && !marked(), "and comes off again" );
    // The same with groups: a title on a title, and the one dragged is what the next drag takes.
    int rot = 0;
    while ( strcmp( a->doc->groups[rot].label.p, "Rotation Channel" ) ) ++rot;
    for ( int mover : { tilt, rot } )
    {
        int other_group = mover == tilt ? rot : tilt;
        press_key( KEY_ESC );
        Group g = a->doc->groups[mover], onto = a->doc->groups[other_group];
        g_canvas.to = { { ( g.x + onto.x ) * 0.5f, ( g.y + onto.y ) * 0.5f }, 0.3f };     // near enough to take hold of a title
        g_canvas.anchored = false;
        settle();
        V2 hold = to_screen( { g.x + 3, g.y + 0.8f } );
        drag_from( hold, onto.x - g.x, onto.y - g.y );
        let_go();
        CHECK( a->doc->groups[mover].overlaps && a->doc->groups[other_group].overlaps && a->doc->groups[mover].raised, "groups on each other" );
        V2 there = to_screen( { onto.x + 3, onto.y + 0.8f } );
        move( there );
        CHECK( g_canvas.hot_item < 0 && g_canvas.hot_group == mover, "the title on top is under the mouse: item %s, group %d, not %d; zoom %g", g_canvas.hot_item < 0 ? "none" : a->doc->items[g_canvas.hot_item].name.p, g_canvas.hot_group, mover, g_canvas.cam.zoom );
        drag_from( there, g.x - onto.x, g.y - onto.y );
        let_go();
        CHECK( !marked() && a->doc->groups[mover].x == g.x && a->doc->groups[mover].y == g.y, "and apart again, %d marked", marked() );
    }
    CHECK( str_eq( a->file->text, mine ), "everything is back" );

    // Closing asks first.
    add_event( EV_CLOSE );
    app_frame();
    settle();
    CHECK( a->closing && !a->quit, "not without asking" );
    click( box_at( on_bar( "Cancel" ) ) );
    CHECK( !a->closing && !a->quit, "cancelled" );
    add_event( EV_CLOSE );
    app_frame();
    settle();
    click( box_at( on_bar( "Save and close" ) ) );
    CHECK( a->quit && str_eq( text_on_disk( path ), mine ), "saved on the way out" );
    a->quit = false;

    // The library is only for reading: a drag moves the view.
    snprintf( from, sizeof from, "%s/stdlib/se/sig/ct/SecondOrderLowpass2.se", g_repo );
    doc_open( from, false );
    wait_doc();
    int block = 0;
    while ( a->doc->items[block].kind != ITEM_BLOCK ) ++block;
    cam = g_canvas.cam;
    drag_from( to_screen( middle( item_rect( a->doc->items[block] ) ) ), 4, 0 );
    CHECK( !canvas_moving() && !can_edit(), "a library block stays put" );
    let_go();
    CHECK( !file_dirty( a->file ) && fabsf( g_canvas.cam.at.x - cam.at.x ) > 2, "and the drawing goes along" );
}

int main( int argc, char **argv )
{
    setvbuf( stdout, nullptr, _IONBF, 0 );
    g_repo = argc > 1 ? argv[1] : "../..";
    snprintf( g_lib, sizeof g_lib, "%s/stdlib", g_repo );
    (void)&state_load;              // the tests start from the defaults
    if ( !app_init() ) return 1;
    if ( argc > 2 && !strcmp( argv[2], "briefs" ) )     // to read through: every node's tooltip sentence
    {
        Doc *d = open_repo( "examples/washout/Classical.se" );
        for ( int i = 0; i < d->catalog.count; ++i ) printf( "%-26s %s\n", d->catalog[i].name.p, d->catalog[i].brief.n ? d->catalog[i].brief.p : "-" );
        return 0;
    }
    if ( argc > 4 && !strcmp( argv[2], "place" ) )      // a copy with a `layout`, the blocks where they are now
    {
        Doc *d = doc_load( argv[3], g_lib );
        Arena a = {};
        Str text, out;
        Array<Move> to = {};
        for ( int k = 0; k < d->items.count; ++k ) if ( d->items[k].kind == ITEM_BLOCK ) push( &a, &to, Move{ d->items[k].name, (int)d->items[k].x, (int)d->items[k].y } );
        return os_read_file( &a, argv[3], &text ) && edit_place( &a, text, d->name, to, &out ) && os_write_file( argv[4], out.p, out.n ) ? 0 : 1;
    }
    os_exe_dir( g_tmp, sizeof g_tmp );
    strcat( g_tmp, "/tmp" );
    CreateDirectoryA( g_tmp, nullptr );
    // Two halves that share nothing, so that they can run side by side: with neither named, both.
    const char *half = argc > 2 ? argv[2] : "";
    if ( strcmp( half, "hand" ) )
    {
        test_theme();
        test_prose();
        test_types();
        test_dependence();
        test_member_notes();
        test_classical();
        test_unfinished();
        test_edits();
        test_wire_edits();
        test_files();
        test_placed();
        test_every_file();
        test_big();
    }
    if ( strcmp( half, "model" ) )
    {
        test_program();
        test_editing();
        test_wiring();
    }
    printf( "composer%s%s: %d checks, %d failed\n", *half ? " " : "", half, g_checks, g_failed );
    return g_failed ? 1 : 0;
}
