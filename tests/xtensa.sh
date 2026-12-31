#!/bin/bash
set -euo pipefail
esp='esp32:esp32:esp32s3:FlashSize=8M,FlashMode=dio,PartitionScheme=default_8MB,USBMode=hwcdc,CDCOnBoot=cdc,PSRAM=disabled'
# Run the target instructions against cpu::step on an isolated ESP32-S3.
command -v qemu-system-xtensa >/dev/null || { echo "Espressif QEMU required" >&2; exit 1; }
dir="$PWD/build/xtensa"
mkdir -p "$dir/Emulator"
cp Emulator/{*.h,*.S,Emulator.ino,cpu.cpp,machine.cpp,mmu.cpp,unibus.cpp} "$dir/Emulator/"
cp tests/xtensa.cpp "$dir/Emulator/board.cpp"
arduino-cli compile -b "${esp/CDCOnBoot=cdc/CDCOnBoot=default}" --build-property compiler.cpp.extra_flags=-DUNO11_44 \
  --build-path "$dir/s3" "$dir/Emulator"
: >"$dir/uart"
qemu-system-xtensa -M esp32s3 -nographic -monitor none -serial "file:$dir/uart" \
  -drive "file=$dir/s3/Emulator.ino.merged.bin,if=mtd,format=raw,snapshot=on" &
pid=$!
trap 'kill "$pid" 2>/dev/null || true' EXIT
for ((i=0;i<100;i++)); do
  if grep '^PASS ' "$dir/uart"; then exit 0; fi
  if ! kill -0 "$pid" 2>/dev/null || grep -q '^FAIL ' "$dir/uart"; then break; fi
  sleep .1
done
tail "$dir/uart" >&2
exit 1
