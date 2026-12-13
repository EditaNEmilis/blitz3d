
// Shim. The canonical Tabber implementation is blitzide\tabber.cpp.
// The debugger variant of refresh() (SW_SHOWNA, no focus theft) is
// selected there with #ifdef DEBUGGER_EXPORTS, which only this
// project defines. Pulling the file in here keeps debugger.dsp
// untouched while leaving exactly one copy of the code to fix.
#include "stdafx.h"
#include "../blitzide/tabber.cpp"
