#include "Engine/Renderer/SceneExtractionInternal.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Math/Math.h"

namespace df::renderer::detail
{
	void extractParticles(const entt::registry& registry, RenderScene& outRenderScene)
	{
		// 6. Extract Particles
		auto particleView = registry.view<ParticleEmitterComponent, ParticleRuntimeState>();
		for (auto entity : particleView)
		{
			if (const auto* idComp = registry.try_get<IdentityComponent>(entity))
			{
				if (!idComp->isActive) continue;
			}

			const auto& emitter = particleView.get<ParticleEmitterComponent>(entity);
			const auto& state = particleView.get<ParticleRuntimeState>(entity);

			for (int i = 0; i < state.activeCount; ++i)
			{
				const auto& p = state.particles[i];
				renderer::RenderParticleInstance pi{};
				pi.position = p.position;
				pi.size = p.size;
				pi.color = math::Vector4(p.color.R(), p.color.G(), p.color.B(), p.color.A());
				pi.distanceToCamera = Vector3::Distance(p.position, outRenderScene.camera.position);
				pi.texturePath = emitter.texturePath;
				pi.blendMode = (emitter.blendMode == ParticleBlendMode::Additive) ? renderer::BlendMode::Additive
																				  : renderer::BlendMode::Translucent;
				outRenderScene.particles.push_back(pi);
			}
		}
	}

	void extractTerrain(const entt::registry& registry, RenderScene& outRenderScene)
	{
		// 7. Extract Terrain
		auto terrainView = registry.view<TerrainComponent, WorldTransform>();
		for (auto entity : terrainView)
		{
			if (const auto* idComp = registry.try_get<IdentityComponent>(entity))
			{
				if (!idComp->isActive) continue;
			}

			const auto& comp = terrainView.get<TerrainComponent>(entity);
			const auto& wt = terrainView.get<WorldTransform>(entity);
			renderer::RenderTerrainInstance ti{};
			ti.world = wt.worldMatrix;
			ti.entityId = static_cast<uint32_t>(entity);
			ti.component = comp;
			outRenderScene.terrains.push_back(ti);
		}
	}

	void extractFoliage(const entt::registry& registry, RenderScene& outRenderScene)
	{
		// 8. Extract Foliage
		auto foliageView = registry.view<FoliageComponent, WorldTransform>();
		for (auto entity : foliageView)
		{
			if (const auto* idComp = registry.try_get<IdentityComponent>(entity))
			{
				if (!idComp->isActive) continue;
			}

			const auto& comp = foliageView.get<FoliageComponent>(entity);
			const auto& wt = foliageView.get<WorldTransform>(entity);
			renderer::RenderFoliageInstance fi{};
			fi.world = wt.worldMatrix;
			fi.entityId = static_cast<uint32_t>(entity);
			fi.component = comp;
			outRenderScene.foliage.push_back(fi);
		}
	}

	void extractWater(const entt::registry& registry, RenderScene& outRenderScene)
	{
		// 9. Extract Water
		auto waterView = registry.view<WaterComponent, WorldTransform>();
		for (auto entity : waterView)
		{
			if (const auto* idComp = registry.try_get<IdentityComponent>(entity))
			{
				if (!idComp->isActive) continue;
			}

			const auto& comp = waterView.get<WaterComponent>(entity);
			const auto& wt = waterView.get<WorldTransform>(entity);
			renderer::RenderWaterInstance wi{};
			wi.world = wt.worldMatrix;
			wi.entityId = static_cast<uint32_t>(entity);
			wi.component = comp;
			outRenderScene.waters.push_back(wi);
		}
	}

	void extractDecals(const entt::registry& registry, RenderScene& outRenderScene)
	{
		// 10. Extract Decals
		auto decalView = registry.view<DecalComponent>();
		for (auto entity : decalView)
		{
			if (const auto* idComp = registry.try_get<IdentityComponent>(entity))
			{
				if (!idComp->isActive) continue;
			}

			const auto& decal = decalView.get<DecalComponent>(entity);

			Matrix baseWorld = Matrix::Identity;
			if (const auto* wt = registry.try_get<WorldTransform>(entity))
			{
				baseWorld = wt->worldMatrix;
			}
			else if (const auto* tc = registry.try_get<TransformComponent>(entity))
			{
				baseWorld = tc->getLocalMatrix();
			}

			Matrix world = Matrix::CreateScale(decal.extents) * baseWorld;

			renderer::RenderDecalInstance di{};
			di.world = world;
			di.invWorld = world.Invert();
			di.entityId = static_cast<uint32_t>(entity);
			di.color = math::Vector4(decal.color.R(), decal.color.G(), decal.color.B(), decal.color.A());
			di.albedoTexturePath = decal.albedoTexturePath;
			di.normalTexturePath = decal.normalTexturePath;
			di.normalStrength = decal.normalStrength;
			di.roughness = decal.roughness;
			di.fadeDistance = decal.fadeDistance;

			outRenderScene.decals.push_back(di);
		}
	}
}
