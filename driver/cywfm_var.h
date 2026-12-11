/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: state and interfaces shared by the kernel files of the module.
 *
 *   cywfm.c           sysctl nodes, bring-up sequence, start and stop
 *   cywfm_bus.c       the bus operations in use: CMD52, CMD53, dispatch
 *   cywfm_mmcbr.c     bus "mmcbr" (classic MMC stack): module events,
 *                     stages host to bus, shut-down
 *   cywfm_sdiob.c     bus "sdiob" (kernels with MMCCAM): driver on SDIO
 *                     function 1, CMD52 and CMD53 through the kernel
 *   cywfm_sdiob_cam.c bus "sdiob": width and clock of the controller
 *   cywfm_host.c      SDHCI controller access through the bridge interface
 *   cywfm_pins.c      pin routing of the controller, order of the power-up
 *   cywfm_wlon.c      the WL_ON power line of the chip
 *   cywfm_board.[ch]  what differs between boards (kernel-independent)
 *   cywfm_card.c      card identification on "mmcbr": CMD5, CMD3, CMD7,
 *                     CIS
 *   cywfm_io.c        CMD52, CMD53, bus width and clock on "mmcbr"
 *   cywfm_backplane.c function 1, backplane clock and access
 *   cywfm_core.c      one core: is-up test, disable, reset
 *   cywfm_cores.c     chip ID, core list from the EROM, CPU choice, halt, RAM size
 *   cywfm_cr4.c       CPU operations of the ARM Cortex-R4
 *   cywfm_cm3.c       CPU operations of the ARM Cortex-M3 and memory core
 *   cywfm_firmware.c  firmware files through firmware(9), packed NVRAM
 *   cywfm_download.c  firmware download, CPU start, HT clock, function 2
 *   cywfm_poll.c      poll thread: interrupt status, mailbox; lock order
 *   cywfm_sleepbus.c  bus sleep: hooks of the poll thread
 *   cywfm_srsetup.c   save/restore engine: probe and set-up
 *   cywfm_frame.c     frames on function 2: receive, dispatch, the
 *                     control slot
 *   cywfm_ctl.c       synchronous firmware commands
 *   cywfm_ctlvar.c    named variables, 32-bit commands
 *   cywfm_fwinit.c    settings, version, MAC, regulatory blob
 *   cywfm_events.c    firmware events: queue and dispatch task
 *   cywfm_evhandlers.c  event table, handlers, event mask
 *   cywfm_wlan.c      net80211 com cywfm0 and its station or hostap vap
 *   cywfm_scan.c      net80211 scans run by the firmware
 *   cywfm_assoc.c     association run by the firmware, events to states
 *   cywfm_keys.c      WPA keys into the chip
 *   cywfm_keygroup.c  group and WEP keys sent again (WEP join, BSS start)
 *   cywfm_ap.c        access point: BSS start and stop
 *   cywfm_apsta.c     access point: firmware station events to nodes
 *   cywfm_apkick.c    access point: station removal and authorisation
 *                     commands, the ic_send_mgmt hook
 *   cywfm_apdata.c    access point: per-station receive and transmit
 *                     rules
 *   cywfm_ifnet.c     transmit queues between net80211 and the poll
 *                     thread, data path statistics
 *   cywfm_ifstate.c   interface entries: vap, RUN, port, key gate
 *   cywfm_iface.c     a second interface: rules, creation, removal
 *   cywfm_ifacefw.c   a second interface: firmware requests, IF event
 *   cywfm_ifacerule.c a second interface: vap combinations, address
 *   cywfm_wlstate.c   iv_newstate wrapper: net80211's parking absorbed
 *   cywfm_apif.c      where the access point's BSS runs
 *   cywfm_apfollow.c  station join rules, the access point follows
 *   cywfm_datapath.c  data frames from the poll thread: send, receive,
 *                     flow control
 *   cywfm_diag.c      diagnostics that do not touch the chip
 *   cywfm_guard.c     keeps the SD card controller idle during commands
 *   cywfm_irqfix.c    status filter for the shared SDHCI interrupt
 *
 * Kernel-independent helpers: cywfm_sdio.[ch], cywfm_cccr.c,
 * cywfm_wlif.[ch] (second firmware interface), cywfm_wlmvap.[ch]
 * (station beside an access point: decisions),
 * cywfm_chip.[ch], cywfm_sleep.[ch] and cywfm_srcap.c (bus sleep),
 * cywfm_erom.[ch], cywfm_fw.[ch], cywfm_irq.[ch],
 * cywfm_sdpcm.[ch], cywfm_bcdc.[ch], cywfm_event.[ch],
 * cywfm_data.[ch], cywfm_wlscan.[ch], cywfm_wlkey.[ch], cywfm_wlgate.[ch]
 * (ioctl gate of the vaps) and the access
 * point files cywfm_wlap.[ch], cywfm_wlapsta.c, cywfm_wlapsec.c,
 * cywfm_wlapcfg.[ch], tested on the host in tests/.
 */

#ifndef _CYWFM_VAR_H_
#define	_CYWFM_VAR_H_

#include <sys/_task.h>
#include <sys/mbuf.h>
#include <sys/socket.h>

#include <dev/mmc/mmcreg.h>

#include <net/if.h>

#include "cywfm_bcdc.h"
#include "cywfm_board.h"
#include "cywfm_data.h"
#include "cywfm_erom.h"
#include "cywfm_event.h"
#include "cywfm_fw.h"
#include "cywfm_sdpcm.h"
#include "cywfm_sdpcmseq.h"
#include "cywfm_seqring.h"
#include "cywfm_start.h"
#include "cywfm_state.h"
#include "cywfm_wlif.h"
#include "cywfm_wlkey.h"
#include "cywfm_wlmvap.h"
#include "cywfm_wlonrule.h"

#define	CYWFM_NUM_MUX_PINS	12	/* GPIO 48-53 and 34-39 */
#define	CYWFM_FUNC_NAME_LEN	8	/* "input", "alt3", ... */
#define	CYWFM_XFER_MAX		512	/* largest CMD53 byte-mode transfer */
/*
 * Function 1 block size.  It also caps a byte-mode CMD53: the card takes
 * at most min(block size, 512) bytes in one (a 512-byte write failed
 * with EIO).
 */
#define	CYWFM_F1_BLOCK_SIZE	64
/*
 * Largest CMD53 block-mode transfer (cywfm_ioblock.c): 64 blocks
 * of 512 bytes, a whole aggregate of 32 KB (CYWFM_GLOM_MAX_SUPER).
 */
#define	CYWFM_BLOCK_XFER_MAX	32768
#define	CYWFM_CHIP_NAME_LEN	16
#define	CYWFM_MAX_GUARDS	2	/* other sdhci_bcm controllers held */
#define	CYWFM_BOARD_LEN		64	/* board name from the device tree */
/*
 * Control slot: a command goes out in up to CYWFM_BCDC_TX_MAX
 * bytes, an answer's buffer comes back in up to CYWFM_BCDC_MSG_MAX;
 * both cross the bus in transfers of one block (cywfm_frame.c).
 */
#define	CYWFM_CTL_TX_MAX	CYWFM_BCDC_TX_MAX
#define	CYWFM_CTL_RX_MAX	CYWFM_BCDC_MSG_MAX
/* A named variable's request (name, NUL, value) built on the stack. */
#define	CYWFM_VAR_MAX		(CYWFM_XFER_MAX - CYWFM_SDPCM_HDR_LEN -	\
				    CYWFM_BCDC_HDR_LEN)
#define	CYWFM_FW_VERSION_LEN	128
#define	CYWFM_CLM_VERSION_LEN	256
#define	CYWFM_MAC_LEN		6
#define	CYWFM_EV_QLEN		16	/* events waiting for the task */
/* Event data kept in full: a scan result holds a whole BSS record. */
#define	CYWFM_EV_DATA_MAX	CYWFM_SDPCM_MAX_FRAME
#define	CYWFM_TXQ_MAX		128	/* packets waiting for the chip */
/*
 * Firmware interfaces the driver keeps (docs/multi-vap.md section
 * 3.1); entry 0 is the primary interface, the only one before multi-vap.
 */
#define	CYWFM_IF_MAX		2
#define	CYWFM_IF_PRIMARY	0
#define	CYWFM_IF_SECOND		1

#define	CYWFM_BRIDGE_DRIVER	"sdhci_bcm"
#define	CYWFM_FDT_UNIT		"@7e300000"	/* Arasan SDHCI */

struct firmware;
struct ieee80211com;
struct ieee80211_node;
struct ieee80211vap;
struct ieee80211req;
struct ifnet;
struct taskqueue;
struct cywfmTrapRec;

struct cywfmSoftc;

/*
 * What differs between the CPU cores a chip can have (cywfm_cr4.c,
 * cywfm_cm3.c); chosen from the core list by cywfmCoresScan().
 */
struct cywfmCpuOps {
	const char	*name;
	bool		resetVector;	/* host writes it to address 0 */
	int		(*halt)(struct cywfmSoftc *sc);
	int		(*ramSize)(struct cywfmSoftc *sc, uint32_t *size,
			    u_int *banks);
	int		(*release)(struct cywfmSoftc *sc);
};

/*
 * What differs between the two ways to the chip (cywfm_bus.c).  A build
 * holds one of them: "mmcbr" drives the controller of the classic MMC
 * stack itself, "sdiob" is a driver on the kernel's SDIO bus.  Optional
 * operations may be NULL.
 */
struct cywfmBusOps {
	const char	*name;
	bool		warm;		/* the chip keeps its power over a reload */
	bool		boardTune;	/* profile tuning defaults apply */
	void		(*load)(struct cywfmSoftc *sc);		/* optional */
	void		(*unload)(struct cywfmSoftc *sc);	/* optional */
	/* The stages below func1; true when the sequence goes on. */
	bool		(*up)(struct cywfmSoftc *sc);
	/* Undo them, backplane first; EBUSY: a request is still out. */
	int		(*down)(struct cywfmSoftc *sc);
	/* Keep other users of a shared controller away; optional. */
	void		(*hold)(struct cywfmSoftc *sc, bool on);
	bool		(*stuck)(struct cywfmSoftc *sc);	/* optional */
	bool		(*pollAllowed)(struct cywfmSoftc *sc);
	/* SDIO card interrupt at the host, on or off; optional. */
	int		(*cardIntr)(struct cywfmSoftc *sc, bool on);
	/* Optional; without it the block size is written to the card. */
	int		(*setBlockSize)(struct cywfmSoftc *sc, uint8_t func,
			    uint16_t size);
	int		(*rwDirect)(struct cywfmSoftc *sc, bool write,
			    uint8_t func, uint32_t addr, uint8_t *data);
	int		(*rwExtended)(struct cywfmSoftc *sc, bool write,
			    uint8_t func, uint32_t addr, bool incrAddr,
			    void *buf, size_t len);
	/*
	 * Optional: CMD53 in block mode, blocks of the function's
	 * block size, to a fixed address (a FIFO).  Without it every
	 * CMD53 runs in byte mode.
	 */
	int		(*rwBlocks)(struct cywfmSoftc *sc, bool write,
			    uint8_t func, uint32_t addr, void *buf,
			    u_int blocks);
};

/* The group and WEP keys of a vap, copied (cywfm_keygroup.c). */
struct cywfmGroupKeys {
	uint8_t		key[CYWFM_WL_WEP_NKEY][CYWFM_WL_KEY_MAX]; /* TKIP: 32 */
	size_t		len[CYWFM_WL_WEP_NKEY];		/* 0: no key */
	enum cywfmWlAlgo algo[CYWFM_WL_WEP_NKEY];
	u_int		tx;		/* WEP transmit key, iv_def_txkey */
	bool		ap;		/* a hostap vap's: TKIP as given */
};

/*
 * One firmware interface and its vap (cywfm_ifnet.c,
 * cywfm_eapol.c).  Under sc->txMtx, a leaf lock: vap and ifp,
 * ifRunning, portOpen, the key gate, txQ and the held EAPOL frame.
 */
struct cywfmIf {
	struct ieee80211vap *vap;	/* NULL when none */
	struct ifnet	*ifp;		/* its interface */
	bool		ifRunning;	/* vap in RUN: packets may pass */
	bool		portOpen;	/* all of them, not only EAPOL */
	bool		txGate;		/* a pairwise key is on its way */
	u_int		txGateLeft;	/* packets that may still leave */
	struct mbufq	txQ;
	struct mbuf	*eapolHeld;	/* EAPOL frame from before RUN */
	sbintime_t	eapolHeldAt;	/* uptime when it came */
	uint8_t		ifIdx;		/* firmware interface (BCDC index) */
	uint8_t		bssIdx;		/* firmware bsscfg */
};

/* One decoded event waiting for the dispatch task (cywfm_events.c). */
struct cywfmEvQEntry {
	struct cywfmEvent ev;
	size_t		dataLen;	/* bytes kept in data */
	uint8_t		data[CYWFM_EV_DATA_MAX];
};

struct cywfmSoftc {
	const struct cywfmBusOps *bus;	/* set before cywfmStart() */
	device_t	dev;		/* function 1 device, NULL on "mmcbr" */
	device_t	mmcDev;		/* idle mmc bus on the Wi-Fi slot */
	device_t	bridgeDev;	/* its SDHCI controller */
	struct mtx	reqMtx;
	struct mmc_command reqCmd;	/* the one request in flight */
	struct mmc_request req;
	struct mmc_data	reqData;
	/*
	 * Data buffer of the request.  It belongs to the softc and not to
	 * the caller so that a request that completes late (after the wait
	 * gave up) still writes into valid memory.
	 *
	 * Aligned to its own size: the controller of the Pi boards
	 * (sdhci_bcm) moves each 512-byte piece by DMA, one DMA run per
	 * physical segment.  A buffer that crosses a page takes two runs
	 * and a second DMA interrupt per piece, and one that is not on a
	 * cache line goes through busdma bounce pages.  Where the softc
	 * fields put it decided both; once it crossed a page, and
	 * transmit from the board fell by about 11% (docs/boards.md, R1c).
	 */
	uint32_t	reqBuf[CYWFM_XFER_MAX / sizeof(uint32_t)]
			    __aligned(CYWFM_XFER_MAX);
	/* The same for block-mode transfers (cywfm_ioblock.c). */
	uint32_t	reqBlockBuf[CYWFM_BLOCK_XFER_MAX / sizeof(uint32_t)]
			    __aligned(CYWFM_XFER_MAX);
	/*
	 * Function 2 blocks per block-mode CMD53; 0: byte mode only, the
	 * default (hw.cywfm.f2_block, cywfm_ioblock.c).
	 */
	u_int		f2BlockMax;
	u_int		f2BlockCmds;	/* block-mode CMD53 sent */
	bool		reqPending;	/* sent, completion not seen yet */
	bool		hostHeld;
	bool		warmChip;	/* not power-cycled before this load */
	bool		powered;
	uint16_t	rca;

	/* What the card reported; exported through sysctl. */
	u_int		ocr;
	u_int		numFuncs;
	u_int		vendor;
	u_int		device;

	/* Iteration 2: bus, function 1, backplane. */
	bool		busFast;	/* card and host left 1-bit/ID clock */
	bool		func1Enabled;
	bool		alpForced;	/* clock request written to the chip */
	bool		bpWindowValid;
	uint32_t	bpWindow;	/* window the chip currently holds */
	u_int		busWidth;	/* bits, as set on both sides */
	u_int		busClock;	/* Hz, as the host set it */
	u_int		chipIdReg;	/* raw chip ID register */
	u_int		chipId;
	u_int		chipRev;
	u_int		chipBusType;
	char		chipName[CYWFM_CHIP_NAME_LEN];

	/* Iteration 3: cores, CPU, RAM. */
	uint32_t	eromAddr;
	u_int		eromWords;	/* read, end marker included */
	uint32_t	erom[CYWFM_EROM_MAX_WORDS];
	struct cywfmCore cores[CYWFM_MAX_CORES];
	u_int		numCores;
	const struct cywfmCore *cpuCore;	/* ARM Cortex-R4 or Cortex-M3 */
	const struct cywfmCore *memCore;	/* memory core, Cortex-M3 only */
	const struct cywfmCpuOps *cpuOps;	/* chosen from the core list */
	const struct cywfmCore *d11Core;	/* 802.11 MAC and PHY */
	const struct cywfmCore *sdioCore;	/* SDIO device core */
	bool		cpuHalted;
	u_int		ramBase;
	u_int		ramSize;	/* bytes */

	/* Iteration 4: firmware files. */
	char		board[CYWFM_BOARD_LEN];
	const struct cywfmBoard *boardInfo;	/* profile, set before pins */
	bool		fwHasClm;	/* a regulatory file is part of the set */
	const struct firmware *fw[CYWFM_FW_NUM_KINDS];
	u_int		fwBytes[CYWFM_FW_NUM_KINDS];
	uint8_t		*nvram;		/* packed, M_CYWFM */
	u_int		nvramLen;
	struct cywfmFwLayout fwLayout;	/* where the files go in RAM */

	/* Iteration 4b: download and start, times in ms. */
	bool		func2Enabled;
	u_int		downloadMs;	/* code and NVRAM written */
	u_int		verifyMs;	/* read back and compared, 0 if off */
	bool		ioQuiet;	/* no per-command debug line during the
					   image download; only the thread that
					   owns the bus then (start or recovery)
					   writes or reads it */
	u_int		htMs;		/* CPU released until HT clock up */
	u_int		func2Ms;	/* function 2 enabled until ready */

	/* Iteration 5: frames on function 2 (cywfm_poll.c, lock order). */
	struct mtx	pollMtx;	/* pollStop, pollTd, control channel */
	struct thread	*pollTd;	/* NULL once the thread is gone */
	bool		pollStop;
	bool		pollEnding;	/* the thread left its loop: a fault */
	bool		rxMore;		/* drain stopped at its bound */
	bool		fwHalted;	/* mailbox reported a firmware trap */
	uint8_t		txSeq;		/* next sequence number to send */
	uint8_t		txWindow;	/* highest one the chip takes */
	struct cywfmSdpcmSeq rxSeq;	/* receive order (cywfm_sdpcmseq.c) */
	struct cywfmSeqRing rxSeqRing;	/* its last frames (cywfm_seqring.c) */
	uint8_t		ctlTx[CYWFM_CTL_TX_MAX];
	size_t		ctlTxLen;	/* 0: slot empty */
	uint32_t	rxBuf[CYWFM_SDPCM_CTL_MAX_FRAME / sizeof(uint32_t)];
	uint32_t	txBuf[CYWFM_SDPCM_MAX_FRAME / sizeof(uint32_t)];
	sbintime_t	ctlSent;	/* 0: no control frame awaits an answer */
	u_int		ctlRttUs;	/* control frame sent until the next one
					   received, the last time */
	u_int		pollUs;		/* duration of the last poll */
	u_int		polls;
	u_int		txWaits;	/* polls ended waiting for a credit */
	u_int		rxChan[CYWFM_SDPCM_CHAN_GLOM + 1];	/* by channel */
	u_int		rxOther;	/* frames on any other channel */
	u_int		rxErrors;	/* frames refused or not read */
	u_int		rxBadSeq;
	u_int		rxSeqEarly;	/* frames ahead of their turn */
	u_int		rxSeqLost;	/* numbers that never came, summed */
	u_int		rxSeqBack;	/* frames with a number seen before */
	u_int		rxSeqShared;	/* the number of an early frame */
	u_int		rxSeqOverflow;	/* control frames ahead, table full */
	u_int		rxPollFrames;	/* frames read in the current poll */
	uint16_t	rxPrevLen;	/* the frame before: length, channel, */
	uint8_t		rxPrevChan;	/* number; the one before that */
	uint8_t		rxPrevSeq;
	uint8_t		rxPrev2Seq;
	uint8_t		rxPrev2Chan;
	uint8_t		rxGlomSubs;	/* 0: not a subframe; else of how many */
	uint8_t		rxGlomSub;	/* 1-based, with its aggregate's */
	uint8_t		rxGlomDescSeq;	/* descriptor and superframe numbers */
	uint8_t		rxGlomSuperSeq;
	u_int		txFrames;
	u_int		mailbox;	/* last mailbox word from the chip */
	bool		stateReq;	/* chip state wanted (cywfm_warm.c) */
	bool		stateDone;	/* and read into stateText */
	char		stateText[CYWFM_STATE_LEN];

	/* Iteration 6: firmware commands (cywfm_ctl.c), under pollMtx. */
	bool		ctlBusy;	/* a caller owns the control channel */
	bool		ctlWaiting;	/* an answer to ctlWaitId is wanted */
	bool		ctlDone;	/* it arrived, in ctlHdr and ctlRx */
	uint16_t	ctlReqId;	/* last request ID used */
	uint16_t	ctlWaitId;
	uint32_t	ctlWaitCmd;
	struct cywfmBcdcHdr ctlHdr;
	uint8_t		ctlRx[CYWFM_CTL_RX_MAX];
	size_t		ctlRxLen;
	u_int		ctlCalls;
	u_int		ctlTimeouts;
	u_int		ctlFwErrors;	/* refused by the firmware */
	u_int		scanBusyAnswers; /* scan requests refused as busy */
	u_int		ctlDropped;	/* control frames that matched none */

	/* Iteration 6: what the firmware reported (cywfm_fwinit.c). */
	char		fwVersion[CYWFM_FW_VERSION_LEN];
	uint8_t		mac[CYWFM_MAC_LEN];
	char		macText[3 * CYWFM_MAC_LEN];
	char		clmVersion[CYWFM_CLM_VERSION_LEN];
	u_int		clmChunks;
	u_int		clmMs;

	/* Iteration 7: firmware events (cywfm_events.c). */
	struct mtx	evMtx;		/* the queue; a leaf lock */
	struct taskqueue *evTq;		/* NULL when no task thread */
	bool		evOpen;		/* events may be queued */
	bool		evIfOn;		/* IF events in the mask */
	struct task	evTask;
	struct cywfmEvQEntry evQ[CYWFM_EV_QLEN];
	u_int		evHead;		/* oldest entry */
	u_int		evCount;	/* entries queued */
	u_int		evFrames;	/* event frames received */
	u_int		evBad;		/* refused by the parser */
	u_int		evDropped;	/* queue full */
	u_int		evHandled;

	/* Iteration 9b: scans (cywfm_scan.c), counters of the event task. */
	volatile u_int	scanBusy;	/* scan number of the owner, 0 free */
	u_int		scanSyncId;	/* scans sent; low 16 bits on the air */
	u_int		scanResults;	/* networks added by the last scan */
	u_int		scanRefused;	/* results that failed the checks */
	u_int		scanStale;	/* results of an earlier scan */
	u_int		scanNoiseOdd;	/* records with a noise above -40 dBm */
	u_int		rawDropped;	/* 802.11 frames from net80211 */
	/* The ioctl gate (cywfm_wlgate.h), under cywfmWlIoMtx. */
	u_int		ioctlRefused;	/* ioctls refused while the vap went */
	u_int		vapDeleteWaits;	/* deletes that found an ioctl inside */
	u_int		vapDeleteWaitMs; /* the longest such wait */
	/* Scans cancelled for a firmware join (cywfm_scan.c); task thread. */
	u_int		scanJoinCancels;

	/*
	 * Iteration 8: data path (cywfm_ifnet.c, cywfm_datapath.c).  Under
	 * sc->txMtx, a leaf lock: the interfaces in ifs and the transmit
	 * counters of dataStats.  The receive and flow counters and fcMask
	 * belong to the poll thread; they and the credit are the chip's,
	 * shared by all interfaces.
	 */
	struct mtx	txMtx;
	struct cywfmIf	ifs[CYWFM_IF_MAX];
	struct cywfmWlIfMap ifMap;	/* firmware indexes to slots */
	u_int		txNextSlot;	/* queue looked at first */
	uint8_t		fcMask;		/* flow control mask from the chip */
	u_int		fcStalls;	/* stall guard re-joins (poll thread) */
	struct cywfmDataStats dataStats;

	/* Pin state taken over from the system, restored on unload. */
	int		socGpioUnit;	/* unit of the SoC GPIO controller */
	device_t	socGpioDev;
	device_t	fwGpioDev;	/* firmware GPIO expander, if any */
	device_t	wlOnDev;	/* controller that has WL_ON */
	uint32_t	wlOnPin;
	uint32_t	wlOnFlags;
	bool		wlOnTaken;
	int		muxFirst;	/* first entry of the pin table in use */
	int		numMuxSaved;	/* entries saved, from muxFirst on */
	char		muxSaved[CYWFM_NUM_MUX_PINS][CYWFM_FUNC_NAME_LEN];

	/* mmc buses of the other controllers on the shared interrupt. */
	device_t	guardDev[CYWFM_MAX_GUARDS];
	int		numGuards;	/* held now */
};

extern struct cywfmSoftc cywfmSc;
extern int	cywfmDebug;
extern int	cywfmMmcUnit;
extern u_int	cywfmBusWidth;
extern u_int	cywfmBusClock;

/* cywfm.c */
void	cywfmDelayMs(int ms);
bool	cywfmStageDone(const char *stage);
const char *cywfmStageName(void);
void	cywfmStageCancel(bool on);
void	cywfmInit(struct cywfmSoftc *sc);
enum cywfmStartState cywfmStart(struct cywfmSoftc *sc);
int	cywfmStop(struct cywfmSoftc *sc);

/*
 * File statics that hold the state of one load (log budgets, "first
 * one" latches, values read from the chip, counters), each file's own;
 * cywfmInit() calls them all so that a start after a stop begins as a
 * start after kldload does.  Called with no lock held, nothing started.
 */
void	cywfmCtlReset(void);		/* cywfm_ctl.c */
void	cywfmEvReset(void);		/* cywfm_events.c */
void	cywfmEvHandlersReset(void);	/* cywfm_evhandlers.c */
void	cywfmDataReset(void);		/* cywfm_datapath.c */
void	cywfmRxSeqReset(void);		/* cywfm_rxseq.c */
void	cywfmSrReset(void);		/* cywfm_srsetup.c */
void	cywfmWideReset(void);		/* cywfm_wide.c */
void	cywfmWideChanReset(void);	/* cywfm_widechan.c */
void	cywfmHsReset(void);		/* cywfm_hsbus.c */
void	cywfmOflReset(void);		/* cywfm_offloadfw.c */
void	cywfmApJoinReset(void);		/* cywfm_apjoin.c */
void	cywfmApStaReset(void);		/* cywfm_apsta.c */
void	cywfmGlomRxReset(void);		/* cywfm_glomrx.c */
void	cywfmPollReset(void);		/* cywfm_poll.c */
void	cywfmFrameReset(void);		/* cywfm_frame.c */

/* cywfm_bus.c */
void	cywfmBusHold(struct cywfmSoftc *sc, bool on);
bool	cywfmRequestStuck(struct cywfmSoftc *sc);
int	cywfmRwDirect(struct cywfmSoftc *sc, bool write, uint8_t func,
	    uint32_t addr, uint8_t *data);
int	cywfmRwExtended(struct cywfmSoftc *sc, bool write, uint8_t func,
	    uint32_t addr, bool incrAddr, void *buf, size_t len);
int	cywfmRwBlocks(struct cywfmSoftc *sc, bool write, uint8_t func,
	    uint32_t addr, void *buf, u_int blocks);
int	cywfmCardSetWidth(struct cywfmSoftc *sc, u_int width,
	    uint8_t *written);

/* cywfm_mmcbr.c, cywfm_sdiob.c: one of them is in a build */
extern const struct cywfmBusOps cywfmMmcbrOps;
extern const struct cywfmBusOps cywfmSdiobOps;

/* cywfm_sdiob_cam.c */
int	cywfmSdiobCamGet(device_t sdiobDev, u_int *width, u_int *clock);
int	cywfmSdiobCamSet(device_t sdiobDev, u_int width, u_int clock);

/* cywfm_host.c */
int	cywfmFindHost(struct cywfmSoftc *sc);
int	cywfmCommand(struct cywfmSoftc *sc, uint32_t opcode, uint32_t arg,
	    uint32_t flags, struct mmc_data *data, uint32_t *resp);
void	cywfmPowerUp(struct cywfmSoftc *sc);
void	cywfmPowerDown(struct cywfmSoftc *sc);
u_int	cywfmHostSetBus(struct cywfmSoftc *sc, u_int width, u_int clock);
bool	cywfmHostRequestStuck(struct cywfmSoftc *sc);

/* cywfm_guard.c */
void	cywfmGuardHold(struct cywfmSoftc *sc);
void	cywfmGuardRelease(struct cywfmSoftc *sc);

/* cywfm_irqfix.c */
void	cywfmIrqFixInstall(void);
void	cywfmIrqFixRemove(void);
bool	cywfmIrqFixIsActive(void);

/* cywfm_cardhost.c: card interrupt at the SDHCI host */
struct sdhci_slot;
int	cywfmCardHostIntr(struct cywfmSoftc *sc, bool on);
uint32_t cywfmCardHostStatus(device_t dev, struct sdhci_slot *slot,
	    uint32_t status);

/* cywfm_pins.c */
int	cywfmPinsSetUp(struct cywfmSoftc *sc);
void	cywfmPinsRestore(struct cywfmSoftc *sc);

/* cywfm_wlon.c */
int	cywfmWlOnTake(struct cywfmSoftc *sc);
int	cywfmWlOnSet(struct cywfmSoftc *sc, bool on);
void	cywfmWlOnRelease(struct cywfmSoftc *sc);

/* cywfm_gio.c (Pi 5: WL_ON on GIO, hw.cywfm.pi5_wl_on) */
int	cywfmGioUp(struct cywfmSoftc *sc, bool managePins, bool *stage,
	    bool *cycled);
void	cywfmGioSetState(enum cywfmGioState state, enum cywfmGioGuard guard,
	    uint32_t word1, uint32_t word2);
void	cywfmGioNotUsed(enum cywfmGioGuard guard, const char *detail);

/* cywfm_giogpio.c (the same through a gpio(4) controller naming WL_ON) */
void	cywfmGioGpioScan(const struct cywfmBoard *board, bool *attached,
	    bool *wlOn);
int	cywfmGioGpioRun(const struct cywfmBoard *board,
	    enum cywfmGioMode mode, bool *cycled);

/* cywfm_card.c */
int	cywfmOpCond(struct cywfmSoftc *sc);
int	cywfmSelect(struct cywfmSoftc *sc);
int	cywfmIdentify(struct cywfmSoftc *sc);

/* cywfm_io.c */
int	cywfmR5Status(uint32_t opcode, uint8_t func, uint32_t addr,
	    uint32_t resp, uint8_t *data);
int	cywfmMmcbrRwDirect(struct cywfmSoftc *sc, bool write, uint8_t func,
	    uint32_t addr, uint8_t *data);
int	cywfmMmcbrRwExtended(struct cywfmSoftc *sc, bool write, uint8_t func,
	    uint32_t addr, bool incrAddr, void *buf, size_t len);
int	cywfmBusSetUp(struct cywfmSoftc *sc, u_int width, u_int clock);
void	cywfmBusRestore(struct cywfmSoftc *sc);

/* cywfm_ioblock.c: block-mode CMD53 on function 2 */
int	cywfmMmcbrRwBlocks(struct cywfmSoftc *sc, bool write, uint8_t func,
	    uint32_t addr, void *buf, u_int blocks);
void	cywfmMmcbrBlockSetUp(struct cywfmSoftc *sc);

/* cywfm_backplane.c */
int	cywfmFuncSetEnable(struct cywfmSoftc *sc, uint8_t func, bool on);
int	cywfmFuncSetBlockSize(struct cywfmSoftc *sc, uint8_t func,
	    uint16_t size);
int	cywfmFunc1Enable(struct cywfmSoftc *sc);
int	cywfmKsoWake(struct cywfmSoftc *sc, uint8_t *csr, int *tries);
int	cywfmKeepSdioOn(struct cywfmSoftc *sc);
int	cywfmAlpClock(struct cywfmSoftc *sc);
int	cywfmBpRead32(struct cywfmSoftc *sc, uint32_t addr, uint32_t *val);
int	cywfmBpWrite32(struct cywfmSoftc *sc, uint32_t addr, uint32_t val);
int	cywfmBpMemRw(struct cywfmSoftc *sc, bool write, uint32_t addr,
	    void *buf, size_t len);
void	cywfmBackplaneDown(struct cywfmSoftc *sc);

/* cywfm_core.c */
int	cywfmCoreState(struct cywfmSoftc *sc, const struct cywfmCore *core,
	    uint32_t *ioctl, uint32_t *resetCtl);
int	cywfmCoreDisable(struct cywfmSoftc *sc, const struct cywfmCore *core,
	    uint32_t preReset, uint32_t inReset);
int	cywfmCoreReset(struct cywfmSoftc *sc, const struct cywfmCore *core,
	    uint32_t preReset, uint32_t inReset, uint32_t postReset);

/* cywfm_cores.c */
int	cywfmReadChipId(struct cywfmSoftc *sc);
int	cywfmCoresScan(struct cywfmSoftc *sc);
int	cywfmD11Reset(struct cywfmSoftc *sc);
int	cywfmCpuHalt(struct cywfmSoftc *sc);
void	cywfmChipStateRead(struct cywfmSoftc *sc, char *buf, size_t len);
void	cywfmChipStateLog(struct cywfmSoftc *sc, const char *when);
void	cywfmChipStateServe(struct cywfmSoftc *sc);
bool	cywfmChipUnloadReset(struct cywfmSoftc *sc);
bool	cywfmUnloadResetSet(void);	/* hw.cywfm.unload_reset is not 0 */
int	cywfmRamSize(struct cywfmSoftc *sc);

/* cywfm_cr4.c, cywfm_cm3.c */
extern const struct cywfmCpuOps cywfmCr4Ops;
extern const struct cywfmCpuOps cywfmCm3Ops;

/* cywfm_firmware.c */
void	cywfmBoardDetect(struct cywfmSoftc *sc);
int	cywfmFirmwareLoad(struct cywfmSoftc *sc);
void	cywfmFirmwareRelease(struct cywfmSoftc *sc);
bool	cywfmFirmwareReading(void);	/* any thread */

/* cywfm_download.c */
int	cywfmFwDownload(struct cywfmSoftc *sc);
int	cywfmCpuStart(struct cywfmSoftc *sc);
int	cywfmHtClock(struct cywfmSoftc *sc);
int	cywfmFunc2Enable(struct cywfmSoftc *sc);

/*
 * The firmware's trap record from its RAM (docs/error-recovery.md,
 * section 7): at most 5 bus commands, from the poll thread at a fault,
 * after cywfmBusSleepExit().  Returns 0, or the first reason the record
 * is missing (a CYWFM_TRAP_* code or the bus errno); *tr holds what was
 * read and changes nothing else.
 */
#define	CYWFM_TRAP_READ_CANDIDATES	2	/* pointer words tried */
int	cywfmTrapRead(struct cywfmSoftc *sc, struct cywfmTrapRec *tr);

/* cywfm_poll.c */
int	cywfmPollStart(struct cywfmSoftc *sc);
void	cywfmPollStop(struct cywfmSoftc *sc);

/* cywfm_cardintr.c: card interrupt wakes the poll thread */
void	cywfmCardIntrStart(struct cywfmSoftc *sc);
void	cywfmCardIntrStop(struct cywfmSoftc *sc);
void	cywfmCardIntrSignal(struct cywfmSoftc *sc);
void	cywfmCardIntrRearm(struct cywfmSoftc *sc);
void	cywfmCardIntrSleep(struct cywfmSoftc *sc, int wait);
bool	cywfmCardIntrDue(struct cywfmSoftc *sc);	/* bus sleep */
/* cywfm_sleepbus.c: bus sleep, hooks of the poll thread */
void	cywfmBusSleepSetUp(struct cywfmSoftc *sc);
bool	cywfmSrSetUp(struct cywfmSoftc *sc);	/* cywfm_srsetup.c */
int	cywfmBusSleepBefore(struct cywfmSoftc *sc);
void	cywfmBusSleepAfter(struct cywfmSoftc *sc, int pollError);
int	cywfmBusSleepWait(struct cywfmSoftc *sc, int ticks);
void	cywfmBusSleepExit(struct cywfmSoftc *sc);

/* cywfm_frame.c, from the poll thread only */
int	cywfmF2Rw(struct cywfmSoftc *sc, bool write, uint8_t *buf,
	    size_t len);
int	cywfmRxDrain(struct cywfmSoftc *sc, bool *more);
void	cywfmRxDispatch(struct cywfmSoftc *sc, const struct cywfmSdpcmHdr *hdr,
	    const uint8_t *payload, size_t payloadLen);
void	cywfmRxTerminate(struct cywfmSoftc *sc);
int	cywfmTxControl(struct cywfmSoftc *sc);

/* cywfm_rxseq.c, from the poll thread only */
bool	cywfmRxSeqNote(struct cywfmSoftc *sc, const struct cywfmSdpcmHdr *hdr);

/* cywfm_ctl.c */
void	cywfmCtlAnswer(struct cywfmSoftc *sc, const uint8_t *buf, size_t len);
int	cywfmCtlCallIf(struct cywfmSoftc *sc, uint8_t ifIdx, uint32_t cmd,
	    bool set, const uint8_t *data, size_t dataLen, size_t msgLen,
	    uint8_t *out, size_t outSize, size_t *outLen, int32_t *status);
bool	cywfmCtlReady(struct cywfmSoftc *sc);
int	cywfmCtlTimeout(void);
int	cywfmCtlCall(struct cywfmSoftc *sc, uint32_t cmd, bool set,
	    const uint8_t *data, size_t dataLen, size_t msgLen, uint8_t *out,
	    size_t outSize, size_t *outLen, int32_t *status);

/* cywfm_ctlvar.c */
int	cywfmVarGet(struct cywfmSoftc *sc, const char *name, uint8_t *out,
	    size_t outSize, size_t *outLen);
int	cywfmVarGetIn(struct cywfmSoftc *sc, const char *name,
	    const uint8_t *in, size_t inLen, uint8_t *out, size_t outSize,
	    size_t *outLen);
int	cywfmVarGetIf(struct cywfmSoftc *sc, uint8_t ifIdx, int bss,
	    const char *name, const uint8_t *in, size_t inLen, uint8_t *out,
	    size_t outSize, size_t *outLen);
int	cywfmVarSet(struct cywfmSoftc *sc, const char *name,
	    const uint8_t *val, size_t valLen);
int	cywfmVarSetIf(struct cywfmSoftc *sc, uint8_t ifIdx, int bss,
	    const char *name, const uint8_t *val, size_t valLen);
int	cywfmVarGetInt(struct cywfmSoftc *sc, const char *name,
	    uint32_t *val);
int	cywfmVarGetIntIf(struct cywfmSoftc *sc, uint8_t ifIdx, int bss,
	    const char *name, uint32_t *val);
int	cywfmVarSetInt(struct cywfmSoftc *sc, const char *name, uint32_t val);
int	cywfmVarSetIntIf(struct cywfmSoftc *sc, uint8_t ifIdx, int bss,
	    const char *name, uint32_t val);
int	cywfmCmdSetInt(struct cywfmSoftc *sc, uint32_t cmd, uint32_t val);
int	cywfmCmdSetIntIf(struct cywfmSoftc *sc, uint8_t ifIdx, uint32_t cmd,
	    uint32_t val);
int	cywfmCmdGet(struct cywfmSoftc *sc, uint32_t cmd, const uint8_t *in,
	    size_t inLen, uint8_t *out, size_t outSize, size_t *outLen);
int	cywfmCmdGetIf(struct cywfmSoftc *sc, uint8_t ifIdx, uint32_t cmd,
	    const uint8_t *in, size_t inLen, uint8_t *out, size_t outSize,
	    size_t *outLen);

/* cywfm_fwinit.c */
int	cywfmFwSettings(struct cywfmSoftc *sc);
int	cywfmFwIdentify(struct cywfmSoftc *sc);
int	cywfmClmLoad(struct cywfmSoftc *sc);

/* cywfm_btc.c */
void	cywfmBtcRead(struct cywfmSoftc *sc);

/* cywfm_events.c */
int	cywfmEvStart(struct cywfmSoftc *sc);
void	cywfmEvStop(struct cywfmSoftc *sc);
void	cywfmEvInput(struct cywfmSoftc *sc, const uint8_t *buf, size_t len);

/* cywfm_evhandlers.c */
void	cywfmEvDispatch(struct cywfmSoftc *sc, const struct cywfmEvQEntry *e);
int	cywfmEventMask(struct cywfmSoftc *sc, bool ap);

/* cywfm_wlan.c */
int	cywfmWlAttach(struct cywfmSoftc *sc);
void	cywfmWlDetach(struct cywfmSoftc *sc);
struct ieee80211vap *cywfmWlVapHold(struct cywfmSoftc *sc);
struct ieee80211vap *cywfmWlVapHoldAp(struct cywfmSoftc *sc);
void	cywfmWlVapsHold(struct cywfmSoftc *sc,
	    struct ieee80211vap *vaps[CYWFM_IF_MAX]);
void	cywfmWlVapRelease(struct cywfmSoftc *sc);
void	cywfmWlChannels(struct cywfmSoftc *sc);
bool	cywfmWlChan5Listed(void);
void	cywfmWlChannelsApply(void);
int	cywfmWlIoEnter(if_t ifp);
void	cywfmWlIoExit(int slot);

/* cywfm_link.c */
void	cywfmLinkAttach(struct ieee80211com *ic);
void	cywfmLinkDetach(struct cywfmSoftc *sc);
void	cywfmLinkNewState(struct ieee80211vap *vap, int nstate);

/* cywfm_offload.c */
void	cywfmOffloadAttach(struct cywfmSoftc *sc);
void	cywfmOffloadDetach(struct cywfmSoftc *sc);
void	cywfmOffloadNewState(struct ieee80211vap *vap, int nstate);
void	cywfmOffloadAp(bool up);			/* station offloads */
void	cywfmOffloadPromisc(struct ieee80211com *ic);	/* station offloads */

/* cywfm_country.c */
void	cywfmCountryInit(struct cywfmSoftc *sc);
void	cywfmCountryClaim(struct ieee80211com *ic);	/* country claim */
void	cywfmCountryAttach(struct ieee80211com *ic);
void	cywfmCountryDrain(void);
int8_t	cywfmCountryRegPower(uint16_t freq);
void	cywfmCountryDetach(struct cywfmSoftc *sc);
bool	cywfmCountryWritten(void);

/* cywfm_sae.c: external SAE (docs/wpa3-sae.md) */
extern int	cywfmSae;		/* hw.cywfm.sae */
bool	cywfmSaeAllowed(void);
const char *cywfmSaeRefusal(void);
void	cywfmSaeEventsInit(struct cywfmSoftc *sc);
void	cywfmSaeArm(const uint8_t *ssid, size_t ssidLen,
	    const uint8_t *bssid, unsigned chan);
void	cywfmSaeEvent(struct cywfmSoftc *sc, const struct cywfmEvQEntry *e,
	    int slot);
void	cywfmSaeLeave(struct cywfmSoftc *sc, if_t ifp);
bool	cywfmSaeIoctl(struct ieee80211vap *vap, u_long cmd,
	    struct ieee80211req *ireq, int slot, int *error);
void	cywfmSaeReset(void);
void	cywfmSaeStop(void);

/* cywfm_scan.c */
void	cywfmScanAttach(struct ieee80211com *ic);
void	cywfmScanDetach(struct cywfmSoftc *sc);
void	cywfmScanEvent(struct cywfmSoftc *sc, const struct cywfmEvent *ev,
	    const uint8_t *data, size_t len);
void	cywfmScanBurst(struct cywfmSoftc *sc, const struct cywfmWlJoin *join,
	    bool on, bool first);	/* hw.cywfm.join_seq_burst */
void	cywfmScanJoinStart(struct ieee80211vap *vap);

/* cywfm_assoc.c */
void	cywfmAssocAttach(struct cywfmSoftc *sc);
void	cywfmAssocDetach(struct cywfmSoftc *sc);
void	cywfmAssocNewState(struct ieee80211vap *vap, int nstate);
bool	cywfmAssocJoinRuns(void);	/* a firmware join is under way */
void	cywfmAssocEvent(struct cywfmSoftc *sc, const struct cywfmEvent *ev);
void	cywfmAssocInfraReset(void);

/* cywfm_mic.c */
void	cywfmMicEvent(struct cywfmSoftc *sc, const struct cywfmEvQEntry *e,
	    int slot);
void	cywfmAssocInfraDone(void);

/* cywfm_joindiag.c */
bool	cywfmJoinDiagInit(struct cywfmSoftc *sc);
void	cywfmJoinDiagBefore(struct cywfmSoftc *sc);
void	cywfmJoinDiagResult(struct cywfmSoftc *sc, unsigned status);

/* cywfm_keys.c */
extern int	cywfmMfp;		/* hw.cywfm.mfp: 802.11w offered */
void	cywfmKeysAttach(struct cywfmSoftc *sc, struct ieee80211com *ic);
void	cywfmKeysVap(struct ieee80211vap *vap);
void	cywfmKeysDetach(struct cywfmSoftc *sc);
int	cywfmKeyPut(struct ieee80211vap *vap, u_int index,
	    enum cywfmWlAlgo algo,
	    const uint8_t *key, size_t keyLen, const uint8_t *peer, bool primary,
	    bool set);

/* cywfm_ap.c: BSS lifecycle, from iv_newstate (docs/hostap-net80211.md) */
void	cywfmApAttach(struct cywfmSoftc *sc);
void	cywfmApDetach(struct cywfmSoftc *sc);
bool	cywfmApVapCheck(struct ieee80211com *ic, int flags,
	    const uint8_t *mac);
void	cywfmApVapSetup(struct ieee80211vap *vap);
void	cywfmApLiveVap(struct ieee80211vap *vap);	/* cywfm_aplive.c */
void	cywfmApLiveAttach(struct cywfmSoftc *sc);
void	cywfmApNewState(struct ieee80211vap *vap, int nstate);
void	cywfmApBegin(struct ieee80211vap *vap);
void	cywfmApEnd(struct ieee80211vap *vap);
void	cywfmApRetryCancel(struct ieee80211vap *vap);	/* cywfm_aptry.c */
bool	cywfmApDfsGateFree(void);	/* cywfm_apdfsprep.c */
void	cywfmApStopNow(struct cywfmSoftc *sc);
u_int	cywfmApGen(bool *up);

/* cywfm_apif.c: where the access point's BSS runs */
struct cywfmApLoc {
	u_int		slot;		/* interface entry */
	uint8_t		ifIdx;		/* firmware interface */
	uint8_t		bssIdx;		/* firmware bsscfg */
	bool		up;		/* the BSS runs */
	u_int		ctl;		/* control channel of the start */
	enum cywfmWlBand band;
	bool		joinStop;	/* stopped by a station join */
};
void	cywfmApLocSet(const struct cywfmApLoc *loc);
void	cywfmApLocJoinStop(void);
void	cywfmApLocGet(struct cywfmApLoc *loc);
void	cywfmApLocDown(void);
uint8_t	cywfmApLocIf(void);
void	cywfmApLocAttach(void);
void	cywfmApLocDetach(void);

/* cywfm_apfollow.c: the access point beside a station (multi-vap step 4) */
bool	cywfmApFollowAbsorb(void);
void	cywfmApFollowQueue(struct cywfmSoftc *sc);
void	cywfmApFollowLeft(struct cywfmSoftc *sc);
void	cywfmApJoinRules(struct cywfmSoftc *sc, struct cywfmWlMvJoinIn *in,
	    struct cywfmWlMvJoinOut *out);
void	cywfmApFollowAttach(struct cywfmSoftc *sc);
void	cywfmApFollowDetach(void);

/* cywfm_apsta.c: station events, from the event task */
void	cywfmApEvent(struct cywfmSoftc *sc, const struct cywfmEvQEntry *e);
bool	cywfmApBssRuns(struct ieee80211vap *vap);

/* cywfm_apjoin.c: a station joins, from the event task */
void	cywfmApJoin(struct ieee80211vap *vap, const struct cywfmEvQEntry *e,
	    bool reassoc);

/* cywfm_aptry.c: a SET_SSID failed during a start, from the event task */
bool	cywfmApSsidFailNote(const char *what);

/* cywfm_apkick.c: station commands and the ic_send_mgmt hook */
void	cywfmApKickAttach(struct cywfmSoftc *sc, struct ieee80211com *ic);
void	cywfmApKickDetach(struct cywfmSoftc *sc);
void	cywfmApKick(const uint8_t *addr, uint16_t reason);
void	cywfmApKickNow(struct cywfmSoftc *sc, const uint8_t *addr,
	    uint16_t reason);
void	cywfmApAuthorize(const uint8_t *addr, bool on);

/* cywfm_apdata.c: data path of a hostap vap */
enum cywfmRxDrop cywfmApInput(struct ieee80211vap *vap, const uint8_t *pkt,
	    size_t len);
bool	cywfmApTxAdmit(struct cywfmSoftc *sc, struct ieee80211_node *ni,
	    const struct mbuf *m);
void	cywfmApTxDone(struct ieee80211_node *ni, size_t len);

/* cywfm_keygroup.c */
void	cywfmKeysGroupCopy(struct ieee80211vap *vap, bool wepOnly,
	    struct cywfmGroupKeys *g);
int	cywfmKeysGroupSend(struct cywfmSoftc *sc,
	    const struct cywfmGroupKeys *g, const char *who);
int	cywfmKeysGroupSendIf(struct cywfmSoftc *sc, uint8_t ifIdx, int bss,
	    const struct cywfmGroupKeys *g, const char *who);
u_int	cywfmKeysGroupQueue(struct ieee80211vap *vap,
	    const struct cywfmGroupKeys *g);
void	cywfmKeysGroupAgain(struct ieee80211vap *vap, struct cywfmGroupKeys *g);

/* cywfm_mcast.c */
void	cywfmMcastUpdate(struct ieee80211com *ic);

/* cywfm_ifnet.c */
void	cywfmIfFlush(struct cywfmSoftc *sc, struct cywfmIf *ifc);
bool	cywfmIfTxPending(struct cywfmSoftc *sc);
struct mbuf *cywfmIfTxNext(struct cywfmSoftc *sc, u_int *slot,
	    uint8_t *ifIdx);
int	cywfmIfEnqueue(struct cywfmSoftc *sc, const struct ieee80211vap *vap,
	    struct mbuf *m);
void	cywfmIfTxCount(struct cywfmSoftc *sc, u_int slot, size_t len,
	    bool sent);
void	cywfmIfTxRefused(struct cywfmSoftc *sc,
	    const struct ieee80211vap *vap, enum cywfmTxDrop drop);

/* cywfm_ifstate.c */
void	cywfmIfInit(struct cywfmSoftc *sc);
int	cywfmIfSlotLocked(struct cywfmSoftc *sc,
	    const struct ieee80211vap *vap);
void	cywfmIfSetVap(struct cywfmSoftc *sc, u_int slot,
	    struct ieee80211vap *vap);
void	cywfmIfSetRunning(struct cywfmSoftc *sc,
	    const struct ieee80211vap *vap, bool running, bool portOpen);
bool	cywfmIfTarget(struct cywfmSoftc *sc, const struct ieee80211vap *vap,
	    u_int *slot, uint8_t *ifIdx, int *bss);
void	cywfmIfPortOpen(struct cywfmSoftc *sc, u_int slot);
void	cywfmIfSlotDown(struct cywfmSoftc *sc, u_int slot);
void	cywfmDataEapolNote(struct cywfmSoftc *sc, const char *dir,
	    const uint8_t *pkt, size_t len);
void	cywfmIfNote(struct cywfmSoftc *sc, u_int slot, const char *what,
	    u_int dropped);
struct ieee80211vap *cywfmIfRunningSlot(struct cywfmSoftc *sc, u_int slot,
	    bool *portOpen);
struct ieee80211vap *cywfmIfRunning(struct cywfmSoftc *sc, uint8_t ifIdx,
	    bool *portOpen, int *slot);
void	cywfmIfTxGateClose(struct cywfmSoftc *sc, u_int slot);
bool	cywfmIfTxGatePassed(struct cywfmSoftc *sc, u_int slot);
void	cywfmIfTxGateOpen(struct cywfmSoftc *sc, u_int slot);

/* cywfm_iface.c: a second interface, from ic_vap_create/delete */
void	cywfmIfaceAttach(struct cywfmSoftc *sc);
void	cywfmIfaceDetach(struct cywfmSoftc *sc);
bool	cywfmIfaceReserve(struct cywfmSoftc *sc);
bool	cywfmIfaceForeignLocked(struct cywfmSoftc *sc, u_int bss);
int	cywfmIfaceCreate(struct cywfmSoftc *sc, int flags, const uint8_t *mac,
	    uint8_t *addr);
void	cywfmIfaceRemove(struct cywfmSoftc *sc, bool detaching);

/* cywfm_ifacerule.c */
int	cywfmIfaceSlotFor(struct ieee80211com *ic, int opmode);

/* cywfm_ifacefw.c */
void	cywfmIfaceFwAttach(void);
void	cywfmIfaceFwDetach(void);
void	cywfmIfaceExpect(uint8_t want);
void	cywfmIfaceAbandoned(bool lateAdd);
void	cywfmIfaceEvent(struct cywfmSoftc *sc,
	    const struct cywfmWlIfEvent *ifev, const uint8_t *addr);
int	cywfmIfaceWait(uint8_t want, struct cywfmWlIfEvent *ev,
	    uint8_t *addr, sbintime_t *took);
int	cywfmIfaceRequest(struct cywfmSoftc *sc, u_int forced,
	    const uint8_t *addr, u_int *ver);
void	cywfmIfaceReadBack(struct cywfmSoftc *sc, uint8_t ifIdx,
	    uint8_t bssIdx, const uint8_t *addr);

/* cywfm_eapol.c */
void	cywfmEapolInit(struct cywfmSoftc *sc);
bool	cywfmEapolHold(struct cywfmSoftc *sc, u_int slot, const uint8_t *pkt,
	    size_t len);
void	cywfmEapolRelease(struct cywfmSoftc *sc, struct cywfmIf *ifc);
struct mbuf *cywfmEapolForget(struct cywfmSoftc *sc, struct cywfmIf *ifc);
void	cywfmEapolDetach(struct cywfmSoftc *sc);

/* cywfm_datapath.c, from the poll thread only */
void	cywfmDataInput(struct cywfmSoftc *sc, const uint8_t *buf,
	    size_t len);
int	cywfmTxData(struct cywfmSoftc *sc);
int	cywfmTxWait(struct cywfmSoftc *sc, int idleTicks, int busyTicks);
void	cywfmFlowSet(struct cywfmSoftc *sc, uint8_t mask);

/* cywfm_fcguard.c: flow control stall guard (hw.cywfm.fc_stall_ms) */
void	cywfmFcGuardStart(struct cywfmSoftc *sc);
void	cywfmFcGuardDrain(struct cywfmSoftc *sc);
unsigned int cywfmFcGuardPoll(struct cywfmSoftc *sc);

/* cywfm_mon.c: monitor probe M3, off unless hw.cywfm.mon_probe=1 */
void	cywfmMonInit(void);
void	cywfmMonRadio(struct cywfmSoftc *sc, bool up);
void	cywfmMonStop(struct cywfmSoftc *sc);
bool	cywfmMonRx(struct cywfmSoftc *sc, const uint8_t *buf, size_t len);
void	cywfmMonSetFor(struct cywfmSoftc *sc, int val, const char *why);

/* cywfm_monvap.c: monitor vap M4, off unless hw.cywfm.monitor */
int	cywfmMonVapMode(void);
void	cywfmMonVapCaps(struct ieee80211com *ic);
void	cywfmMonVapAttach(struct ieee80211com *ic);
void	cywfmMonVapDetach(void);
void	cywfmMonVapSet(struct ieee80211vap *vap, bool on);
void	cywfmMonVapChannel(struct ieee80211com *ic);
void	cywfmMonVapStart(struct cywfmSoftc *sc);

/* cywfm_diag.c */
void	cywfmDiagResetStatus(void);

#endif /* _CYWFM_VAR_H_ */
