/* scorebias.c: the wake word's score with this Echo's own sound taken out (issue #395) */
#include "scorebias.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } else { printf("ok   "); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* the writer runs on a thread of its own: wait for the line that has learnt N wake words or more */
static int read_file(const char *path, int n, char *line, size_t cap)
{
    for (int i = 0; i < 300; i++) {
        FILE *f = fopen(path, "r"); int got = 0;
        if (f) { got = fgets(line, (int)cap, f) != NULL; fclose(f); }
        char name[8]; long db; int k;
        if (got && sscanf(line, "%7s %ld %d", name, &db, &k) == 3 && k >= n) return 1;
        usleep(10000);
    }
    return 0;
}

int main(void)
{
    char dir[] = "/tmp/scorebias.XXXXXX", path[600], line[64] = ""; int heard, s;
    if (!mkdtemp(dir)) return 1;
    setenv("HASSMIC_SCOREBIAS_SAVE_MS", "20", 1);
    snprintf(path, sizeof path, "%s/score_quiet", dir);
    scorebias_load(path);

    /* nothing learnt: the score as heard, also over music */
    s = scorebias_score(SB_AFE, 1000000, 99999, 1, &heard);
    CHECK(s == heard && heard == 1000, "no quiet room yet: as heard (%d, %d)", s, heard);

    /* the quiet room learnt from wake words without our sound (ambient 9999: 40 dB) */
    for (int i = 0; i < SB_LEARN_N; i++) scorebias_score(SB_AFE, 1000000, 9999, 0, NULL);
    s = scorebias_score(SB_AFE, 1000000, 999999, 0, &heard);
    CHECK(s == heard, "not playing: always as heard (%d)", s);
    /* that loud one moved it SB_UP of 20 dB = 1 dB; quiet ones bring it back */
    for (int i = 0; i < 3; i++) scorebias_score(SB_AFE, 1000000, 9999, 0, NULL);

    /* music: 90000 of the room's 99999 is ours.  The voice as heard has it too: taken out of both, capped */
    s = scorebias_score(SB_AFE, 1090000, 99999, 1, &heard);
    CHECK(heard == 1037 && s == heard + SB_CAP, "the talker close, music loud: %d from %d (+%d at most)", s, heard, SB_CAP);
    /* less taken back where less was lost: the room 3 dB over its quiet, the voice well over it */
    s = scorebias_score(SB_AFE, 1000000, 19999, 1, &heard);
    CHECK(s > heard + 100 && s < heard + SB_CAP, "quieter music: %d from %d", s, heard);

    /* barely heard: the voice under SB_MIN_HEARD over the music: as heard, never lower */
    s = scorebias_score(SB_AFE, 95000, 99999, 1, &heard);
    CHECK(s == heard, "barely heard over its music: as heard (%d)", s);
    s = scorebias_score(SB_AFE, 120000, 99999, 1, &heard);
    CHECK(s == heard, "0.8 dB over its music: as heard (%d), its ups and downs are no voice", s);
    /* the voice window 1.5 times the music or less: nothing left of a voice once the margin is taken out */
    s = scorebias_score(SB_AFE, 1.5e7, 1e7, 1, &heard);
    CHECK(s == heard, "the voice window 1.5x music 30 dB above the quiet room: as heard (%d)", s);
    /* twice the music: a talker as loud as that music, far over the quiet room: up by the cap */
    s = scorebias_score(SB_AFE, 2.1e7, 1e7, 1, &heard);
    CHECK(s == heard + SB_CAP, "a talker as loud as loud music: %d from %d", s, heard);

    /* quiet music: the room barely over its quiet, the score barely moves */
    s = scorebias_score(SB_AFE, 1001000, 11000, 1, &heard);
    CHECK(s - heard < 100, "quiet music: %d from %d", s, heard);

    /* a reading of nothing is not learnt; one far under moves the quiet room 3 dB at most */
    scorebias_score(SB_AFE, 1000000, 0, 0, NULL);
    s = scorebias_score(SB_AFE, 1000000, 19999, 1, &heard);
    int before = s;
    scorebias_score(SB_AFE, 1000000, 9, 0, NULL);               /* 30 dB under */
    s = scorebias_score(SB_AFE, 1000000, 19999, 1, &heard);
    CHECK(before < heard + SB_CAP && s <= heard + SB_CAP && s - before <= 310, "an ambient of 0 not learnt, one 30 dB under: 3 dB at most (%d -> %d)", before, s);

    /* the sources apart: nothing learnt for the mic stream yet */
    s = scorebias_score(SB_RING, 1090000, 99999, 1, &heard);
    CHECK(s == heard, "the mic stream's quiet room is its own (%d)", s);

    /* written by a thread of its own, read back at a restart */
    CHECK(read_file(path, 8, line, sizeof line) && line[0] == 'a' && line[1] == 'f' && line[2] == 'e', "the file has every wake word: %s", line);
    /* lines that are no line: left alone */
    FILE *bad = fopen(path, "a");
    fputs("afe 99999999999999999999999 5\nafe 4000\nafe 4000 5 x\nafex 1000 5\nring -3000 5\n", bad); fclose(bad);
    scorebias_load(path);
    s = scorebias_score(SB_AFE, 1090000, 99999, 1, &heard);
    CHECK(s > heard, "read back from the file: %d from %d", s, heard);
    s = scorebias_score(SB_RING, 1090000, 99999, 1, &heard);
    CHECK(s == heard, "malformed lines not taken (%d)", s);
    /* a FIFO in its place: not waited for, nothing read */
    unlink(path);
    CHECK(mkfifo(path, 0600) == 0, "a FIFO as the file");
    scorebias_load(path);
    CHECK(1, "a FIFO as the file: loaded without waiting");
    unlink(path); rmdir(dir);
    return fails ? 1 : 0;
}
