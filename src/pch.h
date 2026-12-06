#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <F4SE/F4SE.h>
#include <RE/Fallout.h>
#include "fusionframework/PapyrusCompat.h"
#include <REL/Relocation.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/spdlog.h>

#include <Windows.h>
#include <ShlObj.h>
#include <combaseapi.h>
