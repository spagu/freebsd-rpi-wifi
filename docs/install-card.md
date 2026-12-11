# Wi-Fi on a freshly written SD card

A stock FreeBSD image has no driver for the Wi-Fi chip, so a board started from it has no Wi-Fi. This guide adds the `cywfm` module, the chip's firmware files and your network's name and passphrase to the card from another computer, running FreeBSD, Linux or Windows. No compiler is needed on the board: the module comes built from [release/](../release/README.md).

Boards: Raspberry Pi 4 Model B and Raspberry Pi Zero 2 W. Image: FreeBSD 15.1-RELEASE arm64 `RPI`. Network: WPA2-PSK. The driver is built and tested on 15.1.

## What your computer can do

The card has two partitions: a small FAT partition (label `EFI`, the boot files) and the FreeBSD root file system (UFS). What the host can write decides how much is left to do on the board.

| Host | FAT partition | Root file system | Left to do on the board |
| --- | --- | --- | --- |
| FreeBSD | yes | yes | nothing: it joins the network on its first boot |
| Linux | yes | no (`tools/prepare-card.sh` does not write UFS from Linux) | one command at the first login |
| Windows | yes | no (Windows does not read UFS) | one command at the first login |

The stock image runs nothing from the FAT partition at boot, and the files have to end up in `/boot/modules`, `/boot/firmware` and `/etc` of the root file system. So from Linux and Windows the files wait in a folder on the FAT partition, and a script moves them once you have logged in.

## 1. Write the image

Download `FreeBSD-15.1-RELEASE-arm64-aarch64-RPI.img.xz` and its checksum file from the FreeBSD download site and compare the SHA-256 (`sha256sum` on Linux, `sha256` on FreeBSD, `Get-FileHash -Algorithm SHA256 <file>` in Windows PowerShell). The checksum file is `CHECKSUM.SHA256-FreeBSD-15.1-RELEASE-arm64-aarch64-RPI` in the same folder of the download site.

- **FreeBSD:** `xz -dc FreeBSD-15.1-RELEASE-arm64-aarch64-RPI.img.xz | dd of=/dev/da0 bs=1m conv=fsync status=progress` (`conv=sync` would pad each short read from the pipe with zeros and can corrupt the image; `conv=fsync` only flushes at the end; the card's device: `gpart show`, `da0` for a USB reader, `mmcsd0` for a built-in one).
- **Linux:** `xz -dc FreeBSD-15.1-RELEASE-arm64-aarch64-RPI.img.xz | sudo dd of=/dev/sdX bs=1M conv=fsync` (the card's device: `lsblk`).
- **Windows:** unpack the `.xz` file (Windows cannot do that itself: use an archive program that reads `.xz`; the `.img` is 5 GiB) and write the `.img` with a program that writes raw disk images. Check in Disk Management or `Get-Disk` that the target is the card (removable, card-sized, not your system disk) before writing. Afterwards Windows may offer to format the second partition, which it cannot read: answer no.

`dd` to the wrong device destroys that disk. Check the device name twice.

## 2. Get this repository

`git clone` it, or download it as an archive and unpack it. The commands below run in its top directory. The host needs Internet access once: the firmware files are fetched from their original repository and checked against the SHA-256 sums in `tools/firmware.list`.

## 3. Put the driver and your network on the card

`-b` is `pi4` or `zero2w`. The country is the two-letter code of where the board is used, in capitals. The passphrase is asked for and not shown.

### FreeBSD

```
mkdir -p /mnt/fat /mnt/root
mount -t msdosfs /dev/da0s1 /mnt/fat
mount /dev/da0s2a /mnt/root
tools/prepare-card.sh -b zero2w -m /mnt/fat -r /mnt/root -s "network name" -c GB
umount /mnt/fat /mnt/root
```

As root. With `-r` the script installs into the card's root file system. Put the card into the board and power it: go to step 5.

### Linux

Most desktops mount the FAT partition when the card is put in again (often under `/media/<user>/EFI`); otherwise `sudo mount /dev/sdX1 /mnt`.

```
tools/prepare-card.sh -b zero2w -m /media/$USER/EFI -s "network name" -c GB
```

Then unmount (`umount`, or eject in the file manager) and go to step 4. Needs `curl` and `sha256sum`.

### Windows

The FAT partition gets a drive letter, `E:` in this example. In PowerShell:

```
powershell -ExecutionPolicy Bypass -File tools\prepare-card.ps1 -Board zero2w -Drive E: -Ssid "network name" -Country GB
```

Then eject the card and go to step 4.

### What the scripts write

- `cywfm/` on the FAT partition: `cywfm.ko`, `firmware/` (three files for the Pi 4, two for the Zero 2 W), `install.sh`, `SHA256` and `wifi.conf`.
- `wifi.conf` holds the network name, the passphrase **in clear text** and the country. `install.sh` deletes it after use. Until then, anyone with the card can read it.
- Zero 2 W only: the line `dtoverlay=mmc` is removed from `config.txt`, with the stock file kept as `config.txt.cywfm-bak`. With that line the SD card sits on the only controller that reaches the Wi-Fi chip ([boards.md](boards.md#raspberry-pi-zero-2-w)). The Pi 4 needs no change.

## 4. First login (Linux and Windows hosts)

Log in on the board once, as `root` (password `root` in the stock image). Ways in:

| Way | Pi 4 | Zero 2 W |
| --- | --- | --- |
| Ethernet cable and `ssh` | yes: the image asks for an address by DHCP and runs `sshd`. Log in as `freebsd` (password `freebsd`), then `su -` (password `root`); root cannot log in over `ssh` | no Ethernet port |
| Serial console | yes, see "Serial console" below | yes, see "Serial console" below |
| Screen and USB keyboard | yes | **unverified** here (mini HDMI, keyboard on the USB data port through an OTG adapter) |

### Serial console

The Zero 2 W has no Ethernet port, and a board with no network yet needs another way in. The stock image puts the UART console on the 40-pin GPIO header: pin 6 ground, pin 8 TXD (the board sends), pin 10 RXD, at 115200 baud, 8N1, no flow control. Connect a USB serial adapter with 3.3 V signal levels (transmit to receive, receive to transmit, no power wire) and open it with `cu(1)` or any terminal program, then power the board. Log in as `root`. For serial consoles in general see the FreeBSD Handbook chapter on serial communications.

Then:

```
sh /boot/efi/cywfm/install.sh
passwd                 # root's password
passwd freebsd
shutdown -r now
```

`install.sh` checks the files against `SHA256`, copies the module to `/boot/modules` and the firmware to `/boot/firmware`, adds four lines to `/etc/rc.conf` (stock file kept as `rc.conf.cywfm-bak`) and your network to `/etc/wpa_supplicant.conf` (mode 0600), and deletes `wifi.conf`. It refuses, before changing anything, when a file is damaged or a setting cannot be right.

If you would rather type the network on the board than store it on the card, edit `cywfm/wifi.conf` there before running the script (`ssid=`, `psk=`, `country=`, one per line).

## 5. After the boot

The board takes an address by DHCP on `wlan0`. Its host name is `generic`; your router's list of clients shows the address. Then `ssh freebsd@<address>`.

Change both passwords if you have not: with Wi-Fi up, the image's well-known passwords are reachable by everyone on your network. A card prepared on FreeBSD boots with them still in place.

On the Zero 2 W in the project's runs the radio was up 8.5 s after kernel start. On the Pi 4 the best boot had the lease 50 s after it.

Not joining? On the board: `sysctl hw.cywfm.stage` (`net80211` when the module is up), `dmesg | grep cywfm:`, `ifconfig wlan0`, `wpa_cli status`. Tunables and counters: [sysctl.md](sysctl.md).

## Kernel and loader tunables

- **Kernel:** the stock `GENERIC` arm64 kernel of the image. No kernel rebuild, no kernel patch, and no `options MMCCAM` (a module for such a kernel is a different build, [kernel-stacks.md](kernel-stacks.md)). The module in `release/` was built on 15.1-RELEASE-p7. A kernel older than the build refuses a module; other releases are unverified ([release/README.md](../release/README.md)).
- **`loader.conf`:** nothing is needed and the scripts write nothing there. The module is loaded from `kld_list` in `rc.conf`, not from `loader.conf` (`cywfm_load`): a module the loader loads logs "loaded at boot, bring-up skipped" and does not start. The country goes through `create_args_wlan0="country XX"`. Tunables, if you want one (`hw.cywfm.debug="1"` is the usual), go into `/boot/loader.conf` as `hw.cywfm.<name>="value"`; the list is in [sysctl.md](sysctl.md) and in `cywfm(4)`.
- **Manual page:** the card scripts do not install `cywfm(4)`. From a checkout on the board, `make install-man` (root) does; `man man/cywfm.4` reads it in place.

## What has been run

- `tools/prepare-card.sh` and `tools/card-install.sh`: `tests/test_card.sh`, with directories standing in for the two partitions. Host part on Linux; not run on FreeBSD 15.1.
- `tools/prepare-card.ps1`: on Windows PowerShell 5.1 against a folder, both boards, with the download and with `-FirmwareDir`; the files it wrote matched their sums and `install.sh` was byte-identical to the source. On a real card (Windows, 16 GB card in a USB reader): the `RPI` image written raw and compared with the image afterwards, identical apart from the disk signature Windows adds to the first sector and the `System Volume Information` folder it creates on the FAT partition; Windows gave the FAT partition a drive letter by itself; the script, run as in step 3 for the Zero 2 W, wrote `cywfm/` and removed `dtoverlay=mmc`, which the stock `config.txt` does contain. These card checks were not repeated with the 15.1 image. The boot from that card and steps 4 and 5 on it: not run.
- `make install`, `install-module`, `install-man` and the uninstall targets, and the manual page: `tests/test_man.sh` on Linux with a temporary `DESTDIR` and `mandoc -Tlint` (cross references to pages of a FreeBSD host not checked there). **Not run on FreeBSD:** the `kldxref` call of the install target, the compressed page in the `man(1)` search path, `man cywfm`.
- The `rc.conf` lines are those of the boots in [boards.md](boards.md) (Zero 2 W, the released module) and [hardware.md](hardware.md) (Pi 4).
- **Not run:** the whole guide on a freshly written card, on either board. The partition names in step 3 (`s1`, `s2a`), the mount point `/boot/efi`, the accounts and `sshd` come from the FreeBSD release scripts (read in source, not rechecked against 15.1) (`release/tools/arm.subr`, `release/arm64/RPI.conf`). The module file in `release/` is the one in `/boot/modules` of all three boards on 15.1; each boots from `rc.conf` onto Wi-Fi with it (measured, [release/README.md](../release/README.md)). Not run with a copy that `prepare-card` wrote to a card.
- Pi 4: read the warning about the interrupt shared with the SD card in the [README](../README.md) first.

## Undo

On the board: `sysrc -x wlans_cywfm0 ifconfig_wlan0 create_args_wlan0`, `sysrc kld_list-=cywfm`, remove `/boot/modules/cywfm.ko`, the `brcmfmac*` files in `/boot/firmware` and the network from `/etc/wpa_supplicant.conf`. Zero 2 W: copy `config.txt.cywfm-bak` back over `config.txt` on the FAT partition.
