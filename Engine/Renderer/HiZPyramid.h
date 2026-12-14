#pragma once

#include "Engine/Core/Defines.h"
#include <cstdint>
#include <vector>

namespace Core::Renderer
{
	struct DF_API HiZPyramidCPU
	{
		struct MipLevel
		{
			uint32_t width = 0;
			uint32_t height = 0;
			std::vector<float> depths;
		};

		uint32_t width = 0;
		uint32_t height = 0;
		std::vector<MipLevel> mips;

		void initialize(uint32_t baseWidth, uint32_t baseHeight, float initialDepth);
		void setDepth(uint32_t x, uint32_t y, float depth);
		void generateMips();
		float sampleConservativeMin(float uMin, float vMin, float uMax, float vMax) const noexcept;
	};
}
