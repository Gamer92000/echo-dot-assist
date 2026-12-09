#ifndef HASSMIC_NATIVE_ALARM_H
#define HASSMIC_NATIVE_ALARM_H
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

/* 0..100: explicit per-alarm override; 101: global alarm volume. */
#define NATIVE_ALARM_DEFAULT_VOLUME 101u
enum alarm_state { ALARM_IDLE, ALARM_QUEUED, ALARM_RINGING, ALARM_SNOOZED };
struct native_alarm {
    uint64_t id;
    char name[48], sound[48];
    unsigned hour, minute, weekdays, enabled, snooze_minutes, volume;
    int64_t last_day, snooze_until, target_day;
    enum alarm_state state;
};
struct native_alarms {
    struct native_alarm *items;
    size_t count;
    uint64_t next_id;
    int64_t pause_until_day;
};
static inline int native_alarm_valid(const struct native_alarm *a) {
    return a->hour < 24 && a->minute < 60 && a->weekdays <= 127 && a->enabled <= 1 && a->volume <= NATIVE_ALARM_DEFAULT_VOLUME &&
        a->snooze_minutes >= 1 && a->snooze_minutes <= 30 &&
        a->name[0] && memchr(a->name, 0, sizeof a->name) &&
        memchr(a->sound, 0, sizeof a->sound);
}
static inline int native_alarm_add(struct native_alarms *s, struct native_alarm a) {
    if (!native_alarm_valid(&a) || !s->next_id || s->next_id == UINT64_MAX ||
        s->count >= SIZE_MAX / sizeof a) return -1;
    void *p = realloc(s->items, (s->count + 1) * sizeof a);
    if (!p) return -1;
    s->items = p;
    a.id = s->next_id++;
    a.last_day = -1;
    a.state = ALARM_IDLE;
    a.snooze_until = 0;
    s->items[s->count++] = a;
    return 0;
}
/* Zero target_day denotes a legacy or not-yet-anchored one-shot. */
static inline int64_t native_alarm_target(const struct native_alarm *a, int64_t local) {
    return local/86400 + (local%86400/60 > a->hour*60+a->minute);
}
static inline void native_alarm_tick(struct native_alarms *s, int clock_valid,
                                     int64_t local, int64_t monotonic) {
    for (size_t i = 0; i < s->count; ++i) {
        struct native_alarm *a = &s->items[i];
        /* A consumed one-shot may still ring or snooze until dismissed. */
        if (!a->enabled && (a->weekdays || a->state == ALARM_IDLE)) { a->state = ALARM_IDLE; continue; }
        if (a->state == ALARM_SNOOZED && monotonic >= 0 &&
            monotonic >= a->snooze_until) a->state = ALARM_QUEUED;
        if (!clock_valid || local < 0) continue;
        int64_t day = local / 86400;
        if (!a->weekdays && a->enabled) {
            if (!a->target_day) a->target_day=native_alarm_target(a,local);
            if (day>a->target_day || (day==a->target_day && local%86400/60>a->hour*60+a->minute)) {
                a->enabled=0; a->last_day=day; continue;
            }
            if(day!=a->target_day)continue;
        }
        if (day >= s->pause_until_day && a->enabled && day > a->last_day && (!a->weekdays || (a->weekdays & (1u << ((day + 4) % 7)))) &&
            local % 86400 / 60 == a->hour * 60 + a->minute) {
            a->last_day = day;
            if (!a->weekdays) a->enabled = 0;
            if (a->state == ALARM_IDLE) a->state = ALARM_QUEUED;
        }
    }
}
static inline struct native_alarm *native_alarm_next(struct native_alarms *s) {
    for (size_t i = 0; i < s->count; ++i)
        if (s->items[i].state == ALARM_RINGING) return NULL;
    for (size_t i = 0; i < s->count; ++i)
        if (s->items[i].state == ALARM_QUEUED) return &s->items[i];
    return NULL;
}
static inline void native_alarm_snooze(struct native_alarm *a, int64_t now) {
    if (a->state == ALARM_RINGING && now >= 0 && now <= INT64_MAX - 1800) {
        a->snooze_until = now + 60 * a->snooze_minutes;
        a->state = ALARM_SNOOZED;
    }
}
#endif
