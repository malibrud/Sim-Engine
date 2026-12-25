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
                CHECK( !rect_touch( run, rect_grow( item_rect( d->items[i] ), -0.05f ) ), "%s: the wire from %s to %s runs under %s", d->name.p, s.name.p, t.name.p, d->items[i].name.p );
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
                CHECK( times == want, "%s: the wire on line %d goes through the edge of %s %d times, not %d", d->name.p, d->wires[w].line, G.label.p, times, want );
                if ( !times ) continue;
                CHECK( !any || fabsf( at.x - first.x ) + fabsf( at.y - first.y ) < 0.01f, "%s: %s has two ways through for the wire on line %d", d->name.p, G.label.p, d->wires[w].line );
                any = true;
                first = at;
            }
            int dots = 0;
            for ( int i = 0; i < g_canvas.dots.count; ++i ) dots += g_canvas.dots[i].net == n && g_canvas.dots[i].group == g;
            CHECK( dots == (int)any, "%s: %d dots on the edge of %s for one signal", d->name.p, dots, G.label.p );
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
static Doc *open_repo( const char *rel )
{
    char path[1200];
    snprintf( path, sizeof path, "%s/%s", g_repo, rel );
    return doc_load( path, g_lib );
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
    V2 grab = item_at( "tiltCalc" );
    move( grab );
    button( EV_MOUSE_DOWN, MOUSE_LEFT );
    for ( int i = 1; i <= 10; ++i ) { g_os.fake_mouse = { grab.x + i * 12.f, grab.y - i * 5.f }; app_frame(); }
    app_frame();
    V2 now = item_at( "tiltCalc" );
    button( EV_MOUSE_UP, MOUSE_LEFT );
    settle();
    CHECK( fabsf( now.x - grab.x - 120 ) < 1.5f && fabsf( now.y - grab.y + 50 ) < 1.5f, "dragged %g, %g", now.x - grab.x, now.y - grab.y );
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
    os_exe_dir( g_tmp, sizeof g_tmp );
    strcat( g_tmp, "/tmp" );
    CreateDirectoryA( g_tmp, nullptr );
    test_theme();
    test_prose();
    test_types();
    test_dependence();
    test_member_notes();
    test_classical();
    test_unfinished();
    test_every_file();
    test_big();
    test_program();
    printf( "composer: %d checks, %d failed\n", g_checks, g_failed );
    return g_failed ? 1 : 0;
}
