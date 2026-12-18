#include "Engine/Platform/CrashHandler.h"
#include <doctest/doctest.h>
#include "Tools/dfcook/CookCommon.h"
#include "Tools/dfcook/CookMeshes.h"
#include "Engine/Runtime/Application.h"
#include "Engine/Runtime/Config.h"
#include "Editor/PlaySession.h"
#include <filesystem>
#include <fstream>
#include <algorithm>
#include <vector>
#include <string>

TEST_CASE("Milestone 8.2: Incremental Content-Hash Cook Cache (.cookcache)")
{
	std::filesystem::path testCachePath = "Temp_TestCookCache/.cookcache";
	std::filesystem::path dummyAsset = "Temp_TestCookCache/dummy_asset.txt";

	std::filesystem::create_directories("Temp_TestCookCache");
	{
		std::ofstream f(dummyAsset);
		f << "DarkFire Shader Bytecode Dummy V1" << std::endl;
	}

	df::cook::CookCache cache;
	uint64_t hash1 = df::cook::CookCache::computeFileHash(dummyAsset);
	CHECK(hash1 != 0);

	cache.update(dummyAsset, "/Shaders/dummy.cso");
	CHECK(cache.isUpToDate(dummyAsset, "/Shaders/dummy.cso") == true);

	// Save and reload cache
	CHECK(cache.save(testCachePath) == true);

	df::cook::CookCache loadedCache;
	CHECK(loadedCache.load(testCachePath) == true);
	CHECK(loadedCache.isUpToDate(dummyAsset, "/Shaders/dummy.cso") == true);

	// Modify dummy asset -> verify cache detects modification
	{
		std::ofstream f(dummyAsset, std::ios::app);
		f << "Modified Content For Cache Invalidation" << std::endl;
	}
	CHECK(loadedCache.isUpToDate(dummyAsset, "/Shaders/dummy.cso") == false);

	// Test same-size content modification (proves hashing actual file bytes, not just size)
	std::filesystem::path sameSizeAsset = "Temp_TestCookCache/samesize_asset.txt";
	{
		std::ofstream f(sameSizeAsset, std::ios::binary);
		f << "AlphaVersion1234";
	}
	uint64_t hashSame1 = df::cook::CookCache::computeFileHash(sameSizeAsset);
	loadedCache.update(sameSizeAsset, "/Assets/samesize.txt");
	CHECK(loadedCache.isUpToDate(sameSizeAsset, "/Assets/samesize.txt") == true);

	// Overwrite with EXACT same length (16 bytes) but different bytes
	{
		std::ofstream f(sameSizeAsset, std::ios::binary | std::ios::trunc);
		f << "Beta_Version1234";
	}
	uint64_t hashSame2 = df::cook::CookCache::computeFileHash(sameSizeAsset);
	CHECK(hashSame1 != hashSame2);
	CHECK(loadedCache.isUpToDate(sameSizeAsset, "/Assets/samesize.txt") == false);

	// Test #include dependency modification invalidating dependent shader
	std::filesystem::path testHeader = "Temp_TestCookCache/SharedInclude.hlsli";
	std::filesystem::path testShader = "Temp_TestCookCache/DependentShader.hlsl";
	{
		std::ofstream hf(testHeader);
		hf << "float4 GetLightColor() { return float4(1, 1, 1, 1); }" << std::endl;
	}
	{
		std::ofstream sf(testShader);
		sf << "#include \"SharedInclude.hlsli\"\nfloat4 main() : SV_Target { return GetLightColor(); }" << std::endl;
	}
	loadedCache.updateShader(testShader, "/Shaders/DependentShader.cso");
	CHECK(loadedCache.isShaderUpToDate(testShader, "/Shaders/DependentShader.cso") == true);
	CHECK(loadedCache.isUpToDate(testShader, "/Shaders/DependentShader.cso") == true);

	// Modify included header file without touching dependent shader file
	{
		std::ofstream hf(testHeader, std::ios::trunc);
		hf << "float4 GetLightColor() { return float4(0, 0, 0, 0); }" << std::endl;
	}
	CHECK(loadedCache.isShaderUpToDate(testShader, "/Shaders/DependentShader.cso") == false);
	CHECK(loadedCache.isUpToDate(testShader, "/Shaders/DependentShader.cso") == false);

	// Cleanup
	std::error_code ec;
	std::filesystem::remove_all("Temp_TestCookCache", ec);
}

TEST_CASE("Milestone 8.4: Headless Dedicated Server Runtime Architecture")
{
	df::runtime::ProjectConfig config;
	config.name = "TestDedicatedServer";
	config.headless = true; // Zero-GPU mode

	df::platform::CrashHandler::install();
	df::runtime::Application app(config);
	bool initOk = app.init();
	CHECK(initOk == true);

	// In headless mode: device is NullRHI, swapchain is null, window is null
	CHECK(app.getDevice().getBackendName() == "Null");
	CHECK(app.getSwapChain() == nullptr);
	CHECK(app.getWindowPtr() == nullptr);
	CHECK(app.hasWindow() == false);

	// Run 5 bounded frames in headless mode
	app.run(5);

	// Verify Build/Saved/Crashes directory creation
	CHECK(std::filesystem::exists("Build/Saved/Crashes"));
}

TEST_CASE("Milestone 8.5: Quadric Error Metric (QEM) Mesh LOD Generation")
{
	// Create a simple box mesh with 8 vertices and 12 triangles (36 indices)
	std::vector<float> positions = {
		-1.0f, -1.0f, -1.0f, // 0
		1.0f, -1.0f, -1.0f,  // 1
		1.0f, 1.0f, -1.0f,   // 2
		-1.0f, 1.0f, -1.0f,  // 3
		-1.0f, -1.0f, 1.0f,  // 4
		1.0f, -1.0f, 1.0f,   // 5
		1.0f, 1.0f, 1.0f,    // 6
		-1.0f, 1.0f, 1.0f    // 7
	};

	std::vector<uint32_t> indicesLOD0 = {// Front
		0, 1, 2, 0, 2, 3,
		// Back
		5, 4, 7, 5, 7, 6,
		// Left
		4, 0, 3, 4, 3, 7,
		// Right
		1, 5, 6, 1, 6, 2,
		// Top
		3, 2, 6, 3, 6, 7,
		// Bottom
		4, 5, 1, 4, 1, 0};
	REQUIRE(indicesLOD0.size() == 36);

	// Simplify to 50% (LOD1)
	std::vector<uint32_t> indicesLOD1;
	bool ok50 = df::cook::simplifyMeshQEM(positions, indicesLOD0, 0.5f, indicesLOD1);
	CHECK(ok50 == true);
	CHECK(indicesLOD1.size() < indicesLOD0.size());
	CHECK(indicesLOD1.size() % 3 == 0);

	// Simplify to 25% (LOD2)
	std::vector<uint32_t> indicesLOD2;
	bool ok25 = df::cook::simplifyMeshQEM(positions, indicesLOD0, 0.25f, indicesLOD2);
	CHECK(ok25 == true);
	CHECK(indicesLOD2.size() <= indicesLOD1.size());
	CHECK(indicesLOD2.size() % 3 == 0);

	// Test Tipsy / Linear vertex cache optimizer
	std::vector<uint32_t> reorderedIndices = indicesLOD0;
	df::cook::optimizeVertexCache(reorderedIndices, 8);
	CHECK(reorderedIndices.size() == indicesLOD0.size());
	for (uint32_t idx : reorderedIndices)
	{
		CHECK(idx < 8);
	}
	CHECK(reorderedIndices.size() % 3 == 0);

	// Test boundary preservation on an open mesh grid (e.g. 3x3 quad grid = 16 vertices, 18 triangles)
	std::vector<float> gridPositions;
	gridPositions.reserve(16 * 3);
	for (int y = 0; y < 4; ++y)
	{
		for (int x = 0; x < 4; ++x)
		{
			gridPositions.push_back(static_cast<float>(x));
			gridPositions.push_back(0.0f);
			gridPositions.push_back(static_cast<float>(y));
		}
	}

	std::vector<uint32_t> gridIndices;
	gridIndices.reserve(3 * 3 * 2 * 3);
	for (int y = 0; y < 3; ++y)
	{
		for (int x = 0; x < 3; ++x)
		{
			uint32_t i00 = static_cast<uint32_t>(y * 4 + x);
			uint32_t i10 = static_cast<uint32_t>(y * 4 + (x + 1));
			uint32_t i01 = static_cast<uint32_t>((y + 1) * 4 + x);
			uint32_t i11 = static_cast<uint32_t>((y + 1) * 4 + (x + 1));

			gridIndices.push_back(i00);
			gridIndices.push_back(i10);
			gridIndices.push_back(i11);

			gridIndices.push_back(i00);
			gridIndices.push_back(i11);
			gridIndices.push_back(i01);
		}
	}
	REQUIRE(gridIndices.size() == 54);

	std::vector<uint32_t> simplifiedGrid;
	bool okGrid = df::cook::simplifyMeshQEM(gridPositions, gridIndices, 0.5f, simplifiedGrid);
	CHECK(okGrid == true);
	CHECK(simplifiedGrid.size() < gridIndices.size());
	CHECK(simplifiedGrid.size() % 3 == 0);

	// Verify all corners of the boundary are preserved in the simplified mesh
	// Corners are vertex 0 (0,0), 3 (3,0), 12 (0,3), 15 (3,3)
	bool hasCorner0 = std::find(simplifiedGrid.begin(), simplifiedGrid.end(), 0u) != simplifiedGrid.end();
	bool hasCorner3 = std::find(simplifiedGrid.begin(), simplifiedGrid.end(), 3u) != simplifiedGrid.end();
	bool hasCorner12 = std::find(simplifiedGrid.begin(), simplifiedGrid.end(), 12u) != simplifiedGrid.end();
	bool hasCorner15 = std::find(simplifiedGrid.begin(), simplifiedGrid.end(), 15u) != simplifiedGrid.end();
	CHECK(hasCorner0 == true);
	CHECK(hasCorner3 == true);
	CHECK(hasCorner12 == true);
	CHECK(hasCorner15 == true);
}

TEST_CASE("Milestone 8.5: Multi-Instance PIE Launch Arguments & Directory Isolation")
{
	std::filesystem::path projectPath = "Templates/Playground3D/Project.dfproj";

	// 1. SinglePlayer -> 0 extra instances
	std::vector<std::filesystem::path> userDirsSingle;
	auto singleArgs = df::editor::PlaySession::buildInstanceLaunchArgs(projectPath, df::editor::PIEMode::SinglePlayer,
		userDirsSingle);
	CHECK(singleArgs.empty());
	CHECK(userDirsSingle.empty());

	// 2. ServerAnd1Client -> 2 instances (Instance 0 = Server, Instance 1 = Client)
	std::vector<std::filesystem::path> userDirs1Client;
	auto args1Client = df::editor::PlaySession::buildInstanceLaunchArgs(projectPath,
		df::editor::PIEMode::ServerAnd1Client, userDirs1Client);
	REQUIRE(args1Client.size() == 2);
	REQUIRE(userDirs1Client.size() == 2);

	CHECK(args1Client[0].find("--server") != std::string::npos);
	CHECK(args1Client[0].find("--instance-id 0") != std::string::npos);
	CHECK(args1Client[0].find("--user-dir") != std::string::npos);

	CHECK(args1Client[1].find("--server") == std::string::npos);
	CHECK(args1Client[1].find("--instance-id 1") != std::string::npos);
	CHECK(args1Client[1].find("--user-dir") != std::string::npos);

	CHECK(userDirs1Client[0] != userDirs1Client[1]);
	CHECK(userDirs1Client[0].string().find("Instance_0") != std::string::npos);
	CHECK(userDirs1Client[1].string().find("Instance_1") != std::string::npos);

	// 3. ServerAnd2Clients -> 3 instances (1 server + 2 clients)
	std::vector<std::filesystem::path> userDirs2Clients;
	auto args2Clients = df::editor::PlaySession::buildInstanceLaunchArgs(projectPath,
		df::editor::PIEMode::ServerAnd2Clients, userDirs2Clients);
	REQUIRE(args2Clients.size() == 3);
	REQUIRE(userDirs2Clients.size() == 3);

	CHECK(args2Clients[0].find("--server") != std::string::npos);
	CHECK(args2Clients[0].find("--instance-id 0") != std::string::npos);
	CHECK(args2Clients[1].find("--server") == std::string::npos);
	CHECK(args2Clients[1].find("--instance-id 1") != std::string::npos);
	CHECK(args2Clients[2].find("--server") == std::string::npos);
	CHECK(args2Clients[2].find("--instance-id 2") != std::string::npos);

	CHECK(userDirs2Clients[0] != userDirs2Clients[1]);
	CHECK(userDirs2Clients[1] != userDirs2Clients[2]);
	CHECK(userDirs2Clients[0] != userDirs2Clients[2]);
}

TEST_CASE("Milestone 8.5: Deterministic Seeded Network Impairment Simulator")
{
	df::editor::NetworkImpairmentConfig cfg;
	cfg.seed = 4242;
	cfg.latencyMs = 50.0f;
	cfg.jitterMs = 10.0f;
	cfg.packetLossPercent = 20.0f;
	cfg.duplicationPercent = 15.0f;
	cfg.reorderPercent = 10.0f;

	df::editor::NetworkImpairmentSimulator simA(cfg);
	df::editor::NetworkImpairmentSimulator simB(cfg);

	std::vector<std::vector<uint8_t>> testPackets = {{0x01, 0x02, 0x03, 0x04}, {0xAA, 0xBB, 0xCC, 0xDD},
		{0x11, 0x22, 0x33, 0x44}, {0x55, 0x66, 0x77, 0x88}, {0xDE, 0xAD, 0xBE, 0xEF}, {0xCA, 0xFE, 0xBA, 0xBE},
		{0x10, 0x20, 0x30, 0x40}, {0x99, 0x88, 0x77, 0x66}};

	for (size_t i = 0; i < testPackets.size(); ++i)
	{
		double timeMs = static_cast<double>(i) * 20.0;
		simA.sendPacket(testPackets[i], timeMs);
		simB.sendPacket(testPackets[i], timeMs);
	}

	for (double t = 0.0; t <= 500.0; t += 10.0)
	{
		auto pktsA = simA.receiveReadyPackets(t);
		auto pktsB = simB.receiveReadyPackets(t);

		REQUIRE(pktsA.size() == pktsB.size());
		for (size_t p = 0; p < pktsA.size(); ++p)
		{
			CHECK(pktsA[p] == pktsB[p]);
		}
	}

	// Test 100% packet loss -> all packets dropped
	df::editor::NetworkImpairmentConfig lossCfg;
	lossCfg.packetLossPercent = 100.0f;
	lossCfg.latencyMs = 0.0f;
	df::editor::NetworkImpairmentSimulator lossSim(lossCfg);

	for (const auto& pkt : testPackets)
	{
		lossSim.sendPacket(pkt, 0.0);
	}
	auto receivedAfter100Loss = lossSim.receiveReadyPackets(1000.0);
	CHECK(receivedAfter100Loss.empty());

	// Test 0% loss with fixed latency -> delayed until currentTime >= sendTime + latencyMs
	df::editor::NetworkImpairmentConfig latCfg;
	latCfg.packetLossPercent = 0.0f;
	latCfg.latencyMs = 50.0f;
	latCfg.jitterMs = 0.0f;
	df::editor::NetworkImpairmentSimulator latSim(latCfg);

	std::vector<uint8_t> ping = {0x42};
	latSim.sendPacket(ping, 100.0);

	CHECK(latSim.receiveReadyPackets(149.0).empty());

	auto receivedAt150 = latSim.receiveReadyPackets(150.0);
	REQUIRE(receivedAt150.size() == 1);
	CHECK(receivedAt150[0] == ping);
}
