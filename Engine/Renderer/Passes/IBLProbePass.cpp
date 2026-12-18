#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/VFS/AssetPathResolver.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace df::renderer
{
	namespace
	{
		static uint16_t floatToHalf(float f)
		{
			uint32_t x = *reinterpret_cast<uint32_t*>(&f);
			uint32_t sign = (x >> 16) & 0x8000;
			int32_t exp = ((x >> 23) & 0xFF) - 127 + 15;
			uint32_t mant = x & 0x7FFFFF;

			if (exp <= 0)
			{
				return static_cast<uint16_t>(sign);
			}
			else if (exp >= 31)
			{
				return static_cast<uint16_t>(sign | 0x7C00);
			}
			return static_cast<uint16_t>(sign | (exp << 10) | (mant >> 13));
		}
	}

	namespace
	{
		float vecDiff(const math::Vector4& a, const math::Vector4& b)
		{
			return std::abs(a.x - b.x) + std::abs(a.y - b.y) + std::abs(a.z - b.z) + std::abs(a.w - b.w);
		}

		// Sky gradient colours and the first directional light (w = 1 when one exists).
		struct ProceduralSkyInputs
		{
			math::Vector4 zenith;
			math::Vector4 horizon;
			math::Vector4 ground;
			math::Vector4 sunDir{0.577f, 0.577f, -0.577f, 0.0f};
			math::Vector4 sunColor{1.0f, 0.95f, 0.85f, 0.0f};
		};

		ProceduralSkyInputs gatherProceduralSkyInputs(const RenderScene& scene)
		{
			ProceduralSkyInputs sky;
			sky.zenith = scene.environment.skyColor;
			sky.horizon = scene.environment.horizonColor;
			sky.ground = scene.environment.groundColor;
			for (const auto& l : scene.lights)
			{
				if (l.type == 0)
				{
					math::Vector3 d = -l.direction;
					if (d.LengthSquared() > 1e-4f) d.Normalize();
					sky.sunDir = math::Vector4(d.x, d.y, d.z, 1.0f);
					sky.sunColor = math::Vector4(l.color.x, l.color.y, l.color.z, l.intensity);
					break;
				}
			}
			return sky;
		}

		// One equirect mip of the procedural sky as RGBA16F. Higher roughness blends the sharp gradient toward an
		// analytic hemisphere average and widens the sun lobe.
		void fillProceduralSkyMip(std::vector<uint16_t>& buf, uint32_t w, uint32_t h, float roughness,
			const ProceduralSkyInputs& sky)
		{
			const math::Vector3 zenithRGB(sky.zenith.x, sky.zenith.y, sky.zenith.z);
			const math::Vector3 horizonRGB(sky.horizon.x, sky.horizon.y, sky.horizon.z);
			const math::Vector3 groundRGB(sky.ground.x, sky.ground.y, sky.ground.z);
			const math::Vector4 sunDir = sky.sunDir;
			const math::Vector3 sunDirVec(sunDir.x, sunDir.y, sunDir.z);
			const math::Vector3 sunColRGB = math::Vector3(sky.sunColor.x, sky.sunColor.y, sky.sunColor.z) *
											std::clamp(sky.sunColor.w * 0.25f, 0.0f, 1.5f);

			// Analytical hemisphere average for rough diffuse convergence at Mip 5
			const math::Vector3 hemiAvgUpper = zenithRGB * 0.55f + horizonRGB * 0.45f + sunColRGB * 0.08f;
			const math::Vector3 hemiAvgLower = groundRGB * 0.65f + horizonRGB * 0.35f;

			buf.resize(static_cast<size_t>(w) * h * 4);
			const float sunExp = std::lerp(96.0f, 2.0f, roughness * roughness);
			const float sunWeight = std::lerp(0.65f, 0.06f, roughness);

			for (uint32_t y = 0; y < h; ++y)
			{
				float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
				float theta = (0.5f - v) * 3.14159265359f; // [+pi/2 .. -pi/2]
				float sinTheta = std::sin(theta);
				float cosTheta = std::cos(theta);

				for (uint32_t x = 0; x < w; ++x)
				{
					float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
					float phi = (u - 0.5f) * 2.0f * 3.14159265359f;
					math::Vector3 dir(cosTheta * std::cos(phi), sinTheta, cosTheta * std::sin(phi));

					// Sharp sky gradient for low mips, smoothly convolving toward cosine hemisphere integral at high
					// mips
					float upFactor = std::clamp(dir.y, 0.0f, 1.0f);
					float downFactor = std::clamp(-dir.y, 0.0f, 1.0f);
					math::Vector3 sharpSky =
						(dir.y >= 0.0f) ? math::Vector3::Lerp(horizonRGB, zenithRGB, std::pow(upFactor, 0.65f))
										: math::Vector3::Lerp(horizonRGB, groundRGB, std::pow(downFactor, 0.75f));

					float smoothWeight = std::clamp(dir.y * 0.5f + 0.5f, 0.0f, 1.0f);
					math::Vector3 convolvedHemi = math::Vector3::Lerp(hemiAvgLower, hemiAvgUpper, smoothWeight);

					math::Vector3 envColor = math::Vector3::Lerp(sharpSky, convolvedHemi, roughness * roughness);

					if (sunDir.w > 0.5f)
					{
						float sunDot = std::max(dir.Dot(sunDirVec), 0.0f);
						float sunLobe = std::pow(sunDot, sunExp) * sunWeight;
						envColor += sunColRGB * sunLobe;
					}

					size_t idx = (static_cast<size_t>(y) * w + x) * 4;
					buf[idx + 0] = floatToHalf(envColor.x);
					buf[idx + 1] = floatToHalf(envColor.y);
					buf[idx + 2] = floatToHalf(envColor.z);
					buf[idx + 3] = floatToHalf(1.0f);
				}
			}
		}
	}

	void SceneRenderer::updateProceduralEnvIBL(const RenderScene& scene)
	{
		DF_PROFILE_SCOPE("SceneRenderer::UpdateEnvIBL");
		// Ensure 3D Color LUT is initialized
		generateColorLUT();

		// 1. Try loading scene-specified baked probe cubemap if provided
		const std::string& bakedPath = scene.environment.bakedProbeCubemapPath;
		if (!bakedPath.empty())
		{
			if (m_environment.cachedBakedProbePath != bakedPath)
			{
				loadBakedProbe(bakedPath);
			}

			if (m_environment.specularIBLTexture)
			{
				return;
			}
		}
		else
		{
			// Probe disabled or empty - immediately clear local probe slots so scene reverts to outdoor sky
			if (!m_environment.cachedBakedProbePath.empty())
			{
				m_environment.cachedBakedProbePath.clear();
				m_environment.specularIBLTexture = nullptr;
				m_environment.irradianceIBLTexture = nullptr;
				m_environment.cachedSkyZenith =
					math::Vector4(-1.0f, -1.0f, -1.0f, -1.0f); // Force regenerate procedural sky
			}
		}

		// When an explicit skybox texture / HDRI is provided and no local baked probe overrides it,
		// bind the explicit skybox for IBL instead of falling back to the procedural gradient.
		if (scene.environment.skyType == SkyType::SkyboxTexture &&
			(scene.environment.skyboxTexture || !scene.environment.skyboxTexturePath.empty()))
		{
			m_environment.specularIBLTexture = scene.environment.skyboxTexture;
			m_environment.irradianceIBLTexture = scene.environment.skyboxTexture;
			return;
		}

		const ProceduralSkyInputs sky = gatherProceduralSkyInputs(scene);
		if (m_environment.proceduralEnvIBLTexture && vecDiff(sky.zenith, m_environment.cachedSkyZenith) < 1e-3f &&
			vecDiff(sky.horizon, m_environment.cachedSkyHorizon) < 1e-3f &&
			vecDiff(sky.ground, m_environment.cachedSkyGround) < 1e-3f &&
			vecDiff(sky.sunDir, m_environment.cachedSunDir) < 1e-3f &&
			vecDiff(sky.sunColor, m_environment.cachedSunColor) < 1e-3f)
		{
			return;
		}

		m_environment.cachedSkyZenith = sky.zenith;
		m_environment.cachedSkyHorizon = sky.horizon;
		m_environment.cachedSkyGround = sky.ground;
		m_environment.cachedSunDir = sky.sunDir;
		m_environment.cachedSunColor = sky.sunColor;

		constexpr uint32_t kBaseW = 256;
		constexpr uint32_t kBaseH = 128;
		constexpr uint32_t kMipCount = 6;

		std::vector<std::vector<uint16_t>> mipBuffers(kMipCount);
		std::vector<rhi::SubresourceData> subresources(kMipCount);
		for (uint32_t mip = 0; mip < kMipCount; ++mip)
		{
			uint32_t w = std::max(1u, kBaseW >> mip);
			uint32_t h = std::max(1u, kBaseH >> mip);
			float roughness = static_cast<float>(mip) / static_cast<float>(kMipCount - 1);

			auto& buf = mipBuffers[mip];
			fillProceduralSkyMip(buf, w, h, roughness, sky);

			subresources[mip].data = buf.data();
			subresources[mip].rowPitch = w * 4 * sizeof(uint16_t);
			subresources[mip].slicePitch = w * h * 4 * sizeof(uint16_t);
		}

		rhi::GpuTextureDesc desc{};
		desc.width = kBaseW;
		desc.height = kBaseH;
		desc.mipLevels = kMipCount;
		desc.arraySize = 1;
		desc.format = rhi::PixelFormat::R16G16B16A16_FLOAT;
		desc.usage = rhi::BufferUsage::Default;
		desc.bindFlags = rhi::BufferBindFlags::ShaderResource;

		auto texRes = m_device.createTextureSubresources(desc, subresources);
		if (texRes.isOk())
		{
			m_environment.proceduralEnvIBLTexture = *texRes;
			if (!m_environment.specularIBLTexture)
				m_environment.specularIBLTexture = m_environment.proceduralEnvIBLTexture;
			if (!m_environment.irradianceIBLTexture)
				m_environment.irradianceIBLTexture = m_environment.proceduralEnvIBLTexture;
		}
	}

	// Loads "<probe>.dds" (else the path as given) as the specular probe and "<probe>_Irradiance.dds" as the
	// irradiance probe, falling back to the specular one.
	void SceneRenderer::loadBakedProbe(const std::string& bakedPath)
	{
		m_environment.cachedBakedProbePath = bakedPath;
		m_environment.specularIBLTexture = nullptr;
		m_environment.irradianceIBLTexture = nullptr;

		std::string ddsPath = bakedPath;
		size_t dotPos = ddsPath.rfind('.');
		if (dotPos != std::string::npos)
		{
			ddsPath = ddsPath.substr(0, dotPos) + ".dds";
		}
		else
		{
			ddsPath += ".dds";
		}

		if (df::AssetPathResolver::readBinary(ddsPath).isOk())
		{
			auto bakedTex = getOrCreateTexture(ddsPath, false);
			if (bakedTex)
			{
				m_environment.specularIBLTexture = bakedTex;
			}
		}
		else if (df::AssetPathResolver::readBinary(bakedPath).isOk())
		{
			auto bakedTex = getOrCreateTexture(bakedPath, false);
			if (bakedTex)
			{
				m_environment.specularIBLTexture = bakedTex;
			}
		}

		std::string irradPath = bakedPath;
		if (dotPos != std::string::npos)
		{
			irradPath = bakedPath.substr(0, dotPos) + "_Irradiance.dds";
		}
		if (df::AssetPathResolver::readBinary(irradPath).isOk())
		{
			auto irradTex = getOrCreateTexture(irradPath, false);
			if (irradTex)
			{
				m_environment.irradianceIBLTexture = irradTex;
			}
		}

		if (m_environment.specularIBLTexture && !m_environment.irradianceIBLTexture)
		{
			m_environment.irradianceIBLTexture = m_environment.specularIBLTexture;
		}
	}
}
