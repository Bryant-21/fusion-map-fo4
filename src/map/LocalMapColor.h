#pragma once

#include "fusionui/Texture.h"

namespace fo76mm::interior {
    fusionui::Texture RenderLocalMapColor(ID3D11ShaderResourceView* albedo, ID3D11ShaderResourceView* normals);
}
