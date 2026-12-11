# Top-level targets.  `test` and `coverage` run anywhere with a C
# compiler; `module`, `load`, `unload` and `status` need FreeBSD; the
# install targets stage into DESTDIR anywhere.

help:
	@echo "make test      host tests for the kernel-independent code"
	@echo "make coverage  host tests with per-file coverage"
	@echo "make firmware  fetch and verify the firmware files into firmware/"
	@echo "make install-firmware  also install them into /boot/firmware (root)"
	@echo "make module    build driver/cywfm.ko (FreeBSD)"
	@echo "make load      load the module and show its log (FreeBSD, root)"
	@echo "make unload    unload the module (FreeBSD, root)"
	@echo "make status    show hw.cywfm sysctl values (FreeBSD)"
	@echo "make release   build the module, copy it to release/ with its SHA-256 (FreeBSD)"
	@echo "make package  pack the built module, firmware, licences, install script and man page (FreeBSD)"
	@echo "make install  build and install the module and the manual page (FreeBSD, root)"
	@echo "make uninstall  remove both again (the firmware files stay)"
	@echo "make install-module  install MODULE (default driver/cywfm.ko) into MODDIR"
	@echo "make install-man     install man/cywfm.4 as cywfm.4.gz into MANDIR"
	@echo "make uninstall-module, uninstall-man  the reverse"
	@echo "                     DESTDIR, MODDIR and MANDIR move the targets"
	@echo "make clean    remove build output"

test:
	cd tests && $(MAKE) test
	sh tests/test_card.sh
	sh tests/test_firmware.sh
	sh tests/test_board_report.sh
	sh tests/test_self_test.sh
	sh tests/test_hostap_test.sh
	sh tests/test_hostap_scen.sh
	sh tests/test_hostap_klog.sh
	sh tests/test_hostap_ap5.sh
	sh tests/test_hostap_ap6.sh
	sh tests/test_hostap_ap7.sh
	sh tests/test_mmccam_boot.sh
	sh tests/test_man.sh
	sh tests/test_package.sh
	sh tests/test_join_count.sh
	sh tests/test_join_summary.sh
	sh tests/test_reload_test.sh
	sh tests/test_fw_counters.sh
	sh tests/test_tcp_throughput.sh
	sh tests/test_sysctl_read.sh
	sh tests/test_board_lib.sh
	sh tests/test_unload_gate.sh
	sh tests/test_btc_mode.sh
	sh tests/test_first_join_delay.sh
	sh tests/test_teardown_race.sh
	sh tests/test_sae_test.sh
	sh tests/test_rf_survey.sh

coverage:
	cd tests && $(MAKE) coverage

firmware:
	tools/fetch-firmware.sh

install-firmware:
	tools/fetch-firmware.sh -i

module:
	cd driver && $(MAKE)

load: module
	kldload ./driver/cywfm.ko
	dmesg | grep cywfm: | tail -20

unload:
	kldunload cywfm

status:
	sysctl hw.cywfm

# The module as released for cards prepared without a build on the board
# (docs/install-card.md).  Run on the FreeBSD release the directory names.
RELEASEDIR = release/freebsd-15.1-arm64

release: module
	mkdir -p $(RELEASEDIR)
	cp driver/cywfm.ko $(RELEASEDIR)/cywfm.ko
	cd $(RELEASEDIR) && echo "$$(sha256 -q cywfm.ko)  cywfm.ko" > SHA256
	cat $(RELEASEDIR)/SHA256

# The release archive: tools/package.sh, from the module this checkout
# built.  Test the packing without a build: tools/package.sh -k file.
package: module
	tools/package.sh -k $(MODULE)

# Installation on a board that builds the module itself.  The firmware
# files are a separate step (install-firmware).  MODULE may name a built
# module, for example one taken from release/; DESTDIR stages the files.
DESTDIR ?=
MODDIR ?= /boot/modules
MANDIR ?= /usr/local/share/man/man4
MODULE ?= driver/cywfm.ko

install: module install-module install-man

uninstall: uninstall-module uninstall-man

install-module:
	mkdir -p $(DESTDIR)$(MODDIR)
	cp $(MODULE) $(DESTDIR)$(MODDIR)/cywfm.ko
	chmod 0555 $(DESTDIR)$(MODDIR)/cywfm.ko
	@if [ -z "$(DESTDIR)" ]; then kldxref $(MODDIR); fi

uninstall-module:
	rm -f $(DESTDIR)$(MODDIR)/cywfm.ko
	@if [ -z "$(DESTDIR)" ] && [ -d $(MODDIR) ]; then kldxref $(MODDIR); fi

install-man:
	mkdir -p $(DESTDIR)$(MANDIR)
	gzip -cn9 man/cywfm.4 > $(DESTDIR)$(MANDIR)/cywfm.4.gz
	chmod 0444 $(DESTDIR)$(MANDIR)/cywfm.4.gz

uninstall-man:
	rm -f $(DESTDIR)$(MANDIR)/cywfm.4.gz

clean:
	cd tests && $(MAKE) clean
	-cd driver && $(MAKE) clean

.PHONY: help test coverage firmware install-firmware module load unload status release package install uninstall install-module uninstall-module install-man uninstall-man clean
