# Aggregated frames (glom)

The firmware can pack several frames for the host into one transfer on SDIO function 2: a short descriptor frame that lists the lengths, then one superframe that carries them back to back. Linux and the firmware variables call this glomming. By default the module switches it off (`bus:txglom` = 0) and drops anything on the glom channel ([driver-plan.md](driver-plan.md), design choices). This document gives the wire format, the receive design behind the loader tunable `hw.cywfm.glom_rx`, and the reconnaissance for transmit aggregation (section 4), of which only block-mode CMD53 on function 2 is written, behind `hw.cywfm.f2_block` (section 4.7). The receive code and block mode have run on the Pi 4, the Zero 2 W and the Pi 5; both stay off by default (section 6).

## Sources and marks

| Mark | Meaning |
| --- | --- |
| **[L]** | from the Linux driver `drivers/net/wireless/broadcom/brcm80211/brcmfmac` (`master`): `sdio.c` (`brcmf_sdio_hdparse()`, `brcmf_sdio_rxglom()`, `brcmf_sdio_readframes()`, `brcmf_sdio_hdpack()`, `brcmf_sdio_txpkt_prep()`, `brcmf_sdio_txpkt_prep_sg()`, `brcmf_sdio_bus_preinit()`, `brcmf_sdio_txpkt()`, `brcmf_sdio_sendfromq()`, `brcmf_sdio_txfail()`), `bcmsdh.c` (`brcmf_sdiod_send_pkt()`, `brcmf_sdiod_sglist_rw()`), `common.c`; commits in 4.2 |
| **[O]** | from the OpenBSD driver `sys/dev/sdmmc/if_bwfm_sdio.c` and `if_bwfm_sdio.h` (`master` of the source mirror): `bwfm_sdio_rx_frames()`, `bwfm_sdio_rx_glom()`, `bwfm_sdio_tx_dataframe()` |
| **[F]** | FreeBSD 15.1-RELEASE source, `sys/` (file and line given) |
| **[R]** | measured on a board |
| **[C]** | computed from stated assumptions, not measured (section 4.4) |
| **[U]** | unverified: to be checked on the chip, with the probe given |

Facts only, no code taken over: `driver/cywfm_glom.c` is written from the description below. Field layout of a single frame (hardware header of 4 bytes, software header of 8) is in `driver/cywfm_sdpcm.h`; all fields are little endian.

## 1. Who aggregates, and the switches

- The names are the chip's view. `bus:txglom` governs what the chip sends to the host (the host's receive); `bus:rxglom` governs what the chip accepts from the host (the host's transmit) **[L]** (comment in `brcmf_sdio_bus_preinit()`).
- Linux sets `bus:txglom` = 0 only on SDIO cores below revision 12; on newer cores it leaves the variable at the firmware's default and sets `bus:txglomalign` to the larger of its scatter-gather alignment and 4 (8 on 64-bit hosts) **[L]**. OpenBSD sets neither and takes whatever comes **[O]**. So on a new core the firmware's default is presumably on. `hw.cywfm.fw_get` reads `bus:txglom` as 0 on the Pi 4 (7.45.286) and the Zero 2 W (7.45.96.s1), but the module has set it to 0 at load, so the firmware's own default is not known **[R]**.
- The SDIO device core is revision 21 on the Zero 2 W and on the CYW43455, above 12 ([hardware.md](hardware.md)) **[R]**.
- `cywfm` with `hw.cywfm.glom_rx` = 1 sets `bus:txglom` = 1 as its first setting, instead of 0. It does not set `bus:txglomalign` (the parser reads byte by byte and takes any alignment). The firmware's value is 0x20 (32) on both boards **[R]**; Linux writes 8 on a 64-bit host. `bus:txglom` = 1 is accepted on the Pi 4, the Zero 2 W and the Pi 5 (the load log line `set bus:txglom = 1`) **[R]**.

## 2. Wire format of an aggregate

**Descriptor.** A frame on the glom channel (3) with bit 7 of software header byte 1 set **[L] [O]**. Its sequence number, credit window and flow control mask count like those of any frame: Linux parses it as a normal frame **[L]**. After the two headers (byte 12, whatever the data offset says **[L] [O]**) to the end of the frame lies a table of 16-bit lengths, one per subframe **[L] [O]**.

- The table length must be even and not zero; Linux ignores a descriptor otherwise, OpenBSD skips an odd one **[L] [O]**.
- Every entry is at least one header pair (12 bytes); the first at least two (24), because it holds the superframe's own headers as well **[L]**.
- An entry need not be a multiple of the alignment: Linux only logs that **[L]**.
- Linux sizes its receive chain for 32 subframes (`BRCMF_DEFAULT_RXGLOM_SIZE`) and its receive buffer at 32 KB, "large enough to hold biggest possible glom" (`MAX_DATA_BUF`) **[L]**. The module takes the same limits: at most 32 entries, sum at most 32768 bytes. The largest aggregate seen on a board has 10 subframes **[R]**; the limit of 32 was not seen.
- The descriptor's next-length hint names the superframe's length in 16-byte units **[L]**; the module does not use next-length hints at all.

**Superframe.** The next frame, on the glom channel without the descriptor flag **[L]**. Linux reads it in one transfer of the table's sum rounded up to whole blocks, and requires that the superframe's own length, rounded up to whole blocks, gives the same number **[L]**. Its headers carry the credit window, the flow control mask and the next-length hint for the frame after the aggregate **[L]** (OpenBSD takes only the hint from them **[O]**). Its data offset says where the first subframe starts **[L]**; OpenBSD skips just the 12 header bytes **[O]**.

**Layout inside.** Subframe *i* starts where the table entries before it end, so the first entry covers the superframe's headers (and padding to its data offset) plus subframe 0. Each subframe is a whole ordinary frame: hardware header with length and complement, software header, data offset, payload **[L] [O]**. The subframe's own length is at most its table entry; the rest of the entry is padding **[L]**. A subframe whose payload is empty is dropped quietly **[L]**.

**Channels.** A subframe is on the data (2) or the event (1) channel; control or glom inside an aggregate is refused by both drivers **[L] [O]**.

**Sequence numbers.** Linux expects the superframe and the first subframe to carry the number after the descriptor's, and then one number per subframe, so an aggregate of *n* subframes takes *n* + 1 numbers with the descriptor **[L]** (`rd->seq_num += cnt - 1` in `brcmf_sdio_readframes()`; in `brcmf_sdio_rxglom()` the superframe is checked against `rxseq` and each subframe against `rxseq++`). A mismatch only counts `rx_badseq` there, and a single frame resynchronises the expected number to the one received **[L]** (`brcmf_sdio_hdparse()`); it has no notion of a frame that comes early. OpenBSD reads no receive sequence number at all, single or aggregated **[O]** (`bwfm_sdio_rx_frames()`, `bwfm_sdio_rx_glom()`).

What the firmware does with control frames **[R]** (flood towards the board with `glom_rx` 1, order logs of the Zero 2 W and the Pi 4):

- The numbering above holds: every logged aggregate reads superframe seq = first subframe seq = descriptor seq + 1, and the subframes count on by one (`descriptor seq 144 ..., superframe seq 145, ..., 4 subframes, seq 145 to 148`).
- A control frame (32 or 37 bytes) can pass an aggregate that the firmware is still filling. Two variants were seen. In the first (the Zero 2 W) it carries the number of the aggregate's last subframe before it, and the number after that one never comes. Every logged case of this variant reads the same way, for example (frame numbers of one poll in brackets):

  ```
  rx seq 197 early, expected 191: control [7]          held: 191 to 196 follow in order
  rx seq 197 seen before, expected 198: data [8]       last subframe of the aggregate
  rx seq 199 early, expected 198: glom [9]             descriptor of the next aggregate
  rx seq 200 after lost frames, expected 198, 1 lost   its first subframe
  ```

  and inside one aggregate: control 90 while 85 is due, then subframes up to 90, 92, 93 in the same aggregate. So 198 (91) is the control frame's slot: every frame came once.
- A control frame that passes queued single frames carries its own number: `rx seq 175 early, expected 174: control` with nothing after it.
- Two control frames can pass one aggregate after its last subframe (subframe 190, control 190, control 191, 192 never comes).
- In the second variant (the Pi 4, `glom_rx` 1, TCP to the board on channel 11) a control frame that passes an aggregate that is still being filled carries its own number, and the aggregate's subframes take the numbers between. In one traced event control frames 231, 233, 235, 237 and 239 arrived before the aggregate numbered 228 (descriptor 228). That is five early numbers at once, one more than the first tracker held (measured).
- The rule that fits the first variant **[C]**: while an aggregate is open, a control frame carries the number of the frame numbered just before it and takes the next number for itself; that number never appears on the wire. The frame before it is the aggregate's last subframe or, for a second control frame right after the first, that control frame. In the second variant the control frame keeps its own number. Without an aggregate a control frame carries its own number and nothing is skipped. The firmware's own code is not known; the tracker handles both variants.

The tracker (`cywfmSdpcmSeqNote()`, `driver/cywfm_sdpcmseq.c`) takes this. It holds the early number with its channel and steps over it when its turn comes. It holds up to 16 early numbers: the first frame ahead of its turn on any channel, and while one is held, up to 15 more control frames. A control frame ahead of a full table is counted in `rx_seq_overflow` instead of as lost numbers, and the expected position follows it; numbers between that arrive afterwards are still counted in `rx_seq_back`, so `rx_seq_back` right after an overflow is explained by `rx_seq_overflow`. The tracker only counts: frames are passed on in arrival order whatever the verdict (read in source, `cywfmRxDispatch()`). Host-tested at 100% of lines and branches in `driver/cywfm_sdpcmseq.c` and `driver/cywfm_seqring.c`. Any other frame ahead while a number is held gives up the numbers still missing before it; the held numbers among them are not counted lost. The frame right after a note that stepped over held numbers shares the number of the first control frame among them, if that frame is not on the control channel (counted in `rx_seq_shared`, at most `rx_seq_early`, once per run of control frames stepped over together). The same number on the same channel, or that number at any later point, is a repeat (`rx_seq_back`); a number that never comes is lost (`rx_seq_lost`), with `glom_rx` 0 and 1 alike. A number held on another channel is not shared with, and a data frame with the second control frame's number is a repeat. Each descriptor and subframe is checked with its own number; the superframe's is not checked again (it equals the first subframe's).

The order log (`driver/cywfm_rxseq.c`) has two budgets: early and shared lines keep 32 per load in the short form; lost and seen-before lines have 32 of their own, which the benign ones cannot use up, in a long form (section 5, G2). `hw.cywfm.debug` 1 lifts both caps.

Host cases (`tests/sdpcmseq_cases.h`, `tests/test_sdpcmseq2.c`), counted by the tracker:

| Sequence | Basis | lost / back / shared |
| --- | --- | --- |
| two control frames pass one aggregate | follows from the rule **[C]** | 0 / 0 / 2 |
| a control frame, a second passes the aggregate after the single frames | follows **[C]** | 0 / 0 / 1 |
| two control frames, aggregate across 255 | follows **[C]** | 0 / 0 / 2 |
| the early number belongs to the aggregate after next | follows **[C]** | 0 / 0 / 1 |
| the held number is 255, the one never sent 0 | follows; seen on a board **[R]** | 0 / 0 / 1 |
| two numbers lost, then a control frame passes | real loss | 2 / 0 / 0 |
| a frame twice while two control frames are held | real repeat | 0 / 1 / 0 |
| a control frame held, an event frame passes one queued frame | **[U]** candidate: not known whether event frames pass | 1 / 1 / 0 |
| an event frame held first, then a control frame | **[U]** candidate | 0 / 0 / 0 |
| the control frame comes after the aggregate whose last subframe has its number | **[U]** candidate: the rule says a control frame passes, not that it can come late | 1 / 1 / 0 |
| the same, the aggregate going on past the hole | **[U]** candidate | 1 / 1 / 0 |
| the control frame has the descriptor's number, the first subframe the one after it | **[U]** candidate | 0 / 1 / 1 |
| two control frames pass an aggregate after its last subframe (control 190, control 191, subframes 188 to 190, 192 never comes), either order | follows from the rule; seen on a board **[R]** | 0 / 0 / 1 |
| the same across 255 | follows **[C]** | 0 / 0 / 1 |
| one control frame one past the last subframe (191 after 188 to 190) | **[U]** candidate, ruled out by the board log (gives the lost line without the seen-before line) | 1 / 0 / 0 |
| control frames 189 and 191 | **[U]** candidate: 190 would be control 189's own number, which never comes | 1 / 1 / 1 |
| an event frame 190, then control 191 | **[U]** candidate: two frames with number 190 | 1 / 1 / 0 |
| two control frames, then a data frame with the second one's number | real loss (190) and repeat (191) | 1 / 1 / 0 |
| two control frames, the shared number twice | real repeat | 0 / 1 / 1 |

The rows marked **[U]** are candidates: the rules as established do not say whether such an order occurs, so the tracker is not changed for them. A late control frame would read `rx seq K seen before, ...: control, ...` with `after K <channel> and K-1 <channel>`, next to a line `rx seq K+3 after lost frames, ..., 1 lost` with `held K+2 <channel>`; an event frame that passes would read `rx seq N after lost frames, ..., 1 lost: event, ..., held M control` and then `rx seq N-1 seen before`. A captured lost or seen-before line decides which.

**Credits and flow control.** Linux does not read the window, mask or next-length of a subframe (it returns before those fields) **[L]**; the descriptor's and the superframe's count **[L]**. **[U]** probe: the subframes' own window bytes, with `hw.cywfm.debug` 1 the per-frame log shows them; whether they are zero is of no consequence to the module.

## 3. Receive in the poll thread

Off by default. With `hw.cywfm.glom_rx` = 0 (`CTLFLAG_RDTUN`, read at load) nothing changes: `bus:txglom` = 0, a descriptor and a superframe pass the ordinary receive path, are counted in `rx_glom` and dropped (a superframe above 2048 bytes is refused by length and ended with `RF_TERM`, as before).

With 1:

1. `cywfmPollStart()` allocates a 32 KB superframe buffer before the poll thread exists; `cywfmPollStop()` frees it after the thread is gone. Only the poll thread uses it, so it has no lock.
2. The descriptor arrives through `cywfmRxFrame()` like any frame and goes through `cywfmRxDispatch()`: credit window, flow control, sequence number, `rx_glom`. Then `cywfmGlomRx()` (`driver/cywfm_glomrx.c`) takes over.
3. Table: `cywfmGlomDescParse()`. A bad table is counted and the aggregate given up; the superframe then comes through the ordinary path and is dropped as with the tunable off.
4. Superframe headers (12 bytes) into the superframe buffer: `cywfmGlomSuper()` checks length and complement, the glom channel without the flag, the length against the table in blocks of 512, and that the data offset leaves the first subframe's headers inside the first entry. No frame (all zero) gives up the aggregate; other failures end the frame with `RF_TERM` and count.
5. Rest of the superframe: the longer of its length and the table's sum, in whole words (`cywfmGlomReadLen()`), in byte-mode transfers of one block as every frame (`cywfmF2Rw()`). **[U]** reading past the superframe's own length when the table's sum is longer: Linux reads to the block boundary routinely **[L]**, this module never has; probe: `rx_errors` and a header refused on the frame after an aggregate. In every logged aggregate the read length equals the table and the superframe length, and `rx_errors` and `rx_glom_errors` stay 0 **[R]**.
6. `cywfmGlomSplit()` checks every subframe before any is passed on: the room of its table entry inside what was read, header length and complement, its length inside the room, data offset inside the frame, channel data or event. One failure drops the whole aggregate (as Linux **[L]**; OpenBSD drops only the bad subframe **[O]**): a subframe that disagrees with the table puts the others in doubt.
7. Each subframe goes to `cywfmRxDispatch()` with its own sequence number and channel but the superframe's window and flow control mask. The data and event paths, `rx_data`, `rx_event` and the order counters see it as a single frame. Linux reads no window or mask from a subframe either: `brcmf_sdio_hdparse()` returns for a subframe after the sequence check **[L]**.

The bound of 16 frames per poll counts an aggregate once. An aggregate of 32 subframes of 1.5 KB is about 96 byte-mode transfers of 512 bytes; the cost per poll rises accordingly (`poll_us`).

**Every length is hostile.** The table, the superframe's length and data offset and each subframe's length and data offset come from the chip. Each is checked against the limits and against the bytes read before a byte is read through it; the room of a subframe is checked again in `cywfmGlomSplit()` although the earlier steps guarantee it. Host tests (`tests/test_glom.c`, 100% of lines and branches of `driver/cywfm_glom.c`): valid aggregates of 3 and 32 subframes, odd entries in an odd buffer address, sequence numbers that wrap, empty, odd and over-long tables, 33 entries, entries below the header size, a sum above the buffer, superframes missing, truncated, with a wrong complement, too long, on the wrong channel, as a second descriptor, with a length the table does not match and with a data offset too large, subframes truncated, with a zero or wrong header, longer than their entry, on the control or glom channel, with a data offset outside them.

**Counters** (`hw.cywfm`): `glom_rx` (tunable, 0), `rx_glom_aggregates` (superframes taken), `rx_glom_subframes` (subframes taken), `rx_glom_errors` (aggregates refused and dropped), `rx_glom_last_error` (text of the last reason). The first 8 aggregates of a load are logged, taken or refused, and all of them with `hw.cywfm.debug` 1.

## 4. Transmit aggregation (reconnaissance; only block mode on function 2 is written)

The FreeBSD 15.1 source was read with `grep` and `sed` only (**[F]**). The board facts are read-only `hw.cywfm.fw_get` answers (Pi 4, Zero 2 W). Numbers marked **[C]** are computed from the assumptions in 4.4, not measured. Names are the chip's view: `bus:rxglom` is what the chip accepts from the host.

### Decision

Transmit aggregation is not written as a throughput feature. For full-size frames the model gives 0 to 7% less bus time at 4 to 32 frames per chain and more time at 1 or 2 frames (4.4). The firmware of the Zero 2 W grants about 6 credits at a time, which caps a chain at about 6 frames there **[R]**. The data does not say what the kernel's cost per request is, which a chain cuts from 3 requests per frame to 1 per chain. Steps 0 and 1 below measure it with little code; both showed a gain, which is why block mode (step 1, section 4.7) exists. If chains are written, they go on `mmcbr` first (all three boards run it) behind `hw.cywfm.glom_tx` (loader tunable, 0, as `glom_rx`) and `hw.cywfm.glom_tx_max` (loader tunable, frames per chain, 8, range 2 to 32). `sdiob` comes last: it has not run past stage `chipid` ([boards.md](boards.md)).

### 4.1 What the module does

| Item | Single frames **[R]** | Where |
| --- | --- | --- |
| Frame | hardware header 4, software header 8, BCDC header 4, then the Ethernet frame; no extension header | `cywfmDataTxFrame()` `driver/cywfm_data.c:49-68`, `cywfmSdpcmBuild()` `driver/cywfm_sdpcm.c:113-133` |
| One frame per transfer | built in `txBuf` (2048 bytes), padded to whole words and, above 512 bytes, to whole blocks of 512; own sequence number | `driver/cywfm_datapath.c:213-235`, `cywfmSdpcmXferLen()` `driver/cywfm_sdpcm.c:142-152`, `driver/cywfm_var.h:303` |
| Bus call | `cywfmF2Rw()` cuts the transfer into pieces of at most 512 bytes; `cywfmRwExtended()` refuses 0 and more than 512 bytes | `driver/cywfm_frame.c:68-81`, `driver/cywfm_bus.c:61-69` |
| `mmcbr` | per piece one byte-mode CMD53 (`cywfmCmd53Arg()` with block mode false), `data->len` at most 512, one request and one `msleep` for the answer | `driver/cywfm_io.c:78-108`, `driver/cywfm_host.c:81-130` |
| `sdiob` | `cywfmSdiobPiece()` returns 512 when the block size is known; the kernel makes a block-mode CMD53 of count 1 from a piece of 512 bytes, without `MMC_DATA_MULTI`; a shorter piece goes in byte mode; data pass through the 512-byte `reqBuf` | `driver/cywfm_sdiob.c:121-132,139-174`, `dev/sdio/sdiob.c:326-327,384-403` **[F]** |
| Credits | gate `cywfmDataGate()`: sequence number within the window, flow control mask clear; the window comes from every received frame header | `driver/cywfm_datapath.c:205`, `driver/cywfm_frame.c:115`, `driver/cywfm_sdpcm.c:159` |
| Per pass | the poll thread drains at most 16 received frames, sends the control frame, then `cywfmTxData()` sends at most 16 packets while the gate is open (`CYWFM_TX_BOUND`); packets behind a closed gate sleep `poll_tx_ms` (1) instead of `poll_ms` (10) | `driver/cywfm_poll.c:168-172`, `driver/cywfm_datapath.c:68,178-190,204`, `driver/cywfm_frame.c:53` |
| Control frame | the same padding and `cywfmF2Rw()` | `cywfmTxControl()` `driver/cywfm_frame.c:233-268` |

Cost of one frame, the same on both routes: an Ethernet frame of 1514 bytes (the largest) becomes 1530 bytes, 1536 on the bus, 6 bytes of padding, 3 CMD53. A frame of 1500 bytes becomes 1516, 1536 on the bus, 20 bytes of padding, 3 CMD53. A ping of 98 bytes becomes 114, 116 on the bus, 2 bytes of padding, 1 CMD53 in byte mode. Frames per pass: at most 16.

### 4.2 Wire format, checked against Linux

Read from `torvalds/linux` `master`, repository head `4f069ab1ec24`; last commits of the files: `sdio.c` `37f9b5f2465d`, `bcmsdh.c` `edc84a9396ac`, `common.c` `323bbfcf1ef8` **[L]**.

- **Switch.** `brcmf_sdio_bus_preinit()` writes `bus:rxglom` = 1 after its first variable and only when the host has scatter-gather: controller `max_segs` above 1 and the table allocated (`sdio.c:3574-3586`, `bcmsdh.c:765,786`). The core revision does not matter for it; it only picks the first write, `bus:txglom` = 0 below revision 12 and `bus:txglomalign` from 12 (`sdio.c:3556-3571`), and a failed write of that one ends preinit. A refused `bus:rxglom` is ignored ("allowed to fail"): the host keeps its 12-byte header and sends single frames.
- **Header.** With `bus:rxglom` accepted every frame, aggregated or not, has a header of 4 + 8 + 8 bytes: hardware header, extension, software header; the data offset starts at 20 (`sdio.c:1488-1513`). Extension bytes 0 to 2 hold the frame length less 4, byte 3 bit 0 the last-frame flag, bytes 6 and 7 the tail padding, bytes 4 and 5 are zero. "Frame length" is the length before its tail padding.
- **Lengths.** The hardware header of the first frame is overwritten with the total of the chain including all padding; it is a 16-bit sum (`sdio.c:2251-2252`). The other frames keep their own length. A single data frame has the extension, the last flag, no padding, hardware length equal to its length (`sdio.c:2222`). A control frame has the extension, the last flag, its pad in the tail field and the padded length in the hardware header (`sdio.c:2398-2445`).
- **Tail padding.** Each frame is padded to the host's scatter-gather alignment `sgentry_align`, which is the larger of `ALIGNMENT` (8 where DMA addresses are 64 bit, else 4) and a platform value (`sdio.c:545-550,4018-4024`). It is not the chip's `bus:txglomalign`: Linux writes that for the frames the chip sends (`sdio.c:3553-3567`). The last frame is padded further so that the chain is a whole number of blocks of function 2 (`sdio.c:2121-2146`). Whether the chip needs more alignment than Linux gives is **[U]**.
- **Count and sequence.** One sequence number per frame; `tx_seq` advances only after a successful send (`sdio.c:2233,2324`). Frames per chain: the smallest of `tx_max - tx_seq`, `txglomsz` and the queue (`sdio.c:2347-2358`). `txglomsz` is 32 by default, a module parameter fixed at load (`common.c:34-38`, `bcmsdh.c:789`). It is not sent to the firmware in the three files read, which fits the Pi 4's errno 45 for `bus:txglomsz` **[R]**.
- **Bus call.** One block-mode CMD53 to function 2, fixed address, count = chain / block size; more requests only when the chain exceeds `max_request_size`, the smaller of the host's limit and 511 blocks (`bcmsdh.c:377-520,761-763`). A chain of one frame is a plain write (`bcmsdh.c:653-658`). Function 2's block size is 512 for these chips; 256 only for 4354, 4356, 4359, 4373 and 43752 (`bcmsdh.c:45-48,903-931`).
- **Failure.** `brcmf_sdio_txfail()` aborts function 2, writes the terminate-write-frame bit of the frame control register and reads the write byte count up to 3 times until zero (`sdio.c:1259-1281`). The chain is not retried; its packets complete as failed and `tx_seq` stays.
- **OpenBSD** `if_bwfm_sdio.c` at `136b69e1f6b6` **[O]**: no aggregation. `bwfm_sdio_tx_dataframe()` writes one frame per call, padded to 512 when it is longer than 512 and not a multiple, else to 4 (`:1150-1195`); function 2 block length 512 (`:283`); `bwfm_sdio_tx_frames()` sends up to the smaller of the window and 32 frames, each its own write (`:1084-1108`). Neither `rxglom` nor `txglom` occurs in the file.

### 4.3 What the bus gives

| Question | Answer | Where **[F]** |
| --- | --- | --- |
| Block size and count, classic stack | The controller gets block size `min(len, 512)` and count `howmany(len, 512)`. The branch that honours `block_size` and `block_count` is under `#ifdef MMCCAM` (15.1: the flag test is on line 1999) | `dev/sdhci/sdhci.c:2010-2011,2014-2015`, `1998-1999` |
| Multi-block CMD53 through `MMCBR_REQUEST` on GENERIC | Yes. A request with `len` = N x 512 and a CMD53 argument with block mode and count N becomes a multi-block transfer: the mode register gets block count enable and multi-block when `len` exceeds 512; no auto stop, because `block_count` is 0 and the request has no stop command. The module builds such an argument in `cywfmCmd53Arg()` (`driver/cywfm_sdio.c:60-77`) but never sent one on the wire: **[U]** | `dev/sdhci/sdhci.c:1730-1742` |
| Largest transfer | The count register is 16 bit (`SDHCI_BLOCK_COUNT`); the host reports 65535 for `MMCBR_IVAR_MAX_DATA` (unit not checked **[U]**); the CMD53 count field has 9 bits, so 511 blocks = 261 632 bytes per request (the module's `CMD53_MAX_BLOCKS`; `sdiob` asserts the same) | `dev/sdhci/sdhci.h:115`, `sdhci.c:2501-2511`, `dev/sdio/sdiob.c:258,394`, `driver/cywfm_sdio.c:23` |
| DMA of `sdhci_bcm` (Pi 4, Zero 2 W) | The DMA engine is started per segment of at most 512 bytes (`BCM_DMA_MAXSIZE` = 1 x `BCM_SDHCI_BUFFER_SIZE`); the next segment starts from the DMA interrupt; less than 512 bytes left goes to PIO. A chain of N blocks is N DMA starts and N DMA interrupts inside one request: the command, the response and the thread wake-up are saved, the interrupt per block is not | `arm/broadcom/bcm2835/bcm2835_sdhci.c:69-80,667-717,725-748,779` |
| Function 2 at 512 bytes | The module sets 512 in the download stage and runs every transfer in it (`driver/cywfm_download.c:312`, `driver/cywfm_chip.h:98`); a 512-byte byte-mode write passes only when the block size is at least 512 (findings.md section 5) **[R]**. Linux uses 512 for these chips (above) | |
| `sdiob` | `sdiob_rw_extended_sc()` uses block mode while the card supports multi-block, the rest is at least a block and more than 4 bytes: count = size / block size, at most 511 per request; the remainder goes in byte pieces. The request sets `MMC_DATA_BLOCK_SIZE`, and `MMC_DATA_MULTI` when the count is not 1; the controller then takes block size and count from them. The largest request is 511 blocks. The module stops this at 512 bytes by `cywfmSdiobPiece()` and `cywfmRwExtended()`; no block-mode request has run on this route (the first MMCCAM run stopped at `chipid`) **[U]** | `dev/sdio/sdiob.c:373-403,325-327`, `sdhci.c:1999-2007`, `driver/cywfm_sdiob.c:131` |

### 4.4 Cost model (computed, not measured)

Assumptions **[C]**. Frame: Ethernet 1514 bytes; in a chain 4 + 8 + 8 + 4 + 1514 = 1538 bytes, padded to 32 (the chip's `txglomalign`; with Linux's 8 the blocks are the same except 97 at N = 32). The chain is padded to whole blocks and sent as one block-mode CMD53. Bus 4 bit. One block of 512 bytes takes 1042 clocks (start bit, 1024 data, 16 CRC, end bit) and 8 more for the write status and busy: 1050. One command takes 100 clocks (48 command, 48 response, 2 + 2 gap). The two overhead figures are **[U]**: from the SD physical layer timing, not read from a source here. The model has no kernel time per request, no controller delay, no DMA interrupt per block. The single-frame path: 3 requests of one block per frame.

| N frames | CMD53 single | bytes single | CMD53 chain | bytes chain | bus time single to chain at 25 MHz, us | at 41.67 MHz (Pi 4) | at 50 MHz (Zero 2 W) | chain / single |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | 3 | 1536 | 1 | 2048 | 138 to 172 | 83 to 103 | 69 to 86 | 1.25 |
| 2 | 6 | 3072 | 1 | 3584 | 276 to 298 | 166 to 179 | 138 to 149 | 1.08 |
| 4 | 12 | 6144 | 1 | 6656 | 552 to 550 | 331 to 330 | 276 to 275 | 1.00 |
| 8 | 24 | 12288 | 1 | 12800 | 1104 to 1054 | 662 to 632 | 552 to 527 | 0.96 |
| 16 | 48 | 24576 | 1 | 25088 | 2208 to 2062 | 1325 to 1237 | 1104 to 1031 | 0.93 |
| 32 | 96 | 49152 | 1 | 50176 | 4416 to 4120 | 2649 to 2472 | 2208 to 2060 | 0.93 |

A frame of 1538 bytes does not fit in 3 blocks (1536), so one frame with the extension costs a fourth block. For small frames (ping of 98 bytes, 128 in a chain at alignment 32; single frame: 1 byte-mode CMD53 of 116 bytes, 14.3 us at 25 MHz) a chain of 4 takes 46 us against 57, 8 takes 88 against 115, 32 takes 340 against 458 (ratio 0.80, 0.77, 0.74); 1 or 2 frames are worse (15 against 14, 46 against 29) because Linux pads the last frame to a block. Whether the chip takes a short chain in byte mode is **[U]**.

Bus alone, single-frame path, full-size frames: 7246 frames per second (87.8 Mbit/s of Ethernet frames) at 25 MHz, 12 078 at 41.67 MHz, 14 493 at 50 MHz **[C]**.

A chain saves at most 7% of the bus time of full frames, so it cannot give more than that where the bus is the limit. Its other saving is 2 requests per frame (3 to 1 per chain of one frame; 3N to 1 per chain); that share grows when the clock rises, because the data time per frame falls to 69 us at 50 MHz while the cost of a request does not. Whether the bus or the kernel's cost per request limits transmit is decided by the same TCP run at `bus_hs` 0 and 1 (step 0 of 4.6).

### 4.5 Risks

| Risk | What is known | Handling |
| --- | --- | --- |
| Credits and sequence numbers | A chain of N takes N credits and N numbers. The window is learned only from received headers (`driver/cywfm_frame.c:115`). On the Zero 2 W the grant is about 6 | N is at most window less `txSeq` at build time; `txSeq` advances after a successful send only, as for single frames (`driver/cywfm_datapath.c:235`) and in Linux |
| Control frames | With `bus:rxglom` = 1 every frame carries the extension, control frames too (`sdio.c:2426-2442`). The frame that carries the set has none; the next one must | extension mode in `cywfmSdpcmBuild()` and `cywfmTxControl()`, switched on the answer to the set; `cywfmFwSettings()` fails the load on any refused variable (`driver/cywfm_fwinit.c:83-84`), so `bus:rxglom` needs its own call that tolerates a refusal |
| Half-sent chain | Linux aborts function 2, terminates the write frame and reads the byte count (`sdio.c:1259-1281`). The module has no such step for transmit; `cywfmRxTerminate()` is for receive (`driver/cywfm_frame.c:85`). What the chip does with the frames it had taken before the error is **[U]** | the same three steps, written from this description; packets of the chain complete as failed (`cywfmDataTxDone()`); no sequence number consumed |
| `glom_rx` | The two switches are independent: `bus:txglom` (receive) and `bus:rxglom` (transmit). A chain of 32 holds the poll thread 4.1 ms at 25 MHz **[C]** besides a receive aggregate of up to 96 transfers (section 3) | `glom_tx_max` bounds it; watch `poll_us` and `rx_seq_lost` with both on |
| Bus sleep | A chain is work for the host; the chip must be awake before the first byte ([bus-sleep.md](bus-sleep.md), before the round) | no new rule: queued packets already wake it once per round, not per frame |
| Shared interrupt (`irq_fix`, Pi 4 and Zero 2 W) | The filter hides the data bits while the DMA owns the data phase ([hardware.md](hardware.md), Finding 4 and its fix). A request above 512 bytes takes the segment continuation path of `bcm_sdhci_dma_intr()` (`bcm2835_sdhci.c:681-683,693-709`), which no request above 512 bytes of the module has taken. A 512-byte request took it once, when its request buffer crossed a page (two segments); the buffer is now aligned to 512 bytes. A chain occupies the controller for ms, a single frame for 46 us per request (25 MHz) **[C]** | step 1 runs under the SD card writer (`tools/irqfix-test.sh`, `CYWFM_TRAFFIC=1`) before any chain; `glom_tx_max` 8 holds the controller 1.1 ms at most |
| Memory | The chain is built in one contiguous buffer: 50 176 bytes at N = 32, 12 800 at N = 8; `txBuf` is 2048 (`driver/cywfm_var.h:303`) | allocate it with the poll thread as the receive buffer of section 3, free it after the thread; the copy into it replaces the copy into `txBuf` |
| Chain total | Linux keeps the total in 16 bits (`sdio.c:2193`) | 32 x 1568 = 50 176 is below 65 535; the layout code refuses more |
| Priority and order | Linux takes the chain from the queues of the open priorities; `cywfmTxData()` sends priority 0 only (`driver/cywfm_datapath.c:69`) | the chain takes packets in queue order, one priority, as for single frames |

### 4.6 Steps for a later task

Each step is run alone, with the owner present for every load; the gate decides the next.

| # | Step | Run and probe | Gate |
| --- | --- | --- | --- |
| 0 | No code. The `hw.cywfm.bus_hs` switch exists ([bus-high-speed.md](bus-high-speed.md)) | TCP from the board, 15 s, 3 runs, `hw.cywfm.bus_hs` 0 and 1, same place. Read `tx_frames`, `poll_us`, `tx_waits` | rate up by 10% or more: the bus limits, go on. Else only the request cost can pay: go to step 1. Run on the Pi 4 and the Zero 2 W: the gate is met, the bus limits transmit there. On the Pi 5 at 5 GHz channel 36 the gate is not met: -2% over 6 runs per setting and -3% over 3, with `tx_waits` 1081 against 668 and `flow_stops` 702 against 310 per run ([boards.md](boards.md#pi-5-control-run-tcp-at-5-ghz-monitor-and-devctl-02211-t88)) |
| 1 | `hw.cywfm.f2_block` (loader tunable, -1: the board profile, off on every board): a write above 512 bytes in one request of whole blocks (`cywfmCmd53Arg()` block mode, `data->len` = blocks x 512), `mmcbr` only, one frame, no `bus:rxglom` | the same TCP runs and a ping flood, `f2_block` 0 and 1; then `tools/irqfix-test.sh` with `CYWFM_TRAFFIC=1` and the SD writer | no `tx_drop.bus`, `rx_errors` 0, writer not stalled. Gain below 3% in frames per second: stop here. Written (4.7); gain above the gate on the Pi 4 and the Zero 2 W |
| 2 | Layout code `driver/cywfm_glomtx.c` and `tests/test_glomtx.c`, pure, host only: plan of a chain from frame lengths, alignment and block size (offsets, tail pads, total), extension fields, the reverse check by the test | `make -C tests test_glomtx`; vectors by the rules of 4.2: 1, 2, 32 frames at alignment 32 and 8, a chain ending exactly on a block, a total above 65 535 refused, sequence numbers wrapping at 255, a control frame, a chain of one | 100% of lines and branches (as `test_glom`) |
| 3 | `hw.cywfm.glom_tx` = 1 with `glom_tx_max` = 1: set `bus:rxglom` = 1 (a refusal is logged and tolerated), extension on every frame including control, still one frame per transfer | `fw_get=bus:rxglom` reads 1; scan, join, DHCP, 20 000 flood pings, TCP both ways; a control command right after the set | all as step 1, `rx_errors` 0. A refused write ends the work: the answer is then known |
| 4 | `glom_tx_max` 2, then 8, then up to the credit window: chain in one block-mode request (needs step 1) | pings of 1400 bytes at 100 per second, TCP from the board 3 runs per N; `tx_frames`, `poll_us`, `tx_waits`; firmware counters (`fw_get=counters`) before and after | no error counters; frames per second against step 1 |
| 5 | Failure path: abort, terminate write frame, byte count (4.5) | host test of the error branch with a bus that fails; on a board only the log line, there is no safe way to provoke it | host test passes; no board run |
| 6 | Together: `glom_rx` 1, `bus_sleep`, `bus_hs` 1 | `tools/reload-test.sh 10` with the SD writer, flood in cycle 1 | 10 of 10 cycles, counters as step 4 |
| 7 | `sdiob`: lift the 512-byte cap of `cywfmSdiobPiece()` and `cywfmRwExtended()` for function 2 writes, a bounce buffer as large as the chain | only after `sdiob` runs to `net80211` on the Pi 5; then steps 1 and 4 there | as step 4 |

The tunables follow `glom_rx`: read at load (`CTLFLAG_RDTUN`), off by default; with `glom_tx` 0 nothing changes.

### 4.7 Written: block mode on function 2

Written for `mmcbr` on FreeBSD 15.1 and run on all three boards (section 6; the Pi 5 runs were made on 15.0 and have not been repeated on 15.1). It is the bus part alone: no `bus:rxglom`, no extension header, no chains.

**Step 1: block mode on function 2** (`driver/cywfm_ioblock.c`, `cywfmCmd53Next()` in `driver/cywfm_sdio.c`). Off by default: with `hw.cywfm.f2_block` at its default -1 (the board profile; no profile turns it on) or at 0 (`CTLFLAG_RDTUN`) every CMD53 is a byte-mode transfer of at most 512 bytes, as before; the only difference of a default load is 32 KB more module memory (the block buffer in the softc) and the read-only counters `f2_block_max` and `f2_block_cmds`, both 0. With 1:

1. At the end of stage `bus` the module reads the card capability register (CCCR `0x08`). Without its multi-block bit (`0x02`, SMB; Linux reads the same bit into `cccr.multi_block` **[L]**) block mode stays off and the log says so; otherwise `cywfm: function 2 block mode on, up to 64 blocks of 512 bytes per CMD53`.
2. `cywfmF2Rw()` plans each transfer with `cywfmCmd53Next()`: a transfer longer than one byte-mode command (512 bytes) moves its whole blocks in one block-mode CMD53, the rest in byte mode of at most one block. That is the rule of the Linux SDIO core, which `brcmfmac` uses for every function 2 frame that is not chained (`sdio_readsb()`, `sdio_memcpy_toio()` **[L]**). OpenBSD uses block mode already for a transfer of exactly one block (`sdmmc_io_read_multi_1()` **[O]**); the module keeps that case in byte mode, the transfer that has run on every board so far.
3. A block-mode CMD53 carries up to 64 blocks (32 KB, a whole aggregate of section 2), below the 9-bit limit of 511; a longer transfer takes several. The data passes through a 32 KB buffer in the softc, for the same reason as the byte-mode buffer (a completion after the wait gave up writes valid memory).
4. Only function 2: without `MMCCAM` the controller driver ignores the block size of a request and programs blocks of `min(len, 512)` bytes, `howmany(len, 512)` of them, in multi-block mode above 512 bytes, with no CMD12 when the request has no stop command **[F]** (`sdhci.c` lines 2010-2011 and 1731). That matches the card only at a function block size of 512, which is function 2's; function 1 runs at 64. On the Pi glue the data moves by DMA in pieces of 512 bytes **[F]**, the same pieces as a byte-mode transfer.

What changes on the wire with 1: a received frame of more than 524 bytes (headers plus more than one block) and every control or data frame sent with more than 512 bytes, which `cywfmSdpcmXferLen()` already pads to whole blocks, so a transmit frame becomes a single block-mode command. The receive header read (12 bytes) and frames up to one block are unchanged.

**[R]** probes on all three boards: the card reports multi-block (the load log line); a multi-block read from the function 2 FIFO followed by a byte-mode read of the rest gives the same frame (`rx_errors` 0, sequence numbers in order, a TCP flood towards the board with `f2_block` 0 and 1); a transmit frame of 3 blocks in one command is taken (`tx_drop.bus` 0); `f2_block_cmds` is about one per data frame. **[U]**: the controller's data timeout of 1 s per command **[F]** against a 32 KB read at 25 MHz on 4 bits (about 2.6 ms, inferred; no timeout seen, but the largest command of the runs was not read).

## 5. Board session checks

On one board at a time, the owner present; nothing here may run without the owner's consent in that session.

| # | Check | Pass |
| --- | --- | --- |
| G1 | `kenv hw.cywfm.glom_rx=1`, then load | log `aggregated receive on` and `set bus:txglom = 1`; stage reaches `net80211` |
| G2 | TCP flood towards the board, `glom_rx` 1 | `rx_glom_aggregates` > 0; `rx_glom_errors` 0; `rx_seq_lost`, `rx_seq_back`, `rx_errors` 0; `rx_seq_shared` at most `rx_seq_early` (a control frame that passed an aggregate, section 2); throughput against G3. Where `rx_seq_lost` or `rx_seq_back` is above 0, every such event has a line of the long form (32 per load): `cywfm: rx seq <n> after lost frames\|seen before, expected <e>, <k> lost: <channel>, <bytes> bytes, frame <i> of its poll, single frame\|subframe <j> of <m> (descriptor <d>, superframe <s>), held none\|<h> <channel> and <x> more[, <p> <channel> stepped over], after <n1> <channel> and <n2> <channel>`, the held numbers and expected number as they were before the frame; then `cywfm: rx seq <n>, the last <c> frames: <seq> <channel>[ <j>/<m>] <result>[ <k>], ...`, the last 8 frames the tracker saw, oldest first, this one last, with the result `ok`, `early`, `lost` (and the count), `back` or `shared`; it needs no budget of the early lines |
| G3 | the same with `glom_rx` 0 | `rx_glom` 0 (no aggregate arrives when switched off) |
| G4 | the first 8 aggregate lines of G2 | S = F = D + 1 (section 2); read length = table or superframe length rounded to words |
| G5 | `fw_get=bus:txglomalign`, `fw_get=bus:rxglom` | 0x20 and an existing variable with value 0 (sections 1 and 4) |
| G6 | flood from the board (transmit), `glom_rx` 1 | no change against `glom_rx` 0: transmit is not aggregated |
| G7 | TCP from the board, `bus_hs` 0 and 1, Pi 5 first (4.6, step 0) | rate against bus clock; decides whether the bus limits transmit |
| G8 | steps 3 and 4 of 4.6, one board each | gates in the table of 4.6. Steps 3 and 4 are not written |
| G9 | `kenv hw.cywfm.f2_block=1`, then load | log `function 2 block mode on`; `f2_block_max` 64; stage reaches `net80211` and a join works |
| G10 | TCP flood to and from the board, `f2_block` 1, then 0 | `f2_block_cmds` > 0 with 1 and 0 with 0; `rx_errors`, `rx_seq_lost`, `tx_drop.bus` 0; `poll_us` and throughput of both recorded |

Settled by `fw_get` reads: `bus:rxglom` exists in both firmwares (4 bytes, value 0); `bus:txglomalign` is 32 in both; the SDIO core of the CYW43455 is revision 21; `bus:txglomsz` is not a firmware variable (errno 45 on the Pi 4; Linux keeps it in the host).

Unverified: the firmware default of `bus:txglom`, whether `bus:rxglom` = 1 is accepted (a write), whether an aggregate of more than 10 subframes occurs, the subframes' own credit bytes, reading past the superframe's length. For transmit: the chip's alignment need for host chains, whether a short chain may go in byte mode, whether the shared-interrupt filter takes a multi-block write above 512 bytes (block mode ran on the Pi 4 without the SD card writer; the controller itself takes it on all three boards), what the chip does with a half-sent chain, the CMD53 overhead figures of 4.4, the unit of `MMCBR_IVAR_MAX_DATA`, and block-mode transfers on `sdiob`. Answered: that `bus:txglom` = 1 is accepted, that the card reports multi-block (all three boards), that a multi-block read followed by a byte-mode read gives the same frame, that a block-mode write of a whole frame is taken.

## 6. Why the defaults are off, and what is open

- **`glom_rx` is off.** With a table of four early numbers the tracker counted lost and repeated numbers that were control frames passing an aggregate (section 2): `rx_seq_lost` and `rx_seq_back` were nonzero after 9 of 12 transfers on the Pi 4 (17 to 62 per load) and after 0 of 3 with `glom_rx` 0 (measured). With a table of 16, `rx_seq_lost`, `rx_seq_back` and `rx_seq_overflow` were 0 in 12 of 12 transfers on the Pi 4 at channel 11 (4 loads, `rx_seq_early` 87 to 112 and `rx_seq_shared` 64 to 82 per load, `rx_glom_errors` 0) and in 3 of 3 loads on the Pi 5 (9 transfers; measured). `rx_seq_overflow` never rose, so the overflow path ran only in host tests. Towards the board `glom_rx` 1 gave no gain on the Pi 4 (23.8 to 30.1 Mbit/s against 25.9 to 26.4 with 0) or the Zero 2 W; on the Pi 5 at channel 36 the rate was 52.6 to 53.1 against 49.6 to 51.3 (about 4%, 3 loads) and on channel 11 15.1 to 17.3 (one load); the aggregates are small (3.7 to 7.6 subframes on average, 10 at most), and on the Zero 2 W about 9 in 10 data frames travelled in an aggregate with fewer polls for the same rate.
- **`f2_block` is off.** Block mode raised transmit on the Pi 4 (+32% from the board at 25 MHz) and on the Zero 2 W (about +25%) and left receive unchanged; on the Pi 5 at 2.4 GHz the settings were not separated, and there was no run at 5 GHz. No board profile turns it on until 20 loads per board show that it helps ([board-defaults.md](board-defaults.md)). With `bus_hs` 1 on top, block mode adds nothing on the Zero 2 W.
- **Bus clock.** The bus limits transmit on the Pi 4 at 5 GHz (+28% at 41.67 MHz) and on the Zero 2 W at 2.4 GHz (+15.6% at 50 MHz).

Open:

- Aggregated receive on 5 GHz on the Pi 4: the board did not get onto channel 36, so the check is not done. The order tracker over a long run on the Pi 4, and the slower second `glom_rx` load seen once with flow control mask `0x4`, not explained.
- The `[U]` candidate rows of section 2 stay unestablished until a lost or seen-before line is captured; at one event in about 100 000 aggregates that takes a series of loads.
- G7 (step 0) and step 1 on the Pi 5 need a join at 5 GHz.
- `f2_block` under `tools/irqfix-test.sh` with the SD card writer on the Pi 4 (shared interrupt, section 4.5); `f2_block` together with `bus_hs` on the Pi 4; `f2_block` with `glom_rx` on the Pi 4 and the Pi 5.
- The subframes' own credit bytes (`hw.cywfm.debug` 1 slows the link too much to catch them); an aggregate of more than 10 subframes.
- Steps 3 to 7 of 4.6 (chains) are not written, and no decision on them is made.
