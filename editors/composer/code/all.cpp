// The unity build: the composer is one translation unit, and sec another (engine.cpp). load.cpp
// brings in sec's headers, and goes first so that the system's, with their macros, come after them.
#include "load.cpp"
#include "edit.cpp"
#include "study.cpp"
#ifdef _WIN32
#include "os_win32.cpp"
#include "render_d3d11.cpp"
#else
#include "os_linux.cpp"
#include "render_gl.cpp"
#endif
#include "run.cpp"
#include "canvas.cpp"
#ifdef COMPOSER_TESTS
#include "../tests/tests.cpp"
#else
#include "main.cpp"
#endif
