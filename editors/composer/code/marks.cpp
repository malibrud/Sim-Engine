#pragma once
// The vocabulary the drawing, the card and the Details panel share: the color of a package,
// the marks for ports, settings and states, and how a value, its unit and its type are written.
#include "view.cpp"

static Color pkg_color( PkgKind k )
{
    switch ( k )
    {
        case PKG_MATH: return T().pkg_math;
        case PKG_SIG:  return T().pkg_sig;
        case PKG_KIN:  return T().pkg_kin;
        case PKG_NET:  return T().pkg_net;
        case PKG_PROJECT: break;
    }
    return T().pkg_project;
}

// A circle, or a ring when nothing is connected.
static void draw_port( V2 at, Color color, bool open, float size )
{
    Rect r = rect_around( at, size );
    if ( open ) d_box( r, T().block_bg, color, size, max_of( 1.f, size * 0.22f ) );
    else d_rect( r, color, size );
}
// A setting's. A square looks bigger than a circle as wide, so it is drawn smaller.
static void draw_square( V2 at, Color color, bool open, float size )
{
    Rect r = rect_around( at, size * 0.8f );
    if ( open ) d_box( r, T().block_bg, color, 0, max_of( 1.f, size * 0.8f * 0.22f ) );
    else d_rect( r, color );
}
// How a state moves: along a curve, at samples, or from one of a few places to another. `u` is the
// height of a row.
static void draw_state_mark( V2 at, Str kind, Color color, float u )
{
    float line = max_of( 1.f, u * 0.075f ), e = u * 0.32f, h = u * 0.23f;
    if ( kind.p[0] == 'f' )
    {
        // Three states, each one step from the others. The links are thin so that the dots stay apart when small.
        V2 dot[] = { at + V2{ 0, -u * 0.21f }, at + V2{ u * 0.25f, u * 0.19f }, at + V2{ -u * 0.25f, u * 0.19f } };
        for ( int i = 0; i < 3; ++i ) d_line( dot[i], dot[( i + 1 ) % 3], max_of( 1.f, u * 0.05f ), color );
        for ( V2 p : dot ) draw_port( p, color, false, u * 0.2f );
        return;
    }
    // Up, then down past where it began: as a curve, or as the stem plot of a few samples. Not a
    // staircase, which would say that the values are what is discrete.
    if ( kind.p[0] == 'd' )
    {
        // Three, because four run together at 100%.
        float value[] = { 0.55f, 1.f, -0.9f }, thin = max_of( 1.f, u * 0.05f );
        d_line( { at.x - e * 1.05f, at.y }, { at.x + e * 1.05f, at.y }, thin, color_fade( color, 0.55f ) );
        for ( int i = 0; i < 3; ++i )
        {
            V2 p = at + V2{ u * 0.23f * ( i - 1 ), -u * 0.28f * value[i] };
            d_line( { p.x, at.y }, p, thin, color );
            draw_port( p, color, false, u * 0.18f );
        }
        return;
    }
    V2 q = at + V2{ -e, 0 };
    for ( int i = 1; i <= 16; ++i )
    {
        float t = i / 16.f;
        V2 v = at + V2{ -e + 2 * e * t, -h * sinf( t * 1.5f * 3.14159265f ) };
        d_line( q, v, line, color );
        q = v;
    }
}

// ─── Members ─────────────────────────────────────────────────────────────────

// A type as it is shown: `Vec3 (m)` is the type Vec3 and the unit m. The unit is never in
// brackets, because its color sets it apart. A type that takes no unit has none; a plain
// number without one says so.
struct TypeParts { Str type, unit; bool unitless; };
static TypeParts type_parts( Str s, bool scalar )
{
    TypeParts p = {};
    int k = 0;
    while ( k < s.n && s.p[k] != '(' ) ++k;
    if ( scalar ) p.unit = s;
    // The space tells a unit from a size: `buffer(1500)` is all type.
    else if ( k < s.n && k > 1 && s.p[k - 1] == ' ' && s.p[s.n - 1] == ')' ) { p.type = { s.p, k - 1 }; p.unit = { s.p + k + 1, s.n - k - 2 }; }
    else p.type = s;
    p.unitless = ( scalar && !s.n ) || str_eq( p.unit, str( "-" ) );
    if ( p.unitless ) p.unit = {};
    return p;
}
// `3.1 (rad/s)`: a number written with its unit, which may not be the one declared.
static bool value_parts( Str s, Str *value, Str *unit )
{
    int k = 0;
    while ( k < s.n && s.p[k] != '(' ) ++k;
    if ( k == s.n || k == 0 || s.p[s.n - 1] != ')' ) return false;
    for ( int i = 0; i < k; ++i ) if ( !strchr( "0123456789.+-eE{}, ", s.p[i] ) ) return false;
    for ( int i = k + 1; i < s.n - 1; ++i ) if ( s.p[i] == '(' || s.p[i] == ')' ) return false;
    *unit = { s.p + k + 1, s.n - k - 2 };
    while ( k > 0 && s.p[k - 1] == ' ' ) --k;
    *value = { s.p, k };
    return k > 0;
}
// As it is typed and shown: `10 (mm)` in the text is `10 mm` in a box.
static Str value_bare( Str s )
{
    Str value, unit;
    return s.n && s.p[0] != '{' && value_parts( s, &value, &unit ) ? str_fmt( ui_arena(), "%.*s %.*s", value.n, value.p, unit.n, unit.p ) : s;
}
// What a member is, as toned text: its value, unit and type, or without a value its type and unit.
static Str member_text( Str value, Str type, bool scalar )
{
    TypeParts t = type_parts( type, scalar );
    if ( value.n && value_parts( value, &value, &t.unit ) ) t.unitless = false;
    Str unit = t.unitless ? toned( TONE_QUIET, str( "no unit" ) ) : toned( TONE_UNIT, t.unit ), shape = toned( TONE_TYPE, t.type );
    return value.n ? tone_join( tone_join( toned( TONE_VALUE, value ), unit ), shape ) : tone_join( shape, unit );
}
// What a state starts at. The settings are in sight wherever this is, so `param.` goes without saying.
static Str start_text( const State& s )
{
    Str from = s.initial, value = from, unit = {};
    if ( from.n > 6 && !memcmp( from.p, "param.", 6 ) ) value = { from.p + 6, from.n - 6 };
    else value_parts( from, &value, &unit );
    return from.n ? tone_join( tone_join( toned( TONE_QUIET, str( "starts at" ) ), toned( TONE_VALUE, value ) ), toned( TONE_UNIT, unit ) ) : Str{};
}

// The node's package and its own name, out of `se.math.Sum`.
struct NodeName { Str package, name; };
static NodeName node_name( Str full )
{
    int dot = full.n;
    while ( dot > 0 && full.p[dot - 1] != '.' ) --dot;
    return { { full.p, max_of( dot - 1, 0 ) }, { full.p + dot, full.n - dot } };
}

// ─── What the card, the tooltips and the Details panel all have to say ───────

static Color note_color() { return color_mix( T().text_muted, T().text, 0.5f ); }       // for what a comment says of a member
static bool setting_lacks( const Item& it, const Setting& s ) { return !it.whole && s.required && !s.given; }
// Where a value came from, when that is not simply where the block was placed.
static Str setting_origin( const Item& it, const Setting& s )
{
    if ( s.from.n ) return toned( TONE_QUIET, str_fmt( ui_arena(), "from setting %s", s.from.p ) );
    return toned( TONE_QUIET, str( it.whole || s.given || s.required ? "" : "default" ) );
}
// All that is said of a setting's value on one line. A bare `param.x` is not a value but where
// one comes from. In the open node itself a setting may be left to whoever uses it.
static Str setting_text( const Item& it, const Setting& s )
{
    Str kind = member_text( {}, s.type, s.scalar );
    if ( setting_lacks( it, s ) ) return tone_join( toned( TONE_WARN, str( "needs a value" ) ), kind );
    if ( !s.real.n ) return tone_join( kind, s.from.n ? setting_origin( it, s ) : toned( TONE_QUIET, str( "set where it is used" ) ) );
    if ( s.real.n > 6 && !memcmp( s.real.p, "param.", 6 ) && !strpbrk( s.real.p, " +-*/(" ) )
        return tone_join( kind, toned( TONE_QUIET, str_fmt( ui_arena(), "from setting %s", s.real.p + 6 ) ) );
    return tone_join( member_text( s.real, s.type, s.scalar ), setting_origin( it, s ) );
}
static const Setting *setting_named( const Array<Setting>& list, Str name )
{
    for ( int i = 0; i < list.count; ++i ) if ( str_eq( list[i].name, name ) ) return &list.v[i];
    return nullptr;
}
// What an output depends on within one pass. An algebraic one can be part of an algebraic loop;
// a state-only one breaks it.
static Str output_kind( const Port& p )
{
    if ( p.held )     return tone_join( toned( TONE_STATE, str( "state-only" ) ), toned( TONE_QUIET, str( "no input reaches it directly" ) ) );
    if ( p.direct.n ) return tone_join( toned( TONE_PLAIN, str( "algebraic" ) ), toned( TONE_QUIET, str_fmt( ui_arena(), "directly from %s", p.direct.p ) ) );
    return toned( TONE_QUIET, str( "depends on no input or state" ) );
}
static int held_outputs( const Item& it )
{
    int n = 0;
    for ( int i = 0; i < it.out.count; ++i ) n += it.out[i].held;
    return n;
}

// "sf", or "sf.b" when it has other ports to be told from.
static Str end_text( const Doc *d, int item, int port, bool output )
{
    const Item& it = d->items[item];
    if ( port < 0 ) return str_fmt( ui_arena(), "%s.%s", it.name.p, it.slots[-1 - port].name.p );
    const Array<Port>& ports = output ? it.out : it.in;
    return it.kind == ITEM_BLOCK && ports.count > 1 ? str_fmt( ui_arena(), "%s.%s", it.name.p, ports[port].name.p ) : it.name;
}
// "to sf.b", "sets rotQ.wc"
static Str reach_text( const Doc *d, const Wire& w )
{
    if ( w.sets ) return str_fmt( ui_arena(), "sets %s.%s", d->items[w.dst].name.p, wire_end( d, w ).name.p );
    return str_fmt( ui_arena(), "to %s", end_text( d, w.dst, w.dst_port, false ).p );
}
// The other use of a name, in the open node itself: "sets half", "used by derivative()".
static Str use_text( const Doc *d, const Use& u )
{
    const Item& to = d->items[u.to];
    return to.kind == ITEM_METHOD ? str_fmt( ui_arena(), "used by %s()", to.name.p ) : str_fmt( ui_arena(), "sets %s", to.name.p );
}
static const char *method_about( Str name )
{
    if ( str_eq( name, str( "init" ) ) )       return "Runs once, before the first step.";
    if ( str_eq( name, str( "derivative" ) ) ) return "How fast each continuous state is changing.";
    if ( str_eq( name, str( "next" ) ) )       return "Runs once a step, and says what the states jump to.";
    if ( str_eq( name, str( "output" ) ) )     return "What the outputs are now.";
    return "Runs once, when the run is over.";
}
