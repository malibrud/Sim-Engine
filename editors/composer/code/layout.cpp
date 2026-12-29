#pragma once
// Automatic placement, left to right, in the style of Sugiyama: put blocks in columns by
// signal flow, order each column to cross few wires, slide blocks so wires run straight, then
// give every wire its own track in the gaps between columns.
//
// Groups nest, and each is laid out by itself first. From outside, a group is then one large
// block whose ports are the places its wires cross the border. So a wire never runs under a
// block, inside a group or out.
#include "font.cpp"
#include "graph.h"

namespace layout
{
const float NAME_SIZE = 0.68f, TYPE_SIZE = 0.56f, PORT_SIZE = 0.60f, GROUP_SIZE = 0.62f;  // grid units
const float TRACK = 0.5f;           // space between parallel wires in a gap
const int   GROUP_TOP = 2, GROUP_BOTTOM = 1;
const float KINDS_GAP = 5;          // between the last setting on the left edge and the first input: a break, then a heading
const float STATE_MARK = 0.9f;      // the room a state's mark takes before its name
const float VALUE_SIZE = 0.56f, VALUE_MOST = 5;      // the text of a setting's value, and the most room it gets
const int   LOOSE = -2, WIRED = -1; // bands: settings without a line, then the rest, then everything else

enum NodeKind { N_ITEM, N_GROUP, N_IN, N_OUT, N_BEND };
struct Node
{
    NodeKind kind;
    int   ref;                      // item, group, or net
    float w, h, x, y;
    int   layer, order;
    int   band;                     // in one column, a lower band stays above a higher one
    float bary;
};
struct Edge                         // within one level, from one node's right to another's left
{
    int from, to, net, from_port, to_port;
    bool back;
    Array<Step> steps;
};
struct Seg                          // one wire crossing one gap
{
    int a, b;                       // node on the left column, on the right column
    int net, track;
    float ao, bo;                   // port offsets inside a and b
    int turn;                       // 0: left to right; 1: both ends left; 2: both ends right
};
struct Level
{
    Array<Node> nodes;
    Array<Edge> edges;
    float w, h;
};
struct Ref { int level, edge; };

struct Work
{
    Doc   *d;
    Arena  a;
    Level *levels;                  // groups, then the drawing itself
    int    root;
    int   *item_node;               // item -> node in its own level
    int   *group_node;              // group -> node in its parent's level
    Array<Ref> *wire_refs;          // wire -> its edges, source to destination
};

// Down a block: its name and type, settings, inputs beside outputs, states. An output that comes
// from states alone leaves beside the states, so what is level with the inputs is what they reach
// directly. In here the rows of settings are ports too, counted back from -1.
static int   wire_port( const Wire& w ) { return w.sets ? -1 - w.dst_port : w.dst_port; }
static float item_port_y( const Item *it, int port, bool output )
{
    return it->kind != ITEM_BLOCK ? 0.5f : port < 0 ? 1.5f - port : 2.5f + ( output ? it->out : it->in )[port].row;
}

// Where the value of a setting begins on its row, which ends 0.7 before the block does.
static float value_from( const Port& slot ) { return 0.7f + text_width( FONT_UI, PORT_SIZE, slot.name ) + ( slot.say.n ? 0.7f : 0.2f ); }

static void item_size( Item *it )
{
    if ( it->kind != ITEM_BLOCK )
    {
        it->w = ceilf( text_width( FONT_UI, PORT_SIZE, it->name ) + 0.9f );
        it->h = 1;
        return;
    }
    float head = text_width( FONT_BOLD, NAME_SIZE, it->name ) + 1.4f;
    float type = text_width( FONT_UI, TYPE_SIZE, it->type ) + text_width( FONT_UI, TYPE_SIZE, it->units ) + 1.6f;
    // Each row has something on its left, an input or a state, and an output on its right, or either.
    int direct = 0, held = 0;
    for ( int i = 0; i < it->out.count; ++i ) ( it->out[i].held ? held : direct )++;
    it->port_rows  = max_of( it->in.count, direct );
    it->state_rows = max_of( max_of( it->states.count, it->states_inside ? 1 : 0 ), held );
    int top = it->slots.count, rows = it->port_rows + it->state_rows;
    float body = 0;
    direct = held = 0;
    for ( int i = 0; i < it->in.count; ++i )  it->in[i].row = top + i;
    for ( int i = 0; i < it->out.count; ++i ) it->out[i].row = top + ( it->out[i].held ? it->port_rows + held++ : direct++ );
    for ( int r = 0; r < rows; ++r )
    {
        float w = 1.6f;
        int state = r - it->port_rows;
        if ( r < it->in.count ) w += text_width( FONT_UI, PORT_SIZE, it->in[r].name );
        if ( state >= 0 && state < it->states.count ) w += STATE_MARK + text_width( FONT_UI, PORT_SIZE, it->states[state].name );
        if ( state == 0 && it->states_inside ) w += text_width( FONT_UI, TYPE_SIZE, it->inside_note );
        for ( int i = 0; i < it->out.count; ++i ) if ( it->out[i].row == top + r ) w += text_width( FONT_UI, PORT_SIZE, it->out[i].name );
        body = max_of( body, w );
    }
    for ( int i = 0; i < it->slots.count; ++i )
        body = max_of( body, value_from( it->slots[i] ) + ( it->slots[i].say.n ? min_of( text_width( FONT_UI, VALUE_SIZE, it->slots[i].say ) + 0.1f, VALUE_MOST ) : 0 ) + 0.7f );
    it->w = ceilf( max_of( max_of( head, type ), max_of( body, 4.f ) ) );
    it->h = 2.f + max_of( top + rows, 1 );
}

static int find_node( Level *L, NodeKind kind, int ref )
{
    for ( int i = 0; i < L->nodes.count; ++i ) if ( L->nodes[i].kind == kind && L->nodes[i].ref == ref ) return i;
    return -1;
}
static int need_node( Work *W, int level, NodeKind kind, int ref )
{
    int i = find_node( &W->levels[level], kind, ref );
    if ( i >= 0 ) return i;
    Node n = {};
    n.kind = kind;
    n.ref  = ref;
    n.h    = 1;
    push( &W->a, &W->levels[level].nodes, n );
    return W->levels[level].nodes.count - 1;
}
static void need_edge( Work *W, int wire, int level, int from, int from_port, int to, int to_port, int net )
{
    Level *L = &W->levels[level];
    int e = 0;
    for ( ; e < L->edges.count; ++e )
    {
        const Edge& x = L->edges[e];
        if ( x.from == from && x.to == to && x.net == net && x.to_port == to_port && x.from_port == from_port ) break;
    }
    if ( e == L->edges.count ) push( &W->a, &L->edges, Edge{ from, to, net, from_port, to_port, false, {} } );
    push( &W->a, &W->wire_refs[wire], Ref{ level, e } );
}

// Where a wire meets a node, from the node's top. A group's ports are its border crossings.
static float port_y( Work *W, const Node *n, int net, int port, bool output )
{
    if ( n->kind == N_ITEM ) return item_port_y( &W->d->items[n->ref], port, output );
    if ( n->kind != N_GROUP ) return 0.5f;
    Level *g = &W->levels[n->ref];
    int b = find_node( g, output ? N_OUT : N_IN, net );
    return b < 0 ? 0.5f : g->nodes[b].y + GROUP_TOP + 0.5f;
}

struct Solver
{
    Work  *W;
    Level *L;
    Arena *a;
    Array<Seg>  segs;
    Array<int> *columns;            // column -> nodes, top to bottom
    Array<int> *left, *right;       // node -> segs on its left side, on its right side
    int    layers;
};

static void find_back_edges( Level *L, Arena *a )
{
    int n = L->nodes.count;
    Array<int> *out = (Array<int> *)arena_push( a, sizeof( Array<int> ) * max_of( n, 1 ) );
    int *indeg = (int *)arena_push( a, sizeof( int ) * max_of( n, 1 ) );
    int *state = (int *)arena_push( a, sizeof( int ) * max_of( n, 1 ) );
    int *next  = (int *)arena_push( a, sizeof( int ) * max_of( n, 1 ) );
    int *stack = (int *)arena_push( a, sizeof( int ) * max_of( n, 1 ) );
    for ( int e = 0; e < L->edges.count; ++e )
    {
        push( a, &out[L->edges[e].from], e );
        ++indeg[L->edges[e].to];
    }
    // From the sources first, so the edge that closes a loop is the one a reader would call
    // the feedback.
    for ( int pass = 0; pass < 2; ++pass )
        for ( int s = 0; s < n; ++s )
        {
            if ( state[s] || ( !pass && indeg[s] ) ) continue;
            int top = 0;
            stack[top++] = s;
            state[s] = 1;
            while ( top )
            {
                int v = stack[top - 1];
                if ( next[v] == out[v].count ) { state[v] = 2; --top; continue; }
                Edge *e = &L->edges[out[v][next[v]++]];
                if ( state[e->to] == 1 ) e->back = true;
                else if ( !state[e->to] ) { state[e->to] = 1; stack[top++] = e->to; }
            }
        }
}

static void assign_layers( Work *W, Level *L )
{
    int n = L->nodes.count;
    bool has_in = false;
    auto is_left  = [&]( const Node& v ) { return v.kind == N_IN || ( v.kind == N_ITEM && ( W->d->items[v.ref].kind == ITEM_INPUT || W->d->items[v.ref].kind == ITEM_SETTING ) ); };
    auto is_right = [&]( const Node& v ) { return v.kind == N_OUT || ( v.kind == N_ITEM && W->d->items[v.ref].kind == ITEM_OUTPUT ); };
    for ( int i = 0; i < n; ++i ) has_in |= is_left( L->nodes[i] );
    for ( int i = 0; i < n; ++i ) L->nodes[i].layer = has_in && !is_left( L->nodes[i] ) ? 1 : 0;
    // Longest path. The back edges are out, so this settles within n rounds.
    for ( int round = 0; round <= n; ++round )
    {
        bool moved = false;
        for ( int e = 0; e < L->edges.count; ++e )
        {
            const Edge& x = L->edges[e];
            if ( x.back || L->nodes[x.to].layer > L->nodes[x.from].layer ) continue;
            L->nodes[x.to].layer = L->nodes[x.from].layer + 1;
            moved = true;
        }
        if ( !moved ) break;
    }
    int last = 0;
    for ( int i = 0; i < n; ++i ) if ( !is_right( L->nodes[i] ) ) last = max_of( last, L->nodes[i].layer );
    for ( int i = 0; i < n; ++i ) if ( is_right( L->nodes[i] ) ) L->nodes[i].layer = last + 1;
    // Longest path pushes everything left. Pull a block toward its readers where that
    // shortens more wire than it lengthens.
    int *lo = (int *)arena_push( &W->a, sizeof( int ) * max_of( n, 1 ) ), *hi = (int *)arena_push( &W->a, sizeof( int ) * max_of( n, 1 ) );
    int *pull = (int *)arena_push( &W->a, sizeof( int ) * max_of( n, 1 ) );
    for ( int round = 0; round < 12; ++round )
    {
        bool moved = false;
        for ( int i = 0; i < n; ++i ) { lo[i] = has_in ? 1 : 0; hi[i] = last; pull[i] = 0; }
        for ( int e = 0; e < L->edges.count; ++e )
        {
            const Edge& x = L->edges[e];
            if ( x.back ) continue;
            hi[x.from] = min_of( hi[x.from], L->nodes[x.to].layer - 1 );
            lo[x.to]   = max_of( lo[x.to], L->nodes[x.from].layer + 1 );
            ++pull[x.from];
            --pull[x.to];
        }
        for ( int i = n - 1; i >= 0; --i )
        {
            Node *v = &L->nodes[i];
            if ( is_left( *v ) || is_right( *v ) || pull[i] <= 0 || hi[i] <= v->layer ) continue;
            v->layer = hi[i];
            moved = true;
            break;                  // the bounds of its neighbours just changed
        }
        if ( !moved ) break;
        --round;                    // progress is bounded: layers only grow, up to `last`
    }
}

static int add_bend( Solver *S, int layer, int net )
{
    Node n = {};
    n.kind  = N_BEND;
    n.ref   = net;
    n.h     = 1;
    n.layer = layer;
    push( &S->W->a, &S->L->nodes, n );
    return S->L->nodes.count - 1;
}

// Splits every edge into one segment per gap, adding a bend point in each column it passes.
// Edges of one net share bends, so a fan-out runs as a single line until it has to part.
static void split_edges( Solver *S, Array<int> *edge_segs )
{
    Level *L = S->L;
    struct Bend { int net, layer, node; bool back; };
    Array<Bend> bends = {};
    auto bend = [&]( int net, int layer, bool back )
    {
        for ( int i = 0; i < bends.count; ++i )
            if ( bends[i].net == net && bends[i].layer == layer && bends[i].back == back ) return bends[i].node;
        int node = add_bend( S, layer, net );
        push( S->a, &bends, Bend{ net, layer, node, back } );
        return node;
    };
    auto seg = [&]( int e, int a, float ao, int b, float bo, int turn )
    {
        for ( int i = 0; i < S->segs.count; ++i )
        {
            const Seg& s = S->segs[i];
            if ( s.a == a && s.b == b && s.net == L->edges[e].net && s.ao == ao && s.bo == bo && s.turn == turn ) { push( S->a, &edge_segs[e], i ); return; }
        }
        push( S->a, &S->segs, Seg{ a, b, L->edges[e].net, 0, ao, bo, turn } );
        push( S->a, &edge_segs[e], S->segs.count - 1 );
    };
    for ( int e = 0; e < L->edges.count; ++e )
    {
        Edge x = L->edges[e];
        float fy = port_y( S->W, &L->nodes[x.from], x.net, x.from_port, true ), ty = port_y( S->W, &L->nodes[x.to], x.net, x.to_port, false );
        int lf = L->nodes[x.from].layer, lt = L->nodes[x.to].layer;
        if ( !x.back )
        {
            int prev = x.from;
            float po = fy;
            for ( int l = lf + 1; l < lt; ++l )
            {
                int b = bend( x.net, l, false );
                seg( e, prev, po, b, 0.5f, 0 );
                prev = b;
                po = 0.5f;
            }
            seg( e, prev, po, x.to, ty, 0 );
        }
        else
        {
            // Feedback: out of the right side, turn, back over the columns, turn, in at the left.
            int b = bend( x.net, lf, true );
            seg( e, x.from, fy, b, 0.5f, 1 );
            for ( int l = lf - 1; l >= lt; --l )
            {
                int c = bend( x.net, l, true );
                seg( e, c, 0.5f, b, 0.5f, 0 );
                b = c;
            }
            seg( e, b, 0.5f, x.to, ty, 2 );
        }
    }
}

static float place_of( const Node *n, float offset ) { return n->order + offset / max_of( n->h, 1.f ); }

static i64 crossings( Solver *S )
{
    i64 total = 0;
    struct P { float a, b; };
    for ( int l = 0; l + 1 < S->layers; ++l )
    {
        Array<P> ps = {};
        for ( int c = 0; c < S->columns[l].count; ++c )
        {
            int v = S->columns[l][c];
            for ( int k = 0; k < S->right[v].count; ++k )
            {
                const Seg& s = S->segs[S->right[v][k]];
                if ( !s.turn ) push( S->a, &ps, P{ place_of( &S->L->nodes[s.a], s.ao ), place_of( &S->L->nodes[s.b], s.bo ) } );
            }
        }
        for ( int i = 0; i < ps.count; ++i )
            for ( int j = i + 1; j < ps.count; ++j )
                total += ( ps[i].a - ps[j].a ) * ( ps[i].b - ps[j].b ) < 0;
    }
    return total;
}

static void order_columns( Solver *S )
{
    Level *L = S->L;
    int n = L->nodes.count;
    auto renumber = [&]() { for ( int l = 0; l < S->layers; ++l ) for ( int i = 0; i < S->columns[l].count; ++i ) L->nodes[S->columns[l][i]].order = i; };
    for ( int l = 0; l < S->layers; ++l )               // the bands hold from the start: this order may win
    {
        Array<int> col = S->columns[l];
        for ( int i = 1; i < col.count; ++i )
            for ( int j = i; j > 0 && L->nodes[col[j]].band < L->nodes[col[j - 1]].band; --j ) swap_of( col[j], col[j - 1] );
    }
    renumber();
    int *best = (int *)arena_push( S->a, sizeof( int ) * max_of( n, 1 ) );
    auto save = [&]() { for ( int i = 0; i < n; ++i ) best[i] = L->nodes[i].order; };
    i64 best_count = crossings( S );
    save();
    // Large drawings get fewer rounds: the gain is in the first few.
    int rounds = n > 1500 ? 6 : 24;
    for ( int round = 0; round < rounds && best_count > 0; ++round )
    {
        bool down = !( round & 1 );
        for ( int k = 1; k < S->layers; ++k )
        {
            int l = down ? k : S->layers - 1 - k;
            Array<int> col = S->columns[l];
            for ( int i = 0; i < col.count; ++i )
            {
                Node *v = &L->nodes[col[i]];
                const Array<int>& in = down ? S->left[col[i]] : S->right[col[i]];
                float sum = 0;
                int count = 0;
                for ( int e = 0; e < in.count; ++e )
                {
                    const Seg& s = S->segs[in[e]];
                    if ( s.turn ) { int o = s.a == col[i] ? s.b : s.a; sum += (float)L->nodes[o].order; ++count; continue; }
                    // A port low on this node wants its wire lower, so the node itself higher.
                    sum += down ? place_of( &L->nodes[s.a], s.ao ) - s.bo / max_of( v->h, 1.f ) + 0.5f
                                : place_of( &L->nodes[s.b], s.bo ) - s.ao / max_of( v->h, 1.f ) + 0.5f;
                    ++count;
                }
                v->bary = count ? sum / count : (float)v->order;
            }
            auto above = [&]( const Node& a, const Node& b ) { return a.band != b.band ? a.band < b.band : a.bary < b.bary; };
            for ( int i = 1; i < col.count; ++i )           // stable: ties keep the source order
                for ( int j = i; j > 0 && above( L->nodes[col[j]], L->nodes[col[j - 1]] ); --j ) swap_of( col[j], col[j - 1] );
            for ( int i = 0; i < col.count; ++i ) L->nodes[col[i]].order = i;
        }
        i64 c = crossings( S );
        if ( c < best_count ) { best_count = c; save(); }
    }
    for ( int i = 0; i < n; ++i ) L->nodes[i].order = best[i];
    for ( int l = 0; l < S->layers; ++l )
    {
        Array<int> col = S->columns[l];
        for ( int i = 1; i < col.count; ++i )
            for ( int j = i; j > 0 && L->nodes[col[j]].order < L->nodes[col[j - 1]].order; --j ) swap_of( col[j], col[j - 1] );
    }
    // Then swap neighbours wherever that alone removes a crossing.
    auto pair_cost = [&]( int up, int lo )
    {
        int cost = 0;
        for ( int side = 0; side < 2; ++side )
        {
            const Array<int>& a = side ? S->right[up] : S->left[up], &b = side ? S->right[lo] : S->left[lo];
            for ( int i = 0; i < a.count; ++i )
                for ( int j = 0; j < b.count; ++j )
                {
                    const Seg& s = S->segs[a[i]], &t = S->segs[b[j]];
                    if ( s.turn || t.turn ) continue;
                    float pa = side ? place_of( &L->nodes[s.b], s.bo ) : place_of( &L->nodes[s.a], s.ao );
                    float pb = side ? place_of( &L->nodes[t.b], t.bo ) : place_of( &L->nodes[t.a], t.ao );
                    cost += pa > pb;
                }
        }
        return cost;
    };
    for ( int round = 0; round < 6; ++round )
    {
        bool moved = false;
        for ( int l = 0; l < S->layers; ++l )
        {
            Array<int> col = S->columns[l];
            for ( int i = 0; i + 1 < col.count; ++i )
            {
                if ( L->nodes[col[i]].band != L->nodes[col[i + 1]].band ) continue;
                if ( pair_cost( col[i + 1], col[i] ) >= pair_cost( col[i], col[i + 1] ) ) continue;
                swap_of( col[i], col[i + 1] );
                L->nodes[col[i]].order = i;
                L->nodes[col[i + 1]].order = i + 1;
                moved = true;
            }
        }
        if ( !moved ) break;
    }
}

static float spacing( const Node& a, const Node& b )
{
    if ( ( a.band < 0 ) != ( b.band < 0 ) ) return KINDS_GAP;    // the settings, then the inputs
    if ( a.kind == N_GROUP || b.kind == N_GROUP ) return a.kind == N_BEND || b.kind == N_BEND ? 1.f : 2.f;
    return a.kind == N_ITEM && b.kind == N_ITEM ? 1.f : 0.f;
}

// Where the wires on the chosen sides would like this node's top to be. Bends pull hard on
// each other: a long wire should be one straight line before a block is centred.
static bool wanted_y( Solver *S, int v, bool use_left, bool use_right, float *out, float *weight )
{
    float sum = 0, total = 0;
    for ( int side = 0; side < 2; ++side )
    {
        if ( side ? !use_right : !use_left ) continue;
        const Array<int>& in = side ? S->right[v] : S->left[v];
        for ( int e = 0; e < in.count; ++e )
        {
            const Seg& s = S->segs[in[e]];
            int o = s.a == v ? s.b : s.a;
            float mine = s.a == v ? s.ao : s.bo, theirs = s.a == v ? s.bo : s.ao;
            const Node& b = S->L->nodes[o];
            float w = s.turn ? 0.2f : S->L->nodes[v].kind == N_BEND && b.kind == N_BEND ? 8.f : S->L->nodes[v].kind == N_BEND || b.kind == N_BEND ? 2.f : 1.f;
            sum += w * ( b.y + theirs - mine );
            total += w;
        }
    }
    if ( total <= 0 ) return false;
    *out = sum / total;
    *weight = total;
    return true;
}

// The names down one side of the composite, in order: the settings are one list and the inputs
// another, or the outputs, with every name in a list a row apart from the next wherever its wires
// go. A list sits where the middle one of its names would like to be, so half of the wires go up
// from there and half down, and one is straight.
struct EdgeRow { float y; bool setting, pulled; };          // `y`: where its wires want it, then where it is
static bool bunch_at( Arena *a, const Array<EdgeRow>& rows, const Array<float>& stack, int from, int to, float *at )
{
    Array<float> want = {};
    for ( int i = from; i < to; ++i )
    {
        if ( !rows[i].pulled ) continue;
        push( a, &want, rows[i].y - stack[i] );
        for ( int k = want.count - 1; k > 0 && want[k] < want[k - 1]; --k ) swap_of( want[k], want[k - 1] );
    }
    if ( want.count ) *at = floorf( want[( want.count - 1 ) / 2] + 0.5f );
    return want.count > 0;
}
static void bunch_edge( Arena *a, Array<EdgeRow> rows )
{
    int split = 0;                                          // the first that is no setting
    while ( split < rows.count && rows[split].setting ) ++split;
    Array<float> stack = {};                                // the two lists as near as they come
    for ( int i = 0; i < rows.count; ++i ) push( a, &stack, i ? stack[i - 1] + 1 + ( i == split ? KINDS_GAP : 1 ) : 0.f );
    float upper = 0, lower = 0;
    bool has_upper = bunch_at( a, rows, stack, 0, split, &upper ), has_lower = bunch_at( a, rows, stack, split, rows.count, &lower );
    if ( !has_upper ) upper = lower;                        // nothing pulls on it: beside the other
    if ( !has_lower ) lower = upper;
    if ( upper > lower )                                    // they would overlap: as one
    {
        bunch_at( a, rows, stack, 0, rows.count, &upper );
        lower = upper;
    }
    for ( int i = 0; i < rows.count; ++i ) rows[i].y = stack[i] + ( i < split ? upper : lower );
}

static void place_rows( Solver *S )
{
    Level *L = S->L;
    for ( int l = 0; l < S->layers; ++l )
    {
        float y = 0;
        for ( int i = 0; i < S->columns[l].count; ++i )
        {
            Node *v = &L->nodes[S->columns[l][i]];
            if ( i ) y += spacing( L->nodes[S->columns[l][i - 1]], *v );
            v->y = y;
            y += v->h;
        }
    }
    struct Block { float pos, weight; int count; };
    for ( int round = 0; round < 40; ++round )
    {
        bool down = !( round & 1 ), both = round >= 24;
        for ( int k = 0; k < S->layers; ++k )
        {
            const Array<int>& col = S->columns[down ? k : S->layers - 1 - k];
            // The best positions that keep the order are an isotonic regression once each
            // node's stacked height is taken off: pool neighbours that would overlap.
            Array<Block> pool = {};
            Array<float> stack = {};
            float at = 0;
            for ( int i = 0; i < col.count; ++i )
            {
                Node *v = &L->nodes[col[i]];
                if ( i ) at += L->nodes[col[i - 1]].h + spacing( L->nodes[col[i - 1]], *v );
                push( S->a, &stack, at );
                float want = v->y, weight = 0.05f;
                wanted_y( S, col[i], both || down, both || !down, &want, &weight );
                Block b = { want - at, weight, 1 };
                while ( pool.count && pool[pool.count - 1].pos > b.pos )
                {
                    Block p = pool[--pool.count];
                    b.pos = ( b.pos * b.weight + p.pos * p.weight ) / ( b.weight + p.weight );
                    b.weight += p.weight;
                    b.count += p.count;
                }
                push( S->a, &pool, b );
            }
            int i = 0;
            for ( int p = 0; p < pool.count; ++p )
                for ( int c = 0; c < pool[p].count; ++c, ++i ) L->nodes[col[i]].y = pool[p].pos + stack[i];
        }
    }
    // Onto whole rows, then line up exactly with a neighbour wherever there is room to.
    for ( int l = 0; l < S->layers; ++l )
        for ( int i = 0; i < S->columns[l].count; ++i )
        {
            Node *v = &L->nodes[S->columns[l][i]];
            v->y = floorf( v->y + 0.5f );
            if ( !i ) continue;
            const Node& u = L->nodes[S->columns[l][i - 1]];
            v->y = max_of( v->y, u.y + u.h + spacing( u, *v ) );
        }
    for ( int round = 0; round < 8; ++round )
        for ( int k = 0; k < S->layers; ++k )
        {
            const Array<int>& col = S->columns[round & 1 ? S->layers - 1 - k : k];
            for ( int i = 0; i < col.count; ++i )
            {
                Node *v = &L->nodes[col[i]];
                float lo = -1e9f, hi = 1e9f;
                if ( i && L->nodes[col[i - 1]].band != LOOSE ) { const Node& u = L->nodes[col[i - 1]]; lo = u.y + u.h + spacing( u, *v ); }
                if ( i + 1 < col.count ) { const Node& u = L->nodes[col[i + 1]]; hi = u.y - v->h - spacing( *v, u ); }
                // Try each neighbour's row; keep the one that leaves the least bent wire.
                auto cost = [&]( float y )
                {
                    float c = 0;
                    for ( int side = 0; side < 2; ++side )
                    {
                        const Array<int>& in = side ? S->right[col[i]] : S->left[col[i]];
                        for ( int e = 0; e < in.count; ++e )
                        {
                            const Seg& s = S->segs[in[e]];
                            if ( s.turn ) continue;
                            bool mine_a = s.a == col[i];
                            const Node& o = L->nodes[mine_a ? s.b : s.a];
                            float gap = fabsf( o.y + ( mine_a ? s.bo : s.ao ) - y - ( mine_a ? s.ao : s.bo ) );
                            c += gap + ( gap > 0.01f ? 3.f : 0.f );
                        }
                    }
                    return c;
                };
                float best = v->y, best_cost = cost( v->y );
                for ( int side = 0; side < 2; ++side )
                {
                    const Array<int>& in = side ? S->right[col[i]] : S->left[col[i]];
                    for ( int e = 0; e < in.count; ++e )
                    {
                        const Seg& s = S->segs[in[e]];
                        if ( s.turn ) continue;
                        bool mine_a = s.a == col[i];
                        const Node& o = L->nodes[mine_a ? s.b : s.a];
                        float y = clamp_of( floorf( o.y + ( mine_a ? s.bo - s.ao : s.ao - s.bo ) + 0.5f ), lo, hi ), c = cost( y );
                        if ( c < best_cost - 0.01f ) { best = y; best_cost = c; }
                    }
                }
                v->y = best;
            }
        }
    // The names on the composite's edge close up into their lists.
    for ( int l = 0; l < S->layers; l += max_of( S->layers - 1, 1 ) )
    {
        const Array<int>& col = S->columns[l];
        Array<EdgeRow> rows = {};
        for ( int i = 0; i < col.count; ++i )
        {
            const Node& v = L->nodes[col[i]];
            if ( v.kind == N_ITEM && S->W->d->items[v.ref].kind != ITEM_BLOCK && S->W->d->items[v.ref].kind != ITEM_VALUE )
                push( S->a, &rows, EdgeRow{ v.y, v.band < 0, S->left[col[i]].count + S->right[col[i]].count > 0 } );
        }
        if ( rows.count != col.count ) continue;
        bunch_edge( S->a, rows );
        for ( int i = 0; i < col.count; ++i ) L->nodes[col[i]].y = rows[i].y;
    }
}

// Columns get their x; every segment that changes row gets a vertical track in its gap.
static void route( Solver *S, Array<int> *edge_segs )
{
    Level *L = S->L;
    float *col_x = (float *)arena_push( S->a, sizeof( float ) * ( S->layers + 1 ) ), *col_w = (float *)arena_push( S->a, sizeof( float ) * ( S->layers + 1 ) );
    float *gap_x = (float *)arena_push( S->a, sizeof( float ) * ( S->layers + 1 ) ), *gap_w = (float *)arena_push( S->a, sizeof( float ) * ( S->layers + 1 ) );
    // One vertical run. `left` and `right` are the rows it joins on each side of the gap;
    // `rest` is the second half of a run that had to be split (index + 1).
    struct Span { int net, turn; float lo, hi, start, end; int track, rest; Array<float> left, right; };
    Array<Span> *spans = (Array<Span> *)arena_push( S->a, sizeof( Array<Span> ) * ( S->layers + 1 ) );
    // Gap g sits to the left of column g; gap `layers` is right of the last one.
    auto gap_of = [&]( const Seg& s ) { return s.turn == 2 ? L->nodes[s.b].layer : L->nodes[s.a].layer + 1; };
    auto span_of = [&]( Array<Span>& list, const Seg& s ) -> Span *
    {
        for ( int i = 0; i < list.count; ++i ) if ( list[i].net == s.net && list[i].turn == s.turn && ( s.turn || list[i].start == L->nodes[s.a].y + s.ao ) ) return &list[i];
        return nullptr;
    };
    for ( int i = 0; i < S->segs.count; ++i )
    {
        const Seg& s = S->segs[i];
        float ya = L->nodes[s.a].y + s.ao, yb = L->nodes[s.b].y + s.bo;
        if ( !s.turn && ya == yb ) continue;
        Array<Span>& list = spans[gap_of( s )];
        Span *sp = span_of( list, s );
        if ( !sp ) sp = push( S->a, &list, Span{ s.net, s.turn, ya, ya, ya, yb, -1, 0, {}, {} } );
        push( S->a, s.turn == 2 ? &sp->right : &sp->left, ya );
        push( S->a, s.turn == 1 ? &sp->left : &sp->right, yb );
        sp->lo = min_of( sp->lo, min_of( ya, yb ) );
        sp->hi = max_of( sp->hi, max_of( ya, yb ) );
    }
    float x = 0;
    for ( int g = 0; g <= S->layers; ++g )
    {
        Array<Span>& list = spans[g];
        // Going down, the lowest start turns first; going up, the highest. That way parallel
        // wires nest around each other instead of crossing.
        auto before = []( const Span& a, const Span& b )
        {
            bool da = a.end >= a.start, db = b.end >= b.start;
            if ( da != db ) return da;
            return da ? a.start > b.start : a.start < b.start;
        };
        // A wire leaving on some row has to turn before another arrives on that row, or the two
        // would share a stretch and read as one wire. Two wires trading rows each have to turn
        // before the other. Then one is split, and changes track on a row nobody else has:
        // ports sit at half units, so whole units are free.
        auto must_precede = [&]( int p, int q )
        {
            const Span &P = list[p], &Q = list[q];
            if ( P.rest == q + 1 ) return true;
            if ( P.net == Q.net ) return false;
            for ( int i = 0; i < P.left.count; ++i ) for ( int k = 0; k < Q.right.count; ++k ) if ( P.left[i] == Q.right[k] ) return true;
            return false;
        };
        int tracks = 0;
        for ( int done = 0; done < list.count; )
        {
            int pick = -1, stuck = -1;
            for ( int i = 0; i < list.count; ++i )
            {
                if ( list[i].track >= 0 ) continue;
                bool free = true;
                for ( int j = 0; j < list.count && free; ++j ) free = j == i || list[j].track >= 0 || !must_precede( j, i );
                if ( free && ( pick < 0 || before( list[i], list[pick] ) ) ) pick = i;
                // Splitting frees a run only of what waits on its far side, so it must have both.
                if ( !free && !list[i].turn && !list[i].rest && list[i].start != floorf( list[i].start ) && ( stuck < 0 || list[i].hi - list[i].lo < list[stuck].hi - list[stuck].lo ) ) stuck = i;
            }
            if ( pick < 0 && stuck >= 0 )
            {
                float mid = floorf( ( list[stuck].start + list[stuck].end ) * 0.5f + 0.5f ), row = mid;
                for ( int k = 1; k < 200; ++k )
                {
                    bool used = false;
                    for ( int i = 0; i < list.count; ++i ) used |= list[i].start == row;
                    if ( !used ) break;
                    row = mid + ( k & 1 ? 1 : -1 ) * ( ( k + 1 ) / 2 );
                }
                Span b = list[stuck];
                b.start = b.lo = b.hi = row;
                b.left = {};
                push( S->a, &b.left, row );
                for ( int k = 0; k < b.right.count; ++k ) { b.lo = min_of( b.lo, b.right[k] ); b.hi = max_of( b.hi, b.right[k] ); }
                push( S->a, &list, b );
                Span *a = &list[stuck];
                a->rest = list.count;
                a->right = {};
                push( S->a, &a->right, row );
                a->end = row;
                a->lo = min_of( a->start, row );
                a->hi = max_of( a->start, row );
                continue;
            }
            if ( pick < 0 ) for ( int i = 0; i < list.count && pick < 0; ++i ) if ( list[i].track < 0 ) pick = i;
            Span *v = &list[pick];
            int t = 0;
            for ( int j = 0; j < list.count; ++j ) if ( list[j].track >= t && must_precede( j, pick ) ) t = list[j].track + 1;
            for ( bool clash = true; clash; )
            {
                clash = false;
                for ( int j = 0; j < list.count && !clash; ++j )
                    clash = list[j].track == t && list[j].lo < v->hi + 0.9f && v->lo < list[j].hi + 0.9f;
                if ( clash ) ++t;
            }
            v->track = t;
            tracks = max_of( tracks, t + 1 );
            ++done;
        }
        bool outer = g == 0 || g == S->layers;
        gap_x[g] = x;
        gap_w[g] = outer ? ( tracks ? tracks * TRACK + 1.f : 0 ) : max_of( 3.f, ( tracks - 1 ) * TRACK + 2.f );
        x += ceilf( gap_w[g] );
        gap_w[g] = ceilf( gap_w[g] );
        if ( g == S->layers ) break;
        col_x[g] = x;
        for ( int i = 0; i < S->columns[g].count; ++i ) col_w[g] = max_of( col_w[g], L->nodes[S->columns[g][i]].w );
        for ( int i = 0; i < S->columns[g].count; ++i )
        {
            Node *v = &L->nodes[S->columns[g][i]];
            // Labels that feed something sit against it; blocks start at the column's left.
            bool right = v->kind == N_ITEM && ( S->W->d->items[v->ref].kind != ITEM_BLOCK && S->W->d->items[v->ref].kind != ITEM_OUTPUT );
            v->x = x + ( right ? col_w[g] - v->w : 0 );
        }
        x += col_w[g];
    }
    auto left_x  = [&]( const Node& v ) { return v.kind == N_BEND ? col_x[v.layer] : v.x; };
    auto right_x = [&]( const Node& v ) { return v.kind == N_BEND ? col_x[v.layer] + col_w[v.layer] : v.x + v.w; };
    for ( int e = 0; e < L->edges.count; ++e )
    {
        Edge *x_ = &L->edges[e];
        for ( int k = 0; k < edge_segs[e].count; ++k )
        {
            const Seg& s = S->segs[edge_segs[e][k]];
            const Node &a = L->nodes[s.a], &b = L->nodes[s.b];
            float ya = a.y + s.ao, yb = b.y + s.bo;
            int g = gap_of( s );
            Span *sp = ( !s.turn && ya == yb ) ? nullptr : span_of( spans[g], s );
            int tracks = 0;
            for ( int i = 0; i < spans[g].count; ++i ) tracks = max_of( tracks, spans[g][i].track + 1 );
            float xt = gap_x[g] + ( gap_w[g] - max_of( tracks - 1, 0 ) * TRACK ) * 0.5f + ( sp ? sp->track * TRACK : 0 );
            Step st;
            st.g0 = gap_x[g];
            st.g1 = gap_x[g] + gap_w[g];
            st.xt = xt;
            st.y0 = ya;
            st.y1 = yb;
            if ( s.turn == 1 )      { st.x0 = right_x( a ); st.x1 = right_x( b ); }
            else if ( s.turn == 2 ) { st.x0 = left_x( a );  st.x1 = left_x( b ); }
            // A step starts where the last one stopped, at the near side of a bend's column.
            else                    { st.x0 = a.kind == N_BEND ? col_x[a.layer] : right_x( a ); st.x1 = left_x( b ); }
            if ( x_->back && !s.turn )
            {
                swap_of( st.y0, st.y1 );
                st.x0 = right_x( b );
                st.x1 = right_x( a );
            }
            if ( sp && sp->rest )
            {
                const Span& far_ = spans[g][sp->rest - 1];
                float xf = xt + ( far_.track - sp->track ) * TRACK;
                Step one = st, two = st;
                bool back = x_->back != 0;                  // drawn right to left
                one.xt = back ? xf : xt;
                two.xt = two.x0 = one.x1 = back ? xt : xf;
                one.y1 = two.y0 = far_.start;
                push( &S->W->a, &x_->steps, one );
                st = two;
            }
            push( &S->W->a, &x_->steps, st );
        }
    }
    L->w = x;
}

static void solve( Work *W, int level )
{
    Level *L = &W->levels[level];
    for ( int i = 0; i < L->nodes.count; ++i )
    {
        Node *v = &L->nodes[i];
        if ( v->kind == N_ITEM ) { v->w = W->d->items[v->ref].w; v->h = W->d->items[v->ref].h; }
        if ( v->kind == N_GROUP ) { v->w = W->levels[v->ref].w; v->h = W->levels[v->ref].h + GROUP_TOP + GROUP_BOTTOM; }
    }
    if ( !L->nodes.count ) return;
    Arena scratch = {};
    Solver S = {};
    S.W = W;
    S.L = L;
    S.a = &scratch;
    find_back_edges( L, &scratch );
    assign_layers( W, L );
    Array<int> *edge_segs = (Array<int> *)arena_push( &scratch, sizeof( Array<int> ) * max_of( L->edges.count, 1 ) );
    split_edges( &S, edge_segs );
    int n = L->nodes.count;
    for ( int i = 0; i < n; ++i ) S.layers = max_of( S.layers, L->nodes[i].layer + 1 );
    S.columns = (Array<int> *)arena_push( &scratch, sizeof( Array<int> ) * S.layers );
    S.left    = (Array<int> *)arena_push( &scratch, sizeof( Array<int> ) * n );
    S.right   = (Array<int> *)arena_push( &scratch, sizeof( Array<int> ) * n );
    for ( int i = 0; i < n; ++i ) push( &scratch, &S.columns[L->nodes[i].layer], i );
    for ( int i = 0; i < S.segs.count; ++i )
    {
        const Seg& s = S.segs[i];
        push( &scratch, s.turn == 2 ? &S.left[s.a] : &S.right[s.a], i );
        push( &scratch, s.turn == 1 ? &S.right[s.b] : &S.left[s.b], i );
    }
    order_columns( &S );
    place_rows( &S );
    route( &S, edge_segs );

    float lo = 1e9f, hi = -1e9f;
    for ( int i = 0; i < n; ++i ) { lo = min_of( lo, L->nodes[i].y ); hi = max_of( hi, L->nodes[i].y + L->nodes[i].h ); }
    for ( int i = 0; i < n; ++i ) L->nodes[i].y -= lo;
    for ( int e = 0; e < L->edges.count; ++e )
        for ( int k = 0; k < L->edges[e].steps.count; ++k ) { L->edges[e].steps[k].y0 -= lo; L->edges[e].steps[k].y1 -= lo; }
    L->h = hi - lo;
    arena_free( &scratch );
}
}  // namespace layout

// ─── The headings on the edge ────────────────────────────────────────────────

namespace layout
{
// Where the heading of a list crosses the composite's edge: over the first of the list, or where
// the first would be when there is none.
static const float HEAD_OVER = 1.2f;
static V2 edge_head( const Doc *d, ItemKind kind )
{
    auto list = [&]( ItemKind k, float *top, float *bottom )
    {
        *top = 1e9f; *bottom = -1e9f;
        for ( int i = 0; i < d->items.count; ++i )
            if ( d->items[i].kind == k ) { *top = min_of( *top, d->items[i].y ); *bottom = max_of( *bottom, d->items[i].y + d->items[i].h ); }
        return *top < 1e9f;
    };
    if ( kind == ITEM_STATE )  return { d->inner.x0, d->states_at };
    if ( kind == ITEM_METHOD ) return { d->inner.x0, d->methods_at };
    const float OVER = HEAD_OVER, APART = 2;
    float top, bottom;
    const float x = kind == ITEM_OUTPUT ? d->frame.x1 : d->frame.x0;
    if ( list( kind, &top, &bottom ) ) return { x, top - OVER };
    if ( kind == ITEM_SETTING ) return { x, list( ITEM_INPUT, &top, &bottom ) ? top - OVER - APART : d->frame.y0 + 2 };
    if ( kind == ITEM_INPUT )   return { x, list( ITEM_SETTING, &top, &bottom ) ? bottom + APART : d->frame.y0 + 2 + APART };
    return { x, d->frame.y0 + 2 };
}
// The edge goes around the headings of the empty lists too, since something can be added there.
static void room_for_heads( Doc *d )
{
    if ( d->library || !d->composite ) return;
    d->frame.y0 = min_of( d->frame.y0, floorf( edge_head( d, ITEM_SETTING ).y - 1.5f ) );
    d->frame.y1 = max_of( d->frame.y1, ceilf( edge_head( d, ITEM_INPUT ).y + 1 ) );
    d->bounds.y0 = min_of( d->bounds.y0, d->frame.y0 );
    d->bounds.y1 = max_of( d->bounds.y1, d->frame.y1 );
}
}  // namespace layout

static float row_name_width( const Item& it )
{
    float w = text_width( FONT_UI, layout::PORT_SIZE, it.name );
    if ( it.kind == ITEM_METHOD ) w += text_width( FONT_UI, layout::PORT_SIZE, it.writes ) + text_width( FONT_UI, layout::PORT_SIZE, it.type ) + 0.8f;
    return w;
}
// A leaf: its settings and inputs down the left edge, its outputs down the right, and between them
// a box with its states and its methods, a row for each.
static void doc_layout_leaf( Doc *d )
{
    using namespace layout;
    const float TOP = 4, SIDE_GAP = 3, ROW_HEAD = 0.7f;        // the middle of a heading over its first row
    float left = TOP, right = TOP, wide = 13, settings = 0, inputs = 0, states = 0;
    for ( int i = 0; i < d->items.count; ++i )
    {
        Item *it = &d->items[i];
        item_size( it );
        settings += it->kind == ITEM_SETTING;
        inputs += it->kind == ITEM_INPUT;
        states += it->kind == ITEM_STATE;
        if ( it->kind == ITEM_STATE || it->kind == ITEM_METHOD ) wide = max_of( wide, ceilf( row_name_width( *it ) + text_width( FONT_UI, TYPE_SIZE, it->note ) + STATE_MARK + 3 ) );
    }
    // As on a composite: names a row apart, and a wider break where the inputs begin, or where they would.
    float next[2] = { TOP, settings ? TOP + 2 * settings + KINDS_GAP - 1 : TOP + 2 };
    left = inputs ? next[1] + 2 * inputs : settings ? next[1] : TOP + 2;
    d->inner.x0 = SIDE_GAP;
    d->inner.x1 = d->inner.x0 + wide;
    d->frame = { 0, 0, d->inner.x1 + SIDE_GAP, 0 };
    d->states_at = TOP - ROW_HEAD;
    float state = TOP, method = TOP + states + 2;
    d->methods_at = method - ROW_HEAD;
    for ( int i = 0; i < d->items.count; ++i )
    {
        Item *it = &d->items[i];
        it->x = it->kind == ITEM_OUTPUT ? d->frame.x1 : d->frame.x0 - it->w;
        if ( it->kind == ITEM_SETTING )     { it->y = next[0]; next[0] += 2; }
        else if ( it->kind == ITEM_INPUT )  { it->y = next[1]; next[1] += 2; }
        else if ( it->kind == ITEM_OUTPUT ) { it->y = right; right += 2; }
        else
        {
            float *y = it->kind == ITEM_STATE ? &state : &method;
            it->x = d->inner.x0;
            it->w = wide;
            it->y = ( *y )++;
        }
    }
    d->inner.y0 = 2.4f;
    d->inner.y1 = method + 0.5f;
    d->frame.y1 = ceilf( max_of( d->inner.y1 + 1, max_of( left, right ) ) );
    d->bounds = d->frame;
    for ( int i = 0; i < d->items.count; ++i ) { d->bounds.x0 = min_of( d->bounds.x0, d->items[i].x ); d->bounds.x1 = max_of( d->bounds.x1, d->items[i].x + d->items[i].w ); }
    ++d->drawn;
}

static void doc_layout_auto( Doc *d )
{
    using namespace layout;
    if ( !d->items.count ) return;
    Work W = {};
    W.d = d;
    W.root = d->groups.count;
    W.levels     = (Level *)arena_push( &W.a, sizeof( Level ) * ( W.root + 1 ) );
    W.item_node  = (int *)arena_push( &W.a, sizeof( int ) * d->items.count );
    W.group_node = (int *)arena_push( &W.a, sizeof( int ) * ( W.root + 1 ) );
    W.wire_refs  = (Array<Ref> *)arena_push( &W.a, sizeof( Array<Ref> ) * max_of( d->wires.count, 1 ) );
    auto level_of_item  = [&]( int i ) { return d->items[i].group < 0 ? W.root : d->items[i].group; };
    auto level_of_group = [&]( int g ) { return d->groups[g].parent < 0 ? W.root : d->groups[g].parent; };

    for ( int i = 0; i < d->items.count; ++i )
    {
        item_size( &d->items[i] );
        Node n = {};
        n.kind = N_ITEM;
        n.ref  = i;
        n.band = d->items[i].kind != ITEM_SETTING ? 0 : d->items[i].out[0].wires ? WIRED : LOOSE;
        Level *L = &W.levels[level_of_item( i )];
        push( &W.a, &L->nodes, n );
        W.item_node[i] = L->nodes.count - 1;
    }
    for ( int g = 0; g < W.root; ++g )
    {
        Node n = {};
        n.kind = N_GROUP;
        n.ref  = g;
        Level *L = &W.levels[level_of_group( g )];
        push( &W.a, &L->nodes, n );
        W.group_node[g] = L->nodes.count - 1;
    }
    for ( int w = 0; w < d->wires.count; ++w )
    {
        const Wire& x = d->wires[w];
        int up[32], down[32], nu = 0, nd = 0;
        for ( int l = level_of_item( x.src ); l != W.root && nu < 31; l = level_of_group( l ) ) up[nu++] = l;
        for ( int l = level_of_item( x.dst ); l != W.root && nd < 31; l = level_of_group( l ) ) down[nd++] = l;
        while ( nu && nd && up[nu - 1] == down[nd - 1] ) { --nu; --nd; }
        int meet = nu ? level_of_group( up[nu - 1] ) : nd ? level_of_group( down[nd - 1] ) : level_of_item( x.src );
        int from = W.item_node[x.src], port = x.src_port;
        for ( int i = 0; i < nu; ++i )
        {
            need_edge( &W, w, up[i], from, port, need_node( &W, up[i], N_OUT, x.net ), 0, x.net );
            from = W.group_node[up[i]];
            port = 0;
        }
        int to = nd ? W.group_node[down[nd - 1]] : W.item_node[x.dst];
        need_edge( &W, w, meet, from, port, to, nd ? 0 : wire_port( x ), x.net );
        for ( int i = nd - 1; i >= 0; --i )
        {
            int in = need_node( &W, down[i], N_IN, x.net );
            need_edge( &W, w, down[i], in, 0, i ? W.group_node[down[i - 1]] : W.item_node[x.dst], i ? 0 : wire_port( x ), x.net );
        }
    }
    // A group is listed after its parent, so this order finishes the inside first.
    for ( int g = W.root - 1; g >= 0; --g ) solve( &W, g );
    solve( &W, W.root );

    V2 *origin = (V2 *)arena_push( &W.a, sizeof( V2 ) * ( W.root + 1 ) );
    for ( int g = 0; g < W.root; ++g )
    {
        const Node& n = W.levels[level_of_group( g )].nodes[W.group_node[g]];
        V2 o = origin[level_of_group( g )];
        Group *G = &d->groups[g];
        G->x = o.x + n.x; G->y = o.y + n.y; G->w = n.w; G->h = n.h;
        origin[g] = { G->x, G->y + GROUP_TOP };
    }
    for ( int i = 0; i < d->items.count; ++i )
    {
        const Node& n = W.levels[level_of_item( i )].nodes[W.item_node[i]];
        V2 o = origin[level_of_item( i )];
        d->items[i].x = o.x + n.x;
        d->items[i].y = o.y + n.y;
    }
    for ( int w = 0; w < d->wires.count; ++w )
        for ( int r = 0; r < W.wire_refs[w].count; ++r )
        {
            Ref ref = W.wire_refs[w][r];
            V2 o = origin[ref.level];
            const Edge& e = W.levels[ref.level].edges[ref.edge];
            for ( int k = 0; k < e.steps.count; ++k )
            {
                Step s = e.steps[k];
                s.x0 += o.x; s.x1 += o.x; s.xt += o.x; s.g0 += o.x; s.g1 += o.x;
                s.y0 += o.y; s.y1 += o.y;
                push( &d->arena, &d->wires[w].steps, s );
            }
        }
    Rect all = { 0, 0, W.levels[W.root].w, W.levels[W.root].h };
    d->bounds = all;
    if ( d->composite )
    {
        // The edge runs down the two outer columns, with room for the name above everything.
        Rect f = { -1, all.y0 - GROUP_TOP, all.x1 + 1, all.y1 + GROUP_BOTTOM };
        for ( int i = 0; i < d->items.count; ++i )
        {
            const Item& it = d->items[i];
            if ( it.kind == ITEM_INPUT || it.kind == ITEM_SETTING ) f.x0 = it.x + it.w;
            if ( it.kind == ITEM_OUTPUT ) f.x1 = it.x;
        }
        d->frame  = f;
        d->bounds = { min_of( all.x0, f.x0 ), f.y0, max_of( all.x1, f.x1 ), f.y1 };
        room_for_heads( d );
    }
    arena_free( &W.a );
}
