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
		bool usingDdsFastPath = false;
		std::string ext;

		ext.clear();
		auto dotPos = chosenPath.find_last_of('.');
		if (dotPos != std::string::npos)
		{
			ext = chosenPath.substr(dotPos);
			std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
		}

		if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tga" || ext == ".bmp")
		{
			std::filesystem::path p(texturePath);
			p.replace_extension(".dds");
			std::string ddsPath = p.generic_string();

			if (df::AssetPathResolver::resolve("Build/Cooked/" + ddsPath).has_value())
			{
				chosenPath = "Build/Cooked/" + ddsPath;
				usingDdsFastPath = true;
			}
			else if (df::AssetPathResolver::resolve("Cooked/" + ddsPath).has_value())
			{
				chosenPath = "Cooked/" + ddsPath;
				usingDdsFastPath = true;
			}
			else if (df::AssetPathResolver::resolve(ddsPath).has_value())
			{
				chosenPath = ddsPath;
				usingDdsFastPath = true;
			}
		}

		auto binRes = df::AssetPathResolver::readBinary(chosenPath);
		if (!binRes.isOk() || binRes.value().empty())
		{
			DF_LOG_WARN("Renderer", "Could not load texture file: {}", chosenPath);
			return nullptr;
		}

		const auto& fileBytes = binRes.value();

		DirectX::TexMetadata metadata{};
		DirectX::ScratchImage scratchImage;
		HRESULT hr = E_FAIL;

		// Check file extension
		ext.clear();
		dotPos = chosenPath.find_last_of('.');
		if (dotPos != std::string::npos)
		{
			ext = chosenPath.substr(dotPos);
			std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
		}

		if (ext == ".dds")
		{
			hr = DirectX::LoadFromDDSMemory(fileBytes.data(), fileBytes.size(), DirectX::DDS_FLAGS_NONE, &metadata,
				scratchImage);
		}
		else if (ext == ".hdr")
		{
			hr = DirectX::LoadFromHDRMemory(fileBytes.data(), fileBytes.size(), &metadata, scratchImage);
		}
		else if (ext == ".tga")
		{
			hr = DirectX::LoadFromTGAMemory(fileBytes.data(), fileBytes.size(), &metadata, scratchImage);
		}
		else
		{
			ensureWICCOMInitialized();
			DirectX::WIC_FLAGS wicFlags = sRGB ? DirectX::WIC_FLAGS_NONE : DirectX::WIC_FLAGS_IGNORE_SRGB;
			hr = DirectX::LoadFromWICMemory(fileBytes.data(), fileBytes.size(), wicFlags, &metadata, scratchImage);
		}

		if (FAILED(hr))
		{
			DF_LOG_WARN("Renderer", "DirectXTex failed to parse texture {}: HRESULT 0x{:08X}", texturePath,
				static_cast<uint32_t>(hr));
			return nullptr;
		}

		bool isHdrFloat = (ext == ".hdr") || (metadata.format == DXGI_FORMAT_R32G32B32A32_FLOAT) ||
						  (metadata.format == DXGI_FORMAT_R16G16B16A16_FLOAT) ||
						  (metadata.format == DXGI_FORMAT_R32G32B32_FLOAT);

		bool isCompressed = DirectX::IsCompressed(metadata.format);
		rhi::PixelFormat rhiCompressedFormat = rhi::PixelFormat::Unknown;
		if (isCompressed)
		{
			switch (metadata.format)
			{
				case DXGI_FORMAT_BC1_UNORM:
				case DXGI_FORMAT_BC1_UNORM_SRGB:
					rhiCompressedFormat = sRGB ? rhi::PixelFormat::BC1_UNORM_SRGB : rhi::PixelFormat::BC1_UNORM;
					break;
				case DXGI_FORMAT_BC3_UNORM:
				case DXGI_FORMAT_BC3_UNORM_SRGB:
					rhiCompressedFormat = sRGB ? rhi::PixelFormat::BC3_UNORM_SRGB : rhi::PixelFormat::BC3_UNORM;
					break;
				case DXGI_FORMAT_BC4_UNORM:
					rhiCompressedFormat = rhi::PixelFormat::BC4_UNORM;
					break;
				case DXGI_FORMAT_BC5_UNORM:
					rhiCompressedFormat = rhi::PixelFormat::BC5_UNORM;
					break;
				case DXGI_FORMAT_BC7_UNORM:
				case DXGI_FORMAT_BC7_UNORM_SRGB:
					rhiCompressedFormat = sRGB ? rhi::PixelFormat::BC7_UNORM_SRGB : rhi::PixelFormat::BC7_UNORM;
					break;
				default:
					break;
			}
		}

		if (rhiCompressedFormat != rhi::PixelFormat::Unknown)
		{
			std::vector<rhi::SubresourceData> subresources(metadata.mipLevels);
			for (size_t i = 0; i < metadata.mipLevels; ++i)
			{
				const DirectX::Image* img = scratchImage.GetImage(i, 0, 0);
				if (img)
				{
					subresources[i].data = img->pixels;
					subresources[i].rowPitch = static_cast<uint32_t>(img->rowPitch);
					subresources[i].slicePitch = static_cast<uint32_t>(img->slicePitch);
				}
			}

			rhi::GpuTextureDesc texDesc{};
			texDesc.width = static_cast<uint32_t>(metadata.width);
			texDesc.height = static_cast<uint32_t>(metadata.height);
			texDesc.mipLevels = static_cast<uint32_t>(metadata.mipLevels);
			texDesc.arraySize = 1;
			texDesc.format = rhiCompressedFormat;
			texDesc.usage = rhi::BufferUsage::Default;
			texDesc.bindFlags = rhi::BufferBindFlags::ShaderResource;

			auto texRes = m_device.createTextureSubresources(texDesc, subresources);
			if (texRes.isOk())
			{
				cacheTextureAverageAlbedo(texturePath, &scratchImage, sRGB);
				m_resources.textures[cacheKey] = *texRes;
				DF_LOG_INFO("Renderer", "Loaded BC texture '{}' ({}x{}, {} mips, format {})", texturePath,
					texDesc.width, texDesc.height, texDesc.mipLevels, static_cast<uint32_t>(rhiCompressedFormat));
				return *texRes;
			}
			DF_LOG_WARN("Renderer", "Failed to create GPU compressed texture for '{}': {}", texturePath,
				texRes.error());
			return nullptr;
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

		// Ensure 32-bit RGBA in target format without applying a second Linear->sRGB gamma curve
		const DirectX::Image* baseImage = scratchImage.GetImage(0, 0, 0);
		DirectX::ScratchImage convertedImage;
		if (metadata.format == DXGI_FORMAT_R8_UNORM || metadata.format == DXGI_FORMAT_A8_UNORM ||
			metadata.format == DXGI_FORMAT_R8_UINT)
		{
			hr = convertedImage.Initialize2D(targetFormat, metadata.width, metadata.height, 1, 1);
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
			hr = DirectX::Convert(*scratchImage.GetImage(0, 0, 0), conversionFormat, DirectX::TEX_FILTER_DEFAULT,
				DirectX::TEX_THRESHOLD_DEFAULT, convertedImage);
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

		const DirectX::ScratchImage& finalScratch =
			(mipChain.GetImageCount() > 0) ? mipChain
										   : (convertedImage.GetImageCount() > 0 ? convertedImage : scratchImage);

		std::vector<rhi::SubresourceData> subresources(metadata.mipLevels);
		for (size_t i = 0; i < metadata.mipLevels; ++i)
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
