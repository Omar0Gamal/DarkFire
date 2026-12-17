#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include <string>
#include <cstdint>

namespace Core
{
	// ==========================================
	// Authored Gameplay & Engine Components
	// ==========================================

	struct DF_API CameraComponent
	{
		float fov = 60.0f; // vertical FOV in degrees
		float nearZ = 0.1f;
		float farZ = 1000.0f;
		bool isPrimary = true;
		bool isOrthographic = false;
		float orthoWidth = 10.0f;
		float orthoHeight = 10.0f;
		bool interpolate = false; // Explicit camera interpolation policy: disabled by default to prevent rubber-banding
								  // on variable-rate/freelook cameras and avoid double interpolation

		Matrix getProjection(float aspectRatio) const noexcept
		{
			if (isOrthographic)
			{
				return Math::orthographicLH_ReversedZ(orthoWidth, orthoHeight, nearZ, farZ);
			}
			return Math::perspectiveFovLH_ReversedZ(Math::toRadians(fov), aspectRatio, nearZ, farZ);
		}
	};

	struct DF_API MeshRendererComponent
	{
		std::string meshPath;
		std::string materialPath;
		bool castShadows = true;
		bool receiveShadows = true;
	};

	enum class LightType : uint8_t
	{
		Directional = 0,
		Point,
		Spot
	};

	struct DF_API LightComponent
	{
		LightType type = LightType::Directional;
		Color color = Color(1.0f, 1.0f, 1.0f, 1.0f);
		float intensity = 1.0f;
		float range = 10.0f;
		float spotInnerAngle = 30.0f; // degrees
		float spotOuterAngle = 45.0f; // degrees
		bool castShadows = true;
		float shadowBias = 0.0015f;
		float shadowNormalBias = 0.02f;
		float shadowSoftness = 1.0f;
		float shadowDistance = 60.0f;
	};

	enum class SkyType : uint8_t
	{
		ProceduralGradient = 0,
		SkyboxTexture,
		CustomColor
	};

	struct DF_API EnvironmentComponent
	{
		SkyType skyType = SkyType::ProceduralGradient;
		Color skyColor = Color(0.12f, 0.13f, 0.16f, 1.0f);
		Color horizonColor = Color(0.35f, 0.38f, 0.44f, 1.0f);
		Color groundColor = Color(0.08f, 0.08f, 0.09f, 1.0f);
		Color ambientColor = Color(0.2f, 0.22f, 0.28f, 1.0f);
		// Single sky radiance multiplier: scales the visible sky, sky lighting on surfaces (IBL) and
		// sky radiance gathered by DDGI. (Replaces the legacy "ambientEnergy" key, still read on load.)
		float skyIntensity = 1.0f;
		// Scales only the light the sky casts (surface IBL + DDGI), not the visible sky; like Unity's
		// "Environment Lighting Intensity Multiplier". 1 = physically consistent with the visible sky.
		float skyLightingScale = 1.0f;
		std::string skyboxTexturePath;

		// Atmospheric Fog
		bool enableFog = false;
		Color fogColor = Color(0.45f, 0.52f, 0.65f, 1.0f);
		float fogDensity = 0.008f;
		float fogHeightFalloff = 0.08f;
		float fogSunScattering = 0.35f;
	};

	enum class TonemapperType : uint8_t
	{
		ACES = 0,
		Reinhard,
		Linear,
		AgX,
		Neutral,
		ReinhardJodie
	};

	struct DF_API PostProcessingComponent
	{
		// Buildable Render Pipeline Selection (0 = Forward+, 1 = Deferred PBR)
		uint8_t renderPipeline = 0;

		// Directional & Spot Shadows + PCSS & Contact Shadows
		bool enableShadows = true;
		bool enablePCSS = false;
		bool enableContactShadows = false;

		// Hardware Tessellation (HS/DS) & Mesh LODs
		bool enableTessellation = false;
		float tessellationFactor = 3.0f;
		int32_t meshLodBias = 0; // -1=Force LOD0, 0=Auto Distance LOD, 1=Force LOD1, 2=Force LOD2

		// Tonemapping, Auto-Exposure (Eye Adaptation) & Color Grading
		bool enableTonemapping = true;
		TonemapperType tonemapper = TonemapperType::ACES;
		float exposure = 1.0f;
		float gamma = 2.2f;
		bool enableAutoExposure = false;
		float autoExposureMinEV = -1.5f;
		float autoExposureMaxEV = 1.5f;
		float autoExposureSpeed = 2.5f;
		float autoExposureSpeedUp = 3.0f;
		float autoExposureSpeedDown = 1.0f;
		float minExposure = 0.05f;
		float maxExposure = 20.0f;
		bool enableMotionBlur = false;
		float motionBlurShutterAngle = 0.5f;
		float motionBlurMaxRadius = 32.0f;
		float contrast = 1.0f;
		float saturation = 1.0f;
		float vignetteIntensity = 0.0f;
		float colorTemperature = 0.0f; // -1.0 (Cool) to +1.0 (Warm)

		// Box-Projected Local Reflection Probe IBL
		bool enableBoxProjectedIBL = false;
		Vector3 iblBoxCenter = Vector3(0.0f, 6.0f, 0.0f);
		Vector3 iblBoxExtents = Vector3(30.0f, 16.0f, 18.0f);

		// TAA (Temporal Anti-Aliasing with Halton Jitter & Velocity Reprojection)
		bool enableTAA = true;

		// High-Performance GPU Compute (Tier 1)
		bool enableClusteredLighting = true;
		bool enableGpuCulling = true;

		// FXAA 3.11 + Contrast Adaptive Sharpening (CAS)
		bool enableFXAA = true;
		float fxaaSubpix = 0.75f;
		float fxaaEdgeThreshold = 0.166f;
		float fxaaEdgeThresholdMin = 0.0833f;
		float casSharpening = 0.35f;
		// Local exposure: 0 = off, 1 = fully flatten large-scale brightness differences (sunlit vs shaded areas)
		// toward mid-grey while keeping local contrast and colour. Compensates for the eye's local adaptation.
		float localExposure = 0.0f;

		// SSAO (Screen Space Ambient Occlusion)
		bool enableSSAO = false;
		float ssaoRadius = 0.5f;
		float ssaoBias = 0.025f;
		float ssaoIntensity = 1.2f;
		float ssaoDirectLightInfluence = 0.0f;

		// Bloom (UE subtle defaults)
		bool enableBloom = false;
		float bloomThreshold = 1.0f;
		float bloomIntensity = 0.04f;

		// SSR (Hierarchical-Z Screen-Space Reflections)
		bool enableSSR = false;
		float ssrMaxDistance = 25.0f;
		float ssrThickness = 0.5f;
		float ssrRoughnessCutoff = 0.65f;
		float ssrIntensity = 1.0f;
		uint32_t ssrStepCount = 32;

		// SSS (Separable Subsurface Scattering)
		bool enableSSS = false;
		float sssRadius = 1.5f;
		float sssMaxDepthDiff = 0.2f;

		uint32_t debugView = 0; // 0=Lit, 1=SSAO, 2=Bloom, 3=Shadows, 4=Normals, 5=Albedo, 6=MetallicRoughness
	};

	struct DF_API DDGIProbeVolumeComponent
	{
		bool enabled = true;
		Vector3 origin = Vector3(0.0f, 0.0f, 0.0f);
		Vector3 probeCounts = Vector3(16.0f, 8.0f, 16.0f);
		float probeSpacing = 2.0f;
		float normalBias = 0.15f;
		float hysteresis = 0.95f;
		float intensity = 1.0f;
		float energyPreservation = 0.85f;
		// Bounce-only albedo boost (as in Unity's lightmapper "Albedo Boost"): bounce albedo = albedo^(1/boost).
		// 1 = physical. Brightens multi-bounce fill in dark-textured scenes without exceeding albedo 1.
		float albedoBoost = 1.0f;
		// Fraction of the average (direction-independent) sky radiance added on top of DDGI WITHOUT probe occlusion (AO
		// still applies). 0 = physical. Emulates engines whose ambient is unoccluded skybox SH (e.g. Unity without GI).
		float unoccludedSkyFraction = 0.0f;
	};

	struct DF_API ReflectionProbeComponent
	{
		Vector3 boxExtents = Vector3(30.0f, 16.0f, 18.0f);
		float intensity = 1.0f;
		bool boxProjection = true;
		bool captureSceneGeometry = true;
		uint32_t resolution = 128;
		std::string bakedCubemapPath;
		bool isDirty = true;
	};

	struct DF_API DecalComponent
	{
		std::string albedoTexturePath;
		std::string normalTexturePath;
		Color color = Color(1.0f, 1.0f, 1.0f, 1.0f);
		float normalStrength = 1.0f;
		float roughness = 0.5f;
		float fadeDistance = 50.0f;
		Vector3 extents = Vector3(2.0f, 1.0f, 2.0f);
	};
}
