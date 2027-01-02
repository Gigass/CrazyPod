#!/bin/sh
set -eu

repo_root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
test_root=$(mktemp -d)
trap 'rm -rf "$test_root"' EXIT HUP INT TERM

# Every CP_TR/CP_FMT key in code must exist in the catalog
# with a translation for each locale.
python3 "$repo_root/tools/check-crazypod-l10n.py" \
    --repo "$repo_root" --allow-unused

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/apps/crazypod" \
    -I"$repo_root/apps/crazypod/ui" \
    "$repo_root/apps/crazypod/crazypod_collation.c" \
    "$repo_root/apps/crazypod/ui/features/organizer/crazypod_calendar_model.c" \
    "$repo_root/apps/crazypod/ui/presentation/crazypod_ui_menu_layout.c" \
    "$repo_root/apps/crazypod/ui/presentation/crazypod_scene_motion.c" \
    "$repo_root/apps/crazypod/ui/presentation/crazypod_ui_text.c" \
    "$repo_root/apps/crazypod/ui/navigation/crazypod_alpha_jump.c" \
    "$repo_root/apps/crazypod/ui/navigation/crazypod_feature_dispatcher.c" \
    "$repo_root/apps/crazypod/ui/navigation/crazypod_navigation_command.c" \
    "$repo_root/apps/crazypod/ui/navigation/crazypod_route_registry.c" \
    "$repo_root/tests/crazypod_ui_pure_host_test.c" \
    -o "$test_root/crazypod_ui_pure_host_test"

"$test_root/crazypod_ui_pure_host_test"

# Calendar event counts are single-pass; they must agree
# with the per-position index queries they replaced.
cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/tests/crazypod-books-stubs" \
    -I"$repo_root/apps/crazypod" \
    -I"$repo_root/apps/crazypod/ui" \
    "$repo_root/apps/crazypod/ui/features/organizer/crazypod_calendar_model.c" \
    "$repo_root/apps/crazypod/ui/features/organizer/crazypod_calendar_controller.c" \
    "$repo_root/apps/crazypod/ui/presentation/crazypod_ui_text.c" \
    "$repo_root/tests/crazypod_calendar_controller_host_test.c" \
    -o "$test_root/crazypod_calendar_controller_host_test"

"$test_root/crazypod_calendar_controller_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/tests/crazypod-books-stubs" \
    -I"$repo_root/apps/crazypod" \
    "$repo_root/apps/crazypod/crazypod_books.c" \
    "$repo_root/tests/crazypod_books_catalog_host_test.c" \
    -o "$test_root/crazypod_books_catalog_host_test"

"$test_root/crazypod_books_catalog_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/tests/crazypod-frameclock-stubs" \
    -I"$repo_root/apps/crazypod" \
    -I"$repo_root/apps/crazypod/ui" \
    "$repo_root/apps/crazypod/crazypod_apps.c" \
    "$repo_root/apps/crazypod/ui/features/settings/crazypod_settings_controller.c" \
    "$repo_root/tests/crazypod_settings_reorder_host_test.c" \
    -o "$test_root/crazypod_settings_reorder_host_test"

"$test_root/crazypod_settings_reorder_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/tests/crazypod-lyrics-stubs" \
    -I"$repo_root/apps/crazypod" \
    "$repo_root/apps/crazypod/crazypod_lyrics.c" \
    "$repo_root/tests/crazypod_lyrics_host_test.c" \
    -o "$test_root/crazypod_lyrics_host_test"

"$test_root/crazypod_lyrics_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/tests/crazypod-notes-stubs" \
    -I"$repo_root/apps/crazypod" \
    "$repo_root/apps/crazypod/crazypod_notes.c" \
    "$repo_root/tests/crazypod_notes_host_test.c" \
    -o "$test_root/crazypod_notes_host_test"

"$test_root/crazypod_notes_host_test" "$test_root/notes"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/tests/crazypod-home-input-stubs" \
    -I"$repo_root/apps/crazypod/ui" \
    "$repo_root/apps/crazypod/ui/navigation/crazypod_input_event.c" \
    "$repo_root/apps/crazypod/ui/shell/crazypod_home_input.c" \
    "$repo_root/tests/crazypod_home_input_host_test.c" \
    -o "$test_root/crazypod_home_input_host_test"

"$test_root/crazypod_home_input_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/tests/crazypod-home-input-stubs" \
    -I"$repo_root/apps/crazypod/ui" \
    "$repo_root/apps/crazypod/ui/navigation/crazypod_remote_multitap.c" \
    "$repo_root/tests/crazypod_remote_multitap_host_test.c" \
    -o "$test_root/crazypod_remote_multitap_host_test"

"$test_root/crazypod_remote_multitap_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/tests/crazypod-iap-stubs" \
    -I"$repo_root/firmware/export" \
    -I"$repo_root/apps/crazypod/accessory" \
    "$repo_root/apps/crazypod/accessory/crazypod_iap_simple.c" \
    "$repo_root/tests/crazypod_iap_simple_host_test.c" \
    -o "$test_root/crazypod_iap_simple_host_test"

"$test_root/crazypod_iap_simple_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/tests/crazypod-home-input-stubs" \
    -I"$repo_root/apps/crazypod/ui" \
    "$repo_root/apps/crazypod/ui/navigation/crazypod_input_event.c" \
    "$repo_root/apps/crazypod/ui/features/books/crazypod_book_reader_input.c" \
    "$repo_root/tests/crazypod_book_reader_input_host_test.c" \
    -o "$test_root/crazypod_book_reader_input_host_test"

"$test_root/crazypod_book_reader_input_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/tests/crazypod-books-stubs" \
    -I"$repo_root/apps/crazypod" \
    -I"$repo_root/apps/crazypod/ui" \
    "$repo_root/apps/crazypod/ui/features/books/crazypod_books_text.c" \
    "$repo_root/tests/crazypod_books_text_host_test.c" \
    -o "$test_root/crazypod_books_text_host_test"

"$test_root/crazypod_books_text_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/tests/crazypod-books-stubs" \
    -I"$repo_root/apps/crazypod" \
    -I"$repo_root/apps/crazypod/ui/features/books" \
    "$repo_root/apps/crazypod/ui/features/books/crazypod_book_session.c" \
    "$repo_root/tests/crazypod_book_session_host_test.c" \
    -o "$test_root/crazypod_book_session_host_test"

"$test_root/crazypod_book_session_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/apps/crazypod" \
    "$repo_root/tests/crazypod_book_progress_host_test.c" \
    -o "$test_root/crazypod_book_progress_host_test"

"$test_root/crazypod_book_progress_host_test"

# Rendering must never probe a book (unzip/copy on the UI
# thread mid-scroll); the only probe call in the feature
# is the deferred background service.
if grep -rn "crazypod_book_probe" \
    "$repo_root/apps/crazypod/ui/features/books/crazypod_books_screen.c"; then
    echo "book probe reachable from rendering" >&2
    exit 1
fi
probe_calls=$(grep -c "crazypod_book_probe(" \
    "$repo_root/apps/crazypod/ui/features/books/crazypod_books_feature.c")
if [ "$probe_calls" != "1" ]; then
    echo "expected exactly one deferred probe call" >&2
    exit 1
fi

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/tests/crazypod-book-cover-stubs" \
    -I"$repo_root/apps/crazypod" \
    -I"$repo_root/apps/crazypod/ui/features/books" \
    "$repo_root/apps/crazypod/ui/features/books/crazypod_books_catalog_service.c" \
    "$repo_root/tests/crazypod_books_catalog_service_host_test.c" \
    -o "$test_root/crazypod_books_catalog_service_host_test"

# Reader illustrations: pagination reserves a fixed
# image block per page (one image, pushed whole when
# it does not fit) and previous-page reconstruction
# replays the same boundaries.
cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/tests/crazypod-books-stubs" \
    -I"$repo_root/apps/crazypod" \
    "$repo_root/tests/crazypod_book_pagination_host_test.c" \
    -o "$test_root/crazypod_book_pagination_host_test"

"$test_root/crazypod_book_pagination_host_test"

# PNG streaming decode (filters, palette/tRNS,
# sub-byte and 16-bit samples, split IDAT, area
# downscale, interlace/row-cap rejection) and the
# two-slot reader image cache. Fixtures are
# generated here so the expected pixels are exact.
mkdir "$test_root/png-fixtures"
python3 - "$test_root/png-fixtures" <<'PYEOF'
import os
import struct
import sys
import zlib

root = sys.argv[1]

def chunk(kind, data):
    return (struct.pack(">I", len(data)) + kind + data +
            struct.pack(">I", zlib.crc32(kind + data) &
                        0xffffffff))

def png(name, width, height, depth, color_type, raw,
        extra=(), interlace=0, split=False):
    ihdr = struct.pack(">IIBBBBB", width, height, depth,
                       color_type, 0, 0, interlace)
    compressed = zlib.compress(raw)
    parts = [b"\x89PNG\r\n\x1a\n", chunk(b"IHDR", ihdr)]
    for kind, data in extra:
        parts.append(chunk(kind, data))
    if split:
        half = len(compressed) // 2
        parts.append(chunk(b"IDAT", compressed[:half]))
        parts.append(chunk(b"tEXt", b"Comment\x00split"))
        parts.append(chunk(b"IDAT", compressed[half:]))
    else:
        parts.append(chunk(b"IDAT", compressed))
    parts.append(chunk(b"IEND", b""))
    with open(os.path.join(root, name), "wb") as handle:
        handle.write(b"".join(parts))

def paeth(left, above, upper_left):
    estimate = left + above - upper_left
    distances = (abs(estimate - left),
                 abs(estimate - above),
                 abs(estimate - upper_left))
    if distances[0] <= distances[1] and \
            distances[0] <= distances[2]:
        return left
    return above if distances[1] <= distances[2] \
        else upper_left

def filtered(rows, bytes_per_pixel):
    output = b""
    previous = bytes(len(rows[0]))
    for filter_type, row in enumerate(rows):
        encoded = bytearray()
        for index, value in enumerate(row):
            left = row[index - bytes_per_pixel] \
                if index >= bytes_per_pixel else 0
            above = previous[index]
            upper_left = previous[index - bytes_per_pixel] \
                if index >= bytes_per_pixel else 0
            predictor = (0, left, above,
                         (left + above) // 2,
                         paeth(left, above,
                               upper_left))[filter_type]
            encoded.append((value - predictor) & 0xff)
        output += bytes([filter_type]) + bytes(encoded)
        previous = row
    return output

rows = []
for y in range(5):
    row = bytearray()
    for x in range(4):
        i = y * 4 + x
        row += bytes([(i * 37) % 256,
                      (i * 91 + 40) % 256,
                      (i * 53 + 200) % 256])
    rows.append(bytes(row))
png("filters.png", 4, 5, 8, 2, filtered(rows, 3))
png("palette.png", 3, 1, 8, 3, b"\x00\x00\x01\x02",
    [(b"PLTE", bytes([255, 0, 0, 0, 0, 255, 0, 255, 0])),
     (b"tRNS", bytes([0, 128, 255]))])
png("gray1.png", 8, 1, 1, 0, b"\x00\x55")
png("gray16.png", 2, 1, 16, 0, b"\x00\x12\x34\xfe\x80")
png("rgba.png", 2, 1, 8, 6,
    b"\x00\xff\x00\x00\xff\x00\x00\x00\x00")
png("la.png", 1, 1, 8, 4, b"\x00\x80\x80")
png("rgb16.png", 1, 1, 16, 2,
    b"\x00\x80\x00\x40\x00\xff\x00")
png("split.png", 2, 2, 8, 2,
    b"\x00\x0a\x14\x1e\x01\x02\x03"
    b"\x00\x04\x05\x06\x28\x32\x3c", split=True)
png("average.png", 4, 1, 8, 2,
    b"\x00\x00\x00\x00\xff\xff\xff"
    b"\x00\x00\x00\xff\xff\xff")
png("one.png", 1, 1, 8, 2, b"\x00\xff\x00\x00")
png("interlaced.png", 2, 2, 8, 2,
    b"\x00" + bytes(6) + b"\x00" + bytes(6), interlace=1)
png("wide.png", 3000, 1, 8, 6, b"\x00" + bytes(12000))

def copy_fixture(source, name):
    with open(os.path.join(root, source), "rb") as handle:
        data = handle.read()
    with open(os.path.join(root, name), "wb") as handle:
        handle.write(data)

# Cache fixtures under misleading names: sniffing must
# find the PNGs, reject the GIF, and route the JPEG
# to the resize decoder.
copy_fixture("one.png", "pic0.jpg")
with open(os.path.join(root, "pic1.gif"), "wb") as handle:
    handle.write(b"GIF89a" + bytes(100))
copy_fixture("pic1.gif", "pic1.jpg")
copy_fixture("filters.png", "pic2.jpg")
copy_fixture("palette.png", "pic3.jpg")
with open(os.path.join(root, "pic4.jpg"), "wb") as handle:
    handle.write(b"\xff\xd8\xff\xe0" + bytes(100))
PYEOF

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/tests/crazypod-book-cover-stubs" \
    -I"$repo_root/tests/epub-host-stubs" \
    -I"$repo_root/apps/crazypod" \
    -I"$repo_root/firmware/include" \
    "$repo_root/apps/crazypod/crazypod_book_image.c" \
    "$repo_root/apps/crazypod/crazypod_png.c" \
    "$repo_root/firmware/common/inflate.c" \
    "$repo_root/firmware/common/crc32.c" \
    "$repo_root/firmware/common/adler32.c" \
    "$repo_root/tests/crazypod_book_image_host_test.c" \
    -o "$test_root/crazypod_book_image_host_test"

"$test_root/crazypod_book_image_host_test" \
    "$test_root/png-fixtures"

"$test_root/crazypod_books_catalog_service_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/apps/crazypod/ui" \
    "$repo_root/apps/crazypod/ui/app/crazypod_screen_off_policy.c" \
    "$repo_root/tests/crazypod_screen_off_policy_host_test.c" \
    -o "$test_root/crazypod_screen_off_policy_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/apps/crazypod/ui" \
    "$repo_root/apps/crazypod/ui/app/crazypod_cpu_boost_policy.c" \
    "$repo_root/tests/crazypod_cpu_boost_policy_host_test.c" \
    -o "$test_root/crazypod_cpu_boost_policy_host_test"

"$test_root/crazypod_cpu_boost_policy_host_test"

"$test_root/crazypod_screen_off_policy_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/firmware/export" \
    "$repo_root/tests/crazypod_power_idle_policy_host_test.c" \
    -o "$test_root/crazypod_power_idle_policy_host_test"

"$test_root/crazypod_power_idle_policy_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/apps/crazypod" \
    "$repo_root/tests/crazypod_screen_recording_policy_host_test.c" \
    -o "$test_root/crazypod_screen_recording_policy_host_test"

"$test_root/crazypod_screen_recording_policy_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/apps/crazypod" \
    "$repo_root/apps/crazypod/crazypod_audio_memory_policy.c" \
    "$repo_root/tests/crazypod_audio_memory_policy_host_test.c" \
    -o "$test_root/crazypod_audio_memory_policy_host_test"

"$test_root/crazypod_audio_memory_policy_host_test"

cc -std=gnu99 -Wall -Wextra -Werror \
    -I"$repo_root/tests/crazypod-buflib-stubs" \
    -I"$repo_root/firmware/include" \
    -I"$repo_root/apps/crazypod" \
    "$repo_root/firmware/buflib_mempool.c" \
    "$repo_root/apps/crazypod/crazypod_audio_memory_policy.c" \
    "$repo_root/tests/crazypod_audio_memory_buflib_host_test.c" \
    -o "$test_root/crazypod_audio_memory_buflib_host_test"

"$test_root/crazypod_audio_memory_buflib_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/tests/crazypod-image-stubs" \
    -I"$repo_root/apps/crazypod" \
    "$repo_root/apps/crazypod/crazypod_image.c" \
    "$repo_root/tests/crazypod_image_host_test.c" \
    -o "$test_root/crazypod_image_host_test"

"$test_root/crazypod_image_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/tests/crazypod-playlist-stubs" \
    -I"$repo_root/apps/crazypod" \
    "$repo_root/tests/crazypod_core_alloc_host_stub.c" \
    "$repo_root/apps/crazypod/crazypod_playlist.c" \
    "$repo_root/tests/crazypod_playlist_host_test.c" \
    -o "$test_root/crazypod_playlist_host_test"

"$test_root/crazypod_playlist_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/tests/crazypod-playlist-stubs" \
    -I"$repo_root/apps/crazypod" \
    "$repo_root/tests/crazypod_core_alloc_host_stub.c" \
    "$repo_root/apps/crazypod/crazypod_music_storage.c" \
    "$repo_root/tests/crazypod_music_storage_host_test.c" \
    -o "$test_root/crazypod_music_storage_host_test"

"$test_root/crazypod_music_storage_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -DMAX_PATH=1024 \
    -I"$repo_root/tests/miniapp-host-stubs" \
    -I"$repo_root/apps/crazypod" \
    "$repo_root/tests/crazypod_music_validation_host_test.c" \
    -o "$test_root/crazypod_music_validation_host_test"

"$test_root/crazypod_music_validation_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/tests/crazypod-frameclock-stubs" \
    -I"$repo_root/apps/crazypod" \
    "$repo_root/apps/crazypod/crazypod_frameclock.c" \
    "$repo_root/tests/crazypod_frameclock_host_test.c" \
    -o "$test_root/crazypod_frameclock_host_test"

"$test_root/crazypod_frameclock_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/apps/crazypod" \
    "$repo_root/apps/crazypod/crazypod_coverflow_motion.c" \
    "$repo_root/tests/crazypod_coverflow_motion_host_test.c" \
    -o "$test_root/crazypod_coverflow_motion_host_test"

"$test_root/crazypod_coverflow_motion_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/tests/crazypod-font-stubs" \
    "$repo_root/tests/crazypod_runtime_font_host_test.c" \
    -o "$test_root/crazypod_runtime_font_host_test"

"$test_root/crazypod_runtime_font_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/tests/crazypod-frameclock-stubs" \
    "$repo_root/tests/crazypod_render_scheduler_host_test.c" \
    -o "$test_root/crazypod_render_scheduler_host_test"

"$test_root/crazypod_render_scheduler_host_test"

python3 "$repo_root/tests/test-crazypod-font-width-io.py"
python3 "$repo_root/tests/test-crazypod-usb-disconnect.py"

python3 "$repo_root/tests/test-crazypod-menu-icons.py"
python3 "$repo_root/tests/test-crazypod-photo-cache-policy.py"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/tests/crazypod-time-sync-stubs" \
    -I"$repo_root/apps/crazypod" \
    "$repo_root/apps/crazypod/crazypod_time_sync.c" \
    "$repo_root/tests/crazypod_time_sync_host_test.c" \
    -o "$test_root/crazypod_time_sync_host_test"

"$test_root/crazypod_time_sync_host_test"

cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/firmware/export" \
    "$repo_root/tests/crazypod_battery_level_filter_host_test.c" \
    -o "$test_root/crazypod_battery_level_filter_host_test"

"$test_root/crazypod_battery_level_filter_host_test"

# MP4-family identification: box headers only, allocation-free,
# must reject garbage/truncation without claiming a codec.
cc -std=c99 -Wall -Wextra -Werror \
    -I"$repo_root/apps/crazypod/video" \
    "$repo_root/apps/crazypod/video/crazypod_mp4_probe.c" \
    "$repo_root/tests/crazypod_mp4_probe_host_test.c" \
    -o "$test_root/crazypod_mp4_probe_host_test"

"$test_root/crazypod_mp4_probe_host_test"
