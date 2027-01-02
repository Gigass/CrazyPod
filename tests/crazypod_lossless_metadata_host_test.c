/*
 * Lossless-audio metadata host test.
 *
 * Builds small synthetic FLAC / ALAC / AAC / WAV / AIFF / AIFC
 * files (metadata only, no audio frames) and runs the real
 * Rockbox metadata parsers over them, the same get_metadata()
 * the CrazyPod music scan uses. Guards:
 *  - extension probing for lossless formats (.aifc/.m4r incl.)
 *  - AAC vs ALAC distinction inside .m4a/.m4r containers
 *  - embedded cover art (FLAC PICTURE, MP4 covr via parser,
 *    WAV 'id3 ' chunk APIC, AIFF ID3 chunk APIC)
 *  - AIFF ID3 chunk before SSND stays parseable
 *  - a FLAC PICTURE header longer than the read buffer does
 *    not read out of bounds
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "metadata.h"

/* filesystem-sim.c expects the simulator root symbol. */
char *sim_root_dir = ".";
void logf(const char *fmt, ...);
void logf(const char *fmt, ...) { (void)fmt; }

static int failures;

#define CHECK(cond) do { \
    if(!(cond)) { \
        printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        failures++; \
    } \
} while(0)

static unsigned char buf[16384];
static size_t buf_len;

static void put_bytes(const void *data, size_t size)
{
    memcpy(buf + buf_len, data, size);
    buf_len += size;
}

static void put_str(const char *text)
{
    put_bytes(text, strlen(text));
}

static void put_u8(unsigned value)
{
    buf[buf_len++] = (unsigned char)value;
}

static void put_be32(unsigned long value)
{
    put_u8(value >> 24);
    put_u8(value >> 16);
    put_u8(value >> 8);
    put_u8(value);
}

static void put_le32(unsigned long value)
{
    put_u8(value);
    put_u8(value >> 8);
    put_u8(value >> 16);
    put_u8(value >> 24);
}

static void put_be16(unsigned value)
{
    put_u8(value >> 8);
    put_u8(value);
}

static void put_le16(unsigned value)
{
    put_u8(value);
    put_u8(value >> 8);
}

static void put_zeros(size_t size)
{
    memset(buf + buf_len, 0, size);
    buf_len += size;
}

static void patch_be32(size_t pos, unsigned long value)
{
    buf[pos] = value >> 24;
    buf[pos + 1] = value >> 16;
    buf[pos + 2] = value >> 8;
    buf[pos + 3] = value;
}

static void patch_le32(size_t pos, unsigned long value)
{
    buf[pos] = value;
    buf[pos + 1] = value >> 8;
    buf[pos + 2] = value >> 16;
    buf[pos + 3] = value >> 24;
}

static void write_file(const char *name)
{
    FILE *file = fopen(name, "wb");

    if(file == NULL || fwrite(buf, 1, buf_len, file) != buf_len) {
        printf("FAIL: cannot write %s\n", name);
        failures++;
    }
    if(file != NULL)
        fclose(file);
    buf_len = 0;
}

/* Minimal ID3v2.3 tag: TIT2 + APIC with a tiny JPEG. */
static const unsigned char jpeg_bytes[] = {
    0xff, 0xd8, 0xff, 0xe0, 0x00, 0x10, 'J', 'F',
    'I', 'F', 0x00, 0xff, 0xd9
};

static void put_id3_tag(const char *title)
{
    size_t size_pos;
    size_t frames_start;
    size_t frames_len;
    size_t title_len = strlen(title);

    put_str("ID3");
    put_u8(3);
    put_u8(0);
    put_u8(0);
    size_pos = buf_len;
    put_zeros(4); /* syncsafe size, patched below */
    frames_start = buf_len;

    put_str("TIT2");
    put_be32(1 + title_len);
    put_be16(0);
    put_u8(0); /* latin1 */
    put_str(title);

    put_str("APIC");
    put_be32(1 + 11 + 1 + 1 + sizeof(jpeg_bytes));
    put_be16(0);
    put_u8(0);
    put_bytes("image/jpeg", 11); /* includes NUL */
    put_u8(3); /* front cover */
    put_u8(0); /* empty description */
    put_bytes(jpeg_bytes, sizeof(jpeg_bytes));

    frames_len = buf_len - frames_start;
    buf[size_pos] = (frames_len >> 21) & 0x7f;
    buf[size_pos + 1] = (frames_len >> 14) & 0x7f;
    buf[size_pos + 2] = (frames_len >> 7) & 0x7f;
    buf[size_pos + 3] = frames_len & 0x7f;
}

static void build_flac(const char *name, size_t picture_desc_len)
{
    size_t block_len_pos;
    size_t block_start;
    const char *comments[] = {
        "TITLE=FlacTitle", "ARTIST=FlacArtist"
    };
    int i;

    put_str("fLaC");
    /* STREAMINFO, not last */
    put_u8(0);
    put_u8(0);
    put_u8(0);
    put_u8(34);
    put_be16(4096); /* min blocksize */
    put_be16(4096); /* max blocksize */
    put_zeros(6);   /* min/max framesize */
    /* 44100 Hz, 2 ch, 16 bps, 88200 total samples */
    put_u8(0x0a);
    put_u8(0xc4);
    put_u8(0x42);
    put_u8(0xf0);
    put_be32(88200);
    put_zeros(16); /* MD5 */

    /* VORBIS_COMMENT, not last */
    put_u8(4);
    block_len_pos = buf_len;
    put_zeros(3);
    block_start = buf_len;
    put_le32(0); /* vendor length */
    put_le32(2); /* comment count */
    for(i = 0; i < 2; i++) {
        put_le32(strlen(comments[i]));
        put_str(comments[i]);
    }
    buf[block_len_pos] = (buf_len - block_start) >> 16;
    buf[block_len_pos + 1] = (buf_len - block_start) >> 8;
    buf[block_len_pos + 2] = buf_len - block_start;

    /* PICTURE, last */
    put_u8(0x80 | 6);
    block_len_pos = buf_len;
    put_zeros(3);
    block_start = buf_len;
    put_be32(3); /* front cover */
    put_be32(10);
    put_str("image/jpeg");
    put_be32(picture_desc_len);
    for(i = 0; (size_t)i < picture_desc_len; i++)
        put_u8('x');
    put_zeros(16); /* width/height/depth/colors */
    put_be32(sizeof(jpeg_bytes));
    put_bytes(jpeg_bytes, sizeof(jpeg_bytes));
    buf[block_len_pos] = (buf_len - block_start) >> 16;
    buf[block_len_pos + 1] = (buf_len - block_start) >> 8;
    buf[block_len_pos + 2] = buf_len - block_start;

    write_file(name);
}

/* MP4 atom nesting with size patching. */
static size_t atom_stack[8];
static int atom_depth;

static void atom_begin(const char *type)
{
    atom_stack[atom_depth++] = buf_len;
    put_zeros(4);
    put_bytes(type, 4);
}

static void atom_end(void)
{
    size_t pos = atom_stack[--atom_depth];

    patch_be32(pos, buf_len - pos);
}

static void build_mp4(const char *name, int alac)
{
    atom_begin("ftyp");
    put_str("M4A ");
    put_be32(0);
    put_str("M4A ");
    put_str("mp42");
    atom_end();

    atom_begin("moov");
    atom_begin("trak");
    atom_begin("mdia");
    atom_begin("hdlr");
    put_zeros(8); /* version/flags + pre_defined */
    put_str("soun");
    put_zeros(12);
    atom_end();
    atom_begin("minf");
    atom_begin("stbl");
    atom_begin("stsd");
    put_zeros(8); /* version/flags + entry count */
    if(alac) {
        atom_begin("alac");
        put_zeros(28); /* sample entry fields */
        atom_begin("alac"); /* codec config */
        put_zeros(24);
        put_be32(44100); /* sample rate */
        atom_end();
        atom_end();
    } else {
        atom_begin("mp4a");
        put_zeros(28);
        atom_begin("esds");
        put_zeros(4); /* version/flags */
        put_u8(3);    /* ES_DescrTag */
        put_u8(22);   /* length */
        put_zeros(3);
        put_u8(4);    /* DecoderConfigDescrTag */
        put_u8(17);   /* length */
        put_zeros(13);
        put_u8(5);    /* DecSpecificInfoTag */
        put_u8(2);    /* length */
        put_be16(0x1210); /* AAC LC, 44100 Hz, stereo */
        atom_end();
        atom_end();
    }
    atom_end(); /* stsd */
    atom_begin("stts");
    put_zeros(4);
    put_be32(1);               /* entry count */
    put_be32(alac ? 10 : 100); /* frame count */
    put_be32(alac ? 4096 : 1024);
    atom_end();
    atom_end(); /* stbl */
    atom_end(); /* minf */
    atom_end(); /* mdia */
    atom_end(); /* trak */
    atom_end(); /* moov */

    atom_begin("mdat");
    put_zeros(100);
    atom_end();

    write_file(name);
}

static void build_wav_id3(void)
{
    size_t riff_size_pos;
    size_t chunk_size_pos;

    put_str("RIFF");
    riff_size_pos = buf_len;
    put_zeros(4);
    put_str("WAVE");

    put_str("fmt ");
    put_le32(16);
    put_le16(1);     /* PCM */
    put_le16(2);     /* channels */
    put_le32(44100);
    put_le32(44100 * 4);
    put_le16(4);
    put_le16(16);

    /* LIST INFO title; the id3 chunk must win over it. */
    put_str("LIST");
    chunk_size_pos = buf_len;
    put_zeros(4);
    put_str("INFO");
    put_str("INAM");
    put_le32(10);
    put_bytes("ListTitle", 10); /* includes NUL */
    patch_le32(chunk_size_pos, buf_len - chunk_size_pos - 4);

    put_str("data");
    put_le32(8);
    put_zeros(8);

    put_str("id3 ");
    chunk_size_pos = buf_len;
    put_zeros(4);
    put_id3_tag("WavId3Title");
    if((buf_len - chunk_size_pos - 4) & 1)
        put_u8(0);
    patch_le32(chunk_size_pos, buf_len - chunk_size_pos - 4);

    patch_le32(riff_size_pos, buf_len - 8);
    write_file("song.wav");
}

static void put_aiff_comm(int aifc)
{
    put_str("COMM");
    put_be32(aifc ? 24 : 18);
    put_be16(2);     /* channels */
    put_be32(44100); /* sample frames */
    put_be16(16);    /* sample size */
    /* 80-bit float 44100 */
    put_bytes("\x40\x0e\xac\x44\x00\x00\x00\x00\x00\x00", 10);
    if(aifc) {
        put_str("sowt"); /* little-endian PCM */
        put_zeros(2);   /* empty compression name + pad */
    }
}

static void build_aiff_id3(void)
{
    size_t form_size_pos;
    size_t chunk_size_pos;

    put_str("FORM");
    form_size_pos = buf_len;
    put_zeros(4);
    put_str("AIFF");
    put_aiff_comm(0);

    /* ID3 chunk before SSND: the usual tagger layout. */
    put_str("ID3 ");
    chunk_size_pos = buf_len;
    put_zeros(4);
    put_id3_tag("AiffId3Title");
    if((buf_len - chunk_size_pos - 4) & 1)
        put_u8(0);
    patch_be32(chunk_size_pos, buf_len - chunk_size_pos - 4);

    put_str("SSND");
    put_be32(8 + 8);
    put_be32(0); /* offset */
    put_be32(0); /* block size */
    put_zeros(8);

    patch_be32(form_size_pos, buf_len - 8);
    write_file("song.aiff");
}

static void build_aifc_sowt(void)
{
    size_t form_size_pos;

    put_str("FORM");
    form_size_pos = buf_len;
    put_zeros(4);
    put_str("AIFC");
    put_str("FVER");
    put_be32(4);
    put_be32(0xa2805140);
    put_str("NAME");
    put_be32(10);
    put_bytes("AifcTitle", 10); /* includes NUL */
    put_aiff_comm(1);
    put_str("SSND");
    put_be32(8 + 8);
    put_be32(0);
    put_be32(0);
    put_zeros(8);

    patch_be32(form_size_pos, buf_len - 8);
    write_file("song.aifc");
}

static bool metadata_for(const char *path, struct mp3entry *id3)
{
    memset(id3, 0, sizeof(*id3));
    return get_metadata(id3, -1, path);
}

int main(int argc, char **argv)
{
    struct mp3entry id3;

    if(argc > 1 && chdir(argv[1]) != 0) {
        printf("FAIL: cannot chdir to %s\n", argv[1]);
        return 1;
    }

    /* Extension probing: lossless formats must be recognised,
     * formats without a decoder must not be promised. */
    CHECK(probe_file_format("/x.flac") == AFMT_FLAC);
    CHECK(probe_file_format("/x.FLAC") == AFMT_FLAC);
    CHECK(probe_file_format("/x.m4a") == AFMT_MP4_ALAC);
    CHECK(probe_file_format("/x.m4r") == AFMT_MP4_ALAC);
    CHECK(probe_file_format("/x.wav") == AFMT_PCM_WAV);
    CHECK(probe_file_format("/x.aiff") == AFMT_AIFF);
    CHECK(probe_file_format("/x.aif") == AFMT_AIFF);
    CHECK(probe_file_format("/x.aifc") == AFMT_AIFF);
    CHECK(probe_file_format("/x.ape") == AFMT_APE);
    CHECK(probe_file_format("/x.mac") == AFMT_APE);
    CHECK(probe_file_format("/x.wv") == AFMT_WAVPACK);
    CHECK(probe_file_format("/x.tta") == AFMT_TTA);
    CHECK(probe_file_format("/x.shn") == AFMT_SHN);
    CHECK(probe_file_format("/x.mp3") == AFMT_MPA_L3);
    CHECK(probe_file_format("/x.dsf") == AFMT_UNKNOWN);
    CHECK(probe_file_format("/x.caf") == AFMT_UNKNOWN);
    CHECK(probe_file_format("/x.mka") == AFMT_UNKNOWN);

    build_flac("song.flac", 0);
    CHECK(metadata_for("/song.flac", &id3));
    CHECK(id3.codectype == AFMT_FLAC);
    CHECK(id3.title != NULL && strcmp(id3.title, "FlacTitle") == 0);
    CHECK(id3.artist != NULL &&
          strcmp(id3.artist, "FlacArtist") == 0);
    CHECK(id3.frequency == 44100);
    CHECK(id3.length == 2000);
    CHECK(id3.has_embedded_albumart);
    CHECK(id3.albumart.type == AA_TYPE_JPG);
    CHECK(id3.albumart.size == (long)sizeof(jpeg_bytes));

    /* Picture header longer than the 260-byte read buffer:
     * metadata must still parse, cover safely skipped. */
    build_flac("longpic.flac", 300);
    CHECK(metadata_for("/longpic.flac", &id3));
    CHECK(id3.codectype == AFMT_FLAC);
    CHECK(!id3.has_embedded_albumart);

    build_mp4("song_alac.m4a", 1);
    CHECK(metadata_for("/song_alac.m4a", &id3));
    CHECK(id3.codectype == AFMT_MP4_ALAC);
    CHECK(id3.frequency == 44100);
    CHECK(!id3.has_video);

    build_mp4("song_aac.m4a", 0);
    CHECK(metadata_for("/song_aac.m4a", &id3));
    CHECK(id3.codectype == AFMT_MP4_AAC);
    CHECK(id3.frequency == 44100);

    /* Same container under the ringtone extension. */
    build_mp4("ring.m4r", 1);
    CHECK(metadata_for("/ring.m4r", &id3));
    CHECK(id3.codectype == AFMT_MP4_ALAC);

    build_wav_id3();
    CHECK(metadata_for("/song.wav", &id3));
    CHECK(id3.codectype == AFMT_PCM_WAV);
    CHECK(id3.title != NULL &&
          strcmp(id3.title, "WavId3Title") == 0);
    CHECK(id3.has_embedded_albumart);
    CHECK(id3.albumart.type == AA_TYPE_JPG);
    CHECK(id3.albumart.size == (long)sizeof(jpeg_bytes));

    build_aiff_id3();
    CHECK(metadata_for("/song.aiff", &id3));
    CHECK(id3.codectype == AFMT_AIFF);
    CHECK(id3.title != NULL &&
          strcmp(id3.title, "AiffId3Title") == 0);
    CHECK(id3.frequency == 44100);
    CHECK(id3.has_embedded_albumart);
    CHECK(id3.albumart.size == (long)sizeof(jpeg_bytes));

    build_aifc_sowt();
    CHECK(metadata_for("/song.aifc", &id3));
    CHECK(id3.codectype == AFMT_AIFF);
    CHECK(id3.title != NULL &&
          strcmp(id3.title, "AifcTitle") == 0);
    CHECK(id3.frequency == 44100);
    CHECK(id3.length == 1000);

    if(failures == 0)
        printf("Lossless metadata tests passed\n");
    return failures != 0;
}
