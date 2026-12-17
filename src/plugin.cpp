#include <vise.hpp>
#include <vise_game.hpp>
#include <vise_natives.hpp>

#include <windows.h>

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

constexpr uint32_t kRadioOff = 0x077E9145u;
constexpr double kPollSeconds = 0.1;

using HasRadio = bool(void* vehicle);
using WearingHeadphones = bool();

struct ModState {
    vise::Host host{nullptr};
    vise_handle_t has_radio_hook{};
    vise_handle_t tick{};
    uintptr_t base = 0;
    HasRadio* has_radio = nullptr;
    WearingHeadphones* wearing_headphones = nullptr;
    std::atomic<bool> wearing{false};
    double clock = 0.0;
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

bool has_radio_detour(void* vehicle)
{
    const bool real = g_mod.has_radio(vehicle);
    if (!real || vehicle != player_vehicle())
        return real;
    if (g_mod.wearing.load(std::memory_order_relaxed))
        return false;
    return real;
}

void log_line(const char* line)
{
    char stamped[192];
    std::snprintf(stamped, sizeof(stamped), "keepheadphones: [%.1f] %s", g_mod.clock, line);
    g_mod.host.log(VISE_LOG_INFO, stamped);
}

bool is_station(uint32_t station)
{
    return station != 0u && station != kRadioOff;
}

void VISE_CALL on_tick(void*, double dt_seconds)
{
    g_mod.clock += dt_seconds;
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
            const bool tuned = inv.call<bool>(natives::AUDIO::_CHANGE_ENTITY_RADIO_STATION, ped,
                                              g_mod.vehicle_station, true, true);
            const bool on = inv.call<bool>(natives::AUDIO::_TURN_PLAYER_RADIO_ON, true);
            std::snprintf(line, sizeof(line), "headphones take station 0x%08X: tuned=%d on=%d",
                          g_mod.vehicle_station, tuned, on);
            log_line(line);
        }
    } else if (changed) {
        bool tuned = false;
        if (is_station(g_mod.headphone_station))
            tuned = inv.call<bool>(natives::AUDIO::_CHANGE_ENTITY_RADIO_STATION, vehicle,
                                   g_mod.headphone_station, true, true);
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
    if (const auto status = vise::fill_info(info, "KeepHeadphones", "0.1.0", "realdegrees");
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
