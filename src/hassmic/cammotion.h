/* Camera motion (experimental): the Echo Show's camera as a motion sensor (cammotion.c). */
#ifndef CAMMOTION_H
#define CAMMOTION_H

#define CAMMOTION_SENS_MIN 1
#define CAMMOTION_SENS_MAX 10
#define CAMMOTION_SENS_DEFAULT 5

int   cammotion_present(void);                      /* libhmcammotion.so and screen.dex next to the binary (HASSMIC_CAMHELPER: a stand-in) */
void  cammotion_start(void (*changed)(void));       /* changed(): motion or level changed, no locks held */
int   cammotion_enable(int set);                    /* -1: query */
int   cammotion_sensitivity(int set);               /* CAMMOTION_SENS_MIN..MAX, clamped; -1: query */
int   cammotion_motion(void);                       /* 1 moving, 0 still, -1 off or no picture (dark, shutter, no camera) */
float cammotion_level(void);                        /* cells changed in the last frame, of CM_CELLS; NAN when off */

/* The detector on its own (tests/unit/cammotion_test.c): one frame per call, GW x GH luma cells. */
#define CM_GW 32
#define CM_GH 24
#define CM_CELLS (CM_GW * CM_GH)
struct cm_det { float bg[CM_CELLS]; int n; long long last_ms; };
void cm_reset(struct cm_det *d);
/* *changed: cells off the background; returns 1 motion (held), 0 still, -1 too dark to see */
int  cm_feed(struct cm_det *d, const unsigned char *cells, long long now_ms, int sens, int hold_ms, int *changed);
int  cm_parse(const char *line, unsigned char *cells);   /* "g <hex>": 0, else -1 */
#endif
