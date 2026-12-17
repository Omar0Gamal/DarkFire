#ifdef _MSC_VER
#pragma warning(disable : 5285)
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
		df::editor::EditorCamera camera(60.0f, 16.0f / 9.0f, 0.1f, 1000.0f);
		camera.setViewportSize(1920, 1080);

		// Reversed-Z: near plane projects to z = 1.0f, far plane projects to z = 0.0f
		const auto& proj = camera.getProjectionMatrix();
		CHECK(proj._33 < 0.0f);  // Negative slope for reversed-z
		CHECK(proj._34 == 1.0f); // LH perspective projection

		// Check camera focus
		df::Vector3 target(10.0f, 5.0f, 20.0f);
		camera.focusOn(target, 4.0f);

		// Camera should be positioned looking at target
		df::Vector3 forward = camera.getForward();
		df::Vector3 camPos = camera.getPosition();
		df::Vector3 toTarget = target - camPos;
		toTarget.Normalize();

		float dot = forward.Dot(toTarget);
		CHECK(dot > 0.99f); // Forward vector directly points at target
	}

	TEST_CASE("Editor - Raycast Unprojection Reversed-Z")
	{
		df::editor::EditorCamera camera(60.0f, 1.0f, 0.1f, 1000.0f);
		camera.setViewportSize(800, 800);

		// Unproject ray at center of viewport (400, 400)
		auto ray = df::renderer::SceneRenderer::unprojectRayReversedZ(400.0f, 400.0f, 800.0f, 800.0f,
			camera.getInverseViewProjectionMatrix());

		// Ray direction at viewport center should match camera forward
		df::Vector3 camForward = camera.getForward();
		float dot = ray.direction.Dot(camForward);
		CHECK(dot > 0.999f);
	}

	TEST_CASE("Editor - Entity Hierarchy & Transform Manipulation")
	{
		df::Scene scene;

		auto parent = scene.createEntity("ParentNode");
		auto child = scene.createEntity("ChildNode");

		parent.getTransform().position = df::Vector3(5.0f, 0.0f, 0.0f);
		child.getTransform().position = df::Vector3(0.0f, 2.0f, 0.0f);

		child.setParent(parent, false);

		scene.updateTransforms();

		// World matrix of child should be parent's position (5, 0, 0) + child's local (0, 2, 0)
		df::Matrix childWorld = child.getWorldMatrix();
		df::Vector3 worldPos(childWorld._41, childWorld._42, childWorld._43);

		CHECK(worldPos.x == doctest::Approx(5.0f));
		CHECK(worldPos.y == doctest::Approx(2.0f));
		CHECK(worldPos.z == doctest::Approx(0.0f));

		// Test ImGuizmo inverse transformation math:
		// When child is transformed in world space to (10, 5, 0), local position should become (5, 5, 0)
		df::Matrix desiredWorld = df::math::createTransformTRS(df::Vector3(10.0f, 5.0f, 0.0f), df::Quaternion{},
			df::Vector3(1.0f, 1.0f, 1.0f));

		df::Matrix parentWorldInv = parent.getWorldMatrix().Invert();
		df::Matrix newLocal = desiredWorld * parentWorldInv;

		df::Vector3 localPos, localScale;
		df::Quaternion localRot;
		df::math::decomposeTRS(newLocal, localPos, localRot, localScale);

		CHECK(localPos.x == doctest::Approx(5.0f));
		CHECK(localPos.y == doctest::Approx(5.0f));
		CHECK(localPos.z == doctest::Approx(0.0f));
	}

	TEST_CASE("Editor - Entity Raycast Picking")
	{
		df::Scene scene;
		df::physics::PhysicsWorld physics;
		physics.init(df::Vector3(0.0f, -9.81f, 0.0f), 1.0f / 60.0f);

		auto targetEntity = scene.createEntity("PickTarget");
		targetEntity.getTransform().position = df::Vector3(0.0f, 0.0f, 5.0f);

		auto& col = targetEntity.addComponent<df::ColliderComponent>();
		col.shape = df::ColliderShape::Sphere;
		col.radius = 1.0f;

		df::physics::RaycastHit hit;
		bool hasHit =
			physics.raycast(scene, df::Vector3(0.0f, 0.0f, 0.0f), df::Vector3(0.0f, 0.0f, 1.0f), 100.0f, hit);

		CHECK(hasHit == true);
		CHECK(hit.entity == targetEntity);
		CHECK(hit.distance == doctest::Approx(4.0f)); // 5.0f - radius 1.0f = 4.0f
	}

	TEST_CASE("Editor - Full Scene Authoring & Serialization Round-Trip")
	{
		std::filesystem::path tempScenePath = "Temp_EditorAuthoring_Test.scene";

		// 1. Author scene in editor
		{
			df::Scene editorScene;

			auto camera = editorScene.createEntity("Main Camera");
			camera.getTransform().position = df::Vector3(0.0f, 2.0f, -5.0f);
			auto& camComp = camera.addComponent<df::CameraComponent>();
			camComp.isPrimary = true;
			camComp.fov = 65.0f;

			auto light = editorScene.createEntity("Directional Light");
			light.getTransform().position = df::Vector3(0.0f, 10.0f, 0.0f);
			auto& lightComp = light.addComponent<df::LightComponent>();
			lightComp.type = df::LightType::Directional;
			lightComp.intensity = 2.5f;

			auto cube = editorScene.createEntity("Physics Cube");
			cube.getTransform().position = df::Vector3(1.0f, 4.0f, 3.0f);
			auto& mesh = cube.addComponent<df::MeshRendererComponent>();
			mesh.meshPath = "/engine/Content/cube.obj";
			mesh.materialPath = "/engine/Content/Default.mat";
			auto& rb = cube.addComponent<df::RigidbodyComponent>();
			rb.mass = 2.0f;
			rb.isKinematic = false;
			auto& col = cube.addComponent<df::ColliderComponent>();
			col.shape = df::ColliderShape::Box;
			col.size = df::Vector3(1.0f, 1.0f, 1.0f);

			// Save to disk
			df::SceneSerializer serializer(&editorScene);
			bool saved = serializer.serializeToFile(tempScenePath);
			CHECK(saved == true);
		}

		// 2. Load scene in runtime (simulating Player.exe)
		{
			df::Scene playerScene;
			df::SceneSerializer deserializer(&playerScene);
			bool loaded = deserializer.deserializeFromFile(tempScenePath);
			CHECK(loaded == true);

			CHECK(playerScene.getEntityCount() == 3);

			// Verify Primary Camera
			auto camEntity = playerScene.findEntityByName("Main Camera");
			CHECK(camEntity.isValid());
			CHECK(camEntity.hasComponent<df::CameraComponent>());
			CHECK(camEntity.getComponent<df::CameraComponent>().isPrimary == true);
			CHECK(camEntity.getComponent<df::CameraComponent>().fov == doctest::Approx(65.0f));

			// Verify Directional Light
			auto lightEntity = playerScene.findEntityByName("Directional Light");
			CHECK(lightEntity.isValid());
			CHECK(lightEntity.hasComponent<df::LightComponent>());
			CHECK(lightEntity.getComponent<df::LightComponent>().type == df::LightType::Directional);
			CHECK(lightEntity.getComponent<df::LightComponent>().intensity == doctest::Approx(2.5f));

			// Verify Physics Cube
			auto cubeEntity = playerScene.findEntityByName("Physics Cube");
			CHECK(cubeEntity.isValid());
			CHECK(cubeEntity.hasComponent<df::MeshRendererComponent>());
			CHECK(cubeEntity.getComponent<df::MeshRendererComponent>().meshPath == "/engine/Content/cube.obj");
			CHECK(cubeEntity.hasComponent<df::RigidbodyComponent>());
			CHECK(cubeEntity.getComponent<df::RigidbodyComponent>().mass == doctest::Approx(2.0f));
			CHECK(cubeEntity.hasComponent<df::ColliderComponent>());
			CHECK(cubeEntity.getComponent<df::ColliderComponent>().shape == df::ColliderShape::Box);
		}

		// Clean up temporary file
		if (std::filesystem::exists(tempScenePath))
		{
			std::filesystem::remove(tempScenePath);
		}
	}

	TEST_CASE("Editor - SelectionContext Tracking")
	{
		df::Scene scene;
		auto e1 = scene.createEntity("Entity1");
		auto e2 = scene.createEntity("Entity2");
		auto e3 = scene.createEntity("Entity3");

		df::editor::SelectionContext sel;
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
		CHECK(std::string(df::editor::ui::PanelNames::Scene).find("###DF_Scene") != std::string::npos);
		CHECK(std::string(df::editor::ui::PanelNames::FileSystem).find("###DF_FileSystem") != std::string::npos);
		CHECK(std::string(df::editor::ui::PanelNames::Viewport3D).find("###DF_Viewport3D") != std::string::npos);
		CHECK(std::string(df::editor::ui::PanelNames::GameViewport).find("###DF_GameView") != std::string::npos);
		CHECK(std::string(df::editor::ui::PanelNames::Inspector).find("###DF_Inspector") != std::string::npos);
		CHECK(std::string(df::editor::ui::PanelNames::Console).find("###DF_Console") != std::string::npos);
		CHECK(std::string(df::editor::ui::PanelNames::Profiler).find("###DF_Profiler") != std::string::npos);

		// 2. Workspace IDs
		auto& layout = df::editor::ui::DockLayout::get();
		ImGuiID id3D = layout.getDockspaceId(df::editor::ui::Workspace::Viewport3D);
		ImGuiID idGame = layout.getDockspaceId(df::editor::ui::Workspace::Game);
		ImGuiID idScript = layout.getDockspaceId(df::editor::ui::Workspace::Script);
		ImGuiID idProfiler = layout.getDockspaceId(df::editor::ui::Workspace::Profiler);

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
