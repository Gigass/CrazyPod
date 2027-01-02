#include <assert.h>
#include <string.h>

#include "features/books/crazypod_books_text.h"

#define INDENT "\xe3\x80\x80\xe3\x80\x80"

static void test_chapter_number(void)
{
    assert(crazypod_books_text_chapter_number(
               0, 4u * 1024u * 1024u) == 1);
    assert(crazypod_books_text_chapter_number(
               4u * 1024u * 1024u + 123u,
               4u * 1024u * 1024u) == 2);
    assert(crazypod_books_text_chapter_number(
               11u * 4u * 1024u * 1024u,
               4u * 1024u * 1024u) == 12);
    assert(crazypod_books_text_chapter_number(99, 0) == 1);
}

static void test_visual_lines(void)
{
    bool exact = false;

    assert(crazypod_books_text_visual_lines(
               "", 0, 1, &exact) == 0 && exact);
    assert(crazypod_books_text_visual_lines(
               INDENT "abc", strlen(INDENT "abc"),
               1, &exact) == 1 && !exact);
    /* Two paragraphs and the blank line between. */
    assert(crazypod_books_text_visual_lines(
               INDENT "\xe7\x94\xb2\n\n",
               strlen(INDENT "\xe7\x94\xb2\n\n"),
               1, &exact) == 2 && exact);
}

static void test_heading_at_page_top(void)
{
    struct crazypod_book_heading heading;
    const char *text =
        "\xe7\xac\xac\xe4\xb8\x83\xe7\xab\xa0 "
        "\xe5\x88\x86\xe9\x99\xa2\xe5\xb8\xbd\n"
        INDENT "\xe6\xad\xa3\xe6\x96\x87\xe3\x80\x82";

    assert(crazypod_books_text_find_heading(
        text, 1, &heading));
    assert(heading.present);
    assert(heading.start == 0);
    assert(heading.lines_before == 0);
    assert(!heading.blank_before);
    assert(strncmp(text + heading.start,
                   "\xe7\xac\xac\xe4\xb8\x83\xe7\xab\xa0",
                   9) == 0);
}

static void test_heading_mid_page(void)
{
    struct crazypod_book_heading heading;
    const char *text =
        INDENT "\xe4\xb8\x8a\xe4\xb8\x80\xe7\xab\xa0"
        "\xe6\x9c\xab\xe5\xb0\xbe\xe3\x80\x82\n\n"
        "\xe7\xac\xac\xe5\x85\xab\xe7\xab\xa0 "
        "\xe9\xad\x94\xe8\x8d\xaf\xe8\xaf\xbe\n"
        INDENT "\xe6\x96\xb0\xe7\xab\xa0\xe6\xad\xa3"
        "\xe6\x96\x87\xe3\x80\x82";

    assert(crazypod_books_text_find_heading(
        text, 1, &heading));
    assert(heading.blank_before);
    /* Paragraph line plus the blank line. */
    assert(heading.lines_before == 2);
}

static void test_no_heading_in_body(void)
{
    struct crazypod_book_heading heading;
    const char *text =
        INDENT "\xe6\xad\xa3\xe6\x96\x87\xe7\xac\xac"
        "\xe4\xb8\x80\xe6\xae\xb5\xe3\x80\x82\n"
        INDENT "\xe6\xad\xa3\xe6\x96\x87\xe7\xac\xac"
        "\xe4\xba\x8c\xe6\xae\xb5\xe3\x80\x82";

    assert(!crazypod_books_text_find_heading(
        text, 1, &heading));
    assert(!heading.present);
}

static void test_caption_length(void)
{
    const char *caption =
        "\xe5\x9b\xbe\xe6\xb3\xa8\xef\xbc\x9a"
        "\xe6\xa8\xaa\xe5\xb9\x85 1440x525\n"
        INDENT "\xe6\xad\xa3\xe6\x96\x87\xe3\x80\x82";
    const char *body =
        INDENT "\xe6\xad\xa3\xe6\x96\x87\xe3\x80\x82\n"
        INDENT "\xe4\xb8\x8b\xe4\xb8\x80\xe6\xae\xb5"
        "\xe3\x80\x82";

    assert(crazypod_books_text_caption_length(caption) ==
           strlen("\xe5\x9b\xbe\xe6\xb3\xa8\xef\xbc\x9a"
                  "\xe6\xa8\xaa\xe5\xb9\x85 1440x525"));
    /* Extraction leaves a break before the caption. */
    assert(crazypod_books_text_caption_length(
               "\n\n\xe5\x9b\xbe\xe6\xb3\xa8\n"
               INDENT "\xe6\xad\xa3\xe6\x96\x87") ==
           strlen("\n\n\xe5\x9b\xbe\xe6\xb3\xa8"));
    assert(crazypod_books_text_caption_length(body) == 0);
    assert(crazypod_books_text_caption_length("") == 0);
}

static void test_split_and_caption(void)
{
    struct crazypod_book_heading heading;
    char before[128];
    char title[80];
    char after[128];
    const char *text =
        "\xe7\xac\xac\xe4\xb8\x83\xe7\xab\xa0 "
        "\xe5\x88\x86\xe9\x99\xa2\xe5\xb8\xbd\n"
        INDENT "\xe6\xad\xa3\xe6\x96\x87\xe3\x80\x82";
    const char *caption =
        "\xe5\x9b\xbe\xe6\xb3\xa8\xef\xbc\x9a"
        "\xe6\xa8\xaa\xe5\xb9\x85\n"
        INDENT "\xe6\xad\xa3\xe6\x96\x87\xe3\x80\x82";

    assert(crazypod_books_text_split_heading(
        text, 1, before, sizeof(before),
        title, sizeof(title), after, sizeof(after),
        &heading));
    assert(before[0] == '\0');
    assert(strstr(title, "\xe5\x88\x86\xe9\x99\xa2") != NULL);
    assert(strncmp(after, INDENT, 6) == 0);
    assert(crazypod_books_text_is_blank("\n \n"));
    assert(!crazypod_books_text_is_blank(after));

    /* 82% of 0x25 over 0xF8 is 0x4A: a deep gray,
     * darker than a 60% secondary gray (0x7A). */
    assert(crazypod_books_text_caption_color(
               0x252525, 0xF8F8F4) == 0x4A4A4A);
    {
        char cap[128];
        char rest[128];
        int blanks = -1;

        assert(crazypod_books_text_split_caption(
            caption, cap, sizeof(cap),
            rest, sizeof(rest), &blanks));
        assert(blanks == 0);
        assert(strstr(cap, "\xe6\xa8\xaa\xe5\xb9\x85")
               != NULL);
        assert(strncmp(rest, INDENT, 6) == 0);
        assert(crazypod_books_text_split_caption(
            "\n\n" "\xe5\x9b\xbe\xe6\xb3\xa8\n"
            INDENT "body",
            cap, sizeof(cap), rest, sizeof(rest),
            &blanks));
        assert(blanks == 2);
        assert(!crazypod_books_text_split_caption(
            INDENT "body", cap, sizeof(cap),
            rest, sizeof(rest), &blanks));
    }
}

int main(void)
{
    test_chapter_number();
    test_visual_lines();
    test_heading_at_page_top();
    test_heading_mid_page();
    test_no_heading_in_body();
    test_caption_length();
    test_split_and_caption();
    return 0;
}
