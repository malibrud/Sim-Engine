#pragma once
// Simulations: reading and changing `.sim` and `.settings` files, and putting the whole model
// together with sec's elaborator and code generator. Like edit.cpp, every change is a small one to
// the text, is read again before it is handed over, and is refused when it says more than was asked.
#include "edit.cpp"
#include "study.h"

namespace study
{
using std::string;
namespace fs = std::filesystem;

struct Sim      { std::unique_ptr<se::ast::SimFile> file; bool ok; string log; };
struct Settings { std::unique_ptr<se::ast::SettingsFile> file; bool ok; string log; };
static Sim parse_sim( const string& path, const string& text )
{
    std::ostringstream log;
    se::Diagnostics diag( log, false );
    se::Source src( path, text );
    Sim out = { se::Parser( src, diag ).parse_sim_file(), false, {} };
    out.ok = !diag.error_count() && out.file;
    out.log = log.str();
    return out;
}
static Settings parse_settings( const string& path, const string& text )
{
    std::ostringstream log;
    se::Diagnostics diag( log, false );
    se::Source src( path, text );
    Settings out = { se::Parser( src, diag ).parse_settings_file(), false, {} };
    out.ok = !diag.error_count() && out.file;
    out.log = log.str();
    return out;
}
static const se::ast::SimEntry *entry( const se::ast::SimFile& f, const char *key )
{
    for ( const se::ast::SimEntry& e : f.entries ) if ( e.key == key ) return &e;
    return nullptr;
}
// The first line of what the compiler said, without its code: "no such setting (Ditch.sim:9)".
static std::vector<string> problems_of( const string& log )
{
    std::vector<string> out;
    for ( size_t at = 0; at < log.size(); at = edit::line_end( log, at ) )
    {
        string line = log.substr( at, edit::line_end( log, at ) - at );
        while ( !line.empty() && isspace( (unsigned char)line.back() ) ) line.pop_back();
        const size_t mark = line.find( "--> " );
        if ( !line.compare( 0, 5, "error" ) )
        {
            const size_t colon = line.find( ": " );
            string say = colon == string::npos ? line : line.substr( colon + 2 ), plain;
            for ( char c : say ) plain += c == '`' ? '"' : c;
            if ( !plain.empty() ) plain[0] = (char)toupper( (unsigned char)plain[0] );
            out.push_back( plain );
        }
        else if ( mark != string::npos && !out.empty() && line.find_first_not_of( ' ' ) == mark && out.back().back() != ')' )
        {
            string where = line.substr( mark + 4 );
            const size_t slash = where.find_last_of( "/\\" ), column = where.rfind( ':' );
            if ( column != string::npos && column > where.find( ".s" ) ) where.erase( column );
            out.back() += " (" + ( slash == string::npos ? where : where.substr( slash + 1 ) ) + ")";
        }
    }
    return out;
}

// ─── Reading ─────────────────────────────────────────────────────────────────

// Between the mark after `at` and the semicolon.
struct Span { size_t from, to; };
static Span value_span( const string& t, size_t at, char mark )
{
    size_t from = min_of( edit::find_mark( t, at, mark ) + 1, t.size() ), to = edit::find_mark( t, from, ';' );
    while ( from < to && isspace( (unsigned char)t[from] ) ) ++from;
    while ( to > from && isspace( (unsigned char)t[to - 1] ) ) --to;
    return { from, to };
}
static string value_at( const string& t, size_t at, char mark ) { const Span s = value_span( t, at, mark ); return t.substr( s.from, s.to - s.from ); }

// What a file says, one string for each thing, to see that an edit touched nothing else.
static void say_record( const se::ast::RecordBlock& b, std::vector<string> *out )
{
    using Kind = se::ast::RecordItem::Kind;
    for ( const se::ast::RecordItem& i : b.items )
        out->push_back( i.kind == Kind::Clear ? "clear" : i.kind == Kind::Add ? "pick " + i.path.str() : i.kind == Kind::Remove ? "pick -" + i.path.str() : i.kind == Kind::File ? "file " + i.file : "every " + std::to_string( i.every ) );
}
static std::vector<string> facts( const se::ast::SimFile& f )
{
    std::vector<string> out = { "name " + f.name };
    for ( const se::ast::SimEntry& e : f.entries )
    {
        using Kind = se::ast::SimEntry::Kind;
        if ( e.kind == Kind::Record ) { say_record( e.record, &out ); continue; }
        if ( e.kind == Kind::Log || e.kind == Kind::Inputs ) { out.push_back( e.key + " " + std::to_string( e.log.items.size() + e.inputs.items.size() ) ); continue; }
        out.push_back( e.key + " " + ( e.kind == Kind::Root ? e.root.str() : e.kind == Kind::Value ? se::expr_to_string( e.value.get() ) : e.kind == Kind::Word ? e.word : e.text ) );
        for ( const se::ast::Binding& b : e.bindings ) out.push_back( "set " + b.name + " = " + ( b.detach ? "detach " : "" ) + se::expr_to_string( b.value.get() ) );
    }
    return out;
}
static std::vector<string> facts( const se::ast::SettingsFile& f )
{
    std::vector<string> out;
    for ( const se::ast::Override& o : f.overrides ) out.push_back( "set " + o.path.str() + " = " + ( o.detach ? "detach " : "" ) + se::expr_to_string( o.value.get() ) );
    for ( const se::ast::RecordBlock& b : f.records ) say_record( b, &out );
    out.push_back( "others " + std::to_string( f.logs.size() ) + " " + std::to_string( f.inputs.size() ) );
    return out;
}
// Whether the two differ in nothing but what begins with `mine`, of which there are now `count`.
static bool only_differs( std::vector<string> a, std::vector<string> b, const string& mine, int count )
{
    auto is_mine = [&]( const string& s ) { return !s.compare( 0, mine.size(), mine ); };
    const int now = (int)std::count_if( b.begin(), b.end(), is_mine );
    a.erase( std::remove_if( a.begin(), a.end(), is_mine ), a.end() );
    b.erase( std::remove_if( b.begin(), b.end(), is_mine ), b.end() );
    return a == b && now == count;
}

static Str put( Arena *a, const string& s ) { return str_copy( a, s.data(), (int)s.size() ); }
}  // namespace study

// `settings`: the text of its settings file, or null when it has none or none can be read.
static SimView sim_view( Arena *a, Str text, const Str *settings )
{
    using namespace study;
    SimView out = {};
    const string t = edit::text_of( text );
    const Sim s = parse_sim( "simulation", t );
    auto first = [&]( const string& log ) { const std::vector<string> p = problems_of( log ); return p.empty() ? string( "It does not read." ) : p[0]; };
    if ( !s.ok ) { out.why = put( a, first( s.log ) ); return out; }
    out.ok = true;
    out.name = put( a, s.file->name );
    auto picks = [&]( const se::ast::RecordBlock& b, bool in_settings )
    {
        for ( const se::ast::RecordItem& i : b.items )
            if ( i.kind == se::ast::RecordItem::Kind::Clear ) out.picks = {};
            else if ( i.kind == se::ast::RecordItem::Kind::Add || i.kind == se::ast::RecordItem::Kind::Remove )
                push( a, &out.picks, SimPick{ put( a, i.path.str() ), i.kind == se::ast::RecordItem::Kind::Remove, in_settings } );
    };
    for ( const se::ast::SimEntry& e : s.file->entries )
    {
        if ( e.key == "root" )
        {
            out.root = put( a, e.root.str() );
            for ( const se::ast::Binding& b : e.bindings ) push( a, &out.values, SimValue{ put( a, b.name ), put( a, value_at( t, b.loc.offset, '=' ) ), true, b.detach, (int)b.loc.line } );
        }
        if ( e.key == "step" )     out.step = put( a, value_at( t, e.key_loc.offset, ':' ) );
        if ( e.key == "duration" ) out.duration = put( a, value_at( t, e.key_loc.offset, ':' ) );
        if ( e.key == "solver" )   out.solver = put( a, e.word );
        if ( e.key == "settings" ) out.settings = put( a, e.text );
        if ( e.key == "record" )   picks( e.record, false );
    }
    if ( !out.solver.n ) out.solver = str( "rk4" );
    if ( !settings ) return out;
    const string st = edit::text_of( *settings );
    const Settings f = parse_settings( "settings", st );
    if ( !f.ok ) { out.why = put( a, first( f.log ) ); return out; }
    for ( const se::ast::Override& o : f.file->overrides ) push( a, &out.values, SimValue{ put( a, o.path.str() ), put( a, value_at( st, o.path.loc.offset, '=' ) ), false, o.detach, (int)o.path.loc.line } );
    for ( const se::ast::RecordBlock& b : f.file->records ) picks( b, true );
    return out;
}

// ─── Changing ────────────────────────────────────────────────────────────────

// `step`, `duration`, `solver` or `settings`, which is written with its quotes. It is added after
// the last of them when it is not there; an empty one is taken out.
static bool edit_sim_entry( Arena *a, Str text, const char *key, Str value, Str *out )
{
    using namespace study;
    string t = edit::text_of( text ), say = edit::text_of( value );
    const Sim s = parse_sim( "simulation", t );
    if ( !s.ok || !edit::one_line( say ) ) return false;
    const se::ast::SimEntry *had = entry( *s.file, key );
    if ( had && say.empty() ) t = edit::drop_statement( t, had->key_loc.offset );
    else if ( had ) { const Span at = value_span( t, had->key_loc.offset, ':' ); t.replace( at.from, at.to - at.from, say ); }
    else
    {
        const se::ast::SimEntry *after = nullptr;
        for ( const se::ast::SimEntry& e : s.file->entries ) if ( e.kind == se::ast::SimEntry::Kind::Root || e.kind == se::ast::SimEntry::Kind::Value || e.kind == se::ast::SimEntry::Kind::Word ) after = &e;
        if ( !after ) return false;
        size_t end = after->key_loc.offset;
        for ( ; end < t.size() && t[end] != ';'; ) { const size_t past = edit::past_inert( t, end ); end = past != end ? past : t[end] == '{' ? edit::close_of( t, end ) + 1 : end + 1; }
        end = edit::line_end( t, end );
        const string nl = edit::newline_of( t );
        t.insert( end, nl + edit::indent_at( t, after->key_loc.offset ) + key + ": " + say + ";" + nl );
    }
    const Sim q = parse_sim( "simulation", t );
    return q.ok && only_differs( facts( *s.file ), facts( *q.file ), string( key ) + " ", say.empty() ? 0 : 1 ) && edit::keep( a, t, out );
}
// The node it runs, when that gets another name.
static bool edit_sim_root( Arena *a, Str text, Str root, Str *out )
{
    using namespace study;
    string t = edit::text_of( text );
    const Sim s = parse_sim( "simulation", t );
    const se::ast::SimEntry *e = s.ok ? entry( *s.file, "root" ) : nullptr;
    const string was = e ? e->root.str() : "";
    if ( !e || t.compare( e->root.loc.offset, was.size(), was ) ) return false;
    t.replace( e->root.loc.offset, was.size(), edit::text_of( root ) );
    const Sim q = parse_sim( "simulation", t );
    return q.ok && only_differs( facts( *s.file ), facts( *q.file ), "root ", 1 ) && edit::keep( a, t, out );
}
// The simulation itself, for a file that gets its name.
static bool edit_sim_name( Arena *a, Str text, Str name, Str *out )
{
    using namespace study;
    string t = edit::text_of( text );
    const Sim s = parse_sim( "simulation", t );
    if ( !s.ok || !edit::is_name( edit::text_of( name ) ) ) return false;
    const size_t word = t.find( "sim", edit::find_mark( t, 0, 's' ) ), at = word == string::npos ? word : t.find( s.file->name, word + 3 );
    if ( at == string::npos ) return false;
    t.replace( at, s.file->name.size(), edit::text_of( name ) );
    const Sim q = parse_sim( "simulation", t );
    return q.ok && q.file->name == edit::text_of( name ) && only_differs( facts( *s.file ), facts( *q.file ), "name ", 1 ) && edit::keep( a, t, out );
}

// A value given for the run: another one, one more, or with an empty `value` one less. `detach`
// says that it cuts the setting off from what it follows, which the language wants to see written.
static bool edit_run_value( Arena *a, Str text, bool in_root, Str path, Str value, bool detach, Str *out )
{
    using namespace study;
    string t = edit::text_of( text ), of = edit::text_of( path ), say = edit::text_of( value );
    if ( !edit::one_line( say ) ) return false;
    const string nl = edit::newline_of( t ), mine = "set " + of + " = ";
    size_t at = string::npos, begin = 0, last = string::npos;
    std::vector<string> was;
    if ( in_root )
    {
        const Sim s = parse_sim( "simulation", t );
        const se::ast::SimEntry *e = s.ok ? entry( *s.file, "root" ) : nullptr;
        if ( !e ) return false;
        for ( const se::ast::Binding& b : e->bindings ) if ( b.name == of ) { at = b.loc.offset; begin = at; }
        if ( at == string::npos ) return false;             // new ones go in the settings file
        was = facts( *s.file );
    }
    else
    {
        const Settings s = parse_settings( "settings", t );
        if ( !s.ok ) return false;
        for ( const se::ast::Override& o : s.file->overrides ) { last = o.path.loc.offset; if ( o.path.str() == of ) at = last; }       // the last one counts
        was = facts( *s.file );
        begin = at;
    }
    if ( at != string::npos )
    {
        // Back over `detach`, which is written in front of the path.
        size_t w = at;
        while ( w > 0 && ( t[w - 1] == ' ' || t[w - 1] == '\t' ) ) --w;
        if ( w >= 6 && !t.compare( w - 6, 6, "detach" ) && ( w == 6 || !isalnum( (unsigned char)t[w - 7] ) ) ) begin = w - 6;
        else if ( !t.compare( at, 7, "detach " ) && of.compare( 0, 6, "detach" ) ) begin = at;
    }
    const int before = (int)std::count_if( was.begin(), was.end(), [&]( const string& f ) { return !f.compare( 0, mine.size(), mine ); } );
    if ( say.empty() )
    {
        if ( at == string::npos ) return false;
        t = edit::drop_statement( t, begin );
    }
    else if ( at != string::npos )
    {
        const Span v = value_span( t, at, '=' );
        t.replace( v.from, v.to - v.from, say );
        const bool has = !t.compare( begin, 7, "detach " ) && begin < at;
        if ( detach && !has ) t.insert( at, "detach " );
        if ( !detach && has ) t.erase( begin, at - begin );
    }
    else
    {
        // Below the last value, or at the end of what there is.
        size_t end = last == string::npos ? t.size() : edit::line_end( t, edit::find_mark( t, last, ';' ) );
        string line = ( detach ? "detach " : "" ) + of + " = " + say + ";" + nl;
        if ( end > 0 && t[end - 1] != '\n' ) line = nl + line;
        t.insert( end, line );
    }
    std::vector<string> now;
    if ( in_root ) { const Sim q = parse_sim( "simulation", t ); if ( !q.ok ) return false; now = facts( *q.file ); }
    else           { const Settings q = parse_settings( "settings", t ); if ( !q.ok ) return false; now = facts( *q.file ); }
    const int after = say.empty() ? before - 1 : max_of( before, 1 );
    return only_differs( was, now, mine, after ) && edit::keep( a, t, out );
}

// One more channel to record, or one that is not any more, by its line in the `.sim` file.
static bool edit_pick( Arena *a, Str text, Str path, bool add, Str *out )
{
    using namespace study;
    string t = edit::text_of( text ), of = edit::text_of( path );
    const Sim s = parse_sim( "simulation", t );
    if ( !s.ok || !edit::one_line( of ) ) return false;
    const se::ast::SimEntry *e = entry( *s.file, "record" );
    const string nl = edit::newline_of( t ), mine = "pick " + of;
    size_t last = string::npos, had = string::npos;
    if ( e ) for ( const se::ast::RecordItem& i : e->record.items ) { last = i.loc.offset; if ( i.kind == se::ast::RecordItem::Kind::Add && i.path.str() == of ) had = i.path.loc.offset; }
    auto same = [&]( const std::vector<string>& f ) { return (int)std::count( f.begin(), f.end(), mine ); };
    if ( add == ( had != string::npos ) ) return false;
    if ( !add ) t = edit::drop_statement( t, had );
    else if ( !e )
    {
        const size_t close = t.rfind( '}' );
        t.insert( edit::line_start( t, close ), nl + "    record: {" + nl + "        " + of + ";" + nl + "    }" + nl );
    }
    else
    {
        const size_t open = edit::find_mark( t, e->key_loc.offset, '{' ), close = edit::close_of( t, open ), line = edit::line_start( t, close );
        const string in = last != string::npos ? edit::indent_at( t, last ) : edit::indent_at( t, e->key_loc.offset ) + "    ";
        if ( edit::blank( t, line, close ) && line > open ) t.insert( line, in + of + ";" + nl );
        else t.insert( close, " " + of + "; " );
    }
    const Sim q = parse_sim( "simulation", t );
    if ( !q.ok ) return false;
    std::vector<string> was = facts( *s.file ), now = facts( *q.file );
    if ( same( now ) != ( add ? 1 : same( was ) - 1 ) ) return false;
    was.erase( std::remove( was.begin(), was.end(), mine ), was.end() );
    now.erase( std::remove( now.begin(), now.end(), mine ), now.end() );
    return was == now && edit::keep( a, t, out );
}

// ─── Putting the model together ──────────────────────────────────────────────

namespace study
{
struct Copies
{
    Array<WorkText> list;
    bool get( const string& of, string& to ) const
    {
        for ( int i = 0; i < list.count; ++i )
            if ( os_same_path( list[i].path.p, of.c_str() ) ) { to.assign( list[i].text.p, list[i].text.n ); return true; }
        return false;
    }
    bool has( const string& path ) const { string s; std::error_code ec; return get( path, s ) || fs::is_regular_file( fs::u8path( path ), ec ); }
};
static string dir_of( const string& path ) { const size_t slash = path.find_last_of( "/\\" ); return slash == string::npos ? "." : path.substr( 0, slash ); }
static string beside( const string& path, const string& name ) { return fs::u8path( name ).is_absolute() ? name : fs::u8path( dir_of( path ) + "/" + name ).lexically_normal().generic_u8string(); }

// Where the packages of a simulation begin: what the nearest `se.roots` lists, or else the first
// folder at or above it that has the node it runs. Then the library, unless it is frozen with its own.
static std::vector<string> roots( const string& sim, const string& root, const char *stdlib, const Copies& copies, string *file )
{
    string rel = root;
    std::replace( rel.begin(), rel.end(), '.', '/' );
    rel += ".se";
    const RootList list = roots_near( dir_of( sim ) );
    std::vector<string> out = list.dirs;
    for ( fs::path at = fs::u8path( dir_of( sim ) ); out.empty(); at = at.parent_path() )
    {
        if ( copies.has( at.generic_u8string() + "/" + rel ) ) out.push_back( at.generic_u8string() );
        if ( !at.has_relative_path() ) break;
    }
    if ( stdlib && *stdlib && !list.frozen ) add_root( &out, stdlib );
    file->clear();
    for ( const string& r : out ) if ( file->empty() && copies.has( r + "/" + rel ) ) *file = r + "/" + rel;
    return out;
}

// One simulation as the compiler has it. Its parts point into each other, so it stays where it is.
struct Whole
{
    std::ostringstream log;
    se::Diagnostics diag{ log, false, 50 };
    se::Source src;
    std::unique_ptr<se::ast::SimFile> sim;
    std::unique_ptr<se::Resolver> resolver;
    std::unique_ptr<se::Elaborator> elaborator;
    se::Model model;
    string root_file;
    bool ok = false;

    // `plain`: as it is without the values given for the run.
    Whole( const string& path, const string& text, const char *stdlib, const Copies& copies, bool plain ) : src( path, text )
    {
        sim = se::Parser( src, diag ).parse_sim_file();
        if ( diag.error_count() || !sim ) return;
        const se::ast::SimEntry *root = entry( *sim, "root" );
        if ( !root ) { diag.error( "SE0262", src, sim->loc, "the simulation has no `root:`" ); return; }
        if ( plain )
            for ( size_t i = sim->entries.size(); i-- > 0; )
            {
                if ( sim->entries[i].key == "settings" ) { sim->entries.erase( sim->entries.begin() + i ); continue; }
                sim->entries[i].bindings.clear();
            }
        const std::vector<string> at = roots( path, entry( *sim, "root" )->root.str(), stdlib, copies, &root_file );
        resolver = std::make_unique<se::Resolver>( diag, at );
        resolver->use_working_copies( [&copies]( const string& of, string& to ) { return copies.get( of, to ); } );
        elaborator = std::make_unique<se::Elaborator>( diag, *resolver );
        ok = elaborator->run( *sim, src, dir_of( path ), model ) && ( plain || se::schedule( diag, model ) ) && !diag.error_count();
    }
};

static bool is_plain( const se::ast::Expr *e )      // nothing in it that another setting could move
{
    if ( !e ) return true;
    if ( e->kind == se::ast::Expr::Kind::Param ) return false;
    for ( const se::ast::ExprPtr& p : e->args ) if ( !is_plain( p.get() ) ) return false;
    return is_plain( e->lhs.get() ) && is_plain( e->rhs.get() );
}
// What a file says that the generated code is made of: all but the comments and places of a
// composite, and all but the plain values of settings, which a program that is there can be given.
static string essence( const se::FileInfo& f )
{
    const string& t = f.src->text();
    struct Cut { size_t from, to; string with; };
    std::vector<Cut> cuts;
    bool code = false;
    for ( const se::ast::NodeDef& n : f.ast->nodes )
    {
        code = code || n.has_code();
        for ( const se::ast::SettingDecl& s : n.settings )
            if ( s.default_value && is_plain( s.default_value.get() ) ) { const Span v = value_span( t, s.loc.offset, '=' ); cuts.push_back( { v.from, v.to, "#" } ); }
        if ( n.sec_layout.present ) cuts.push_back( { n.sec_layout.loc.offset, (size_t)n.layout.close.offset + 1, "" } );
        if ( !n.sec_structure.present ) continue;
        string say = "structure{";
        for ( const se::ast::Instance& i : n.structure.instances )
        {
            say += i.name + ":" + i.definition.str() + "(";
            for ( const se::ast::UnitPtr& u : i.unit_args ) say += se::unit_to_string( u.get() ) + ",";
            say += "){";
            for ( const se::ast::Binding& b : i.bindings ) if ( !is_plain( b.value.get() ) ) say += b.name + "=" + se::expr_to_string( b.value.get() ) + ";";
            say += "}";
        }
        for ( const se::ast::Wire& w : n.structure.wires )
            for ( const se::ast::Endpoint& e : w.dests ) say += w.source.str() + ( w.source.unit ? se::unit_to_string( w.source.unit.get() ) : "" ) + "-->" + e.str() + ";";
        const size_t open = edit::find_mark( t, n.sec_structure.loc.offset, '{' );
        cuts.push_back( { n.sec_structure.loc.offset, edit::close_of( t, open ) + 1, say + "}" } );
    }
    std::sort( cuts.begin(), cuts.end(), []( const Cut& a, const Cut& b ) { return a.from < b.from; } );
    string out;
    size_t at = 0;
    auto copy = [&]( size_t to )
    {
        if ( code ) { out.append( t, at, to - at ); at = to; return; }          // C++ is taken as it is
        while ( at < to )
        {
            const size_t past = edit::past_inert( t, at );
            if ( past != at && t[at] == '"' ) out.append( t, at, past - at );
            if ( past != at ) { at = past; continue; }
            if ( !isspace( (unsigned char)t[at] ) ) out += t[at];
            else if ( !out.empty() && out.back() != ' ' ) out += ' ';
            ++at;
        }
    };
    for ( const Cut& c : cuts ) { if ( c.from < at ) continue; copy( c.from ); out += c.with; at = c.to; }
    copy( t.size() );
    return out;
}

static string number( double v ) { char s[64]; snprintf( s, sizeof s, "%.17g", v ); return s; }
// To be read: a float's worth of digits says 9.80665 and not 9.8066499999999994.
static string short_number( double v ) { char s[64]; snprintf( s, sizeof s, "%.10g", v ); return s; }
static string slot_text( const se::SettingSlot& s )
{
    if ( s.is_text ) return se::ast::string_literal( s.text );
    if ( s.enm ) { const auto *e = s.enm->find( (long)s.value ); return e ? e->name : number( s.value ); }
    return short_number( s.value );
}
static string state_text( const se::StateSlot& s )
{
    if ( s.enm ) { const auto *e = s.enm->find( (long)s.initial ); return e ? e->name : number( s.initial ); }
    return short_number( s.initial );
}
static string enum_name( const se::EnumInfo *e ) { return e->fq.substr( e->fq.rfind( '.' ) + 1 ); }
static string join( const string& a, const string& b ) { return a.empty() ? b : a + "." + b; }

// The C++ that a model brings along and that no `.se` file shows: what is in its folders of headers,
// and the library files it links. Another size or time of any of them is another program.
static u64 own_files( const se::Model& m )
{
    u64 all = 0;
    int seen = 0;
    auto add = [&]( const fs::directory_entry& e )
    {
        std::error_code ec;
        const string s = e.path().generic_u8string() + " " + std::to_string( e.file_size( ec ) ) + " " + std::to_string( e.last_write_time( ec ).time_since_epoch().count() );
        all += hash_bytes( s.data(), s.size() );        // a sum, as the order they come in is the system's
    };
    for ( const se::ast::BuildStmt& b : m.program->build )
    {
        std::error_code ec;
        if ( !b.when.empty() && b.when != OS_PLATFORM ) continue;
        if ( b.primitive == "link" && se::link_is_file( b.argument ) ) add( fs::directory_entry( fs::u8path( se::link_argument( b.argument, string( OS_PLATFORM ) == "windows" ) ), ec ) );
        if ( b.primitive != "include_dir" ) continue;
        for ( fs::recursive_directory_iterator it( fs::u8path( b.argument ), fs::directory_options::skip_permission_denied, ec ), end; !ec && it != end && ++seen < 20000; it.increment( ec ) )
        {
            std::error_code is;
            if ( it->is_regular_file( is ) ) add( *it );
        }
    }
    return all;
}

// Puts the settings in the order the panel lists them in. `under`: 0 for one that follows another, else -1.
static void arrange( SimCheck *out, std::vector<int>& under )
{
    const Array<SimSlot>& slots = out->slots;
    std::map<string, int> at;
    for ( int i = 0; i < slots.count; ++i ) at[slots[i].path.p] = i;
    std::vector<std::vector<int>> kids( slots.count );
    std::vector<string> owners;
    std::map<string, std::vector<int>> of, starts;
    for ( int i = 1; i < slots.count; ++i )             // the first is the duration, which has its own place
    {
        const string owner = slots[i].owner.p, follows = slots[i].follows.n ? slots[i].follows.p : "";
        const auto to = under[i] < 0 ? at.end() : at.find( follows.substr( 0, follows.find_first_of( " ," ) ) );
        if ( to != at.end() ) { kids[to->second].push_back( i ); continue; }
        if ( !of.count( owner ) && !starts.count( owner ) ) owners.push_back( owner );
        ( slots[i].state ? starts : of )[owner].push_back( i );
        out->settable += !slots[i].state;
    }
    std::function<void( int, int, const string& )> add = [&]( int i, int depth, const string& owner )
    {
        const int row = out->rows.count;
        push( &out->arena, &out->rows, SimRow{ i, depth, 0, put( &out->arena, owner ) } );
        for ( int k : kids[i] ) add( k, depth + 1, owner );
        out->rows[row].kids = out->rows.count - row - 1;
    };
    for ( const string& owner : owners )
    {
        for ( int i : of[owner] ) add( i, 0, owner );
        if ( starts[owner].empty() ) continue;
        const int row = out->rows.count;
        push( &out->arena, &out->rows, SimRow{ -1, 0, 0, put( &out->arena, owner ) } );
        for ( int i : starts[owner] ) add( i, 1, owner );
        out->rows[row].kids = out->rows.count - row - 1;
    }
}

// Everything about it that the panel shows, and what tells one program from another.
static void describe( const Whole& w, const Whole& plain, SimCheck *out )
{
    Arena *a = &out->arena;
    const se::Model& m = w.model;
    std::map<string, std::pair<string, string>> model;
    if ( plain.ok )
    {
        for ( const se::SettingSlot& s : plain.model.settings ) model[s.path] = { slot_text( s ), s.given_in };
        for ( const se::Leaf& l : plain.model.leaves ) for ( const se::StateSlot& s : l.states ) model[join( l.path, s.name )] = { state_text( s ), s.given_in };
        model["sim.duration"] = { short_number( plain.model.duration ), "" };
    }
    auto was = [&]( const string& path ) { auto at = model.find( path ); return at == model.end() ? Str{} : put( a, at->second.first ); };
    auto was_in = [&]( const string& path ) { auto at = model.find( path ); return at == model.end() ? Str{} : put( a, at->second.second ); };
    std::vector<int> under{ -1 };           // for each slot, the one it follows
    string orders, links, fixed = m.solver + " " + number( m.step ) + " " + entry( *w.sim, "root" )->root.str() + "\n";
    push( a, &out->slots, SimSlot{ str( "sim.duration" ), str( "s" ), put( a, short_number( m.duration ) ), was( "sim.duration" ) } );
    auto order = [&]( bool cut, bool text, const string& path, const string& value ) { orders += string( text ? "t" : cut ? "d" : "v" ) + " " + path + " " + value + "\n"; };
    for ( const se::SettingSlot& s : m.settings )
    {
        const string text = slot_text( s ), unit = s.is_text || s.enm ? "" : s.unit.str();
        push( a, &out->slots, SimSlot{ put( a, s.path ), put( a, unit == "-" ? "" : unit ), put( a, text ), was( s.path ), put( a, s.link ), s.linked, s.structural, false, put( a, s.owner ), put( a, s.given_in ), was_in( s.path ), put( a, s.placed_in ) } );
        under.push_back( s.linked && !s.preset ? 0 : -1 );
        if ( s.structural ) { fixed += s.path + "=" + text + "\n"; continue; }
        if ( s.linked ) links += s.path + "\n";
        if ( s.linked && !s.preset ) continue;
        string plain_text = s.text;
        if ( s.is_text && plain_text.find_first_of( "\r\n" ) != string::npos ) { fixed += s.path + "=" + text + "\n"; continue; }
        order( s.linked, s.is_text, s.path, s.is_text ? plain_text : number( s.value ) );
    }
    for ( const se::Leaf& l : m.leaves )
        for ( const se::StateSlot& s : l.states )
        {
            const string path = join( l.path, s.name ), unit = s.enm ? "" : s.unit.str();
            if ( s.linked ) links += path + "\n";
            if ( s.extent.present )
            {
                for ( const se::StateSlot::ElementIC& e : s.element_ic ) links += path + "[" + std::to_string( e.index ) + "]=" + number( e.value ) + "\n";
                links += path + "=" + ( s.linked && !s.preset ? "" : number( s.initial ) ) + "\n";
                continue;
            }
            push( a, &out->slots, SimSlot{ put( a, path ), put( a, unit == "-" ? "" : unit ), put( a, state_text( s ) ), was( path ), put( a, s.link ), s.linked, false, true, put( a, l.path ), put( a, s.given_in ), was_in( path ), put( a, s.placed_in ) } );
            under.push_back( s.linked && !s.preset ? 0 : -1 );
            if ( !s.linked || s.preset ) order( s.linked, false, path, number( s.initial ) );
        }
    arrange( out, under );
    orders += "v sim.duration " + number( m.duration ) + "\n";
    // The rest goes in as a settings source, where `clear` starts each list afresh.
    string rest = "inputs { clear; file = " + se::ast::string_literal( m.inputs.file ) + ";";
    for ( const string& h : m.inputs.holds ) rest += " hold " + h + ";";
    orders += "s " + rest + " }\n";
    for ( const se::RecordedSignal& s : m.record.signals )
    {
        if ( s.text || !s.label.empty() ) { push( a, &out->notes, put( a, s.path + " is text, so there is no curve of it." ) ); continue; }
        push( a, &out->picked, put( a, s.path ) );
        orders += "c " + s.path + "\n";
        orders += "u " + ( s.enm ? enum_name( s.enm ) : s.unit.str() ) + "\n";
    }
    orders += "n " + std::to_string( m.record.every ) + "\n";
    if ( m.record.signals.empty() ) push( a, &out->notes, str( "Nothing is recorded, so a run has no curves to show." ) );
    for ( const se::Channel& c : m.channels )
        if ( !c.array && !c.sig.text && c.sig.label.empty() ) push( a, &out->channels, SimChannel{ put( a, c.path ), put( a, c.sig.enm ? enum_name( c.sig.enm ) : c.sig.unit.str() ) } );
    if ( m.inputs.file.empty() )
        for ( const se::BoundaryIn& b : m.boundary_in ) push( a, &out->notes, put( a, "Nothing drives the input " + b.path + ", so it stays at 0." ) );
    fixed += std::to_string( own_files( m ) );
    std::vector<string> files;
    for ( const std::unique_ptr<se::FileInfo>& f : m.program->files ) if ( f->src && f->ast ) files.push_back( f->path + "\n" + essence( *f ) );
    std::sort( files.begin(), files.end() );
    out->shape = hash_bytes( fixed.data(), fixed.size() );
    for ( const string& f : files ) out->shape = hash_bytes( f.data(), f.size(), out->shape );
    out->links = hash_bytes( links.data(), links.size() );
    out->orders = put( a, orders );
}

// The simulations of a project: the `.sim` files in the folder and below.
template <typename F> static void each_sim( const string& dir, F&& fn )
{
    std::error_code ec;
    int seen = 0;
    for ( fs::recursive_directory_iterator it( fs::u8path( dir ), fs::directory_options::skip_permission_denied, ec ), end; !ec && it != end && ++seen < 20000; it.increment( ec ) )
    {
        const string name = it->path().filename().u8string();
        if ( it->is_directory( ec ) && ( name == "build" || name[0] == '.' ) ) { it.disable_recursion_pending(); continue; }
        if ( it->path().extension() == ".sim" ) fn( it->path().generic_u8string() );
    }
}
}  // namespace study

// What the compiler makes of the simulation at `path`. `emit_to`: also writes its program there,
// as `model.cpp` and the files that go with it, unless it is the one that is there already.
struct Built { u64 shape, links; };
struct BuildNeeds { Arena arena; Array<Str> flags, links; };      // its own, since they outlive the check
static SimCheck *sim_check( const char *path, const char *stdlib, Array<WorkText> list, const char *emit_to, const Built *have, BuildNeeds *needs, bool *emitted )
{
    using namespace study;
    SimCheck *out = (SimCheck *)calloc( 1, sizeof( SimCheck ) );
    Arena *a = &out->arena;
    const Copies copies = { list };
    string text;
    if ( emitted ) *emitted = false;
    if ( !copies.get( path, text ) ) { push( a, &out->problems, str( "The file can't be read." ) ); return out; }
    Whole w( path, text, stdlib, copies, false ), plain( path, text, stdlib, copies, true );
    out->root_path = put( a, w.root_file );
    out->ok = w.ok;
    out->log = put( a, w.log.str() );
    for ( const string& p : problems_of( w.log.str() ) ) push( a, &out->problems, put( a, p ) );
    if ( !w.ok && !out->problems.count ) push( a, &out->problems, str( "It can't be put together. The Log says why." ) );
    if ( const se::ast::SimEntry *s = w.sim ? entry( *w.sim, "settings" ) : nullptr )
    {
        const string mine = beside( path, s->text );
        each_sim( dir_of( path ), [&]( const string& other )
        {
            string t, error;
            se::Source src;
            if ( !copies.get( other, t ) ) { if ( !se::Source::load( other, src, error ) ) return; t = src.text(); }
            const Sim o = parse_sim( other, t );
            const se::ast::SimEntry *e = o.file ? entry( *o.file, "settings" ) : nullptr;
            out->shared_by += e && os_same_path( beside( other, e->text ).c_str(), mine.c_str() );
        } );
    }
    if ( !w.ok ) return out;
    describe( w, plain, out );
    if ( !emit_to || ( have && have->shape == out->shape && have->links == out->links ) ) return out;
    se::EmitOptions opt;
    opt.out_dir = emit_to;
    opt.stem = "model";
    opt.write_main = opt.write_build = opt.topology_html = opt.topology_mermaid = false;
    opt.quiet = true;
    if ( !se::emit( w.diag, w.model, opt ) ) { out->ok = false; push( a, &out->problems, put( a, string( "Can't write to " ) + emit_to ) ); return out; }
    *emitted = true;
    for ( const se::ast::BuildStmt& b : w.model.program->build )
    {
        if ( !b.when.empty() && b.when != OS_PLATFORM ) continue;
        if ( b.primitive == "link" )             push( &needs->arena, &needs->links, os_quoted( &needs->arena, se::link_argument( b.argument, string( OS_PLATFORM ) == "windows" ).c_str() ) );
        else if ( b.primitive == "include_dir" ) push( &needs->arena, &needs->flags, str_fmt( &needs->arena, "-I%s", os_quoted( &needs->arena, b.argument.c_str() ).p ) );
        else if ( b.primitive == "define" )      push( &needs->arena, &needs->flags, put( &needs->arena, "-D" + b.argument ) );
        else if ( b.primitive == "cflag" )       push( &needs->arena, &needs->flags, put( &needs->arena, b.argument ) );
    }
    return out;
}
// Its whole program in the folder `dir`, with a main and the scripts that build it, as `sec --emit`
// writes them. `inputs`: the file it will read, if there is one.
static bool sim_write( const char *path, const char *stdlib, Array<WorkText> list, const char *dir, std::string *name, std::string *inputs, std::string *why, std::string *log )
{
    using namespace study;
    const Copies copies = { list };
    string text;
    if ( !copies.get( path, text ) ) { *why = "The simulation can't be read."; return false; }
    Whole w( path, text, stdlib, copies, false );
    se::EmitOptions opt;
    opt.out_dir = dir;
    opt.topology_html = opt.topology_mermaid = false;
    opt.quiet = true;
    const bool ok = w.ok && se::emit( w.diag, w.model, opt );
    *log = w.log.str();
    if ( !ok )
    {
        const std::vector<string> problems = problems_of( *log );
        *why = !problems.empty() ? problems[0] : w.ok ? string( "Can't write to " ) + dir : "It can't be put together. The Log says why.";
        return false;
    }
    *name = w.model.name;
    *inputs = w.model.inputs.file;
    return true;
}
static void check_free( SimCheck *c ) { if ( c ) { arena_free( &c->arena ); free( c ); } }

// The simulations below a folder that run the node `root`.
static Array<Str> sims_of( Arena *a, const char *dir, Str root )
{
    using namespace study;
    Array<Str> out = {};
    each_sim( dir, [&]( const string& path )
    {
        se::Source src;
        string error;
        if ( !se::Source::load( path, src, error ) ) return;
        const Sim s = parse_sim( path, src.text() );
        const se::ast::SimEntry *e = s.file ? entry( *s.file, "root" ) : nullptr;
        if ( e && e->root.str() == edit::text_of( root ) ) push( a, &out, put( a, path ) );
    } );
    return out;
}
// The file of the node that a simulation runs, or an empty string when no folder has it.
static Str sim_root_file( Arena *a, const char *path, Str root, const char *stdlib, Array<WorkText> list )
{
    study::string file;
    study::roots( path, edit::text_of( root ), stdlib, study::Copies{ list }, &file );
    return study::put( a, file );
}
