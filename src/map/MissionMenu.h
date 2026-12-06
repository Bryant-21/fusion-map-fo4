#pragma once
#include <nlohmann/json_fwd.hpp>
#include <string_view>

namespace fo76mm::missions {
    nlohmann::json Snapshot();
    bool Available(std::string_view kind, int choice);
    bool Launch(std::string_view kind, int choice);
}
