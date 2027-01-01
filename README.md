# UNO-11

An Arduino UNO R4 WiFi running 2.9BSD. The ESP32-S3 emulates a PDP-11/44 with three RK05 disks in onboard flash. The RA4M1 displays CPU and disk activity on the LED matrix.

BSD has 264 KiB of RAM with Wi-Fi or 288 KiB offline, a C compiler, 12 terminal games and two Telnet sessions.

<img src="enclosure/PDP-1140-Compact.jpg" alt="PDP-11/40-style enclosure with the UNO R4 WiFi LED matrix visible through the lid" width="480">

[Download the UNO R4 WiFi enclosure](enclosure/PDP-1140-Compact.3mf) (3MF, tray and lid).

## How it fit

The first Telnet session worked. The second got `Connection refused`. By then we had squeezed a PDP-11, three disks and 2.9BSD into an Arduino. Now we needed room for one more terminal.

The three RK05 disks alone took just over 7 MiB of the ESP32-S3’s 8 MiB of flash. We built the firmware for size and gave it a 448 KiB slot. To keep small writes cheap, the emulator packs four 1 KiB BSD blocks into one 4 KiB flash sector. One core runs the PDP-11 while the other handles disk requests.

The PDP-11 needed its RAM in one piece, so we reserved 288 KiB before allocating the disk map. If you choose Wi-Fi at boot, the emulator hands the last 24 KiB back to the Wi-Fi driver. Inside BSD, we halved the number of disk buffers from 24 to 12.

We gave BSD two pseudo-terminals and let `inetd` start a fresh Telnet server for each connection. This time the second login worked. We ran `w` and saw two users on `ttyp0` and `ttyp1`, sharing 264 KiB.

## Build

```sh
./run.sh build-disk    # GNU Make, Python 3.9+, C++17 and two verified TUHS archives
./run.sh build-wifi    # ESP-IDF 5.4.2 or Docker
./run.sh build-panel   # Arduino CLI with arduino:renesas_uno@1.6.0
./run.sh test          # Also needs pkg-config and libslirp
```

`make disk` builds `build/net44/packs.bin`. The stock 11/40 guest runs [bsd/build.sh](bsd/build.sh) to compile the RK loader, tools, applications and [11/44 kernel](bsd/sys/build.sh). The host packs them with [startup files](bsd/root) and the original 2.9BSD binaries. `make test` runs the host and guest suites on disposable disks.

Try BSD on the host with `./run.sh bsd`. Enter `rk(0,0)rkunix` at the boot prompt.

## Board

**Back up both processors first.** Installation replaces the Arduino USB bridge and the existing disks. Upload [Panel](Panel) to the RA4M1, then put the [ESP32-S3 in download mode](https://support.arduino.cc/hc/en-us/articles/16379769332892-Restore-the-USB-connectivity-firmware-on-UNO-R4-WiFi-with-espflash).

First install on an 8 MiB board with esptool 4.x and the [prebuilt firmware](firmware/)

```sh
esptool.py --chip esp32s3 --port PORT write_flash \
  0x0 firmware/bootloader.bin 0x8000 firmware/partition-table.bin \
  0xe000 firmware/ota_data_initial.bin 0x10000 firmware/uno11.bin \
  0x80000 build/net44/packs.bin
```

For firmware-only updates, write just `firmware/uno11.bin` at `0x10000`.

Open `./run.sh console PORT` at 115200 baud. Press **W** within five seconds for Wi-Fi or **Enter** for offline boot. Set `passwd guest` at the USB root shell before using Telnet. Use a trusted LAN. Telnet is plaintext and saved Wi-Fi credentials are unencrypted. Run `sync` before unplugging.

## Credits

Based on [avr11](https://github.com/davecheney/avr11), [2.9BSD](https://www.tuhs.org/Archive/Distributions/UCB/2BSD/2.9BSD/) and its [August 1985 network kernel](https://www.tuhs.org/Archive/Distributions/UCB/2BSD/2.9-derivatives/2.9BSD-Patch/). See [avr11 license](AVR11-LICENSE.txt) and [UNIX license](UNIX-LICENSE.txt).

This product includes software developed or owned by Caldera International, Inc.
