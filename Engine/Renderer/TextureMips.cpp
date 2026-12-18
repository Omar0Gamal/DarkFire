#include "SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/VFS/AssetPathResolver.h"
#include <DirectXTex.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#ifdef _WIN32
#include <objbase.h>
#endif

namespace df::renderer
{
	static void ensureWICCOMInitialized()
	{
#ifdef _WIN32
		CoInitializeEx(nullptr, COINIT_MULTITHREADED);
#endif
	}
	std::shared_ptr<rhi::IGpuTexture> SceneRenderer::getOrCreateORMTexture(const std::string& roughnessPath,
		const std::string& metallicPath)
	{
		std::string cacheKey = "orm:" + roughnessPath + "|" + metallicPath;
		auto it = m_resources.textures.find(cacheKey);
		if (it != m_resources.textures.end())
		{
			return it->second;
		}

		const std::string& baseSrcPath = !roughnessPath.empty() ? roughnessPath : metallicPath;
		if (!baseSrcPath.empty())
		{
			std::string baseLower = baseSrcPath;
			std::transform(baseLower.begin(), baseLower.end(), baseLower.begin(), ::tolower);

			std::string ormDdsPath;
			size_t rPos = baseLower.rfind("_roughness.");
			if (rPos != std::string::npos)
			{
				ormDdsPath = baseSrcPath.substr(0, rPos) + "_orm.dds";
			}
			else
			{
				size_t mPos = baseLower.rfind("_metallic.");
				if (mPos != std::string::npos)
				{
					ormDdsPath = baseSrcPath.substr(0, mPos) + "_orm.dds";
				}
				else
				{
					std::filesystem::path p(baseSrcPath);
					std::string stem = p.stem().generic_string();
					p.replace_filename(stem + "_orm.dds");
					ormDdsPath = p.generic_string();
				}
			}

			std::string foundOrmDdsPath;
			if (df::AssetPathResolver::resolve("Build/Cooked/" + ormDdsPath).has_value())
			{
				foundOrmDdsPath = "Build/Cooked/" + ormDdsPath;
			}
			else if (df::AssetPathResolver::resolve("Cooked/" + ormDdsPath).has_value())
			{
				foundOrmDdsPath = "Cooked/" + ormDdsPath;
			}
			else if (df::AssetPathResolver::resolve(ormDdsPath).has_value())
			{
				foundOrmDdsPath = ormDdsPath;
			}

			if (!foundOrmDdsPath.empty())
			{
				auto fastTex = getOrCreateTexture(foundOrmDdsPath, false);
				if (fastTex)
				{
					m_resources.textures[cacheKey] = fastTex;
					return fastTex;
				}
			}
		}

		DF_PROFILE_SCOPE("SceneRenderer::BuildORMTexture");

		auto loadSingleImage = [](const std::string& path, DirectX::TexMetadata& meta,
								   DirectX::ScratchImage& scratch) -> bool
		{
			if (path.empty()) return false;
			auto binRes = df::AssetPathResolver::readBinary(path);
			if (!binRes.isOk() || binRes.value().empty()) return false;
			const auto& bytes = binRes.value();

			std::string ext;
			auto dot = path.find_last_of('.');
			if (dot != std::string::npos)
			{
				ext = path.substr(dot);
				std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
			}

			HRESULT hr = E_FAIL;
			if (ext == ".dds")
				hr = DirectX::LoadFromDDSMemory(bytes.data(), bytes.size(), DirectX::DDS_FLAGS_NONE, &meta, scratch);
			else if (ext == ".tga") hr = DirectX::LoadFromTGAMemory(bytes.data(), bytes.size(), &meta, scratch);
			else
			{
				ensureWICCOMInitialized();
				hr = DirectX::LoadFromWICMemory(bytes.data(), bytes.size(), DirectX::WIC_FLAGS_NONE, &meta, scratch);
			}

			return SUCCEEDED(hr) && scratch.GetImageCount() > 0;
		};

		DirectX::TexMetadata roughMeta{};
		DirectX::ScratchImage roughScratch;
		bool hasRough = loadSingleImage(roughnessPath, roughMeta, roughScratch);

		DirectX::TexMetadata metalMeta{};
		DirectX::ScratchImage metalScratch;
		bool hasMetal = loadSingleImage(metallicPath, metalMeta, metalScratch);

		size_t width = 1;
		size_t height = 1;
		if (hasRough)
		{
			width = std::max(width, roughMeta.width);
			height = std::max(height, roughMeta.height);
		}
		if (hasMetal)
		{
			width = std::max(width, metalMeta.width);
			height = std::max(height, metalMeta.height);
		}

		DirectX::ScratchImage ormImage;
		HRESULT hr = ormImage.Initialize2D(DXGI_FORMAT_R8G8B8A8_UNORM, width, height, 1, 1);
		if (FAILED(hr))
		{
			DF_LOG_ERROR("Renderer", "Failed to initialize ORM texture scratch image ({}x{})", width, height);
			return nullptr;
		}

		const DirectX::Image* dstImage = ormImage.GetImage(0, 0, 0);
		const DirectX::Image* roughImg = hasRough ? roughScratch.GetImage(0, 0, 0) : nullptr;
		const DirectX::Image* metalImg = hasMetal ? metalScratch.GetImage(0, 0, 0) : nullptr;

		auto getByteSample = [](const DirectX::Image* img, DXGI_FORMAT fmt, size_t x, size_t y, size_t w, size_t h,
								 uint8_t defVal) -> uint8_t
		{
			if (!img || w == 0 || h == 0) return defVal;
			size_t sx = x * img->width / w;
			size_t sy = y * img->height / h;
			if (sx >= img->width) sx = img->width - 1;
			if (sy >= img->height) sy = img->height - 1;

			const uint8_t* row = img->pixels + sy * img->rowPitch;
			if (fmt == DXGI_FORMAT_R8_UNORM || fmt == DXGI_FORMAT_A8_UNORM || fmt == DXGI_FORMAT_R8_UINT)
			{
				return row[sx];
			}
			size_t bpp = DirectX::BitsPerPixel(fmt) / 8;
			if (bpp >= 3)
			{
				return row[sx * bpp + 0];
			}
			if (bpp >= 1)
			{
				return row[sx * bpp];
			}
			return defVal;
		};

		bool isConstantMetal = !hasMetal || (metalMeta.width <= 1 && metalMeta.height <= 1);
		uint8_t constMetalVal =
			isConstantMetal ? (hasMetal ? getByteSample(metalImg, metalMeta.format, 0, 0, 1, 1, 0) : 0) : 0;

		bool directRough = hasRough && (roughMeta.width == width && roughMeta.height == height);
		bool isRoughR8 =
			directRough && (roughMeta.format == DXGI_FORMAT_R8_UNORM || roughMeta.format == DXGI_FORMAT_A8_UNORM ||
							   roughMeta.format == DXGI_FORMAT_R8_UINT);
		size_t roughBpp = directRough ? (DirectX::BitsPerPixel(roughMeta.format) / 8) : 1;

		for (size_t y = 0; y < height; ++y)
		{
			uint8_t* dstRow = dstImage->pixels + y * dstImage->rowPitch;
			const uint8_t* roughRow = directRough ? (roughImg->pixels + y * roughImg->rowPitch) : nullptr;
			const uint8_t* metalRow =
				(!isConstantMetal && hasMetal && metalMeta.width == width && metalMeta.height == height)
					? (metalImg->pixels + y * metalImg->rowPitch)
					: nullptr;
			size_t metalBpp = metalRow ? (DirectX::BitsPerPixel(metalMeta.format) / 8) : 1;

			for (size_t x = 0; x < width; ++x)
			{
				uint8_t rVal;
				if (isRoughR8)
				{
					rVal = roughRow[x];
				}
				else if (roughRow)
				{
					rVal = roughRow[x * roughBpp];
				}
				else
				{
					rVal = getByteSample(roughImg, roughMeta.format, x, y, width, height, 128);
				}

				uint8_t mVal;
				if (isConstantMetal)
				{
					mVal = constMetalVal;
				}
				else if (metalRow)
				{
					mVal = metalRow[x * metalBpp];
				}
				else
				{
					mVal = getByteSample(metalImg, metalMeta.format, x, y, width, height, 0);
				}

				// Pack ORM: R = Occlusion (255), G = Roughness, B = Metallic, A = 255
				dstRow[x * 4 + 0] = 255;
				dstRow[x * 4 + 1] = rVal;
				dstRow[x * 4 + 2] = mVal;
				dstRow[x * 4 + 3] = 255;
			}
		}

		DirectX::ScratchImage mipChain;
		if (width > 1 && height > 1)
		{
			DirectX::GenerateMipMaps(*dstImage, DirectX::TEX_FILTER_DEFAULT, 0, mipChain);
		}

		const DirectX::ScratchImage& finalScratch = (mipChain.GetImageCount() > 0) ? mipChain : ormImage;
		const auto& finalMeta = finalScratch.GetMetadata();

		if (!baseSrcPath.empty() && finalScratch.GetImageCount() > 0)
		{
			std::filesystem::path relBase(baseSrcPath);
			std::string relStr = relBase.generic_string();
			std::filesystem::path physicalOrmDdsPath;
			if (relStr.starts_with("Templates/"))
			{
				std::string after = relStr.substr(10);
				auto slashPos = after.find('/');
				if (slashPos != std::string::npos)
				{
					physicalOrmDdsPath = std::filesystem::path("Build") / after.substr(0, slashPos) / "Cache" /
										 "Textures" / after.substr(slashPos + 1);
				}
			}
			if (physicalOrmDdsPath.empty())
			{
				physicalOrmDdsPath = std::filesystem::path("Build/Engine/Cache/Textures") / relBase;
			}

			std::string stemLower = physicalOrmDdsPath.filename().generic_string();
			std::transform(stemLower.begin(), stemLower.end(), stemLower.begin(), ::tolower);
			size_t rPosPhys = stemLower.rfind("_roughness.");
			if (rPosPhys != std::string::npos)
			{
				std::string fn = physicalOrmDdsPath.filename().generic_string().substr(0, rPosPhys) + "_orm.dds";
				physicalOrmDdsPath.replace_filename(fn);
			}
			else
			{
				size_t mPosPhys = stemLower.rfind("_metallic.");
				if (mPosPhys != std::string::npos)
				{
					std::string fn = physicalOrmDdsPath.filename().generic_string().substr(0, mPosPhys) + "_orm.dds";
					physicalOrmDdsPath.replace_filename(fn);
				}
				else
				{
					std::string stem = physicalOrmDdsPath.stem().generic_string();
					physicalOrmDdsPath.replace_filename(stem + "_orm.dds");
				}
			}

			std::error_code ec;
			std::filesystem::create_directories(physicalOrmDdsPath.parent_path(), ec);
			DirectX::SaveToDDSFile(finalScratch.GetImages(), finalScratch.GetImageCount(), finalScratch.GetMetadata(),
				DirectX::DDS_FLAGS_NONE, physicalOrmDdsPath.c_str());
		}

		std::vector<rhi::SubresourceData> subresources(finalMeta.mipLevels);
		for (size_t i = 0; i < finalMeta.mipLevels; ++i)
		{
			const DirectX::Image* img = finalScratch.GetImage(i, 0, 0);
			if (img)
			{
				subresources[i].data = img->pixels;
				subresources[i].rowPitch = static_cast<uint32_t>(img->rowPitch);
				subresources[i].slicePitch = static_cast<uint32_t>(img->slicePitch);
			}
		}

		rhi::GpuTextureDesc texDesc{};
		texDesc.width = static_cast<uint32_t>(finalMeta.width);
		texDesc.height = static_cast<uint32_t>(finalMeta.height);
		texDesc.mipLevels = static_cast<uint32_t>(finalMeta.mipLevels);
		texDesc.arraySize = 1;
		texDesc.format = rhi::PixelFormat::R8G8B8A8_UNORM;
		texDesc.usage = rhi::BufferUsage::Default;
		texDesc.bindFlags = rhi::BufferBindFlags::ShaderResource;

		auto texRes = m_device.createTextureSubresources(texDesc, subresources);
		if (texRes.isOk())
		{
			m_resources.textures[cacheKey] = *texRes;
			DF_LOG_INFO("Renderer", "Generated ORM texture '{}' ({}x{}, {} mips)", cacheKey, texDesc.width,
				texDesc.height, texDesc.mipLevels);
			return *texRes;
		}

		DF_LOG_WARN("Renderer", "Failed to create GPU ORM texture for '{}': {}", cacheKey, texRes.error());
		return nullptr;
	}

	static math::Vector3 computeTextureAverageLinearAlbedo(const DirectX::ScratchImage& image, bool sRGB)
	{
		const auto& meta = image.GetMetadata();
		if (meta.mipLevels == 0)
		{
			return math::Vector3(1.0f, 1.0f, 1.0f);
		}

		const DirectX::Image* mipImg = image.GetImage(meta.mipLevels - 1, 0, 0);
		if (!mipImg)
		{
			return math::Vector3(1.0f, 1.0f, 1.0f);
		}

		DirectX::ScratchImage decompressed;
		if (DirectX::IsCompressed(mipImg->format))
		{
			// Decompress to the matching colour space: decoding a BC*_SRGB block into plain UNORM would
			// linearize the bytes, and the explicit sRGB decode below would then darken them a second time.
			const DXGI_FORMAT target =
				DirectX::IsSRGB(mipImg->format) ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
			if (FAILED(DirectX::Decompress(*mipImg, target, decompressed)))
			{
				return math::Vector3(1.0f, 1.0f, 1.0f);
			}
			mipImg = decompressed.GetImage(0, 0, 0);
		}

		// Reinterpret sRGB-tagged data as raw bytes (no colour conversion); toLinear() decodes it once.
		DirectX::ScratchImage rgbaImg;
		DirectX::Image rawView{};
		if (mipImg)
		{
			rawView = *mipImg;
			rawView.format = DirectX::MakeLinear(rawView.format);
			mipImg = &rawView;
		}
		if (mipImg && mipImg->format != DXGI_FORMAT_R8G8B8A8_UNORM)
		{
			if (SUCCEEDED(DirectX::Convert(*mipImg, DXGI_FORMAT_R8G8B8A8_UNORM, DirectX::TEX_FILTER_DEFAULT,
					DirectX::TEX_THRESHOLD_DEFAULT, rgbaImg)))
			{
				mipImg = rgbaImg.GetImage(0, 0, 0);
			}
		}

		if (!mipImg || mipImg->format != DXGI_FORMAT_R8G8B8A8_UNORM || !mipImg->pixels)
		{
			return math::Vector3(1.0f, 1.0f, 1.0f);
		}

		auto toLinear = [sRGB](uint8_t byteVal) -> float
		{
			const float c = static_cast<float>(byteVal) / 255.0f;
			if (!sRGB) return c;
			return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
		};

		math::Vector3 opaqueSum(0.0f, 0.0f, 0.0f);
		math::Vector3 allSum(0.0f, 0.0f, 0.0f);
		uint32_t opaqueCount = 0u;
		uint32_t totalCount = 0u;

		for (size_t y = 0; y < mipImg->height; ++y)
		{
			const uint8_t* row = mipImg->pixels + y * mipImg->rowPitch;
			for (size_t x = 0; x < mipImg->width; ++x)
			{
				const math::Vector3 lin(toLinear(row[x * 4u + 0u]), toLinear(row[x * 4u + 1u]),
					toLinear(row[x * 4u + 2u]));
				allSum += lin;
				totalCount++;
				if (row[x * 4u + 3u] >= 32u)
				{
					opaqueSum += lin;
					opaqueCount++;
				}
			}
		}

		if (opaqueCount > 0u) return opaqueSum / static_cast<float>(opaqueCount);
		if (totalCount > 0u) return allSum / static_cast<float>(totalCount);
		return math::Vector3(1.0f, 1.0f, 1.0f);
	}

	void SceneRenderer::cacheTextureAverageAlbedo(const std::string& texturePath, const void* scratchImage, bool sRGB)
	{
		if (sRGB && scratchImage &&
			m_resources.textureAverageColors.find(texturePath) == m_resources.textureAverageColors.end())
		{
			m_resources.textureAverageColors[texturePath] =
				computeTextureAverageLinearAlbedo(*static_cast<const DirectX::ScratchImage*>(scratchImage), true);
		}
	}

	math::Vector3 SceneRenderer::getTextureAverageAlbedo(const std::string& texturePath) const
	{
		if (texturePath.empty())
		{
			return math::Vector3(1.0f, 1.0f, 1.0f);
		}
		const auto it = m_resources.textureAverageColors.find(texturePath);
		return (it != m_resources.textureAverageColors.end()) ? it->second : math::Vector3(1.0f, 1.0f, 1.0f);
	}
}
