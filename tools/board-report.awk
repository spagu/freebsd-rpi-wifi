# SPDX-License-Identifier: BSD-2-Clause
#
# Analysis part of tools/board-report.sh: reads the text of `ofwdump -ap`
# and prints, as Markdown, what a board profile in driver/cywfm_board.c
# needs for this board and where each value comes from.
#
# Variables: known = board names the module has a profile for, separated
# by spaces; mode = "mask" prints the dump back without serial numbers
# and MAC addresses instead of the report.

BEGIN { HEX = "0123456789abcdef" }

function hexval(h) {
	return (index(HEX, substr(h, 1, 1)) * 16 + index(HEX, substr(h, 2, 1)) - 17)
}

# The strings of a property, separated by "|".
function strs(h,    n, a, i, s, c) {
	n = split(h, a, " "); s = ""
	for (i = 1; i <= n; i++) {
		c = hexval(a[i])
		s = s (c == 0 ? "|" : sprintf("%c", c))
	}
	sub(/\|$/, "", s)
	return (s)
}

# The 32-bit cells of a property, separated by spaces.
function cells(h,    n, a, i, s) {
	n = split(h, a, " "); s = ""
	for (i = 1; i + 3 <= n; i += 4)
		s = s (s == "" ? "" : " ") (((hexval(a[i]) * 256 + hexval(a[i + 1])) * 256 + hexval(a[i + 2])) * 256 + hexval(a[i + 3]))
	return (s)
}

function compat(p) { return ("|" strs(prop[p, "compatible"]) "|") }
function enabled(p) { return (strs(prop[p, "status"]) !~ /^disabled/) }
function yesno(b) { return (b ? "true" : "false") }

# The pins of the node's first pin group ("34 35 ..."), "" without one.
function pinsOf(p,    ph) {
	ph = cells(prop[p, "pinctrl-0"]); sub(/ .*/, "", ph)
	if (ph == "" || !(ph in byHandle))
		return ("")
	return (cells(prop[byHandle[ph], "brcm,pins"]))
}

# The number of the line called name on the GPIO controller p, -1: none.
function lineOf(p, name,    n, g, k) {
	n = split(strs(prop[p, "gpio-line-names"]), g, "|")
	for (k = 1; k <= n; k++)
		if (g[k] == name)
			return (k - 1)
	return (-1)
}

function kindOf(p,    c) {
	c = compat(p)
	if (c ~ /\|brcm,bcm2835-(mmc|sdhci)\|/) return ("arasan")
	if (c ~ /\|brcm,bcm2835-sdhost\|/) return ("sdhost")
	if (c ~ /\|brcm,bcm2711-emmc2\|/) return ("emmc2")
	if (c ~ /sdhci|mmc/ && p !~ /pwrseq/) return ("other")
	return ("")
}

/^ *Node 0x[0-9a-f]+:/ {
	match($0, /^ */); depth = RLENGTH / 2
	nm = $0; sub(/^ *Node 0x[0-9a-f]+: */, "", nm); name[depth] = nm
	path = ""
	for (i = 1; i <= depth; i++)
		path = path "/" name[i]
	if (path == "")
		path = "/"
	nodes[++numNodes] = path; parent[path] = last[depth - 1]
	last[depth] = path; cur = ""; hide = 0
	if (mode == "mask") print
	next
}
/^ *[^ ']+:$/ {
	cur = $1; sub(/:$/, "", cur); prop[path, cur] = ""
	hide = (cur ~ /^(serial-number|linux,serial|bootargs|.*(mac-address|bd-address|duid|private-key|public-key|seed))$/)
	if (mode == "mask") print
	next
}
mode == "mask" { if (!hide) print; else if (!shown[path, cur]++) print "    <removed>"; next }
/^ *([0-9a-f][0-9a-f] )+$/ {
	if (cur != "") {
		line = $0; gsub(/^ +| +$/, "", line)
		prop[path, cur] = prop[path, cur] (prop[path, cur] == "" ? "" : " ") line
	}
}

END {
	if (mode == "mask")
		exit 0
	if (numNodes == 0) {
		print "board-report: no device tree nodes in the input" > "/dev/stderr"
		exit 1
	}
	for (i = 1; i <= numNodes; i++) {
		p = nodes[i]
		if ((p, "phandle") in prop)
			byHandle[cells(prop[p, "phandle"])] = p
	}
	n = split(strs(prop["/", "compatible"]), rootCompat, "|")
	board = rootCompat[1]; model = strs(prop["/", "model"])
	short = model; sub(/ Rev .*/, "", short)

	# Controllers, the Wi-Fi slot's one and the SD card's one.
	wifiCtl = ""; sdCtl = ""; arasanOnCard = ""; fmac = ""; foreign = ""
	for (i = 1; i <= numNodes; i++) {
		p = nodes[i]
		if (compat(p) ~ /fmac/) { fmac = p; if (kindOf(parent[p]) == "arasan") wifiCtl = parent[p] }
		if (compat(p) ~ /firmware-gpio/) expander = p
		if (compat(p) ~ /\|brcm,bcm(2835|2711)-gpio\|/) socGpio = p
		k = kindOf(p)
		if (k == "") continue
		ctl[++numCtl] = p
		if (k == "arasan" && pinsOf(p) ~ /^34 / && wifiCtl == "") wifiCtl = p
		if (k == "arasan" && pinsOf(p) ~ /^48 / && enabled(p)) arasanOnCard = p
		if ((k == "sdhost" || k == "emmc2") && (sdCtl == "" || (enabled(p) && !enabled(sdCtl)))) sdCtl = p
		if (k == "other") foreign = p
	}
	cardElsewhere = (sdCtl != "" && enabled(sdCtl))
	if (wifiCtl != "" && enabled(wifiCtl)) state = "ready"
	else if (arasanOnCard != "" && cardElsewhere) state = "idle"
	else if (arasanOnCard != "") state = "card"
	else state = "none"

	# The line name of GPIO 48 says whether the SD card sits on 48-53.
	n = split(strs(prop[socGpio, "gpio-line-names"]), lineName, "|")
	cardNames = (n >= 49 && lineName[49] ~ /^SD/)
	freePins = (state == "idle" && cardNames == 0)
	shared = (wifiCtl != "" && sdCtl != "" && prop[wifiCtl, "interrupts"] != "" && prop[wifiCtl, "interrupts"] == prop[sdCtl, "interrupts"])
	wlSoc = (socGpio == "" ? -1 : lineOf(socGpio, "WL_ON"))
	wlExp = (expander == "" ? -1 : lineOf(expander, "WL_ON"))

	isKnown = (index(" " known " ", " " board " ") > 0)
	print "# cywfm board report: " model
	print ""
	print "- Board name (first `compatible` of the device tree root): `" board "`"
	print "- SoC: `" rootCompat[2] "`"
	print "- Profile in `driver/cywfm_board.c`: " (isKnown ? "**yes**, this report can be compared with it" : "**no**: a board that is not listed gets the Raspberry Pi 4 profile, which may be wrong here. Do not load the module before a profile exists")
	print ""
	print "## Controllers"
	print ""
	print "| Node | Type | Status | Interrupt | Pins | Wi-Fi node below |"
	print "| --- | --- | --- | --- | --- | --- |"
	for (i = 1; i <= numCtl; i++) {
		p = ctl[i]; pins = pinsOf(p)
		print "| `" p "` | " kindOf(p) " | " (enabled(p) ? "okay" : "disabled") " | " cells(prop[p, "interrupts"]) " | " (pins == "" ? "not in the device tree" : "GPIO " pins) " | " (parent[fmac] == p ? "yes" : "no") " |"
	}
	if (numCtl == 0)
		print "| none found | | | | | |"
	print ""
	if (state == "ready")
		print "The Wi-Fi slot has its controller in this boot configuration (`" wifiCtl "`)."
	else if (state == "idle")
		print "The Arasan controller is routed to GPIO 48-53 and the SD card is on another controller (`" sdCtl "`): the Raspberry Pi 4 pattern. The module moves the controller to GPIO 34-39 itself."
	else if (state == "card")
		print "**The SD card is on the only controller that reaches the Wi-Fi chip** (`" arasanOnCard "`, GPIO 48-53). The module refuses to load like this. Remove the line `dtoverlay=mmc` from `config.txt` on the boot partition, reboot, and run this report again: the values below are then read from the configuration the module will run in."
	else if (foreign != "")
		print "No BCM283x/BCM2711 controller found; `" foreign "` is another controller type. The module drives no such controller itself: only the kernel's SDIO bus (`options MMCCAM`, bus `sdiob`) can reach the chip, see docs/pi5.md."
	else
		print "**No SD or SDIO controller found in the device tree.** The profile cannot be derived."
	print ""
	print "## Power line and pins"
	print ""
	if (wlSoc >= 0)
		print "- `WL_ON` is SoC GPIO " wlSoc " (line names of `" socGpio "`)."
	else if (wlExp >= 0)
		print "- `WL_ON` is line " wlExp " of the firmware GPIO expander (`" expander "`), not a SoC pin."
	else
		print "- `WL_ON` is **not named** in the device tree. It has to come from the board's schematic or another system's device tree source before a load."
	if (socGpio != "" && lineOf(socGpio, "WIFI_CLK") >= 0)
		print "- `WIFI_CLK` (the chip's slow clock) is SoC GPIO " lineOf(socGpio, "WIFI_CLK") "."
	print "- GPIO 48-53: " (cardNames ? "named as the SD card's lines: the module must never touch them (`freeCardPins` false)." : (freePins ? "carry no SD card names and the card is on another controller: `freeCardPins` true, as on the Raspberry Pi 4. **Check** that nothing is connected to them on this board." : "left alone (`freeCardPins` false): nothing shows that they are free."))
	print "- Interrupt: " (wifiCtl == "" || sdCtl == "" ? "not comparable, a controller is missing." : (shared ? "`" wifiCtl "` and `" sdCtl "` have the **same** interrupt (" cells(prop[sdCtl, "interrupts"]) "): `sharedIrq` true, the status filter (`hw.cywfm.irq_fix`) is needed." : "`" wifiCtl "` (" cells(prop[wifiCtl, "interrupts"]) ") and `" sdCtl "` (" cells(prop[sdCtl, "interrupts"]) ") have separate interrupts: `sharedIrq` false."))
	print ""
	print "## Firmware files"
	print ""
	numFw = 0
	for (i = 1; i <= numNodes; i++) {
		p = nodes[i]
		if (!((p, "fw_base") in prop)) continue
		base = strs(prop[p, "fw_base"]); sub(/^.*\//, "", base)
		fwLine[++numFw] = sprintf("\t{ 0x%04x, 0x%x, \"%s\", false },", cells(prop[p, "chipid"]), cells(prop[p, "revmask"]), base)
		printf "- chip `0x%04x`, revision mask `0x%x`: `%s` (device tree table `%s`)\n", cells(prop[p, "chipid"]), cells(prop[p, "revmask"]), base, p
	}
	if (numFw == 0) {
		print "- The device tree carries no firmware table. The module's chip table (`driver/cywfm_chip.c`) then names the files by the chip ID register, and the NVRAM file is named after the board: `<base>." board ".txt`."
	} else
		print "- Set the last field of an entry to `true` when that firmware set comes with a `.clm_blob` file."
	print "- Wi-Fi node: " (fmac == "" ? "none in the device tree" : "`" fmac "`")
	print ""
	print "## Proposed profile"
	print ""
	print "```c"
	if (numFw > 0) {
		print "static const struct cywfmBoardFw newBoardFw[] = {"
		for (i = 1; i <= numFw; i++) print fwLine[i]
		print "};"
		print ""
	}
	print "\t{ \"" board "\", \"" short "\","
	print "\t    " yesno(freePins) ",\t/* freeCardPins */"
	print "\t    false,\t/* pullUpStart: NOT KNOWN, see below */"
	print "\t    " yesno(shared) ",\t/* sharedIrq */"
	print "\t    " (wlSoc >= 0 ? wlSoc : -1) ",\t/* wlOnSocPin" (wlSoc < 0 && wlExp < 0 ? ": NOT KNOWN" : "") " */"
	print "\t    " yesno(state == "none" && foreign != "") ",\t/* sdiobOnly */"
	print "\t    " (numFw > 0 ? "newBoardFw, sizeof(newBoardFw) / sizeof(newBoardFw[0])" : "NULL, 0") " },"
	print "```"
	print ""
	print "## What the device tree cannot tell"
	print ""
	print "- **The chip.** Its ID register is read by the module only (`sysctl hw.cywfm.chipid_reg` after a load with `hw.cywfm.stop_after=chipid`), so only once the profile above is in the module."
	print "- **`pullUpStart`.** Whether the chip answers only when switched on while GPIO 34-39 are inputs with pull-ups is found by trying: with `false`, a load that stops at stage `powered` with `no answer to CMD5` means `true`."
	print "- **Whether it works.** A profile makes the load safe for the SD card's pins; scan and association are separate runs (docs/boards.md)."
	print ""
	print "## What to do"
	print ""
	step = 0
	if (state == "card")
		print ++step ". Remove `dtoverlay=mmc` from `config.txt`, reboot, run this report again."
	if (wlSoc < 0 && wlExp < 0)
		print ++step ". Find the `WL_ON` line of this board."
	if (isKnown)
		print ++step ". Compare the proposed profile with the entry in `driver/cywfm_board.c`."
	else {
		print ++step ". Add the proposed profile to `cywfmBoards[]` in `driver/cywfm_board.c`, before the last entry, with a case in `tests/test_board.c`."
		print ++step ". Fetch the firmware files named above and the board's NVRAM file."
		print ++step ". Load with `hw.cywfm.stop_after=chipid` on a machine whose uptime does not matter, and read `hw.cywfm.chipid_reg`."
	}
	print ++step ". Open an issue with this report (template \"Board report\"), or a pull request with the profile and this report in its description (docs/boards.md, \"Reporting a run on another board\")."
}
