#!/bin/sh
set -eu

cd "$(dirname "$0")/.."

test_root=$(mktemp -d)
trap 'rm -rf "$test_root"' EXIT HUP INT TERM

zip_sources="
    firmware/common/zip.c
    firmware/common/inflate.c
    firmware/common/crc32.c
    firmware/common/adler32.c
"

cc -std=c11 -Wall -Wextra -Werror \
    -include tests/epub-host-stubs/config.h \
    -DEPUB_CACHE_PARENT="\"$test_root/cache\"" \
    -DEPUB_CACHE_DIRECTORY="\"$test_root/cache/books\"" \
    -Itests/epub-host-stubs \
    -Iapps/crazypod \
    -Ifirmware/include \
    tests/epub_parser_host_test.c \
    apps/crazypod/epub/crazypod_epub_html.c \
    apps/crazypod/epub/crazypod_epub_navigation.c \
    apps/crazypod/epub/crazypod_epub_parser.c \
    apps/crazypod/epub/cache/crazypod_epub_cache.c \
    apps/crazypod/epub/cache/crazypod_epub_cover_store.c \
    apps/crazypod/epub/extraction/crazypod_epub_extraction.c \
    $zip_sources \
    -o "$test_root/epub_parser_test"
cc -std=c11 -Wall -Wextra -Werror \
    -include tests/epub-host-stubs/config.h \
    -Itests/epub-host-stubs \
    -Ifirmware/include \
    tests/zip_extract_host_test.c \
    $zip_sources \
    -o "$test_root/zip_extract_test"

python3 - "$test_root/traversal.epub" <<'PY'
import sys
import zipfile

with zipfile.ZipFile(sys.argv[1], "w", zipfile.ZIP_DEFLATED) as archive:
    archive.writestr("../escape.txt", "must not escape extraction root")
PY
mkdir "$test_root/traversal"
if "$test_root/zip_extract_test" \
       "$test_root/traversal.epub" "$test_root/traversal" \
       >/dev/null 2>&1; then
    echo "path traversal archive was accepted" >&2
    exit 1
fi
test ! -e "$test_root/escape.txt"

python3 - "$test_root/corrupt.epub" <<'PY'
import struct
import sys
import zipfile

path = sys.argv[1]
with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as archive:
    archive.writestr("broken.txt", b"EPUB integrity check " * 2048)
with open(path, "r+b") as archive:
    header = archive.read(30)
    compressed_size = struct.unpack_from("<I", header, 18)[0]
    name_size, extra_size = struct.unpack_from("<HH", header, 26)
    data_offset = 30 + name_size + extra_size
    archive.seek(data_offset + compressed_size // 2)
    value = archive.read(1)
    archive.seek(-1, 1)
    archive.write(bytes([value[0] ^ 0x01]))
PY
mkdir "$test_root/corrupt"
if "$test_root/zip_extract_test" \
       "$test_root/corrupt.epub" "$test_root/corrupt" \
       >/dev/null 2>&1; then
    echo "corrupt archive was accepted" >&2
    exit 1
fi

run_sample() {
    name=$1
    url=$2
    archive="$test_root/$name.epub"
    extracted="$test_root/$name"

    curl -fsSL "$url" -o "$archive"
    mkdir "$extracted"
    "$test_root/zip_extract_test" "$archive" "$extracted"
    "$test_root/epub_parser_test" "$extracted" "$archive"
}

run_sample \
    moby-dick \
    https://github.com/IDPF/epub3-samples/releases/download/20230704/moby-dick.epub
run_sample \
    wasteland \
    https://github.com/IDPF/epub3-samples/releases/download/20230704/wasteland.epub

# Keep EPUB 2 coverage deterministic. The former Project Gutenberg download
# endpoint intermittently returned 503/504 and made an unchanged parser fail
# its release gate before the sample could run.
python3 - "$test_root/epub2-fixture.epub" <<'PY'
import sys
import zipfile

path = sys.argv[1]
container = '''<?xml version="1.0"?>
<container version="1.0"
 xmlns="urn:oasis:names:tc:opendocument:xmlns:container">
 <rootfiles>
  <rootfile full-path="OPS/content.opf"
   media-type="application/oebps-package+xml"/>
 </rootfiles>
</container>
'''
package = '''<?xml version="1.0" encoding="UTF-8"?>
<package version="2.0" unique-identifier="book-id"
 xmlns="http://www.idpf.org/2007/opf">
 <metadata xmlns:dc="http://purl.org/dc/elements/1.1/">
  <dc:identifier id="book-id">crazypod-epub2-fixture</dc:identifier>
  <dc:title>CrazyPod EPUB 2 Fixture</dc:title>
  <dc:creator>CrazyPod Tests</dc:creator>
  <dc:language>en</dc:language>
 </metadata>
 <manifest>
  <item id="ncx" href="toc.ncx"
   media-type="application/x-dtbncx+xml"/>
  <item id="chapter" href="chapter.xhtml"
   media-type="application/xhtml+xml"/>
  <item id="pic" href="images/pic.jpg"
   media-type="image/jpeg"/>
 </manifest>
 <spine toc="ncx"><itemref idref="chapter"/></spine>
</package>
'''
navigation = '''<?xml version="1.0" encoding="UTF-8"?>
<ncx version="2005-1" xmlns="http://www.daisy.org/z3986/2005/ncx/">
 <head><meta name="dtb:uid" content="crazypod-epub2-fixture"/></head>
 <docTitle><text>CrazyPod EPUB 2 Fixture</text></docTitle>
 <navMap><navPoint id="chapter" playOrder="1">
  <navLabel><text>Chapter One</text></navLabel>
  <content src="chapter.xhtml"/>
 </navPoint></navMap>
</ncx>
'''
chapter = '''<?xml version="1.0" encoding="UTF-8"?>
<html xmlns="http://www.w3.org/1999/xhtml">
 <head><title>Chapter One</title></head>
 <body><h1>Chapter One</h1><p>Deterministic EPUB 2 parser text.</p>
 <p><img src="images/pic.jpg" alt="Fixture picture"/></p>
 <p><img src="https://example.com/remote.jpg" alt="Remote"/></p></body>
</html>
'''
with zipfile.ZipFile(path, "w") as archive:
    archive.writestr(
        "mimetype", "application/epub+zip", zipfile.ZIP_STORED)
    archive.writestr("META-INF/container.xml", container)
    archive.writestr("OPS/content.opf", package)
    archive.writestr("OPS/toc.ncx", navigation)
    archive.writestr("OPS/chapter.xhtml", chapter)
    archive.writestr("OPS/images/pic.jpg",
                     b"\xff\xd8\xff\xe0" + bytes(64))
PY
mkdir "$test_root/epub2-fixture"
"$test_root/zip_extract_test" \
    "$test_root/epub2-fixture.epub" "$test_root/epub2-fixture"

# Unpacked .epub directory, the layout Apple Books stores.
python3 - "$test_root/directory-book.epub" <<'PY'
import base64
import os
import sys

root = sys.argv[1]
os.makedirs(os.path.join(root, "META-INF"))
os.makedirs(os.path.join(root, "OEBPS"))
files = {
    "mimetype": "application/epub+zip",
    "META-INF/container.xml": '''<?xml version="1.0"?>
<container version="1.0"
 xmlns="urn:oasis:names:tc:opendocument:xmlns:container">
 <rootfiles>
  <rootfile full-path="OEBPS/content.opf"
   media-type="application/oebps-package+xml"/>
 </rootfiles>
</container>
''',
    "OEBPS/content.opf": '''<?xml version="1.0" encoding="UTF-8"?>
<package version="3.0" unique-identifier="book-id"
 xmlns="http://www.idpf.org/2007/opf">
 <metadata xmlns:dc="http://purl.org/dc/elements/1.1/">
  <dc:identifier id="book-id">directory-book</dc:identifier>
  <dc:title>Directory Book</dc:title>
  <dc:creator>CrazyPod Tests</dc:creator>
  <dc:language>en</dc:language>
  <meta name="cover" content="cover"/>
 </metadata>
 <manifest>
  <item id="cover" href="cover.jpg" media-type="image/jpeg"
   properties="cover-image"/>
  <item id="chapter1" href="chapter1.xhtml"
   media-type="application/xhtml+xml"/>
  <item id="chapter2" href="chapter2.xhtml"
   media-type="application/xhtml+xml"/>
 </manifest>
 <spine>
  <itemref idref="chapter1"/>
  <itemref idref="chapter2"/>
 </spine>
</package>
''',
    "OEBPS/chapter1.xhtml": '''<?xml version="1.0" encoding="UTF-8"?>
<html xmlns="http://www.w3.org/1999/xhtml">
 <head><title>First Chapter</title></head>
 <body><h1>First Chapter</h1><p>Directory books read in place.</p>
 <p><img src="pic.png" alt="Directory picture"/></p></body>
</html>
''',
    "OEBPS/chapter2.xhtml": '''<?xml version="1.0" encoding="UTF-8"?>
<html xmlns="http://www.w3.org/1999/xhtml">
 <head><title>Second Chapter</title></head>
 <body><h1>Second Chapter</h1><p>No archive was harmed.</p></body>
</html>
''',
}
for name, content in files.items():
    with open(os.path.join(root, name), "w") as handle:
        handle.write(content)
jpeg = base64.b64decode(
    "/9j/4AAQSkZJRgABAQEASABIAAD/2wBDAP//////////////////////"
    "////////////////////////////////////////////////2wBDAf//////"
    "////////////////////////////////////////////////////////"
    "////////////wAARCAABAAEDASIAAhEBAxEB/8QAFAABAAAAAAAAAAAA"
    "AAAAAAAAAP/EABQQAQAAAAAAAAAAAAAAAAAAAAD/xAAUAQEAAAAAAAAA"
    "AAAAAAAAAAAA/8QAFBEBAAAAAAAAAAAAAAAAAAAAAP/aAAwDAQACEQMR"
    "AD8AvwH/2Q==")
with open(os.path.join(root, "OEBPS/cover.jpg"), "wb") as handle:
    handle.write(jpeg)
with open(os.path.join(root, "OEBPS/pic.png"), "wb") as handle:
    handle.write(b"\x89PNG\r\n\x1a\n" + bytes(32))
PY
"$test_root/epub_parser_test" \
    "$test_root/epub2-fixture" "$test_root/epub2-fixture.epub" \
    "$test_root/directory-book.epub"
test -f "$test_root/directory-book.epub/OEBPS/chapter1.xhtml"
