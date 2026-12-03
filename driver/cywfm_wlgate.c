/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * The ioctl gate of the vaps; see cywfm_wlgate.h.  No locks, no
 * atomics: the caller serialises every call.
 */

#include "cywfm_wlgate.h"

/* The entry of a slot, or NULL when the slot is out of range. */
static struct cywfmWlGateEnt *
cywfmWlGateEnt(struct cywfmWlGate *g, int slot)
{

	if (slot < 0 || slot >= CYWFM_WL_GATE_SLOTS)
		return (NULL);
	return (&g->ent[slot]);
}

/*
 * The slot takes the key (the vap's ifnet).  False when the slot is out of
 * range or calls are still in progress: a driver bug the caller logs.
 */
bool
cywfmWlGateOpen(struct cywfmWlGate *g, unsigned int slot, const void *key)
{
	struct cywfmWlGateEnt *e;

	e = cywfmWlGateEnt(g, (int)slot);
	if (e == NULL || e->calls != 0)
		return (false);
	e->key = key;
	e->closing = false;
	return (true);
}

/* The slot of the open entry with this key, one more call in it; -1: none. */
int
cywfmWlGateEnter(struct cywfmWlGate *g, const void *key)
{
	int i;

	if (key == NULL)
		return (-1);
	for (i = 0; i < CYWFM_WL_GATE_SLOTS; i++) {
		if (g->ent[i].key == key) {
			g->ent[i].calls++;
			return (i);
		}
	}
	return (-1);
}

/* One call less; true when the last one left a closing entry (wake it). */
bool
cywfmWlGateExit(struct cywfmWlGate *g, int slot)
{
	struct cywfmWlGateEnt *e;

	e = cywfmWlGateEnt(g, slot);
	if (e == NULL || e->calls == 0)
		return (false);
	e->calls--;
	return (e->calls == 0 && e->closing);
}

/* Refuse new calls; returns the calls still in progress. */
unsigned int
cywfmWlGateClose(struct cywfmWlGate *g, unsigned int slot)
{
	struct cywfmWlGateEnt *e;

	e = cywfmWlGateEnt(g, (int)slot);
	if (e == NULL)
		return (0);
	e->key = NULL;
	e->closing = true;
	return (e->calls);
}

/* The next step of the delete's wait: logs once, never gives up. */
enum cywfmWlGateStep
cywfmWlGateWaitStep(unsigned int calls, unsigned int waitedMs, bool logged)
{

	if (calls == 0)
		return (CYWFM_WL_GATE_DONE);
	if (!logged && waitedMs >= CYWFM_WL_GATE_LOG_MS)
		return (CYWFM_WL_GATE_LOG);
	return (CYWFM_WL_GATE_WAIT);
}

/* The wait is over. */
void
cywfmWlGateDone(struct cywfmWlGate *g, unsigned int slot)
{
	struct cywfmWlGateEnt *e;

	e = cywfmWlGateEnt(g, (int)slot);
	if (e != NULL)
		e->closing = false;
}
