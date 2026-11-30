# Standalone reproducer for the shared SDHCI interrupt (BSD make, on
# FreeBSD with kernel sources in /usr/src or SYSDIR pointing at them).

KMOD=	sdhcirepro
SRCS=	sdhcirepro.c
SRCS+=	bus_if.h device_if.h mmcbr_if.h ofw_bus_if.h sdhci_if.h
SRCS+=	opt_mmccam.h

.include <bsd.kmod.mk>
