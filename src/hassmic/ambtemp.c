/*
 * Ambient room temperature sensor (AMBTEMP), recovered from laser NS6575/8349.
 *
 * Stock atsd polls the top-board I2C temperature sensor (TMP112 at 2-004b or
 * AS6200 at 2-0048) plus thermistors/load every 15 s and runs a TFLite thermal
 * compensation model.
 *
 * Two sources are used together:
 *   1. Direct libambienttemp.so (ATS_RegisterClient / ATS_GetCurrentTemperature)
 *      for an immediate reading on enable and 30 s updates (libambtempsensor.so
 *      in ace_sensorsd uses a 300 s timer and emits nothing on start).
 *   2. ace_sensorsd "AMBTEMP" virtual sensor on stream 0x0a
 *      (ACE_SENSORS_STREAM_AMBIENT_TEMP), 16-byte aceSensors02_scalar_s records:
 *        [0..7]   uint64_t timestamp_ns
 *        [8..11]  float    temperature_c
 *        [12..15] uint32_t reserved (0)
 *
 * Both shared libraries are loaded with dlopen so models without them and the
 * PC test build link without stubs.  aceSensors_deinit() is never called because
 * libace_sensors_client is process-global and shared with ultrasound.c.
 */
#include "ambtemp.h"
#include <dlfcn.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define RETRY_SECS    5
#define ATS_POLL_SECS 30
#define MIN_DELTA_C   0.05f   /* ESPHome reports 0.1 C precision; skip sub-0.05 C jitter */

/* ---------------------------------------------------------------- pure helpers */

int ambtemp_select_sensor(const aceSensors_sensorDesc_t *list, uint32_t count, uint32_t *sensor_id_out)
{
    uint32_t fallback_id = 0;
    int have_fallback = 0;
    if (!list || !count) return -1;
    for (uint32_t i = 0; i < count; i++) {
        if (!strncmp(list[i].name, "AMBTEMP", sizeof list[i].name)) {
            if (sensor_id_out) *sensor_id_out = list[i].id;
            return 0;
        }
        if (!have_fallback && list[i].stream == ACE_SENSORS_STREAM_AMBIENT_TEMP) {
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

int ambtemp_parse_record(const uint8_t *data, size_t len, float *celsius_out, uint64_t *ts_ns_out)
{
    uint64_t ts_ns;
    float c;
    if (!data || len < 16) return -1;
    memcpy(&ts_ns, data, sizeof ts_ns);
    memcpy(&c, data + 8, sizeof c);
    if (!isfinite(c) || c <= -50.0f || c >= 100.0f) return -1;
    if (celsius_out) *celsius_out = c;
    if (ts_ns_out) *ts_ns_out = ts_ns;
    return 0;
}

/* ---------------------------------------------------------------- dynamic libraries */

struct ace_api {
    int  (*init)(void);
    int  (*get_count)(uint32_t, uint32_t *);
    int  (*get_list)(uint32_t, uint32_t *, aceSensors_sensorDesc_t *);
    int  (*attach)(uint32_t, const aceSensors_clientConfig_t *, uint32_t *);
    int  (*detach)(uint32_t);
    int  (*start_stream)(uint32_t, aceSensors_dataCallback_t, void *);
    int  (*stop_stream)(uint32_t);
};

typedef struct {
    void (*on_registered)(int status, uint16_t client_id, double temp, int accuracy);
    void (*on_temp_changed)(double temp);
    void (*on_acc_changed)(int accuracy);
} ats_callbacks_t;

struct ats_api {
    int loaded;
    int (*register_client)(const ats_callbacks_t *cbs, const double *threshold);
    int (*deregister_client)(uint16_t client_id);
    int (*get_temp)(uint16_t client_id, double *temp_out);
};

static struct ace_api ace;
static struct ats_api ats;

static int load_ace(void)
{
    void *h = dlopen("libace_sensors_client.so", RTLD_NOW);
    if (!h) return 0;
    *(void **)&ace.init         = dlsym(h, "aceSensors_init");
    *(void **)&ace.get_count    = dlsym(h, "aceSensors_getSensorsCount");
    *(void **)&ace.get_list     = dlsym(h, "aceSensors_getSensorList");
    *(void **)&ace.attach       = dlsym(h, "aceSensors_attachSensor");
    *(void **)&ace.detach       = dlsym(h, "aceSensors_detachSensor");
    *(void **)&ace.start_stream = dlsym(h, "aceSensors_startStream");
    *(void **)&ace.stop_stream  = dlsym(h, "aceSensors_stopStream");
    return ace.init && ace.get_count && ace.get_list &&
           ace.attach && ace.detach && ace.start_stream && ace.stop_stream;
}

static int load_ats(void)
{
    if (!ats.loaded) {
        ats.loaded = 1;
        void *h = dlopen("libambienttemp.so", RTLD_NOW);
        if (h) {
            *(void **)&ats.register_client   = dlsym(h, "ATS_RegisterClient");
            *(void **)&ats.deregister_client = dlsym(h, "ATS_DeregisterClient");
            *(void **)&ats.get_temp          = dlsym(h, "ATS_GetCurrentTemperature");
        }
    }
    return ats.register_client && ats.deregister_client && ats.get_temp;
}

/* ---------------------------------------------------------------- state & worker */

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  cv = PTHREAD_COND_INITIALIZER;

static atomic_int enabled;
static atomic_int ats_client_id = -1;
static _Atomic uint32_t temp_bits;   /* IEEE-754 float bits; initialized to NAN in init_nan() */
static int present = -1, have_ace_sensor;
static uint32_t sensor_id;
static const char *fake_file;
static void (*changed_cb)(void);

static uint32_t f2u(float f) { uint32_t u; memcpy(&u, &f, sizeof u); return u; }
static float    u2f(uint32_t u) { float f; memcpy(&f, &u, sizeof f); return f; }

static void init_nan(void)
{
    static int done;
    if (!done) { done = 1; atomic_store(&temp_bits, f2u(NAN)); }
}

static void set_temp(float c)
{
    float prev = u2f(atomic_load(&temp_bits));
    int was_nan = isnan(prev), now_nan = isnan(c);
    if (was_nan && now_nan) return;
    if (!was_nan && !now_nan && fabsf(c - prev) < MIN_DELTA_C) return;
    atomic_store(&temp_bits, f2u(c));
    if (!now_nan) fprintf(stderr, "ambient temperature: %.1f C\n", c);
    if (changed_cb) changed_cb();
}

static void ats_on_registered(int status, uint16_t cid, double temp, int accuracy)
{
    (void)accuracy;
    if (status == 0) {
        atomic_store(&ats_client_id, (int)cid);
        if (atomic_load(&enabled) && isfinite(temp) && temp > -50.0 && temp < 100.0)
            set_temp((float)temp);
    }
}

static void ats_on_temp_changed(double temp)
{
    if (atomic_load(&enabled) && isfinite(temp) && temp > -50.0 && temp < 100.0)
        set_temp((float)temp);
}

static void ats_on_acc_changed(int accuracy) { (void)accuracy; }

static const ats_callbacks_t ats_cbs = {
    .on_registered   = ats_on_registered,
    .on_temp_changed = ats_on_temp_changed,
    .on_acc_changed  = ats_on_acc_changed,
};

static int data_callback(uint32_t client_id, uint32_t data_bytes,
                         const uint8_t *data, uint32_t sample_count, void *context)
{
    (void)client_id;
    (void)context;
    if (!atomic_load(&enabled) || !data || data_bytes < 16) return 0;
    uint32_t n = data_bytes / 16u;
    if (sample_count && sample_count < n) n = sample_count;
    float last_c = NAN;
    for (uint32_t i = 0; i < n; i++) {
        float c;
        if (ambtemp_parse_record(data + (size_t)i * 16u, 16u, &c, NULL) == 0) last_c = c;
    }
    if (!isnan(last_c)) set_temp(last_c);
    return 0;
}

int ambtemp_present(void)
{
    init_nan();
    if (present >= 0) return present;
    present = 0;
    if ((fake_file = getenv("HASSMIC_FAKE_AMBTEMP"))) {
        present = 1;
        fprintf(stderr, "ambient temperature: available (fake file %s), off unless switched on\n", fake_file);
        return present;
    }
    if (load_ace() && ace.init() == 0) {
        uint32_t count = 0;
        if (ace.get_count(ACE_SENSORS_STREAM_ALL, &count) == 0 && count > 0) {
            aceSensors_sensorDesc_t *list = calloc(count, sizeof *list);
            if (list) {
                if (ace.get_list(ACE_SENSORS_STREAM_ALL, &count, list) == 0 &&
                    ambtemp_select_sensor(list, count, &sensor_id) == 0) {
                    have_ace_sensor = 1;
                    present = 1;
                }
                free(list);
            }
        }
    }
    if (load_ats()) present = 1;
    fprintf(stderr, "ambient temperature: %s", present ? "available, off unless switched on" : "not available");
    if (have_ace_sensor) fprintf(stderr, " (sensor id %u)", sensor_id);
    fputc('\n', stderr);
    return present;
}

static void *fake_thread(void *arg)
{
    (void)arg;
    for (;;) {
        if (!atomic_load(&enabled)) {
            set_temp(NAN);
            usleep(100000);
            continue;
        }
        FILE *f = fopen(fake_file, "r");
        if (f) {
            char buf[64] = "";
            size_t n = fread(buf, 1, sizeof buf - 1, f);
            fclose(f);
            buf[n] = 0;
            char *end = NULL;
            float c = strtof(buf, &end);
            if (end != buf && isfinite(c) && c > -50.0f && c < 100.0f) set_temp(c);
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
    int streaming = 0, ats_registered = 0, warned = 0;
    uint32_t client_id = 0;

    for (;;) {
        int want = atomic_load(&enabled);

        if (want) {
            /* 1. Direct libambienttemp.so for immediate reading + 30 s polling. */
            if (!ats_registered && load_ats()) {
                double thresh = 0.1;
                int rc = ats.register_client(&ats_cbs, &thresh);
                if (rc == 0 || rc == -3) {
                    ats_registered = 1;
                    fprintf(stderr, "ambient temperature: registered with atsd (rc=%d)\n", rc);
                }
            }
            if (ats_registered) {
                int cid = atomic_load(&ats_client_id);
                if (cid >= 0) {
                    double t = -100.0;
                    if (ats.get_temp((uint16_t)cid, &t) == 0 && isfinite(t) && t > -50.0 && t < 100.0)
                        set_temp((float)t);
                }
            }

            /* 2. ace_sensorsd AMBTEMP stream (300 s cadence, backup if atsd direct fails). */
            if (!streaming && have_ace_sensor && ace.init() == 0) {
                aceSensors_clientConfig_t cfg;
                memset(&cfg, 0, sizeof cfg);
                cfg.bufferMode = ACE_SENSORS_BUFFER_COPY;
                int rc = ace.attach(sensor_id, &cfg, &client_id);
                if (rc == 0) {
                    rc = ace.start_stream(client_id, data_callback, NULL);
                    if (rc == 0) {
                        streaming = 1;
                        warned = 0;
                        fprintf(stderr, "ambient temperature: streaming sensor %u (client 0x%x)\n",
                                sensor_id, client_id);
                    } else {
                        ace.detach(client_id);
                    }
                }
                if (!streaming && !warned) {
                    fprintf(stderr, "ambient temperature: ace_sensorsd start failed (rc=%d)\n", rc);
                    warned = 1;
                }
            }

            wait_change((ats_registered || streaming) ? ATS_POLL_SECS : RETRY_SECS);
            continue;
        }

        if (streaming) {
            ace.stop_stream(client_id);
            ace.detach(client_id);
            streaming = 0;
        }
        if (ats_registered) {
            int cid = atomic_exchange(&ats_client_id, -1);
            if (cid >= 0 && ats.deregister_client) ats.deregister_client((uint16_t)cid);
            ats_registered = 0;
        }
        warned = 0;
        set_temp(NAN);
        wait_change(0);
    }
    return NULL;
}

void ambtemp_start(void (*changed)(void))
{
    static int started;
    init_nan();
    if (started || !ambtemp_present()) return;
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

int ambtemp_enable(int set)
{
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
    init_nan();
    return u2f(atomic_load(&temp_bits));
}
