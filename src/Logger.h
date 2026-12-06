#pragma once
#include "fusionframework/Log.h"

namespace fo76mm::logger {

inline void init()
{
    fusionframework::log::Init("FusionMap");
}

} // namespace fo76mm::logger
