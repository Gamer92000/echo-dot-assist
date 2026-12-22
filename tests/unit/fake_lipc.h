#ifndef TEST_FAKE_LIPC_H
#define TEST_FAKE_LIPC_H

void FakeLipcReset(void);
void FakeLipcSetValue(const char *property, int value);
void FakeLipcSetOutputDevice(const char *value);
void FakeLipcHoldOutputDevice(int hold);
void FakeLipcFailGet(int fail);
void FakeLipcFailStringGet(int fail);
void FakeLipcFailSet(int fail);
void FakeLipcSetDelayMs(unsigned delay_ms);
int FakeLipcGetValue(const char *property);
int FakeLipcGetListeningMode(void);
int FakeLipcLaspSetCalls(void);
int FakeLipcLaspSetValueAt(int index);
void FakeLipcSetListeningMode(int value);
int FakeLipcStringGetCalls(void);
int FakeLipcStringSetCalls(void);
void FakeLipcFailStringSet(int fail);
const char *FakeLipcGetEqJson(void);
void FakeLipcSetEqJson(const char *json);
void FakeLipcSetArbitrationJson(const char *json);
void FakeLipcFailArbitrationGet(int fail);
const char *FakeLipcGetWakewordMetadata(void);
int FakeLipcArbitrationGetCalls(void);
void FakeLipcStreamStopped(void);
int FakeLipcLaspEventCount(void);
const char *FakeLipcLaspEventAt(int index);
const char *FakeLipcGetOutputDevice(void);
const char *FakeLipcA2dpRequest(void);
int FakeLipcSetStarted(void);
int FakeLipcSubscribeCount(void);
void FakeLipcEmitEvent(const char *source, const char *name);

#endif
