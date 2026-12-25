// How a comment is laid out, read a line at a time: nothing new to write, only the habits
// already in the node files. The first paragraph is the summary. After it come paragraphs,
// lists, `TERM   what it means` tables, indented equations, and `# Heading` lines.

enum ProseKind { PROSE_BLANK, PROSE_TEXT, PROSE_HEADING, PROSE_BULLET, PROSE_TERM, PROSE_MORE, PROSE_CODE };

struct ProseLine
{
    ProseKind kind;
    int indent;
    Str text;       // without its indent or marker. PROSE_CODE keeps what is beyond the block's own
    Str term;
};
struct ProseReader
{
    Str       s;
    int       at;
    ProseKind mode;     // what the lines above, back to a blank one, belong to
    int       base;     // and how far in that began
};

static bool prose_next( ProseReader *r, ProseLine *out )
{
    if ( r->at >= r->s.n ) return false;
    const char *p = r->s.p + r->at;
    int n = 0, in = 0;
    while ( r->at + n < r->s.n && p[n] != '\n' ) ++n;
    r->at += n + 1;
    while ( n && ( p[n - 1] == ' ' || p[n - 1] == '\r' ) ) --n;
    while ( in < n && p[in] == ' ' ) ++in;
    *out = { PROSE_TEXT, in, { p + in, n - in }, {} };
    Str t = out->text;
    if ( !t.n ) { out->kind = r->mode = PROSE_BLANK; return true; }
    bool hangs = r->mode == PROSE_BULLET || r->mode == PROSE_TERM;
    if ( hangs && in > r->base ) { out->kind = PROSE_MORE; return true; }
    if ( in < 4 && t.n > 2 && t.p[0] == '#' && t.p[1] == ' ' )
    {
        out->kind = PROSE_HEADING;
        out->text = { t.p + 2, t.n - 2 };
        r->mode = PROSE_BLANK;
        return true;
    }
    // A wrapped sentence can begin a line with a dash; it is a list only when set apart.
    if ( in < 4 && t.n > 2 && ( t.p[0] == '-' || t.p[0] == '*' ) && t.p[1] == ' ' && ( in || r->mode != PROSE_TEXT ) )
    {
        out->kind = PROSE_BULLET;
        out->text = { t.p + 2, t.n - 2 };
    }
    else if ( in >= 2 && in < 4 && r->mode != PROSE_CODE )
    {
        int k = 0, gap = 0;
        while ( k < t.n && t.p[k] != ' ' ) ++k;
        while ( k + gap < t.n && t.p[k + gap] == ' ' ) ++gap;
        out->kind = gap >= 2 ? PROSE_TERM : PROSE_CODE;
        if ( gap >= 2 ) { out->term = { t.p, k }; out->text = { t.p + k + gap, t.n - k - gap }; }
    }
    else if ( in >= 2 ) out->kind = PROSE_CODE;
    if ( out->kind == PROSE_CODE )
    {
        if ( r->mode != PROSE_CODE ) r->base = in;
        int keep = max_of( in - r->base, 0 );
        out->text = { t.p - keep, t.n + keep };
    }
    else r->base = in;
    r->mode = out->kind;
    return true;
}

// The opening paragraph, with an equation it leads up to, and then the rest.
static Str prose_lead( Str doc, Str *rest )
{
    ProseReader r = { doc };
    ProseLine l;
    bool begun = false, ended = false;
    int cut = doc.n;
    for ( int from = 0; prose_next( &r, &l ); from = r.at )
    {
        if ( l.kind == PROSE_BLANK ) { ended |= begun; continue; }
        if ( ended && l.kind != PROSE_CODE ) { cut = from; break; }
        begun = true;
        ended = false;
    }
    *rest = { doc.p + cut, doc.n - cut };
    return { doc.p, cut };
}
