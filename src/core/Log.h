#pragma once

#include <format>
#include <string>
#include <string_view>

namespace Log {
    void Init();

    void Write(std::string_view inLine);

    template<typename... Args>
    void Info(std::format_string<Args...> inFmt, Args &&... inArgs) {
        Write(std::format(inFmt, std::forward<Args>(inArgs)...));
    }

    const std::wstring &GameDir();
}
