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
static string slice( const string& t, const se::ast::Endpoint& e ) { return t.substr( e.loc.offset, endpoint_end( t, e.loc.offset ) - e.loc.offset ); }
static void rewrite( string *t, const se::ast::Endpoint& e, const string& with ) { t->replace( e.loc.offset, endpoint_end( *t, e.loc.offset ) - e.loc.offset, with ); }

// `next` is where the line after a trailing comment begins, and `mark` where that comment does:
// past the lines that go on with it, lined up with where it began.
static size_t past_comment( const string& t, size_t mark, size_t next )
{
    for ( size_t column = mark - line_start( t, mark ); next < t.size(); )
    {
        size_t at = next, to = line_end( t, next );
        while ( at < to && ( t[at] == ' ' || t[at] == '\t' ) ) ++at;
        if ( at - next != column || t.compare( at, 2, "//" ) ) break;
        next = to;
    }
    return next;
}
// A whole statement out, with its line and the comment at the end of it when nothing else is there.
static string drop_range( string t, size_t from, size_t to, bool tidy = false )
{
    size_t start = line_start( t, from ), end = line_end( t, to ), rest = to;
    while ( rest < end && isspace( (unsigned char)t[rest] ) ) ++rest;
    bool first = blank( t, start, from ), last = rest == end || !t.compare( rest, 2, "//" );
    if ( first && last )
    {
        if ( rest < end ) end = past_comment( t, rest, end );
        // Of the two blank lines this would bring together, one is enough.
        bool above = start > 0 && blank( t, line_start( t, start - 1 ), start ), below = end < t.size() && blank( t, end, line_end( t, end ) );
        // With `tidy` there is none left in front of a closing brace, and what is above it moves too.
        size_t next = end;
        while ( next < t.size() && ( t[next] == ' ' || t[next] == '\t' ) ) ++next;
        if ( tidy && above && next < t.size() && t[next] == '}' ) start = line_start( t, start - 1 );
        return t.erase( start, ( above && below ? line_end( t, end ) : end ) - start );
    }
    if ( rest < end && t[rest] != '}' && !last ) return t.erase( from, rest - from );       // up to the next one
    while ( from > start && ( t[from - 1] == ' ' || t[from - 1] == '\t' ) ) --from;
    return t.erase( from, to - from );
}
static string drop_statement( const string& t, size_t from, bool tidy = false ) { return drop_range( t, from, min_of( find_mark( t, from, ';' ) + 1, t.size() ), tidy ); }
static string cut_link( string t, const se::ast::NodeDef& node, int link, bool tidy = false )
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
            if ( hops == 1 ) return drop_statement( t, s.at, tidy );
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
    size_t close = close_of( t, find_mark( t, structure, '{' ) );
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
// A value on an input, `to`: a number, text in quotes, or one of the composite's settings. It takes the
// place of whatever is wired there, in the same spot when that is a value too. An empty one takes that off.
// `only`: the block has no other input, so the text may leave the port out.
static bool edit_put( Arena *a, Str text, Str name, Str to, bool only, Str value, Str *out )
{
    using namespace edit;
    string say;
    if ( value.n )
    {
        const Parsed one = parse( "package t;\nnode X {\n    structure {\n" + text_of( value ) + "\n--> x;\n    }\n}\n", "X" );
        if ( !one.node || one.node->structure.wires.size() != 1 || one.node->structure.wires[0].dests.size() != 1 ) return false;
        const se::ast::Endpoint& e = one.node->structure.wires[0].source;
        say = e.str();
        if ( !e.is_literal && ( e.is_self || e.segs.size() < 2 || e.segs[0] != "param" ) ) return false;
    }
    const Parsed p = parse( text_of( text ), text_of( name ) );
    if ( !p.node ) return false;
    const string full = text_of( to ), bare = only ? full.substr( 0, full.find( '.' ) ) : full;
    Array<int> gone = {};
    int here = 0, link = -1;
    for ( const se::ast::Wire& w : p.node->structure.wires )
        for ( const se::ast::Endpoint& e : w.dests )
        {
            const int at = here++;
            if ( e.str() != full && e.str() != bare ) continue;
            if ( link < 0 && w.source.is_literal && !say.empty() ) link = at;
            else push( a, &gone, at );
        }
    return edit_wires( a, text, name, gone, link, str( say.c_str() ), link >= 0 || say.empty() ? Str{} : to, out );
}

// ─── Blocks ──────────────────────────────────────────────────────────────────

namespace edit
{
static size_t instance_start( const string& t, const se::ast::Instance& inst )
{
    if ( !inst.annotations.empty() ) return inst.annotations[0].loc.offset;
    size_t at = inst.loc.offset;                    // of the name: back over `node`
    return at = t.rfind( "node", at ), at == string::npos ? inst.loc.offset : at;
}
static size_t instance_end( const string& t, const se::ast::Instance& inst )      // past its semicolon
{
    size_t i = inst.loc.offset;
    while ( i < t.size() && t[i] != ';' )
    {
        size_t past = past_inert( t, i );
        i = past != i ? past : t[i] == '{' ? close_of( t, i ) + 1 : i + 1;
    }
    return min_of( i + 1, t.size() );
}
static const se::ast::Instance *instance( const se::ast::NodeDef& node, const string& name )
{
    for ( const se::ast::Instance& i : node.structure.instances ) if ( i.name == name ) return &i;
    return nullptr;
}
static std::vector<string> names_of( const se::ast::NodeDef& node )
{
    std::vector<string> out;
    for ( const se::ast::Instance& i : node.structure.instances ) out.push_back( i.name );
    return out;
}
static bool one_line( const string& s ) { return s.find_first_of( ";\n" ) == string::npos && s.find( "//" ) == string::npos && s.find( "/*" ) == string::npos; }
static bool is_name( const string& s )
{
    if ( s.empty() || isdigit( (unsigned char)s[0] ) ) return false;
    for ( char c : s ) if ( !isalnum( (unsigned char)c ) && c != '_' ) return false;
    for ( const char *taken : { "param", "in", "out", "state", "der", "next", "var", "log", "sim" } ) if ( s == taken ) return false;
    return true;                                    // the parser knows the other reserved words
}

// What `package.type` is called in this file. Adds a `use` for it when there is none.
static string name_here( string *t, const se::ast::ModelFile& file, const string& package, const string& type )
{
    if ( package.empty() || package == file.package.str() ) return type;
    const string full = package + "." + type;
    string best;
    size_t covered = 0;
    std::vector<string> taken;
    for ( const se::ast::UseDecl& u : file.uses )
    {
        const string path = u.path.str(), alias = u.path.segs.empty() ? "" : u.path.segs.back();
        taken.push_back( alias );
        if ( path == full ) return alias;
        if ( path.size() > covered && ( package + "." ).compare( 0, path.size() + 1, path + "." ) == 0 ) { best = alias + full.substr( path.size() ); covered = path.size(); }
    }
    if ( covered ) return best;
    for ( const se::ast::NodeDef& n : file.nodes ) taken.push_back( n.name );
    for ( const se::ast::TypeDef& n : file.types ) taken.push_back( n.name );
    for ( const se::ast::EnumDef& n : file.enums ) taken.push_back( n.name );
    size_t dot = package.rfind( '.' );
    const string alias = dot == string::npos ? package : package.substr( dot + 1 );
    if ( std::find( taken.begin(), taken.end(), alias ) != taken.end() ) return full;
    const string nl = newline_of( *t );
    size_t at = 0;
    bool first = file.uses.empty();
    if ( !first ) at = file.uses.back().loc.offset;
    else if ( file.has_package ) at = file.package.loc.offset;
    if ( !first || file.has_package )
    {
        at = find_mark( *t, at, ';' ) + 1;
        size_t end = line_end( *t, at );
        // Past a comment beside it, unless more follows on the line.
        size_t rest = at;
        while ( rest < end && ( ( *t )[rest] == ' ' || ( *t )[rest] == '\t' ) ) ++rest;
        if ( rest >= end || ( *t )[rest] == '\n' || ( *t )[rest] == '\r' || !t->compare( rest, 2, "//" ) ) at = end;
        else { t->insert( at, " use " + package + ";" ); return alias + "." + type; }
        if ( at && ( *t )[at - 1] != '\n' ) { t->insert( at, nl ); at += nl.size(); }
    }
    bool apart = blank( *t, at, line_end( *t, at ) );
    t->insert( at, ( first && file.has_package ? nl : "" ) + "use " + package + ";" + nl + ( first && !apart ? nl : "" ) );
    return alias + "." + type;
}

// Below the last block of the same group, or else first in it.
static string add_instance( string t, const se::ast::NodeDef& node, const string& say, size_t group )
{
    const string nl = newline_of( t );
    const size_t structure = node.sec_structure.loc.offset;
    const se::ast::Instance *last = nullptr;
    for ( const se::ast::Instance& i : node.structure.instances ) if ( i.group == group ) last = &i;
    if ( last )
    {
        size_t end = instance_end( t, *last ), rest = end, stop = line_end( t, end );
        while ( rest < stop && isspace( (unsigned char)t[rest] ) ) ++rest;
        if ( rest < stop && t.compare( rest, 2, "//" ) ) return t.insert( end, " " + say );
        string in = indent_inside( t, structure, instance_start( t, *last ) );
        if ( rest < stop ) stop = past_comment( t, rest, stop );
        return t.insert( stop, in + say + nl );
    }
    size_t open = find_mark( t, group == string::npos ? structure : node.structure.groups[group].loc.offset, '{' ), close = close_of( t, open );
    string outer = indent_at( t, open ), in = outer + ( !outer.empty() && outer[0] == '\t' ? "\t" : "    " );
    if ( blank( t, open + 1, close ) ) return t.replace( open + 1, close - open - 1, nl + in + say + nl + outer );
    size_t line = line_end( t, open );
    if ( line > close || !blank( t, open + 1, line ) ) return t.insert( open + 1, " " + say );
    return t.insert( line, in + say + nl + ( blank( t, line, line_end( t, line ) ) ? "" : nl ) );
}
}  // namespace edit

// A block more: `type` of `package`, with no units said and nothing set, in the group with that
// number or -1. The name is made from the type, clear of the others and of those in `avoid`.
static bool edit_add( Arena *a, Str text, Str name, Str package, Str type, int group, const Array<Str>& avoid, Str *made, Str *out )
{
    using namespace edit;
    const string t = text_of( text ), n = text_of( name );
    Parsed p = parse( t, n );
    if ( !p.node || !p.node->sec_structure.present || group >= (int)p.node->structure.groups.size() ) return false;
    std::vector<string> names = names_of( *p.node ), taken = names;
    for ( int i = 0; i < avoid.count; ++i ) taken.push_back( text_of( avoid[i] ) );
    string base = text_of( type );
    // PIDLoop: pidLoop. Sum: sum.
    for ( size_t i = 0; i < base.size() && isupper( (unsigned char)base[i] ) && ( !i || i + 1 == base.size() || !islower( (unsigned char)base[i + 1] ) ); ++i ) base[i] = (char)tolower( (unsigned char)base[i] );
    for ( int k = 1; k < 1000; ++k )
    {
        const string call = k == 1 ? base : base + std::to_string( k );
        if ( !is_name( call ) || std::find( taken.begin(), taken.end(), call ) != taken.end() ) continue;
        string s = t;
        // The block first: it is below the `use` lines, so the offsets hold for them.
        string probe = t, here = name_here( &probe, *p.file, text_of( package ), text_of( type ) );
        s = add_instance( s, *p.node, "node " + call + ": " + here + ";", group < 0 ? string::npos : (size_t)group );
        name_here( &s, *p.file, text_of( package ), text_of( type ) );
        Parsed q = parse( s, n );
        if ( !q.node ) continue;                    // a reserved word: with a number it is not
        std::vector<string> have = names_of( *q.node ), want = names;
        want.push_back( call );
        std::sort( have.begin(), have.end() );
        std::sort( want.begin(), want.end() );
        const se::ast::Instance *made_it = instance( *q.node, call );
        if ( have != want || links_of( *q.node ) != links_of( *p.node ) || !made_it || (int)made_it->group != group ) return false;
        *made = str_copy( a, call.data(), (int)call.size() );
        return keep( a, s, out );
    }
    return false;
}

// The same block under another name, in its wires and its place too.
static bool edit_rename( Arena *a, Str text, Str name, Str from, Str to, Str *out )
{
    using namespace edit;
    string t = text_of( text ), n = text_of( name ), old = text_of( from ), call = text_of( to );
    Parsed p = parse( t, n );
    if ( !p.node || !is_name( call ) || !instance( *p.node, old ) || instance( *p.node, call ) ) return false;
    std::vector<size_t> at;
    std::vector<string> want;
    for ( const se::ast::Instance& i : p.node->structure.instances ) if ( i.name == old ) at.push_back( i.loc.offset );
    for ( const se::ast::LayoutEntry& e : p.node->layout.entries ) if ( e.name == old ) at.push_back( e.loc.offset );
    auto swap_in = [&]( const se::ast::Endpoint& e ) { string s = e.str(); return head( e ) == old ? call + s.substr( old.size() ) : s; };
    for ( const se::ast::Wire& w : p.node->structure.wires )
        for ( const se::ast::Endpoint& e : w.dests )
        {
            want.push_back( swap_in( w.source ) + " --> " + swap_in( e ) );
            if ( head( e ) == old ) at.push_back( e.loc.offset );
            if ( head( w.source ) == old ) at.push_back( w.source.loc.offset );
        }
    std::sort( at.begin(), at.end() );
    at.erase( std::unique( at.begin(), at.end() ), at.end() );          // a chain's middle is an end twice
    for ( size_t i = at.size(); i-- > 0; )
    {
        if ( t.compare( at[i], old.size(), old ) ) return false;
        t.replace( at[i], old.size(), call );
    }
    Parsed q = parse( t, n );
    if ( !q.node || links_of( *q.node ) != want || !instance( *q.node, call ) || instance( *q.node, old ) || q.node->structure.instances.size() != p.node->structure.instances.size() ) return false;
    for ( const se::ast::LayoutEntry& e : q.node->layout.entries ) if ( e.name == old ) return false;
    return keep( a, t, out );
}

// Without these blocks, their wires and their places. A comment beside one goes with it, and one
// above it stays, since it may be about more than that block.
static bool edit_remove( Arena *a, Str text, Str name, const Array<Str>& blocks, Str *out )
{
    using namespace edit;
    string t = text_of( text ), n = text_of( name );
    Parsed p = parse( t, n );
    if ( !p.node ) return false;
    std::vector<string> gone, want;
    for ( int i = 0; i < blocks.count; ++i ) gone.push_back( text_of( blocks[i] ) );
    auto going = [&]( const string& s ) { return std::find( gone.begin(), gone.end(), s ) != gone.end(); };
    std::vector<int> cut;
    int link = 0;
    for ( const se::ast::Wire& w : p.node->structure.wires )
        for ( const se::ast::Endpoint& e : w.dests )
        {
            if ( going( head( w.source ) ) || going( head( e ) ) ) cut.push_back( link );
            else want.push_back( w.source.str() + " --> " + e.str() );
            ++link;
        }
    std::vector<string> left;
    for ( const string& s : names_of( *p.node ) ) if ( !going( s ) ) left.push_back( s );
    if ( left.size() + gone.size() != p.node->structure.instances.size() ) return false;
    for ( size_t i = cut.size(); i-- > 0; )
    {
        t = cut_link( t, *p.node, cut[i] );
        p = parse( t, n );
        if ( !p.node ) return false;
    }
    std::vector<std::pair<size_t, size_t>> ranges;
    for ( const se::ast::Instance& i : p.node->structure.instances ) if ( going( i.name ) ) ranges.push_back( { instance_start( t, i ), instance_end( t, i ) } );
    size_t places = 0;
    for ( const se::ast::LayoutEntry& e : p.node->layout.entries )
        if ( going( e.name ) ) { ranges.push_back( { e.loc.offset, find_mark( t, e.loc.offset, ';' ) + 1 } ); ++places; }
    std::sort( ranges.begin(), ranges.end() );
    for ( size_t i = ranges.size(); i-- > 0; ) t = drop_range( t, ranges[i].first, ranges[i].second, true );
    if ( places && places == p.node->layout.entries.size() )
    {
        p = parse( t, n );
        if ( !p.node ) return false;
        t = unplace( t, *p.node );
    }
    Parsed q = parse( t, n );
    return q.node && names_of( *q.node ) == left && links_of( *q.node ) == want && keep( a, t, out );
}

// ─── Groups ──────────────────────────────────────────────────────────────────
// A group is braces around some of the blocks and a title: nothing but the drawing knows of it. So
// what is checked here is that every block is in the group it should be, and the rest as it was.

namespace edit
{
const size_t NO_GROUP = string::npos;

static std::vector<string> group_path( const se::ast::NodeDef& node, size_t g )      // the titles around it, the outermost first
{
    std::vector<string> out;
    for ( ; g != NO_GROUP; g = node.structure.groups[g].parent ) out.insert( out.begin(), node.structure.groups[g].label );
    return out;
}
static bool inside( const se::ast::NodeDef& node, size_t g, size_t outer )      // or the same
{
    while ( g != outer && g != NO_GROUP ) g = node.structure.groups[g].parent;
    return g == outer;
}
typedef std::map<string, std::vector<string>> Homes;        // by block: the titles around it
static Homes homes( const se::ast::NodeDef& node )
{
    Homes out;
    for ( const se::ast::Instance& i : node.structure.instances ) out[i.name] = group_path( node, i.group );
    return out;
}
static std::vector<string> sorted( std::vector<string> v ) { std::sort( v.begin(), v.end() ); return v; }
// Whether `t` is `was` with `groups` groups, the blocks in those of `want`, and all else the same.
static bool regrouped( const string& t, const string& name, const se::ast::NodeDef& was, size_t groups, const Homes& want )
{
    Parsed q = parse( t, name );
    return q.node && q.node->structure.groups.size() == groups && q.node->structure.instances.size() == was.structure.instances.size() && homes( *q.node ) == want
        && sorted( links_of( *q.node ) ) == sorted( links_of( was ) ) && q.node->layout.entries.size() == was.layout.entries.size();
}

static size_t group_start( const se::ast::Group& g ) { return g.annotations.empty() ? g.loc.offset : g.annotations[0].loc.offset; }
static size_t group_open( const string& t, const se::ast::Group& g ) { return find_mark( t, g.loc.offset, '{' ); }
static size_t group_end( const string& t, const se::ast::Group& g ) { return min_of( close_of( t, group_open( t, g ) ) + 1, t.size() ); }
static string quoted( const string& s )
{
    string out = "\"";
    for ( char c : s ) { if ( c == '"' || c == '\\' ) out += '\\'; out += c; }
    return out + "\"";
}
static bool is_title( const string& s )
{
    for ( char c : s ) if ( (unsigned char)c < ' ' ) return false;
    return !blank( s, 0, s.size() );
}
// Where the comment on the lines right above a statement begins, or the statement's own line. Lines
// indented otherwise go on with a comment beside the statement before.
static size_t with_comment( const string& t, size_t at )
{
    size_t line = line_start( t, at );
    const string in = indent_at( t, at );
    while ( line > 0 )
    {
        const size_t above = line_start( t, line - 1 );
        if ( indent_at( t, above ) != in || t.compare( above + in.size(), 2, "//" ) ) break;
        line = above;
    }
    return line;
}
static size_t past_spaces( const string& t, size_t at ) { while ( at < t.size() && ( t[at] == ' ' || t[at] == '\t' || t[at] == '\r' ) ) ++at; return at; }
// Whole lines, each with the indent `from` made into `to`.
static string indented( const string& t, const string& from, const string& to )
{
    string out;
    for ( size_t at = 0; at < t.size(); )
    {
        const size_t end = line_end( t, at );
        if ( !blank( t, at, end ) && !t.compare( at, from.size(), from ) ) { out += to; at += from.size(); }
        out.append( t, at, end - at );
        at = end;
    }
    return out;
}
// What is to be moved: a block, or a whole group, with the comments that are about it.
struct Piece
{
    size_t from, to;            // of the statement alone
    size_t parent;
    size_t begin, end;          // of what is taken: its lines, when nothing else is on them
    bool   lines;
};
static Piece piece( const string& t, size_t from, size_t to, size_t parent )
{
    Piece p = { from, to, parent, from, to, false };
    const size_t rest = past_spaces( t, to );
    const bool more = rest < t.size() && t[rest] != '\n' && t.compare( rest, 2, "//" );
    if ( more || !blank( t, line_start( t, from ), from ) ) return p;
    p.lines = true;
    p.begin = with_comment( t, from );
    p.end = line_end( t, to );
    if ( !t.compare( rest, 2, "//" ) ) p.end = past_comment( t, rest, p.end );
    return p;
}
// These blocks as pieces, in the order of the text. With `wholes` a group that has every block of
// it among them is one piece, with what is in it.
static std::vector<Piece> pieces_of( const string& t, const se::ast::NodeDef& node, const std::vector<string>& picked, bool wholes )
{
    const se::ast::Structure& s = node.structure;
    auto taken = [&]( const string& block ) { return std::find( picked.begin(), picked.end(), block ) != picked.end(); };
    std::vector<bool> whole( s.groups.size() );
    for ( size_t g = 0; wholes && g < s.groups.size(); ++g )
    {
        int in = 0, left = 0;
        for ( const se::ast::Instance& i : s.instances ) if ( inside( node, i.group, g ) ) ++( taken( i.name ) ? in : left );
        whole[g] = in && !left;
    }
    auto goes = [&]( size_t g ) { return g != NO_GROUP && whole[g]; };
    std::vector<Piece> pieces;
    for ( const se::ast::Instance& i : s.instances ) if ( taken( i.name ) && !goes( i.group ) ) pieces.push_back( piece( t, instance_start( t, i ), instance_end( t, i ), i.group ) );
    for ( size_t g = 0; g < s.groups.size(); ++g ) if ( whole[g] && !goes( s.groups[g].parent ) ) pieces.push_back( piece( t, group_start( s.groups[g] ), group_end( t, s.groups[g] ), s.groups[g].parent ) );
    std::sort( pieces.begin(), pieces.end(), []( const Piece& x, const Piece& y ) { return x.from < y.from; } );
    return pieces;
}
static bool begins_with( const std::vector<string>& path, const std::vector<string>& with ) { return path.size() >= with.size() && std::equal( with.begin(), with.end(), path.begin() ); }
static size_t group_with( const se::ast::NodeDef& node, const std::vector<string>& path )
{
    for ( size_t g = 0; g < node.structure.groups.size(); ++g ) if ( group_path( node, g ) == path ) return g;
    return NO_GROUP;
}
// Statements where a new block of the group at `path` would go. Each is whole lines, not indented.
static string put_in( const string& t, const string& name, const std::vector<string>& all, const std::vector<string>& path )
{
    Parsed p = parse( t, name );
    const size_t g = p.node && !path.empty() ? group_with( *p.node, path ) : NO_GROUP;
    if ( !p.node || ( !path.empty() && g == NO_GROUP ) ) return "";
    const string mark = "node zz_goes_here: X;", nl = newline_of( t );
    string s = add_instance( t, *p.node, mark, g );
    const size_t at = s.find( mark ), end = at + mark.size(), start = line_start( s, at );
    const string in = indent_at( s, at );
    string body;
    for ( const string& x : all ) body += indented( x, "", in );
    if ( blank( s, start, at ) && blank( s, end, line_end( s, end ) ) ) return s.replace( start, line_end( s, end ) - start, body );
    return s.replace( at, mark.size(), nl + body + in );        // among others on a line
}
// A blank line above and below the group that begins at `at`, unless a brace is there.
static string set_apart( string t, const se::ast::Group& g )
{
    const string nl = newline_of( t );
    const size_t below = line_end( t, group_end( t, g ) ), above = line_start( t, group_start( g ) );
    if ( below < t.size() && !blank( t, below, line_end( t, below ) ) && t[past_spaces( t, below )] != '}' ) t.insert( below, nl );
    if ( !above ) return t;
    size_t last = above;
    const size_t start = line_start( t, above - 1 );
    while ( last > start && isspace( (unsigned char)t[last - 1] ) ) --last;
    if ( last > start && t[last - 1] != '{' ) t.insert( above, nl );
    return t;
}
// What follows `old` with a number at its end: sum, sum2, sum3. With `gap` it is `Front 2`, for a
// title that has no number yet.
static string next_name( const string& old, const std::vector<string>& taken, const char *gap = "" )
{
    size_t digits = old.size();
    while ( digits > 1 && isdigit( (unsigned char)old[digits - 1] ) && old.size() - digits < 6 ) --digits;
    int k = digits < old.size() ? atoi( old.c_str() + digits ) + 1 : 2;
    const string base = digits < old.size() ? old.substr( 0, digits ) : old + gap;
    string call;
    do call = base + std::to_string( k++ ); while ( std::find( taken.begin(), taken.end(), call ) != taken.end() );
    return call;
}
typedef std::map<string, string> Calls;         // by block: what its copy is called
static bool name_copies( Arena *a, const se::ast::NodeDef& node, const Array<Str>& blocks, const Array<Str>& avoid, Calls *calls, Array<Str> *made )
{
    std::vector<string> taken = names_of( node );
    for ( int i = 0; i < avoid.count; ++i ) taken.push_back( text_of( avoid[i] ) );
    for ( int i = 0; i < blocks.count; ++i )
    {
        const string old = text_of( blocks[i] );
        if ( !instance( node, old ) ) return false;
        const string call = next_name( old, taken );
        taken.push_back( call );
        ( *calls )[old] = call;
        push( a, made, str_copy( a, call.data(), (int)call.size() ) );
    }
    return true;
}
// The wire between the copies of the two ends of this one, or false when one of them has no copy.
static bool copy_link( const Calls& calls, const se::ast::Endpoint& from, const se::ast::Endpoint& to, string *src, string *dst )
{
    const auto f = calls.find( head( from ) ), t = calls.find( head( to ) );
    if ( f == calls.end() || t == calls.end() ) return false;
    *src = f->second + from.str().substr( f->first.size() );
    *dst = t->second + to.str().substr( t->first.size() );
    return true;
}
static bool add_wire( Arena *a, string *t, Str name, const string& src, const string& dst )
{
    Str more;
    if ( !edit_wires( a, str_copy( a, t->data(), (int)t->size() ), name, {}, -1, str_copy( a, src.data(), (int)src.size() ), str_copy( a, dst.data(), (int)dst.size() ), &more ) ) return false;
    *t = text_of( more );
    return true;
}
}  // namespace edit

// These blocks in a group of their own, titled `label`, inside the innermost group that has them
// all. A group with every block of it among them goes in whole.
static bool edit_group( Arena *a, Str text, Str name, const Array<Str>& blocks, Str label, Str *out )
{
    using namespace edit;
    string t = text_of( text );
    const string n = text_of( name ), title = text_of( label );
    Parsed p = parse( t, n );
    if ( !p.node || !blocks.count || !is_title( title ) ) return false;
    const se::ast::Structure& s = p.node->structure;
    std::vector<string> picked;
    for ( int i = 0; i < blocks.count; ++i ) { picked.push_back( text_of( blocks[i] ) ); if ( !instance( *p.node, picked.back() ) ) return false; }
    const std::vector<Piece> pieces = pieces_of( t, *p.node, picked, true );

    size_t home = pieces[0].parent;
    for ( const Piece& x : pieces ) while ( home != NO_GROUP && !inside( *p.node, x.parent, home ) ) home = s.groups[home].parent;

    Homes want = homes( *p.node );
    const std::vector<string> around = group_path( *p.node, home );
    for ( const Piece& x : pieces )
        for ( const se::ast::Instance& i : s.instances )
        {
            if ( i.loc.offset < x.from || i.loc.offset >= x.to ) continue;
            std::vector<string>& path = want[i.name];
            path.erase( path.begin(), path.begin() + group_path( *p.node, x.parent ).size() );
            path.insert( path.begin(), title );
            path.insert( path.begin(), around.begin(), around.end() );
        }

    // Where the first of them was, when that is not itself in a group further in, or else below that.
    const Piece *first = nullptr;
    for ( const Piece& x : pieces ) if ( x.parent == home && !first ) first = &x;
    const string nl = newline_of( t );
    size_t at;
    if ( first ) at = first->lines ? first->begin : first->from;
    else
    {
        size_t g = pieces[0].parent;
        while ( s.groups[g].parent != home ) g = s.groups[g].parent;
        at = group_end( t, s.groups[g] );
        const Piece beside = piece( t, group_start( s.groups[g] ), at, home );
        if ( beside.lines ) at = beside.end;
    }
    const bool own = at == line_start( t, at );              // its line begins there
    const string in = own && first ? indent_at( t, first->from ) : indent_inside( t, p.node->sec_structure.loc.offset, at );
    const string step = !in.empty() && in[0] == '\t' ? "\t" : "    ";
    string body;
    for ( size_t k = 0; k < pieces.size(); ++k )
    {
        const Piece& x = pieces[k];
        if ( k && x.begin > pieces[k - 1].end && blank( t, pieces[k - 1].end, x.begin ) && t.find( '\n', pieces[k - 1].end ) < x.begin ) body += nl;
        if ( x.lines ) body += indented( t.substr( x.begin, x.end - x.begin ), indent_at( t, x.from ), in + step );
        else           body += in + step + indented( t.substr( x.from, x.to - x.from ), indent_at( t, x.from ), in + step );
        if ( body.empty() || body.back() != '\n' ) body += nl;
    }
    string put = in + "group " + quoted( title ) + " {" + nl + body + in + "}" + nl;
    if ( !own ) put = nl + put + in;

    // From the back, so that what is still to be done stays where it is.
    bool there = false;
    auto insert = [&]() { t.insert( at, put ); there = true; };
    for ( size_t k = pieces.size(); k-- > 0; )
    {
        if ( !there && pieces[k].from < at ) insert();
        const size_t by = there && pieces[k].from >= at ? put.size() : 0;
        t = drop_range( t, ( pieces[k].lines ? pieces[k].begin : pieces[k].from ) + by, pieces[k].to + by );
        if ( &pieces[k] == first ) insert();
    }
    if ( !there ) insert();
    Parsed q = parse( t, n );
    if ( !q.node ) return false;
    std::vector<string> path = around;
    path.push_back( title );
    if ( const size_t g = group_with( *q.node, path ); g != NO_GROUP ) t = set_apart( t, q.node->structure.groups[g] );
    return regrouped( t, n, *p.node, s.groups.size() + 1, want ) && keep( a, t, out );
}

// The group with that number gone, and what was in it where the group was. A comment about it stays,
// apart from the first block, which it would seem to be about.
static bool edit_ungroup( Arena *a, Str text, Str name, int group, Str *out )
{
    using namespace edit;
    string t = text_of( text );
    const string n = text_of( name ), nl = newline_of( t );
    Parsed p = parse( t, n );
    if ( !p.node || group < 0 || group >= (int)p.node->structure.groups.size() ) return false;
    const se::ast::Group& g = p.node->structure.groups[group];
    Homes want = homes( *p.node );
    const size_t depth = group_path( *p.node, g.parent ).size();
    for ( const se::ast::Instance& i : p.node->structure.instances ) if ( inside( *p.node, i.group, group ) ) want[i.name].erase( want[i.name].begin() + depth );

    const size_t start = group_start( g ), open = group_open( t, g ), end = group_end( t, g ), close = end - 1;
    const string outer = indent_at( t, start );
    size_t from = line_start( t, start ), first = line_end( t, open ), last = line_start( t, close ), to = line_end( t, end );
    const size_t beside = past_spaces( t, open + 1 ), after = past_spaces( t, end );
    const bool noted = !t.compare( beside, 2, "//" );
    const bool on_lines = blank( t, from, start ) && ( noted || blank( t, open + 1, first ) ) && first <= last && blank( t, last, close ) && ( after >= t.size() || t[after] == '\n' || !t.compare( after, 2, "//" ) );
    if ( on_lines )
    {
        string body = t.substr( first, last - first ), note;
        size_t line = 0;
        while ( line < body.size() && blank( body, line, line_end( body, line ) ) ) line = line_end( body, line );
        body.erase( 0, line );
        while ( !body.empty() )
        {
            const size_t bottom = line_start( body, body.size() - 1 );
            if ( !blank( body, bottom, body.size() ) ) break;
            body.erase( bottom );
        }
        body = indented( body, indent_at( body, 0 ), outer );
        if ( after < t.size() && !t.compare( after, 2, "//" ) ) to = past_comment( t, after, to );
        if ( noted ) note = outer + t.substr( beside, first - beside );
        string above = t.substr( with_comment( t, start ), from - with_comment( t, start ) );
        from = with_comment( t, start );
        note = above + note;
        // `///` is for what comes right below it, and nothing does now.
        for ( size_t at = 0; at < note.size(); at = line_end( note, at ) ) if ( !note.compare( past_spaces( note, at ), 3, "///" ) ) note.erase( past_spaces( note, at ), 1 );
        if ( !note.empty() && !body.empty() ) note += nl;
        if ( body.empty() && note.empty() ) t = drop_range( t, start, end );
        else t.replace( from, to - from, note + body );
    }
    else
    {
        size_t a0 = open + 1, a1 = close;
        while ( a0 < a1 && isspace( (unsigned char)t[a0] ) ) ++a0;
        while ( a1 > a0 && isspace( (unsigned char)t[a1 - 1] ) ) --a1;
        const string body = t.substr( a0, a1 - a0 );
        if ( body.empty() ) t = drop_range( t, start, end );
        else t.replace( start, end - start, body );
    }
    return regrouped( t, n, *p.node, p.node->structure.groups.size() - 1, want ) && keep( a, t, out );
}

// These blocks in the group with that number, or in none for -1. Of more than one, a group with
// every block of it among them goes in whole. A group that is left with no blocks goes away.
static bool edit_regroup( Arena *a, Str text, Str name, const Array<Str>& blocks, int group, Str *out )
{
    using namespace edit;
    string t = text_of( text );
    const string n = text_of( name ), nl = newline_of( t );
    Parsed p = parse( t, n );
    if ( !p.node || !blocks.count || group >= (int)p.node->structure.groups.size() ) return false;
    const se::ast::Structure& s = p.node->structure;
    const size_t home = group < 0 ? NO_GROUP : (size_t)group;
    const std::vector<string> around = group_path( *p.node, home );
    std::vector<string> picked;
    for ( int i = 0; i < blocks.count; ++i ) { picked.push_back( text_of( blocks[i] ) ); if ( !instance( *p.node, picked.back() ) ) return false; }

    Homes want = homes( *p.node );
    std::vector<string> bodies;
    std::vector<std::vector<string>> moved_groups;          // where they are afterwards
    std::vector<Piece> pieces;
    for ( const Piece& x : pieces_of( t, *p.node, picked, picked.size() > 1 ) )
    {
        if ( x.parent == home ) continue;                   // there already
        if ( home != NO_GROUP && s.groups[home].loc.offset >= x.from && s.groups[home].loc.offset < x.to ) return false;       // into itself
        const size_t depth = group_path( *p.node, x.parent ).size();
        for ( const se::ast::Instance& i : s.instances )
        {
            if ( i.loc.offset < x.from || i.loc.offset >= x.to ) continue;
            std::vector<string>& path = want[i.name];
            path.erase( path.begin(), path.begin() + depth );
            path.insert( path.begin(), around.begin(), around.end() );
        }
        for ( const se::ast::Group& g : s.groups )
            if ( g.loc.offset >= x.from && g.loc.offset < x.to && g.parent == x.parent ) { moved_groups.push_back( around ); moved_groups.back().push_back( g.label ); }
        string body = x.lines ? t.substr( x.begin, x.end - x.begin ) : t.substr( x.from, x.to - x.from );
        if ( body.empty() || body.back() != '\n' ) body += nl;
        bodies.push_back( indented( body, indent_at( t, x.from ), "" ) );
        pieces.push_back( x );
    }
    if ( pieces.empty() ) return keep( a, t, out );
    // Those that had blocks and will have none, the inner ones first.
    std::vector<std::vector<string>> emptied;
    for ( size_t g = s.groups.size(); g-- > 0; )
    {
        bool went = false, had = false, has = false;
        for ( const Piece& x : pieces ) went |= s.groups[g].loc.offset >= x.from && s.groups[g].loc.offset < x.to;
        const std::vector<string> path = group_path( *p.node, g );
        for ( const se::ast::Instance& i : s.instances ) { had |= inside( *p.node, i.group, g ); has |= begins_with( want[i.name], path ); }
        if ( !went && had && !has ) emptied.push_back( path );
    }
    for ( size_t k = pieces.size(); k-- > 0; ) t = drop_range( t, pieces[k].lines ? pieces[k].begin : pieces[k].from, pieces[k].to, true );
    t = put_in( t, n, bodies, around );
    for ( const std::vector<string>& path : moved_groups )
    {
        Parsed q = parse( t, n );
        const size_t g = q.node ? group_with( *q.node, path ) : NO_GROUP;
        if ( g == NO_GROUP ) return false;
        t = set_apart( t, q.node->structure.groups[g] );
    }
    size_t groups = s.groups.size();
    for ( const std::vector<string>& path : emptied )
    {
        Parsed q = parse( t, n );
        const size_t g = q.node ? group_with( *q.node, path ) : NO_GROUP;
        Str less;
        if ( g == NO_GROUP || !edit_ungroup( a, str_copy( a, t.data(), (int)t.size() ), name, (int)g, &less ) ) continue;
        t = text_of( less );
        --groups;
    }
    return regrouped( t, n, *p.node, groups, want ) && keep( a, t, out );
}

// Each of these blocks once more, in the group with that number or none: the same type, units and
// settings under a name of its own. Wires between them are there again, others are not. `made` gets
// the names, in the order of `blocks`.
static bool edit_copy( Arena *a, Str text, Str name, const Array<Str>& blocks, int group, const Array<Str>& avoid, Array<Str> *made, Str *out )
{
    using namespace edit;
    string t = text_of( text );
    const string n = text_of( name );
    Parsed p = parse( t, n );
    if ( !p.node || !blocks.count || group >= (int)p.node->structure.groups.size() ) return false;
    const std::vector<string> around = group_path( *p.node, group < 0 ? NO_GROUP : (size_t)group );
    std::vector<string> bodies;
    Calls calls;
    if ( !name_copies( a, *p.node, blocks, avoid, &calls, made ) ) return false;
    Homes want = homes( *p.node );
    for ( int i = 0; i < blocks.count; ++i )
    {
        const string old = text_of( blocks[i] ), call = calls[old];
        const se::ast::Instance *inst = instance( *p.node, old );
        want[call] = around;
        const size_t from = instance_start( t, *inst );
        string body = t.substr( from, instance_end( t, *inst ) - from );
        body.replace( inst->loc.offset - from, old.size(), call );
        bodies.push_back( indented( body, indent_at( t, from ), "" ) + newline_of( t ) );
    }
    t = put_in( t, n, bodies, around );
    std::vector<string> links = links_of( *p.node );
    for ( const se::ast::Wire& w : p.node->structure.wires )
        for ( const se::ast::Endpoint& e : w.dests )
        {
            string src, dst;
            if ( !copy_link( calls, w.source, e, &src, &dst ) ) continue;
            if ( !add_wire( a, &t, name, src, dst ) ) return false;
            links.push_back( src + " --> " + dst );
        }
    Parsed q = parse( t, n );
    return q.node && q.node->structure.instances.size() == p.node->structure.instances.size() + blocks.count && homes( *q.node ) == want
        && sorted( links_of( *q.node ) ) == sorted( links ) && q.node->structure.groups.size() == p.node->structure.groups.size() && keep( a, t, out );
}

// The group with that number once more, in the one with the number `into` or none: with what is
// written in it, the comments and the groups too. `blocks` are all of its blocks, and `made` gets
// the names of their copies. Its title is the same unless one beside it has that; `made_title` is
// what it became. Wires between its blocks are there again, others are not.
static bool edit_copy_group( Arena *a, Str text, Str name, int group, const Array<Str>& blocks, int into, const Array<Str>& avoid, Array<Str> *made, Str *made_title, Str *out )
{
    using namespace edit;
    string t = text_of( text );
    const string n = text_of( name ), nl = newline_of( t );
    Parsed p = parse( t, n );
    if ( !p.node || group < 0 || group >= (int)p.node->structure.groups.size() || into >= (int)p.node->structure.groups.size() ) return false;
    const se::ast::Structure& s = p.node->structure;
    const size_t self = group, home = into < 0 ? NO_GROUP : (size_t)into;
    if ( home != NO_GROUP && inside( *p.node, home, self ) ) return false;
    Calls calls;
    if ( !name_copies( a, *p.node, blocks, avoid, &calls, made ) ) return false;

    std::vector<string> beside;
    for ( const se::ast::Group& g : s.groups ) if ( g.parent == home ) beside.push_back( g.label );
    string title = s.groups[self].label;
    if ( std::find( beside.begin(), beside.end(), title ) != beside.end() ) title = next_name( title, beside, " " );
    const std::vector<string> around = group_path( *p.node, home );
    std::vector<string> path = around;
    path.push_back( title );
    const size_t depth = group_path( *p.node, s.groups[self].parent ).size();
    Homes want = homes( *p.node );
    for ( const se::ast::Instance& i : s.instances )
    {
        if ( !inside( *p.node, i.group, self ) ) continue;
        if ( !calls.count( i.name ) ) return false;
        std::vector<string> at = group_path( *p.node, i.group );
        at.erase( at.begin(), at.begin() + depth + 1 );
        at.insert( at.begin(), path.begin(), path.end() );
        want[calls[i.name]] = at;
    }
    if ( want.size() != s.instances.size() + blocks.count ) return false;

    // Its text, with the new names in it.
    const Piece whole = piece( t, group_start( s.groups[self] ), group_end( t, s.groups[self] ), s.groups[self].parent );
    auto within = [&]( size_t at ) { return at >= whole.from && at < whole.to; };
    std::map<size_t, std::pair<size_t, string>> say;        // where, how much, and with what
    size_t label = s.groups[self].loc.offset;
    while ( label < t.size() && t[label] != '"' ) { const size_t past = past_inert( t, label ); label = past != label ? past : label + 1; }
    if ( title != s.groups[self].label ) say[label] = { past_inert( t, label ) - label, edit::quoted( title ) };
    for ( const se::ast::Instance& i : s.instances ) if ( within( i.loc.offset ) ) say[i.loc.offset] = { i.name.size(), calls[i.name] };
    auto rename = [&]( const se::ast::Endpoint& e ) { if ( const auto c = calls.find( head( e ) ); c != calls.end() ) say[e.loc.offset] = { c->first.size(), c->second }; };
    std::vector<string> links = links_of( *p.node );
    std::vector<std::pair<string, string>> elsewhere;       // wires between its blocks that are not written in it
    for ( const se::ast::Wire& w : s.wires )
    {
        const bool in = within( w.loc.offset );
        if ( in ) rename( w.source );
        for ( const se::ast::Endpoint& e : w.dests )
        {
            if ( in ) rename( e );
            string src, dst;
            if ( !copy_link( calls, w.source, e, &src, &dst ) ) continue;
            links.push_back( src + " --> " + dst );
            if ( !in ) elsewhere.push_back( { src, dst } );
        }
    }
    string body = t.substr( whole.from, whole.to - whole.from );
    for ( auto x = say.rbegin(); x != say.rend(); ++x ) body.replace( x->first - whole.from, x->second.first, x->second.second );
    const string in = indent_at( t, whole.from );
    // Right below the original when it stays beside it.
    if ( home == whole.parent && whole.lines )
    {
        const bool ends = whole.end && t[whole.end - 1] == '\n';
        t.insert( whole.end, ( ends ? "" : nl ) + in + body + nl );
    }
    else t = put_in( t, n, { indented( body, in, "" ) + nl }, around );

    // Wires written in it that have an end outside, from the last, so that the numbers hold.
    Parsed q = parse( t, n );
    size_t g = q.node ? group_with( *q.node, path ) : NO_GROUP;
    if ( g == NO_GROUP ) return false;
    const size_t from = group_start( q.node->structure.groups[g] ), to = group_end( t, q.node->structure.groups[g] );
    std::vector<int> cut;
    int link = 0;
    auto is_copy = [&]( const se::ast::Endpoint& e ) { for ( const auto& c : calls ) if ( c.second == head( e ) ) return true; return false; };
    for ( const se::ast::Wire& w : q.node->structure.wires )
        for ( const se::ast::Endpoint& e : w.dests )
        {
            if ( w.loc.offset >= from && w.loc.offset < to && !( is_copy( w.source ) && is_copy( e ) ) ) cut.push_back( link );
            ++link;
        }
    for ( size_t k = cut.size(); k-- > 0; )
    {
        t = cut_link( t, *q.node, cut[k], true );
        q = parse( t, n );
        if ( !q.node ) return false;
    }
    if ( g = group_with( *q.node, path ); g == NO_GROUP ) return false;
    t = set_apart( t, q.node->structure.groups[g] );
    for ( const auto& w : elsewhere ) if ( !add_wire( a, &t, name, w.first, w.second ) ) return false;

    size_t inner = 0;
    for ( size_t k = 0; k < s.groups.size(); ++k ) inner += inside( *p.node, k, self );
    q = parse( t, n );
    *made_title = str_copy( a, title.data(), (int)title.size() );
    return q.node && q.node->structure.instances.size() == s.instances.size() + blocks.count && homes( *q.node ) == want && q.node->layout.entries.size() == p.node->layout.entries.size()
        && sorted( links_of( *q.node ) ) == sorted( links ) && q.node->structure.groups.size() == s.groups.size() + inner && keep( a, t, out );
}

// Another title for the group with that number.
static bool edit_group_title( Arena *a, Str text, Str name, int group, Str label, Str *out )
{
    using namespace edit;
    string t = text_of( text );
    const string n = text_of( name ), title = text_of( label );
    Parsed p = parse( t, n );
    if ( !p.node || group < 0 || group >= (int)p.node->structure.groups.size() || !is_title( title ) ) return false;
    const se::ast::Group& g = p.node->structure.groups[group];
    Homes want = homes( *p.node );
    const size_t depth = group_path( *p.node, g.parent ).size();
    for ( const se::ast::Instance& i : p.node->structure.instances ) if ( inside( *p.node, i.group, group ) ) want[i.name][depth] = title;
    size_t at = g.loc.offset;
    while ( at < t.size() && t[at] != '"' ) { size_t past = past_inert( t, at ); at = past != at ? past : at + 1; }
    t.replace( at, past_inert( t, at ) - at, quoted( title ) );
    Parsed q = parse( t, n );
    return q.node && q.node->structure.groups[group].label == title && regrouped( t, n, *p.node, p.node->structure.groups.size(), want ) && keep( a, t, out );
}

// What a block's units are: `m/s^2, -`. Refused when it does not read, or is not as many as `count`.
static bool edit_units( Arena *a, Str text, Str name, Str block, Str units, int count, Str *out )
{
    using namespace edit;
    string t = text_of( text ), n = text_of( name ), say = text_of( units );
    Parsed p = parse( t, n );
    const se::ast::Instance *inst = p.node ? instance( *p.node, text_of( block ) ) : nullptr;
    if ( !inst || say.find_first_of( ";{}\"\n" ) != string::npos || say.find( "//" ) != string::npos || say.find( "/*" ) != string::npos ) return false;
    if ( !inst->unit_args.empty() )
    {
        size_t open = inst->unit_args_loc.offset, i = open + 1;
        for ( int depth = 1; i < t.size(); )
        {
            size_t past = past_inert( t, i );
            if ( past != i ) { i = past; continue; }
            depth += t[i] == '(' ? 1 : t[i] == ')' ? -1 : 0;
            if ( !depth ) break;
            ++i;
        }
        t.replace( open, i + 1 - open, "(" + say + ")" );
    }
    else
    {
        // After the path, which ends before a space, a brace, a comment or the semicolon.
        size_t at = inst->definition.loc.offset;
        while ( at < t.size() && ( isalnum( (unsigned char)t[at] ) || t[at] == '_' || t[at] == '.' ) ) ++at;
        t.insert( at, " (" + say + ")" );
    }
    std::ostringstream sink;
    se::Diagnostics diag( sink, false );
    se::Source src( n + ".se", t );
    std::unique_ptr<se::ast::ModelFile> file = se::Parser( src, diag ).parse_model_file();
    if ( diag.error_count() ) return false;
    for ( const se::ast::NodeDef& q : file->nodes )
    {
        if ( q.name != n ) continue;
        const se::ast::Instance *made = instance( q, text_of( block ) );
        if ( !made || (int)made->unit_args.size() != count || links_of( q ) != links_of( *p.node ) || names_of( q ) != names_of( *p.node ) ) return false;
        std::vector<string> params;
        for ( const se::ast::UnitParamDecl& u : q.unit_params ) params.push_back( u.name );
        for ( const se::ast::UnitPtr& u : made->unit_args ) { se::Unit value; if ( !se::UnitEval( src, diag, params ).eval( u.get(), value ) || value.nonradian_angle ) return false; }
        return !diag.error_count() && keep( a, t, out );
    }
    return false;
}

// What a block's setting is given: `param.k`, `2.5`. Nothing leaves it to its default.
static bool edit_give( Arena *a, Str text, Str name, Str block, Str setting, Str value, Str *out )
{
    using namespace edit;
    string t = text_of( text ), n = text_of( name ), call = text_of( setting ), say = text_of( value );
    auto given = []( const se::ast::NodeDef& node )
    {
        std::vector<string> all;
        for ( const se::ast::Instance& i : node.structure.instances ) for ( const se::ast::Binding& b : i.bindings ) all.push_back( i.name + "." + b.name + " = " + se::expr_to_string( b.value.get() ) );
        std::sort( all.begin(), all.end() );
        return all;
    };
    Parsed p = parse( t, n );
    const se::ast::Instance *inst = p.node ? instance( *p.node, text_of( block ) ) : nullptr;
    if ( !inst || !is_name( call ) || !one_line( say ) ) return false;
    std::vector<string> want = given( *p.node );
    const string mine = inst->name + "." + call + " = ";
    const se::ast::Binding *had = nullptr;
    for ( const se::ast::Binding& b : inst->bindings ) if ( b.name == call ) had = &b;
    if ( !had && say.empty() ) return false;
    if ( had ) want.erase( std::find( want.begin(), want.end(), mine + se::expr_to_string( had->value.get() ) ) );
    const size_t stop = instance_end( t, *inst ) - 1, open = find_mark( t, inst->definition.loc.offset, '{' );
    const bool braces = open < stop;
    const size_t close = braces ? close_of( t, open ) : stop;
    if ( had && !say.empty() )
    {
        size_t from = find_mark( t, had->loc.offset, '=' ) + 1;
        const size_t to = find_mark( t, from, ';' );
        while ( from < to && isspace( (unsigned char)t[from] ) ) ++from;
        t.replace( from, to - from, say );
    }
    else if ( had )
    {
        const size_t size = t.size();
        t = drop_statement( t, had->loc.offset );
        const size_t end = close - ( size - t.size() );
        size_t from = open;
        while ( from > 0 && isspace( (unsigned char)t[from - 1] ) ) --from;
        if ( blank( t, open + 1, end ) ) t.erase( from, end + 1 - from );        // a comment in there keeps the braces
    }
    else if ( !braces )
    {
        size_t at = stop;
        while ( at > 0 && isspace( (unsigned char)t[at - 1] ) ) --at;
        t.insert( at, " { " + call + " = " + say + "; }" );
    }
    else if ( t.find( '\n', open ) < close && blank( t, line_start( t, close ), close ) )      // a line for each
    {
        string pad = " ";
        if ( !inst->bindings.empty() )              // its `=` below the one above
        {
            const se::ast::Binding& last = inst->bindings.back();
            const size_t mark = find_mark( t, last.loc.offset, '=' ) - last.loc.offset;
            if ( mark > call.size() ) pad.assign( mark - call.size(), ' ' );
        }
        const string in = inst->bindings.empty() ? indent_at( t, close ) + "    " : indent_at( t, inst->bindings.back().loc.offset );
        t.insert( line_start( t, close ), in + call + pad + "= " + say + ";" + newline_of( t ) );
    }
    else
    {
        size_t at = close;
        while ( at > open + 1 && isspace( (unsigned char)t[at - 1] ) ) --at;
        t.replace( at, close - at, " " + call + " = " + say + "; " );
    }
    Parsed q = parse( t, n );
    if ( !q.node || links_of( *q.node ) != links_of( *p.node ) || names_of( *q.node ) != names_of( *p.node ) || q.node->layout.entries.size() != p.node->layout.entries.size() ) return false;
    std::vector<string> have = given( *q.node );
    if ( !say.empty() )
    {
        const se::ast::Instance *now = instance( *q.node, text_of( block ) );
        for ( const se::ast::Binding& b : now->bindings ) if ( b.name == call ) want.push_back( mine + se::expr_to_string( b.value.get() ) );
        std::sort( want.begin(), want.end() );
    }
    return have == want && keep( a, t, out );
}

// The node itself under another name and in another package, for a file that gets its name.
static bool edit_title( Arena *a, Str text, Str from, Str to, Str package, Str *out )
{
    using namespace edit;
    string t = text_of( text ), old = text_of( from ), name = text_of( to );
    Parsed p = parse( t, old );
    if ( !p.node || !p.file->has_package || !is_name( name ) ) return false;
    const string was = p.file->package.str();
    const size_t at = p.node->loc.offset, pack = p.file->package.loc.offset;
    if ( t.compare( at, old.size(), old ) || t.compare( pack, was.size(), was ) ) return false;
    t.replace( at, old.size(), name );                  // the lower one first
    t.replace( pack, was.size(), text_of( package ) );
    Parsed q = parse( t, name );
    if ( !q.node || q.file->package.str() != text_of( package ) || links_of( *q.node ) != links_of( *p.node ) || names_of( *q.node ) != names_of( *p.node ) ) return false;
    return keep( a, t, out );
}

// The package of a new file: its folder, counted from where the package paths of the files beside
// it begin, or else from the folder of `se.roots` that it is in, or else from `root`, the project it
// was made in, or else from where those of the files further up do. With none of them, the folder alone. Empty when a folder on the way has a name
// that no package can have.
static Str package_for( Arena *a, const char *path, const char *root )
{
    using namespace edit;
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = fs::weakly_canonical( fs::u8path( path ).parent_path(), ec );
    auto below = [&]( const fs::path& top )             // "" when `dir` is not inside it
    {
        string out;
        for ( const fs::path& part : dir.lexically_relative( top ) )
        {
            const string s = part.u8string();
            if ( s == "." || s == ".." ) return string();
            out += ( out.empty() ? "" : "." ) + s;
        }
        return out;
    };
    string package;
    fs::path at = dir;
    for ( int up = 0; package.empty() && up < 12 && at.has_relative_path(); ++up, at = at.parent_path() )
    {
        if ( up == 1 )
        {
            for ( const string& r : roots_near( dir.generic_u8string() ).dirs )
                if ( const string in = below( fs::weakly_canonical( fs::u8path( r ), ec ) ); !in.empty() && ( package.empty() || in.size() < package.size() ) ) package = in;
            if ( !package.empty() ) break;
        }
        if ( up == 1 && root && *root && !( package = below( fs::weakly_canonical( fs::u8path( root ), ec ) ) ).empty() ) break;
        for ( fs::directory_iterator it( at, fs::directory_options::skip_permission_denied, ec ), end; !ec && it != end && package.empty(); it.increment( ec ) )
        {
            if ( it->path().extension() != ".se" ) continue;
            se::Source src;
            string error;
            if ( !se::Source::load( it->path().generic_u8string(), src, error ) ) continue;
            std::ostringstream sink;
            se::Diagnostics diag( sink, false );
            const std::unique_ptr<se::ast::ModelFile> file = se::Parser( src, diag ).parse_model_file();
            if ( !file->has_package ) continue;
            fs::path top = at;
            bool fits = true;                           // one that is not where its package says tells nothing
            for ( size_t i = file->package.segs.size(); i-- > 0 && fits; top = top.parent_path() ) fits = top.filename().u8string() == file->package.segs[i];
            if ( fits ) package = below( top );
        }
    }
    if ( package.empty() ) package = dir.filename().u8string();
    for ( size_t from = 0; from <= package.size(); )
    {
        const size_t dot = min_of( package.find( '.', from ), package.size() );
        if ( !is_name( package.substr( from, dot - from ) ) ) return {};
        from = dot + 1;
    }
    return str_copy( a, package.data(), (int)package.size() );
}

// ─── Inputs, outputs and settings ────────────────────────────────────────────

namespace edit
{
// One of the node's own, wherever it is kept.
// `at`: where it begins, which for a state is at its kind, and `name_at` its name.
struct Member { string name; const se::ast::TypeRef *type; const se::ast::Expr *value; size_t at, name_at; string kind; };
static std::vector<Member> members( const se::ast::NodeDef& node, ItemKind kind )
{
    std::vector<Member> out;
    if ( kind == ITEM_SETTING ) for ( const se::ast::SettingDecl& s : node.settings ) out.push_back( { s.name, &s.type, s.default_value.get(), s.loc.offset, s.loc.offset, "" } );
    else if ( kind == ITEM_STATE ) for ( const se::ast::StateDecl& s : node.states ) out.push_back( { s.name, &s.type, s.initial.get(), s.kind_loc.offset, s.loc.offset, se::ast::state_kind_name( s.kind ) } );
    else for ( const se::ast::FieldDecl& f : kind == ITEM_INPUT ? node.inputs : node.outputs ) out.push_back( { f.name, &f.type, nullptr, f.loc.offset, f.loc.offset, "" } );
    return out;
}
static const se::ast::SectionMark& section( const se::ast::NodeDef& node, ItemKind kind ) { return kind == ITEM_SETTING ? node.sec_settings : kind == ITEM_INPUT ? node.sec_inputs : kind == ITEM_STATE ? node.sec_states : node.sec_outputs; }
// "u, g = 9.8": what there is, to see that an edit touched nothing else.
static std::vector<string> say_members( const se::ast::NodeDef& node, ItemKind kind )
{
    std::vector<string> out;
    for ( const Member& m : members( node, kind ) ) out.push_back( m.kind + " " + m.name + ( m.value ? " = " + se::expr_to_string( m.value ) : "" ) );
    return out;
}
static bool same_but( const se::ast::NodeDef& a, const se::ast::NodeDef& b, ItemKind kind )
{
    for ( ItemKind k : { ITEM_SETTING, ITEM_INPUT, ITEM_OUTPUT, ITEM_STATE } ) if ( k != kind && say_members( a, k ) != say_members( b, k ) ) return false;
    return names_of( a ) == names_of( b );
}
static bool is_unit( const string& s )
{
    if ( s.empty() || !one_line( s ) ) return false;
    std::ostringstream sink;
    se::Diagnostics diag( sink, false );
    se::Source src( "A.se", "package a; node A { inputs { a: double(" + s + "); } }" );
    std::unique_ptr<se::ast::ModelFile> file = se::Parser( src, diag ).parse_model_file();
    se::Unit value;
    return !diag.error_count() && file->nodes.size() == 1 && file->nodes[0].inputs.size() == 1 && file->nodes[0].inputs[0].type.unit
        && se::UnitEval( src, diag, {} ).eval( file->nodes[0].inputs[0].type.unit.get(), value ) && !diag.error_count();
}
// A type as it is typed or as a port has it, for the text: `m/s` is a number with that unit, and
// the package goes by the name it has in this file. `t` gets a `use` where it takes one.
static string type_here( string *t, const se::ast::ModelFile& file, string type, const Array<Str>& packages )
{
    if ( is_unit( type ) ) return "double(" + type + ")";
    if ( type == "int" || type == "double" || type == "float" ) return type + "(-)";
    size_t end = 0;
    while ( end < type.size() && ( isalnum( (unsigned char)type[end] ) || type[end] == '_' || type[end] == '.' ) ) ++end;
    const string path = type.substr( 0, end ), rest = type.substr( end );
    const size_t dot = path.rfind( '.' );
    if ( dot == string::npos ) return type;
    const string package = path.substr( 0, dot ), name = path.substr( dot + 1 ), first = path.substr( 0, path.find( '.' ) );
    for ( int i = 0; i < packages.count; ++i ) if ( text_of( packages[i] ) == package ) return name_here( t, file, package, name ) + rest;
    for ( const se::ast::UseDecl& u : file.uses ) if ( !u.path.segs.empty() && u.path.segs.back() == first ) return type;
    // `math.Vec3` with no `use` for it yet: the package that ends in that.
    for ( int i = 0; i < packages.count; ++i )
    {
        const string p = text_of( packages[i] );
        if ( p.size() > package.size() && !p.compare( p.size() - package.size() - 1, string::npos, "." + package ) ) return name_here( t, file, p, name ) + rest;
    }
    return type;
}

// How what is directly in the node is indented.
static string inside_of( const string& t, const se::ast::NodeDef& node )
{
    if ( node.sec_structure.present ) return indent_at( t, node.sec_structure.loc.offset );
    if ( !node.methods.empty() )      return indent_at( t, node.methods[0].loc.offset );
    return indent_at( t, node.loc.offset ) + "    ";
}
// A line more in one of the sections, which it makes if there is none.
static string add_member( string t, const se::ast::NodeDef& node, ItemKind kind, const string& name, const string& say )
{
    const string nl = newline_of( t );
    const std::vector<Member> have = members( node, kind );
    if ( !have.empty() )
    {
        const Member& last = have.back();
        size_t end = min_of( find_mark( t, last.at, ';' ) + 1, t.size() ), rest = end, stop = line_end( t, end );
        while ( rest < stop && isspace( (unsigned char)t[rest] ) ) ++rest;
        if ( rest < stop && t.compare( rest, 2, "//" ) ) return t.insert( end, " " + name + ": " + say );
        if ( rest < stop ) stop = past_comment( t, rest, stop );
        // Its type under the one above.
        const size_t column = last.type->loc.offset - last.at;
        const string gap( column > name.size() + 1 && column < name.size() + 24 ? column - name.size() - 1 : 1, ' ' );
        size_t open = find_mark( t, section( node, kind ).loc.offset, '{' );
        const bool beside = line_start( t, open ) == line_start( t, last.at );      // `inputs { u: double(m);` and more below
        const string in = beside ? indent_at( t, open ) + "    " : indent_at( t, last.at );
        const bool ended = stop && t[stop - 1] == '\n';
        return t.insert( stop, ( ended ? "" : nl ) + in + name + ":" + gap + say + ( ended ? nl : "" ) );
    }
    const string line = name + ": " + say;
    if ( section( node, kind ).present )
    {
        size_t open = find_mark( t, section( node, kind ).loc.offset, '{' ), close = close_of( t, open );
        const string outer = indent_at( t, open ), in = outer + ( !outer.empty() && outer[0] == '\t' ? "\t" : "    " );
        if ( blank( t, open + 1, close ) ) return t.replace( open + 1, close - open - 1, nl + in + line + nl + outer );
        size_t next = line_end( t, open );
        return next > close || !blank( t, open + 1, next ) ? t.insert( open + 1, " " + line ) : t.insert( next, in + line + nl );
    }
    // Settings, inputs, outputs, states: below whichever of those before it there is, or first in the node.
    const char *word = kind == ITEM_SETTING ? "settings" : kind == ITEM_INPUT ? "inputs" : kind == ITEM_STATE ? "states" : "outputs";
    const se::ast::SectionMark *before = nullptr;
    if ( node.sec_units.present ) before = &node.sec_units;
    for ( ItemKind k : { ITEM_SETTING, ITEM_INPUT, ITEM_OUTPUT, ITEM_STATE } )
    {
        if ( k == kind ) break;
        if ( section( node, k ).present ) before = &section( node, k );
    }
    size_t at = find_mark( t, before ? before->loc.offset : node.loc.offset, '{' );
    if ( before ) at = close_of( t, at );
    ++at;
    size_t stop = line_end( t, at ), rest = at;
    while ( rest < stop && isspace( (unsigned char)t[rest] ) ) ++rest;
    if ( rest < stop && t.compare( rest, 2, "//" ) ) return t.insert( at, string( " " ) + word + " { " + line + " }" );
    const string in = before ? indent_at( t, before->loc.offset ) : inside_of( t, node );
    const string deep = in + ( !in.empty() && in[0] == '\t' ? "\t" : "    " );
    const string block = in + word + " {" + nl + deep + line + nl + in + "}" + nl;
    const bool last = blank( t, stop, node.close.offset ), space = blank( t, stop, line_end( t, stop ) );       // nothing but the end of the node follows
    if ( before ) return t.insert( stop, ( space || last ? nl : "" ) + block );
    return t.insert( stop, block + ( space || last ? "" : nl ) );
}

// In the tests of the node its ports are `in.u` and `out.y`.
static std::vector<size_t> uses_in_tests( const string& t, const se::ast::NodeDef& node, ItemKind kind, const string& name )
{
    if ( !node.sec_tests.present || kind == ITEM_SETTING ) return {};
    const size_t from = node.sec_tests.loc.offset;
    return uses_of( t, from, close_of( t, find_mark( t, from, '{' ) ), kind == ITEM_INPUT ? "in" : "out", name );
}
// Everywhere the text of a leaf goes by it: in the code of its methods, its tests, and in what others start at.
static std::vector<size_t> uses_in_leaf( const string& t, const se::ast::NodeDef& node, ItemKind kind, const string& name )
{
    std::vector<size_t> out;
    auto look = [&]( const char *word ) { for ( size_t i : uses_of( t, node.loc.offset, node.close.offset, word, name ) ) out.push_back( i ); };
    if ( kind == ITEM_SETTING ) look( "param" );
    if ( kind == ITEM_INPUT )   look( "in" );
    if ( kind == ITEM_OUTPUT )  look( "out" );
    if ( kind == ITEM_STATE )   for ( const char *word : { "state", "der", "next" } ) look( word );
    return out;
}
// Whether this end of a wire is that member. A bare `self` is the only port there is.
static bool is_member( const se::ast::Endpoint& e, bool source, ItemKind kind, const string& name, bool only )
{
    if ( e.is_literal ) return false;
    if ( kind == ITEM_SETTING ) return source && !e.is_self && e.segs.size() > 1 && e.segs[0] == "param" && e.segs[1] == name;
    return e.is_self && source == ( kind == ITEM_INPUT ) && ( e.segs.empty() ? only : e.segs[0] == name );
}

// ─── The methods of a leaf ───────────────────────────────────────────────────
// The language wants a method for whatever a leaf has: `output()` for its outputs, `derivative()` for its
// continuous states, `next()` for the others. They are put in with nothing between the braces, and
// what goes there is written in the author's editor. Until it is, the composer looks after the list of
// inputs as well. From then on it only takes out what is no longer there.

static bool is_leaf( const se::ast::NodeDef& node ) { return !node.sec_structure.present; }
static bool is_empty( const se::ast::Method& m ) { return m.body.text.find_first_not_of( " \t\r\n" ) == string::npos; }
static string listed( const std::vector<string>& names )
{
    string out;
    for ( const string& s : names ) out += ( out.empty() ? "" : ", " ) + s;
    return out;
}
static size_t method_end( const string& t, const se::ast::Method& m ) { return min_of( close_of( t, m.body.open.offset ) + 1, t.size() ); }
static string add_method( string t, const se::ast::NodeDef& node, const string& head )
{
    const string nl = newline_of( t ), in = inside_of( t, node ), say = in + head + " {" + nl + in + "}" + nl;
    if ( !node.methods.empty() )
    {
        const size_t end = method_end( t, node.methods.back() ), stop = line_end( t, end );
        if ( stop <= node.close.offset && t[stop - 1] == '\n' ) return t.insert( stop, nl + say + ( blank( t, stop, line_end( t, stop ) ) || blank( t, stop, node.close.offset ) ? "" : nl ) );
        return t.insert( end, nl + nl + say );
    }
    const size_t at = node.sec_tests.present ? node.sec_tests.loc.offset : node.close.offset, start = line_start( t, at );
    if ( !blank( t, start, at ) ) return t.insert( at, nl + nl + say );
    const bool top = blank( t, find_mark( t, node.loc.offset, '{' ) + 1, start ) || blank( t, start ? line_start( t, start - 1 ) : 0, start );
    return t.insert( start, ( top ? "" : nl ) + say + ( node.sec_tests.present ? nl : "" ) );
}
// The next thing to do about them, or nothing. `lists`: the inputs or the states are not what they were.
static string mend_methods( const string& t, const se::ast::NodeDef& node, bool lists )
{
    typedef se::ast::Method::Which Which;
    std::vector<string> ins, left;
    bool flows = false, jumps = false, der = false, next = false, plain = false, groups = false;
    for ( const se::ast::FieldDecl& f : node.inputs )  ins.push_back( f.name );
    for ( const se::ast::FieldDecl& f : node.outputs ) left.push_back( f.name );
    for ( const se::ast::StateDecl& s : node.states ) ( s.kind == se::ast::StateKind::Continuous ? flows : jumps ) = true;
    auto has = []( const std::vector<string>& v, const string& s ) { return std::find( v.begin(), v.end(), s ) != v.end(); };
    // With states an output most often comes from them alone, which is also what keeps a loop from being algebraic.
    const std::vector<string> direct = node.states.empty() ? ins : std::vector<string>{};
    for ( const se::ast::Method& m : node.methods )
    {
        const bool out = m.which == Which::Output;
        der |= m.which == Which::Derivative;
        next |= m.which == Which::Next;
        auto drop = [&]() { return drop_range( t, m.loc.offset, method_end( t, m ), true ); };
        if ( is_empty( m ) && ( ( out && node.outputs.empty() ) || ( m.which == Which::Derivative && !flows ) || ( m.which == Which::Next && lists && !jumps ) ) ) return drop();
        const size_t open = find_mark( t, m.loc.offset, '(' ), end = find_mark( t, open, ')' );
        std::vector<string> keep;
        for ( const string& p : m.params ) if ( has( ins, p ) ) keep.push_back( p );
        if ( keep.size() == m.params.size() && lists && is_empty( m ) && m.writes.empty() && !m.is_default && m.which != Which::Init && m.which != Which::Final ) keep = out ? direct : ins;
        if ( keep != m.params ) return t.substr( 0, open + 1 ) + listed( keep ) + t.substr( end );
        if ( !out ) continue;
        plain |= m.writes.empty();
        groups |= !m.writes.empty();
        std::vector<string> writes;
        for ( const string& w : m.writes )
        {
            const auto at = std::find( left.begin(), left.end(), w );
            if ( at != left.end() ) { writes.push_back( w ); left.erase( at ); }
        }
        if ( writes.size() == m.writes.size() ) continue;
        if ( writes.empty() ) return is_empty( m ) ? drop() : t;
        const size_t from = m.write_locs[0].offset, to = m.write_locs.back().offset + m.writes.back().size();
        return t.substr( 0, from ) + listed( writes ) + t.substr( to );
    }
    if ( flows && !der )  return add_method( t, node, "derivative(" + listed( ins ) + ")" );
    if ( jumps && !next ) return add_method( t, node, "next(" + listed( ins ) + ")" );
    if ( !left.empty() && !plain ) return add_method( t, node, "output" + ( groups ? " " + listed( left ) + " " : string() ) + "(" + listed( direct ) + ")" );
    return t;
}
static bool with_methods( string *t, const string& name, bool lists )
{
    for ( int round = 0; round < 64; ++round )
    {
        Parsed p = parse( *t, name );
        if ( !p.node ) return false;
        if ( !is_leaf( *p.node ) ) return true;
        const string now = mend_methods( *t, *p.node, lists );
        if ( now == *t ) return true;
        *t = now;
    }
    return false;
}
static string method_text( const se::ast::Method& m ) { return string( m.name() ) + ( m.writes.empty() ? "" : " " + listed( m.writes ) ) + "()"; }
// The first place in the code of a leaf that goes by it, "derivative()", or "".
static string used_in( const string& text, const string& name, ItemKind kind, const string& what )
{
    const Parsed p = parse( text, name );
    if ( !p.node || !is_leaf( *p.node ) ) return "";
    for ( size_t at : uses_in_leaf( text, *p.node, kind, what ) )
    {
        for ( const se::ast::Method& m : p.node->methods ) if ( at > m.body.open.offset && at < method_end( text, m ) ) return method_text( m );
        if ( p.node->sec_tests.present && at > p.node->sec_tests.loc.offset ) return "its tests";
        return "its declarations";
    }
    return "";
}
}  // namespace edit

// An input, output or setting more, the last of its kind. `type` is a type, or only a unit for a
// number, and `value` a setting's default or nothing. With `far`, an end of a wire as the text has
// it, there is a wire between the two as well, and those in `gone` make way for it. A leaf can have
// states too, of the kind `state`, and gets the methods it then needs.
static bool edit_member_add( Arena *a, Str text, Str node, ItemKind kind, Str name, Str type, Str value, const Array<Str>& packages, Str far_end, Array<int> gone, Str *out, Str state = {} )
{
    using namespace edit;
    string t = text_of( text ), n = text_of( node ), call = text_of( name ), say = text_of( type ), val = text_of( value );
    Parsed p = parse( t, n );
    if ( !p.node || ( kind == ITEM_STATE ) != ( state.n > 0 ) || ( is_leaf( *p.node ) ? far_end.n > 0 : kind == ITEM_STATE ) || !is_name( call ) || say.empty() || !one_line( say ) || say.find_first_of( "{}=\"" ) != string::npos || !one_line( val ) ) return false;
    for ( const Member& m : members( *p.node, kind ) ) if ( m.name == call ) return false;
    // A bare `self` in a wire no longer says which one is meant.
    std::vector<size_t> bare;
    std::vector<string> want;
    const std::vector<Member> had = members( *p.node, kind );
    for ( const se::ast::Wire& w : p.node->structure.wires )
        for ( const se::ast::Endpoint& e : w.dests )
        {
            auto whole = [&]( const se::ast::Endpoint& x, bool source )
            {
                if ( kind == ITEM_SETTING || had.size() != 1 || !x.segs.empty() || !is_member( x, source, kind, had[0].name, true ) ) return x.str();
                bare.push_back( x.loc.offset + 4 );
                return "self." + had[0].name;
            };
            string from = whole( w.source, true );
            want.push_back( from + " --> " + whole( e, false ) );
        }
    std::sort( bare.begin(), bare.end() );
    bare.erase( std::unique( bare.begin(), bare.end() ), bare.end() );
    string probe = t;
    say = type_here( &probe, *p.file, say, packages );
    for ( size_t i = bare.size(); i-- > 0; ) t.insert( bare[i], "." + had[0].name );
    t = add_member( t, *p.node, kind, state.n ? text_of( state ) + " " + call : call, say + ( val.empty() ? "" : " = " + val ) + ";" );
    type_here( &t, *p.file, text_of( type ), packages );                // the `use`, which is above all that
    if ( is_leaf( *p.node ) && !with_methods( &t, n, kind == ITEM_INPUT || kind == ITEM_STATE ) ) return false;
    Parsed q = parse( t, n );
    if ( !q.node || !same_but( *p.node, *q.node, kind ) || links_of( *q.node ) != want ) return false;
    const std::vector<Member> now = members( *q.node, kind );
    if ( now.size() != had.size() + 1 || now.back().name != call || ( now.back().value != nullptr ) != !val.empty() ) return false;
    if ( !far_end.n ) return keep( a, t, out );
    const string self = ( kind == ITEM_SETTING ? "param." : "self." ) + call, other = text_of( far_end );
    return edit_wires( a, { t.data(), (int)t.size() }, node, gone, -1, str( kind == ITEM_OUTPUT ? other.c_str() : self.c_str() ), str( kind == ITEM_OUTPUT ? self.c_str() : other.c_str() ), out );
}

// The same one under another name, everywhere in the node.
static bool edit_member_rename( Arena *a, Str text, Str node, ItemKind kind, Str from, Str to, Str *out )
{
    using namespace edit;
    string t = text_of( text ), n = text_of( node ), old = text_of( from ), call = text_of( to );
    Parsed p = parse( t, n );
    if ( !p.node || !is_name( call ) ) return false;
    std::vector<size_t> at;
    std::vector<string> want;
    for ( const Member& m : members( *p.node, kind ) ) { if ( m.name == call ) return false; if ( m.name == old ) at.push_back( m.name_at ); }
    if ( at.size() != 1 ) return false;
    auto swap_in = [&]( const se::ast::Endpoint& e, bool source )
    {
        string s = e.str();
        if ( e.segs.empty() || !is_member( e, source, kind, old, false ) ) return s;
        const size_t skip = kind == ITEM_SETTING ? 6 : 5;               // "param.", "self."
        if ( kind != ITEM_SETTING ) at.push_back( e.loc.offset + skip );
        return s.substr( 0, skip ) + call + s.substr( skip + old.size() );
    };
    for ( const se::ast::Wire& w : p.node->structure.wires )
        for ( const se::ast::Endpoint& e : w.dests ) { string s = swap_in( w.source, true ); want.push_back( s + " --> " + swap_in( e, false ) ); }
    if ( kind == ITEM_SETTING ) for ( size_t i : uses_of( t, p.node->loc.offset, p.node->close.offset, "param", old ) ) at.push_back( i );
    for ( size_t i : uses_in_tests( t, *p.node, kind, old ) ) at.push_back( i );
    if ( is_leaf( *p.node ) )
    {
        for ( size_t i : uses_in_leaf( t, *p.node, kind, old ) ) at.push_back( i );
        for ( const se::ast::Method& m : p.node->methods )
        {
            for ( size_t i = 0; kind == ITEM_INPUT && i < m.params.size(); ++i )  if ( m.params[i] == old ) at.push_back( m.param_locs[i].offset );
            for ( size_t i = 0; kind == ITEM_OUTPUT && i < m.writes.size(); ++i ) if ( m.writes[i] == old ) at.push_back( m.write_locs[i].offset );
        }
    }
    std::sort( at.begin(), at.end() );
    at.erase( std::unique( at.begin(), at.end() ), at.end() );
    for ( size_t i = at.size(); i-- > 0; )
    {
        if ( t.compare( at[i], old.size(), old ) ) return false;
        t.replace( at[i], old.size(), call );
    }
    Parsed q = parse( t, n );
    if ( !q.node || links_of( *q.node ) != want || names_of( *q.node ) != names_of( *p.node ) ) return false;
    const std::vector<Member> was = members( *p.node, kind ), now = members( *q.node, kind );
    if ( was.size() != now.size() ) return false;
    for ( size_t i = 0; i < now.size(); ++i ) if ( now[i].name != ( was[i].name == old ? call : was[i].name ) ) return false;
    return keep( a, t, out );
}

// Without it and its wires. Refused when something else still goes by it: a setting that a block
// or another setting takes its value from, or a test.
static bool edit_member_remove( Arena *a, Str text, Str node, ItemKind kind, Str name, Str *out )
{
    using namespace edit;
    string t = text_of( text ), n = text_of( node ), gone = text_of( name );
    Parsed p = parse( t, n );
    if ( !p.node ) return false;
    const std::vector<Member> had = members( *p.node, kind );
    std::vector<string> want;
    std::vector<int> cut;
    int link = 0;
    for ( const se::ast::Wire& w : p.node->structure.wires )
        for ( const se::ast::Endpoint& e : w.dests )
        {
            if ( is_member( w.source, true, kind, gone, had.size() == 1 ) || is_member( e, false, kind, gone, had.size() == 1 ) ) cut.push_back( link );
            else want.push_back( w.source.str() + " --> " + e.str() );
            ++link;
        }
    const std::vector<string> blocks = names_of( *p.node );
    for ( size_t i = cut.size(); i-- > 0; )
    {
        t = cut_link( t, *p.node, cut[i] );
        p = parse( t, n );
        if ( !p.node ) return false;
    }
    if ( kind == ITEM_SETTING && !uses_of( t, p.node->loc.offset, p.node->close.offset, "param", gone ).empty() ) return false;
    if ( !uses_in_tests( t, *p.node, kind, gone ).empty() || ( is_leaf( *p.node ) && !uses_in_leaf( t, *p.node, kind, gone ).empty() ) ) return false;
    size_t at = string::npos;
    for ( const Member& m : members( *p.node, kind ) ) if ( m.name == gone ) at = m.at;
    if ( at == string::npos ) return false;
    t = drop_statement( t, at );
    p = parse( t, n );
    if ( !p.node ) return false;
    if ( had.size() == 1 )                              // nothing left in the section
    {
        const size_t from = section( *p.node, kind ).loc.offset, open = find_mark( t, from, '{' ), close = close_of( t, open );
        if ( blank( t, open + 1, close ) ) t = drop_range( t, from, close + 1, is_leaf( *p.node ) );
    }
    if ( is_leaf( *p.node ) && !with_methods( &t, n, kind == ITEM_INPUT || kind == ITEM_STATE ) ) return false;
    Parsed q = parse( t, n );
    return q.node && names_of( *q.node ) == blocks && links_of( *q.node ) == want && members( *q.node, kind ).size() + 1 == had.size() && keep( a, t, out );
}

// Another type for it, and for a setting another default. An empty `value` leaves it to whoever
// uses the node; what is null stays as it is.
static bool edit_member_set( Arena *a, Str text, Str node, ItemKind kind, Str name, const Str *type, const Str *value, const Array<Str>& packages, Str *out )
{
    using namespace edit;
    string t = text_of( text ), n = text_of( node ), call = text_of( name );
    Parsed p = parse( t, n );
    if ( !p.node ) return false;
    const std::vector<Member> had = members( *p.node, kind );
    const Member *it = nullptr;
    for ( const Member& m : had ) if ( m.name == call ) it = &m;
    if ( !it || ( value && kind != ITEM_SETTING && kind != ITEM_STATE ) ) return false;
    const size_t from = it->type->loc.offset, semi = find_mark( t, from, ';' ), eq = it->value ? min_of( find_mark( t, from, '=' ), semi ) : semi;
    auto back = [&]( size_t i ) { while ( i > from && isspace( (unsigned char)t[i - 1] ) ) --i; return i; };
    if ( value )
    {
        const string say = text_of( *value );
        if ( !one_line( say ) ) return false;
        if ( !it->value ) { if ( !say.empty() ) t.insert( back( semi ), " = " + say ); }
        else if ( say.empty() ) t.erase( back( eq ), semi - back( eq ) );
        else
        {
            size_t first = eq + 1;
            while ( first < semi && isspace( (unsigned char)t[first] ) ) ++first;
            t.replace( first, back( semi ) - first, say );
        }
    }
    if ( type )
    {
        const string say = text_of( *type );
        if ( say.empty() || !one_line( say ) || say.find_first_of( "{}=\"" ) != string::npos ) return false;
        string probe = t;
        const string here = type_here( &probe, *p.file, say, packages );
        t.replace( from, back( eq ) - from, here );
        type_here( &t, *p.file, say, packages );
    }
    Parsed q = parse( t, n );
    if ( !q.node || !same_but( *p.node, *q.node, kind ) || links_of( *q.node ) != links_of( *p.node ) ) return false;
    const std::vector<Member> now = members( *q.node, kind );
    if ( now.size() != had.size() ) return false;
    for ( size_t i = 0; i < now.size(); ++i )
    {
        if ( now[i].name != had[i].name ) return false;
        if ( now[i].name == call && value ) { if ( ( now[i].value != nullptr ) != ( value->n > 0 ) ) return false; }
        else if ( ( now[i].value ? se::expr_to_string( now[i].value ) : "" ) != ( had[i].value ? se::expr_to_string( had[i].value ) : "" ) ) return false;
    }
    return keep( a, t, out );
}

// A state of another kind, with the methods the leaf then needs.
static bool edit_state_kind( Arena *a, Str text, Str node, Str name, Str kind, Str *out )
{
    using namespace edit;
    string t = text_of( text ), n = text_of( node ), call = text_of( name );
    Parsed p = parse( t, n );
    if ( !p.node || !is_leaf( *p.node ) ) return false;
    for ( const Member& m : members( *p.node, ITEM_STATE ) )
    {
        if ( m.name != call ) continue;
        if ( t.compare( m.at, m.kind.size(), m.kind ) ) return false;
        // Types lined up in a column stay so: the room after the colon takes up the difference.
        const string to = text_of( kind );
        auto type_at = [&]( const Member& s ) { size_t i = t.find( ':', s.name_at ); while ( i != string::npos && ++i < t.size() && t[i] == ' ' ) {} return i; };
        const size_t type = type_at( m );
        bool lined = false;
        if ( type != string::npos ) for ( const Member& s : members( *p.node, ITEM_STATE ) )
            if ( const size_t other = type_at( s ); s.name != call && other != string::npos ) lined |= other - line_start( t, other ) == type - line_start( t, type );
        if ( lined && to.size() < m.kind.size() ) t.insert( type, m.kind.size() - to.size(), ' ' );
        if ( lined && to.size() > m.kind.size() )
            for ( size_t more = to.size() - m.kind.size(), i = type; more && t[i - 1] == ' ' && t[i - 2] == ' '; --more ) t.erase( --i, 1 );
        t.replace( m.at, m.kind.size(), to );
        if ( !with_methods( &t, n, true ) ) return false;
        Parsed q = parse( t, n );
        if ( !q.node || !same_but( *p.node, *q.node, ITEM_STATE ) ) return false;
        const std::vector<Member> now = members( *q.node, ITEM_STATE );
        for ( const Member& x : now ) if ( x.name == call && x.kind == text_of( kind ) && now.size() == p.node->states.size() ) return keep( a, t, out );
        return false;
    }
    return false;
}
