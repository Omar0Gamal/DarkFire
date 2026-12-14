#include "SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include <algorithm>
#include <cmath>

namespace Core::Renderer
{
	// HiZPyramidCPU
	void HiZPyramidCPU::initialize(uint32_t baseWidth, uint32_t baseHeight, float initialDepth)
	{
		width = baseWidth;
		height = baseHeight;
		mips.clear();
		if (baseWidth == 0 || baseHeight == 0) return;

		MipLevel mip0{};
		mip0.width = baseWidth;
		mip0.height = baseHeight;
		mip0.depths.resize(static_cast<size_t>(baseWidth) * baseHeight, initialDepth);
		mips.push_back(std::move(mip0));
	}

	void HiZPyramidCPU::setDepth(uint32_t x, uint32_t y, float depth)
	{
		if (!mips.empty() && x < width && y < height)
		{
			mips[0].depths[static_cast<size_t>(y) * width + x] = depth;
		}
	}

	void HiZPyramidCPU::generateMips()
	{
		if (mips.empty() || width == 0 || height == 0) return;

		mips.resize(1);

		uint32_t currentW = width;
		uint32_t currentH = height;

		while (currentW > 1 || currentH > 1)
		{
			uint32_t nextW = std::max(1u, currentW / 2);
			uint32_t nextH = std::max(1u, currentH / 2);

			MipLevel nextMip{};
			nextMip.width = nextW;
			nextMip.height = nextH;
			nextMip.depths.resize(static_cast<size_t>(nextW) * nextH, 0.0f);

			const auto& prevMip = mips.back();
			for (uint32_t y = 0; y < nextH; ++y)
			{
				for (uint32_t x = 0; x < nextW; ++x)
				{
					uint32_t srcX0 = x * 2;
					uint32_t srcX1 = std::min(srcX0 + 1, prevMip.width - 1);
					uint32_t srcY0 = y * 2;
					uint32_t srcY1 = std::min(srcY0 + 1, prevMip.height - 1);

					float d00 = prevMip.depths[static_cast<size_t>(srcY0) * prevMip.width + srcX0];
					float d10 = prevMip.depths[static_cast<size_t>(srcY0) * prevMip.width + srcX1];
					float d01 = prevMip.depths[static_cast<size_t>(srcY1) * prevMip.width + srcX0];
					float d11 = prevMip.depths[static_cast<size_t>(srcY1) * prevMip.width + srcX1];

					nextMip.depths[static_cast<size_t>(y) * nextW + x] = std::min({ d00, d10, d01, d11 });
				}
			}

			mips.push_back(std::move(nextMip));
			currentW = nextW;
			currentH = nextH;
		}
	}

	float HiZPyramidCPU::sampleConservativeMin(float uMin, float vMin, float uMax, float vMax) const noexcept
	{
		if (mips.empty() || width == 0 || height == 0) return 0.0f;

		float deltaX = (uMax - uMin) * static_cast<float>(width);
		float deltaY = (vMax - vMin) * static_cast<float>(height);
		float maxDelta = std::max(deltaX, deltaY);

		uint32_t maxMip = static_cast<uint32_t>(mips.size() - 1);
		uint32_t mipLevel = 0;
		if (maxDelta > 1.0f)
		{
			mipLevel = static_cast<uint32_t>(std::clamp(
				static_cast<int>(std::ceil(std::log2(maxDelta))),
				0,
				static_cast<int>(maxMip)));
		}

		const auto& mip = mips[mipLevel];
		uint32_t x0 = std::clamp(static_cast<uint32_t>(uMin * mip.width), 0u, mip.width - 1);
		uint32_t x1 = std::clamp(static_cast<uint32_t>(uMax * mip.width), 0u, mip.width - 1);
		uint32_t y0 = std::clamp(static_cast<uint32_t>(vMin * mip.height), 0u, mip.height - 1);
		uint32_t y1 = std::clamp(static_cast<uint32_t>(vMax * mip.height), 0u, mip.height - 1);

		float d00 = mip.depths[static_cast<size_t>(y0) * mip.width + x0];
		float d10 = mip.depths[static_cast<size_t>(y0) * mip.width + x1];
		float d01 = mip.depths[static_cast<size_t>(y1) * mip.width + x0];
		float d11 = mip.depths[static_cast<size_t>(y1) * mip.width + x1];

		return std::min({ d00, d10, d01, d11 });
	}

	bool SceneRenderer::testInstanceVisibilityHiZ(
		const Math::BoundingBox& localBounds,
		const Math::Matrix& worldMatrix,
		const Math::Vector4 frustumPlanes[6],
		const Math::Matrix& prevViewProj,
		const HiZPyramidCPU* hiZPyramid,
		bool cameraCutOrDisoccluded) noexcept
	{
		Math::Vector3 corners[8];
		localBounds.GetCorners(corners);
		for (int i = 0; i < 8; ++i)
		{
			corners[i] = Math::Vector3::Transform(corners[i], worldMatrix);
		}

		Math::Vector3 wMin = corners[0];
		Math::Vector3 wMax = corners[0];
		for (int i = 1; i < 8; ++i)
		{
			wMin = Math::Vector3::Min(wMin, corners[i]);
			wMax = Math::Vector3::Max(wMax, corners[i]);
		}

		// Phase 1: 6-plane frustum test
		for (int i = 0; i < 6; ++i)
		{
			const Math::Vector4& plane = frustumPlanes[i];
			Math::Vector3 p{};
			p.x = (plane.x >= 0.0f) ? wMax.x : wMin.x;
			p.y = (plane.y >= 0.0f) ? wMax.y : wMin.y;
			p.z = (plane.z >= 0.0f) ? wMax.z : wMin.z;

			if ((plane.x * p.x + plane.y * p.y + plane.z * p.z + plane.w) < 0.0f)
			{
				return false;
			}
		}

		// Phase 2: Hi-Z Occlusion Culling
		if (hiZPyramid == nullptr || cameraCutOrDisoccluded)
		{
			return true;
		}

		float uMin = 1.0f;
		float uMax = 0.0f;
		float vMin = 1.0f;
		float vMax = 0.0f;
		float closestDepth = 0.0f;

		constexpr float kNearClip = 0.001f;

		for (int i = 0; i < 8; ++i)
		{
			Math::Vector4 clipPos = Math::Vector4::Transform(
				Math::Vector4(corners[i].x, corners[i].y, corners[i].z, 1.0f),
				prevViewProj);

			if (clipPos.w <= kNearClip)
			{
				return true;
			}

			float invW = 1.0f / clipPos.w;
			float ndcX = clipPos.x * invW;
			float ndcY = clipPos.y * invW;
			float ndcZ = clipPos.z * invW;

			if (ndcZ > 1.0f || ndcZ <= 0.0f)
			{
				return true;
			}

			float u = ndcX * 0.5f + 0.5f;
			float v = -ndcY * 0.5f + 0.5f;

			uMin = std::min(uMin, u);
			uMax = std::max(uMax, u);
			vMin = std::min(vMin, v);
			vMax = std::max(vMax, v);
			closestDepth = std::max(closestDepth, ndcZ);
		}

		uMin = std::clamp(uMin, 0.0f, 1.0f);
		uMax = std::clamp(uMax, 0.0f, 1.0f);
		vMin = std::clamp(vMin, 0.0f, 1.0f);
		vMax = std::clamp(vMax, 0.0f, 1.0f);

		float occluderMinDepth = hiZPyramid->sampleConservativeMin(uMin, vMin, uMax, vMax);

		if (closestDepth < occluderMinDepth - 1e-4f)
		{
			return false;
		}

		return true;
	}

	LodSelectionResult SceneRenderer::evaluateLodWithHysteresis(
		uint32_t availableLodCount,
		float distanceToCamera,
		int32_t lodBias,
		uint32_t previousLodIndex,
		float hysteresisRatio,
		float crossFadeWidth) noexcept
	{
		LodSelectionResult result{};
		if (availableLodCount == 0)
		{
			return result;
		}

		if (availableLodCount == 1)
		{
			result.activeLodIndex = 0;
			result.nextLodIndex = 0;
			result.crossFadeWeight = 0.0f;
			result.isCrossFading = false;
			return result;
		}

		// lodBias override (1 -> LOD0, 2 -> LOD1, etc.)
		if (lodBias >= 1 && lodBias <= static_cast<int32_t>(availableLodCount))
		{
			result.activeLodIndex = static_cast<uint32_t>(lodBias - 1);
			result.nextLodIndex = result.activeLodIndex;
			result.crossFadeWeight = 0.0f;
			result.isCrossFading = false;
			return result;
		}

		constexpr float kBaseThresholds[] = { 25.0f, 60.0f, 150.0f, 300.0f, 600.0f };
		auto getThreshold = [&](uint32_t lod) -> float {
			if (lod < std::size(kBaseThresholds)) return kBaseThresholds[lod];
			return kBaseThresholds[std::size(kBaseThresholds) - 1] * std::pow(2.0f, static_cast<float>(lod - std::size(kBaseThresholds) + 1));
		};

		uint32_t currentLod = std::min(previousLodIndex, availableLodCount - 1);

		// Step up to coarser LOD
		while (currentLod + 1 < availableLodCount)
		{
			float upThreshold = getThreshold(currentLod) * (1.0f + hysteresisRatio);
			if (distanceToCamera > upThreshold)
			{
				currentLod++;
			}
			else
			{
				break;
			}
		}

		// Step down to finer LOD
		while (currentLod > 0)
		{
			float downThreshold = getThreshold(currentLod - 1) * (1.0f - hysteresisRatio);
			if (distanceToCamera < downThreshold)
			{
				currentLod--;
			}
			else
			{
				break;
			}
		}

		result.activeLodIndex = currentLod;
		result.nextLodIndex = currentLod;
		result.crossFadeWeight = 0.0f;
		result.isCrossFading = false;

		// Cross-fade evaluation
		if (currentLod + 1 < availableLodCount && crossFadeWidth > 0.0f)
		{
			float upThreshold = getThreshold(currentLod) * (1.0f + hysteresisRatio);
			float bandStart = upThreshold - crossFadeWidth;
			if (distanceToCamera >= bandStart && distanceToCamera <= upThreshold)
			{
				float t = (distanceToCamera - bandStart) / crossFadeWidth;
				result.nextLodIndex = currentLod + 1;
				result.crossFadeWeight = std::clamp(t, 0.0f, 1.0f);
				result.isCrossFading = (result.crossFadeWeight > 0.0f && result.crossFadeWeight < 1.0f);
			}
		}
		else if (currentLod > 0 && crossFadeWidth > 0.0f)
		{
			float downThreshold = getThreshold(currentLod - 1) * (1.0f - hysteresisRatio);
			float bandEnd = downThreshold + crossFadeWidth;
			if (distanceToCamera >= downThreshold && distanceToCamera <= bandEnd)
			{
				float t = (bandEnd - distanceToCamera) / crossFadeWidth;
				result.nextLodIndex = currentLod - 1;
				result.crossFadeWeight = std::clamp(t, 0.0f, 1.0f);
				result.isCrossFading = (result.crossFadeWeight > 0.0f && result.crossFadeWeight < 1.0f);
			}
		}

		return result;
	}

	float SceneRenderer::computeBayerDither4x4(uint32_t pixelX, uint32_t pixelY) noexcept
	{
		constexpr uint8_t kBayer4x4[4][4] = {
			{  0,  8,  2, 10 },
			{ 12,  4, 14,  6 },
			{  3, 11,  1,  9 },
			{ 15,  7, 13,  5 }
		};
		return static_cast<float>(kBayer4x4[pixelY % 4][pixelX % 4]) / 16.0f;
	}
}
