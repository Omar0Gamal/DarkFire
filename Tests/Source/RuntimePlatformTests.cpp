// Runtime platform tests: input, layer stack and project config (same suite as RuntimePhysicsTests.cpp).
#include <doctest/doctest.h>
#include "Engine/Platform/Input.h"
#include "Engine/Platform/KeyCodes.h"
#include "Engine/Runtime/LayerStack.h"
#include "Engine/Runtime/Config.h"
#include "Engine/Core/Scripting/ScriptableEntity.h"
#include "Engine/Core/Scripting/ScriptRegistry.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Serialization/SceneSerializer.h"
#include "Engine/Physics/PhysicsWorld.h"
#include "Engine/Core/Math/Math.h"
#include <memory>
#include <cmath>

using df::Vector3;

TEST_SUITE("Milestone P5: Runtime, Scripting & Physics")
{
	TEST_CASE("P5.1 - Input subsystem queries and frame deltas")
	{
		df::platform::Input::init();

		CHECK_FALSE(df::platform::Input::isKeyPressed(df::platform::KeyCode::W));
		CHECK_FALSE(df::platform::Input::isKeyJustPressed(df::platform::KeyCode::W));

		df::platform::Input::onKeyDown(df::platform::KeyCode::W);
		CHECK(df::platform::Input::isKeyPressed(df::platform::KeyCode::W));
		CHECK(df::platform::Input::isKeyJustPressed(df::platform::KeyCode::W));

		// Advance frame
		df::platform::Input::newFrame();
		CHECK(df::platform::Input::isKeyPressed(df::platform::KeyCode::W));
		CHECK_FALSE(df::platform::Input::isKeyJustPressed(df::platform::KeyCode::W));

		df::platform::Input::onKeyUp(df::platform::KeyCode::W);
		CHECK_FALSE(df::platform::Input::isKeyPressed(df::platform::KeyCode::W));
		CHECK(df::platform::Input::isKeyJustReleased(df::platform::KeyCode::W));

		// Mouse testing
		df::platform::Input::onMouseMove(100.0f, 200.0f);
		df::platform::Input::onMouseMove(120.0f, 210.0f);
		CHECK(df::platform::Input::getMousePosition().x == doctest::Approx(120.0f));
		CHECK(df::platform::Input::getMousePosition().y == doctest::Approx(210.0f));
		CHECK(df::platform::Input::getMouseDelta().x == doctest::Approx(20.0f));
		CHECK(df::platform::Input::getMouseDelta().y == doctest::Approx(10.0f));

		df::platform::Input::newFrame();
		CHECK(df::platform::Input::getMouseDelta().x == doctest::Approx(0.0f));
		CHECK(df::platform::Input::getMouseDelta().y == doctest::Approx(0.0f));
	}

	TEST_CASE("P5.1 - LayerStack ordering and lifecycle")
	{
		struct DummyLayer : public df::runtime::Layer
		{
			bool attached = false;
			int updateCount = 0;
			int fixedCount = 0;

			explicit DummyLayer(std::string name)
				: Layer(std::move(name))
			{
			}

			void onAttach() override { attached = true; }
			void onDetach() override { attached = false; }
			void onUpdate(float dt) override
			{
				(void)dt;
				++updateCount;
			}
			void onFixedUpdate(float fixedDt) override
			{
				(void)fixedDt;
				++fixedCount;
			}
		};

		df::runtime::LayerStack stack;
		auto layer1 = std::make_shared<DummyLayer>("L1");
		auto layer2 = std::make_shared<DummyLayer>("L2");
		auto overlay = std::make_shared<DummyLayer>("Overlay");

		stack.pushLayer(layer1);
		stack.pushOverlay(overlay);
		stack.pushLayer(layer2);

		CHECK(layer1->attached);
		CHECK(layer2->attached);
		CHECK(overlay->attached);

		// Order should be layer1, layer2, overlay
		std::vector<std::string> names;
		for (auto& l : stack)
		{
			names.push_back(l->getName());
		}
		REQUIRE(names.size() == 3);
		CHECK(names[0] == "L1");
		CHECK(names[1] == "L2");
		CHECK(names[2] == "Overlay");

		stack.clear();
		CHECK_FALSE(layer1->attached);
		CHECK_FALSE(layer2->attached);
		CHECK_FALSE(overlay->attached);
	}

	TEST_CASE("P5.1 - ProjectConfig serialization round-trip")
	{
		df::runtime::ProjectConfig cfg;
		cfg.name = "TestProject";
		cfg.version = "2.1.0";
		cfg.windowTitle = "My Game";
		cfg.windowWidth = 1920;
		cfg.windowHeight = 1080;
		cfg.gravity = Vector3(0.0f, -15.0f, 0.0f);
		cfg.fixedTimeStep = 1.0f / 120.0f;
		cfg.collisionMatrix[0] = 0x0001;

		std::filesystem::path tempPath = "bin/TestProject.dfproj";
		auto saveRes = cfg.save(tempPath);
		REQUIRE(saveRes.isOk());

		auto loadRes = df::runtime::ProjectConfig::load(tempPath);
		REQUIRE(loadRes.isOk());

		const auto& loaded = loadRes.value();
		CHECK(loaded.name == "TestProject");
		CHECK(loaded.version == "2.1.0");
		CHECK(loaded.windowTitle == "My Game");
		CHECK(loaded.windowWidth == 1920);
		CHECK(loaded.windowHeight == 1080);
		CHECK(loaded.gravity.y == doctest::Approx(-15.0f));
		CHECK(loaded.fixedTimeStep == doctest::Approx(1.0f / 120.0f));
		CHECK(loaded.collisionMatrix[0] == 0x0001);

		std::filesystem::remove(tempPath);
	}
}
