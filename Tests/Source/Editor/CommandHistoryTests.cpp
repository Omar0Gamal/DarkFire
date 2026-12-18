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
#include "Engine/Scripting/ScriptRegistry.h"
#include "Engine/Scripting/ScriptableEntity.h"
#include "Editor/Commands/ICommand.h"
#include "Editor/Commands/CommandHistory.cpp"
#include "Editor/Commands/EntityCommands.cpp"
#include "Editor/EditorCamera.h"
#include "Editor/Clipboard.h"
#include "Editor/UI/DockLayout.h"
#include <vector>
#include <string>
#include <random>
#include <algorithm>

TEST_SUITE("EditorCommandHistory")
{
	class DummySizedCommand : public df::editor::ICommand
	{
	public:
		DummySizedCommand(size_t size)
			: m_size(size)
		{
		}
		void execute() override { m_executed = true; }
		void undo() override { m_executed = false; }
		size_t getMemorySize() const override { return m_size; }
		std::string_view getName() const override { return "Dummy"; }
		bool isExecuted() const { return m_executed; }

	private:
		size_t m_size = 100;
		bool m_executed = false;
	};

	TEST_CASE("Editor - CommandHistory Bounded Capacity Eviction")
	{
		df::editor::CommandHistory history(250); // 250 bytes max

		CHECK(history.getMemoryUsage() == 0);
		CHECK(history.getMaxMemory() == 250);

		// Execute cmd1 (100b)
		history.execute(std::make_unique<DummySizedCommand>(100));
		CHECK(history.getUndoCount() == 1);
		CHECK(history.getMemoryUsage() == 100);

		// Execute cmd2 (100b)
		history.execute(std::make_unique<DummySizedCommand>(100));
		CHECK(history.getUndoCount() == 2);
		CHECK(history.getMemoryUsage() == 200);

		// Execute cmd3 (100b) -> total 300b > 250b -> cmd1 evicted!
		history.execute(std::make_unique<DummySizedCommand>(100));
		CHECK(history.getUndoCount() == 2);
		CHECK(history.getMemoryUsage() == 200);

		// Test undo & redo
		CHECK(history.canUndo());
		CHECK(history.undo());
		CHECK(history.getUndoCount() == 1);
		CHECK(history.getRedoCount() == 1);

		CHECK(history.canRedo());
		CHECK(history.redo());
		CHECK(history.getUndoCount() == 2);
		CHECK(history.getRedoCount() == 0);

		history.clear();
		CHECK(history.getUndoCount() == 0);
		CHECK(history.getRedoCount() == 0);
		CHECK(history.getMemoryUsage() == 0);
	}

	static bool isEntityDescendantOf(df::Entity parent, df::Entity candidate)
	{
		if (!parent.isValid() || !candidate.isValid()) return false;
		df::Entity curr = candidate.getParent();
		while (curr.isValid())
		{
			if (curr == parent) return true;
			curr = curr.getParent();
		}
		return false;
	}

	static void collectSubtreeUuids(df::Entity root, std::vector<df::UUID> & outUuids)
	{
		if (!root.isValid()) return;
		outUuids.push_back(root.getUUID());
		for (auto child : root.getChildren())
		{
			collectSubtreeUuids(child, outUuids);
		}
	}

	// Records a CreateEntityCommand for a fresh entity; used whenever the chosen random operation can't apply.
	static void createFallbackEntity(df::Scene & scene, df::editor::CommandHistory & history,
		std::vector<df::UUID> & activeUuids, int step)
	{
		auto newEnt = scene.createEntity("FuzzEntityFallback_" + std::to_string(step));
		activeUuids.push_back(newEnt.getUUID());
		history.execute<df::editor::CreateEntityCommand>(&scene, newEnt);
	}

	// Ten entities with varied transforms; every third has a camera, every second a mesh renderer.
	static std::vector<df::UUID> seedFuzzEntities(df::Scene & scene)
	{
		std::vector<df::UUID> activeUuids;
		for (int i = 0; i < 10; ++i)
		{
			auto ent = scene.createEntity("SeedEntity_" + std::to_string(i));
			ent.getTransform().position = df::Vector3(static_cast<float>(i * 2), static_cast<float>(i), 0.0f);
			ent.getTransform().setEulerDegrees(df::Vector3(0.0f, static_cast<float>(i * 10), 0.0f));
			ent.getTransform().scale = df::Vector3(1.0f, 1.0f, 1.0f);
			if (i % 3 == 0)
			{
				auto& cam = ent.addComponent<df::CameraComponent>();
				cam.isPrimary = (i == 0);
				cam.fov = 60.0f;
			}
			if (i % 2 == 0)
			{
				auto& mesh = ent.addComponent<df::MeshRendererComponent>();
				mesh.meshPath = "/engine/Content/cube.obj";
				mesh.materialPath = "/engine/Content/Default.mat";
			}
			activeUuids.push_back(ent.getUUID());
		}
		return activeUuids;
	}

	// 500 seeded random create / modify-transform / reparent / delete commands.
	static void runRandomCommands(df::Scene & scene, df::editor::CommandHistory & history,
		std::vector<df::UUID> & activeUuids)
	{
		std::mt19937 rng(1337);
		std::uniform_int_distribution<int> opDist(0, 3);
		std::uniform_real_distribution<float> floatDist(-50.0f, 50.0f);
		std::uniform_real_distribution<float> scaleDist(0.1f, 5.0f);

		for (int step = 0; step < 500; ++step)
		{
			int op = opDist(rng);

			// op 0: Create Entity
			if (op == 0)
			{
				auto ent = scene.createEntity("FuzzEntity_" + std::to_string(step));
				ent.getTransform().position = df::Vector3(floatDist(rng), floatDist(rng), floatDist(rng));
				ent.getTransform().setEulerDegrees(df::Vector3(floatDist(rng), floatDist(rng), floatDist(rng)));
				ent.getTransform().scale = df::Vector3(scaleDist(rng), scaleDist(rng), scaleDist(rng));
				activeUuids.push_back(ent.getUUID());
				history.execute<df::editor::CreateEntityCommand>(&scene, ent);
			}
			// op 1: Modify Transform
			else if (op == 1 && !activeUuids.empty())
			{
				std::uniform_int_distribution<size_t> idxDist(0, activeUuids.size() - 1);
				df::UUID targetUuid = activeUuids[idxDist(rng)];
				auto ent = scene.findEntityByUUID(targetUuid);
				if (ent.isValid())
				{
					df::TransformComponent oldTc = ent.getTransform();
					df::TransformComponent newTc = oldTc;
					newTc.position = df::Vector3(floatDist(rng), floatDist(rng), floatDist(rng));
					newTc.setEulerDegrees(df::Vector3(floatDist(rng), floatDist(rng), floatDist(rng)));
					newTc.scale = df::Vector3(scaleDist(rng), scaleDist(rng), scaleDist(rng));
					history.execute<df::editor::ModifyTransformCommand>(&scene, targetUuid, oldTc, newTc, false);
				}
				else
				{
					createFallbackEntity(scene, history, activeUuids, step);
				}
			}
			// op 2: Reparent
			else if (op == 2 && activeUuids.size() >= 2)
			{
				std::uniform_int_distribution<size_t> idxDist(0, activeUuids.size() - 1);
				df::UUID childUuid = activeUuids[idxDist(rng)];
				df::UUID parentUuid = activeUuids[idxDist(rng)];
				auto childEnt = scene.findEntityByUUID(childUuid);
				auto parentEnt = scene.findEntityByUUID(parentUuid);

				if (childEnt.isValid() && parentEnt.isValid() && childUuid != parentUuid &&
					!isEntityDescendantOf(childEnt, parentEnt))
				{
					df::UUID oldParentUuid =
						childEnt.getParent().isValid() ? childEnt.getParent().getUUID() : df::UUID(0);
					if (oldParentUuid != parentUuid)
					{
						history.execute<df::editor::ReparentCommand>(&scene, childUuid, oldParentUuid, parentUuid);
					}
					else
					{
						createFallbackEntity(scene, history, activeUuids, step);
					}
				}
				else
				{
					createFallbackEntity(scene, history, activeUuids, step);
				}
			}
			// op 3: Delete Entity
			else if (op == 3 && activeUuids.size() > 5)
			{
				std::uniform_int_distribution<size_t> idxDist(0, activeUuids.size() - 1);
				size_t idx = idxDist(rng);
				df::UUID targetUuid = activeUuids[idx];
				auto ent = scene.findEntityByUUID(targetUuid);
				if (ent.isValid())
				{
					// Collect all descendant UUIDs that will also be destroyed
					std::vector<df::UUID> destroyedUuids;
					collectSubtreeUuids(ent, destroyedUuids);
					for (auto du : destroyedUuids)
					{
						auto it = std::find(activeUuids.begin(), activeUuids.end(), du);
						if (it != activeUuids.end())
						{
							activeUuids.erase(it);
						}
					}
					history.execute<df::editor::DeleteEntityCommand>(&scene, ent);
				}
				else
				{
					createFallbackEntity(scene, history, activeUuids, step);
				}
			}
			else
			{
				createFallbackEntity(scene, history, activeUuids, step);
			}
		}
	}

	TEST_CASE("Editor - 500 Commands Undo/Redo Fuzz Test")
	{
		df::Scene scene;
		df::SceneSerializer serializer(&scene);

		// Seed initial entities
		std::vector<df::UUID> activeUuids = seedFuzzEntities(scene);

		// Hierarchy between some seeds
		auto e1 = scene.findEntityByUUID(activeUuids[1]);
		auto e0 = scene.findEntityByUUID(activeUuids[0]);
		e1.setParent(e0, false);

		scene.updateTransforms();
		std::string initialSceneJson = serializer.serializeToString();

		df::editor::CommandHistory history(128 * 1024 * 1024); // 128 MB capacity

		runRandomCommands(scene, history, activeUuids);

		scene.updateTransforms();
		std::string finalSceneJson = serializer.serializeToString();

		// Exit Criterion 1a: 500 undo calls produces byte-identical initial scene
		REQUIRE(history.getUndoCount() == 500);
		for (int i = 0; i < 500; ++i)
		{
			CHECK(history.canUndo());
			bool undone = history.undo();
			CHECK(undone == true);
		}
		CHECK(history.canUndo() == false);
		CHECK(history.getRedoCount() == 500);

		scene.updateTransforms();
		std::string restoredInitialJson = serializer.serializeToString();
		CHECK(restoredInitialJson == initialSceneJson);

		// Exit Criterion 1b: 500 redo calls restores the final state
		for (int i = 0; i < 500; ++i)
		{
			CHECK(history.canRedo());
			bool redone = history.redo();
			CHECK(redone == true);
		}
		CHECK(history.canRedo() == false);
		CHECK(history.getUndoCount() == 500);

		scene.updateTransforms();
		std::string restoredFinalJson = serializer.serializeToString();
		CHECK(restoredFinalJson == finalSceneJson);
	}

	class TestMoverScript : public df::ScriptableEntity
	{
	public:
		void onUpdate(float dt) override
		{
			auto& tc = getComponent<df::TransformComponent>();
			tc.position.x += 10.0f * dt;
		}
	};

	TEST_CASE("Editor - Play Mode Snapshot & Byte-Identical Restoration")
	{
		df::ScriptRegistry::get().registerScript<TestMoverScript>("TestMoverScript");

		df::Scene editScene;
		df::SceneSerializer serializer(&editScene);

		// Author scene with camera, light, physics box, and scripted entity
		auto cam = editScene.createEntity("Main Camera");
		cam.getTransform().position = df::Vector3(0.0f, 2.0f, -5.0f);
		auto& camComp = cam.addComponent<df::CameraComponent>();
		camComp.isPrimary = true;
		camComp.fov = 60.0f;

		auto box = editScene.createEntity("DynamicBox");
		box.getTransform().position = df::Vector3(0.0f, 10.0f, 0.0f);
		auto& rb = box.addComponent<df::RigidbodyComponent>();
		rb.mass = 1.0f;
		rb.isKinematic = false;
		auto& col = box.addComponent<df::ColliderComponent>();
		col.shape = df::ColliderShape::Box;
		col.size = df::Vector3(1.0f, 1.0f, 1.0f);

		auto mover = editScene.createEntity("ScriptedEntity");
		mover.getTransform().position = df::Vector3(0.0f, 0.0f, 0.0f);
		auto& sc = mover.addComponent<df::ScriptsComponent>();
		sc.addScript("TestMoverScript");

		editScene.updateTransforms();
		std::string initialSceneJson = serializer.serializeToString();

		// 1. Enter Play Mode: snapshot scene
		auto activePlayScene = df::Scene::copy(editScene);

		// Initialize physics and start scripts in play scene
		df::physics::PhysicsWorld physics;
		physics.init(df::Vector3(0.0f, -9.81f, 0.0f), 1.0f / 60.0f);

		auto view = activePlayScene->view<df::ScriptsComponent>();
		for (auto handle : view)
		{
			df::Entity ent(handle, activePlayScene.get());
			auto& comp = view.get<df::ScriptsComponent>(handle);
			for (auto& s : comp.scripts)
			{
				s.instance = df::ScriptRegistry::get().instantiate(s.scriptName);
				if (s.instance)
				{
					s.instance->bind(ent, activePlayScene.get());
					s.instance->onCreate();
					s.instance->onStart();
					s.isStarted = true;
				}
			}
		}

		// 2. Simulate 120 ticks (2 seconds of live gameplay at 60Hz)
		float dt = 1.0f / 60.0f;
		for (int tick = 0; tick < 120; ++tick)
		{
			physics.step(*activePlayScene, dt);

			for (auto handle : view)
			{
				auto& comp = view.get<df::ScriptsComponent>(handle);
				for (auto& s : comp.scripts)
				{
					if (s.isEnabled && s.isStarted && s.instance)
					{
						s.instance->onFixedUpdate(dt);
						s.instance->onUpdate(dt);
						s.instance->onLateUpdate(dt);
					}
				}
			}
		}

		activePlayScene->updateTransforms();

		// Verify that play scene mutated significantly
		df::SceneSerializer playSerializer(activePlayScene.get());
		std::string playSceneJson = playSerializer.serializeToString();
		CHECK(playSceneJson != initialSceneJson);

		auto playBox = activePlayScene->findEntityByName("DynamicBox");
		CHECK(playBox.getTransform().position.y < 10.0f); // Fell due to gravity

		auto playMover = activePlayScene->findEntityByName("ScriptedEntity");
		CHECK(playMover.getTransform().position.x > 0.0f); // Moved by script

		// 3. Stop Play Mode: teardown scripts and restore pristine edit scene
		for (auto handle : view)
		{
			auto& comp = view.get<df::ScriptsComponent>(handle);
			for (auto& s : comp.scripts)
			{
				if (s.isStarted && s.instance)
				{
					s.instance->onDestroy();
					s.isStarted = false;
				}
			}
		}

		activePlayScene.reset();

		// Verify edit scene is 100% byte-identical to before Play Mode
		editScene.updateTransforms();
		std::string restoredEditJson = serializer.serializeToString();
		CHECK(restoredEditJson == initialSceneJson);
	}
}
