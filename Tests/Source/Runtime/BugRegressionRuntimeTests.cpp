// Regression tests for the Critical/High entries of BUGS.md in physics, input, audio and the DDGI BVH cache.
#include <doctest/doctest.h>
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Physics/PhysicsWorld.h"
#include "Engine/Physics/CharacterController.h"
#include "Engine/Platform/Window.h"
#include "Engine/Platform/Input.h"
#include "Engine/Platform/KeyCodes.h"
#include "Engine/Audio/AudioSystem.h"
#include "Engine/Renderer/Passes/DDGIBVHBuilder.h"
#include <cmath>
#include <vector>

using df::Vector3;

namespace
{
	df::Entity addStaticBox(df::Scene& scene, const char* name, const Vector3& pos, const Vector3& size)
	{
		auto e = scene.createEntity(name);
		e.getComponent<df::TransformComponent>().position = pos;
		auto& col = e.addComponent<df::ColliderComponent>();
		col.shape = df::ColliderShape::Box;
		col.size = size;
		return e;
	}

	// Bit 24 of a key message's lParam is the extended-key flag; bits 16-23 are the scancode.
	LPARAM keyLParam(uint32_t scancode, bool extended)
	{
		return static_cast<LPARAM>((scancode << 16) | (extended ? (1u << 24) : 0u) | 1u);
	}
}

TEST_SUITE("BUGS.md regressions - Physics")
{
	TEST_CASE("#19 A huge ground collider still collides with bodies far from the origin")
	{
		df::physics::PhysicsWorld physics;
		physics.init(Vector3(0.0f, 0.0f, 0.0f), 1.0f / 60.0f);
		df::Scene scene;

		// 4 km ground: spans far more broadphase cells than the per-collider cap, so it used to be clamped and
		// silently dropped from every pair outside the first few cells.
		addStaticBox(scene, "HugeGround", Vector3(0.0f, -0.5f, 0.0f), Vector3(4000.0f, 1.0f, 4000.0f));

		auto sphere = scene.createEntity("FarSphere");
		auto& t = sphere.getComponent<df::TransformComponent>();
		t.position = Vector3(1500.0f, -0.05f, -1200.0f);
		auto& col = sphere.addComponent<df::ColliderComponent>();
		col.shape = df::ColliderShape::Sphere;
		col.radius = 0.5f;
		auto& rb = sphere.addComponent<df::RigidbodyComponent>();
		rb.mass = 1.0f;
		rb.restitution = 0.0f;
		rb.useGravity = false;

		physics.step(scene, 1.0f / 60.0f);
		CHECK(t.position.y == doctest::Approx(0.5f).epsilon(0.01f));
	}

	TEST_CASE("#19 Non-finite collider bounds do not corrupt the broadphase")
	{
		df::physics::PhysicsWorld physics;
		physics.init(Vector3(0.0f, -9.81f, 0.0f), 1.0f / 60.0f);
		df::Scene scene;
		addStaticBox(scene, "Ground", Vector3(0.0f, -0.5f, 0.0f), Vector3(50.0f, 1.0f, 50.0f));
		auto bad = addStaticBox(scene, "NaNBox", Vector3(NAN, 0.0f, 0.0f), Vector3(1.0f, 1.0f, 1.0f));
		(void)bad;

		auto sphere = scene.createEntity("Sphere");
		auto& t = sphere.getComponent<df::TransformComponent>();
		t.position = Vector3(0.0f, -0.05f, 0.0f);
		sphere.addComponent<df::ColliderComponent>().shape = df::ColliderShape::Sphere;
		sphere.getComponent<df::ColliderComponent>().radius = 0.5f;
		auto& rb = sphere.addComponent<df::RigidbodyComponent>();
		rb.useGravity = false;
		rb.restitution = 0.0f;

		CHECK_NOTHROW(physics.step(scene, 1.0f / 60.0f));
		CHECK(std::isfinite(t.position.y));
		CHECK(t.position.y >= 0.45f);
	}

	TEST_CASE("#21 The character controller collides with geometry at head height, not just its feet")
	{
		df::physics::PhysicsWorld physics;
		physics.init(Vector3(0.0f, -9.81f, 0.0f), 1.0f / 60.0f);
		df::Scene scene;

		addStaticBox(scene, "Ground", Vector3(0.0f, 0.0f, 0.0f), Vector3(100.0f, 1.0f, 100.0f)); // top at y = 0.5
		// A beam whose underside (y = 1.6) is well above the feet sphere but inside the 1.8 m capsule.
		addStaticBox(scene, "Beam", Vector3(1.5f, 1.85f, 0.0f), Vector3(0.2f, 0.5f, 6.0f));

		auto player = scene.createEntity("Player");
		auto& pt = player.getComponent<df::TransformComponent>();
		pt.position = Vector3(0.0f, 0.9f, 0.0f); // pivot = feet sphere center, resting on the ground

		df::physics::CharacterControllerParams params;
		params.radius = 0.4f;
		params.height = 1.8f;
		params.stepHeight = 0.35f;
		params.groundAdhesionDistance = 0.5f;
		df::physics::KinematicCharacterController controller(params);

		for (int i = 0; i < 40; ++i)
		{
			controller.move(scene, physics, player, Vector3(0.1f, 0.0f, 0.0f), 1.0f / 60.0f);
		}

		// The beam's near face is at x = 1.4; the capsule (radius 0.4) must stop at about x = 1.0.
		CHECK(pt.position.x < 1.1f);
		CHECK(pt.position.x > 0.5f);
	}
}

TEST_SUITE("BUGS.md regressions - Input")
{
	TEST_CASE("#18 Generic VK_SHIFT/VK_CONTROL/VK_MENU messages map to the left/right KeyCodes")
	{
		using df::platform::Input;
		using df::platform::KeyCode;
		using df::platform::Window;
		Input::init();

		CHECK(Window::translateKeyMessage(VK_CONTROL, keyLParam(0x1D, false)) == KeyCode::LeftControl);
		CHECK(Window::translateKeyMessage(VK_CONTROL, keyLParam(0x1D, true)) == KeyCode::RightControl);
		CHECK(Window::translateKeyMessage(VK_SHIFT, keyLParam(0x2A, false)) == KeyCode::LeftShift);
		CHECK(Window::translateKeyMessage(VK_SHIFT, keyLParam(0x36, false)) == KeyCode::RightShift);
		CHECK(Window::translateKeyMessage(VK_MENU, keyLParam(0x38, false)) == KeyCode::LeftAlt);
		CHECK(Window::translateKeyMessage(VK_MENU, keyLParam(0x38, true)) == KeyCode::RightAlt);

		// Ctrl+S used to be unreachable: the down event arrived as VK_CONTROL, which no KeyCode matched.
		CHECK(Window::dispatchKeyMessage(WM_KEYDOWN, VK_CONTROL, keyLParam(0x1D, false)));
		CHECK(Input::isKeyPressed(KeyCode::LeftControl));
		CHECK(Window::dispatchKeyMessage(WM_KEYUP, VK_CONTROL, keyLParam(0x1D, false)));
		CHECK_FALSE(Input::isKeyPressed(KeyCode::LeftControl));

		// Alt arrives as WM_SYSKEYDOWN.
		CHECK(Window::dispatchKeyMessage(WM_SYSKEYDOWN, VK_MENU, keyLParam(0x38, true)));
		CHECK(Input::isKeyPressed(KeyCode::RightAlt));
		CHECK(Window::dispatchKeyMessage(WM_SYSKEYUP, VK_MENU, keyLParam(0x38, true)));
		CHECK_FALSE(Input::isKeyPressed(KeyCode::RightAlt));

		CHECK_FALSE(Window::dispatchKeyMessage(WM_MOUSEMOVE, 0, 0));
		Input::newFrame();
	}
}

TEST_SUITE("BUGS.md regressions - Audio")
{
	TEST_CASE("#22 A sound on the listener's right is panned to the right ear")
	{
		auto& audio = df::audio::AudioSystem::get();
		if (!audio.isInitialized())
		{
			REQUIRE(audio.init());
		}

		df::Scene scene;
		auto listener = scene.createEntity("Listener");
		listener.getComponent<df::TransformComponent>().position = Vector3(0.0f, 0.0f, 0.0f);
		listener.addComponent<df::AudioListenerComponent>().active = true;
		audio.update(scene, 1.0f / 60.0f);

		// Engine: +X right, +Z forward. miniaudio listener space: +X right ear, -Z ahead.
		const Vector3 right = audio.toListenerSpace(Vector3(5.0f, 0.0f, 0.0f));
		const Vector3 ahead = audio.toListenerSpace(Vector3(0.0f, 0.0f, 5.0f));
		CHECK(right.x > 4.0f);
		CHECK(ahead.z < -4.0f);
		CHECK(std::abs(ahead.x) < 0.01f);
	}
}

TEST_SUITE("BUGS.md regressions - DDGI BVH cache")
{
	TEST_CASE("#28 Moving a mesh changes the transform hash but not the topology hash")
	{
		using namespace df::renderer::detail;
		std::vector<DDGIBVHSourceMesh> sources(2);
		sources[0].meshPath = "a.obj";
		sources[1].meshPath = "b.obj";

		const uint64_t scene0 = computeDDGIBVHSceneHash(sources);
		const uint64_t topo0 = computeDDGIBVHTopologyHash(sources);

		sources[1].world = df::math::Matrix::CreateTranslation(3.0f, 0.0f, 0.0f);
		CHECK(computeDDGIBVHSceneHash(sources) != scene0);
		CHECK(computeDDGIBVHTopologyHash(sources) == topo0); // no probe-history reset for a moving object

		sources[1].meshPath = "c.obj";
		CHECK(computeDDGIBVHTopologyHash(sources) != topo0);

		sources.pop_back();
		CHECK(computeDDGIBVHTopologyHash(sources) != topo0);
	}
}
