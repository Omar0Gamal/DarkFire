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
	df::rhi::NullRHIDevice nullDevice;
	df::editor::CommandHistory history;
	df::editor::MaterialEditorController controller(&nullDevice, nullptr, &history);

	auto mat = std::make_shared<df::renderer::Material>("TestPbrMat");
	controller.setTargetMaterial(mat);
	CHECK_FALSE(controller.isDirty());

	SUBCASE("Live PBR Property Mutations & Dirty State")
	{
		controller.setBaseColor(df::Vector4(0.8f, 0.2f, 0.1f, 1.0f));
		CHECK(controller.isDirty());
		CHECK(controller.getBaseColor().x == doctest::Approx(0.8f));

		controller.setRoughness(0.25f);
		CHECK(controller.getRoughness() == doctest::Approx(0.25f));

		controller.setMetallic(0.9f);
		CHECK(controller.getMetallic() == doctest::Approx(0.9f));

		controller.setNormalStrength(1.5f);
		CHECK(controller.getNormalStrength() == doctest::Approx(1.5f));

		controller.setEmissiveColor(df::Vector3(1.0f, 0.5f, 0.0f));
		controller.setEmissiveIntensity(3.0f);
		CHECK(controller.getEmissiveIntensity() == doctest::Approx(3.0f));

		controller.setAlphaCutoff(0.33f);
		CHECK(controller.getAlphaCutoff() == doctest::Approx(0.33f));

		controller.setAoMultiplier(0.7f);
		CHECK(controller.getAoMultiplier() == doctest::Approx(0.7f));

		controller.setPermutationFlags(
			df::renderer::ShaderPermutationFlags::HasAlbedoMap | df::renderer::ShaderPermutationFlags::Clearcoat);
		CHECK(df::renderer::hasFlag(controller.getPermutationFlags(), df::renderer::ShaderPermutationFlags::Clearcoat));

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
		df::editor::MaterialEditorController headlessController(nullptr, nullptr, nullptr);
		headlessController.setTargetMaterial(mat);
		CHECK(headlessController.getPreviewTexture() == nullptr);
		headlessController.updatePreview(0.016f); // Must not crash

		controller.getPreviewState().geometry = df::editor::PreviewGeometryType::RoundedCube;
		CHECK(controller.getPreviewState().geometry == df::editor::PreviewGeometryType::RoundedCube);
	}
}

TEST_CASE("M9.2: Recursive / Nested Prefabs (NestedPrefabSystem)")
{
	df::NestedPrefabSystem::clearPrefabTemplates();
	df::NestedPrefabSystem::clearDependencies();

	df::AssetGuid prefabA(1001);
	df::AssetGuid prefabB(1002);
	df::AssetGuid prefabC(1003);
	df::AssetGuid prefabD(1004);

	SUBCASE("DAG Cycle Detection")
	{
		CHECK(df::NestedPrefabSystem::wouldCreateCycle(prefabA, prefabA));

		df::NestedPrefabSystem::registerNestedDependency(prefabA, prefabB);
		CHECK(df::NestedPrefabSystem::wouldCreateCycle(prefabB, prefabA));
		CHECK_FALSE(df::NestedPrefabSystem::wouldCreateCycle(prefabA, prefabC));

		df::NestedPrefabSystem::registerNestedDependency(prefabB, prefabC);
		CHECK(df::NestedPrefabSystem::wouldCreateCycle(prefabC, prefabA));
		CHECK_FALSE(df::NestedPrefabSystem::wouldCreateCycle(prefabA, prefabD));
	}

	SUBCASE("Instantiation & Granular Property Overrides")
	{
		df::Scene templateScene;
		auto tEnt = templateScene.createEntity("PrefabRoot");
		tEnt.getTransform().position = df::Vector3(0.0f, 0.0f, 0.0f);
		df::SceneSerializer ser(&templateScene);
		std::string jsonStr = ser.serializeToString();
		df::NestedPrefabSystem::registerPrefabTemplate(prefabA, jsonStr);

		df::Scene activeScene;
		df::PrefabOverrideMap overrides;
		overrides.setOverride(tEnt.getUUID(), "TransformComponent", "position", "[10.0, 5.0, -2.0]");

		auto res = df::NestedPrefabSystem::instantiatePrefab(activeScene, prefabA, &overrides);
		REQUIRE(res.isOk());

		df::Entity instance = res.value();
		REQUIRE(instance.isValid());
		CHECK(instance.hasComponent<df::PrefabComponent>());
		CHECK(instance.getTransform().position.x == doctest::Approx(10.0f));
		CHECK(instance.getTransform().position.y == doctest::Approx(5.0f));
		CHECK(instance.getTransform().position.z == doctest::Approx(-2.0f));

		auto extracted = df::NestedPrefabSystem::extractOverrides(activeScene, instance, prefabA);
		CHECK(extracted.hasOverride(tEnt.getUUID(), "TransformComponent", "position"));

		CHECK(df::NestedPrefabSystem::propagatePrefabChanges(activeScene, prefabA));
		CHECK(instance.getTransform().position.x == doctest::Approx(10.0f));
	}
}

TEST_CASE("M9.3: Universal Typed Asset Drag-and-Drop & Viewport Ergonomics")
{
	SUBCASE("Typed Asset Drag-Drop Payload Acceptance & Rejection")
	{
		df::AssetGuid texGuid(555);
		df::editor::AssetDragDropValidator::simulateBeginDrag(df::AssetType::Texture, texGuid, "Textures/Albedo.png");
		CHECK(df::editor::AssetDragDropValidator::isSimulatingDrag());

		df::AssetGuid outGuid;
		std::string outPath;
		CHECK_FALSE(df::editor::AssetDragDropValidator::acceptDrop(df::AssetType::Mesh, outGuid, outPath));
		CHECK(df::editor::AssetDragDropValidator::acceptDrop(df::AssetType::Texture, outGuid, outPath));
		CHECK(outGuid == texGuid);
		CHECK(outPath == "Textures/Albedo.png");

		df::editor::AssetDragDropValidator::simulateEndDrag();
		CHECK_FALSE(df::editor::AssetDragDropValidator::isSimulatingDrag());
	}

	SUBCASE("SelectionContext Multi-Selection, Locking & Visibility")
	{
		df::Scene scene;
		auto e1 = scene.createEntity("E1");
		auto e2 = scene.createEntity("E2");
		auto e3 = scene.createEntity("E3");

		df::editor::SelectionContext sel;
		sel.selectRange({e1, e2, e3});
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
		df::Scene scene;
		auto c1 = scene.createEntity("Child1");
		c1.getTransform().position = df::Vector3(0.0f, 0.0f, 0.0f);
		auto c2 = scene.createEntity("Child2");
		c2.getTransform().position = df::Vector3(10.0f, 0.0f, 0.0f);

		df::editor::CommandHistory history;
		auto groupCmd =
			std::make_unique<df::editor::GroupEntitiesCommand>(&scene, std::vector<df::Entity>{c1, c2}, "GroupParent");
		auto* cmdPtr = groupCmd.get();
		history.execute(std::move(groupCmd));

		df::Entity groupEnt = cmdPtr->getGroupEntity();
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
		df::Vector3 center(0.0f, 2.0f, 0.0f);
		df::Vector3 extents(1.0f, 1.0f, 1.0f);
		df::Vector3 forward(0.0f, 0.0f, 1.0f);
		float fov = 60.0f;

		df::Vector3 pos =
			df::editor::SceneViewportPanel::computeSelectionFramingPosition(center, extents, fov, forward);
		CHECK(pos.z < center.z);

		df::editor::SceneViewportPanel panel;
		CHECK_FALSE(panel.isPIEEjected());
		panel.togglePIEEject();
		CHECK(panel.isPIEEjected());
	}
}

TEST_CASE("M9.4: Data-Driven InputActionMap & Zero-Allocation Queries")
{
	df::platform::Input::init();
	auto actionMap = std::make_shared<df::platform::InputActionMap>();

	df::platform::ActionBindingDesc jumpDesc{};
	jumpDesc.key = df::platform::KeyCode::Space;
	jumpDesc.gamepadBtn = df::platform::GamepadButton::A;
	actionMap->addAction("Jump", jumpDesc);

	df::platform::ActionBindingDesc saveChordDesc{};
	saveChordDesc.key = df::platform::KeyCode::S;
	saveChordDesc.modifiers = df::platform::InputModifierFlags::Ctrl;
	actionMap->addAction("Save", saveChordDesc);

	df::platform::AxisBindingDesc moveFwdDesc{};
	moveFwdDesc.positiveKey = df::platform::KeyCode::W;
	moveFwdDesc.negativeKey = df::platform::KeyCode::S;
	moveFwdDesc.deadzone = 0.1f;
	moveFwdDesc.sensitivity = 1.0f;
	moveFwdDesc.exponent = 2.0f;
	actionMap->addAxis("MoveForward", moveFwdDesc);

	df::platform::Composite2DAxisBindingDesc wasdDesc{};
	wasdDesc.upKey = df::platform::KeyCode::W;
	wasdDesc.downKey = df::platform::KeyCode::S;
	wasdDesc.leftKey = df::platform::KeyCode::A;
	wasdDesc.rightKey = df::platform::KeyCode::D;
	actionMap->addComposite2DAxis("Move2D", wasdDesc);

	df::platform::Input::setActionMap(actionMap);

	SUBCASE("Action and Axis Query Responses")
	{
		CHECK_FALSE(df::platform::Input::isActionPressed("Jump"));
		df::platform::Input::onKeyDown(df::platform::KeyCode::Space);
		CHECK(df::platform::Input::isActionPressed("Jump"));
		df::platform::Input::onKeyUp(df::platform::KeyCode::Space);
		CHECK_FALSE(df::platform::Input::isActionPressed("Jump"));

		df::platform::Input::onKeyDown(df::platform::KeyCode::S);
		CHECK_FALSE(df::platform::Input::isActionPressed("Save"));
		df::platform::Input::onKeyDown(df::platform::KeyCode::LeftControl);
		CHECK(df::platform::Input::isActionPressed("Save"));
		df::platform::Input::onKeyUp(df::platform::KeyCode::LeftControl);
		df::platform::Input::onKeyUp(df::platform::KeyCode::S);

		df::platform::Input::onKeyDown(df::platform::KeyCode::W);
		CHECK(df::platform::Input::getAxis("MoveForward") > 0.0f);
		auto vec = df::platform::Input::getComposite2DAxis("Move2D");
		CHECK(vec.y > 0.0f);
		df::platform::Input::onKeyUp(df::platform::KeyCode::W);
	}

	SUBCASE("Steady-State Zero-Allocation Guarantee (ScopedZeroHeapScope)")
	{
		// Warmup invocation
		df::platform::Input::isActionPressed("Jump");
		df::platform::Input::getAxis("MoveForward");
		df::platform::Input::getComposite2DAxis("Move2D");

		for (int frame = 0; frame < 10; ++frame)
		{
			df::ScopedZeroHeapScope zeroHeap(false);
			bool act = df::platform::Input::isActionPressed("Jump");
			(void)act;
			bool justAct = df::platform::Input::isActionJustPressed("Jump");
			(void)justAct;
			float axis = df::platform::Input::getAxis("MoveForward");
			(void)axis;
			df::Vector2 axis2D = df::platform::Input::getComposite2DAxis("Move2D");
			(void)axis2D;

			CHECK_MESSAGE(zeroHeap.getAllocationDelta() == 0,
				"InputActionMap queries allocated on the heap in steady state!");
		}
	}

	SUBCASE("JSON Serialization and Deserialization")
	{
		std::filesystem::path tempPath = "Build/Temp/TestInputMap.dfinput";
		CHECK(actionMap->serializeJson(tempPath));

		df::platform::InputActionMap loadedMap;
		CHECK(loadedMap.deserializeJson(tempPath));

		std::error_code ec;
		std::filesystem::remove(tempPath, ec);
	}
}
