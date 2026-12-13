
// VC6-only shim. The real implementations live in stdutil\stdutil.cpp
// and the modern CMake build links the stdutil library into the
// debugger, so this file is excluded from debugger\CMakeLists.txt.
// Kept so debugger.dsp needs no edits: the old workspace compiles
// this translation unit exactly as before and gets every symbol
// from the one canonical copy. Do not add debugger-only helpers
// here. Put them in stdutil instead.

#include "stdafx.h"
#include "../stdutil/stdutil.cpp"
