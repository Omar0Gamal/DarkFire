#ifdef _MSC_VER
#pragma warning(disable: 5285)
#endif
#include "doctest/doctest.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Entity.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Serialization/SceneSerializer.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Core/Assets/AssetGuid.h"
#include "Engine/Core/Assets/AssetTypes.h"
#include "Engine/Core/Assets/AssetManager.h"
#include "Editor/Commands/ICommand.h"
#include "Editor/Commands/CommandHistory.h"
#include "Editor/Commands/EntityCommands.h"
#include "Editor/Clipboard.cpp"
#include "Editor/EditorCamera.h"
#include "Editor/UI/DockLayout.h"
#include <filesystem>
#include <fstream>
#include <vector>
#include <future>

TEST_SUITE("EditorPrefabs")
{
	TEST_CASE("Editor - Clipboard Copy, Cut, Paste, Duplicate")
	{
		Core::Scene scene;
		Editor::CommandHistory history(64 * 1024 * 1024);

		auto origEnt = scene.createEntity("OriginalEntity");
		origEnt.getTransform().position = Core::Vector3(5.0f, 10.0f, 15.0f);
		auto& cam = origEnt.addComponent<Core::CameraComponent>();
		cam.fov = 75.0f;

		// 1. Copy & Paste
		Editor::Clipboard::Copy({ origEnt }, &scene);
		CHECK(Editor::Clipboard::HasClipboardData());

		auto pasted = Editor::Clipboard::Paste(&scene, history);
		REQUIRE(pasted.size() == 1);
		auto pastedEnt = pasted[0];
		CHECK(pastedEnt.isValid());
		CHECK(pastedEnt.getUUID() != origEnt.getUUID());
		CHECK(pastedEnt.getName() == "OriginalEntity");
		CHECK(pastedEnt.hasComponent<Core::CameraComponent>());
		CHECK(pastedEnt.getComponent<Core::CameraComponent>().fov == doctest::Approx(75.0f));
		// Position offset by (+1, 0, +1)
		CHECK(pastedEnt.getTransform().position.x == doctest::Approx(6.0f));
		CHECK(pastedEnt.getTransform().position.y == doctest::Approx(10.0f));
		CHECK(pastedEnt.getTransform().position.z == doctest::Approx(16.0f));

		// Undo paste
		CHECK(history.undo());
		CHECK(!pastedEnt.isValid());

		// Redo paste
		CHECK(history.redo());
		auto restoredPasted = scene.findEntityByName("OriginalEntity");
		CHECK(restoredPasted.isValid());

		// 2. Duplicate
		auto dups = Editor::Clipboard::Duplicate({ origEnt }, &scene, history);
		REQUIRE(dups.size() == 1);
		auto dupEnt = dups[0];
		CHECK(dupEnt.isValid());
		CHECK(dupEnt.getUUID() != origEnt.getUUID());
		CHECK(dupEnt.getTransform().position.x == doctest::Approx(6.0f));

		// Undo duplicate
		CHECK(history.undo());
		CHECK(!dupEnt.isValid());

		// 3. Cut
		auto cutEntities = Editor::Clipboard::Cut({ origEnt }, &scene, history);
		CHECK(!origEnt.isValid()); // origEnt was deleted
		CHECK(Editor::Clipboard::HasClipboardData());

		// Undo cut restores origEnt
		CHECK(history.undo());
		auto restoredOrig = scene.findEntityByName("OriginalEntity");
		CHECK(restoredOrig.isValid());
		CHECK(restoredOrig.getTransform().position.x == doctest::Approx(5.0f));
	}

	TEST_CASE("Asset Pipeline - GUID Preservation on Rename & Move")
	{
		std::filesystem::path testDir = "Temp_AssetTest";
		std::filesystem::create_directories(testDir);

		std::filesystem::path texFile = testDir / "test_texture.png";
		std::filesystem::path meshFile = testDir / "test_mesh.obj";

		{
			std::ofstream f(texFile);
			f << "FAKE_PNG_DATA";
		}
		{
			std::ofstream f(meshFile);
			f << "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
		}

		auto& assetMgr = Core::AssetManager::Get();
		assetMgr.init(testDir);

		CHECK(assetMgr.hasAsset(texFile));
		CHECK(assetMgr.hasAsset(meshFile));

		Core::AssetGuid texGuid = assetMgr.getGuidFromPath(texFile);
		Core::AssetGuid meshGuid = assetMgr.getGuidFromPath(meshFile);
		CHECK(texGuid.isValid());
		CHECK(meshGuid.isValid());
		CHECK(texGuid != meshGuid);

		// Check .meta files exist on disk
		CHECK(std::filesystem::exists(texFile.string() + ".meta"));
		CHECK(std::filesystem::exists(meshFile.string() + ".meta"));

		// 1. Rename asset: test_texture.png -> test_texture_renamed.png
		std::filesystem::path renamedTexFile = testDir / "test_texture_renamed.png";
		bool renameOk = assetMgr.renameAsset(texFile, renamedTexFile);
		CHECK(renameOk == true);

		// Verify on disk
		CHECK(!std::filesystem::exists(texFile));
		CHECK(!std::filesystem::exists(texFile.string() + ".meta"));
		CHECK(std::filesystem::exists(renamedTexFile));
		CHECK(std::filesystem::exists(renamedTexFile.string() + ".meta"));

		// Verify GUID lookup preserves reference
		CHECK(assetMgr.getGuidFromPath(renamedTexFile) == texGuid);
		CHECK(assetMgr.getPathFromGuid(texGuid) == renamedTexFile);

		// 2. Move asset: test_mesh.obj -> SubDir/test_mesh.obj
		std::filesystem::path subDir = testDir / "SubDir";
		std::filesystem::create_directories(subDir);

		bool moveOk = assetMgr.moveAsset(meshFile, subDir);
		CHECK(moveOk == true);

		std::filesystem::path movedMeshFile = subDir / "test_mesh.obj";
		CHECK(!std::filesystem::exists(meshFile));
		CHECK(!std::filesystem::exists(meshFile.string() + ".meta"));
		CHECK(std::filesystem::exists(movedMeshFile));
		CHECK(std::filesystem::exists(movedMeshFile.string() + ".meta"));

		// Verify GUID lookup preserves reference after move
		CHECK(assetMgr.getGuidFromPath(movedMeshFile) == meshGuid);
		CHECK(assetMgr.getPathFromGuid(meshGuid) == movedMeshFile);

		// Clean up
		assetMgr.deleteAsset(renamedTexFile);
		assetMgr.deleteAsset(movedMeshFile);
		assetMgr.shutdown();
		std::filesystem::remove_all(testDir);
	}

	TEST_CASE("Asset Pipeline - 50 Concurrent Async Asset Loads")
	{
		std::filesystem::path testDir = "Temp_ConcurrentAssets";
		std::filesystem::create_directories(testDir);

		auto& assetMgr = Core::AssetManager::Get();
		assetMgr.init(testDir);

		std::vector<Core::AssetGuid> guids;
		guids.reserve(50);

		// Generate 50 dummy asset files
		for (int i = 0; i < 50; ++i)
		{
			std::filesystem::path path = testDir / ("asset_" + std::to_string(i) + ".bin");
			{
				std::ofstream f(path, std::ios::binary);
				std::vector<char> dummyData(1024 * 8, static_cast<char>(i % 256));
				f.write(dummyData.data(), dummyData.size());
			}

			assetMgr.registerAsset(path);
			guids.push_back(assetMgr.getGuidFromPath(path));
		}

		REQUIRE(guids.size() == 50);

		// Dispatch 50 async loading tasks concurrently
		std::vector<std::future<bool>> futures;
		futures.reserve(50);

		for (int i = 0; i < 50; ++i)
		{
			futures.push_back(assetMgr.loadAssetAsync(guids[i]));
		}

		// Wait for all 50 concurrent loads to complete
		for (int i = 0; i < 50; ++i)
		{
			bool success = futures[i].get();
			CHECK(success == true);
		}

		// Verify all 50 assets are marked isLoaded
		for (int i = 0; i < 50; ++i)
		{
			const auto* meta = assetMgr.getMetadata(guids[i]);
			REQUIRE(meta != nullptr);
			CHECK(meta->isLoaded == true);
		}

		// Clean up
		assetMgr.shutdown();
		std::filesystem::remove_all(testDir);
	}

	TEST_CASE("Editor - Prefab Serialization and Instantiation")
	{
		std::filesystem::path prefabPath = "Temp_HierarchyTest.prefab";

		// 1. Author source entity hierarchy
		Core::Scene authorScene;
		auto root = authorScene.createEntity("PrefabRoot");
		root.getTransform().position = Core::Vector3(1.0f, 2.0f, 3.0f);
		auto& mesh = root.addComponent<Core::MeshRendererComponent>();
		mesh.meshPath = "/engine/Content/cube.obj";

		auto child = authorScene.createEntity("PrefabChild");
		child.getTransform().position = Core::Vector3(0.0f, 5.0f, 0.0f);
		auto& cam = child.addComponent<Core::CameraComponent>();
		cam.fov = 80.0f;
		child.setParent(root, false);

		authorScene.updateTransforms();

		// Save as Prefab
		{
			Core::SceneSerializer serializer(&authorScene);
			std::vector<Core::Entity> subtree = { root, child };
			std::string serialized = serializer.serializeEntities(subtree);

			std::ofstream pf(prefabPath);
			pf << serialized;
		}

		CHECK(std::filesystem::exists(prefabPath));

		// 2. Instantiate Prefab in a new scene
		Core::Scene targetScene;
		Core::SceneSerializer targetSerializer(&targetScene);

		std::string content;
		{
			std::ifstream pf(prefabPath);
			content = std::string((std::istreambuf_iterator<char>(pf)), std::istreambuf_iterator<char>());
		}

		Core::AssetGuid prefabGuid(987654321);
		auto instantiated = targetSerializer.deserializeEntities(content, true, Core::Vector3(10.0f, 0.0f, 0.0f));
		REQUIRE(instantiated.size() == 2);

		for (auto e : instantiated)
		{
			auto& pComp = e.addComponent<Core::PrefabInstanceComponent>();
			pComp.prefabGuid = prefabGuid.value();
			pComp.prefabPath = prefabPath.generic_string();
		}

		targetScene.updateTransforms();

		// Verify instantiated entities have remapped UUIDs distinct from authorScene
		auto instRoot = targetScene.findEntityByName("PrefabRoot");
		auto instChild = targetScene.findEntityByName("PrefabChild");

		CHECK(instRoot.isValid());
		CHECK(instChild.isValid());
		CHECK(instRoot.getUUID() != root.getUUID());
		CHECK(instChild.getUUID() != child.getUUID());

		// Verify components preserved
		CHECK(instRoot.hasComponent<Core::MeshRendererComponent>());
		CHECK(instRoot.getComponent<Core::MeshRendererComponent>().meshPath == "/engine/Content/cube.obj");
		CHECK(instChild.hasComponent<Core::CameraComponent>());
		CHECK(instChild.getComponent<Core::CameraComponent>().fov == doctest::Approx(80.0f));

		// Verify hierarchy preserved
		CHECK(instChild.getParent() == instRoot);

		// Verify PrefabInstanceComponent
		CHECK(instRoot.hasComponent<Core::PrefabInstanceComponent>());
		CHECK(instRoot.getComponent<Core::PrefabInstanceComponent>().prefabGuid == prefabGuid.value());

		// Clean up
		std::filesystem::remove(prefabPath);
	}
}
