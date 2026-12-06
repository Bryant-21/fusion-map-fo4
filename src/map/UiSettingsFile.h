#pragma once

#include "fusionframework/Config.h"

#include <filesystem>
#include <mutex>
#include <string>

// The per-user ui_settings.toml. Reads parse the file each time (missing or invalid reads as empty);
// edits refuse to overwrite a file that fails to parse.
namespace fo76mm::ui_settings {
    namespace cfg = fusionframework::config;

    inline std::mutex& FileMutex() {
        static std::mutex mutex;
        return mutex;
    }

    inline cfg::Document Read(const std::filesystem::path& path) {
        std::lock_guard lock(FileMutex());
        const auto text = cfg::ReadFile(path);
        return text ? cfg::Document::TryParse(*text, nullptr, "ui_settings.toml") : cfg::Document{};
    }

    template <class Edit>
    bool Update(const std::filesystem::path& path, Edit&& edit) {
        std::lock_guard lock(FileMutex());
        cfg::Document document;
        if (const auto text = cfg::ReadFile(path)) {
            std::string error;
            document = cfg::Document::TryParse(*text, &error, "ui_settings.toml");
            if (!error.empty()) return false;
        }
        edit(document);
        return cfg::WriteFile(path, document.Serialize());
    }

    // SplitPath splits on '.', so ids with dots (worldspace ids, regions) are flattened.
    inline std::string Table(const char* prefix, std::string id) {
        for (auto& ch : id) if (ch == '.') ch = '_';
        return std::string(prefix) + "." + id;
    }
}
