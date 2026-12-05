/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: regulatory domain (iteration 11).
 *
 * The firmware limits channels and transmit power by country, from the
 * regulatory blob loaded at bring-up (clmload).  The country reaches it
 * through the "country" variable (cywfm_wllink.h):
 *
 *  - hw.cywfm.country, a two-letter code set before kldload, is sent
 *    when net80211 attaches, before the channel list is read, so the
 *    list is the one of that country;
 *  - net80211's regdomain is claimed before ieee80211_ifattach() (rules
 *    and sources in cywfm_wlcc.h): the tunable's letters, else
 *    the firmware's own country when net80211 has a number for it.
 *    ifconfig(8) then sends no default regdomain (FCC, US) when it
 *    creates wlan0, so the first create after a load leaves the table
 *    the firmware gave at attach alone; a firmware code without a
 *    number (XX, 00, ...) claims nothing, as before the country claim;
 *  - `ifconfig wlan0 country XX` reaches ic_setregdomain, which holds
 *    the com lock: it only records the code and hands the work to a
 *    task, which sends it, reads the channel list again and makes it
 *    net80211's channel table (cywfmWlChannelsApply()); the table
 *    ifconfig(8) computed from the previous country is replaced.  The
 *    ioctl handler of wlanN waits for that task (cywfmKeysIoctl(), no
 *    lock held there), so the request returns to userland only after
 *    the table is final.
 *    The regulatory power limits of that table (regdomain.xml, one per
 *    channel, never 0) are kept by frequency and given to the new
 *    table (cywfmCountryRegPower()), so `ifconfig wlan0' shows the
 *    country's txpower; channels the table lacked stay at 0 (unknown).
 *    net80211 already refuses the change while a vap runs.
 *
 * With a claimed country and no `country` argument net80211 gets no
 * regdomain from ifconfig(8), so no power limit: txpower stays 0 there.
 *
 * The firmware's answer is logged either way (its default country
 * when none was set).  A code the firmware does not know is refused by
 * the firmware and logged; the channel list then stays as it was.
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
#include <net80211/ieee80211_regdomain.h>

#include "cywfm_bcdc.h"
#include "cywfm_var.h"
#include "cywfm_wlcc.h"
#include "cywfm_wllink.h"

CTASSERT(CYWFM_WL_CC_SKU_DEBUG == SKU_DEBUG);

SYSCTL_DECL(_hw_cywfm);
static char cywfmCountryTun[4] = "";
SYSCTL_STRING(_hw_cywfm, OID_AUTO, country, CTLFLAG_RDTUN, cywfmCountryTun,
    sizeof(cywfmCountryTun),
    "Country code (two letters) sent to the firmware at load; empty: its default");

/* Where net80211's regdomain came from at attach (cywfm_wlcc.h). */
static int	cywfmCountryFrom;
SYSCTL_INT(_hw_cywfm, OID_AUTO, country_claim, CTLFLAG_RD, &cywfmCountryFrom,
    0, "Regdomain claimed at attach: 0 none (firmware country not readable), "
    "1 hw.cywfm.country, 2 firmware country, 3 firmware code unknown to "
    "net80211 (0 and 3: ifconfig sets its default at create)");

static struct task cywfmCountryTask;
static struct mtx cywfmCountryMtx;
static char cywfmCountryWant[3];
static char cywfmCountryFw[3];		/* at attach; "" when not readable */
/* Regulatory limit by frequency from the last ic_setregdomain. */
static struct {
	uint16_t	freq;
	int8_t		dbm;
} cywfmCountryPower[2 * CYWFM_WL_CHAN_MAX];
static size_t	cywfmCountryNPower;
/*
 * A "country" write succeeded since the load: the guard of the "mgmt_frame"
 * writes of external SAE (cywfm_sae.c; until one, a write of 12 bytes or
 * more halted the firmware).  Written by the country task and the attach,
 * read by the ioctl thread: an atomic word.
 */
static volatile u_int cywfmCountryDone;

/* Log the country the firmware has now; cc is "" when not readable. */
static void
cywfmCountryShow(struct cywfmSoftc *sc, char cc[3])
{
	uint8_t buf[CYWFM_WL_COUNTRY_LEN];
	size_t len;
	int error;

	error = cywfmVarGet(sc, "country", buf, sizeof(buf), &len);
	if (error == 0 && cywfmWlCountryGet(buf, len, cc) == CYWFM_WL_OK) {
		printf("cywfm: country of the firmware: %s\n", cc);
		return;
	}
	cc[0] = '\0';
	printf("cywfm: country of the firmware: not readable (errno %d)\n",
	    error);
}

/* Send the two letters; may sleep. */
static int
cywfmCountrySend(struct cywfmSoftc *sc, const char *cc)
{
	uint8_t buf[CYWFM_WL_COUNTRY_LEN];
	size_t len;
	int error;

	if (cywfmWlCountry(cc, buf, sizeof(buf), &len) != CYWFM_WL_OK) {
		printf("cywfm: country \"%.2s\": two letters expected\n", cc);
		return (EINVAL);
	}
	error = cywfmVarSet(sc, "country", buf, len);
	if (error != 0)
		printf("cywfm: country %.2s refused, errno %d\n", cc, error);
	else
		atomic_store_rel_int(&cywfmCountryDone, 1);
	return (error);
}

/* From the task queue: the code from net80211, then the channels. */
static void
cywfmCountryRun(void *arg, int pending __unused)
{
	struct cywfmSoftc *sc = arg;
	char cc[3];

	mtx_lock(&cywfmCountryMtx);
	memcpy(cc, cywfmCountryWant, sizeof(cc));
	mtx_unlock(&cywfmCountryMtx);
	if (cywfmCountrySend(sc, cc) == 0) {
		cywfmWlChannels(sc);
		cywfmWlChannelsApply();
	}
	cywfmCountryShow(sc, cc);
}

/* Keep the limit of each frequency once; country lock held. */
static void
cywfmCountryKeepPower(int nchans, const struct ieee80211_channel chans[])
{
	size_t j;
	int i;

	cywfmCountryNPower = 0;
	for (i = 0; i < nchans; i++) {
		for (j = 0; j < cywfmCountryNPower; j++)
			if (cywfmCountryPower[j].freq == chans[i].ic_freq)
				break;
		if (j < cywfmCountryNPower ||
		    j == nitems(cywfmCountryPower))
			continue;
		cywfmCountryPower[j].freq = chans[i].ic_freq;
		cywfmCountryPower[j].dbm = chans[i].ic_maxregpower;
		cywfmCountryNPower++;
	}
}

/* Regulatory limit in dBm of a frequency, 0 when none is known. */
int8_t
cywfmCountryRegPower(uint16_t freq)
{
	int8_t dbm = 0;
	size_t j;

	mtx_lock(&cywfmCountryMtx);
	for (j = 0; j < cywfmCountryNPower; j++)
		if (cywfmCountryPower[j].freq == freq) {
			dbm = cywfmCountryPower[j].dbm;
			break;
		}
	mtx_unlock(&cywfmCountryMtx);
	return (dbm);
}

/* ic_setregdomain, com lock held: record and defer. */
static int
cywfmCountrySetRegdomain(struct ieee80211com *ic,
    struct ieee80211_regdomain *rd, int nchans,
    struct ieee80211_channel chans[])
{
	uint8_t buf[CYWFM_WL_COUNTRY_LEN];
	size_t len;
	char cc[3];

	cc[0] = rd->isocc[0];
	cc[1] = rd->isocc[1];
	cc[2] = '\0';
	/* No letters (the default country): the firmware keeps its own. */
	if (cywfmWlCountry(cc, buf, sizeof(buf), &len) != CYWFM_WL_OK)
		return (0);
	mtx_lock(&cywfmCountryMtx);
	memcpy(cywfmCountryWant, cc, sizeof(cc));
	cywfmCountryKeepPower(nchans, chans);
	mtx_unlock(&cywfmCountryMtx);
	taskqueue_enqueue(taskqueue_thread, &cywfmCountryTask);
	return (0);
}

/*
 * Before the channel list is read: the tunable, if set.  Logs the
 * country in force.
 */
void
cywfmCountryInit(struct cywfmSoftc *sc)
{

	mtx_init(&cywfmCountryMtx, "cywfm country", NULL, MTX_DEF);
	TASK_INIT(&cywfmCountryTask, 0, cywfmCountryRun, sc);
	if (cywfmCountryTun[0] != '\0')
		(void)cywfmCountrySend(sc, cywfmCountryTun);
	cywfmCountryShow(sc, cywfmCountryFw);
}

/*
 * After cywfmCountryInit() and memset of the com, before
 * ieee80211_ifattach(): the regdomain net80211 starts with
 * (cywfm_wlcc.h), so that ifconfig(8) sends no default at the first
 * create.  ath(4) does the same with its EEPROM's regdomain
 * (ath_getchannels(), if_ath.c 6413-6419 of 15.1).  The channel table
 * is already the firmware's for that country (cywfmWlChannels() after
 * cywfmCountryInit()).  One line per attach.
 */
void
cywfmCountryClaim(struct ieee80211com *ic)
{
	struct cywfmWlCcClaim cl;
	enum cywfmWlCcFrom from;

	from = cywfmWlCcDecide(cywfmCountryTun,
	    cywfmCountryFw[0] != '\0' ? cywfmCountryFw : NULL, &cl);
	cywfmCountryFrom = (int)from;
	if (from != CYWFM_WL_CC_TUNABLE && from != CYWFM_WL_CC_FIRMWARE) {
		printf("cywfm: no regdomain claimed (%s%s%s); ifconfig sets "
		    "its default at create\n", cywfmWlCcFromName(from),
		    cywfmCountryFw[0] != '\0' ? ": " : "", cywfmCountryFw);
		return;
	}
	ic->ic_regdomain.regdomain = cl.regdomain;
	ic->ic_regdomain.country = cl.country;
	ic->ic_regdomain.location = cl.location;
	ic->ic_regdomain.isocc[0] = cl.isocc[0];
	ic->ic_regdomain.isocc[1] = cl.isocc[1];
	printf("cywfm: regdomain from the %s: %.2s (ISO %u)\n",
	    cywfmWlCcFromName(from), cl.isocc, (u_int)cl.country);
}

/*
 * After ieee80211_ifattach(), which sets the default hook.  The
 * regdomain was claimed before it (cywfmCountryClaim()): without a
 * claim ifconfig(8) applies its own default (US) through
 * ic_setregdomain when it creates wlan0, which would undo the tunable
 * (seen on the machine, run G5).
 */
void
cywfmCountryAttach(struct ieee80211com *ic)
{

	ic->ic_setregdomain = cywfmCountrySetRegdomain;
}

/*
 * Before ieee80211_ifdetach(): a queued change is done afterwards.
 * Also after a `country` ioctl (cywfmKeysIoctl()), no lock held: may
 * sleep.
 */
void
cywfmCountryDrain(void)
{

	taskqueue_drain(taskqueue_thread, &cywfmCountryTask);
}

/* True when a "country" write succeeded since the load. */
bool
cywfmCountryWritten(void)
{

	return (atomic_load_acq_int(&cywfmCountryDone) != 0);
}

/* After ieee80211_ifdetach(). */
void
cywfmCountryDetach(struct cywfmSoftc *sc __unused)
{

	taskqueue_drain(taskqueue_thread, &cywfmCountryTask);
	mtx_destroy(&cywfmCountryMtx);
	cywfmCountryFrom = CYWFM_WL_CC_NONE;	/* mirror of the claim */
	cywfmCountryFw[0] = '\0';
	atomic_store_rel_int(&cywfmCountryDone, 0);
}
