#pragma once

#include "CookCommon.h"
#include <filesystem>

namespace df::cook
{
	bool bakeBrdfLut(const std::filesystem::path& outBakedDir);
	bool bakeColorLut(const std::filesystem::path& outBakedDir);
}
