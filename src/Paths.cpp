#include "pch.h"
#include "Paths.h"

#include "fusionframework/Paths.h"

namespace fo76mm::paths {

const std::filesystem::path& data_dir()
{
    static const auto dir = fusionframework::paths::DataDir("FusionMap");
    return dir;
}

const std::filesystem::path& game_root_dir()
{
    static const auto dir = fusionframework::paths::GameRoot();
    return dir;
}

std::filesystem::path sidecar_path()
{
    return game_root_dir() / L"Data" / L"F4SE" / L"Plugins" / L"FusionMap" /
           L"marker_injection.json";
}

} // namespace fo76mm::paths
