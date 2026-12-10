/*
 * Ambient room temperature from Amazon's atsd, recovered from laser NS6575/8349 (PR #287 by Mongey).
 *
 * atsd (init's, user ats, started at sys.boot_completed) polls the top board's I2C sensor (TMP112 at 2-004b or AS6200
 * at 2-0048), the thermistors and the load every 15 s and runs /system/etc/atsd/atsd_model.tflite: the room's
 * temperature without the Echo's own warmth.  Its clients use libambienttemp.so (AIPC to atsd's service 204):
 *
 *   int ATS_RegisterClient(const struct ats_cbs *cbs, const double *threshold)
 *       0; -2 a NULL argument or callback; -3 already registered (one client a process: the library keeps one AIPC
 *       connection, `clientParams`); -4 no connection to atsd; else the RPC's status.  on_registered is called before
 *       it returns, on the caller's thread, with the client id and the current temperature.
 *   int ATS_DeregisterClient(uint16_t id)          -5 not registered; the connection closed only if the RPC worked
 *   int ATS_GetCurrentTemperature(uint16_t id, double *c)   -5 not registered
 *   int ats_rpc_deinit(void)                       closes the library's connection, so it registers anew
 *
 * on_temp_changed comes from the library's thread when the temperature moves by the threshold.  atsd going away
 * (`stop atsd`, laser 2026-12-07): "server 204 is down", calls fail with the RPC's status (-21), AIPC connects again by
 * itself once atsd is back and calls work again, but nothing registers us with the new atsd: no on_registered, no
 * more callbacks, the old id still taken by GetCurrentTemperature.  So the first answer after a failed call is atsd
 * back: the worker closes the connection (ats_rpc_deinit) and registers anew.  The library also has a 5 s timer that
 * deinits and registers again for one kind of event from AIPC (not the one a stop of atsd gave); -5 from any call
 * (not registered) has the worker register again too.  A restart of atsd between two polls (12 s down, laser) is seen
 * by no call: the poll's readings go on, the callbacks do not.  atsd restarted by hand starts from 0 C and climbs
 * 0.0625 C a 15 s cycle (1.3 C after 5 min, accuracy 1 throughout; a boot reads its /data/atsd/snapshot: 22.6 C at
 * once): that is what it says, and what the sensor shows.  ace_sensorsd's AMBTEMP sensor (stream 0x0a, libambtempsensor.so) is one more
 * client of the same atsd that reports every 300 s: not used, and hassmic's other ace_sensorsd client
 * (ultrasound.c) owns that library's state (it deinits it after ace_sensorsd restarts).
 *
 * In the firmware: laser and cannoli (atsd, libambienttemp.so, libambtempsensor.so).  donut, biscuit, radar and
 * brownie have libambienttemp.so without atsd: the feature goes by /system/bin/atsd.
 */
#include "ambtemp.h"
#include <dlfcn.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define ATSD           "/system/bin/atsd"
#define POLL_MS        30000            /* atsd computes every 15 s; the threshold's callback comes between */
#define RETRY_MS       5000
#define UNKNOWN_FAILS  2                /* polls without a reading before the sensor says unknown: a minute */
#define MIN_DELTA_C    0.05f            /* Home Assistant shows tenths: no state per jitter below half of one */

int ambtemp_valid(double c) { return isfinite(c) && c > -50.0 && c < 100.0; }

/* ---------------------------------------------------------------- the client library */

struct ats_cbs {                        /* softfp: on_registered(r0, r1, r2:r3, [sp]) as the library calls it */
    void (*on_registered)(int status, uint16_t client_id, double temp, int accuracy);
    void (*on_temp_changed)(double temp);
    void (*on_acc_changed)(int accuracy);
};

static struct {
    int (*reg)(const struct ats_cbs *, const double *);
    int (*dereg)(uint16_t);
    int (*get)(uint16_t, double *);
    int (*rpc_deinit)(void);            /* optional */
} ats;

static int load_ats(void)
{
    void *h = dlopen("libambienttemp.so", RTLD_NOW);
    if (!h) return 0;
    *(void **)&ats.reg        = dlsym(h, "ATS_RegisterClient");
    *(void **)&ats.dereg      = dlsym(h, "ATS_DeregisterClient");
    *(void **)&ats.get        = dlsym(h, "ATS_GetCurrentTemperature");
    *(void **)&ats.rpc_deinit = dlsym(h, "ats_rpc_deinit");
    return ats.reg && ats.dereg && ats.get;
}

/* HASSMIC_FAKE_AMBTEMP: a file standing in for atsd, read at every call: a temperature, "down" (no registration, a
 * registered client dropped: -5 from then on), "gone" (atsd stopped as on the Echo 4: calls fail with -21, the
 * library keeps its registration, and once atsd is back only a registration anew counts: fake_regs) or "silent" (a
 * registration answered 0 without on_registered; a poll then as "down"). */
static const char *fake_file;
static const struct ats_cbs *_Atomic fake_cbs;
static atomic_int fake_registered;                  /* the test's thread reads it, and registers as the library does */
static atomic_int fake_regs;                        /* read by the test's thread */

static int fake_read(double *c)
{
    char buf[64] = "";
    FILE *f = fopen(fake_file, "r");
    if (!f) return -1;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    char *end;
    *c = strtod(buf, &end);
    return end != buf ? 0 : -1;
}

static int fake_silent(void)
{
    char buf[8] = "";
    FILE *f = fopen(fake_file, "r");
    if (f) { if (!fgets(buf, sizeof buf, f)) buf[0] = 0; fclose(f); }
    return !strncmp(buf, "silent", 6);
}

static int fake_reg(const struct ats_cbs *cbs, const double *threshold)
{
    double c;
    (void)threshold;
    if (atomic_exchange(&fake_registered, 1)) return -3;
    if (fake_silent()) { atomic_fetch_add(&fake_regs, 1); return 0; }
    if (fake_read(&c)) { atomic_store(&fake_registered, 0); return -4; }
    atomic_store(&fake_cbs, cbs);
    atomic_fetch_add(&fake_regs, 1);
    cbs->on_registered(0, 7, c, 0);
    return 0;
}

static int fake_dereg(uint16_t id) { (void)id; if (!fake_registered) return -5; fake_registered = 0; return 0; }

static int fake_get(uint16_t id, double *c)
{
    (void)id;
    if (!fake_registered) return -5;
    char buf[8] = "";
    FILE *f = fopen(fake_file, "r");
    if (f) { if (!fgets(buf, sizeof buf, f)) buf[0] = 0; fclose(f); }
    if (!strncmp(buf, "gone", 4)) return -21;
    if (fake_read(c)) { fake_registered = 0; return -1; }
    return 0;
}

static int fake_rpc_deinit(void) { fake_registered = 0; return 0; }

int ambtemp_fake_registrations(void) { return atomic_load(&fake_regs); }
int ambtemp_fake_registered(void) { return atomic_load(&fake_registered); }

/* on_registered alone, as the library's thread may bring it (its own registration with an atsd that goes away again) */
void ambtemp_fake_library_callback(double c)
{
    const struct ats_cbs *cbs = atomic_load(&fake_cbs);
    if (cbs) cbs->on_registered(0, 9, c, 0);
}

/* The library's own registration from its thread (after atsd's connection came back, 5 s on), whatever hassmic wants */
void ambtemp_fake_library_registers(void)
{
    double c;
    const struct ats_cbs *cbs = atomic_load(&fake_cbs);
    if (!cbs || fake_read(&c) || atomic_exchange(&fake_registered, 1)) return;
    atomic_fetch_add(&fake_regs, 1);
    cbs->on_registered(0, 9, c, 0);
}

/* ---------------------------------------------------------------- state */

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  cv;                           /* on CLOCK_MONOTONIC: root sets the wall clock as it runs */
static pthread_once_t  once = PTHREAD_ONCE_INIT;
static int woken;                                    /* under mu: a wake the worker has not seen yet */
/* Whether a reading may still set the temperature: cleared under vmu before the client is deregistered, so a callback
 * already on its way from the library's thread cannot put a value back after we said unknown. */
static pthread_mutex_t vmu = PTHREAD_MUTEX_INITIALIZER;
static int live, logged;
static float temp = NAN;                             /* under vmu */
static _Atomic uint32_t temp_bits;                   /* its bits, for ambtemp_celsius without a lock */

static atomic_int enabled, client_id = -1;
static atomic_uint reg_gen;                          /* on_registered's count of registrations: which call it answered */
static int present, poll_ms = POLL_MS, retry_ms = RETRY_MS;
static void (*changed_cb)(void);

static void setup(void)
{
    pthread_condattr_t a;
    pthread_condattr_init(&a);
    pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
    pthread_cond_init(&cv, &a);
    pthread_condattr_destroy(&a);
    float n = NAN;
    uint32_t u;
    memcpy(&u, &n, sizeof u);
    atomic_store(&temp_bits, u);

    const char *t = getenv("HASSMIC_AMBTEMP_TIMES");    /* <poll ms>:<retry ms>, for tests */
    if (t && sscanf(t, "%d:%d", &poll_ms, &retry_ms) != 2) poll_ms = POLL_MS, retry_ms = RETRY_MS;
    if ((fake_file = getenv("HASSMIC_FAKE_AMBTEMP"))) {
        ats.reg = fake_reg; ats.dereg = fake_dereg; ats.get = fake_get; ats.rpc_deinit = fake_rpc_deinit;
        present = 1;
        fprintf(stderr, "ambient temperature: available (fake file %s), off unless switched on\n", fake_file);
        return;
    }
    /* libambienttemp.so alone is on Echos without atsd (donut, biscuit, radar, brownie): registering there fails for
     * good.  atsd's binary is there or not for the firmware's life; its service may still be starting (boot completed
     * comes after hassmic's start), which the worker's retries cover. */
    present = access(ATSD, F_OK) == 0 && load_ats();
    fprintf(stderr, "ambient temperature: %s\n", present ? "available, off unless switched on" : "not available");
}

/* A reading, or NAN for unknown.  Only while live, unless it is unknown. */
static void set_temp(float c, const char *why)
{
    int changed = 0;
    pthread_mutex_lock(&vmu);
    if (live || isnan(c)) {
        int was = isnan(temp), now = isnan(c);
        if (was != now || (!now && fabsf(c - temp) >= MIN_DELTA_C)) {
            temp = c;
            uint32_t u;
            memcpy(&u, &c, sizeof u);
            atomic_store(&temp_bits, u);
            changed = 1;
            /* the first reading after a start or a gap, not every change: one line a minute on the flash otherwise */
            if (!now && !logged) { logged = 1; fprintf(stderr, "ambient temperature: %.1f C\n", c); }
            if (now && why) fprintf(stderr, "ambient temperature: unknown (%s)\n", why);
            if (now) logged = 0;
        }
    }
    pthread_mutex_unlock(&vmu);
    if (changed && changed_cb) changed_cb();
}

static void gate(int on)
{
    pthread_mutex_lock(&vmu);
    live = on;
    pthread_mutex_unlock(&vmu);
}

/* ---------------------------------------------------------------- the library's callbacks (its thread, or ours in reg) */

static void wake_worker(void)
{
    pthread_mutex_lock(&mu);
    woken = 1;
    pthread_cond_signal(&cv);
    pthread_mutex_unlock(&mu);
}

static void on_registered(int status, uint16_t id, double c, int accuracy)
{
    (void)accuracy;
    if (status != 0) return;
    atomic_store(&client_id, id);
    atomic_fetch_add(&reg_gen, 1);
    pthread_mutex_lock(&vmu);
    int on = live;
    pthread_mutex_unlock(&vmu);
    /* Switched off within the library's own 5 s to register again after atsd went away: that registration comes
     * after our deregister, from the library's thread; the worker ends it.  On: the worker may be waiting to
     * register, and this is the registration it waits for. */
    if (on && ambtemp_valid(c)) set_temp((float)c, NULL);
    wake_worker();
}

static void on_temp_changed(double c) { if (ambtemp_valid(c)) set_temp((float)c, NULL); }
static void on_acc_changed(int accuracy) { (void)accuracy; }

static const struct ats_cbs cbs = { on_registered, on_temp_changed, on_acc_changed };
static const double threshold = 0.1;                /* C: atsd's callback for a change of a tenth, what HA shows */

/* ---------------------------------------------------------------- worker */

static void wait_change(int ms)
{
    pthread_mutex_lock(&mu);
    if (ms > 0) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        ts.tv_sec += ms / 1000;
        ts.tv_nsec += (long)(ms % 1000) * 1000000L;
        if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
        while (!woken && pthread_cond_timedwait(&cv, &mu, &ts) == 0) {}
    } else {
        while (!woken) pthread_cond_wait(&cv, &mu);
    }
    woken = 0;
    pthread_mutex_unlock(&mu);
}

static void *worker(void *arg)
{
    (void)arg;
    int registered = 0, fails = 0, warned = 0, failed_rpc = 0, unknown_reg = 0;
    int lib_holds = 0;                              /* the library holds a registration we have no id of */
    unsigned fail_gen = 0;                          /* reg_gen when a call first failed */
    for (;;) {
        if (!atomic_load(&enabled)) {
            gate(0);
            int had = atomic_load(&client_id) >= 0;
            if (registered || had || lib_holds) {
                /* Without an id (never one an id 0 stands for: that may be another process's client) or with an RPC
                 * that failed, the library keeps its connection, and atsd its client: closing the connection ends both */
                int id = atomic_exchange(&client_id, -1);
                int rc = id >= 0 ? ats.dereg((uint16_t)id) : -5;
                if (rc != 0 && ats.rpc_deinit) ats.rpc_deinit();
                fprintf(stderr, "ambient temperature: stopped (deregister %d)\n", rc);
                registered = lib_holds = 0;
            }
            set_temp(NAN, NULL);
            fails = warned = unknown_reg = 0;
            wait_change(0);
            continue;
        }

        if (!registered) {
            /* client_id is -1 here, or the id of a registration the library made by itself since (its own, 5 s after
             * atsd's connection came back): -3 then, and that id is ours */
            gate(1);
            unsigned g = atomic_load(&reg_gen);
            int rc = ats.reg(&cbs, &threshold);
            /* 0 counts only with an on_registered during the call (one that said no, or none, leaves no id to poll
             * with; the library holds a registration then, which the -3 below ends) */
            if (rc == 0 && atomic_load(&reg_gen) == g) { atomic_store(&client_id, -1); rc = -6; }
            if (rc == 0 || (rc == -3 && atomic_load(&client_id) >= 0)) {
                registered = 1;
                warned = fails = failed_rpc = unknown_reg = lib_holds = 0;
                fprintf(stderr, "ambient temperature: registered with atsd (client %d)\n", atomic_load(&client_id));
            } else {
                /* -3 without an id: the library's own registration (5 s after atsd's connection came back) whose
                 * on_registered is still on its way, which the wait brings; or one whose deregister did not reach
                 * atsd, or that came without an id (the library closes its connection only when the RPC worked).
                 * The third in a row is not the first kind: its connection closed, the next call registers anew. */
                lib_holds = rc == -3 || rc == -6;
                if (rc != -3) unknown_reg = 0;
                else if (++unknown_reg >= 3 && ats.rpc_deinit) { ats.rpc_deinit(); unknown_reg = lib_holds = 0; }
                if (!warned && rc == -6) fprintf(stderr, "ambient temperature: atsd gave no client id, retrying\n");
                else if (!warned) fprintf(stderr, "ambient temperature: atsd refused (%d), retrying\n", rc);
                warned = 1;
                if (++fails >= UNKNOWN_FAILS) set_temp(NAN, "atsd not answering");    /* said once: set_temp drops a repeat */
                wait_change(retry_ms);
                continue;
            }
        }

        /* The threshold's callbacks carry the changes; this poll is for an atsd that went away and came back, which
         * nothing tells us of but a call that fails */
        int id = atomic_load(&client_id);
        double c = NAN;
        int rc = id < 0 ? -5 : ats.get((uint16_t)id, &c);
        if (rc == 0 && failed_rpc) {
            /* atsd answers again after a call failed: a new atsd, which has no client of ours and sends no callbacks,
             * unless the library registered with it by itself meanwhile (on_registered: reg_gen moved; this poll used
             * that id).  Without ats_rpc_deinit the registration cannot be renewed: the polls carry on alone. */
            failed_rpc = 0;
            if (ats.rpc_deinit && atomic_load(&reg_gen) == fail_gen) {
                fprintf(stderr, "ambient temperature: atsd is back, registering again\n");
                atomic_store(&client_id, -1);
                ats.rpc_deinit();
                registered = 0;
                if (ambtemp_valid(c)) set_temp((float)c, NULL);
                continue;
            }
        }
        if (rc == 0 && ambtemp_valid(c)) {
            fails = 0;
            set_temp((float)c, NULL);
        } else {
            if (++fails >= UNKNOWN_FAILS) set_temp(NAN, "no reading from atsd");
            if (rc == -5) {
                fprintf(stderr, "ambient temperature: atsd dropped the client, registering again\n");
                int expect = id;                    /* only the id that failed: the library may have one anew already */
                atomic_compare_exchange_strong(&client_id, &expect, -1);
                registered = 0;
                wait_change(retry_ms);
                continue;
            }
            if (rc != 0 && !failed_rpc) fprintf(stderr, "ambient temperature: atsd does not answer (%d)\n", rc);
            if (rc != 0) fail_gen = atomic_load(&reg_gen);      /* the last failure's: a registration before it was
                                                                 * with an atsd that went away since */
            if (rc != 0) failed_rpc = 1;
        }
        wait_change(poll_ms);
    }
    return NULL;
}

/* ---------------------------------------------------------------- the interface */

int ambtemp_present(void)
{
    pthread_once(&once, setup);
    return present;
}

void ambtemp_start(void (*changed)(void))
{
    static int started;
    if (started || !ambtemp_present()) return;
    started = 1;
    changed_cb = changed;
    pthread_t t;
    if (pthread_create(&t, NULL, worker, NULL) == 0) pthread_detach(t);
}

int ambtemp_enable(int set)
{
    pthread_once(&once, setup);
    if (set >= 0) {
        int on = set != 0;
        if (atomic_exchange(&enabled, on) != on) {
            fprintf(stderr, "ambient temperature: switched %s\n", on ? "on" : "off");
            wake_worker();
        }
    }
    return atomic_load(&enabled);
}

float ambtemp_celsius(void)
{
    pthread_once(&once, setup);
    uint32_t u = atomic_load(&temp_bits);
    float c;
    memcpy(&c, &u, sizeof c);
    return c;
}
