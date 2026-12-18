#include "SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/EngineContext.h"
#include "Engine/Core/VFS/AssetPathResolver.h"
#include <DirectXTex.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <thread>
#ifdef _WIN32
#include <objbase.h>
#include <d3d11.h>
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
		std::string lowerExtension(const std::string& path)
		{
			std::string ext;
			auto dotPos = path.find_last_of('.');
			if (dotPos != std::string::npos)
			{
				ext = path.substr(dotPos);
				std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
			}
			return ext;
		}

		// For PNG/JPG/TGA/BMP sources, prefers a cooked .dds next to the cook output roots or the source itself.
		// Returns true and updates chosenPath when one exists.
		bool resolveCookedDds(const std::string& texturePath, std::string& chosenPath)
		{
			const std::string ext = lowerExtension(chosenPath);
			if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tga" || ext == ".bmp")
			{
				std::filesystem::path p(texturePath);
				p.replace_extension(".dds");
				std::string ddsPath = p.generic_string();

				if (df::AssetPathResolver::resolve("Build/Cooked/" + ddsPath).has_value())
				{
					chosenPath = "Build/Cooked/" + ddsPath;
					return true;
				}
				else if (df::AssetPathResolver::resolve("Cooked/" + ddsPath).has_value())
				{
					chosenPath = "Cooked/" + ddsPath;
					return true;
				}
				else if (df::AssetPathResolver::resolve(ddsPath).has_value())
				{
					chosenPath = ddsPath;
					return true;
				}
			}
			return false;
		}

		HRESULT decodeTextureBytes(const std::vector<uint8_t>& fileBytes, const std::string& ext, bool sRGB,
			DirectX::TexMetadata& metadata, DirectX::ScratchImage& scratchImage)
		{
			if (ext == ".dds")
			{
				return DirectX::LoadFromDDSMemory(fileBytes.data(), fileBytes.size(), DirectX::DDS_FLAGS_NONE,
					&metadata, scratchImage);
			}
			else if (ext == ".hdr")
			{
				return DirectX::LoadFromHDRMemory(fileBytes.data(), fileBytes.size(), &metadata, scratchImage);
			}
			else if (ext == ".tga")
			{
				return DirectX::LoadFromTGAMemory(fileBytes.data(), fileBytes.size(), &metadata, scratchImage);
			}
			ensureWICCOMInitialized();
			DirectX::WIC_FLAGS wicFlags = sRGB ? DirectX::WIC_FLAGS_NONE : DirectX::WIC_FLAGS_IGNORE_SRGB;
			return DirectX::LoadFromWICMemory(fileBytes.data(), fileBytes.size(), wicFlags, &metadata, scratchImage);
		}

		// BC formats the renderer uploads as-is; Unknown for anything else.
		rhi::PixelFormat compressedRhiFormat(DXGI_FORMAT format, bool sRGB)
		{
			if (!DirectX::IsCompressed(format))
			{
				return rhi::PixelFormat::Unknown;
			}
			switch (format)
			{
				case DXGI_FORMAT_BC1_UNORM:
				case DXGI_FORMAT_BC1_UNORM_SRGB:
					return sRGB ? rhi::PixelFormat::BC1_UNORM_SRGB : rhi::PixelFormat::BC1_UNORM;
				case DXGI_FORMAT_BC3_UNORM:
				case DXGI_FORMAT_BC3_UNORM_SRGB:
					return sRGB ? rhi::PixelFormat::BC3_UNORM_SRGB : rhi::PixelFormat::BC3_UNORM;
				case DXGI_FORMAT_BC4_UNORM:
					return rhi::PixelFormat::BC4_UNORM;
				case DXGI_FORMAT_BC5_UNORM:
					return rhi::PixelFormat::BC5_UNORM;
				case DXGI_FORMAT_BC7_UNORM:
				case DXGI_FORMAT_BC7_UNORM_SRGB:
					return sRGB ? rhi::PixelFormat::BC7_UNORM_SRGB : rhi::PixelFormat::BC7_UNORM;
				default:
					return rhi::PixelFormat::Unknown;
			}
		}

		std::vector<rhi::SubresourceData> mipSubresources(const DirectX::ScratchImage& image, size_t mipLevels)
		{
			std::vector<rhi::SubresourceData> subresources(mipLevels);
			for (size_t i = 0; i < mipLevels; ++i)
			{
				const DirectX::Image* img = image.GetImage(i, 0, 0);
				if (img)
				{
					subresources[i].data = img->pixels;
					subresources[i].rowPitch = static_cast<uint32_t>(img->rowPitch);
					subresources[i].slicePitch = static_cast<uint32_t>(img->slicePitch);
				}
			}
			return subresources;
		}

		// Brings the base image to targetFormat (RGBA8 or RGBA16F) without applying a second linear-to-sRGB curve.
		// Single-channel images are replicated to grey. Returns the image to build mips from, or null.
		const DirectX::Image* convertForUpload(DirectX::ScratchImage& scratchImage, DirectX::TexMetadata& metadata,
			DXGI_FORMAT targetFormat, DXGI_FORMAT conversionFormat, DirectX::ScratchImage& convertedImage)
		{
			const DirectX::Image* baseImage = scratchImage.GetImage(0, 0, 0);
			if (metadata.format == DXGI_FORMAT_R8_UNORM || metadata.format == DXGI_FORMAT_A8_UNORM ||
				metadata.format == DXGI_FORMAT_R8_UINT)
			{
				HRESULT hr = convertedImage.Initialize2D(targetFormat, metadata.width, metadata.height, 1, 1);
				if (SUCCEEDED(hr))
				{
					const DirectX::Image* srcImg = scratchImage.GetImage(0, 0, 0);
					const DirectX::Image* dstImg = convertedImage.GetImage(0, 0, 0);
					for (size_t y = 0; y < metadata.height; ++y)
					{
						const uint8_t* srcRow = srcImg->pixels + y * srcImg->rowPitch;
						uint8_t* dstRow = dstImg->pixels + y * dstImg->rowPitch;
						for (size_t x = 0; x < metadata.width; ++x)
						{
							uint8_t val = srcRow[x];
							dstRow[x * 4 + 0] = val;
							dstRow[x * 4 + 1] = val;
							dstRow[x * 4 + 2] = val;
							dstRow[x * 4 + 3] = 255;
						}
					}
					baseImage = convertedImage.GetImage(0, 0, 0);
					metadata.format = targetFormat;
				}
			}
			else if (metadata.format != conversionFormat)
			{
				HRESULT hr = DirectX::Convert(*scratchImage.GetImage(0, 0, 0), conversionFormat,
					DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, convertedImage);
				if (SUCCEEDED(hr))
				{
					if (conversionFormat != targetFormat)
					{
						convertedImage.OverrideFormat(targetFormat);
					}
					baseImage = convertedImage.GetImage(0, 0, 0);
					metadata.format = targetFormat;
				}
			}
			else if (metadata.format != targetFormat)
			{
				scratchImage.OverrideFormat(targetFormat);
				baseImage = scratchImage.GetImage(0, 0, 0);
				metadata.format = targetFormat;
			}
			return baseImage;
		}

		// Saves the generated mip chain as .dds under Build/<Template>/Cache/Textures (or Build/Engine/Cache/Textures)
		// so the next load can skip decoding and mip generation.
		void writeTextureDiskCache(const std::string& texturePath, const DirectX::ScratchImage& mipChain)
		{
			std::filesystem::path relTex(texturePath);
			std::string relStr = relTex.generic_string();
			std::filesystem::path outDdsPath;
			if (relStr.starts_with("Templates/"))
			{
				std::string after = relStr.substr(10);
				auto slashPos = after.find('/');
				if (slashPos != std::string::npos)
				{
					outDdsPath = std::filesystem::path("Build") / after.substr(0, slashPos) / "Cache" / "Textures" /
								 after.substr(slashPos + 1);
				}
			}
			if (outDdsPath.empty())
			{
				outDdsPath = std::filesystem::path("Build/Engine/Cache/Textures") / relTex;
			}
			outDdsPath.replace_extension(".dds");
			std::error_code ec;
			std::filesystem::create_directories(outDdsPath.parent_path(), ec);
			DirectX::SaveToDDSFile(mipChain.GetImages(), mipChain.GetImageCount(), mipChain.GetMetadata(),
				DirectX::DDS_FLAGS_NONE, outDdsPath.c_str());
		}
	}

	std::shared_ptr<rhi::IGpuTexture> SceneRenderer::getOrCreateTexture(const std::string& texturePath, bool sRGB)
	{
		if (texturePath.empty())
		{
			return nullptr;
		}

		std::string cacheKey = texturePath + (sRGB ? "#srgb" : "#linear");
		auto it = m_resources.textures.find(cacheKey);
		if (it != m_resources.textures.end())
		{
			return it->second;
		}

		DF_PROFILE_SCOPE("SceneRenderer::LoadTexture");

		std::string chosenPath = texturePath;
		const bool usingDdsFastPath = resolveCookedDds(texturePath, chosenPath);

		auto binRes = df::AssetPathResolver::readBinary(chosenPath);
		if (!binRes.isOk() || binRes.value().empty())
		{
			DF_LOG_WARN("Renderer", "Could not load texture file: {}", chosenPath);
			return nullptr;
		}

		DirectX::TexMetadata metadata{};
		DirectX::ScratchImage scratchImage;
		const std::string ext = lowerExtension(chosenPath);
		HRESULT hr = decodeTextureBytes(binRes.value(), ext, sRGB, metadata, scratchImage);
		if (FAILED(hr))
		{
			DF_LOG_WARN("Renderer", "DirectXTex failed to parse texture {}: HRESULT 0x{:08X}", texturePath,
				static_cast<uint32_t>(hr));
			return nullptr;
		}

		bool isHdrFloat = (ext == ".hdr") || (metadata.format == DXGI_FORMAT_R32G32B32A32_FLOAT) ||
						  (metadata.format == DXGI_FORMAT_R16G16B16A16_FLOAT) ||
						  (metadata.format == DXGI_FORMAT_R32G32B32_FLOAT);

		const rhi::PixelFormat rhiCompressedFormat = compressedRhiFormat(metadata.format, sRGB);
		if (rhiCompressedFormat != rhi::PixelFormat::Unknown)
		{
			return uploadCompressedTexture(texturePath, cacheKey, scratchImage, metadata, rhiCompressedFormat, sRGB);
		}

		if (!sRGB && DirectX::IsSRGB(metadata.format) && !isHdrFloat)
		{
			metadata.format = DirectX::MakeLinear(metadata.format);
			scratchImage.OverrideFormat(metadata.format);
		}

		DXGI_FORMAT targetFormat = isHdrFloat ? DXGI_FORMAT_R16G16B16A16_FLOAT
											  : (sRGB ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM);
		DXGI_FORMAT conversionFormat =
			(sRGB && !isHdrFloat && !DirectX::IsSRGB(metadata.format)) ? DXGI_FORMAT_R8G8B8A8_UNORM : targetFormat;

		DirectX::ScratchImage convertedImage;
		const DirectX::Image* baseImage =
			convertForUpload(scratchImage, metadata, targetFormat, conversionFormat, convertedImage);
		if (!baseImage)
		{
			return nullptr;
		}

		// Generate full mipmap chain for textures
		DirectX::ScratchImage mipChain;
		if (metadata.mipLevels <= 1 && metadata.width > 1 && metadata.height > 1)
		{
			hr = DirectX::GenerateMipMaps(*baseImage, DirectX::TEX_FILTER_DEFAULT, 0, mipChain);
			if (SUCCEEDED(hr))
			{
				metadata = mipChain.GetMetadata();
			}
		}

		if (!usingDdsFastPath && mipChain.GetImageCount() > 0 && metadata.width >= 512 && metadata.height >= 512)
		{
			writeTextureDiskCache(texturePath, mipChain);
		}

		const DirectX::ScratchImage& finalScratch =
			(mipChain.GetImageCount() > 0) ? mipChain
										   : (convertedImage.GetImageCount() > 0 ? convertedImage : scratchImage);

		std::vector<rhi::SubresourceData> subresources = mipSubresources(finalScratch, metadata.mipLevels);

		rhi::GpuTextureDesc texDesc{};
		texDesc.width = static_cast<uint32_t>(metadata.width);
		texDesc.height = static_cast<uint32_t>(metadata.height);
		texDesc.mipLevels = static_cast<uint32_t>(metadata.mipLevels);
		texDesc.arraySize = 1;
		texDesc.format = isHdrFloat ? rhi::PixelFormat::R16G16B16A16_FLOAT
									: (sRGB ? rhi::PixelFormat::R8G8B8A8_UNORM_SRGB : rhi::PixelFormat::R8G8B8A8_UNORM);
		texDesc.usage = rhi::BufferUsage::Default;
		texDesc.bindFlags = rhi::BufferBindFlags::ShaderResource;

		auto texRes = m_device.createTextureSubresources(texDesc, subresources);
		if (texRes.isOk())
		{
			cacheTextureAverageAlbedo(texturePath, &finalScratch, sRGB);
			m_resources.textures[cacheKey] = *texRes;
			DF_LOG_INFO("Renderer", "Loaded texture '{}' ({}x{}, {} mips, {})", texturePath, texDesc.width,
				texDesc.height, texDesc.mipLevels, sRGB ? "sRGB" : "Linear");
			return *texRes;
		}

		DF_LOG_WARN("Renderer", "Failed to create GPU texture for '{}': {}", texturePath, texRes.error());
		return nullptr;
	}

	std::shared_ptr<rhi::IGpuTexture> SceneRenderer::uploadCompressedTexture(const std::string& texturePath,
		const std::string& cacheKey, const DirectX::ScratchImage& scratchImage, const DirectX::TexMetadata& metadata,
		rhi::PixelFormat format, bool sRGB)
	{
		std::vector<rhi::SubresourceData> subresources = mipSubresources(scratchImage, metadata.mipLevels);

		rhi::GpuTextureDesc texDesc{};
		texDesc.width = static_cast<uint32_t>(metadata.width);
		texDesc.height = static_cast<uint32_t>(metadata.height);
		texDesc.mipLevels = static_cast<uint32_t>(metadata.mipLevels);
		texDesc.arraySize = 1;
		texDesc.format = format;
		texDesc.usage = rhi::BufferUsage::Default;
		texDesc.bindFlags = rhi::BufferBindFlags::ShaderResource;

		auto texRes = m_device.createTextureSubresources(texDesc, subresources);
		if (texRes.isOk())
		{
			cacheTextureAverageAlbedo(texturePath, &scratchImage, sRGB);
			m_resources.textures[cacheKey] = *texRes;
			DF_LOG_INFO("Renderer", "Loaded BC texture '{}' ({}x{}, {} mips, format {})", texturePath, texDesc.width,
				texDesc.height, texDesc.mipLevels, static_cast<uint32_t>(format));
			return *texRes;
		}
		DF_LOG_WARN("Renderer", "Failed to create GPU compressed texture for '{}': {}", texturePath, texRes.error());
		return nullptr;
	}

	bool SceneRenderer::saveScreenshot(const std::string& filePath, rhi::ISwapChain* swapChain) const
	{
#ifdef _WIN32
		ensureWICCOMInitialized();
		auto* nativeDev = static_cast<ID3D11Device*>(m_device.getNativeDevice());
		auto* nativeCtx = static_cast<ID3D11DeviceContext*>(m_device.getNativeContext());
		if (!nativeDev || !nativeCtx)
		{
			return false;
		}

		std::shared_ptr<rhi::IGpuTexture> srcTex = m_targets.lastFinalTarget.lock();
		if (!srcTex && swapChain)
		{
			srcTex = swapChain->getBackBufferTexture();
		}
		if (!srcTex)
		{
			srcTex = m_targets.finalLdrTexture;
		}
		if (!srcTex || !srcTex->getNativeHandle())
		{
			return false;
		}

		auto* nativeRes = static_cast<ID3D11Resource*>(srcTex->getNativeHandle());
		DirectX::ScratchImage captured;
		HRESULT hr = DirectX::CaptureTexture(nativeDev, nativeCtx, nativeRes, captured);
		if (FAILED(hr) || captured.GetImageCount() == 0)
		{
			DF_LOG_WARN("Renderer", "CaptureTexture failed: 0x{:08X}", static_cast<uint32_t>(hr));
			return false;
		}

		// Force opaque alpha = 255 in saved PNG (in case Tonemap packed luma into alpha when FXAA is off)
		const DirectX::Image* img = captured.GetImage(0, 0, 0);
		if (img && (img->format == DXGI_FORMAT_R8G8B8A8_UNORM || img->format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ||
					   img->format == DXGI_FORMAT_B8G8R8A8_UNORM))
		{
			for (size_t y = 0; y < img->height; ++y)
			{
				uint8_t* row = img->pixels + y * img->rowPitch;
				for (size_t x = 0; x < img->width; ++x)
				{
					row[x * 4 + 3] = 255;
				}
			}
		}

		std::filesystem::path outPath(filePath);
		if (outPath.has_parent_path())
		{
			std::error_code ec;
			std::filesystem::create_directories(outPath.parent_path(), ec);
		}

		std::string ext = outPath.extension().string();
		std::transform(ext.begin(), ext.end(), ext.begin(),
			[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		const DirectX::WICCodecs codec =
			(ext == ".jpg" || ext == ".jpeg") ? DirectX::WIC_CODEC_JPEG : DirectX::WIC_CODEC_PNG;

		hr = DirectX::SaveToWICFile(*img, DirectX::WIC_FLAGS_NONE, DirectX::GetWICCodec(codec),
			outPath.wstring().c_str());
		if (SUCCEEDED(hr))
		{
			DF_LOG_INFO("Renderer", "Saved screenshot to '{}'", filePath);
			return true;
		}
		DF_LOG_WARN("Renderer", "SaveToWICFile failed for '{}': 0x{:08X}", filePath, static_cast<uint32_t>(hr));
#else
		(void)filePath;
		(void)swapChain;
#endif
		return false;
	}
}
