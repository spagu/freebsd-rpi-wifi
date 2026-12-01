/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * The map between the driver's interface slots and the firmware's
 * interface and bsscfg indexes (docs/multi-vap.md section 3.1);
 * see cywfm_wlif.h.  No locking here: the caller holds the lock of the
 * map it passes (sc->txMtx in the driver).
 */

#ifndef _KERNEL
#include <string.h>
#endif

#include "cywfm_wlif.h"

/* Every index unmapped. */
void
cywfmWlIfMapInit(struct cywfmWlIfMap *map)
{

	memset(map->byIf, -1, sizeof(map->byIf));
	memset(map->byBss, -1, sizeof(map->byBss));
}

/* Forget the indexes of slot. */
void
cywfmWlIfMapDel(struct cywfmWlIfMap *map, unsigned int slot)
{
	size_t i;

	for (i = 0; i < CYWFM_WLIF_NIDX; i++) {
		if (map->byIf[i] == (int8_t)slot)
			map->byIf[i] = -1;
		if (map->byBss[i] == (int8_t)slot)
			map->byBss[i] = -1;
	}
}

/*
 * Map slot to firmware interface ifIdx and bsscfg bssIdx, replacing the
 * slot's earlier indexes.  Refused when an index belongs to another
 * slot (Linux keeps the primary when an IF event would replace it) or
 * when an index or the slot is above 15; the map is unchanged then.
 */
enum cywfmWlIfResult
cywfmWlIfMapAdd(struct cywfmWlIfMap *map, unsigned int slot,
    unsigned int ifIdx, unsigned int bssIdx)
{

	if (ifIdx > CYWFM_WLIF_IDX_MAX || bssIdx > CYWFM_WLIF_IDX_MAX ||
	    slot > CYWFM_WLIF_IDX_MAX)
		return (CYWFM_WLIF_BAD_INDEX);
	if ((map->byIf[ifIdx] >= 0 && map->byIf[ifIdx] != (int8_t)slot) ||
	    (map->byBss[bssIdx] >= 0 && map->byBss[bssIdx] != (int8_t)slot))
		return (CYWFM_WLIF_BUSY);
	cywfmWlIfMapDel(map, slot);
	map->byIf[ifIdx] = (int8_t)slot;
	map->byBss[bssIdx] = (int8_t)slot;
	return (CYWFM_WLIF_OK);
}

/* The slot of firmware interface ifIdx, -1: none. */
int
cywfmWlIfMapByIf(const struct cywfmWlIfMap *map, unsigned int ifIdx)
{

	return (ifIdx > CYWFM_WLIF_IDX_MAX ? -1 : map->byIf[ifIdx]);
}

/* The slot of bsscfg bssIdx, -1: none. */
int
cywfmWlIfMapByBss(const struct cywfmWlIfMap *map, unsigned int bssIdx)
{

	return (bssIdx > CYWFM_WLIF_IDX_MAX ? -1 : map->byBss[bssIdx]);
}

/*
 * An interface_remove may name these indexes: neither is the primary's
 * (0) and both fit the BCDC header and the bsscfg prefix (multi-vap review).
 */
bool
cywfmWlIfRemovable(unsigned int ifIdx, unsigned int bssIdx)
{

	return (ifIdx != 0 && bssIdx != 0 && ifIdx <= CYWFM_WLIF_IDX_MAX &&
	    bssIdx <= CYWFM_WLIF_IDX_MAX);
}