#pragma once

#include "CookCommon.h"
#include <filesystem>

namespace dfcook
{
	bool BakeBrdfLut(const std::filesystem::path& outBakedDir);
	bool BakeColorLut(const std::filesystem::path& outBakedDir);
}
