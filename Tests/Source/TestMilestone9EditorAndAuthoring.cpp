#include <doctest/doctest.h>
#include "Editor/Panels/MaterialEditorController.h"
#include "Editor/Panels/MaterialEditorController.cpp"
#include "Editor/UI/AssetDragDropValidator.cpp"
#include "Editor/Commands/CommandHistory.h"
#include "Editor/Commands/EntityCommands.h"
#include "Editor/SelectionContext.h"
#include "Editor/Viewport/SceneViewportPanel.h"
#include "Editor/UI/AssetDragDropValidator.h"
#include "Engine/Core/Scene/NestedPrefabSystem.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Serialization/SceneSerializer.h"
#include "Engine/Platform/Input.h"
#include "Engine/Platform/InputActionMap.h"
#include "Engine/Core/Memory/MemoryTracker.h"
#include "Engine/RHI/Null/NullRHI.h"
#include <filesystem>

TEST_CASE("M9.1: Material Editor Controller & Live Instance Preview")
{
	Core::RHI::NullRHIDevice nullDevice;
	Editor::CommandHistory history;
	Editor::MaterialEditorController controller(&nullDevice, nullptr, &history);

	auto mat = std::make_shared<Core::Renderer::Material>("TestPbrMat");
	controller.setTargetMaterial(mat);
	CHECK_FALSE(controller.isDirty());

	SUBCASE("Live PBR Property Mutations & Dirty State")
	{
		controller.setBaseColor(Core::Vector4(0.8f, 0.2f, 0.1f, 1.0f));
		CHECK(controller.isDirty());
		CHECK(controller.getBaseColor().x == doctest::Approx(0.8f));

		controller.setRoughness(0.25f);
		CHECK(controller.getRoughness() == doctest::Approx(0.25f));

		controller.setMetallic(0.9f);
		CHECK(controller.getMetallic() == doctest::Approx(0.9f));

		controller.setNormalStrength(1.5f);
		CHECK(controller.getNormalStrength() == doctest::Approx(1.5f));

		controller.setEmissiveColor(Core::Vector3(1.0f, 0.5f, 0.0f));
		controller.setEmissiveIntensity(3.0f);
		CHECK(controller.getEmissiveIntensity() == doctest::Approx(3.0f));

		controller.setAlphaCutoff(0.33f);
		CHECK(controller.getAlphaCutoff() == doctest::Approx(0.33f));

		controller.setAoMultiplier(0.7f);
		CHECK(controller.getAoMultiplier() == doctest::Approx(0.7f));

		controller.setPermutationFlags(Core::Renderer::ShaderPermutationFlags::HasAlbedoMap |
		                               Core::Renderer::ShaderPermutationFlags::Clearcoat);
		CHECK(Core::Renderer::hasFlag(controller.getPermutationFlags(), Core::Renderer::ShaderPermutationFlags::Clearcoat));

		controller.saveMaterial();
		CHECK_FALSE(controller.isDirty());

		controller.setRoughness(0.95f);
		CHECK(controller.isDirty());
		controller.revertChanges();
		CHECK_FALSE(controller.isDirty());
		CHECK(controller.getRoughness() == doctest::Approx(0.25f));
	}

	SUBCASE("Undo and Redo with CommandHistory")
	{
		controller.setRoughness(0.1f);
		CHECK(controller.getRoughness() == doctest::Approx(0.1f));
		CHECK(history.canUndo());

		history.undo();
		CHECK(controller.getRoughness() == doctest::Approx(0.5f));

		history.redo();
		CHECK(controller.getRoughness() == doctest::Approx(0.1f));
	}

	SUBCASE("Preview Geometry & Null Safety")
	{
		Editor::MaterialEditorController headlessController(nullptr, nullptr, nullptr);
		headlessController.setTargetMaterial(mat);
		CHECK(headlessController.getPreviewTexture() == nullptr);
		headlessController.updatePreview(0.016f); // Must not crash

		controller.getPreviewState().geometry = Editor::PreviewGeometryType::RoundedCube;
		CHECK(controller.getPreviewState().geometry == Editor::PreviewGeometryType::RoundedCube);
	}
}

TEST_CASE("M9.2: Recursive / Nested Prefabs (NestedPrefabSystem)")
{
	Core::NestedPrefabSystem::clearPrefabTemplates();
	Core::NestedPrefabSystem::clearDependencies();

	Core::AssetGuid prefabA(1001);
	Core::AssetGuid prefabB(1002);
	Core::AssetGuid prefabC(1003);
	Core::AssetGuid prefabD(1004);

	SUBCASE("DAG Cycle Detection")
	{
		CHECK(Core::NestedPrefabSystem::wouldCreateCycle(prefabA, prefabA));

		Core::NestedPrefabSystem::registerNestedDependency(prefabA, prefabB);
		CHECK(Core::NestedPrefabSystem::wouldCreateCycle(prefabB, prefabA));
		CHECK_FALSE(Core::NestedPrefabSystem::wouldCreateCycle(prefabA, prefabC));

		Core::NestedPrefabSystem::registerNestedDependency(prefabB, prefabC);
		CHECK(Core::NestedPrefabSystem::wouldCreateCycle(prefabC, prefabA));
		CHECK_FALSE(Core::NestedPrefabSystem::wouldCreateCycle(prefabA, prefabD));
	}

	SUBCASE("Instantiation & Granular Property Overrides")
	{
		Core::Scene templateScene;
		auto tEnt = templateScene.createEntity("PrefabRoot");
		tEnt.getTransform().position = Core::Vector3(0.0f, 0.0f, 0.0f);
		Core::SceneSerializer ser(&templateScene);
		std::string jsonStr = ser.serializeToString();
		Core::NestedPrefabSystem::registerPrefabTemplate(prefabA, jsonStr);

		Core::Scene activeScene;
		Core::PrefabOverrideMap overrides;
		overrides.setOverride(tEnt.getUUID(), "TransformComponent", "position", "[10.0, 5.0, -2.0]");

		auto res = Core::NestedPrefabSystem::instantiatePrefab(activeScene, prefabA, &overrides);
		REQUIRE(res.isOk());

		Core::Entity instance = res.value();
		REQUIRE(instance.isValid());
		CHECK(instance.hasComponent<Core::PrefabComponent>());
		CHECK(instance.getTransform().position.x == doctest::Approx(10.0f));
		CHECK(instance.getTransform().position.y == doctest::Approx(5.0f));
		CHECK(instance.getTransform().position.z == doctest::Approx(-2.0f));

		auto extracted = Core::NestedPrefabSystem::extractOverrides(activeScene, instance, prefabA);
		CHECK(extracted.hasOverride(tEnt.getUUID(), "TransformComponent", "position"));

		CHECK(Core::NestedPrefabSystem::propagatePrefabChanges(activeScene, prefabA));
		CHECK(instance.getTransform().position.x == doctest::Approx(10.0f));
	}
}

TEST_CASE("M9.3: Universal Typed Asset Drag-and-Drop & Viewport Ergonomics")
{
	SUBCASE("Typed Asset Drag-Drop Payload Acceptance & Rejection")
	{
		Core::AssetGuid texGuid(555);
		Editor::AssetDragDropValidator::simulateBeginDrag(Core::AssetType::Texture, texGuid, "Textures/Albedo.png");
		CHECK(Editor::AssetDragDropValidator::isSimulatingDrag());

		Core::AssetGuid outGuid;
		std::string outPath;
		CHECK_FALSE(Editor::AssetDragDropValidator::acceptDrop(Core::AssetType::Mesh, outGuid, outPath));
		CHECK(Editor::AssetDragDropValidator::acceptDrop(Core::AssetType::Texture, outGuid, outPath));
		CHECK(outGuid == texGuid);
		CHECK(outPath == "Textures/Albedo.png");

		Editor::AssetDragDropValidator::simulateEndDrag();
		CHECK_FALSE(Editor::AssetDragDropValidator::isSimulatingDrag());
	}

	SUBCASE("SelectionContext Multi-Selection, Locking & Visibility")
	{
		Core::Scene scene;
		auto e1 = scene.createEntity("E1");
		auto e2 = scene.createEntity("E2");
		auto e3 = scene.createEntity("E3");

		Editor::SelectionContext sel;
		sel.selectRange({ e1, e2, e3 });
		CHECK(sel.getCount() == 3);
		CHECK(sel.isSelected(e1));
		CHECK(sel.isSelected(e2));

		sel.toggleSelection(e2);
		CHECK(sel.getCount() == 2);
		CHECK_FALSE(sel.isSelected(e2));

		sel.setLocked(e3, true);
		CHECK(sel.isLocked(e3));
		sel.select(e3, false);
		CHECK_FALSE(sel.isSelected(e3));

		sel.setVisible(e1, false);
		CHECK_FALSE(sel.isVisible(e1));
		sel.setVisible(e1, true);
		CHECK(sel.isVisible(e1));
	}

	SUBCASE("GroupEntitiesCommand Centroid & Undo/Redo")
	{
		Core::Scene scene;
		auto c1 = scene.createEntity("Child1");
		c1.getTransform().position = Core::Vector3(0.0f, 0.0f, 0.0f);
		auto c2 = scene.createEntity("Child2");
		c2.getTransform().position = Core::Vector3(10.0f, 0.0f, 0.0f);

		Editor::CommandHistory history;
		auto groupCmd = std::make_unique<Editor::GroupEntitiesCommand>(&scene, std::vector<Core::Entity>{ c1, c2 }, "GroupParent");
		auto* cmdPtr = groupCmd.get();
		history.execute(std::move(groupCmd));

		Core::Entity groupEnt = cmdPtr->getGroupEntity();
		REQUIRE(groupEnt.isValid());
		CHECK(groupEnt.getTransform().position.x == doctest::Approx(5.0f));
		CHECK(c1.getParent() == groupEnt);
		CHECK(c2.getParent() == groupEnt);

		history.undo();
		CHECK_FALSE(groupEnt.isValid());
		CHECK_FALSE(c1.getParent().isValid());
		CHECK_FALSE(c2.getParent().isValid());

		history.redo();
		groupEnt = cmdPtr->getGroupEntity();
		CHECK(groupEnt.isValid());
	}

	SUBCASE("Viewport Framing Bounds & PIE Eject")
	{
		Core::Vector3 center(0.0f, 2.0f, 0.0f);
		Core::Vector3 extents(1.0f, 1.0f, 1.0f);
		Core::Vector3 forward(0.0f, 0.0f, 1.0f);
		float fov = 60.0f;

		Core::Vector3 pos = Editor::SceneViewportPanel::computeSelectionFramingPosition(center, extents, fov, forward);
		CHECK(pos.z < center.z);

		Editor::SceneViewportPanel panel;
		CHECK_FALSE(panel.isPIEEjected());
		panel.togglePIEEject();
		CHECK(panel.isPIEEjected());
	}
}

TEST_CASE("M9.4: Data-Driven InputActionMap & Zero-Allocation Queries")
{
	Platform::Input::init();
	auto actionMap = std::make_shared<Platform::InputActionMap>();

	Platform::ActionBindingDesc jumpDesc{};
	jumpDesc.key = Platform::KeyCode::Space;
	jumpDesc.gamepadBtn = Platform::GamepadButton::A;
	actionMap->addAction("Jump", jumpDesc);

	Platform::ActionBindingDesc saveChordDesc{};
	saveChordDesc.key = Platform::KeyCode::S;
	saveChordDesc.modifiers = Platform::InputModifierFlags::Ctrl;
	actionMap->addAction("Save", saveChordDesc);

	Platform::AxisBindingDesc moveFwdDesc{};
	moveFwdDesc.positiveKey = Platform::KeyCode::W;
	moveFwdDesc.negativeKey = Platform::KeyCode::S;
	moveFwdDesc.deadzone = 0.1f;
	moveFwdDesc.sensitivity = 1.0f;
	moveFwdDesc.exponent = 2.0f;
	actionMap->addAxis("MoveForward", moveFwdDesc);

	Platform::Composite2DAxisBindingDesc wasdDesc{};
	wasdDesc.upKey = Platform::KeyCode::W;
	wasdDesc.downKey = Platform::KeyCode::S;
	wasdDesc.leftKey = Platform::KeyCode::A;
	wasdDesc.rightKey = Platform::KeyCode::D;
	actionMap->addComposite2DAxis("Move2D", wasdDesc);

	Platform::Input::setActionMap(actionMap);

	SUBCASE("Action and Axis Query Responses")
	{
		CHECK_FALSE(Platform::Input::isActionPressed("Jump"));
		Platform::Input::onKeyDown(Platform::KeyCode::Space);
		CHECK(Platform::Input::isActionPressed("Jump"));
		Platform::Input::onKeyUp(Platform::KeyCode::Space);
		CHECK_FALSE(Platform::Input::isActionPressed("Jump"));

		Platform::Input::onKeyDown(Platform::KeyCode::S);
		CHECK_FALSE(Platform::Input::isActionPressed("Save"));
		Platform::Input::onKeyDown(Platform::KeyCode::LeftControl);
		CHECK(Platform::Input::isActionPressed("Save"));
		Platform::Input::onKeyUp(Platform::KeyCode::LeftControl);
		Platform::Input::onKeyUp(Platform::KeyCode::S);

		Platform::Input::onKeyDown(Platform::KeyCode::W);
		CHECK(Platform::Input::getAxis("MoveForward") > 0.0f);
		auto vec = Platform::Input::getComposite2DAxis("Move2D");
		CHECK(vec.y > 0.0f);
		Platform::Input::onKeyUp(Platform::KeyCode::W);
	}

	SUBCASE("Steady-State Zero-Allocation Guarantee (ScopedZeroHeapScope)")
	{
		// Warmup invocation
		Platform::Input::isActionPressed("Jump");
		Platform::Input::getAxis("MoveForward");
		Platform::Input::getComposite2DAxis("Move2D");

		for (int frame = 0; frame < 10; ++frame)
		{
			Core::ScopedZeroHeapScope zeroHeap(false);
			bool act = Platform::Input::isActionPressed("Jump");
			(void)act;
			bool justAct = Platform::Input::isActionJustPressed("Jump");
			(void)justAct;
			float axis = Platform::Input::getAxis("MoveForward");
			(void)axis;
			Core::Vector2 axis2D = Platform::Input::getComposite2DAxis("Move2D");
			(void)axis2D;

			CHECK_MESSAGE(zeroHeap.getAllocationDelta() == 0, "InputActionMap queries allocated on the heap in steady state!");
		}
	}

	SUBCASE("JSON Serialization and Deserialization")
	{
		std::filesystem::path tempPath = "Build/Temp/TestInputMap.dfinput";
		CHECK(actionMap->serializeJson(tempPath));

		Platform::InputActionMap loadedMap;
		CHECK(loadedMap.deserializeJson(tempPath));

		std::error_code ec;
		std::filesystem::remove(tempPath, ec);
	}
}
