#pragma once

namespace fo76mm::quest_art {
    // Game thread: reads the quest's movie (a path under Interface) and hands it to MapModel::SetQuestArt.
    void Load(const char* path);
}
