PORTNAME=	freebsd-rpi-wifi-kmod
DISTVERSION=	0.22.20
CATEGORIES=	net

MAINTAINER=	spagu@users.noreply.github.com
COMMENT=	Wi-Fi driver (cywfm) for the Cypress/Broadcom chips of Raspberry Pi boards
WWW=		https://github.com/spagu/freebsd-rpi-wifi

LICENSE=	BSD2CLAUSE CYPRESS SYNAPTICS
LICENSE_COMB=	multi
LICENSE_NAME_CYPRESS=	Cypress firmware licence
LICENSE_NAME_SYNAPTICS=	Synaptics firmware licence
LICENSE_FILE_BSD2CLAUSE=	${WRKSRC}/LICENSE
LICENSE_FILE_CYPRESS=	${WRKSRC}/firmware/LICENCE.cypress
LICENSE_FILE_SYNAPTICS=	${WRKSRC}/firmware/LICENCE.synaptics
LICENSE_PERMS_CYPRESS=	dist-mirror no-dist-sell pkg-mirror no-pkg-sell auto-accept
LICENSE_PERMS_SYNAPTICS=	dist-mirror no-dist-sell pkg-mirror no-pkg-sell auto-accept

ONLY_FOR_ARCHS=	aarch64
ONLY_FOR_ARCHS_REASON=	the chips sit on Raspberry Pi boards (arm64)

USES=		kmod

USE_GITHUB=	yes
GH_ACCOUNT=	spagu
GH_PROJECT=	freebsd-rpi-wifi
GH_TAGNAME=	v0.22.20

ALL_TARGET=	module

# The firmware files are in the source archive (firmware/, checked against
# tools/firmware.list by the project), so they are no extra distfiles.
# Each entry: source file:chip:board:suffix, installed as
# brcmfmac<chip>-sdio.<board>.<suffix> (the names the module asks for).
FWDIR=		/boot/firmware
FW_FILES=	cypress/cyfmac43455-sdio-standard.bin:43455:raspberrypi,4-model-b:bin \
		cypress/cyfmac43455-sdio.clm_blob:43455:raspberrypi,4-model-b:clm_blob \
		brcm/brcmfmac43455-sdio.txt:43455:raspberrypi,4-model-b:txt \
		cypress/cyfmac43455-sdio-standard.bin:43455:raspberrypi,5-model-b:bin \
		cypress/cyfmac43455-sdio.clm_blob:43455:raspberrypi,5-model-b:clm_blob \
		brcm/brcmfmac43455-sdio.txt:43455:raspberrypi,5-model-b:txt \
		brcm/brcmfmac43456-sdio.bin:43456:raspberrypi,400:bin \
		brcm/brcmfmac43456-sdio.clm_blob:43456:raspberrypi,400:clm_blob \
		brcm/brcmfmac43456-sdio.txt:43456:raspberrypi,400:txt \
		brcm/brcmfmac43436s-sdio.bin:43436s:raspberrypi,model-zero-2-w:bin \
		brcm/brcmfmac43436s-sdio.txt:43436s:raspberrypi,model-zero-2-w:txt \
		brcm/brcmfmac43436s-sdio.bin:43430:raspberrypi,3-model-b:bin \
		cypress/cyfmac43430-sdio.clm_blob:43430:raspberrypi,3-model-b:clm_blob \
		brcm/brcmfmac43430-sdio.txt:43430:raspberrypi,3-model-b:txt

do-install:
	${INSTALL_KLD} ${WRKSRC}/driver/cywfm.ko ${STAGEDIR}${KMODDIR}/
	${MKDIR} ${STAGEDIR}${FWDIR}
	@for entry in ${FW_FILES}; do \
		oldIfs=$$IFS; IFS=:; set -- $$entry; IFS=$$oldIfs; \
		${INSTALL_DATA} ${WRKSRC}/firmware/$$1 \
		    ${STAGEDIR}${FWDIR}/brcmfmac$$2-sdio.$$3.$$4 || exit 1; \
	done

.include <bsd.port.mk>
