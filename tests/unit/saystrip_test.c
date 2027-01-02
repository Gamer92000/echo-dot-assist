/* saystrip.c: the transcript pattern of issue #467 (a speaker proxy's "[Recognized speaker: ...]" after "Answer") */
#include <stdio.h>
#include <string.h>
#include "saystrip.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } else { printf("ok   "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static const char *strip(const char *in)
{
    static char b[512];
    return saystrip_apply(in, b, sizeof b) ? b : in;
}

int main(void)
{
    char e[160], b[512];
    /* no pattern: the transcript goes through untouched, and apply says so */
    CHECK(saystrip_set("", e, sizeof e) == 0 && !saystrip_apply("Answer.", b, sizeof b), "no pattern: nothing applied");

    /* issue #467's own example: a speaker-recognition proxy's note after the word the Echo compares */
    CHECK(saystrip_set(" \\[(Recognized|Speaker not recognized.).*", e, sizeof e) == 0, "the issue's pattern is taken: %s", e);
    CHECK(!strcmp(strip("Answer [Recognized speaker: Johannes (role: Admin), confidence 81.5%.]"), "Answer"),
          "the note after \"Answer\" is removed, the word is left: '%s'", strip("Answer [Recognized speaker: Johannes (role: Admin), confidence 81.5%.]"));
    CHECK(!strcmp(strip("Stop [Speaker not recognized.]"), "Stop"), "the other branch too");
    CHECK(!strcmp(strip("turn on the light"), "turn on the light"), "a request without a match is unchanged");
    CHECK(!strcmp(strip("Answer"), "Answer"), "and one without the note stays \"Answer\"");

    /* several matches, and one at the start: everything the pattern matches goes */
    CHECK(saystrip_set("\\[[^]]*\\]", e, sizeof e) == 0, "a bracketed-note pattern");
    CHECK(!strcmp(strip("Answer [one] and [two]"), "Answer  and "), "every match goes: '%s'", strip("Answer [one] and [two]"));
    CHECK(!strcmp(strip("[start] Answer"), " Answer"), "at the start too");
    CHECK(!strcmp(strip("[unclosed"), "[unclosed"), "no match when the bracket never closes");

    /* anchors: ^ matches the start of the transcript, not the start of what is left after a match */
    CHECK(saystrip_set("^Answer ", e, sizeof e) == 0, "an anchored pattern");
    CHECK(!strcmp(strip("Answer Answer "), "Answer "), "^ only at the transcript's own start: '%s'", strip("Answer Answer "));

    /* an empty match cannot loop for ever: one character kept between matches */
    CHECK(saystrip_set("x*", e, sizeof e) == 0, "a pattern that matches nothing");
    CHECK(!strcmp(strip("abc"), "abc"), "an empty match keeps the text: '%s'", strip("abc"));
    CHECK(!strcmp(strip("axxb"), "ab"), "and a real one still removes what it matched: '%s'", strip("axxb"));
    CHECK(saystrip_set("$", e, sizeof e) == 0 && !strcmp(strip("abc"), "abc"), "an empty match at the end keeps the text: '%s'", strip("abc"));

    /* the output is cut to the buffer, never past it */
    CHECK(saystrip_set("z", e, sizeof e) == 0 && saystrip_apply("abcdef", b, 4) && !strcmp(b, "abc") && strlen(b) == 3, "a short buffer: NUL-terminated and cut: '%s'", b);

    /* refusals, with the pattern kept as it was */
    CHECK(saystrip_set("\\[[^]]*\\]", e, sizeof e) == 0, "(a pattern to keep)");
    CHECK(saystrip_set("[unclosed", e, sizeof e) == -1 && e[0], "an invalid pattern is refused: %s", e);
    CHECK(!strcmp(saystrip_get(), "\\[[^]]*\\]"), "and the old one stays");
    CHECK(saystrip_set("a\nb", e, sizeof e) == -1 && strstr(e, "control"), "a control character is refused: %s", e);
    { char big[SAYSTRIP_MAX + 2]; memset(big, 'a', sizeof big - 1); big[sizeof big - 1] = 0;
      CHECK(saystrip_set(big, e, sizeof e) == -1 && strstr(e, "characters"), "too long is refused: %s", e); }
    CHECK(saystrip_set("", e, sizeof e) == 0 && !saystrip_apply("Answer", b, sizeof b) && !strcmp(saystrip_get(), ""), "cleared: nothing applied any more");
    printf("%s\n", fails ? "FAILED" : "all passed");
    return fails != 0;
}
