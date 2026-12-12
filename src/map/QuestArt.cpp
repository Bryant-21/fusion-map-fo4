#include "pch.h"
#include "map/QuestArt.h"
#include "map/MapModel.h"
#include "map/SwfMovie.h"

#include <RE/B/BSResourceNiBinaryStream.h>

namespace fo76mm::quest_art {
    void Load(const char* path) {
        constexpr std::size_t kMaxBytes = 16u << 20;
        if (!path || !*path) return;
        std::vector<std::byte> bytes;
        if (RE::BSResourceNiBinaryStream stream((std::string("Interface\\") + path).c_str()); stream) {
            std::byte buffer[1 << 14];
            while (const auto read = stream.binary_read(buffer, sizeof(buffer))) {
                bytes.insert(bytes.end(), buffer, buffer + read);
                if (bytes.size() > kMaxBytes) break;
            }
        }
        auto movie = swf::Movie::Load(bytes);
        if (!movie) spdlog::info("quest art: cannot play Interface\\{} ({} bytes)", path, bytes.size());
        MapModel::Get().SetQuestArt({path, std::move(movie)});
    }
}
