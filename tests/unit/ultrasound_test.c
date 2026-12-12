/* Unit tests for ultrasonic presence detection (ultrasound.c): sensor selection,
 * 16-byte record parsing/validation, level clamping, and fake-file streaming. */
#include "ultrasound.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void make_record(uint8_t out[16], uint64_t ts_ns, uint32_t reserved, uint32_t ev)
{
    memcpy(out, &ts_ns, 8);
    memcpy(out + 8, &reserved, 4);
    memcpy(out + 12, &ev, 4);
}

static int changed_count;
static void on_changed(void) { changed_count++; }

int main(void)
{
    /* 1. Sensor selection: prefer exact "USPD", fall back to ACE_SENSORS_STREAM_PRESENCE (0x33). */
    aceSensors_sensorDesc_t list[3];
    memset(list, 0, sizeof list);
    list[0].id = 10; list[0].stream = 0x10; strcpy(list[0].name, "ALS");
    list[1].id = 20; list[1].stream = ACE_SENSORS_STREAM_PRESENCE; strcpy(list[1].name, "uspd_wifi_csi_kt");
    list[2].id = 30; list[2].stream = ACE_SENSORS_STREAM_PRESENCE; strcpy(list[2].name, "USPD");

    uint32_t sid = 0;
    assert(uspd_select_sensor(list, 3, &sid) == 0 && sid == 30);
    assert(uspd_select_sensor(list, 2, &sid) == 0 && sid == 20);
    assert(uspd_select_sensor(list, 1, &sid) == -1);
    assert(uspd_select_sensor(NULL, 0, &sid) == -1);

    /* 2. Record parsing: valid clear (0), valid detected (1, 2, 4, 5, 6), invalid (3, 7, 0xff, short). */
    uint8_t rec[16];
    uint32_t ev = 99;
    uint64_t ts = 0;

    make_record(rec, 123456789ULL, 0, 0);
    assert(uspd_parse_record(rec, 16, &ev, &ts) == 0 && ev == 0 && ts == 123456789ULL);

    const uint32_t valid_motion[] = { 1, 2, 4, 5, 6 };
    for (size_t i = 0; i < sizeof valid_motion / sizeof valid_motion[0]; i++) {
        make_record(rec, 1000ULL + i, 0, valid_motion[i]);
        assert(uspd_parse_record(rec, 16, &ev, &ts) == 1 && ev == valid_motion[i] && ts == 1000ULL + i);
    }

    const uint32_t invalid_ev[] = { 3, 7, 8, 0xffffffffu };
    for (size_t i = 0; i < sizeof invalid_ev / sizeof invalid_ev[0]; i++) {
        make_record(rec, 0, 0, invalid_ev[i]);
        assert(uspd_parse_record(rec, 16, &ev, &ts) == -1);
    }
    assert(uspd_parse_record(rec, 15, &ev, &ts) == -1);
    assert(uspd_parse_record(NULL, 16, &ev, &ts) == -1);

    /* 3. Defaults and clamping for range/sensitivity. */
    assert(ultrasound_range(-1) == ULTRASOUND_RANGE_DEFAULT);
    assert(ultrasound_sensitivity(-1) == ULTRASOUND_SENS_DEFAULT);
    assert(ultrasound_range(0) == ULTRASOUND_LOW);
    assert(ultrasound_range(99) == ULTRASOUND_HIGH);
    assert(ultrasound_sensitivity(0) == ULTRASOUND_LOW);
    assert(ultrasound_sensitivity(99) == ULTRASOUND_HIGH);
    assert(ultrasound_range(ULTRASOUND_RANGE_DEFAULT) == ULTRASOUND_RANGE_DEFAULT);
    assert(ultrasound_sensitivity(ULTRASOUND_SENS_DEFAULT) == ULTRASOUND_SENS_DEFAULT);

    /* 4. Fake-file streaming end-to-end. */
    char path[] = "/tmp/hm_uspd_test_XXXXXX";
    int fd = mkstemp(path);
    assert(fd >= 0);
    close(fd);
    FILE *f = fopen(path, "w"); assert(f); fputs("0\n", f); fclose(f);
    setenv("HASSMIC_FAKE_ULTRASOUND", path, 1);

    assert(ultrasound_present() == 1);
    assert(ultrasound_motion() == -1);
    ultrasound_start(on_changed);
    ultrasound_enable(1);
    for (int i = 0; i < 30 && ultrasound_motion() != 0; i++) usleep(20000);
    assert(ultrasound_motion() == 0);

    f = fopen(path, "w"); assert(f); fputs("1\n", f); fclose(f);
    for (int i = 0; i < 30 && ultrasound_motion() != 1; i++) usleep(20000);
    assert(ultrasound_motion() == 1);
    assert(changed_count >= 2);

    ultrasound_enable(0);
    for (int i = 0; i < 30 && ultrasound_motion() != -1; i++) usleep(20000);
    assert(ultrasound_motion() == -1);

    unlink(path);
    printf("ultrasound: all passed\n");
    return 0;
}
