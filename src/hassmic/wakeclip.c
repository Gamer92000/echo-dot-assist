/* Wake word clips (issue #356).  Someone who trains a wake word model of his own (microWakeWord's) wants the false
 * wakes as hard negatives, as the engine heard them.  Home Assistant's debug recordings have neither: its request
 * starts 1 s ahead of the word's end at the earliest (wake_word_in_request) and is the pipeline's audio after the gain
 * (micgain.c brings it to -26 dBFS), not the raw micAsr the engine is fed.  One false wake on a Dot 5 played back
 * through the same model got 0.37 against its cutoff 0.97 at any gain: the cause lay further back or in the unprocessed
 * signal.  main.c's ring is exactly what every engine was fed (ring_put and wake_feed take the same block), so a clip
 * is WAKECLIP_BEFORE_S of it before the word's end and WAKECLIP_AFTER_MS after: 7.5 s, 240 kB at 16 kHz.
 *
 * Off by default, not exported, no entity: it keeps up to 7 s of the room before every wake word, which may be a
 * conversation that has nothing to do with it.  Only on the Echo; the page's signed requests read it (web.c), plugins
 * never (nothing of theirs reads state/wakeclips).  Bounded by count and age, not by a day as the log's detail is
 * (settings.c settings_log_tick): false wakes are rare and come in everyday use, an evening's switch catches none; one
 * write of 240 kB per wake word is nothing next to a log line per request.  Nothing is written with less than 32 MB
 * left on the partition (as soundpack.c).
 *
 * Threads: marks from the engines' threads (Pryon's decoders, the plugin broker), the copy on the capture thread (the
 * ring is its own, and it never waits: issue #77), every write on the flash on the writer thread here, outcomes from
 * under core_lock (no flash there either).  mu guards the table and the queues, held for nothing that waits; io
 * orders the flash between the writer and the page's "delete all". */
#include "wakeclip.h"
#include "audio.h"
#include "clock.h"
#include "logread.h"
#include "statefile.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#define BEFORE ((uint64_t)CAP_RATE * WAKECLIP_BEFORE_S)
#define AFTER ((uint64_t)CAP_RATE * WAKECLIP_AFTER_MS / 1000)
#define FREE_MIN (32ull << 20)
#define OUTCOME_MS 120000       /* an outcome later than this after the word is another run's (none takes as long) */
#define PEND 4                  /* marks waiting for their end to reach the ring: two slots and a near miss each */
#define TABLE (WAKECLIP_MAX + PEND * 2)

struct clip {
    unsigned id; long long wall, mono;      /* wall: UTC s, 0 where the clock was not set */
    int kind, slot, written; uint64_t end; size_t n;      /* n: samples, kept here so that the list needs no disk */
    char outcome[24], word[64];
};
static struct clip table[TABLE];
static int nclips;
static unsigned next_id = 1;

struct job { unsigned id; int16_t *pcm; size_t n; };
static struct job jobs[PEND]; static int njobs;
static unsigned pend[PEND]; static atomic_int npend;     /* ids of clips whose audio is still to come */
static int dirty, enabled, started, said_full;
static unsigned gen;                        /* "delete all": a copy taken before it is not written */
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER, io = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake_up = PTHREAD_COND_INITIALIZER;

static const char *state_dir(void) { const char *e = getenv("HASSMIC_STATE"); return e ? e : "/data/local/hassmic/state"; }
static void dir_path(char *o, size_t cap) { snprintf(o, cap, "%s/wakeclips", state_dir()); }
static void wav_path(unsigned id, char *o, size_t cap) { snprintf(o, cap, "%s/wakeclips/%u.wav", state_dir(), id); }
static void index_path(char *o, size_t cap) { snprintf(o, cap, "%s/wakeclips/index", state_dir()); }
static long long mono_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }
static long long wall_now(void) { return clock_synced() ? (long long)time(NULL) : 0; }

static struct clip *find(unsigned id) { for (int i = 0; i < nclips; i++) if (table[i].id == id) return &table[i]; return NULL; }
static void drop_at(int i) { memmove(&table[i], &table[i + 1], (size_t)(nclips - i - 1) * sizeof table[0]); nclips--; }
static void unpend(unsigned id)
{
    int n = atomic_load(&npend);
    for (int i = 0; i < n; i++) if (pend[i] == id) { pend[i] = pend[--n]; break; }
    atomic_store(&npend, n);
}

/* WAKECLIP_MAX, or fewer for tests (HASSMIC_WAKECLIP_MAX) */
static int clip_max(void)
{
    static int m;
    if (!m) { const char *e = getenv("HASSMIC_WAKECLIP_MAX"); int v = e ? atoi(e) : 0; m = v > 0 && v < WAKECLIP_MAX ? v : WAKECLIP_MAX; }
    return m;
}

/* mu held.  Clips on the flash past the count or the age: their ids into GONE (to unlink outside mu) */
static int prune(unsigned *gone, int cap)
{
    int n = 0, kept = 0; long long now = wall_now();
    for (int i = nclips - 1; i >= 0; i--) {             /* newest last in the table: counted from the newest */
        if (!table[i].written) continue;
        int old = now && table[i].wall && now - table[i].wall > (long long)WAKECLIP_DAYS * 86400;
        if (++kept > clip_max() || old) { if (n < cap) gone[n++] = table[i].id; drop_at(i); dirty = 1; }
    }
    return n;
}

static void sanitize(char *s) { for (; *s; s++) if ((unsigned char)*s < 32 || *s == 127) *s = ' '; }

/* io held.  The index as the table has it now (clips on the flash only) */
static void index_write(void)
{
    char p[320], *text; size_t cap = (size_t)TABLE * 160, n = 0;
    if (!(text = malloc(cap))) return;
    pthread_mutex_lock(&mu);
    for (int i = 0; i < nclips; i++) {
        const struct clip *c = &table[i];
        if (c->written) n += (size_t)snprintf(text + n, cap - n, "%u %lld %c %d %s %s\n", c->id, c->wall,
                                              c->kind == WAKECLIP_NEAR_MISS ? 'n' : 'd', c->slot, c->outcome, c->word);
    }
    dirty = 0;
    pthread_mutex_unlock(&mu);
    index_path(p, sizeof p);
    if (statefile_write(p, 0600, text, n)) fprintf(stderr, "wake clips: cannot write the index: %s\n", strerror(errno));
    free(text);
}

static int room_left(void)
{
    struct statvfs v; char p[320]; dir_path(p, sizeof p);
    return !statvfs(p, &v) && (unsigned long long)v.f_bavail * v.f_frsize >= FREE_MIN + 2 * (BEFORE + AFTER);
}

static int wav_write(unsigned id, const int16_t *pcm, size_t n)
{
    char p[320]; size_t bytes = 44 + n * 2; unsigned char *w = malloc(bytes); int r;
    if (!w) return -1;
    uint32_t v[] = { 36 + (uint32_t)n * 2, 16, 1 | 1u << 16, CAP_RATE, CAP_RATE * 2, 2 | 16u << 16, (uint32_t)n * 2 };
    memcpy(w, "RIFF", 4); memcpy(w + 4, &v[0], 4); memcpy(w + 8, "WAVEfmt ", 8); memcpy(w + 16, &v[1], 20);
    memcpy(w + 36, "data", 4); memcpy(w + 40, &v[6], 4); memcpy(w + 44, pcm, n * 2);     /* little-endian, every Echo and PC */
    wav_path(id, p, sizeof p);
    r = statefile_write(p, 0600, w, bytes);
    free(w);
    return r;
}

static void *writer(void *arg)
{
    (void)arg;
    for (int first = 1;; first = 0) {                   /* the first round prunes what the start found, at once */
        unsigned gone[TABLE]; int ngone = 0;
        struct job j = { 0 }; unsigned g;
        pthread_mutex_lock(&mu);
        if (!njobs && !dirty && !first) {                          /* an hour at most: clips grow too old while nothing happens */
            struct timespec t; clock_gettime(CLOCK_REALTIME, &t); t.tv_sec += 3600;
            pthread_cond_timedwait(&wake_up, &mu, &t);
        }
        if (njobs) { j = jobs[0]; memmove(jobs, jobs + 1, (size_t)--njobs * sizeof jobs[0]); }
        g = gen;
        pthread_mutex_unlock(&mu);

        pthread_mutex_lock(&io);
        if (j.pcm) {
            int ok = room_left(), wrote = ok && !wav_write(j.id, j.pcm, j.n);
            if (!ok && !said_full) { fprintf(stderr, "wake clips: less than 32 MB left on the partition, none kept\n"); said_full = 1; }
            if (ok) said_full = 0;
            if (ok && !wrote) fprintf(stderr, "wake clips: cannot write clip %u: %s\n", j.id, strerror(errno));
            pthread_mutex_lock(&mu);
            struct clip *c = find(j.id); int kept = wrote && c && g == gen;
            if (kept) { c->written = 1; c->n = j.n; dirty = 1; }
            else { if (c) drop_at((int)(c - table)); if (wrote) gone[ngone++] = j.id; }
            pthread_mutex_unlock(&mu);
            if (kept) LOGT(LOG_REQUESTS, "wake clip %u kept: %.1f s\n", j.id, j.n / (double)CAP_RATE);   /* (not under mu: the capture thread takes it) */
            free(j.pcm);
        }
        pthread_mutex_lock(&mu);
        ngone += prune(gone + ngone, TABLE - ngone);
        int write_index = dirty;
        pthread_mutex_unlock(&mu);
        if (write_index) index_write();                 /* before the files go: an index never names a clip not there */
        for (int i = 0; i < ngone; i++) { char p[320]; wav_path(gone[i], p, sizeof p); unlink(p); }
        pthread_mutex_unlock(&io);
    }
    return NULL;
}

/* The index read back, the files with it checked; what is neither (a clip written before its index line, a temp file
 * of a write cut by a reset) removed.  main(), before any other thread here */
void wakeclip_start(void)
{
    char p[320], line[256]; FILE *f; DIR *d; struct dirent *e; pthread_t t;
    dir_path(p, sizeof p);
    mkdir(p, 0700);
    index_path(p, sizeof p);
    int fd = open(p, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC); struct stat ist;
    f = NULL;
    if (fd >= 0 && (fstat(fd, &ist) || !S_ISREG(ist.st_mode) || !(f = fdopen(fd, "r")))) close(fd);
    if (f) {
        while (fgets(line, sizeof line, f) && nclips < TABLE) {         /* (the writer's first round keeps the newest) */
            struct clip c = { 0 }; char kind; int at = 0; struct stat st; char w[320];
            line[strcspn(line, "\n")] = 0;
            if (sscanf(line, "%u %lld %c %d %23s %n", &c.id, &c.wall, &kind, &c.slot, c.outcome, &at) < 5 || !at || !c.id) continue;
            snprintf(c.word, sizeof c.word, "%s", line + at);
            c.kind = kind == 'n' ? WAKECLIP_NEAR_MISS : WAKECLIP_DETECTED; c.written = 1;
            wav_path(c.id, w, sizeof w);
            if (stat(w, &st) || !S_ISREG(st.st_mode) || st.st_size < 44 || find(c.id)) { dirty = 1; continue; }
            c.n = (size_t)(st.st_size - 44) / 2;
            table[nclips++] = c;
            if (c.id >= next_id) next_id = c.id + 1;
        }
        fclose(f);
    }
    dir_path(p, sizeof p);
    if ((d = opendir(p))) {
        while ((e = readdir(d))) {
            unsigned id; char rest[8] = "", w[600];
            if (e->d_name[0] == '.' || !strcmp(e->d_name, "index")) continue;
            if (sscanf(e->d_name, "%u.wa%7s", &id, rest) == 2 && !strcmp(rest, "v") && find(id)) continue;
            snprintf(w, sizeof w, "%s/%s", p, e->d_name); unlink(w);
            if (sscanf(e->d_name, "%u", &id) == 1 && id >= next_id) next_id = id + 1;     /* never the id of one just removed */
        }
        closedir(d);
    }
    started = !pthread_create(&t, NULL, writer, NULL);
    if (started) pthread_detach(t);
    pthread_mutex_lock(&mu); if (dirty) pthread_cond_signal(&wake_up); pthread_mutex_unlock(&mu);
}

int wakeclip_enable(int v)
{
    pthread_mutex_lock(&mu);
    if (v >= 0) {
        enabled = !!v;
        if (!enabled) {                                  /* off: nothing more, whatever was on its way */
            int n = atomic_load(&npend);
            for (int i = 0; i < n; i++) { struct clip *c = find(pend[i]); if (c && !c->written) drop_at((int)(c - table)); }
            atomic_store(&npend, 0);
            for (int i = 0; i < njobs; i++) { struct clip *c = find(jobs[i].id); if (c && !c->written) drop_at((int)(c - table)); free(jobs[i].pcm); }
            njobs = 0; gen++;                            /* (and the one the writer may have in hand) */
        }
    }
    int r = enabled;
    pthread_mutex_unlock(&mu);
    return r;
}

unsigned wakeclip_mark(enum wakeclip_kind kind, int slot, uint64_t end, const char *word, int keep)
{
    unsigned id = 0;
    pthread_mutex_lock(&mu);
    int n = atomic_load(&npend);
    if (keep && enabled && started && n < PEND && nclips < TABLE) {
        struct clip *c = &table[nclips++];
        memset(c, 0, sizeof *c);
        c->id = next_id++; c->wall = wall_now(); c->mono = mono_now(); c->kind = kind; c->slot = slot; c->end = end;
        snprintf(c->outcome, sizeof c->outcome, "%s", kind == WAKECLIP_NEAR_MISS ? "near_miss" : "detected");
        snprintf(c->word, sizeof c->word, "%s", word && *word ? word : "-");
        sanitize(c->word);
        pend[n] = c->id; atomic_store(&npend, n + 1);
        id = c->id;
    }
    pthread_mutex_unlock(&mu);
    return id;
}

void wakeclip_feed(const int16_t *ring, size_t len, uint64_t n)
{
    if (!atomic_load(&npend)) return;                   /* (the capture thread's every block: no lock) */
    pthread_mutex_lock(&mu);
    for (int i = 0; i < atomic_load(&npend); ) {
        struct clip *c = find(pend[i]);
        uint64_t oldest = n > len ? n - len : 0;
        if (!c) { unpend(pend[i]); continue; }
        if (c->end + AFTER > n && c->end <= n + (uint64_t)CAP_RATE * 10) { i++; continue; }     /* its tail is still to come */
        unsigned id = c->id;
        uint64_t to = c->end + AFTER <= n ? c->end + AFTER : n, from = c->end > BEFORE ? c->end - BEFORE : 0;
        if (from < oldest) from = oldest;                /* a mark that came late: what the ring still has */
        int16_t *pcm = to > from && njobs < PEND ? malloc((size_t)(to - from) * 2) : NULL;
        if (pcm) {
            /* two copies around the ring's end: 120000 samples one by one with a 64-bit % each was some ms of the
             * capture thread's on an armv7 (a review of d3e760da, 5) */
            size_t cnt = (size_t)(to - from), at = (size_t)(from % len), first = cnt < len - at ? cnt : len - at;
            memcpy(pcm, ring + at, first * 2);
            memcpy(pcm + first, ring, (cnt - first) * 2);
            jobs[njobs++] = (struct job){ id, pcm, (size_t)(to - from) };
            pthread_cond_signal(&wake_up);
        } else drop_at((int)(c - table));
        unpend(id);
    }
    pthread_mutex_unlock(&mu);
}

void wakeclip_outcome(uint64_t end, const char *event)
{
    if (!end) return;
    pthread_mutex_lock(&mu);
    struct clip *c = NULL;      /* the first detection that ended there: two slots may both report one sample (microWakeWord's
                                 * ends come by the block), and the first one's on_wake started the run */
    for (int i = 0; i < nclips && !c; i++)
        if (table[i].kind == WAKECLIP_DETECTED && table[i].end == end) c = &table[i];
    if (c && !strcmp(c->outcome, "detected") && mono_now() - c->mono < OUTCOME_MS) {
        snprintf(c->outcome, sizeof c->outcome, "%s", event);
        if (c->written) { dirty = 1; pthread_cond_signal(&wake_up); }
    }
    pthread_mutex_unlock(&mu);
}

static size_t jstr(char *o, size_t cap, const char *s)
{
    size_t n = 0;
    for (; *s && n + 8 < cap; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') { o[n++] = '\\'; o[n++] = (char)ch; }
        else if (ch < 32) n += (size_t)snprintf(o + n, cap - n, "\\u%04x", ch);
        else o[n++] = (char)ch;
    }
    o[n] = 0;
    return n;
}

size_t wakeclip_json(char *o, size_t cap)
{
    size_t n = 0, bytes = 0; int k = 0;
    pthread_mutex_lock(&mu);
    n += (size_t)snprintf(o + n, cap - n, "{\"on\":%s,\"max\":%d,\"days\":%d,\"clips\":[", enabled ? "true" : "false", WAKECLIP_MAX, WAKECLIP_DAYS);
    for (int i = nclips - 1; i >= 0 && n < cap; i--) {  /* newest first */
        const struct clip *c = &table[i]; char w[160], oc[64];
        if (!c->written) continue;
        bytes += 44 + c->n * 2;
        jstr(w, sizeof w, c->word); jstr(oc, sizeof oc, c->outcome);       /* (the index is ours, but read back from the flash) */
        n += (size_t)snprintf(o + n, cap - n, "%s{\"id\":%u,\"time\":%lld,\"kind\":\"%s\",\"outcome\":\"%s\",\"slot\":%d,\"word\":\"%s\",\"ms\":%zu}",
                              k++ ? "," : "", c->id, c->wall, c->kind == WAKECLIP_NEAR_MISS ? "near_miss" : "detected", oc, c->slot, w,
                              c->n * 1000 / CAP_RATE);
    }
    if (n < cap) n += (size_t)snprintf(o + n, cap - n, "],\"bytes\":%zu}", bytes);
    pthread_mutex_unlock(&mu);
    return n < cap ? n : 0;
}

unsigned char *wakeclip_wav(unsigned id, size_t *n)
{
    char p[320]; unsigned char *w = NULL; struct stat st; int fd;
    pthread_mutex_lock(&mu);
    struct clip *c = find(id); int there = c && c->written;
    pthread_mutex_unlock(&mu);
    if (!there) return NULL;
    pthread_mutex_lock(&io);                            /* not while the writer removes it */
    wav_path(id, p, sizeof p);
    /* without waiting and only a regular file, as the store opens its files (a FIFO there hung its scan) */
    if ((fd = open(p, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC)) >= 0) {
        if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size > 44 && st.st_size < (16 << 20) && (w = malloc((size_t)st.st_size))) {
            size_t got = 0; ssize_t r;
            while (got < (size_t)st.st_size && (r = read(fd, w + got, (size_t)st.st_size - got)) > 0) got += (size_t)r;
            if (got == (size_t)st.st_size) *n = got;
            else { free(w); w = NULL; }
        }
        close(fd);
    }
    pthread_mutex_unlock(&io);
    return w;
}

int wakeclip_delete_all(void)
{
    unsigned ids[TABLE]; int k = 0, r = 0; char p[320];
    pthread_mutex_lock(&io);
    pthread_mutex_lock(&mu);
    for (int i = 0; i < nclips; i++) if (table[i].written) ids[k++] = table[i].id;
    nclips = 0; atomic_store(&npend, 0); gen++;
    for (int i = 0; i < njobs; i++) free(jobs[i].pcm);
    njobs = 0;
    pthread_mutex_unlock(&mu);
    index_write();                                      /* empty first: a reset half way leaves files the start removes */
    for (int i = 0; i < k; i++) { wav_path(ids[i], p, sizeof p); if (unlink(p) && errno != ENOENT) r = -1; }
    dir_path(p, sizeof p); statefile_sync(p);
    pthread_mutex_unlock(&io);
    return r;
}
