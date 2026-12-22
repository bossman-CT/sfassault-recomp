// The effect number the game never set (issues #89 and #259, docs/dev/final-mission-crash.md).
//
// fn_800D335C starts an effect. It reads the effect's number from a u16 table at 0x802D3FE0 (the
// load at 800D3400), at an index its caller gives. Two callers in the final mission's module (m9:
// fn_818E769C and fn_818ECBBC) set that index only while a counter in their object is 0 or 1.
// After that it is whatever their own caller left in r31: the address of an object. The load then
// lies 5 to 6 MB past the end of the console's RAM. Nothing is there on the console, and Dolphin
// gives 0, so the game starts effect 0 and goes on.
//
// The runtime gives zeros for such a read (gcn-recomp, "Panics and faults"), except where the port
// keeps memory of its own: the second pass's room (docs/dev/second-pass.md) lies at those same
// addresses. The number was then drawing data, the effect's record a word far outside its table,
// and the game stopped on the pointer in it. So this load gives 0 past RAM, whatever is there.
#include "runtime.h"

extern "C" int sfassault_past_ram(uint32_t ea) {
    return ea >= 0x80000000u && (ea & 0x3FFFFFFFu) >= RAM_SIZE;
}
