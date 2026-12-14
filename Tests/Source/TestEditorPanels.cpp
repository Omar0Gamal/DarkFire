#ifdef _MSC_VER
#pragma warning(disable: 5285)
#endif
#include "doctest/doctest.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Entity.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Serialization/SceneSerializer.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Physics/PhysicsWorld.h"
#include "Engine/Renderer/SceneRenderer.h"
#include "Editor/EditorCamera.cpp"
#include "Editor/UI/DockLayout.cpp"
#include "Editor/Commands/ICommand.h"
#include "Editor/Commands/CommandHistory.h"
#include "Editor/Commands/EntityCommands.h"
#include "Editor/SelectionContext.h"
#include "Editor/Clipboard.h"
#include <filesystem>
#include <string>

TEST_SUITE("EditorPanels")
{
	TEST_CASE("EditorCamera - Reversed-Z & Orientation")
	{
		Editor::EditorCamera camera(60.0f, 16.0f / 9.0f, 0.1f, 1000.0f);
		camera.setViewportSize(1920, 1080);

		// Reversed-Z: near plane projects to z = 1.0f, far plane projects to z = 0.0f
		const auto& proj = camera.getProjectionMatrix();
		CHECK(proj._33 < 0.0f); // Negative slope for reversed-z
		CHECK(proj._34 == 1.0f); // LH perspective projection

		// Check camera focus
		Core::Vector3 target(10.0f, 5.0f, 20.0f);
		camera.focusOn(target, 4.0f);

		// Camera should be positioned looking at target
		Core::Vector3 forward = camera.getForward();
		Core::Vector3 camPos = camera.getPosition();
		Core::Vector3 toTarget = target - camPos;
		toTarget.Normalize();

		float dot = forward.Dot(toTarget);
		CHECK(dot > 0.99f); // Forward vector directly points at target
	}

	TEST_CASE("Editor - Raycast Unprojection Reversed-Z")
	{
		Editor::EditorCamera camera(60.0f, 1.0f, 0.1f, 1000.0f);
		camera.setViewportSize(800, 800);

		// Unproject ray at center of viewport (400, 400)
		auto ray = Core::Renderer::SceneRenderer::unprojectRayReversedZ(
			400.0f, 400.0f, 800.0f, 800.0f, camera.getInverseViewProjectionMatrix()
		);

		// Ray direction at viewport center should match camera forward
		Core::Vector3 camForward = camera.getForward();
		float dot = ray.direction.Dot(camForward);
		CHECK(dot > 0.999f);
	}

	TEST_CASE("Editor - Entity Hierarchy & Transform Manipulation")
	{
		Core::Scene scene;

		auto parent = scene.createEntity("ParentNode");
		auto child = scene.createEntity("ChildNode");

		parent.getTransform().position = Core::Vector3(5.0f, 0.0f, 0.0f);
		child.getTransform().position = Core::Vector3(0.0f, 2.0f, 0.0f);

		child.setParent(parent, false);

		scene.updateTransforms();

		// World matrix of child should be parent's position (5, 0, 0) + child's local (0, 2, 0)
		Core::Matrix childWorld = child.getWorldMatrix();
		Core::Vector3 worldPos(childWorld._41, childWorld._42, childWorld._43);

		CHECK(worldPos.x == doctest::Approx(5.0f));
		CHECK(worldPos.y == doctest::Approx(2.0f));
		CHECK(worldPos.z == doctest::Approx(0.0f));

		// Test ImGuizmo inverse transformation math:
		// When child is transformed in world space to (10, 5, 0), local position should become (5, 5, 0)
		Core::Matrix desiredWorld = Core::Math::createTransformTRS(
			Core::Vector3(10.0f, 5.0f, 0.0f),
			Core::Quaternion{},
			Core::Vector3(1.0f, 1.0f, 1.0f)
		);

		Core::Matrix parentWorldInv = parent.getWorldMatrix().Invert();
		Core::Matrix newLocal = desiredWorld * parentWorldInv;

		Core::Vector3 localPos, localScale;
		Core::Quaternion localRot;
		Core::Math::decomposeTRS(newLocal, localPos, localRot, localScale);

		CHECK(localPos.x == doctest::Approx(5.0f));
		CHECK(localPos.y == doctest::Approx(5.0f));
		CHECK(localPos.z == doctest::Approx(0.0f));
	}

	TEST_CASE("Editor - Entity Raycast Picking")
	{
		Core::Scene scene;
		Physics::PhysicsWorld physics;
		physics.init(Core::Vector3(0.0f, -9.81f, 0.0f), 1.0f / 60.0f);

		auto targetEntity = scene.createEntity("PickTarget");
		targetEntity.getTransform().position = Core::Vector3(0.0f, 0.0f, 5.0f);

		auto& col = targetEntity.addComponent<Core::ColliderComponent>();
		col.shape = Core::ColliderShape::Sphere;
		col.radius = 1.0f;

		Physics::RaycastHit hit;
		bool hasHit = physics.raycast(
			scene,
			Core::Vector3(0.0f, 0.0f, 0.0f),
			Core::Vector3(0.0f, 0.0f, 1.0f),
			100.0f,
			hit
		);

		CHECK(hasHit == true);
		CHECK(hit.entity == targetEntity);
		CHECK(hit.distance == doctest::Approx(4.0f)); // 5.0f - radius 1.0f = 4.0f
	}

	TEST_CASE("Editor - Full Scene Authoring & Serialization Round-Trip")
	{
		std::filesystem::path tempScenePath = "Temp_EditorAuthoring_Test.scene";

		// 1. Author scene in editor
		{
			Core::Scene editorScene;

			auto camera = editorScene.createEntity("Main Camera");
			camera.getTransform().position = Core::Vector3(0.0f, 2.0f, -5.0f);
			auto& camComp = camera.addComponent<Core::CameraComponent>();
			camComp.isPrimary = true;
			camComp.fov = 65.0f;

			auto light = editorScene.createEntity("Directional Light");
			light.getTransform().position = Core::Vector3(0.0f, 10.0f, 0.0f);
			auto& lightComp = light.addComponent<Core::LightComponent>();
			lightComp.type = Core::LightType::Directional;
			lightComp.intensity = 2.5f;

			auto cube = editorScene.createEntity("Physics Cube");
			cube.getTransform().position = Core::Vector3(1.0f, 4.0f, 3.0f);
			auto& mesh = cube.addComponent<Core::MeshRendererComponent>();
			mesh.meshPath = "/engine/Content/cube.obj";
			mesh.materialPath = "/engine/Content/Default.mat";
			auto& rb = cube.addComponent<Core::RigidbodyComponent>();
			rb.mass = 2.0f;
			rb.isKinematic = false;
			auto& col = cube.addComponent<Core::ColliderComponent>();
			col.shape = Core::ColliderShape::Box;
			col.size = Core::Vector3(1.0f, 1.0f, 1.0f);

			// Save to disk
			Core::SceneSerializer serializer(&editorScene);
			bool saved = serializer.serializeToFile(tempScenePath);
			CHECK(saved == true);
		}

		// 2. Load scene in runtime (simulating Player.exe)
		{
			Core::Scene playerScene;
			Core::SceneSerializer deserializer(&playerScene);
			bool loaded = deserializer.deserializeFromFile(tempScenePath);
			CHECK(loaded == true);

			CHECK(playerScene.getEntityCount() == 3);

			// Verify Primary Camera
			auto camEntity = playerScene.findEntityByName("Main Camera");
			CHECK(camEntity.isValid());
			CHECK(camEntity.hasComponent<Core::CameraComponent>());
			CHECK(camEntity.getComponent<Core::CameraComponent>().isPrimary == true);
			CHECK(camEntity.getComponent<Core::CameraComponent>().fov == doctest::Approx(65.0f));

			// Verify Directional Light
			auto lightEntity = playerScene.findEntityByName("Directional Light");
			CHECK(lightEntity.isValid());
			CHECK(lightEntity.hasComponent<Core::LightComponent>());
			CHECK(lightEntity.getComponent<Core::LightComponent>().type == Core::LightType::Directional);
			CHECK(lightEntity.getComponent<Core::LightComponent>().intensity == doctest::Approx(2.5f));

			// Verify Physics Cube
			auto cubeEntity = playerScene.findEntityByName("Physics Cube");
			CHECK(cubeEntity.isValid());
			CHECK(cubeEntity.hasComponent<Core::MeshRendererComponent>());
			CHECK(cubeEntity.getComponent<Core::MeshRendererComponent>().meshPath == "/engine/Content/cube.obj");
			CHECK(cubeEntity.hasComponent<Core::RigidbodyComponent>());
			CHECK(cubeEntity.getComponent<Core::RigidbodyComponent>().mass == doctest::Approx(2.0f));
			CHECK(cubeEntity.hasComponent<Core::ColliderComponent>());
			CHECK(cubeEntity.getComponent<Core::ColliderComponent>().shape == Core::ColliderShape::Box);
		}

		// Clean up temporary file
		if (std::filesystem::exists(tempScenePath))
		{
			std::filesystem::remove(tempScenePath);
		}
	}

	TEST_CASE("Editor - SelectionContext Tracking")
	{
		Core::Scene scene;
		auto e1 = scene.createEntity("Entity1");
		auto e2 = scene.createEntity("Entity2");
		auto e3 = scene.createEntity("Entity3");

		Editor::SelectionContext sel;
		CHECK(sel.isEmpty());
		CHECK(sel.getCount() == 0);
		CHECK(!sel.getPrimary().isValid());

		// Single select e1
		sel.select(e1, false);
		CHECK(sel.getCount() == 1);
		CHECK(sel.isSelected(e1));
		CHECK(sel.getPrimary() == e1);

		// Additive select e2
		sel.select(e2, true);
		CHECK(sel.getCount() == 2);
		CHECK(sel.isSelected(e1));
		CHECK(sel.isSelected(e2));
		CHECK(sel.getPrimary() == e2);

		// Additive toggle off e1
		sel.select(e1, true);
		CHECK(sel.getCount() == 1);
		CHECK(!sel.isSelected(e1));
		CHECK(sel.isSelected(e2));
		CHECK(sel.getPrimary() == e2);

		// Deselect
		sel.deselect(e2);
		CHECK(sel.isEmpty());

		// Multi-select then prune dead entities
		sel.select(e1, true);
		sel.select(e3, true);
		CHECK(sel.getCount() == 2);

		e1.destroy();
		sel.removeInvalidEntities();
		CHECK(sel.getCount() == 1);
		CHECK(sel.isSelected(e3));
		CHECK(sel.getPrimary() == e3);

		sel.clear();
		CHECK(sel.isEmpty());
	}

	TEST_CASE("DockLayout - Workspace IDs & Layout Resolution")
	{
		ImGuiContext* imCtx = ImGui::CreateContext();
		REQUIRE(imCtx != nullptr);

		// 1. Stable panel IDs
		CHECK(std::string(Editor::UI::PanelNames::Scene).find("###DF_Scene") != std::string::npos);
		CHECK(std::string(Editor::UI::PanelNames::FileSystem).find("###DF_FileSystem") != std::string::npos);
		CHECK(std::string(Editor::UI::PanelNames::Viewport3D).find("###DF_Viewport3D") != std::string::npos);
		CHECK(std::string(Editor::UI::PanelNames::GameViewport).find("###DF_GameView") != std::string::npos);
		CHECK(std::string(Editor::UI::PanelNames::Inspector).find("###DF_Inspector") != std::string::npos);
		CHECK(std::string(Editor::UI::PanelNames::Console).find("###DF_Console") != std::string::npos);
		CHECK(std::string(Editor::UI::PanelNames::Profiler).find("###DF_Profiler") != std::string::npos);

		// 2. Workspace IDs
		auto& layout = Editor::UI::DockLayout::Get();
		ImGuiID id3D = layout.getDockspaceId(Editor::UI::Workspace::Viewport3D);
		ImGuiID idGame = layout.getDockspaceId(Editor::UI::Workspace::Game);
		ImGuiID idScript = layout.getDockspaceId(Editor::UI::Workspace::Script);
		ImGuiID idProfiler = layout.getDockspaceId(Editor::UI::Workspace::Profiler);

		CHECK(id3D != 0);
		CHECK(idGame != 0);
		CHECK(idScript != 0);
		CHECK(idProfiler != 0);
		CHECK(id3D != idGame);
		CHECK(id3D != idScript);
		CHECK(id3D != idProfiler);
		CHECK(idGame != idScript);

		// 3. Layout ini path resolution
		std::filesystem::path tempProjectDir = "Temp_ProjectTestLayout";
		std::filesystem::create_directories(tempProjectDir);

		layout.setProjectDirectory(tempProjectDir);
		std::string iniPath = layout.getIniPath();
		CHECK(iniPath.find(".darkfire") != std::string::npos);
		CHECK(iniPath.find("editor_layout.ini") != std::string::npos);
		CHECK(std::filesystem::exists(tempProjectDir / ".darkfire"));

		// Reset to global AppData fallback
		layout.setProjectDirectory("");
		std::string globalIniPath = layout.getIniPath();
		CHECK(globalIniPath.find("editor_layout.ini") != std::string::npos);

		// Clean up
		std::filesystem::remove_all(tempProjectDir);
		ImGui::DestroyContext(imCtx);
	}
}
