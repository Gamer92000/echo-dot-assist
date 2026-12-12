/* Ambient room temperature: Amazon's atsd (the Echo 4, laser; the Echo Dot 5, cannoli, has it too) estimates the room's
 * temperature from the top board's sensor, the board's thermistors and the load (playback, CPU, USPD) with a TFLite
 * model, every 15 s.  hassmic is a client of atsd through libambienttemp.so, as ace_sensorsd's AMBTEMP plugin is.
 * Off by default; on, a temperature sensor in Home Assistant. */
#ifndef AMBTEMP_H
#define AMBTEMP_H

int   ambtemp_present(void);                         /* atsd and its client library there, or HASSMIC_FAKE_AMBTEMP; probed once */
void  ambtemp_start(void (*changed)(void));          /* worker thread; changed(): ambtemp_celsius() changed, no locks held */
int   ambtemp_enable(int set);                       /* -1: query */
float ambtemp_celsius(void);                         /* NAN while off, before the first reading and without readings */

int   ambtemp_valid(double c);                       /* a reading atsd could mean: finite, -50..100 C */
int   ambtemp_fake_registrations(void);              /* HASSMIC_FAKE_AMBTEMP's registrations so far (tests) */
int   ambtemp_fake_registered(void);                 /* whether the stand-in holds a registration (tests) */
void  ambtemp_fake_library_registers(void);          /* the library registering by itself, as from its thread (tests) */
void  ambtemp_fake_library_callback(double c);       /* its on_registered alone, the stand-in left as it is (tests) */

#endif
