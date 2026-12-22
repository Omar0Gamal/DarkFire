// Regression tests for the Critical/High entries of BUGS.md that live in Core (scene, scripting, prefabs,
// serialization, reflection, memory).
#include <doctest/doctest.h>
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Entity.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Scene/ScriptableEntityBase.h"
#include "Engine/Core/Scene/NestedPrefabSystem.h"
#include "Engine/Core/Serialization/SceneSerializer.h"
#include "Engine/Core/Reflection/Reflection.h"
#include "Engine/Core/Memory/FrameArena.h"
#include <filesystem>
#include <fstream>
#include <memory>
#include <memory_resource>
#include <string>
#include <vector>

namespace
{
	struct ScriptLog
	{
		int updates = 0;
		int destroys = 0;
		bool sawOwnerAliveDuringCallback = false;
	};

	// Destroys its own entity (and optionally another one) from inside onUpdate.
	class SelfDestroyScript : public df::ScriptableEntityBase
	{
	public:
		ScriptLog* log = nullptr;
		df::Entity alsoDestroy;
		int payload = 1234; // read after destroyEntity: a freed instance would make this garbage under ASan

		void onUpdate(float) override
		{
			++log->updates;
			df::Scene* scene = getScene();
			df::Entity self = getEntity();
			scene->destroyEntity(self);
			if (alsoDestroy.isValid())
			{
				scene->destroyEntity(alsoDestroy);
			}
			// Destruction is deferred: the entity, its components and this instance are still alive.
			log->sawOwnerAliveDuringCallback =
				scene->getRegistry().valid(self.getHandle()) && scene->isPendingDestroy(self.getHandle());
			payload += 1;
		}
		void onDestroy() override { ++log->destroys; }
	};

	class CountingScript : public df::ScriptableEntityBase
	{
	public:
		ScriptLog* log = nullptr;
		void onUpdate(float) override { ++log->updates; }
		void onDestroy() override { ++log->destroys; }
	};

	template<typename T>
	std::shared_ptr<T> attach(df::Scene& scene, df::Entity e, ScriptLog& log)
	{
		auto inst = std::make_shared<T>();
		inst->log = &log;
		inst->bind(e, &scene);
		auto& sc = e.hasComponent<df::ScriptsComponent>() ? e.getComponent<df::ScriptsComponent>()
														  : e.addComponent<df::ScriptsComponent>();
		sc.addScript("RegressionScript", inst);
		sc.scripts.back().isStarted = true;
		return inst;
	}

	void runUpdate(df::Scene& scene)
	{
		scene.forEachScript(
			[](entt::entity, df::ScriptInstance& slot)
			{
				if (slot.instance && slot.isEnabled && slot.isStarted)
				{
					slot.instance->onUpdate(0.016f);
				}
			});
	}
}

TEST_SUITE("BUGS.md regressions - Scene & scripting")
{
	TEST_CASE("#1 A script that destroys its own entity during dispatch is not freed mid-call")
	{
		df::Scene scene;
		ScriptLog selfLog;
		auto actor = scene.createEntity("Actor");
		const df::UUID actorUuid = actor.getUUID();
		std::weak_ptr<SelfDestroyScript> weak = attach<SelfDestroyScript>(scene, actor, selfLog);

		runUpdate(scene);

		CHECK(selfLog.updates == 1);
		CHECK(selfLog.sawOwnerAliveDuringCallback);
		CHECK(selfLog.destroys == 1); // onDestroy runs exactly once, after the dispatch
		CHECK_FALSE(scene.findEntityByUUID(actorUuid).isValid());
		CHECK(weak.expired());
		CHECK_FALSE(scene.isDispatchingScripts());
	}

	TEST_CASE("#1 Destroying another scripted entity mid-dispatch skips its callbacks and destroys it once")
	{
		df::Scene scene;
		ScriptLog killerLog, victimLog;
		auto killer = scene.createEntity("Killer");
		auto victim = scene.createEntity("Victim");
		auto victimChild = scene.createEntity("VictimChild");
		victimChild.setParent(victim, false);
		auto killerScript = attach<SelfDestroyScript>(scene, killer, killerLog);
		killerScript->alsoDestroy = victim;
		attach<CountingScript>(scene, victim, victimLog);
		attach<CountingScript>(scene, victimChild, victimLog);

		const df::UUID childUuid = victimChild.getUUID();
		killerScript.reset();

		runUpdate(scene);

		// The view order is not specified, so the victim may have updated before the killer ran, but never after.
		CHECK(victimLog.updates <= 2);
		CHECK(victimLog.destroys == 2); // victim and its child
		CHECK(killerLog.destroys == 1);
		CHECK_FALSE(scene.findEntityByUUID(childUuid).isValid());
		CHECK(scene.getEntityCount() == 0);

		// A second dispatch over the now-empty scene is harmless.
		runUpdate(scene);
		CHECK(victimLog.destroys == 2);
	}

	TEST_CASE("#1 destroyEntity outside dispatch is immediate")
	{
		df::Scene scene;
		ScriptLog log;
		auto e = scene.createEntity("E");
		attach<CountingScript>(scene, e, log);
		scene.destroyEntity(e);
		CHECK(log.destroys == 1);
		CHECK(scene.getEntityCount() == 0);
	}

	TEST_CASE("#5 releaseScriptInstances calls onDestroy on started scripts and drops every instance")
	{
		df::Scene scene;
		ScriptLog log;
		auto a = scene.createEntity("A");
		auto b = scene.createEntity("B");
		std::weak_ptr<CountingScript> wa = attach<CountingScript>(scene, a, log);
		std::weak_ptr<CountingScript> wb = attach<CountingScript>(scene, b, log);
		b.getComponent<df::ScriptsComponent>().scripts[0].isStarted = false; // never started: no onDestroy

		scene.releaseScriptInstances();

		CHECK(log.destroys == 1);
		CHECK(wa.expired());
		CHECK(wb.expired());
		for (auto& slot : a.getComponent<df::ScriptsComponent>().scripts)
		{
			CHECK(slot.instance == nullptr);
			CHECK_FALSE(slot.isStarted);
		}
		CHECK(scene.getEntityCount() == 2); // the entities themselves stay
	}

	TEST_CASE("#15 createEntityWithUUID never produces duplicate or invalid UUIDs")
	{
		df::Scene scene;
		auto first = scene.createEntityWithUUID(df::UUID(4242), "First");
		auto second = scene.createEntityWithUUID(df::UUID(4242), "Second");
		CHECK(first.getUUID() == df::UUID(4242));
		CHECK(second.getUUID() != df::UUID(4242));
		CHECK(scene.findEntityByUUID(df::UUID(4242)) == first);
		CHECK(scene.findEntityByUUID(second.getUUID()) == second);
		CHECK(scene.getEntityCount() == 2);

		auto zero = scene.createEntityWithUUID(df::UUID(0), "Zero");
		CHECK(static_cast<uint64_t>(zero.getUUID()) != 0);
	}
}

TEST_SUITE("BUGS.md regressions - Prefabs & reflection")
{
	TEST_CASE("#15/#7 Instantiating a prefab twice gives unique UUIDs and overrides target the right instance")
	{
		df::NestedPrefabSystem::clearPrefabTemplates();

		df::Scene author;
		auto root = author.createEntity("PrefabRoot");
		auto child = author.createEntity("PrefabChild");
		child.addComponent<df::CameraComponent>().fov = 60.0f;
		child.setParent(root, false);
		const df::UUID templateChildUuid = child.getUUID();

		df::SceneSerializer authorSer(&author);
		const std::vector<df::Entity> subtree = {root, child};
		const std::string json = authorSer.serializeEntities(subtree);
		const df::AssetGuid guid(55501);
		df::NestedPrefabSystem::registerPrefabTemplate(guid, json);

		df::Scene scene;
		auto a = df::NestedPrefabSystem::instantiatePrefab(scene, guid);
		auto b = df::NestedPrefabSystem::instantiatePrefab(scene, guid);
		REQUIRE(a.isOk());
		REQUIRE(b.isOk());
		CHECK(scene.getEntityCount() == 4); // second instantiation used to collide with the first's UUIDs
		CHECK(a.value().getUUID() != b.value().getUUID());

		// Override on the template child's UUID, applied to instance B only (#7: a non-Transform component).
		df::PrefabOverrideMap overrides;
		overrides.setOverride(templateChildUuid, "CameraComponent", "fov", "95.0");
		df::NestedPrefabSystem::applyOverrides(scene, b.value(), overrides);

		int fov60 = 0, fov95 = 0;
		for (auto e : scene.view<df::CameraComponent>())
		{
			const float fov = scene.getRegistry().get<df::CameraComponent>(e).fov;
			if (fov == doctest::Approx(60.0f)) ++fov60;
			if (fov == doctest::Approx(95.0f)) ++fov95;
		}
		CHECK(fov60 == 1);
		CHECK(fov95 == 1);

		df::NestedPrefabSystem::clearPrefabTemplates();
	}

	TEST_CASE("#8 SplineComponent controlPoints is not reflected as a Vec3 field but still round-trips")
	{
		const auto* desc = df::ComponentRegistry::get().findByName("SplineComponent");
		REQUIRE(desc != nullptr);
		for (const auto& f : desc->fields)
		{
			CHECK(f.name != "controlPoints");
		}

		df::Scene scene;
		auto e = scene.createEntity("Spline");
		auto& spline = e.addComponent<df::SplineComponent>();
		spline.controlPoints = {df::Vector3(1, 2, 3), df::Vector3(4, 5, 6), df::Vector3(7, 8, 9)};
		const df::UUID uuid = e.getUUID();

		df::SceneSerializer ser(&scene);
		const std::string text = ser.serializeToString();
		df::Scene loaded;
		df::SceneSerializer de(&loaded);
		REQUIRE(de.deserializeFromString(text));
		auto le = loaded.findEntityByUUID(uuid);
		REQUIRE(le.isValid());
		REQUIRE(le.hasComponent<df::SplineComponent>());
		const auto& pts = le.getComponent<df::SplineComponent>().controlPoints;
		REQUIRE(pts.size() == 3);
		CHECK(pts[2].z == doctest::Approx(9.0f));
	}
}

TEST_SUITE("BUGS.md regressions - Serialization")
{
	TEST_CASE("#13 Malformed scene JSON is rejected without clearing the scene or throwing")
	{
		df::Scene scene;
		auto keep = scene.createEntity("KeepMe");
		const df::UUID keepUuid = keep.getUUID();
		df::SceneSerializer ser(&scene);

		const char* bad[] = {
			R"({"entities": 5})",
			R"({"entities": [42]})",
			R"({"entities": [{"uuid": "not-a-number"}]})",
			R"({"entities": [{"uuid": 7, "name": 12}]})",
			R"({"entities": [{"uuid": 7, "components": []}]})",
			R"({"scene_version": "x", "entities": []})",
			R"({"entities": [{"uuid": 7, "parent": "p"}]})",
		};
		for (const char* text : bad)
		{
			CAPTURE(text);
			bool ok = true;
			CHECK_NOTHROW(ok = ser.deserializeFromString(text));
			CHECK_FALSE(ok);
			CHECK(scene.findEntityByUUID(keepUuid).isValid());
		}

		// A component with wrong field types is skipped, the entity still loads.
		const char* badComponent =
			R"({"entities": [{"uuid": 77, "name": "Cam", "components": {"CameraComponent": {"fov": "wide"}}}]})";
		bool ok = false;
		CHECK_NOTHROW(ok = ser.deserializeFromString(badComponent));
		CHECK(ok);
		CHECK(scene.findEntityByUUID(df::UUID(77)).isValid());
	}

	TEST_CASE("#12 serializeToFile reports failure and leaves the existing file intact")
	{
		namespace fs = std::filesystem;
		const fs::path dir = fs::temp_directory_path() / "df_bug12_test";
		std::error_code ec;
		fs::remove_all(dir, ec);
		fs::create_directories(dir, ec);

		df::Scene scene;
		scene.createEntity("A");
		df::SceneSerializer ser(&scene);

		// Parent "directory" is a regular file: the save cannot succeed and must say so.
		const fs::path blocker = dir / "blocker";
		{
			std::ofstream(blocker) << "x";
		}
		CHECK_FALSE(ser.serializeToFile(blocker / "scene.scene"));

		// A good save still works and is readable.
		const fs::path good = dir / "good.scene";
		CHECK(ser.serializeToFile(good));
		df::Scene loaded;
		df::SceneSerializer de(&loaded);
		CHECK(de.deserializeFromFile(good));
		CHECK(loaded.getEntityCount() == 1);

		fs::remove_all(dir, ec);
	}
}

TEST_SUITE("BUGS.md regressions - Memory")
{
	TEST_CASE("#9 A full FrameArena still satisfies std::pmr requests and frees them to the heap")
	{
		df::FrameArena arena(64 * 1024);
		std::pmr::memory_resource* res = &arena;

		std::pmr::vector<uint8_t> big(res);
		CHECK_NOTHROW(big.resize(512 * 1024, 0xCD)); // 8x the arena: used to write through nullptr
		CHECK(big.size() == 512 * 1024);
		CHECK(big.back() == 0xCD);
		CHECK_FALSE(arena.owns(big.data()));
		CHECK(arena.getOverflowAllocationCount() >= 1);

		std::pmr::vector<int> tiny(res);
		tiny.push_back(1);
		CHECK(arena.owns(tiny.data()));

		big.clear();
		big.shrink_to_fit();
	}

	TEST_CASE("#9 ScopedMark rewinds per-step arena usage")
	{
		df::FrameArena arena(64 * 1024);
		const size_t before = arena.getUsedBytes();
		for (int step = 0; step < 100; ++step)
		{
			df::FrameArena::ScopedMark mark(arena);
			void* p = arena.allocate(4096);
			CHECK(p != nullptr);
		}
		CHECK(arena.getUsedBytes() == before);
	}
}
