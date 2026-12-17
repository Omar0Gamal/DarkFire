#pragma once

#include "CookCommon.h"
#include <filesystem>

namespace dfcook
{
	bool bakeBrdfLut(const std::filesystem::path& outBakedDir);
	bool bakeColorLut(const std::filesystem::path& outBakedDir);
}
