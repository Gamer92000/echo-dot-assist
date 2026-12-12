/* Ultrasonic presence/motion detection (USPD): the Echo 4 (laser), Dot 4 (brownie) and Dot 5 (cannoli) run Amazon's
 * ultrasonic presence pipeline in mixer/ASP and publishes 16-byte events through
 * ace_sensorsd (libace_sensors_client.so).  Off by default.  When switched on,
 * attaches to the USPD virtual sensor, starts the stream (which enables the ASP
 * ultrasound pipeline via openAsp and LIPC), and reports motion as a binary sensor
 * with configurable range and sensitivity (Low / Medium / High). */
#ifndef ULTRASOUND_H
#define ULTRASOUND_H

#include "ace_sensors_api.h"
#include <stddef.h>
#include <stdint.h>

enum { ULTRASOUND_LOW = 0, ULTRASOUND_MEDIUM = 1, ULTRASOUND_HIGH = 2, ULTRASOUND_LEVELS = 3 };
#define ULTRASOUND_RANGE_DEFAULT ULTRASOUND_HIGH
#define ULTRASOUND_SENS_DEFAULT  ULTRASOUND_MEDIUM

extern const char *const ultrasound_level_names[ULTRASOUND_LEVELS];   /* "Low", "Medium", "High" (ESPHome) */
extern const char *const ultrasound_level_values[ULTRASOUND_LEVELS];  /* "low", "medium", "high" (settings.c) */

int  ultrasound_present(void);                       /* ace_sensorsd USPD sensor or HASSMIC_FAKE_ULTRASOUND; probed once */
void ultrasound_start(void (*changed)(void));        /* worker thread; changed(): ultrasound_motion() changed, no locks */
int  ultrasound_enable(int set);                     /* -1: query */
int  ultrasound_range(int set);                      /* ULTRASOUND_LOW..HIGH, clamped; -1: query */
int  ultrasound_sensitivity(int set);                /* ULTRASOUND_LOW..HIGH, clamped; -1: query */
int  ultrasound_motion(void);                        /* 1 detected, 0 clear, -1 off / unknown / muted */
void ultrasound_mute(int on);                        /* the microphones off (core_muted): unknown until on again */

/* Pure helpers tested on their own (tests/unit/ultrasound_test.c). */
int  uspd_select_sensor(const aceSensors_sensorDesc_t *list, uint32_t count, uint32_t *sensor_id_out);
int  uspd_parse_record(const uint8_t *data, size_t len, uint32_t *event_out, uint64_t *ts_ns_out);

#endif
