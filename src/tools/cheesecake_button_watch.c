#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

static const char *const services[] = { "com.doppler.audiod", "com.doppler.buttond" };
static const char *const property_names[] = {
    "MainVolume", "TTSVolume", "Mute", "AllowMic", "SilenceMic"
};
static const char *const input_names[] = {
    "gpio-keys", "gpio-privacy-button", "gpio-privacy-state"
};
static const char *const privacy_state_path = "/sys/devices/platform/gpio-privacy/state";
static volatile sig_atomic_t stopping;

struct lipc_api {
    void *(*open_client)(void);
    void (*close_client)(void *);
    int (*get_int_property)(void *, const char *, const char *, int *);
    int (*set_event_callback)(void *, void (*)(void *, const char *, void *, void *));
    int (*subscribe)(void *, const char *);
    const char *(*event_name)(void *);
    const char *(*event_source)(void *);
    void (*rewind_params)(void *);
    int (*get_int_param)(void *, int *);
    int (*get_string_param)(void *, const char **);
    int (*get_int64_param)(void *, int64_t *);
    int (*get_uint64_param)(void *, uint64_t *);
} lipc;

struct input_device {
    int fd;
    const char *name;
    char path[64];
};

static void on_signal(int signo)
{
    (void)signo;
    stopping = 1;
}

static uint64_t monotonic_ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts)) return 0;
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

static void json_string(FILE *out, const char *text)
{
    const unsigned char *p = (const unsigned char *)(text ? text : "");
    fputc('"', out);
    for (; *p; p++) {
        if (*p == '"' || *p == '\\') {
            fputc('\\', out);
            fputc(*p, out);
        } else if (*p < 0x20) {
            fprintf(out, "\\u%04x", *p);
        } else {
            fputc(*p, out);
        }
    }
    fputc('"', out);
}

static void emit_lipc_event(void *handle, const char *source, void *event, void *user_data)
{
    const char *name = NULL, *event_source = NULL;
    int count;
    (void)handle;
    (void)user_data;
    if (lipc.event_name) name = lipc.event_name(event);
    if (lipc.event_source) event_source = lipc.event_source(event);
    lipc.rewind_params(event);

    flockfile(stdout);
    printf("{\"kind\":\"lipc_event\",\"mono_ns\":%" PRIu64 ",\"source\":", monotonic_ns());
    json_string(stdout, event_source ? event_source : source);
    printf(",\"callback_source\":");
    json_string(stdout, source);
    printf(",\"name\":");
    json_string(stdout, name);
    printf(",\"params\":[");
    for (count = 0; count < 16; count++) {
        int int_value;
        int64_t int64_value;
        uint64_t uint64_value;
        const char *string_value;
        int type = 0;
        if (lipc.get_int_param(event, &int_value) == 0) {
            if (count) putchar(',');
            printf("{\"type\":\"int\",\"value\":%d}", int_value);
            type = 1;
        } else if (lipc.get_string_param(event, &string_value) == 0) {
            if (count) putchar(',');
            printf("{\"type\":\"string\",\"value\":");
            json_string(stdout, string_value);
            putchar('}');
            type = 1;
        } else if (lipc.get_int64_param && lipc.get_int64_param(event, &int64_value) == 0) {
            if (count) putchar(',');
            printf("{\"type\":\"int64\",\"value\":%" PRId64 "}", int64_value);
            type = 1;
        } else if (lipc.get_uint64_param && lipc.get_uint64_param(event, &uint64_value) == 0) {
            if (count) putchar(',');
            printf("{\"type\":\"uint64\",\"value\":%" PRIu64 "}", uint64_value);
            type = 1;
        }
        if (!type) break;
    }
    printf("],\"params_tail\":\"end_or_unsupported\"}\n");
    fflush(stdout);
    funlockfile(stdout);
}

static int load_lipc(void **library)
{
    *library = dlopen("liblipc.so", RTLD_NOW);
    if (!*library) {
        fprintf(stderr, "cheesecake-button-watch: cannot load liblipc.so: %s\n", dlerror());
        return -1;
    }
#define LOAD_REQUIRED(member, symbol) do { \
    *(void **)(&lipc.member) = dlsym(*library, symbol); \
    if (!lipc.member) { \
        fprintf(stderr, "cheesecake-button-watch: missing liblipc symbol %s\n", symbol); \
        return -1; \
    } \
} while (0)
    LOAD_REQUIRED(open_client, "LipcOpenNoName");
    LOAD_REQUIRED(close_client, "LipcClose");
    LOAD_REQUIRED(get_int_property, "LipcGetIntProperty");
    LOAD_REQUIRED(set_event_callback, "LipcSetEventCallback");
    LOAD_REQUIRED(subscribe, "LipcSubscribe");
    LOAD_REQUIRED(event_name, "LipcGetEventName");
    LOAD_REQUIRED(event_source, "LipcGetEventSource");
    LOAD_REQUIRED(rewind_params, "LipcRewindParams");
    LOAD_REQUIRED(get_int_param, "LipcGetIntParam");
    LOAD_REQUIRED(get_string_param, "LipcGetStringParam");
#undef LOAD_REQUIRED
    *(void **)(&lipc.get_int64_param) = dlsym(*library, "LipcGetInt64Param");
    *(void **)(&lipc.get_uint64_param) = dlsym(*library, "LipcGetUInt64Param");
    return 0;
}

static int read_privacy_state(int *state)
{
    FILE *file = fopen(privacy_state_path, "r");
    int rc;
    if (!file) return -1;
    rc = fscanf(file, "%d", state);
    fclose(file);
    return rc == 1 ? 0 : -1;
}

static void emit_snapshot(void *client, int include_privacy_state)
{
    int state, i;
    flockfile(stdout);
    printf("{\"kind\":\"snapshot\",\"mono_ns\":%" PRIu64 ",\"properties\":{", monotonic_ns());
    for (i = 0; i < (int)(sizeof property_names / sizeof *property_names); i++) {
        int value = 0;
        int rc = lipc.get_int_property(client, services[0], property_names[i], &value);
        if (i) putchar(',');
        json_string(stdout, property_names[i]);
        printf(":{\"rc\":%d,\"value\":", rc);
        if (rc) printf("null"); else printf("%d", value);
        putchar('}');
    }
    printf("},\"privacy_state\":");
    if (!include_privacy_state || read_privacy_state(&state)) printf("null"); else printf("%d", state);
    printf("}\n");
    fflush(stdout);
    funlockfile(stdout);
}

static const char *event_type_name(unsigned short type)
{
    if (type == EV_KEY) return "EV_KEY";
    if (type == EV_SW) return "EV_SW";
    return "EV_OTHER";
}

static const char *event_code_name(unsigned short type, unsigned short code)
{
    if (type == EV_KEY) {
        if (code == KEY_HELP) return "KEY_HELP";
        if (code == KEY_VOLUMEUP) return "KEY_VOLUMEUP";
        if (code == KEY_VOLUMEDOWN) return "KEY_VOLUMEDOWN";
        if (code == KEY_MUTE) return "KEY_MUTE";
    }
    if (type == EV_SW && code == SW_MUTE_DEVICE) return "SW_MUTE_DEVICE";
    return NULL;
}

static void emit_input_event(const struct input_device *device, const struct input_event *event)
{
    const char *code_name = event_code_name(event->type, event->code);
    flockfile(stdout);
    printf("{\"kind\":\"input_event\",\"mono_ns\":%" PRIu64 ",\"device\":", monotonic_ns());
    json_string(stdout, device->name);
    printf(",\"device_path\":");
    json_string(stdout, device->path);
    printf(",\"event_sec\":%" PRId64 ",\"event_usec\":%" PRId64 ",\"type\":", (int64_t)event->time.tv_sec, (int64_t)event->time.tv_usec);
    json_string(stdout, event_type_name(event->type));
    printf(",\"code\":%u,\"code_name\":", event->code);
    if (code_name) json_string(stdout, code_name); else printf("null");
    printf(",\"value\":%d}\n", event->value);
    fflush(stdout);
    funlockfile(stdout);
}

static int find_inputs(struct input_device devices[], size_t count)
{
    DIR *dir = opendir("/dev/input");
    struct dirent *entry;
    size_t i;
    if (!dir) {
        perror("cheesecake-button-watch: opendir /dev/input");
        return -1;
    }
    for (i = 0; i < count; i++) {
        devices[i].fd = -1;
        devices[i].name = input_names[i];
    }
    while ((entry = readdir(dir))) {
        char path[64], actual_name[256] = {0};
        int fd, idx;
        if (strncmp(entry->d_name, "event", 5)) continue;
        snprintf(path, sizeof path, "/dev/input/%s", entry->d_name);
        fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0 || ioctl(fd, EVIOCGNAME(sizeof actual_name), actual_name) < 0) {
            if (fd >= 0) close(fd);
            continue;
        }
        for (idx = 0; idx < (int)count; idx++) {
            if (!strcmp(actual_name, devices[idx].name)) {
                if (devices[idx].fd >= 0) {
                    fprintf(stderr, "cheesecake-button-watch: duplicate input device %s\n", actual_name);
                    close(fd);
                    closedir(dir);
                    return -1;
                }
                devices[idx].fd = fd;
                snprintf(devices[idx].path, sizeof devices[idx].path, "%s", path);
                fd = -1;
                break;
            }
        }
        if (fd >= 0) close(fd);
    }
    closedir(dir);
    for (i = 0; i < count; i++) {
        if (devices[i].fd < 0) {
            fprintf(stderr, "cheesecake-button-watch: input device %s not found or unreadable\n", devices[i].name);
            return -1;
        }
    }
    return 0;
}

static int parse_duration(const char *text, int *seconds)
{
    char *end;
    long value;
    errno = 0;
    value = strtol(text, &end, 10);
    if (errno || end == text || *end || value < 5 || value > 900) return -1;
    *seconds = (int)value;
    return 0;
}

int main(int argc, char **argv)
{
    void *library = NULL, *event_client = NULL, *property_client = NULL;
    struct input_device devices[3] = { { .fd = -1 }, { .fd = -1 }, { .fd = -1 } };
    struct pollfd pollfds[3];
    int duration = 180, i, rc = 1, lipc_only = 0;
    int service_count, input_count;
    uint64_t deadline, next_sample;

    if (argc > 1 && !strcmp(argv[1], "--lipc-only")) {
        lipc_only = 1;
        argv++;
        argc--;
    }
    if (argc > 2 || (argc == 2 && parse_duration(argv[1], &duration))) {
        fprintf(stderr, "usage: cheesecake-button-watch [--lipc-only] [5..900 seconds]\n");
        return 2;
    }
    service_count = lipc_only ? 1 : (int)(sizeof services / sizeof *services);
    input_count = lipc_only ? 0 : (int)(sizeof devices / sizeof *devices);
    if (load_lipc(&library) || (!lipc_only && find_inputs(devices, (size_t)input_count))) goto done;
    event_client = lipc.open_client();
    property_client = lipc.open_client();
    if (!event_client || !property_client) {
        fprintf(stderr, "cheesecake-button-watch: LipcOpenNoName failed\n");
        goto done;
    }
    if (lipc.set_event_callback(event_client, emit_lipc_event) != 0) {
        fprintf(stderr, "cheesecake-button-watch: LipcSetEventCallback failed\n");
        goto done;
    }
    for (i = 0; i < service_count; i++) {
        if (lipc.subscribe(event_client, services[i]) != 0) {
            fprintf(stderr, "cheesecake-button-watch: LipcSubscribe failed for %s\n", services[i]);
            goto done;
        }
    }

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    deadline = monotonic_ns() + (uint64_t)duration * 1000000000u;
    next_sample = 0;
    flockfile(stdout);
    printf("{\"kind\":\"ready\",\"mono_ns\":%" PRIu64 ",\"duration_sec\":%d,\"services\":[", monotonic_ns(), duration);
    for (i = 0; i < service_count; i++) {
        if (i) putchar(',');
        json_string(stdout, services[i]);
    }
    printf("],\"inputs\":[");
    for (i = 0; i < input_count; i++) {
        if (i) putchar(',');
        json_string(stdout, devices[i].name);
    }
    printf("]}\n");
    fflush(stdout);
    funlockfile(stdout);
    emit_snapshot(property_client, !lipc_only);
    next_sample = monotonic_ns() + 500000000u;

    for (i = 0; i < input_count; i++) {
        pollfds[i].fd = devices[i].fd;
        pollfds[i].events = POLLIN;
        pollfds[i].revents = 0;
    }
    while (!stopping && monotonic_ns() < deadline) {
        uint64_t now = monotonic_ns();
        int timeout = 250;
        if (now >= next_sample) {
            emit_snapshot(property_client, !lipc_only);
            next_sample = now + 500000000u;
        }
        if (deadline > now && (deadline - now) / 1000000u < (uint64_t)timeout)
            timeout = (int)((deadline - now) / 1000000u);
        if (poll(pollfds, input_count, timeout) < 0) {
            if (errno == EINTR) continue;
            perror("cheesecake-button-watch: poll");
            goto done;
        }
        for (i = 0; i < input_count; i++) {
            if (pollfds[i].revents & POLLIN) {
                struct input_event events[32];
                ssize_t bytes = read(pollfds[i].fd, events, sizeof events);
                size_t n, count;
                if (bytes < 0 && errno != EAGAIN && errno != EINTR) {
                    perror("cheesecake-button-watch: read input event");
                    goto done;
                }
                count = bytes > 0 ? (size_t)bytes / sizeof events[0] : 0;
                for (n = 0; n < count; n++)
                    if (events[n].type == EV_KEY || events[n].type == EV_SW)
                        emit_input_event(&devices[i], &events[n]);
            }
        }
    }
    rc = 0;

done:
    for (i = 0; i < (int)(sizeof devices / sizeof *devices); i++) if (devices[i].fd >= 0) close(devices[i].fd);
    if (event_client) lipc.close_client(event_client);
    if (property_client) lipc.close_client(property_client);
    if (library) dlclose(library);
    if (!rc) {
        flockfile(stdout);
        printf("{\"kind\":\"stopped\",\"mono_ns\":%" PRIu64 "}\n", monotonic_ns());
        fflush(stdout);
        funlockfile(stdout);
    }
    return rc;
}
