/* Ambient room temperature sensor (AMBTEMP): Echo 4th gen (laser) runs Amazon's
 * thermal-compensation daemon (atsd) which estimates compensated room temperature
 * from the top-board TMP112/AS6200 sensor, board thermistors, and playback/CPU/USPD
 * load, and publishes 16-byte scalar samples into ace_sensorsd as "AMBTEMP" on
 * stream 0x0a (ACE_SENSORS_STREAM_AMBIENT_TEMP). */
#ifndef AMBTEMP_H
#define AMBTEMP_H

#include "ace_sensors_api.h"
#include <stddef.h>
#include <stdint.h>

int   ambtemp_present(void);                         /* ace_sensorsd AMBTEMP sensor or HASSMIC_FAKE_AMBTEMP; probed once */
void  ambtemp_start(void (*changed)(void));          /* worker thread; changed(): ambtemp_celsius() changed, no locks */
int   ambtemp_enable(int set);                       /* -1: query */
float ambtemp_celsius(void);                         /* NAN while off or before first valid sample */

/* Pure helpers tested on their own (tests/unit/ambtemp_test.c). */
int   ambtemp_select_sensor(const aceSensors_sensorDesc_t *list, uint32_t count, uint32_t *sensor_id_out);
int   ambtemp_parse_record(const uint8_t *data, size_t len, float *celsius_out, uint64_t *ts_ns_out);

#endif
