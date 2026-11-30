# SPDX-License-Identifier: BSD-2-Clause
# Boot 1: recon only, no module.
run sysctl -n kern.ident
run sh -c 'sysctl -n kern.conftxt | grep -i -e mmccam -e camdebug'
run mount
run swapinfo
run sh /root/t29b/repo/tools/pi5-recon.sh
run devinfo -v
run camcontrol devlist -v
run sysctl dev.sdiob
run dmesg -a
