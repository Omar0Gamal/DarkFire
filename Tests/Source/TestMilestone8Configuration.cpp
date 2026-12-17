#include <doctest/doctest.h>
#include "Engine/Core/Console/CVar.h"
#include "Engine/Runtime/Config.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Serialization/SceneSerializer.h"
#include <filesystem>
#include <algorithm>
#include <string>
#include <memory>

TEST_CASE("Milestone 8.1: In-Engine CVar Registry & Terminal Autocomplete")
{
	auto& cvars = df::CVarSystem::get();

	// Test registration
	auto* testVar = cvars.registerCVar("test.latency", "Test simulated latency", 42.0f);
	REQUIRE(testVar != nullptr);
	CHECK(testVar->asFloat() == doctest::Approx(42.0f));

	// Test find
	auto* found = cvars.findCVar("test.latency");
	REQUIRE(found != nullptr);
	CHECK(found == testVar);

	// Test execute setting
	bool ok = cvars.execute("test.latency 105.5");
	CHECK(ok == true);
	CHECK(testVar->asFloat() == doctest::Approx(105.5f));

	// Test CVar callback
	bool callbackTriggered = false;
	testVar->onChange = [&](const df::CVarValue&) { callbackTriggered = true; };
	cvars.execute("test.latency 50.0");
	CHECK(callbackTriggered == true);
	CHECK(testVar->asFloat() == doctest::Approx(50.0f));

	// Test Autocomplete
	auto completions = cvars.getCompletions("test.");
	CHECK(completions.size() >= 1);
	CHECK(std::find(completions.begin(), completions.end(), "test.latency") != completions.end());
}

TEST_CASE("Milestone 8.1: ProjectConfig Schema Versioning & Migration")
{
	// 1. Legacy v1 JSON (no schemaVersion field) -> loads and migrates to v2
	std::string v1Json = R"({
		"Project": {
			"Name": "LegacyProject",
			"Version": "1.0.0"
		},
		"Window": {
			"Width": 1920,
			"Height": 1080
		}
	})";

	auto v1Res = df::runtime::ProjectConfig::loadFromString(v1Json);
	REQUIRE(v1Res.isOk());
	auto v1Config = v1Res.value();
	CHECK(v1Config.name == "LegacyProject");
	CHECK(v1Config.windowWidth == 1920);
	CHECK(v1Config.schemaVersion == df::runtime::ProjectConfig::kCurrentSchemaVersion);

	// 2. Future schema version (999) -> rejected with Err
	std::string futureJson = R"({
		"schemaVersion": 999,
		"Project": {
			"Name": "FutureProject"
		}
	})";
	auto futureRes = df::runtime::ProjectConfig::loadFromString(futureJson);
	CHECK(futureRes.isErr());

	// 3. Schema version 0 -> rejected with Err
	std::string zeroJson = R"({
		"schemaVersion": 0,
		"Project": {
			"Name": "ZeroProject"
		}
	})";
	auto zeroRes = df::runtime::ProjectConfig::loadFromString(zeroJson);
	CHECK(zeroRes.isErr());

	// 4. Saving writes schemaVersion 2 to disk
	std::filesystem::path tempProjPath = "Temp_M8/TestSaved.dfproj";
	std::error_code ec;
	std::filesystem::create_directories("Temp_M8", ec);
	CHECK(v1Config.save(tempProjPath).isOk());

	auto loadedSavedRes = df::runtime::ProjectConfig::load(tempProjPath);
	REQUIRE(loadedSavedRes.isOk());
	CHECK(loadedSavedRes.value().schemaVersion == df::runtime::ProjectConfig::kCurrentSchemaVersion);
	CHECK(loadedSavedRes.value().name == "LegacyProject");

	std::filesystem::remove_all("Temp_M8", ec);
}

TEST_CASE("Milestone 8.1: SceneSerializer Schema Versioning & Upgrades")
{
	auto scene = std::make_shared<df::Scene>();
	df::SceneSerializer serializer(scene.get());

	// 1. Serialize scene -> writes schemaVersion 2
	scene->createEntity("TestEntity1");
	std::string serializedJson = serializer.serializeToString();
	CHECK(serializedJson.find("\"schemaVersion\": 2") != std::string::npos);

	// 2. Deserializing legacy v1 scene (no schemaVersion field) -> reports getLastLoadedSchemaVersion() == 1
	std::string legacyV1Scene = R"({
		"scene_version": 1,
		"entities": [
			{
				"uuid": 123456789,
				"name": "LegacyEntity",
				"tag": "Default",
				"isActive": true,
				"parent": 0,
				"components": {}
			}
		]
	})";
	bool loadOk = serializer.deserializeFromString(legacyV1Scene);
	CHECK(loadOk == true);
	CHECK(serializer.getLastLoadedSchemaVersion() == 1);
	CHECK(scene->findEntityByName("LegacyEntity").isValid());

	// 3. Deserializing future schema version (999) -> rejected cleanly
	std::string futureScene = R"({
		"schemaVersion": 999,
		"entities": []
	})";
	bool futureOk = serializer.deserializeFromString(futureScene);
	CHECK(futureOk == false);

	// 4. Deserializing schema version 0 -> rejected cleanly
	std::string zeroScene = R"({
		"schemaVersion": 0,
		"entities": []
	})";
	bool zeroOk = serializer.deserializeFromString(zeroScene);
	CHECK(zeroOk == false);
}

TEST_CASE("Milestone 8.1: CVarSystem File Persistence & Overrides")
{
	auto& cvars = df::CVarSystem::get();
	cvars.registerCVar("persist.test.int", "Test int persistence", 10);
	cvars.registerCVar("persist.test.float", "Test float persistence", 3.14f);
	cvars.registerCVar("persist.test.bool", "Test bool persistence", false);
	cvars.registerCVar("persist.test.str", "Test string persistence", "DarkFireEngine");

	// Modify values
	cvars.findCVar("persist.test.int")->set(42);
	cvars.findCVar("persist.test.float")->set(99.5f);
	cvars.findCVar("persist.test.bool")->set(true);
	cvars.findCVar("persist.test.str")->set("UpdatedString");

	std::filesystem::path cfgPath = "Temp_M8_CVar/cvars.cfg";
	std::filesystem::path jsonPath = "Temp_M8_CVar/cvars.json";

	// Save with prefix filter "persist.test."
	CHECK(cvars.saveToFile(cfgPath, "persist.test.") == true);
	CHECK(cvars.saveToFile(jsonPath, "persist.test.") == true);

	// Reset values to defaults
	cvars.findCVar("persist.test.int")->set(0);
	cvars.findCVar("persist.test.float")->set(0.0f);
	cvars.findCVar("persist.test.bool")->set(false);
	cvars.findCVar("persist.test.str")->set("");

	// Load from .cfg
	CHECK(cvars.loadFromFile(cfgPath) == true);
	CHECK(cvars.findCVar("persist.test.int")->asInt() == 42);
	CHECK(cvars.findCVar("persist.test.float")->asFloat() == doctest::Approx(99.5f));
	CHECK(cvars.findCVar("persist.test.bool")->asBool() == true);
	CHECK(cvars.findCVar("persist.test.str")->asString() == "UpdatedString");

	// Reset again and load from .json
	cvars.findCVar("persist.test.int")->set(0);
	cvars.findCVar("persist.test.float")->set(0.0f);
	cvars.findCVar("persist.test.bool")->set(false);
	cvars.findCVar("persist.test.str")->set("");

	CHECK(cvars.loadFromFile(jsonPath) == true);
	CHECK(cvars.findCVar("persist.test.int")->asInt() == 42);
	CHECK(cvars.findCVar("persist.test.float")->asFloat() == doctest::Approx(99.5f));
	CHECK(cvars.findCVar("persist.test.bool")->asBool() == true);
	CHECK(cvars.findCVar("persist.test.str")->asString() == "UpdatedString");

	std::error_code ec;
	std::filesystem::remove_all("Temp_M8_CVar", ec);
}
