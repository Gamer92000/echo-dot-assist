/* wake.h: the engine the model names, per slot (a plugin's: wake_open returns once it is asked for, plugin.c).  Engine hints (wake_property) always reach the vendor engine, which
 * keeps them for when it opens next (microWakeWord has none: its cutoff is fixed per model). */
#include "wake.h"
#include <string.h>

static const struct wake_engine *cur[WAKE_SLOTS];  /* NULL: the slot is closed */
static uint64_t fed;                    /* samples through wake_feed since start, whichever engine: main.c's ring counts so */
static wake_miss_cb miss_cb;

int wake_is_mww(const char *model)
{
    size_t n = model ? strlen(model) : 0;
    return n > 5 && !strcmp(model + n - 5, ".json");
}

int wake_is_plugin(const char *model) { return model && !strncmp(model, "plugin:", 7); }
int wake_is_vendor(const char *model) { return !wake_is_mww(model) && !wake_is_plugin(model); }

int wake_open(int slot, const char *model, wake_cb cb)
{
    if (slot < 0 || slot >= WAKE_SLOTS) return -1;
    wake_close(slot);
    const struct wake_engine *e = wake_is_plugin(model) ? &wake_plugin : wake_is_mww(model) ? &wake_mww : &wake_vendor;
    if (e->open(slot, model, cb)) return -1;
    cur[slot] = e;
    return 0;
}

void wake_feed(const int16_t *samples, size_t count)
{
    for (int i = 0; i < WAKE_SLOTS; i++) if (cur[i]) cur[i]->feed(i, samples, count);
    fed += count;
}

void wake_on_miss(wake_miss_cb cb) { miss_cb = cb; }
void wake_near_miss(int slot, const char *keyword, uint64_t end) { if (miss_cb) miss_cb(slot, keyword, end); }

uint64_t wake_fed(void) { return fed; }
void wake_reset(void) { for (int i = 0; i < WAKE_SLOTS; i++) { const struct wake_engine *e = cur[i]; if (e && e->reset) e->reset(i); } }
void wake_property(const char *name, int value) { wake_vendor.property(name, value); }

void wake_close(int slot)
{
    for (int i = 0; i < WAKE_SLOTS; i++)
        if ((slot < 0 || i == slot) && cur[i]) { cur[i]->close(i); cur[i] = NULL; }
}

int wake_kw_score(int slot, float *score)
{
    const struct wake_engine *e = slot >= 0 && slot < WAKE_SLOTS ? cur[slot] : NULL;
    return e && e->score ? e->score(slot, score) : 0;
}
