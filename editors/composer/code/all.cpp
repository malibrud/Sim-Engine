// The unity build: the composer is one translation unit, and sec another (engine.cpp). load.cpp
// brings in sec's headers, and goes first so that windows.h and its macros come after them.
#include "load.cpp"
#include "edit.cpp"
#include "study.cpp"
#include "os_win32.cpp"
#include "run.cpp"
#include "render_d3d11.cpp"
#include "canvas.cpp"
#ifdef COMPOSER_TESTS
#include "../tests/tests.cpp"
#else
#include "main.cpp"
#endif
