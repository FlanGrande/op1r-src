#!/bin/sh
# Run from synth_sdk/ with the SDK's Docker toolchain and GNU bfin-elf-run.
set -eu
docker run --rm --network=none -u "$(id -u):$(id -g)" -v "$PWD:/work" \
    -w /work bfin-elf-toolchain sh -ec '
    mkdir -p build/sinecraft-check
    dst=build/sinecraft-check
    src=plugins/sinecraft
    cc="bfin-elf-gcc -mcpu=bf524 -O2 -Wall -Werror -ffreestanding -fno-builtin -nostdlib -fno-common -I."
    $cc -DSC_C_REF -DENGINE_sinecraft=ref_engine -Dsc_meter=ref_meter \
        -c "$src/sinecraft.c" -o "$dst/ref.o"
    $cc -Wl,-Ttext,0x20000 "$src/tests/bfin_check.c" "$dst/ref.o" \
        "$src/sinecraft.c" "$src/sinecraft_dsp.S" -lgcc -o "$dst/check.elf"
    '
# Some simulators return success even on the ABORT pseudo-instruction.
report=$("${BFIN_RUN:-bfin-elf-run}" --model=bf524 --memory-region=0xff800000,0x10000 build/sinecraft-check/check.elf)
printf '%s\n' "$report"
case "$report" in
    *'OK: audio, voice state, meter and guards') ;;
    *) exit 1 ;;
esac
