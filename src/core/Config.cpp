#include "core/Config.h"

#include "core/Log.h"

#include <fstream>

namespace Config {
    static Settings gSettings;

    const Settings &Get() { return gSettings; }

    void Load() {
        std::ifstream stream(Log::GameDir() + L"DS2WeaponMod.json");
        if (!stream) {
            Log::Info("Config: DS2WeaponMod.json not found, using defaults (no patches)");
            return;
        }

        try {
            const auto json = nlohmann::json::parse(stream, nullptr, true, true);
            const auto research = json.value("research", nlohmann::json::object());
            gSettings.dumpSymbols = research.value("dump_symbols", false);
            gSettings.logTypeHistogram = research.value("log_type_histogram", false);
            gSettings.watchTypes = research.value("watch_types", std::vector<std::string>{});
            gSettings.logSignaturesOf = research.value("log_signatures_of", std::vector<std::string>{});
            gSettings.logCargoTraffic = research.value("log_cargo_traffic", false);
            gSettings.logNetwork = research.value("log_network", false);
            gSettings.guardTestNameCodes = research.value("online_guard_test_namecodes", std::vector<uint32_t>{});

            for (const auto &patch: json.value("patches", nlohmann::json::array())) {
                if (!patch.value("enabled", true))
                    continue;
                gSettings.patches.push_back({patch.at("type").get<std::string>(),
                                             patch.value("match", nlohmann::json::object()), patch.at("set")});
            }
            for (const auto &weapon: json.value("new_weapons", nlohmann::json::array()))
                if (weapon.value("enabled", true))
                    gSettings.newWeapons.push_back(weapon);
            Log::Info("Config: new_weapons={}", gSettings.newWeapons.size());
            Log::Info("Config: dump_symbols={} histogram={} watch_types={} patches={}", gSettings.dumpSymbols,
                      gSettings.logTypeHistogram, gSettings.watchTypes.size(), gSettings.patches.size());
        } catch (const std::exception &error) {
            Log::Info("Config: parse error: {} (using defaults)", error.what());
            gSettings = {};
        }
    }
}
