#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Core/StringParse.h"
#include <algorithm>
#include <cctype>
#include <string>

// Materials the FBX loader encodes as "fbx_mat:<name>|key=value|..." keys.
namespace df::renderer
{
	namespace
	{
		// Parsed "fbx_mat:<name>|key=value|..." material key, written by the FBX loader.
		struct FbxMaterialKey
		{
			std::string matName;
			std::string albedoPath;
			std::string normalPath;
			std::string roughnessPath;
			std::string metallicPath;
			std::string cutoutStr;
			std::string transmissionStr;
			std::string clothStr;
			std::string roughnessFactorStr;
			std::string metalRoughPath;
			std::string emissivePath;
		};

		FbxMaterialKey parseFbxMaterialKey(const std::string& rest)
		{
			FbxMaterialKey key;
			size_t firstPipe = rest.find('|');
			if (firstPipe == std::string::npos)
			{
				key.matName = rest;
			}
			else
			{
				key.matName = rest.substr(0, firstPipe);
				std::string params = rest.substr(firstPipe + 1);
				size_t start = 0;
				while (start < params.length())
				{
					size_t nextPipe = params.find('|', start);
					std::string token =
						(nextPipe == std::string::npos) ? params.substr(start) : params.substr(start, nextPipe - start);
					size_t eq = token.find('=');
					if (eq != std::string::npos)
					{
						std::string name = token.substr(0, eq);
						std::string val = token.substr(eq + 1);
						if (name == "albedo") key.albedoPath = val;
						else if (name == "normal") key.normalPath = val;
						else if (name == "roughness") key.roughnessPath = val;
						else if (name == "metallic") key.metallicPath = val;
						else if (name == "cutout") key.cutoutStr = val;
						else if (name == "transmission") key.transmissionStr = val;
						else if (name == "cloth") key.clothStr = val;
						else if (name == "roughnessFactor") key.roughnessFactorStr = val;
						else if (name == "metalrough") key.metalRoughPath = val;
						else if (name == "emissive") key.emissivePath = val;
					}
					if (nextPipe == std::string::npos) break;
					start = nextPipe + 1;
				}
			}
			return key;
		}

		std::string toLowerCopy(const std::string& text)
		{
			std::string lower = text;
			std::transform(lower.begin(), lower.end(), lower.begin(),
				[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return lower;
		}

		// cutout / transmission / cloth flags from the key.
		void applyFbxSurfaceFlags(Material& mat, const FbxMaterialKey& key)
		{
			if (key.cutoutStr == "1")
			{
				mat.setBlendMode(BlendMode::Masked);
				mat.setAlphaCutoff(0.45f);
				mat.setTwoSided(true);
				mat.setCullMode(rhi::CullMode::None);
			}

			if (key.transmissionStr == "1")
			{
				mat.setTwoSided(true);
				mat.setCullMode(rhi::CullMode::None);
				mat.setTransmission(true);
				mat.setTransmissionFactor(0.65f);
				mat.setTransmissionColor(math::Vector3(0.42f, 0.82f, 0.28f));
			}

			if (key.clothStr == "1")
			{
				mat.setTwoSided(true);
				mat.setCullMode(rhi::CullMode::None);
				mat.setCloth(true);
				mat.setSheenFactor(0.18f);
				mat.setRoughness(0.80f);
				mat.setNormalScale(0.85f);
			}
		}

		// Per-material normal-scale and roughness tuning for the Sponza asset, matched by material name.
		void applySponzaNameTuning(Material& mat, const std::string& matName)
		{
			const std::string lowerMat = toLowerCopy(matName);

			// Match Unity Classic Sponza authored normal scales:
			// Floor: 0.5, Ceiling: 0.5, Flagpoles: 0.5, Details: 0.75, Vase Octagonal: 0.5
			// Soften brick / column relief from harsh 1.0 to 0.80 so walls don't look overly rough or catch
			// blinding light
			if (lowerMat.find("floor") != std::string::npos)
			{
				mat.setNormalScale(0.5f);
				mat.setRoughness(1.45f);
			}
			else if (lowerMat.find("ceiling") != std::string::npos || lowerMat.find("roof") != std::string::npos)
			{
				mat.setNormalScale(0.5f);
			}
			else if (lowerMat.find("detail") != std::string::npos)
			{
				mat.setNormalScale(0.75f);
			}
			else if (lowerMat.find("flagpole") != std::string::npos || lowerMat.find("chain") != std::string::npos)
			{
				mat.setNormalScale(0.5f);
			}
			else if (lowerMat.find("brick") != std::string::npos || lowerMat.find("arch") != std::string::npos ||
					 lowerMat.find("column") != std::string::npos)
			{
				mat.setNormalScale(0.80f);
			}
		}

		// Hanging braziers and chains read as dark wrought iron.
		void applySponzaMetalTuning(Material& mat, const std::string& matName)
		{
			const std::string lowerMat = toLowerCopy(matName);
			if (lowerMat.find("vase_hanging") != std::string::npos ||
				lowerMat.find("vasehanging") != std::string::npos || lowerMat.find("chain") != std::string::npos)
			{
				// Dark wrought-iron / blackened bronze look for hanging braziers and chains
				mat.setBaseColor(math::Vector4(0.16f, 0.15f, 0.14f, 1.0f));
				mat.setMetallic(0.85f);
				mat.setRoughness(0.55f);
			}
		}
	}

	std::shared_ptr<Material> SceneRenderer::createFbxMaterial(const std::string& encodedKey)
	{
		const FbxMaterialKey key = parseFbxMaterialKey(encodedKey);
		auto mat = std::make_shared<Material>(key.matName);
		if (!key.albedoPath.empty())
		{
			mat->setAlbedoPath(key.albedoPath);
			mat->setAlbedoTexture(getOrCreateTexture(key.albedoPath, true));
		}
		if (!key.normalPath.empty())
		{
			mat->setNormalPath(key.normalPath);
			mat->setNormalTexture(getOrCreateTexture(key.normalPath, false));
			// Unity FBX normal maps are authored in OpenGL (+Y) format; flip Y for DirectX (-Y)
			mat->setFlipNormalY(true);
		}
		if (!key.roughnessPath.empty() || !key.metallicPath.empty())
		{
			auto ormTex = getOrCreateORMTexture(key.roughnessPath, key.metallicPath);
			mat->setMetallicRoughnessPath("orm:" + key.roughnessPath + "|" + key.metallicPath);
			mat->setMetallicRoughnessTexture(ormTex);
			mat->setORMPacked(true);
			mat->setRoughness(1.0f);
			mat->setMetallic(
				(!key.metallicPath.empty() && key.metallicPath.find("Dielectric") == std::string::npos) ? 1.0f : 0.0f);
		}

		if (!key.metalRoughPath.empty())
		{
			// Lumberyard/UE packed map in the FBX specular slot: R = occlusion, G = roughness, B = metalness.
			// Assets authored this way also use DirectX (+Y down) normal maps, so no Y flip.
			mat->setMetallicRoughnessPath(key.metalRoughPath);
			mat->setMetallicRoughnessTexture(getOrCreateTexture(key.metalRoughPath, false));
			mat->setORMPacked(true);
			mat->setRoughness(1.0f);
			mat->setMetallic(1.0f);
			mat->setFlipNormalY(false);
		}
		if (!key.emissivePath.empty())
		{
			mat->setEmissivePath(key.emissivePath);
			mat->setEmissiveTexture(getOrCreateTexture(key.emissivePath, true));
			mat->setEmissiveColor(math::Vector3(1.0f, 1.0f, 1.0f));
			mat->setEmissiveIntensity(1.0f);
		}

		applyFbxSurfaceFlags(*mat, key);
		if (key.clothStr != "1")
		{
			applySponzaNameTuning(*mat, key.matName);
		}
		if (!key.roughnessFactorStr.empty())
		{
			if (const auto roughness = parseFloat(key.roughnessFactorStr)) mat->setRoughness(*roughness);
		}
		if (key.clothStr != "1")
		{
			applySponzaMetalTuning(*mat, key.matName);
		}
		return mat;
	}
}
