/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 spagu
 */

/*
 * cywfm: the decisions around the WL_ON line that need no kernel, so
 * that they can be tested on the host (tests/test_wlonrule.c).
 *
 * The power cycle's timing, which every board uses (cywfm_pins.c on
 * the Pi 4 and Zero 2 W, cywfm_gio.c on the Pi 5).
 *
 * On the Raspberry Pi 5 the module can drive WL_ON itself, GIO pin 28
 * of the SoC (docs/pi5-wlon-design.md), behind the tunable
 * hw.cywfm.pi5_wl_on: 0 off (the default: nothing is mapped or read),
 * 1 check only, 2 power-cycle the chip at load.  Here are the guards
 * that must all hold before the register block is mapped, the
 * read-modify-write of the data word that changes only the line's bit,
 * the read-back checks, and the text of hw.cywfm.pi5_wl_on_state.
 * cywfm_gio.c holds the mapping and the writes.
 *
 * Where a gpio(4) controller names the board's WL_ON pin "WL_ON", the
 * module drives the line through it instead (cywfm_giogpio.c): the
 * route is decided here from what the scan of devclass "gpio" found,
 * and the guards other than the GPIO one stay in force for both routes.
 */

#ifndef _CYWFM_WLONRULE_H_
#define	_CYWFM_WLONRULE_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

/* The name a gpio(4) controller gives the chip's power pin. */
#define	CYWFM_WL_ON_NAME	"WL_ON"

/* Power cycle of the chip: low time, then the wait before CMD5. */
#define	CYWFM_WL_ON_LOW_MS	100	/* data sheet: at least 10 ms */
#define	CYWFM_WL_ON_SETTLE_MS	250	/* above its 150 ms and the dts's */
#define	CYWFM_WL_ON_LOW_MIN_MS	10
#define	CYWFM_WL_ON_SETTLE_MIN_MS 150

/* GIO bank 0 of the BCM2712: the part of it the module may touch. */
#define	CYWFM_GIO_DATA		0x04	/* bit n: level of pin n */
#define	CYWFM_GIO_IODIR		0x08	/* bit n: 1 input, 0 output */
#define	CYWFM_GIO_BANK_SIZE	0x20	/* bank 0 only */
#define	CYWFM_GIO_PWR_PIN	20	/* power button, input */
#define	CYWFM_GIO_BT_PIN	29	/* BT_ON */

#define	CYWFM_GIO_TEXT_LEN	96

/* hw.cywfm.pi5_wl_on. */
enum cywfmGioMode {
	CYWFM_GIO_MODE_OFF = 0,		/* nothing mapped, nothing read */
	CYWFM_GIO_MODE_CHECK = 1,	/* guards, one read, no write */
	CYWFM_GIO_MODE_DRIVE = 2,	/* power-cycle the chip at load */
	CYWFM_GIO_MODE_BAD = -1		/* any other value: off, logged */
};

/* The first guard that failed; the order is the order of the checks. */
enum cywfmGioGuard {
	CYWFM_GIO_GUARD_OK = 0,
	CYWFM_GIO_GUARD_MANAGE_PINS,	/* hw.cywfm.manage_pins=0 */
	CYWFM_GIO_GUARD_BOARD,		/* profile without a GIO line */
	CYWFM_GIO_GUARD_OVERRIDE,	/* board named by hw.cywfm.board */
	CYWFM_GIO_GUARD_PRODUCT,	/* SMBIOS product not the profile's */
	CYWFM_GIO_GUARD_FIRMWARE,	/* BIOS vendor/version not listed */
	CYWFM_GIO_GUARD_REVISION,	/* SKU not a Pi 5 revision code */
	CYWFM_GIO_GUARD_GPIO,		/* GPIO driver without WL_ON attached */
	CYWFM_GIO_GUARD_RESERVE,	/* the range is not free */
	CYWFM_GIO_GUARD_LINE,		/* not an output driven high */
	CYWFM_GIO_GUARD_NUM
};

/* What the feature did at this load (hw.cywfm.pi5_wl_on_state). */
enum cywfmGioState {
	CYWFM_GIO_STATE_OFF = 0,	/* mode 0, or a bad value */
	CYWFM_GIO_STATE_NOT_USED,	/* a guard failed */
	CYWFM_GIO_STATE_CHECKED,	/* mode 1: words read */
	CYWFM_GIO_STATE_CYCLED,		/* mode 2: low, high, settled */
	CYWFM_GIO_STATE_FAILED,		/* a read-back showed another bit */
	CYWFM_GIO_STATE_CHECKED_GPIO,	/* mode 1 through gpio(4) */
	CYWFM_GIO_STATE_CYCLED_GPIO,	/* mode 2 through gpio(4) */
	CYWFM_GIO_STATE_FAILED_GPIO	/* gpio(4) error or wrong read-back */
};

/* How the line is reached. */
enum cywfmGioRoute {
	CYWFM_GIO_ROUTE_OWN = 0,	/* own mapping of GIO bank 0 */
	CYWFM_GIO_ROUTE_GPIO		/* a gpio(4) controller names WL_ON */
};

/* What the guards look at, gathered by cywfm_gio.c. */
struct cywfmGioFacts {
	bool		managePins;	/* hw.cywfm.manage_pins */
	bool		boardHasGio;	/* the profile names a GIO line */
	const char	*boardProduct;	/* the profile's SMBIOS product */
	bool		boardOverride;	/* hw.cywfm.board was set */
	const char	*product;	/* smbios.system.product */
	const char	*biosVendor;	/* smbios.bios.vendor */
	const char	*biosVersion;	/* smbios.bios.version */
	const char	*sku;		/* smbios.system.sku */
	bool		gpioAttached;	/* some device of class gpio */
	bool		gpioWlOn;	/* one of them names the pin WL_ON */
};

/* One step of the power cycle: the level to write, then the wait. */
struct cywfmWlOnStep {
	const char	*name;
	bool		high;
	unsigned	waitMs;
};

enum cywfmGioMode cywfmGioModeParse(int value);
bool	cywfmGioRevisionOk(const char *sku);
enum cywfmGioGuard cywfmGioGuardCheck(const struct cywfmGioFacts *f);
const char *cywfmGioGuardText(enum cywfmGioGuard guard);

/* The name a controller gave the pin is exactly "WL_ON". */
bool	cywfmGioNameIsWlOn(const char *name);

/* Through gpio(4) when a controller names the pin, else the own mapping. */
enum cywfmGioRoute cywfmGioRouteOf(const struct cywfmGioFacts *f);

/* The data and direction words that read as (output, high) on the pin. */
void	cywfmGioWordsOf(bool output, bool high, int pin, uint32_t *data,
	    uint32_t *dir);

/* The state the boot firmware leaves the line in: output, high. */
bool	cywfmGioLineAsFirmware(uint32_t data, uint32_t dir, int pin);

/* The data word with only the line's bit changed. */
uint32_t cywfmGioWord(uint32_t data, int pin, bool high);

/*
 * A store of cywfmGioWord(before, ...) took effect, and nothing else in
 * the word differs between the read before and the read after it.
 */
bool	cywfmGioWriteOk(uint32_t before, uint32_t after, int pin, bool high);

/* The outputs other than the line still hold what they held at d0. */
bool	cywfmGioOutputsKept(uint32_t d0, uint32_t dir0, uint32_t now,
	    int pin);

/* Step i of the power cycle, NULL past the last. */
const struct cywfmWlOnStep *cywfmWlOnStepAt(unsigned i);

/* "pin 28 out high" from the two words. */
void	cywfmGioPinText(char *buf, size_t len, uint32_t data, uint32_t dir,
	    int pin);

/*
 * hw.cywfm.pi5_wl_on_state: "off", "not used: <guard>",
 * "checked: data 0x... dir 0x...", "cycled: data 0x...",
 * "failed: before 0x... after 0x...", and through gpio(4), with the pin
 * in word1 and the error in word2: "checked through gpio(4): pin N out
 * high", "cycled through gpio(4): pin N", "failed through gpio(4): pin N
 * error E".
 */
void	cywfmGioText(char *buf, size_t len, enum cywfmGioState state,
	    enum cywfmGioGuard guard, uint32_t word1, uint32_t word2);

#endif /* _CYWFM_WLONRULE_H_ */
