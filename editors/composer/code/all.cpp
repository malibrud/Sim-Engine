// The unity build: one translation unit. load.cpp brings in sec's front end, and goes first so
// that windows.h and its macros come after it.
#include "load.cpp"
#include "edit.cpp"
#include "os_win32.cpp"
#include "render_d3d11.cpp"
#include "canvas.cpp"
#ifdef COMPOSER_TESTS
#include "../tests/tests.cpp"
#else
#include "main.cpp"
#endif
