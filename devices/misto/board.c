#include "board.h"
#include <stddef.h>

void misto_led_brightness_start(void);
int misto_led_auto_level(void);

const struct board board = {
    .model = "Echo 1 (EchoRoot experimental)",
    .project = "hassmic.echo-1",
    .product = "Echo 1 (hassmic)",
    .default_name = "Echo 1",
    .codename = "misto",
    .wake_id = "alexa",
    .wake_manifest = "/usr/local/data/models/keyword/doppler/en-US/ALEXA/pryon.manifest",
    .keypad = "/dev/input/event0",
    .light_sensor_adc = "/sys/bus/i2c/devices/2-0032/int_adc",
    .led_brightness_start = misto_led_brightness_start,
    .led_auto_level = misto_led_auto_level,
    .volume_curve = board_vol_dot2,
};
