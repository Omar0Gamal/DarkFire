#include "Templates/GraphicsTest3D/Source/BenchmarkAllMilestones.h"
#include "Engine/Core/Scene/NestedPrefabSystem.h"
#include "Engine/Core/Serialization/SceneSerializer.h"
#include "Engine/Renderer/SplineMeshExtruder.h"
#include "Engine/Renderer/TerrainSculptor.h"
#include "Engine/Renderer/FoliagePainter.h"
#include "Engine/Core/Profiling/Profiler.h"
#include "Engine/RHI/Null/NullRHI.h"
#include <cmath>

namespace GraphicsTest3D
{
	BenchmarkAllMilestones::BenchmarkAllMilestones()
	{
		m_bonePalette.resize(4, df::Matrix4x4());
		m_trailPoints = {df::Vector3(0.0f, 0.0f, 0.0f), df::Vector3(0.0f, 1.0f, 1.0f), df::Vector3(0.0f, 2.0f, 2.0f),
			df::Vector3(0.0f, 3.0f, 3.0f)};
		m_ribbonVertices.reserve(32);
		m_ribbonIndices.reserve(64);
		m_cachedCodepoints.reserve(64);
	}

	void BenchmarkAllMilestones::init(df::Scene& scene, df::rhi::IRHIDevice* device)
	{
		static df::rhi::NullRHIDevice s_fallbackDevice;
		df::rhi::IRHIDevice& effectiveDevice = device ? *device : s_fallbackDevice;

		initMilestonesEarly(scene, effectiveDevice);
		initMilestonesMid(scene, effectiveDevice);
		initMilestonesLate(scene, effectiveDevice);

		m_initialized = true;
	}

	void BenchmarkAllMilestones::update(df::Scene& scene, float dt, const df::Vector3& cameraPos)
	{
		DF_PROFILE_SCOPE("BenchmarkAllMilestones::update");
		if (!m_initialized)
		{
			return;
		}

		updateMilestonesEarly(scene, dt, cameraPos);
		updateMilestonesMid(scene, dt, cameraPos);
		updateMilestonesLate(scene, dt, cameraPos);
	}

	void BenchmarkAllMilestones::renderUI(df::rhi::IDeviceContext* ctx, uint32_t screenWidth, uint32_t screenHeight)
	{
		renderMilestonesUI(ctx, screenWidth, screenHeight);
	}

	void BenchmarkAllMilestones::initMilestonesLate(df::Scene& scene, df::rhi::IRHIDevice& device)
	{
		DF_PROFILE_SCOPE("BenchmarkAllMilestones::initMilestonesLate");

		// M9: Input Actions & Nested Prefabs
		initInputAndPrefabs(scene);

		// M10: Texture Streamer, Animation Rig, KCC & Particles
		initStreamingAnimationAndParticles(scene, device);

		// M11: UI Canvas, Batcher, Font, Localization & Focus Navigator
		initUi(device);
	}

	// Input actions and axes, plus a nested prefab instantiated with a position override.
	void BenchmarkAllMilestones::initInputAndPrefabs(df::Scene& scene)
	{
		df::platform::ActionBindingDesc f1Desc{};
		f1Desc.key = df::platform::KeyCode::F1;
		m_inputMap.addAction("SwitchScene", f1Desc);

		df::platform::ActionBindingDesc f5Desc{};
		f5Desc.key = df::platform::KeyCode::F5;
		m_inputMap.addAction("ToggleRenderPath", f5Desc);

		df::platform::ActionBindingDesc f9Desc{};
		f9Desc.key = df::platform::KeyCode::F9;
		m_inputMap.addAction("CycleEnvironment", f9Desc);

		df::platform::ActionBindingDesc jumpDesc{};
		jumpDesc.key = df::platform::KeyCode::Space;
		jumpDesc.gamepadBtn = df::platform::GamepadButton::A;
		m_inputMap.addAction("Jump", jumpDesc);

		df::platform::AxisBindingDesc fwdDesc{};
		fwdDesc.positiveKey = df::platform::KeyCode::W;
		fwdDesc.negativeKey = df::platform::KeyCode::S;
		fwdDesc.deadzone = 0.1f;
		fwdDesc.sensitivity = 1.0f;
		m_inputMap.addAxis("MoveForward", fwdDesc);

		df::platform::AxisBindingDesc rightDesc{};
		rightDesc.positiveKey = df::platform::KeyCode::D;
		rightDesc.negativeKey = df::platform::KeyCode::A;
		rightDesc.deadzone = 0.1f;
		rightDesc.sensitivity = 1.0f;
		m_inputMap.addAxis("MoveRight", rightDesc);

		df::platform::Composite2DAxisBindingDesc wasd2D{};
		wasd2D.upKey = df::platform::KeyCode::W;
		wasd2D.downKey = df::platform::KeyCode::S;
		wasd2D.leftKey = df::platform::KeyCode::A;
		wasd2D.rightKey = df::platform::KeyCode::D;
		wasd2D.deadzone = 0.15f;
		m_inputMap.addComposite2DAxis("Move2D", wasd2D);

		df::AssetGuid prefabGuid(9001);
		df::Scene tempScene;
		auto rootEnt = tempScene.createEntity("PrefabPedestal");
		rootEnt.getTransform().position = df::Vector3(0.0f, 0.5f, 0.0f);
		auto childEnt = tempScene.createEntity("PrefabLantern");
		childEnt.setParent(rootEnt);
		childEnt.getTransform().position = df::Vector3(0.0f, 1.8f, 0.0f);

		df::SceneSerializer serializer(&tempScene);
		df::NestedPrefabSystem::registerPrefabTemplate(prefabGuid, serializer.serializeToString());

		df::PrefabOverrideMap overrides;
		overrides.setOverride(rootEnt.getUUID(), "TransformComponent", "position", "[0.0, 0.8, -5.0]");

		auto res = df::NestedPrefabSystem::instantiatePrefab(scene, prefabGuid, &overrides);
		if (res.isOk())
		{
			m_prefabInstance = res.value();
		}
	}

	// Texture streaming requests, a two-bone rig, the kinematic character, GPU particles and the editor tools (spline,
	// sculpt, foliage) exercised once.
	void BenchmarkAllMilestones::initStreamingAnimationAndParticles(df::Scene& scene, df::rhi::IRHIDevice& device)
	{
		m_textureStreamer = std::make_unique<df::renderer::TextureStreamer>(device, 1024 * 1024);
		m_textureStreamer->requestMipResidency("Assets/Models/Sponza/Lion_Albedo.dds", 0, 10.0f,
			df::Vector3(0.0f, 0.0f, 0.0f), 256 * 1024);
		m_textureStreamer->requestMipResidency("Assets/Textures/05-18_Day_D.dds", 0, 8.0f,
			df::Vector3(0.0f, 10.0f, 0.0f), 512 * 1024);

		uint32_t root = m_skeleton.addBone("Root", -1, df::Matrix4x4::CreateTranslation(0.0f, 0.0f, 0.0f));
		uint32_t spine =
			m_skeleton.addBone("Spine", static_cast<int32_t>(root), df::Matrix4x4::CreateTranslation(0.0f, 1.0f, 0.0f));
		(void)spine;

		auto idleClip = std::make_shared<df::renderer::AnimationClip>("Idle", 2.0f);
		idleClip->addPositionKey(0, 0.0f, df::Vector3(0.0f, 0.0f, 0.0f));
		idleClip->addPositionKey(0, 2.0f, df::Vector3(0.0f, 0.0f, 0.0f));
		m_animStateMachine.addState({"Idle", idleClip, true, 1.0f});
		m_animStateMachine.setState("Idle", 0.0f);
		m_bonePalette.resize(m_skeleton.getBoneCount(), df::Matrix4x4());

		m_characterEntity = scene.createEntity("BenchmarkKinematicCharacter");
		m_characterEntity.getTransform().position = df::Vector3(-10.0f, 1.5f, 0.0f);
		df::physics::CharacterControllerParams params{};
		params.radius = 0.4f;
		params.height = 1.8f;
		params.stepHeight = 0.35f;
		m_characterController.setParams(params);

		m_gpuParticles = std::make_unique<df::renderer::GpuParticleSimulator>(device, *m_shaderLib, 1024);
		m_particleParams.maxParticles = 1024;
		m_particleParams.emissionRate = 200.0f;
		m_particleParams.lifetime = 2.5f;

		m_trailPoints = {df::Vector3(0.0f, 0.0f, 0.0f), df::Vector3(1.0f, 1.0f, 1.0f)};
		m_ribbonVertices.reserve(32);
		m_ribbonIndices.reserve(64);
		m_cachedCodepoints.reserve(128);

		auto circle = df::renderer::SplineCrossSection::createCircle(0.3f, 6);
		std::vector<df::Vector3> pts = {df::Vector3(0.0f, 0.0f, 0.0f), df::Vector3(0.0f, 1.0f, 2.0f)};
		auto splineMesh = df::renderer::SplineMeshExtruder::extrude(pts, circle, false, 4);
		(void)df::renderer::SplineMeshExtruder::generateCollision(splineMesh);

		std::vector<float> heights(16 * 16, 5.0f);
		df::renderer::TerrainBrushSettings brush{};
		brush.radius = 3.0f;
		brush.strength = 2.0f;
		brush.mode = df::renderer::TerrainBrushMode::Raise;
		df::renderer::TerrainSculptor::applyBrush(heights, 16, 16, 1.0f, df::Vector3(0.0f, 0.0f, 0.0f), brush, 1.0f);

		df::renderer::FoliagePaintSettings foliageSettings{};
		foliageSettings.radius = 5.0f;
		(void)df::renderer::FoliagePainter::paintInstances(df::Vector3(0.0f, 0.0f, 0.0f), foliageSettings,
			[](const df::Vector3& pos, df::Vector3& outSurface, df::Vector3& outNormal)
			{
				outSurface = df::Vector3(pos.x, 0.0f, pos.z);
				outNormal = df::Vector3(0.0f, 1.0f, 0.0f);
				return true;
			});
	}

	// UI canvas and batcher, a placeholder MSDF font, localization strings and two linked focus widgets.
	void BenchmarkAllMilestones::initUi(df::rhi::IRHIDevice& device)
	{
		m_uiCanvas.setReferenceResolution(1920, 1080);
		m_uiCanvas.setScaleMode(df::ui::CanvasScaleMode::ScaleWithScreenSize, 0.5f);
		m_uiCanvas.setSafeAreaMargins(0.02f, 0.02f, 0.02f, 0.02f);

		m_uiBatcher = std::make_unique<df::ui::UIBatcher>(device, *m_shaderLib);

		df::rhi::GpuTextureDesc texDesc{};
		texDesc.width = 64;
		texDesc.height = 64;
		texDesc.format = df::rhi::PixelFormat::R8G8B8A8_UNORM;
		texDesc.bindFlags = df::rhi::BufferBindFlags::ShaderResource;
		auto texRes = device.createTexture(texDesc);
		if (texRes.isOk())
		{
			m_dummyTexture = *texRes;
		}

		m_msdfFont = std::make_shared<df::ui::MsdfFont>();
		for (char c = ' '; c <= '~'; ++c)
		{
			df::ui::GlyphMetric gm{};
			gm.codepoint = static_cast<uint32_t>(c);
			gm.advance = 0.6f;
			m_msdfFont->registerGlyph(gm);
		}

		m_localization.setEntry("en-US", "HUD_TITLE", "DarkFire Engine - All Milestones");
		m_localization.setEntry("en-US", "HUD_TELEMETRY", "FPS: {0} | Stream: {1} KB | Grounded: {2}");
		m_localization.setCulture("en-US");

		df::ui::FocusWidget w1{};
		w1.widgetId = 101;
		w1.bounds = df::ui::ComputedRect{50.0f, 50.0f, 200.0f, 40.0f};
		w1.isFocusable = true;
		w1.explicitLinks[static_cast<size_t>(df::ui::NavDirection::Down)] = 102;
		m_focusNavigator.registerWidget(w1);

		df::ui::FocusWidget w2{};
		w2.widgetId = 102;
		w2.bounds = df::ui::ComputedRect{50.0f, 100.0f, 200.0f, 40.0f};
		w2.isFocusable = true;
		w2.explicitLinks[static_cast<size_t>(df::ui::NavDirection::Up)] = 101;
		m_focusNavigator.registerWidget(w2);
	}

	void BenchmarkAllMilestones::updateMilestonesLate(df::Scene& scene, float dt, const df::Vector3& cameraPos)
	{
		DF_PROFILE_SCOPE("BenchmarkAllMilestones::updateMilestonesLate");

		// M9: Input queries
		(void)m_inputMap.isActionPressed("SwitchScene");
		(void)m_inputMap.isActionPressed("Jump");
		(void)m_inputMap.getAxis("MoveForward");
		(void)m_inputMap.getAxis("MoveRight");
		(void)m_inputMap.getComposite2DAxis("Move2D");

		// M10: Texture streaming, Animation & Character Movement
		if (m_textureStreamer)
		{
			m_textureStreamer->update(cameraPos, dt);
		}

		m_animStateMachine.update(dt, m_bonePalette, m_skeleton);

		if (m_characterEntity.isValid())
		{
			const df::Vector3 displacement(0.01f * std::sin(dt), -0.05f, 0.01f * std::cos(dt));
			m_characterController.move(scene, m_physicsWorld, m_characterEntity, displacement, dt);
		}

		if (m_gpuParticles)
		{
			m_gpuParticles->simulateStepCPU(dt, m_particleParams);
			m_trailPoints[0] = cameraPos;
			df::renderer::GpuParticleSimulator::generateRibbonStrip(m_trailPoints, cameraPos, 0.2f, m_ribbonVertices,
				m_ribbonIndices);
		}

		// M11: UI Rect solve, navigation, font & localization
		df::ui::RectTransform rt{};
		rt.anchoredPosition = df::Vector2(20.0f, 20.0f);
		rt.sizeDelta = df::Vector2(400.0f, 120.0f);
		const df::ui::ComputedRect parentRect{0.0f, 0.0f, 1920.0f, 1080.0f};
		(void)m_uiCanvas.solveRect(rt, parentRect);

		(void)m_focusNavigator.navigate(df::ui::NavDirection::Down);
		(void)m_focusNavigator.navigate(df::ui::NavDirection::Up);

		df::ui::MsdfFont::decodeUtf8("DarkFire All Milestones Telemetry", m_cachedCodepoints);
		(void)m_localization.getCulture();
	}

	void BenchmarkAllMilestones::renderMilestonesUI(df::rhi::IDeviceContext* ctx, uint32_t screenWidth,
		uint32_t screenHeight)
	{
		DF_PROFILE_SCOPE("BenchmarkAllMilestones::renderMilestonesUI");
		if (!m_uiBatcher)
		{
			return;
		}

		m_uiBatcher->begin(screenWidth, screenHeight);
		const df::ui::ComputedRect safeRect = m_uiCanvas.getSafeAreaRect(screenWidth, screenHeight);
		m_uiBatcher->pushClipRect(safeRect);

		if (m_dummyTexture)
		{
			df::ui::NineSliceBorder border{8.0f, 8.0f, 8.0f, 8.0f};
			df::ui::ComputedRect panelRect{safeRect.x + 10.0f, safeRect.y + 10.0f, 320.0f, 80.0f};
			m_uiBatcher->drawNineSlice(panelRect, m_dummyTexture, border, df::Color(0.1f, 0.1f, 0.1f, 0.8f), 64, 64);

			df::ui::ComputedRect iconRect{panelRect.x + 12.0f, panelRect.y + 16.0f, 48.0f, 48.0f};
			m_uiBatcher->drawSprite(iconRect, m_dummyTexture, df::Color(0.2f, 0.8f, 1.0f, 1.0f));
		}

		m_uiBatcher->popClipRect();

		if (ctx)
		{
			m_uiBatcher->end(*ctx);
		}
	}
}
