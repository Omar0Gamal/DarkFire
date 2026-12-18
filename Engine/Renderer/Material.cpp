#include "Material.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <algorithm>
#include "Engine/Core/Log/Log.h"

namespace df::renderer
{
	Material::Material()
		: Material("DefaultMaterial")
	{
	}

	Material::Material(std::string name)
		: m_name(std::move(name))
	{
	}

	CBPerMaterial Material::getBufferData() const noexcept
	{
		CBPerMaterial data{};
		data.baseColorFactor = m_baseColor;
		data.emissiveFactor =
			math::Vector4(m_emissiveColor.x, m_emissiveColor.y, m_emissiveColor.z, m_emissiveIntensity);
		data.tilingOffset = math::Vector4(m_uvTiling.x, m_uvTiling.y, m_uvOffset.x, m_uvOffset.y);
		data.roughnessFactor = m_roughness;
		data.metallicFactor = m_metallic;
		data.normalScale = m_normalScale;
		data.occlusionStrength = m_occlusionStrength;
		data.alphaCutoff = m_alphaCutoff;
		data.transmissionFactor = m_transmissionFactor;
		data.sheenFactor = m_sheenFactor;
		data.transmissionColor =
			math::Vector4(m_transmissionColor.x, m_transmissionColor.y, m_transmissionColor.z, m_clearCoatFactor);
		data.detailTilingScale =
			math::Vector4(m_detailTiling.x, m_detailTiling.y, m_detailNormalScale, m_detailAlbedoScale);
		data.extraMaterialParams =
			math::Vector4(m_clearCoatFactor, m_clearCoatRoughness, m_anisotropyFactor, m_anisotropyRotation);

		uint32_t flags = 0;
		if (!m_albedoPath.empty() || m_albedoTexture) flags |= DF_MAT_FLAG_HAS_ALBEDO_MAP;
		if (!m_normalPath.empty() || m_normalTexture) flags |= DF_MAT_FLAG_HAS_NORMAL_MAP;
		if (!m_metallicRoughnessPath.empty() || m_metallicRoughnessTexture) flags |= DF_MAT_FLAG_HAS_MR_MAP;
		if (!m_emissivePath.empty() || m_emissiveTexture) flags |= DF_MAT_FLAG_HAS_EMISSIVE_MAP;
		if (!m_occlusionPath.empty() || m_occlusionTexture) flags |= DF_MAT_FLAG_HAS_OCCLUSION_MAP;
		if (m_flipNormalY) flags |= DF_MAT_FLAG_FLIP_NORMAL_Y;
		if (m_isORMPacked) flags |= DF_MAT_FLAG_ORM_PACKED;
		if (m_twoSided) flags |= DF_MAT_FLAG_TWO_SIDED;
		if (m_isMaskMapPacked) flags |= DF_MAT_FLAG_MASK_MAP_PACKED;
		if (m_isCloth || m_sheenFactor > 0.001f) flags |= DF_MAT_FLAG_CLOTH;
		if (m_isTransmission || m_transmissionFactor > 0.001f) flags |= DF_MAT_FLAG_TRANSMISSION;
		if (m_isClearCoat || m_clearCoatFactor > 0.001f) flags |= DF_MAT_FLAG_CLEAR_COAT;
		if (m_isAnisotropy || std::abs(m_anisotropyFactor) > 0.001f) flags |= DF_MAT_FLAG_ANISOTROPY;
		if (m_isSubsurface || m_subsurfaceFactor > 0.001f) flags |= DF_MAT_FLAG_SUBSURFACE;
		if (m_isProceduralChecker) flags |= DF_MAT_FLAG_PROCEDURAL_CHECKER;
		if (!m_detailPath.empty() || m_detailTexture) flags |= DF_MAT_FLAG_HAS_DETAIL_MAP;

		data.materialFlags = flags;
		return data;
	}

	namespace
	{
		using Json = nlohmann::json;

		void readFloat(const Json& j, const char* key, float& dst)
		{
			if (j.contains(key) && j.at(key).is_number()) dst = j.at(key).get<float>();
		}

		void readBool(const Json& j, const char* key, bool& dst)
		{
			if (j.contains(key) && j.at(key).is_boolean()) dst = j.at(key).get<bool>();
		}

		void readString(const Json& j, const char* key, std::string& dst)
		{
			if (j.contains(key) && j.at(key).is_string()) dst = j.at(key).get<std::string>();
		}

		// Arrays need at least `count` elements; only the first `count` are read.
		bool hasArray(const Json& j, const char* key, size_t count)
		{
			return j.contains(key) && j.at(key).is_array() && j.at(key).size() >= count;
		}

		void readVec2(const Json& j, const char* key, math::Vector2& dst)
		{
			if (!hasArray(j, key, 2)) return;
			dst.x = j.at(key)[0].get<float>();
			dst.y = j.at(key)[1].get<float>();
		}

		void readVec3(const Json& j, const char* key, math::Vector3& dst)
		{
			if (!hasArray(j, key, 3)) return;
			dst.x = j.at(key)[0].get<float>();
			dst.y = j.at(key)[1].get<float>();
			dst.z = j.at(key)[2].get<float>();
		}

		template<typename Enum>
		void readEnum(const Json& j, const char* key, Enum& dst)
		{
			if (j.contains(key) && j.at(key).is_number_integer()) dst = static_cast<Enum>(j.at(key).get<uint8_t>());
		}
	}

	bool Material::loadFromJson(const std::string& jsonContent)
	{
		if (jsonContent.empty()) return false;

		try
		{
			const auto j = nlohmann::json::parse(jsonContent);
			readString(j, "name", m_name);

			if (hasArray(j, "baseColor", 3))
			{
				const auto& c = j.at("baseColor");
				float a = (c.size() >= 4) ? c[3].get<float>() : 1.0f;
				m_baseColor = math::Vector4(c[0].get<float>(), c[1].get<float>(), c[2].get<float>(), a);
			}

			readFloat(j, "roughness", m_roughness);
			readFloat(j, "metallic", m_metallic);
			readFloat(j, "normalScale", m_normalScale);
			readFloat(j, "occlusionStrength", m_occlusionStrength);
			readFloat(j, "alphaCutoff", m_alphaCutoff);
			readFloat(j, "emissiveIntensity", m_emissiveIntensity);

			// "emissive" may carry the intensity as a fourth element when there is no "emissiveIntensity".
			readVec3(j, "emissive", m_emissiveColor);
			if (hasArray(j, "emissive", 4) && !j.contains("emissiveIntensity"))
			{
				float a = j.at("emissive")[3].get<float>();
				if (a > 0.0f) m_emissiveIntensity = a;
			}

			readVec2(j, "tiling", m_uvTiling);
			readVec2(j, "offset", m_uvOffset);

			readBool(j, "flipNormalY", m_flipNormalY);
			readBool(j, "isORMPacked", m_isORMPacked);
			readBool(j, "twoSided", m_twoSided);
			readBool(j, "isMaskMapPacked", m_isMaskMapPacked);
			readBool(j, "isCloth", m_isCloth);
			readBool(j, "isTransmission", m_isTransmission);
			readBool(j, "clearCoat", m_isClearCoat);
			readFloat(j, "clearCoatFactor", m_clearCoatFactor);
			readFloat(j, "clearCoatRoughness", m_clearCoatRoughness);
			readBool(j, "anisotropy", m_isAnisotropy);
			readFloat(j, "anisotropyFactor", m_anisotropyFactor);
			readFloat(j, "anisotropyRotation", m_anisotropyRotation);
			readBool(j, "subsurface", m_isSubsurface);
			readFloat(j, "subsurfaceFactor", m_subsurfaceFactor);
			readFloat(j, "transmissionFactor", m_transmissionFactor);
			readFloat(j, "sheenFactor", m_sheenFactor);
			readFloat(j, "detailNormalScale", m_detailNormalScale);
			readFloat(j, "detailAlbedoScale", m_detailAlbedoScale);
			readVec3(j, "transmissionColor", m_transmissionColor);
			readVec2(j, "detailTiling", m_detailTiling);

			readString(j, "albedoTexture", m_albedoPath);
			readString(j, "normalTexture", m_normalPath);
			readString(j, "metallicRoughnessTexture", m_metallicRoughnessPath);
			readString(j, "emissiveTexture", m_emissivePath);
			readString(j, "occlusionTexture", m_occlusionPath);
			readString(j, "detailTexture", m_detailPath);

			readEnum(j, "blendMode", m_blendMode);
			readEnum(j, "depthMode", m_depthMode);
			readEnum(j, "cullMode", m_cullMode);

			m_isDirty = false;
			return true;
		}
		catch (const nlohmann::json::exception& e)
		{
			DF_LOG_WARN("Material", "Invalid material JSON: {}", e.what());
			return false;
		}
	}

	std::string Material::toJson() const
	{
		nlohmann::json j;
		j["name"] = m_name;
		j["baseColor"] = {m_baseColor.x, m_baseColor.y, m_baseColor.z, m_baseColor.w};
		j["roughness"] = m_roughness;
		j["metallic"] = m_metallic;
		j["normalScale"] = m_normalScale;
		j["occlusionStrength"] = m_occlusionStrength;
		j["alphaCutoff"] = m_alphaCutoff;
		j["emissive"] = {m_emissiveColor.x, m_emissiveColor.y, m_emissiveColor.z, m_emissiveIntensity};
		j["emissiveIntensity"] = m_emissiveIntensity;
		j["tiling"] = {m_uvTiling.x, m_uvTiling.y};
		j["offset"] = {m_uvOffset.x, m_uvOffset.y};
		j["flipNormalY"] = m_flipNormalY;
		j["isORMPacked"] = m_isORMPacked;
		j["twoSided"] = m_twoSided;
		j["isMaskMapPacked"] = m_isMaskMapPacked;
		j["isCloth"] = m_isCloth;
		j["isTransmission"] = m_isTransmission;
		j["transmissionFactor"] = m_transmissionFactor;
		j["sheenFactor"] = m_sheenFactor;
		j["clearCoat"] = m_isClearCoat;
		j["clearCoatFactor"] = m_clearCoatFactor;
		j["clearCoatRoughness"] = m_clearCoatRoughness;
		j["anisotropy"] = m_isAnisotropy;
		j["anisotropyFactor"] = m_anisotropyFactor;
		j["anisotropyRotation"] = m_anisotropyRotation;
		j["subsurface"] = m_isSubsurface;
		j["subsurfaceFactor"] = m_subsurfaceFactor;
		j["transmissionColor"] = {m_transmissionColor.x, m_transmissionColor.y, m_transmissionColor.z};
		j["detailTiling"] = {m_detailTiling.x, m_detailTiling.y};
		j["detailNormalScale"] = m_detailNormalScale;
		j["detailAlbedoScale"] = m_detailAlbedoScale;

		j["albedoTexture"] = m_albedoPath;
		j["normalTexture"] = m_normalPath;
		j["metallicRoughnessTexture"] = m_metallicRoughnessPath;
		j["emissiveTexture"] = m_emissivePath;
		j["occlusionTexture"] = m_occlusionPath;
		j["detailTexture"] = m_detailPath;

		j["blendMode"] = static_cast<uint8_t>(m_blendMode);
		j["depthMode"] = static_cast<uint8_t>(m_depthMode);
		j["cullMode"] = static_cast<uint8_t>(m_cullMode);

		return j.dump(2);
	}

	bool Material::saveToFile(const std::filesystem::path& path)
	{
		std::error_code ec;
		std::filesystem::create_directories(path.parent_path(), ec);

		std::ofstream outFile(path, std::ios::trunc);
		if (!outFile.is_open()) return false;

		outFile << toJson();
		outFile.close();
		m_assetPath = path.generic_string();
		m_isDirty = false;
		return true;
	}

	void Material::bind(rhi::IDeviceContext& context, rhi::IRHIDevice& device,
		const std::shared_ptr<rhi::IGpuBuffer>& materialCb) const
	{
		if (m_vertexShader)
		{
			context.setVertexShader(m_vertexShader);
		}

		if (m_pixelShader)
		{
			context.setPixelShader(m_pixelShader);
		}

		if (materialCb)
		{
			auto data = getBufferData();
			context.updateSubresource(materialCb, &data, sizeof(data));
			context.setConstantBufferVS(DF_SLOT_CB_PER_MATERIAL, materialCb);
			context.setConstantBufferPS(DF_SLOT_CB_PER_MATERIAL, materialCb);
		}

		// Bind Material Textures (t0..t5)
		if (m_albedoTexture) context.setShaderResourcePS(DF_SLOT_TEX_ALBEDO, m_albedoTexture);
		if (m_normalTexture) context.setShaderResourcePS(DF_SLOT_TEX_NORMAL, m_normalTexture);
		if (m_metallicRoughnessTexture)
			context.setShaderResourcePS(DF_SLOT_TEX_METALLIC_ROUGHNESS, m_metallicRoughnessTexture);
		if (m_emissiveTexture) context.setShaderResourcePS(DF_SLOT_TEX_EMISSIVE, m_emissiveTexture);
		if (m_occlusionTexture) context.setShaderResourcePS(DF_SLOT_TEX_OCCLUSION, m_occlusionTexture);
		if (m_detailTexture) context.setShaderResourcePS(DF_SLOT_TEX_DETAIL, m_detailTexture);

		// Rasterizer State
		rhi::RasterizerStateDesc rsDesc{};
		rsDesc.cullMode = m_twoSided ? rhi::CullMode::None : m_cullMode;
		rsDesc.fillMode = rhi::FillMode::Solid;
		context.setRasterizerState(device.getOrCreateRasterizerState(rsDesc));

		// Depth Stencil State (Reversed-Z)
		rhi::DepthStencilStateDesc dsDesc{};
		if (m_depthMode == DepthMode::ReadWrite)
		{
			dsDesc.depthEnable = true;
			dsDesc.depthWrite = true;
			dsDesc.depthFunc = rhi::ComparisonFunc::GreaterEqual;
		}
		else if (m_depthMode == DepthMode::ReadOnly)
		{
			dsDesc.depthEnable = true;
			dsDesc.depthWrite = false;
			dsDesc.depthFunc = rhi::ComparisonFunc::GreaterEqual;
		}
		else
		{
			dsDesc.depthEnable = false;
			dsDesc.depthWrite = false;
		}
		context.setDepthStencilState(device.getOrCreateDepthStencilState(dsDesc));

		// Blend State
		rhi::BlendStateDesc bDesc{};
		if (m_blendMode == BlendMode::Additive)
		{
			bDesc.blendEnable = true;
			bDesc.srcBlend = rhi::BlendFactor::One;
			bDesc.destBlend = rhi::BlendFactor::One;
			bDesc.blendOp = rhi::BlendOp::Add;
			bDesc.srcBlendAlpha = rhi::BlendFactor::One;
			bDesc.destBlendAlpha = rhi::BlendFactor::Zero;
			bDesc.blendOpAlpha = rhi::BlendOp::Add;
		}
		else if (m_blendMode == BlendMode::Translucent)
		{
			bDesc.blendEnable = true;
			bDesc.srcBlend = rhi::BlendFactor::SrcAlpha;
			bDesc.destBlend = rhi::BlendFactor::InvSrcAlpha;
			bDesc.blendOp = rhi::BlendOp::Add;
			bDesc.srcBlendAlpha = rhi::BlendFactor::One;
			bDesc.destBlendAlpha = rhi::BlendFactor::Zero;
			bDesc.blendOpAlpha = rhi::BlendOp::Add;
		}
		else
		{
			bDesc.blendEnable = false;
		}
		context.setBlendState(device.getOrCreateBlendState(bDesc));
	}
}
