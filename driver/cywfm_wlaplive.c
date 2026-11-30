/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/* Access point mode: requests on a running BSS taken live. */

#include "cywfm_wlaplive.h"

bool
cywfmWlApLive(const struct cywfmWlApLiveIn *in, struct cywfmWlApStep *step)
{

	if (!in->enabled || !in->vapRun || !in->bssUp)
		return (false);
	if (in->req != CYWFM_WL_RESET_HIDESSID)
		return (false);
	step->op = CYWFM_WL_AP_OP_VAR;
	step->cmd = 0;
	step->name = "closednet";
	step->val = in->hidden ? 1 : 0;
	step->soft = false;
	step->bss = false;
	return (true);
}
