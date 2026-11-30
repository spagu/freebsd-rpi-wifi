# Draft: FreeBSD bug report, TKIP MIC setters clear the start of the key

Status: **draft, not filed.** To be filed by the owner on bugs.freebsd.org. Not driver-related: the faulty lines are in net80211 itself, and every driver gets the damaged key.

What was and was not verified (2026-11-29):

- Read in `freebsd/freebsd-src`, `main` at `4227d7d43720` (2026-11-29 11:40 UTC). The last commit to `sys/net80211/ieee80211_crypto.h` is still `db4d6f76407c` (checked on both cgit.freebsd.org and the GitHub mirror), so the line numbers below are the same at `db4d6f76407c` and at `4227d7d43720`. The last commit to `sys/net80211/ieee80211_ioctl.c` is `99fda13f1c4a`.
- The faulty lines are in every diff of review D58705 (diffs 183631 and 184118 were checked), and the call order in `ieee80211_ioctl_setkey()` is the same in the last diff of D58384 (184119).
- `stable/15` has none of it: its `ieee80211_crypto.h` has no `_set_key_txmic_data()`; its last change to the file is `5307e19a7c86` (the get accessors). 15.x releases are not affected.
- **Reading only.** Nothing was compiled or run against `main`, and no TKIP network was used. The effect below follows from the code, it was not seen.
- The analysis was done with the help of an LLM and checked line by line against the source. FreeBSD has no written policy on generated contributions yet (the Q3 2026 status report says a working group is drafting one); the report says so anyway, and the patch is two changed lines.

## Duplicate search, 2026-11-29

- Bugzilla REST `quicksearch` with the `ALL` prefix (open and closed): `txmic`, `rxmic`, `wk_key`, `set_key_txmic`, `ieee80211_crypto.h`, `net80211 TKIP`, `tkip key`, `WPAKEY`, `D58705`, `D58384`, `db4d6f76407c`, `99fda13f1c4a`, `net80211 key`, `tkip`, `wpa_supplicant`, `wlan TKIP`; plus every PR in component `wireless` created since 2026-08-01 (21). No report describes this. The nearest, both different: [301069](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=301069) (LinuxKPI never deletes the old key on rekey) and [298038](https://bugs.freebsd.org/bugzilla/show_bug.cgi?id=298038) (iwlwifi on 15.1, A-MPDU RX, a duplicate of 296953).
- Phabricator [D58705](https://reviews.freebsd.org/D58705) and [D58384](https://reviews.freebsd.org/D58384), public pages and timelines: the inline comments on D58384 (bz, diff 182416) are about unsigned lengths, partial copies and the `ik_keylen` bound; none is about these `memset()` calls. Both landed "Needs Review". The author's last comment on D58384 says CCMP, TKIP and WEP were tested.
- Mailing list archives, subjects of every message: `freebsd-wireless` and `freebsd-current` August to November 2026; `dev-commits-src-main` August to November 2026 for replies to the commit mails of `db4d6f76407c` (045088) and `99fda13f1c4a` (045089). No reply to either commit mail. The only related thread is the author's [call for testing](https://lists.freebsd.org/archives/freebsd-wireless/2026-August/004404.html) of 2026-08-22 ("I've tested it on CCMP, TKIP, WEP"), with no reply in the archive.
- GitHub `freebsd/freebsd-src`: code search finds `ieee80211_crypto_set_key_txmic_data` and `_rxmic_data` only in `ieee80211_crypto.h` and `ieee80211_ioctl.c`; issue and pull request search for `txmic` finds nothing.

Not searched: Phabricator reviews other than the two above (the search needs a login), IRC, and private mail.

## Fields

```
Product:   Base System
Component: wireless
Version:   16.0-CURRENT
Hardware:  Any
Keywords:  regression
Summary:   net80211: ieee80211_crypto_set_key_{tx,rx}mic_data() zero the
           first 8 bytes of the TKIP key instead of the MIC
See also:  https://reviews.freebsd.org/D58705
           https://reviews.freebsd.org/D58384
```

## Description (paste)

```
Since db4d6f76407c ("net80211: add key get/set methods", D58705) the
TX and RX MIC setters in sys/net80211/ieee80211_crypto.h clear the
start of wk_key instead of the MIC they are about to set.  Since
99fda13f1c4a (D58384) ieee80211_ioctl_setkey() calls them for every
TKIP key, after the key itself, so a TKIP key installed through
IEEE80211_IOC_WPAKEY ends up with its first 8 bytes zero.  Found by
reading the source; not reproduced (details at the end).

Code (main at 4227d7d43720; ieee80211_crypto.h is unchanged since
db4d6f76407c):

sys/net80211/ieee80211_crypto.h:
  108	uint8_t		wk_key[IEEE80211_KEYBUF_SIZE+IEEE80211_MICBUF_SIZE];
  109 #define	wk_txmic	wk_key+IEEE80211_KEYBUF_SIZE+0
  110 #define	wk_rxmic	wk_key+IEEE80211_KEYBUF_SIZE+8

  355 ieee80211_crypto_set_key_txmic_data(struct ieee80211_key *k,
  356     uint8_t *data, uint32_t len)
  357 {
  358	if (len > IEEE80211_TX_MICBUF_128_SIZE)
  359		return (false);
  360	memset(k->wk_key, '\0', IEEE80211_TX_MICBUF_128_SIZE);
  361	memcpy(k->wk_txmic, data, len);

  380 ieee80211_crypto_set_key_rxmic_data(struct ieee80211_key *k,
  381     const uint8_t *data, uint32_t len)
  382 {
  383	if (len > IEEE80211_RX_MICBUF_128_SIZE)
  384		return (false);
  385	memset(k->wk_key, '\0', IEEE80211_RX_MICBUF_128_SIZE);
  386	memcpy(k->wk_rxmic, data, len);

Lines 360 and 385 clear wk_key[0..7]; the memcpy() writes
wk_key[16..23] and wk_key[24..31].

sys/net80211/ieee80211_ioctl.c, ieee80211_ioctl_setkey(), TKIP case:
  1305			key_len -= IEEE80211_IOCTL_MICBUF_SIZE;
  1308			ieee80211_crypto_set_key_data(wk, ik.ik_keydata,
  1309			    key_len);
  1312			ieee80211_crypto_set_key_txmic_data(wk,
  1313			    ik.ik_keydata + key_len,
  1314			    IEEE80211_IOCTL_TX_MICBUF_SIZE);
  1315			ieee80211_crypto_set_key_rxmic_data(wk,
  1316			    ik.ik_keydata + key_len +
  1317			      IEEE80211_IOCTL_TX_MICBUF_SIZE,
  1318			    IEEE80211_IOCTL_RX_MICBUF_SIZE);

Line 1308 writes the 16-byte temporal key to wk_key[0..15]; 1312 and
1315 then zero wk_key[0..7] again.  After line 1318 wk_key holds
zeros in bytes 0-7, the right key in bytes 8-15 and the right TX and
RX MIC keys.  ieee80211_crypto_setkey() at line 1332 then hands that
key to the cipher and to the driver.

Effect (from the code):
  - TKIP only, pairwise and group keys alike, set through
    IEEE80211_IOC_WPAKEY.  wpa_supplicant and hostapd use that path
    (contrib/wpa/src/drivers/driver_bsd.c:435-452, ik_keylen = 32
    for TKIP).
  - Software TKIP mixes wk_key into the per-packet key
    (ieee80211_crypto_tkip.c:1011-1015 and 1045-1049), so frames are
    encrypted and decrypted with a different key than the peer's;
    drivers that program TKIP into hardware get the same wrong key
    through iv_key_set.  TKIP traffic would fail; with a TKIP group
    cipher, broadcast and multicast traffic would.
  - CCMP, GCMP and WEP are not affected: they go through
    ieee80211_crypto_set_key_data() only (ioctl.c:1325, 2934).
  - No other caller: the two setters are used only in
    ieee80211_ioctl_setkey().  stable/15 does not have them.

Suggested fix (against db4d6f76407c, applies to main 4227d7d43720):

--- a/sys/net80211/ieee80211_crypto.h
+++ b/sys/net80211/ieee80211_crypto.h
@@ -357,7 +357,7 @@
 {
 	if (len > IEEE80211_TX_MICBUF_128_SIZE)
 		return (false);
-	memset(k->wk_key, '\0', IEEE80211_TX_MICBUF_128_SIZE);
+	memset(k->wk_txmic, '\0', IEEE80211_TX_MICBUF_128_SIZE);
 	memcpy(k->wk_txmic, data, len);
 	return (true);
 }
@@ -382,7 +382,7 @@
 {
 	if (len > IEEE80211_RX_MICBUF_128_SIZE)
 		return (false);
-	memset(k->wk_key, '\0', IEEE80211_RX_MICBUF_128_SIZE);
+	memset(k->wk_rxmic, '\0', IEEE80211_RX_MICBUF_128_SIZE);
 	memcpy(k->wk_rxmic, data, len);
 	return (true);
 }

How it was found: reading net80211 on main while checking a
third-party SDIO Wi-Fi driver (a loadable module, built for 15.x)
against the key API changes in 99fda13f1c4a.  The reading was done
with the help of an LLM and checked line by line against the source.

Not tested: the patch was not compiled, and neither the bug nor the
fix was run; no TKIP network was used.  D58384 says TKIP was tested;
how that test passed with these lines is not known to me, so a TKIP
association on a current main kernel (e.g. ifconfig wlan0 with a
WPA1/TKIP-only AP, or IEEE80211_IOC_WPAKEY get after set) would be
the check.
```

## Notes for the owner

- Attach the diff as a file as well (`git diff` form, the hunk above), so it can be applied without copying from the text.
- Seen on the way, **not** part of this report: in the `default:` branch of `ieee80211_ioctl_setkey()` (`ieee80211_ioctl.c:1325`) the `false` that `ieee80211_crypto_set_key_data()` returns for an `ik_keylen` above 16 is not checked, and `ieee80211_crypto_setkey()` runs anyway. bz's inline comment on D58384 (line 1323 of diff 182416) asks for an `ik_keylen` bound there. What key a driver then gets was not traced; a separate report only after that is read.
- Background and what the bug means for this module: [net80211-design.md](net80211-design.md), section 10.
