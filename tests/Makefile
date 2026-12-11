# Host-side tests for the kernel-independent parts of the driver.
# Works with GNU make and BSD make; needs a C compiler and gcov.
#
#   test_sdio  driver/cywfm_sdio.c, driver/cywfm_cccr.c
#   test_chip  driver/cywfm_chip.c
#   test_irq   driver/cywfm_irq.c
#   test_intr  driver/cywfm_intr.c (SDIO card interrupt)
#   test_board driver/cywfm_board.c (board profiles, firmware by board)
#   test_erom  driver/cywfm_erom.c, with the EROM captured from the chip
#              (fixtures/cyw43455-erom.inc, fixtures/bcm43430-erom.inc)
#   test_fw    driver/cywfm_fw.c; also parses the real NVRAM file when
#              it has been fetched into ../firmware (make firmware)
#   test_sdpcm driver/cywfm_sdpcm.c
#   test_sdpcmseq driver/cywfm_sdpcmseq.c (receive order); with
#              test_sdpcmseq2.c the sequences of sdpcmseq_cases.h, with
#              test_sdpcmseq3.c driver/cywfm_seqring.c (last frames)
#   test_glom  driver/cywfm_glom.c (aggregated receive frames)
#   test_bcdc  driver/cywfm_bcdc.c; with driver/cywfm_sdpcm.c a long
#              control frame end to end
#   test_event driver/cywfm_event.c, with event frames captured from the
#              chip (fixtures/cyw43455-events.inc)
#   test_data  driver/cywfm_data.c
#   test_wlscan driver/cywfm_wlscan.c, with the scan results captured
#              from the chip (fixtures/cyw43455-events.inc)
#   test_wlkey driver/cywfm_wlkey.c (join, key and disassociation
#              parameters)
#   test_wlreqie driver/cywfm_wlreqie.c (the RSN or WPA element of
#              a station's association request against the one given;
#              the rejoin of hw.cywfm.join_ie_rejoin, the join numbers
#              that tell an event of the association left, its link
#              down and the wait before the rejoin's join, no second
#              rejoin before an association is reported)
#   test_wlburst driver/cywfm_wlburst.c (the probe burst of
#              hw.cywfm.join_seq_burst before the first join after a
#              load: when, how many probes, the bounded wait)
#   test_wlgate driver/cywfm_wlgate.c (the ioctl gate of the vaps: enter,
#              exit, close and the wait step of a vap destroy)
#   test_wllink driver/cywfm_wllink.c (country, dBm, rate, power)
#   test_wlcc  driver/cywfm_wlcc.c (the country claimed in
#              net80211's regdomain at attach, letters to ISO number)
#   test_wlchan driver/cywfm_wlchan.c (chanspec encoder and decoder, the
#              "chanspecs" list, wide channel offer)
#   test_wldfs driver/cywfm_wldfs.c (DFS status and the host's steps)
#   test_wlap  driver/cywfm_wlap.c, driver/cywfm_wlapsta.c (access point:
#              association request elements, channel, port rules, events,
#              station commands)
#   test_wlapcfg driver/cywfm_wlapsec.c, driver/cywfm_wlapcfg.c (access
#              point: security, BSS start and stop settings); with
#              test_wlapcfg2.c the plans of bsscfg 0 against
#              fixtures/wlapcfg-primary.inc (written before the second interface
#              by wlapcfg_golden.c) and those of a second interface;
#              with test_wlapcfg3.c WPA-PSK and WPA/WPA2 mixed;
#              with test_wlapcfg4.c driver/cywfm_wlapgate.c (whether a
#              move into RUN starts the BSS: ifnet down, security
#              removed from a running secured BSS); with test_wlapcfg5.c
#              its retry of an interface-up net80211 dropped
#              and of a vap left in RUN with no BSS
#   test_wlaplive driver/cywfm_wlaplive.c (which request on a running BSS
#              the firmware takes live: hidessid as closednet)
#   test_fwprobe driver/cywfm_fwprobe.c (the hw.cywfm.fw_get request text)
#   test_wlif  driver/cywfm_wlif.c, driver/cywfm_wlifmap.c (second
#              firmware interface: bsscfg prefix, interface_create,
#              IF event, address, interface map)
#   test_wlmvap driver/cywfm_wlmvap.c (station and access point on one
#              chip: newstate calls, join rules, follow)
#   test_hs    driver/cywfm_hs.c (bus speed register, high-speed decision)
#   test_sleep driver/cywfm_srcap.c, driver/cywfm_sleep.c (bus sleep:
#              save/restore engine registers, state machine)
#   test_wlofl driver/cywfm_wlofl.c (ARP and ND offload, packet
#              filter and keep-alive plans)
#   test_monprobe driver/cywfm_monprobe.c (the hw.cywfm.mon_set
#              rules, the data channel frame classes, the log rate)
#   test_monframe driver/cywfm_monframe.c, driver/cywfm_monhdr.c,
#              driver/cywfm_monrtap.c (monitor vap, the 802.11
#              frame parser in both formats, the 43455's receive status
#              header, counters, radiotap); with driver/cywfm_bcdc.c
#              for its little-endian reader
#   test_start driver/cywfm_start.c (start thread of bus sdiob,
#              its steps, outcome, detach wait and hw.cywfm.start text)
#   test_wlonrule driver/cywfm_wlonrule.c (hw.cywfm.pi5_wl_on mode,
#              guards, data word, read-back checks, timing, state text)
#   test_fcstall driver/cywfm_fcstall.c (flow control stall guard: when
#              hw.cywfm.fc_stall_ms fires, and when it gives up after its
#              own re-join)
#   test_state driver/cywfm_state.c (text of hw.cywfm.chip_state: a field
#              added to the line, the size probe's placeholder, the
#              longest line against CYWFM_STATE_LEN)
#   test_wlsae driver/cywfm_wlsae.c (external SAE: "cap" word, event_msgs_ext,
#              events 187 and 188, mgmt_frame and auth_status buffers,
#              state machine, record ring) and the ABI of
#              driver/cywfm_extauth.h (sizes and offsets)
#   test_cardpins driver/cywfm_cardpins.c (whether GPIO 48-53 may be freed
#              on a board without a profile: pin functions, card controllers)
#   test_fault driver/cywfm_fault.c (fault classes of the poll thread,
#              their action and text); the trap record parser is in
#              test_fw

CC ?=		cc
DRIVER =	../driver
TESTFLAGS =	-std=c11 -Wall -Wextra -Werror -O0 -g --coverage -I$(DRIVER)
SDIO_SRCS =	$(DRIVER)/cywfm_sdio.c $(DRIVER)/cywfm_cccr.c
CHIP_SRCS =	$(DRIVER)/cywfm_chip.c
IRQ_SRCS =	$(DRIVER)/cywfm_irq.c
INTR_SRCS =	$(DRIVER)/cywfm_intr.c
BOARD_SRCS =	$(DRIVER)/cywfm_board.c
EROM_SRCS =	$(DRIVER)/cywfm_erom.c
FW_SRCS =	$(DRIVER)/cywfm_fw.c
SDPCM_SRCS =	$(DRIVER)/cywfm_sdpcm.c
SDPCMSEQ_SRCS =	$(DRIVER)/cywfm_sdpcmseq.c $(DRIVER)/cywfm_seqring.c \
		$(DRIVER)/cywfm_sdpcm.c
GLOM_SRCS =	$(DRIVER)/cywfm_glom.c $(SDPCM_SRCS)
BCDC_SRCS =	$(DRIVER)/cywfm_bcdc.c
EVENT_SRCS =	$(DRIVER)/cywfm_event.c $(DRIVER)/cywfm_data.c $(DRIVER)/cywfm_sdpcm.c
DATA_SRCS =	$(DRIVER)/cywfm_data.c $(DRIVER)/cywfm_sdpcm.c
WLSCAN_SRCS =	$(DRIVER)/cywfm_wlscan.c $(EVENT_SRCS) $(WLCHAN_SRCS)
WLCHAN_SRCS =	$(DRIVER)/cywfm_wlchan.c
WLDFS_SRCS =	$(DRIVER)/cywfm_wldfs.c
WLKEY_SRCS =	$(DRIVER)/cywfm_wlkey.c $(WLCHAN_SRCS)
WLREQIE_SRCS =	$(DRIVER)/cywfm_wlreqie.c $(WLKEY_SRCS)
WLBURST_SRCS =	$(DRIVER)/cywfm_wlburst.c
WLGATE_SRCS =	$(DRIVER)/cywfm_wlgate.c
WLLINK_SRCS =	$(DRIVER)/cywfm_wllink.c $(WLCHAN_SRCS)
WLAP_SRCS =	$(DRIVER)/cywfm_wlap.c $(DRIVER)/cywfm_wlapsta.c $(BCDC_SRCS) \
		$(WLCHAN_SRCS)
WLAPCFG_SRCS =	$(DRIVER)/cywfm_wlapsec.c $(DRIVER)/cywfm_wlapcfg.c \
		$(DRIVER)/cywfm_wlapgate.c \
		$(DRIVER)/cywfm_wlap.c $(WLKEY_SRCS) $(BCDC_SRCS)
WLAPLIVE_SRCS =	$(DRIVER)/cywfm_wlaplive.c
FWPROBE_SRCS =	$(DRIVER)/cywfm_fwprobe.c
WLMVAP_SRCS =	$(DRIVER)/cywfm_wlmvap.c
HS_SRCS =	$(DRIVER)/cywfm_hs.c
SLEEP_SRCS =	$(DRIVER)/cywfm_srcap.c $(DRIVER)/cywfm_sleep.c
WLOFL_SRCS =	$(DRIVER)/cywfm_wlofl.c
MONPROBE_SRCS =	$(DRIVER)/cywfm_monprobe.c $(DATA_SRCS)
MONFRAME_SRCS =	$(DRIVER)/cywfm_monframe.c $(DRIVER)/cywfm_monhdr.c \
		$(DRIVER)/cywfm_monrtap.c $(DRIVER)/cywfm_wlchan.c \
		$(MONPROBE_SRCS) $(BCDC_SRCS)
START_SRCS =	$(DRIVER)/cywfm_start.c
WLONRULE_SRCS =	$(DRIVER)/cywfm_wlonrule.c
FCSTALL_SRCS =	$(DRIVER)/cywfm_fcstall.c
FAULT_SRCS =	$(DRIVER)/cywfm_fault.c
CARDPINS_SRCS =	$(DRIVER)/cywfm_cardpins.c
STATE_SRCS =	$(DRIVER)/cywfm_state.c
WLSAE_SRCS =	$(DRIVER)/cywfm_wlsae.c
WLCC_SRCS =	$(DRIVER)/cywfm_wlcc.c
WLIF_SRCS =	$(DRIVER)/cywfm_wlif.c $(DRIVER)/cywfm_wlifmap.c $(BCDC_SRCS)
WLAP_HDRS =	$(DRIVER)/cywfm_wlap.h $(DRIVER)/cywfm_wlkey.h \
		$(DRIVER)/cywfm_wlscan.h $(DRIVER)/cywfm_bcdc.h \
		$(DRIVER)/cywfm_wlchan.h

all: test

test_sdio: test_sdio.c $(SDIO_SRCS) $(DRIVER)/cywfm_sdio.h
	$(CC) $(TESTFLAGS) -o test_sdio test_sdio.c $(SDIO_SRCS)

test_chip: test_chip.c $(CHIP_SRCS) $(DRIVER)/cywfm_chip.h
	$(CC) $(TESTFLAGS) -o test_chip test_chip.c $(CHIP_SRCS)

test_irq: test_irq.c $(IRQ_SRCS) $(DRIVER)/cywfm_irq.h
	$(CC) $(TESTFLAGS) -o test_irq test_irq.c $(IRQ_SRCS)

test_intr: test_intr.c $(INTR_SRCS) $(DRIVER)/cywfm_intr.h
	$(CC) $(TESTFLAGS) -o test_intr test_intr.c $(INTR_SRCS)

test_board: test_board.c $(BOARD_SRCS) $(DRIVER)/cywfm_board.h
	$(CC) $(TESTFLAGS) -o test_board test_board.c $(BOARD_SRCS)

test_erom: test_erom.c $(EROM_SRCS) $(DRIVER)/cywfm_erom.h fixtures/cyw43455-erom.inc fixtures/bcm43430-erom.inc
	$(CC) $(TESTFLAGS) -o test_erom test_erom.c $(EROM_SRCS)

test_fw: test_fw.c $(FW_SRCS) $(DRIVER)/cywfm_fw.h
	$(CC) $(TESTFLAGS) -o test_fw test_fw.c $(FW_SRCS)

test_sdpcm: test_sdpcm.c $(SDPCM_SRCS) $(DRIVER)/cywfm_sdpcm.h
	$(CC) $(TESTFLAGS) -o test_sdpcm test_sdpcm.c $(SDPCM_SRCS)

test_sdpcmseq: test_sdpcmseq.c test_sdpcmseq2.c test_sdpcmseq3.c sdpcmseq_cases.h $(SDPCMSEQ_SRCS) $(DRIVER)/cywfm_sdpcmseq.h $(DRIVER)/cywfm_seqring.h $(DRIVER)/cywfm_sdpcm.h
	$(CC) $(TESTFLAGS) -o test_sdpcmseq test_sdpcmseq.c test_sdpcmseq2.c test_sdpcmseq3.c $(SDPCMSEQ_SRCS)

test_glom: test_glom.c $(GLOM_SRCS) $(DRIVER)/cywfm_glom.h $(DRIVER)/cywfm_sdpcm.h
	$(CC) $(TESTFLAGS) -o test_glom test_glom.c $(GLOM_SRCS)

test_bcdc: test_bcdc.c $(BCDC_SRCS) $(SDPCM_SRCS) $(DRIVER)/cywfm_bcdc.h $(DRIVER)/cywfm_sdpcm.h
	$(CC) $(TESTFLAGS) -o test_bcdc test_bcdc.c $(BCDC_SRCS) $(SDPCM_SRCS)

test_event: test_event.c $(EVENT_SRCS) $(DRIVER)/cywfm_event.h fixtures/cyw43455-events.inc
	$(CC) $(TESTFLAGS) -o test_event test_event.c $(EVENT_SRCS)

test_data: test_data.c $(DATA_SRCS) $(DRIVER)/cywfm_data.h
	$(CC) $(TESTFLAGS) -o test_data test_data.c $(DATA_SRCS)

test_wlscan: test_wlscan.c $(WLSCAN_SRCS) $(DRIVER)/cywfm_wlscan.h $(DRIVER)/cywfm_wlchan.h fixtures/cyw43455-events.inc
	$(CC) $(TESTFLAGS) -o test_wlscan test_wlscan.c $(WLSCAN_SRCS)

test_wlkey: test_wlkey.c $(WLKEY_SRCS) $(DRIVER)/cywfm_wlkey.h $(DRIVER)/cywfm_wlchan.h $(DRIVER)/cywfm_wlscan.h
	$(CC) $(TESTFLAGS) -o test_wlkey test_wlkey.c $(WLKEY_SRCS)

test_wlreqie: test_wlreqie.c $(WLREQIE_SRCS) $(DRIVER)/cywfm_wlreqie.h $(DRIVER)/cywfm_wlkey.h $(DRIVER)/cywfm_wlchan.h $(DRIVER)/cywfm_wlscan.h
	$(CC) $(TESTFLAGS) -o test_wlreqie test_wlreqie.c $(WLREQIE_SRCS)

test_wlburst: test_wlburst.c $(WLBURST_SRCS) $(DRIVER)/cywfm_wlburst.h
	$(CC) $(TESTFLAGS) -o test_wlburst test_wlburst.c $(WLBURST_SRCS)

test_wlgate: test_wlgate.c $(WLGATE_SRCS) $(DRIVER)/cywfm_wlgate.h
	$(CC) $(TESTFLAGS) -o test_wlgate test_wlgate.c $(WLGATE_SRCS)

test_wllink: test_wllink.c $(WLLINK_SRCS) $(DRIVER)/cywfm_wllink.h $(DRIVER)/cywfm_wlchan.h $(DRIVER)/cywfm_wlscan.h
	$(CC) $(TESTFLAGS) -o test_wllink test_wllink.c $(WLLINK_SRCS)

test_wlcc: test_wlcc.c $(WLCC_SRCS) $(DRIVER)/cywfm_wlcc.h
	$(CC) $(TESTFLAGS) -o test_wlcc test_wlcc.c $(WLCC_SRCS)

test_wlchan: test_wlchan.c $(WLCHAN_SRCS) $(DRIVER)/cywfm_wlchan.h $(DRIVER)/cywfm_wlscan.h
	$(CC) $(TESTFLAGS) -o test_wlchan test_wlchan.c $(WLCHAN_SRCS)

test_wldfs: test_wldfs.c $(WLDFS_SRCS) $(DRIVER)/cywfm_wldfs.h $(DRIVER)/cywfm_wlscan.h
	$(CC) $(TESTFLAGS) -o test_wldfs test_wldfs.c $(WLDFS_SRCS)

test_wlap: test_wlap.c $(WLAP_SRCS) $(WLAP_HDRS) $(DRIVER)/cywfm_event.h
	$(CC) $(TESTFLAGS) -o test_wlap test_wlap.c $(WLAP_SRCS)

test_wlapcfg: test_wlapcfg.c test_wlapcfg2.c test_wlapcfg3.c test_wlapcfg4.c test_wlapcfg5.c wlapcfg_cases.h fixtures/wlapcfg-primary.inc $(WLAPCFG_SRCS) $(WLAP_HDRS) $(DRIVER)/cywfm_wlapcfg.h
	$(CC) $(TESTFLAGS) -o test_wlapcfg test_wlapcfg.c test_wlapcfg2.c test_wlapcfg3.c test_wlapcfg4.c test_wlapcfg5.c $(WLAPCFG_SRCS)

test_wlaplive: test_wlaplive.c $(WLAPLIVE_SRCS) $(DRIVER)/cywfm_wlaplive.h $(DRIVER)/cywfm_wlapcfg.h
	$(CC) $(TESTFLAGS) -o test_wlaplive test_wlaplive.c $(WLAPLIVE_SRCS)

test_fwprobe: test_fwprobe.c $(FWPROBE_SRCS) $(DRIVER)/cywfm_fwprobe.h $(DRIVER)/cywfm_bcdc.h $(DRIVER)/cywfm_wlif.h
	$(CC) $(TESTFLAGS) -o test_fwprobe test_fwprobe.c $(FWPROBE_SRCS)

test_wlmvap: test_wlmvap.c $(WLMVAP_SRCS) $(DRIVER)/cywfm_wlmvap.h $(DRIVER)/cywfm_wlscan.h
	$(CC) $(TESTFLAGS) -o test_wlmvap test_wlmvap.c $(WLMVAP_SRCS)

test_wlofl: test_wlofl.c $(WLOFL_SRCS) $(DRIVER)/cywfm_wlofl.h $(DRIVER)/cywfm_wlscan.h
	$(CC) $(TESTFLAGS) -o test_wlofl test_wlofl.c $(WLOFL_SRCS)

test_monprobe: test_monprobe.c $(MONPROBE_SRCS) $(DRIVER)/cywfm_monprobe.h $(DRIVER)/cywfm_data.h
	$(CC) $(TESTFLAGS) -o test_monprobe test_monprobe.c $(MONPROBE_SRCS)

test_monframe: test_monframe.c $(MONFRAME_SRCS) $(DRIVER)/cywfm_bcdc.h $(DRIVER)/cywfm_monframe.h $(DRIVER)/cywfm_monprobe.h $(DRIVER)/cywfm_data.h $(DRIVER)/cywfm_chip.h $(DRIVER)/cywfm_wlchan.h
	$(CC) $(TESTFLAGS) -o test_monframe test_monframe.c $(MONFRAME_SRCS)

test_start: test_start.c $(START_SRCS) $(DRIVER)/cywfm_start.h
	$(CC) $(TESTFLAGS) -o test_start test_start.c $(START_SRCS)

test_wlonrule: test_wlonrule.c $(WLONRULE_SRCS) $(DRIVER)/cywfm_wlonrule.h
	$(CC) $(TESTFLAGS) -o test_wlonrule test_wlonrule.c $(WLONRULE_SRCS)

test_fcstall: test_fcstall.c $(FCSTALL_SRCS) $(DRIVER)/cywfm_fcstall.h
	$(CC) $(TESTFLAGS) -o test_fcstall test_fcstall.c $(FCSTALL_SRCS)

test_cardpins: test_cardpins.c $(CARDPINS_SRCS) $(DRIVER)/cywfm_cardpins.h
	$(CC) $(TESTFLAGS) -o test_cardpins test_cardpins.c $(CARDPINS_SRCS)

test_fault: test_fault.c $(FAULT_SRCS) $(DRIVER)/cywfm_fault.h $(DRIVER)/cywfm_fw.h
	$(CC) $(TESTFLAGS) -o test_fault test_fault.c $(FAULT_SRCS)

# Writes the fixture of test_wlapcfg2.c from the plans of the checkout;
# run only at a commit whose bsscfg 0 plans are the reference.
wlapcfg-golden: wlapcfg_golden.c wlapcfg_cases.h $(WLAPCFG_SRCS)
	$(CC) -std=c11 -Wall -Wextra -Werror -I$(DRIVER) -o wlapcfg_golden wlapcfg_golden.c $(WLAPCFG_SRCS)
	./wlapcfg_golden > fixtures/wlapcfg-primary.inc
	rm -f wlapcfg_golden

test_hs: test_hs.c $(HS_SRCS) $(DRIVER)/cywfm_hs.h $(DRIVER)/cywfm_sdio.h
	$(CC) $(TESTFLAGS) -o test_hs test_hs.c $(HS_SRCS)
test_sleep: test_sleep.c $(SLEEP_SRCS) $(DRIVER)/cywfm_sleep.h $(DRIVER)/cywfm_chip.h
	$(CC) $(TESTFLAGS) -o test_sleep test_sleep.c $(SLEEP_SRCS)

test_state: test_state.c $(STATE_SRCS) $(DRIVER)/cywfm_state.h
	$(CC) $(TESTFLAGS) -o test_state test_state.c $(STATE_SRCS)

test_wlsae: test_wlsae.c $(WLSAE_SRCS) $(DRIVER)/cywfm_wlsae.h $(DRIVER)/cywfm_extauth.h $(DRIVER)/cywfm_event.h
	$(CC) $(TESTFLAGS) -o test_wlsae test_wlsae.c $(WLSAE_SRCS)

test_wlif: test_wlif.c $(WLIF_SRCS) $(DRIVER)/cywfm_wlif.h $(DRIVER)/cywfm_bcdc.h
	$(CC) $(TESTFLAGS) -o test_wlif test_wlif.c $(WLIF_SRCS)

test: test_sdio test_chip test_irq test_intr test_board test_erom test_fw test_sdpcm test_sdpcmseq test_glom test_bcdc \
    test_event test_data test_wlscan test_wlkey test_wlreqie test_wlburst test_wlgate test_wllink test_wlcc test_wlchan test_wldfs \
    test_wlap test_wlapcfg test_fwprobe test_wlif test_wlmvap test_hs test_sleep test_wlofl \
    test_monprobe test_start test_wlonrule test_fcstall test_fault test_wlaplive test_monframe test_state test_wlsae test_cardpins
	./test_sdio
	./test_chip
	./test_irq
	./test_intr
	./test_board
	./test_erom
	./test_fw
	./test_sdpcm
	./test_sdpcmseq
	./test_glom
	./test_bcdc
	./test_event
	./test_data
	./test_wlscan
	./test_wlkey
	./test_wlreqie
	./test_wlburst
	./test_wlgate
	./test_wllink
	./test_wlcc
	./test_wlchan
	./test_wldfs
	./test_wlap
	./test_wlapcfg
	./test_fwprobe
	./test_wlif
	./test_wlmvap
	./test_hs
	./test_sleep
	./test_wlofl
	./test_monprobe
	./test_start
	./test_wlonrule
	./test_fcstall
	./test_fault
	./test_cardpins
	./test_wlaplive
	./test_monframe
	./test_state
	./test_wlsae

# Line and branch coverage of the driver sources, per file.
coverage: test
	gcov -b -o . test_sdio-cywfm_sdio.gcda 2>/dev/null | \
	    grep -A3 "cywfm_sdio.c'"
	gcov -b -o . test_sdio-cywfm_cccr.gcda 2>/dev/null | \
	    grep -A3 "cywfm_cccr.c'"
	gcov -b -o . test_chip-cywfm_chip.gcda 2>/dev/null | \
	    grep -A3 "cywfm_chip.c'"
	gcov -b -o . test_irq-cywfm_irq.gcda 2>/dev/null | \
	    grep -A3 "cywfm_irq.c'"
	gcov -b -o . test_intr-cywfm_intr.gcda 2>/dev/null | \
	    grep -A3 "cywfm_intr.c'"
	gcov -b -o . test_board-cywfm_board.gcda 2>/dev/null | \
	    grep -A3 "cywfm_board.c'"
	gcov -b -o . test_erom-cywfm_erom.gcda 2>/dev/null | \
	    grep -A3 "cywfm_erom.c'"
	gcov -b -o . test_fw-cywfm_fw.gcda 2>/dev/null | \
	    grep -A3 "cywfm_fw.c'"
	gcov -b -o . test_sdpcm-cywfm_sdpcm.gcda 2>/dev/null | \
	    grep -A3 "cywfm_sdpcm.c'"
	gcov -b -o . test_sdpcmseq-cywfm_sdpcmseq.gcda 2>/dev/null | \
	    grep -A3 "cywfm_sdpcmseq.c'"
	gcov -b -o . test_sdpcmseq-cywfm_seqring.gcda 2>/dev/null | \
	    grep -A3 "cywfm_seqring.c'"
	gcov -b -o . test_glom-cywfm_glom.gcda 2>/dev/null | \
	    grep -A3 "cywfm_glom.c'"
	gcov -b -o . test_bcdc-cywfm_bcdc.gcda 2>/dev/null | \
	    grep -A3 "cywfm_bcdc.c'"
	gcov -b -o . test_event-cywfm_event.gcda 2>/dev/null | \
	    grep -A3 "cywfm_event.c'"
	gcov -b -o . test_data-cywfm_data.gcda 2>/dev/null | \
	    grep -A3 "cywfm_data.c'"
	gcov -b -o . test_wlscan-cywfm_wlscan.gcda 2>/dev/null | \
	    grep -A3 "cywfm_wlscan.c'"
	gcov -b -o . test_wlkey-cywfm_wlkey.gcda 2>/dev/null | \
	    grep -A3 "cywfm_wlkey.c'"
	gcov -b -o . test_wlreqie-cywfm_wlreqie.gcda 2>/dev/null | \
	    grep -A3 "cywfm_wlreqie.c'"
	gcov -b -o . test_wlburst-cywfm_wlburst.gcda 2>/dev/null | \
	    grep -A3 "cywfm_wlburst.c'"
	gcov -b -o . test_wlgate-cywfm_wlgate.gcda 2>/dev/null | \
	    grep -A3 "cywfm_wlgate.c'"
	gcov -b -o . test_wllink-cywfm_wllink.gcda 2>/dev/null | \
	    grep -A3 "cywfm_wllink.c'"
	gcov -b -o . test_wlcc-cywfm_wlcc.gcda 2>/dev/null | \
	    grep -A3 "cywfm_wlcc.c'"
	gcov -b -o . test_wlchan-cywfm_wlchan.gcda 2>/dev/null | \
	    grep -A3 "cywfm_wlchan.c'"
	gcov -b -o . test_wldfs-cywfm_wldfs.gcda 2>/dev/null | \
	    grep -A3 "cywfm_wldfs.c'"
	gcov -b -o . test_wlap-cywfm_wlap.gcda 2>/dev/null | \
	    grep -A3 "cywfm_wlap.c'"
	gcov -b -o . test_wlap-cywfm_wlapsta.gcda 2>/dev/null | \
	    grep -A3 "cywfm_wlapsta.c'"
	gcov -b -o . test_wlapcfg-cywfm_wlapsec.gcda 2>/dev/null | \
	    grep -A3 "cywfm_wlapsec.c'"
	gcov -b -o . test_wlapcfg-cywfm_wlapcfg.gcda 2>/dev/null | \
	    grep -A3 "cywfm_wlapcfg.c'"
	gcov -b -o . test_wlapcfg-cywfm_wlapgate.gcda 2>/dev/null | \
	    grep -A3 "cywfm_wlapgate.c'"
	gcov -b -o . test_fwprobe-cywfm_fwprobe.gcda 2>/dev/null | \
	    grep -A3 "cywfm_fwprobe.c'"
	gcov -b -o . test_wlif-cywfm_wlif.gcda 2>/dev/null | \
	    grep -A3 "cywfm_wlif.c'"
	gcov -b -o . test_wlif-cywfm_wlifmap.gcda 2>/dev/null | \
	    grep -A3 "cywfm_wlifmap.c'"
	gcov -b -o . test_wlmvap-cywfm_wlmvap.gcda 2>/dev/null | \
	    grep -A3 "cywfm_wlmvap.c'"
	gcov -b -o . test_hs-cywfm_hs.gcda 2>/dev/null | \
	    grep -A3 "cywfm_hs.c'"
	gcov -b -o . test_sleep-cywfm_srcap.gcda 2>/dev/null | \
	    grep -A3 "cywfm_srcap.c'"
	gcov -b -o . test_sleep-cywfm_sleep.gcda 2>/dev/null | \
	    grep -A3 "cywfm_sleep.c'"
	gcov -b -o . test_wlofl-cywfm_wlofl.gcda 2>/dev/null | \
	    grep -A3 "cywfm_wlofl.c'"
	gcov -b -o . test_monprobe-cywfm_monprobe.gcda 2>/dev/null | \
	    grep -A3 "cywfm_monprobe.c'"
	gcov -b -o . test_start-cywfm_start.gcda 2>/dev/null | \
	    grep -A3 "cywfm_start.c'"
	gcov -b -o . test_wlonrule-cywfm_wlonrule.gcda 2>/dev/null | \
	    grep -A3 "cywfm_wlonrule.c'"
	gcov -b -o . test_fcstall-cywfm_fcstall.gcda 2>/dev/null | \
	    grep -A3 "cywfm_fcstall.c'"
	gcov -b -o . test_cardpins-cywfm_cardpins.gcda 2>/dev/null | \
	    grep -A3 "cywfm_cardpins.c'"
	gcov -b -o . test_fault-cywfm_fault.gcda 2>/dev/null | \
	    grep -A3 "cywfm_fault.c'"
	gcov -b -o . test_wlaplive-cywfm_wlaplive.gcda 2>/dev/null | \
	    grep -A3 "cywfm_wlaplive.c'"
	gcov -b -o . test_monframe-cywfm_monframe.gcda 2>/dev/null | \
	    grep -A3 "cywfm_monframe.c'"
	gcov -b -o . test_monframe-cywfm_monrtap.gcda 2>/dev/null | \
	    grep -A3 "cywfm_monrtap.c'"
	gcov -b -o . test_monframe-cywfm_monhdr.gcda 2>/dev/null | \
	    grep -A3 "cywfm_monhdr.c'"
	gcov -b -o . test_state-cywfm_state.gcda 2>/dev/null | \
	    grep -A3 "cywfm_state.c'"
	gcov -b -o . test_wlsae-cywfm_wlsae.gcda 2>/dev/null | \
	    grep -A3 "cywfm_wlsae.c'"

clean:
	rm -f test_sdio test_chip test_irq test_intr test_board test_erom test_fw test_sdpcm test_sdpcmseq test_glom test_bcdc test_event test_data test_wlscan test_wlkey test_wlreqie test_wlburst test_wlgate test_wllink test_wlcc test_wlchan test_wldfs test_wlap test_wlapcfg test_fwprobe test_wlif test_wlmvap test_hs test_sleep test_wlofl test_monprobe test_start test_wlonrule test_fcstall test_fault test_wlaplive test_monframe test_state test_wlsae test_cardpins wlapcfg_golden *.gcda *.gcno *.gcov

.PHONY: all test coverage clean wlapcfg-golden
