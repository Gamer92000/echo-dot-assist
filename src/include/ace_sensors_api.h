/*
 * Amazon ACE Sensors client ABI, recovered from laser NS6575/8349 (brownie's and cannoli's of the same build alike).
 *
 * aceSensors_registerDisconnectHandler(handler): int (*)(void), called on the library's thread when ace_sensorsd's
 * connection ends; one per process (-26 once one is set), -9 for NULL.
 *
 * The library is not part of Android's public NDK API.  These declarations
 * cover the non-zero-copy stream path used by UdssCampD/libUSPDCatalog.so.
 */
#ifndef ACE_SENSORS_API_H
#define ACE_SENSORS_API_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ACE_SENSORS_STREAM_AMBIENT_TEMP 0x0au
#define ACE_SENSORS_STREAM_PRESENCE 0x33u
#define ACE_SENSORS_STREAM_ALL 0xffffu

typedef enum {
    ACE_SENSORS_BUFFER_LEGACY = 0,
    /* Values 1 and 2 select shared-buffer modes in aceSensors_attachSensor. */
    ACE_SENSORS_BUFFER_COPY = 1,
} aceSensors_bufferMode_t;

/* 20 bytes in the ARMv7 build.  Stock USFCatalogHelper zeroes the structure
 * and sets bufferMode to 1 before attaching the USPD sensor. */
typedef struct {
    uint32_t flags;
    uint8_t bufferMode;
    uint8_t reserved0[3];
    uint32_t reserved1;
    uint32_t reserved2;
    uint8_t reserved3;
    uint8_t reserved4[3];
} aceSensors_clientConfig_t;

/* 72 bytes: SensorUtil reads the stream at +0x44 and the name at +0x4. */
typedef struct {
    uint32_t id;
    char name[64];
    uint32_t stream;
} aceSensors_sensorDesc_t;

/* The first callback argument is the client ID returned by attachSensor, not
 * the physical sensor ID.  data is valid only for the duration of the call.
 * ASPEvents' USPD producer writes 16-byte records with sampleCount == 1. */
typedef int (*aceSensors_dataCallback_t)(uint32_t clientId, uint32_t dataBytes,
                                         const uint8_t *data, uint32_t sampleCount,
                                         void *context);

int aceSensors_init(void);
void aceSensors_deinit(void);

int aceSensors_getSensorsCount(uint32_t stream, uint32_t *count);
int aceSensors_getSensorList(uint32_t stream, uint32_t *count,
                             aceSensors_sensorDesc_t *descriptors);

int aceSensors_attachSensor(uint32_t sensorId,
                            const aceSensors_clientConfig_t *config,
                            uint32_t *clientId);
int aceSensors_detachSensor(uint32_t clientId);
int aceSensors_startStream(uint32_t clientId,
                           aceSensors_dataCallback_t callback, void *context);
int aceSensors_stopStream(uint32_t clientId);
int aceSensors_registerDisconnectHandler(int (*handler)(void));

#ifdef __cplusplus
}
#endif

#endif
