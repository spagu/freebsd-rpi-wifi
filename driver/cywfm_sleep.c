/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * The bus sleep state machine (T58, docs/bus-sleep.md, section 4).  No
 * kernel dependencies; the poll thread drives it (cywfm_sleepbus.c):
 *
 *   before a round  cywfmSleepSmBefore(): poll, skip the bus, or wake
 *                   the chip first; then cywfmSleepSmWoke() with the
 *                   result of the wake
 *   after a round   cywfmSleepSmAfter(): stay awake or let the chip
 *                   sleep; then cywfmSleepSmSlept() with the result
 *   to wait         cywfmSleepSmWaitMs(): the time until the next round
 *
 * A failed wake or sleep turns sleeping off for the rest of the load;
 * the machine then only asks for wakes until one succeeds.
 */

#include "cywfm_sleep.h"

static uint32_t
cywfmSleepClamp(uint32_t ms, uint32_t lo)
{

	if (ms < lo)
		return (lo);
	return (ms > CYWFM_SLEEP_MS_MAX ? CYWFM_SLEEP_MS_MAX : ms);
}

/*
 * Start awake, with the idle time counted from now.  The check interval
 * is at least 1 ms; an idle time of 0 lets the chip sleep after the
 * first round without work.
 */
void
cywfmSleepSmInit(struct cywfmSleepSm *sm, bool on, uint32_t idleMs,
    uint32_t checkMs, uint32_t now)
{

	*sm = (struct cywfmSleepSm){ 0 };
	sm->on = on;
	sm->idleMs = cywfmSleepClamp(idleMs, 0);
	sm->checkMs = cywfmSleepClamp(checkMs, 1);
	sm->lastActive = now;
}

/*
 * Before a round.  work: the host has something for the chip (a control
 * command to send or answer to wait for, packets queued) or the chip
 * signalled (a card interrupt, T55).  Asleep, the chip is woken for
 * work, for the periodic look after checkMs, and always once sleeping
 * is off.
 */
enum cywfmSleepAct
cywfmSleepSmBefore(struct cywfmSleepSm *sm, uint32_t now, bool work)
{

	if (!sm->asleep)
		return (CYWFM_SLEEP_GO);
	sm->checkWake = false;
	if (work || !sm->on)
		return (CYWFM_SLEEP_WAKE);
	if (now - sm->sleptAt >= sm->checkMs) {
		sm->checkWake = true;
		return (CYWFM_SLEEP_WAKE);
	}
	return (CYWFM_SLEEP_SKIP);
}

/*
 * Result of a wake.  Returns true when this failure turned sleeping off
 * (the caller logs it once).
 */
bool
cywfmSleepSmWoke(struct cywfmSleepSm *sm, uint32_t now, bool ok)
{
	bool wasOn = sm->on;

	if (ok) {
		sm->asleep = false;
		sm->wakes++;
		if (!sm->checkWake)
			sm->lastActive = now;
		return (false);
	}
	sm->wakeTimeouts++;
	sm->on = false;
	return (wasOn);
}

/*
 * After a round that touched the bus.  active: the round moved frames or
 * the host still has work.  A look that found nothing sleeps again at
 * once; otherwise the chip sleeps after idleMs without work.
 */
enum cywfmSleepAct
cywfmSleepSmAfter(struct cywfmSleepSm *sm, uint32_t now, bool active)
{

	if (active) {
		sm->lastActive = now;
		sm->checkWake = false;
		return (CYWFM_SLEEP_STAY);
	}
	if (!sm->on || sm->asleep)
		return (CYWFM_SLEEP_STAY);
	if (sm->checkWake || now - sm->lastActive >= sm->idleMs)
		return (CYWFM_SLEEP_SLEEP);
	return (CYWFM_SLEEP_STAY);
}

/*
 * Result of a sleep.  The chip counts as asleep either way: after a
 * failed sleep its state is not known, and the next round wakes it
 * (a wake of an awake chip is harmless).  Returns true when this
 * failure turned sleeping off.
 */
bool
cywfmSleepSmSlept(struct cywfmSleepSm *sm, uint32_t now, bool ok)
{
	bool wasOn = sm->on;

	sm->asleep = true;
	sm->sleptAt = now;
	sm->checkWake = false;
	if (ok) {
		sm->sleeps++;
		return (false);
	}
	sm->sleepFails++;
	sm->on = false;
	return (wasOn);
}

/*
 * Milliseconds until the next round: pollMs while awake (or while a wake
 * is owed), the rest of the check interval while asleep.  The poll
 * thread is woken earlier when the host has work.
 */
uint32_t
cywfmSleepSmWaitMs(const struct cywfmSleepSm *sm, uint32_t now,
    uint32_t pollMs)
{
	uint32_t gone;

	if (!sm->asleep || !sm->on)
		return (pollMs);
	gone = now - sm->sleptAt;
	return (gone >= sm->checkMs ? 0 : sm->checkMs - gone);
}
