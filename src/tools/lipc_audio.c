#include <dlfcn.h>
#include <errno.h>
#include <ctype.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const struct { const char *service, *name; int min, max, writable, string; } properties[] = {
    { "com.doppler.audiod", "MainVolume", 0, 100, 1, 0 },
    { "com.doppler.audiod", "TTSVolume", 0, 100, 1, 0 },
    { "com.doppler.audiod", "Mute", 0, 1, 1, 0 },
    { "com.doppler.audiod", "AllowMic", 0, 1, 0, 0 },
    { "com.doppler.audiod", "SilenceMic", 0, 1, 0, 0 },
    { "com.doppler.audiod", "OutputDevice", 0, 0, 0, 1 },
    { "com.doppler.lasp", "LASP_CMD_GET_ASP_DEBUG_INFO", 0, 0, 0, 1 },
    { "com.doppler.lasp", "LASP_CMD_GET_USER_EQ_INFO", 0, 0, 0, 1 },
    { "com.doppler.lasp", "LASP_CMD_SET_LISTENING_MODE", 0, 1, 1, 0 },
    { "com.doppler.lasp", "LASP_CMD_NOTIFY_ASR_STREAM_STOPPED", 1, 1, 1, 0 },
    /* Keep this probe to verified 0/1 NDVC writes; the sensitivity range remains unknown. */
    { "com.doppler.lasp", "LASP_CMD_SET_NDVC_SENSITIVITY", 0, 1, 1, 0 },
    { "com.doppler.lasp", "LASP_CMD_SET_NDVC_BYPASS", 0, 1, 1, 0 },
};

static int property_index(const char *name)
{
    for (size_t i = 0; i < sizeof properties / sizeof *properties; i++)
        if (!strcmp(name, properties[i].name)) return (int)i;
    return -1;
}

static int valid_bt_address(const char *address)
{
    if (!address || strlen(address) != 12) return 0;
    for (int i = 0; i < 12; i++) if (!isxdigit((unsigned char)address[i])) return 0;
    return 1;
}

static int test_transport_paths(const char *fifo, const char *const *files, size_t file_count)
{
    struct stat st;
    int read_fd, write_fd;
    read_fd = open(fifo, O_RDONLY | O_NONBLOCK);
    if (read_fd < 0) {
        fprintf(stderr, "lipc-audio: FIFO read-open check failed: %s\n", strerror(errno));
        return 1;
    }
    if (fstat(read_fd, &st) || !S_ISFIFO(st.st_mode)) {
        close(read_fd);
        fprintf(stderr, "lipc-audio: expected a FIFO\n");
        return 1;
    }
    write_fd = open(fifo, O_WRONLY | O_NONBLOCK);
    if (write_fd < 0) {
        close(read_fd);
        fprintf(stderr, "lipc-audio: FIFO write-open check failed: %s\n", strerror(errno));
        return 1;
    }
    close(write_fd);
    close(read_fd);
    for (size_t i = 0; i < file_count; i++) {
        int fd = open(files[i], O_WRONLY | O_NONBLOCK);
        if (fd < 0) {
            fprintf(stderr, "lipc-audio: log write-open check failed: %s\n", strerror(errno));
            return 1;
        }
        if (fstat(fd, &st) || !S_ISREG(st.st_mode)) {
            close(fd);
            fprintf(stderr, "lipc-audio: expected a regular log file\n");
            return 1;
        }
        close(fd);
    }
    puts("transport-ready");
    return 0;
}

static int listening_state(void *client, int (*get_string)(void *, const char *, const char *, char **),
                           void (*free_string)(char *), int *state)
{
    char *json = NULL, *field, *colon;
    int rc = get_string(client, "com.doppler.lasp", "LASP_CMD_GET_ASP_DEBUG_INFO", &json);
    if (rc || !json) { if (json) free_string(json); return rc ? rc : -1; }
    field = strstr(json, "\"InListeningMode\"");
    colon = field ? strchr(field, ':') : NULL;
    if (colon) {
        colon++;
        while (isspace((unsigned char)*colon)) colon++;
        if (!strncmp(colon, "true", 4)) *state = 1;
        else if (!strncmp(colon, "false", 5)) *state = 0;
        else rc = -1;
    } else rc = -1;
    free_string(json);
    return rc;
}

static int wait_listening_state(void *client, int (*get_string)(void *, const char *, const char *, char **),
                                void (*free_string)(char *), int expected)
{
    for (int i = 0; i < 20; i++) {
        int state;
        if (!listening_state(client, get_string, free_string, &state) && state == expected) return 1;
        usleep(50000);
    }
    return 0;
}

static int test_lasp_listening_mode(void *client, int (*get_string)(void *, const char *, const char *, char **),
                                   void (*free_string)(char *), int (*set_int)(void *, const char *, const char *, int))
{
    int baseline = -1, set_on = 0, set_off = 0, restored = 0;
    int rc = listening_state(client, get_string, free_string, &baseline);
    if (rc) return 1;
    if (baseline) {
        fprintf(stderr, "lipc-audio: refusing listening-state test while AFE is already listening\n");
        return 2;
    }
    if (!set_int(client, "com.doppler.lasp", "LASP_CMD_SET_LISTENING_MODE", 1))
        set_on = wait_listening_state(client, get_string, free_string, 1);
    if (set_on && !set_int(client, "com.doppler.lasp", "LASP_CMD_SET_LISTENING_MODE", 0))
        set_off = wait_listening_state(client, get_string, free_string, 0);
    if (listening_state(client, get_string, free_string, &rc) || rc != baseline) {
        set_int(client, "com.doppler.lasp", "LASP_CMD_SET_LISTENING_MODE", baseline);
        restored = wait_listening_state(client, get_string, free_string, baseline);
    } else restored = 1;
    printf("{\"baseline_in_listening_mode\":%s,\"set_listening_on_seen\":%s,\"set_listening_off_seen\":%s,\"restored_to_baseline\":%s}\n",
           baseline ? "true" : "false", set_on ? "true" : "false", set_off ? "true" : "false",
           restored ? "true" : "false");
    return set_on && set_off && restored ? 0 : 1;
}

static int eq_levels(const char *json, int levels[3])
{
    static const char *const names[] = { "BASS", "MIDRANGE", "TREBLE" };
    if (!json || !strstr(json, "\"bands\"") || !strstr(json, "]}")) return -1;
    for (int i = 0; i < 3; i++) {
        char field[64]; const char *at; char *end; long value;
        snprintf(field, sizeof field, "\"name\":\"%s\",\"level\":", names[i]);
        at = strstr(json, field);
        if (!at || strstr(at + strlen(field), field)) return -1;
        errno = 0;
        value = strtol(at + strlen(field), &end, 10);
        if (errno || end == at + strlen(field) || value < -6 || value > 6 || (*end != '}' && *end != ',')) return -1;
        levels[i] = (int)value;
    }
    return 0;
}

static int test_lasp_eq_set(void *client, int (*get_string)(void *, const char *, const char *, char **),
                            void (*free_string)(char *), int (*set_string)(void *, const char *, const char *, const char *))
{
    char *before = NULL, *after = NULL, *restored_value = NULL;
    int levels[3] = {0}, changed[3] = {0}, actual[3] = {0};
    char requested[256];
    int get_before, set_status = -1, get_after = -1, restore_status = -1, verify_status = -1;
    int changed_matches = 0, restored = 0;
    get_before = get_string(client, "com.doppler.lasp", "LASP_CMD_GET_USER_EQ_INFO", &before);
    if (get_before || !before || !before[0]) {
        printf("{\"get_before_status\":%d,\"error\":\"could not read baseline EQ\"}\n", get_before);
        if (before) free_string(before);
        return 1;
    }
    if (eq_levels(before, levels)) {
        printf("{\"get_before_status\":0,\"error\":\"baseline EQ has an unsupported JSON shape\"}\n");
        free_string(before);
        return 1;
    }
    memcpy(changed, levels, sizeof changed);
    changed[0] += changed[0] == 6 ? -1 : 1;
    snprintf(requested, sizeof requested,
             "{\"bands\":[{\"name\":\"BASS\",\"level\":%d},{\"name\":\"MIDRANGE\",\"level\":%d},{\"name\":\"TREBLE\",\"level\":%d}]}",
             changed[0], changed[1], changed[2]);
    set_status = set_string(client, "com.doppler.lasp", "LASP_CMD_SET_USER_EQ_INFO", requested);
    if (!set_status) {
        get_after = get_string(client, "com.doppler.lasp", "LASP_CMD_GET_USER_EQ_INFO", &after);
        changed_matches = !get_after && !eq_levels(after, actual) && !memcmp(changed, actual, sizeof changed);
    }
    restore_status = set_string(client, "com.doppler.lasp", "LASP_CMD_SET_USER_EQ_INFO", before);
    verify_status = get_string(client, "com.doppler.lasp", "LASP_CMD_GET_USER_EQ_INFO", &restored_value);
    restored = !restore_status && !verify_status && restored_value && !strcmp(before, restored_value);
    printf("{\"get_before_status\":0,\"baseline_levels\":{\"BASS\":%d,\"MIDRANGE\":%d,\"TREBLE\":%d},"
           "\"set_status\":%d,\"get_after_status\":%d,\"changed_levels\":{\"BASS\":%d,\"MIDRANGE\":%d,\"TREBLE\":%d},"
           "\"changed_readback_matches\":%s,\"restore_status\":%d,\"verify_status\":%d,\"restored\":%s}\n",
           levels[0], levels[1], levels[2], set_status, get_after, actual[0], actual[1], actual[2],
           changed_matches ? "true" : "false", restore_status, verify_status, restored ? "true" : "false");
    if (before) free_string(before);
    if (after) free_string(after);
    if (restored_value) free_string(restored_value);
    return set_status == 0 && changed_matches && restored ? 0 : 1;
}

static int test_a2dp_disconnect(void *client, int (*get_string)(void *, const char *, const char *, char **),
                                void (*free_string)(char *), int (*set_string)(void *, const char *, const char *, const char *),
                                const char *address)
{
    char *before = NULL, *after = NULL;
    char request[15];
    int get_before, set_status = -1, get_after = -1, after_speaker = 0;
    char normalized[13];
    get_before = get_string(client, "com.doppler.audiod", "OutputDevice", &before);
    if (get_before || !before) {
        printf("{\"get_before_status\":%d}\n", get_before);
        if (before) free_string(before);
        return 1;
    }
    if (strcmp(before, "SPEAKER##")) {
        printf("{\"refused\":true,\"reason\":\"output_not_on_echo_speaker\"}\n");
        free_string(before);
        return 2;
    }
    for (int i = 0; i < 12; i++) normalized[i] = (char)tolower((unsigned char)address[i]);
    normalized[12] = 0;
    snprintf(request, sizeof request, "0:%s", normalized);
    set_status = set_string(client, "com.doppler.audiod", "A2DPSourceConnect", request);
    get_after = get_string(client, "com.doppler.audiod", "OutputDevice", &after);
    after_speaker = !get_after && after && !strcmp(after, "SPEAKER##");
    printf("{\"baseline_speaker\":true,\"set_status\":%d,\"get_after_status\":%d,\"after_speaker\":%s}\n",
           set_status, get_after, after_speaker ? "true" : "false");
    if (before) free_string(before);
    if (after) free_string(after);
    return !set_status && after_speaker ? 0 : 1;
}

static int parse_value(const char *text, int max, int *value)
{
    char *end;
    long n;
    errno = 0;
    n = strtol(text, &end, 10);
    if (errno || end == text || *end || n < 0 || n > max) return -1;
    *value = (int)n;
    return 0;
}

int main(int argc, char **argv)
{
    void *lib, *client;
    void *(*open_client)(void);
    void (*close_client)(void *);
    int (*get_int)(void *, const char *, const char *, int *);
    int (*set_int)(void *, const char *, const char *, int);
    int (*get_string)(void *, const char *, const char *, char **);
    int (*set_string)(void *, const char *, const char *, const char *);
    void (*free_string)(char *);
    char *string_value = NULL;
    int test_listening, test_eq_set, test_a2dp, property_string;
    int index, rc, value;

    if (argc > 1 && !strcmp(argv[1], "test-transport")) {
        const char *files[3];
        if (argc != 6) {
            fprintf(stderr, "usage: lipc-audio test-transport FIFO LOG1 LOG2 LOG3\n");
            return 2;
        }
        files[0] = argv[3]; files[1] = argv[4]; files[2] = argv[5];
        return test_transport_paths(argv[2], files, 3);
    }

    test_listening = argc == 2 && !strcmp(argv[1], "test-lasp-listening-mode");
    test_eq_set = argc == 2 && !strcmp(argv[1], "test-lasp-eq-set");
    test_a2dp = argc == 3 && !strcmp(argv[1], "test-a2dp-disconnect");
    if (test_a2dp && !valid_bt_address(argv[2])) {
        fprintf(stderr, "lipc-audio: test-a2dp-disconnect requires 12 hexadecimal address digits\n");
        return 2;
    }
    if (!test_listening && !test_eq_set && !test_a2dp && !((argc == 3 && !strcmp(argv[1], "get")) ||
                             (argc == 4 && !strcmp(argv[1], "set")))) {
        fprintf(stderr, "usage: lipc-audio get PROPERTY | set PROPERTY VALUE | test-lasp-listening-mode | test-lasp-eq-set | test-a2dp-disconnect 12_HEX_DIGITS | test-transport FIFO LOG1 LOG2 LOG3\n");
        return 2;
    }
    index = test_listening || test_eq_set || test_a2dp ? -1 : property_index(argv[2]);
    if (!test_listening && !test_eq_set && !test_a2dp && index < 0) {
        fprintf(stderr, "lipc-audio: unsupported property %s\n", argv[2]);
        return 2;
    }
    property_string = !test_listening && !test_eq_set && !test_a2dp && properties[index].string;
    if (!test_listening && !test_eq_set && !test_a2dp && !strcmp(argv[1], "set") && !properties[index].writable) {
        fprintf(stderr, "lipc-audio: %s is read-only in this diagnostic\n", argv[2]);
        return 2;
    }
    if (!test_listening && !test_eq_set && !test_a2dp && !strcmp(argv[1], "set") &&
        (property_string || parse_value(argv[3], properties[index].max, &value) || value < properties[index].min)) {
        fprintf(stderr, "lipc-audio: %s accepts integer values from %d to %d\n",
                argv[2], properties[index].min, properties[index].max);
        return 2;
    }

    lib = dlopen("liblipc.so", RTLD_NOW);
    if (!lib) {
        fprintf(stderr, "lipc-audio: cannot load liblipc.so: %s\n", dlerror());
        return 1;
    }
    *(void **)&open_client = dlsym(lib, "LipcOpenNoName");
    *(void **)&close_client = dlsym(lib, "LipcClose");
    *(void **)&get_int = dlsym(lib, "LipcGetIntProperty");
    *(void **)&set_int = dlsym(lib, "LipcSetIntProperty");
    *(void **)&get_string = dlsym(lib, "LipcGetStringProperty");
    *(void **)&set_string = dlsym(lib, "LipcSetStringProperty");
    *(void **)&free_string = dlsym(lib, "LipcFreeString");
    if (!open_client || !get_int || !set_int) {
        fprintf(stderr, "lipc-audio: liblipc.so is missing a required property symbol\n");
        dlclose(lib);
        return 1;
    }
    if ((property_string || test_listening || test_eq_set || test_a2dp) && (!get_string || !free_string)) {
        fprintf(stderr, "lipc-audio: liblipc.so is missing a required string-property symbol\n");
        dlclose(lib);
        return 1;
    }
    if ((test_eq_set || test_a2dp) && !set_string) {
        fprintf(stderr, "lipc-audio: liblipc.so is missing LipcSetStringProperty\n");
        dlclose(lib);
        return 1;
    }
    client = open_client();
    if (!client) {
        fprintf(stderr, "lipc-audio: LipcOpenNoName failed\n");
        dlclose(lib);
        return 1;
    }

    if (test_listening) {
        rc = test_lasp_listening_mode(client, get_string, free_string, set_int);
    } else if (test_eq_set) {
        rc = test_lasp_eq_set(client, get_string, free_string, set_string);
    } else if (test_a2dp) {
        rc = test_a2dp_disconnect(client, get_string, free_string, set_string, argv[2]);
    } else if (property_string) {
        rc = get_string(client, properties[index].service, properties[index].name, &string_value);
        if (!rc && string_value) printf("%s=%s rc=0\n", argv[2], string_value);
        else {
            if (!rc) rc = -1;
            fprintf(stderr, "lipc-audio: get %s failed (%d)\n", argv[2], rc);
        }
        if (string_value) free_string(string_value);
    } else if (!strcmp(argv[1], "get")) {
        rc = get_int(client, properties[index].service, properties[index].name, &value);
        if (!rc) printf("%s=%d rc=0\n", properties[index].name, value);
        else fprintf(stderr, "lipc-audio: get %s failed (%d)\n", properties[index].name, rc);
    } else {
        rc = set_int(client, properties[index].service, properties[index].name, value);
        if (!rc) printf("set %s=%d rc=0\n", properties[index].name, value);
        else fprintf(stderr, "lipc-audio: set %s=%d failed (%d)\n", properties[index].name, value, rc);
    }

    if (close_client) close_client(client);
    dlclose(lib);
    return rc ? 1 : 0;
}
