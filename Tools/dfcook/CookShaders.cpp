#include "CookCommon.h"

#include <iostream>
#include <fstream>
#include <vector>
#include <string>
#include <filesystem>
#include <algorithm>
#include <thread>
#include <atomic>
#include <mutex>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3dcompiler.h>

namespace df::cook
{
	static bool compileShader(const std::filesystem::path& hlslPath, const std::string& entryPoint,
		const std::string& profile, const std::filesystem::path& outCsoPath, size_t& outSize, std::string& outError)
	{
		UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_PACK_MATRIX_ROW_MAJOR;

		ID3DBlob* codeBlob = nullptr;
		ID3DBlob* errorBlob = nullptr;
		std::wstring wpath = hlslPath.wstring();

		HRESULT hr = D3DCompileFromFile(wpath.c_str(), nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE, entryPoint.c_str(),
			profile.c_str(), flags, 0, &codeBlob, &errorBlob);

		if (FAILED(hr))
		{
			if (errorBlob)
			{
				outError = static_cast<const char*>(errorBlob->GetBufferPointer());
				errorBlob->Release();
			}
			if (codeBlob) codeBlob->Release();
			return false;
		}
		if (errorBlob) errorBlob->Release();

		std::error_code ec;
		std::filesystem::create_directories(outCsoPath.parent_path(), ec);
		std::filesystem::path tmpPath = outCsoPath.string() + ".tmp";
		{
			std::ofstream outFile(tmpPath, std::ios::binary | std::ios::trunc);
			if (!outFile.is_open())
			{
				outError = "Failed to open tmp CSO file: " + tmpPath.string();
				if (codeBlob) codeBlob->Release();
				return false;
			}
			outFile.write(static_cast<const char*>(codeBlob->GetBufferPointer()), codeBlob->GetBufferSize());
			outFile.flush();
			outFile.close();
		}

		std::filesystem::rename(tmpPath, outCsoPath, ec);
		if (ec)
		{
			std::filesystem::copy_file(tmpPath, outCsoPath, std::filesystem::copy_options::overwrite_existing, ec);
			std::error_code ecRem;
			std::filesystem::remove(tmpPath, ecRem);
			if (ec)
			{
				outError = "Failed to finalize CSO file: " + outCsoPath.string();
				if (codeBlob) codeBlob->Release();
				return false;
			}
		}

		outSize = codeBlob->GetBufferSize();
		codeBlob->Release();
		return true;
	}

	bool cookShaders(const std::filesystem::path& shadersInDir, const std::filesystem::path& shadersOutDir,
		CookCache* cache)
	{
		std::cout << "[dfcook] Checking shaders from: " << shadersInDir.string() << std::endl;

		if (!std::filesystem::exists(shadersInDir))
		{
			std::cerr << "[dfcook] Shaders directory not found: " << shadersInDir.string() << std::endl;
			return false;
		}

		struct ShaderJob
		{
			std::filesystem::path hlslPath;
			std::filesystem::path outCso;
			std::string profile;
			std::string vkey;
			uint64_t expectedHash = 0;
			size_t outBytes = 0;
			std::string errMsg;
			bool ok = false;
		};

		std::vector<ShaderJob> jobs;
		size_t totalShaders = 0;
		size_t skippedShaders = 0;

		for (const auto& entry : std::filesystem::directory_iterator(shadersInDir))
		{
			if (!entry.is_regular_file()) continue;

			std::string ext = entry.path().extension().string();
			std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
			if (ext != ".hlsl") continue;

			std::string stem = entry.path().stem().string();
			std::string profile;
			if (stem.ends_with("PS") || stem.ends_with("Pixel")) profile = "ps_5_0";
			else if (stem.ends_with("VS") || stem.ends_with("Vertex")) profile = "vs_5_0";
			else if (stem.ends_with("HS") || stem.ends_with("Hull")) profile = "hs_5_0";
			else if (stem.ends_with("DS") || stem.ends_with("Domain")) profile = "ds_5_0";
			else if (stem.ends_with("CS") || stem.ends_with("Compute")) profile = "cs_5_0";
			else continue;

			++totalShaders;
			std::string vkey = "/Shaders/" + stem + ".cso";
			std::filesystem::path outCso = shadersOutDir / (stem + ".cso");
			const uint64_t shaderHash = cache ? CookCache::computeShaderHashWithIncludes(entry.path(), cache) : 0ULL;

			if (cache && std::filesystem::exists(outCso) && shaderHash != 0 && cache->isKeyUpToDate(vkey, shaderHash))
			{
				++skippedShaders;
				continue;
			}

			jobs.push_back({entry.path(), outCso, profile, vkey, shaderHash});
		}

		if (jobs.empty())
		{
			std::cout << "[dfcook] All " << totalShaders << " shaders up to date (hash-cached)." << std::endl;
			return true;
		}

		const size_t numWorkers = std::min<size_t>(jobs.size(), std::max(1u, std::thread::hardware_concurrency()));
		std::atomic<size_t> nextIdx{0};
		std::mutex ioMutex;
		std::vector<std::thread> workers;
		workers.reserve(numWorkers);

		for (size_t t = 0; t < numWorkers; ++t)
		{
			workers.emplace_back(
				[&]()
				{
					for (;;)
					{
						const size_t idx = nextIdx.fetch_add(1, std::memory_order_relaxed);
						if (idx >= jobs.size()) break;

						ShaderJob& job = jobs[idx];
						job.ok = compileShader(job.hlslPath, "main", job.profile, job.outCso, job.outBytes, job.errMsg);

						std::lock_guard<std::mutex> lk(ioMutex);
						if (job.ok)
						{
							std::cout << "[dfcook] Compiled " << job.hlslPath.filename().string() << " (" << job.profile
									  << ") -> " << job.outCso.filename().string() << " (" << job.outBytes << " bytes)"
									  << std::endl;
						}
						else
						{
							std::cerr << "[dfcook] Failed compiling " << job.hlslPath.filename().string() << " ("
									  << job.profile << "): " << job.errMsg << std::endl;
						}
					}
				});
		}
		for (auto& w : workers)
			if (w.joinable()) w.join();

		bool allSucceeded = true;
		for (const auto& job : jobs)
		{
			if (!job.ok)
			{
				allSucceeded = false;
			}
			else if (cache)
			{
				cache->invalidatePathMemo(job.outCso);
				cache->setKeyHash(job.vkey, job.expectedHash
												? job.expectedHash
												: CookCache::computeShaderHashWithIncludes(job.hlslPath, cache));
			}
		}

		std::cout << "[dfcook] Shaders: compiled " << jobs.size() << ", skipped " << skippedShaders << " cached."
				  << std::endl;
		return allSucceeded;
	}
}
