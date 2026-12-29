#pragma once
// Finding things in the text of a model without reading all of it: past comments and strings, to the
// brace that closes another, and to where a name is used. It reads the C++ in the methods of a
// leaf as well, which sec's parser hands on as it is.
#include <string>
#include <vector>

namespace edit
{
using std::string;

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
    // In C++ a quote can be a character too. After a digit it only parts the digits: 1'000.
    if ( i < t.size() && t[i] == '\'' && !( i && isalnum( (unsigned char)t[i - 1] ) ) )
        for ( size_t e = i + 1; e < t.size() && t[e] != '\n'; ++e ) { if ( t[e] == '\\' ) ++e; else if ( t[e] == '\'' ) return e + 1; }
    return i;
}
static size_t find_mark( const string& t, size_t i, char mark )
{
    while ( i < t.size() && t[i] != mark ) { size_t past = past_inert( t, i ); i = past != i ? past : i + 1; }
    return i;
}

// The brace that closes the one at `open`.
static size_t close_of( const string& t, size_t open )
{
    size_t i = open + 1;
    for ( int depth = 1; i < t.size(); )
    {
        size_t past = past_inert( t, i );
        if ( past != i ) { i = past; continue; }
        depth += t[i] == '{' ? 1 : t[i] == '}' ? -1 : 0;
        if ( !depth ) break;
        ++i;
    }
    return min_of( i, t.size() );
}
// Where `word.name` is written between two places, `param.g` in `2 * param.g.z`: at the name.
static std::vector<size_t> uses_of( const string& t, size_t from, size_t to, const string& word, const string& name )
{
    auto letter = [&]( size_t i ) { return i < t.size() && ( isalnum( (unsigned char)t[i] ) || t[i] == '_' ); };
    const string all = word + "." + name;
    std::vector<size_t> out;
    for ( size_t i = from; i < to; )
    {
        size_t past = past_inert( t, i );
        if ( past != i ) { i = past; continue; }
        if ( !t.compare( i, all.size(), all ) && !letter( i + all.size() ) && ( !i || ( !letter( i - 1 ) && t[i - 1] != '.' ) ) ) out.push_back( i + word.size() + 1 );
        ++i;
    }
    return out;
}
// Where `word` stands by itself, not in front of a member of it: `fill( out )`.
static std::vector<size_t> whole_uses( const string& t, size_t from, size_t to, const string& word )
{
    auto letter = [&]( size_t i ) { return i < t.size() && ( isalnum( (unsigned char)t[i] ) || t[i] == '_' ); };
    std::vector<size_t> out;
    for ( size_t i = from; i < to; )
    {
        const size_t past = past_inert( t, i ), end = i + word.size();
        if ( past != i ) { i = past; continue; }
        if ( !t.compare( i, word.size(), word ) && !letter( end ) && !( end < t.size() && t[end] == '.' ) && ( !i || ( !letter( i - 1 ) && t[i - 1] != '.' ) ) ) out.push_back( i );
        ++i;
    }
    return out;
}
}  // namespace edit
