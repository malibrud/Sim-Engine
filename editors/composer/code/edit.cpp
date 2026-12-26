#pragma once
// Changes to the text of a model. Each takes the whole text, finds its place in it with sec's
// parser, and gives back the whole text with only what has to differ rewritten: comments,
// spacing and line ends are the author's. Nothing here knows about the drawing.
//
// Every result is parsed again before it is handed over. An edit that would leave a file that
// does not read, or that says something else than was asked, is refused.
#include "load.cpp"

struct Move { Str name; int x, y; };

namespace edit
{
using std::string;

struct Parsed
{
    std::unique_ptr<se::ast::ModelFile> file;
    const se::ast::NodeDef *node;           // the one named after the file, or null
};
static Parsed parse( const string& text, const string& name )
{
    std::ostringstream sink;
    se::Diagnostics diag( sink, false );
    se::Source src( name + ".se", text );
    Parsed out = { se::Parser( src, diag ).parse_model_file(), nullptr };
    if ( diag.error_count() ) return out;
    for ( const se::ast::NodeDef& n : out.file->nodes ) if ( n.name == name ) out.node = &n;
    return out;
}
static string text_of( Str s ) { return string( s.p, s.n ); }

static size_t line_start( const string& t, size_t at ) { while ( at > 0 && t[at - 1] != '\n' ) --at; return at; }
static size_t line_end( const string& t, size_t at )   // past its newline
{
    while ( at < t.size() && t[at] != '\n' ) ++at;
    return at < t.size() ? at + 1 : at;
}
static bool blank( const string& t, size_t from, size_t to )
{
    for ( ; from < to; ++from ) if ( !isspace( (unsigned char)t[from] ) ) return false;
    return true;
}
// The spaces or tabs a line begins with.
static string indent_at( const string& t, size_t at )
{
    size_t from = line_start( t, at ), to = from;
    while ( to < t.size() && ( t[to] == ' ' || t[to] == '\t' ) ) ++to;
    return t.substr( from, to - from );
}
static string newline_of( const string& t )
{
    size_t n = t.find( '\n' );
    return n != string::npos && n > 0 && t[n - 1] == '\r' ? "\r\n" : "\n";
}

static string entry( const string& name, int x, int y, size_t width )
{
    char at[64];
    snprintf( at, sizeof at, "at %4d, %4d;", x, y );
    return name + string( width > name.size() ? width - name.size() : 0, ' ' ) + " " + at;
}

// Puts a number in place of another, ending in the same column where there are spaces to give.
static void put_number( string *t, const se::Loc& loc, int value )
{
    string s = std::to_string( value );
    size_t from = loc.offset, old = loc.length;
    if ( s.size() < old ) s = string( old - s.size(), ' ' ) + s;
    while ( s.size() > old && from > 1 && ( *t )[from - 1] == ' ' && ( *t )[from - 2] == ' ' ) { --from; ++old; }
    t->replace( from, old, s );
}

static string place( string t, const se::ast::NodeDef& node, const std::vector<Move>& moves )
{
    const std::vector<se::ast::LayoutEntry>& have = node.layout.entries;
    string nl = newline_of( t );
    size_t width = 0;
    for ( const Move& m : moves ) width = max_of( width, (size_t)m.name.n );
    std::vector<Move> fresh;
    for ( const Move& m : moves )
    {
        bool known = false;
        for ( const se::ast::LayoutEntry& e : have ) known |= e.name == text_of( m.name );
        if ( !known ) fresh.push_back( m );
    }
    // From the bottom up, so that the offsets still to be used hold.
    if ( !node.sec_layout.present )
    {
        size_t close = node.close.offset, line = line_start( t, close );
        string in = node.sec_structure.present ? indent_at( t, node.sec_structure.loc.offset ) : "    ", out;
        bool own_line = blank( t, line, close );
        bool spaced = line >= 2 && blank( t, line_start( t, line - 1 ), line );
        if ( !own_line || !spaced ) out += nl;
        out += in + "layout {" + nl;
        for ( const Move& m : fresh ) out += in + in + entry( text_of( m.name ), m.x, m.y, width ) + nl;
        out += in + "}" + nl;
        return t.insert( own_line ? line : close, out );
    }
    if ( !fresh.empty() )
    {
        size_t close = node.layout.close.offset, line = line_start( t, close );
        bool own_line = blank( t, line, close );
        string in = indent_at( t, node.sec_layout.loc.offset ), deep = in + ( in.empty() ? "    " : in ), out;
        if ( !have.empty() && have[0].loc.line != node.sec_layout.loc.line ) deep = indent_at( t, have[0].loc.offset );
        if ( !own_line ) out += nl;
        for ( const Move& m : fresh ) out += deep + entry( text_of( m.name ), m.x, m.y, width ) + nl;
        if ( !own_line ) out += in;
        t.insert( own_line ? line : close, out );
    }
    std::vector<string> done;
    std::vector<std::pair<const se::ast::LayoutEntry *, Move>> change;
    for ( const se::ast::LayoutEntry& e : have )
    {
        if ( std::find( done.begin(), done.end(), e.name ) != done.end() ) continue;       // the first one counts
        done.push_back( e.name );
        for ( const Move& m : moves ) if ( text_of( m.name ) == e.name ) change.push_back( { &e, m } );
    }
    for ( size_t i = change.size(); i-- > 0; )
    {
        if ( change[i].first->y != change[i].second.y ) put_number( &t, change[i].first->y_loc, change[i].second.y );
        if ( change[i].first->x != change[i].second.x ) put_number( &t, change[i].first->x_loc, change[i].second.x );
    }
    return t;
}

static string unplace( string t, const se::ast::NodeDef& node )
{
    size_t from = node.sec_layout.loc.offset, to = node.layout.close.offset + 1;
    size_t start = line_start( t, from ), end = line_end( t, to );
    if ( blank( t, start, from ) && blank( t, to, end ) )
    {
        from = start;
        to = end;
        // And the blank line that set it apart, when another or the end of the node follows.
        size_t before = from ? line_start( t, from - 1 ) : 0, next = line_end( t, to );
        size_t close = node.close.offset;
        if ( before < from && blank( t, before, from ) && ( blank( t, to, next ) || line_start( t, close ) == to ) ) from = before;
    }
    return t.erase( from, to - from );
}

static bool keep( Arena *a, const string& t, Str *out ) { *out = str_copy( a, t.data(), (int)t.size() ); return true; }
}  // namespace edit

// Writes where the blocks are into the `layout` of the node `name`, which it adds if there is
// none. A line for something that is not in `moves` is left alone.
static bool edit_place( Arena *a, Str text, Str name, const Array<Move>& moves, Str *out )
{
    using namespace edit;
    string t = text_of( text ), n = text_of( name );
    Parsed p = parse( t, n );
    if ( !p.node ) return false;
    t = place( t, *p.node, std::vector<Move>( moves.v, moves.v + moves.count ) );
    Parsed q = parse( t, n );
    if ( !q.node || q.node->structure.wires.size() != p.node->structure.wires.size() ) return false;
    for ( int i = 0; i < moves.count; ++i )
    {
        const se::ast::LayoutEntry *found = nullptr;
        for ( const se::ast::LayoutEntry& e : q.node->layout.entries ) if ( !found && e.name == text_of( moves[i].name ) ) found = &e;
        if ( !found || found->x != moves[i].x || found->y != moves[i].y ) return false;
    }
    return keep( a, t, out );
}
// Takes the `layout` of the node out.
static bool edit_unplace( Arena *a, Str text, Str name, Str *out )
{
    using namespace edit;
    string t = text_of( text ), n = text_of( name );
    Parsed p = parse( t, n );
    if ( !p.node || !p.node->sec_layout.present ) return false;
    t = unplace( t, *p.node );
    Parsed q = parse( t, n );
    return q.node && !q.node->sec_layout.present && q.node->structure.wires.size() == p.node->structure.wires.size() && keep( a, t, out );
}
