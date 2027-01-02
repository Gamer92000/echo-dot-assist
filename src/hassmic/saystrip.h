/* Removing appended system data from a transcript before the Echo matches its own commands (issue #467).
 *
 * Home Assistant's speech-to-text can add text before "stop", "hang up" or "answer": a speaker-recognition proxy, for
 * example, appends "[Recognized speaker: Johannes (role: Admin), confidence 81.5%.]" after what was said.  The owner
 * gives a POSIX extended regular expression whose matches are removed from the transcript before core_transcript()
 * folds and compares it; what Home Assistant is sent and what the screen shows stay as they came.
 * The setting is transcript_strip (settings.c, the page's Voice › Requests card); empty: nothing removed. */
#ifndef SAYSTRIP_H
#define SAYSTRIP_H
#include <stddef.h>

/* bytes in the pattern: 17 for "transcript_strip=" and this fit SETTINGS_LINE_MAX (200) in state/config */
#define SAYSTRIP_MAX 120

/* Lock held (settings changes, and core_transcript for apply): PAT is an extended regular expression (POSIX, as
 * regcomp REG_EXTENDED) whose matches are removed; empty removes nothing.  Control characters are refused so the
 * value fits a state/config line and JSON.  Returns 0, or -1 with ERR saying why. */
int saystrip_set(const char *pat, char *err, size_t cap);
/* Lock held: the pattern ("" when none) */
const char *saystrip_get(void);
/* Lock held: IN with every match of the pattern removed into OUT (CAP bytes, NUL-terminated).  Returns 1 when a
 * pattern is set (OUT holds the stripped copy, equal to IN when nothing matched); 0 when none (OUT untouched). */
int saystrip_apply(const char *in, char *out, size_t cap);
#endif
