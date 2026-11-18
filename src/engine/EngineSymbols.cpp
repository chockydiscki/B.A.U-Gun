#include "engine/Engine.h"

#include "core/Config.h"
#include "core/Log.h"

#include "Decima/Core/ExportedSymbolGroup.h"
#include "Util/Offsets.h"

#include <Windows.h>

#include <cstdio>
#include <string>
#include <unordered_map>

namespace Engine {
    static std::unordered_map<std::string, void *> gFunctionsByName;

    static FILE *OpenSymbolDump() {
        if (!Config::Get().dumpSymbols)
            return nullptr;
        FILE *dump = _wfopen((Log::GameDir() + L"DS2WeaponMod_symbols.tsv").c_str(), L"w");
        if (dump)
            std::fprintf(dump, "namespace\tname\tkind\trva\n");
        return dump;
    }

    static void IndexSymbolTable() {
        const uintptr_t moduleBase = Offsets::GetModule().first;
        FILE *dump = OpenSymbolDump();
        for (auto &[symbol, hash]: ExportedSymbols::Get().mAllSymbols) {
            if (!symbol || !symbol->mName)
                continue;
            void *address = symbol->mLanguage[0].mAddress;
            if (symbol->mKind == ExportedSymbol::Kind::Function && address)
                gFunctionsByName.emplace(symbol->mName, address);
            if (dump) {
                const auto relative = address ? reinterpret_cast<uintptr_t>(address) - moduleBase : 0;
                std::fprintf(dump, "%s\t%s\t%d\t0x%llx\n", symbol->mNamespace ? symbol->mNamespace : "", symbol->mName,
                             static_cast<int>(symbol->mKind), static_cast<unsigned long long>(relative));
            }
        }
        if (dump)
            std::fclose(dump);
    }

    static void FormatSignature(const ExportedSymbol *inSymbol, char *outText, size_t inCapacity) {
        static constexpr uint32_t kMaxArguments = 16;
        size_t used = 0;
        outText[0] = 0;
        __try {
            const auto &arguments = inSymbol->mLanguage[0].mSignature;
            for (uint32_t index = 0; index < arguments.size() && index < kMaxArguments && used < inCapacity; index++) {
                const auto &argument = arguments[index];
                const char *typeName = "?";
                if (argument.mType && argument.mType->mKind == RTTIKind::Compound)
                    typeName = reinterpret_cast<const RTTICompound *>(argument.mType)->mTypeName;
                else if (argument.mType && argument.mType->mKind == RTTIKind::Enum)
                    typeName = reinterpret_cast<const RTTIEnum *>(argument.mType)->mTypeName;
                used += std::snprintf(outText + used, inCapacity - used, "%s%s%s %s", index ? ", " : "",
                                      typeName ? typeName : "?", argument.mModifiers ? argument.mModifiers : "",
                                      argument.mName ? argument.mName : "");
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            const size_t start = used < inCapacity ? used : 0;
            std::snprintf(outText + start, inCapacity - start, " <fault>");
        }
    }

    static void LogConfiguredSignatures() {
        const auto &wanted = Config::Get().logSignaturesOf;
        if (wanted.empty())
            return;
        for (auto &[symbol, hash]: ExportedSymbols::Get().mAllSymbols) {
            if (!symbol || !symbol->mName || symbol->mKind != ExportedSymbol::Kind::Function)
                continue;
            const std::string_view name = symbol->mName;
            for (const auto &substring: wanted) {
                if (name.find(substring) == std::string_view::npos)
                    continue;
                char signature[1024];
                FormatSignature(symbol, signature, sizeof(signature));
                Log::Info("SIG {}({})", name, signature);
                break;
            }
        }
    }

    static bool TryLogConfiguredSignatures() {
        __try {
            LogConfiguredSignatures();
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    static bool TryIndexSymbolTable() {
        __try {
            IndexSymbolTable();
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    void IndexExportedSymbols() {
        if (!TryLogConfiguredSignatures())
            Log::Info("Engine: fault while logging signatures");
        if (!TryIndexSymbolTable())
            Log::Info("Engine: access violation while indexing exported symbols ({} indexed so far)", gFunctionsByName.size());
        Log::Info("Engine: {} exported functions indexed; gExportedMemAlloc={} gExportedMemFree={}", gFunctionsByName.size(),
                  FindFunction("gExportedMemAlloc"), FindFunction("gExportedMemFree"));
    }

    void *FindFunction(std::string_view inName) {
        const auto found = gFunctionsByName.find(std::string(inName));
        return found == gFunctionsByName.end() ? nullptr : found->second;
    }
}
