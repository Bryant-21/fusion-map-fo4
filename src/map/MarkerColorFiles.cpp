#include "map/MarkerColorFiles.h"

#include "fusionframework/Config.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>

namespace fo76mm::marker_colors {
    namespace {
        namespace cfg = fusionframework::config;

        constexpr std::size_t kMaxFiles = 64;
        constexpr std::uintmax_t kMaxBytes = 256 * 1024;

        std::string Lower(std::string text) {
            std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return text;
        }

        std::string Utf8(const std::filesystem::path& path) {
            const auto text = path.u8string();
            return {reinterpret_cast<const char*>(text.data()), text.size()};
        }

        std::optional<view::Rgb> Color(const cfg::Value& value, const std::string& where, std::vector<std::string>& problems) {
            const auto color = value.is_string() && value.as_string().starts_with('#') ? view::ParseColor(value.as_string()) : std::nullopt;
            if (!color) problems.push_back(where + " is not a colour such as \"#FF8800\"");
            return color;
        }
    }

    std::optional<view::MarkerColorSet> Parse(std::string_view text, const std::string& id, std::vector<std::string>& problems) {
        std::string error;
        const auto document = cfg::Document::TryParse(text, &error, id + ".toml");
        if (!error.empty()) {
            problems.push_back(error);
            return std::nullopt;
        }
        view::MarkerColorSet set;
        set.id = id;
        set.name = document.GetString("", "name", id);
        if (set.name.empty()) set.name = id;
        const auto& root = document.Root();
        if (root.contains("fallback")) set.fallback = Color(root.at("fallback"), "fallback", problems);
        if (root.contains("group")) {
            const auto& groups = root.at("group");
            if (groups.is_array())
                for (const auto& group : groups.as_array()) {
                    if (!group.is_table() || !group.contains("color") || !group.contains("types") || !group.at("types").is_array()) {
                        problems.push_back("a [[group]] needs color and types");
                        continue;
                    }
                    const auto color = Color(group.at("color"), "a [[group]]'s color", problems);
                    if (!color) continue;
                    for (const auto& type : group.at("types").as_array())
                        if (type.is_string()) set.types.insert_or_assign(Lower(type.as_string()), *color);
                }
            else problems.push_back("group must be written [[group]]");
        }
        if (const auto* categories = document.Table("categories"))
            for (const auto& [key, value] : categories->as_table()) {
                if (!view::LocationCategoryBit(Lower(key))) {
                    problems.push_back("unknown category " + key);
                    continue;
                }
                if (const auto color = Color(value, key, problems)) set.categories.insert_or_assign(Lower(key), *color);
            }
        if (const auto* types = document.Table("types"))
            for (const auto& [key, value] : types->as_table())
                if (const auto color = Color(value, key, problems)) set.types.insert_or_assign(Lower(key), *color);
        if (set.types.empty() && set.categories.empty() && !set.fallback) {
            problems.push_back("no colours");
            return std::nullopt;
        }
        return set;
    }

    void Reload(const std::filesystem::path& folder) {
        std::vector<std::pair<std::filesystem::path, std::filesystem::file_time_type>> files;
        std::error_code ec;
        for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code fileError;
            if (!it->is_regular_file(fileError) || _wcsicmp(it->path().extension().c_str(), L".toml") != 0) continue;
            const auto written = it->last_write_time(fileError);
            if (!fileError) files.emplace_back(it->path(), written);
        }
        std::ranges::sort(files);
        if (files.size() > kMaxFiles) files.resize(kMaxFiles);
        static decltype(files) seen;
        if (files == seen) return;
        seen = files;

        view::MarkerColorSets sets;
        for (const auto& [path, written] : files) try {
            const auto name = Utf8(path.filename());
            std::vector<std::string> problems;
            std::optional<view::MarkerColorSet> set;
            if (const auto size = std::filesystem::file_size(path, ec); ec || size > kMaxBytes) problems.emplace_back("too large or unreadable");
            else if (const auto text = cfg::ReadFile(path)) set = Parse(*text, Utf8(path.stem()), problems);
            else problems.emplace_back("unreadable");
            for (const auto& problem : problems) spdlog::warn("marker colours {}: {}{}", name, problem, set ? "" : "; file skipped");
            if (set) sets.push_back(std::make_shared<const view::MarkerColorSet>(std::move(*set)));
        } catch (const std::exception& error) {
            // A file name outside the system code page throws where its path is logged.
            spdlog::warn("marker colours: a file was skipped: {}", error.what());
        }
        std::ranges::sort(sets, {}, [](const auto& set) { return Lower(set->name); });
        spdlog::info("marker colours: {} of {} file(s) loaded", sets.size(), files.size());
        view::SetMarkerColorSets(std::move(sets));
    }
}
