/* Unit tests for ambient temperature sensor (ambtemp.c): sensor selection,
 * 16-byte aceSensors02_scalar_s record parsing, and fake-file streaming. */
#include "ambtemp.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void make_record(uint8_t out[16], uint64_t ts_ns, float temp_c, uint32_t reserved)
{
    memcpy(out, &ts_ns, 8);
    memcpy(out + 8, &temp_c, 4);
    memcpy(out + 12, &reserved, 4);
}

static int changed_count;
static void on_changed(void) { changed_count++; }

int main(void)
{
    /* 1. Sensor selection: prefer exact "AMBTEMP", fall back to ACE_SENSORS_STREAM_AMBIENT_TEMP (0x0a). */
    aceSensors_sensorDesc_t list[3];
    memset(list, 0, sizeof list);
    list[0].id = 1; list[0].stream = 0x33; strcpy(list[0].name, "USPD");
    list[1].id = 2; list[1].stream = ACE_SENSORS_STREAM_AMBIENT_TEMP; strcpy(list[1].name, "TEMP_FALLBACK");
    list[2].id = 3; list[2].stream = ACE_SENSORS_STREAM_AMBIENT_TEMP; strcpy(list[2].name, "AMBTEMP");

    uint32_t sid = 0;
    assert(ambtemp_select_sensor(list, 3, &sid) == 0 && sid == 3);
    assert(ambtemp_select_sensor(list, 2, &sid) == 0 && sid == 2);
    assert(ambtemp_select_sensor(list, 1, &sid) == -1);
    assert(ambtemp_select_sensor(NULL, 0, &sid) == -1);

    /* 2. Record parsing: valid temperature, out-of-range, NaN, short buffer. */
    uint8_t rec[16];
    float c = 0;
    uint64_t ts = 0;

    make_record(rec, 987654321ULL, 22.35f, 0);
    assert(ambtemp_parse_record(rec, 16, &c, &ts) == 0 && fabsf(c - 22.35f) < 1e-4f && ts == 987654321ULL);

    make_record(rec, 0, -100.0f, 0);
    assert(ambtemp_parse_record(rec, 16, &c, &ts) == -1);

    make_record(rec, 0, 150.0f, 0);
    assert(ambtemp_parse_record(rec, 16, &c, &ts) == -1);

    make_record(rec, 0, NAN, 0);
    assert(ambtemp_parse_record(rec, 16, &c, &ts) == -1);

    assert(ambtemp_parse_record(rec, 15, &c, &ts) == -1);
    assert(ambtemp_parse_record(NULL, 16, &c, &ts) == -1);

    /* 3. Fake-file streaming end-to-end. */
    char path[] = "/tmp/hm_ambtemp_test_XXXXXX";
    int fd = mkstemp(path);
    assert(fd >= 0);
    close(fd);
    FILE *f = fopen(path, "w"); assert(f); fputs("21.5\n", f); fclose(f);
    setenv("HASSMIC_FAKE_AMBTEMP", path, 1);

    assert(ambtemp_present() == 1);
    assert(isnan(ambtemp_celsius()));
    ambtemp_start(on_changed);
    ambtemp_enable(1);
    for (int i = 0; i < 30 && isnan(ambtemp_celsius()); i++) usleep(20000);
    assert(fabsf(ambtemp_celsius() - 21.5f) < 0.01f);

    f = fopen(path, "w"); assert(f); fputs("23.2\n", f); fclose(f);
    for (int i = 0; i < 30 && fabsf(ambtemp_celsius() - 23.2f) > 0.01f; i++) usleep(20000);
    assert(fabsf(ambtemp_celsius() - 23.2f) < 0.01f);
    assert(changed_count >= 2);

    ambtemp_enable(0);
    for (int i = 0; i < 30 && !isnan(ambtemp_celsius()); i++) usleep(20000);
    assert(isnan(ambtemp_celsius()));

    unlink(path);
    printf("ambtemp: all passed\n");
    return 0;
}
