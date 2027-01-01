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

build(){
  if ! command -v make >/dev/null && [[ -e /etc/NIXOS ]]; then
    export PATH="$(nix-build --no-out-link '<nixpkgs>' -A gnumake)/bin:$PATH"
  fi
  make "$@"
}

case "${1:-test}" in
  test|test-net44) build test ;;
  build-disk) build disk ;;
  build-wifi|build-xy)
    target=${1#build-}
    if [[ $target == wifi ]]; then
      project=idf
      args=(-DUNO11_WIFI=ON '-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.wifi' build)
    else
      project=tools/xy
      args=(gen_project_binary)
    fi
    if command -v idf.py >/dev/null; then
      idf.py -C "$project" -B "$PWD/build/$target" "${args[@]}"
    else
      docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp \
        -v "$PWD:/project" -w /project espressif/idf:v5.4.2 \
        idf.py -C "$project" -B "/project/build/$target" "${args[@]}"
    fi
    if [[ $target == xy ]]; then
      echo 'RAM only. After syncing BSD and closing the console, use esptool.py --chip esp32s3 --port PORT --before usb_reset --no-stub load_ram build/xy/xy.bin'
    fi ;;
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
    build build/net44/offline
    if [[ ! -f build/net44/host.bin ]]; then
      build disk
      cp build/net44/packs.bin build/net44/host.bin
    fi
    echo 'At 70Boot, enter rk(0,0)rkunix. Sync before exiting with Ctrl-^.'
    saved=$(stty -g)
    trap 'stty "$saved"' EXIT
    stty raw -echo
    python3 tools/terminal.py build/net44/offline build/net44/host.bin ;;
  *)
    echo 'Usage: ./run.sh {test|test-xtensa|build-disk|build-wifi|build-xy|build-panel|bsd|console [PORT]}' >&2
    exit 2 ;;
esac
