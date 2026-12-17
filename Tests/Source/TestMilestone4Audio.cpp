#include <doctest/doctest.h>
#include "Engine/Audio/AudioSystem.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"
#include <filesystem>
#include <cmath>

TEST_CASE("Milestone 4.3 & 4.4: Audio Mix Buses, Doppler & Parameter Smoothing")
{
	auto& audio = Audio::AudioSystem::Get();
	bool initialized = audio.init();
	CHECK(initialized == true);
	CHECK(audio.isInitialized() == true);

	// Test bus volume controls
	audio.setBusVolume(Core::AudioBus::Master, 0.9f);
	CHECK(audio.getBusVolume(Core::AudioBus::Master) == doctest::Approx(0.9f));

	audio.setBusVolume(Core::AudioBus::SFX, 0.75f);
	CHECK(audio.getBusVolume(Core::AudioBus::SFX) == doctest::Approx(0.75f));

	audio.setBusVolume(Core::AudioBus::Engine, 0.85f);
	CHECK(audio.getBusVolume(Core::AudioBus::Engine) == doctest::Approx(0.85f));

	audio.setBusVolume(Core::AudioBus::Music, 0.6f);
	CHECK(audio.getBusVolume(Core::AudioBus::Music) == doctest::Approx(0.6f));

	// Test audio scene update, velocity tracking & smoothing
	Core::Scene scene;

	// Listener entity
	auto listenerEnt = scene.createEntity("Listener");
	auto& lTc = listenerEnt.getComponent<Core::TransformComponent>();
	lTc.position = Core::Vector3(0.0f, 0.0f, 0.0f);
	auto& listener = listenerEnt.addComponent<Core::AudioListenerComponent>();
	listener.active = true;
	listener.masterVolume = 1.0f;

	// Sound source entity
	auto soundEnt = scene.createEntity("VehicleEngine");
	auto& sTc = soundEnt.getComponent<Core::TransformComponent>();
	sTc.position = Core::Vector3(0.0f, 0.0f, 10.0f);
	auto& audioComp = soundEnt.addComponent<Core::AudioSourceComponent>();
	audioComp.clipPath = "builtin:ocean_waves";
	audioComp.bus = Core::AudioBus::Engine;
	audioComp.volume = 0.5f;
	audioComp.pitch = 1.0f;
	audioComp.dopplerFactor = 1.5f;
	audioComp.spatialize3D = true;
	audioComp.playOnStart = true;

	// Initial tick
	audio.update(scene, 0.016f);

	// Slew volume and pitch smoothly
	audioComp.setVolumeSmooth(1.0f, 10.0f);
	audioComp.setPitchSmooth(2.0f, 10.0f);
	CHECK(audioComp.targetVolume == doctest::Approx(1.0f));
	CHECK(audioComp.targetPitch == doctest::Approx(2.0f));

	// Move listener and sound to simulate high-speed pass-by (Doppler)
	lTc.position = Core::Vector3(0.0f, 0.0f, 2.0f);
	sTc.position = Core::Vector3(0.0f, 0.0f, 5.0f);
	audio.update(scene, 0.016f);

	// Slew progress
	audio.update(scene, 0.1f);

	audio.shutdown();
	CHECK(audio.isInitialized() == false);
}

TEST_CASE("Milestone 4.4: Audio Teleport Velocity Spike Prevention")
{
	auto& audio = Audio::AudioSystem::Get();
	bool initialized = audio.init();
	CHECK(initialized == true);

	Core::Scene scene;

	// Listener entity
	auto listenerEnt = scene.createEntity("Listener");
	auto& lTc = listenerEnt.getComponent<Core::TransformComponent>();
	lTc.position = Core::Vector3(0.0f, 0.0f, 0.0f);
	auto& listener = listenerEnt.addComponent<Core::AudioListenerComponent>();
	listener.active = true;
	listener.masterVolume = 1.0f;

	// Sound source entity
	auto soundEnt = scene.createEntity("Vehicle");
	auto& sTc = soundEnt.getComponent<Core::TransformComponent>();
	sTc.position = Core::Vector3(0.0f, 0.0f, 10.0f);
	auto& audioComp = soundEnt.addComponent<Core::AudioSourceComponent>();
	audioComp.clipPath = "builtin:ocean_waves";
	audioComp.bus = Core::AudioBus::SFX;
	audioComp.volume = 0.8f;
	audioComp.pitch = 1.0f;
	audioComp.spatialize3D = true;
	audioComp.playOnStart = true;

	// Frame 0: Initial update (initializes baseline positions with zero velocity)
	audio.update(scene, 0.016f);
	CHECK(audio.getListenerVelocity().Length() == doctest::Approx(0.0f));
	CHECK(audio.getSourceVelocity(soundEnt).Length() == doctest::Approx(0.0f));

	// Frame 1: Move listener and sound normally
	// Listener moves by +1m along Z in 16ms (~62.5 m/s)
	lTc.position = Core::Vector3(0.0f, 0.0f, 1.0f);
	// Sound moves by -2m along Z in 16ms (~ -125 m/s)
	sTc.position = Core::Vector3(0.0f, 0.0f, 8.0f);
	audio.update(scene, 0.016f);

	Core::Vector3 lVel = audio.getListenerVelocity();
	Core::Vector3 sVel = audio.getSourceVelocity(soundEnt);
	CHECK(lVel.z == doctest::Approx(62.5f).epsilon(0.01f));
	CHECK(sVel.z == doctest::Approx(-125.0f).epsilon(0.01f));

	// Frame 2: Teleport listener and sound over large distances (e.g. 500m and 1000m)
	// Without teleport protection, finite difference would produce ~31,250 m/s and 62,500 m/s (Doppler Mach explosion!)
	lTc.teleport(Core::Vector3(500.0f, 10.0f, 20.0f));
	sTc.teleport(Core::Vector3(-1000.0f, 5.0f, -50.0f));
	audio.update(scene, 0.016f);

	// Velocity MUST be reset to zero immediately! Zero spike!
	Core::Vector3 lVelPostTeleport = audio.getListenerVelocity();
	Core::Vector3 sVelPostTeleport = audio.getSourceVelocity(soundEnt);
	CHECK(lVelPostTeleport.x == doctest::Approx(0.0f));
	CHECK(lVelPostTeleport.y == doctest::Approx(0.0f));
	CHECK(lVelPostTeleport.z == doctest::Approx(0.0f));
	CHECK(sVelPostTeleport.x == doctest::Approx(0.0f));
	CHECK(sVelPostTeleport.y == doctest::Approx(0.0f));
	CHECK(sVelPostTeleport.z == doctest::Approx(0.0f));

	// Frame 3: Normal motion resumes cleanly from the new teleported location
	lTc.position += Core::Vector3(0.0f, 0.0f, 0.5f);
	sTc.position += Core::Vector3(0.0f, 0.0f, -1.0f);
	audio.update(scene, 0.016f);

	Core::Vector3 lVelResume = audio.getListenerVelocity();
	Core::Vector3 sVelResume = audio.getSourceVelocity(soundEnt);
	CHECK(lVelResume.z == doctest::Approx(31.25f).epsilon(0.01f));
	CHECK(sVelResume.z == doctest::Approx(-62.5f).epsilon(0.01f));

	audio.shutdown();
}

TEST_CASE("Milestone 4.4: Data-Driven Mix Buses & Cyclic Routing Rejection")
{
	auto& audio = Audio::AudioSystem::Get();
	bool initialized = audio.init();
	CHECK(initialized == true);

	// Verify standard default buses exist and control volume
	audio.setBusVolume(Core::AudioBus::Master, 0.9f);
	CHECK(audio.getBusVolume(Core::AudioBus::Master) == doctest::Approx(0.9f));
	CHECK(audio.getBusVolume("Master") == doctest::Approx(0.9f));

	audio.setBusVolume(Core::AudioBus::SFX, 0.8f);
	CHECK(audio.getBusVolume(Core::AudioBus::SFX) == doctest::Approx(0.8f));
	CHECK(audio.getBusVolume("SFX") == doctest::Approx(0.8f));

	// Register custom sub-buses under "SFX"
	CHECK(audio.registerBus("Weapons", "SFX") == true);
	CHECK(audio.registerBus("UI", "SFX") == true);
	CHECK(audio.registerBus("Explosions", "Weapons") == true);

	// Cycle rejection & invalid parent validation
	CHECK(audio.registerBus("SFX", "SFX") == false);                  // Self-parenting
	CHECK(audio.registerBus("Weapons", "Weapons") == false);          // Self-parenting
	CHECK(audio.registerBus("Master", "Weapons") == false);           // Cycle: Weapons -> SFX -> Master
	CHECK(audio.registerBus("SFX", "Explosions") == false);           // Cycle: Explosions -> Weapons -> SFX
	CHECK(audio.registerBus("Weapons", "Explosions") == false);       // Cycle: Explosions -> Weapons
	CHECK(audio.registerBus("Orphan", "NonExistentParent") == false); // Non-existent parent

	// Volume controls on custom buses
	audio.setBusVolume("Weapons", 0.65f);
	CHECK(audio.getBusVolume("Weapons") == doctest::Approx(0.65f));

	audio.setBusVolume("UI", 0.5f);
	CHECK(audio.getBusVolume("UI") == doctest::Approx(0.5f));

	// Mute controls
	CHECK(audio.isBusMuted("Weapons") == false);
	audio.setBusMuted("Weapons", true);
	CHECK(audio.isBusMuted("Weapons") == true);
	// Volume value is preserved while muted
	CHECK(audio.getBusVolume("Weapons") == doctest::Approx(0.65f));

	audio.setBusMuted("Weapons", false);
	CHECK(audio.isBusMuted("Weapons") == false);
	CHECK(audio.getBusVolume("Weapons") == doctest::Approx(0.65f));

	// Audio source routing to custom bus
	Core::Scene scene;
	auto soundEnt = scene.createEntity("Gunshot");
	auto& sTc = soundEnt.getComponent<Core::TransformComponent>();
	sTc.position = Core::Vector3(0.0f, 0.0f, 5.0f);
	auto& audioComp = soundEnt.addComponent<Core::AudioSourceComponent>();
	audioComp.clipPath = "builtin:ocean_waves";
	audioComp.customBusName = "Weapons";
	audioComp.volume = 0.7f;
	audioComp.playOnStart = true;

	audio.update(scene, 0.016f);

	audio.shutdown();
}

TEST_CASE("Milestone 4.4: Audio Bus Solo, Mute & JSON Persistence")
{
	auto& audio = Audio::AudioSystem::Get();
	bool initialized = audio.init();
	CHECK(initialized == true);

	// Setup bus hierarchy:
	// Master
	//  ├── SFX
	//  │    ├── Weapons
	//  │    └── UI
	//  ├── Music
	//  └── Ambient
	CHECK(audio.registerBus("Weapons", "SFX") == true);
	CHECK(audio.registerBus("UI", "SFX") == true);

	audio.setBusVolume("Master", 1.0f);
	audio.setBusVolume("SFX", 0.9f);
	audio.setBusVolume("Weapons", 0.75f);
	audio.setBusVolume("UI", 0.5f);
	audio.setBusVolume("Music", 0.8f);
	audio.setBusVolume("Ambient", 0.7f);

	// Baseline effective volumes
	CHECK(audio.getBusEffectiveVolume("Master") == doctest::Approx(1.0f));
	CHECK(audio.getBusEffectiveVolume("SFX") == doctest::Approx(0.9f));
	CHECK(audio.getBusEffectiveVolume("Weapons") == doctest::Approx(0.75f));
	CHECK(audio.getBusEffectiveVolume("UI") == doctest::Approx(0.5f));
	CHECK(audio.getBusEffectiveVolume("Music") == doctest::Approx(0.8f));
	CHECK(audio.getBusEffectiveVolume("Ambient") == doctest::Approx(0.7f));

	// Solo "Weapons"
	CHECK(audio.isBusSolo("Weapons") == false);
	audio.setBusSolo("Weapons", true);
	CHECK(audio.isBusSolo("Weapons") == true);

	// Verify solo rules:
	// - "Weapons" (soloed): active, effective volume preserved
	CHECK(audio.getBusEffectiveVolume("Weapons") == doctest::Approx(0.75f));
	CHECK(audio.getBusVolume("Weapons") == doctest::Approx(0.75f));

	// - "SFX" (ancestor of soloed bus): active
	CHECK(audio.getBusEffectiveVolume("SFX") == doctest::Approx(0.9f));

	// - "Master" (root / ancestor): active
	CHECK(audio.getBusEffectiveVolume("Master") == doctest::Approx(1.0f));

	// - "UI" (non-soloed sibling under SFX): muted to 0.0f, but stored volume preserved!
	CHECK(audio.getBusVolume("UI") == doctest::Approx(0.5f));
	CHECK(audio.getBusEffectiveVolume("UI") == doctest::Approx(0.0f));

	// - "Music" & "Ambient" (non-soloed siblings under Master): muted to 0.0f
	CHECK(audio.getBusVolume("Music") == doctest::Approx(0.8f));
	CHECK(audio.getBusEffectiveVolume("Music") == doctest::Approx(0.0f));
	CHECK(audio.getBusEffectiveVolume("Ambient") == doctest::Approx(0.0f));

	// Unsolo "Weapons"
	audio.setBusSolo("Weapons", false);
	CHECK(audio.isBusSolo("Weapons") == false);
	CHECK(audio.getBusEffectiveVolume("UI") == doctest::Approx(0.5f));
	CHECK(audio.getBusEffectiveVolume("Music") == doctest::Approx(0.8f));
	CHECK(audio.getBusEffectiveVolume("Ambient") == doctest::Approx(0.7f));

	// Test Mute with hierarchy
	audio.setBusMuted("SFX", true);
	CHECK(audio.isBusMuted("SFX") == true);
	CHECK(audio.getBusEffectiveVolume("SFX") == doctest::Approx(0.0f));
	// Child buses under muted parent also have effective gain 0.0f
	CHECK(audio.getBusEffectiveVolume("Weapons") == doctest::Approx(0.0f));
	CHECK(audio.getBusEffectiveVolume("UI") == doctest::Approx(0.0f));
	// Siblings unaffected by SFX mute
	CHECK(audio.getBusEffectiveVolume("Music") == doctest::Approx(0.8f));

	audio.setBusMuted("SFX", false);
	CHECK(audio.isBusMuted("SFX") == false);
	CHECK(audio.getBusEffectiveVolume("SFX") == doctest::Approx(0.9f));
	CHECK(audio.getBusEffectiveVolume("Weapons") == doctest::Approx(0.75f));

	// JSON Persistence round-trip test
	std::filesystem::path tempConfigPath = std::filesystem::temp_directory_path() / "darkfire_test_buses.json";
	CHECK(audio.saveBusConfiguration(tempConfigPath) == true);
	CHECK(std::filesystem::exists(tempConfigPath) == true);
	CHECK(std::filesystem::file_size(tempConfigPath) > 0);

	// Modify current configuration
	audio.setBusVolume("Weapons", 0.2f);
	audio.setBusVolume("Music", 0.1f);
	audio.setBusMuted("Ambient", true);
	CHECK(audio.getBusVolume("Weapons") == doctest::Approx(0.2f));

	// Load saved configuration and verify restoration
	CHECK(audio.loadBusConfiguration(tempConfigPath) == true);
	CHECK(audio.getBusVolume("Weapons") == doctest::Approx(0.75f));
	CHECK(audio.getBusVolume("Music") == doctest::Approx(0.8f));
	CHECK(audio.isBusMuted("Ambient") == false);
	CHECK(audio.getBusVolume("Ambient") == doctest::Approx(0.7f));

	std::error_code ec;
	std::filesystem::remove(tempConfigPath, ec);

	audio.shutdown();
}

TEST_CASE("Milestone 4.4: High-Frequency Parameter-Update Stress Test")
{
	auto& audio = Audio::AudioSystem::Get();
	bool initialized = audio.init();
	CHECK(initialized == true);

	Core::Scene scene;

	// Listener entity
	auto listenerEnt = scene.createEntity("StressListener");
	auto& lTc = listenerEnt.getComponent<Core::TransformComponent>();
	lTc.position = Core::Vector3(0.0f, 0.0f, 0.0f);
	auto& listener = listenerEnt.addComponent<Core::AudioListenerComponent>();
	listener.active = true;

	// Sound sources across multiple buses
	auto s1 = scene.createEntity("Source1");
	auto& tc1 = s1.getComponent<Core::TransformComponent>();
	tc1.position = Core::Vector3(1.0f, 0.0f, 0.0f);
	auto& ac1 = s1.addComponent<Core::AudioSourceComponent>();
	ac1.clipPath = "builtin:ocean_waves";
	ac1.bus = Core::AudioBus::SFX;
	ac1.volume = 0.5f;
	ac1.pitch = 1.0f;
	ac1.playOnStart = true;

	auto s2 = scene.createEntity("Source2");
	auto& tc2 = s2.getComponent<Core::TransformComponent>();
	tc2.position = Core::Vector3(-1.0f, 0.0f, 0.0f);
	auto& ac2 = s2.addComponent<Core::AudioSourceComponent>();
	ac2.clipPath = "builtin:wind";
	ac2.bus = Core::AudioBus::Ambient;
	ac2.volume = 0.5f;
	ac2.pitch = 1.0f;
	ac2.playOnStart = true;

	// Run initial update to bind
	audio.update(scene, 0.016f);

	// 1,000 rapid updates across multiple ticks:
	// Verify numerical stability, zero NaN, zero Inf, zero crashes
	for (int i = 0; i < 1000; ++i)
	{
		float t = static_cast<float>(i);
		float targetVol1 = 0.1f + 0.9f * std::abs(std::sin(t * 0.05f));
		float targetPitch1 = 0.5f + 1.5f * std::abs(std::cos(t * 0.07f));
		float targetVol2 = 0.2f + 0.8f * std::abs(std::cos(t * 0.03f));
		float targetPitch2 = 0.8f + 0.6f * std::abs(std::sin(t * 0.09f));

		float busVol = 0.3f + 0.7f * std::abs(std::sin(t * 0.02f));

		ac1.setVolumeSmooth(targetVol1, 50.0f);
		ac1.setPitchSmooth(targetPitch1, 50.0f);

		ac2.setVolumeSmooth(targetVol2, 50.0f);
		ac2.setPitchSmooth(targetPitch2, 50.0f);

		audio.setBusVolume(Core::AudioBus::SFX, busVol);
		audio.setBusVolume(Core::AudioBus::Ambient, 1.0f - busVol * 0.5f);

		// Advance small delta time
		audio.update(scene, 0.005f);

		// Verify numerical stability
		CHECK(std::isfinite(ac1.volume));
		CHECK(std::isfinite(ac1.pitch));
		CHECK(ac1.volume >= 0.0f);
		CHECK(ac1.pitch > 0.0f);

		CHECK(std::isfinite(ac2.volume));
		CHECK(std::isfinite(ac2.pitch));
		CHECK(ac2.volume >= 0.0f);
		CHECK(ac2.pitch > 0.0f);

		float curVol1 = audio.getSourceVolume(s1);
		float curPitch1 = audio.getSourcePitch(s1);
		CHECK(std::isfinite(curVol1));
		CHECK(std::isfinite(curPitch1));
		CHECK(curVol1 >= 0.0f);
		CHECK(curPitch1 > 0.0f);
	}

	audio.shutdown();
}
