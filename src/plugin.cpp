#include <vise.hpp>
#include <vise_game.hpp>
#include <vise_natives.hpp>

#include <windows.h>
#include <intrin.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

constexpr uint64_t kHasRadioRva = 0x05123680u;
constexpr uint8_t kHasRadioStart[] = {
    0x48, 0x83, 0xEC, 0x28, 0x48, 0x85, 0xC9, 0x74, 0x33, 0x8B, 0x89, 0x9C, 0x00, 0x00, 0x00,
};
constexpr uint64_t kWearingHeadphonesRva = 0x043DD7F0u;
constexpr uint8_t kWearingHeadphonesStart[] = {
    0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x35, 0x3C, 0x96, 0x77, 0x06, 0x48, 0x85,
};
constexpr uint64_t kPlayerVehicleRva = 0x0AB760C8u;
constexpr uint64_t kPlayerPedRva = 0x0AB56E38u;
constexpr uint64_t kRadioManagerRva = 0x0AB5CDF8u;
constexpr uint64_t kNativeCaller = 0x04C0C379u;
constexpr uint32_t kMenuScript = 0x5B5EEFFEu;
constexpr uint64_t kMenuScriptPosition = 0x001A75B7u;
constexpr uint64_t kRetuneFlagsRva = 0x019770A0u;
constexpr uint64_t kPlayerRouteRva = 0x01977810u;
constexpr uint64_t kBroadcastRetuneRva = 0x0246FB50u;
constexpr uint64_t kEntityEmitterRva = 0x0183B4C0u;
constexpr uint64_t kSendRetuneRva = 0x0173BD90u;

constexpr uint32_t kRadioOff = 0x077E9145u;
constexpr double kPollSeconds = 0.1;

using HasRadio = bool(void* vehicle);
using WearingHeadphones = bool();

struct RetuneCommand {
    void* station;
    int32_t slot;
    uint32_t flags;
    int32_t source;
    uint8_t first;
    uint8_t second;
};
static_assert(sizeof(RetuneCommand) == 0x18);

struct ModState {
    vise::Host host{nullptr};
    vise_handle_t has_radio_hook{};
    vise_handle_t tick{};
    uintptr_t base = 0;
    HasRadio* has_radio = nullptr;
    WearingHeadphones* wearing_headphones = nullptr;
    std::atomic<bool> wearing{false};
    uintptr_t image_size = 0;
    std::atomic<int> tls_slot{-1};
    double since_poll = 0.0;
    uint32_t headphone_station = 0;
    uint32_t vehicle_station = 0;
    bool vehicle_radio_on = false;
};

ModState g_mod;

void* player_vehicle()
{
    return *reinterpret_cast<void**>(g_mod.base + kPlayerVehicleRva);
}

template <typename T>
bool safe_read(uintptr_t address, T& out)
{
    SIZE_T got = 0;
    return address >= 0x10000u &&
           ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), &out,
                             sizeof(out), &got) &&
           got == sizeof(out);
}

uintptr_t script_thread_in_slot(uintptr_t slots, int slot)
{
    uintptr_t block = 0, thread = 0, vtable = 0;
    if (!safe_read(slots + static_cast<uintptr_t>(slot) * sizeof(uintptr_t), block) ||
        !safe_read(block + 0x1478u, thread) || !safe_read(thread, vtable) ||
        vtable < g_mod.base || vtable >= g_mod.base + g_mod.image_size)
        return 0u;
    return thread;
}

uint32_t running_script()
{
    const uintptr_t slots = static_cast<uintptr_t>(__readgsqword(0x58u));
    const int slot = g_mod.tls_slot.load(std::memory_order_relaxed);
    uintptr_t thread = slot >= 0 ? script_thread_in_slot(slots, slot) : 0u;
    for (int i = 0; thread == 0u && i < 128; ++i) {
        thread = script_thread_in_slot(slots, i);
        if (thread != 0u)
            g_mod.tls_slot.store(i, std::memory_order_relaxed);
    }
    uintptr_t owner = 0;
    uint32_t hash = 0;
    if (thread != 0u && safe_read(thread + 0x08u, owner))
        safe_read(owner + 0x2B8u, hash);
    return hash;
}

__declspec(noinline) uint64_t script_position()
{
    CONTEXT context;
    RtlCaptureContext(&context);
    for (int frame = 0; frame < 4; ++frame) {
        if (context.Rip == g_mod.base + kNativeCaller)
            return context.R12;
        DWORD64 image = 0;
        if (auto* function = RtlLookupFunctionEntry(context.Rip, &image, nullptr)) {
            void* handler_data = nullptr;
            DWORD64 establisher = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, context.Rip, function, &context,
                             &handler_data, &establisher, nullptr);
        } else {
            context.Rip = *reinterpret_cast<DWORD64*>(context.Rsp);
            context.Rsp += 8u;
        }
    }
    return 0u;
}

bool has_radio_detour(void* vehicle)
{
    const bool real = g_mod.has_radio(vehicle);
    if (!real || vehicle != player_vehicle())
        return real;
    if (g_mod.wearing.load(std::memory_order_relaxed))
        return false;
    if (reinterpret_cast<uintptr_t>(_ReturnAddress()) - g_mod.base == kNativeCaller &&
        running_script() == kMenuScript && script_position() == kMenuScriptPosition)
        return false;
    return real;
}

void log_line(const char* line)
{
    char prefixed[192];
    std::snprintf(prefixed, sizeof(prefixed), "keepheadphones: %s", line);
    g_mod.host.log(VISE_LOG_INFO, prefixed);
}

void* station_for(uint32_t hash)
{
    uintptr_t manager = 0;
    int32_t count = 0;
    if (!safe_read(g_mod.base + kRadioManagerRva, manager) || !safe_read(manager + 0x840u, count))
        return nullptr;
    for (int32_t i = 0; i < count && i < 256; ++i) {
        uintptr_t station = 0, settings = 0;
        uint32_t name = 0;
        if (safe_read(manager + 0x40u + static_cast<uintptr_t>(i) * 8u, station) &&
            safe_read(station + 0x360u, settings) && safe_read(settings + 0x08u, name) &&
            name == hash)
            return reinterpret_cast<void*>(station);
    }
    return nullptr;
}

int retune(void* entity, void* station)
{
    using RetuneFlags = void(uint32_t* out, int source, bool second);
    using PlayerRoute = bool(void* entity, void* route);
    using BroadcastRetune = void(void* route, RetuneCommand* command);
    using EntityEmitter = void*(void* entity);
    using SendRetune = void(void* emitter, RetuneCommand* command, bool immediate);
    __try {
        uint32_t flags = 0;
        reinterpret_cast<RetuneFlags*>(g_mod.base + kRetuneFlagsRva)(&flags, 8, false);
        alignas(16) uint64_t route[2] = {};
        if (reinterpret_cast<PlayerRoute*>(g_mod.base + kPlayerRouteRva)(entity, route)) {
            RetuneCommand command{station, -1, flags, 8, 0, 0};
            reinterpret_cast<BroadcastRetune*>(g_mod.base + kBroadcastRetuneRva)(route, &command);
            return 1;
        }
        void* emitter = reinterpret_cast<EntityEmitter*>(g_mod.base + kEntityEmitterRva)(entity);
        if (emitter == nullptr)
            return 0;
        RetuneCommand command{station, -1, flags, 8, 1, 0};
        reinterpret_cast<SendRetune*>(g_mod.base + kSendRetuneRva)(emitter, &command, false);
        return 2;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

int carry_station(void* entity, uint8_t entity_type, uint32_t hash)
{
    uint8_t type = 0;
    void* station = station_for(hash);
    if (station == nullptr)
        return -2;
    if (!safe_read(reinterpret_cast<uintptr_t>(entity) + 0x30u, type) || type != entity_type)
        return -3;
    return retune(entity, station);
}

bool is_station(uint32_t station)
{
    return station != 0u && station != kRadioOff;
}

void VISE_CALL on_tick(void*, double dt_seconds)
{
    if (!g_mod.host.has_natives())
        return;

    namespace natives = vise::natives;
    const vise::game::NativeInvoker inv(g_mod.host);
    char line[128];

    const bool wearing = g_mod.wearing_headphones();
    const bool changed = g_mod.wearing.exchange(wearing, std::memory_order_relaxed) != wearing;

    g_mod.since_poll += dt_seconds;
    if (!changed && g_mod.since_poll < kPollSeconds)
        return;
    g_mod.since_poll = 0.0;

    const auto ped = inv.call<vise::NativeHandle>(natives::PLAYER::PLAYER_PED_ID);
    vise::NativeHandle vehicle{};
    if (ped.valid())
        vehicle = inv.call<vise::NativeHandle>(natives::PED::GET_VEHICLE_PED_IS_USING, ped, false);
    const bool in_radio_vehicle = vehicle.valid() && g_mod.has_radio(player_vehicle());

    if (changed) {
        std::snprintf(line, sizeof(line), "headphones %s%s", wearing ? "on" : "off",
                      in_radio_vehicle ? " in a vehicle with a radio" : "");
        log_line(line);
    }

    if (!in_radio_vehicle) {
        g_mod.vehicle_radio_on = false;
        g_mod.vehicle_station = 0u;
        if (wearing && inv.call<bool>(natives::AUDIO::_GET_LOCAL_PLAYER_RADIO_IS_ON))
            g_mod.headphone_station =
                inv.call<uint32_t>(natives::AUDIO::_GET_PLAYER_RADIO_STATION_HASH);
        return;
    }

    if (changed && wearing) {
        if (g_mod.vehicle_radio_on && is_station(g_mod.vehicle_station)) {
            const int tuned = carry_station(*reinterpret_cast<void**>(g_mod.base + kPlayerPedRva),
                                            3u, g_mod.vehicle_station);
            const bool on = inv.call<bool>(natives::AUDIO::_TURN_PLAYER_RADIO_ON, true);
            std::snprintf(line, sizeof(line), "headphones take station 0x%08X: tuned=%d on=%d",
                          g_mod.vehicle_station, tuned, on);
            log_line(line);
        }
    } else if (changed) {
        int tuned = 0;
        if (is_station(g_mod.headphone_station))
            tuned = carry_station(player_vehicle(), 2u, g_mod.headphone_station);
        const bool on = inv.call<bool>(natives::AUDIO::_TURN_PLAYER_RADIO_ON, true);
        std::snprintf(line, sizeof(line), "vehicle radio takes station 0x%08X: tuned=%d on=%d",
                      g_mod.headphone_station, tuned, on);
        log_line(line);
    }

    const bool vehicle_radio_on =
        inv.call<bool>(natives::AUDIO::_GET_ENTITY_RADIO_IS_ON, vehicle, false);
    if (wearing) {
        if (vehicle_radio_on) {
            const bool ok = inv.call<bool>(natives::AUDIO::_TURN_ENTITY_RADIO_OFF, vehicle, true);
            std::snprintf(line, sizeof(line), "vehicle radio off -> %d", ok);
            log_line(line);
        }
        if (inv.call<bool>(natives::AUDIO::_GET_LOCAL_PLAYER_RADIO_IS_ON))
            g_mod.headphone_station =
                inv.call<uint32_t>(natives::AUDIO::_GET_PLAYER_RADIO_STATION_HASH);
    } else {
        g_mod.vehicle_radio_on = vehicle_radio_on;
        g_mod.vehicle_station =
            inv.call<uint32_t>(natives::AUDIO::_GET_ENTITY_RADIO_STATION, vehicle);
    }
}

bool starts_with(uint64_t rva, const uint8_t* bytes, size_t count)
{
    return std::memcmp(reinterpret_cast<const void*>(g_mod.base + rva), bytes, count) == 0;
}

} // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    const vise::Host api(host);
    if (const auto status = api.check(); status != VISE_OK)
        return status;
    if (g_mod.host)
        return VISE_ERR_ALREADY_REGISTERED;
    if (const auto status = vise::fill_info(info, "KeepHeadphones", "1.0.0", "realdegrees");
        status != VISE_OK)
        return status;

    g_mod.host = api;

    vise_target_image_info_v1 image{};
    image.size = sizeof(image);
    if (!api.has_hooks() || api.target_image(&image) != VISE_OK || image.base_address == 0u) {
        api.log(VISE_LOG_WARN, "keepheadphones: no function hooks or no game image; inactive");
        return VISE_OK;
    }
    g_mod.base = static_cast<uintptr_t>(image.base_address);

    if (!starts_with(kWearingHeadphonesRva, kWearingHeadphonesStart,
                     sizeof(kWearingHeadphonesStart))) {
        api.log(VISE_LOG_WARN, "keepheadphones: not game build 1.0.2.1; inactive");
        return VISE_OK;
    }
    g_mod.wearing_headphones =
        reinterpret_cast<WearingHeadphones*>(g_mod.base + kWearingHeadphonesRva);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(g_mod.base);
    g_mod.image_size =
        reinterpret_cast<const IMAGE_NT_HEADERS64*>(g_mod.base + dos->e_lfanew)->OptionalHeader.SizeOfImage;

    const auto status = api.register_hook(kHasRadioRva, &has_radio_detour, &g_mod.has_radio,
                                          &g_mod.has_radio_hook, kHasRadioStart);
    if (status != VISE_OK) {
        char line[96];
        std::snprintf(line, sizeof(line), "keepheadphones: hook failed (status %d); inactive",
                      static_cast<int>(status));
        api.log(VISE_LOG_WARN, line);
        return VISE_OK;
    }

    (void)api.register_tick(&on_tick, nullptr, &g_mod.tick);
    api.log(VISE_LOG_INFO, "keepheadphones: ready");
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host)
{
    if (g_mod.host.get() != host)
        return;
    (void)g_mod.host.unregister_tick(g_mod.tick);
    g_mod.wearing.store(false, std::memory_order_relaxed);
    g_mod.tick = {};
    g_mod.has_radio_hook = {};
    g_mod.host = vise::Host(nullptr);
}
