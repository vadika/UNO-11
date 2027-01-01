# UNO-11

An Arduino UNO R4 WiFi running 2.9BSD. The ESP32-S3 emulates a PDP-11/44 with three RK05 disks in onboard flash. The RA4M1 displays CPU and disk activity on the LED matrix.

BSD has 264 KiB of RAM with Wi-Fi or 288 KiB offline, a C compiler, 12 text games, a vector lander and two Telnet sessions.

<img src="enclosure/PDP-1140-Compact.jpg" alt="PDP-11/40-style enclosure with the UNO R4 WiFi LED matrix visible through the lid" width="480">

[Download the UNO R4 WiFi enclosure](enclosure/PDP-1140-Compact.3mf) (3MF, tray and lid).

## First install from source

Use an **Arduino UNO R4 WiFi with the stock USB bridge and 8 MiB ESP32-S3 flash**. These Linux commands replace the RA4M1 sketch, the USB bridge and **all three BSD disks**. Save the original sketch first. For a board already running UNO-11, see [Updates](#updates).

### 1. Check out the repository

Start with Ubuntu 24.04, [Arduino CLI](https://arduino.github.io/arduino-cli/latest/installation/) and Docker or an active ESP-IDF 5.4.2 environment. Run the steps in one shell with USB serial access.

```sh
sudo apt-get update
sudo apt-get install -y git build-essential python3-venv pkg-config libglib2.0-dev libslirp-dev picocom
git clone https://github.com/vadika/UNO-11.git
cd UNO-11
arduino-cli core update-index
arduino-cli core install arduino:renesas_uno@1.6.0
```

### 2. Build and test

```sh
./run.sh build-disk     # build/net44/packs.bin
./run.sh build-panel    # build/panel/Panel.ino.bin
./run.sh build-wifi     # build/wifi/uno11.bin and flash_args
./run.sh test
```

The first build downloads two checksum-verified TUHS archives. Once the tests pass, set up the flash tool in the checkout.

```sh
python3 -m venv build/flash
. build/flash/bin/activate
python -m pip install esptool==4.9.0
```

### 3. Upload the LED panel to the RA4M1

Connect the board over USB-C and close any serial monitor. **Upload the panel first** while the Arduino USB bridge still works. Replace the example port with the UNO port from the list.

```sh
arduino-cli board list
PANEL_PORT=/dev/ttyACM0
arduino-cli upload -b arduino:renesas_uno:unor4wifi -p "$PANEL_PORT" \
  --input-dir "$PWD/build/panel" Panel
```

### 4. Back up the ESP32-S3 and install BSD

Unplug USB. On the six-pin header next to USB-C, connect **Download** to **GND**, plug USB back in, then remove the jumper. See [Arduino’s pin diagram and USB bridge recovery instructions](https://support.arduino.cc/hc/en-us/articles/16379769332892-Restore-the-USB-connectivity-firmware-on-UNO-R4-WiFi-with-espflash).

The port can change. Replace `/dev/ttyACM1` with the device shown beside **Espressif**.

```sh
ls -l /dev/serial/by-id/
ESP_PORT=/dev/ttyACM1
esptool.py --chip esp32s3 --port "$ESP_PORT" --before no_reset --after no_reset_stub flash_id
```

Confirm `Detected flash size: 8MB`. Save the backup outside the checkout and keep it private.

```sh
BACKUP=$(mktemp -d "$HOME/uno11-backup.XXXXXXXX")
esptool.py --chip esp32s3 --port "$ESP_PORT" --before no_reset --after no_reset_stub \
  read_flash 0 0x800000 "$BACKUP/esp32s3.bin"
```

After the backup succeeds, run this from the repository root. ESP-IDF’s `flash_args` installs the boot files and emulator. The final argument adds the BSD disks.

```sh
(
  cd build/wifi &&
  esptool.py --chip esp32s3 --port "$ESP_PORT" --before no_reset --after no_reset \
    write_flash @flash_args 0x80000 ../net44/packs.bin
)
```

### 5. Boot and verify

After verification, unplug and reconnect USB with the jumper removed. Open the 115200-baud console. If multiple Espressif devices are connected, specify the current port with `./run.sh console /dev/ttyACM1`.

```sh
./run.sh console
```

Press **W** within five seconds to enter the SSID, Wi-Fi password and allowed Telnet client IPv4 address or `x.y.z.0/24` subnet. **Enter** boots offline. The timeout uses saved Wi-Fi settings when available. If you miss the menu, press Enter at the running console and type `reboot` at the BSD `#` prompt.

At `#`, run `df` and check for `/`, `/usr` and `/user`. Run `sync` before unplugging.

For Wi-Fi, run `ifconfig ue0` and `passwd guest` at the USB console. From an allowed computer, run `telnet BOARD_IP` using the address from `ifconfig` and log in as `guest`. Use a trusted LAN. Telnet is plaintext and saved Wi-Fi credentials are unencrypted.

Run `lander` at the USB console for the X-Y scope game. BSD sends a single stroke per frame using full Tektronix 4010 coordinates. The ESP drives J6 GPIO42 and GPIO41 with weak pulls. Use two 1× probes grounded to board GND, AC coupling, 500 mV/div and 1 ms/div. Center both channels before selecting X-Y. Press **R** to fly, **J/L** to steer, **Space** to thrust, **P** to pause, **4** for autopilot and **Q** to quit.

## Updates

To update **only the ESP emulator** on an existing UNO-11 board with the same partition layout, run `./run.sh build-wifi`, sync BSD, close the console and enter download mode as in step 4. With the virtual environment active and `ESP_PORT` set, write only the application.

```sh
esptool.py --chip esp32s3 --port "$ESP_PORT" --before no_reset --after no_reset \
  write_flash 0x10000 build/wifi/uno11.bin
```

Reconnect USB as in step 5. This preserves the disks and leaves the BSD kernel and programs unchanged. **Writing `packs.bin` replaces accounts and files on all three disks.**

## Host build

`make disk` builds `build/net44/packs.bin`. The stock 11/40 guest runs [bsd/build.sh](bsd/build.sh) to compile the RK loader, tools, applications and [11/44 kernel](bsd/sys/build.sh). The host packs them with [startup files](bsd/root) and the original 2.9BSD binaries. `make test` runs the host and guest suites on disposable disks.

Try BSD on the host with `./run.sh bsd`. Enter `rk(0,0)rkunix` at the boot prompt.

## How it fit

The first Telnet session worked. The second got `Connection refused`. By then we had squeezed a PDP-11, three disks and 2.9BSD into an Arduino. Now we needed room for one more terminal.

The three RK05 disks alone took just over 7 MiB of the ESP32-S3’s 8 MiB of flash. We built the firmware for size and gave it a 448 KiB slot. To keep small writes cheap, the emulator packs four 1 KiB BSD blocks into one 4 KiB flash sector. One core runs the PDP-11 while the other handles disk requests.

The PDP-11 needed its RAM in one piece, so we reserved 288 KiB before allocating the disk map. If you choose Wi-Fi at boot, the emulator hands the last 24 KiB back to the Wi-Fi driver. Inside BSD, we halved the number of disk buffers from 24 to 12.

We gave BSD two pseudo-terminals and let `inetd` start a fresh Telnet server for each connection. This time the second login worked. We ran `w` and saw two users on `ttyp0` and `ttyp1`, sharing 264 KiB.

## Credits

Based on [avr11](https://github.com/davecheney/avr11), [2.9BSD](https://www.tuhs.org/Archive/Distributions/UCB/2BSD/2.9BSD/) and its [August 1985 network kernel](https://www.tuhs.org/Archive/Distributions/UCB/2BSD/2.9-derivatives/2.9BSD-Patch/). See [avr11 license](AVR11-LICENSE.txt) and [UNIX license](UNIX-LICENSE.txt).

This product includes software developed or owned by Caldera International, Inc.
