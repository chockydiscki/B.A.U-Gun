#include "core/Log.h"

#include <Windows.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <format>
#include <mutex>
#include <vector>

namespace Log {
    static std::mutex gMutex;
    static FILE *gFile = nullptr;

    const std::wstring &GameDir() {
        static const std::wstring dir = [] {
            wchar_t path[MAX_PATH]{};
            GetModuleFileNameW(nullptr, path, MAX_PATH);
            const std::wstring exePath = path;
            return exePath.substr(0, exePath.find_last_of(L"\\/") + 1);
        }();
        return dir;
    }

    constexpr size_t kKeptLogs = 10;

    static void KeepPreviousLog(const std::filesystem::path &inLog) {
        namespace fs = std::filesystem;
        std::error_code error;
        if (!fs::exists(inLog, error))
            return;
        const fs::path folder = fs::path(GameDir()) / L"DS2WeaponMod" / L"logs";
        fs::create_directories(folder, error);
        const auto written = std::chrono::clock_cast<std::chrono::system_clock>(fs::last_write_time(inLog, error));
        const auto local = std::chrono::zoned_time(std::chrono::current_zone(), std::chrono::floor<std::chrono::seconds>(written));
        fs::rename(inLog, folder / std::format(L"DS2WeaponMod_{:%Y%m%d_%H%M%S}.log", local), error);

        std::vector<fs::path> kept;
        for (const auto &entry: fs::directory_iterator(folder, error))
            if (entry.path().extension() == L".log")
                kept.push_back(entry.path());
        std::sort(kept.begin(), kept.end());
        for (size_t i = 0; i + kKeptLogs < kept.size(); i++)
            fs::remove(kept[i], error);
    }

    void Init() {
        std::lock_guard lock(gMutex);
        if (gFile)
            return;
        const std::wstring path = GameDir() + L"DS2WeaponMod.log";
        KeepPreviousLog(path);
        gFile = _wfopen(path.c_str(), L"w");
    }

    void Write(std::string_view inLine) {
        SYSTEMTIME now;
        GetLocalTime(&now);
        std::lock_guard lock(gMutex);
        if (!gFile)
            return;
        std::fprintf(gFile, "[%02d:%02d:%02d.%03d][t%05lu] %.*s\n", now.wHour, now.wMinute, now.wSecond, now.wMilliseconds,
                     GetCurrentThreadId(), static_cast<int>(inLine.size()), inLine.data());
        std::fflush(gFile);
    }
}
