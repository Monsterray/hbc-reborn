/* The agent's code that needs no libogc, so tests/host/test_hbc_agent.py
 * builds it on the PC (under AddressSanitizer). */

#ifndef AGENT_PORTABLE_H
#define AGENT_PORTABLE_H

/* A thread's priority on libogc's LWP_* scale (0-255 on libogc2, 0-127 on
 * libogc 1.x) from the scheduler's core priority (lwp_cntrl.cur_prio):
 * libogc2's __lwp_priofromcore(), which 1.x's 0-127 also follow. */
static inline int agent_prio_from_core(unsigned core) {
	return core & 128 ? 255 ^ core : 128 ^ core;
}

#endif
