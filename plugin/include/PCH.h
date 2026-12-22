#pragma once

#ifndef NOMINMAX
#	define NOMINMAX
#endif

#include "RE/Skyrim.h"
#include "SKSE/SKSE.h"

#ifdef min
#	undef min
#endif
#ifdef max
#	undef max
#endif
#include <SimpleIni.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace logger = SKSE::log;
using namespace std::literals;
