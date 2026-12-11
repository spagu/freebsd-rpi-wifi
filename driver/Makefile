# Kernel module build (BSD make, on FreeBSD with kernel sources in
# /usr/src or SYSDIR pointing at them).
#
# CYWFM_BUS picks the way to the chip, and a module holds one of them:
#   mmcbr  the classic MMC stack (GENERIC): Raspberry Pi 4, Zero 2 W
#   sdiob  the kernel's SDIO bus (kernels with options MMCCAM):
#          Raspberry Pi 5
# Left unset, it follows the running kernel.  Set it when building for
# another kernel: make CYWFM_BUS=sdiob

.if !defined(CYWFM_BUS)
CYWFM_BUS!=	sysctl -n kern.conftxt 2>/dev/null | \
		grep -q '^options[[:space:]]*MMCCAM' && echo sdiob || echo mmcbr
.endif

KMOD=	cywfm
SRCS=	cywfm.c cywfm_backplane.c cywfm_bcdc.c cywfm_board.c cywfm_bus.c
SRCS+=	cywfm_cccr.c cywfm_cm3.c cywfm_cr4.c
SRCS+=	cywfm_btc.c
SRCS+=	cywfm_chip.c cywfm_core.c cywfm_cores.c cywfm_ctl.c cywfm_ctlvar.c
SRCS+=	cywfm_diag.c cywfm_hs.c cywfm_hsbus.c
SRCS+=	cywfm_data.c cywfm_datapath.c cywfm_eapol.c
SRCS+=	cywfm_fcguard.c cywfm_fcstall.c cywfm_fault.c
SRCS+=	cywfm_download.c cywfm_erom.c cywfm_event.c cywfm_events.c
SRCS+=	cywfm_evhandlers.c cywfm_firmware.c cywfm_frame.c cywfm_rxseq.c
SRCS+=	cywfm_fw.c cywfm_fwget.c cywfm_fwinit.c cywfm_fwprobe.c
SRCS+=	cywfm_glom.c cywfm_glomrx.c
SRCS+=	cywfm_iface.c cywfm_ifacefw.c cywfm_ifacerule.c cywfm_ifnet.c
SRCS+=	cywfm_ifstate.c cywfm_irq.c cywfm_intr.c cywfm_cardintr.c
SRCS+=	cywfm_assoc.c cywfm_joindiag.c cywfm_keys.c cywfm_mcast.c
SRCS+=	cywfm_mic.c cywfm_mon.c cywfm_monprobe.c
SRCS+=	cywfm_monframe.c cywfm_monhdr.c cywfm_monrtap.c cywfm_monvap.c
SRCS+=	cywfm_ap.c cywfm_apcfg.c cywfm_apdata.c cywfm_apkick.c cywfm_apsta.c
SRCS+=	cywfm_apjoin.c cywfm_aptry.c cywfm_apif.c cywfm_apfollow.c
SRCS+=	cywfm_keygroup.c
SRCS+=	cywfm_poll.c cywfm_scan.c cywfm_sdio.c cywfm_sdpcm.c
SRCS+=	cywfm_sdpcmseq.c cywfm_seqring.c
SRCS+=	cywfm_sleep.c cywfm_sleepbus.c cywfm_srcap.c cywfm_srsetup.c
SRCS+=	cywfm_start.c
SRCS+=	cywfm_recover.c
SRCS+=	cywfm_country.c cywfm_link.c cywfm_state.c cywfm_warm.c
SRCS+=	cywfm_wlan.c cywfm_wlcc.c cywfm_wlkey.c cywfm_wllink.c cywfm_wlscan.c
SRCS+=	cywfm_wlburst.c cywfm_wlreqie.c cywfm_wlgate.c
SRCS+=	cywfm_wlap.c cywfm_wlapcfg.c cywfm_wlapsec.c cywfm_wlapsta.c
SRCS+=	cywfm_wlaplive.c cywfm_aplive.c cywfm_wlapgate.c
SRCS+=	cywfm_wlchan.c cywfm_wide.c cywfm_widechan.c
SRCS+=	cywfm_wldfs.c cywfm_apdfs.c cywfm_apdfsprep.c
SRCS+=	cywfm_wlif.c cywfm_wlifmap.c cywfm_wlmvap.c cywfm_wlstate.c
SRCS+=	cywfm_offload.c cywfm_offloadfw.c cywfm_wlofl.c
SRCS+=	cywfm_sae.c cywfm_wlsae.c
SRCS+=	bus_if.h device_if.h ofw_bus_if.h

.if ${CYWFM_BUS} == "sdiob"
SRCS+=	cywfm_sdiob.c cywfm_sdiob_cam.c
SRCS+=	sdio_if.h opt_cam.h
.elif ${CYWFM_BUS} == "mmcbr"
SRCS+=	cywfm_mmcbr.c cywfm_card.c cywfm_guard.c cywfm_host.c cywfm_io.c
SRCS+=	cywfm_ioblock.c
SRCS+=	cywfm_irqfix.c cywfm_pins.c cywfm_wlon.c cywfm_hshost.c cywfm_cardhost.c
SRCS+=	cywfm_gio.c cywfm_giogpio.c cywfm_wlonrule.c cywfm_cardpins.c
SRCS+=	gpio_if.h mmcbr_if.h sdhci_if.h
# dev/sdhci/sdhci.h (cywfm_irqfix.c) includes it.
SRCS+=	opt_mmccam.h
.else
.error CYWFM_BUS is "${CYWFM_BUS}": mmcbr or sdiob
.endif

.include <bsd.kmod.mk>
