#include "features/NetworkGuard.h"

#include "core/Config.h"
#include "core/Log.h"
#include "features/OnlineGuard.h"

#include <Windows.h>
#include <detours.h>
#include <winhttp.h>

#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>

namespace NetworkGuard {
    struct RequestInfo {
        std::string verb;
        std::string path;
    };

    static std::mutex gRequestsMutex;
    static std::unordered_map<HINTERNET, RequestInfo> gRequests;

    using OpenRequestFunction = HINTERNET(WINAPI *)(HINTERNET, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR *, DWORD);
    using SendRequestFunction = BOOL(WINAPI *)(HINTERNET, LPCWSTR, DWORD, LPVOID, DWORD, DWORD, DWORD_PTR);
    using WriteDataFunction = BOOL(WINAPI *)(HINTERNET, LPCVOID, DWORD, LPDWORD);
    static OpenRequestFunction gOriginalOpenRequest = nullptr;
    static SendRequestFunction gOriginalSendRequest = nullptr;
    static WriteDataFunction gOriginalWriteData = nullptr;

    static std::string Narrow(LPCWSTR inText) {
        std::string text;
        for (; inText && *inText; inText++)
            text += *inText < 128 ? static_cast<char>(*inText) : '?';
        return text;
    }

    static bool Contains(const uint8_t *inData, size_t inSize, const void *inNeedle, size_t inNeedleSize) {
        if (inNeedleSize > inSize)
            return false;
        for (size_t i = 0; i + inNeedleSize <= inSize; i++)
            if (std::memcmp(inData + i, inNeedle, inNeedleSize) == 0)
                return true;
        return false;
    }

    static const char *FindNameCode(const uint8_t *inData, size_t inSize, uint32_t inNameCode) {
        const uint32_t little = inNameCode;
        const uint32_t big = _byteswap_ulong(inNameCode);
        const uint8_t messagePack[5] = {0xCE, static_cast<uint8_t>(big), static_cast<uint8_t>(big >> 8),
                                        static_cast<uint8_t>(big >> 16), static_cast<uint8_t>(big >> 24)};
        if (Contains(inData, inSize, messagePack, sizeof(messagePack)))
            return "MessagePack uint32";
        if (Contains(inData, inSize, &little, 4))
            return "32-bit little endian";
        if (Contains(inData, inSize, &big, 4))
            return "32-bit big endian";
        const std::string decimal = std::to_string(inNameCode);
        for (size_t i = 0; i + decimal.size() <= inSize; i++) {
            if (std::memcmp(inData + i, decimal.data(), decimal.size()) != 0)
                continue;
            const bool digitBefore = i > 0 && inData[i - 1] >= '0' && inData[i - 1] <= '9';
            const bool digitAfter = i + decimal.size() < inSize && inData[i + decimal.size()] >= '0' &&
                                    inData[i + decimal.size()] <= '9';
            if (!digitBefore && !digitAfter)
                return "decimal text";
        }
        return nullptr;
    }

    static RequestInfo Describe(HINTERNET inRequest) {
        std::lock_guard lock(gRequestsMutex);
        const auto found = gRequests.find(inRequest);
        return found == gRequests.end() ? RequestInfo{"?", "?"} : found->second;
    }

    static bool CarriesProtectedItem(HINTERNET inRequest, const void *inBody, DWORD inSize, const char *inWhere) {
        const RequestInfo info = Describe(inRequest);
        if (Config::Get().logNetwork)
            Log::Info("NET: {} {} {} bytes ({})", info.verb, info.path, inSize, inWhere);
        if (!inBody || inSize == 0)
            return false;
        const auto body = static_cast<const uint8_t *>(inBody);
        for (const auto &[nameCode, name]: OnlineGuard::ProtectedItems()) {
            if (const char *encoding = FindNameCode(body, inSize, nameCode)) {
                Log::Info("NET: BLOCKED request {} {} ({} bytes): it carries {} (NameCode {} as {})", info.verb,
                          info.path, inSize, name, nameCode, encoding);
                return true;
            }
        }
        return false;
    }

    static HINTERNET WINAPI OpenRequestHook(HINTERNET inConnect, LPCWSTR inVerb, LPCWSTR inObjectName,
                                            LPCWSTR inVersion, LPCWSTR inReferrer, LPCWSTR *inAcceptTypes,
                                            DWORD inFlags) {
        const HINTERNET request = gOriginalOpenRequest(inConnect, inVerb, inObjectName, inVersion, inReferrer,
                                                       inAcceptTypes, inFlags);
        if (request) {
            std::string path = Narrow(inObjectName);
            path = path.substr(0, path.find('?'));
            std::lock_guard lock(gRequestsMutex);
            gRequests[request] = RequestInfo{inVerb ? Narrow(inVerb) : "GET", path};
        }
        return request;
    }

    static BOOL WINAPI SendRequestHook(HINTERNET inRequest, LPCWSTR inHeaders, DWORD inHeadersLength,
                                       LPVOID inOptional, DWORD inOptionalLength, DWORD inTotalLength,
                                       DWORD_PTR inContext) {
        if (CarriesProtectedItem(inRequest, inOptional, inOptionalLength,
                                 inTotalLength > inOptionalLength ? "send, more follows" : "send")) {
            SetLastError(ERROR_WINHTTP_CANNOT_CONNECT);
            return FALSE;
        }
        return gOriginalSendRequest(inRequest, inHeaders, inHeadersLength, inOptional, inOptionalLength, inTotalLength,
                                    inContext);
    }

    static BOOL WINAPI WriteDataHook(HINTERNET inRequest, LPCVOID inBuffer, DWORD inLength, LPDWORD outWritten) {
        if (CarriesProtectedItem(inRequest, inBuffer, inLength, "write")) {
            SetLastError(ERROR_WINHTTP_CANNOT_CONNECT);
            return FALSE;
        }
        return gOriginalWriteData(inRequest, inBuffer, inLength, outWritten);
    }

    bool Install() {
        const HMODULE winhttp = GetModuleHandleW(L"winhttp.dll");
        if (!winhttp) {
            Log::Info("NET: winhttp.dll not loaded; network guard not installed");
            return false;
        }
        gOriginalOpenRequest = reinterpret_cast<OpenRequestFunction>(GetProcAddress(winhttp, "WinHttpOpenRequest"));
        gOriginalSendRequest = reinterpret_cast<SendRequestFunction>(GetProcAddress(winhttp, "WinHttpSendRequest"));
        gOriginalWriteData = reinterpret_cast<WriteDataFunction>(GetProcAddress(winhttp, "WinHttpWriteData"));
        if (!gOriginalOpenRequest || !gOriginalSendRequest || !gOriginalWriteData) {
            Log::Info("NET: WinHTTP functions not found; network guard not installed");
            return false;
        }
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourAttach(reinterpret_cast<PVOID *>(&gOriginalOpenRequest), reinterpret_cast<PVOID>(&OpenRequestHook));
        DetourAttach(reinterpret_cast<PVOID *>(&gOriginalSendRequest), reinterpret_cast<PVOID>(&SendRequestHook));
        DetourAttach(reinterpret_cast<PVOID *>(&gOriginalWriteData), reinterpret_cast<PVOID>(&WriteDataHook));
        const LONG status = DetourTransactionCommit();
        Log::Info("NET: network guard hooks status {} (0 = OK)", status);
        return status == NO_ERROR;
    }
}
