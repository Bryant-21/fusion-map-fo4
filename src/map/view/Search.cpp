#include "map/view/Search.h"
#include "ui/UiText.h"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace fo76mm::view {
    namespace {
        std::string Lower(std::string_view s) {
            std::string out(s);
            std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return out;
        }

        std::string Trim(std::string_view s) {
            const auto first = s.find_first_not_of(" \t\r\n\f\v");
            if (first == std::string_view::npos) return {};
            return std::string(s.substr(first, s.find_last_not_of(" \t\r\n\f\v") - first + 1));
        }

        int Rank(const SearchEntry& entry, const std::string& q) {
            const auto name = Lower(entry.name);
            if (name == q) return 0;
            const auto at = name.find(q);
            if (at == 0) return 1;
            return at != std::string::npos ? 2 : 3;
        }
    }

    std::string_view KindName(MarkerKind kind) {
        switch (kind) {
        case MarkerKind::Quest: return "quest";
        case MarkerKind::Event: return "event";
        case MarkerKind::Actor: return "actor";
        case MarkerKind::Pin: return "pin";
        case MarkerKind::Cluster: return "cluster";
        default: return "location";
        }
    }

    SearchEntry MakeEntry(const Marker* marker, std::optional<std::size_t> markerIndex, const Activity* activity,
                          std::optional<std::size_t> activityIndex) {
        SearchEntry e;
        e.kind = activity ? activity->kind : std::string(KindName(marker->kind));
        e.name = activity ? activity->name : marker->name;
        e.sym = marker ? marker->sym : activity->sym;
        e.marker = markerIndex;
        e.activity = activityIndex;

        if (e.kind == "actor") e.hint = ActorDetails(*marker);
        else if (e.kind == "event") e.hint = i18n::Text("Public event");
        else if (e.kind == "workshop") e.hint = i18n::Text("Workshop") + (activity && activity->owned ? " \xC2\xB7 " + i18n::Text("Owned") : std::string());
        else if (e.kind == "pin") e.hint = i18n::Format("{} pin", PinCategoryName(marker->pinCategory));
        else if (e.kind == "quest") e.hint = e.sym == "fo4_QuestDoor" ? i18n::Text("Quest entrance") : i18n::Text("Quest objective");
        else e.hint = i18n::Text("Location");
        if (marker && !marker->destination.empty()) e.hint += " \xC2\xB7 " + marker->destination;
        if (!marker && !activity->hasPoint) e.hint += " \xC2\xB7 No map target";

        std::string text = e.name + " ";
        if (marker) text += marker->name + " " + marker->destination;
        text += " ";
        if (activity) {
            for (std::size_t i = 0; i < activity->objectiveTexts.size(); ++i) {
                if (i) text += " ";
                text += activity->objectiveTexts[i];
            }
        }
        e.text = Lower(text);
        return e;
    }

    std::vector<SearchEntry> RankedHits(std::vector<SearchEntry> entries, std::string_view query, std::size_t limit) {
        const auto q = Lower(Trim(query));
        std::vector<std::string> words;
        std::istringstream split(q);
        for (std::string word; split >> word;) words.push_back(word);

        std::erase_if(entries, [&](const SearchEntry& e) {
            return !std::all_of(words.begin(), words.end(), [&](const std::string& w) { return e.text.find(w) != std::string::npos; });
        });
        std::stable_sort(entries.begin(), entries.end(), [&](const SearchEntry& a, const SearchEntry& b) {
            const int ra = Rank(a, q), rb = Rank(b, q);
            if (ra != rb) return ra < rb;
            return Lower(a.name) < Lower(b.name);
        });
        if (entries.size() > limit) entries.resize(limit);
        return entries;
    }
}
