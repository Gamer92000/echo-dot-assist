/* wyoming_tts.c: a streamed text cut into sentences (wytts_sentence) as Home Assistant's chunks bring it, and the JSON
 * text of a chunk.  The server itself runs in tests/fake_ha_own_voice.py */
#include "wyoming_tts.h"
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* what wyoming_tts.c calls elsewhere: never reached here */
int core_reply_claim(void) { return 0; }
int core_reply_part(const char *t) { (void)t; return -1; }
void core_reply_final(void) {}
int core_ha_peers(uint32_t *a, int max) { (void)a; (void)max; return 0; }
void log_private(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); fputc('\n', stderr); }

static int fails;

/* TEXT fed in pieces of STEP bytes (0: at once), then its end: the sentences, joined by '|' */
static void check(const char *text, size_t step, const char *want)
{
    char buf[1024] = "", got[1024] = ""; size_t n = 0, len = strlen(text), fed = 0;
    while (fed < len || fed == len) {
        size_t k = step ? step : len; if (k > len - fed) k = len - fed;
        memcpy(buf + n, text + fed, k); n += k; fed += k;
        int final = fed == len;
        for (size_t e; n && (e = wytts_sentence(buf, n, final)); ) {
            if (*got) strcat(got, "|");
            strncat(got, buf, e);
            memmove(buf, buf + e, n - e); n -= e;
        }
        if (final) break;
    }
    if (strcmp(got, want)) { printf("FAIL [%s] step %zu\n  got  \"%s\"\n  want \"%s\"\n", text, step, got, want); fails++; }
}

int main(void)
{
    for (size_t step = 0; step < 5; step++) {               /* the same, however the chunks fall */
        check("Hello there. How are you?", step, "Hello there.| How are you?");
        check("Dr. Smith went to the U.S. on 3. November. Then left", step, "Dr. Smith went to the U.S. on 3. November.| Then left");
        check("It costs 3.5 euros! Really?\" Yes.", step, "It costs 3.5 euros!| Really?\"| Yes.");
        check("Line one\nLine two", step, "Line one\n|Line two");
        check("He said \xe2\x80\x9cGo.\xe2\x80\x9d Then", step, "He said \xe2\x80\x9cGo.\xe2\x80\x9d| Then");
        check("It was founded in 1998. It grew.", step, "It was founded in 1998.| It grew.");
        check("See example.com. Done", step, "See example.com.| Done");
        check("Wait... what?! Fine", step, "Wait...| what?!| Fine");
        check("e.g. this one", step, "e.g. this one");
    }
    /* a sentence must not end where the chunk does: "3." may be "3.5" */
    char b[] = "It is 3.";
    if (wytts_sentence(b, strlen(b), 0) != 0) { printf("FAIL a sentence ended at the chunk's end\n"); fails++; }
    /* no end for SENTENCE_MAX bytes: cut at a space */
    char longs[600]; memset(longs, 0, sizeof longs);
    for (int i = 0; i < 100; i++) strcat(longs, "word ");
    size_t e = wytts_sentence(longs, strlen(longs), 0);
    if (!e || e > 400 || longs[e - 1] != ' ') { printf("FAIL a long text was not cut at a space: %zu\n", e); fails++; }

    char out[64];
    if (wytts_json_text("{\"type\":\"synthesize-chunk\"}\n{\"text\": \"Gr\\u00fc\\u00dfe.\\nJa\"}", "text", out, sizeof out) ||
        strcmp(out, "Gr\xc3\xbc\xc3\x9f" "e.\nJa")) { printf("FAIL json text: \"%s\"\n", out); fails++; }
    /* a half of a surrogate pair without the other: U+FFFD, never the half's own (CESU) bytes, which are no UTF-8 */
    const struct { const char *json, *want; } sur[] = {
        { "{\"text\":\"a\\ud83d b\"}", "a\xef\xbf\xbd b" },                     /* a high half, then no low one */
        { "{\"text\":\"a\\ude00b\"}", "a\xef\xbf\xbd" "b" },                     /* a low half alone */
        { "{\"text\":\"\\ud83d\\ud83d\\ude00\"}", "\xef\xbf\xbd\xf0\x9f\x98\x80" },  /* a high half, then a pair */
        { "{\"text\":\"\\ud83d\"}", "\xef\xbf\xbd" },                             /* a high half at the end */
        { "{\"text\":\"\\ud83d\\u0041\"}", "\xef\xbf\xbd" "A" },                   /* a high half, then no half at all */
    };
    for (size_t i = 0; i < sizeof sur / sizeof *sur; i++)
        if (wytts_json_text(sur[i].json, "text", out, sizeof out) || strcmp(out, sur[i].want)) {
            printf("FAIL surrogate %zu: \"%s\"\n", i, out); fails++;
        }
    /* no space to cut at in SENTENCE_MAX bytes: the cut never splits a character, wherever the 400th byte falls in one */
    for (int lead = 0; lead < 4; lead++) for (int w = 2; w <= 4; w++) {
        static const char *const ch[] = { "", "", "\xc3\xbc", "\xe2\x82\xac", "\xf0\x9f\x98\x80" };
        char t[600] = ""; size_t n = 0;
        memset(t, 'x', (size_t)lead); n = (size_t)lead;
        while (n + (size_t)w < sizeof t - 1) { memcpy(t + n, ch[w], (size_t)w); n += (size_t)w; }
        t[n] = 0;
        size_t c = wytts_sentence(t, n, 0);
        int whole = c > 0 && c <= 400 && ((unsigned char)t[c] & 0xc0) != 0x80;
        if (!whole || c < 397) { printf("FAIL a cut of %d-byte characters after %d bytes at %zu\n", w, lead, c); fails++; }
    }
    /* raw UTF-8 in the JSON (the wyoming package's ensure_ascii=False), longer than the caller takes: no half of one */
    { char small[5];                                        /* room for 4 bytes: "ab" and two thirds of the euro */
      if (wytts_json_text("{\"text\":\"ab\xe2\x82\xac\xe2\x82\xac\"}", "text", small, sizeof small) || strcmp(small, "ab")) {
          printf("FAIL raw UTF-8 cut at the caller's size: \"%s\"\n", small); fails++; } }
    { char t[] = "ab\xe2\x82"; if (wytts_char_start(t, 4) != 2) { printf("FAIL a character without its end not cut off\n"); fails++; } }
    { char t[] = "ab\xe2\x82\xac"; if (wytts_char_start(t, 5) != 5) { printf("FAIL a whole character cut off\n"); fails++; } }
    printf(fails ? "wytts: %d failed\n" : "wytts: all good\n", fails);
    return fails != 0;
}
