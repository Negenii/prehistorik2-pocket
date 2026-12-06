/*
 * plat_savestate.h - what the engine needs from the console to save and load a state.
 *
 * The console decides when; the engine only answers. Implemented in of_sys.c on the device and
 * by the test harness in verify/blues_trace.c.
 */
#ifndef PLAT_SAVESTATE_H__
#define PLAT_SAVESTATE_H__

#include <stdint.h>

/* 0 = nothing, 1 = the console asks for a state, 2 = the console has a state to load */
int  plat_savestate_poll(void);
/* answer a save request: hand over len bytes; returns 0 on success */
int  plat_savestate_put(const uint8_t *buf, uint32_t len);
/* fetch the state being loaded into buf (at most cap bytes); returns bytes available, <0 on error */
int  plat_savestate_get(uint8_t *buf, uint32_t cap);
/* finish the current request: ok != 0 success, 0 refused/failed */
void plat_savestate_done(int ok);
/* called once at start-up: tell the console how large a state can be */
void plat_savestate_init(uint32_t max_size);

/* Where the program's code and constants live, [lo, hi). A saved state describes pointers into
 * this range by what they point at, so that another build can find the same thing. */
void plat_savestate_const_span(uintptr_t *lo, uintptr_t *hi);

#endif
