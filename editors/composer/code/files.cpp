#pragma once
// The files being worked on. Each open one has a working copy, with its own unsaved changes
// and its own history, which stay while the reader goes elsewhere and comes back. Nothing
// reaches the disk but through file_save.
#include "edit.cpp"
#include "os.h"

enum EditKind { EDIT_MOVE, EDIT_MODEL, EDIT_RESET_LAYOUT, EDIT_OUTSIDE, EDIT_KEEP_MINE, EDIT_USE_FILE };
struct Edit                     // one step of a history: what was done, and the text without it
{
    EditKind kind;
    Array<Move> moves;          // EDIT_MOVE: what was asked for, so that it could be done to another text
    Str text;
    Str what;                   // EDIT_MODEL: in words, after "undo"
    struct WorkFile *made;      // EDIT_MODEL: the file of a new leaf, which came with it
    u64 when;                   // counts up over all files, so that undo takes back the last thing done
};
struct WorkFile
{
    Str   path;
    Arena arena;                // every text of the history, for as long as the program runs
    bool  untitled;             // there is no file yet. `path` is where it would be in the project it was made in
    Str   beside;               // and the folder to offer when it gets one
    bool  unwritten;            // it is to be a file at `path`, and is not one yet
    bool  bom;                  // the file begins with a byte order mark, which `text` leaves out
    Str   text;                 // the working copy
    Str   saved;                // what the file held when it was last read or written
    Str   theirs;               // and what it holds now, while the two have to be settled
    bool  conflict;
    u64   stamp;
    Array<Edit> undo, redo;
    WorkFile *next;
};
static WorkFile *g_files;
static u64 g_edits;

static bool file_dirty( const WorkFile *f ) { return !str_eq( f->text, f->saved ); }

static bool file_read( WorkFile *f, Str *out )
{
    u64 stamp = os_file_stamp( f->path.p );     // before reading: a save in between is noticed later
    Str s;
    if ( !stamp || !os_read_file( &f->arena, f->path.p, &s ) ) return false;
    bool bom = s.n >= 3 && !memcmp( s.p, "\xef\xbb\xbf", 3 );
    if ( bom ) s = { s.p + 3, s.n - 3 };
    f->bom = bom;
    f->stamp = stamp;
    *out = s;
    return true;
}
static WorkFile *file_named( const char *path )
{
    for ( WorkFile *f = g_files; f; f = f->next ) if ( os_same_path( f->path.p, path ) ) return f;
    return nullptr;
}
// The working copy of a file, read from the disk the first time. Null when it cannot be read.
static WorkFile *file_open( const char *path )
{
    if ( WorkFile *f = file_named( path ) ) return f;
    WorkFile *f = (WorkFile *)calloc( 1, sizeof( WorkFile ) );
    f->path = str_copy( &f->arena, path, (int)strlen( path ) );
    if ( !file_read( f, &f->text ) ) { arena_free( &f->arena ); free( f ); return nullptr; }
    f->saved = f->text;
    f->next = g_files;
    return g_files = f;
}

// One with no file, which is as good as saved until something is changed.
static WorkFile *file_new( const char *path, const char *beside, Str text )
{
    WorkFile *f = (WorkFile *)calloc( 1, sizeof( WorkFile ) );
    f->untitled = true;
    f->path   = str_copy( &f->arena, path, (int)strlen( path ) );
    f->beside = str_copy( &f->arena, beside, (int)strlen( beside ) );
    f->text   = f->saved = str_copy( &f->arena, text.p, text.n );
    f->next = g_files;
    return g_files = f;
}

// One that will be a file at `path` when it is saved, and is not saved yet.
static WorkFile *file_make( const char *path, Str text )
{
    WorkFile *f = file_new( path, "", text );
    f->untitled = false;
    f->unwritten = true;
    f->saved = {};
    return f;
}
// Out of the list, as if it had never been made. The history that made it can put it back.
static void file_drop( WorkFile *f )
{
    for ( WorkFile **at = &g_files; *at; at = &( *at )->next ) if ( *at == f ) { *at = f->next; f->next = nullptr; return; }
}
// The text of every open file, with `text` in place of that of `but`.
static Array<WorkText> open_texts( Arena *a, const WorkFile *but = nullptr, Str text = {} )
{
    Array<WorkText> out = {};
    for ( const WorkFile *f = g_files; f; f = f->next ) push( a, &out, WorkText{ str_copy( a, f->path.p, f->path.n ), f == but ? text : f->text, f->unwritten } );
    return out;
}

static void file_change( WorkFile *f, EditKind kind, Str text, Array<Move> moves = {}, Str what = {} )
{
    push( &f->arena, &f->undo, Edit{ kind, moves, f->text, what, nullptr, ++g_edits } );
    f->redo.count = 0;
    f->text = text;
}
// One step back or forward. Each step holds the text on its far side, so the two are the same.
static bool file_step( WorkFile *f, bool back )
{
    Array<Edit> *from = back ? &f->undo : &f->redo, *to = back ? &f->redo : &f->undo;
    if ( !from->count ) return false;
    Edit e = ( *from )[--from->count];
    swap_of( e.text, f->text );
    // A leaf made in this step goes with it, unless it has a file by now or something was done in it.
    if ( WorkFile *m = e.made; m && m->unwritten )
    {
        if ( back && !m->undo.count && !m->redo.count ) file_drop( m );
        if ( !back && !file_named( m->path.p ) && !os_file_stamp( m->path.p ) ) { m->next = g_files; g_files = m; }
    }
    push( &f->arena, to, e );
    return true;
}

// Looks at the disk. True when `text` changed or there is something to settle.
static bool file_check( WorkFile *f, bool force = false )
{
    if ( f->untitled ) return false;
    u64 stamp = os_file_stamp( f->path.p );
    if ( !stamp || ( stamp == f->stamp && !force ) ) return false;
    Str disk;
    if ( !file_read( f, &disk ) ) return false;
    if ( f->conflict ) { f->theirs = disk; return true; }
    if ( str_eq( disk, f->saved ) ) return false;           // touched, not changed
    if ( str_eq( disk, f->text ) ) { f->saved = disk; return true; }
    if ( file_dirty( f ) )
    {
        f->conflict = true;
        f->theirs = disk;
        return true;
    }
    // Nothing of ours is at stake. Still a step in the history, as in any editor.
    file_change( f, EDIT_OUTSIDE, disk );
    f->saved = disk;
    return true;
}
// Whichever is chosen, one step back is the other.
static void file_settle( WorkFile *f, bool mine )
{
    if ( !f->conflict ) return;
    f->conflict = false;
    f->saved = f->theirs;
    if ( mine )
    {
        Str text = f->text;
        f->text = f->theirs;
        file_change( f, EDIT_KEEP_MINE, text );
    }
    else file_change( f, EDIT_USE_FILE, f->theirs );
}

enum SaveResult { SAVE_OK, SAVE_CONFLICT, SAVE_FAILED };
static SaveResult file_save( WorkFile *f )
{
    // Someone may have saved it a moment ago.
    file_check( f, true );
    if ( f->conflict ) return SAVE_CONFLICT;
    if ( !file_dirty( f ) ) return SAVE_OK;
    Arena a = {};
    char *bytes = (char *)arena_push( &a, (size_t)f->text.n + 3 );
    int n = 0;
    if ( f->bom ) { memcpy( bytes, "\xef\xbb\xbf", 3 ); n = 3; }
    memcpy( bytes + n, f->text.p, f->text.n );
    bool ok = os_replace_file( f->path.p, bytes, (size_t)n + f->text.n );
    arena_free( &a );
    if ( !ok ) return SAVE_FAILED;
    f->saved = f->text;
    f->unwritten = false;
    f->stamp = os_file_stamp( f->path.p );
    return SAVE_OK;
}
// Writes an untitled one to its first file, and from then on it is that file's working copy. Its
// history gets the name too, or undo would lead back to a node that is not called what its file is.
static bool file_settle_name( WorkFile *f, const char *path, Str from, Str to, Str package )
{
    Str text;
    Array<Str> steps = {};
    bool all = edit_title( &f->arena, f->text, from, to, package, &text );
    if ( !all ) return false;
    for ( Array<Edit> *list : { &f->undo, &f->redo } )
        for ( int i = 0; i < list->count; ++i ) { Str s = {}; all = all && edit_title( &f->arena, ( *list )[i].text, from, to, package, &s ); push( &f->arena, &steps, s ); }
    if ( !os_replace_file( path, text.p, (size_t)text.n ) ) return false;
    int at = 0;
    for ( Array<Edit> *list : { &f->undo, &f->redo } )
        if ( !all ) list->count = 0;
        else for ( int i = 0; i < list->count; ++i ) ( *list )[i].text = steps[at++];
    f->text = f->saved = text;
    f->path = str_copy( &f->arena, path, (int)strlen( path ) );
    f->stamp = os_file_stamp( path );
    f->untitled = false;
    return true;
}
