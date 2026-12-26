#pragma once
// The one file that touches the compiler. It runs sec's lexer, parser and resolver on a
// `.se` file and copies what the editor needs into a Doc. Nothing from namespace `se`, and
// no std container, gets past here. Runs on the loader thread.
#include "graph.h"
#include "prose.cpp"
#include "os.h"

#include <algorithm>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "../../../src/diag.cpp"
#include "../../../src/dump.cpp"
#include "../../../src/lexer.cpp"
#include "../../../src/parser.cpp"
#include "../../../src/units.cpp"
#include "../../../src/resolve.cpp"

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

// Whether a wire between these two ports is one sec would accept. The same comparison as
// Elaborator::port_conversion, without its messages.
static bool types_fit( const se::Type& a, const se::Type& b )
{
    if ( a.text || b.text ) return a.text && b.text;
    if ( a.buffer || b.buffer ) return a.buffer && b.buffer;
    if ( a.is_record != b.is_record ) return false;
    if ( a.is_record )
    {
        if ( a.record != b.record || a.unit_args.size() != b.unit_args.size() ) return false;
        for ( size_t i = 0; i < a.unit_args.size(); ++i )
            if ( !se::compatible( a.unit_args[i], b.unit_args[i] ) ) return false;
        return true;
    }
    return a.enm == b.enm && se::compatible( a.unit, b.unit );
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
            p.scalar = is_scalar( si->type );
            it.line  = (int)si->loc.line;
            it.doc   = keep( d, note );
            it.brief = keep( d, first_sentence( note ) );
        }
        push( &d->arena, &it.out, p );
        return add( it, s );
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

    // Lines from the composite's settings to the ones they set on this block. Only those get a
    // row on it: a constant has nothing to connect, and the card lists it.
    void link_settings( int item, const std::vector<se::ast::Binding>& given )
    {
        auto link = [&]( const se::ast::Binding& b, const Setting *known )
        {
            int slot = -1;
            for ( const Ref& r : refs( b.value.get() ) )
            {
                Wire w = {};
                w.src = item_named( ITEM_SETTING, r.name );
                if ( w.src < 0 ) continue;
                if ( slot < 0 )
                {
                    Port p = {};
                    p.name = keep( d, b.name );
                    if ( known ) { p.type = known->type; p.scalar = known->scalar; p.brief = known->brief; }
                    push( &d->arena, &d->items[item].slots, p );
                    slot = d->items[item].slots.count - 1;
                }
                w.dst = item;
                w.dst_port = slot;
                w.sets  = true;
                w.field = keep( d, r.field );
                w.line  = (int)b.loc.line;
                add_wire( w );
            }
        };
        const Array<Setting> list = d->items[item].settings;
        auto is = []( const se::ast::Binding& b, const Setting& s ) { return str_eq( s.name, { b.name.data(), (int)b.name.size() } ); };
        for ( int i = 0; i < list.count; ++i )              // in the order the node declares them
            for ( const se::ast::Binding& b : given ) if ( is( b, list[i] ) ) link( b, &list[i] );
        for ( const se::ast::Binding& b : given )           // and any the node does not have
        {
            bool known = false;
            for ( int i = 0; i < list.count; ++i ) known |= is( b, list[i] );
            if ( !known ) link( b, nullptr );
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
        for ( int out = 0; out < 2; ++out )
        {
            Array<Port>& ports = out ? d->items[i].out : d->items[i].in;
            for ( int p = 0; p < ports.count; ++p )
            {
                se::Type store;
                const se::Type *t = L.port_type( i, out, p, &store );
                if ( !t ) continue;
                string name = std::to_string( (size_t)t->record ) + " " + std::to_string( (size_t)t->enm ) + ( t->text ? " text " : t->buffer ? " buffer " : " " ) + t->unit.str();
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
    auto boundary = [&]( const std::vector<se::Field>& fields, ItemKind kind )
    {
        for ( const se::Field& f : fields )
        {
            Item it = {};
            it.kind  = kind;
            it.group = -1;
            it.name  = keep( d, f.name );
            it.type  = keep( d, type_label( f.type, {} ) );
            it.scalar = is_scalar( f.type );
            it.doc   = keep( d, member_comment( *root.file, f.loc.line ) );
            it.brief = keep( d, first_sentence( member_comment( *root.file, f.loc.line ) ) );
            it.line  = (int)f.loc.line;
            Port p = {};
            p.name = it.name;
            p.type = it.type;
            p.scalar = it.scalar;
            push( &d->arena, kind == ITEM_INPUT ? &it.out : &it.in, p );
            Side s;
            s.value_type = f.type;
            s.typed = true;
            L.add( it, s );
        }
    };
    L.setting_items( root );
    boundary( root.inputs, ITEM_INPUT );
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
        string units;
        for ( const se::ast::UnitPtr& u : inst.unit_args )
        {
            se::Unit value;
            se::UnitEval( *root.file->src, diag, root.unit_params ).eval( u.get(), value );
            s.units.push_back( value );
            units += ( units.empty() ? "(" : ", " ) + value.str();
        }
        if ( !units.empty() ) it.units = keep( d, units + ")" );
        if ( s.def )
        {
            // Too few unit arguments would leave a parameter with nothing to stand for it.
            while ( s.units.size() < s.def->unit_params.size() ) s.units.push_back( se::unit_one() );
            L.define( &it, *s.def, s.units, node_comment( *s.def ) );
            L.settings( &it.settings, *s.def, s.units, &inst.bindings, &root );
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
    boundary( root.outputs, ITEM_OUTPUT );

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
    d->net_count = (int)L.seen_nets.size();
    sort_kinds( L );
}

// Every node under a root, for the browser panel.
static void catalog( Doc *d, const string& dir, bool library )
{
    std::error_code ec;
    std::vector<string> files;
    for ( fs::recursive_directory_iterator it( fs::u8path( dir ), fs::directory_options::skip_permission_denied, ec ), end; it != end && !ec; it.increment( ec ) )
    {
        string name = it->path().filename().u8string();
        if ( it->is_directory( ec ) && ( name == ".git" || name == "build" || name == "out" ) ) { it.disable_recursion_pending(); continue; }
        if ( it->path().extension() == ".se" && name != "package.se" ) files.push_back( it->path().generic_u8string() );
        if ( files.size() > 5000 ) break;
    }
    std::sort( files.begin(), files.end() );
    std::ostringstream sink;
    for ( const string& path : files )
    {
        se::Source src;
        string error;
        if ( !se::Source::load( path, src, error ) ) continue;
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

Doc *doc_load( const char *path_in, const char *stdlib, Array<WorkText> copies )
{
    using namespace load;
    double t0 = os_time();
    Doc *d = (Doc *)calloc( 1, sizeof( Doc ) );
    std::error_code ec;
    fs::path file = fs::absolute( fs::u8path( path_in ), ec ).lexically_normal();
    string path = file.generic_u8string(), stem = file.stem().u8string();
    d->path = keep( d, path );
    d->name = keep( d, stem );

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

    // The package path is the directory path (2.1), so the root is that many levels up.
    fs::path root = file.parent_path();
    for ( size_t i = 0; i < parsed->package.segs.size(); ++i ) root = root.parent_path();
    std::vector<string> roots = { root.generic_u8string() };
    if ( stdlib && *stdlib && fs::weakly_canonical( fs::u8path( stdlib ), ec ) != fs::weakly_canonical( root, ec ) ) roots.push_back( stdlib );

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
            if ( node->composite ) load_composite( L, *node, diag );
            else
            {
                // A leaf has no diagram of its own. It is shown as the block others see.
                Item it = *self;
                for ( int i = 0; i < it.settings.count; ++i )
                {
                    const Setting& s = it.settings[i];
                    Port p = {};
                    p.name = s.name; p.type = s.type; p.scalar = s.scalar; p.brief = s.brief;
                    push( &d->arena, &it.slots, p );
                }
                for ( size_t to = 0; to < node->settings.size(); ++to )
                    for ( const Loader::Ref& r : Loader::refs( node->settings[to].default_value ) )
                        for ( size_t from = 0; from < node->settings.size(); ++from )
                            if ( node->settings[from].name == r.name ) L.use( (int)from, (int)to );
                L.add( it, {} );
            }
        }
    }
    d->library  = roots[0] == stdlib || ( stdlib && *stdlib && fs::weakly_canonical( fs::u8path( stdlib ), ec ) == fs::weakly_canonical( root, ec ) );
    d->errors   = diag.error_count();
    d->warnings = diag.warning_count();
    for ( size_t i = 0; i < roots.size(); ++i ) catalog( d, roots[i], i > 0 || roots[i] == stdlib );
    d->log = keep( d, log.str() );
    double t1 = os_time();
    doc_layout( d );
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
