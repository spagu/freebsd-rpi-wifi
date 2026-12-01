/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: access point mode, firmware commands for one station (T46,
 * T47; docs/hostap-net80211.md, sections 1.3, 2.3 and 2.4): removal
 * (201) and, behind hw.cywfm.ap_scb_authorize, authorisation (121, 122).
 *
 * net80211 removes a station by sending it a deauthentication or a
 * disassociation through ic_send_mgmt: hostapd's MLME requests, the
 * disassociation of every station when the vap leaves RUN, the error
 * response of ieee80211_node_join() when all association IDs are taken.
 * No frame net80211 builds reaches the air through this chip, so for a
 * hostap vap cywfmApSendMgmt() turns those into the firmware command
 * SCB_DEAUTHENTICATE_FOR_REASON (201) and returns 0.  Every other frame,
 * and every frame of a station vap, goes on to the handler net80211
 * installed, as before.
 *
 * The hook runs with the com lock held, in a callout or in an ioctl:
 * it only queues {command, address, reason, BSS generation} under
 * cywfmApCmdMtx, a leaf lock, and enqueues a task on taskqueue_thread.
 * That is the queue of the key task (cywfm_keys.c), so a command stays
 * behind the keys queued before it.  The task sends the commands; one
 * of an older BSS generation (cywfm_ap.c), or queued while no BSS runs,
 * is dropped and counted.  Compiled, never run on a board.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/taskqueue.h>
#include <machine/atomic.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>

#include "cywfm_bcdc.h"
#include "cywfm_var.h"
#include "cywfm_wlap.h"

#define	CYWFM_AP_CMDQ_LEN	16

/* One queued station command. */
struct cywfmApCmd {
	uint32_t	cmd;		/* 201, 121 or 122 */
	uint8_t		addr[IEEE80211_ADDR_LEN];
	uint16_t	reason;		/* 802.11 reason code, 201 only */
	u_int		gen;		/* BSS generation when queued */
};

static struct mtx cywfmApCmdMtx;
static struct task cywfmApCmdTask;
static struct cywfmApCmd cywfmApCmdQ[CYWFM_AP_CMDQ_LEN];
static u_int	cywfmApCmdHead, cywfmApCmdCount;
static int	(*cywfmApSendMgmtSaved)(struct ieee80211_node *, int, int);

SYSCTL_DECL(_hw_cywfm);
static int	cywfmApScbAuthorize;
SYSCTL_INT(_hw_cywfm, OID_AUTO, ap_scb_authorize, CTLFLAG_RWTUN,
    &cywfmApScbAuthorize, 0,
    "Access point: 1: SET_SCB_(DE)AUTHORIZE (121, 122) when hostapd "
    "(un)authorises a station; 0: net80211's flag only");
static u_int	cywfmApKicks, cywfmApCmdDropped;
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ap_kicks, CTLFLAG_RD, &cywfmApKicks, 0,
    "Access point: station removals sent to the firmware (command 201), "
    "every one: a kick, hostapd's own after a failed handshake, a refused "
    "association");
SYSCTL_UINT(_hw_cywfm, OID_AUTO, ap_cmd_dropped, CTLFLAG_RD,
    &cywfmApCmdDropped, 0,
    "Access point: station commands dropped (queue full, BSS gone)");

/*
 * Queue command cmd for the station addr while a BSS runs; any context
 * that may take a leaf mutex.
 */
static void
cywfmApCmdQueue(uint32_t cmd, const uint8_t *addr, uint16_t reason)
{
	struct cywfmApCmd *c;
	bool up;
	u_int gen;

	gen = cywfmApGen(&up);
	if (!up)
		return;		/* nothing in the firmware to change */
	mtx_lock(&cywfmApCmdMtx);
	if (cywfmApCmdCount == CYWFM_AP_CMDQ_LEN) {
		mtx_unlock(&cywfmApCmdMtx);
		atomic_add_int(&cywfmApCmdDropped, 1);
		printf("cywfm: ap: station command queue full, command %u "
		    "dropped\n", cmd);
		return;
	}
	c = &cywfmApCmdQ[(cywfmApCmdHead + cywfmApCmdCount) %
	    CYWFM_AP_CMDQ_LEN];
	c->cmd = cmd;
	IEEE80211_ADDR_COPY(c->addr, addr);
	c->reason = reason;
	c->gen = gen;
	cywfmApCmdCount++;
	mtx_unlock(&cywfmApCmdMtx);
	taskqueue_enqueue(taskqueue_thread, &cywfmApCmdTask);
}

/* Remove the station addr in the firmware (design 2.3). */
void
cywfmApKick(const uint8_t *addr, uint16_t reason)
{

	cywfmApCmdQueue(CYWFM_BCDC_CMD_SCB_DEAUTH_REASON, addr, reason);
}

/*
 * hostapd authorised (on) or unauthorised a station: net80211 changed
 * only IEEE80211_NODE_AUTH, which the data path reads.  Whether the
 * firmware also wants command 121 is unverified (firmware 5): sent only
 * with hw.cywfm.ap_scb_authorize=1.  From the ioctl, no lock held.
 * hostapd closes the port of every station that joins (its 802.1X
 * state machine starts in DISCONNECTED, eapol_auth_sm.c), so the
 * unauthorised line comes with every join: logged with hw.cywfm.debug
 * only (T78).
 */
void
cywfmApAuthorize(const uint8_t *addr, bool on)
{

	if (on || cywfmDebug)
		printf("cywfm: ap: hostapd %s a station%s\n", on ?
		    "authorised" : "unauthorised", cywfmApScbAuthorize != 0 ?
		    "" : " (no firmware command, hw.cywfm.ap_scb_authorize=0)");
	if (cywfmApScbAuthorize != 0)
		cywfmApCmdQueue(on ? CYWFM_BCDC_CMD_SET_SCB_AUTHORIZE :
		    CYWFM_BCDC_CMD_SET_SCB_DEAUTHORIZE, addr, 0);
}

/* Send one command; from the task, may sleep. */
static void
cywfmApCmdSend(struct cywfmSoftc *sc, const struct cywfmApCmd *c)
{
	uint8_t buf[CYWFM_WL_SCBVAL_LEN];
	enum cywfmWlResult res;
	int32_t status = 0;
	size_t len;
	int error;

	if (c->cmd == CYWFM_BCDC_CMD_SCB_DEAUTH_REASON)
		res = cywfmWlScbVal(buf, sizeof(buf), c->reason, c->addr,
		    &len);
	else
		res = cywfmWlApScbAddr(buf, sizeof(buf), c->addr, &len);
	/* T54: on the access point's interface, 0 when it is alone. */
	error = res != CYWFM_WL_OK ? EINVAL : cywfmCtlCallIf(sc, cywfmApLocIf(),
	    c->cmd, true, buf, len, len, NULL, 0, NULL, &status);
	if (c->cmd == CYWFM_BCDC_CMD_SCB_DEAUTH_REASON)
		atomic_add_int(&cywfmApKicks, 1);
	printf("cywfm: ap: station %s (command %u, reason %u, generation "
	    "%u): firmware status %d, errno %d, address %6D\n",
	    c->cmd == CYWFM_BCDC_CMD_SCB_DEAUTH_REASON ? "removed" :
	    c->cmd == CYWFM_BCDC_CMD_SET_SCB_AUTHORIZE ? "authorised" :
	    "unauthorised", c->cmd, c->reason, c->gen, status, error,
	    c->addr, ":");
}

/*
 * Remove the station addr in the firmware now, with no BSS check: a
 * station the firmware took while net80211 has no BSS running, so the
 * queue would refuse it.  The event task only, may sleep.
 */
void
cywfmApKickNow(struct cywfmSoftc *sc, const uint8_t *addr, uint16_t reason)
{
	struct cywfmApCmd c;
	bool up;

	c.cmd = CYWFM_BCDC_CMD_SCB_DEAUTH_REASON;
	IEEE80211_ADDR_COPY(c.addr, addr);
	c.reason = reason;
	c.gen = cywfmApGen(&up);
	cywfmApCmdSend(sc, &c);
}

/* The task: send the queued commands of the running BSS in order. */
static void
cywfmApCmdRun(void *arg, int pending __unused)
{
	struct cywfmSoftc *sc = arg;
	struct cywfmApCmd c;
	bool up;

	for (;;) {
		mtx_lock(&cywfmApCmdMtx);
		if (cywfmApCmdCount == 0) {
			mtx_unlock(&cywfmApCmdMtx);
			return;
		}
		c = cywfmApCmdQ[cywfmApCmdHead];
		cywfmApCmdHead = (cywfmApCmdHead + 1) % CYWFM_AP_CMDQ_LEN;
		cywfmApCmdCount--;
		mtx_unlock(&cywfmApCmdMtx);
		if (cywfmApGen(&up) != c.gen || !up) {
			atomic_add_int(&cywfmApCmdDropped, 1);
			if (cywfmDebug)
				printf("cywfm: ap: command %u of generation %u "
				    "dropped: BSS gone\n", c.cmd, c.gen);
			continue;
		}
		cywfmApCmdSend(sc, &c);
	}
}

/*
 * ic_send_mgmt of the com (design 1.3), com lock possibly held: for a
 * hostap vap a deauthentication or disassociation of a station, or a
 * refused association response, becomes command 201 and no frame;
 * everything else goes to net80211's handler.
 */
static int
cywfmApSendMgmt(struct ieee80211_node *ni, int type, int arg)
{
	struct ieee80211vap *vap = ni->ni_vap;

	if (vap->iv_opmode != IEEE80211_M_HOSTAP || ni == vap->iv_bss)
		return (cywfmApSendMgmtSaved(ni, type, arg));
	switch (type) {
	case IEEE80211_FC0_SUBTYPE_DEAUTH:
	case IEEE80211_FC0_SUBTYPE_DISASSOC:
		cywfmApKick(ni->ni_macaddr, (uint16_t)arg);
		return (0);
	case IEEE80211_FC0_SUBTYPE_ASSOC_RESP:
	case IEEE80211_FC0_SUBTYPE_REASSOC_RESP:
		if (arg == IEEE80211_STATUS_SUCCESS)
			break;
		cywfmApKick(ni->ni_macaddr, IEEE80211_REASON_ASSOC_TOOMANY);
		return (0);
	default:
		break;
	}
	return (cywfmApSendMgmtSaved(ni, type, arg));
}

/* After ieee80211_ifattach(), which set net80211's ic_send_mgmt. */
void
cywfmApKickAttach(struct cywfmSoftc *sc, struct ieee80211com *ic)
{

	mtx_init(&cywfmApCmdMtx, "cywfm ap cmds", NULL, MTX_DEF);
	TASK_INIT(&cywfmApCmdTask, 0, cywfmApCmdRun, sc);
	cywfmApCmdHead = cywfmApCmdCount = 0;
	atomic_store_int(&cywfmApKicks, 0);
	atomic_store_int(&cywfmApCmdDropped, 0);
	cywfmApSendMgmtSaved = ic->ic_send_mgmt;
	ic->ic_send_mgmt = cywfmApSendMgmt;
}

/* After ieee80211_ifdetach(), with the poll thread still running. */
void
cywfmApKickDetach(struct cywfmSoftc *sc __unused)
{

	taskqueue_drain(taskqueue_thread, &cywfmApCmdTask);
	cywfmApCmdCount = 0;
	mtx_destroy(&cywfmApCmdMtx);
}
