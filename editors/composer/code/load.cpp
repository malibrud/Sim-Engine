#pragma once
// The one file that touches the compiler. It runs sec's lexer, parser and resolver on a
// `.se` file and copies what the editor needs into a Doc. Nothing from namespace `se`, and
// no std container, gets past here. Runs on the loader thread.
#include "graph.h"
#include "prose.cpp"
#include "os.h"
#include "roots.cpp"
#include "scan.cpp"

#include <algorithm>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

// sec's own code is in engine.cpp, which is compiled beside this.
#include "../../../src/diag.hpp"
#include "../../../src/dump.hpp"
#include "../../../src/elaborate.hpp"
#include "../../../src/emit.hpp"
#include "../../../src/lexer.hpp"
#include "../../../src/parser.hpp"
#include "../../../src/resolve.hpp"
#include "../../../src/schedule.hpp"
#include "../../../src/units.hpp"

namespace load
{
namespace fs = std::filesystem;
using std::string;

static Str keep( Doc *d, const string& s ) { return str_copy( &d->arena, s.data(), (int)s.size() ); }

static string last_segment( const string& fq )
{
    size_t dot = fq.rfind( '.' );
    return dot == string::npos ? fq : fq.substr( dot + 1 );
}

// The `///` lines that belong to a declaration beginning on `line`: the run directly above
// it, then any trailing one on the line itself. The same rule as sec --doc (3.2).
static string doc_at( const std::vector<se::DocLine>& lines, u32 line )
{
    size_t end = 0;
    while ( end < lines.size() && lines[end].line < line ) ++end;
    size_t begin = end;
    while ( begin > 0 && !lines[begin - 1].trailing && lines[begin - 1].line + ( end - begin ) + 1 == line ) --begin;
    string out;
    for ( size_t k = begin; k < end; ++k ) out += ( out.empty() ? "" : "\n" ) + lines[k].text;
    for ( size_t k = end; k < lines.size() && lines[k].line == line; ++k )
        if ( lines[k].trailing ) out += ( out.empty() ? "" : "\n" ) + lines[k].text;
    return out;
}

// What the `//` comments say about a node when it has no `///`: the block directly above it,
// or the one that opens the file.
static string plain_comment( const se::Source& src, u32 line )
{
    auto text = [&]( u32 n, string *out )
    {
        std::string_view v = src.line( n );
        if ( n == 1 && v.substr( 0, 3 ) == "\xEF\xBB\xBF" ) v.remove_prefix( 3 );
        while ( !v.empty() && ( v[0] == ' ' || v[0] == '\t' ) ) v.remove_prefix( 1 );
        if ( v.substr( 0, 2 ) != "//" ) return false;
        while ( !v.empty() && v[0] == '/' ) v.remove_prefix( 1 );
        if ( !v.empty() && v[0] == ' ' ) v.remove_prefix( 1 );
        *out = string( v );
        return true;
    };
    string one, all;
    u32 from = line;
    while ( from > 1 && text( from - 1, &one ) ) --from;
    if ( from == line ) from = 1;
    for ( u32 n = from; n <= src.line_count() && text( n, &one ); ++n ) all += one + "\n";
    return all;
}

// The first sentence, on one line. A full stop inside a name (`se.math`) or before a small
// letter ("i.e. this") does not end it.
static string first_sentence( const string& doc )
{
    string out;
    for ( size_t i = 0; i < doc.size(); ++i )
    {
        char c = doc[i];
        if ( c == '\r' || c == '`' ) continue;
        if ( c == '\n' && ( i + 1 == doc.size() || doc[i + 1] == '\n' ) ) { if ( out.empty() ) continue; break; }
        if ( c == '\n' || c == ' ' ) { if ( !out.empty() && out.back() != ' ' ) out += ' '; continue; }
        out += c;
        if ( c != '.' ) continue;
        size_t k = i + 1;
        while ( k < doc.size() && ( doc[k] == ' ' || doc[k] == '\n' || doc[k] == '\r' ) ) ++k;
        if ( k == doc.size() || ( k > i + 1 && !( doc[k] >= 'a' && doc[k] <= 'z' ) ) ) break;
    }
    // Still long: the part before a dash or a comma usually stands by itself.
    const size_t MOST = 110, LEAST = 15;
    if ( out.size() > MOST )
    {
        size_t cut = string::npos;
        for ( const char *dash : { " -- ", " \xE2\x80\x94 " } )
            if ( size_t at = out.find( dash, LEAST ); at < MOST && ( cut == string::npos || at < cut ) ) cut = at;
        for ( const char *stop : { "; ", ": ", ", " } )
            if ( cut == string::npos )
                if ( size_t at = out.rfind( stop, MOST ); at != string::npos && at >= LEAST ) cut = at;
        if ( cut != string::npos ) out.resize( cut );
        else out = out.substr( 0, out.rfind( ' ', MOST ) ) + "...";
    }
    while ( !out.empty() && ( out.back() == ' ' || out.back() == ':' ) ) out.pop_back();
    return out;
}

// What the source says about one port, setting or state: its `///`, or else the ordinary
// comment after it, or right above it.
static string member_comment( const se::FileInfo& file, u32 line )
{
    string doc = doc_at( file.ast->doc_lines, line );
    if ( !doc.empty() ) return doc;
    const se::Source& src = *file.src;
    auto comment_at = []( std::string_view v )
    {
        bool quoted = false;
        for ( size_t i = 0; i + 1 < v.size(); ++i )
        {
            if ( v[i] == '"' ) quoted = !quoted;
            if ( !quoted && v[i] == '/' && v[i + 1] == '/' ) return i;
        }
        return string::npos;
    };
    auto body = []( std::string_view v, size_t at )
    {
        v.remove_prefix( at + 2 );
        while ( !v.empty() && ( v.back() == '\r' || v.back() == ' ' ) ) v.remove_suffix( 1 );
        return string( v );
    };
    auto starts = []( std::string_view v ) { size_t k = 0; while ( k < v.size() && ( v[k] == ' ' || v[k] == '\t' ) ) ++k; return k; };
    std::string_view v = src.line( line );
    size_t at = comment_at( v );
    size_t ends = std::count( v.begin(), v.begin() + ( at == string::npos ? v.size() : at ), ';' );
    if ( ends > 1 ) return "";                          // several on the line: whose is it?
    string out;
    if ( at != string::npos )
    {
        out = body( v, at );
        // Further lines belong to it when they are lined up under it.
        for ( u32 n = line + 1; n <= src.line_count(); ++n )
        {
            std::string_view w = src.line( n );
            if ( comment_at( w ) != at || starts( w ) != at ) break;
            out += "\n" + body( w, at );
        }
        return out;
    }
    u32 from = line;
    while ( from > 1 && starts( src.line( from - 1 ) ) == comment_at( src.line( from - 1 ) ) ) --from;
    // Lines hanging under the comment beside the member before are the rest of that one.
    if ( from < line && from > 1 && comment_at( src.line( from - 1 ) ) != string::npos && comment_at( src.line( from - 1 ) ) == comment_at( src.line( from ) ) ) return "";
    for ( u32 n = from; n < line; ++n ) out += body( src.line( n ), comment_at( src.line( n ) ) ) + "\n";
    // A drawn formula describes the node, not the member that happens to follow it.
    return out.find( "---" ) != string::npos || out.compare( 0, 3, "   " ) == 0 ? "" : out;
}

// A node's documentation, whole: its `///`, or else its `//`.
static string node_comment( const se::NodeInfo& def )
{
    u32 line = def.def->start_line ? def.def->start_line : def.def->loc.line;
    string doc = doc_at( def.file->ast->doc_lines, line );
    return doc.empty() ? plain_comment( *def.file->src, line ) : doc;
}

// What the card has room for: the summary, which is the opening paragraph, and the equations,
// wherever they are. `more` says that something was left out.
static void opening( const string& doc, string *about, string *formula, bool *more )
{
    const int    MOST_LINES = 6;
    const size_t MOST = 300;
    ProseReader r = { { doc.data(), (int)doc.size() } };
    ProseLine l;
    string run;
    int run_lines = 0, lines = 0;
    bool summary = true, introduces = false;
    auto end_run = [&]()
    {
        if ( run.empty() ) return;
        // Indented lines are also used for wiring sketches and samples of source.
        bool equation = run.find( '=' ) != string::npos && run.find_first_of( "{;" ) == string::npos && run.find( "-->" ) == string::npos;
        if ( equation && lines + run_lines <= MOST_LINES )
        {
            if ( run.back() == ',' ) run.pop_back();
            *formula += ( formula->empty() ? "" : "\n" ) + run;
            lines += run_lines;
        }
        else *more = true;
        run.clear();
        run_lines = 0;
    };
    *more = false;
    while ( prose_next( &r, &l ) )
    {
        string text( l.text.p, l.text.n );
        if ( l.kind != PROSE_CODE ) end_run();
        if ( l.kind == PROSE_BLANK ) { if ( !about->empty() ) summary = false; continue; }
        if ( l.kind == PROSE_CODE )
        {
            if ( about->size() && about->back() == ':' && !*more && formula->empty() ) introduces = true;
            summary = false;
            run += ( run.empty() ? "" : "\n" ) + text;
            ++run_lines;
        }
        else if ( summary && l.kind == PROSE_TEXT ) *about += ( about->empty() ? "" : " " ) + text;
        else *more = true;
    }
    end_run();
    about->erase( std::remove( about->begin(), about->end(), '`' ), about->end() );
    if ( about->size() > MOST )
    {
        size_t cut = about->rfind( ". ", MOST );
        if ( cut != string::npos && cut > 40 ) about->resize( cut + 1 );
        else *about = about->substr( 0, about->rfind( ' ', MOST ) ) + "...";
        *more = true;
    }
    if ( ( formula->empty() || !introduces ) && !about->empty() && about->back() == ':' ) about->back() = '.';
}

static bool is_scalar( const se::Type& t ) { return !t.is_record && !t.enm && !t.buffer && !t.text && t.scalar == "double"; }
// `10 (mm)` as it is typed and shown, `10 mm`. Only a number: a formula needs its parentheses.
static string without_parens( const string& s )
{
    const size_t open = s.find( " (" );
    if ( open == string::npos || s.back() != ')' || s.find_first_not_of( "0123456789.+-eE" ) != open ) return s;
    return s.substr( 0, open + 1 ) + s.substr( open + 2, s.size() - open - 3 );
}
static string type_label( const se::Type& declared, const std::vector<se::Unit>& binding )
{
    se::Type t = se::bind_type( declared, binding );
    if ( t.is_record )
    {
        string s = t.record ? last_segment( t.record->fq ) : "?";
        for ( size_t i = 0; i < t.unit_args.size(); ++i ) s += ( i ? ", " : " (" ) + t.unit_args[i].str();
        return t.unit_args.empty() ? s : s + ")";
    }
    if ( t.enm ) return last_segment( t.enm->fq );
    if ( t.buffer || t.text ) return se::bounded_label( t );
    string unit = t.unit.str();
    return t.scalar == "double" ? unit : t.scalar + ( unit == "-" ? "" : " " + unit );
}

// The same in full, as a declaration has it.
static string whole_type( const se::Type& t )
{
    if ( t.is_record )
    {
        string s = t.record ? t.record->fq : "";
        for ( size_t i = 0; i < t.unit_args.size(); ++i ) s += ( i ? ", " : "(" ) + t.unit_args[i].str();
        return t.unit_args.empty() || !t.record ? s : s + ")";
    }
    if ( t.enm ) return t.enm->fq;
    if ( t.buffer || t.text ) return se::bounded_label( t );
    return t.scalar == "bool" ? t.scalar : t.scalar + "(" + t.unit.str() + ")";
}
// What is written for a type that begins there, or the unit alone for a plain number.
static string text_type( const se::Source& src, const se::ast::TypeRef& t )
{
    const auto& all = src.text();
    size_t from = t.loc.offset, end = from;
    for ( int depth = 0; end < all.size() && ( depth || ( all[end] != ';' && all[end] != '=' ) ); ++end ) depth += all[end] == '(' ? 1 : all[end] == ')' ? -1 : 0;
    while ( end > from && isspace( (unsigned char)all[end - 1] ) ) --end;
    string s( all.data() + from, end - from );
    if ( !t.is_scalar || t.scalar != "double" || s.back() != ')' ) return s;
    from = s.find( '(' ) + 1;
    return s.substr( from, s.size() - from - 1 );
}

// A block's units that nothing has settled yet stand in its types as parameters, numbered from
// here so that they are not taken for the open node's own.
static const size_t OPEN = 64;
static bool is_open( const se::Unit& u )
{
    for ( size_t i = OPEN; i < u.param_exp.size(); ++i ) if ( !u.param_exp[i].zero() ) return true;
    return false;
}
static bool is_open( const se::Type& t )
{
    if ( !t.is_record ) return is_open( t.unit );
    for ( const se::Unit& u : t.unit_args ) if ( is_open( u ) ) return true;
    return false;
}
static bool units_fit( const se::Unit& a, const se::Unit& b ) { return is_open( a ) || is_open( b ) || se::compatible( a, b ); }

// Whether a wire between these two ports is one sec would accept. The same comparison as
// Elaborator::port_conversion, without its messages. A unit still open fits any.
static bool types_fit( const se::Type& a, const se::Type& b )
{
    if ( a.text || b.text ) return a.text && b.text;
    if ( a.buffer || b.buffer ) return a.buffer && b.buffer;
    if ( a.is_record != b.is_record ) return false;
    if ( a.is_record )
    {
        if ( a.record != b.record || a.unit_args.size() != b.unit_args.size() ) return false;
        for ( size_t i = 0; i < a.unit_args.size(); ++i )
            if ( !units_fit( a.unit_args[i], b.unit_args[i] ) ) return false;
        return true;
    }
    return a.enm == b.enm && units_fit( a.unit, b.unit );
}

// ─── Units from wires ────────────────────────────────────────────────────────
// `math.Sum` says nothing about its unit, which is given where it is used. When the text leaves
// that out, what is wired to the block says it: a wire in (m) into a port in (U*s) makes U (m/s).

struct Units { std::vector<se::Unit> of; std::vector<bool> known; };
// Settles what it can of `units`, from a port that is `mine` and one that is `theirs`.
static bool settle( Units *units, const se::Unit& mine, const se::Unit& theirs )
{
    size_t which = 0, open = 0;
    for ( size_t i = 0; i < mine.param_exp.size() && i < units->known.size(); ++i )
        if ( !mine.param_exp[i].zero() && !units->known[i] ) { which = i; ++open; }
    if ( open != 1 || is_open( theirs ) ) return false;
    std::vector<se::Unit> rest = units->of;
    rest[which] = se::unit_one();
    se::Rat e = mine.param_exp[which];
    units->of[which] = se::unit_pow( se::unit_div( theirs, se::unit_bind( mine, rest ) ), se::rat( e.d, e.n ) );
    units->known[which] = true;
    return true;
}
static bool settle( Units *units, const se::Type& mine, const se::Type& theirs )
{
    if ( mine.text || mine.buffer || mine.enm || theirs.text || theirs.buffer || theirs.enm || mine.is_record != theirs.is_record ) return false;
    if ( !mine.is_record ) return settle( units, mine.unit, theirs.unit );
    bool any = false;
    for ( size_t i = 0; mine.record == theirs.record && i < mine.unit_args.size() && i < theirs.unit_args.size(); ++i ) any |= settle( units, mine.unit_args[i], theirs.unit_args[i] );
    return any;
}

// The units of every block: what the text gives, or else what its wires settle. What neither
// does is a parameter from OPEN up, under the node's own name for it.
static std::map<string, Units> units_of( const se::NodeInfo& root, se::Diagnostics& diag )
{
    std::map<string, Units> all;
    const se::ast::Structure& st = root.def->structure;
    bool due = false;
    for ( const se::ast::Instance& inst : st.instances )
    {
        Units u;
        for ( const se::ast::UnitPtr& e : inst.unit_args )
        {
            se::Unit value;
            se::UnitEval( *root.file->src, diag, root.unit_params ).eval( e.get(), value );
            u.of.push_back( value );
        }
        auto child = root.children.find( inst.name );
        size_t want = child != root.children.end() && child->second ? child->second->unit_params.size() : 0;
        for ( size_t i = u.of.size(); i < want; ++i )
        {
            // Too few is a mistake for the author to put right, and not one to be guessed at.
            u.of.push_back( inst.unit_args.empty() ? se::unit_param( OPEN + i, child->second->unit_params[i] ) : se::unit_one() );
            due |= inst.unit_args.empty();
        }
        for ( const se::Unit& v : u.of ) u.known.push_back( !is_open( v ) );
        all[inst.name] = u;
    }
    // The type at an end of a wire: the block it is of, or null, and the port as declared there.
    struct At { const se::Type *type = nullptr; Units *block = nullptr; };
    auto at = [&]( const se::ast::Endpoint& e, bool source )
    {
        At out;
        auto pick = []( const std::vector<se::Field>& f, const string& name ) -> const se::Type *
        {
            if ( name.empty() ) return f.size() == 1 ? &f[0].type : nullptr;
            for ( const se::Field& x : f ) if ( x.name == name ) return &x.type;
            return nullptr;
        };
        if ( e.is_literal ) return out;
        if ( e.is_self )
        {
            if ( e.segs.size() < 2 ) out.type = pick( source ? root.inputs : root.outputs, e.segs.empty() ? "" : e.segs[0] );
            return out;
        }
        if ( e.segs.empty() || e.segs.size() > 2 ) return out;
        if ( e.segs[0] == "param" )
        {
            const se::NodeInfo::SettingInfo *s = e.segs.size() == 2 ? root.setting( e.segs[1] ) : nullptr;
            if ( s ) out.type = &s->type;
            return out;
        }
        auto child = root.children.find( e.segs[0] );
        if ( child == root.children.end() || !child->second ) return out;
        out.type = pick( source ? child->second->outputs : child->second->inputs, e.segs.size() == 2 ? e.segs[1] : "" );
        out.block = &all[e.segs[0]];
        return out;
    };
    for ( bool more = due; more; )              // what one wire settles may be what the next one needs
    {
        more = false;
        for ( const se::ast::Wire& w : st.wires )
            for ( const se::ast::Endpoint& to : w.dests )
            {
                At a = at( w.source, true ), b = at( to, false );
                if ( !a.type || !b.type ) continue;
                if ( b.block ) more |= settle( b.block, *b.type, a.block ? se::bind_type( *a.type, a.block->of ) : *a.type );
                if ( a.block ) more |= settle( a.block, *a.type, b.block ? se::bind_type( *b.type, b.block->of ) : *b.type );
            }
        for ( const se::ast::Instance& inst : st.instances )        // and a setting says it as well
        {
            auto child = root.children.find( inst.name );
            if ( child == root.children.end() || !child->second ) continue;
            for ( const se::ast::Binding& b : inst.bindings )
            {
                const string value = se::expr_to_string( b.value.get() );
                const se::NodeInfo::SettingInfo *from = value.compare( 0, 6, "param." ) ? nullptr : root.setting( value.substr( 6 ) ), *to = child->second->setting( b.name );
                if ( from && to ) more |= settle( &all[inst.name], to->type, from->type );
            }
        }
    }
    return all;
}
static string units_text( const Units& u )
{
    string out;
    for ( size_t i = 0; i < u.of.size(); ++i ) out += ( i ? ", " : "" ) + ( u.known[i] ? u.of[i].str() : string( "?" ) );
    return out;
}

static PkgKind pkg_kind( const string& fq )
{
    if ( !fq.compare( 0, 8, "se.math." ) ) return PKG_MATH;
    if ( !fq.compare( 0, 7, "se.sig." ) )  return PKG_SIG;
    if ( !fq.compare( 0, 7, "se.kin." ) )  return PKG_KIN;
    if ( !fq.compare( 0, 7, "se.net." ) )  return PKG_NET;
    return PKG_PROJECT;
}

// The compiler's view of one item, kept only while loading.
struct Side
{
    const se::NodeInfo *def = nullptr;
    std::vector<se::Unit> units;
    se::Type value_type;            // the port's or value's own type
    bool typed = false;
};

struct Loader
{
    Doc *d;
    std::vector<Side> sides;
    std::vector<string> seen_nets;

    void ports( Array<Port> *to, const std::vector<se::Field>& fields, const std::vector<se::Unit>& binding,
                const se::FileInfo& file )
    {
        const std::vector<se::DocLine>& docs = file.ast->doc_lines;
        for ( const se::Field& f : fields )
        {
            Port p = {};
            p.name = keep( d, f.name );
            p.type = keep( d, type_label( f.type, binding ) );
            p.scalar = is_scalar( f.type );
            p.open = is_open( se::bind_type( f.type, binding ) );
            if ( !p.open ) p.whole_type = keep( d, whole_type( se::bind_type( f.type, binding ) ) );
            p.doc  = keep( d, doc_at( docs, f.loc.line ) );
            p.brief = keep( d, first_sentence( member_comment( file, f.loc.line ) ) );
            push( &d->arena, to, p );
        }
    }

    void settings( Array<Setting> *to, const se::NodeInfo& def, const std::vector<se::Unit>& binding,
                   const std::vector<se::ast::Binding> *given, const se::NodeInfo *outer )
    {
        for ( const se::NodeInfo::SettingInfo& s : def.settings )
        {
            Setting out = {};
            out.name = keep( d, s.name );
            out.type = keep( d, type_label( s.type, binding ) );
            out.scalar = is_scalar( s.type );
            out.required = !s.default_value;
            const se::ast::Expr *e = s.default_value;
            if ( given )
                for ( const se::ast::Binding& b : *given )
                    if ( b.name == s.name ) { e = b.value.get(); out.given = true; }
            if ( e ) out.value = keep( d, se::expr_to_string( e ) );
            out.real  = out.value;
            out.brief = keep( d, first_sentence( member_comment( *def.file, s.loc.line ) ) );
            string text = e ? se::expr_to_string( e ) : "";
            const se::NodeInfo::SettingInfo *link = out.given && outer && !text.compare( 0, 6, "param." ) ? outer->setting( text.substr( 6 ) ) : nullptr;
            if ( link )
            {
                out.from = keep( d, link->name );
                out.real = link->default_value ? keep( d, se::expr_to_string( link->default_value ) ) : Str{};
            }
            push( &d->arena, to, out );
        }
    }

    void describe( Item *it, const string& doc )
    {
        string about, formula;
        opening( doc, &about, &formula, &it->more );
        it->doc     = keep( d, doc );
        it->brief   = keep( d, first_sentence( doc ) );
        it->about   = keep( d, about );
        it->formula = keep( d, formula );
    }

    // What an output depends on within one pass: which inputs, by name, and whether any state.
    // A leaf says so in the parameter list of its `output()`, and the generated code holds it to
    // that. Through a composite the paths are followed back from the output.
    struct Reach { std::set<string> inputs; bool state = false; };
    std::map<std::pair<const se::NodeInfo *, string>, Reach> reached;

    const Reach& reach( const se::NodeInfo& def, const string& output )
    {
        auto [at, fresh] = reached.try_emplace( { &def, output } );
        Reach& r = at->second;                          // stays put as the map grows
        if ( !fresh ) return r;                         // or a composite inside itself, an error by now
        if ( !def.composite )
        {
            r.state = !def.states.empty();
            bool written = false;
            for ( const se::NodeInfo::OutputGroup& g : def.out_groups )
                if ( g.method && g.writes_port( output ) ) { r.inputs.insert( g.method->params.begin(), g.method->params.end() ); written = true; }
            // Nothing computes it yet, so nothing can be said for it: take the cautious side.
            if ( !written ) for ( const se::Field& f : def.inputs ) r.inputs.insert( f.name );
            return r;
        }
        auto only = []( const std::vector<se::Field>& f ) { return f.size() == 1 ? f[0].name : string(); };
        std::set<std::pair<string, string>> seen;
        std::vector<std::pair<string, string>> todo = { { "", output } };        // an instance and its input; "" is this node's output
        while ( !todo.empty() )
        {
            auto want = todo.back();
            todo.pop_back();
            if ( !seen.insert( want ).second ) continue;
            for ( const se::ast::Wire& w : def.def->structure.wires )
                for ( const se::ast::Endpoint& to : w.dests )
                {
                    if ( to.is_self != want.first.empty() || ( !to.is_self && ( to.segs.empty() || to.segs[0] != want.first ) ) ) continue;
                    size_t p = to.is_self ? 0 : 1;
                    auto child = to.is_self ? def.children.end() : def.children.find( want.first );
                    string port = to.segs.size() > p ? to.segs[p] : to.is_self ? only( def.outputs ) : child != def.children.end() && child->second ? only( child->second->inputs ) : "";
                    if ( port != want.second ) continue;
                    const se::ast::Endpoint& from = w.source;
                    if ( from.is_self ) { r.inputs.insert( from.segs.empty() ? only( def.inputs ) : from.segs[0] ); continue; }
                    if ( from.is_literal || from.segs.empty() ) continue;
                    auto src = def.children.find( from.segs[0] );
                    if ( src == def.children.end() || !src->second ) continue;    // a setting, or a node that is missing
                    const Reach& part = reach( *src->second, from.segs.size() > 1 ? from.segs[1] : only( src->second->outputs ) );
                    r.state |= part.state;
                    for ( const string& in : part.inputs ) todo.push_back( { from.segs[0], in } );
                }
        }
        return r;
    }
    void dependence( Item *it, const se::NodeInfo& def )
    {
        for ( int i = 0; i < it->out.count; ++i )
        {
            const Reach& r = reach( def, def.outputs[i].name );
            string names;
            for ( const se::Field& f : def.inputs ) if ( r.inputs.count( f.name ) ) names += ( names.empty() ? "" : ", " ) + f.name;
            it->out[i].held   = r.inputs.empty() && r.state;
            it->out[i].direct = keep( d, names );
            it->out[i].partial = !r.inputs.empty() && r.inputs.size() < def.inputs.size();
        }
        it->states_inside = def.composite ? states_in( def, 0 ) : 0;
        if ( it->states_inside ) it->inside_note = keep( d, std::to_string( it->states_inside ) + ( it->states_inside == 1 ? " state inside" : " states inside" ) );
    }
    static int states_in( const se::NodeInfo& def, int depth )
    {
        int n = (int)def.states.size();
        if ( depth < 32 ) for ( const auto& child : def.children ) if ( child.second ) n += states_in( *child.second, depth + 1 );
        return n;
    }

    void states( Item *it, const se::NodeInfo& def, const std::vector<se::Unit>& binding )
    {
        for ( const se::NodeInfo::StateInfo& s : def.states )
        {
            State out = {};
            out.name    = keep( d, s.name + ( s.extent ? "[" + se::expr_to_string( s.extent ) + "]" : "" ) );
            out.type    = keep( d, type_label( s.type, binding ) );
            out.scalar  = is_scalar( s.type );
            out.kind    = str( se::ast::state_kind_name( s.kind ) );
            out.rate    = keep( d, s.der_unit.str() );
            if ( s.initial ) out.initial = keep( d, se::expr_to_string( s.initial ) );
            out.brief   = keep( d, first_sentence( member_comment( *def.file, s.loc.line ) ) );
            push( &d->arena, &it->states, out );
        }
        it->inside = (int)def.def->structure.instances.size();
    }

    // All of an item that comes from its definition, apart from the settings.
    void define( Item *it, const se::NodeInfo& def, const std::vector<se::Unit>& units, const string& doc )
    {
        it->full_type = keep( d, def.fq );
        it->pkg       = pkg_kind( def.fq );
        it->composite = def.composite;
        it->path      = keep( d, def.file->path );
        describe( it, doc );
        ports( &it->in, def.inputs, units, *def.file );
        ports( &it->out, def.outputs, units, *def.file );
        states( it, def, units );
        dependence( it, def );
    }

    int add( Item it, Side side )
    {
        push( &d->arena, &d->items, it );
        sides.push_back( std::move( side ) );
        return d->items.count - 1;
    }

    int item_named( ItemKind kind, const string& name )
    {
        for ( int i = 0; i < d->items.count; ++i )
            if ( d->items[i].kind == kind && str_eq( d->items[i].name, { name.data(), (int)name.size() } ) ) return i;
        return -1;
    }

    int add_setting( const string& name, const se::NodeInfo::SettingInfo *si, const se::FileInfo *file )
    {
        Item it = {};
        Side s;
        it.kind  = ITEM_SETTING;
        it.name  = keep( d, name );
        it.type  = str( "setting" );
        it.group = -1;
        Port p = {};
        p.name = it.name;
        if ( si )
        {
            string note = member_comment( *file, si->loc.line );
            s.value_type = si->type;
            s.typed  = true;
            p.type   = keep( d, type_label( si->type, {} ) );
            p.whole_type = keep( d, whole_type( si->type ) );
            p.scalar = is_scalar( si->type );
            it.line  = (int)si->loc.line;
            it.doc   = keep( d, note );
            it.brief = keep( d, first_sentence( note ) );
        }
        push( &d->arena, &it.out, p );
        return add( it, s );
    }

    // The open node's own inputs or outputs.
    void boundary( const std::vector<se::Field>& fields, ItemKind kind, const se::FileInfo& file )
    {
        for ( const se::Field& f : fields )
        {
            Item it = {};
            it.kind  = kind;
            it.group = -1;
            it.name  = keep( d, f.name );
            it.type  = keep( d, type_label( f.type, {} ) );
            it.scalar = is_scalar( f.type );
            it.doc   = keep( d, member_comment( file, f.loc.line ) );
            it.brief = keep( d, first_sentence( member_comment( file, f.loc.line ) ) );
            it.line  = (int)f.loc.line;
            Port p = {};
            p.name = it.name;
            p.type = it.type;
            p.scalar = it.scalar;
            p.whole_type = keep( d, whole_type( f.type ) );
            push( &d->arena, kind == ITEM_INPUT ? &it.out : &it.in, p );
            Side s;
            s.value_type = f.type;
            s.typed = true;
            add( it, s );
        }
    }
    // Every setting of the open node, whether or not anything uses it.
    void setting_items( const se::NodeInfo& node )
    {
        for ( const se::NodeInfo::SettingInfo& s : node.settings ) add_setting( s.name, &s, node.file );
        for ( const se::NodeInfo::SettingInfo& s : node.settings )
            for ( const Ref& r : refs( s.default_value ) ) use( item_named( ITEM_SETTING, r.name ), item_named( ITEM_SETTING, s.name ) );
    }
    void use( int from, int to )
    {
        for ( int i = 0; i < d->uses.count; ++i ) if ( d->uses[i].from == from && d->uses[i].to == to ) return;
        if ( from >= 0 && to >= 0 ) push( &d->arena, &d->uses, Use{ from, to } );
    }

    // Finds `param.name` anywhere in a value: `-param.rate`, `param.grav.z`, `2 * param.half`.
    struct Ref { string name, field; };
    static std::vector<Ref> refs( const se::ast::Expr *e )
    {
        std::vector<Ref> out;
        string value = e ? se::expr_to_string( e ) : "";
        auto word = []( char c ) { return isalnum( (unsigned char)c ) || c == '_'; };
        for ( size_t at = 0; ( at = value.find( "param.", at ) ) != string::npos; )
        {
            bool starts = !at || ( !word( value[at - 1] ) && value[at - 1] != '.' );
            size_t end = at += 6;
            while ( end < value.size() && word( value[end] ) ) ++end;
            size_t rest = end;
            while ( rest < value.size() && ( word( value[rest] ) || value[rest] == '.' ) ) ++rest;
            Ref r = { value.substr( at, end - at ), value.substr( end, rest - end ) };
            bool seen = !starts;
            for ( const Ref& o : out ) seen |= o.name == r.name;
            if ( !seen ) out.push_back( r );
        }
        return out;
    }

    // A row on the block for each of its settings, in the order the node declares them.
    void slots( Item *it, const se::NodeInfo& def, const std::vector<se::Unit>& binding )
    {
        for ( int i = 0; i < it->settings.count; ++i )
        {
            const Setting& s = it->settings[i];
            const se::Type t = se::bind_type( def.settings[i].type, binding );
            Port p = {};
            p.name = s.name; p.type = s.type; p.scalar = s.scalar; p.brief = s.brief;
            p.given = s.given;
            p.lacks = s.required && !s.given && !it->whole;
            p.open  = is_open( t );
            if ( !p.open ) p.whole_type = keep( d, whole_type( t ) );
            const string value( s.value.p ? s.value.p : "", s.value.n );
            const bool from = value.find( "param." ) != string::npos;
            if ( it->whole ) {}
            else if ( p.lacks )             p.say = str( "?" );
            else if ( s.given )             p.say = from && value.find_first_of( " (" ) == string::npos ? Str{} : keep( d, without_parens( value ) );
            else                            p.say = from || value.find( "sample_rate" ) != string::npos ? str( "computed" ) : keep( d, without_parens( value ) );
            push( &d->arena, &it->slots, p );
        }
    }
    // Lines from the composite's settings to the ones they set on this block.
    void link_settings( int item, const std::vector<se::ast::Binding>& given )
    {
        for ( const se::ast::Binding& b : given )
        {
            Array<Port> *rows = &d->items[item].slots;
            int slot = 0;
            while ( slot < rows->count && !str_eq( ( *rows )[slot].name, { b.name.data(), (int)b.name.size() } ) ) ++slot;
            if ( slot == rows->count )              // one the node does not have
            {
                Port p = {};
                p.name  = keep( d, b.name );
                p.given = true;
                push( &d->arena, rows, p );
            }
            for ( const Ref& r : refs( b.value.get() ) )
            {
                Wire w = {};
                w.src = item_named( ITEM_SETTING, r.name );
                if ( w.src < 0 ) continue;
                w.dst = item;
                w.dst_port = slot;
                w.sets  = true;
                w.field = keep( d, r.field );
                w.line  = (int)b.loc.line;
                se::Type from, to;
                const se::Type *tf = port_type( w.src, true, 0, &from ), *tt = port_type( item, false, -1 - slot, &to );
                w.bad_units = tf && tt && se::expr_to_string( b.value.get() ) == "param." + r.name && !types_fit( *tf, *tt );
                add_wire( w );
            }
        }
    }

    void add_wire( Wire w )
    {
        string net = std::to_string( w.src ) + "." + std::to_string( w.src_port );
        size_t n = 0;
        while ( n < seen_nets.size() && seen_nets[n] != net ) ++n;
        if ( n == seen_nets.size() ) seen_nets.push_back( net );
        w.net = (int)n;
        if ( w.sets ) w.link = -1;
        ++d->items[w.src].out[w.src_port].wires;
        ++wire_end( d, w ).wires;
        push( &d->arena, &d->wires, w );
    }

    // A port by name. A definition that could not be loaded has none, so its ports are made
    // up from the wires: a half-written model still draws.
    int port_named( int item, bool output, const string& name )
    {
        Item *it = &d->items[item];
        Array<Port> *list = output ? &it->out : &it->in;
        if ( name.empty() ) { if ( list->count == 1 ) return 0; if ( !it->missing ) return -1; }
        for ( int i = 0; i < list->count; ++i )
            if ( str_eq( ( *list )[i].name, { name.data(), (int)name.size() } ) ) return i;
        if ( !it->missing ) return -1;
        Port p = {};
        p.name = keep( d, name.empty() ? "?" : name );
        push( &d->arena, list, p );
        return list->count - 1;
    }

    const se::Type *port_type( int item, bool output, int port, se::Type *store )
    {
        Side& s = sides[item];
        if ( s.typed ) { *store = s.value_type; return store; }
        if ( !s.def ) return nullptr;
        if ( port < 0 )                                     // a setting, counted back from -1
        {
            if ( -1 - port >= (int)s.def->settings.size() ) return nullptr;
            *store = se::bind_type( s.def->settings[-1 - port].type, s.units );
            return store;
        }
        const std::vector<se::Field>& f = output ? s.def->outputs : s.def->inputs;
        if ( port >= (int)f.size() ) return nullptr;
        *store = se::bind_type( f[port].type, s.units );
        return store;
    }
};

// Numbers the types of the ports, and says which of them fits into which, so that a wire being
// drawn knows where it could go.
static void sort_kinds( Loader& L )
{
    Doc *d = L.d;
    std::vector<se::Type> types;
    std::vector<string> names;
    for ( int i = 0; i < d->items.count; ++i )
        for ( int part = 0; part < 3; ++part )              // the inputs, the outputs, the settings
        {
            const bool out = part == 1, slots = part == 2;
            Array<Port>& ports = slots ? d->items[i].slots : out ? d->items[i].out : d->items[i].in;
            for ( int p = 0; p < ports.count; ++p )
            {
                se::Type store;
                const se::Type *t = L.port_type( i, out, slots ? -1 - p : p, &store );
                if ( !t ) continue;
                string name = ( is_open( *t ) ? "open " : "" ) + std::to_string( (size_t)t->record ) + " " + std::to_string( (size_t)t->enm ) + ( t->text ? " text " : t->buffer ? " buffer " : " " ) + t->unit.str();
                for ( const se::Unit& u : t->unit_args ) name += "," + u.str();
                size_t k = std::find( names.begin(), names.end(), name ) - names.begin();
                if ( k == names.size() ) { names.push_back( name ); types.push_back( *t ); }
                ports[p].kind = (int)k + 1;
            }
        }
    d->kinds = (int)types.size();
    d->fits = push_array<bool>( &d->arena, d->kinds * d->kinds );
    for ( int a = 0; a < d->kinds; ++a ) for ( int b = 0; b < d->kinds; ++b ) d->fits[a * d->kinds + b] = types_fit( types[a], types[b] );
}

// The types of what is the node's own, as they can be typed.
static void say_types( Loader& L, const se::NodeInfo& root )
{
    auto typed_as = [&]( ItemKind kind, const string& name, const se::ast::TypeRef& type ) { int i = L.item_named( kind, name ); if ( i >= 0 ) L.d->items[i].text_type = keep( L.d, text_type( *root.file->src, type ) ); };
    for ( const se::ast::SettingDecl& s : root.def->settings ) typed_as( ITEM_SETTING, s.name, s.type );
    for ( const se::ast::FieldDecl& f : root.def->inputs )     typed_as( ITEM_INPUT, f.name, f.type );
    for ( const se::ast::FieldDecl& f : root.def->outputs )    typed_as( ITEM_OUTPUT, f.name, f.type );
    for ( const se::ast::StateDecl& s : root.def->states )     typed_as( ITEM_STATE, s.name, s.type );
}

// A leaf from inside. What its methods read and write is looked up in their code by name. A node
// has no wires for that, so it only tells what belongs together, and what nothing uses yet.
static void load_leaf( Loader& L, const se::NodeInfo& root )
{
    Doc *d = L.d;
    const string text( root.file->src->text() );
    L.setting_items( root );
    L.boundary( root.inputs, ITEM_INPUT, *root.file );
    for ( size_t i = 0; i < root.states.size(); ++i )
    {
        Item it = {};
        it.kind   = ITEM_STATE;
        it.group  = -1;
        it.name   = keep( d, root.states[i].name );
        it.type   = d->self.states[(int)i].type;
        it.scalar = d->self.states[(int)i].scalar;
        it.line   = (int)root.states[i].loc.line;
        it.doc    = keep( d, member_comment( *root.file, root.states[i].loc.line ) );
        it.brief  = d->self.states[(int)i].brief;
        push( &d->arena, &it.states, d->self.states[(int)i] );
        it.note = it.states[0].kind;
        L.add( it, {} );
    }
    const int first = d->items.count;
    for ( const se::ast::Method& m : root.def->methods )
    {
        Item it = {};
        it.kind  = ITEM_METHOD;
        it.group = -1;
        it.name  = keep( d, m.name() );
        string reads, writes;
        for ( const string& p : m.params ) reads += ( reads.empty() ? "" : ", " ) + p;
        for ( const string& w : m.writes ) writes += ( writes.empty() ? "" : ", " ) + w;
        it.type   = keep( d, reads );
        it.writes = keep( d, writes );
        it.line   = (int)m.loc.line;
        it.doc    = keep( d, member_comment( *root.file, m.loc.line ) );
        it.brief  = keep( d, first_sentence( member_comment( *root.file, m.loc.line ) ) );
        bool any = false;
        for ( char c : m.body.text ) { if ( c == '\n' ) any = false; else if ( !any && !isspace( (unsigned char)c ) ) { any = true; ++it.code; } }
        it.note = keep( d, !it.code ? "to be written" : std::to_string( it.code ) + ( it.code == 1 ? " line" : " lines" ) );
        L.add( it, {} );
    }
    L.boundary( root.outputs, ITEM_OUTPUT, *root.file );

    for ( size_t i = 0; i < root.def->methods.size(); ++i )
    {
        const se::ast::Method& m = root.def->methods[i];
        const int at = first + (int)i;
        const size_t from = m.body.open.offset, to = edit::close_of( text, from );
        auto has = [&]( const char *word, const string& name ) { return !edit::uses_of( text, from, to, word, name ).empty(); };
        for ( const string& p : m.params ) L.use( L.item_named( ITEM_INPUT, p ), at );
        for ( const auto& s : root.settings ) if ( has( "param", s.name ) ) L.use( L.item_named( ITEM_SETTING, s.name ), at );
        for ( const auto& s : root.states )
        {
            const int state = L.item_named( ITEM_STATE, s.name );
            if ( has( "state", s.name ) ) L.use( state, at );
            if ( has( "der", s.name ) || has( "next", s.name ) ) L.use( at, state );
        }
        if ( m.which != se::ast::Method::Which::Output ) continue;
        for ( const se::Field& f : root.outputs )
        {
            // `fill( out )` may write any of them.
            const bool whole = !edit::whole_uses( text, from, to, "out" ).empty();
            if ( !has( "out", f.name ) && !( whole && ( m.writes.empty() || std::count( m.writes.begin(), m.writes.end(), f.name ) ) ) ) continue;
            const int out = L.item_named( ITEM_OUTPUT, f.name );
            L.use( at, out );
            d->items[out].in[0].wires = 1;
        }
    }
    for ( int i = 0; i < d->items.count; ++i )
    {
        Item *it = &d->items[i];
        it->unused = it->kind == ITEM_SETTING || it->kind == ITEM_INPUT;
        for ( int u = 0; u < d->uses.count; ++u ) if ( d->uses[u].from == i ) it->unused = false;
        // What a state starts at, how long an array is, and helper functions can go by a setting too.
        if ( it->unused && it->kind == ITEM_SETTING ) it->unused = edit::uses_of( text, root.def->loc.offset, root.def->close.offset, "param", it->name.p ).empty();
    }
    say_types( L, root );
    sort_kinds( L );
}

static void load_composite( Loader& L, const se::NodeInfo& root, se::Diagnostics& diag )
{
    Doc *d = L.d;
    const se::ast::Structure& st = root.def->structure;

    for ( const se::ast::Group& g : st.groups )
    {
        Group out = {};
        out.label  = keep( d, g.label );
        string doc = member_comment( *root.file, g.start_line ? g.start_line : g.loc.line );
        out.doc    = keep( d, doc );
        out.brief  = keep( d, first_sentence( doc ) );
        out.parent = g.parent == (size_t)-1 ? -1 : (int)g.parent;
        push( &d->arena, &d->groups, out );
    }
    L.setting_items( root );
    L.boundary( root.inputs, ITEM_INPUT, *root.file );
    std::map<string, Units> units = units_of( root, diag );
    for ( const se::ast::Instance& inst : st.instances )
    {
        Item it = {};
        Side s;
        it.kind  = ITEM_BLOCK;
        it.name  = keep( d, inst.name );
        for ( const se::ast::LayoutEntry& e : root.def->layout.entries )
            if ( e.name == inst.name && !it.placed ) { it.x = (float)e.x; it.y = (float)e.y; it.placed = true; }
        it.line  = (int)inst.loc.line;
        it.group = inst.group == (size_t)-1 ? -1 : (int)inst.group;
        it.type  = keep( d, last_segment( inst.definition.str() ) );
        auto found = root.children.find( inst.name );
        s.def = found == root.children.end() ? nullptr : found->second;
        const Units& known = units[inst.name];
        s.units = known.of;
        const bool blank = !s.units.empty() && !std::count( known.known.begin(), known.known.end(), true );
        if ( !s.units.empty() ) it.units = keep( d, blank ? "needs units" : "(" + units_text( known ) + ")" );
        if ( s.def )
        {
            string names;
            for ( const string& u : s.def->unit_params ) names += ( names.empty() ? "" : ", " ) + u;
            it.unit_names = keep( d, names );
            it.units_due  = inst.unit_args.size() < s.def->unit_params.size();
            d->units_due += it.units_due;
            L.define( &it, *s.def, s.units, node_comment( *s.def ) );
            L.settings( &it.settings, *s.def, s.units, &inst.bindings, &root );
            L.slots( &it, *s.def, s.units );
        }
        else it.missing = true;
        string role = member_comment( *root.file, inst.loc.line ), about, formula;
        bool more;
        opening( role, &about, &formula, &more );
        it.role       = keep( d, role );
        it.role_about = keep( d, about );
        it.more      |= more || !formula.empty();
        L.add( it, s );
    }
    L.boundary( root.outputs, ITEM_OUTPUT, *root.file );

    int link = 0;
    for ( const se::ast::Wire& w : st.wires )
    {
        for ( const se::ast::Endpoint& to : w.dests )
        {
            const int here = link++;
            auto resolve = [&]( const se::ast::Endpoint& e, bool source, int *item, int *port )
            {
                *item = -1;
                *port = 0;
                if ( e.is_self )
                {
                    const std::vector<se::Field>& f = source ? root.inputs : root.outputs;
                    string name = e.segs.empty() ? ( f.size() == 1 ? f[0].name : "" ) : e.segs[0];
                    *item = L.item_named( source ? ITEM_INPUT : ITEM_OUTPUT, name );
                    return;
                }
                if ( e.segs.empty() ) return;
                *item = L.item_named( ITEM_BLOCK, e.segs[0] );
                if ( *item >= 0 ) *port = L.port_named( *item, source, e.segs.size() > 1 ? e.segs[1] : "" );
            };
            Wire out = {};
            out.src = -1;
            out.line = (int)w.loc.line;
            out.link = here;
            resolve( to, false, &out.dst, &out.dst_port );
            if ( out.dst < 0 || out.dst_port < 0 ) continue;

            bool value = w.source.is_literal || ( !w.source.is_self && !w.source.segs.empty() && w.source.segs[0] == "param" );
            // A setting is one thing with one value, so it is drawn once, with the inputs, and
            // every use is a wire from there. A literal means nothing away from its reader, so
            // each stays beside the port it feeds.
            bool setting = value && !w.source.is_literal;
            if ( setting )
            {
                string name = w.source.segs.size() > 1 ? w.source.segs[1] : "?";
                out.src = L.item_named( ITEM_SETTING, name );
                if ( out.src < 0 ) out.src = L.add_setting( name, nullptr, nullptr );      // no such setting: draw it anyway
                for ( size_t i = 2; i < w.source.segs.size(); ++i ) out.field = keep( d, string( out.field.n ? out.field.p : "" ) + "." + w.source.segs[i] );
            }
            else if ( value )
            {
                Item it = {};
                it.kind  = ITEM_VALUE;
                it.name  = keep( d, w.source.str() );
                it.type  = str( "constant" );
                it.line  = out.line;
                it.group = d->items[out.dst].group;
                Port p = {};
                p.name = it.name;
                push( &d->arena, &it.out, p );
                out.src = L.add( it, {} );
            }
            else resolve( w.source, true, &out.src, &out.src_port );
            if ( out.src < 0 || out.src_port < 0 ) continue;

            se::Type a, b;
            // The type kept is the whole setting's, which says nothing about one field of it.
            const se::Type *ta = out.field.n ? nullptr : L.port_type( out.src, true, out.src_port, &a ), *tb = L.port_type( out.dst, false, out.dst_port, &b );
            out.bad_units = ta && tb && !types_fit( *ta, *tb );
            L.add_wire( out );
        }
    }
    // After the signals: where a setting's line serves both, the shared stretch is a signal's.
    for ( const se::ast::Instance& inst : st.instances ) L.link_settings( L.item_named( ITEM_BLOCK, inst.name ), inst.bindings );
    for ( int i = 0; i < d->items.count; ++i )
    {
        Item *it = &d->items[i];
        it->unused = it->kind == ITEM_SETTING && !it->out[0].wires;
        for ( int u = 0; u < d->uses.count; ++u ) if ( d->uses[u].from == i ) it->unused = false;
    }
    say_types( L, root );
    d->net_count = (int)L.seen_nets.size();
    sort_kinds( L );
}

// Every node under a root, for the browser panel. What is under another root inside it is that one's.
static void catalog( Doc *d, const string& dir, const std::vector<string>& roots, bool library, const Array<WorkText>& copies )
{
    auto of_another = [&]( const string& path )
    {
        for ( const string& r : roots ) if ( is_inside( r, dir ) && ( path == r || is_inside( path, r ) ) ) return true;
        return false;
    };
    std::error_code ec;
    std::vector<string> files;
    for ( fs::recursive_directory_iterator it( fs::u8path( dir ), fs::directory_options::skip_permission_denied, ec ), end; it != end && !ec; it.increment( ec ) )
    {
        string name = it->path().filename().u8string();
        if ( it->is_directory( ec ) && ( name == ".git" || name == "build" || name == "out" || of_another( it->path().generic_u8string() ) ) ) { it.disable_recursion_pending(); continue; }
        if ( it->path().extension() == ".se" && name != "package.se" ) files.push_back( it->path().generic_u8string() );
        if ( files.size() > 5000 ) break;
    }
    for ( int i = 0; i < copies.count; ++i )            // and those that have no file yet
        if ( const string path = copies[i].path.p; copies[i].unwritten && fs::u8path( path ).extension() == ".se" && is_inside( path, dir ) && !of_another( path ) && std::find( files.begin(), files.end(), path ) == files.end() ) files.push_back( path );
    std::sort( files.begin(), files.end() );
    std::ostringstream sink;
    for ( const string& path : files )
    {
        se::Source src;
        string error;
        const WorkText *copy = nullptr;
        for ( int i = 0; i < copies.count; ++i ) if ( copies[i].unwritten && path == copies[i].path.p ) copy = &copies[i];
        if ( copy ) src = se::Source( path, string( copy->text.p, copy->text.n ) );
        else if ( !se::Source::load( path, src, error ) ) continue;
        se::Diagnostics diag( sink, false );
        std::unique_ptr<se::ast::ModelFile> file = se::Parser( src, diag ).parse_model_file();
        string stem = fs::u8path( path ).stem().u8string();
        for ( const se::ast::NodeDef& n : file->nodes )
        {
            if ( n.name != stem ) continue;
            u32 line = n.start_line ? n.start_line : n.loc.line;
            string about = doc_at( file->doc_lines, line );
            CatalogEntry e = {};
            e.name      = keep( d, n.name );
            e.package   = keep( d, file->package.str() );
            e.path      = keep( d, path );
            e.pkg       = pkg_kind( file->package.str() + "." + n.name );
            e.brief     = keep( d, first_sentence( about.empty() ? plain_comment( src, line ) : about ) );
            e.composite = n.is_composite();
            e.library   = library;
            push( &d->arena, &d->catalog, e );
        }
    }
}
}  // namespace load

// Where the node in `file` is looked for with all it uses, its own root first. The package path is
// the directory path (2.1), so that is as many levels up. Its own is there even when `se.roots`
// leaves it out, which `listed` then says, for the drawing to be of something.
static std::vector<std::string> roots_of( const std::filesystem::path& file, const se::ast::ModelFile& parsed, const char *stdlib, RootList *listed = nullptr )
{
    using namespace load;
    std::error_code ec;
    fs::path root = file.parent_path();
    for ( size_t i = 0; i < parsed.package.segs.size(); ++i ) root = root.parent_path();
    const string own = root.generic_u8string(), lib = stdlib ? stdlib : "";
    std::vector<string> roots = { own };
    bool frozen = false;                    // then it has a library of its own
    // The library stands by itself, and so does a new node that is in no project.
    if ( !same_dir( own, lib ) && fs::is_directory( root, ec ) )
    {
        RootList list = roots_near( file.parent_path().generic_u8string() );
        for ( const string& dir : list.dirs ) add_root( &roots, dir );
        if ( !list.dirs.empty() && std::none_of( list.dirs.begin(), list.dirs.end(), [&]( const string& dir ) { return same_dir( dir, own ); } ) )
        {
            const string line = root.lexically_relative( fs::u8path( list.file ).parent_path() ).generic_u8string();
            list.wrong += ( list.wrong.empty() ? "" : "; " ) + ( "it leaves out this model's own folder, so sec won't find its nodes. Add a line with \"" + ( line.empty() ? own : line ) + "\"" );
        }
        frozen = list.frozen;
        if ( listed ) *listed = list;
    }
    if ( !lib.empty() && !frozen ) add_root( &roots, lib );
    return roots;
}

// Hands over the resolved composite at `path_in`, whose text is one of `copies`, if there is one.
template <typename F> static void with_node( const char *path_in, const char *stdlib, Array<WorkText> copies, F&& fn )
{
    using namespace load;
    std::error_code ec;
    fs::path file = fs::absolute( fs::u8path( path_in ), ec ).lexically_normal();
    string path = file.generic_u8string(), stem = file.stem().u8string(), text;
    auto copy_of = [&]( const string& of, string& to )
    {
        for ( int i = 0; i < copies.count; ++i )
            if ( os_same_path( copies[i].path.p, of.c_str() ) ) { to.assign( copies[i].text.p, copies[i].text.n ); return true; }
        return false;
    };
    if ( !copy_of( path, text ) ) return;
    std::ostringstream log;
    se::Diagnostics diag( log, false, 50 );
    se::Source src( path, text );
    std::unique_ptr<se::ast::ModelFile> parsed = se::Parser( src, diag ).parse_model_file();
    if ( diag.error_count() ) return;
    se::Resolver resolver( diag, roots_of( file, *parsed, stdlib ) );
    resolver.use_working_copies( copy_of );
    string package = parsed->package.str();
    const se::NodeInfo *node = resolver.resolve_root( package.empty() ? stem : package + "." + stem, src, parsed->has_package ? parsed->package.loc : se::Loc{} );
    if ( node ) fn( *node, diag );
}

static bool has_inside( const se::NodeInfo& in, const se::NodeInfo& what, std::set<const se::NodeInfo *> *seen )
{
    for ( const auto& child : in.children )
    {
        if ( child.second == &what ) return true;
        if ( child.second && seen->insert( child.second ).second && has_inside( *child.second, what, seen ) ) return true;
    }
    return false;
}
bool doc_in_itself( const char *path, const char *stdlib, Array<WorkText> copies )
{
    bool found = false;
    with_node( path, stdlib, copies, [&]( const se::NodeInfo& node, se::Diagnostics& ) { std::set<const se::NodeInfo *> seen; found = has_inside( node, node, &seen ); } );
    return found;
}
bool doc_missing( Arena *a, const char *path, const char *stdlib, Array<WorkText> copies, Array<Str> *out )
{
    bool found = false;
    with_node( path, stdlib, copies, [&]( const se::NodeInfo& node, se::Diagnostics& )
    {
        found = true;
        for ( const se::ast::Instance& inst : node.def->structure.instances )
        {
            auto child = node.children.find( inst.name );
            if ( child != node.children.end() && child->second ) continue;
            const std::string type = load::last_segment( inst.definition.str() );
            bool seen = false;
            for ( int i = 0; i < out->count; ++i ) seen |= str_eq( ( *out )[i], { type.data(), (int)type.size() } );
            if ( !seen ) push( a, out, str_copy( a, type.data(), (int)type.size() ) );
        }
    } );
    return found;
}
void doc_settled( Arena *a, const char *path, const char *stdlib, Array<WorkText> copies, Array<Settled> *out )
{
    using namespace load;
    with_node( path, stdlib, copies, [&]( const se::NodeInfo& node, se::Diagnostics& diag )
    {
        std::map<string, Units> units = units_of( node, diag );
        for ( const se::ast::Instance& inst : node.def->structure.instances )
        {
            const Units& u = units[inst.name];
            if ( !inst.unit_args.empty() || u.of.empty() || std::count( u.known.begin(), u.known.end(), false ) ) continue;
            string say = units_text( u );
            push( a, out, Settled{ str_copy( a, inst.name.data(), (int)inst.name.size() ), str_copy( a, say.data(), (int)say.size() ) } );
        }
    } );
}

namespace load
{
// What a value has in it that means nothing there, in words, or nothing.
static string not_known( const se::ast::Expr *e, const se::NodeInfo& in )
{
    typedef se::ast::Expr::Kind K;
    static const char *const CALLS[] = { "sin", "cos", "tan", "asin", "acos", "atan", "atan2", "sinh", "cosh", "tanh", "abs", "floor", "ceil", "round", "sign", "min", "max", "mod", "hypot", "sqrt", "cbrt", "pow", "exp", "log", "log2", "log10" };
    if ( !e ) return "";
    if ( e->kind == K::String ) return "Text in quotes can't be part of a number.";
    if ( e->kind == K::Name )
    {
        if ( e->text == "true" || e->text == "false" ) return "Yes and no are written 1 and 0 here.";
        if ( e->text == "pi" || e->text == "e" || e->text == "inf" || e->text == "sample_rate" || e->text == "time_step" ) return "";
        return "There is nothing called " + e->text + " here." + ( in.setting( e->text ) ? " For the setting, write param." + e->text + "." : "" );
    }
    if ( e->kind == K::Param )
    {
        const string name = e->text.substr( 0, e->text.find( '.' ) );
        return in.setting( name ) ? "" : last_segment( in.fq ) + " has no setting called " + name + ".";
    }
    if ( e->kind == K::Call )
    {
        bool ok = false;
        for ( const char *c : CALLS ) ok |= e->text == c;
        if ( !ok ) return "There is no function called " + e->text + ".";
    }
    for ( const se::ast::ExprPtr& a : e->args ) if ( string why = not_known( a.get(), in ); !why.empty() ) return why;
    const string why = not_known( e->lhs.get(), in );
    return why.empty() ? not_known( e->rhs.get(), in ) : why;
}
// "a length", for a unit of a kind that has a name people use.
static string kind_of( const se::Unit& u )
{
    static const struct { const char *unit, *over, *name; } KINDS[] =
    {
        { "m", "", "a length" }, { "kg", "", "a mass" }, { "s", "", "a time" }, { "K", "", "a temperature" }, { "A", "", "a current" }, { "rad", "", "an angle" },
        { "Bq", "", "a rate per second" }, { "N", "", "a force" }, { "Pa", "", "a pressure" }, { "W", "", "a power" }, { "V", "", "a voltage" },
        { "m", "s", "a speed" }, { "m", "ss", "an acceleration" }, { "rad", "s", "an angular rate" }, { "rad", "ss", "an angular acceleration" },
    };
    if ( u.parametric() ) return "";
    if ( u.dimensionless() ) return "a plain number";
    const bool cycles = !se::turns( u ).zero();
    for ( const auto& k : KINDS )
    {
        se::Unit is, second;
        if ( !se::lookup_unit_symbol( k.unit, is ) || !se::lookup_unit_symbol( "s", second ) ) continue;
        for ( const char *c = k.over; *c; ++c ) is = se::unit_div( is, second );
        if ( std::equal( is.dim, is.dim + se::kBaseDims, u.dim ) ) return cycles && !strcmp( k.name, "an angular rate" ) ? "a frequency" : k.name;
    }
    return "";
}
// Why something in `is` can't go where `takes` is wanted: by what they are, where both have a name.
static string units_differ( const string& what, const se::Unit& is, bool say_unit, const string& name, const se::Unit& takes )
{
    const string a = kind_of( is ), b = kind_of( takes );
    auto in = []( const se::Unit& u ) { return u.dimensionless() ? string( ", with no unit" ) : ", in " + u.str(); };
    if ( a.empty() || b.empty() || a == b ) return what + ( say_unit ? ", in " + is.str() + "," : "" ) + " does not convert to " + ( takes.dimensionless() ? "a plain number" : takes.str() ) + ", which " + name + " takes.";
    return what + " is " + a + ( say_unit ? in( is ) : "" ) + ". " + name + " takes " + b + in( takes ) + ".";
}
// The first unit in it that there is not, and those spelled nearly so.
static string unknown_unit( const se::ast::UnitExpr *u, const se::NodeInfo& in )
{
    if ( !u ) return "";
    se::Unit unit;
    if ( u->kind == se::ast::UnitExpr::Kind::Symbol && !std::count( in.unit_params.begin(), in.unit_params.end(), u->symbol ) && !se::lookup_unit_symbol( u->symbol, unit ) )
    {
        string like;
        for ( const string& n : se::near_unit_symbols( u->symbol ) ) like += ( like.empty() ? "" : ", " ) + n;
        return "There is no unit called " + u->symbol + "." + ( like.empty() ? "" : " Ones spelled nearly so: " + like + "." );
    }
    for ( const auto *part : { &u->lhs, &u->rhs, &u->base } ) if ( string why = unknown_unit( part->get(), in ); !why.empty() ) return why;
    return "";
}
// Why a setting `name` of type `t` can't have the value, for the one who typed it. Nothing when it can.
static string value_wrong( const se::ast::Expr *e, const se::Type& t, const string& name, const se::NodeInfo& in, se::Diagnostics& diag )
{
    typedef se::ast::Expr::Kind K;
    if ( e->kind == K::Param && e->text.find( '.' ) == string::npos )
    {
        const se::NodeInfo::SettingInfo *s = in.setting( e->text );
        if ( !s ) return not_known( e, in );
        if ( types_fit( s->type, t ) ) return "";
        const string mine = type_label( s->type, {} ), its = type_label( t, {} );
        const bool numbers = !s->type.is_record && !s->type.text && !s->type.enm && !t.is_record && !t.text && !t.enm;
        return numbers ? units_differ( "param." + e->text, s->type.unit, true, name, t.unit )
                       : "param." + e->text + " is " + mine + ", and " + name + " takes " + its + ".";
    }
    if ( t.text ) return e->kind == K::String ? "" : name + " takes text, in quotes.";
    if ( t.enm )
    {
        if ( e->kind == K::Name && t.enm->find( e->text ) ) return "";
        string all;
        for ( const auto& v : t.enm->values ) all += ( all.empty() ? "" : ", " ) + v.name;
        return name + " takes one of these: " + all + ".";
    }
    if ( t.is_record )
    {
        const auto& fields = t.record->fields;
        const string kind = last_segment( t.record->fq );
        string like;
        for ( const auto& f : fields ) like += ( like.empty() ? "" : ", " ) + f.name;
        if ( e->kind != K::Aggregate ) return name + " takes a " + kind + ", in braces: { " + like + " }.";
        if ( e->args.size() != fields.size() ) return "A " + kind + " has " + std::to_string( fields.size() ) + " values, { " + like + " }. This has " + std::to_string( e->args.size() ) + ".";
        for ( size_t i = 0; i < e->args.size(); ++i )
        {
            size_t f = i;
            if ( !e->field_names.empty() ) for ( f = 0; f < fields.size() && fields[f].name != e->field_names[i]; ) ++f;
            if ( f == fields.size() ) return "A " + kind + " has no " + e->field_names[i] + ". It has " + like + ".";
            const string why = value_wrong( e->args[i].get(), se::bind_type( fields[f].type, t.unit_args ), name + "." + fields[f].name, in, diag );
            if ( !why.empty() ) return why;
        }
        return "";
    }
    if ( e->kind == K::Aggregate ) return name + " takes one number, not several in braces.";
    if ( e->kind == K::String )    return name + " takes a number, not text.";
    const string why = not_known( e, in );
    if ( !why.empty() ) return why;
    const se::ast::Expr *number = e;
    while ( number->kind == K::Unary ) number = number->lhs.get();
    if ( number->kind != K::Number ) return "";
    if ( t.scalar == "int" && number->number != floor( number->number ) ) return name + " takes a whole number.";
    if ( !number->unit ) return "";
    se::Unit unit;
    if ( !se::UnitEval( *in.file->src, diag, in.unit_params ).eval( number->unit.get(), unit ) )
    {
        const string unknown = unknown_unit( number->unit.get(), in );
        return unknown.empty() ? "What comes after the number is not a unit. They look like mm or m/s^2." : unknown;
    }
    if ( units_fit( unit, t.unit ) ) return "";
    return units_differ( without_parens( se::expr_to_string( e ) ), unit, false, name, t.unit );
}
static bool from_params( const se::Type& t )
{
    bool any = t.unit.parametric();
    for ( const se::Unit& u : t.unit_args ) any |= u.parametric();
    return any;
}
}  // namespace load
Str doc_value_wrong( Arena *a, const char *path, const char *stdlib, Array<WorkText> copies, Str block, Str setting, bool state )
{
    using namespace load;
    string why = "It can't be read there.";
    const string of( block.p ? block.p : "", block.n ), name( setting.p, setting.n );
    with_node( path, stdlib, copies, [&]( const se::NodeInfo& node, se::Diagnostics& diag )
    {
        for ( const se::NodeInfo::StateInfo& s : node.states )
            if ( state && s.name == name ) why = s.initial ? value_wrong( s.initial, s.type, name, node, diag ) : "";
        if ( state ) return;
        if ( of.empty() )
        {
            const se::NodeInfo::SettingInfo *s = node.setting( name );
            if ( s ) why = s->default_value ? value_wrong( s->default_value, s->type, name, node, diag ) : "";
            return;
        }
        std::map<string, Units> units = units_of( node, diag );
        auto child = node.children.find( of );
        const se::NodeInfo::SettingInfo *s = child != node.children.end() && child->second ? child->second->setting( name ) : nullptr;
        for ( const se::ast::Instance& inst : node.def->structure.instances )
            for ( const se::ast::Binding& b : inst.bindings )
            {
                if ( !s || inst.name != of || b.name != name ) continue;
                const se::Type t = se::bind_type( s->type, units[of].of );
                std::vector<se::Unit> open;         // as if nothing said what the units are
                for ( size_t i = 0; i < units[of].of.size(); ++i ) open.push_back( se::unit_param( OPEN + i, child->second->unit_params[i] ) );
                why = value_wrong( b.value.get(), t, name, node, diag );
                // The one thing to do about it that is not in the box: the block can have other units.
                if ( !why.empty() && from_params( s->type ) && value_wrong( b.value.get(), se::bind_type( s->type, open ), name, node, diag ).empty() ) why += " The units of " + of + " say so. To change them, click them below its name.";
            }
    } );
    return str_copy( a, why.data(), (int)why.size() );
}

Str doc_input_wrong( Arena *a, const char *path, const char *stdlib, Array<WorkText> copies, Str block, Str port )
{
    using namespace load;
    string why = "It can't be read there.";
    const string of( block.p ? block.p : "", block.n ), name( port.p, port.n );
    with_node( path, stdlib, copies, [&]( const se::NodeInfo& node, se::Diagnostics& diag )
    {
        const se::NodeInfo *to = &node;
        if ( auto child = node.children.find( of ); !of.empty() ) to = child != node.children.end() ? child->second : nullptr;
        const se::Field *f = !to ? nullptr : of.empty() ? to->output( name ) : to->input( name );
        if ( !f ) return;
        const se::Type t = of.empty() ? f->type : se::bind_type( f->type, units_of( node, diag )[of].of );
        for ( const se::ast::Wire& w : node.def->structure.wires )
            for ( const se::ast::Endpoint& e : w.dests )
            {
                if ( e.is_self != of.empty() || ( !e.is_self && ( e.segs.empty() || e.segs[0] != of ) ) ) continue;
                const size_t at = e.is_self ? 0 : 1;
                if ( e.segs.size() > at ? e.segs[at] != name : ( of.empty() ? to->outputs : to->inputs ).size() != 1 ) continue;
                se::ast::Expr value;                // as a setting would be given it
                value.loc = w.source.loc;
                if ( !w.source.is_literal )
                {
                    value.kind = se::ast::Expr::Kind::Param;
                    for ( size_t i = 1; i < w.source.segs.size(); ++i ) value.text += ( i > 1 ? "." : "" ) + w.source.segs[i];
                }
                else if ( t.is_record || t.enm || t.buffer )
                {
                    why = name + " takes a " + ( t.buffer ? "buffer" : last_segment( t.enm ? t.enm->fq : t.record->fq ) ) + ", which can't be typed here." + ( t.buffer ? "" : " Drag from it to the + of the settings, and give the new setting the value." );
                    return;
                }
                else if ( w.source.is_text ) { value.kind = se::ast::Expr::Kind::String; value.text = w.source.str_value; }
                else { value.number = w.source.value; value.text = w.source.text.substr( 0, w.source.text.find( ' ' ) ); value.unit.reset( w.source.unit.get() ); }
                why = value_wrong( &value, t, name, node, diag );
                value.unit.release();               // the wire's own
                return;
            }
    } );
    return str_copy( a, why.data(), (int)why.size() );
}

int doc_errors( const char *path, const char *stdlib, Array<WorkText> copies )
{
    Doc *d = doc_load( path, stdlib, copies, true );
    const int n = d->errors;
    doc_free( d );
    return n;
}

Doc *doc_load( const char *path_in, const char *stdlib, Array<WorkText> copies, bool about )
{
    using namespace load;
    double t0 = os_time();
    Doc *d = (Doc *)calloc( 1, sizeof( Doc ) );
    std::error_code ec;
    fs::path file = fs::absolute( fs::u8path( path_in ), ec ).lexically_normal();
    string path = file.generic_u8string(), stem = file.stem().u8string();
    d->path = keep( d, path );
    d->name = keep( d, stem );
    d->roots_stamp = roots_near( file.parent_path().generic_u8string() ).stamp;

    std::ostringstream log;
    se::Diagnostics diag( log, false, 50 );
    se::Source src;
    string error;
    auto copy_of = [&]( const string& of, string& out )
    {
        for ( int i = 0; i < copies.count; ++i )
            if ( os_same_path( copies[i].path.p, of.c_str() ) ) { out.assign( copies[i].text.p, copies[i].text.n ); return true; }
        return false;
    };
    string text;
    if ( copy_of( path, text ) ) src = se::Source( path, text );
    else if ( !se::Source::load( path, src, error ) )
    {
        d->unreadable = true;
        d->errors = 1;
        d->log = keep( d, "cannot read " + path + ": " + error );
        return d;
    }
    // Parsed once by itself first, so text that does not parse is told apart from a model
    // that parses and has things left to fix.
    std::unique_ptr<se::ast::ModelFile> parsed = se::Parser( src, diag ).parse_model_file();
    d->unreadable = diag.error_count() > 0;
    string package = parsed->package.str();
    d->package = keep( d, package );

    RootList listed;
    std::vector<string> roots = roots_of( file, *parsed, stdlib, &listed );
    d->root = keep( d, roots[0] );
    d->frozen = listed.frozen;
    d->library = ( stdlib && same_dir( roots[0], stdlib ) ) || std::count( listed.copies.begin(), listed.copies.end(), roots[0] );
    if ( !listed.wrong.empty() ) d->roots_wrong = keep( d, string( listed.frozen ? "In se.frozen: " : "In se.roots: " ) + listed.wrong + "." );
    else if ( string say = listed.warning; !say.empty() ) { say[0] = 'T'; d->roots_wrong = keep( d, say + "." ); }

    if ( !d->unreadable )
    {
        se::Resolver resolver( diag, roots );
        resolver.use_working_copies( copy_of );
        se::Loc at = parsed->has_package ? parsed->package.loc : se::Loc{};
        const se::NodeInfo *node = resolver.resolve_root( package.empty() ? stem : package + "." + stem, src, at );
        if ( node )
        {
            Loader L;
            L.d = d;
            d->composite = node->composite;
            d->has_layout = node->def->sec_layout.present;
            L.settings( &d->settings, *node, {}, nullptr, nullptr );
            Item *self = &d->self;
            self->kind     = ITEM_BLOCK;
            self->group    = -1;
            self->name     = d->name;
            self->type     = d->package;
            self->line     = (int)node->def->loc.line;
            self->settings = d->settings;
            self->whole    = true;
            L.define( self, *node, {}, node_comment( *node ) );
            if ( about ) {}
            else if ( node->composite ) load_composite( L, *node, diag );
            else if ( !d->library ) { d->leaf = true; load_leaf( L, *node ); }
            else
            {
                // A leaf has no diagram of its own. It is shown as the block others see.
                Item it = *self;
                L.slots( &it, *node, {} );
                for ( size_t to = 0; to < node->settings.size(); ++to )
                    for ( const Loader::Ref& r : Loader::refs( node->settings[to].default_value ) )
                        for ( size_t from = 0; from < node->settings.size(); ++from )
                            if ( node->settings[from].name == r.name ) L.use( (int)from, (int)to );
                L.add( it, {} );
            }
        }
    }
    d->errors   = diag.error_count();
    d->warnings = diag.warning_count();
    for ( size_t i = 0; !about && i < roots.size(); ++i ) catalog( d, roots[i], roots, ( stdlib && same_dir( roots[i], stdlib ) ) || ( std::count( listed.copies.begin(), listed.copies.end(), roots[i] ) && is_stdlib( roots[i] ) ), copies );
    d->log = keep( d, log.str() );
    double t1 = os_time();
    if ( !about ) doc_layout( d );
    d->load_ms   = ( t1 - t0 ) * 1000;
    d->layout_ms = ( os_time() - t1 ) * 1000;
    return d;
}

void doc_free( Doc *d )
{
    if ( !d ) return;
    arena_free( &d->arena );
    arena_free( &d->routes );
    free( d );
}
