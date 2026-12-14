#include "Engine/Core/Log/Log.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Entity.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Scene/SceneRendererBridge.h"
#include "Engine/Renderer/RenderScene.h"
#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Shaders/Shared/Bindings.h"

#include <ostream>
#include <fstream>
#include <filesystem>
#include <cmath>
#include <algorithm>
#ifdef _MSC_VER
#pragma warning(disable: 5285)
#endif
#include "doctest/doctest.h"

using namespace Core;
using namespace Core::RHI;
using namespace Core::Renderer;

TEST_SUITE("SceneRendererPasses")
{
	TEST_CASE("P4.5: OBJ Vertex Welding & Lengyel Tangent Calculation")
	{
		std::filesystem::create_directories("Temp_ObjTest");
		std::string objPath = "Temp_ObjTest/WeldedCube.obj";
		{
			std::ofstream f(objPath);
			// 8 positions
			f << "v -1.0 -1.0  1.0\n"
			  << "v  1.0 -1.0  1.0\n"
			  << "v  1.0  1.0  1.0\n"
			  << "v -1.0  1.0  1.0\n"
			  << "v  1.0 -1.0 -1.0\n"
			  << "v -1.0 -1.0 -1.0\n"
			  << "v -1.0  1.0 -1.0\n"
			  << "v  1.0  1.0 -1.0\n"
			  // 6 normals
			  << "vn  0.0  0.0  1.0\n"
			  << "vn  0.0  0.0 -1.0\n"
			  << "vn  0.0  1.0  0.0\n"
			  << "vn  0.0 -1.0  0.0\n"
			  << "vn  1.0  0.0  0.0\n"
			  << "vn -1.0  0.0  0.0\n"
			  // 4 UVs
			  << "vt 0.0 0.0\n"
			  << "vt 1.0 0.0\n"
			  << "vt 1.0 1.0\n"
			  << "vt 0.0 1.0\n"
			  // 6 faces (12 triangles, 36 indices)
			  << "f 1/1/1 2/2/1 3/3/1\n f 1/1/1 3/3/1 4/4/1\n"
			  << "f 5/1/2 6/2/2 7/3/2\n f 5/1/2 7/3/2 8/4/2\n"
			  << "f 4/1/3 3/2/3 8/3/3\n f 4/1/3 8/3/3 7/4/3\n"
			  << "f 6/1/4 5/2/4 2/3/4\n f 6/1/4 2/3/4 1/4/4\n"
			  << "f 2/1/5 5/2/5 8/3/5\n f 2/1/5 8/3/5 3/4/5\n"
			  << "f 6/1/6 1/2/6 4/3/6\n f 6/1/6 4/3/6 7/4/6\n";
		}

		auto mesh = Core::Renderer::LoadObjMesh(objPath);
		// Cube has 6 faces * 4 vertices = 24 welded vertices (down from 36 without welding)
		CHECK(mesh.vertices.size() == 24);
		CHECK(mesh.indices.size() == 36);

		for (const auto& v : mesh.vertices)
		{
			// Normal must be unit length
			CHECK(v.normal.Length() == doctest::Approx(1.0f).epsilon(0.01f));

			// Tangent XYZ must be unit length
			Vector3 tan(v.tangent.x, v.tangent.y, v.tangent.z);
			CHECK(tan.Length() == doctest::Approx(1.0f).epsilon(0.01f));

			// Tangent must be orthonormal to Normal (|dot| < 1e-4)
			CHECK(std::abs(v.normal.Dot(tan)) < 0.001f);

			// Handedness must be +1.0 or -1.0
			CHECK(std::abs(v.tangent.w) == doctest::Approx(1.0f));
		}

		std::filesystem::remove_all("Temp_ObjTest");
	}

	TEST_CASE("SSAO Projection & Unprojection Math")
	{
		float fovY = Math::toRadians(60.0f);
		float aspect = 16.0f / 9.0f;
		float nearZ = 0.1f;
		float farZ = 1000.0f;

		Matrix proj = Math::perspectiveFovLH_ReversedZ(fovY, aspect, nearZ, farZ);
		Matrix invProj = proj.Invert();

		// Test view-space point at (1.0, 2.0, 5.0)
		Vector4 viewPos(1.0f, 2.0f, 5.0f, 1.0f);
		Vector4 clip = Vector4::Transform(viewPos, proj);

		// Perspective divide to get NDC
		Vector3 ndc(clip.x / clip.w, clip.y / clip.w, clip.z / clip.w);
		CHECK(ndc.z >= 0.0f);
		CHECK(ndc.z <= 1.0f);

		// UV from NDC
		Vector2 uv(ndc.x * 0.5f + 0.5f, -ndc.y * 0.5f + 0.5f);

		// Reconstruct viewPos from (uv, depth = ndc.z) as in SSAOPS.hlsl:
		Vector2 reNdc = uv * Vector2(2.0f, -2.0f) + Vector2(-1.0f, 1.0f);
		Vector4 reClip(reNdc.x, reNdc.y, ndc.z, 1.0f);
		Vector4 viewH = Vector4::Transform(reClip, invProj);
		Vector3 reViewPos(viewH.x / viewH.w, viewH.y / viewH.w, viewH.z / viewH.w);

		CHECK(reViewPos.x == doctest::Approx(1.0f).epsilon(0.001f));
		CHECK(reViewPos.y == doctest::Approx(2.0f).epsilon(0.001f));
		CHECK(reViewPos.z == doctest::Approx(5.0f).epsilon(0.001f));
	}

	TEST_CASE("P4.9: Directional Shadow Mapping Bridge Extraction & Parameters")
	{
		Scene scene;

		// 1. Directional Light with Shadows
		auto dirLight = scene.createEntity("Sun");
		auto& lightComp = dirLight.addComponent<LightComponent>();
		lightComp.type = LightType::Directional;
		lightComp.castShadows = true;
		lightComp.shadowBias = 0.002f;
		lightComp.shadowNormalBias = 0.03f;
		lightComp.shadowDistance = 75.0f;
		lightComp.shadowSoftness = 1.5f;

		// 2. Mesh with Cast and Receive Shadows
		auto casterMesh = scene.createEntity("CasterBox");
		auto& mrComp = casterMesh.addComponent<MeshRendererComponent>();
		mrComp.castShadows = true;
		mrComp.receiveShadows = true;

		// 3. PostProcessing with SSAO Direct Influence & Debug View
		auto envEntity = scene.createEntity("Environment");
		auto& ppComp = envEntity.addComponent<PostProcessingComponent>();
		ppComp.ssaoDirectLightInfluence = 0.65f;
		ppComp.debugView = 3; // Raw Shadow Map

		RenderScene renderScene;
		ExtractRenderScene(scene, renderScene, 16.0f / 9.0f);

		REQUIRE(!renderScene.lights.empty());
		CHECK(renderScene.lights[0].castShadows == true);
		CHECK(renderScene.lights[0].shadowBias == doctest::Approx(0.002f));
		CHECK(renderScene.lights[0].shadowNormalBias == doctest::Approx(0.03f));
		CHECK(renderScene.lights[0].shadowDistance == doctest::Approx(75.0f));
		CHECK(renderScene.lights[0].shadowSoftness == doctest::Approx(1.5f));

		REQUIRE(!renderScene.meshes.empty());
		CHECK(renderScene.meshes[0].castShadows == true);
		CHECK(renderScene.meshes[0].receiveShadows == true);

		CHECK(renderScene.environment.ssaoDirectLightInfluence == doctest::Approx(0.65f));
		CHECK(renderScene.environment.debugView == 3);
	}

	TEST_CASE("P4.10: PBR Material JSON Serialization & ORM Parameter Roundtrip")
	{
		Material mat("TestORM");
		mat.setBaseColor(Vector4(0.8f, 0.2f, 0.1f, 1.0f));
		mat.setRoughness(0.35f);
		mat.setMetallic(0.95f);
		mat.setNormalScale(1.2f);
		mat.setFlipNormalY(true);
		mat.setORMPacked(true);
		mat.setAlphaCutoff(0.5f);
		mat.setEmissiveColor(Vector3(1.0f, 0.5f, 0.0f));
		mat.setEmissiveIntensity(3.0f);
		mat.setTiling(Vector2(2.5f, 2.5f));
		mat.setOffset(Vector2(0.1f, 0.2f));

		std::string jsonStr = mat.toJson();
		CHECK(!jsonStr.empty());

		Material loaded("LoadedMat");
		bool ok = loaded.loadFromJson(jsonStr);
		CHECK(ok == true);
		CHECK(loaded.getBaseColor().x == doctest::Approx(0.8f));
		CHECK(loaded.getRoughness() == doctest::Approx(0.35f));
		CHECK(loaded.getMetallic() == doctest::Approx(0.95f));
		CHECK(loaded.getNormalScale() == doctest::Approx(1.2f));
		CHECK(loaded.isFlipNormalY() == true);
		CHECK(loaded.isORMPacked() == true);
		CHECK(loaded.getAlphaCutoff() == doctest::Approx(0.5f));
		CHECK(loaded.getEmissiveIntensity() == doctest::Approx(3.0f));
		CHECK(loaded.getTiling().x == doctest::Approx(2.5f));
		CHECK(loaded.getOffset().y == doctest::Approx(0.2f));

		// Test CBPerMaterial conversion
		CBPerMaterial cb = loaded.getBufferData();
		CHECK(cb.roughnessFactor == doctest::Approx(0.35f));
		CHECK(cb.metallicFactor == doctest::Approx(0.95f));
		CHECK(cb.normalScale == doctest::Approx(1.2f));
		CHECK(cb.alphaCutoff == doctest::Approx(0.5f));
		CHECK((cb.materialFlags & DF_MAT_FLAG_ORM_PACKED) != 0);
		CHECK((cb.materialFlags & DF_MAT_FLAG_FLIP_NORMAL_Y) != 0);
	}

	TEST_CASE("PBR.CSM: 4-Cascade Practical Splits and Sphere-Fit Stability")
	{
		const float nearZ = 0.1f;
		const float farZ = 80.0f;
		float splits[5] = { nearZ, 0.0f, 0.0f, 0.0f, farZ };

		const float lambda = 0.75f;
		for (int i = 1; i <= 4; ++i)
		{
			float p = static_cast<float>(i) / 4.0f;
			float zLog = nearZ * std::pow(farZ / nearZ, p);
			float zUni = nearZ + (farZ - nearZ) * p;
			splits[i] = lambda * zLog + (1.0f - lambda) * zUni;
		}

		// Verify strict monotonicity
		CHECK(splits[0] < splits[1]);
		CHECK(splits[1] < splits[2]);
		CHECK(splits[2] < splits[3]);
		CHECK(splits[3] <= splits[4]);

		// Cascade 0 must be near camera for high resolution close-up shadows
		CHECK(splits[1] < 6.0f);
		CHECK(splits[4] == doctest::Approx(farZ));

		// Verify 10% blend band thickness is positive and finite
		for (int i = 0; i < 3; ++i)
		{
			float blendBand = (splits[i + 1] - splits[i]) * 0.10f;
			CHECK(blendBand > 0.0f);
		}
	}

	TEST_CASE("PBR.SH: Constant Color Sky Irradiance Invariance")
	{
		// Constant white sky (radiance = 1.0 in all directions)
		// Projected into L2 Spherical Harmonics
		auto evalSHBasis = [](const Vector3& dir, float outY[9]) {
			outY[0] = 0.282095f;
			outY[1] = 0.488603f * dir.y;
			outY[2] = 0.488603f * dir.z;
			outY[3] = 0.488603f * dir.x;
			outY[4] = 1.092548f * dir.x * dir.y;
			outY[5] = 1.092548f * dir.y * dir.z;
			outY[6] = 0.315392f * (3.0f * dir.z * dir.z - 1.0f);
			outY[7] = 1.092548f * dir.x * dir.z;
			outY[8] = 0.546274f * (dir.x * dir.x - dir.y * dir.y);
		};

		static const Vector3 cubeDirs[6] = {
			Vector3( 1.0f,  0.0f,  0.0f), Vector3(-1.0f,  0.0f,  0.0f),
			Vector3( 0.0f,  1.0f,  0.0f), Vector3( 0.0f, -1.0f,  0.0f),
			Vector3( 0.0f,  0.0f,  1.0f), Vector3( 0.0f,  0.0f, -1.0f)
		};
		const float cubeWeight = (4.0f * 3.14159265f) / 6.0f;

		float coeffs[9] = {};
		for (int i = 0; i < 6; ++i)
		{
			float Y[9];
			evalSHBasis(cubeDirs[i], Y);
			for (int k = 0; k < 9; ++k)
			{
				coeffs[k] += 1.0f * Y[k] * cubeWeight;
			}
		}

		// Higher order moments must be 0 for constant isotropic sky
		for (int k = 1; k < 9; ++k)
		{
			CHECK(std::abs(coeffs[k]) < 0.05f);
		}

		// L00 coefficient must integrate to 2 * sqrt(pi)
		float expectedL00 = 2.0f * std::sqrt(3.14159265f);
		CHECK(coeffs[0] == doctest::Approx(expectedL00).epsilon(0.05f));
	}

	TEST_CASE("PBR.BRDF: Split-Sum GGX LUT Bounds and Edge Behavior")
	{
		// Van der Corput + Hammersley
		auto RadicalInverse_VdC = [](uint32_t bits) {
			bits = (bits << 16u) | (bits >> 16u);
			bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
			bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
			bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
			bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
			return static_cast<float>(bits) * 2.3283064365386963e-10f;
		};

		auto IntegrateBRDF = [&](float NoV, float roughness) {
			Vector3 V(std::sqrt(std::max(0.0f, 1.0f - NoV * NoV)), 0.0f, NoV);
			Vector3 N(0.0f, 0.0f, 1.0f);
			float A = 0.0f, B = 0.0f;
			const uint32_t kNumSamples = 256;
			for (uint32_t i = 0; i < kNumSamples; ++i)
			{
				Vector2 Xi(static_cast<float>(i) / static_cast<float>(kNumSamples), RadicalInverse_VdC(i));
				float a = roughness * roughness;
				float phi = 2.0f * 3.14159265f * Xi.x;
				float cosTheta = std::sqrt((1.0f - Xi.y) / (1.0f + (a * a - 1.0f) * Xi.y));
				float sinTheta = std::sqrt(std::max(0.0f, 1.0f - cosTheta * cosTheta));
				Vector3 H(std::cos(phi) * sinTheta, std::sin(phi) * sinTheta, cosTheta);
				Vector3 L = H * (2.0f * V.Dot(H)) - V;

				float NoL = std::max(L.z, 0.0f);
				float NoH = std::max(H.z, 0.0f);
				float VoH = std::max(V.Dot(H), 0.0f);
				if (NoL > 0.0f)
				{
					float k = (roughness * roughness) / 2.0f;
					float G_V = NoV / (NoV * (1.0f - k) + k);
					float G_L = NoL / (NoL * (1.0f - k) + k);
					float G = G_V * G_L;
					float G_Vis = (G * VoH) / (NoH * NoV);
					float Fc = std::pow(1.0f - VoH, 5.0f);
					A += (1.0f - Fc) * G_Vis;
					B += Fc * G_Vis;
				}
			}
			return Vector2(A / static_cast<float>(kNumSamples), B / static_cast<float>(kNumSamples));
		};

		// 1. Normal incidence, zero roughness: scale approx 1.0, bias approx 0.0
		Vector2 perfectMirror = IntegrateBRDF(1.0f, 0.01f);
		CHECK(perfectMirror.x == doctest::Approx(1.0f).epsilon(0.1f));
		CHECK(perfectMirror.y < 0.1f);

		// 2. All values in [0, 1] range across entire domain
		for (float r = 0.1f; r <= 1.0f; r += 0.3f)
		{
			for (float nov = 0.1f; nov <= 1.0f; nov += 0.3f)
			{
				Vector2 val = IntegrateBRDF(nov, r);
				CHECK(val.x >= 0.0f);
				CHECK(val.x <= 1.05f);
				CHECK(val.y >= 0.0f);
				CHECK(val.y <= 1.05f);
			}
		}
	}
}
