#pragma once

#include "fusionui/Texture.h"
#include "map/MapModel.h"

namespace fo76mm::ui {
    // Binds the topography shader for what is drawn next with the terrain texture; end with ImDrawCallback_ResetRenderState.
    bool PushTopographicShader(ImDrawList* list, const fusionui::Texture& texture, const topo::Terrain& terrain,
                               const ConfigState& config);
    bool DrawTopographicImage(ImDrawList* list, const fusionui::Texture& texture, ImVec2 min, ImVec2 max,
                              const topo::Terrain& terrain, const ConfigState& config);
}
