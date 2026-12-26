#pragma once
// Every color and size the program draws with. The values live in themes/*.theme, plain text
// that is reread when saved, so a look can be tuned with the program open beside it. A field
// is added by one line in THEME_FIELDS; the values here are the fallback.
#include "os.h"

//          type   name              fallback
#define THEME_FIELDS( COLOR, NUMBER ) \
    COLOR(  window_bg,        0x16181cff ) \
    COLOR(  panel_bg,         0x1d2025ff ) \
    COLOR(  panel_header,     0x23272dff ) \
    COLOR(  panel_line,       0x2f343cff ) \
    COLOR(  text,             0xd9dde3ff ) \
    COLOR(  text_muted,       0x8a929eff ) \
    COLOR(  accent,           0x5aa9e6ff ) \
    COLOR(  hover,            0xffffff12 ) \
    COLOR(  press,            0xffffff22 ) \
    COLOR(  field_bg,         0x14161aff ) \
    COLOR(  tooltip_bg,       0x2a2f37ff ) \
    COLOR(  warn,             0xe0a458ff ) \
    COLOR(  error,            0xe5686aff ) \
    COLOR(  canvas_bg,        0x16181cff ) \
    COLOR(  grid,             0xffffff10 ) \
    COLOR(  grid_dot,         0xffffff40 ) \
    COLOR(  group_bg,         0xffffff07 ) \
    COLOR(  group_line,       0x3a414cff ) \
    COLOR(  group_text,       0x9aa3b0ff ) \
    COLOR(  block_bg,         0x262a31ff ) \
    COLOR(  block_header,     0x2f343dff ) \
    COLOR(  block_line,       0x434a56ff ) \
    COLOR(  block_text,       0xeef1f5ff ) \
    COLOR(  type_text,        0x929baaff ) \
    COLOR(  text_value,       0xecdc8cff ) \
    COLOR(  text_unit,        0xb3a66bff ) \
    COLOR(  text_type,        0x6cc5bdff ) \
    COLOR(  text_state,       0xb9a5ecff ) \
    COLOR(  port_text,        0xb4bcc8ff ) \
    COLOR(  port,             0x8b95a5ff ) \
    COLOR(  pill_bg,          0x2b2a22ff ) \
    COLOR(  pill_line,        0x5d5840ff ) \
    COLOR(  pill_text,        0xd8cf9fff ) \
    COLOR(  setting,          0xd9b04cff ) \
    COLOR(  wire_setting,     0x8a7a4aff ) \
    COLOR(  frame_bg,         0xffffff05 ) \
    COLOR(  frame_line,       0x5c6573ff ) \
    COLOR(  edge_text,        0xd3dae3ff ) \
    COLOR(  edge_input,       0x6fb3f2ff ) \
    COLOR(  edge_output,      0x74d39aff ) \
    COLOR(  wire,             0x77818fff ) \
    COLOR(  wire_in,          0x6fb3f2ff ) \
    COLOR(  wire_out,         0x74d39aff ) \
    COLOR(  select,           0xf2b35cff ) \
    COLOR(  shadow,           0x00000055 ) \
    COLOR(  pkg_project,      0xc49bf0ff ) \
    COLOR(  pkg_math,         0x6fb3f2ff ) \
    COLOR(  pkg_sig,          0x74d39aff ) \
    COLOR(  pkg_kin,          0xf0a868ff ) \
    COLOR(  pkg_net,          0xef7f9cff ) \
    COLOR(  pkg_text,         0x14171cff ) \
    NUMBER( dark,             1     ) \
    NUMBER( ui_size,          14    ) \
    NUMBER( small_size,       12.5  ) \
    NUMBER( mono_size,        13    ) \
    NUMBER( row_height,       24    ) \
    NUMBER( pad,              8     ) \
    NUMBER( ui_radius,        4     ) \
    NUMBER( text_gamma,       0.85  ) \
    NUMBER( grid_px,          20    ) \
    NUMBER( grid_dot_size,    2     ) \
    NUMBER( block_radius,     5     ) \
    NUMBER( block_border,     1     ) \
    NUMBER( block_shadow,     8     ) \
    NUMBER( header_stripe,    3     ) \
    NUMBER( wire_width,       1.6   ) \
    NUMBER( wire_radius,      8     ) \
    NUMBER( port_size,        6     ) \
    NUMBER( fade_others,      0.28  ) \
    NUMBER( tip_delay_ms,     350   ) \
    NUMBER( anim_ms,          55    )

#define AS_COLOR( name, value )  Color name = value;
#define AS_NUMBER( name, value ) float name = (float)value;
struct Theme { THEME_FIELDS( AS_COLOR, AS_NUMBER ) };
#undef AS_COLOR
#undef AS_NUMBER

struct ThemeField { const char *name; bool color; size_t offset; };
#define F_COLOR( name, value )  { #name, true,  offsetof( Theme, name ) },
#define F_NUMBER( name, value ) { #name, false, offsetof( Theme, name ) },
static const ThemeField THEME_TABLE[] = { THEME_FIELDS( F_COLOR, F_NUMBER ) };
#undef F_COLOR
#undef F_NUMBER

// `name = #rrggbb`, `#rrggbbaa` or a number; `//` starts a comment. Returns how many lines it
// could not use, and names the first in `bad`.
static int theme_parse( Theme *t, Str text, char *bad, int bad_cap )
{
    int errors = 0;
    for ( int i = 0; i < text.n; )
    {
        char line[256];
        int n = 0;
        while ( i < text.n && text.p[i] != '\n' ) { if ( n < 255 ) line[n++] = text.p[i]; ++i; }
        ++i;
        line[n] = 0;
        if ( char *c = strstr( line, "//" ) ) *c = 0;
        char name[64], value[64];
        int got = sscanf( line, " %63[a-z0-9_] = %63s", name, value );
        if ( got <= 0 ) { char any; if ( sscanf( line, " %c", &any ) != 1 ) continue; }
        bool ok = false;
        for ( const ThemeField& f : THEME_TABLE )
        {
            if ( got != 2 || strcmp( f.name, name ) ) continue;
            char *end = value;
            if ( f.color && value[0] == '#' )
            {
                u32 v = (u32)strtoul( value + 1, &end, 16 );
                int digits = (int)( end - value ) - 1;
                ok = !*end && ( digits == 6 || digits == 8 );
                if ( ok ) *(Color *)( (u8 *)t + f.offset ) = digits == 6 ? ( v << 8 ) | 0xff : v;
            }
            else if ( !f.color )
            {
                float v = strtof( value, &end );
                ok = end != value && !*end;
                if ( ok ) *(float *)( (u8 *)t + f.offset ) = v;
            }
        }
        if ( !ok && !errors++ ) snprintf( bad, bad_cap, "%s", line );
    }
    return errors;
}
