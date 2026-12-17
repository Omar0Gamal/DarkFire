// Live D3D11 graphics validation tests (same suite as TestGbufferAndGI.cpp); skipped by default.
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Entity.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Serialization/SceneSerializer.h"
#include "Engine/Core/Scene/SceneRendererBridge.h"
#include "Engine/RHI/Null/NullRHI.h"
#include "Engine/RHI/RHIFactory.h"
#include "Engine/Renderer/RenderScene.h"
#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Renderer/Validation/GraphicsValidationSuite.h"
#include "Engine/Renderer/RenderPipeline.h"
#include "Engine/Shaders/Shared/Bindings.h"
#include <chrono>
#include <d3d11.h>
#include <DirectXPackedVector.h>

#ifdef _MSC_VER
#pragma warning(disable : 5285)
#endif
#include "doctest/doctest.h"

using namespace Core;
using namespace Core::RHI;
using namespace Core::Renderer;

TEST_SUITE("Phase 3 & Phase 4: G-Buffer, Deferred PBR, Environment IBL, Forward+, Tessellation & Fog")
{
	TEST_CASE("Phase 5: Graphics Validation Suite (PBR, IBL, SSAO, DDGI)" * doctest::skip())
	{
		auto rhi = Core::RHI::CreateRHIDevice(Core::RHI::BackendType::D3D11, false);
		if (!rhi)
		{
			WARN("D3D11 RHI device unavailable in test environment; skipping GPU readback validation suite.");
			return;
		}

		SceneRenderer renderer(*rhi);
		auto report = Core::Renderer::Validation::GraphicsValidationSuite::RunAll(renderer, "artifacts/gfx_validation");
		CHECK(report.results.size() == 6);
		for (const auto& res : report.results)
		{
			INFO(res.testName << " -> " << res.summaryMetrics);
			for (const auto& chk : res.checks)
			{
				INFO(chk.name << " | measured=" << chk.measuredValue << " | expected=" << chk.expectedRange);
				CHECK(chk.passed);
			}
			CHECK(res.passed);
		}
		CHECK(report.allPassed);
	}

	TEST_CASE("Phase 5b: Live D3D11 Sponza DDGI Probe Activity & Timing" * doctest::skip())
	{
		auto rhi = Core::RHI::CreateRHIDevice(Core::RHI::BackendType::D3D11, false);
		if (!rhi)
		{
			WARN("D3D11 unavailable");
			return;
		}
		SceneRenderer renderer(*rhi);
		Scene scene;
		SceneSerializer ser(&scene);
		REQUIRE(ser.deserializeFromFile("Templates/GraphicsTest3D/Scenes/SponzaAtrium.scene"));

		RenderScene rs{};
		ExtractRenderScene(scene, rs);
		rs.environment.enableTAA = false;
		RenderView view{};
		view.width = 1280;
		view.height = 720;

		const GpuMesh& spGpu = renderer.getOrCreateMesh("Assets/Models/Sponza/Sponza.fbx");
		size_t clothTris = 0;
		for (const auto& tri : spGpu.ddgiTriangles)
			if ((tri.flags & 2u) != 0u) ++clothTris;
		DF_LOG_INFO("SponzaDiag", "BVH tris={}, clothTris={}, nodes={}", spGpu.ddgiTriangles.size(), clothTris,
			spGpu.ddgiBvhNodes.size());

		renderer.resetDDGIHistory();
		for (int i = 0; i < 8; ++i) renderer.render(rs, view);

		// Measure steady-state frame time (average over 10 frames)
		auto* ctx = static_cast<ID3D11DeviceContext*>(rhi->getNativeContext());
		if (ctx) ctx->Flush();
		const auto t0 = std::chrono::steady_clock::now();
		for (int i = 0; i < 10; ++i) renderer.render(rs, view);
		if (ctx) ctx->Flush();
		const double msPerFrame =
			std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 10.0;

		// Readback radiance & depth atlas via staging texture
		auto readTex = [&](const std::shared_ptr<IGpuTexture>& tex, std::vector<float>& rgba, uint32_t& w, uint32_t& h)
		{
			auto* dev = static_cast<ID3D11Device*>(rhi->getNativeDevice());
			auto* src = static_cast<ID3D11Texture2D*>(tex->getNativeHandle());
			D3D11_TEXTURE2D_DESC d{};
			src->GetDesc(&d);
			D3D11_TEXTURE2D_DESC sd = d;
			sd.Usage = D3D11_USAGE_STAGING;
			sd.BindFlags = 0;
			sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			sd.MiscFlags = 0;
			ID3D11Texture2D* stg = nullptr;
			if (FAILED(dev->CreateTexture2D(&sd, nullptr, &stg))) return;
			ctx->CopyResource(stg, src);
			D3D11_MAPPED_SUBRESOURCE mp{};
			if (SUCCEEDED(ctx->Map(stg, 0, D3D11_MAP_READ, 0, &mp)))
			{
				w = d.Width;
				h = d.Height;
				rgba.resize(static_cast<size_t>(w) * h * 4u, 0.0f);
				for (uint32_t y = 0; y < h; ++y)
				{
					const uint8_t* row = static_cast<const uint8_t*>(mp.pData) + y * mp.RowPitch;
					for (uint32_t x = 0; x < w; ++x)
					{
						size_t idx = (static_cast<size_t>(y) * w + x) * 4u;
						if (d.Format == DXGI_FORMAT_R16G16B16A16_FLOAT)
						{
							const auto* p = reinterpret_cast<const uint16_t*>(row) + x * 4;
							for (int c = 0; c < 4; ++c)
								rgba[idx + c] = DirectX::PackedVector::XMConvertHalfToFloat(p[c]);
						}
						else if (d.Format == DXGI_FORMAT_R16G16_FLOAT)
						{
							const auto* p = reinterpret_cast<const uint16_t*>(row) + x * 2;
							rgba[idx + 0] = DirectX::PackedVector::XMConvertHalfToFloat(p[0]);
							rgba[idx + 1] = DirectX::PackedVector::XMConvertHalfToFloat(p[1]);
						}
					}
				}
				ctx->Unmap(stg, 0);
			}
			stg->Release();
		};

		std::vector<float> rad, dep;
		uint32_t rw = 0, rh = 0, dw = 0, dh = 0;
		readTex(renderer.getDDGIRadianceAtlas(), rad, rw, rh);
		readTex(renderer.getDDGIDepthAtlas(), dep, dw, dh);

		uint32_t radActive = 0, radLit = 0, depActive = 0;
		double radSum = 0.0;
		const uint32_t cx = static_cast<uint32_t>(rs.environment.ddgiProbeCounts.x);
		const uint32_t cy = static_cast<uint32_t>(rs.environment.ddgiProbeCounts.y);
		const uint32_t cz = static_cast<uint32_t>(rs.environment.ddgiProbeCounts.z);
		const uint32_t totalProbes = cx * cy * cz;
		for (uint32_t p = 0; p < totalProbes; ++p)
		{
			uint32_t tx = (p % 32u) * 8u + 4u, ty = (p / 32u) * 8u + 4u;
			size_t ridx = (static_cast<size_t>(ty) * rw + tx) * 4u;
			float a = rad[ridx + 3], lum = (rad[ridx] + rad[ridx + 1] + rad[ridx + 2]) / 3.0f;
			if (a > 0.5f)
			{
				++radActive;
				radSum += lum;
				if (lum > 0.01f) ++radLit;
			}
			uint32_t dtx = (p % 32u) * 16u + 8u, dty = (p / 32u) * 16u + 8u;
			if (dep[(static_cast<size_t>(dty) * dw + dtx) * 4u] > 0.0005f) ++depActive;
		}
		DF_LOG_INFO("SponzaDiag", "ms/frame={:.2f} total={} radActive={} radLit={} depActive={} meanActiveLum={:.4f}",
			msPerFrame, totalProbes, radActive, radLit, depActive, radActive ? (radSum / radActive) : 0.0);
		CHECK(clothTris > 0u);
		CHECK(radActive > 200u);
		CHECK(radLit > 100u);
		CHECK(depActive > 200u);
	}
}
