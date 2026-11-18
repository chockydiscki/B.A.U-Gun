#include "core/VersionPin.h"

#include "core/Log.h"

#include <Windows.h>
#include <bcrypt.h>

#include <string>
#include <vector>

namespace VersionPin {
    static constexpr const char *kExpectedVersion = "1.10.89.0";
    static constexpr const char *kExpectedSha256 = "bf3d1c665545930bc850d8f5df486f7395885bb729d4fd408fdb03390de0765b";

    static std::string FileVersion(const std::wstring &inPath) {
        DWORD handle = 0;
        DWORD size = GetFileVersionInfoSizeW(inPath.c_str(), &handle);
        if (!size)
            return "?";
        std::vector<char> data(size);
        if (!GetFileVersionInfoW(inPath.c_str(), 0, size, data.data()))
            return "?";
        VS_FIXEDFILEINFO *info = nullptr;
        UINT infoLength = 0;
        if (!VerQueryValueW(data.data(), L"\\", reinterpret_cast<void **>(&info), &infoLength) || !info)
            return "?";
        return std::format("{}.{}.{}.{}", HIWORD(info->dwFileVersionMS), LOWORD(info->dwFileVersionMS),
                           HIWORD(info->dwFileVersionLS), LOWORD(info->dwFileVersionLS));
    }

    static std::string Sha256(const std::wstring &inPath) {
        HANDLE file = CreateFileW(inPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                  FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return "?";

        BCRYPT_ALG_HANDLE algorithm = nullptr;
        BCRYPT_HASH_HANDLE hash = nullptr;
        BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0);
        BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0);

        static constexpr size_t kReadChunkSize = 4 << 20;
        std::vector<UCHAR> buffer(kReadChunkSize);
        DWORD read = 0;
        while (ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr) && read)
            BCryptHashData(hash, buffer.data(), read, 0);
        CloseHandle(file);

        UCHAR digest[32]{};
        BCryptFinishHash(hash, digest, sizeof(digest), 0);
        BCryptDestroyHash(hash);
        BCryptCloseAlgorithmProvider(algorithm, 0);

        std::string hex;
        for (const auto byte: digest)
            hex += std::format("{:02x}", byte);
        return hex;
    }

    bool Check() {
        const auto exe = Log::GameDir() + L"DS2.exe";
        const auto version = FileVersion(exe);
        const auto sha = Sha256(exe);
        Log::Info("DS2.exe version {} sha256 {}", version, sha);

        if (version != kExpectedVersion || sha != kExpectedSha256) {
            Log::Info("VERSION MISMATCH: expected {} / {}. Refusing to patch anything.", kExpectedVersion, kExpectedSha256);
            return false;
        }
        Log::Info("Version pin OK");
        return true;
    }
}
