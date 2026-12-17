#include "CookCommon.h"
#include "CookBrdfLut.h"
#include "CookIblCommon.h"

#include <iostream>
#include <string>
#include <filesystem>
#include <algorithm>
#include <vector>
#include <cmath>
#include <thread>
#include <cstdint>
#include <cstring>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <DirectXTex.h>

namespace df::cook
{
	namespace
	{
		Vec3 evaluateDefaultSkyEnv(const Vec3& dir)
		{
			static const float pitchRad = 66.0f * (PI / 180.0f);
			static const float yawRad = -37.5f * (PI / 180.0f);
			static const Vec3 sunDir = []()
			{
				Vec3 d(std::cos(pitchRad) * std::cos(yawRad), std::sin(pitchRad),
					std::cos(pitchRad) * std::sin(yawRad));
				d.normalize();
				return d;
			}();

			static const Vec3 sunColor5500K(1.0f, 0.915f, 0.82f);
			static const float sunIntensity = 4.5f;
			static const Vec3 skyZenith(0.28f, 0.48f, 0.78f);
			static const Vec3 skyHorizon(0.78f, 0.78f, 0.74f);
			static const Vec3 groundBounce(0.48f, 0.38f, 0.26f);

			Vec3 envColor;
			if (dir.y >= 0.0f)
			{
				float upFactor = std::clamp(dir.y, 0.0f, 1.0f);
				envColor = Vec3::lerp(skyHorizon, skyZenith, std::pow(upFactor, 0.65f));
			}
			else
			{
				float downFactor = std::clamp(-dir.y, 0.0f, 1.0f);
				envColor = Vec3::lerp(skyHorizon, groundBounce, std::pow(downFactor, 0.75f));
				envColor += groundBounce * (sunColor5500K * 0.65f) * downFactor;
			}

			float sunDot = std::max(dir.dot(sunDir), 0.0f);
			if (sunDot > 0.0f)
			{
				float sunDisk = std::pow(sunDot, 256.0f) * 4.0f;
				float sunAureole = std::pow(sunDot, 16.0f) * 0.35f;
				envColor += (sunColor5500K * sunIntensity) * (sunDisk + sunAureole);
			}
			return envColor;
		}

		Vec3 prefilterEnvMapGGX(const Vec3& N, float roughness, uint32_t numSamples = 64)
		{
			if (roughness <= 0.001f) return evaluateDefaultSkyEnv(N);
			Vec3 V = N;
			Vec3 prefilteredColor(0.0f, 0.0f, 0.0f);
			float totalWeight = 0.0f;

			for (uint32_t i = 0; i < numSamples; ++i)
			{
				Vec2 Xi = hammersley(i, numSamples);
				Vec3 H = importanceSampleGGX(Xi, N, roughness);
				Vec3 L = H * (2.0f * V.dot(H)) - V;
				float NoL = std::max(N.dot(L), 0.0f);
				if (NoL > 0.0f)
				{
					prefilteredColor += evaluateDefaultSkyEnv(L) * NoL;
					totalWeight += NoL;
				}
			}
			return totalWeight > 0.0f ? (prefilteredColor * (1.0f / totalWeight)) : evaluateDefaultSkyEnv(N);
		}
	}

	bool cookLightingIBL(const std::filesystem::path& outBakedDir, BakeQuality quality, CookCache* cache)
	{
		std::filesystem::create_directories(outBakedDir);

		HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
		(void)hrCo;

		const uint64_t brdfHash = combineHashes(static_cast<uint64_t>(kCookerVersion), 0x42524446ULL);
		const uint64_t colorHash = combineHashes(static_cast<uint64_t>(kCookerVersion), 0x434F4C52ULL);
		const uint64_t envHash =
			combineHashes(static_cast<uint64_t>(kCookerVersion) ^ 0x454E5649ULL, static_cast<uint64_t>(quality));

		const std::filesystem::path brdfPath = outBakedDir / "BrdfLut.dds";
		const std::filesystem::path colorPath = outBakedDir / "ColorLut.dds";
		const std::filesystem::path envPath = outBakedDir / "DefaultEnvIBL.dds";

		const bool brdfCached = cache && std::filesystem::exists(brdfPath) &&
								cache->isKeyUpToDate("/Content/Baked/BrdfLut.dds#cook", brdfHash);
		const bool colorCached = cache && std::filesystem::exists(colorPath) &&
								 cache->isKeyUpToDate("/Content/Baked/ColorLut.dds#cook", colorHash);
		const bool envCached = cache && std::filesystem::exists(envPath) &&
							   cache->isKeyUpToDate("/Content/Baked/DefaultEnvIBL.dds#cook", envHash);

		if (brdfCached && colorCached && envCached)
		{
			std::cout << "[dfcook] Baked IBL & LUTs up to date (hash-cached)." << std::endl;
			return true;
		}

		if (!brdfCached)
		{
			if (!bakeBrdfLut(outBakedDir)) return false;
			if (cache)
			{
				cache->invalidatePathMemo(brdfPath);
				cache->setKeyHash("/Content/Baked/BrdfLut.dds#cook", brdfHash);
			}
		}

		if (!colorCached)
		{
			if (bakeColorLut(outBakedDir) && cache)
			{
				cache->invalidatePathMemo(colorPath);
				cache->setKeyHash("/Content/Baked/ColorLut.dds#cook", colorHash);
			}
		}

		if (!envCached)
		{
			uint32_t envWidth = 256;
			uint32_t envHeight = 128;
			uint32_t mipCount = 6;
			uint32_t ggxSamples = 64;

			if (quality == BakeQuality::Balanced)
			{
				envWidth = 512;
				envHeight = 256;
				ggxSamples = 128;
			}
			else if (quality == BakeQuality::Production)
			{
				envWidth = 512;
				envHeight = 256;
				ggxSamples = 256;
			}

			DirectX::ScratchImage envScratch;
			HRESULT hr = envScratch.Initialize2D(DXGI_FORMAT_R16G16B16A16_FLOAT, envWidth, envHeight, 1, mipCount);
			if (FAILED(hr))
			{
				std::cerr << "[dfcook] Failed to allocate ScratchImage for Environment IBL." << std::endl;
				return false;
			}

			std::vector<std::thread> workers;
			for (uint32_t mip = 0; mip < mipCount; ++mip)
			{
				const DirectX::Image* img = envScratch.GetImage(mip, 0, 0);
				if (!img) continue;

				uint32_t w = static_cast<uint32_t>(img->width);
				uint32_t h = static_cast<uint32_t>(img->height);
				float roughness = static_cast<float>(mip) / static_cast<float>(mipCount - 1);

				uint32_t mipThreads = std::min(h, std::max(1u, std::thread::hardware_concurrency()));
				uint32_t mipRowsPerThread = (h + mipThreads - 1) / mipThreads;

				for (uint32_t t = 0; t < mipThreads; ++t)
				{
					uint32_t startY = t * mipRowsPerThread;
					uint32_t endY = std::min(h, startY + mipRowsPerThread);
					if (startY >= h) break;

					workers.emplace_back(
						[img, startY, endY, w, h, roughness, ggxSamples]()
						{
							for (uint32_t y = startY; y < endY; ++y)
							{
								float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
								float theta = (0.5f - v) * PI;
								float sinTheta = std::sin(theta);
								float cosTheta = std::cos(theta);
								uint16_t* row = reinterpret_cast<uint16_t*>(img->pixels + y * img->rowPitch);

								for (uint32_t x = 0; x < w; ++x)
								{
									float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
									float phi = (u - 0.5f) * 2.0f * PI;
									Vec3 N(cosTheta * std::cos(phi), sinTheta, cosTheta * std::sin(phi));
									N.normalize();
									Vec3 col = prefilterEnvMapGGX(N, roughness, ggxSamples);
									row[x * 4 + 0] = floatToHalf(col.x);
									row[x * 4 + 1] = floatToHalf(col.y);
									row[x * 4 + 2] = floatToHalf(col.z);
									row[x * 4 + 3] = floatToHalf(1.0f);
								}
							}
						});
				}
				for (auto& worker : workers)
					if (worker.joinable()) worker.join();
				workers.clear();
			}

			hr = DirectX::SaveToDDSFile(envScratch.GetImages(), envScratch.GetImageCount(), envScratch.GetMetadata(),
				DirectX::DDS_FLAGS_NONE, envPath.c_str());
			if (FAILED(hr))
			{
				std::cerr << "[dfcook] Failed to save Environment IBL DDS: " << envPath.string() << std::endl;
				return false;
			}
			std::cout << "[dfcook] Baked " << mipCount << "-Mip Environment IBL (" << envWidth << "x" << envHeight
					  << ") -> DefaultEnvIBL.dds" << std::endl;
			if (cache)
			{
				cache->invalidatePathMemo(envPath);
				cache->setKeyHash("/Content/Baked/DefaultEnvIBL.dds#cook", envHash);
			}
		}

		return true;
	}
}
