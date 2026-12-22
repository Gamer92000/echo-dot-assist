#include "displayd_native.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <ctime>
#include <vector>
#include <unistd.h>

namespace amazon::aipcDefs { enum AipcServiceUuids : int {}; }
namespace amazon::aceEventMgrDefs { enum AceEventMgrPuffinModuleIds : int {}; }
namespace amazon::util {
enum AipcWrapperEvents : int {};
struct AipcPayload {
    std::vector<unsigned char> bytes;
    std::string source;
    std::uint32_t read_offset, mutex_storage;
    explicit AipcPayload(const std::string &);
    bool addStringParam(const std::string &, bool);
    bool addIntParam(int);
    bool addCharVectorParam(const std::vector<unsigned char> &);
};
class AipcWrapper {
public:
    AipcWrapper(amazon::aipcDefs::AipcServiceUuids, amazon::aceEventMgrDefs::AceEventMgrPuffinModuleIds);
    ~AipcWrapper();
    void init(const std::shared_ptr<AipcWrapper> &);
    int initServer(int);
    bool sendEvent(AipcWrapperEvents, std::string &, AipcPayload &);
};
}

namespace {
using namespace amazon::util;
using factory_fn = std::shared_ptr<void> (*)(const std::shared_ptr<AipcWrapper> &);
using set_fn = bool (*)(void *, int, int);
using get_fn = bool (*)(const void *, int *);

std::shared_ptr<AipcWrapper> wrapper;
std::shared_ptr<void> manager;
void *brightness_lib;
set_fn set_user, set_adaptive;
get_fn get_user, get_adaptive;
int events_started;
std::mutex native_mutex;
std::atomic<unsigned> token_id{0};
long long timer_end = -1;
constexpr const char *timer_token = "amzn1.as-ct.v1.Domain:Application:NotificationsV4#DNID#hassmic-timer";

bool utf8_text(const char *s, std::size_t &n)
{
    if (!s) return false;
    n = std::strlen(s);
    if (n > 255) return false;
    for (std::size_t i = 0; i < n;) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x20 && c != '\n') return false;
        if (c < 0x80) { ++i; continue; }
        unsigned count = c >= 0xc2 && c <= 0xdf ? 2 : c >= 0xe0 && c <= 0xef ? 3 : c >= 0xf0 && c <= 0xf4 ? 4 : 0;
        if (!count || i + count > n) return false;
        for (unsigned j = 1; j < count; ++j)
            if ((static_cast<unsigned char>(s[i + j]) & 0xc0) != 0x80) return false;
        const unsigned char d = static_cast<unsigned char>(s[i + 1]);
        if ((c == 0xe0 && d < 0xa0) || (c == 0xed && d >= 0xa0) ||
            (c == 0xf0 && d < 0x90) || (c == 0xf4 && d >= 0x90)) return false;
        i += count;
    }
    return true;
}

std::string json_string(const char *s, std::size_t n)
{
    std::string out; out.reserve(n + 2); out.push_back('"');
    for (std::size_t i = 0; i < n; ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c == '"' || c == '\\') { out.push_back('\\'); out.push_back(static_cast<char>(c)); }
        else if (c == '\n') out += "\\n";
        else out.push_back(static_cast<char>(c));
    }
    out.push_back('"'); return out;
}

bool event(const char *name, const std::string &json)
{
    if (!wrapper) return false;
    std::vector<unsigned char> document(json.begin(), json.end());
    AipcPayload payload{std::string()};
    if (!payload.addStringParam(name, false) || !payload.addCharVectorParam(document)) return false;
    std::string event_name(name);
    return wrapper->sendEvent(static_cast<AipcWrapperEvents>(1), event_name, payload);
}

bool power_event(int on)
{
    AipcPayload payload{std::string()};
    std::string name("displayStateChanged");
    return wrapper && payload.addStringParam(name, false) && payload.addIntParam(on) &&
           wrapper->sendEvent(static_cast<AipcWrapperEvents>(1), name, payload);
}

bool timezone_event(const char *zone)
{
    AipcPayload payload{std::string()};
    std::string name("TimezoneChanged");
    return wrapper && payload.addStringParam(name, false) && payload.addStringParam(zone, false) &&
           wrapper->sendEvent(static_cast<AipcWrapperEvents>(1), name, payload);
}

bool time_format_event(int hours24)
{
    AipcPayload payload{std::string()};
    std::string name("TimeFormatChanged");
    return wrapper && payload.addStringParam(name, false) &&
           payload.addStringParam(hours24 ? "24_HOURS" : "12_HOURS", false) &&
           wrapper->sendEvent(static_cast<AipcWrapperEvents>(1), name, payload);
}

bool volume_event(int level)
{
    AipcPayload payload{std::string()};
    std::string name("SpeakerVolumeSet");
    return wrapper && payload.addStringParam(name, false) && payload.addIntParam(level) &&
           payload.addStringParam("LOCAL_API", false) &&
           wrapper->sendEvent(static_cast<AipcWrapperEvents>(1), name, payload);
}

bool timer_delete_event()
{
    if (!wrapper) return false;
    AipcPayload payload{std::string()};
    std::string name("DeleteAlert");
    return payload.addStringParam(name, false) && payload.addStringParam(timer_token, false) &&
           wrapper->sendEvent(static_cast<AipcWrapperEvents>(1), name, payload);
}

bool timer_set_event(const char *scheduled)
{
    if (!wrapper) return false;
    AipcPayload payload{std::string()};
    std::string name("SetAlert");
    return payload.addStringParam(name, false) && payload.addStringParam(timer_token, false) &&
           payload.addStringParam("TIMER", false) && payload.addStringParam(scheduled, false) &&
           wrapper->sendEvent(static_cast<AipcWrapperEvents>(1), name, payload);
}

bool start_events_locked()
{
    if (events_started) return 1;
    static_assert(sizeof(std::vector<unsigned char>) == 12 && sizeof(std::string) == 12 && sizeof(AipcPayload) == 32);
    try {
        void *storage = ::operator new(0x13c);
        auto *instance = ::new (storage) AipcWrapper(static_cast<amazon::aipcDefs::AipcServiceUuids>(128),
                                                     static_cast<amazon::aceEventMgrDefs::AceEventMgrPuffinModuleIds>(0x401));
        wrapper = std::shared_ptr<AipcWrapper>(instance);
        instance->init(wrapper);
        if (wrapper->initServer(0) != 1) { wrapper.reset(); return 0; }
        events_started = 1;
        return 1;
    } catch (...) { return 0; }
}

bool start_brightness_locked()
{
    if (manager) return 1;
    if (!start_events_locked()) return 0;
    try {
        if (!brightness_lib) brightness_lib = dlopen("libBrightnessControllerInterface.so", RTLD_NOW | RTLD_LOCAL);
        if (brightness_lib) {
            auto factory = reinterpret_cast<factory_fn>(dlsym(brightness_lib,
                "_ZN6amazon10brightness3api17BrightnessManager6createERKNSt3__110shared_ptrINS_4util11AipcWrapperEEE"));
            set_user = reinterpret_cast<set_fn>(dlsym(brightness_lib,
                "_ZN6amazon10brightness3api20FOSBrightnessManager17setUserBrightnessENS0_11UserRequest14UserBrightnessENS3_5CauseE"));
            set_adaptive = reinterpret_cast<set_fn>(dlsym(brightness_lib,
                "_ZN6amazon10brightness3api20FOSBrightnessManager21setAdaptiveBrightnessENS0_11UserRequest23AdaptiveBrightnessStateENS3_5CauseE"));
            get_user = reinterpret_cast<get_fn>(dlsym(brightness_lib,
                "_ZNK6amazon10brightness3api20FOSBrightnessManager17getUserBrightnessERNS0_11UserRequest14UserBrightnessE"));
            get_adaptive = reinterpret_cast<get_fn>(dlsym(brightness_lib,
                "_ZNK6amazon10brightness3api20FOSBrightnessManager26getAdaptiveBrightnessStateERNS0_11UserRequest23AdaptiveBrightnessStateE"));
            if (factory && set_user && set_adaptive && get_user && get_adaptive) manager = factory(wrapper);
        }
        return manager ? 1 : 0;
    } catch (...) { return 0; }
}
}

extern "C" int displayd_native_start(void)
{
    std::lock_guard<std::mutex> guard(native_mutex);
    return start_events_locked();
}

extern "C" int displayd_native_power(int on)
{
    std::lock_guard<std::mutex> guard(native_mutex);
    try { return (on == 0 || on == 1) && start_events_locked() && power_event(on); } catch (...) { return 0; }
}

extern "C" int displayd_native_timezone(const char *zone)
{
    std::lock_guard<std::mutex> guard(native_mutex);
    try { return zone && start_events_locked() && timezone_event(zone); } catch (...) { return 0; }
}

extern "C" int displayd_native_time_format(int hours24)
{
    std::lock_guard<std::mutex> guard(native_mutex);
    try { return (hours24 == 0 || hours24 == 1) && start_events_locked() && time_format_event(hours24); } catch (...) { return 0; }
}

extern "C" int displayd_native_volume(int level)
{
    std::lock_guard<std::mutex> guard(native_mutex);
    try { return level >= 0 && level <= 100 && start_events_locked() && volume_event(level); } catch (...) { return 0; }
}

extern "C" int displayd_native_brightness(int value, int cause)
{
    std::lock_guard<std::mutex> guard(native_mutex);
    try { return start_brightness_locked() && value >= 1 && value <= 100 && (cause == 1 || cause == 2) && set_user(manager.get(), value, cause); } catch (...) { return 0; }
}

extern "C" int displayd_native_adaptive(int on, int cause)
{
    std::lock_guard<std::mutex> guard(native_mutex);
    try { return start_brightness_locked() && (on == 0 || on == 1) && cause == 1 && set_adaptive(manager.get(), on, cause); } catch (...) { return 0; }
}

extern "C" int displayd_native_get_brightness(int *value)
{
    std::lock_guard<std::mutex> guard(native_mutex);
    try { return value && start_brightness_locked() && get_user(manager.get(), value); } catch (...) { return 0; }
}

extern "C" int displayd_native_get_adaptive(int *on)
{
    std::lock_guard<std::mutex> guard(native_mutex);
    try { return on && start_brightness_locked() && get_adaptive(manager.get(), on); } catch (...) { return 0; }
}

extern "C" int displayd_native_render(const char *text, int timeout_ms)
{
    std::size_t n;
    std::lock_guard<std::mutex> guard(native_mutex);
    try {
        if ((timeout_ms != 0 && (timeout_ms < 1000 || timeout_ms > 300000)) || !utf8_text(text, n) || !start_events_locked()) return 0;
        const unsigned id = token_id.fetch_add(1, std::memory_order_relaxed);
        const std::string token = "hassmic-" + std::to_string(static_cast<unsigned>(getpid())) + "-" + std::to_string(id);
        const std::string value = json_string(text, n);
        /* Match DisplayD's 250 ms-per-column fallback when it owns the timeout calculation. */
        std::string json = "{\"presentationToken\":\"" + token + "\",\"document\":{\"type\":\"APLT\",\"version\":\"1.0\",\"mainTemplate\":{\"items\":[{\"type\":\"Text\",\"textAlign\":\"center\",\"overflow\":\"marquee\",\"msPerCharacter\":" +
            std::to_string(timeout_ms ? 500 : 250) + ",\"text\":" + value + "}]}";
        if (timeout_ms) json += ",\"settings\":{\"idleTimeout\":" + std::to_string(timeout_ms) + "}";
        json += "},\"datasources\":null}";
        return event("RenderAPLTDocument", json);
    } catch (...) { return 0; }
}

extern "C" int displayd_native_timer_set(long long left_ms)
{
    if (left_ms < 0) return 0;
    std::lock_guard<std::mutex> guard(native_mutex);
    try {
        struct timespec now;
        if (!start_events_locked() || clock_gettime(CLOCK_REALTIME, &now)) return 0;
        const long long deadline = (static_cast<long long>(now.tv_sec) * 1000 + now.tv_nsec / 1000000 + left_ms + 500) / 1000;
        if (deadline == timer_end) return 1;
        const time_t stamp = static_cast<time_t>(deadline);
        struct tm utc;
        char scheduled[32];
        if (!gmtime_r(&stamp, &utc) || !std::strftime(scheduled, sizeof scheduled, "%Y-%m-%dT%H:%M:%S", &utc)) return 0;
        const bool deleted = timer_delete_event();
        if (deleted) timer_end = -1;
        std::string when(scheduled); when += ".000Z";
        if (!timer_set_event(when.c_str())) return 0;
        timer_end = deadline;
        return 1;
    } catch (...) { return 0; }
}

extern "C" int displayd_native_timer_clear(void)
{
    std::lock_guard<std::mutex> guard(native_mutex);
    try {
        if (!start_events_locked() || !timer_delete_event()) return 0;
        timer_end = -1;
        return 1;
    } catch (...) { return 0; }
}
