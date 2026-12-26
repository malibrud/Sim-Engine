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

// ─── Wires ───────────────────────────────────────────────────────────────────
// `a --> b --> c, d;` is one statement and three links, which are counted through the whole
// structure in the order they are written. The parser has already taken the chains apart, so a
// statement is put together again from the wires that begin in the same place.

namespace edit
{
struct Statement
{
    size_t at;                                      // where it begins
    std::vector<const se::ast::Endpoint *> chain;   // what is left of each arrow,
    std::vector<const se::ast::Endpoint *> last;    // and what the last one goes to
    int first;                                      // the number of its first link
    int links() const { return (int)( chain.size() - 1 + last.size() ); }
};
static std::vector<Statement> statements( const se::ast::NodeDef& node )
{
    std::vector<Statement> out;
    int link = 0;
    for ( const se::ast::Wire& w : node.structure.wires )
    {
        if ( out.empty() || out.back().at != w.loc.offset ) { out.push_back( {} ); out.back().at = w.loc.offset; out.back().first = link; }
        out.back().chain.push_back( &w.source );
        out.back().last.clear();
        for ( const se::ast::Endpoint& e : w.dests ) { out.back().last.push_back( &e ); ++link; }
    }
    return out;
}
static std::vector<string> links_of( const se::ast::NodeDef& node )     // "a.x --> b.y", in order
{
    std::vector<string> out;
    for ( const se::ast::Wire& w : node.structure.wires ) for ( const se::ast::Endpoint& e : w.dests ) out.push_back( w.source.str() + " --> " + e.str() );
    return out;
}

// Past a comment or a string that begins at `i`, or `i` when none does.
static size_t past_inert( const string& t, size_t i )
{
    if ( !t.compare( i, 2, "//" ) ) { while ( i < t.size() && t[i] != '\n' ) ++i; return i; }
    if ( !t.compare( i, 2, "/*" ) ) { size_t e = t.find( "*/", i + 2 ); return e == string::npos ? t.size() : e + 2; }
    if ( i < t.size() && t[i] == '"' )
    {
        for ( ++i; i < t.size() && t[i] != '"'; ++i ) if ( t[i] == '\\' ) ++i;
        return min_of( i + 1, t.size() );
    }
    return i;
}
// The end of what is written from `i` on: before the next arrow, comma or semicolon, and before
// any space or comment in front of that.
static size_t endpoint_end( const string& t, size_t i )
{
    size_t end = i;
    while ( i < t.size() )
    {
        size_t past = past_inert( t, i );
        if ( past != i ) { if ( t[i] == '"' ) end = past; i = past; continue; }
        if ( t[i] == ',' || t[i] == ';' || !t.compare( i, 3, "-->" ) ) break;
        if ( !isspace( (unsigned char)t[i] ) ) end = i + 1;
        ++i;
    }
    return end;
}
static size_t find_mark( const string& t, size_t i, char mark )
{
    while ( i < t.size() && t[i] != mark ) { size_t past = past_inert( t, i ); i = past != i ? past : i + 1; }
    return i;
}
static string slice( const string& t, const se::ast::Endpoint& e ) { return t.substr( e.loc.offset, endpoint_end( t, e.loc.offset ) - e.loc.offset ); }
static void rewrite( string *t, const se::ast::Endpoint& e, const string& with ) { t->replace( e.loc.offset, endpoint_end( *t, e.loc.offset ) - e.loc.offset, with ); }

// A whole statement out, with its line and the comment at the end of it when nothing else is there.
static string drop_statement( string t, size_t from )
{
    size_t to = min_of( find_mark( t, from, ';' ) + 1, t.size() ), start = line_start( t, from ), end = line_end( t, to ), rest = to;
    while ( rest < end && isspace( (unsigned char)t[rest] ) ) ++rest;
    bool first = blank( t, start, from ), last = rest == end || !t.compare( rest, 2, "//" );
    if ( first && last )
    {
        // Of the two blank lines this would bring together, one is enough.
        bool above = start > 0 && blank( t, line_start( t, start - 1 ), start ), below = end < t.size() && blank( t, end, line_end( t, end ) );
        return t.erase( start, ( above && below ? line_end( t, end ) : end ) - start );
    }
    if ( rest < end && t[rest] != '}' && !last ) return t.erase( from, rest - from );       // up to the next one
    while ( from > start && ( t[from - 1] == ' ' || t[from - 1] == '\t' ) ) --from;
    return t.erase( from, to - from );
}
static string cut_link( string t, const se::ast::NodeDef& node, int link )
{
    for ( const Statement& s : statements( node ) )
    {
        int k = link - s.first, hops = (int)s.chain.size();
        if ( k < 0 || k >= s.links() ) continue;
        if ( k >= hops - 1 )                                                // to one of the last ones
        {
            size_t j = k - ( hops - 1 );
            if ( s.last.size() > 1 )
            {
                size_t from = j + 1 < s.last.size() ? s.last[j]->loc.offset : endpoint_end( t, s.last[j - 1]->loc.offset );
                size_t to   = j + 1 < s.last.size() ? s.last[j + 1]->loc.offset : endpoint_end( t, s.last[j]->loc.offset );
                return t.erase( from, to - from );
            }
            if ( hops == 1 ) return drop_statement( t, s.at );
            size_t from = endpoint_end( t, s.chain[hops - 1]->loc.offset ), to = endpoint_end( t, s.last[0]->loc.offset );
            return t.erase( from, to - from );
        }
        size_t next = s.chain[k + 1]->loc.offset;
        if ( k == 0 ) return t.erase( s.at, next - s.at );                  // the chain begins one later
        size_t end = endpoint_end( t, s.chain[k]->loc.offset );             // in two
        return t.replace( end, next - end, ";" + newline_of( t ) + indent_at( t, s.at ) );
    }
    return {};
}

// How the lines directly inside the braces around `at` are indented.
static string indent_inside( const string& t, size_t structure, size_t at )
{
    std::vector<size_t> open;
    for ( size_t i = structure; i < at; )
    {
        size_t past = past_inert( t, i );
        if ( past != i ) { i = past; continue; }
        if ( t[i] == '{' ) open.push_back( i );
        if ( t[i] == '}' && !open.empty() ) open.pop_back();
        ++i;
    }
    if ( open.empty() ) return indent_at( t, at );
    string outer = indent_at( t, open.back() );
    for ( size_t line = line_end( t, open.back() ); line < at; line = line_end( t, line ) )
        if ( !blank( t, line, line_end( t, line ) ) )
        {
            string in = indent_at( t, line );
            if ( in.size() > outer.size() ) return in;
            break;
        }
    return outer + ( !outer.empty() && outer[0] == '\t' ? "\t" : "    " );
}
static string head( const se::ast::Endpoint& e ) { return e.is_self ? "self" : e.is_literal || e.segs.empty() ? "" : e.segs[0]; }
// A statement of its own: below the last one into the same block, or else below the last one out
// of the block it comes from, or into that, or else below them all.
static string add_link( string t, const se::ast::NodeDef& node, const string& from, const string& to )
{
    string wire = from + " --> " + to + ";", nl = newline_of( t );
    string src = from.substr( 0, from.find( '.' ) ), dst = to.substr( 0, to.find( '.' ) );
    const std::vector<Statement> all = statements( node );
    const Statement *after = nullptr, *out_of = nullptr, *before = nullptr;
    for ( const Statement& s : all )
    {
        for ( const se::ast::Endpoint *e : s.last )
        {
            if ( head( *e ) == dst ) after = &s;
            if ( src != "self" && head( *e ) == src ) before = &s;
        }
        for ( size_t i = 0; i < s.chain.size(); ++i )
        {
            if ( i && head( *s.chain[i] ) == dst ) after = &s;
            if ( src != "param" && head( *s.chain[i] ) == src ) out_of = &s;
        }
    }
    if ( !after ) after = out_of ? out_of : before ? before : all.empty() ? nullptr : &all.back();
    size_t structure = node.sec_structure.loc.offset;
    if ( after )
    {
        size_t semi = find_mark( t, after->at, ';' ) + 1, end = line_end( t, semi );
        // Below its line, unless something on that line goes on past the end of it.
        bool own_line = true;
        for ( size_t i = semi; i < end; )
        {
            size_t past = past_inert( t, i );
            if ( past != i ) { own_line &= past <= end; i = past; continue; }
            if ( !isspace( (unsigned char)t[i] ) ) own_line = t[i] == ';';
            ++i;
        }
        if ( own_line ) return t.insert( end, indent_inside( t, structure, after->at ) + wire + nl );
        return t.insert( semi, " " + wire );
    }
    // The first one of all: at the end, set apart from the blocks.
    size_t close = find_mark( t, structure, '{' ) + 1;
    for ( int depth = 1; close < t.size(); )
    {
        size_t past = past_inert( t, close );
        if ( past != close ) { close = past; continue; }
        depth += t[close] == '{' ? 1 : t[close] == '}' ? -1 : 0;
        if ( !depth ) break;
        ++close;
    }
    size_t line = line_start( t, close );
    if ( !blank( t, line, close ) ) return t.insert( close, wire + " " );
    bool apart = line == 0 || blank( t, line_start( t, line - 1 ), line ) || node.structure.instances.empty();
    return t.insert( line, ( apart ? "" : nl ) + indent_inside( t, structure, close ) + wire + nl );
}
// The link from somewhere else, or to somewhere else: in its place where that touches no other.
static string move_link( const string& text, const se::ast::NodeDef& node, const string& name, int link, const string& from, const string& to )
{
    string t = text;
    for ( const Statement& s : statements( node ) )
    {
        int k = link - s.first, hops = (int)s.chain.size();
        if ( k < 0 || k >= s.links() ) continue;
        const se::ast::Endpoint& a = *s.chain[min_of( k, hops - 1 )], &b = k < hops - 1 ? *s.chain[k + 1] : *s.last[k - ( hops - 1 )];
        if ( from.empty() && k >= hops - 1 ) { rewrite( &t, b, to ); return t; }
        if ( to.empty() && k == 0 && ( hops > 1 || s.last.size() == 1 ) ) { rewrite( &t, a, from ); return t; }
        string src = from.empty() ? slice( t, a ) : from, dst = to.empty() ? slice( t, b ) : to;
        t = cut_link( t, node, link );
        Parsed p = parse( t, name );
        return p.node ? add_link( t, *p.node, src, dst ) : string();
    }
    return {};
}
}  // namespace edit

// Changes what is connected, as one edit. The links in `gone` go. Then `link`, when it is not -1,
// comes from `from` or goes to `to`, whichever is given, or goes too when neither is; and when it
// is -1 there is a new one between the two.
static bool edit_wires( Arena *a, Str text, Str name, Array<int> gone, int link, Str from, Str to, Str *out )
{
    using namespace edit;
    string t = text_of( text ), n = text_of( name ), src = text_of( from ), dst = text_of( to );
    Parsed p = parse( t, n );
    if ( !p.node ) return false;
    const size_t blocks = p.node->structure.instances.size(), places = p.node->layout.entries.size();
    std::vector<string> want = links_of( *p.node );
    std::vector<int> cut( gone.v, gone.v + gone.count );
    if ( link >= (int)want.size() ) return false;
    string moved = link < 0 ? "" : want[link];
    if ( link >= 0 && src.empty() && dst.empty() ) { cut.push_back( link ); link = -1; moved = ""; }
    else if ( link < 0 && ( src.empty() != dst.empty() ) ) return false;
    std::sort( cut.begin(), cut.end() );
    cut.erase( std::unique( cut.begin(), cut.end() ), cut.end() );
    for ( size_t i = cut.size(); i-- > 0; )             // from the bottom up, so that the numbers hold
    {
        if ( cut[i] < 0 || cut[i] >= (int)want.size() || cut[i] == link ) return false;
        t = cut_link( t, *p.node, cut[i] );
        p = parse( t, n );
        if ( !p.node ) return false;
        want.erase( want.begin() + cut[i] );
        if ( link > cut[i] ) --link;
    }
    if ( link >= 0 )
    {
        size_t arrow = moved.rfind( " --> " );          // a text constant may have one in it
        t = move_link( t, *p.node, n, link, src, dst );
        want.erase( want.begin() + link );
        want.push_back( ( src.empty() ? moved.substr( 0, arrow ) : src ) + " --> " + ( dst.empty() ? moved.substr( arrow + 5 ) : dst ) );
    }
    else if ( !src.empty() )
    {
        t = add_link( t, *p.node, src, dst );
        want.push_back( src + " --> " + dst );
    }
    Parsed q = parse( t, n );
    if ( !q.node || q.node->structure.instances.size() != blocks || q.node->layout.entries.size() != places ) return false;
    std::vector<string> have = links_of( *q.node );
    std::sort( have.begin(), have.end() );
    std::sort( want.begin(), want.end() );
    return have == want && keep( a, t, out );
}
