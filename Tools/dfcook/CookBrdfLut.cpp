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
		Vec2 integrateBRDF(float NoV, float roughness, uint32_t numSamples = 64)
		{
			Vec3 V(std::sqrt(std::max(0.0f, 1.0f - NoV * NoV)), 0.0f, NoV);
			Vec3 N(0.0f, 0.0f, 1.0f);

			float A = 0.0f;
			float B = 0.0f;

			for (uint32_t i = 0; i < numSamples; ++i)
			{
				Vec2 Xi = hammersley(i, numSamples);
				Vec3 H = importanceSampleGGX(Xi, N, roughness);
				Vec3 L = H * (2.0f * V.dot(H)) - V;

				float NoL = std::max(L.z, 0.0f);
				float NoH = std::max(H.z, 0.0f);
				float VoH = std::max(V.dot(H), 0.0f);

				if (NoL > 0.0f)
				{
					float k = (roughness * roughness) / 2.0f;
					float G_V = NoV / (NoV * (1.0f - k) + k);
					float G_L = NoL / (NoL * (1.0f - k) + k);
					float G = G_V * G_L;

					float G_Vis = (NoH > 1e-5f) ? ((G * VoH) / (NoH * NoV)) : 0.0f;
					float Fc = std::pow(1.0f - VoH, 5.0f);

					A += (1.0f - Fc) * G_Vis;
					B += Fc * G_Vis;
				}
			}
			return {A / static_cast<float>(numSamples), B / static_cast<float>(numSamples)};
		}
	}

	bool bakeBrdfLut(const std::filesystem::path& outBakedDir)
	{
		const uint32_t lutSize = 256;
		DirectX::ScratchImage lutScratch;
		HRESULT hr = lutScratch.Initialize2D(DXGI_FORMAT_R16G16B16A16_FLOAT, lutSize, lutSize, 1, 1);
		if (FAILED(hr))
		{
			std::cerr << "[dfcook] Failed to allocate ScratchImage for BRDF LUT." << std::endl;
			return false;
		}

		const DirectX::Image* lutImg = lutScratch.GetImage(0, 0, 0);
		if (!lutImg)
		{
			std::cerr << "[dfcook] Failed to acquire image pointer for BRDF LUT." << std::endl;
			return false;
		}

		uint32_t numThreads = std::max(1u, std::thread::hardware_concurrency());
		std::vector<std::thread> workers;
		uint32_t rowsPerThread = (lutSize + numThreads - 1) / numThreads;

		for (uint32_t t = 0; t < numThreads; ++t)
		{
			uint32_t startY = t * rowsPerThread;
			uint32_t endY = std::min(lutSize, startY + rowsPerThread);
			if (startY >= lutSize) break;

			workers.emplace_back(
				[lutImg, startY, endY, lutSize]()
				{
					for (uint32_t y = startY; y < endY; ++y)
					{
						float roughness =
							std::clamp((static_cast<float>(y) + 0.5f) / static_cast<float>(lutSize), 0.001f, 1.0f);
						uint16_t* row = reinterpret_cast<uint16_t*>(lutImg->pixels + y * lutImg->rowPitch);

						for (uint32_t x = 0; x < lutSize; ++x)
						{
							float NoV =
								std::clamp((static_cast<float>(x) + 0.5f) / static_cast<float>(lutSize), 0.001f, 1.0f);
							Vec2 res = integrateBRDF(NoV, roughness, 64);

							row[x * 4 + 0] = floatToHalf(res.x);
							row[x * 4 + 1] = floatToHalf(res.y);
							row[x * 4 + 2] = floatToHalf(0.0f);
							row[x * 4 + 3] = floatToHalf(1.0f);
						}
					}
				});
		}
		for (auto& w : workers)
			if (w.joinable()) w.join();
		workers.clear();

		std::filesystem::path brdfPath = outBakedDir / "BrdfLut.dds";
		hr = DirectX::SaveToDDSFile(lutScratch.GetImages(), lutScratch.GetImageCount(), lutScratch.GetMetadata(),
			DirectX::DDS_FLAGS_NONE, brdfPath.c_str());

		if (FAILED(hr))
		{
			std::cerr << "[dfcook] Failed to save BRDF LUT DDS: " << brdfPath.string() << std::endl;
			return false;
		}
		std::cout << "[dfcook] Baked Split-Sum BRDF LUT -> BrdfLut.dds" << std::endl;
		return true;
	}

	bool bakeColorLut(const std::filesystem::path& outBakedDir)
	{
		const uint32_t lut3dSize = 32;
		DirectX::ScratchImage lut3dScratch;
		HRESULT hr = lut3dScratch.Initialize3D(DXGI_FORMAT_R8G8B8A8_UNORM, lut3dSize, lut3dSize, lut3dSize, 1);
		if (FAILED(hr)) return false;

		const DirectX::Image* img3D = lut3dScratch.GetImage(0, 0, 0);
		if (!img3D) return false;

		for (uint32_t z = 0; z < lut3dSize; ++z)
		{
			float b = static_cast<float>(z) / static_cast<float>(lut3dSize - 1);
			uint8_t* slice = img3D->pixels + z * img3D->slicePitch;
			for (uint32_t y = 0; y < lut3dSize; ++y)
			{
				float g = static_cast<float>(y) / static_cast<float>(lut3dSize - 1);
				uint8_t* row = slice + y * img3D->rowPitch;
				for (uint32_t x = 0; x < lut3dSize; ++x)
				{
					float r = static_cast<float>(x) / static_cast<float>(lut3dSize - 1);
					row[x * 4 + 0] = static_cast<uint8_t>(std::clamp(r * 255.0f, 0.0f, 255.0f));
					row[x * 4 + 1] = static_cast<uint8_t>(std::clamp(g * 255.0f, 0.0f, 255.0f));
					row[x * 4 + 2] = static_cast<uint8_t>(std::clamp(b * 255.0f, 0.0f, 255.0f));
					row[x * 4 + 3] = 255;
				}
			}
		}
		std::filesystem::path lut3dPath = outBakedDir / "ColorLut.dds";
		DirectX::SaveToDDSFile(lut3dScratch.GetImages(), lut3dScratch.GetImageCount(), lut3dScratch.GetMetadata(),
			DirectX::DDS_FLAGS_NONE, lut3dPath.c_str());
		std::cout << "[dfcook] Baked 3D Color LUT -> ColorLut.dds" << std::endl;
		return true;
	}

	bool convolveProbeHDR(const std::filesystem::path& inHdrPath, const std::filesystem::path& outDdsPath,
		BakeQuality quality)
	{
		if (!std::filesystem::exists(inHdrPath)) return false;

		DirectX::ScratchImage hdrScratch;
		HRESULT hr = DirectX::LoadFromHDRFile(inHdrPath.c_str(), nullptr, hdrScratch);
		if (FAILED(hr) || !hdrScratch.GetImage(0, 0, 0))
		{
			std::cerr << "[dfcook] Failed to load HDR file: " << inHdrPath.string() << std::endl;
			return false;
		}

		uint32_t outWidth = (quality == BakeQuality::Production) ? 1024 : 512;
		uint32_t outHeight = outWidth / 2;
		uint32_t mipCount = 6;
		uint32_t ggxSamples =
			(quality == BakeQuality::Production) ? 512 : (quality == BakeQuality::Balanced ? 128 : 64);

		DirectX::ScratchImage specScratch;
		hr = specScratch.Initialize2D(DXGI_FORMAT_R16G16B16A16_FLOAT, outWidth, outHeight, 1, mipCount);
		if (FAILED(hr)) return false;

		const DirectX::Image* srcImg = hdrScratch.GetImage(0, 0, 0);
		const float srcW = static_cast<float>(srcImg->width);
		const float srcH = static_cast<float>(srcImg->height);
		const uint32_t maxSrcX = static_cast<uint32_t>(srcImg->width - 1);
		const uint32_t maxSrcY = static_cast<uint32_t>(srcImg->height - 1);

		auto sampleSrcHDR = [srcImg, srcW, srcH, maxSrcX, maxSrcY](const Vec3& dir) -> Vec3
		{
			float phi = std::atan2(dir.z, dir.x);
			float theta = std::asin(std::clamp(dir.y, -1.0f, 1.0f));
			float u = phi * (0.5f / PI) + 0.5f;
			float v = 0.5f - theta * (1.0f / PI);
			uint32_t px = std::clamp(static_cast<uint32_t>(u * srcW), 0u, maxSrcX);
			uint32_t py = std::clamp(static_cast<uint32_t>(v * srcH), 0u, maxSrcY);
			const float* pix =
				reinterpret_cast<const float*>(srcImg->pixels + py * srcImg->rowPitch + px * sizeof(float) * 4);
			return Vec3(pix[0], pix[1], pix[2]);
		};

		std::vector<std::thread> workers;
		for (uint32_t mip = 0; mip < mipCount; ++mip)
		{
			const DirectX::Image* img = specScratch.GetImage(mip, 0, 0);
			if (!img) continue;

			uint32_t w = static_cast<uint32_t>(img->width);
			uint32_t h = static_cast<uint32_t>(img->height);
			float roughness = static_cast<float>(mip) / static_cast<float>(mipCount - 1);

			uint32_t mipThreads = std::min(h, std::max(1u, std::thread::hardware_concurrency()));
			uint32_t mipRows = (h + mipThreads - 1) / mipThreads;

			for (uint32_t t = 0; t < mipThreads; ++t)
			{
				uint32_t startY = t * mipRows;
				uint32_t endY = std::min(h, startY + mipRows);
				if (startY >= h) break;

				workers.emplace_back(
					[img, startY, endY, w, h, roughness, ggxSamples, &sampleSrcHDR]()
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

								Vec3 prefilteredColor(0.0f, 0.0f, 0.0f);
								if (roughness <= 0.001f)
								{
									prefilteredColor = sampleSrcHDR(N);
								}
								else
								{
									float totalWeight = 0.0f;
									Vec3 V = N;
									for (uint32_t i = 0; i < ggxSamples; ++i)
									{
										Vec2 Xi = hammersley(i, ggxSamples);
										Vec3 H = importanceSampleGGX(Xi, N, roughness);
										Vec3 L = H * (2.0f * V.dot(H)) - V;
										float NoL = std::max(N.dot(L), 0.0f);
										if (NoL > 0.0f)
										{
											prefilteredColor += sampleSrcHDR(L) * NoL;
											totalWeight += NoL;
										}
									}
									if (totalWeight > 0.0f) prefilteredColor *= (1.0f / totalWeight);
								}

								row[x * 4 + 0] = floatToHalf(prefilteredColor.x);
								row[x * 4 + 1] = floatToHalf(prefilteredColor.y);
								row[x * 4 + 2] = floatToHalf(prefilteredColor.z);
								row[x * 4 + 3] = floatToHalf(1.0f);
							}
						}
					});
			}

			for (auto& worker : workers)
				if (worker.joinable()) worker.join();
			workers.clear();
		}

		if (outDdsPath.has_parent_path())
		{
			std::error_code ec;
			std::filesystem::create_directories(outDdsPath.parent_path(), ec);
		}
		hr = DirectX::SaveToDDSFile(specScratch.GetImages(), specScratch.GetImageCount(), specScratch.GetMetadata(),
			DirectX::DDS_FLAGS_NONE, outDdsPath.c_str());
		if (SUCCEEDED(hr))
			std::cout << "[dfcook] Convolved HDR probe -> " << outDdsPath.filename().string() << std::endl;

		std::string irradStr = outDdsPath.string();
		size_t dotPos = irradStr.rfind('.');
		irradStr = (dotPos != std::string::npos) ? (irradStr.substr(0, dotPos) + "_Irradiance.dds")
												 : (irradStr + "_Irradiance.dds");

		DirectX::ScratchImage irradScratch;
		hr = irradScratch.Initialize2D(DXGI_FORMAT_R16G16B16A16_FLOAT, 128, 64, 1, 1);
		if (SUCCEEDED(hr))
		{
			const DirectX::Image* irradImg = irradScratch.GetImage(0, 0, 0);
			const uint32_t diffSamples = (quality == BakeQuality::Production) ? 512 : 128;
			std::vector<Vec3> localRays(diffSamples);
			for (uint32_t s = 0; s < diffSamples; ++s)
			{
				const Vec2 xi = hammersley(s, diffSamples);
				const float cosT = std::sqrt(std::max(0.0f, 1.0f - xi.x));
				const float sinT = std::sqrt(std::max(0.0f, xi.x));
				const float rPhi = 2.0f * PI * xi.y;
				localRays[s] = Vec3(sinT * std::cos(rPhi), cosT, sinT * std::sin(rPhi));
			}

			const uint32_t diffThreads = std::min(64u, std::max(1u, std::thread::hardware_concurrency()));
			const uint32_t rowsPerDiffThread = (64u + diffThreads - 1u) / diffThreads;
			std::vector<std::thread> diffWorkers;
			for (uint32_t t = 0; t < diffThreads; ++t)
			{
				const uint32_t startY = t * rowsPerDiffThread;
				const uint32_t endY = std::min(64u, startY + rowsPerDiffThread);
				if (startY >= 64u) break;

				diffWorkers.emplace_back(
					[irradImg, startY, endY, diffSamples, &localRays, &sampleSrcHDR]()
					{
						for (uint32_t y = startY; y < endY; ++y)
						{
							float v = (static_cast<float>(y) + 0.5f) / 64.0f;
							float theta = (0.5f - v) * PI;
							float sinTheta = std::sin(theta);
							float cosTheta = std::cos(theta);
							uint16_t* row = reinterpret_cast<uint16_t*>(irradImg->pixels + y * irradImg->rowPitch);

							for (uint32_t x = 0; x < 128; ++x)
							{
								float u = (static_cast<float>(x) + 0.5f) / 128.0f;
								float phi = (u - 0.5f) * 2.0f * PI;
								Vec3 N(cosTheta * std::cos(phi), sinTheta, cosTheta * std::sin(phi));
								N.normalize();

								Vec3 irradiance(0.0f, 0.0f, 0.0f);
								Vec3 up = std::abs(N.z) < 0.999f ? Vec3(0.0f, 0.0f, 1.0f) : Vec3(1.0f, 0.0f, 0.0f);
								Vec3 right = up.cross(N);
								right.normalize();
								Vec3 forward = N.cross(right);

								for (uint32_t s = 0; s < diffSamples; ++s)
								{
									const Vec3& lr = localRays[s];
									Vec3 sampleRay = right * lr.x + N * lr.y + forward * lr.z;
									irradiance += sampleSrcHDR(sampleRay);
								}
								irradiance *= (1.0f / static_cast<float>(diffSamples));

								row[x * 4 + 0] = floatToHalf(irradiance.x);
								row[x * 4 + 1] = floatToHalf(irradiance.y);
								row[x * 4 + 2] = floatToHalf(irradiance.z);
								row[x * 4 + 3] = floatToHalf(1.0f);
							}
						}
					});
			}
			for (auto& w : diffWorkers)
				if (w.joinable()) w.join();

			std::filesystem::path irradPath(irradStr);
			hr = DirectX::SaveToDDSFile(irradScratch.GetImages(), irradScratch.GetImageCount(),
				irradScratch.GetMetadata(), DirectX::DDS_FLAGS_NONE, irradPath.c_str());
			if (SUCCEEDED(hr))
				std::cout << "[dfcook] Convolved Diffuse Irradiance -> " << irradPath.filename().string() << std::endl;
			else std::cerr << "[dfcook] Failed to save Diffuse Irradiance DDS: " << irradPath.string() << std::endl;
		}

		return true;
	}
}
