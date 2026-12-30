#ifndef ANDROID_CAPTURE_H
#define ANDROID_CAPTURE_H

/* Fire OS can admit a VOICE_COMMUNICATION recorder beside a HOTWORD input. */
static inline int android_want_hot(int for_call, int kiosk_mic, int call_mic, int hot_failed)
{
    return (for_call || kiosk_mic) && call_mic && !hot_failed;
}

#endif
