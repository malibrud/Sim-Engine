#pragma once
// Tests for the parts that can be right or wrong without anyone looking: loading, layout, and
// what a click does. The last group runs the real program in a hidden window with a mouse of
// its own.
#include <filesystem>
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
#ifdef _WIN32
    HANDLE f = CreateFileA( path, FILE_WRITE_ATTRIBUTES, 0, nullptr, OPEN_EXISTING, 0, nullptr );
    FILETIME t = { 0, 31000000 };
    CHECK( SetFileTime( f, nullptr, nullptr, &t ), "set the time of %s", path );
    CloseHandle( f );
#else
    const timespec t[2] = { { 1700000000, 0 }, { 1700000000, 0 } };
    CHECK( !utimensat( AT_FDCWD, path, t, 0 ), "set the time of %s", path );
#endif
}
static void read_only( const char *path, bool on )
{
#ifdef _WIN32
    SetFileAttributesA( path, on ? FILE_ATTRIBUTE_READONLY : FILE_ATTRIBUTE_NORMAL );
#else
    chmod( path, on ? 0444 : 0644 );
#endif
}

// Units left out of the text, and what the wires say they are.
static void test_units()
{
    static char path[1100];
    snprintf( path, sizeof path, "%s/Units.se", g_tmp );       // read from the working copy, but it has to be there
    write_text( path, "package tmp;\n" );
    Arena a = {};
    Array<WorkText> copy = {};
    auto open = [&]( const char *body )
    {
        copy.count = 0;
        push( &a, &copy, WorkText{ str( path ), str_fmt( &a, "package tmp;\nuse se.math;\nuse se.sig.ct;\nuse se.kin;\nnode Units {\n    units { Q; }\n    settings { g: double(1/s) = 1; }\n    inputs { u: double(m); a3: math.Vec3(m/s^2); w: double(Q); }\n    outputs { y: double(m*s); z: double(m); }\n    structure {\n%s    }\n}\n", body ) } );
        return doc_load( path, g_lib, copy );
    };
    auto say = [&]( const char *body, const char *block, const char *units, bool settled )
    {
        Doc *d = open( body );
        int i = item( d, block );
        CHECK( i >= 0 && !strcmp( d->items[i].units.p ? d->items[i].units.p : "", units ), "%s is %s, not %s, in\n%s%s", block, i >= 0 && d->items[i].units.n ? d->items[i].units.p : "nothing", units, body, d->log.p );
        for ( int w = 0; w < d->wires.count; ++w ) CHECK( !d->wires[w].bad_units, "line %d does not fit in\n%s", d->wires[w].line, body );
        Array<Settled> s = {};
        doc_settled( &a, path, g_lib, copy, &s );
        bool found = false;
        for ( int k = 0; k < s.count; ++k ) found |= !strcmp( s[k].block.p, block );
        CHECK( found == settled, "%s is %ssettled in\n%s", block, found ? "" : "not ", body );
        doc_free( d );
    };
    say( "node a: math.Sum;\n", "a", "needs units", false );
    say( "node a: math.Sum;\nself.u --> a.b;\n", "a", "(m)", true );
    say( "node a: math.Sum;\na --> self.z;\n", "a", "(m)", true );
    say( "node a: math.Sum;\nparam.g --> a.a;\n", "a", "(1/s)", true );
    say( "node a: math.Sum;\nself.w --> a.a;\n", "a", "(Q)", true );
    say( "node a: ct.Integrator;\na --> self.y;\n", "a", "(m)", true );                           // from (U*s)
    say( "node a: ct.Integrator;\na --> self.z;\n", "a", "(m/s)", true );
    say( "node a: math.Sum3;\nself.a3 --> a.a;\n", "a", "(m/s^2)", true );                          // through a record
    say( "node a: math.Scale;\nself.u --> a;\n", "a", "(m, ?)", false );                            // one of two
    say( "node a: math.Scale;\nself.u --> a;\na --> self.y;\n", "a", "(m, s)", true );
    say( "node a: math.Sum;\nnode b: ct.Integrator;\nnode c: math.Sum;\na --> b;\nb --> c.a;\nself.u --> a.a;\n", "c", "(s*m)", true );      // from one to the next
    say( "node a: math.Sum;\nnode b: math.Sum;\na --> b.a;\n", "b", "needs units", false );
    say( "node a: math.Sum (m);\nself.u --> a.a;\n", "a", "(m)", false );                           // the text says
    // Settled by the first, so the second does not fit.
    Doc *d = open( "node a: math.Sum;\nself.u --> a.a;\nself.w --> a.b;\n" );
    CHECK( d->wires.count == 2 && !d->wires[0].bad_units && d->wires[1].bad_units && d->units_due == 1, "a second that disagrees" );
    doc_free( d );
    d = open( "node a: math.Sum;\n" );
    const Item& it = d->items[item( d, "a" )];
    CHECK( it.units_due && it.in[0].open && ports_fit( d, d->items[item( d, "u" )].out[0], it.in[0] ) && ports_fit( d, d->items[item( d, "w" )].out[0], it.in[0] ), "open: anything of its kind fits" );
    CHECK( !ports_fit( d, d->items[item( d, "a3" )].out[0], it.in[0] ), "but not a vector" );
    CHECK( !strcmp( it.unit_names.p, "U" ) && !strcmp( it.in[0].type.p, "U" ), "under the node's name for it: %s", it.in[0].type.p );
    doc_free( d );
    arena_free( &a );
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
// Blocks: one more, another name, fewer, and what their units are.
static void test_block_edits()
{
    Arena a = {};
    Str out = {}, made = {};
    auto file = [&]( const char *top, const char *body ) { return str_fmt( &a, "package tmp;\n%snode A {\n    structure {\n%s    }\n}\n", top, body ); };
    auto add = [&]( Str text, const char *package, const char *type, int group = -1, std::initializer_list<const char *> avoid = {} )
    {
        Array<Str> no = {};
        for ( const char *s : avoid ) push( &a, &no, str( s ) );
        out = made = {};
        return edit_add( &a, text, str( "A" ), str( package ), str( type ), group, no, &made, &out );
    };
    auto is = [&]( bool done, Str want, const char *when ) { CHECK( done && str_eq( out, want ), "%s: %s\n%s", when, done ? "got" : "refused", out.n ? out.p : "" ); };

    const char *use = "use se.math;\n\n";
    is( add( file( use, "        node a: math.Sum (m);   // the first\n                                // and more of it\n\n        a --> self.y;\n" ), "se.math", "Sum" ),
        file( use, "        node a: math.Sum (m);   // the first\n                                // and more of it\n        node sum: math.Sum;\n\n        a --> self.y;\n" ), "below the last" );
    is( add( file( use, "        node sum: math.Sum (m) {\n            k = 1;   // } not here\n        };\n        node sum2: math.Sum;\n" ), "se.math", "Sum" ),
        file( use, "        node sum: math.Sum (m) {\n            k = 1;   // } not here\n        };\n        node sum2: math.Sum;\n        node sum3: math.Sum;\n" ), "a name that is free" );
    is( add( file( use, "        node a: X;\n" ), "se.math", "Sum", -1, { "sum" } ), file( use, "        node a: X;\n        node sum2: math.Sum;\n" ), "nor one of the others" );
    is( add( file( "", "" ), "tmp", "TiltCalc" ), file( "", "        node tiltCalc: TiltCalc;\n" ), "the first, of its own package" );
    is( add( str( "package tmp;\nnode A { structure {} }\n" ), "tmp", "X" ), str( "package tmp;\nnode A { structure {\n    node x: X;\n} }\n" ), "in empty braces" );
    is( add( str( "package tmp;\nnode A { structure { node a: X; } }\n" ), "tmp", "X" ), str( "package tmp;\nnode A { structure { node a: X; node x: X; } }\n" ), "on one line" );
    is( add( file( "", "        self.u --> self.y;\n" ), "tmp", "X" ), file( "", "        node x: X;\n\n        self.u --> self.y;\n" ), "above the wires" );
    // What it is called here, and the `use` it takes.
    is( add( file( "\n", "        node a: X;\n" ), "se.sig.ct", "Integrator" ), file( "\nuse se.sig.ct;\n\n", "        node a: X;\n        node integrator: ct.Integrator;\n" ), "a first use" );
    is( add( file( use, "        node a: X;\n" ), "se.kin", "QuatToRot" ), file( "use se.math;\nuse se.kin;\n\n", "        node a: X;\n        node quatToRot: kin.QuatToRot;\n" ), "one more use" );
    is( add( file( "use se.sig;\n\n", "        node a: X;\n" ), "se.sig.ct", "Integrator" ), file( "use se.sig;\n\n", "        node a: X;\n        node integrator: sig.ct.Integrator;\n" ), "through the one above it" );
    is( add( file( "use se.math.Sum;\n\n", "        node a: X;\n" ), "se.math", "Sum" ), file( "use se.math.Sum;\n\n", "        node a: X;\n        node sum: Sum;\n" ), "by itself" );
    is( add( file( "use my.math;\n\n", "        node a: X;\n" ), "se.math", "Sum" ), file( "use my.math;\n\n", "        node a: X;\n        node sum: se.math.Sum;\n" ), "in full, where the short name is another's" );
    // In a group, whether or not there is one there already.
    const char *groups = "        group \"G\" {\n            node a: X;\n            group \"H\" {\n            }\n        }\n        node b: X;\n";
    is( add( file( "", groups ), "tmp", "X", 0 ), file( "", "        group \"G\" {\n            node a: X;\n            node x: X;\n            group \"H\" {\n            }\n        }\n        node b: X;\n" ), "in a group" );
    is( add( file( "", groups ), "tmp", "X", 1 ), file( "", "        group \"G\" {\n            node a: X;\n            group \"H\" {\n                node x: X;\n            }\n        }\n        node b: X;\n" ), "in an empty group" );
    CHECK( add( file( "", "        node a: X;\n" ), "tmp", "Self" ) && str_eq( made, str( "self2" ) ), "not a reserved word: %s", made.p );
    CHECK( add( file( "", "        node a: X;\n" ), "tmp", "PIDLoop" ) && str_eq( made, str( "pidLoop" ) ), "capitals: %s", made.p );
    CHECK( !add( str( "package tmp;\nnode A { inputs { u: double(m); } }\n" ), "tmp", "X" ), "not into a leaf" );

    // Another name.
    const Str chain = file( "", "        node a: X;\n        node ab: X;   // a\n        node b: X;\n        self.a --> a --> ab --> b;\n        a --> ab.a;\n        a.a --> b.a, a.q;\n    }\n    layout {\n        a  at 0, 0;\n        ab at 5, 0;\n" );
    is( edit_rename( &a, chain, str( "A" ), str( "a" ), str( "first" ), &out ),
        file( "", "        node first: X;\n        node ab: X;   // a\n        node b: X;\n        self.a --> first --> ab --> b;\n        first --> ab.a;\n        first.a --> b.a, first.q;\n    }\n    layout {\n        first  at 0, 0;\n        ab at 5, 0;\n" ), "renamed" );
    for ( const char *bad : { "b", "a b", "", "2a", "param", "self", "node", "a.b", "a;" } ) CHECK( !edit_rename( &a, chain, str( "A" ), str( "a" ), str( bad ), &out ), "\"%s\" is no name for it", bad );

    // Fewer.
    auto remove = [&]( Str text, std::initializer_list<const char *> names )
    {
        Array<Str> list = {};
        for ( const char *s : names ) push( &a, &list, str( s ) );
        return edit_remove( &a, text, str( "A" ), list, &out );
    };
    is( remove( chain, { "ab" } ), file( "", "        node a: X;\n        node b: X;\n        self.a --> a;\n        a.a --> b.a, a.q;\n    }\n    layout {\n        a  at 0, 0;\n" ), "one, out of a chain" );
    is( remove( chain, { "a", "ab" } ), file( "", "        node b: X;\n" ), "two, and nothing left to place" );
    is( remove( file( "", "        // about them\n        @diagram(collapsed) node a: X (m) {\n            k = 1;\n        };  // a\n        node b: X;\n        0.5 (m) --> a.x;\n" ), { "a" } ), file( "", "        // about them\n        node b: X;\n" ), "with what it holds" );
    CHECK( !remove( chain, { "zz" } ), "one that is not there" );

    // Units.
    auto units = [&]( Str text, const char *say, int count ) { return edit_units( &a, text, str( "A" ), str( "a" ), str( say ), count, &out ); };
    is( units( file( "", "        node a: X{ k = 1; };\n" ), "m/s^2, -", 2 ), file( "", "        node a: X (m/s^2, -){ k = 1; };\n" ), "said" );
    is( units( file( "", "        node a: q.X (1/(kg*m)) {};\n" ), "N", 1 ), file( "", "        node a: q.X (N) {};\n" ), "said again" );
    for ( const char *bad : { "", "m, m", "furlong", "m)", "m;", "m//" } ) CHECK( !units( file( "", "        node a: X;\n" ), bad, 1 ), "\"%s\" is no unit", bad );
    arena_free( &a );

    // Every block of every composite: another name and back, the same type again and away, and out.
    Doc *all = open_repo( "examples/washout/Classical.se" );
    int tried = 0;
    for ( int i = 0; i < all->catalog.count; ++i )
    {
        if ( !all->catalog[i].composite ) continue;
        Arena b = {};
        Str text = {};
        CHECK( os_read_file( &b, all->catalog[i].path.p, &text ), "%s", all->catalog[i].path.p );
        Doc *d = doc_load( all->catalog[i].path.p, g_lib );
        for ( int k = 0; k < d->items.count; ++k )
        {
            const Item& it = d->items[k];
            if ( it.kind != ITEM_BLOCK ) continue;
            Str more = {}, less = {}, called = {};
            CHECK( edit_rename( &b, text, d->name, it.name, str( "zebra" ), &more ) && edit_rename( &b, more, d->name, str( "zebra" ), it.name, &less ) && str_eq( less, text ), "%s.%s: renamed", d->name.p, it.name.p );
            NodeName n = node_name( it.full_type );
            CHECK( edit_add( &b, text, d->name, n.package, n.name, it.group, {}, &called, &more ), "%s.%s: one more", d->name.p, it.name.p );
            Array<Str> gone = {};
            push( &b, &gone, called );
            CHECK( edit_remove( &b, more, d->name, gone, &less ) && str_eq( less, text ), "%s.%s: and away", d->name.p, called.p );
            gone[0] = it.name;
            CHECK( edit_remove( &b, text, d->name, gone, &less ), "%s.%s: out", d->name.p, it.name.p );
            ++tried;
        }
        doc_free( d );
        arena_free( &b );
    }
    CHECK( tried > 80, "%d blocks", tried );
    doc_free( all );
}

// Groups: around some blocks, away again, and another title.
static void test_group_edits()
{
    Arena a = {};
    Str out = {};
    auto file = [&]( const char *body ) { return str_fmt( &a, "package tmp;\nnode A {\n    structure {\n%s    }\n}\n", body ); };
    auto names = [&]( std::initializer_list<const char *> list ) { Array<Str> v = {}; for ( const char *s : list ) push( &a, &v, str( s ) ); return v; };
    auto group = [&]( const char *body, std::initializer_list<const char *> blocks, const char *label = "T" ) { out = {}; return edit_group( &a, file( body ), str( "A" ), names( blocks ), str( label ), &out ); };
    auto ungroup = [&]( const char *body, int g ) { out = {}; return edit_ungroup( &a, file( body ), str( "A" ), g, &out ); };
    auto title = [&]( const char *body, int g, const char *label ) { out = {}; return edit_group_title( &a, file( body ), str( "A" ), g, str( label ), &out ); };
    auto is = [&]( bool done, const char *want, const char *when ) { CHECK( done && str_eq( out, file( want ) ), "%s: %s\n%s", when, done ? "got" : "refused", out.n ? out.p : "" ); };

    const char *three = "        node a: X;\n        node b: X;\n        node c: X;\n\n        a --> b --> c;\n";
    is( group( three, { "a", "b" } ), "        group \"T\" {\n            node a: X;\n            node b: X;\n        }\n\n        node c: X;\n\n        a --> b --> c;\n", "the first two" );
    is( group( three, { "c", "a" } ), "        group \"T\" {\n            node a: X;\n            node c: X;\n        }\n\n        node b: X;\n\n        a --> b --> c;\n", "with one between" );
    is( group( three, { "c" } ), "        node a: X;\n        node b: X;\n\n        group \"T\" {\n            node c: X;\n        }\n\n        a --> b --> c;\n", "the last" );
    is( group( three, { "a", "b", "c" }, "\"In\", \\ out" ), "        group \"\\\"In\\\", \\\\ out\" {\n            node a: X;\n            node b: X;\n            node c: X;\n        }\n\n        a --> b --> c;\n", "all, and a title with marks in it" );
    is( group( "        node a: X;   // it is\n                     // the first\n        // About b.\n        // More.\n        @diagram(collapsed) node b: X (m) {\n            k = 1;   // } no\n        };\n\n        node c: X;\n        node d: X;\n", { "b", "c" } ),
        "        node a: X;   // it is\n                     // the first\n\n        group \"T\" {\n            // About b.\n            // More.\n            @diagram(collapsed) node b: X (m) {\n                k = 1;   // } no\n            };\n\n            node c: X;\n        }\n\n        node d: X;\n", "comments go with what they are about" );
    is( group( "        node a: X; node b: X; node c: X;\n", { "b" } ), "        node a: X; \n\n        group \"T\" {\n            node b: X;\n        }\n\n        node c: X;\n", "several on a line" );
    CHECK( edit_group( &a, str( "package tmp;\r\nnode A {\r\n\tstructure {\r\n\t\tnode a: X;\r\n\t\tnode b: X;\r\n\t}\r\n}\r\n" ), str( "A" ), names( { "b" } ), str( "T" ), &out )
        && str_eq( out, str( "package tmp;\r\nnode A {\r\n\tstructure {\r\n\t\tnode a: X;\r\n\r\n\t\tgroup \"T\" {\r\n\t\t\tnode b: X;\r\n\t\t}\r\n\t}\r\n}\r\n" ) ), "tabs and line ends:\n%s", out.p );

    // Among groups there are already.
    const char *two = "        group \"G\" {\n            node a: X;\n            node b: X;\n        }\n\n        // The other.\n        group \"H\" {\n            node c: X;\n            node d: X;\n            c --> d;\n        }\n\n        node e: X;\n";
    is( group( two, { "a" } ), "        group \"G\" {\n            group \"T\" {\n                node a: X;\n            }\n\n            node b: X;\n        }\n\n        // The other.\n        group \"H\" {\n            node c: X;\n            node d: X;\n            c --> d;\n        }\n\n        node e: X;\n", "inside the one it is in" );
    is( group( two, { "a", "e" } ), "        group \"G\" {\n            node b: X;\n        }\n\n        // The other.\n        group \"H\" {\n            node c: X;\n            node d: X;\n            c --> d;\n        }\n\n        group \"T\" {\n            node a: X;\n            node e: X;\n        }\n", "out of one" );
    is( group( two, { "a", "c" } ), "        group \"G\" {\n            node b: X;\n        }\n\n        group \"T\" {\n            node a: X;\n            node c: X;\n        }\n\n        // The other.\n        group \"H\" {\n            node d: X;\n            c --> d;\n        }\n\n        node e: X;\n", "out of two" );
    is( group( two, { "c", "d", "e" } ), "        group \"G\" {\n            node a: X;\n            node b: X;\n        }\n\n        group \"T\" {\n            // The other.\n            group \"H\" {\n                node c: X;\n                node d: X;\n                c --> d;\n            }\n\n            node e: X;\n        }\n", "a whole group goes in whole" );
    CHECK( !group( three, {} ) && !group( three, { "zz" } ) && !group( three, { "a" }, " " ) && !group( three, { "a" }, "x\ny" ), "nothing, one that is not there, no title" );
    CHECK( !group( two, { "e" }, "G" ), "a title that is taken beside it" );

    // Away again.
    is( ungroup( "        group \"T\" {\n            node a: X;\n            node b: X {\n                k = 1;\n            };\n        }\n\n        node c: X;\n", 0 ), "        node a: X;\n        node b: X {\n            k = 1;\n        };\n\n        node c: X;\n", "ungrouped" );
    is( ungroup( "        node z: X;\n\n        /// What it is for.\n        @diagram(collapsed) group \"T\" {   // and beside it\n\n            // About a.\n            node a: X;\n\n        }   // T\n        node c: X;\n", 0 ),
        "        node z: X;\n\n        // What it is for.\n        // and beside it\n\n        // About a.\n        node a: X;\n        node c: X;\n", "its comment stays, about no block" );
    is( ungroup( "        group \"T\" { node a: X; a --> self.y; }\n        node c: X;\n", 0 ), "        node a: X; a --> self.y;\n        node c: X;\n", "on one line" );
    is( ungroup( "        node c: X;\n\n        group \"T\" {\n        }\n\n        node d: X;\n", 0 ), "        node c: X;\n\n        node d: X;\n", "an empty one" );
    is( ungroup( "        group \"T\" {\n            group \"U\" {\n                node a: X;\n            }\n            node b: X;\n        }\n", 0 ), "        group \"U\" {\n            node a: X;\n        }\n        node b: X;\n", "with one in it" );
    is( ungroup( "        group \"T\" {\n            group \"U\" {\n                node a: X;\n            }\n            node b: X;\n        }\n", 1 ), "        group \"T\" {\n            node a: X;\n            node b: X;\n        }\n", "the one in it" );
    CHECK( !ungroup( "        group \"T\" {\n            group \"U\" { node a: X; }\n        }\n        group \"U\" { node b: X; }\n", 0 ), "two of one title side by side" );
    CHECK( !ungroup( three, 0 ), "no group" );

    is( title( two, 1, "New, \"one\"" ), "        group \"G\" {\n            node a: X;\n            node b: X;\n        }\n\n        // The other.\n        group \"New, \\\"one\\\"\" {\n            node c: X;\n            node d: X;\n            c --> d;\n        }\n\n        node e: X;\n", "another title" );
    CHECK( !title( two, 1, "G" ) && !title( two, 1, "" ) && !title( two, 2, "K" ), "taken, none, no such group" );
    arena_free( &a );

    // From one group to another, and out.
    auto regroup = [&]( const char *body, std::initializer_list<const char *> blocks, int g ) { out = {}; return edit_regroup( &a, file( body ), str( "A" ), names( blocks ), g, &out ); };
    const char *H = "        // The other.\n        group \"H\" {\n            node c: X;\n            node d: X;\n            c --> d;\n        }\n\n        node e: X;\n";
    is( regroup( two, { "e" }, 0 ), "        group \"G\" {\n            node a: X;\n            node b: X;\n            node e: X;\n        }\n\n        // The other.\n        group \"H\" {\n            node c: X;\n            node d: X;\n            c --> d;\n        }\n", "joins" );
    is( regroup( two, { "a" }, 1 ), "        group \"G\" {\n            node b: X;\n        }\n\n        // The other.\n        group \"H\" {\n            node c: X;\n            node d: X;\n            node a: X;\n            c --> d;\n        }\n\n        node e: X;\n", "from one to the other" );
    is( regroup( two, { "a" }, -1 ), str_fmt( &a, "        group \"G\" {\n            node b: X;\n        }\n\n%s        node a: X;\n", H ).p, "leaves" );
    is( regroup( two, { "a" }, 0 ), two, "there already" );
    is( regroup( "        group \"G\" {\n            // About a.\n            node a: X (m) {   // set\n                k = 1;\n            };\n            node b: X;\n        }\n        node c: X;\n", { "a" }, -1 ),
        "        group \"G\" {\n            node b: X;\n        }\n        node c: X;\n        // About a.\n        node a: X (m) {   // set\n            k = 1;\n        };\n", "with its comments and settings" );
    is( regroup( "        // For what.\n        group \"G\" {\n            node a: X;\n        }\n\n        node c: X;\n", { "a" }, -1 ), "        // For what.\n\n        node c: X;\n        node a: X;\n", "the last one out, and the box is gone" );
    CHECK( regroup( two, { "a", "b" }, 1 ) && strstr( out.p, "            group \"G\" {\n                node a: X;\n                node b: X;\n            }\n" ), "a whole group goes in whole:\n%s", out.p );
    CHECK( !regroup( two, { "a", "b" }, 0 ) && !regroup( two, { "zz" }, 0 ) && !regroup( two, { "a" }, 2 ) && !regroup( two, {}, 0 ), "into itself, no such block, no such group, none" );

    // Copies.
    Array<Str> made = {};
    auto copy = [&]( const char *body, std::initializer_list<const char *> blocks, int g ) { out = {}; made = {}; return edit_copy( &a, file( body ), str( "A" ), names( blocks ), g, names( { "c4" } ), &made, &out ); };
    is( copy( "        // About c.\n        node c: X (m) {   // set\n            k = 1;\n        };\n        node c2: X;\n\n        c --> c2;\n", { "c" }, -1 ),
        "        // About c.\n        node c: X (m) {   // set\n            k = 1;\n        };\n        node c2: X;\n        node c3: X (m) {   // set\n            k = 1;\n        };\n\n        c --> c2;\n", "a copy" );
    CHECK( made.count == 1 && !strcmp( made[0].p, "c3" ), "and its name" );
    CHECK( copy( two, { "c" }, 0 ) && strstr( out.p, "            node b: X;\n            node c2: X;\n        }\n" ), "into another group:\n%s", out.p );
    CHECK( copy( "        node c3: X;\n", { "c3" }, -1 ) && !strcmp( made[0].p, "c5" ), "past a name that is taken outside: %s", made[0].p );
    CHECK( copy( three, { "b", "c" }, -1 ) && made.count == 2 && strstr( out.p, "b2 --> c2;" ) && !strstr( out.p, "a --> b2" ), "the wire between two:\n%s", out.p );
    // Whole groups.
    Str called = {};
    auto copy_group = [&]( const char *body, int g, std::initializer_list<const char *> blocks, int into ) { out = {}; made = {}; return edit_copy_group( &a, file( body ), str( "A" ), g, names( blocks ), into, names( { "c4" } ), &made, &called, &out ); };
    is( copy_group( two, 1, { "c", "d" }, -1 ), "        group \"G\" {\n            node a: X;\n            node b: X;\n        }\n\n        // The other.\n        group \"H\" {\n            node c: X;\n            node d: X;\n            c --> d;\n        }\n\n        group \"H 2\" {\n            node c2: X;\n            node d2: X;\n            c2 --> d2;\n        }\n\n        node e: X;\n", "a group, below the original" );
    CHECK( made.count == 2 && !strcmp( made[0].p, "c2" ) && !strcmp( called.p, "H 2" ), "and its names" );
    CHECK( copy_group( two, 1, { "c", "d" }, 0 ) && !strcmp( called.p, "H" ) && strstr( out.p, "            node b: X;\n\n            group \"H\" {\n                node c2: X;\n                node d2: X;\n                c2 --> d2;\n            }\n        }\n" ), "into another, where its title is free:\n%s", out.p );
    is( copy_group( "        group \"T 2\" {\n            // About a.\n            @diagram(collapsed) node a: X (m) { k = 1; };   // a, as such\n            group \"In\" {\n                node b: X;\n            }\n\n            self.u --> a --> b --> e, b.y;\n            e --> a.v;   // back\n        }\n\n        node e: X;\n\n        b --> a.w, self.y;\n", 0, { "a", "b" }, -1 ),
        "        group \"T 2\" {\n            // About a.\n            @diagram(collapsed) node a: X (m) { k = 1; };   // a, as such\n            group \"In\" {\n                node b: X;\n            }\n\n            self.u --> a --> b --> e, b.y;\n            e --> a.v;   // back\n        }\n\n        group \"T 3\" {\n            // About a.\n            @diagram(collapsed) node a2: X (m) { k = 1; };   // a, as such\n            group \"In\" {\n                node b2: X;\n            }\n\n            a2 --> b2 --> b2.y;\n            b2 --> a2.w;\n        }\n\n        node e: X;\n\n        b --> a.w, self.y;\n", "with a group, comments, and wires to the outside in it" );
    CHECK( copy_group( "        group \"T\" { node a: X; node b: X; a --> b; b --> c; }\n        node c: X;\n", 0, { "a", "b" }, -1 ) && strstr( out.p, "group \"T 2\" { node a2: X; node b2: X; a2 --> b2; }" ), "on one line:\n%s", out.p );
    CHECK( !copy_group( two, 1, { "c" }, -1 ) && !copy_group( two, 1, { "c", "d" }, 1 ) && !copy_group( two, 2, { "e" }, -1 ), "not all of it, into itself, no such group" );
    CHECK( !copy( three, { "zz" }, -1 ) && !copy( three, {}, -1 ) && !copy( three, { "a" }, 0 ), "no such block, none, no such group" );

    // Every composite there is: any blocks into a group, and it is gone again.
    Doc *all = open_repo( "examples/washout/Classical.se" );
    unsigned seed = 7;
    auto rnd = [&]( unsigned n ) { seed = seed * 1103515245 + 12345; return ( seed >> 16 ) % n; };
    int tried = 0;
    for ( int i = 0; i < all->catalog.count; ++i )
    {
        if ( !all->catalog[i].composite ) continue;
        Arena b = {};
        Str text = {};
        CHECK( os_read_file( &b, all->catalog[i].path.p, &text ), "%s", all->catalog[i].path.p );
        Doc *d = doc_load( all->catalog[i].path.p, g_lib );
        for ( int k = 0; k < 40; ++k )
        {
            Array<Str> some = {};
            const unsigned one_in = 1 + rnd( 5 );
            for ( int j = 0; j < d->items.count; ++j ) if ( d->items[j].kind == ITEM_BLOCK && !rnd( one_in ) ) push( &b, &some, d->items[j].name );
            if ( !some.count ) continue;
            Str more = {}, less = {};
            CHECK( edit_group( &b, text, d->name, some, str( "zebra" ), &more ), "%s: %d blocks from %s on into a group", d->name.p, some.count, some[0].p );
            if ( !more.n ) continue;
            edit::Parsed q = edit::parse( edit::text_of( more ), edit::text_of( d->name ) );
            int g = 0;
            while ( q.node->structure.groups[g].label != "zebra" ) ++g;
            CHECK( edit_ungroup( &b, more, d->name, g, &less ), "%s: and out", d->name.p );
            const int to = (int)rnd( d->groups.count + 1 ) - 1;
            Array<Str> copies = {};
            CHECK( edit_copy( &b, text, d->name, some, to, {}, &copies, &less ) && copies.count == some.count, "%s: %d blocks from %s on copied into %d", d->name.p, some.count, some[0].p, to );
            const Array<Str> one = { some.v, 1 };
            CHECK( edit_regroup( &b, text, d->name, one, to, &less ), "%s: %s into %d", d->name.p, some[0].p, to );
            CHECK( edit_regroup( &b, more, d->name, one, -1, &less ), "%s: %s out of the new one", d->name.p, some[0].p );
            bool whole = false;         // all of the group they are to go into: refused, and rightly
            for ( int h = to; h >= 0; h = d->groups[h].parent )
            {
                int left = 0, in = 0;
                for ( int j = 0; j < d->items.count; ++j )
                {
                    if ( d->items[j].kind != ITEM_BLOCK || !in_group( d, j, h ) ) continue;
                    bool has = false;
                    for ( int s = 0; s < some.count; ++s ) has |= str_eq( some[s], d->items[j].name );
                    ++( has ? in : left );
                }
                whole |= in && !left;
            }
            CHECK( edit_regroup( &b, text, d->name, some, to, &less ) != ( whole && some.count > 1 ), "%s: %d blocks from %s on into %d", d->name.p, some.count, some[0].p, to );
            ++tried;
        }
        for ( int g = 0; g < d->groups.count; ++g )
        {
            Str more = {}, less = {};
            CHECK( edit_group_title( &b, text, d->name, g, str( "zebra" ), &more ) && edit_group_title( &b, more, d->name, g, d->groups[g].label, &less ) && str_eq( less, text ), "%s: %s renamed", d->name.p, d->groups[g].label.p );
            CHECK( edit_ungroup( &b, text, d->name, g, &less ), "%s: %s away", d->name.p, d->groups[g].label.p );
            Array<Str> in = {};
            for ( int j = 0; j < d->items.count; ++j ) if ( d->items[j].kind == ITEM_BLOCK && in_group( d, j, g ) ) push( &b, &in, d->items[j].name );
            for ( int to = -1; to < d->groups.count; ++to )
            {
                Array<Str> copies = {};
                Str label = {};
                CHECK( edit_copy_group( &b, text, d->name, g, in, to, {}, &copies, &label, &less ) == ( to < 0 || !follow::group_has( d, g, to ) ), "%s: %s copied into %d", d->name.p, d->groups[g].label.p, to );
            }
        }
        doc_free( d );
        arena_free( &b );
    }
    CHECK( tried > 100, "%d groups", tried );
    doc_free( all );
}

// Inputs, outputs and settings in the text.
static void test_member_edits()
{
    Arena a = {};
    Str out = {};
    Array<Str> packages = {};
    for ( const char *s : { "se.kin", "se.math", "tmp" } ) push( &a, &packages, str( s ) );
    auto is = [&]( bool done, const char *want, const char *when ) { CHECK( done && str_eq( out, str( want ) ), "%s: %s\n%s", when, done ? "got" : "refused", out.n ? out.p : "" ); };
    auto add = [&]( const char *text, ItemKind kind, const char *name, const char *type, const char *value = "", const char *far_end = "", Array<int> gone = {} ) { out = {}; return edit_member_add( &a, str( text ), str( "A" ), kind, str( name ), str( type ), str( value ), packages, str( far_end ), gone, &out ); };
    auto rename = [&]( const char *text, ItemKind kind, const char *from, const char *to ) { out = {}; return edit_member_rename( &a, str( text ), str( "A" ), kind, str( from ), str( to ), &out ); };
    auto remove = [&]( const char *text, ItemKind kind, const char *name ) { out = {}; return edit_member_remove( &a, str( text ), str( "A" ), kind, str( name ), &out ); };
    auto set = [&]( const char *text, ItemKind kind, const char *name, const char *type, const char *value )
    {
        out = {};
        const Str t = str( type ? type : "" ), v = str( value ? value : "" );
        return edit_member_set( &a, str( text ), str( "A" ), kind, str( name ), type ? &t : nullptr, value ? &v : nullptr, packages, &out );
    };

    const char *none = "package tmp;\n\nnode A {\n    structure {\n    }\n}\n";
    is( add( none, ITEM_INPUT, "u", "m/s" ), "package tmp;\n\nnode A {\n    inputs {\n        u: double(m/s);\n    }\n\n    structure {\n    }\n}\n", "the first" );
    const char *one = "package tmp;\n\nnode A {\n    inputs {\n        u: double(m/s);\n    }\n\n    structure {\n    }\n}\n";
    is( add( one, ITEM_OUTPUT, "y", "bool" ), "package tmp;\n\nnode A {\n    inputs {\n        u: double(m/s);\n    }\n\n    outputs {\n        y: bool;\n    }\n\n    structure {\n    }\n}\n", "below the inputs" );
    is( add( one, ITEM_SETTING, "k", "-", "2.5" ), "package tmp;\n\nnode A {\n    settings {\n        k: double(-) = 2.5;\n    }\n\n    inputs {\n        u: double(m/s);\n    }\n\n    structure {\n    }\n}\n", "above them" );
    is( add( one, ITEM_INPUT, "v", "math.Vec3(m)" ), "package tmp;\n\nuse se.math;\n\nnode A {\n    inputs {\n        u: double(m/s);\n        v: math.Vec3(m);\n    }\n\n    structure {\n    }\n}\n", "a type from a package not used yet" );
    is( add( "package tmp;\nuse se.math;\nnode A {\n    inputs  {\n        ain:  math.Vec3(m);   // one --\n                              //   and more\n    }\n    structure {\n        self --> x;\n    }\n}\n", ITEM_INPUT, "q", "se.math.Vec3(m)" ),
        "package tmp;\nuse se.math;\nnode A {\n    inputs  {\n        ain:  math.Vec3(m);   // one --\n                              //   and more\n        q:    math.Vec3(m);\n    }\n    structure {\n        self.ain --> x;\n    }\n}\n", "lined up, below its comment, and a bare self says which" );
    is( add( "package tmp;\nnode A { inputs { u: double(m); } structure { node x: X; } }\n", ITEM_INPUT, "v", "s", "", "x.a" ), "package tmp;\nnode A { inputs { u: double(m); v: double(s); } structure { node x: X; self.v --> x.a; } }\n", "on one line, with its wire" );
    is( add( "package tmp;\nnode A { structure { node x: X; } }\n", ITEM_OUTPUT, "y", "tmp.T", "", "x" ), "package tmp;\nnode A { outputs { y: T; } structure { node x: X; x --> self.y; } }\n", "an output, of the file's own package" );
    {
        Array<int> gone = {};
        push( &a, &gone, 0 );
        is( add( "package tmp;\nnode A {\n    inputs { u: double(m); }\n    structure {\n        node x: X;\n\n        self.u --> x.a;\n    }\n}\n", ITEM_SETTING, "k", "m", "", "x.a", gone ),
            "package tmp;\nnode A {\n    settings {\n        k: double(m);\n    }\n\n    inputs { u: double(m); }\n    structure {\n        node x: X;\n\n        param.k --> x.a;\n    }\n}\n", "in place of another wire" );
    }
    for ( const char *bad : { "", "m; y: double(m)", "m) ; //", "{", "m = 3", "\"m\"" } ) CHECK( !add( one, ITEM_INPUT, "v", bad ), "the type %s", bad );
    for ( const char *bad : { "", "u", "9a", "a b", "structure", "param" } ) CHECK( !add( one, ITEM_INPUT, bad, "m" ), "the name %s", bad );
    CHECK( !add( one, ITEM_SETTING, "k", "m", "1; j: double(m) = 2" ), "one at a time" );

    const char *all = "package tmp;\nnode A {\n    settings {\n        g: double(m) = 9.8;   // pull, param.g\n        half: double(m) = param.g / 2;\n    }\n    inputs { u: double(m); }\n    outputs {\n        y: double(m);\n    }\n    structure {\n        node x: X { k = 2 * param.g; };\n        self.u --> x --> self.y;\n        param.g --> x.b;\n    }\n}\n";
    is( rename( all, ITEM_SETTING, "g", "grav" ), "package tmp;\nnode A {\n    settings {\n        grav: double(m) = 9.8;   // pull, param.g\n        half: double(m) = param.grav / 2;\n    }\n    inputs { u: double(m); }\n    outputs {\n        y: double(m);\n    }\n    structure {\n        node x: X { k = 2 * param.grav; };\n        self.u --> x --> self.y;\n        param.grav --> x.b;\n    }\n}\n", "a setting, wherever it is used" );
    CHECK( rename( all, ITEM_INPUT, "u", "speed" ) && strstr( out.p, "inputs { speed: double(m); }" ) && strstr( out.p, "self.speed --> x --> self.y;" ), "an input:\n%s", out.p );
    CHECK( rename( all, ITEM_OUTPUT, "y", "pos" ) && strstr( out.p, "self.u --> x --> self.pos;" ), "an output:\n%s", out.p );
    CHECK( !rename( all, ITEM_SETTING, "g", "half" ) && !rename( all, ITEM_SETTING, "g", "in" ) && !rename( all, ITEM_INPUT, "g", "h" ), "not these" );

    CHECK( !remove( all, ITEM_SETTING, "g" ), "a block is set from it" );
    is( remove( all, ITEM_SETTING, "half" ), "package tmp;\nnode A {\n    settings {\n        g: double(m) = 9.8;   // pull, param.g\n    }\n    inputs { u: double(m); }\n    outputs {\n        y: double(m);\n    }\n    structure {\n        node x: X { k = 2 * param.g; };\n        self.u --> x --> self.y;\n        param.g --> x.b;\n    }\n}\n", "one that nothing uses" );
    is( remove( all, ITEM_OUTPUT, "y" ), "package tmp;\nnode A {\n    settings {\n        g: double(m) = 9.8;   // pull, param.g\n        half: double(m) = param.g / 2;\n    }\n    inputs { u: double(m); }\n    structure {\n        node x: X { k = 2 * param.g; };\n        self.u --> x;\n        param.g --> x.b;\n    }\n}\n", "the last output, with its wire and the section" );
    CHECK( remove( all, ITEM_INPUT, "u" ) && !strstr( out.p, "inputs" ) && strstr( out.p, "        x --> self.y;" ), "the head of a chain:\n%s", out.p );

    CHECK( set( all, ITEM_SETTING, "g", "m/s^2", nullptr ) && strstr( out.p, "g: double(m/s^2) = 9.8;   // pull" ), "a unit:\n%s", out.p );
    CHECK( set( all, ITEM_SETTING, "g", nullptr, "1.5" ) && strstr( out.p, "g: double(m) = 1.5;   // pull" ), "a default:\n%s", out.p );
    CHECK( set( all, ITEM_SETTING, "g", nullptr, "" ) && strstr( out.p, "g: double(m);   // pull" ), "none:\n%s", out.p );
    CHECK( set( out.p, ITEM_SETTING, "g", nullptr, "{ 0, 1 }" ) && strstr( out.p, "g: double(m) = { 0, 1 };   // pull" ), "and one again:\n%s", out.p );
    CHECK( set( all, ITEM_INPUT, "u", "math.Vec3(m)", nullptr ) && strstr( out.p, "use se.math;" ) && strstr( out.p, "inputs { u: math.Vec3(m); }" ), "a type:\n%s", out.p );
    CHECK( !set( all, ITEM_INPUT, "u", nullptr, "1" ) && !set( all, ITEM_INPUT, "u", "", nullptr ) && !set( all, ITEM_SETTING, "g", nullptr, "1; x: double(m)" ), "not these" );
    arena_free( &a );
}
// What a block's settings are given, in the text.
// The declaration of a leaf, and the methods that go with it.
static void test_leaf_edits()
{
    Arena a = {};
    Str out = {};
    Array<Str> packages = {};
    push( &a, &packages, str( "se.math" ) );
    std::string now;
    auto is = [&]( bool done, const char *want, const char *when ) { CHECK( done && str_eq( out, str( want ) ), "%s: %s\n%s", when, done ? "got" : "refused", out.n ? out.p : "" ); if ( done ) now = out.p; };
    auto has = [&]( bool done, const char *line, const char *when ) { CHECK( done && strstr( out.p, line ), "%s: %s, no \"%s\" in\n%s", when, done ? "got" : "refused", line, out.n ? out.p : "" ); if ( done ) now = out.p; };
    auto add = [&]( ItemKind kind, const char *name, const char *type, const char *value = "", const char *state = "" ) { out = {}; return edit_member_add( &a, str( now.c_str() ), str( "A" ), kind, str( name ), str( type ), str( value ), packages, {}, {}, &out, str( state ) ); };
    auto rename = [&]( ItemKind kind, const char *from, const char *to ) { out = {}; return edit_member_rename( &a, str( now.c_str() ), str( "A" ), kind, str( from ), str( to ), &out ); };
    auto remove = [&]( ItemKind kind, const char *name ) { out = {}; return edit_member_remove( &a, str( now.c_str() ), str( "A" ), kind, str( name ), &out ); };
    auto turn = [&]( const char *name, const char *kind ) { out = {}; return edit_state_kind( &a, str( now.c_str() ), str( "A" ), str( name ), str( kind ), &out ); };
    auto set = [&]( ItemKind kind, const char *name, const char *type, const char *value )
    {
        out = {};
        const Str t = str( type ? type : "" ), v = str( value ? value : "" );
        return edit_member_set( &a, str( now.c_str() ), str( "A" ), kind, str( name ), type ? &t : nullptr, value ? &v : nullptr, packages, &out );
    };

    now = "package tmp;\n\nnode A {\n}\n";
    is( add( ITEM_INPUT, "u", "m/s" ), "package tmp;\n\nnode A {\n    inputs {\n        u: double(m/s);\n    }\n}\n", "an input" );
    is( add( ITEM_OUTPUT, "y", "m" ), "package tmp;\n\nnode A {\n    inputs {\n        u: double(m/s);\n    }\n\n    outputs {\n        y: double(m);\n    }\n\n    output(u) {\n    }\n}\n", "an output, and its method" );
    is( add( ITEM_STATE, "x", "m", "0", "continuous" ),
        "package tmp;\n\nnode A {\n    inputs {\n        u: double(m/s);\n    }\n\n    outputs {\n        y: double(m);\n    }\n\n    states {\n        continuous x: double(m) = 0;\n    }\n\n    output() {\n    }\n\n    derivative(u) {\n    }\n}\n", "a state, which the output then comes from" );
    has( add( ITEM_STATE, "n", "int", "", "discrete" ), "    next(u) {\n    }\n}\n", "a discrete one" );
    has( true, "        continuous x: double(m) = 0;\n        discrete n:   int(-);\n", "with nothing to start at" );
    has( add( ITEM_INPUT, "v", "-" ), "    derivative(u, v) {\n    }\n\n    next(u, v) {\n    }\n", "a second input" );
    has( turn( "n", "finite" ), "        finite n:     int(-);\n", "another kind, still in its column" );
    has( turn( "n", "discrete" ), "        discrete n:   int(-);\n", "and back" );
    has( turn( "n", "finite" ), "        finite n:     int(-);\n", "and again" );
    has( set( ITEM_STATE, "n", nullptr, "2" ), "finite n:     int(-) = 2;", "what it starts at" );
    has( set( ITEM_STATE, "x", "ft", nullptr ), "continuous x: double(ft) = 0;", "its unit" );
    has( add( ITEM_SETTING, "k", "-", "1" ), "node A {\n    settings {\n        k: double(-) = 1;\n    }\n\n    inputs {", "a setting goes on top" );
    has( remove( ITEM_STATE, "n" ), "    derivative(u, v) {\n    }\n}\n", "the last discrete one takes next() along" );
    CHECK( !strstr( out.p, "next(" ), "gone:\n%s", out.p );
    CHECK( !add( ITEM_STATE, "x", "m", "", "continuous" ) && !add( ITEM_STATE, "s", "m" ) && !add( ITEM_INPUT, "w", "m", "", "discrete" ), "what is refused" );
    has( add( ITEM_STATE, "y", "m", "", "continuous" ), "continuous y: double(m);", "it may be called like an output" );
    has( rename( ITEM_STATE, "y", "pos" ), "continuous pos: double(m);", "and only it is renamed" );
    has( true, "        y: double(m);\n", "the output is as it was" );

    // Once there is code, only names change in it.
    now = "package tmp;\nnode A {\n    settings { k: double(1/s) = 1; j: double(-) = 1; }\n    inputs { u: double(m); }\n    outputs { y: double(m); z: double(m); }\n    states { continuous x: double(m); }\n"
          "    output y (u) { out.y = state.x + in.u; }   // both\n    output default() { char c = '\"'; out.z = state.x; }\n    derivative(u) {\n        // in.u, not this one\n        der.x = param.k * ( in.u - state.x );\n    }\n    tests {\n        set \"c\", in.u = out.y { 1, 1, \"same\"; }\n    }\n}\n";
    has( rename( ITEM_INPUT, "u", "ref" ), "output y (ref) { out.y = state.x + in.ref; }", "an input" );
    has( true, "        // in.u, not this one\n        der.x = param.k * ( in.ref - state.x );\n", "its uses, and no comment" );
    has( true, "in.ref = out.y {", "and in the tests" );
    has( rename( ITEM_STATE, "x", "pos" ), "der.pos = param.k * ( in.ref - state.pos );", "a state" );
    has( true, "char c = '\"'; out.z = state.pos;", "past a quote that is a character" );
    has( rename( ITEM_OUTPUT, "y", "out1" ), "output out1 (ref) { out.out1 = state.pos + in.ref; }", "an output" );
    has( rename( ITEM_SETTING, "k", "rate" ), "der.pos = param.rate *", "a setting" );
    for ( const char *used : { "rate", "ref", "pos", "out1", "z" } )
        for ( ItemKind k : { ITEM_SETTING, ITEM_INPUT, ITEM_STATE, ITEM_OUTPUT } ) CHECK( !remove( k, used ), "%s is used", used );
    CHECK( edit::used_in( now, "A", ITEM_STATE, "pos" ) == "output out1()" && edit::used_in( now, "A", ITEM_SETTING, "rate" ) == "derivative()" && edit::used_in( now, "A", ITEM_SETTING, "j" ).empty(), "and where: %s", edit::used_in( now, "A", ITEM_STATE, "pos" ).c_str() );
    has( remove( ITEM_SETTING, "j" ), "settings { rate: double(1/s) = 1; }", "one that is not" );
    has( add( ITEM_INPUT, "w", "m" ), "derivative(ref) {\n", "a method with code reads what it says" );
    has( add( ITEM_OUTPUT, "q", "m" ), "output default() {", "`default` has the new output already" );
    CHECK( !strstr( out.p, "output q" ), "so there is no other:\n%s", out.p );
    has( add( ITEM_STATE, "gear", "int", "1", "finite" ), "    next(ref, w) {\n    }\n\n    tests {", "a method goes in front of the tests" );
    has( remove( ITEM_STATE, "gear" ), "    }\n\n    tests {", "and out again" );
    CHECK( !strstr( out.p, "next(" ), "whole:\n%s", out.p );
    now = "package tmp;\nnode A { outputs { y: double(m); z: double(m); } output y, z () { } }\n";
    has( add( ITEM_OUTPUT, "q", "m" ), "output q ()", "no default: one of its own" );
    now = "package tmp;\nnode A { outputs { y: double(m); z: double(m); } output y, z () { } }\n";
    has( remove( ITEM_OUTPUT, "z" ), "output y () { }", "no longer named" );
}

// Every leaf there is needs no method that it has not got, and each of its names can be changed and
// changed back, which leaves the text as it was.
static void test_every_leaf()
{
    namespace fs = std::filesystem;
    int leaves = 0, names = 0;
    for ( const std::string& root : { std::string( g_lib ), std::string( g_repo ) + "/examples" } )
        for ( const fs::directory_entry& f : fs::recursive_directory_iterator( root ) )
        {
            if ( f.path().extension() != ".se" ) continue;
            Arena a = {};
            Str text = {}, out = {}, back = {};
            const std::string name = f.path().stem().string(), path = f.path().string();
            if ( !os_read_file( &a, path.c_str(), &text ) ) continue;
            const edit::Parsed p = edit::parse( text.p, name );
            if ( p.node && edit::is_leaf( *p.node ) )
            {
                ++leaves;
                for ( bool lists : { false, true } )
                {
                    std::string t = text.p;
                    CHECK( edit::with_methods( &t, name, lists ) && t == text.p, "%s: its methods are as they should be\n%s", path.c_str(), t.c_str() );
                }
                for ( ItemKind kind : { ITEM_SETTING, ITEM_INPUT, ITEM_OUTPUT, ITEM_STATE } )
                    for ( const edit::Member& m : edit::members( *p.node, kind ) )
                    {
                        ++names;
                        const bool done = edit_member_rename( &a, text, str( name.c_str() ), kind, str( m.name.c_str() ), str( "zq_other" ), &out );
                        CHECK( done && !str_eq( out, text ) && edit_member_rename( &a, out, str( name.c_str() ), kind, str( "zq_other" ), str( m.name.c_str() ), &back ) && str_eq( back, text ), "%s: %s there and back", path.c_str(), m.name.c_str() );
                        // The parser knows the C++ only as text. Nothing in it may go by the old name still.
                        for ( const char *word : { "param", "in", "out", "state", "der", "next" } )
                            if ( done && ( *word == 'p' ? kind == ITEM_SETTING : *word == 'i' ? kind == ITEM_INPUT : *word == 'o' ? kind == ITEM_OUTPUT : kind == ITEM_STATE ) )
                                CHECK( edit::uses_of( out.p, 0, out.n, word, m.name ).empty(), "%s: %s.%s is left", path.c_str(), word, m.name.c_str() );
                    }
            }
            arena_reset( &a );
        }
    CHECK( leaves > 40, "only %d leaves found", leaves );
    printf( "%d leaves, %d names changed and back\n", leaves, names );
}

static void test_give_edits()
{
    Arena a = {};
    Str out = {};
    auto give = [&]( const char *text, const char *setting, const char *value ) { out = {}; return edit_give( &a, str( text ), str( "A" ), str( "x" ), str( setting ), str( value ), &out ); };
    auto is = [&]( const char *text, const char *setting, const char *value, const char *want, const char *when )
    {
        const bool done = give( text, setting, value );
        CHECK( done && str_eq( out, str( want ) ), "%s: %s\n%s", when, done ? "got" : "refused", out.n ? out.p : "" );
    };
    #define IN_A( s ) "package tmp;\nnode A {\n    structure {\n" s "    }\n}\n"
    is( IN_A( "        node x: X (m);   // it\n" ), "k", "param.g", IN_A( "        node x: X (m) { k = param.g; };   // it\n" ), "the first" );
    is( IN_A( "        node x: X;\n" ), "k", "2.5", IN_A( "        node x: X { k = 2.5; };\n" ), "no units" );
    is( IN_A( "        node x: X { k = 1; };\n" ), "j", "param.g.z", IN_A( "        node x: X { k = 1; j = param.g.z; };\n" ), "on the same line" );
    is( IN_A( "        node x: X { k = 1; };\n" ), "k", "param.g", IN_A( "        node x: X { k = param.g; };\n" ), "in place of one" );
    is( IN_A( "        node x: X {\n            gain  = 1;   // one\n        };\n" ), "k", "2", IN_A( "        node x: X {\n            gain  = 1;   // one\n            k     = 2;\n        };\n" ), "on a line of its own" );
    is( IN_A( "        node x: X { k = 1; j = 2; };\n" ), "j", "", IN_A( "        node x: X { k = 1; };\n" ), "one less" );
    is( IN_A( "        node x: X (m) { k = 2 * param.g; };\n" ), "k", "", IN_A( "        node x: X (m);\n" ), "the last one" );
    is( IN_A( "        node x: X {\n            k = 1;\n        };\n        node y: X { k = 3; };\n" ), "k", "", IN_A( "        node x: X;\n        node y: X { k = 3; };\n" ), "the last one, on lines" );
    is( IN_A( "        node x: X { k = 1; };\n" ), "k", "{ 0, 0, 1 }", IN_A( "        node x: X { k = { 0, 0, 1 }; };\n" ), "braces in it" );
    CHECK( give( IN_A( "        node x: X {\n            // Why it is one.\n            k = 1;\n        };\n" ), "k", "" ) && strstr( out.p, "// Why it is one." ), "a comment stays:\n%s", out.p );
    for ( const char *bad : { "1; j = 2", "}", "1 // so", "" } ) CHECK( !give( IN_A( "        node x: X;\n" ), "k", bad ), "the value %s", bad );
    #undef IN_A
    arena_free( &a );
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
    read_only( path, true );
    file_change( f, EDIT_MOVE, str( "five" ) );
    CHECK( file_save( f ) == SAVE_FAILED && file_dirty( f ), "a read-only file" );
    read_only( path, false );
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
static void test_blocks();
static void test_groups();
static void test_drops();
static void test_new();
static void test_roots();
static void test_freeze();
static void test_leaf();
static void test_leaf_in_place();
static void test_edge();
static void test_project();
static void test_slots();
static void test_values();
static void test_puts();
static void test_toolbar();
static void picture( const char *name );
// What every test with the mouse needs.
static void open_window()
{
    if ( g_os.fake_input ) return;
    g_os.fake_input = true;
    g_os.fake_mouse = { -10, -10 };
    g_app.vsync = false;
    CHECK( os_window_open( "test", 1500, 900, false, app_frame ) && r_init( os_window_handle() ), "window" );
    theme_load( "dark", true );
}
static void test_program()
{
    App *a = &g_app;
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
// Blocks by hand: from the list, by name, renamed, given units by a wire or in Details, deleted.
// From nothing to a file.
// The composite's own inputs, outputs and settings, by hand: from nothing, from a block, to a block.
static void test_edge()
{
    App *a = &g_app;
    char path[1200];
    auto type = [&]( const char *s ) { for ( ; *s; ++s ) { add_event( EV_TEXT )->text = (u32)*s; app_frame(); } };
    auto enter = [&]() { press_key( KEY_ENTER ); wait_doc(); };
    auto undo = [&]() { press_with( MOD_CTRL, 'Z' ); wait_doc(); };
    auto head = [&]( ItemKind kind ) { return middle( edge_heading( a->doc, kind ).plus ); };
    auto holds = [&]( const char *line, const char *when ) { CHECK( strstr( a->file->text.p, line ), "%s: no \"%s\" in\n%s", when, line, a->file->text.p ); };
    auto kind_of = [&]( const char *name ) { const int i = item( a->doc, name ); return i < 0 ? -1 : (int)a->doc->items[i].kind; };

    // From nothing: the box by the +, with a name, a type and a default.
    snprintf( path, sizeof path, "%s/proj/pkg/Part.se", g_tmp );
    doc_open( path, false );
    wait_doc();
    press_with( MOD_CTRL, 'N' );
    wait_doc();
    for ( ItemKind k : { ITEM_SETTING, ITEM_INPUT, ITEM_OUTPUT } ) CHECK( rect_has( g_canvas.view, head( k ) ), "each + is in sight" );
    move( head( ITEM_INPUT ) );
    CHECK( g_canvas.hot_end.item == NEW_INPUT, "under the mouse" );
    picture( "edge-empty" );
    click( head( ITEM_INPUT ) );
    CHECK( a->adding && g_ui.focus == ui_key( "member name" ), "a box to type in" );
    type( "speed" );
    press_key( KEY_TAB );
    type( "m/" );
    enter();
    CHECK( a->adding && a->add_bad, "m/ is no unit" );
    picture( "edge-bad" );
    type( "s" );
    picture( "edge-typed" );
    enter();
    CHECK( !a->adding && kind_of( "speed" ) == ITEM_INPUT && g_canvas.sel_item == item( a->doc, "speed" ) && !a->doc->errors, "added: %s\n%s", a->doc->log.p, a->file->text.p );
    holds( "    inputs {\n        speed: double(m/s);\n    }\n\n    structure {", "an input" );
    click( head( ITEM_SETTING ) );
    type( "speed" );
    enter();
    CHECK( a->adding && name_in_use( "speed", ITEM_SETTING ), "names are of one kind" );
    press_with( MOD_CTRL, 'A' );
    type( "gain" );
    enter();
    CHECK( g_ui.focus == ui_key( "member type" ), "Enter goes to what is missing" );
    type( "nonsense" );
    enter();
    CHECK( a->adding && a->add_bad, "no such type" );
    press_with( MOD_CTRL, 'A' );
    type( "math.Vec3(-)" );
    press_key( KEY_TAB );
    type( "{ 1, 1, 1 }" );
    enter();
    CHECK( !a->adding && kind_of( "gain" ) == ITEM_SETTING && !a->doc->errors, "a setting: %s\n%s", a->doc->log.p, a->file->text.p );
    holds( "gain: math.Vec3(-) = { 1, 1, 1 };", "a setting" );
    holds( "use se.math;", "a setting" );
    click( head( ITEM_OUTPUT ) );
    type( "never" );
    press_key( KEY_ESC );
    CHECK( !a->adding && kind_of( "never" ) < 0, "Esc drops it" );
    click( head( ITEM_OUTPUT ) );
    click( rect_mid( g_canvas.view ) + V2{ 0, 150 } );
    CHECK( !a->adding, "and so does a click elsewhere" );
    picture( "edge-two" );
    undo();
    undo();
    CHECK( !a->doc->items.count, "undone" );

    // From blocks and to them.
    snprintf( path, sizeof path, "%s/Edge.se", g_tmp );
    write_text( path,
        "package tmp;\n\n"
        "use se.math;\nuse se.sig.ct;\n\n"
        "node Edge {\n"
        "    structure {\n"
        "        node sum: math.Sum (m);\n"
        "        node open: math.Sum;\n"
        "        node turn: math.Vec3GetXY (m/s^2);\n"
        "\n"
        "        sum --> open.a;\n"
        "    }\n\n"
        "    layout {\n"
        "        sum  at  0,  0;\n"
        "        open at 14,  0;\n"
        "        turn at  0, 10;\n"
        "    }\n"
        "}\n" );
    doc_open( path, false );
    wait_doc();
    press_key( 'F' );
    settle();
    const Str original = a->file->text;
    const char *in = "a";
    // A block's input to the left edge.
    V2 from = port_at( "sum", in, false );
    drag_to( from, { to_screen( { a->doc->frame.x0 - 1.5f, 0 } ).x, from.y } );
    CHECK( g_canvas.wire_drop.item == NEW_INPUT && strstr( hand_words( a->doc ).where.p, "makes a new input of Edge" ), "in the hand: %s", hand_words( a->doc ).where.p );
    picture( "edge-pull" );
    let_go();
    CHECK( kind_of( in ) == ITEM_INPUT && a->naming && a->name_kind == ITEM_INPUT, "made, and its name is next:\n%s", a->file->text.p );
    holds( "    inputs {\n        a: double(m);\n    }\n", "pulled" );
    holds( "self.a --> sum.a;", "pulled" );
    picture( "edge-named" );
    press_with( MOD_CTRL, 'A' );
    type( "sum" );
    CHECK( name_taken(), "a block's name" );
    press_with( MOD_CTRL, 'A' );
    type( "pos" );
    enter();
    holds( "self.pos --> sum.a;", "named" );
    CHECK( g_canvas.sel_item == item( a->doc, "pos" ) && a->file->undo.count == 2, "and still selected" );
    // The other way, from the + to an input, which is the way the signal goes.
    drag_to( head( ITEM_INPUT ), port_at( "turn", a->doc->items[item( a->doc, "turn" )].in[0].name.p, false ) );
    CHECK( g_canvas.wire_end.item == NEW_INPUT && g_canvas.wire_drop.item == item( a->doc, "turn" ), "to a block" );
    picture( "edge-push" );
    let_go();
    CHECK( a->naming, "named next" );
    press_key( KEY_ESC );
    holds( " math.Vec3(m/s^2);\n    }", "a type with a unit" );
    CHECK( !a->doc->errors, "%s", a->doc->log.p );
    // A setting, in place of the wire that is there.
    drag_to( head( ITEM_SETTING ), port_at( "sum", in, false ) );
    let_go();
    press_key( KEY_ESC );
    holds( "param.a --> sum.a;", "a setting" );
    CHECK( !strstr( a->file->text.p, "self.pos -->" ), "one wire to an input:\n%s", a->file->text.p );
    // Let go anywhere else, nothing.
    const Str before = a->file->text;
    drag_to( head( ITEM_INPUT ), to_screen( { 8, 7 } ) );
    let_go();
    CHECK( str_eq( a->file->text, before ) && !a->adding, "a miss" );
    // An output, and one whose units are not settled: it asks.
    from = port_at( "turn", a->doc->items[item( a->doc, "turn" )].out[0].name.p, true );
    drag_to( from, { to_screen( { a->doc->frame.x1 + 1.5f, 0 } ).x, from.y } );
    CHECK( g_canvas.wire_drop.item == NEW_OUTPUT, "an output" );
    let_go();
    press_key( KEY_ESC );
    holds( "    outputs {\n", "an output" );
    holds( "turn --> self.", "an output" );
    CHECK( !a->doc->errors, "%s", a->doc->log.p );
    undo();
    const char *two = "package tmp;\n\nuse se.math;\n\nnode Edge {\n    structure {\n        node open: math.Sum;\n    }\n}\n";
    write_text( path, two );
    file_check( a->file, true );
    if ( a->file->conflict ) file_settle( a->file, false );
    doc_request( a->path );
    wait_doc();
    press_key( 'F' );
    settle();
    from = port_at( "open", in, false );
    drag_to( from, { to_screen( { a->doc->frame.x0 - 1.5f, 0 } ).x, from.y } );
    let_go();
    CHECK( a->adding && g_ui.focus == ui_key( "member type" ) && !strcmp( a->fresh.name, in ), "asks for the type" );
    app_frame();
    picture( "edge-ask" );
    type( "rad" );
    enter();
    holds( "node open: math.Sum (rad);", "which settles the block" );
    holds( "self.a --> open.a;", "and wires it" );

    // In Details: another unit, a default, another name, and out.
    click( to_screen( middle( item_rect( a->doc->items[item( a->doc, "a" )] ) ) ) );
    CHECK( a->doc->items[g_canvas.sel_item].kind == ITEM_INPUT, "selected" );
    picture( "edge-details" );
    click( box_at( ui_key( "type" ) ) );
    press_with( MOD_CTRL, 'A' );
    type( "rubbish" );
    enter();
    CHECK( g_type.bad, "not a type" );
    click( box_at( ui_key( "type" ) ) );
    press_with( MOD_CTRL, 'A' );
    type( "m" );
    enter();
    holds( "a: double(m);", "another unit" );
    int bad = 0;
    for ( int w = 0; w < a->doc->wires.count; ++w ) bad += a->doc->wires[w].bad_units;
    CHECK( bad == 1, "which its wire shows" );
    press_key( KEY_ESC );
    click( to_screen( middle( item_rect( a->doc->items[item( a->doc, "a" )] ) ) ) );
    press_key( KEY_F2 );
    type( "angle" );
    enter();
    holds( "self.angle --> open.a;", "renamed" );
    press_key( KEY_DELETE );
    wait_doc();
    CHECK( kind_of( "angle" ) < 0 && !strstr( a->file->text.p, "inputs" ) && !strstr( a->file->text.p, "-->" ), "deleted:\n%s", a->file->text.p );
    click( head( ITEM_SETTING ) );
    type( "g" );
    press_key( KEY_TAB );
    type( "m/s^2" );
    enter();
    holds( "g: double(m/s^2);", "a setting with no default" );
    settle();
    picture( "edge-setting" );
    click( box_at( ui_key( "value" ) ) );
    type( "9.8" );
    enter();
    holds( "g: double(m/s^2) = 9.8;", "a default" );
    while ( a->file->undo.count ) undo();
    CHECK( str_eq( a->file->text, original ), "all the way back:\n%s", a->file->text.p );
}
// A block's settings: on it, wired to the composite's, taken off, and moved.
static void test_slots()
{
    App *a = &g_app;
    char path[1200];
    auto holds = [&]( const char *line, const char *when ) { CHECK( strstr( a->file->text.p, line ), "%s: no \"%s\" in\n%s", when, line, a->file->text.p ); };
    auto slot_of = [&]( const char *block, const char *name )
    {
        const int i = item( a->doc, block );
        for ( int s = 0; i >= 0 && s < a->doc->items[i].slots.count; ++s ) if ( !strcmp( a->doc->items[i].slots[s].name.p, name ) ) return End{ i, -1 - s, false };
        CHECK( false, "no %s.%s", block, name );
        return End{ 0, 0, false };
    };
    auto slot = [&]( const char *block, const char *name ) { return to_screen( end_at( a->doc, slot_of( block, name ) ) ); };
    auto edge = [&]( const char *name ) { return to_screen( end_at( a->doc, { item( a->doc, name ), 0, true } ) ); };
    snprintf( path, sizeof path, "%s/Slots.se", g_tmp );
    write_text( path,
        "package tmp;\n\nuse se.sig.src;\nuse se.math;\nuse se.sig.ct;\n\n"
        "node Slots {\n"
        "    settings {\n"
        "        amp: double(m) = 2.0;\n"
        "        wn:  double(rad/s) = 3.0;\n"
        "    }\n\n"
        "    structure {\n"
        "        node noise: src.WhiteNoise;\n"
        "        node sum: math.Sum (m);\n"
        "        node low: ct.SecondOrderLowpass (m);\n"
        "    }\n\n"
        "    layout {\n"
        "        noise at  0,  0;\n"
        "        sum   at 14,  0;\n"
        "        low   at 14, 10;\n"
        "    }\n"
        "}\n" );
    doc_open( path, false );
    wait_doc();
    press_key( 'F' );
    settle();
    const Str original = a->file->text;
    const Item& noise = a->doc->items[item( a->doc, "noise" )];
    CHECK( noise.slots.count == 5 && noise.units_due && !noise.slots[0].given, "each has a row" );
    CHECK( a->doc->items[item( a->doc, "low" )].slots.count == a->doc->items[item( a->doc, "low" )].settings.count, "each has a row" );
    picture( "slots" );
    // From the edge to the block, which gets its units by it.
    drag_to( edge( "amp" ), slot( "noise", "sigma" ) );
    CHECK( same_end( g_canvas.wire_drop, slot_of( "noise", "sigma" ) ) && !strcmp( hand_words( a->doc ).where.p, "to noise.sigma" ), "in the hand: %s", hand_words( a->doc ).where.p );
    picture( "slots-drag" );
    let_go();
    holds( "node noise: src.WhiteNoise (m) { sigma = param.amp; };", "wired, and its units settled" );
    CHECK( !a->doc->errors && a->doc->wires.count == 1 && a->doc->wires[0].sets && !a->doc->wires[0].bad_units, "%s", a->doc->log.p );
    CHECK( port_of( a->doc, slot_of( "noise", "sigma" ) ).given && a->file->undo.count == 1, "one step" );
    // Only a setting can set one.
    const Str before = a->file->text;
    drag_to( port_at( "sum", "y", true ), slot( "low", "wn" ) );
    CHECK( !is_end( g_canvas.wire_drop ) && strstr( hand_words( a->doc ).where.p, "only a setting" ), "said: %s", hand_words( a->doc ).where.p );
    let_go();
    CHECK( str_eq( a->file->text, before ), "nothing done" );
    // One that does not fit is drawn red, as any wire.
    drag_to( edge( "amp" ), slot( "low", "wn" ) );
    CHECK( hand_words( a->doc ).bad, "m into rad/s" );
    let_go();
    CHECK( a->doc->wires.count == 2 && a->doc->wires[1].bad_units, "red" );
    press_with( MOD_CTRL, 'Z' );
    wait_doc();
    // Taken off one setting, and put on another.
    drag_to( slot( "noise", "sigma" ), slot( "noise", "mean" ) );
    let_go();
    holds( "{ mean = param.amp; };", "moved" );
    // On to an input, where it is a wire of the text, and back.
    drag_to( slot( "noise", "mean" ), port_at( "sum", "a", false ) );
    let_go();
    holds( "param.amp --> sum.a;", "to an input" );
    holds( "WhiteNoise (m);", "to an input" );
    drag_to( port_at( "sum", "a", false ), slot( "noise", "mean" ) );
    let_go();
    holds( "{ mean = param.amp; };", "and back" );
    CHECK( !strstr( a->file->text.p, "-->" ), "one wire only" );
    // Deleted.
    canvas_select( -1, 0 );
    press_key( KEY_DELETE );
    wait_doc();
    CHECK( strstr( a->file->text.p, "WhiteNoise (m);" ) && !a->doc->wires.count, "deleted:\n%s", a->file->text.p );
    // A new setting, by dragging from the block to the edge and from the + to the block.
    V2 from = slot( "noise", "seed" );
    drag_to( from, { to_screen( { a->doc->frame.x0 - 1.5f, 0 } ).x, from.y } );
    CHECK( g_canvas.wire_drop.item == NEW_SETTING, "a new setting" );
    let_go();
    press_key( KEY_ESC );
    holds( "seed: int(-)", "pulled" );
    holds( "= 12345;", "with the value it had" );
    holds( "{ seed = param.seed; };", "pulled" );
    CHECK( !a->doc->errors, "%s", a->doc->log.p );
    drag_to( middle( edge_heading( a->doc, ITEM_SETTING ).plus ), slot( "noise", "psd" ) );
    let_go();
    press_key( KEY_ESC );
    holds( "psd = param.psd; };", "from the +" );
    CHECK( !a->doc->errors, "%s", a->doc->log.p );
    picture( "slots-done" );
    while ( a->file->undo.count ) { press_with( MOD_CTRL, 'Z' ); wait_doc(); }
    CHECK( str_eq( a->file->text, original ), "all the way back:\n%s", a->file->text.p );
}
// Values typed on the block.
// The toolbar: its words go when there is no room for them, and its menus.
static void test_toolbar()
{
    App *a = &g_app;
    char path[1200];
    snprintf( path, sizeof path, "%s/examples/washout/Ditch.se", g_repo );
    doc_open( path, false );
    wait_doc();
    auto tool = [&]( const char *id ) { return ui_key( id, ui_key( "toolbar" ) ); };
    auto row = [&]( const char *id ) { return ui_key( id, ui_key( "menu" ) ); };
    auto wide = [&]( u64 key ) { for ( int i = 0; i < g_ui.hits.count; ++i ) if ( g_ui.hits[i].key == key ) return rect_w( g_ui.hits[i].rect ); return 0.f; };
    frames( 3 );
    CHECK( g_tools.level == 0 && wide( tool( "Open" ) ) > S( 50 ), "room for all of the words: %d", g_tools.level );
    const float all = tools_width( g_ui.root->first );
    picture( "toolbar" );
    // The same sum for a narrower window.
    int last = 0;
    for ( float room : { all + S( 200 ), all - S( 20 ), all * 0.6f } )
    {
        g_tools.level = 0;
        app_frame();
        float words[WORDS_COUNT] = {};
        for ( const char *w : { "New", "Open", "Save", "Export", "Fit" } ) words[WORDS_FIRST] += S( 6 ) + tool_word( w );
        for ( const char *w : { "Pause", "Step", "Real time", "Nodes", "Details", "Simulate", "Log" } ) words[WORDS_LAST] += S( 6 ) + tool_word( w );
        memcpy( g_tools.words, words, sizeof words );
        tools_fit( g_ui.root->first, room );
        CHECK( g_tools.level >= last, "fewer words in less room" );
        last = g_tools.level;
    }
    CHECK( last == WORDS_STAY, "all but Run's: %d", last );
    app_frame();
    app_frame();
    CHECK( g_tools.level == 0, "and back when there is room: %d", g_tools.level );
    // The menus.
    const int style = g_canvas.wire_style;
    click( box_at( tool( "More" ) ) );
    CHECK( g_tools.menu == MENU_MORE, "open" );
    app_frame();
    picture( "toolbar-more" );
    click( box_at( row( "Wires" ) ) );
    CHECK( g_canvas.wire_style == ( style + 1 ) % WIRE_STYLES && g_tools.menu == MENU_MORE, "changes, and stays open to change again" );
    for ( int i = 1; i < WIRE_STYLES; ++i ) click( box_at( row( "Wires" ) ) );
    CHECK( g_canvas.wire_style == style, "all the way round" );
    press_key( KEY_ESC );
    CHECK( !g_tools.menu, "Esc closes it" );
    const int sel = item( a->doc, "wash" );
    click( box_at( tool( "New" ) ) );
    app_frame();
    picture( "toolbar-new" );
    click( item_at( "wash" ) );
    CHECK( !g_tools.menu && g_canvas.sel_item != sel, "a click beside it closes it, and selects nothing" );
    click( item_at( "wash" ) );
    CHECK( g_canvas.sel_item == sel, "the next one does" );
    press_key( KEY_ESC );
    // A panel's button.
    const bool open = a->panels[PANEL_LOG].open;
    click( box_at( tool( "Log" ) ) );
    CHECK( a->panels[PANEL_LOG].open != open, "a panel" );
    click( box_at( tool( "Log" ) ) );
    CHECK( a->panels[PANEL_LOG].open == open, "and back" );
}
// Values on inputs, by hand: typed with the input in the hand, typed over, and taken off.
static void test_puts()
{
    App *a = &g_app;
    char path[1200];
    auto holds = [&]( const char *line, const char *when ) { CHECK( strstr( a->file->text.p, line ), "%s: no \"%s\" in\n%s", when, line, a->file->text.p ); };
    auto lacks = [&]( const char *line, const char *when ) { CHECK( !strstr( a->file->text.p, line ), "%s: \"%s\" in\n%s", when, line, a->file->text.p ); };
    auto type = [&]( const char *s ) { for ( ; *s; ++s ) { add_event( EV_TEXT )->text = (u32)*s; app_frame(); } };
    auto enter = [&]() { press_key( KEY_ENTER ); wait_doc(); };
    auto undo = [&]() { press_with( MOD_CTRL, 'Z' ); wait_doc(); };
    auto pill = [&]( const char *block, const char *port ) { const End e = end_of( block, port, false ); for ( int w = 0; w < a->doc->wires.count; ++w ) if ( goes_to( a->doc->wires[w], e ) && a->doc->items[a->doc->wires[w].src].kind == ITEM_VALUE ) return a->doc->wires[w].src; return -1; };
    snprintf( path, sizeof path, "%s/Puts.se", g_tmp );
    write_text( path,
        "package tmp;\n\nuse se.math;\nuse se.kin;\n\n"
        "node Puts {\n"
        "    settings { amp: double(rad) = 2.0; }\n"
        "    inputs { u: double(rad); }\n"
        "    outputs { y: double(m); }\n"
        "    structure {\n"
        "        node m: math.Merge3 (rad);\n"
        "        node n: math.Merge3 (rad);\n"
        "        node s: math.Sum (rad);\n"
        "        node q: kin.EulerToQuat;\n"
        "        self.u --> s.a;\n"
        "        1.0 --> n.x, n.y;   // two\n"
        "    }\n\n"
        "    layout {\n"
        "        m at 14,  0;\n"
        "        n at 14,  8;\n"
        "        s at 14, 16;\n"
        "        q at 34,  0;\n"
        "    }\n"
        "}\n" );
    doc_open( path, false );
    wait_doc();
    press_key( 'F' );
    settle();
    const Str original = a->file->text;
    // Three in a row: click, 0, Tab, 0, Tab, 0, Enter.
    click( port_at( "m", "x", false ) );
    CHECK( g_canvas.carried && hand_words( a->doc ).more.n, "in the hand, and it says that a number can be typed" );
    picture( "puts-hand" );
    type( "0" );
    CHECK( a->giving && a->give_input && !g_canvas.carried && !strcmp( a->give, "0" ), "the digit opened the box and is in it: `%s`", a->give );
    picture( "puts-typed" );
    press_key( KEY_TAB );
    CHECK( a->giving && !strcmp( a->give_name, "y" ) && !a->give[0], "on to %s", a->give_name );
    type( "0" );                                    // the drawing may be of before the first one still
    press_key( KEY_TAB );
    type( "-5 deg" );
    enter();
    CHECK( !a->giving, "done" );
    holds( "0 --> m.x;", "the first" );
    holds( "0 --> m.y;", "the second" );
    holds( "-5 (deg) --> m.z;", "one with a unit" );
    CHECK( !a->doc->errors && pill( "m", "z" ) >= 0, "and it is drawn: %s", a->doc->log.p );
    picture( "puts" );
    // Over the pill.
    click( to_screen( middle( item_rect( a->doc->items[pill( "m", "z" )] ) ) ) );
    CHECK( a->giving && !strcmp( a->give, "-5 deg" ), "to type over: `%s`", a->give );
    type( "3 kg" );
    enter();
    CHECK( a->giving && a->give_bad && !strcmp( a->give_why, "3 kg is a mass. z takes an angle, in rad." ), "refused: %s", a->give_why );
    for ( const char *bad : { "2 * 3", "s.y", "0 --> m.x; 1", "3;", "\"text\"", "param.none", "1, 2" } )
    {
        press_with( MOD_CTRL, 'A' );
        type( bad );
        enter();
        CHECK( a->giving && a->give_bad, "not a value for an input: %s", bad );
    }
    press_with( MOD_CTRL, 'A' );
    type( "0.25" );
    enter();
    holds( "0.25 --> m.z;", "another" );
    lacks( "deg", "in place of the first" );
    // One of two on a line gets its own.
    click( to_screen( middle( item_rect( a->doc->items[pill( "n", "y" )] ) ) ) );
    type( "2" );
    enter();
    holds( "1.0 --> n.x;", "the other stays" );
    holds( "2 --> n.y;", "and this one" );
    holds( "// two", "the comment too" );
    // In place of a wire, by a click on the input it is on; a setting by its name; and an output of the composite.
    click( port_at( "s", "a", false ) );
    type( "4" );
    enter();
    holds( "4 --> s.a;", "a number for a wire" );
    lacks( "self.u -->", "which is gone" );
    click( port_at( "s", "b", false ) );
    type( "1" );
    press_with( MOD_CTRL, 'A' );
    type( "param.amp" );
    enter();
    holds( "param.amp --> s.b;", "a setting" );
    click( port_at( "y", "y", false ) );
    type( "7 mm" );
    enter();
    holds( "7 (mm) --> self.y;", "an output" );
    CHECK( !a->doc->errors, "%s", a->doc->log.p );
    // A record has no one number.
    click( port_at( "q", a->doc->items[item( a->doc, "q" )].in[0].name.p, false ) );
    type( "1" );
    enter();
    CHECK( a->give_bad && strstr( a->give_why, "can't be typed here" ), "%s", a->give_why );
    press_key( KEY_ESC );
    CHECK( !a->giving, "Esc" );
    // Emptied, or deleted, it goes with its wire.
    click( to_screen( middle( item_rect( a->doc->items[pill( "s", "a" )] ) ) ) );
    press_key( KEY_DELETE );
    CHECK( a->giving && !a->give[0], "the field takes the key: `%s`", a->give );
    enter();
    lacks( "s.a;", "emptied" );
    click( to_screen( middle( item_rect( a->doc->items[pill( "m", "z" )] ) ) ) );
    press_key( KEY_ESC );
    press_key( KEY_DELETE );
    wait_doc();
    lacks( "m.z;", "deleted" );
    // The same one again is no change.
    const int steps = a->file->undo.count;
    click( to_screen( middle( item_rect( a->doc->items[pill( "m", "x" )] ) ) ) );
    enter();
    CHECK( a->file->undo.count == steps && !a->giving, "nothing new" );
    for ( int i = 0; i < 20 && a->file->undo.count; ++i ) undo();
    CHECK( str_eq( a->file->text, original ), "all undone" );
}
static void test_values()
{
    App *a = &g_app;
    char path[1200];
    auto holds = [&]( const char *line, const char *when ) { CHECK( strstr( a->file->text.p, line ), "%s: no \"%s\" in\n%s", when, line, a->file->text.p ); };
    auto type = [&]( const char *s ) { for ( ; *s; ++s ) { add_event( EV_TEXT )->text = (u32)*s; app_frame(); } };
    auto value = [&]( const char *block, int slot ) { return middle( value_rect( a->doc->items[item( a->doc, block )], slot ) ); };
    auto says = [&]( const char *block, int slot ) { const Str s = a->doc->items[item( a->doc, block )].slots[slot].say; return s.n ? s.p : ""; };
    auto enter = [&]() { press_key( KEY_ENTER ); wait_doc(); };
    snprintf( path, sizeof path, "%s/Values.se", g_tmp );
    write_text( path,
        "package tmp;\n\nuse se.sig.src;\nuse se.sig.ct;\n\n"
        "node Values {\n"
        "    settings { amp: double(m) = 2.0; }\n"
        "    structure {\n"
        "        node noise: src.WhiteNoise (m) { seed = 7; };\n"
        "        node low: ct.SecondOrderLowpass (m);\n"
        "        noise --> low;\n"
        "    }\n\n"
        "    layout {\n"
        "        noise at  0,  0;\n"
        "        low   at 14,  0;\n"
        "    }\n"
        "}\n" );
    doc_open( path, false );
    wait_doc();
    press_key( 'F' );
    settle();
    const Str original = a->file->text;
    CHECK( !strcmp( says( "noise", 0 ), "1.0" ) && !strcmp( says( "noise", 1 ), "computed" ) && !strcmp( says( "noise", 4 ), "7" ) && !strcmp( says( "low", 0 ), "?" ), "on the rows: %s, %s, %s, %s", says( "noise", 0 ), says( "noise", 1 ), says( "noise", 4 ), says( "low", 0 ) );
    move( value( "low", 0 ) );
    CHECK( g_canvas.hot_value, "under the mouse" );
    picture( "values" );
    click( value( "low", 0 ) );
    CHECK( a->giving && g_ui.focus == ui_key( "block value" ) && !a->give[0] && g_canvas.sel_item == item( a->doc, "low" ), "a box to type in" );
    type( "3.5" );
    picture( "values-typed" );
    press_key( KEY_TAB );
    wait_doc();
    holds( "SecondOrderLowpass (m) { wn = 3.5; };", "Tab keeps it" );
    CHECK( a->giving && !strcmp( a->give_name, a->doc->items[item( a->doc, "low" )].slots[1].name.p ), "and goes on to %s", a->give_name );
    type( "nonsense" );
    enter();
    CHECK( a->giving && a->give_bad, "not a value" );
    picture( "values-bad" );
    for ( const char *bad : { "\"text\"", "{ 1, 2 }", "3 (kg)", "param.none", "param.amp", "sine(2)" } )
    {
        press_with( MOD_CTRL, 'A' );
        type( bad );
        enter();
        CHECK( a->giving && a->give_bad, "not a value for a damping ratio: %s", bad );
    }
    // What is said is what is wrong with this one.
    auto refused = [&]( const char *bad, const char *why )
    {
        press_with( MOD_CTRL, 'A' );
        type( bad );
        enter();
        CHECK( a->giving && a->give_bad && !strcmp( a->give_why, why ), "%s: %s", bad, a->give_why );
    };
    refused( "3 (kg)", "3 kg is a mass. z takes a plain number, with no unit." );
    refused( "param.amp", "param.amp is a length, in m. z takes a plain number, with no unit." );
    refused( "param.none", "Values has no setting called none." );
    refused( "amp", "There is nothing called amp here. For the setting, write param.amp." );
    refused( "sine(2)", "There is no function called sine." );
    refused( "\"text\"", "z takes a number, not text." );
    refused( "{ 1, 2 }", "z takes one number, not several in braces." );
    refused( "10 mm", "10 mm is a length. z takes a plain number, with no unit." );
    refused( "2 * 10 mm", "In a formula a unit goes in parentheses, like 2 * 150 (mm)." );
    refused( "10 1/s", "10 1/s is a rate per second. z takes a plain number, with no unit." );
    refused( "2 +", "That does not read as a value. One looks like 9.8, 150 mm, 2 * pi or param.name." );
    press_key( KEY_ESC );
    CHECK( !a->giving && a->file->undo.count == 1 && !strcmp( says( "low", 0 ), "3.5" ), "Esc drops it" );
    // One that is wrong only because of the units the block was given.
    click( value( "noise", 3 ) );
    refused( "10 (kg)", "10 kg is a mass. mean takes a length, in m. The units of noise say so. To change them, click them below its name." );
    picture( "values-unit" );
    refused( "2 (g)", "2 g is an acceleration. mean takes a length, in m. The units of noise say so. To change them, click them below its name." );
    refused( "10 (N*m)", "10 N*m does not convert to m, which mean takes. The units of noise say so. To change them, click them below its name." );
    CHECK( ( press_with( MOD_CTRL, 'A' ), type( "10 (metre)" ), enter(), a->give_bad ) && !strncmp( a->give_why, "There is no unit called metre.", 30 ), "%s", a->give_why );
    press_key( KEY_ESC );
    // Left by a click elsewhere, the reason goes to the bar, since the box is gone.
    click( value( "noise", 3 ) );
    type( "10 (kg)" );
    click( value( "low", 0 ) );
    press_key( KEY_ESC );
    CHECK( strstr( a->notice, "noise.mean stays as it was. 10 kg is a mass." ), "said: %s", a->notice );
    picture( "values-notice" );
    a->notice[0] = 0;
    settle();                   // the bar goes, and the drawing moves up
    // A fixed unit is not the block's to change.
    click( value( "low", 0 ) );
    refused( "10 (kg)", "10 kg is a mass. wn takes an angular rate, in rad/s." );
    refused( "10 1/s", "10 1/s is a rate per second. wn takes an angular rate, in rad/s." );
    // A frequency goes there as it is, and the row keeps what was typed.
    press_with( MOD_CTRL, 'A' );
    type( "10 Hz" );
    enter();
    CHECK( !a->giving && strstr( a->file->text.p, "wn = 10 (Hz)" ) && !strcmp( says( "low", 0 ), "10 Hz" ) && !a->doc->errors, "in cycles: %s\n%s", says( "low", 0 ), a->file->text.p );
    picture( "values-hertz" );
    // One with a value: there to be typed over, and with nothing in it the default is back.
    click( value( "noise", 4 ) );
    CHECK( !strcmp( a->give, "7" ), "as it is" );
    press_key( KEY_BACKSPACE );
    enter();
    holds( "WhiteNoise (m);", "the default" );
    CHECK( !strcmp( says( "noise", 4 ), "12345" ), "says %s", says( "noise", 4 ) );
    for ( const char *good : { "-3", "2 * pi", "sqrt(2) / 2", "150 (mm)", "param.amp / 2" } )
    {
        click( value( "noise", 3 ) );
        press_with( MOD_CTRL, 'A' );
        type( good );
        enter();
        CHECK( !a->giving && strstr( a->file->text.p, good ), "a value: %s", good );
    }
    // A unit without its parentheses. The text gets them, and the box does not show them.
    struct { const char *typed, *text; } const bares[] = { { "150 mm", "mean = 150 (mm)" }, { "-2.5e1 mm", "mean = -2.5e1 (mm)" }, { "3cm", "mean = 3 (cm)" }, { "2 m*rad/rad ", "mean = 2 (m*rad/rad)" }, { "4 (km)", "mean = 4 (km)" } };
    for ( const auto& b : bares )
    {
        click( value( "noise", 3 ) );
        press_with( MOD_CTRL, 'A' );
        type( b.typed );
        enter();
        CHECK( !a->giving && strstr( a->file->text.p, b.text ), "typed %s:\n%s", b.typed, a->file->text.p );
    }
    click( value( "noise", 3 ) );
    picture( "values-bare" );
    CHECK( !strcmp( a->give, "4 km" ), "the box has %s", a->give );
    CHECK( !strcmp( says( "noise", 3 ), "4 km" ), "and the row %s", says( "noise", 3 ) );
    const int before = a->file->undo.count;
    press_with( MOD_CTRL, 'A' );
    type( "4 (km)" );
    enter();
    CHECK( !a->giving && a->file->undo.count == before, "the same value, so no step" );
    CHECK( str_eq( value_typed( "{ 1 mm, y = -2 m/s, 3 }" ), str( "{ 1 (mm), y = -2 (m/s), 3 }" ) ), "in braces: %s", value_typed( "{ 1 mm, y = -2 m/s, 3 }" ).p );
    for ( const char *same : { "", "2 * pi", "param.x", "10 m - 3 m", "\"5 mm\"", "1e3", "{ 1.0, 2 (m) }", "-" } ) CHECK( str_eq( value_typed( same ), str( same ) ), "stays: %s", same );
    click( value( "noise", 3 ) );
    press_key( KEY_BACKSPACE );
    enter();
    // From one straight to another.
    click( value( "noise", 3 ) );
    type( "0.5" );
    click( value( "low", 1 ) );
    wait_doc();
    holds( "{ mean = 0.5; };", "left for another" );
    CHECK( a->giving && !strcmp( a->give_block, "low" ), "which is next" );
    press_key( KEY_ESC );
    // A setting of the composite, typed, is a wire like one that was drawn. A number takes it off.
    click( value( "noise", 2 ) );
    type( "param.amp" );
    enter();
    CHECK( a->doc->wires.count == 2 && !says( "noise", 2 )[0], "wired" );
    click( value( "noise", 2 ) );
    press_with( MOD_CTRL, 'A' );
    type( "4" );
    enter();
    CHECK( a->doc->wires.count == 1 && !strcmp( says( "noise", 2 ), "4" ), "a number instead" );
    CHECK( !a->doc->errors, "%s", a->doc->log.p );
    // The rest of the row still holds the block, and its mark the wire.
    move( to_screen( end_at( a->doc, { item( a->doc, "noise" ), -3, false } ) ) );
    CHECK( !g_canvas.hot_value && g_canvas.hot_end.port == -3, "the mark" );
    click( value( "noise", 0 ) );
    press_key( KEY_ENTER );
    CHECK( !a->giving && !strstr( a->file->text.p, "sigma0" ), "nothing typed, nothing written" );
    // The units, below the name, in the same way.
    auto units = [&]( const char *block ) { return middle( units_rect( a->doc->items[item( a->doc, block )] ) ); };
    auto shows = [&]( const char *block, const char *what ) { const char *is = a->doc->items[item( a->doc, block )].units.p; CHECK( !strcmp( is, what ), "%s has %s", block, is ); };
    click( value( "noise", 3 ) );
    type( "150 (mm)" );
    enter();
    move( units( "noise" ) );
    CHECK( g_canvas.hot_units && !g_canvas.hot_value, "under the mouse" );
    picture( "units" );
    click( units( "noise" ) );
    CHECK( a->giving && a->give_units && !strcmp( a->give, "m" ) && g_canvas.sel_item == item( a->doc, "noise" ), "a box with %s", a->give );
    picture( "units-typed" );
    refused( "nonsense", "That is not a unit. They look like m/s^2, or - for none." );
    refused( "m, s", "That is not a unit. They look like m/s^2, or - for none." );
    refused( "deg", "A block works in rad. A value can still be typed in deg, like 5 deg." );
    press_key( KEY_ESC );
    shows( "noise", "(m)" );
    click( units( "noise" ) );
    press_with( MOD_CTRL, 'A' );
    type( "g" );
    const int steps = a->file->undo.count;
    enter();
    settle();
    CHECK( !a->giving && a->file->undo.count == steps + 1 && strstr( a->file->text.p, "WhiteNoise (g)" ), "written:\n%s", a->file->text.p );
    shows( "noise", "(g)" );
    CHECK( a->doc->wires[0].bad_units, "and the wire to what is still in m is red" );
    CHECK( !strcmp( a->notice, "noise.mean needs another value now. 150 mm is a length. mean takes an acceleration, in g." ), "said: %s", a->notice );
    picture( "units-changed" );
    a->notice[0] = 0;
    settle();
    click( units( "low" ) );
    press_with( MOD_CTRL, 'A' );
    type( "m/s^2" );
    press_key( KEY_TAB );
    wait_doc();
    CHECK( a->giving && !a->give_units && !strcmp( a->give_name, "wn" ), "Tab goes to the first setting, not %s", a->give_name );
    press_key( KEY_ESC );
    shows( "low", "(m/s^2)" );
    CHECK( !a->doc->wires[0].bad_units && !a->notice[0], "g goes into m/s^2" );
    // It is still what the block is held by.
    const float was_x = a->doc->items[item( a->doc, "low" )].x;
    drag_to( units( "low" ), units( "low" ) + V2{ 80, 0 } );
    let_go();
    wait_doc();
    CHECK( !a->giving && a->doc->items[item( a->doc, "low" )].x > was_x, "a drag moves it" );
    while ( a->file->undo.count ) { press_with( MOD_CTRL, 'Z' ); wait_doc(); }
    CHECK( str_eq( a->file->text, original ), "all the way back:\n%s", a->file->text.p );
}
// A project whose `se.roots` lists its own folder, one of the author's inside it and one beside it.
static void test_roots()
{
    App *a = &g_app;
    char at[1100], path[1200], text[2000], bar[1200], list[1200];
    snprintf( at, sizeof at, "%s/rooted", g_tmp );
    std::error_code ec;
    std::filesystem::remove_all( std::filesystem::u8path( at ), ec );           // of the last run
    for ( const char *sub : { "", "/app", "/app/car", "/app/lib", "/app/lib/mine", "/nodes", "/nodes/mark", "/nodes/mark/fresh" } ) { snprintf( path, sizeof path, "%s%s", at, sub ); os_make_dir( path ); }
    auto node = [&]( const char *file, const char *package, const char *name )
    {
        snprintf( path, sizeof path, "%s/%s", at, file );
        snprintf( text, sizeof text, "package %s;\nnode %s {\n    inputs { u: double(m); }\n    outputs { y: double(m); }\n    output() { out.y = in.u; }\n}\n", package, name );
        write_text( path, text );
    };
    node( "app/car/Part.se", "car", "Part" );
    node( "app/lib/mine/Gain.se", "mine", "Gain" );
    node( "nodes/mark/Trim.se", "mark", "Trim" );
    snprintf( bar, sizeof bar, "%s/app/car/Bar.se", at );
    write_text( bar, "package car;\nuse mark.Trim;\nuse mine.Gain;\nnode Bar {\n    structure {\n        node trim: Trim;\n        node gain: Gain;\n        trim.y --> gain.u;\n    }\n}\n" );
    snprintf( list, sizeof list, "%s/app/se.roots", at );
    auto count = [&]( const char *name ) { int n = 0; for ( int i = 0; i < a->doc->catalog.count; ++i ) n += !strcmp( a->doc->catalog[i].name.p, name ); return n; };
    auto found = [&]( const char *name ) { const int i = item( a->doc, name ); return i >= 0 && !a->doc->items[i].missing; };
    auto look = [&] { a->watch_at = 0; watch_files(); wait_doc(); };             // as the main loop does
    auto settled = [&]( bool ( *is )( const Doc * ) ) { for ( const double end = os_time() + 5; !is( a->doc ) && os_time() < end; ) look(); return is( a->doc ); };

    doc_open( bar, false );
    wait_doc();
    CHECK( a->doc->errors && !found( "trim" ) && !count( "Trim" ), "without the file it is not found: %s", a->doc->log.p );
    // It is noticed when the file appears, and what its lines are.
    write_text( list, "# where nodes are\n.\nlib/   # mine\n  ../nodes\n" );
    CHECK( settled( []( const Doc *d ) { return !d->errors; } ), "%s", a->doc->log.p );
    CHECK( found( "trim" ) && found( "gain" ) && !a->doc->roots_wrong.n, "%s", a->doc->roots_wrong.p );
    CHECK( count( "Trim" ) == 1 && count( "Gain" ) == 1 && count( "Part" ) == 1 && count( "Sum" ) == 1, "each once: %d %d %d %d", count( "Trim" ), count( "Gain" ), count( "Part" ), count( "Sum" ) );
    for ( int i = 0; i < a->doc->catalog.count; ++i )
    {
        const CatalogEntry& e = a->doc->catalog[i];
        CHECK( e.library == !strncmp( e.package.p, "se", 2 ), "%s.%s", e.package.p, e.name.p );
    }
    picture( "roots" );

    // One of them goes in as a block, and the text still reads.
    move( rect_mid( g_canvas.view ) );
    add_event( EV_TEXT )->text = ' ';
    app_frame();
    for ( const char *s = "trim"; *s; ++s ) { add_event( EV_TEXT )->text = (u32)*s; app_frame(); }
    press_key( KEY_ENTER );
    wait_doc();
    press_key( KEY_ENTER );
    wait_doc();
    CHECK( item( a->doc, "trim2" ) >= 0 && !a->doc->errors, "%s\n%s", a->file->text.p, a->doc->log.p );
    press_with( MOD_CTRL, 'Z' );
    wait_doc();

    // Theirs can be changed, and are not found from the other project's folder.
    snprintf( path, sizeof path, "%s/nodes/mark/Trim.se", at );
    doc_open( path, false );
    wait_doc();
    CHECK( can_edit() && a->doc->leaf && !a->doc->errors && !count( "Part" ), "%s", a->doc->log.p );

    // A new one that is saved into a folder of the list has its package counted from there.
    doc_open( bar, false );
    wait_doc();
    snprintf( path, sizeof path, "%s/app/lib/mine/deep", at );
    os_make_dir( path );
    CHECK( !strcmp( package_for( ui_arena(), str_fmt( ui_arena(), "%s/New.se", path ).p, a->doc->root.p ).p, "mine.deep" ), "from the nearest root" );
    press_with( MOD_CTRL, 'N' );
    wait_doc();
    CHECK( count( "Trim" ) == 1 && !a->doc->errors && !a->doc->roots_wrong.n, "a new one has them too: %s", a->doc->log.p );

    // What sec would refuse is said, and the drawing stays.
    doc_open( bar, false );
    wait_doc();
    write_text( list, "lib\n../nodes\n../gone\n" );
    CHECK( settled( []( const Doc *d ) { return d->roots_wrong.n > 0; } ), "said" );
    CHECK( a->doc->roots_wrong.n && strstr( a->doc->roots_wrong.p, "no folder \"../gone\"" ) && strstr( a->doc->roots_wrong.p, "a line with \".\"" ) && !a->doc->errors, "%s", a->doc->roots_wrong.p );
    picture( "roots-wrong" );
    write_text( list, ".\nlib\n../nodes\n" );
    CHECK( settled( []( const Doc *d ) { return !d->roots_wrong.n; } ), "and gone when it is put right" );

    // A simulation finds them in the same places.
    snprintf( path, sizeof path, "%s/app/Bar.se-sim", at );
    write_text( path, "sim Bar {\n    sim.root = car.Bar;\n    sim.step = 10 (ms);\n    sim.duration = 1 (s);\n}\n" );
    CHECK( !strcmp( sim_root_file( ui_arena(), path, str( "car.Bar" ), a->stdlib, {} ).p, bar ), "%s", sim_root_file( ui_arena(), path, str( "car.Bar" ), a->stdlib, {} ).p );

    // While the text does not read, a list that changes is looked at once and not for ever.
    write_text( bar, "package car;\nnode Bar {\n    structure {\n" );
    CHECK( settled( []( const Doc *d ) { return d->unreadable; } ), "unreadable" );
    write_text( list, ".\n" );
    for ( int i = 0; i < 3; ++i ) look();
    const int said = a->log.count;
    for ( int i = 0; i < 5; ++i ) look();
    CHECK( a->log.count == said, "%d more", a->log.count - said );
}
static void test_freeze()
{
    App *a = &g_app;
    namespace fs = std::filesystem;
    char at[1100], path[1200], text[2000], bar[1200], copy[1200];
    snprintf( at, sizeof at, "%s/icy", g_tmp );
    std::error_code ec;
    fs::remove_all( fs::u8path( at ), ec );             // of the last run
    for ( const char *sub : { "", "/app", "/app/car", "/nodes", "/nodes/mark" } ) { snprintf( path, sizeof path, "%s%s", at, sub ); os_make_dir( path ); }
    auto trim = [&]( const char *port )
    {
        snprintf( path, sizeof path, "%s/nodes/mark/Trim.se", at );
        snprintf( text, sizeof text, "package mark;\nnode Trim {\n    inputs { u: double(m); }\n    outputs { %s: double(m); }\n    output() { out.%s = in.u; }\n}\n", port, port );
        write_text( path, text );
    };
    trim( "y" );
    snprintf( path, sizeof path, "%s/app/se.roots", at );
    write_text( path, ".\n../nodes\n" );
    snprintf( bar, sizeof bar, "%s/app/car/Bar.se", at );
    write_text( bar, "package car;\nuse mark.Trim;\nuse se.math.Sum;\nnode Bar {\n    structure {\n        node trim: Trim;\n        node sum: Sum(m);\n        trim.y --> sum.a;\n    }\n}\n" );
    snprintf( copy, sizeof copy, "%s/app/frozen/nodes/mark/Trim.se", at );
    auto there = []( const char *file ) { return os_file_stamp( file ) != 0; };
    auto entry = [&]( const char *name ) -> const CatalogEntry * { const CatalogEntry *e = nullptr; int n = 0; for ( int i = 0; i < a->doc->catalog.count; ++i ) if ( !strcmp( a->doc->catalog[i].name.p, name ) ) { e = &a->doc->catalog[i]; ++n; } CHECK( n == 1, "%s: %d", name, n ); return e; };
    // Until it is done and what is drawn is from what it did.
    auto wait = [&]
    {
        for ( const double end = os_time() + 20; ( g_freeze.busy || g_freeze.done ) && os_time() < end; ) { os_poll( 2 ); app_frame(); }
        a->watch_at = 0;
        watch_files();
        wait_doc();
    };
    auto press = [&]( const char *row, const char *label ) { settle(); click( box_at( ui_key( label, ui_key( row ) ) ) ); wait(); };

    doc_open( bar, false );
    wait_doc();
    CHECK( !a->doc->errors && !a->doc->frozen && !strstr( entry( "Trim" )->path.p, "frozen" ), "%s", a->doc->log.p );
    picture( "freeze-live" );
    press( "freeze row", "Freeze libraries" );
    CHECK( !a->notice[0] && a->doc->frozen && !a->doc->errors && !a->doc->roots_wrong.n, "%s %s %s", a->notice, a->doc->log.p, a->doc->roots_wrong.p );
    CHECK( there( copy ) && !strcmp( entry( "Trim" )->path.p, copy ) && !entry( "Trim" )->library, "%s", entry( "Trim" )->path.p );
    CHECK( strstr( entry( "Sum" )->path.p, "/app/frozen/stdlib/" ) && entry( "Sum" )->library, "%s", entry( "Sum" )->path.p );
    CHECK( can_edit(), "the project can be changed as before" );
    picture( "freeze-on" );

    // A change to the library no longer reaches it.
    trim( "z" );
    doc_request( a->path );
    wait_doc();
    CHECK( !a->doc->errors, "%s", a->doc->log.p );
    // Its simulation is of the copies too, and one is put together with them.
    snprintf( path, sizeof path, "%s/app/Bar.se-sim", at );
    write_text( path, "sim Bar {\n    sim.root = car.Bar;\n    sim.step = 10 (ms);\n    sim.duration = 1 (s);\n}\n" );
    study::string of;
    const std::vector<study::string> dirs = study::roots( path, "car.Bar", a->stdlib, study::Copies{}, &of );
    CHECK( dirs.size() == 3 && !strcmp( of.c_str(), bar ) && std::none_of( dirs.begin(), dirs.end(), [&]( const study::string& d ) { return same_dir( d, a->stdlib ); } ), "%d", (int)dirs.size() );

    // The copies can be looked at and not changed, nor saved among.
    doc_open( copy, false );
    wait_doc();
    CHECK( !can_edit() && a->doc->library && a->doc->frozen && !a->doc->errors, "%s", a->doc->log.p );
    snprintf( path, sizeof path, "%s/app/frozen/nodes/mark/New.se", at );
    CHECK( in_frozen_copy( path ) && !in_frozen_copy( bar ), "which files are copies" );
    doc_open( bar, false );
    wait_doc();

    // One that was changed all the same is asked about, and kept until then.
    Str was;
    CHECK( os_read_file( ui_arena(), copy, &was ), "read" );
    write_text( copy, str_fmt( ui_arena(), "%s// mine\n", was.p ).p );
    press( "freeze row", "Update" );
    CHECK( g_freeze.ask == FREEZE_ASK_UPDATE && !g_freeze.changed[0], "asks first" );
    picture( "freeze-ask" );
    press_key( KEY_ESC );
    CHECK( !g_freeze.ask, "Esc is no" );
    press( "freeze row", "Update" );
    press( "question", "Replace" );
    CHECK( g_freeze.ask == FREEZE_ASK_UPDATE && strstr( g_freeze.changed, "Trim.se was changed" ), "%s %s", g_freeze.changed, a->notice );
    CHECK( os_read_file( ui_arena(), copy, &was ) && strstr( was.p, "// mine" ), "still there" );
    picture( "freeze-changed" );
    press( "question", "Replace anyway" );
    CHECK( os_read_file( ui_arena(), copy, &was ) && strstr( was.p, "out.z" ) && !strstr( was.p, "// mine" ), "the library as it is now: %s", was.p );
    const Item& trimmed = a->doc->items[item( a->doc, "trim" )];
    CHECK( trimmed.out.count == 1 && !strcmp( trimmed.out[0].name.p, "z" ), "which the drawing is made of at once" );

    // What is not saved is not copied, so it is not frozen.
    trim( "y" );
    snprintf( path, sizeof path, "%s/nodes/mark/Trim.se", at );
    WorkFile *theirs = file_open( path );
    CHECK( theirs != nullptr, "open" );
    file_check( theirs, true );
    const Str kept = theirs->text;
    theirs->text = str_fmt( &theirs->arena, "%s// more\n", kept.p );
    if ( file_dirty( theirs ) )
    {
        press( "freeze row", "Update" );
        press( "question", "Replace" );
        CHECK( strstr( a->notice, "Trim.se has changes" ), "%s", a->notice );
        a->notice[0] = 0;
    }
    else CHECK( false, "it is not seen as changed" );
    theirs->text = kept;

    press( "freeze row", "Unfreeze" );
    CHECK( g_freeze.ask == FREEZE_ASK_UNFREEZE, "asks first" );
    press( "question", "Unfreeze them" );
    CHECK( !a->doc->frozen && !a->doc->errors && !there( copy ) && !strstr( entry( "Trim" )->path.p, "frozen" ), "%s %s", a->notice, a->doc->log.p );

    // What stops it is said.
    snprintf( path, sizeof path, "%s/app/frozen", at );
    os_make_dir( path );
    press( "freeze row", "Freeze libraries" );
    CHECK( strstr( a->notice, "did not make" ) && !a->doc->frozen, "%s", a->notice );
    a->notice[0] = 0;
    fs::remove( fs::u8path( path ), ec );
}
static void test_new()
{
    App *a = &g_app;
    char proj[1100], path[1200], made[1200], text[1200];
    snprintf( proj, sizeof proj, "%s/proj", g_tmp );
    for ( const char *sub : { "", "/pkg", "/pkg/deep", "/bad-name" } ) { snprintf( path, sizeof path, "%s%s", proj, sub ); os_make_dir( path ); }
    snprintf( path, sizeof path, "%s/elsewhere", g_tmp );
    os_make_dir( path );
    snprintf( made, sizeof made, "%s/pkg/Made.se", proj );
    remove( made );
    snprintf( path, sizeof path, "%s/pkg/Part.se", proj );
    write_text( path, "package pkg;\nnode Part {\n    inputs { u: double(m); }\n    outputs { y: double(m); }\n    output() { out.y = in.u; }\n}\n" );
    doc_open( path, false );
    wait_doc();
    auto type = [&]( const char *s ) { for ( ; *s; ++s ) { add_event( EV_TEXT )->text = (u32)*s; app_frame(); } };
    auto add = [&]( const char *what ) { add_event( EV_TEXT )->text = ' '; app_frame(); type( what ); press_key( KEY_ENTER ); wait_doc(); press_key( KEY_ENTER ); wait_doc(); };
    auto save_to = [&]( const char *to ) { snprintf( g_os.fake_save, sizeof g_os.fake_save, "%s", to ); press_with( MOD_CTRL, 'S' ); wait_doc(); };
    auto listed = [&]( const char *name ) { for ( int i = 0; i < a->doc->catalog.count; ++i ) if ( !strcmp( a->doc->catalog[i].name.p, name ) ) return true; return false; };
    const int others = unsaved();

    press_with( MOD_CTRL, 'N' );
    wait_doc();
    CHECK( !strcmp( a->doc->name.p, "Untitled" ) && a->doc->untitled && a->doc->composite && !a->doc->errors, "a new one: %s", a->doc->log.p );
    CHECK( listed( "Part" ) && listed( "Sum" ) && !listed( "Untitled" ), "with the project's nodes" );
    CHECK( unsaved() == others && !os_file_stamp( a->path ), "nothing to lose yet, and nothing on the disk" );
    picture( "new" );
    move( rect_mid( g_canvas.view ) );
    add( "part" );
    move( rect_mid( g_canvas.view ) + V2{ 260, 0 } );
    add( "sum" );
    CHECK( item( a->doc, "part" ) >= 0 && item( a->doc, "sum" ) >= 0 && !a->doc->items[item( a->doc, "part" )].missing, "built in at once:\n%s", a->file->text.p );
    drag_to( port_at( "part", "y", true ), port_at( "sum", "a", false ) );
    let_go();
    CHECK( strstr( a->file->text.p, "sum: math.Sum (m);" ), "wired:\n%s", a->file->text.p );
    CHECK( unsaved() == others + 1, "now there is" );
    picture( "new-built" );

    // What the first save does not do. Each leaves everything as it was.
    const Str before = a->file->text;
    auto refused = [&]( const char *to, const char *why )
    {
        save_to( to );
        CHECK( ( *why ? strstr( a->notice, why ) != nullptr : !a->notice[0] ) && a->file->untitled && a->doc->untitled && str_eq( a->file->text, before ), "to \"%s\": %s", to, a->notice );
        a->notice[0] = 0;
    };
    refused( "", "" );                              // Cancel
    snprintf( text, sizeof text, "%s/pkg/my-model.se", proj );
    refused( text, "letters, digits" );
    snprintf( text, sizeof text, "%s/pkg/Made.txt", proj );
    refused( text, "then .se" );
    snprintf( text, sizeof text, "%s/bad-name/Made.se", proj );
    refused( text, "folder names the package" );
    snprintf( text, sizeof text, "%s/elsewhere/Made.se", g_tmp );
    refused( text, "Part is not found from there" );
    CHECK( !os_file_stamp( text ), "no file is left" );
    refused( path, "open here already" );
    snprintf( text, sizeof text, "%s/se/math/Made.se", a->stdlib );
    refused( text, "read-only" );
    CHECK( !os_file_stamp( text ), "nothing in the library" );

    // And what it does.
    click( item_at( "sum" ) );
    const int steps = a->file->undo.count;
    save_to( made );
    Arena keep = {};
    Str disk = {};
    CHECK( os_read_file( &keep, made, &disk ) && str_eq( disk, a->file->text ), "on the disk" );
    CHECK( !strncmp( disk.p, "package pkg;\n", 13 ) && strstr( disk.p, "node Made {" ) && !strstr( disk.p, "ntitled" ), "under its name:\n%s", disk.p );
    CHECK( !strcmp( a->doc->name.p, "Made" ) && !a->doc->untitled && !file_dirty( a->file ) && !a->doc->items[item( a->doc, "part" )].missing && !a->notice[0], "and open: %s", a->doc->log.p );
    CHECK( g_canvas.sel_item == item( a->doc, "sum" ) && a->file->undo.count == steps && listed( "Made" ), "with what was selected and its history" );
    picture( "new-saved" );
    for ( int i = 0; i < steps; ++i ) { press_with( MOD_CTRL, 'Z' ); wait_doc(); CHECK( strstr( a->file->text.p, "node Made {" ) && !a->doc->unreadable, "undone under its name" ); }
    CHECK( !a->doc->items.count, "back to nothing:\n%s", a->file->text.p );
    for ( int i = 0; i < steps; ++i ) { press_with( MOD_CTRL, 'Y' ); wait_doc(); }
    CHECK( str_eq( a->file->text, disk ) && !file_dirty( a->file ), "and forward again" );
    add( "sum" );
    save_to( "" );                                  // no question the second time
    CHECK( !file_dirty( a->file ) && os_read_file( &keep, made, &disk ) && strstr( disk.p, "node sum2: math.Sum;" ), "saved again" );
    arena_free( &keep );

    // The package of a folder.
    Arena t = {};
    auto package = [&]( const char *where, const char *root, const char *want ) { char p[1200]; snprintf( p, sizeof p, "%s/%s", g_tmp, where ); Str s = package_for( &t, p, root ); CHECK( str_eq( s, str( want ) ), "%s: \"%s\"", where, s.n ? s.p : "" ); };
    package( "proj/pkg/X.se", "", "pkg" );
    package( "proj/pkg/deep/X.se", "", "pkg.deep" );
    package( "proj/other/X.se", proj, "other" );
    package( "proj/other/X.se", "", "tmp.proj.other" );      // from the files in tmp
    package( "elsewhere/X.se", proj, "tmp.elsewhere" );
    package( "proj/bad-name/X.se", proj, "" );
    arena_free( &t );

    // Two at once have different names, and with the library open there is no project.
    press_with( MOD_CTRL, 'N' );
    wait_doc();
    press_with( MOD_CTRL, 'N' );
    wait_doc();
    CHECK( !strcmp( a->doc->name.p, "Untitled2" ), "%s", a->doc->name.p );
    press_key( KEY_BACKSPACE );
    wait_doc();
    CHECK( !strcmp( a->doc->name.p, "Untitled" ), "back to the first" );
    snprintf( path, sizeof path, "%s/se/math/Sum.se", a->stdlib );
    doc_open( path, false );
    wait_doc();
    doc_start();
    wait_doc();
    CHECK( a->doc->untitled && !a->doc->library && listed( "Sum" ) && !listed( "Part" ), "only the library" );
    // It is no place to go back to until something is in it.
    const int visits = a->back_count;
    snprintf( path, sizeof path, "%s/proj/pkg/Part.se", g_tmp );
    doc_open( path, true );
    wait_doc();
    CHECK( a->back_count == visits, "the empty one is not kept" );
    snprintf( path, sizeof path, "%s", a->blank );
    doc_open( path, false );
    wait_doc();
    move( rect_mid( g_canvas.view ) );
    add( "sum" );
    CHECK( item( a->doc, "sum" ) >= 0, "which is enough to begin with:\n%s", a->file->text.p );
    // Closing with one of these asks, and saving asks where.
    add_event( EV_CLOSE );
    app_frame();
    CHECK( a->closing && !a->quit, "it is not lost" );
    a->closing = false;
    snprintf( text, sizeof text, "%s/elsewhere/Alone.se", g_tmp );
    remove( text );
    save_to( text );
    CHECK( !a->file->untitled && strstr( a->file->text.p, "package tmp.elsewhere;" ) && !a->doc->errors, "%s\n%s", a->notice, a->doc->log.p );
}
// A leaf from nothing: its declaration by hand, its code in the editor.
static void test_leaf()
{
    App *a = &g_app;
    char path[1200], made[1200], user[1200];
    snprintf( path, sizeof path, "%s/proj/pkg/Part.se", g_tmp );
    snprintf( made, sizeof made, "%s/proj/pkg/Lag.se", g_tmp );
    snprintf( user, sizeof user, "%s/proj/pkg/UsesLag.se", g_tmp );
    remove( made );
    remove( user );
    doc_open( path, false );
    wait_doc();
    auto type = [&]( const char *s ) { for ( ; *s; ++s ) { add_event( EV_TEXT )->text = (u32)*s; app_frame(); } };
    auto enter = [&]() { press_key( KEY_ENTER ); wait_doc(); };
    auto head = [&]( ItemKind kind ) { return middle( edge_heading( a->doc, kind ).plus ); };
    auto holds = [&]( const char *line, const char *when ) { CHECK( strstr( a->file->text.p, line ), "%s: no \"%s\" in\n%s", when, line, a->file->text.p ); };
    auto find = [&]( ItemKind kind, const char *name ) { for ( int i = 0; i < a->doc->items.count; ++i ) if ( a->doc->items[i].kind == kind && !strcmp( a->doc->items[i].name.p, name ) ) return i; return -1; };
    auto at = [&]( ItemKind kind, const char *name ) { const int i = find( kind, name ); CHECK( i >= 0, "no %s", name ); return to_screen( middle( item_rect( a->doc->items[max_of( i, 0 )] ) ) ); };
    auto add = [&]( ItemKind kind, const char *name, const char *unit, const char *value = "" )
    {
        click( head( kind ) );
        CHECK( a->adding, "the box for %s", name );
        type( name );
        press_key( KEY_TAB );
        type( unit );
        if ( *value ) { press_key( KEY_TAB ); type( value ); }
        enter();
        CHECK( !a->adding && find( kind, name ) >= 0 && !a->doc->errors, "%s: %s\n%s", name, a->doc->log.p, a->file->text.p );
    };

    CHECK( a->doc->leaf && find( ITEM_METHOD, "output" ) >= 0 && a->doc->items[find( ITEM_METHOD, "output" )].code == 1, "one of the project is shown from inside" );
    press_with( MOD_CTRL | MOD_SHIFT, 'N' );
    wait_doc();
    CHECK( a->doc->leaf && a->doc->untitled && !a->doc->errors && !a->doc->items.count, "a new one: %s", a->doc->log.p );
    for ( ItemKind k : { ITEM_SETTING, ITEM_INPUT, ITEM_OUTPUT, ITEM_STATE } ) CHECK( rect_has( g_canvas.view, head( k ) ), "each + is in sight" );
    picture( "leaf-empty" );
    add( ITEM_SETTING, "tau", "s", "0.5" );
    add( ITEM_INPUT, "u", "m" );
    add( ITEM_OUTPUT, "y", "m" );
    holds( "    output(u) {\n    }\n", "with its method" );

    // A state, whose start is checked against its unit.
    click( head( ITEM_STATE ) );
    type( "x" );
    press_key( KEY_TAB );
    type( "m" );
    press_key( KEY_TAB );
    type( "3 (s)" );
    enter();
    CHECK( a->adding && a->add_bad, "a time is no length" );
    picture( "leaf-state" );
    press_with( MOD_CTRL, 'A' );
    type( "0" );
    enter();
    CHECK( !a->adding && find( ITEM_STATE, "x" ) >= 0 && !a->doc->errors, "a state: %s\n%s", a->doc->log.p, a->file->text.p );
    holds( "        continuous x: double(m) = 0;\n", "a state" );
    holds( "    output() {\n    }\n\n    derivative(u) {\n    }\n", "its methods" );
    check_layout( a->doc );
    CHECK( find( ITEM_METHOD, "derivative" ) >= 0 && !a->doc->items[find( ITEM_METHOD, "derivative" )].code && a->doc->items[find( ITEM_SETTING, "tau" )].unused, "nothing is written yet" );
    click( at( ITEM_METHOD, "derivative" ) );
    CHECK( g_canvas.sel_item == find( ITEM_METHOD, "derivative" ), "a method can be selected" );
    picture( "leaf-method" );
    press_key( KEY_DELETE );
    CHECK( a->notice[0] && find( ITEM_METHOD, "derivative" ) >= 0, "but not deleted" );
    a->notice[0] = 0;
    click( at( ITEM_STATE, "x" ) );
    picture( "leaf-state-details" );
    click( box_at( ui_key( "finite", ui_key( "kind row" ) ) ) );
    wait_doc();
    CHECK( strstr( a->notice, "only so many values" ) && find( ITEM_STATE, "x" ) >= 0, "a length is not finite: %s", a->notice );
    holds( "continuous x: double(m) = 0;", "so it stays" );
    a->notice[0] = 0;
    press_key( KEY_F2 );
    press_with( MOD_CTRL, 'A' );
    type( "y" );
    enter();
    holds( "continuous y: double(m) = 0;", "a state may be called like an output" );
    press_with( MOD_CTRL, 'Z' );
    wait_doc();
    CHECK( find( ITEM_STATE, "x" ) >= 0, "undone" );

    // Saved, and in the editor.
    const V2 there = at( ITEM_METHOD, "derivative" );
    auto twice = [&]() { move( there ); for ( int i = 0; i < 2; ++i ) { button( EV_MOUSE_DOWN, MOUSE_LEFT ); button( EV_MOUSE_UP, MOUSE_LEFT ); } button( EV_DOUBLE_CLICK, MOUSE_LEFT ); settle(); };
    g_os.edited[0] = 0;
    twice();
    CHECK( !g_os.edited[0] && strstr( a->notice, "Save first" ), "not before it is saved: %s", a->notice );
    a->notice[0] = 0;
    snprintf( g_os.fake_save, sizeof g_os.fake_save, "%s", made );
    edit_source( a->file );
    wait_doc();
    CHECK( a->doc->leaf && !a->doc->untitled && !strcmp( a->doc->name.p, "Lag" ) && os_same_path( g_os.edited, made ) && !file_dirty( a->file ), "saved, then opened: %s, %s", g_os.edited, a->notice );
    g_os.edited[0] = 0;
    move( { -10, -10 } );
    twice();
    CHECK( os_same_path( g_os.edited, made ), "and with a double click" );
    std::string code = a->file->text.p;
    code.replace( code.find( "output() {\n" ), 11, "output() {\n        out.y = state.x;\n" );
    code.replace( code.find( "derivative(u) {\n" ), 16, "derivative(u) {\n        // in.u is the target\n        der.x = ( in.u - state.x ) / param.tau;\n" );
    write_text( made, code.c_str() );
    file_check( a->file, true );
    doc_request( a->path );
    wait_doc();
    CHECK( a->doc->items[find( ITEM_METHOD, "derivative" )].code == 2 && !a->doc->items[find( ITEM_SETTING, "tau" )].unused && !a->doc->items[find( ITEM_INPUT, "u" )].unused && a->doc->items[find( ITEM_OUTPUT, "y" )].in[0].wires, "what was written there shows here" );
    click( at( ITEM_STATE, "x" ) );
    picture( "leaf-written" );
    press_key( KEY_DELETE );
    CHECK( find( ITEM_STATE, "x" ) >= 0 && strstr( a->notice, "x is used in output()" ), "it is used: %s", a->notice );
    a->notice[0] = 0;
    press_key( KEY_F2 );
    press_with( MOD_CTRL, 'A' );
    type( "pos" );
    enter();
    holds( "der.pos = ( in.u - state.pos ) / param.tau;", "renamed in the code" );
    press_with( MOD_CTRL, 'S' );
    wait_doc();

    // And a composite can have it.
    doc_open( path, false );
    wait_doc();
    press_with( MOD_CTRL, 'N' );
    wait_doc();
    move( rect_mid( g_canvas.view ) );
    add_event( EV_TEXT )->text = ' ';
    app_frame();
    type( "lag" );
    enter();
    press_key( KEY_ENTER );
    wait_doc();
    CHECK( find( ITEM_BLOCK, "lag" ) >= 0 && !a->doc->items[find( ITEM_BLOCK, "lag" )].missing && a->doc->items[find( ITEM_BLOCK, "lag" )].states.count == 1, "as a block:\n%s", a->file->text.p );
    picture( "leaf-used" );
}

// A leaf that is missing, made from the composite that wants it.
static void test_leaf_in_place()
{
    App *a = &g_app;
    char dir[1100], top[1200], leaf[1200], second[1200], other[1200];
    snprintf( dir, sizeof dir, "%s/inplace", g_tmp );
    os_make_dir( dir );
    snprintf( top, sizeof top, "%s/Top.se", dir );
    snprintf( leaf, sizeof leaf, "%s/PitchDamper.se", dir );
    snprintf( second, sizeof second, "%s/Second.se", dir );
    snprintf( other, sizeof other, "%s/Late.se", dir );
    for ( const char *p : { "PitchDamper", "Second", "Late", "YawDamper", "Third" } ) remove( str_fmt( ui_arena(), "%s/%s.se", dir, p ).p );
    write_text( top, "package tmp.inplace;\n\nnode Top {\n    inputs { u: double(m); }\n    structure {\n        group \"g\" {\n            node one: PitchRate;\n        }\n    }\n}\n" );
    char rate[1200];
    snprintf( rate, sizeof rate, "%s/PitchRate.se", dir );
    write_text( rate, "package tmp.inplace;\nnode PitchRate {\n    inputs { u: double(m); }\n}\n" );
    doc_open( top, false );
    wait_doc();
    CHECK( a->doc->composite && !a->doc->unreadable && item( a->doc, "one" ) >= 0, "%s", a->doc->log.p );
    auto type = [&]( const char *s ) { for ( ; *s; ++s ) { add_event( EV_TEXT )->text = (u32)*s; app_frame(); } };
    auto listed = [&]( const char *name ) { for ( int i = 0; i < a->doc->catalog.count; ++i ) if ( !strcmp( a->doc->catalog[i].name.p, name ) ) return true; return false; };
    auto offers = [&]( const char *typed ) { snprintf( a->find, sizeof a->find, "%s", typed ); return leaf_wanted( a->doc, typed ); };
    auto look = [&]( const char *typed ) { add_event( EV_TEXT )->text = ' '; app_frame(); type( typed ); app_frame(); };
    auto enter = [&]() { press_key( KEY_ENTER ); wait_doc(); };
    const V2 empty = { g_canvas.view.x0 + 60, g_canvas.view.y1 - 60 };
    const int others = unsaved();
    const Str before = a->file->text;

    // When it is offered.
    CHECK( str_eq( offers( "pitchDamper" ), str( "PitchDamper" ) ) && str_eq( offers( "Pitch" ), str( "Pitch" ) ), "a name nothing has" );
    for ( const char *no : { "", "sum", "PITCHRATE", "top", "3d", "_x", "a b", "se.math", "math-x" } ) CHECK( !offers( no ).n, "not for \"%s\"", no );
    a->find[0] = 0;

    // What is found comes first, and the new one is below it.
    move( empty );
    look( "pitch" );
    picture( "in-place-both" );
    enter();
    CHECK( item( a->doc, "pitchRate" ) >= 0 && !file_named( str_fmt( ui_arena(), "%s/Pitch.se", dir ).p ), "Enter takes what there is" );
    enter();
    press_with( MOD_CTRL, 'Z' );
    wait_doc();
    CHECK( str_eq( a->file->text, before ), "undone" );

    move( empty );
    look( "pitchDamper" );
    picture( "in-place-offer" );
    enter();
    const WorkFile *made = file_named( leaf );
    CHECK( made && made->unwritten && !strcmp( made->text.p, "package tmp.inplace;\n\nnode PitchDamper {\n}\n" ) && !os_file_stamp( leaf ), "made, and not on the disk: %s", a->notice );
    CHECK( item( a->doc, "pitchDamper" ) >= 0 && !a->doc->items[item( a->doc, "pitchDamper" )].missing && !a->doc->errors && listed( "PitchDamper" ), "with its block: %s\n%s", a->doc->log.p, a->file->text.p );
    CHECK( strstr( a->file->text.p, "node pitchDamper: PitchDamper;" ) && !strstr( a->file->text.p, "use " ) && a->naming, "whose name is next" );
    CHECK( unsaved() == others + 2, "two files to save" );
    picture( "in-place-made" );
    enter();
    CHECK( has_changes( a->doc->items[item( a->doc, "pitchDamper" )].path.p ), "its source button saves first" );

    // One step back takes the file away too, and one forward brings both.
    press_with( MOD_CTRL, 'Z' );
    wait_doc();
    CHECK( str_eq( a->file->text, before ) && !file_named( leaf ) && !listed( "PitchDamper" ) && unsaved() == others, "undone, there is nothing to save" );
    press_with( MOD_CTRL, 'Y' );
    wait_doc();
    CHECK( file_named( leaf ) == made && listed( "PitchDamper" ) && !a->doc->items[item( a->doc, "pitchDamper" )].missing, "redone" );

    // Opened from its block, and given an input. It is then somebody's work, which undo leaves.
    doc_open( leaf, true );
    wait_doc();
    CHECK( a->doc->leaf && !a->doc->errors && !strcmp( a->doc->name.p, "PitchDamper" ), "it opens: %s", a->doc->log.p );
    CHECK( write_member( { ITEM_INPUT, "q", "rad/s" }, -1, false ) && ( wait_doc(), write_member( { ITEM_OUTPUT, "y", "m" }, -1, false ) ), "ports" );
    wait_doc();
    go_back();
    wait_doc();
    CHECK( a->doc->items[item( a->doc, "pitchDamper" )].in.count == 1 && a->doc->items[item( a->doc, "pitchDamper" )].out.count == 1, "and they are on the block" );
    picture( "in-place-ports" );
    press_with( MOD_CTRL, 'Z' );
    wait_doc();
    CHECK( file_named( leaf ) && file_named( leaf )->undo.count == 2 && listed( "PitchDamper" ), "work is not thrown away" );

    // Saving a composite without it leaves it alone; with it, both are written.
    press_with( MOD_CTRL, 'S' );
    CHECK( !os_file_stamp( leaf ), "not needed, not written" );
    press_with( MOD_CTRL, 'Y' );
    wait_doc();
    press_with( MOD_CTRL, 'S' );
    wait_doc();
    CHECK( os_file_stamp( leaf ) && str_eq( text_on_disk( leaf ), file_named( leaf )->text ) && strstr( text_on_disk( top ).p, "PitchDamper" ) && unsaved() == others && !file_named( leaf )->unwritten, "saved together: %s", a->notice );
    press_with( MOD_CTRL, 'Z' );
    wait_doc();
    CHECK( os_file_stamp( leaf ) && file_named( leaf ) && listed( "PitchDamper" ), "a file is not deleted by undo" );
    press_with( MOD_CTRL, 'Y' );
    wait_doc();

    // One that came about in the meantime.
    NewBlock b = {};
    snprintf( b.type, sizeof b.type, "Late" );
    b.fresh = true;
    write_text( other, "package tmp.inplace;\nnode Late { }\n" );
    const Str as_was = a->file->text;
    write_leaf( b, {}, -1 );
    CHECK( strstr( a->notice, "Late.se beside this composite already" ) && str_eq( a->file->text, as_was ) && !file_named( other ), "%s", a->notice );
    a->notice[0] = 0;

    // From one with no folder: it is saved first. Cancel, and nothing has happened.
    press_with( MOD_CTRL, 'N' );
    wait_doc();
    CHECK( a->doc->untitled, "a new composite" );
    snprintf( leaf, sizeof leaf, "%s/YawDamper.se", dir );
    g_os.fake_save[0] = 0;
    move( rect_mid( g_canvas.view ) );
    look( "YawDamper" );
    picture( "in-place-untitled" );
    enter();
    CHECK( a->doc->untitled && !a->doc->items.count && !a->add_due && !file_named( leaf ), "cancelled" );
    snprintf( g_os.fake_save, sizeof g_os.fake_save, "%s", second );
    look( "YawDamper" );
    enter();
    app_frame();
    wait_doc();
    CHECK( !a->doc->untitled && !strcmp( a->doc->name.p, "Second" ) && item( a->doc, "yawDamper" ) >= 0 && !a->doc->items[item( a->doc, "yawDamper" )].missing && !a->doc->errors, "%s%s\n%s", a->notice, a->doc->log.p, a->file->text.p );
    CHECK( file_named( leaf ) && strstr( file_named( leaf )->text.p, "package tmp.inplace;" ) && !strstr( a->file->text.p, "use " ), "in its package" );
    enter();
    // Its source, from the block: the editor needs a file to open, and only that one is written.
    g_os.edited[0] = 0;
    click( item_at( "yawDamper" ) );
    settle();
    click( box_at( ui_key( "Save and edit source", ui_key( "open row" ) ) ) );
    settle();
    CHECK( os_same_path( g_os.edited, leaf ) && os_file_stamp( leaf ) && file_dirty( a->file ), "saved, then opened: \"%s\" %s", g_os.edited, a->notice );
    remove( leaf );
    file_named( leaf )->saved = {};         // as if it had not been, for what comes next
    file_named( leaf )->unwritten = true;

    // A composite with no file of its own that has a leaf with none either.
    press_with( MOD_CTRL, 'N' );
    wait_doc();
    move( rect_mid( g_canvas.view ) );
    look( "YawDamper" );
    CHECK( !leaf_wanted( a->doc, a->find ).n, "it is there now" );
    enter();
    enter();
    char third[1200];
    snprintf( third, sizeof third, "%s/Third.se", dir );
    snprintf( g_os.fake_save, sizeof g_os.fake_save, "%s", third );
    press_with( MOD_CTRL, 'S' );
    wait_doc();
    CHECK( os_file_stamp( third ) && os_file_stamp( leaf ) && !a->doc->errors, "both are written by a first save: %s%s", a->notice, a->doc->log.p );
}

static void test_blocks()
{
    App *a = &g_app;
    char path[1200];
    snprintf( path, sizeof path, "%s/Blocks.se", g_tmp );
    write_text( path,
        "package tmp;\n"
        "node Blocks {\n"
        "    inputs { u: double(m); }\n"
        "    outputs { y: double(m*s); }\n"
        "    structure {\n"
        "        group \"G\" {\n"
        "            node one: se.math.Sum (m);\n"
        "        }\n"
        "        node far: se.math.Sum (m);\n"
        "\n"
        "        self.u --> one.a, one.b;\n"
        "        one --> far.a;\n"
        "    }\n"
        "}\n" );
    doc_open( path, false );
    wait_doc();
    press_key( 'F' );
    const Str original = a->file->text;
    auto holds = [&]( const char *line, const char *when ) { CHECK( strstr( a->file->text.p, line ), "%s: no \"%s\" in\n%s", when, line, a->file->text.p ); };
    auto lacks = [&]( const char *line, const char *when ) { CHECK( !strstr( a->file->text.p, line ), "%s: \"%s\" in\n%s", when, line, a->file->text.p ); };
    auto type = [&]( const char *s ) { for ( ; *s; ++s ) { add_event( EV_TEXT )->text = (u32)*s; app_frame(); } };
    auto undo = [&]() { press_with( MOD_CTRL, 'Z' ); wait_doc(); };
    auto enter = [&]() { press_key( KEY_ENTER ); wait_doc(); };
    auto entry = [&]( const char *name ) { for ( int i = 0; i < a->doc->catalog.count; ++i ) if ( !strcmp( a->doc->catalog[i].name.p, name ) ) return box_at( ui_key( a->doc->catalog[i].path.p, 77 ) ); return V2{}; };
    snprintf( a->filter, sizeof a->filter, "Integr" );
    settle();

    // A click in the list says what a node is, and leaves the drawing alone.
    click( item_at( "one" ) );
    click( entry( "Integrator" ) );
    app_frame();
    CHECK( a->peek && !strcmp( a->peek->self.name.p, "Integrator" ) && a->peek->self.in.count && a->peek->self.states.count, "read about" );
    CHECK( !strcmp( a->doc->name.p, "Blocks" ) && !a->loading && g_canvas.sel_item < 0, "with the drawing as it was" );
    // More on Linux, where the files may be on a Windows disk, as they are under WSL.
    CHECK( a->peek->load_ms < ( strcmp( OS_PLATFORM, "linux" ) ? 30 : 120 ), "at once: %g ms", a->peek->load_ms );
    settle();
    picture( "peek" );
    click( item_at( "one" ) );
    app_frame();
    CHECK( !a->peek && g_canvas.sel_item == item( a->doc, "one" ), "until something else is picked" );
    click( entry( "Integrator" ) );
    app_frame();
    press_key( KEY_ESC );
    app_frame();
    CHECK( !a->peek, "or Esc" );
    click( entry( "Integrator" ) );
    app_frame();
    click( to_screen( { a->doc->frame.x0 - 3, a->doc->frame.y0 - 1 } ) );
    app_frame();
    CHECK( !a->peek, "or a click on nothing" );
    // Two clicks open it, and so does the button.
    click( entry( "Integrator" ) );
    button( EV_MOUSE_DOWN, MOUSE_LEFT );
    add_event( EV_DOUBLE_CLICK );
    app_frame();
    button( EV_MOUSE_UP, MOUSE_LEFT );
    wait_doc();
    CHECK( !strcmp( a->doc->name.p, "Integrator" ) && !a->peek, "opened: %s", a->doc->name.p );
    press_key( KEY_BACKSPACE );
    wait_doc();
    CHECK( !strcmp( a->doc->name.p, "Blocks" ), "back" );
    click( entry( "Integrator" ) );
    settle();
    click( box_at( ui_key( "Open", ui_key( "open row" ) ) ) );
    wait_doc();
    CHECK( !strcmp( a->doc->name.p, "Integrator" ), "by the button: %s", a->doc->name.p );
    press_key( KEY_BACKSPACE );
    wait_doc();
    press_key( 'F' );
    settle();

    // From the list onto empty canvas. Nothing says its units.
    V2 one = to_screen( block_xy( "one" ) ), free = to_screen( { a->doc->frame.x1 + 4, a->doc->frame.y0 + 3 } ), was = block_xy( "one" );
    drag_to( entry( "Integrator" ), free );
    CHECK( a->holding && g_canvas.ghost.n, "in the hand" );
    picture( "block-held" );
    V2 corner = g_canvas.ghost_at;
    let_go();
    holds( "\nuse se.sig.ct;\n", "from the list" );
    holds( "        node far: se.math.Sum (m);\n        node integrator: ct.Integrator;\n", "from the list" );
    holds( "    layout {", "and everything's place" );
    CHECK( item( a->doc, "integrator" ) >= 0 && block_xy( "integrator" ).x == corner.x && block_xy( "integrator" ).y == corner.y, "where it was let go" );
    CHECK( block_xy( "one" ).x == was.x && block_xy( "one" ).y == was.y, "the others where they were" );
    CHECK( a->naming && g_canvas.sel_item == item( a->doc, "integrator" ) && a->file->undo.count == 1, "its name is next" );
    CHECK( a->doc->units_due == 1 && !strcmp( a->doc->items[g_canvas.sel_item].units.p, "needs units" ), "it needs units" );
    picture( "block-naming" );
    // Its name, typed over.
    type( "far" );
    CHECK( name_taken(), "another's name" );
    picture( "block-taken" );
    press_key( KEY_ENTER );
    CHECK( a->naming, "which it does not take" );
    press_with( MOD_CTRL, 'A' );
    type( "total" );
    enter();
    holds( "        node total: ct.Integrator;\n", "named" );
    lacks( "integrator", "named" );
    CHECK( !a->naming && !g_ui.focus && g_canvas.sel_item == item( a->doc, "total" ) && a->file->undo.count == 2, "and still selected" );
    picture( "block-due" );

    // The first wire settles the units, in the same step.
    press_key( KEY_ESC );
    press_key( 'F' );
    Str before = a->file->text;
    const char *in = "x", *out = "y";
    drag_to( port_at( "far", "y", true ), port_at( "total", in, false ) );
    CHECK( hand_fits( a->doc, g_canvas.wire_drop ), "open units fit anything" );
    let_go();
    holds( "        node total: ct.Integrator (m);\n", "its first wire" );
    holds( "        far --> total", "its first wire" );
    CHECK( !a->doc->units_due && !a->doc->wires[a->doc->wires.count - 1].bad_units, "settled" );
    undo();
    CHECK( str_eq( a->file->text, before ), "undone with the wire:\n%s", a->file->text.p );
    drag_to( port_at( "total", out, true ), item_at( "y" ) );
    let_go();
    holds( "        node total: ct.Integrator (m);\n", "from what comes out" );
    undo();

    // A name lost to a click elsewhere counts, one that Esc ends does not.
    click( item_at( "far" ) );
    press_key( KEY_F2 );
    CHECK( a->naming, "F2" );
    type( "nearby" );
    press_key( KEY_ESC );
    CHECK( !a->naming && str_eq( a->file->text, before ) && g_canvas.sel_item == item( a->doc, "far" ), "Esc" );
    press_key( KEY_F2 );
    type( "nearby" );
    drag_to( port_at( "far", "y", true ), port_at( "total", in, false ) );      // at once, to a wire
    CHECK( canvas_wiring(), "the wire is not lost for it" );
    let_go();
    holds( "        node nearby: se.math.Sum (m);\n", "after the wire" );
    holds( "        one --> nearby.a;\n", "in its wires" );
    holds( "        nearby --> total", "and the new one" );
    holds( "        nearby ", "and its place" );
    undo();
    undo();
    CHECK( str_eq( a->file->text, before ), "two steps:\n%s", a->file->text.p );

    // Units by hand.
    click( item_at( "total" ) );
    click( box_at( ui_key( "units" ) ) );
    type( "furlong" );
    press_key( KEY_ENTER );
    CHECK( g_units.bad && str_eq( a->file->text, before ), "no such unit" );
    picture( "block-units" );
    click( box_at( ui_key( "units" ) ) );
    press_with( MOD_CTRL, 'A' );
    type( "1/s" );
    enter();
    holds( "        node total: ct.Integrator (1/s);\n", "typed" );
    undo();
    CHECK( str_eq( a->file->text, before ), "undone" );

    // Space, part of a name, Enter: into the group under the mouse.
    press_key( KEY_ESC );
    move( to_screen( { a->doc->groups[0].x + a->doc->groups[0].w - 0.5f, a->doc->groups[0].y + a->doc->groups[0].h - 0.4f } ) );
    add_event( EV_TEXT )->text = ' ';
    app_frame();
    settle();
    CHECK( a->finding && !a->find[0], "Space opens it: \"%s\"", a->find );
    picture( "find-all" );
    type( "limit" );
    settle();
    type( " z" );
    CHECK( a->finding && str_eq( a->file->text, before ), "nothing by that name, which is none" );
    press_key( KEY_ENTER );
    CHECK( a->finding, "and nothing to take" );
    press_with( MOD_CTRL, 'A' );
    type( "scal" );
    settle();
    picture( "find-some" );
    enter();
    CHECK( !a->finding && a->naming, "taken" );
    enter();
    holds( "            node one: se.math.Sum (m);\n            node scale: math.Scale;\n", "in the group" );
    holds( "use se.math;\n", "with its use" );
    CHECK( !strcmp( a->doc->items[item( a->doc, "scale" )].units.p, "needs units" ), "both units" );
    // One of its two units: not in the text until the other is there.
    const char *into = "v";
    press_key( KEY_ESC );
    press_key( 'F' );
    drag_to( item_at( "u" ), port_at( "scale", into, false ) );
    let_go();
    holds( "node scale: math.Scale;\n", "one of two" );
    CHECK( !strcmp( a->doc->items[item( a->doc, "scale" )].units.p, "(m, ?)" ) && a->doc->units_due == 2, "%s", a->doc->items[item( a->doc, "scale" )].units.p );
    picture( "block-half" );
    click( item_at( "scale" ) );
    picture( "block-half-details" );
    undo();
    undo();
    CHECK( str_eq( a->file->text, before ), "gone again:\n%s", a->file->text.p );
    add_event( EV_TEXT )->text = ' ';
    app_frame();
    press_key( KEY_ESC );
    CHECK( !a->finding && !g_ui.focus, "Esc closes it" );
    add_event( EV_TEXT )->text = ' ';
    app_frame();
    settle();
    click( to_screen( { a->doc->frame.x0 - 3, a->doc->frame.y0 - 1 } ) );
    CHECK( !a->finding && str_eq( a->file->text, before ), "and so does a click elsewhere" );

    // Esc while it is held, and let go over the panel it came from.
    drag_to( entry( "Integrator" ), free );
    press_key( KEY_ESC );
    CHECK( !a->holding, "Esc" );
    g_os.fake_mouse = free + V2{ 5, 5 };
    app_frame();
    CHECK( !a->holding, "it does not come back" );
    let_go();
    drag_to( entry( "Integrator" ), entry( "Integrator" ) + V2{ 12, 30 } );
    let_go();
    CHECK( str_eq( a->file->text, before ) && !strcmp( a->doc->name.p, "Blocks" ), "nothing came of either" );

    // Fewer: one, then several, wires and places with them.
    click( item_at( "one" ) );
    press_key( KEY_DELETE );
    wait_doc();
    lacks( "one", "deleted" );
    lacks( "self.u", "with its wires" );
    CHECK( block_xy( "far" ).x == a->doc->items[item( a->doc, "far" )].x && a->doc->wires.count == 0 && g_canvas.sel_item < 0, "the rest stays" );
    undo();
    CHECK( str_eq( a->file->text, before ), "undone in one step:\n%s", a->file->text.p );
    click( item_at( "one" ) );
    g_os.fake_mods = MOD_CTRL;
    click( item_at( "far" ) );
    click( item_at( "total" ) );
    g_os.fake_mods = 0;
    CHECK( g_canvas.many.count == 3, "three" );
    press_key( KEY_DELETE );
    wait_doc();
    lacks( "        node ", "all deleted" );
    undo();
    CHECK( str_eq( a->file->text, before ), "undone in one step:\n%s", a->file->text.p );
    click( item_at( "u" ) );
    press_key( KEY_DELETE );
    wait_doc();
    CHECK( !a->notice[0] && !strstr( a->file->text.p, "inputs {" ), "an input" );
    undo();
    undo();
    undo();
    CHECK( str_eq( a->file->text, original ), "all the way back:\n%s", a->file->text.p );
    a->filter[0] = 0;

    // Into one with nothing in it.
    snprintf( path, sizeof path, "%s/Empty.se", g_tmp );
    write_text( path, "package tmp;\nnode Empty { structure {} }\n" );
    doc_open( path, false );
    wait_doc();
    move( rect_mid( g_canvas.view ) );
    add_event( EV_TEXT )->text = ' ';
    app_frame();
    type( "sum" );
    enter();
    enter();
    CHECK( item( a->doc, "sum" ) >= 0, "the first one:\n%s", a->file->text.p );
    CHECK( !g_ui.tip_open, "no card over it" );
    // The same again without moving: beside it, not over it.
    add_event( EV_TEXT )->text = ' ';
    app_frame();
    type( "sum" );
    enter();
    enter();
    V2 first = block_xy( "sum" ), second = block_xy( "sum2" );
    CHECK( second.x > first.x && second.y > first.y, "both can be seen" );
    // One that has this one in it would go round in a circle.
    snprintf( path, sizeof path, "%s/Outer.se", g_tmp );
    write_text( path, "package tmp;\nnode Outer { structure { node e: Empty; } }\n" );
    press_key( KEY_F5 );
    wait_doc();
    add_event( EV_TEXT )->text = ' ';
    app_frame();
    type( "outer" );
    enter();
    CHECK( strstr( a->notice, "Outer has Empty inside it" ) && !strstr( a->file->text.p, "Outer" ), "%s\n%s", a->notice, a->file->text.p );
    a->notice[0] = 0;
    remove( path );
}
// Groups by hand: around what is selected, their titles, and away again.
static void test_groups()
{
    App *a = &g_app;
    char path[1200];
    snprintf( path, sizeof path, "%s/Groups.se", g_tmp );
    write_text( path,
        "package tmp;\n"
        "node Groups {\n"
        "    inputs { u: double(m); }\n"
        "    outputs { y: double(m); }\n"
        "    structure {\n"
        "        node one: se.math.Sum (m);\n"
        "        node two: se.math.Sum (m);\n"
        "        node three: se.math.Sum (m);\n"
        "\n"
        "        self.u --> one.a, one.b, two.b, three.b;\n"
        "        one --> two.a;\n"
        "        two --> three.a;\n"
        "        three --> self.y;\n"
        "    }\n"
        "}\n" );
    doc_open( path, false );
    wait_doc();
    press_key( 'F' );
    const Str original = a->file->text;
    auto holds = [&]( const char *line, const char *when ) { CHECK( strstr( a->file->text.p, line ), "%s: no \"%s\" in\n%s", when, line, a->file->text.p ); };
    auto lacks = [&]( const char *line, const char *when ) { CHECK( !strstr( a->file->text.p, line ), "%s: \"%s\" in\n%s", when, line, a->file->text.p ); };
    auto type = [&]( const char *s ) { for ( ; *s; ++s ) { add_event( EV_TEXT )->text = (u32)*s; app_frame(); } };
    auto undo = [&]() { press_with( MOD_CTRL, 'Z' ); wait_doc(); };
    auto enter = [&]() { press_key( KEY_ENTER ); wait_doc(); };
    auto pick = [&]( std::initializer_list<const char *> list )
    {
        press_key( KEY_ESC );
        g_os.fake_mods = MOD_CTRL;
        for ( const char *s : list ) click( item_at( s ) );
        g_os.fake_mods = 0;
    };
    auto row = [&]( const char *label ) { return box_at( ui_key( label, ui_key( "group row" ) ) ); };
    auto title = [&]( int g ) { return to_screen( { a->doc->groups[g].x + 1.2f, a->doc->groups[g].y + 0.9f } ); };

    press_key( KEY_ESC );
    press_with( MOD_CTRL, 'G' );
    CHECK( strstr( a->notice, "Select the blocks" ) && str_eq( a->file->text, original ), "nothing selected: %s", a->notice );
    a->notice[0] = 0;
    settle();

    // Two blocks, and the title typed right away.
    const V2 was = block_xy( "three" );
    pick( { "one", "two" } );
    settle();
    picture( "group-many" );
    press_with( MOD_CTRL, 'G' );
    wait_doc();
    CHECK( a->doc->groups.count == 1 && a->naming && g_canvas.sel_group == 0, "made, selected, and its title is next" );
    holds( "        group \"Group\" {\n            node one: se.math.Sum (m);\n            node two: se.math.Sum (m);\n        }\n", "made" );
    holds( "    layout {", "and everything's place" );
    CHECK( block_xy( "three" ).x == was.x && block_xy( "three" ).y == was.y, "nothing moves" );
    picture( "group-naming" );
    type( "Front, \"half\"" );
    enter();
    holds( "group \"Front, \\\"half\\\"\" {", "named" );
    CHECK( !a->naming && !g_ui.focus && g_canvas.sel_group == 0 && a->file->undo.count == 2, "and still selected" );
    settle();
    picture( "group-made" );
    const Str named = a->file->text;

    // Another title: F2, the button, no title, Esc.
    press_key( KEY_F2 );
    CHECK( a->naming, "F2" );
    press_with( MOD_CTRL, 'A' );
    type( " " );
    CHECK( name_wrong(), "only a space" );
    press_key( KEY_ENTER );
    CHECK( a->naming, "is no title" );
    press_key( KEY_ESC );
    CHECK( !a->naming && str_eq( a->file->text, named ) && g_canvas.sel_group == 0, "Esc" );
    click( row( "Rename" ) );
    CHECK( a->naming, "the button" );
    type( "Front" );
    enter();
    holds( "group \"Front\" {", "renamed" );

    // One inside it, and one around it.
    pick( { "one" } );
    press_with( MOD_CTRL, 'G' );
    wait_doc();
    CHECK( a->doc->groups.count == 2 && a->doc->groups[g_canvas.sel_group].parent == 0, "inside" );
    type( "Front" );
    enter();
    CHECK( g_canvas.sel_group == 1 && !strcmp( a->doc->groups[1].label.p, "Front" ), "the same title further in, and it is that one that is selected" );
    undo();
    undo();
    click( title( 0 ) );
    CHECK( g_canvas.sel_group == 0, "by its title" );
    press_with( MOD_CTRL, 'G' );
    wait_doc();
    holds( "        group \"Group\" {\n            group \"Front\" {\n                node one", "around it" );
    CHECK( g_canvas.sel_group == 0 && a->doc->groups[1].parent == 0, "the outer one" );
    press_key( KEY_ESC );
    undo();

    // A title that the one beside it has.
    pick( { "three" } );
    press_with( MOD_CTRL, 'G' );
    wait_doc();
    type( "Front" );
    CHECK( name_taken(), "taken" );
    picture( "group-taken" );
    press_key( KEY_ENTER );
    CHECK( a->naming, "which it does not take" );
    press_key( KEY_ESC );
    undo();

    // Away: the button, the keys, Delete. The blocks stay, and are what is selected.
    const Str before = a->file->text;
    click( title( 0 ) );
    click( row( "Ungroup" ) );
    wait_doc();
    lacks( "group", "by the button" );
    CHECK( g_canvas.many.count == 2 && a->doc->items.count == 5 && a->doc->wires.count == 7, "the blocks stay" );
    CHECK( block_xy( "three" ).x == was.x && block_xy( "three" ).y == was.y, "where they were" );
    click( row( "Group" ) );
    wait_doc();
    holds( "group \"Group\" {", "and again" );
    press_key( KEY_ESC );
    press_with( MOD_CTRL | MOD_SHIFT, 'G' );
    wait_doc();
    lacks( "group", "by the keys" );
    undo();
    undo();
    undo();
    CHECK( str_eq( a->file->text, before ), "undone:\n%s", a->file->text.p );
    click( title( 0 ) );
    press_key( KEY_DELETE );
    wait_doc();
    lacks( "group", "by Delete" );
    holds( "node one: se.math.Sum (m);\n", "by Delete" );
    undo();

    // One with nothing left in it is not drawn, but Details has it.
    pick( { "one", "two" } );
    press_key( KEY_DELETE );
    wait_doc();
    CHECK( a->doc->groups.count == 1 && !a->doc->groups[0].w, "empty" );
    press_key( KEY_ESC );
    settle();
    click( box_at( ui_key( "group", 1 ) ) );
    CHECK( g_canvas.sel_group == 0, "from the list" );
    press_key( KEY_DELETE );
    wait_doc();
    CHECK( a->doc->groups.count == 0, "gone:\n%s", a->file->text.p );
    while ( a->file->undo.count ) undo();
    CHECK( str_eq( a->file->text, original ), "all the way back:\n%s", a->file->text.p );
}
// Into a group and out of one by dragging, and copies with Ctrl.
static void test_drops()
{
    App *a = &g_app;
    char path[1200];
    snprintf( path, sizeof path, "%s/Drops.se", g_tmp );
    write_text( path,
        "package tmp;\n"
        "node Drops {\n"
        "    inputs { u: double(m); }\n"
        "    outputs { y: double(m); }\n"
        "    structure {\n"
        "        group \"Front\" {\n"
        "            // The first.\n"
        "            node one: se.math.Sum (m);\n"
        "            node two: se.math.Sum (m);\n"
        "        }\n\n"
        "        group \"Back\" {\n"
        "            node three: se.math.Sum (m);\n"
        "        }\n\n"
        "        node four: se.math.Scale (m, -) { k = 3 (-); };\n\n"
        "        self.u --> one.a, one.b, two.b, three.b;\n"
        "        one --> two.a;\n"
        "        two --> three.a;\n"
        "        three --> four --> self.y;\n"
        "    }\n\n"
        "    layout {\n"
        "        one   at  0,  0;\n"
        "        two   at 14,  0;\n"
        "        three at 34,  0;\n"
        "        four  at 14, 18;\n"
        "    }\n"
        "}\n" );
    doc_open( path, false );
    wait_doc();
    press_key( 'F' );
    settle();
    const Str original = a->file->text;
    auto holds = [&]( const char *line, const char *when ) { CHECK( strstr( a->file->text.p, line ), "%s: no \"%s\" in\n%s", when, line, a->file->text.p ); };
    auto lacks = [&]( const char *line, const char *when ) { CHECK( !strstr( a->file->text.p, line ), "%s: \"%s\" in\n%s", when, line, a->file->text.p ); };
    auto undo = [&]() { press_with( MOD_CTRL, 'Z' ); wait_doc(); settle(); };
    auto group = [&]( const char *title ) { for ( int g = 0; g < a->doc->groups.count; ++g ) if ( !strcmp( a->doc->groups[g].label.p, title ) ) return g; return -1; };
    auto box = [&]( const char *title ) { return group_rect( a->doc->groups[group( title )] ); };
    auto same = [&]( Rect p, Rect q ) { return p.x0 == q.x0 && p.y0 == q.y0 && p.x1 == q.x1 && p.y1 == q.y1; };
    auto home = [&]( const char *name ) { const int g = a->doc->items[item( a->doc, name )].group; return g < 0 ? "" : a->doc->groups[g].label.p; };
    // By a spot on it that is no port, setting or name: the header, near the right.
    auto grip = [&]( const char *name ) { const Rect r = item_rect( a->doc->items[item( a->doc, name )] ); return to_screen( { r.x1 - 0.7f, r.y0 + 0.5f } ); };
    auto by = [&]( float x, float y ) { return V2{ x, y } * unit_px( g_canvas.cam.zoom ); };

    // Out of its group: the box holds still, the mouse decides, one step.
    const Rect front = box( "Front" );
    drag_to( grip( "two" ), grip( "two" ) + by( 0, 5 ) );
    CHECK( canvas_moving() && same( box( "Front" ), front ), "the box holds still" );
    CHECK( g_canvas.drop_new == !rect_has( front, to_world( g_ui.mouse ) ), "the mouse decides" );
    button( EV_MOUSE_UP, MOUSE_LEFT );
    wait_doc();
    undo();
    drag_to( grip( "two" ), grip( "two" ) + by( 0, 10 ) );
    CHECK( same( box( "Front" ), front ) && g_canvas.drop_new && g_canvas.drop_group < 0, "out of it" );
    CHECK( !strcmp( drop_words( a->doc ).p, "out of Front" ) && !a->doc->items[item( a->doc, "two" )].overlaps, "said: %s", drop_words( a->doc ).p );
    settle();
    picture( "drop-out" );
    let_go();
    settle();
    CHECK( !*home( "two" ) && !strcmp( home( "one" ), "Front" ) && block_xy( "two" ).y == 10 && a->file->undo.count == 1, "it left:\n%s", a->file->text.p );
    CHECK( rect_w( box( "Front" ) ) < rect_w( front ), "and the box fits what is left" );
    CHECK( !strcmp( edit_name( a->file->undo[0] ), "moving two out of Front" ), "%s", edit_name( a->file->undo[0] ) );
    picture( "drop-left" );
    undo();
    CHECK( str_eq( a->file->text, original ), "one step:\n%s", a->file->text.p );

    // A little, with the mouse still inside: it stays, and the box fits it.
    drag_to( grip( "two" ), grip( "two" ) + by( 1, 0 ) );
    CHECK( !g_canvas.drop_new && !drop_words( a->doc ).n, "still inside" );
    let_go();
    settle();
    CHECK( !strcmp( home( "two" ), "Front" ) && box( "Front" ).x1 == front.x1 + 1 && a->file->undo[0].kind == EDIT_MOVE, "the box is one wider" );
    undo();

    // Into another. Esc on the way puts it back.
    const V2 to = to_screen( { box( "Back" ).x0 + 3, box( "Back" ).y1 - 1 } );
    for ( int k = 0; k < 2; ++k )
    {
        drag_to( grip( "two" ), to );
        CHECK( g_canvas.drop_new && g_canvas.drop_group == group( "Back" ) && !strcmp( drop_words( a->doc ).p, "into Back" ), "into: %s", drop_words( a->doc ).p );
        settle();
        if ( !k ) picture( "drop-into" );
        if ( !k ) { press_key( KEY_ESC ); button( EV_MOUSE_UP, MOUSE_LEFT ); wait_doc(); settle(); CHECK( str_eq( a->file->text, original ) && !strcmp( home( "two" ), "Front" ) && same( box( "Front" ), front ), "Esc" ); }
    }
    let_go();
    settle();
    CHECK( !strcmp( home( "two" ), "Back" ) && a->file->undo.count == 1 && a->doc->wires.count == 8, "it joined:\n%s", a->file->text.p );
    holds( "            node three: se.math.Sum (m);\n            node two: se.math.Sum (m);\n        }\n", "joined" );
    undo();

    // The only one of a group out, and the empty box is gone.
    drag_to( grip( "three" ), grip( "three" ) + by( 0, 14 ) );
    let_go();
    CHECK( group( "Back" ) < 0 && !*home( "three" ), "no empty box:\n%s", a->file->text.p );
    undo();

    // A group by its title keeps its blocks, over another too.
    drag_to( to_screen( { front.x0 + 1.2f, front.y0 + 0.9f } ), to_screen( { box( "Back" ).x0 + 1.2f, box( "Back" ).y0 + 3 } ) );
    CHECK( canvas_moving() && !g_canvas.drop_new, "by its title" );
    let_go();
    CHECK( !strcmp( home( "one" ), "Front" ) && !strcmp( home( "two" ), "Front" ) && a->doc->groups[group( "Front" )].parent < 0 && a->file->undo[0].kind == EDIT_MOVE, "it keeps them" );
    undo();

    // All of a group and one more: the group goes in whole.
    press_key( KEY_ESC );
    g_os.fake_mods = MOD_CTRL;
    for ( const char *s : { "one", "two" } ) click( grip( s ) );
    g_os.fake_mods = 0;
    drag_to( grip( "two" ), to );
    CHECK( g_canvas.drop_group == group( "Back" ) && !a->doc->held[group( "Front" )], "whole" );
    settle();
    picture( "drop-whole" );
    let_go();
    CHECK( a->doc->groups[group( "Front" )].parent == group( "Back" ) && g_canvas.many.count == 2, "in it:\n%s", a->file->text.p );
    undo();
    CHECK( str_eq( a->file->text, original ), "undone" );
    press_key( KEY_ESC );

    // A copy: the block stays, nothing is wired to the new one, and it is what is selected.
    const V2 was = block_xy( "four" );
    g_os.fake_mods = MOD_CTRL;
    drag_to( grip( "four" ), to );
    g_os.fake_mods = 0;
    CHECK( canvas_copying() && block_xy( "four" ).x == was.x && !strcmp( drop_words( a->doc ).p, "a copy of four, into Back" ), "in the hand: %s", drop_words( a->doc ).p );
    settle();
    picture( "copy-into" );
    let_go();
    settle();
    holds( "            node four2: se.math.Scale (m, -) { k = 3 (-); };\n", "copied" );
    CHECK( !strcmp( home( "four2" ), "Back" ) && !*home( "four" ) && a->doc->wires.count == 8 && a->file->undo.count == 1, "one step" );
    CHECK( g_canvas.sel_item == item( a->doc, "four2" ) && a->doc->items[g_canvas.sel_item].raised, "selected" );
    CHECK( block_xy( "four" ).x == was.x && block_xy( "four" ).y == was.y && ( block_xy( "four2" ).x != was.x || block_xy( "four2" ).y != was.y ), "where it was put" );
    picture( "copy-made" );
    undo();
    CHECK( str_eq( a->file->text, original ), "undone" );
    // Esc, no move, and a Ctrl+click that is still only that.
    press_key( KEY_ESC );
    g_os.fake_mods = MOD_CTRL;
    drag_to( grip( "four" ), to );
    g_os.fake_mods = 0;                     // Ctrl+Esc is the Start menu
    press_key( KEY_ESC );
    button( EV_MOUSE_UP, MOUSE_LEFT );
    wait_doc();
    g_os.fake_mods = MOD_CTRL;
    click( grip( "one" ) );
    click( grip( "two" ) );
    CHECK( str_eq( a->file->text, original ) && g_canvas.many.count == 2 && !canvas_busy(), "Esc" );
    // Two, with the wire between them.
    drag_to( grip( "two" ), grip( "two" ) + by( 0, 30 ) );
    settle();
    picture( "copy-two" );
    let_go();
    g_os.fake_mods = 0;
    settle();
    holds( "one2 --> two2", "the wire between" );
    lacks( "u --> one2", "no other" );
    CHECK( g_canvas.many.count == 2 && a->doc->wires.count == 9 && !*home( "one2" ) && block_xy( "two2" ).x - block_xy( "one2" ).x == 14, "two" );
    picture( "copy-two-made" );
    undo();
    // A whole group by its title: a little, and it goes beside the original; and into another.
    press_key( KEY_ESC );
    const V2 title = to_screen( { front.x0 + 1.2f, front.y0 + 0.9f } );
    g_os.fake_mods = MOD_CTRL;
    drag_to( title, title + by( 3, 3 ) );
    CHECK( canvas_copying() && g_canvas.drop_group < 0 && !strcmp( drop_words( a->doc ).p, "a copy of Front" ), "beside it: %s", drop_words( a->doc ).p );
    let_go();
    CHECK( group( "Front 2" ) >= 0 && a->doc->groups[group( "Front 2" )].parent < 0, "beside it:\n%s", a->file->text.p );
    g_os.fake_mods = 0;
    undo();
    CHECK( str_eq( a->file->text, original ), "undone" );
    g_os.fake_mods = MOD_CTRL;
    drag_to( title, title + by( 0, 30 ) );
    settle();
    picture( "copy-group" );
    let_go();
    g_os.fake_mods = 0;
    settle();
    CHECK( g_canvas.sel_group == group( "Front 2" ) && g_canvas.sel_group >= 0 && !g_canvas.many.count && a->doc->groups[g_canvas.sel_group].raised, "it is selected" );
    CHECK( !strcmp( home( "one2" ), "Front 2" ) && !strcmp( home( "one" ), "Front" ) && same( box( "Front" ), front ) && a->doc->wires.count == 9 && a->file->undo.count == 1, "both are there:\n%s", a->file->text.p );
    CHECK( rect_w( box( "Front 2" ) ) == rect_w( front ) && box( "Front 2" ).y0 == front.y0 + 30 && box( "Front 2" ).x0 == front.x0, "where it was put, as large" );
    CHECK( !strcmp( edit_name( a->file->undo[0] ), "copying Front" ), "%s", edit_name( a->file->undo[0] ) );
    picture( "copy-group-made" );
    undo();
    press_key( KEY_ESC );
    g_os.fake_mods = MOD_CTRL;
    drag_to( title, to );
    CHECK( g_canvas.drop_group == group( "Back" ) && !strcmp( drop_words( a->doc ).p, "a copy of Front, into Back" ), "into: %s", drop_words( a->doc ).p );
    let_go();
    g_os.fake_mods = 0;
    CHECK( g_canvas.sel_group >= 0 && a->doc->groups[g_canvas.sel_group].parent == group( "Back" ) && !strcmp( a->doc->groups[g_canvas.sel_group].label.p, "Front" ), "in it, under its own title:\n%s", a->file->text.p );
    undo();
    CHECK( str_eq( a->file->text, original ), "undone" );
    press_key( KEY_ESC );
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
    os_make_dir( dir );
    // A copy of the whole package, so that nothing here can reach the real one.
    for ( const auto& e : std::filesystem::directory_iterator( str_fmt( ui_arena(), "%s/examples/washout", g_repo ).p ) )
    {
        if ( e.path().extension() != ".se" ) continue;
        snprintf( from, sizeof from, "%s", e.path().string().c_str() );
        snprintf( path, sizeof path, "%s/%s", dir, e.path().filename().string().c_str() );
        read_only( path, false );
        Arena own = {};
        Str text;
        CHECK( os_read_file( &own, from, &text ) && os_write_file( path, text.p, text.n ), "%s", path );
        arena_free( &own );
    }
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
    click( box_at( ui_key( "More", ui_key( "toolbar" ) ) ) );
    click( box_at( ui_key( "Reset layout", ui_key( "menu" ) ) ) );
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

// ─── Simulations ─────────────────────────────────────────────────────────────

// An example into the test's own folder, and where one of its files is then.
static const char *own_copy( const char *example, const char *file )
{
    static char out[8][1200];
    static int next;
    char dir[1200], to[1200];
    snprintf( dir, sizeof dir, "%s/examples/%s", g_repo, example );
    snprintf( to, sizeof to, "%s/%s", g_tmp, example );
    std::error_code ec;
    std::filesystem::create_directories( to, ec );
    for ( const auto& f : std::filesystem::directory_iterator( dir ) )
    {
        const std::string ext = f.path().extension().string();
        if ( ext == ".se" || ext == ".se-sim" ) std::filesystem::copy_file( f.path(), std::filesystem::path( to ) / f.path().filename(), std::filesystem::copy_options::overwrite_existing, ec );
    }
    char *s = out[next++ % 8];
    snprintf( s, sizeof out[0], "%s/%s", to, file );
    return s;
}
// `text` without the lines that have `line` in them.
static bool only_line_gone( Str text, Str now, const char *line )
{
    std::string was( text.p, text.n ), is( now.p, now.n );
    const size_t at = was.find( line );
    if ( at == std::string::npos ) return false;
    const size_t from = was.rfind( '\n', at ) + 1, to = was.find( '\n', at ) + 1;
    return was.erase( from, to - from ) == is;
}
static void test_sim_edits()
{
    Arena a = {};
    Str ditch, rn85, drive, wheel, out, again;
    CHECK( os_read_file( &a, own_copy( "washout", "Ditch.se-sim" ), &ditch ) && os_read_file( &a, own_copy( "washout", "RN85.se-sim" ), &rn85 ), "read" );
    CHECK( os_read_file( &a, own_copy( "drivetrain", "Drivetrain.se-sim" ), &drive ) && os_read_file( &a, own_copy( "drivetrain", "rig.se-sim" ), &wheel ), "read" );
    // With what it includes, by name, and by itself.
    using Files = std::map<std::string, Str>;
    const auto with = [&]( Str text, const Files& files )
    {
        return sim_view( &a, "dir/Top.se-sim", text, [&]( const std::string& path, std::string& to )
        {
            const auto at = files.find( path );
            if ( at != files.end() ) to.assign( at->second.p, at->second.n );
            return at != files.end();
        } );
    };
    const auto alone = [&]( Str text ) { return with( text, {} ); };

    SimView v = with( ditch, { { "dir/RN85.se-sim", rn85 } } );
    CHECK( v.ok && !v.why.n && str_eq( v.name, str( "Ditch" ) ) && str_eq( v.root, str( "washout.Ditch" ) ), "%s", v.why.n ? v.why.p : v.root.p );
    CHECK( str_eq( v.duration, str( "20 (s)" ) ) && str_eq( v.step, str( "1 (ms)" ) ) && str_eq( v.solver, str( "rk4" ) ) && v.files.count == 2 && str_eq( v.files[1], str( "dir/RN85.se-sim" ) ), "%s, %d files", v.duration.p, v.files.count );
    CHECK( v.values.count == 1 && str_eq( v.values[0].path, str( "wash.grav.z" ) ) && str_eq( v.values[0].value, str( "9.81 (m/s^2)" ) ) && v.values[0].file == 1 && v.values[0].counts && v.picks.count == 18 && v.picks[0].file == 1 && v.picks[17].file == 0, "%d values, %d picks", v.values.count, v.picks.count );
    v = with( drive, { { "dir/rig.se-sim", wheel } } );
    CHECK( v.ok && v.values.count == 7 && !v.values[0].file && v.values[0].counts && v.values[1].file == 1 && !v.values[1].counts && v.values[2].detach && !v.values[3].detach && str_eq( v.values[3].value, str( "315 (mm)" ) ), "%d values", v.values.count );
    CHECK( !alone( str( "sim X { sim.root = ; }" ) ).ok, "a broken one says so" );
    v = alone( ditch );
    CHECK( v.ok && !strcmp( v.why.p, "RN85.se-sim, which Top.se-sim includes, can't be read." ) && !v.step.n, "%s", v.why.n ? v.why.p : "nothing said" );
    // Two that include a third, which is beneath both; a record in one line, and a part of it in another; `-` and `clear`.
    v = with( str( "sim T { include \"a.se-sim\"; include \"sub/b.se-sim\"; sim.root = p.N; r = { x = 1 }; record { -a.y; t; } }" ),
              { { "dir/a.se-sim", str( "sim A { include \"c.se-sim\"; k = 7; record { a.y; a.z; } }" ) }, { "dir/sub/b.se-sim", str( "sim B { include \"../c.se-sim\"; sim.step = 2 (ms); r.x = 3; }" ) }, { "dir/c.se-sim", str( "sim C { sim.step = 1 (ms); k = 5; record { c.y; clear; c.z; } }" ) } } );
    CHECK( v.ok && !v.why.n && v.files.count == 4 && str_eq( v.files[1], str( "dir/sub/b.se-sim" ) ) && str_eq( v.files[3], str( "dir/c.se-sim" ) ) && str_eq( v.step, str( "2 (ms)" ) ), "%d files, step %s", v.files.count, v.step.p );
    CHECK( v.values.count == 4 && v.values[0].counts && !v.values[1].counts && v.values[2].counts && str_eq( v.values[2].value, str( "7" ) ) && !v.values[3].counts, "%d values", v.values.count );
    CHECK( v.picks.count == 3 && str_eq( v.picks[0].path, str( "c.z" ) ) && str_eq( v.picks[1].path, str( "a.z" ) ) && str_eq( v.picks[2].path, str( "t" ) ), "%d picks", v.picks.count );

    // The run's own lines: one that is there, one that is not, and out again.
    CHECK( edit_sim_entry( &a, ditch, "duration", str( "30 (s)" ), &out ) && out.n == ditch.n && str_eq( alone( out ).duration, str( "30 (s)" ) ), "duration" );
    CHECK( edit_sim_entry( &a, out, "duration", str( "20 (s)" ), &again ) && str_eq( again, ditch ), "and back, to the byte" );
    CHECK( edit_sim_entry( &a, ditch, "solver", str( "euler" ), &out ) && str_eq( alone( out ).solver, str( "euler" ) ) && strstr( out.p, "\n    sim.duration = 20 (s);\n    sim.solver   = euler;\n" ), "solver: %s", out.p );
    CHECK( edit_sim_entry( &a, out, "solver", {}, &again ) && str_eq( again, ditch ), "and out" );
    for ( const char *bad : { "", "20 (s); sim.step = 2 (s)", "20 (s)\n", "(", "20 (s) }", "20 (s) // no" } )
        CHECK( ( !*bad ) == edit_sim_entry( &a, ditch, "duration", str( bad ), &out ), "duration `%s`", bad );
    CHECK( edit_sim_root( &a, ditch, str( "other.Trench" ), &out ) && str_eq( alone( out ).root, str( "other.Trench" ) ), "root" );
    CHECK( edit_sim_name( &a, ditch, str( "Trench" ), &out ) && str_eq( alone( out ).name, str( "Trench" ) ) && !edit_sim_name( &a, ditch, str( "a b" ), &out ), "name" );

    // Values: another, one more, with and without `detach`, and one less.
    CHECK( edit_run_value( &a, rn85, str( "wash.grav.z" ), str( "1.62 (m/s^2)" ), false, &out ) && edit_run_value( &a, out, str( "wash.grav.z" ), str( "9.81 (m/s^2)" ), false, &again ) && str_eq( again, rn85 ), "a value" );
    CHECK( edit_run_value( &a, rn85, str( "heave" ), str( "2 (m/s^2)" ), false, &out ) && alone( out ).values.count == 2 && strstr( out.p, "    wash.grav.z = 9.81 (m/s^2);\n    heave       = 2 (m/s^2);\n" ), "one more, below the rest" );
    CHECK( edit_run_value( &a, out, str( "heave" ), {}, false, &again ) && str_eq( again, rn85 ), "and out again" );
    CHECK( edit_run_value( &a, ditch, str( "heave" ), str( "2 (m/s^2)" ), false, &out ) && strstr( out.p, "    sim.duration = 20 (s);\n\n    heave = 2 (m/s^2);\n\n    record {" ), "the first one, set apart: %s", out.p );
    const auto cut_off = [&]( Str text ) { const SimView r = alone( text ); for ( int i = 0; i < r.values.count; ++i ) if ( str_eq( r.values[i].path, str( "whl.inertia" ) ) ) return r.values[i].detach; return false; };
    CHECK( edit_run_value( &a, wheel, str( "whl.inertia" ), str( "2 (kg*m^2)" ), true, &out ) && cut_off( out ), "stays cut off" );
    CHECK( edit_run_value( &a, wheel, str( "whl.inertia" ), str( "2 (kg*m^2)" ), false, &out ) && !cut_off( out ), "`detach` goes" );
    CHECK( edit_run_value( &a, out, str( "whl.inertia" ), str( "2 (kg*m^2)" ), true, &again ) && cut_off( again ), "and comes" );
    CHECK( edit_run_value( &a, wheel, str( "whl.inertia" ), {}, true, &out ) && only_line_gone( wheel, out, "detach whl.inertia =" ), "taken out with its `detach`" );
    CHECK( edit_run_value( &a, str( "sim A {\n}\n" ), str( "a.b" ), str( "1" ), false, &out ) && str_eq( out, str( "sim A {\n    a.b = 1;\n}\n" ) ), "into an empty one: %s", out.p );
    CHECK( edit_run_value( &a, str( "sim A { sim.root = b.C; }" ), str( "b" ), str( "2" ), false, &out ) && str_eq( out, str( "sim A { sim.root = b.C; b = 2; }" ) ), "on its one line: %s", out.p );
    CHECK( edit_run_value( &a, str( "sim A {}" ), str( "b" ), str( "2" ), false, &out ) && str_eq( out, str( "sim A { b = 2; }" ) ), "and on an empty one: %s", out.p );
    CHECK( edit_run_value( &a, str( "sim A {\r\n    a = 1;   // why\r\n}\r\n" ), str( "b" ), str( "2" ), false, &out ) && str_eq( out, str( "sim A {\r\n    a = 1;   // why\r\n    b = 2;\r\n}\r\n" ) ), "with the file's own line ends" );
    for ( const char *bad : { "1; b = 2", "(", "1 }", "1 // no" } ) CHECK( !edit_run_value( &a, rn85, str( "wash.grav.z" ), str( bad ), false, &out ), "value `%s`", bad );

    // Channels.
    CHECK( edit_pick( &a, ditch, str( "az2.y" ), true, &out ) && alone( out ).picks.count == 4 && edit_pick( &a, out, str( "az2.y" ), false, &again ) && str_eq( again, ditch ), "a channel in, and out" );
    CHECK( edit_pick( &a, ditch, str( "az.y" ), false, &out ) && only_line_gone( ditch, out, "        az.y;" ), "one from the middle" );
    CHECK( !edit_pick( &a, ditch, str( "az.y" ), true, &out ), "there already" );
    CHECK( edit_pick( &a, ditch, str( "wash.aout.x" ), false, &out ) && with( out, { { "dir/RN85.se-sim", rn85 } } ).picks.count == 17 && strstr( out.p, "        -wash.aout.x;\n" ), "one that is recorded by a file it includes" );
    CHECK( edit_pick( &a, out, str( "wash.aout.x" ), true, &again ) && str_eq( again, ditch ), "and again" );
    CHECK( edit_pick( &a, str( "sim A {\n    sim.root = b.B;\n    sim.step = 1 (ms);\n}\n" ), str( "x.y" ), true, &out ) && alone( out ).picks.count == 1, "a list where there was none" );
    CHECK( edit_pick( &a, str( "sim A { sim.root = b.B; record { x.y; } }" ), str( "x.z" ), true, &out ) && alone( out ).picks.count == 2, "a list on one line: %s", out.p );
    arena_free( &a );
}

static SimCheck *check_with( const char *sim, const char *path, Str text )
{
    Arena a = {};
    Array<WorkText> list = {};
    if ( path ) push( &a, &list, WorkText{ str( path ), text } );
    Str own;
    if ( !path || strcmp( path, sim ) ) { os_read_file( &a, sim, &own ); push( &a, &list, WorkText{ str( sim ), own } ); }
    SimCheck *c = sim_check( sim, g_lib, list, nullptr, nullptr, nullptr, nullptr );
    arena_free( &a );
    return c;
}
static Str swapped( Arena *a, Str text, const char *from, const char *to )
{
    std::string s( text.p, text.n );
    const size_t at = s.find( from );
    CHECK( at != std::string::npos, "no `%s` in it", from );
    if ( at != std::string::npos ) s.replace( at, strlen( from ), to );
    return str_copy( a, s.data(), (int)s.size() );
}
static bool heave_of( Arena *a, Str text, Str *out )
{
    const Str value = str( "2 (m/s^2)" );
    return edit_member_set( a, text, str( "Ditch" ), ITEM_SETTING, str( "heave" ), nullptr, &value, {}, out );
}
// What needs the compiler again, and what only another run.
static void test_sim_check()
{
    Arena a = {};
    const char *sim = own_copy( "washout", "Ditch.se-sim" );
    char settings[1200], model[1200], classical[1200];
    snprintf( settings, sizeof settings, "%s/washout/RN85.se-sim", g_tmp );
    snprintf( model, sizeof model, "%s/washout/Ditch.se", g_tmp );
    snprintf( classical, sizeof classical, "%s/washout/Classical.se", g_tmp );
    SimCheck *c = check_with( sim, nullptr, {} );
    CHECK( c->ok && !c->problems.count, "%s", c->problems.count ? c->problems[0].p : "no problem said" );
    CHECK( os_same_path( c->root_path.p, model ) && c->picked.count == 18 && c->used_by.count == 2 && c->used_by[0] == 1 && c->used_by[1] == 14, "%s, %d curves, shared by %d", c->root_path.p, c->picked.count, c->used_by.count > 1 ? c->used_by[1] : -1 );
    const SimSlot *grav = nullptr, *g = nullptr;
    for ( int i = 0; i < c->slots.count; ++i ) { if ( str_eq( c->slots[i].path, str( "wash.grav.z" ) ) ) grav = &c->slots[i]; g = c->slots[i].follows.n ? &c->slots[i] : g; }
    CHECK( grav && str_eq( grav->value, str( "9.81" ) ) && str_eq( grav->model, str( "9.80665" ) ) && str_eq( grav->unit, str( "m/s^2" ) ), "%s, the model %s", grav ? grav->value.p : "-", grav ? grav->model.p : "-" );
    CHECK( g && g->linked, "some follow others" );
    CHECK( grav && !strcmp( file_part( grav->given_in.p ), "RN85.se-sim" ) && !strcmp( file_part( grav->model_in.p ), "Classical.se" ) && !strcmp( file_part( grav->placed_in.p ), "Ditch.se" ), "from %s, in place of %s's, in %s", grav ? grav->given_in.p : "-", grav ? grav->model_in.p : "-", grav ? grav->placed_in.p : "-" );
    // Each setting has one row, below the one it follows, and what a row has below it is its own.
    int seen = 0, free_ones = 0;
    for ( int r = 0; r < c->rows.count; ++r )
    {
        const SimRow& row = c->rows[r];
        CHECK( row.kids >= 0 && r + row.kids < c->rows.count, "row %d has %d below it", r, row.kids );
        for ( int k = r + 1; k <= r + row.kids; ++k ) CHECK( c->rows[k].depth > row.depth && str_eq( c->rows[k].owner, row.owner ), "row %d is not below row %d", k, r );
        CHECK( r + row.kids + 1 >= c->rows.count || c->rows[r + row.kids + 1].depth <= row.depth, "row %d has more below it than it says", r );
        if ( row.slot < 0 ) continue;
        ++seen;
        const SimSlot& one = c->slots[row.slot];
        free_ones += !one.state && !one.linked;
        int up = r;
        while ( up >= 0 && c->rows[up].depth >= row.depth ) --up;
        if ( one.linked ) CHECK( up >= 0 && c->rows[up].slot >= 0 && !strncmp( one.follows.p, c->slots[c->rows[up].slot].path.p, c->slots[c->rows[up].slot].path.n ), "%s is not below %s", one.path.p, one.follows.p );
    }
    CHECK( seen == c->slots.count - 1 && free_ones == c->settable, "%d rows for %d settings, %d of %d to be set", seen, c->slots.count - 1, free_ones, c->settable );

    struct { const char *file, *from, *to; bool program, values; } const tries[] =
    {
        { settings,  "9.81 (",                       "1.62 (",                         false, true },
        { sim,       "20 (s)",                       "25 (s)",                        false, true },
        { sim,       "        az.y;\n",              "",                              false, true },
        { model,     "half",                         "half",                          false, false },
        { model,     "// ",                          "// and ",                       false, false },
        { settings,  "1 (ms)",                       "2 (ms)",                        true,  true },
        { settings,  "rk4",                          "euler",                         true,  true },
    };
    for ( const auto& t : tries )
    {
        Str text;
        CHECK( os_read_file( &a, t.file, &text ), "read %s", t.file );
        SimCheck *n = check_with( sim, t.file, swapped( &a, text, t.from, t.to ) );
        const bool program = n->shape != c->shape || n->links != c->links, values = !str_eq( n->orders, c->orders );
        CHECK( n->ok && program == t.program && ( values == t.values || program ), "`%s` to `%s`: program %d, values %d%s%s", t.from, t.to, program, values, n->problems.count ? ", " : "", n->problems.count ? n->problems[0].p : "" );
        check_free( n );
    }
    // A default in the model is a value; a wire is not; a layout is nothing; and a mistake is said.
    Str text, out = {};
    CHECK( os_read_file( &a, model, &text ) && heave_of( &a, text, &out ), "a default" );
    SimCheck *n = check_with( sim, model, out );
    CHECK( n->ok && n->shape == c->shape && n->links == c->links && !str_eq( n->orders, c->orders ), "a default is a value" );
    check_free( n );
    Move at[] = { { str( "q" ), 1, 2 } };
    CHECK( edit_place( &a, text, str( "Ditch" ), Array<Move>{ at, 1, 1 }, &out ), "a place" );
    n = check_with( sim, model, out );
    CHECK( n->ok && n->shape == c->shape && str_eq( n->orders, c->orders ), "a place is nothing" );
    check_free( n );
    n = check_with( sim, model, swapped( &a, text, "wash.win", "wash.nope" ) );
    CHECK( !n->ok && n->problems.count, "a mistake is said: %s", n->problems.count ? n->problems[0].p : "-" );
    check_free( n );
    CHECK( os_read_file( &a, settings, &text ), "read" );
    n = check_with( sim, settings, swapped( &a, text, "wash.grav.z", "wash.gravy" ) );
    CHECK( !n->ok && n->problems.count && strstr( n->problems[0].p, "(RN85.se-sim:" ), "with the line: %s", n->problems.count ? n->problems[0].p : "-" );
    check_free( n );
    check_free( c );
    arena_free( &a );
}

static void wait_run()
{
    const double end = os_time() + 60;
    do { os_poll( 2 ); app_frame(); } while ( ( ( g_sim.file && sim_texts() != g_sim.checked ) || g_sim.run_due || g_run.busy || g_run.checked || g_run.data ) && os_time() < end );
    settle();
}
static int curve( const char *path ) { const RunData *d = g_sim.data; for ( int i = 0; d && i < d->paths.count; ++i ) if ( !strcmp( d->paths[i].p, path ) ) return i; return -1; }
static double value_of( const char *path, double t ) { const RunData *d = g_sim.data; const int c = curve( path ); return c < 0 || !d->rows ? NAN : d->v[(size_t)clamp_of( (int)( t / d->dt + 0.5 ), 0, d->rows - 1 ) * d->paths.count + c]; }
static double highest( const char *path ) { double h = -INFINITY; const RunData *d = g_sim.data; const int c = curve( path ); for ( int i = 0; c >= 0 && i < d->rows; ++i ) h = max_of( h, (double)d->v[(size_t)i * d->paths.count + c] ); return h; }
static void test_project()
{
    App *a = &g_app;
    ProjectState *p = &g_project;
    namespace fs = std::filesystem;
    char at[1100], path[1300];
    snprintf( at, sizeof at, "%s/made", g_tmp );
    std::error_code ec;
    fs::remove_all( fs::u8path( at ), ec );             // of the last run
    for ( const char *sub : { "", "/work", "/nodes", "/nodes/mark", "/nodes/taken" } ) { snprintf( path, sizeof path, "%s%s", at, sub ); os_make_dir( path ); }
    snprintf( path, sizeof path, "%s/nodes/mark/Trim.se", at );
    write_text( path, "package mark;\nnode Trim {\n    inputs { u: double(m); }\n    outputs { y: double(m); }\n    output() { out.y = in.u; }\n}\n" );
    auto type = [&]( const char *text ) { press_with( MOD_CTRL, 'A' ); for ( const char *c = text; *c; ++c ) { add_event( EV_TEXT )->text = (u32)*c; app_frame(); } settle(); };
    auto press = [&]( const char *row, const char *label ) { settle(); click( box_at( ui_key( label, ui_key( row ) ) ) ); };
    auto begin = [&] { settle(); click( box_at( ui_key( "New", ui_key( "toolbar" ) ) ) ); click( box_at( ui_key( "Project", ui_key( "menu" ) ) ) ); CHECK( p->open && g_ui.focus == ui_key( "project name" ), "open, and the name to be typed" ); };
    auto has = [&]( const char *file, const char *what )
    {
        Str t = {};
        snprintf( path, sizeof path, "%s/%s", at, file );
        return os_read_file( ui_arena(), path, &t ) && strstr( t.p, what ) != nullptr;
    };
    auto refused = [&]( const char *name, const char *why ) { p->why[0] = 0; g_ui.focus = ui_key( "project name" ); type( name ); press_key( KEY_ENTER ); CHECK( p->open && strstr( p->why, why ), "%s: %s", name, p->why ); };

    begin();
    CHECK( p->where[0] && is_folder( p->where ), "somewhere to begin: %s", p->where );
    CHECK( package_of( "CartModel" ) == "cart_model" && package_of( "Cart" ) == "cart" && package_of( "ABSBrake2D" ) == "absbrake2_d", "%s", package_of( "ABSBrake2D" ).c_str() );
    p->lib_count = 0;
    snprintf( g_os.fake_save, sizeof g_os.fake_save, "%s/work", at );
    press( "project where row", "Browse" );
    CHECK( strstr( p->where, "/made/work" ), "%s", p->where );
    snprintf( g_os.fake_save, sizeof g_os.fake_save, "%s/nodes", at );
    press( "project add row", "Add folder..." );
    press( "project add row", "Add folder..." );
    CHECK( p->lib_count == 1 && p->libs[0].on, "once: %d", p->lib_count );
    g_os.fake_save[0] = 0;
    press( "project add row", "Add folder..." );
    CHECK( p->lib_count == 1 && !a->notice[0], "cancelled" );
    refused( "9lives", "does not begin with a digit" );
    refused( "Node", "a meaning of its own" );
    refused( "Se", "a meaning of its own" );
    refused( "Taken", "would clash" );
    picture( "project-refused" );
    CHECK( fs::is_empty( fs::u8path( p->where ), ec ), "and nothing is made" );
    g_ui.focus = ui_key( "project name" );
    type( "Cart" );
    // Keys and spaces are for the page while it is up.
    CHECK( !a->finding, "no list of blocks" );
    picture( "project" );
    press( "project buttons", "Create" );
    wait_doc();
    CHECK( !p->open && a->doc && str_eq( a->doc->name, str( "Cart" ) ) && !a->doc->errors && !a->doc->roots_wrong.n && can_edit(), "%s %s %s", p->why, a->doc->log.p, a->doc->roots_wrong.p );
    CHECK( has( "work/Cart/se.roots", "\n.\n../../nodes\n" ) && has( "work/Cart/Cart.se-sim", "sim.root     = cart.Cart;" ) && has( "work/Cart/cart/Cart.se", "package cart;" ), "its files" );
    bool trim = false;
    for ( int i = 0; i < a->doc->catalog.count; ++i ) trim |= !strcmp( a->doc->catalog[i].name.p, "Trim" );
    CHECK( trim, "the library's nodes are there" );
    CHECK( !any_dirty() && g_sim.file && g_sim.view.ok, "all of it saved, and its simulation open" );
    press_with( MOD_CTRL, 'R' );
    wait_run();
    CHECK( g_sim.data && g_sim.data->done && !g_sim.data->failed.n && g_sim.data->rows > 1000, "%s", g_sim.data && g_sim.data->failed.n ? g_sim.data->failed.p : "no data" );
    CHECK( fabs( value_of( "y", 0.5 ) ) < 1e-6 && highest( "y" ) > 1.2 && highest( "y" ) < 1.5, "it overshoots: %g", highest( "y" ) );
    picture( "project-ran" );

    // The next one begins where that went, with its libraries. An empty one, and by a path that is typed.
    begin();
    CHECK( !p->name[0] && strstr( p->where, "/made/work" ) && p->lib_count == 1 && p->libs[0].on, "remembered: %s", p->where );
    refused( "Cart", "is there already" );
    CHECK( has( "work/Cart/cart/Cart.se", "package cart;" ), "and is as it was" );
    snprintf( path, sizeof path, "%s/nowhere", at );
    g_ui.focus = ui_key( "project where" );
    type( path );
    refused( "Bare", "There is no folder" );
    g_ui.focus = ui_key( "project where" );
    type( "work" );
    refused( "Bare", "a whole path" );
    snprintf( path, sizeof path, "%s/nodes", at );
    g_ui.focus = ui_key( "project where" );
    type( path );
    refused( "Bare", "one of its libraries" );
    snprintf( path, sizeof path, "%s/work/", at );
    g_ui.focus = ui_key( "project where" );
    type( path );
    settle();
    click( box_at( ui_key( p->libs[0].dir, ui_key( "project libraries" ) ) ) );
    CHECK( !p->libs[0].on, "not this one" );
    press( "project start", "empty" );
    g_ui.focus = ui_key( "project name" );
    type( "Bare" );
    press_key( KEY_ENTER );
    wait_doc();
    CHECK( !p->open && str_eq( a->doc->name, str( "Bare" ) ) && !a->doc->items.count && !a->doc->errors && can_edit(), "%s %s", p->why, a->doc->log.p );
    CHECK( has( "work/Bare/se.roots", "\n.\n" ) && !has( "work/Bare/se.roots", "nodes\n" ), "no library but the standard one" );
    CHECK( !g_sim.file && sims_here().count == 1, "its simulation waits until there is something to run" );
    picture( "project-empty" );

    // Esc leaves it.
    begin();
    press_key( KEY_ESC );
    CHECK( !p->open && !g_ui.focus, "gone" );

    // What is remembered is there the next time the program starts.
    ProjectState was = *p;
    state_save();
    *p = {};
    state_load();
    CHECK( !strcmp( p->where, was.where ) && p->lib_count == 1 && !strcmp( p->libs[0].dir, was.libs[0].dir ) && p->libs[0].on == was.libs[0].on, "%s %d", p->where, p->lib_count );
}
static void test_simulate()
{
    App *a = &g_app;
    const char *sim = own_copy( "washout", "Ditch.se-sim" );
    char settings[1200];
    snprintf( settings, sizeof settings, "%s/washout/RN85.se-sim", g_tmp );
    // A folder's worth of simulations, so that the panel's lists are what a person would see.
    doc_open( sim, true );
    wait_doc();
    wait_run();
    CHECK( a->doc && str_eq( a->doc->name, str( "Ditch" ) ) && g_sim.file && a->panels[PANEL_SIM].open && !a->inside[0], "it opens with what it runs" );
    CHECK( g_sim.check && g_sim.check->ok && !g_sim.data && !g_sim.ran, "checked, and not run before it is asked" );
    CHECK( !file_dirty( g_sim.file ) && !any_dirty(), "opening changes nothing" );
    const Item& wash = a->doc->items[item( a->doc, "wash" )];
    Str over = {};
    for ( int i = 0; i < wash.slots.count; ++i ) if ( str_eq( wash.slots[i].name, str( "grav" ) ) ) over = wash.slots[i].over;
    CHECK( over.n && strstr( over.p, "9.81" ), "the block says what it is for this run: %s", over.n ? over.p : "-" );

    press_with( MOD_CTRL, 'R' );
    wait_run();
    const RunData *d = g_sim.data;
    CHECK( d && d->done && !d->failed.n && d->rows == 2001 && d->paths.count == 18, "%s, %d rows", d && d->failed.n ? d->failed.p : "no data", d ? d->rows : 0 );
    if ( !d || !d->rows ) return;
    // The figures that Ditch.se-sim's own comments give.
    CHECK( fabs( value_of( "wash.aout.z", 3 ) + 1.95 ) < 0.1 && fabs( value_of( "wash.pout.x", 20 ) - 0.229 ) < 0.002, "aout.z %g, pout.x %g", value_of( "wash.aout.z", 3 ), value_of( "wash.pout.x", 20 ) );
    CHECK( !g_run.stale && !d->log.count && !d->stopped.n && d->build_took > 0, "clean" );
    picture( "simulate" );

    // Another value: no compiler, a run by itself, and the simulation's text has it.
    const double before = value_of( "wash.pout.x", 20 );
    CHECK( sim_set( str( "heave" ), "2 m/s^2" ), "a value for the run" );
    wait_run();
    d = g_sim.data;
    CHECK( d->build_took == 0 && !g_run.stale && fabs( value_of( "wash.pout.x", 20 ) - before ) > 0.01, "again by itself: %g and %g, build %g", before, value_of( "wash.pout.x", 20 ), d->build_took );
    CHECK( file_dirty( g_sim.file ) && !file_dirty( g_sim.files[1] ) && any_dirty() && g_sim.view.values.count == 2, "only the simulation has changed, and not what it shares" );
    press_with( MOD_CTRL, 'Z' );
    wait_run();
    CHECK( !any_dirty() && fabs( value_of( "wash.pout.x", 20 ) - before ) < 1e-6, "undone, and run again" );
    CHECK( !sim_set( str( "heave" ), "2 (" ) && !any_dirty(), "one that does not read is refused" );

    // A block's value goes into the model, and the curves follow that too.
    const Str text = a->file->text;
    Str out = {};
    CHECK( heave_of( &a->file->arena, text, &out ), "the model's own" );
    file_change( a->file, EDIT_MODEL, out, {}, str( "heave" ) );
    doc_request( a->path );
    wait_doc();
    wait_run();
    CHECK( g_sim.data->build_took == 0 && !g_run.stale && fabs( value_of( "wash.pout.x", 20 ) - before ) > 0.01 && !file_dirty( g_sim.file ), "a value in the model runs again too" );
    // Undo goes back over both files in the order things were done.
    CHECK( sim_set_entry( "duration", "5 s" ), "a shorter one" );
    wait_run();
    CHECK( g_sim.data->rows == 501 && file_dirty( g_sim.file ), "%d rows", g_sim.data->rows );
    press_with( MOD_CTRL, 'Z' );
    wait_run();
    CHECK( !file_dirty( g_sim.file ) && file_dirty( a->file ) && g_sim.data->rows == 2001, "the last thing first" );
    press_with( MOD_CTRL, 'Z' );
    wait_doc();
    wait_run();
    CHECK( !any_dirty() && fabs( value_of( "wash.pout.x", 20 ) - before ) < 1e-6, "then the one before" );

    // A curve more needs no compiler. Another solver does, and waits to be asked.
    sim_pick( str( "az2.y" ), true );
    wait_run();
    CHECK( curve( "az2.y" ) >= 0 && g_sim.data->build_took == 0, "one more curve" );
    CHECK( sim_set_entry( "solver", "euler" ), "another solver" );
    wait_run();
    CHECK( g_run.stale && g_sim.data->build_took == 0, "the curves are marked, and nothing is built" );
    picture( "simulate-stale" );
    press_with( MOD_CTRL, 'R' );
    wait_run();
    CHECK( !g_run.stale && g_sim.data->build_took > 0 && g_sim.data->rows == 2001, "until Run" );

    // Step by step: it waits at each row, and another value goes back to the same place.
    auto wait_pause = []() { const double end = os_time() + 30; do { os_poll( 2 ); app_frame(); } while ( ( sim_texts() != g_sim.checked || !g_run.paused || g_sim.run_due || g_run.stop || g_run.data ) && os_time() < end ); frames( 2 ); };
    const double whole = value_of( "wash.aout.z", 2.5 );
    const u64 step_button = ui_key( "Step", ui_key( "toolbar" ) );
    click( box_at( step_button ) );
    wait_pause();
    CHECK( g_run.paused && !g_sim.data->done && g_sim.data->rows == 1, "waits at the start, %d rows", g_sim.data->rows );
    for ( int i = 2; i < 5; ++i )
    {
        click( box_at( step_button ) );
        for ( double end = os_time() + 10; ( g_sim.data->rows < i || !g_run.paused ) && os_time() < end; ) { os_poll( 2 ); app_frame(); }
        frames( 2 );
        CHECK( g_run.paused && g_sim.data->rows == i, "one row on, %d rows and not %d", g_sim.data->rows, i );
    }
    run_until( 2.5 );
    for ( double end = os_time() + 10; ( g_sim.data->rows < 251 || !g_run.paused ) && os_time() < end; ) { os_poll( 2 ); app_frame(); }
    CHECK( g_sim.data->rows == 251 && value_of( "wash.aout.z", 2.5 ) == whole, "to 2.5 s, the same as a run without a stop: %d rows, %g and %g", g_sim.data->rows, value_of( "wash.aout.z", 2.5 ), whole );
    frames( 2 );
    picture( "simulate-paused" );
    CHECK( sim_set( str( "heave" ), "2 m/s^2" ), "a value while it waits" );
    wait_pause();
    CHECK( g_run.paused && g_sim.data->rows == 251 && fabs( value_of( "wash.aout.z", 2.5 ) - whole ) > 0.01, "at the same place, %d rows, %g and %g", g_sim.data->rows, value_of( "wash.aout.z", 2.5 ), whole );
    press_with( MOD_CTRL, 'Z' );
    wait_pause();
    CHECK( g_sim.data->rows == 251 && value_of( "wash.aout.z", 2.5 ) == whole, "and back" );
    click( box_at( ui_key( "Pause", ui_key( "toolbar" ) ) ) );      // which says Continue now
    wait_run();
    CHECK( g_sim.data->done && g_sim.data->rows == 2001 && g_sim.data->took < 2, "on to the end, %d rows, %g s", g_sim.data->rows, g_sim.data->took );
    // A long one is held on its way, by the button, and then ended there. What it has stays.
    CHECK( sim_set_entry( "duration", "5000 s" ), "a long one" );
    for ( double end = os_time() + 10; !( g_sim.data && !g_sim.data->done && g_sim.data->rows > 100 ) && os_time() < end; ) { os_poll( 2 ); app_frame(); }
    click( box_at( ui_key( "Pause", ui_key( "toolbar" ) ) ) );
    wait_pause();
    const int held = g_sim.data->rows;
    for ( double end = os_time() + 0.2; os_time() < end; ) { os_poll( 2 ); app_frame(); }
    CHECK( g_run.paused && held > 100 && held < g_sim.data->cap && g_sim.data->rows == held, "held at %d rows of %d", held, g_sim.data->cap );
    click( box_at( ui_key( "run", ui_key( "toolbar" ) ) ) );
    wait_run();
    CHECK( !g_run.busy && g_sim.data->done && g_sim.data->rows == held && g_sim.data->stopped.n && !g_run.stale, "ended there: %s", g_sim.data->stopped.n ? g_sim.data->stopped.p : "-" );
    press_with( MOD_CTRL, 'Z' );
    wait_run();
    // In real time: two seconds take two, not fewer. Held in between, that does not count, and it
    // does not hurry afterwards. The numbers are the ones of any other run.
    CHECK( sim_set_entry( "duration", "2 s" ), "a short one" );
    wait_run();
    const double fast = value_of( "wash.aout.z", 2 );
    CHECK( g_sim.data->rows == 201 && g_sim.data->took < 1, "%g s", g_sim.data->took );
    click( box_at( ui_key( "Real time", ui_key( "toolbar" ) ) ) );
    CHECK( g_run.paced && !g_run.busy, "the switch runs nothing" );
    auto reach = []( int rows ) { for ( double end = os_time() + 10; !( g_run.busy && g_sim.data && !g_sim.data->done && !g_run.stop && g_sim.data->rows >= rows ) && os_time() < end; ) { os_poll( 2 ); app_frame(); } };
    press_with( MOD_CTRL, 'R' );
    reach( 50 );
    CHECK( g_run.busy && g_sim.data->rows < 120, "it grows, %d rows", g_sim.data->rows );
    picture( "simulate-realtime" );
    click( box_at( ui_key( "Pause", ui_key( "toolbar" ) ) ) );
    wait_pause();
    const int there = g_sim.data->rows;
    for ( double end = os_time() + 0.7; os_time() < end; ) { os_poll( 2 ); app_frame(); }
    CHECK( g_sim.data->rows == there, "held" );
    run_until( INFINITY );
    wait_run();
    CHECK( g_sim.data->rows == 201 && g_sim.data->took > 1.9 && g_sim.data->took < 3 && value_of( "wash.aout.z", 2 ) == fast, "%g s for 2 s, %g and %g", g_sim.data->took, value_of( "wash.aout.z", 2 ), fast );
    // A value on the way: at once back to where it was, and on with the clock. One afterwards: all of it at once.
    press_with( MOD_CTRL, 'R' );
    reach( 120 );
    CHECK( sim_set( str( "heave" ), "2 m/s^2" ), "a value on the way" );
    wait_run();
    CHECK( g_sim.data->rows == 201 && g_sim.data->took > 0.2 && g_sim.data->took < 1.2, "only the rest with the clock: %g s", g_sim.data->took );
    press_with( MOD_CTRL, 'Z' );
    wait_run();
    CHECK( g_sim.data->rows == 201 && g_sim.data->took < 1, "all of it at once: %g s", g_sim.data->took );
    // Switched off on the way, it hurries to the end.
    press_with( MOD_CTRL, 'R' );
    reach( 20 );
    click( box_at( ui_key( "Real time", ui_key( "toolbar" ) ) ) );
    wait_run();
    CHECK( !g_run.paced && g_sim.data->rows == 201 && g_sim.data->took < 1.5, "to the end: %g s", g_sim.data->took );
    press_with( MOD_CTRL, 'Z' );
    wait_run();
    // A change that needs the compiler ends a run that waits, and does not begin another.
    click( box_at( step_button ) );
    wait_pause();
    CHECK( sim_set_entry( "solver", "rk2" ), "another solver" );
    wait_run();
    CHECK( !g_run.busy && g_run.stale, "it waits for Run" );
    press_with( MOD_CTRL, 'Z' );
    wait_run();
    press_with( MOD_CTRL, 'R' );
    wait_run();
    CHECK( !g_run.stale && g_sim.data->rows == 2001, "Run goes to the end again" );

    // Saving writes the files that have changed, and only those.
    const u64 was = os_file_stamp( settings );
    press_with( MOD_CTRL, 'S' );
    CHECK( !any_dirty() && os_file_stamp( settings ) == was && strstr( text_on_disk( sim ).p, "euler" ) && strstr( text_on_disk( sim ).p, "az2.y;" ), "saved" );

    // Into a block and back: the simulation stays, and its values are found inside.
    doc_open( own_copy( "washout", "Classical.se" ), true, "wash" );
    wait_doc();
    CHECK( g_sim.file && g_sim.data && !strcmp( a->inside, "wash" ), "still open inside a block" );
    go_back();
    wait_doc();
    CHECK( !a->inside[0] && str_eq( a->doc->name, str( "Ditch" ) ), "and back" );

    // The mouse on a plot reads every curve, a drag zooms the time and a double click shows all.
    const V2 plot = box_at( ui_key( "plot", 1 ) );
    move( plot );
    CHECK( g_sim.at > 0 && g_sim.at < 20, "at %g s", g_sim.at );
    button( EV_MOUSE_DOWN, MOUSE_LEFT );
    move( { plot.x + 20, plot.y } );
    button( EV_MOUSE_UP, MOUSE_LEFT );
    settle();
    CHECK( g_sim.to > g_sim.from && g_sim.to < 20, "zoomed to %g..%g", g_sim.from, g_sim.to );
    picture( "simulate-zoom" );
    button( EV_DOUBLE_CLICK, MOUSE_LEFT );
    settle();
    CHECK( g_sim.to == 0, "all of it again" );
    sim_close();
    CHECK( !g_sim.file && !g_sim.data, "closed" );

    // One with a file of values that cut settings off, millimetres, an own clock and text.
    doc_open( own_copy( "drivetrain", "Drivetrain.se-sim" ), true );
    wait_doc();
    press_with( MOD_CTRL, 'R' );
    wait_run();
    d = g_sim.data;
    CHECK( d && d->done && !d->failed.n && d->rows == 501 && fabs( value_of( "whl.state.omega", 0 ) - 5 ) < 1e-6, "Drivetrain: %s, %d rows", d && d->failed.n ? d->failed.p : "-", d ? d->rows : 0 );
    CHECK( sim_set( str( "whl.inertia" ), "2 (kg*m^2)" ) && strstr( g_sim.file->text.p, "    detach whl.inertia = 2 (kg*m^2);" ), "one that is cut off, over what the rig says: %s", g_sim.file->text.p );
    wait_run();
    CHECK( g_sim.data && g_sim.data->build_took == 0 && !g_sim.data->failed.n && !file_dirty( g_sim.files[1] ), "%s", g_sim.data->failed.n ? g_sim.data->failed.p : "-" );
    CHECK( sim_slot( str( "whl.inertia" ) ) && str_eq( sim_slot( str( "whl.inertia" ) )->value, str( "2" ) ), "it is 2" );
    CHECK( sim_set( str( "whl.inertia" ), "" ), "one less, with its `detach`" );
    wait_run();
    CHECK( g_sim.data && g_sim.data->build_took == 0 && !g_sim.data->failed.n && !g_run.stale, "and the rig's counts again, with no compiler: %s", g_sim.data->failed.n ? g_sim.data->failed.p : "-" );
    CHECK( !file_dirty( g_sim.file ) && g_sim.file->undo.count == 2, "two steps, and as it was" );
    sim_close();

    // A piece that others include runs nothing, and says so. A simulation without a duration waits for one.
    char rig[1200], open[1200];
    snprintf( rig, sizeof rig, "%s/drivetrain/rig.se-sim", g_tmp );
    snprintf( open, sizeof open, "%s/drivetrain/Open.se-sim", g_tmp );
    a->notice[0] = 0;
    doc_open( rig, true );
    wait_doc();
    CHECK( strstr( a->notice, "names no model" ), "`%s`", a->notice );
    press_with( MOD_CTRL, 'R' );
    wait_run();
    CHECK( g_sim.file && !g_sim.data && !g_run.busy, "and Run runs nothing" );
    picture( "simulate-piece" );
    sim_close();
    write_text( open, "sim Open {\n    include \"rig.se-sim\";\n    sim.root = drivetrain.Corner;\n    sim.step = 1 (ms);\n    record { whl.omega; }\n}\n" );
    doc_open( open, true );
    wait_doc();
    press_with( MOD_CTRL, 'R' );
    wait_run();
    CHECK( g_sim.check && !g_sim.check->ok && g_sim.check->problems.count == 1 && strstr( g_sim.check->problems[0].p, "how long it runs" ), "%s", g_sim.check && g_sim.check->problems.count ? g_sim.check->problems[0].p : "nothing said" );
    CHECK( g_sim.check->rows.count, "its settings are listed all the same" );
    picture( "simulate-no-end" );
    CHECK( sim_set_entry( "duration", "2 s" ), "given one" );
    wait_run();
    press_with( MOD_CTRL, 'R' );
    wait_run();
    CHECK( g_sim.data && !g_sim.data->failed.n && g_sim.data->rows == 2001, "%d rows", g_sim.data ? g_sim.data->rows : -1 );
    sim_close();
    CHECK( !a->notice[0], "`%s`", a->notice );
    remove( open );
    for ( WorkFile *f = g_files; f; f = f->next ) f->saved = f->text;
}
// Models that go wrong, and a simulation made here.
// The list of every setting, by hand: folding, finding, a value typed, and taken out again.
static void test_sim_settings()
{
    App *a = &g_app;
    const char *sim = own_copy( "washout", "Ditch.se-sim" );
    doc_open( sim, true );
    wait_doc();
    wait_run();
    CHECK( g_sim.file && g_sim.check && g_sim.check->ok, "open" );
    g_sim.all = true;
    const float height = a->side_size[SIDE_BOTTOM];
    a->side_size[SIDE_BOTTOM] = 700;
    settle();
    picture( "settings" );
    const auto of = [&]( const char *part, const char *path ) { return ui_key( part, ui_key( path, ui_key( "all of" ) ) ); };
    const auto on_screen = [&]( u64 key ) { for ( int i = 0; i < g_ui.hits.count; ++i ) if ( g_ui.hits[i].key == key ) return true; return false; };
    copy_text( g_sim.find, "tltGain" );
    settle();
    CHECK( on_screen( of( "show", "wash.tltGain" ) ) && !on_screen( of( "show", "wash.grav.z" ) ), "found by a part of its name" );
    // Enter on what is there is no new value, and another one goes to the simulation.
    click( box_at( ui_key( "wash.tltGain", ui_key( "all of" ) ) ) );
    press_key( KEY_ENTER );
    wait_run();
    CHECK( !any_dirty() && g_sim.view.values.count == 1, "the same value is nothing new" );
    click( box_at( ui_key( "wash.tltGain", ui_key( "all of" ) ) ) );
    for ( const char *t = "0.5"; *t; ++t ) { add_event( EV_TEXT )->text = (u32)*t; app_frame(); }
    press_key( KEY_ENTER );
    wait_run();
    const SimSlot *slot = sim_slot( str( "wash.tltGain" ) );
    CHECK( file_dirty( g_sim.file ) && !file_dirty( g_sim.files[1] ) && !file_dirty( a->file ) && slot && str_eq( slot->value, str( "0.5" ) ) && !strcmp( file_part( slot->given_in.p ), "Ditch.se-sim" ), "it is %s, from %s", slot ? slot->value.p : "-", slot ? slot->given_in.p : "-" );
    click( box_at( of( "off", "wash.tltGain" ) ) );
    wait_run();
    slot = sim_slot( str( "wash.tltGain" ) );
    CHECK( g_sim.view.values.count == 1 && slot && str_eq( slot->value, slot->model ), "taken out again" );
    // With a mistake there is no list to show, but the line with the mistake is, and then the list again.
    CHECK( sim_set( str( "wash.nope" ), "1" ), "a setting that is not there" );
    wait_run();
    CHECK( !g_sim.check->ok && !g_sim.check->rows.count && on_screen( ui_key( "wash.nope", ui_key( "sim value off" ) ) ), "the mistake is on screen, to be taken out" );
    sim_set( str( "wash.nope" ), "" );
    wait_run();
    CHECK( g_sim.check->ok && on_screen( of( "show", "wash.tltGain" ) ), "and the list is back" );
    // One that follows another is folded away, and says so when a value cuts it off.
    g_sim.find[0] = 0;
    settle();
    const char *follower = "wash.gLeanK.k";
    CHECK( !on_screen( of( "show", follower ) ), "folded" );
    sim_unfold( ui_key( "wash.tltGain", ui_key( "all of" ) ) );
    copy_text( g_sim.find, "gLeanK" );
    settle();
    CHECK( on_screen( of( "show", follower ) ), "there" );
    CHECK( sim_set( str( follower ), "2" ), "cut off" );
    wait_run();
    slot = sim_slot( str( follower ) );
    CHECK( g_sim.check->ok && slot && str_eq( slot->value, str( "2" ) ) && slot->follows.n, "%s", g_sim.check->problems.count ? g_sim.check->problems[0].p : "a value of its own" );
    // Its name shows its block, which is one level further in.
    click( box_at( of( "show", follower ) ) );
    wait_doc();
    CHECK( !strcmp( a->inside, "wash" ) && g_canvas.sel_item >= 0 && str_eq( a->doc->items[g_canvas.sel_item].name, str( "gLeanK" ) ) && a->panels[PANEL_DETAILS].open, "inside `%s`", a->inside );
    CHECK( g_sim.file != nullptr, "and the simulation is still open" );
    while ( any_dirty() ) { const int before = g_sim.view.values.count; press_with( MOD_CTRL, 'Z' ); wait_run(); if ( before == g_sim.view.values.count ) break; }
    CHECK( !any_dirty(), "undone" );
    g_sim.find[0] = 0;
    g_sim.all = false;
    g_sim.unfolded_count = 0;
    a->side_size[SIDE_BOTTOM] = height;
    sim_close();
    settle();
}
static void test_simulate_new()
{
    App *a = &g_app;
    char dir[1100], leaf[1200], top[1200], saved[1200];
    snprintf( dir, sizeof dir, "%s/trouble", g_tmp );
    os_make_dir( dir );
    snprintf( leaf, sizeof leaf, "%s/Bad.se", dir );
    snprintf( top, sizeof top, "%s/Top.se", dir );
    snprintf( saved, sizeof saved, "%s/Mine.se-sim", dir );
    for ( const char *name : { "Mine.se-sim", "Top.se-sim" } ) { char p[1200]; snprintf( p, sizeof p, "%s/%s", dir, name ); remove( p ); }
    // With a library of the system's, a name for its own compiler line, and a folder of headers, which is found from the root.
    char package[1200], headers[1200], header[1300];
    snprintf( headers, sizeof headers, "%s/own headers", g_tmp );
    snprintf( header, sizeof header, "%s/trouble.hpp", headers );
    os_make_dir( headers );
    write_text( header, "inline double as_is(double x) { return x; }\n" );
    snprintf( package, sizeof package, "%s/package.se", dir );
    write_text( package, "package trouble;\n\nbuild {\n    link \"winmm\" when windows;\n    link \"m\" when linux;\n    define \"TROUBLE_DT=0.001\";\n    include_dir \"own headers\";\n}\n\ndeclarations {\n    #include \"trouble.hpp\"\n    #ifdef _WIN32\n    extern \"C\" __declspec(dllimport) unsigned long __stdcall timeGetTime();\n    #else\n    #include <math.h>\n    inline unsigned long timeGetTime() { volatile double x = 4; return (unsigned long)cbrt(x) + 1; }\n    #endif\n}\n" );
    write_text( leaf, "package trouble;\n\nnode Bad {\n    settings { gain: double(-) = 1; mode: double(-) = 0; }\n    outputs { y: double(-); }\n    states { discrete x: double(-) = 0; }\n    output() { out.y = state.x; }\n    next() {\n        next.x = state.x + (timeGetTime() == 1 ? 0 : param.gain) * as_is(TROUBLE_DT);\n"
                      "        if (param.mode == 1 && state.x > 0.5) { volatile int *p = nullptr; *p = 1; }\n        if (param.mode == 2 && state.x > 0.5) sim.abort(\"enough\");\n        if (param.mode == 3) for (volatile int i = 0;; i = i + 1) {}\n    }\n}\n" );
    write_text( top, "package trouble;\n\nnode Top {\n    outputs { y: double(-); }\n    structure {\n        node b: Bad {};\n        b.y --> self.y;\n    }\n}\n" );
    doc_open( top, true );
    wait_doc();
    CHECK( a->doc && !a->doc->unreadable && !g_sim.file, "a model with no simulation" );
    press_with( MOD_CTRL, 'R' );
    wait_run();
    CHECK( g_sim.file && g_sim.file->untitled && g_sim.data && g_sim.data->rows == 10001, "Run makes one: %s%s", g_sim.check && g_sim.check->problems.count ? g_sim.check->problems[0].p : "", g_sim.data && g_sim.data->failed.n ? g_sim.data->failed.p : "" );
    if ( !g_sim.data || !g_sim.data->rows ) return;
    CHECK( fabs( value_of( "b.y", 10 ) - 10 ) < 0.01 || fabs( value_of( "y", 10 ) - 10 ) < 0.01, "and records what comes out" );
    CHECK( !unsaved(), "one that was only made to run is not asked about" );
    picture( "simulate-new" );

    CHECK( sim_set( str( "b.gain" ), "2" ), "a value" );
    wait_run();
    CHECK( g_sim.view.values.count == 1 && fabs( highest( g_sim.data->paths[0].p ) - 20 ) < 0.01, "highest %g", highest( g_sim.data->paths[0].p ) );

    // A header of its own is edited, which no file of the model shows. The same Run again builds nothing.
    const int builds = g_run.number;
    press_with( MOD_CTRL, 'R' );
    wait_run();
    CHECK( g_run.number == builds, "nothing changed, and it was built again" );
    write_text( header, "inline double as_is(double x) { return 3 * x; }\n" );
    press_with( MOD_CTRL, 'R' );
    wait_run();
    CHECK( g_run.number == builds + 1 && fabs( highest( g_sim.data->paths[0].p ) - 60 ) < 0.03, "an edited header: %d builds, highest %g", g_run.number - builds, highest( g_sim.data->paths[0].p ) );
    write_text( header, "inline double as_is(double x) { return x; }\n" );
    press_with( MOD_CTRL, 'R' );        // it is code, so a value alone would wait for Run
    wait_run();

    // It crashes, stops itself, and never ends: the composer goes on.
    CHECK( sim_set( str( "b.mode" ), "1" ), "a crash" );
    wait_run();
    CHECK( g_sim.data && g_sim.data->failed.n && strstr( g_sim.data->failed.p, "crashed" ), "%s", g_sim.data && g_sim.data->failed.n ? g_sim.data->failed.p : "nothing said" );
    CHECK( sim_set( str( "b.mode" ), "2" ), "an abort" );
    wait_run();
    CHECK( g_sim.data && !g_sim.data->failed.n && strstr( g_sim.data->stopped.n ? g_sim.data->stopped.p : "", "enough" ) && g_sim.data->rows > 200 && g_sim.data->rows < 300, "%s, %d rows", g_sim.data->stopped.n ? g_sim.data->stopped.p : "nothing said", g_sim.data->rows );
    CHECK( sim_set( str( "b.mode" ), "3" ), "one that never ends" );
    for ( double end = os_time() + 20; g_run.phase != RUN_RUNNING && os_time() < end; ) { os_poll( 2 ); app_frame(); }
    for ( double end = os_time() + 0.5; os_time() < end; ) { os_poll( 2 ); app_frame(); }
    CHECK( g_run.busy && g_run.phase == RUN_RUNNING, "it runs and runs" );
    CHECK( sim_set( str( "b.mode" ), "0" ), "another value ends it" );
    wait_run();
    CHECK( !g_run.busy && g_sim.data && !g_sim.data->failed.n && !g_sim.data->stopped.n && g_sim.data->rows == 10001, "and that one runs: %s", g_sim.data->failed.n ? g_sim.data->failed.p : g_sim.data->stopped.n ? g_sim.data->stopped.p : "-" );

    // Saved under a name.
    snprintf( g_os.fake_save, sizeof g_os.fake_save, "%s", saved );
    CHECK( save( g_sim.file ) && !g_sim.file->untitled, "%s", a->notice );
    save_all();
    CHECK( !any_dirty() && strstr( text_on_disk( saved ).p, "sim Mine" ) && strstr( text_on_disk( saved ).p, "b.gain = 2;" ), "on the disk: %s", a->notice );
    sim_close();
    doc_open( saved, true );
    wait_doc();
    wait_run();
    CHECK( g_sim.check && g_sim.check->ok && g_sim.view.values.count == 2, "and it opens again: %s", g_sim.check && g_sim.check->problems.count ? g_sim.check->problems[0].p : "-" );
    sim_close();

    // A leaf by itself, and one whose methods are still to be written.
    remove( str_fmt( ui_arena(), "%s/Bad.se-sim", dir ).p );
    doc_open( leaf, false );
    wait_doc();
    press_with( MOD_CTRL, 'R' );
    wait_run();
    CHECK( a->doc->leaf && g_sim.data && !g_sim.data->failed.n && g_sim.data->rows == 10001 && fabs( value_of( "y", 10 ) - 10 ) < 0.01, "a leaf runs: %s", g_sim.check && g_sim.check->problems.count ? g_sim.check->problems[0].p : g_sim.data && g_sim.data->failed.n ? g_sim.data->failed.p : "-" );
    sim_close();
    press_with( MOD_CTRL | MOD_SHIFT, 'N' );
    wait_doc();
    CHECK( write_member( { ITEM_INPUT, "u", "m/s" }, -1, false ), "an input" );
    wait_doc();
    CHECK( write_member( { ITEM_OUTPUT, "y", "m" }, -1, false ), "an output" );
    wait_doc();
    NewMember x = { ITEM_STATE, "x", "m", "2" };
    x.state = str( "continuous" );
    CHECK( write_member( x, -1, false ), "a state" );
    wait_doc();
    press_with( MOD_CTRL, 'R' );
    wait_run();
    CHECK( g_sim.data && !g_sim.data->failed.n && g_sim.data->rows == 10001 && value_of( "y", 10 ) == 0, "with nothing in it: %s", g_sim.check && g_sim.check->problems.count ? g_sim.check->problems[0].p : g_sim.data && g_sim.data->failed.n ? g_sim.data->failed.p : "-" );
    picture( "simulate-leaf" );
    sim_close();

    // A composite with a leaf made in place runs before either is saved.
    doc_open( top, false );
    wait_doc();
    NewBlock b = {};
    snprintf( b.type, sizeof b.type, "FreshOne" );
    write_leaf( b, { 40, 0 }, -1 );
    wait_doc();
    CHECK( file_named( leaf_path( "FreshOne" ).p ) && !a->doc->errors, "%s%s", a->notice, a->doc->log.p );
    a->naming = false;
    g_ui.focus = 0;
    press_with( MOD_CTRL, 'R' );
    wait_run();
    CHECK( g_sim.data && !g_sim.data->failed.n && g_sim.data->rows == 10001 && !os_file_stamp( leaf_path( "FreshOne" ).p ), "with an empty leaf in it: %s", g_sim.check && g_sim.check->problems.count ? g_sim.check->problems[0].p : g_sim.data && g_sim.data->failed.n ? g_sim.data->failed.p : "-" );
}

// `times` as the last argument says how long each took.
static bool g_times;
#define RUN( test ) do { const double t0 = os_time(); test(); if ( g_times ) printf( "%6.2f s  %s\n", os_time() - t0, #test ); } while ( 0 )
#ifndef _WIN32
// The file dialogs, with portal.py for the desktop and a script for zenity, on a D-Bus of their own.
static void test_dialogs()
{
    if ( !getenv( "COMPOSER_TEST_BUS" ) ) { CHECK( false, "run this part as build.sh does: the real desktop would be asked" ); return; }
    char said[4000], picked[1024], name[1300], none[1300], path[4000];
    const std::string all_path = getenv( "PATH" );
    auto file = [&]( const char *n ) { snprintf( name, sizeof name, "%s/%s", g_tmp, n ); return name; };
    auto write = [&]( const char *n, const char *text ) { CHECK( os_write_file( file( n ), text, strlen( text ) ), "%s", n ); };
    auto asked = [&]
    {
        Arena a = {};
        Str t = {};
        os_read_file( &a, file( "asked" ), &t );
        snprintf( said, sizeof said, "%.*s", t.n, t.n ? t.p : "" );
        arena_free( &a );
        remove( name );
    };
    auto has = [&]( const char *what ) { return strstr( said, what ) != nullptr; };
    auto start = [&]
    {
        remove( file( "ready" ) );
        snprintf( path, sizeof path, "python3 '%s/editors/composer/tests/portal.py' '%s' &", g_repo, g_tmp );
        CHECK( system( path ) == 0, "started" );
        for ( int i = 0; i < 500 && !os_file_stamp( file( "ready" ) ); ++i ) os_sleep( 0.02 );
        CHECK( os_file_stamp( name ), "the stand-in is there" );
    };
    for ( const char *old : { "asked", "answer", "there.se", "bare.se" } ) remove( file( old ) );
    g_os.fake_input = false;
    snprintf( none, sizeof none, "%s/none", g_tmp );
    os_make_dir( none );
    snprintf( path, sizeof path, "%s/bin", g_tmp );
    os_make_dir( path );
    write( "bin/zenity", "#!/bin/sh\necho \"zenity $*\" >\"$ASKED\"\necho /by/zenity.se\n" );
    chmod( name, 0755 );
    setenv( "ASKED", file( "asked" ), 1 );
    const std::string with = std::string( path ) + ":" + all_path;

    // No portal: a program for it, and without one what to install.
    setenv( "PATH", none, 1 );
    CHECK( !os_open_dialog( picked, sizeof picked ) && os_dialog_missing() && strstr( os_dialog_missing(), "xdg-desktop-portal" ), "says what is missing" );
    CHECK( !os_save_dialog( "/", "a", picked, sizeof picked ) && os_dialog_missing(), "and for Save" );
    setenv( "PATH", with.c_str(), 1 );
    CHECK( os_open_dialog( picked, sizeof picked ) && !strcmp( picked, "/by/zenity.se" ) && !os_dialog_missing(), "%s", picked );
    CHECK( os_save_dialog( "/tmp", "it's", picked, sizeof picked ) && !strcmp( picked, "/by/zenity.se" ), "%s", picked );
    asked();
    CHECK( has( "--filename=/tmp/it's.se" ) && has( "Model files (*.se) | *.se" ), "%s", said );

    // The portal goes before the program.
    start();
    write( "answer", "0 file:///a%20b/Caf%C3%A9.se\nearly 0 file://here/x.se\nlater 1\nlater 2\nlater 0 smb://far/x.se\n" );
    CHECK( os_open_dialog( picked, sizeof picked ) && !strcmp( picked, "/a b/Caf\xc3\xa9.se" ), "%s", picked );
    asked();
    snprintf( path, sizeof path, "parent x11:%lx\n", g_os.window );
    CHECK( !strncmp( said, "open\n", 5 ) && has( path ) && has( "title Open\n" ), "%s", said );
    CHECK( has( "Models and simulations (*.se, *.se-sim) = 0:*.se 0:*.se-sim; All files = 0:*\n" ), "%s", said );
    CHECK( os_open_dialog( picked, sizeof picked ) && !strcmp( picked, "/x.se" ), "an answer that is early: %s", picked );
    CHECK( !os_open_dialog( picked, sizeof picked ) && !os_dialog_missing(), "cancelled" );
    CHECK( !os_open_dialog( picked, sizeof picked ) && !os_dialog_missing(), "its window closed" );
    CHECK( !os_open_dialog( picked, sizeof picked ) && os_dialog_missing(), "not on a disk" );
    asked();
    CHECK( !has( "zenity" ), "%s", said );

    // Save: where, under what name, and a name written without its ending.
    char answers[4000];
    snprintf( answers, sizeof answers, "0 file://%s/new\n0 file://%s/there\n0 file://%s/there.se\n0 file://%s/there\nlater 1\n0 file:///r.se-sim\n0 file:///odd.se\n", g_tmp, g_tmp, g_tmp, g_tmp );
    write( "answer", answers );
    write( "there.se", "x" );
    CHECK( os_save_dialog( g_tmp, "Untitled", picked, sizeof picked ) && !strcmp( picked, file( "new.se" ) ), "%s", picked );
    asked();
    snprintf( path, sizeof path, "current_folder b'%s\\x00'\n", g_tmp );
    CHECK( !strncmp( said, "save\n", 5 ) && has( path ) && has( "current_name Untitled.se\n" ) && has( "filters Model files (*.se) = 0:*.se\n" ), "%s", said );
    CHECK( os_save_dialog( g_tmp, "Untitled", picked, sizeof picked ) && !strcmp( picked, file( "there.se" ) ), "%s", picked );
    asked();
    CHECK( has( "title there.se is there already: Save to replace it\n" ) && has( "current_name there.se\n" ), "asked again: %s", said );
    CHECK( !os_save_dialog( g_tmp, "Untitled", picked, sizeof picked ) && !os_dialog_missing(), "and not replaced" );
    asked();
    CHECK( os_save_dialog( g_tmp, "run", picked, sizeof picked, true ) && !strcmp( picked, "/r.se-sim" ), "%s", picked );
    asked();
    CHECK( has( "current_name run.se-sim\n" ) && has( "0:*.se-sim\n" ), "%s", said );
    CHECK( os_save_dialog( "", "\xff", picked, sizeof picked ) && !strcmp( picked, "/odd.se" ), "a name that is not UTF-8: %s", picked );
    asked();
    CHECK( !has( "current_name" ) && !has( "current_folder" ), "%s", said );

    // A folder, and from a portal that does not know of them a file in it.
    snprintf( answers, sizeof answers, "0 file://%s\n0 file://%s/there.se\n1\nerror\n", g_tmp, g_tmp );
    write( "answer", answers );
    CHECK( os_folder_dialog( g_tmp, picked, sizeof picked ) && !strcmp( picked, g_tmp ), "%s", picked );
    asked();
    snprintf( path, sizeof path, "current_folder b'%s\\x00'\n", g_tmp );
    CHECK( !strncmp( said, "open\n", 5 ) && has( "directory 1\n" ) && has( path ) && !has( "filters" ), "%s", said );
    CHECK( os_folder_dialog( g_tmp, picked, sizeof picked ) && !strcmp( picked, g_tmp ), "%s", picked );
    CHECK( !os_folder_dialog( g_tmp, picked, sizeof picked ) && !os_dialog_missing(), "cancelled" );
    asked();
    os_folder_dialog( g_tmp, picked, sizeof picked );
    asked();
    CHECK( has( "zenity --file-selection --directory" ), "%s", said );

    // What is typed here while it is up is not for the drawing.
    XEvent key = {};
    key.xkey.type = KeyPress;
    key.xkey.display = g_os.display;
    key.xkey.window = g_os.window;
    key.xkey.keycode = XKeysymToKeycode( g_os.display, XK_Delete );
    auto press = [&] { os_events_clear(); XSendEvent( g_os.display, g_os.window, 0, KeyPressMask, &key ); XSync( g_os.display, 0 ); };
    press();
    os_poll( 0 );
    CHECK( os_event_count() == 1, "a key arrives, %d", os_event_count() );
    press();
    write( "answer", "1\n" );
    os_open_dialog( picked, sizeof picked );
    os_poll( 0 );
    CHECK( os_event_count() == 0, "but not from under a dialog, %d", os_event_count() );

    // A portal that has no file dialog, or cannot open it, or ends, or does not answer.
    write( "answer", "error\n2\ngone\n" );
    for ( int i = 0; i < 2; ++i ) { picked[0] = 0; CHECK( os_open_dialog( picked, sizeof picked ) && !strcmp( picked, "/by/zenity.se" ), "%d: %s", i, picked ); }
    CHECK( !os_open_dialog( picked, sizeof picked ) && os_dialog_missing(), "it ended" );
    start();
    write( "answer", "silent\n0 file:///x.se\n" );
    double t = os_time();
    CHECK( os_open_dialog( picked, sizeof picked ) && !strcmp( picked, "/by/zenity.se" ), "%s", picked );
    CHECK( os_time() - t > 9 && os_time() - t < 15, "%g s", os_time() - t );
    t = os_time();
    CHECK( os_open_dialog( picked, sizeof picked ) && !strcmp( picked, "/by/zenity.se" ) && os_time() - t < 5, "not waited for again" );
    setenv( "PATH", none, 1 );
    CHECK( os_open_dialog( picked, sizeof picked ) && !strcmp( picked, "/x.se" ), "unless there is no other: %s", picked );
    setenv( "PATH", all_path.c_str(), 1 );
    g_os.fake_input = true;
}
#endif

static Str tell_quit( void *user ) { int *told = (int *)user; return ( *told )++ ? Str{} : str( "{\"cmd\":\"start\"}\n{\"cmd\":\"step\",\"to\":2}\n{\"cmd\":\"quit\"}\n" ); }
static void test_export()
{
    ExportState *x = &g_export;
    namespace fs = std::filesystem;
    char to[1100], path[1400];
    std::error_code ec;
    snprintf( to, sizeof to, "%s/out", g_tmp );
    fs::remove_all( fs::u8path( to ), ec );             // of the last run
    auto press = [&]( const char *row, const char *label ) { settle(); click( box_at( ui_key( label, ui_key( row ) ) ) ); };
    auto kind = [&]( int k ) { settle(); click( box_at( ui_key( export_kinds[k].id, ui_key( "export kinds" ) ) ) ); };
    auto wait = [&] { for ( double end = os_time() + 120; x->busy && os_time() < end; ) { app_frame(); os_sleep( 0.005 ); } CHECK( !x->busy, "it ends" ); settle(); };
    auto there = [&]( const std::string& f ) { snprintf( path, sizeof path, "%s/%s", to, f.c_str() ); return os_file_stamp( path ) != 0; };
    auto run = [&]( const std::string& command, TellFn *tell )
    {
        Gather said = {};
        int told = 0;
        // What it is told and where what it says goes share one pointer, so only one of them at a time.
        static Gather *into; into = &said;
        const int code = os_run( command.c_str(), to, os_compiler(), nullptr, []( void *, const char *p, int n ) { gather( into, p, n ); }, &told, tell );
        push( &said.arena, &said.all, (char)0 );
        const std::string all = said.all.v;
        arena_free( &said.arena );
        return std::make_pair( code, all );
    };

    snprintf( path, sizeof path, "%s/examples/drivetrain/Corner.se", g_repo );
    doc_open( path, false );
    wait_doc();
    press( "toolbar", "Export" );
    CHECK( x->open && g_sim.file && strstr( x->where, "/examples/drivetrain/export" ), "open, with its simulation: %s", x->where );
    CHECK( x->kinds[0] && !x->kinds[1] && !x->kinds[2], "a program to begin with" );
    picture( "export" );
    snprintf( x->where, sizeof x->where, "out" );
    press( "export buttons", "Export" );
    CHECK( !x->busy && strstr( x->why, "a whole path" ), "%s", x->why );
    snprintf( g_os.fake_save, sizeof g_os.fake_save, "%s", to );
    press( "export where row", "Browse" );
    CHECK( tidy_dir( x->where ) == tidy_dir( to ), "%s", x->where );
    kind( 1 );
    kind( 2 );
    kind( 3 );
    // As it is on the screen, not as it was saved.
    CHECK( sim_set_entry( "duration", "2 s" ) && file_dirty( g_sim.file ), "changed" );
    press( "export buttons", "Export" );
    CHECK( x->busy, "%s", x->why );
    for ( double end = os_time() + 60; x->busy && x->at < 0 && os_time() < end; ) { app_frame(); os_sleep( 0.005 ); }
    picture( "export-building" );
    wait();
    CHECK( !x->why[0], "%s", x->why );
    picture( "export-done" );
    for ( int k = 0; k < EXPORT_KINDS; ++k ) for ( const ExportFile& f : export_files( k, "Drivetrain" ) ) CHECK( there( f.name ), "%s", f.name.c_str() );
    int files = 0;
    for ( const auto& f : fs::directory_iterator( fs::u8path( to ), ec ) ) { (void)f; ++files; }
    CHECK( files == x->made.count, "and nothing else: %d", files );
    press( "export buttons", "Show folder" );
    CHECK( tidy_dir( g_os.edited ) == tidy_dir( to ), "%s", g_os.edited );

    // Each of them, used.
    snprintf( path, sizeof path, "%s/%s", to, export_files( 0, "Drivetrain" )[0].name.c_str() );
    const std::string exe = os_quoted( ui_arena(), path ).p;
    CHECK( strstr( run( exe + " --dump-settings", nullptr ).second.c_str(), "sim.duration = 2 (s)" ), "the value that was not saved" );
    const auto piped = run( exe + " --pipe", tell_quit );
    CHECK( piped.first == 0 && strstr( piped.second.c_str(), "\"hello\"" ) && strstr( piped.second.c_str(), "\"done\":true" ), "%d %s", piped.first, piped.second.c_str() );
    snprintf( path, sizeof path, "%s/%s", to, export_files( 1, "Drivetrain" )[0].name.c_str() );
    void *lib = os_library( path );
    const char *( *model_name )() = lib ? ( const char *( * )() )os_symbol( lib, "se_model_name" ) : nullptr;
    CHECK( model_name && !strcmp( model_name(), "Drivetrain" ), "the library loads" );
    snprintf( path, sizeof path, "%s/host.cpp", to );
    write_text( path, "#include \"Drivetrain.hpp\"\nint main() { drivetrain::Sim s; if ( !s.init() ) return 1; while ( !s.done() ) s.tick(); return s.finish(); }\n" );
#ifdef _WIN32
    const auto linked = run( "cmd /d /s /c \"cl /nologo /std:c++20 /EHsc /MD host.cpp Drivetrain.lib /Fe:host.exe && .\\host.exe\"", nullptr );
#else
    const auto linked = run( std::string( (const char *)os_compiler() ) + " -std=c++20 host.cpp libDrivetrain.a -o host && ./host", nullptr );
#endif
    CHECK( linked.first == 0, "%s", linked.second.c_str() );

    // The FMU keeps what another system put in it. tests/emit/fmu_test.py runs one.
#ifdef _WIN32
    const char *here = "Windows", *add = "powershell -NoProfile -Command \"Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem; $z = [IO.Compression.ZipFile]::Open((Join-Path (Get-Location) 'Drivetrain.fmu'), 'Update'); $z.CreateEntry('binaries/other/x').Open().Close(); $z.Dispose()\"";
#else
    const char *here = "Linux", *add = "python3 -c \"import zipfile; zipfile.ZipFile('Drivetrain.fmu', 'a').writestr('binaries/other/x', '')\"";
#endif
    CHECK( !strcmp( x->fmu, here ), "%s", x->fmu );
    CHECK( run( add, nullptr ).first == 0, "added" );
    for ( int k = 0; k < 3; ++k ) kind( k );
    press( "export buttons", "Export" );
    wait();
    CHECK( x->made.count == 1 && strstr( x->fmu, here ) && strstr( x->fmu, "other" ), "%s %s", x->fmu, x->why );
    picture( "export-fmu" );

    // Stopped, and one that does not build.
    kind( 0 );
    kind( 3 );
    press( "export buttons", "Export" );
    for ( double end = os_time() + 60; x->busy && x->at < 0 && os_time() < end; ) { app_frame(); os_sleep( 0.005 ); }
    app_frame();
    click( box_at( ui_key( "Stop", ui_key( "export buttons" ) ) ) );
    wait();
    CHECK( x->open && !strcmp( x->why, "Stopped." ) && !x->made.count, "%s", x->why );
    const Str good = g_sim.file->text;
    g_sim.file->text = str_fmt( &g_sim.file->arena, "%s\nnonsense", good.p );
    settle();
    press( "export buttons", "Export" );
    wait();
    CHECK( x->why[0] && !x->made.count, "refused" );
    picture( "export-refused" );
    g_sim.file->text = good;
    press_key( KEY_ESC );
    CHECK( !x->open, "Esc closes it" );
    snprintf( path, sizeof path, "%s/stdlib/se/sig/ct/SecondOrderLowpass.se", g_repo );
    doc_open( path, false );
    wait_doc();
    CHECK( !can_export(), "not a node of the library" );
}
int main( int argc, char **argv )
{
    if ( argc == 3 && !strcmp( argv[1], "--run-model" ) ) return run_model( argv[2] );
    setvbuf( stdout, nullptr, _IONBF, 0 );
    g_times = argc > 1 && !strcmp( argv[argc - 1], "times" );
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
    // Parts that share nothing, a folder least of all, so that they can run side by side: `model`,
    // and those with a window and the mouse. With none named, all of them.
    const char *part = argc > 2 ? argv[2] : "";
    auto runs = [&]( const char *name ) { return !*part || !strcmp( part, name ); };
    os_exe_dir( g_tmp, sizeof g_tmp );
    if ( *part && strcmp( part, "model" ) ) { strcat( g_tmp, "/" ); strcat( g_tmp, part ); os_make_dir( g_tmp ); }
    strcat( g_tmp, "/tmp" );                // the package of what is in it
    os_make_dir( g_tmp );
    if ( runs( "model" ) )
    {
        RUN( test_theme );
        RUN( test_prose );
        RUN( test_types );
        RUN( test_dependence );
        RUN( test_member_notes );
        RUN( test_classical );
        RUN( test_unfinished );
        RUN( test_edits );
        RUN( test_wire_edits );
        RUN( test_block_edits );
        RUN( test_group_edits );
        RUN( test_member_edits );
        RUN( test_leaf_edits );
        RUN( test_every_leaf );
        RUN( test_give_edits );
        RUN( test_sim_edits );
        RUN( test_units );
        RUN( test_files );
        RUN( test_placed );
        RUN( test_every_file );
        RUN( test_big );
    }
    if ( !runs( "model" ) || !*part ) open_window();
    if ( runs( "program" ) ) RUN( test_program );
    if ( runs( "editing" ) ) RUN( test_editing );
    if ( runs( "wiring" ) )  RUN( test_wiring );
    if ( runs( "blocks" ) )  { RUN( test_blocks ); RUN( test_new ); RUN( test_roots ); RUN( test_freeze ); RUN( test_leaf ); RUN( test_leaf_in_place ); }
    if ( runs( "groups" ) )  { RUN( test_groups ); RUN( test_drops ); }
    if ( runs( "edge" ) )    { RUN( test_edge ); RUN( test_slots ); RUN( test_values ); RUN( test_puts ); RUN( test_toolbar ); }
    if ( runs( "simulate" ) ) { RUN( test_sim_check ); RUN( test_simulate ); RUN( test_sim_settings ); RUN( test_simulate_new ); RUN( test_project ); sim_quit(); }
    if ( runs( "export" ) )  { RUN( test_export ); sim_quit(); }
#ifndef _WIN32
    if ( !strcmp( part, "dialogs" ) ) RUN( test_dialogs );      // only by name: it wants a bus of its own
#endif
    printf( "composer%s%s: %d checks, %d failed\n", *part ? " " : "", part, g_checks, g_failed );
    return g_failed ? 1 : 0;
}
