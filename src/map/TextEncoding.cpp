#include "map/TextEncoding.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <string>

namespace fo76mm::text {
    namespace {
        bool IsUtf8(const char* value) {
            return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value, -1, nullptr, 0) > 0;
        }

        std::string FromCodePage(const char* value, UINT codePage) {
            const int wideLength = MultiByteToWideChar(codePage, 0, value, -1, nullptr, 0);
            if (wideLength <= 0) return {};

            std::wstring wide(static_cast<std::size_t>(wideLength), L'\0');
            if (!MultiByteToWideChar(codePage, 0, value, -1, wide.data(), wideLength)) return {};

            const int utf8Length = WideCharToMultiByte(
                CP_UTF8, 0, wide.c_str(), -1, nullptr, 0, nullptr, nullptr);
            if (utf8Length <= 0) return {};

            std::string utf8(static_cast<std::size_t>(utf8Length), '\0');
            if (!WideCharToMultiByte(
                    CP_UTF8, 0, wide.c_str(), -1, utf8.data(), utf8Length, nullptr, nullptr)) {
                return {};
            }
            utf8.pop_back();
            return utf8;
        }
    }

    std::string GameToUtf8(const char* value) {
        if (!value || !*value) return {};
        if (IsUtf8(value)) return value;

        std::string utf8 = FromCodePage(value, 1252);
        return utf8.empty() ? std::string(value) : utf8;
    }
}
