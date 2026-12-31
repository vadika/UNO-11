#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p build
if ! command -v python3 >/dev/null && command -v uv >/dev/null; then
  export PATH="$(dirname "$(uv python find)"):$PATH"
fi

if [[ -z ${SSL_CERT_FILE:-} && -r /etc/ssl/certs/ca-certificates.crt ]]; then
  export SSL_CERT_FILE=/etc/ssl/certs/ca-certificates.crt
fi

build_host(){
  # The stock 11/40 guest compiles the split I/D 11/44 kernel.
  mkdir -p build/net44
  c++ -std=c++17 -O2 -IEmulator tests/host.cpp Emulator/*.cpp -o build/host
  c++ -std=c++17 -O2 -IEmulator -DUNO11_44 tests/host.cpp Emulator/*.cpp -o build/net44/offline
}

case "${1:-test}" in
  test|test-net44)
    build_host
    cmp Panel/Link.h Emulator/Link.h
    c++ -std=c++17 -O2 -DUNO11_44 -IEmulator tests/bus.cpp Emulator/*.cpp -o build/bus
    build/bus
    if [[ -e /etc/NIXOS ]]; then
      slirp=$(nix-build --no-out-link '<nixpkgs>' -A libslirp)
      headers=$(nix-build --no-out-link '<nixpkgs>' -A libslirp.dev)
      flags=("-I$headers/include" "-L$slirp/lib" -lslirp)
    else
      read -r -a flags <<<"$(pkg-config --cflags --libs slirp)"
    fi
    c++ -std=c++17 -O2 -DUNO11_44 -DUNO11_NET_TEST -IEmulator -Itests \
      tests/host.cpp Emulator/*.cpp "${flags[@]}" -o build/net44/host
    python3 tests/net44.py
    for test in check packs; do
      c++ -std=c++17 -O2 -IEmulator "tests/$test.cpp" -o "build/$test"
      "build/$test"
    done ;;
  build-disk)
    build_host
    python3 tests/bsd44.py ;;
  build-wifi)
    flags=(-DUNO11_WIFI=ON '-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.wifi')
    if command -v idf.py >/dev/null; then
      exec idf.py -C idf -B "$PWD/build/wifi" "${flags[@]}" build
    fi
    exec docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp \
      -v "$PWD:/project" -w /project espressif/idf:v5.4.2 \
      idf.py -C idf -B /project/build/wifi "${flags[@]}" build ;;
  build-panel)
    exec arduino-cli compile -b arduino:renesas_uno:unor4wifi --build-path "$PWD/build/panel" Panel ;;
  test-xtensa)
    exec bash tests/xtensa.sh ;;
  console)
    port=${2:-}
    if [[ -z "$port" ]]; then
      ports=(/dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_*-if00)
      if [[ ${#ports[@]} != 1 || ! -c ${ports[0]} ]]; then
        echo 'Specify the USB serial device with ./run.sh console PORT' >&2
        exit 1
      fi
      port=${ports[0]}
    fi
    if [[ $OSTYPE == darwin* ]]; then exec screen "$port" 115200; fi
    exec picocom --noreset -b 115200 "$port" ;;
  bsd)
    build_host
    if [[ ! -f build/net44/host.bin ]]; then
      if [[ ! -f build/net44/packs.bin ]]; then python3 tests/bsd44.py; fi
      cp build/net44/packs.bin build/net44/host.bin
    fi
    echo 'At 70Boot, enter rk(0,0)rkunix. Sync before exiting with Ctrl-^.'
    saved=$(stty -g)
    trap 'stty "$saved"' EXIT
    stty raw -echo
    python3 tests/terminal.py build/net44/offline build/net44/host.bin ;;
  *)
    echo 'Usage: ./run.sh {test|test-xtensa|build-disk|build-wifi|build-panel|bsd|console [PORT]}' >&2
    exit 2 ;;
esac
