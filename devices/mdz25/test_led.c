/* Host-side check of state priority and the sampled stock animation shapes. */
#include <assert.h>
#include <string.h>
#include "led_mdz25.c"

int statefile_write(const char *path, mode_t mode, const void *data, size_t len)
{ (void)path; (void)mode; (void)data; (void)len; return 0; }

int main(void)
{
    uint8_t pixels[LEDS * 3];
    struct visual s = { .activity = 2, .volume = -1, .activity_at = 1000 };
    render(pixels, &s, 1000);
    assert(pixels[0] == 30 && pixels[3 * 6] == 30);
    assert(pixels[3 + 2] == 255 && pixels[3 + 1] == 30);
    render(pixels, &s, 1200);
    assert(pixels[3] == 30 && pixels[3 * 7] == 30);
    s.activity = 3;
    render(pixels, &s, 1000);
    assert(pixels[0] == 0 && pixels[1] == 30 && pixels[2] == 255);
    render(pixels, &s, 1900);
    assert(pixels[0] == 54 && pixels[1] == 120 && pixels[2] == 165);
    s.muted = 1;
    render(pixels, &s, 1900);
    for (int i = 0; i < LEDS; i++)
        assert(pixels[3*i] == 100 && !pixels[3*i+1] && !pixels[3*i+2]);
    s.muted = 0; s.activity = 0; s.light.on = 1;
    s.light.brightness = s.light.color_brightness = s.light.g = 1;
    render(pixels, &s, 1900);
    for (int i = 0; i < LEDS; i++) assert(pixels[3*i+1] == 255);
    return 0;
}
