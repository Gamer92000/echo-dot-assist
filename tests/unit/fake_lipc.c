#include "fake_lipc.h"
#include <pthread.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static const char *const names[] = { "MainVolume", "TTSVolume", "Mute" };
static int values[] = { 20, 19, 0 };
static char output_device[64] = "SPEAKER##";
static int hold_output_device;
static char a2dp_request[32];
static char eq_json[256] = "{\"bands\":[{\"name\":\"BASS\",\"level\":0},{\"name\":\"MIDRANGE\",\"level\":0},{\"name\":\"TREBLE\",\"level\":0}]}";
static char arbitration_json[512] = "{\"sequenceID\":0,\"voiceEnergy\":8717,\"ambientEnergy\":62048}";
static char wakeword_metadata[160];
static int listening_mode;
static int lasp_set_calls, lasp_set_history[16];
static char lasp_events[32][32];
static int lasp_event_count;
static int fail_get, fail_string_get, fail_string_set, fail_set, fail_arbitration_get;
static int delay_ms, set_started, string_get_calls, string_set_calls, arbitration_get_calls;
static void (*event_callback)(void *, const char *, void *, void *);
static int subscribe_count;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

struct fake_lipc_event { const char *source, *name; };

static void record_lasp_event(const char *event)
{
    if (lasp_event_count < 32) snprintf(lasp_events[lasp_event_count++], sizeof lasp_events[0], "%s", event);
}

static int index_of(const char *name)
{
    for (int i = 0; i < 3; i++) if (!strcmp(name, names[i])) return i;
    return -1;
}

void FakeLipcReset(void)
{
    pthread_mutex_lock(&lock);
    values[0] = 20; values[1] = 19; values[2] = 0;
    strcpy(output_device, "SPEAKER##");
    hold_output_device = 0;
    a2dp_request[0] = 0;
    snprintf(arbitration_json, sizeof arbitration_json, "%s", "{\"sequenceID\":0,\"voiceEnergy\":8717,\"ambientEnergy\":62048}");
    wakeword_metadata[0] = 0;
    snprintf(eq_json, sizeof eq_json, "%s", "{\"bands\":[{\"name\":\"BASS\",\"level\":0},{\"name\":\"MIDRANGE\",\"level\":0},{\"name\":\"TREBLE\",\"level\":0}]}");
    listening_mode = 0;
    lasp_set_calls = 0;
    lasp_event_count = 0;
    memset(lasp_events, 0, sizeof lasp_events);
    memset(lasp_set_history, 0, sizeof lasp_set_history);
    fail_get = fail_string_get = fail_string_set = fail_set = fail_arbitration_get = delay_ms = set_started = 0;
    string_get_calls = string_set_calls = arbitration_get_calls = 0;
    event_callback = NULL; subscribe_count = 0;
    pthread_mutex_unlock(&lock);
}

void FakeLipcSetValue(const char *name, int value)
{
    int i = index_of(name);
    if (i < 0) return;
    pthread_mutex_lock(&lock); values[i] = value; pthread_mutex_unlock(&lock);
}

void FakeLipcSetOutputDevice(const char *value)
{
    pthread_mutex_lock(&lock); snprintf(output_device, sizeof output_device, "%s", value); pthread_mutex_unlock(&lock);
}

void FakeLipcHoldOutputDevice(int hold)
{
    pthread_mutex_lock(&lock); hold_output_device = hold; pthread_mutex_unlock(&lock);
}

void FakeLipcFailGet(int fail) { pthread_mutex_lock(&lock); fail_get = fail; pthread_mutex_unlock(&lock); }
void FakeLipcFailStringGet(int fail) { pthread_mutex_lock(&lock); fail_string_get = fail; pthread_mutex_unlock(&lock); }
void FakeLipcFailStringSet(int fail) { pthread_mutex_lock(&lock); fail_string_set = fail; pthread_mutex_unlock(&lock); }
void FakeLipcFailSet(int fail) { pthread_mutex_lock(&lock); fail_set = fail; pthread_mutex_unlock(&lock); }
void FakeLipcSetDelayMs(unsigned ms) { pthread_mutex_lock(&lock); delay_ms = (int)ms; pthread_mutex_unlock(&lock); }
int FakeLipcGetValue(const char *name) { int i = index_of(name), v = -1; if (i < 0) return -1; pthread_mutex_lock(&lock); v = values[i]; pthread_mutex_unlock(&lock); return v; }
int FakeLipcGetListeningMode(void) { int v; pthread_mutex_lock(&lock); v = listening_mode; pthread_mutex_unlock(&lock); return v; }
int FakeLipcLaspSetCalls(void) { int n; pthread_mutex_lock(&lock); n = lasp_set_calls; pthread_mutex_unlock(&lock); return n; }
int FakeLipcLaspSetValueAt(int index) { int v = -1; pthread_mutex_lock(&lock); if (index >= 0 && index < lasp_set_calls && index < 16) v = lasp_set_history[index]; pthread_mutex_unlock(&lock); return v; }
void FakeLipcSetListeningMode(int value) { pthread_mutex_lock(&lock); listening_mode = value; pthread_mutex_unlock(&lock); }
void FakeLipcStreamStopped(void) { pthread_mutex_lock(&lock); listening_mode = 0; record_lasp_event("stream-stopped-cli"); pthread_mutex_unlock(&lock); }
int FakeLipcStringGetCalls(void) { int n; pthread_mutex_lock(&lock); n = string_get_calls; pthread_mutex_unlock(&lock); return n; }
int FakeLipcStringSetCalls(void) { int n; pthread_mutex_lock(&lock); n = string_set_calls; pthread_mutex_unlock(&lock); return n; }
const char *FakeLipcGetEqJson(void) { return eq_json; }
void FakeLipcSetEqJson(const char *json) { pthread_mutex_lock(&lock); if (json && strlen(json) < sizeof eq_json) { snprintf(eq_json, sizeof eq_json, "%s", json); record_lasp_event("eq-wrapper"); } pthread_mutex_unlock(&lock); }
void FakeLipcSetArbitrationJson(const char *json) { pthread_mutex_lock(&lock); if (json && strlen(json) < sizeof arbitration_json) snprintf(arbitration_json, sizeof arbitration_json, "%s", json); pthread_mutex_unlock(&lock); }
void FakeLipcFailArbitrationGet(int fail) { pthread_mutex_lock(&lock); fail_arbitration_get = fail; pthread_mutex_unlock(&lock); }
const char *FakeLipcGetWakewordMetadata(void) { return wakeword_metadata; }
int FakeLipcArbitrationGetCalls(void) { int n; pthread_mutex_lock(&lock); n = arbitration_get_calls; pthread_mutex_unlock(&lock); return n; }
int FakeLipcLaspEventCount(void) { int n; pthread_mutex_lock(&lock); n = lasp_event_count; pthread_mutex_unlock(&lock); return n; }
const char *FakeLipcLaspEventAt(int index) { const char *event = ""; pthread_mutex_lock(&lock); if (index >= 0 && index < lasp_event_count) event = lasp_events[index]; pthread_mutex_unlock(&lock); return event; }
const char *FakeLipcGetOutputDevice(void) { return output_device; }
const char *FakeLipcA2dpRequest(void) { return a2dp_request; }
int FakeLipcSetStarted(void) { int n; pthread_mutex_lock(&lock); n = set_started; pthread_mutex_unlock(&lock); return n; }
int FakeLipcSubscribeCount(void) { int n; pthread_mutex_lock(&lock); n = subscribe_count; pthread_mutex_unlock(&lock); return n; }
void FakeLipcEmitEvent(const char *source, const char *name)
{
    void (*callback)(void *, const char *, void *, void *);
    struct fake_lipc_event event = { source, name };
    pthread_mutex_lock(&lock); callback = event_callback; pthread_mutex_unlock(&lock);
    if (callback && name) callback(values, name, &event, NULL);
}

void *LipcOpenNoName(void) { return values; }
void LipcClose(void *client) { (void)client; }

int LipcSetEventCallback(void *client, void (*callback)(void *, const char *, void *, void *))
{
    (void)client;
    pthread_mutex_lock(&lock); event_callback = callback; pthread_mutex_unlock(&lock);
    return 0;
}

int LipcSubscribe(void *client, const char *source)
{
    (void)client;
    if (strcmp(source, "com.doppler.audiod")) return -1;
    pthread_mutex_lock(&lock); subscribe_count++; pthread_mutex_unlock(&lock);
    return 0;
}

const char *LipcGetEventName(void *event) { return ((struct fake_lipc_event *)event)->name; }
const char *LipcGetEventSource(void *event) { return ((struct fake_lipc_event *)event)->source; }

int LipcGetIntProperty(void *client, const char *service, const char *property, int *value)
{
    int i = index_of(property), failed;
    (void)client; (void)service;
    pthread_mutex_lock(&lock); failed = fail_get; if (!failed && i >= 0) *value = values[i]; pthread_mutex_unlock(&lock);
    return failed || i < 0 ? -1 : 0;
}

int LipcSetIntProperty(void *client, const char *service, const char *property, int value)
{
    int i = index_of(property), failed, wait_ms;
    struct timespec wait;
    (void)client;
    pthread_mutex_lock(&lock); set_started++; failed = fail_set > 0; if (failed) fail_set--; wait_ms = delay_ms; pthread_mutex_unlock(&lock);
    wait.tv_sec = wait_ms / 1000; wait.tv_nsec = (long)(wait_ms % 1000) * 1000000L;
    if (wait_ms) nanosleep(&wait, NULL);
    if (failed) {
        if (!strcmp(service, "com.doppler.lasp")) {
            pthread_mutex_lock(&lock); lasp_set_calls++; if (lasp_set_calls <= 16) lasp_set_history[lasp_set_calls - 1] = value; pthread_mutex_unlock(&lock);
            if (!strcmp(property, "LASP_CMD_NOTIFY_ASR_STREAM_STOPPED")) {
                pthread_mutex_lock(&lock); record_lasp_event("stream-stopped-fail"); pthread_mutex_unlock(&lock);
            }
        }
        return -1;
    }
    pthread_mutex_lock(&lock);
    if (!strcmp(service, "com.doppler.audiod") && i >= 0) values[i] = value;
    else if (!strcmp(service, "com.doppler.lasp") && !strcmp(property, "LASP_CMD_SET_LISTENING_MODE") && (value == 0 || value == 1)) {
        listening_mode = value;
        lasp_set_calls++; if (lasp_set_calls <= 16) lasp_set_history[lasp_set_calls - 1] = value;
        record_lasp_event(value ? "listening-on" : "listening-off");
    } else if (!strcmp(service, "com.doppler.lasp") && !strcmp(property, "LASP_CMD_NOTIFY_ASR_STREAM_STOPPED") && value == 1) {
        listening_mode = 0;
        lasp_set_calls++; if (lasp_set_calls <= 16) lasp_set_history[lasp_set_calls - 1] = value;
        record_lasp_event("stream-stopped");
    }
    else { pthread_mutex_unlock(&lock); return -1; }
    pthread_mutex_unlock(&lock);
    return 0;
}

int LipcGetStringProperty(void *client, const char *service, const char *property, char **value)
{
    int failed;
    (void)client;
    if (!value) return -1;
    *value = NULL;
    pthread_mutex_lock(&lock);
    failed = fail_string_get;
    string_get_calls++;
    if (!strcmp(service, "com.doppler.lasp") && !strcmp(property, "LASP_CMD_REQUEST_ARBITRATION_JSON")) {
        int side_effect_failure = fail_arbitration_get > 0;
        arbitration_get_calls++;
        listening_mode = 1;
        record_lasp_event("arbitration-get");
        if (side_effect_failure) { fail_arbitration_get--; failed = 1; }
        else if (!failed) {
            size_t n = strlen(arbitration_json) + 1;
            *value = malloc(n);
            if (*value) memcpy(*value, arbitration_json, n);
            else failed = 1;
        }
        pthread_mutex_unlock(&lock);
        return failed ? -1 : 0;
    }
    if (!failed) {
        if (!strcmp(service, "com.doppler.audiod") && !strcmp(property, "OutputDevice")) {
            size_t n = strlen(output_device) + 1;
            *value = malloc(n);
            if (*value) memcpy(*value, output_device, n);
        } else if (!strcmp(service, "com.doppler.lasp") && !strcmp(property, "LASP_CMD_GET_ASP_DEBUG_INFO")) {
            char debug[64];
            int n = snprintf(debug, sizeof debug, "{\"InListeningMode\":%s}", listening_mode ? "true" : "false") + 1;
            *value = malloc((size_t)n);
            if (*value) memcpy(*value, debug, (size_t)n);
        } else if (!strcmp(service, "com.doppler.lasp") && !strcmp(property, "LASP_CMD_GET_USER_EQ_INFO")) {
            size_t n = strlen(eq_json) + 1;
            *value = malloc(n);
            if (*value) memcpy(*value, eq_json, n);
        }
        else failed = 1;
        if (!*value) failed = 1;
    }
    pthread_mutex_unlock(&lock);
    return failed ? -1 : 0;
}

int LipcSetStringProperty(void *client, const char *service, const char *property, const char *value)
{
    int failed, wait_ms;
    struct timespec wait;
    (void)client;
    pthread_mutex_lock(&lock);
    failed = fail_string_set > 0;
    if (failed) fail_string_set--;
    string_set_calls++;
    wait_ms = delay_ms;
    pthread_mutex_unlock(&lock);
    wait.tv_sec = wait_ms / 1000; wait.tv_nsec = (long)(wait_ms % 1000) * 1000000L;
    if (wait_ms) nanosleep(&wait, NULL);
    if (failed) return -1;
    pthread_mutex_lock(&lock);
    if (!strcmp(service, "com.doppler.lasp") && !strcmp(property, "LASP_CMD_SET_WAKEWORD_METADATA") && value && strlen(value) < sizeof wakeword_metadata) {
        snprintf(wakeword_metadata, sizeof wakeword_metadata, "%s", value);
        record_lasp_event("metadata-set");
    } else if (!strcmp(service, "com.doppler.lasp") && !strcmp(property, "LASP_CMD_SET_USER_EQ_INFO") && value && strlen(value) < sizeof eq_json) {
        snprintf(eq_json, sizeof eq_json, "%s", value);
        record_lasp_event("eq-set");
    } else if (!strcmp(service, "com.doppler.audiod") && !strcmp(property, "A2DPSourceConnect") &&
               value && strlen(value) == 14 && value[1] == ':' && (value[0] == '0' || value[0] == '1')) {
        snprintf(a2dp_request, sizeof a2dp_request, "%s", value);
        if (!hold_output_device) snprintf(output_device, sizeof output_device, "%s", value[0] == '1' ? "BT##Test" : "SPEAKER##");
    } else {
        pthread_mutex_unlock(&lock);
        return -1;
    }
    pthread_mutex_unlock(&lock);
    return 0;
}

void LipcFreeString(char *value) { free(value); }
