#!/bin/sh
set -eu
repo_root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
test_root=$(mktemp -d)
trap 'rm -rf "$test_root"' EXIT HUP INT TERM

# Compile the production volume path with captured hardware calls.
python3 - "$repo_root" "$test_root" <<'PYCODE'
from pathlib import Path
import sys
source = (Path(sys.argv[1]) / "firmware/sound.c").read_text()
start = source.index("static void set_prescaled_volume(void)")
end = source.index("\n}", start) + 2
(Path(sys.argv[2]) / "sound_volume_under_test.c").write_text(source[start:end])
PYCODE
cc -std=c99 -Wall -Wextra -Werror -I"$test_root" \
    "$repo_root/tests/crazypod_dock_volume_host_test.c" \
    -o "$test_root/dock-volume-test"
"$test_root/dock-volume-test"
printf 'Dock volume tests passed\n'

# Lossless metadata: compile the real Rockbox metadata parsers
# for the ipod6g target config and run them over synthetic
# FLAC/ALAC/AAC/WAV/AIFF/AIFC files. The stub autoconf.h
# mirrors the ipod6g configure values; filesystem-sim gives
# the parsers their sim_* file calls rooted at the test dir.
cc -std=gnu99 -O1 -w \
    -DROCKBOX -D__PCTOOL__ -DDBTOOL \
    -DMEMORYSIZE=64 -DTARGET_ID=71 -DIPOD_6G \
    -I"$repo_root/tests/crazypod-lossless-stubs" \
    -I"$repo_root/apps" \
    -I"$repo_root/apps/gui" \
    -I"$repo_root/firmware/export" \
    -I"$repo_root/firmware/include" \
    -I"$repo_root/firmware/kernel/include" \
    -I"$repo_root/firmware/target/hosted" \
    -I"$repo_root/firmware/target/hosted/sdl" \
    -I"$repo_root/firmware/target/hosted/sdl/database" \
    -I"$repo_root/lib/rbcodec" \
    -I"$repo_root/lib/rbcodec/metadata" \
    -I"$repo_root/lib/rbcodec/dsp" \
    -I"$repo_root/lib/fixedpoint" \
    -I"$repo_root/uisimulator/sdl" \
    "$repo_root/tests/crazypod_lossless_metadata_host_test.c" \
    "$repo_root"/lib/rbcodec/metadata/*.c \
    "$repo_root/apps/misc.c" \
    "$repo_root/firmware/common/strlcpy.c" \
    "$repo_root/firmware/common/unicode.c" \
    "$repo_root/firmware/common/crc32.c" \
    "$repo_root/firmware/common/itoa_buf.c" \
    "$repo_root/firmware/common/pathfuncs.c" \
    "$repo_root/firmware/common/strmemccpy.c" \
    "$repo_root/firmware/common/strcasestr.c" \
    "$repo_root/lib/fixedpoint/fixedpoint.c" \
    "$repo_root/uisimulator/common/filesystem-sim.c" \
    "$repo_root/firmware/target/hosted/filesystem-unix.c" \
    -o "$test_root/lossless-metadata-test" -lm
mkdir -p "$test_root/lossless"
"$test_root/lossless-metadata-test" "$test_root/lossless"
