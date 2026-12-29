#pragma once
// The folders that packages are looked for in: what the nearest `se.roots` lists, or in a frozen
// project its `se.frozen` (SPECIFICATION 2.1), read by the same code as sec's. One place for it,
// since a drawing, an edit, a save and a run all depend on it.
#include "os.h"
#include "../../../src/freeze.hpp"

#include <algorithm>
#include <string>
#include <vector>

struct RootList
{
    std::string file;                   // the `se.roots` or `se.frozen`, or empty when there is none
    bool frozen = false;                // it is the second: the installed library is none of them
    std::vector<std::string> dirs;      // absolute, with no / at the end
    std::vector<std::string> copies;    // those of them that a freeze made, which are not to be changed
    std::string wrong;                  // what sec would refuse in it, in words
    std::string warning;                // it was frozen by another version
    u64 stamp = 0;                      // changes when anything here does
};

static std::string dir_text( const std::filesystem::path& dir )
{
    std::string s = dir.lexically_normal().generic_u8string();
    while ( s.size() > 1 && s.back() == '/' && s[s.size() - 2] != ':' ) s.pop_back();
    return s;
}
static bool same_dir( const std::string& a, const std::string& b )
{
    namespace fs = std::filesystem;
    if ( a.empty() || b.empty() ) return false;
    std::error_code ec;
    return a == b || fs::weakly_canonical( fs::u8path( a ), ec ) == fs::weakly_canonical( fs::u8path( b ), ec );
}
// One that is reached twice counts once, in its first place.
static void add_root( std::vector<std::string> *to, const std::string& dir )
{
    for ( const std::string& have : *to ) if ( same_dir( have, dir ) ) return;
    to->push_back( dir );
}
static bool is_inside( const std::string& path, const std::string& dir ) { return path.size() > dir.size() && path[dir.size()] == '/' && !path.compare( 0, dir.size(), dir ); }
// The standard library, or a frozen copy of it. The program finds its own by the same file.
static bool is_stdlib( const std::string& dir ) { return os_file_stamp( ( dir + "/se/math/Sum.se" ).c_str() ) != 0; }

// Of the nearest one at or above `dir`, a folder that need not be there itself.
static RootList roots_near( const std::string& dir )
{
    namespace fs = std::filesystem;
    typedef se::RootsFile::Wrong Wrong;
    RootList out;
    const fs::path file = se::find_roots( fs::u8path( dir ) );
    if ( file.empty() ) return out;
    const se::RootsFile list = se::read_roots( file );
    out.file = file.generic_u8string();
    out.frozen = list.frozen;
    out.warning = se::version_warning( list );
    // One that is frozen again says the same, and its copies are new.
    std::string seen = out.file + "\n" + list.version + "\n" + ( list.frozen ? std::to_string( os_file_stamp( out.file.c_str() ) ) : "" );
    for ( const se::RootsFile::Entry& e : list.roots )
    {
        const std::string to = dir_text( e.dir );
        add_root( &out.dirs, to );
        if ( e.copy ) out.copies.push_back( to );
        seen += "\n" + to;
    }
    for ( const se::RootsFile::Error& e : list.errors )
    {
        out.wrong += out.wrong.empty() ? "" : "; ";
        if ( e.what == Wrong::Unreadable )    out.wrong += "it can't be read";
        if ( e.what == Wrong::Override )      out.wrong += "`override` is not supported yet";
        if ( e.what == Wrong::NoFolder )      out.wrong += "there is no folder \"" + e.text + "\"";
        if ( e.what == Wrong::NotUnderstood ) out.wrong += "\"" + e.text + "\" is not understood";
    }
    out.stamp = (u64)std::hash<std::string>{}( seen + "\n?" + out.wrong ) | 1;
    return out;
}
// Whether `path` is in a copy that a freeze made: those are not to be changed.
static bool in_frozen_copy( const std::string& path )
{
    const size_t slash = path.find_last_of( '/' );
    if ( slash == std::string::npos ) return false;
    for ( const std::string& dir : roots_near( path.substr( 0, slash ) ).copies ) if ( is_inside( path, dir ) ) return true;
    return false;
}
