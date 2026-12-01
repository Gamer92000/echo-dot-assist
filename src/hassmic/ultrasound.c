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
 */
#include "ultrasound.h"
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
static pthread_cond_t  cv = PTHREAD_COND_INITIALIZER;

static atomic_int enabled, range_val = ULTRASOUND_RANGE_DEFAULT, sens_val = ULTRASOUND_SENS_DEFAULT;
static atomic_int motion = -1;
static int present = -1;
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
    if (last_state >= 0 && atomic_exchange(&motion, last_state) != last_state) {
        fprintf(stderr, "ultrasound motion: %s (event=0x%x)\n", last_state ? "detected" : "clear", last_ev);
        if (changed_cb) changed_cb();
    }
    return 0;
}

int ultrasound_present(void)
{
    if (present >= 0) return present;
    present = 0;
    if ((fake_file = getenv("HASSMIC_FAKE_ULTRASOUND"))) {
        present = 1;
        fprintf(stderr, "ultrasound motion: available (fake file %s), off unless switched on\n", fake_file);
        return present;
    }
    if (!load_ace()) return 0;
    if (ace.init() != 0) {
        fprintf(stderr, "ultrasound motion: aceSensors_init failed\n");
        return 0;
    }
    uint32_t count = 0;
    if (ace.get_count(ACE_SENSORS_STREAM_ALL, &count) == 0 && count > 0) {
        aceSensors_sensorDesc_t *list = calloc(count, sizeof *list);
        if (list) {
            if (ace.get_list(ACE_SENSORS_STREAM_ALL, &count, list) == 0 &&
                uspd_select_sensor(list, count, &uspd_sensor_id) == 0) {
                present = 1;
            }
            free(list);
        }
    }
    /* Do not call aceSensors_deinit(): libace_sensors_client is process-global
     * and not refcounted, so deinit here would tear down other ACE sensors. */
    fprintf(stderr, "ultrasound motion: %s", present ? "available, off unless switched on" : "no USPD sensor");
    if (present) fprintf(stderr, " (sensor id %u)", uspd_sensor_id);
    fputc('\n', stderr);
    return present;
}

static void *fake_thread(void *arg)
{
    (void)arg;
    for (;;) {
        if (!atomic_load(&enabled)) {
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
    pthread_mutex_lock(&mu);
    if (timeout_secs > 0) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_sec += timeout_secs;
        pthread_cond_timedwait(&cv, &mu, &ts);
    } else {
        pthread_cond_wait(&cv, &mu);
    }
    pthread_mutex_unlock(&mu);
}

static void *worker_thread(void *arg)
{
    (void)arg;
    int streaming = 0, applied_range = -1, applied_sens = -1, warned = 0;
    uint32_t client_id = 0;

    for (;;) {
        int want = atomic_load(&enabled);
        int want_range = atomic_load(&range_val);
        int want_sens = atomic_load(&sens_val);

        if (want && !streaming) {
            lipc_set_int(LASP_PROP_RANGE, want_range);
            lipc_set_int(LASP_PROP_SENS, want_sens);
            lipc_set_int(LASP_PROP_ENABLE, 1);

            int rc = ace.init();
            if (rc == 0) {
                aceSensors_clientConfig_t cfg;
                memset(&cfg, 0, sizeof cfg);
                cfg.bufferMode = ACE_SENSORS_BUFFER_COPY;
                rc = ace.attach(uspd_sensor_id, &cfg, &client_id);
                if (rc == 0) {
                    rc = ace.start_stream(client_id, data_callback, NULL);
                    if (rc == 0) {
                        streaming = 1;
                        applied_range = want_range;
                        applied_sens = want_sens;
                        warned = 0;
                        fprintf(stderr, "ultrasound motion: streaming sensor %u (client 0x%x, range=%s, sensitivity=%s)\n",
                                uspd_sensor_id, client_id,
                                ultrasound_level_values[want_range], ultrasound_level_values[want_sens]);
                        set_motion(0);
                        continue;
                    }
                    ace.detach(client_id);
                }
            }
            if (!warned) {
                fprintf(stderr, "ultrasound motion: failed to start stream (rc=%d), retrying\n", rc);
                warned = 1;
            }
            set_motion(-1);
            wait_change(RETRY_SECS);
            continue;
        }

        if (!want && streaming) {
            ace.stop_stream(client_id);
            ace.detach(client_id);
            lipc_set_int(LASP_PROP_ENABLE, 0);
            streaming = 0;
            applied_range = -1;
            applied_sens = -1;
            warned = 0;
            fprintf(stderr, "ultrasound motion: stopped\n");
            set_motion(-1);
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
    pthread_t t;
    if (pthread_create(&t, NULL, fake_file ? fake_thread : worker_thread, NULL) == 0) pthread_detach(t);
}

static void wake_worker(void)
{
    pthread_mutex_lock(&mu);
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

int ultrasound_motion(void) { return atomic_load(&motion); }
