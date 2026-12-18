#include "SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/VFS/AssetPathResolver.h"
#include <DirectXTex.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <optional>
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
	namespace
	{
		std::string lowerAscii(std::string text)
		{
			std::transform(text.begin(), text.end(), text.begin(), ::tolower);
			return text;
		}

		// "<base>_roughness.<ext>" / "<base>_metallic.<ext>" -> "<base>_orm.dds"; nullopt when neither suffix is
		// present.
		std::optional<std::string> ormNameFromSuffix(const std::string& name)
		{
			const std::string lower = lowerAscii(name);
			size_t pos = lower.rfind("_roughness.");
			if (pos == std::string::npos) pos = lower.rfind("_metallic.");
			if (pos == std::string::npos) return std::nullopt;
			return name.substr(0, pos) + "_orm.dds";
		}

		std::filesystem::path withOrmFileName(std::filesystem::path path)
		{
			if (auto name = ormNameFromSuffix(path.filename().generic_string()))
			{
				path.replace_filename(*name);
			}
			else
			{
				path.replace_filename(path.stem().generic_string() + "_orm.dds");
			}
			return path;
		}

		// A pre-cooked "<base>_orm.dds" next to the sources or in the cooked output, if one exists.
		std::string findCookedOrm(const std::string& baseSrcPath)
		{
			std::string ormDdsPath;
			if (auto name = ormNameFromSuffix(baseSrcPath))
			{
				ormDdsPath = *name;
			}
			else
			{
				std::filesystem::path p(baseSrcPath);
				p.replace_filename(p.stem().generic_string() + "_orm.dds");
				ormDdsPath = p.generic_string();
			}

			for (const std::string& candidate : {"Build/Cooked/" + ormDdsPath, "Cooked/" + ormDdsPath, ormDdsPath})
			{
				if (df::AssetPathResolver::resolve(candidate).has_value()) return candidate;
			}
			return {};
		}

		bool loadSourceImage(const std::string& path, DirectX::TexMetadata& meta, DirectX::ScratchImage& scratch)
		{
			if (path.empty()) return false;
			auto binRes = df::AssetPathResolver::readBinary(path);
			if (!binRes.isOk() || binRes.value().empty()) return false;
			const auto& bytes = binRes.value();

			std::string ext;
			auto dot = path.find_last_of('.');
			if (dot != std::string::npos) ext = lowerAscii(path.substr(dot));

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
		}

		// First channel of img at (x, y) of a w x h grid, nearest-sampled; defVal when there is no image.
		uint8_t sampleFirstChannel(const DirectX::Image* img, DXGI_FORMAT fmt, size_t x, size_t y, size_t w, size_t h,
			uint8_t defVal)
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
			if (bpp >= 1) return row[sx * bpp];
			return defVal;
		}

		struct OrmSource
		{
			bool loaded = false;
			DirectX::TexMetadata meta{};
			DirectX::ScratchImage scratch;
			const DirectX::Image* image() const { return loaded ? scratch.GetImage(0, 0, 0) : nullptr; }
		};

		// Packs R = occlusion (255), G = roughness (default 128), B = metallic (default 0), A = 255. Same-size
		// sources are read row by row; others are resampled.
		void packOrmPixels(const DirectX::Image& dst, size_t width, size_t height, const OrmSource& rough,
			const OrmSource& metal)
		{
			const DirectX::Image* roughImg = rough.image();
			const DirectX::Image* metalImg = metal.image();

			const bool isConstantMetal = !metal.loaded || (metal.meta.width <= 1 && metal.meta.height <= 1);
			const uint8_t constMetalVal =
				isConstantMetal ? (metal.loaded ? sampleFirstChannel(metalImg, metal.meta.format, 0, 0, 1, 1, 0) : 0)
								: 0;

			const bool directRough = rough.loaded && (rough.meta.width == width && rough.meta.height == height);
			const bool isRoughR8 = directRough && (rough.meta.format == DXGI_FORMAT_R8_UNORM ||
													  rough.meta.format == DXGI_FORMAT_A8_UNORM ||
													  rough.meta.format == DXGI_FORMAT_R8_UINT);
			const size_t roughBpp = directRough ? (DirectX::BitsPerPixel(rough.meta.format) / 8) : 1;
			const bool directMetal =
				!isConstantMetal && metal.loaded && metal.meta.width == width && metal.meta.height == height;

			for (size_t y = 0; y < height; ++y)
			{
				uint8_t* dstRow = dst.pixels + y * dst.rowPitch;
				const uint8_t* roughRow = directRough ? (roughImg->pixels + y * roughImg->rowPitch) : nullptr;
				const uint8_t* metalRow = directMetal ? (metalImg->pixels + y * metalImg->rowPitch) : nullptr;
				const size_t metalBpp = metalRow ? (DirectX::BitsPerPixel(metal.meta.format) / 8) : 1;

				for (size_t x = 0; x < width; ++x)
				{
					uint8_t rVal;
					if (isRoughR8) rVal = roughRow[x];
					else if (roughRow) rVal = roughRow[x * roughBpp];
					else rVal = sampleFirstChannel(roughImg, rough.meta.format, x, y, width, height, 128);

					uint8_t mVal;
					if (isConstantMetal) mVal = constMetalVal;
					else if (metalRow) mVal = metalRow[x * metalBpp];
					else mVal = sampleFirstChannel(metalImg, metal.meta.format, x, y, width, height, 0);

					dstRow[x * 4 + 0] = 255;
					dstRow[x * 4 + 1] = rVal;
					dstRow[x * 4 + 2] = mVal;
					dstRow[x * 4 + 3] = 255;
				}
			}
		}

		// Templates/<Game>/X -> Build/<Game>/Cache/Textures/X, anything else -> Build/Engine/Cache/Textures/X, with
		// the file renamed to "<base>_orm.dds".
		std::filesystem::path ormDiskCachePath(const std::string& baseSrcPath)
		{
			std::filesystem::path relBase(baseSrcPath);
			std::string relStr = relBase.generic_string();
			std::filesystem::path cachePath;
			if (relStr.starts_with("Templates/"))
			{
				std::string after = relStr.substr(10);
				auto slashPos = after.find('/');
				if (slashPos != std::string::npos)
				{
					cachePath = std::filesystem::path("Build") / after.substr(0, slashPos) / "Cache" / "Textures" /
								after.substr(slashPos + 1);
				}
			}
			if (cachePath.empty())
			{
				cachePath = std::filesystem::path("Build/Engine/Cache/Textures") / relBase;
			}
			return withOrmFileName(cachePath);
		}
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
			const std::string foundOrmDdsPath = findCookedOrm(baseSrcPath);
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

		OrmSource rough;
		rough.loaded = loadSourceImage(roughnessPath, rough.meta, rough.scratch);
		OrmSource metal;
		metal.loaded = loadSourceImage(metallicPath, metal.meta, metal.scratch);

		size_t width = 1;
		size_t height = 1;
		for (const OrmSource* src : {&rough, &metal})
		{
			if (!src->loaded) continue;
			width = std::max(width, src->meta.width);
			height = std::max(height, src->meta.height);
		}

		DirectX::ScratchImage ormImage;
		HRESULT hr = ormImage.Initialize2D(DXGI_FORMAT_R8G8B8A8_UNORM, width, height, 1, 1);
		if (FAILED(hr))
		{
			DF_LOG_ERROR("Renderer", "Failed to initialize ORM texture scratch image ({}x{})", width, height);
			return nullptr;
		}

		const DirectX::Image* dstImage = ormImage.GetImage(0, 0, 0);
		packOrmPixels(*dstImage, width, height, rough, metal);

		DirectX::ScratchImage mipChain;
		if (width > 1 && height > 1)
		{
			DirectX::GenerateMipMaps(*dstImage, DirectX::TEX_FILTER_DEFAULT, 0, mipChain);
		}

		const DirectX::ScratchImage& finalScratch = (mipChain.GetImageCount() > 0) ? mipChain : ormImage;
		if (!baseSrcPath.empty() && finalScratch.GetImageCount() > 0)
		{
			const std::filesystem::path physicalOrmDdsPath = ormDiskCachePath(baseSrcPath);
			std::error_code ec;
			std::filesystem::create_directories(physicalOrmDdsPath.parent_path(), ec);
			DirectX::SaveToDDSFile(finalScratch.GetImages(), finalScratch.GetImageCount(), finalScratch.GetMetadata(),
				DirectX::DDS_FLAGS_NONE, physicalOrmDdsPath.c_str());
		}

		return uploadOrmTexture(cacheKey, finalScratch);
	}

	std::shared_ptr<rhi::IGpuTexture> SceneRenderer::uploadOrmTexture(const std::string& cacheKey,
		const DirectX::ScratchImage& finalScratch)
	{
		const auto& finalMeta = finalScratch.GetMetadata();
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
