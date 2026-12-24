/*
 * pryon_test - run Amazon's stock wake-word model over a raw 16 kHz mono s16le file (or stdin).
 *
 *   pryon_test [-m manifest] [-c chunk_samples] [-x speed] [-p name=value ...] [-A] [file.raw|file.wav]
 *
 * -p pushes a client property before the audio (e.g. -p AlarmState=1): the model then uses its lower accept threshold.
 *
 * Audio is pushed at real-time speed times -x (default 1): the decoder drops audio when its backlog exceeds ~7 s.
 *
 * Prints every result callback, so the meaning of detectionType can be learned.
 * -A requires live micAsr PCM on stdin and exercises LASP metadata/arbitration/stop on one accepted wake.
 */
#include <stdio.h>
#include <zlib.h>
#include <dlfcn.h>
#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <string.h>
#include <unistd.h>
#include "pryon_api.h"

#define DEFAULT_MANIFEST "/system/local/models/keyword/en-US/ALEXA/pryon.manifest"

static int hits;
static int test_lasp_arbitration;
static atomic_int test_complete;
static atomic_int test_status = 1;
static char metadata_json[1 << 17];

static int decode_metadata(const unsigned char *metadata, size_t size, size_t *header)
{
    size_t at = 0;
    z_stream z;
    int status;
    while (metadata && at + 3 < size && at < 64 &&
           !(metadata[at] == 0x1f && metadata[at + 1] == 0x8b && metadata[at + 2] == 8)) at++;
    if (!metadata || at >= 64 || at + 3 >= size) return -1;
    memset(&z, 0, sizeof z);
    z.next_in = (Bytef *)(metadata + at);
    z.avail_in = size - at;
    z.next_out = (Bytef *)metadata_json;
    z.avail_out = sizeof metadata_json - 1;
    if (inflateInit2(&z, 16 + MAX_WBITS) != Z_OK) return -1;
    status = inflate(&z, Z_FINISH);
    inflateEnd(&z);
    metadata_json[sizeof metadata_json - 1 - z.avail_out] = 0;
    if (status != Z_STREAM_END) return -1;
    if (header) *header = at;
    return 0;
}

static int json_long(const char *json, const char *name, long *value)
{
    char field[96], *end;
    const char *at;
    int n = snprintf(field, sizeof field, "\"%s\"", name);
    if (n < 0 || (size_t)n >= sizeof field || !(at = strstr(json, field)) || !(at = strchr(at + n, ':'))) return -1;
    errno = 0;
    *value = strtol(at + 1, &end, 10);
    return errno || end == at + 1 ? -1 : 0;
}

static int json_number(const char *json, const char *name, double *value)
{
    char field[96], *end;
    const char *at;
    int n = snprintf(field, sizeof field, "\"%s\"", name);
    if (n < 0 || (size_t)n >= sizeof field || !(at = strstr(json, field)) || !(at = strchr(at + n, ':'))) return -1;
    errno = 0;
    *value = strtod(at + 1, &end);
    return errno || end == at + 1 || !isfinite(*value) || *value < 0 ? -1 : 0;
}

static int listening_state(const char *json, int *state)
{
    const char *at = strstr(json, "\"InListeningMode\"");
    if (!at || !(at = strchr(at, ':'))) return -1;
    at++;
    while (*at == ' ' || *at == '\t' || *at == '\r' || *at == '\n') at++;
    if (!strncmp(at, "true", 4)) *state = 1;
    else if (!strncmp(at, "false", 5)) *state = 0;
    else return -1;
    return 0;
}

static int debug_state(void *client, int (*get_string)(void *, const char *, const char *, char **),
                       void (*free_string)(char *), int *state)
{
    char *json = NULL;
    int status = get_string(client, "com.doppler.lasp", "LASP_CMD_GET_ASP_DEBUG_INFO", &json);
    if (!status && (!json || listening_state(json, state))) status = -1;
    if (json) free_string(json);
    return status;
}

static int wait_debug_state(void *client, int (*get_string)(void *, const char *, const char *, char **),
                            void (*free_string)(char *), int expected)
{
    for (int i = 0; i < 40; i++) {
        int state;
        if (!debug_state(client, get_string, free_string, &state) && state == expected) return 1;
        usleep(50000);
    }
    return 0;
}

static void test_arbitration(const char *json)
{
    void *lib = NULL, *client = NULL;
    void *(*open_client)(void) = NULL;
    void (*close_client)(void *) = NULL;
    int (*set_int)(void *, const char *, const char *, int) = NULL;
    int (*set_string)(void *, const char *, const char *, const char *) = NULL;
    int (*get_string)(void *, const char *, const char *, char **) = NULL;
    void (*free_string)(char *) = NULL;
    char metadata[128], *reply = NULL;
    long start, end;
    double voice = -1, ambient = -1;
    int baseline = -1, after = -1, entered = 0, restored = 0, stop_cleared = 0;
    int forced_cleanup_attempted = 0, forced_cleanup_succeeded = 0, metadata_status = -1;
    int arbitration_status = -1, stop_status = -1, valid_reply = 0, pass = 0, getter_called = 0;

    if (!strstr(json, "\"has_audio_lsb_metadata\":1") ||
        json_long(json, "timestamp_before_ww_start", &start) ||
        json_long(json, "timestamp_before_ww_end", &end)) {
        printf("AFE_TEST result=fail reason=missing_live_lsb_timestamps\n");
        goto done;
    }
    if (snprintf(metadata, sizeof metadata,
                 "{\"timestamp_before_ww_start\":%ld,\"timestamp_before_ww_end\":%ld}", start, end) >= (int)sizeof metadata) {
        printf("AFE_TEST result=fail reason=metadata_overflow\n");
        goto done;
    }
    lib = dlopen("liblipc.so", RTLD_NOW);
    if (!lib) { printf("AFE_TEST result=fail reason=liblipc_unavailable\n"); goto done; }
    *(void **)&open_client = dlsym(lib, "LipcOpenNoName");
    *(void **)&close_client = dlsym(lib, "LipcClose");
    *(void **)&set_int = dlsym(lib, "LipcSetIntProperty");
    *(void **)&set_string = dlsym(lib, "LipcSetStringProperty");
    *(void **)&get_string = dlsym(lib, "LipcGetStringProperty");
    *(void **)&free_string = dlsym(lib, "LipcFreeString");
    if (!open_client || !close_client || !set_int || !set_string || !get_string || !free_string) {
        printf("AFE_TEST result=fail reason=liblipc_symbols_missing\n");
        goto done;
    }
    client = open_client();
    if (!client) { printf("AFE_TEST result=fail reason=lipc_open_failed\n"); goto done; }
    if (debug_state(client, get_string, free_string, &baseline) || baseline) {
        printf("AFE_TEST result=fail reason=afe_not_idle baseline=%d\n", baseline);
        goto done;
    }
    metadata_status = set_string(client, "com.doppler.lasp", "LASP_CMD_SET_WAKEWORD_METADATA", metadata);
    if (!metadata_status) {
        getter_called = 1;
        arbitration_status = get_string(client, "com.doppler.lasp", "LASP_CMD_REQUEST_ARBITRATION_JSON", &reply);
        if (!arbitration_status && reply) {
            printf("AFE_REPLY %s\n", reply);
            fflush(stdout);
            valid_reply = !json_number(reply, "voiceEnergy", &voice) && !json_number(reply, "ambientEnergy", &ambient);
        }
        entered = wait_debug_state(client, get_string, free_string, 1);
        debug_state(client, get_string, free_string, &after);
        stop_status = set_int(client, "com.doppler.lasp", "LASP_CMD_NOTIFY_ASR_STREAM_STOPPED", 1);
        restored = wait_debug_state(client, get_string, free_string, baseline);
        stop_cleared = entered && !stop_status && restored;
    }
    if (getter_called && !restored && debug_state(client, get_string, free_string, &after) == 0 && after) {
        forced_cleanup_attempted = 1;
        forced_cleanup_succeeded =
            !set_int(client, "com.doppler.lasp", "LASP_CMD_SET_LISTENING_MODE", 0) &&
            wait_debug_state(client, get_string, free_string, baseline);
        restored = forced_cleanup_succeeded;
    }
    pass = !metadata_status && !arbitration_status && valid_reply && entered && after == 1 &&
           !stop_status && stop_cleared && restored;
    printf("AFE_TEST result=%s start=%ld end=%ld metadata_rc=%d arbitration_rc=%d "
           "voiceEnergy=%.0f ambientEnergy=%.0f stop_rc=%d listening_before=%d listening_after=%d entered=%s "
           "stream_stopped_cleared=%s forced_cleanup_attempted=%s forced_cleanup_succeeded=%s restored=%s\n",
           pass ? "pass" : "fail", start, end, metadata_status, arbitration_status, voice, ambient,
           stop_status, baseline, after, entered ? "true" : "false", stop_cleared ? "true" : "false",
           forced_cleanup_attempted ? "true" : "false", forced_cleanup_succeeded ? "true" : "false",
           restored ? "true" : "false");
done:
    if (reply && free_string) free_string(reply);
    if (client && close_client) close_client(client);
    if (lib) dlclose(lib);
    atomic_store(&test_status, pass ? 0 : 1);
    atomic_store(&test_complete, 2);
}

static void on_log(int level, const char *tag, const char *msg)
{
    if (test_lasp_arbitration && level > 3) return;
    fprintf(stderr, "pryon[%d] %s: %s\n", level, tag ? tag : "", msg ? msg : "");
}

static void on_result(const char *decoderId, PryonEnumeratedResult *r)
{
    size_t header = 0;
    hits++;
    printf("RESULT decoder=%s keyword=%s type=%d begin=%llu end=%llu (%.2fs..%.2fs) meta=%u\n",
           decoderId, r->keyword ? r->keyword : "(null)", r->detectionType,
           (unsigned long long)r->beginSampleIndex, (unsigned long long)r->endSampleIndex,
           r->beginSampleIndex / 16000.0, r->endSampleIndex / 16000.0, r->metadataSize);
    /* the metadata: a header that starts "JSON_GZ_AND_FP", a gzip stream with JSON, a fingerprint */
    if (!decode_metadata(r->metadata, r->metadataSize, &header)) {
        printf("META header %u bytes, %s\n", (unsigned)header, metadata_json);
        if (test_lasp_arbitration && r->detectionType == PRYON_DETECTION_TYPE_ACCEPT) {
            int expected = 0;
            if (atomic_compare_exchange_strong(&test_complete, &expected, 1)) test_arbitration(metadata_json);
        }
    } else if (test_lasp_arbitration && r->detectionType == PRYON_DETECTION_TYPE_ACCEPT) {
        int expected = 0;
        if (atomic_compare_exchange_strong(&test_complete, &expected, 1)) {
            printf("AFE_TEST result=fail reason=metadata_decode_failed\n");
            atomic_store(&test_status, 1);
            atomic_store(&test_complete, 2);
        }
    }
    fflush(stdout);
}

int main(int argc, char **argv)
{
    const char *manifest = DEFAULT_MANIFEST; unsigned chunk = 800; double speed = 1; int o, rc;
    int chunk_overridden = 0;
    PryonClientProperty props[8]; PryonClientEvent events[8]; unsigned nprops = 0;
    while ((o = getopt(argc, argv, "m:c:x:p:A")) != -1) switch (o) {
        case 'm': manifest = optarg; break;
        case 'c': chunk = atoi(optarg); chunk_overridden = 1; break;
        case 'x': speed = atof(optarg); break;
        case 'p': {
            char *eq = strchr(optarg, '=');
            if (!eq || nprops == sizeof props / sizeof *props) { fprintf(stderr, "-p name=value\n"); return 2; }
            *eq = 0; props[nprops].name = optarg; props[nprops].value = atoll(eq + 1);
            events[nprops].one = 1; events[nprops].property = &props[nprops]; nprops++;
            break;
        }
        case 'A': test_lasp_arbitration = 1; break;
        default: fprintf(stderr, "usage: pryon_test [-m manifest] [-c chunk_samples] [-x speed] [-p name=value] [-A] [file]\n"); return 2;
    }
    if (test_lasp_arbitration && (optind < argc || speed != 1 || nprops || chunk_overridden)) {
        fprintf(stderr, "pryon_test -A requires live PCM on stdin at 1x with the default chunk size\n");
        return 2;
    }
    FILE *in = optind < argc ? fopen(argv[optind], "rb") : stdin;
    if (!in) { perror("open"); return 1; }
    if (optind < argc && strlen(argv[optind]) > 4 && !strcmp(argv[optind] + strlen(argv[optind]) - 4, ".wav"))
        fseek(in, 44, SEEK_SET);        /* canonical header only */

    const char *attrs = PryonApi_GetAttributes();
    fprintf(stderr, "attributes: %s\n", attrs ? attrs : "(null)");
    PryonApi_SetLoggingCallback(on_log);
    PryonApi_SetEnumeratedResultCallback(on_result);

    if ((rc = PryonModelSet_New("ms", manifest, ""))) { fprintf(stderr, "PryonModelSet_New -> %d\n", rc); return 1; }
    PryonMultichannelAudioFormat fmt;
    PryonDecoder_NewPryonMultichannelAudioFormat_Default(&fmt);
    fprintf(stderr, "format: enc=%d rate=%d bits=%d ch=%d type0=%d\n",
            fmt.encoding, fmt.sampleRate, fmt.bitsPerSample, fmt.numChannels, fmt.channelTypes[0]);
    if ((rc = PryonDecoder_NewSpotterAudioDecoder("dec", "ms", "pryon", fmt, "{}"))) {
        fprintf(stderr, "PryonDecoder_NewSpotterAudioDecoder -> %d\n", rc); return 1;
    }
    if (test_lasp_arbitration) fprintf(stderr, "AFE_TEST ready; speak the wake word once for a live native LASP trial\n");
    if (nprops) {
        rc = PryonDecoder_PushClientEvents("dec", events, nprops);
        fprintf(stderr, "PryonDecoder_PushClientEvents(%u) -> %d\n", nprops, rc);
        if (rc) return 1;
    }

    int16_t *buf = malloc(chunk * sizeof *buf); uint64_t idx = 0; size_t n;
    while ((n = fread(buf, sizeof *buf, chunk, in)) > 0) {
        if ((rc = PryonDecoder_PushAudioEventSamples("dec", idx, buf, n))) {
            fprintf(stderr, "push @%llu -> %d\n", (unsigned long long)idx, rc); break;
        }
        idx += n;
        if (test_lasp_arbitration && atomic_load(&test_complete) == 2) break;
        if (!test_lasp_arbitration) usleep((useconds_t)(n * 1e6 / 16000 / speed));
    }
    PryonDecoder_BacklogWait("dec", -1);
    if (!test_lasp_arbitration) sleep(2);
    fprintf(stderr, "pushed %llu samples (%.1fs), %d callbacks\n", (unsigned long long)idx, idx / 16000.0, hits);
    PryonDecoder_Delete("dec");
    PryonModelSet_Delete("ms");
    return test_lasp_arbitration ? (atomic_load(&test_complete) == 2 ? atomic_load(&test_status) : 3) : hits ? 0 : 3;
}
