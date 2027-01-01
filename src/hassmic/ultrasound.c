/*
 * Ultrasonic presence/motion detection (USPD), recovered from laser NS6575/8349.
 *
 * Amazon's ASP ultrasound pipeline runs inside mixer and emits events through
 * libaspevents.so into ace_sensorsd as the "USPD" virtual sensor on stream 0x33
 * (ACE_SENSORS_STREAM_PRESENCE).  Attaching and starting the stream via
 * libace_sensors_client.so invokes ASPVirtualSensorProducer::openAsp ->
 * setUltrasoundMode(1); stopping invokes closeAsp -> setUltrasoundMode(0).
 * Range (Low=0, Medium=1, High=2), sensitivity (Low=0, Medium=1, High=2), and
 * enablement are also configured via LIPC on "com.doppler.lasp"
 * (LASP_CMD_SET_ULTRASOUND, LASP_CMD_SET_ULTRASOUND_RANGE,
 * LASP_CMD_SET_ULTRASOUND_SENSITIVITY).
 *
 * Each callback record is 16 bytes:
 *   [0..7]   uint64_t timestamp_ns
 *   [8..11]  uint32_t reserved (0)
 *   [12..15] uint32_t event (0 = not detected; 1,2,4,5,6 = detected; 3 or >=7 invalid)
 *
 * Both libace_sensors_client.so and liblipc.so are loaded with dlopen so models
 * without them and the PC test build link without stubs.
 *
 * The same pipeline is on the Echo Dot 4 (brownie) and the Echo Dot 5 (cannoli), NS6575/8349: libaspevents.so,
 * libUSPDCatalog.so and /system/etc/sensors/uspd_wifi_csi.json's USPD input, the DSP firmware's ultrasound blocks;
 * the client library's API the same on all three.  Measured on brownie 2026-12-06: sensor 1, events 0x1/0x2/0x0.
 *
 * ace_sensorsd going away (a crash, init restarting it, stopped by hand: brownie 2026-12-06) takes our client with
 * it and nothing more comes: without a word the binary sensor stayed on its last state for good.  The library
 * calls a handler of the process's own then (aceSensors_registerDisconnectHandler: int (*)(void), one per process,
 * -26 when one is set, as libambientlight.so treats it), and its next call connects anew: we attach again.
 */
#include "ultrasound.h"
#include "logread.h"
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

const char *const ultrasound_level_names[ULTRASOUND_LEVELS]  = { "Low", "Medium", "High" };
const char *const ultrasound_level_values[ULTRASOUND_LEVELS] = { "low", "medium", "high" };

#define LASP_SERVICE      "com.doppler.lasp"
#define LASP_PROP_ENABLE  "LASP_CMD_SET_ULTRASOUND"
#define LASP_PROP_RANGE   "LASP_CMD_SET_ULTRASOUND_RANGE"
#define LASP_PROP_SENS    "LASP_CMD_SET_ULTRASOUND_SENSITIVITY"
#define RETRY_SECS        5
#define RESET_FAILS       6                          /* 30 s of failed starts */

/* ---------------------------------------------------------------- pure helpers */

int uspd_select_sensor(const aceSensors_sensorDesc_t *list, uint32_t count, uint32_t *sensor_id_out)
{
    uint32_t fallback_id = 0;
    int have_fallback = 0;
    if (!list || !count) return -1;
    for (uint32_t i = 0; i < count; i++) {
        if (!strncmp(list[i].name, "USPD", sizeof list[i].name)) {
            if (sensor_id_out) *sensor_id_out = list[i].id;
            return 0;
        }
        if (!have_fallback && list[i].stream == ACE_SENSORS_STREAM_PRESENCE) {
            fallback_id = list[i].id;
            have_fallback = 1;
        }
    }
    if (have_fallback) {
        if (sensor_id_out) *sensor_id_out = fallback_id;
        return 0;
    }
    return -1;
}

int uspd_parse_record(const uint8_t *data, size_t len, uint32_t *event_out, uint64_t *ts_ns_out)
{
    uint64_t ts_ns;
    uint32_t ev;
    if (!data || len < 16) return -1;
    memcpy(&ts_ns, data, sizeof ts_ns);
    memcpy(&ev, data + 12, sizeof ev);
    /* Matches USPDStream::isValidMotionEvent in libUSPDCatalog.so:
     * major (bit 0) and minor (bit 1) cannot both be set, and max valid value is 6. */
    if ((ev & 3u) == 3u || ev >= 7u) return -1;
    if (event_out) *event_out = ev;
    if (ts_ns_out) *ts_ns_out = ts_ns;
    return ev != 0u ? 1 : 0;
}

/* ---------------------------------------------------------------- dynamic libraries */

struct ace_api {
    int  (*init)(void);
    void (*deinit)(void);
    int  (*get_count)(uint32_t, uint32_t *);
    int  (*get_list)(uint32_t, uint32_t *, aceSensors_sensorDesc_t *);
    int  (*attach)(uint32_t, const aceSensors_clientConfig_t *, uint32_t *);
    int  (*detach)(uint32_t);
    int  (*start_stream)(uint32_t, aceSensors_dataCallback_t, void *);
    int  (*stop_stream)(uint32_t);
    int  (*on_disconnect)(int (*)(void));            /* optional: aceSensors_registerDisconnectHandler */
};

struct lipc_api {
    int loaded;
    void *(*open_no_name)(void);
    void  (*close_handle)(void *);
    int   (*set_int)(void *, const char *, const char *, int);
};

static struct ace_api ace;
static struct lipc_api lipc;

static int load_ace(void)
{
    void *h = dlopen("libace_sensors_client.so", RTLD_NOW);
    if (!h) return 0;
    *(void **)&ace.init         = dlsym(h, "aceSensors_init");
    *(void **)&ace.deinit       = dlsym(h, "aceSensors_deinit");
    *(void **)&ace.get_count    = dlsym(h, "aceSensors_getSensorsCount");
    *(void **)&ace.get_list     = dlsym(h, "aceSensors_getSensorList");
    *(void **)&ace.attach       = dlsym(h, "aceSensors_attachSensor");
    *(void **)&ace.detach       = dlsym(h, "aceSensors_detachSensor");
    *(void **)&ace.start_stream = dlsym(h, "aceSensors_startStream");
    *(void **)&ace.stop_stream  = dlsym(h, "aceSensors_stopStream");
    *(void **)&ace.on_disconnect = dlsym(h, "aceSensors_registerDisconnectHandler");
    return ace.init && ace.deinit && ace.get_count && ace.get_list &&
           ace.attach && ace.detach && ace.start_stream && ace.stop_stream;
}

static void lipc_set_int(const char *prop, int val)
{
    if (!lipc.loaded) {
        lipc.loaded = 1;
        void *h = dlopen("liblipc.so", RTLD_NOW);
        if (h) {
            *(void **)&lipc.open_no_name = dlsym(h, "LipcOpenNoName");
            *(void **)&lipc.close_handle = dlsym(h, "LipcClose");
            *(void **)&lipc.set_int      = dlsym(h, "LipcSetIntProperty");
        }
    }
    if (!lipc.open_no_name || !lipc.set_int) return;
    void *h = lipc.open_no_name();
    if (!h) return;
    int rc = lipc.set_int(h, LASP_SERVICE, prop, val);
    if (rc != 0) fprintf(stderr, "ultrasound motion: LIPC %s=%d failed (%d)\n", prop, val, rc);
    if (lipc.close_handle) lipc.close_handle(h);
}

/* ---------------------------------------------------------------- state & worker */

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  cv;                           /* on CLOCK_MONOTONIC: root sets the wall clock as it runs */
static pthread_once_t  cv_once = PTHREAD_ONCE_INIT;
static int woken;                                    /* under mu: a wake the worker has not seen yet */
/* Whether data_callback may still set the motion: cleared under cbmu before the client is stopped or the library
 * deinit'd, so a callback already on its way cannot put back a "detected" after we said unknown.  cbmu is never
 * held over a call into the library (which may wait for the thread a callback runs on). */
static pthread_mutex_t cbmu = PTHREAD_MUTEX_INITIALIZER;
static int live;

static void cv_setup(void)
{
    pthread_condattr_t a;
    pthread_condattr_init(&a);
    pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
    pthread_cond_init(&cv, &a);
    pthread_condattr_destroy(&a);
}

static atomic_int enabled, range_val = ULTRASOUND_RANGE_DEFAULT, sens_val = ULTRASOUND_SENS_DEFAULT;
static atomic_int motion = -1, lost, muted;
static int present;                                  /* look()'s */
static uint32_t uspd_sensor_id;
static const char *fake_file;
static void (*changed_cb)(void);

static int clamp_level(int v) { return v < ULTRASOUND_LOW ? ULTRASOUND_LOW : v > ULTRASOUND_HIGH ? ULTRASOUND_HIGH : v; }

static void set_motion(int m)
{
    if (atomic_exchange(&motion, m) != m && changed_cb) changed_cb();
}

static int data_callback(uint32_t client_id, uint32_t data_bytes,
                         const uint8_t *data, uint32_t sample_count, void *context)
{
    (void)client_id;
    (void)context;
    if (!data || data_bytes < 16) return 0;
    uint32_t n = data_bytes / 16u;
    if (sample_count && sample_count < n) n = sample_count;
    int last_state = -1;
    uint32_t last_ev = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t ev = 0;
        int s = uspd_parse_record(data + (size_t)i * 16u, 16u, &ev, NULL);
        if (s >= 0) {
            last_state = s;
            last_ev = ev;
        }
    }
    if (last_state < 0) return 0;
    pthread_mutex_lock(&cbmu);
    int changed = live && !atomic_load(&muted) && atomic_exchange(&motion, last_state) != last_state;
    pthread_mutex_unlock(&cbmu);
    if (changed) {
        LOGT(LOG_LIGHTS, "ultrasound motion: %s (event=0x%x)\n", last_state ? "detected" : "clear", last_ev);
        if (changed_cb) changed_cb();
    }
    return 0;
}

/* The USPD sensor's id, asked of ace_sensorsd again at every attach: a restarted one numbers its sensors anew. */
static int resolve_sensor(uint32_t *id)
{
    uint32_t count = 0;
    int ok = 0;
    if (ace.get_count(ACE_SENSORS_STREAM_ALL, &count) == 0 && count > 0) {
        aceSensors_sensorDesc_t *list = calloc(count, sizeof *list);
        if (list) {
            ok = ace.get_list(ACE_SENSORS_STREAM_ALL, &count, list) == 0 && uspd_select_sensor(list, count, id) == 0;
            free(list);
        }
    }
    return ok;
}

static void look(void)
{
    if ((fake_file = getenv("HASSMIC_FAKE_ULTRASOUND"))) {
        present = 1;
        fprintf(stderr, "ultrasound motion: available (fake file %s), off unless switched on\n", fake_file);
        return;
    }
    if (!load_ace()) return;
    if (ace.init() != 0) {
        fprintf(stderr, "ultrasound motion: aceSensors_init failed\n");
        return;
    }
    present = resolve_sensor(&uspd_sensor_id);
    /* Probed once, at hassmic's start: ace_sensorsd is init's from boot ("on boot"), well before root starts hassmic;
     * one that is down just then leaves the feature out until hassmic's next start. */
    /* No aceSensors_deinit() here: the library is process-global and not refcounted, so it would end every other
     * client in this process (none yet: ultrasound.c is hassmic's only one).  The worker deinits only after
     * ace_sensorsd went away, when every client is dead anyway. */
    fprintf(stderr, "ultrasound motion: %s", present ? "available, off unless switched on" : "no USPD sensor");
    if (present) fprintf(stderr, " (sensor id %u)", uspd_sensor_id);
    fputc('\n', stderr);
}

/* once: at start the settings' list asks on a thread of its own, maybe while the main thread still looks */
int ultrasound_present(void)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, look);
    return present;
}

static void *fake_thread(void *arg)
{
    (void)arg;
    char seen[64] = "";
    int held = 0;                                    /* unmuted: clear until the file says something new, as the worker */
    for (;;) {
        if (!atomic_load(&enabled) || atomic_load(&muted)) {
            held = atomic_load(&enabled);
            set_motion(-1);
            usleep(100000);
            continue;
        }
        FILE *f = fopen(fake_file, "r");
        if (f) {
            char buf[64] = "";
            size_t n = fread(buf, 1, sizeof buf - 1, f);
            fclose(f);
            buf[n] = 0;
            if (held) {
                if (held == 1) { strcpy(seen, buf); held = 2; set_motion(0); }
                if (!strcmp(seen, buf)) { usleep(100000); continue; }
                held = 0;
            }
            if (strstr(buf, "1") || strstr(buf, "detected") || strstr(buf, "on")) set_motion(1);
            else if (strstr(buf, "0") || strstr(buf, "clear") || strstr(buf, "off")) set_motion(0);
        } else {
            set_motion(0);
        }
        usleep(100000);
    }
    return NULL;
}

static void wait_change(int timeout_secs)
{
    pthread_once(&cv_once, cv_setup);
    pthread_mutex_lock(&mu);
    if (timeout_secs > 0) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        ts.tv_sec += timeout_secs;
        while (!woken && pthread_cond_timedwait(&cv, &mu, &ts) == 0) {}
    } else {
        while (!woken) pthread_cond_wait(&cv, &mu);
    }
    woken = 0;
    pthread_mutex_unlock(&mu);
}

static void wake_worker(void);

static void quiet_callbacks(void)
{
    pthread_mutex_lock(&cbmu);
    live = 0;
    pthread_mutex_unlock(&cbmu);
}

/* On the library's thread, as ace_sensorsd's connection ends: only note it. */
static int disconnected(void)
{
    atomic_store(&lost, 1);
    wake_worker();
    return 0;
}

static void *worker_thread(void *arg)
{
    (void)arg;
    /* asp_on: we told the front end ENABLE 1 and not 0 since, streaming or not (a start that keeps failing).
     * fails: starts failed in a row; every RESET_FAILS-th one resets the library as a disconnect does, for where the
     * handler could not be registered (another one there first) and the library holds a dead client (-27). */
    int streaming = 0, applied_range = -1, applied_sens = -1, warned = 0, asp_on = 0, fails = 0, applied_mute = 0;
    uint32_t client_id = 0;

    for (;;) {
        int want = atomic_load(&enabled);
        int want_range = atomic_load(&range_val);
        int want_sens = atomic_load(&sens_val);
        int mute = atomic_load(&muted);

        if (atomic_exchange(&lost, 0) || (fails && fails % RESET_FAILS == 0)) {
            /* Our client died with the connection, and the library keeps it: attaching again was refused, -27,
             * for as long as it ran (brownie 2026-12-06).  deinit drops the library's whole state (every client
             * in this process, all as dead as ours) and the next init starts it afresh.  Also when the loss came
             * between retries: the library's state is as stale then.  Then a second for init to bring
             * ace_sensorsd back: a plain sleep, since the handler's own wake is still pending. */
            quiet_callbacks();
            ace.deinit();
            if (streaming) fprintf(stderr, "ultrasound motion: ace_sensorsd went away, attaching again\n");
            /* Switched off meanwhile: the stream's stop never comes, and the front end keeps ultrasound on. */
            if (asp_on && !want) { lipc_set_int(LASP_PROP_ENABLE, 0); asp_on = 0; }
            if (fails) fails++;                      /* one reset per RESET_FAILS failures */
            streaming = 0;
            applied_range = -1;
            applied_sens = -1;
            set_motion(-1);
            sleep(1);
            continue;
        }

        if (want && !streaming) {
            lipc_set_int(LASP_PROP_RANGE, want_range);
            lipc_set_int(LASP_PROP_SENS, want_sens);
            lipc_set_int(LASP_PROP_ENABLE, 1);
            asp_on = 1;

            const char *step = "init";
            int rc = ace.init();
            if (rc == 0 && !resolve_sensor(&uspd_sensor_id)) { step = "sensor list"; rc = -1; }
            if (rc == 0) {
                step = "attach";
                aceSensors_clientConfig_t cfg;
                memset(&cfg, 0, sizeof cfg);
                cfg.bufferMode = ACE_SENSORS_BUFFER_COPY;
                rc = ace.attach(uspd_sensor_id, &cfg, &client_id);
                if (rc == 0) {
                    step = "start";
                    pthread_mutex_lock(&cbmu);
                    live = 1;                        /* muted: data_callback drops all the same */
                    pthread_mutex_unlock(&cbmu);
                    rc = ace.start_stream(client_id, data_callback, NULL);
                    if (rc == 0) {
                        streaming = 1;
                        fails = 0;
                        /* clear, unless the first event came already; unknown while muted (read again: a mute
                         * may have come during the start) */
                        pthread_mutex_lock(&cbmu);
                        applied_mute = atomic_load(&muted);
                        int was = -1, cleared = !applied_mute && atomic_compare_exchange_strong(&motion, &was, 0);
                        pthread_mutex_unlock(&cbmu);
                        if (cleared && changed_cb) changed_cb();
                        applied_range = want_range;
                        applied_sens = want_sens;
                        warned = 0;
                        fprintf(stderr, "ultrasound motion: streaming sensor %u (client 0x%x, range=%s, sensitivity=%s)%s\n",
                                uspd_sensor_id, client_id,
                                ultrasound_level_values[want_range], ultrasound_level_values[want_sens],
                                applied_mute ? ", unknown while the microphones are off" : "");
                        continue;
                    }
                    quiet_callbacks();
                    ace.detach(client_id);
                }
            }
            if (!warned) {
                fprintf(stderr, "ultrasound motion: failed to start stream (%s %d), retrying\n", step, rc);
                warned = 1;
            }
            fails++;
            set_motion(-1);
            wait_change(RETRY_SECS);
            continue;
        }

        if (!want && !streaming && asp_on) {        /* switched off while starts failed */
            lipc_set_int(LASP_PROP_ENABLE, 0);
            asp_on = 0;
            fails = 0;
            warned = 0;
            continue;
        }

        if (!want && streaming) {
            quiet_callbacks();
            ace.stop_stream(client_id);
            ace.detach(client_id);
            lipc_set_int(LASP_PROP_ENABLE, 0);
            asp_on = 0;
            streaming = 0;
            applied_range = -1;
            applied_sens = -1;
            warned = 0;
            fprintf(stderr, "ultrasound motion: stopped\n");
            set_motion(-1);
            continue;
        }

        /* Muted, the microphones' audio is not ours to use, and on the Dot 5 (hardware latch, 2026-12-06) none comes:
         * no event for minutes after a "detected", which would have stood for good.  Unknown while muted, events
         * dropped; unmuted, clear until the next event, as at a start.  The stream stays: ultrasound back at once. */
        if (streaming && mute != applied_mute) {
            applied_mute = mute;
            fprintf(stderr, "ultrasound motion: %s\n", mute ? "microphones off, unknown until they are on" : "microphones on, clear until the next event");
            if (mute) {
                quiet_callbacks();
                set_motion(-1);
            } else {
                pthread_mutex_lock(&cbmu);
                live = 1;
                int was = -1, cleared = atomic_compare_exchange_strong(&motion, &was, 0);
                pthread_mutex_unlock(&cbmu);
                if (cleared && changed_cb) changed_cb();
            }
            continue;
        }

        if (streaming) {
            if (want_range != applied_range) {
                lipc_set_int(LASP_PROP_RANGE, want_range);
                applied_range = want_range;
            }
            if (want_sens != applied_sens) {
                lipc_set_int(LASP_PROP_SENS, want_sens);
                applied_sens = want_sens;
            }
        }

        wait_change(0);
    }
    return NULL;
}

void ultrasound_start(void (*changed)(void))
{
    static int started;
    if (started || !ultrasound_present()) return;
    started = 1;
    changed_cb = changed;
    if (!fake_file && ace.on_disconnect) {
        int rc = ace.on_disconnect(disconnected);
        if (rc != 0) fprintf(stderr, "ultrasound motion: no disconnect handler (%d): a restart of ace_sensorsd goes unnoticed\n", rc);
    }
    pthread_t t;
    if (pthread_create(&t, NULL, fake_file ? fake_thread : worker_thread, NULL) == 0) pthread_detach(t);
}

static void wake_worker(void)
{
    pthread_once(&cv_once, cv_setup);
    pthread_mutex_lock(&mu);
    woken = 1;
    pthread_cond_signal(&cv);
    pthread_mutex_unlock(&mu);
}

int ultrasound_enable(int set)
{
    if (set >= 0) {
        int on = set != 0;
        if (atomic_exchange(&enabled, on) != on) {
            fprintf(stderr, "ultrasound motion: switched %s\n", on ? "on" : "off");
            wake_worker();
        }
    }
    return atomic_load(&enabled);
}

void ultrasound_mute(int on)
{
    on = on != 0;
    if (atomic_exchange(&muted, on) != on) wake_worker();
}

int ultrasound_range(int set)
{
    if (set >= 0) {
        int v = clamp_level(set);
        if (atomic_exchange(&range_val, v) != v) wake_worker();
    }
    return atomic_load(&range_val);
}

int ultrasound_sensitivity(int set)
{
    if (set >= 0) {
        int v = clamp_level(set);
        if (atomic_exchange(&sens_val, v) != v) wake_worker();
    }
    return atomic_load(&sens_val);
}

int ultrasound_motion(void) { return atomic_load(&muted) ? -1 : atomic_load(&motion); }   /* muted at once, not when the worker woke */
