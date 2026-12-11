// The compact achievements engine (ra/lean.c), built into the menu for GBA games (gba.c): the
// same file the DS's ARM7 module is built from (ra/dsmod/build.sh).
#pragma GCC diagnostic ignored "-Wunused-function"
// At -O2 GCC can't see that hits_get()/hits_set() read an HC's bits only when walk_hits() set
// them (no counter): a false alarm, and the engine is shared with SAROO's checked copy.
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#include "../ra/lean.c"
