#include "PBRTextureImporter.h"
#include "Engine/Core/Log/Log.h"
#include <DirectXTex.h>
#include <algorithm>
#include <fstream>

namespace df::renderer
{
	static std::string toLower(std::string str)
	{
		std::transform(str.begin(), str.end(), str.begin(),
			[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return str;
	}

	static bool containsAny(const std::string& str, const std::vector<std::string>& patterns)
	{
		for (const auto& p : patterns)
		{
			if (str.find(p) != std::string::npos) return true;
		}
		return false;
	}

	PBRMapType PBRTextureImporter::deduceMapType(const std::filesystem::path& texturePath)
	{
		std::string stem = toLower(texturePath.stem().string());

		// 1. Packed ORM / ARM
		if (containsAny(stem, {"_orm", "-orm", "_arm", "-arm", "occlusionroughnessmetallic", "metallicroughness"}))
		{
			return PBRMapType::ORM;
		}

		// 2. Normal Map (check GL vs DX)
		if (containsAny(stem,
				{"_normal_gl", "-normal_gl", "_norm_gl", "-norm_gl", "_normalgl", "normal_opengl", "_n_gl"}))
		{
			return PBRMapType::NormalGL;
		}
		if (containsAny(stem, {"normal", "norm", "nrm", "_nor"}))
		{
			return PBRMapType::Normal;
		}

		// 3. Base Color / Albedo
		if (containsAny(stem, {"basecolor", "base_color", "albedo", "diffuse", "diff", "_color", "_col", "_bc", "_d"}))
		{
			return PBRMapType::BaseColor;
		}

		// 4. Roughness
		if (containsAny(stem, {"roughness", "rough", "_rgh", "_r"}))
		{
			return PBRMapType::Roughness;
		}

		// 5. Metallic
		if (containsAny(stem, {"metallic", "metalness", "metal", "_met", "_m"}))
		{
			return PBRMapType::Metallic;
		}

		// 6. Ambient Occlusion
		if (containsAny(stem, {"ambientocclusion", "ambient_occlusion", "_ao", "-ao", "occlusion", "_occ"}))
		{
			return PBRMapType::AmbientOcclusion;
		}

		// 7. Emissive
		if (containsAny(stem, {"emissive", "emission", "emit", "_e"}))
		{
			return PBRMapType::Emissive;
		}

		// 8. Height / Displacement
		if (containsAny(stem, {"height", "displacement", "disp"}))
		{
			return PBRMapType::Height;
		}

		return PBRMapType::Unknown;
	}

	PBRTextureSet PBRTextureImporter::scanDirectory(const std::filesystem::path& dirPath,
		const std::string& preferredName)
	{
		PBRTextureSet set{};
		set.materialName = preferredName.empty() ? dirPath.stem().string() : preferredName;

		if (!std::filesystem::exists(dirPath))
		{
			return set;
		}

		const std::vector<std::string> validExts = {".png", ".jpg", ".jpeg", ".tga", ".dds", ".bmp", ".tif", ".tiff"};

		for (const auto& entry : std::filesystem::directory_iterator(dirPath))
		{
			if (!entry.is_regular_file()) continue;

			std::string ext = toLower(entry.path().extension().string());
			if (std::find(validExts.begin(), validExts.end(), ext) == validExts.end()) continue;

			PBRMapType type = deduceMapType(entry.path());
			switch (type)
			{
				case PBRMapType::BaseColor:
					if (set.baseColorPath.empty()) set.baseColorPath = entry.path();
					break;
				case PBRMapType::Normal:
					if (set.normalPath.empty()) set.normalPath = entry.path();
					break;
				case PBRMapType::NormalGL:
					if (set.normalPath.empty())
					{
						set.normalPath = entry.path();
						set.isNormalGL = true;
					}
					break;
				case PBRMapType::ORM:
					if (set.ormPath.empty()) set.ormPath = entry.path();
					break;
				case PBRMapType::Roughness:
					if (set.roughnessPath.empty()) set.roughnessPath = entry.path();
					break;
				case PBRMapType::Metallic:
					if (set.metallicPath.empty()) set.metallicPath = entry.path();
					break;
				case PBRMapType::AmbientOcclusion:
					if (set.aoPath.empty()) set.aoPath = entry.path();
					break;
				case PBRMapType::Emissive:
					if (set.emissivePath.empty()) set.emissivePath = entry.path();
					break;
				default:
					break;
			}
		}

		return set;
	}

	bool PBRTextureImporter::packORM(const std::filesystem::path& aoPath, const std::filesystem::path& roughnessPath,
		const std::filesystem::path& metallicPath, const std::filesystem::path& outputPath)
	{
		// Each map is loaded on its own (a missing or unreadable one just uses its default), converted to RGBA8 and
		// resized to the size of the first map that loaded, so every source is read inside its own bounds.
		auto loadMap = [](const std::filesystem::path& path, DirectX::ScratchImage& out) -> bool
		{
			if (path.empty() || !std::filesystem::exists(path))
			{
				return false;
			}
			DirectX::ScratchImage loaded;
			if (FAILED(DirectX::LoadFromWICFile(path.c_str(), DirectX::WIC_FLAGS_NONE, nullptr, loaded)) ||
				!loaded.GetImage(0, 0, 0))
			{
				return false;
			}
			if (loaded.GetMetadata().format == DXGI_FORMAT_R8G8B8A8_UNORM)
			{
				out = std::move(loaded);
				return true;
			}
			return SUCCEEDED(DirectX::Convert(*loaded.GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM,
					   DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, out)) &&
				   out.GetImage(0, 0, 0);
		};

		DirectX::ScratchImage roughConv, aoConv, metalConv;
		const bool hasRough = loadMap(roughnessPath, roughConv);
		const bool hasAO = loadMap(aoPath, aoConv);
		const bool hasMetal = loadMap(metallicPath, metalConv);
		if (!hasAO && !hasRough && !hasMetal)
		{
			return false;
		}

		const DirectX::ScratchImage& sizeSource = hasRough ? roughConv : (hasAO ? aoConv : metalConv);
		const size_t width = sizeSource.GetMetadata().width;
		const size_t height = sizeSource.GetMetadata().height;

		auto matchSize = [width, height](DirectX::ScratchImage& img) -> bool
		{
			if (img.GetMetadata().width == width && img.GetMetadata().height == height)
			{
				return true;
			}
			DirectX::ScratchImage resized;
			if (FAILED(DirectX::Resize(*img.GetImage(0, 0, 0), width, height, DirectX::TEX_FILTER_DEFAULT, resized)))
			{
				return false;
			}
			img = std::move(resized);
			return true;
		};
		if ((hasRough && !matchSize(roughConv)) || (hasAO && !matchSize(aoConv)) ||
			(hasMetal && !matchSize(metalConv)))
		{
			return false;
		}

		DirectX::ScratchImage ormImage;
		if (FAILED(ormImage.Initialize2D(DXGI_FORMAT_R8G8B8A8_UNORM, width, height, 1, 1)))
		{
			return false;
		}

		const DirectX::Image* imAO = hasAO ? aoConv.GetImage(0, 0, 0) : nullptr;
		const DirectX::Image* imRough = hasRough ? roughConv.GetImage(0, 0, 0) : nullptr;
		const DirectX::Image* imMetal = hasMetal ? metalConv.GetImage(0, 0, 0) : nullptr;
		const DirectX::Image* imDst = ormImage.GetImage(0, 0, 0);

		for (size_t y = 0; y < height; ++y)
		{
			const uint8_t* rowAO = imAO ? imAO->pixels + y * imAO->rowPitch : nullptr;
			const uint8_t* rowRough = imRough ? imRough->pixels + y * imRough->rowPitch : nullptr;
			const uint8_t* rowMetal = imMetal ? imMetal->pixels + y * imMetal->rowPitch : nullptr;
			uint8_t* rowDst = imDst->pixels + y * imDst->rowPitch;
			for (size_t x = 0; x < width; ++x)
			{
				const size_t idx = x * 4;
				rowDst[idx + 0] = rowAO ? rowAO[idx] : 255;		  // R = Ambient Occlusion (default 255)
				rowDst[idx + 1] = rowRough ? rowRough[idx] : 128; // G = Roughness (default 128)
				rowDst[idx + 2] = rowMetal ? rowMetal[idx] : 0;	  // B = Metallic (default 0)
				rowDst[idx + 3] = 255;
			}
		}

		std::error_code ec;
		std::filesystem::create_directories(outputPath.parent_path(), ec);

		HRESULT hr = DirectX::SaveToWICFile(*ormImage.GetImage(0, 0, 0), DirectX::WIC_FLAGS_NONE,
			DirectX::GetWICCodec(DirectX::WIC_CODEC_PNG), outputPath.c_str());

		return SUCCEEDED(hr);
	}

	std::shared_ptr<Material> PBRTextureImporter::importFromDirectory(const std::filesystem::path& dirPath,
		const std::filesystem::path& outputMatPath, bool autoPackORM)
	{
		PBRTextureSet set = scanDirectory(dirPath);
		auto mat = std::make_shared<Material>(set.materialName);

		if (!set.baseColorPath.empty())
		{
			mat->setAlbedoPath(set.baseColorPath.generic_string());
		}

		if (!set.normalPath.empty())
		{
			mat->setNormalPath(set.normalPath.generic_string());
			if (set.isNormalGL)
			{
				mat->setFlipNormalY(true);
			}
		}

		if (!set.ormPath.empty())
		{
			mat->setMetallicRoughnessPath(set.ormPath.generic_string());
			mat->setORMPacked(true);
		}
		else if (autoPackORM && (!set.roughnessPath.empty() || !set.metallicPath.empty() || !set.aoPath.empty()))
		{
			std::filesystem::path packedPath = dirPath / (set.materialName + "_ORM.png");
			if (packORM(set.aoPath, set.roughnessPath, set.metallicPath, packedPath))
			{
				mat->setMetallicRoughnessPath(packedPath.generic_string());
				mat->setORMPacked(true);
			}
		}
		else
		{
			if (!set.roughnessPath.empty()) mat->setMetallicRoughnessPath(set.roughnessPath.generic_string());
			if (!set.aoPath.empty()) mat->setOcclusionPath(set.aoPath.generic_string());
		}

		if (!set.emissivePath.empty())
		{
			mat->setEmissivePath(set.emissivePath.generic_string());
			mat->setEmissiveIntensity(1.0f);
		}

		std::filesystem::path targetMatFile = outputMatPath;
		if (targetMatFile.empty())
		{
			targetMatFile = dirPath / (set.materialName + ".mat");
		}

		mat->saveToFile(targetMatFile);
		return mat;
	}
}
