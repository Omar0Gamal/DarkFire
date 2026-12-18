#include "CookCommon.h"

#include <iostream>
#include <string>
#include <filesystem>
#include <algorithm>
#include <unordered_map>
#include <vector>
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
#include <DirectXTex.h>

namespace df::cook
{
	namespace
	{
		using DirFileMap = std::unordered_map<std::string, std::filesystem::path>;

		std::string toLowerStr(std::string s)
		{
			std::transform(s.begin(), s.end(), s.begin(),
				[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return s;
		}

		bool saveDDSAtomically(const DirectX::Image* images, size_t nimages, const DirectX::TexMetadata& metadata,
			const std::filesystem::path& outDdsPath)
		{
			std::error_code ec;
			std::filesystem::create_directories(outDdsPath.parent_path(), ec);
			std::filesystem::path tmpPath = outDdsPath.string() + ".tmp";

			HRESULT hr = DirectX::SaveToDDSFile(images, nimages, metadata, DirectX::DDS_FLAGS_NONE, tmpPath.c_str());
			if (FAILED(hr)) return false;

			std::filesystem::rename(tmpPath, outDdsPath, ec);
			if (ec)
			{
				std::filesystem::copy_file(tmpPath, outDdsPath, std::filesystem::copy_options::overwrite_existing, ec);
				std::error_code ecRem;
				std::filesystem::remove(tmpPath, ecRem);
				if (ec) return false;
			}
			return true;
		}

		std::filesystem::path findSiblingWithSuffix(const DirFileMap& dirMap, const std::string& prefixLower,
			const char* const* suffixes, size_t suffixCount)
		{
			static const char* kExts[] = {".png", ".jpg", ".jpeg", ".bmp"};
			for (size_t s = 0; s < suffixCount; ++s)
			{
				for (const char* extn : kExts)
				{
					auto it = dirMap.find(prefixLower + suffixes[s] + extn);
					if (it != dirMap.end()) return it->second;
				}
			}
			return {};
		}

		void resolveOrmInputs(const std::filesystem::path& roughnessPath, const DirFileMap& dirMap,
			std::filesystem::path& outMetallic, std::filesystem::path& outAo)
		{
			const std::string stem = roughnessPath.stem().string();
			const std::string prefix = stem.substr(0, stem.size() - 10);
			const std::string prefixLower = toLowerStr(prefix);

			static const char* kMetalSuf[] = {"_metallic"};
			outMetallic = findSiblingWithSuffix(dirMap, prefixLower, kMetalSuf, 1);
			if (outMetallic.empty())
			{
				size_t lastUnderscore = prefixLower.rfind('_');
				if (lastUnderscore != std::string::npos)
				{
					outMetallic = findSiblingWithSuffix(dirMap, prefixLower.substr(0, lastUnderscore), kMetalSuf, 1);
				}
			}
			if (outMetallic.empty())
			{
				const bool isBareMetal = (prefixLower.find("flagpole") != std::string::npos ||
										  prefixLower.find("chain") != std::string::npos ||
										  prefixLower.find("vasehanging") != std::string::npos ||
										  prefixLower.find("vase_hanging") != std::string::npos ||
										  prefixLower.find("spear") != std::string::npos);
				auto findLower = [&](const char* name) -> std::filesystem::path
				{
					auto it = dirMap.find(name);
					return (it != dirMap.end()) ? it->second : std::filesystem::path{};
				};
				if (isBareMetal) outMetallic = findLower("metallic_metallic.png");
				if (outMetallic.empty()) outMetallic = findLower("dielectric_metallic.png");
				if (outMetallic.empty()) outMetallic = findLower("metallic_metallic.png");
			}

			static const char* kAoSuf[] = {"_ao", "_occlusion", "_ambientocclusion", "_ambient_occlusion"};
			outAo = findSiblingWithSuffix(dirMap, prefixLower, kAoSuf, 4);
		}

		const DirectX::Image* loadRgba8Matched(const std::filesystem::path& path, size_t targetW, size_t targetH,
			DirectX::ScratchImage& raw, DirectX::ScratchImage& resized, DirectX::ScratchImage& rgba)
		{
			if (path.empty()) return nullptr;
			DirectX::TexMetadata meta{};
			if (FAILED(DirectX::LoadFromWICFile(path.c_str(), DirectX::WIC_FLAGS_NONE, &meta, raw))) return nullptr;
			const DirectX::Image* src = raw.GetImage(0, 0, 0);
			if (!src) return nullptr;

			if (targetW > 0 && targetH > 0 && (src->width != targetW || src->height != targetH))
			{
				if (SUCCEEDED(DirectX::Resize(*src, targetW, targetH, DirectX::TEX_FILTER_DEFAULT, resized)))
				{
					src = resized.GetImage(0, 0, 0);
				}
			}
			if (src->format == DXGI_FORMAT_R8G8B8A8_UNORM) return src;
			if (SUCCEEDED(DirectX::Convert(*src, DXGI_FORMAT_R8G8B8A8_UNORM, DirectX::TEX_FILTER_DEFAULT,
					DirectX::TEX_THRESHOLD_DEFAULT, rgba)))
			{
				return rgba.GetImage(0, 0, 0);
			}
			return nullptr;
		}

		bool processSingleTexture(const std::filesystem::path& inPath, const std::filesystem::path& relPath,
			const std::filesystem::path& outDdsPath, std::string& outLogMsg, bool& outWasCompressed)
		{
			DirectX::TexMetadata metadata{};
			DirectX::ScratchImage image;
			if (FAILED(DirectX::LoadFromWICFile(inPath.c_str(), DirectX::WIC_FLAGS_NONE, &metadata, image)))
			{
				outLogMsg = "[dfcook] Failed to load image: " + inPath.string();
				return false;
			}

			const std::string stem = toLowerStr(inPath.stem().string());
			DXGI_FORMAT compressFormat = DXGI_FORMAT_BC7_UNORM;
			if (stem.find("normal") != std::string::npos || stem.find("norm") != std::string::npos ||
				stem.find("_n") != std::string::npos)
			{
				compressFormat = DXGI_FORMAT_BC5_UNORM;
			}
			else if (stem.find("basecolor") != std::string::npos || stem.find("albedo") != std::string::npos ||
					 stem.find("diffuse") != std::string::npos || stem.find("_col") != std::string::npos ||
					 stem.find("emissive") != std::string::npos || stem.find("emission") != std::string::npos ||
					 stem.find("emit") != std::string::npos)
			{
				compressFormat = DXGI_FORMAT_BC7_UNORM_SRGB;
			}
			else if (stem.find("roughness") != std::string::npos || stem.find("metallic") != std::string::npos ||
					 stem.find("ao") != std::string::npos || stem.find("occlusion") != std::string::npos)
			{
				compressFormat = DXGI_FORMAT_BC4_UNORM;
			}

			if (compressFormat == DXGI_FORMAT_BC7_UNORM_SRGB && !DirectX::IsSRGB(metadata.format))
			{
				DXGI_FORMAT srgbFmt = DirectX::MakeSRGB(metadata.format);
				if (srgbFmt != metadata.format)
				{
					image.OverrideFormat(srgbFmt);
					metadata = image.GetMetadata();
				}
				else
				{
					DirectX::ScratchImage rgbaImage;
					if (SUCCEEDED(DirectX::Convert(*image.GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM,
							DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, rgbaImage)))
					{
						rgbaImage.OverrideFormat(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
						image = std::move(rgbaImage);
						metadata = image.GetMetadata();
					}
				}
			}

			DirectX::ScratchImage mipChain;
			HRESULT hrMip = DirectX::GenerateMipMaps(image.GetImages(), image.GetImageCount(), image.GetMetadata(),
				DirectX::TEX_FILTER_DEFAULT, 0, mipChain);
			const DirectX::ScratchImage& imageToCompress = SUCCEEDED(hrMip) ? mipChain : image;

			DirectX::TEX_COMPRESS_FLAGS compressFlags = DirectX::TEX_COMPRESS_DEFAULT;
			if (compressFormat == DXGI_FORMAT_BC7_UNORM || compressFormat == DXGI_FORMAT_BC7_UNORM_SRGB)
			{
				compressFlags = DirectX::TEX_COMPRESS_BC7_QUICK;
			}

			DirectX::ScratchImage compressed;
			HRESULT hrComp = DirectX::Compress(imageToCompress.GetImages(), imageToCompress.GetImageCount(),
				imageToCompress.GetMetadata(), compressFormat, compressFlags, DirectX::TEX_THRESHOLD_DEFAULT,
				compressed);

			const DirectX::ScratchImage& finalImg = SUCCEEDED(hrComp) ? compressed : imageToCompress;
			if (!saveDDSAtomically(finalImg.GetImages(), finalImg.GetImageCount(), finalImg.GetMetadata(), outDdsPath))
			{
				outLogMsg = "[dfcook] Failed to save DDS: " + outDdsPath.string();
				return false;
			}
			outWasCompressed = SUCCEEDED(hrComp);
			outLogMsg = std::string(outWasCompressed ? "[dfcook] Compressed texture "
													 : "[dfcook] Saved uncompressed texture ") +
						relPath.string() + " -> " + outDdsPath.filename().string();
			return true;
		}

		bool processOrmBake(const std::filesystem::path& roughnessPath, const std::filesystem::path& metallicPath,
			const std::filesystem::path& aoPath, const std::filesystem::path& outOrmPath, std::string& outLogMsg)
		{
			DirectX::ScratchImage rRaw, rDummy, rRgba;
			const DirectX::Image* rImg = loadRgba8Matched(roughnessPath, 0, 0, rRaw, rDummy, rRgba);
			if (!rImg) return false;

			DirectX::ScratchImage mRaw, mResized, mRgba;
			const DirectX::Image* mImg =
				loadRgba8Matched(metallicPath, rImg->width, rImg->height, mRaw, mResized, mRgba);

			DirectX::ScratchImage aoRaw, aoResized, aoRgba;
			const DirectX::Image* aoImg = loadRgba8Matched(aoPath, rImg->width, rImg->height, aoRaw, aoResized, aoRgba);

			DirectX::ScratchImage ormImage;
			if (FAILED(ormImage.Initialize2D(DXGI_FORMAT_R8G8B8A8_UNORM, rImg->width, rImg->height, 1, 1)))
				return false;

			const DirectX::Image* ormBase = ormImage.GetImage(0, 0, 0);
			for (size_t y = 0; y < rImg->height; ++y)
			{
				const uint8_t* rRow = rImg->pixels + y * rImg->rowPitch;
				const uint8_t* mRow = mImg ? (mImg->pixels + y * mImg->rowPitch) : nullptr;
				const uint8_t* aoRow = aoImg ? (aoImg->pixels + y * aoImg->rowPitch) : nullptr;
				uint8_t* outRow = ormBase->pixels + y * ormBase->rowPitch;

				for (size_t x = 0; x < rImg->width; ++x)
				{
					outRow[x * 4 + 0] = aoRow ? aoRow[x * 4 + 0] : 255;
					outRow[x * 4 + 1] = rRow[x * 4 + 0];
					outRow[x * 4 + 2] = mRow ? mRow[x * 4 + 0] : 0;
					outRow[x * 4 + 3] = 255;
				}
			}

			DirectX::ScratchImage ormMipChain;
			HRESULT hrMip = DirectX::GenerateMipMaps(ormImage.GetImages(), ormImage.GetImageCount(),
				ormImage.GetMetadata(), DirectX::TEX_FILTER_DEFAULT, 0, ormMipChain);
			const DirectX::ScratchImage& ormToCompress = SUCCEEDED(hrMip) ? ormMipChain : ormImage;

			DirectX::ScratchImage ormCompressed;
			HRESULT hrComp = DirectX::Compress(ormToCompress.GetImages(), ormToCompress.GetImageCount(),
				ormToCompress.GetMetadata(), DXGI_FORMAT_BC7_UNORM, DirectX::TEX_COMPRESS_BC7_QUICK,
				DirectX::TEX_THRESHOLD_DEFAULT, ormCompressed);

			const DirectX::ScratchImage& finalOrm = SUCCEEDED(hrComp) ? ormCompressed : ormToCompress;
			if (!saveDDSAtomically(finalOrm.GetImages(), finalOrm.GetImageCount(), finalOrm.GetMetadata(), outOrmPath))
				return false;

			outLogMsg = std::string(SUCCEEDED(hrComp) ? "[dfcook] Baked ORM texture "
													  : "[dfcook] Saved uncompressed ORM texture ") +
						outOrmPath.filename().string();
			return true;
		}
	}

	namespace
	{
		struct TexJob
		{
			bool isOrm = false;
			std::filesystem::path inPath;
			std::filesystem::path relPath;
			std::filesystem::path outDdsPath;
			std::filesystem::path metallicPath;
			std::filesystem::path aoPath;
			std::string vkey;
			uint64_t expectedHash = 0;
			bool ok = false;
		};

		struct TexturePlan
		{
			std::vector<TexJob> jobs;
			size_t skippedTex = 0;
			size_t skippedOrm = 0;
		};

		// Adds an ORM bake job for a *_roughness image (metallic and AO found next to it) unless the cached output
		// is current.
		void planOrmJob(const std::filesystem::path& imgPath, const std::filesystem::path& relPath,
			const std::filesystem::path& inDir, const std::filesystem::path& outDir, const std::string& vkey,
			uint64_t srcHash, DirFileMap& siblings, CookCache* cache, TexturePlan& plan)
		{
			std::error_code ec;
			const std::string stem = imgPath.stem().string();
			const std::string prefix = stem.substr(0, stem.size() - 10);
			const auto relParent = std::filesystem::relative(imgPath.parent_path(), inDir, ec);
			const auto outOrmPath = outDir / relParent / (prefix + "_orm.dds");
			const std::string vkeyOrm = vkey + "#orm";

			std::filesystem::path metallicPath;
			std::filesystem::path aoPath;
			resolveOrmInputs(imgPath, siblings, metallicPath, aoPath);

			uint64_t ormHash = combineHashes(static_cast<uint64_t>(kCookerVersion) ^ 0x4F524D31ULL, srcHash);
			if (!metallicPath.empty())
				ormHash = combineHashes(ormHash, CookCache::computeRawFileHash(metallicPath, cache));
			if (!aoPath.empty()) ormHash = combineHashes(ormHash, CookCache::computeRawFileHash(aoPath, cache));

			if (cache && std::filesystem::exists(outOrmPath, ec) && ormHash != 0 &&
				cache->isKeyUpToDate(vkeyOrm, ormHash))
			{
				++plan.skippedOrm;
			}
			else
			{
				plan.jobs.push_back({true, imgPath, relPath, outOrmPath, metallicPath, aoPath, vkeyOrm, ormHash});
			}
		}

		// One job per image whose cached .dds is stale, plus an ORM job for each roughness map.
		TexturePlan planTextureJobs(const std::vector<std::filesystem::path>& rawImages,
			std::unordered_map<std::string, DirFileMap>& dirLookup, const std::filesystem::path& inDir,
			const std::filesystem::path& outDir, CookCache* cache)
		{
			TexturePlan plan;
			std::error_code ec;
			for (const auto& imgPath : rawImages)
			{
				const auto relPath = std::filesystem::relative(imgPath, inDir, ec);
				auto outDdsPath = outDir / relPath;
				outDdsPath.replace_extension(".dds");
				const std::string vkey = relPath.generic_string();
				const uint64_t srcHash = cache ? CookCache::computeRawFileHash(imgPath, cache) : 0ULL;

				if (cache && std::filesystem::exists(outDdsPath, ec) && srcHash != 0 &&
					cache->isKeyUpToDate(vkey, srcHash))
				{
					++plan.skippedTex;
				}
				else
				{
					plan.jobs.push_back({false, imgPath, relPath, outDdsPath, {}, {}, vkey, srcHash});
				}

				if (toLowerStr(imgPath.stem().string()).ends_with("_roughness"))
				{
					planOrmJob(imgPath, relPath, inDir, outDir, vkey, srcHash,
						dirLookup[imgPath.parent_path().generic_string()], cache, plan);
				}
			}
			return plan;
		}

		// Cooks the jobs on a worker pool (each thread initialises COM for WIC); messages are printed as jobs finish.
		void runTextureJobs(std::vector<TexJob>& jobs)
		{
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
						HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
						for (;;)
						{
							const size_t idx = nextIdx.fetch_add(1, std::memory_order_relaxed);
							if (idx >= jobs.size()) break;

							TexJob& job = jobs[idx];
							std::string logMsg;
							if (job.isOrm)
							{
								job.ok =
									processOrmBake(job.inPath, job.metallicPath, job.aoPath, job.outDdsPath, logMsg);
							}
							else
							{
								bool wasComp = false;
								job.ok = processSingleTexture(job.inPath, job.relPath, job.outDdsPath, logMsg, wasComp);
							}
							if (!logMsg.empty())
							{
								std::lock_guard<std::mutex> lk(ioMutex);
								if (job.ok) std::cout << logMsg << std::endl;
								else std::cerr << logMsg << std::endl;
							}
						}
						if (SUCCEEDED(hrCo)) CoUninitialize();
					});
			}
			for (auto& w : workers)
				if (w.joinable()) w.join();
		}
	}

	bool cookTextures(const std::filesystem::path& inDir, const std::filesystem::path& outDir, CookCache* cache)
	{
		std::cout << "[dfcook] Checking textures in: " << inDir.string() << std::endl;
		if (!std::filesystem::exists(inDir)) return true;

		std::unordered_map<std::string, DirFileMap> dirLookup;
		std::vector<std::filesystem::path> rawImages;
		std::vector<std::filesystem::path> filesToPrehash;

		for (const auto& entry : std::filesystem::recursive_directory_iterator(inDir))
		{
			if (!entry.is_regular_file()) continue;
			const std::string ext = toLowerStr(entry.path().extension().string());
			if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp")
			{
				dirLookup[entry.path().parent_path().generic_string()][toLowerStr(entry.path().filename().string())] =
					entry.path();
				rawImages.push_back(entry.path());
				filesToPrehash.push_back(entry.path());
			}
		}

		if (rawImages.empty()) return true;
		prehashFilesParallel(filesToPrehash, cache);

		TexturePlan plan = planTextureJobs(rawImages, dirLookup, inDir, outDir, cache);
		std::vector<TexJob>& jobs = plan.jobs;
		const size_t skippedTex = plan.skippedTex;
		const size_t skippedOrm = plan.skippedOrm;

		if (jobs.empty())
		{
			std::cout << "[dfcook] Textures up to date (" << skippedTex << " textures, " << skippedOrm
					  << " ORMs hash-cached)." << std::endl;
			return true;
		}

		runTextureJobs(jobs);

		size_t okTex = 0, okOrm = 0;
		for (const auto& job : jobs)
		{
			if (!job.ok) continue;
			if (job.isOrm) ++okOrm;
			else ++okTex;
			if (cache)
			{
				cache->invalidatePathMemo(job.outDdsPath);
				cache->setKeyHash(job.vkey,
					job.expectedHash ? job.expectedHash : CookCache::computeRawFileHash(job.inPath, cache));
			}
		}

		std::cout << "[dfcook] Textures: cooked " << okTex << " (skipped " << skippedTex << "), ORMs " << okOrm
				  << " (skipped " << skippedOrm << ")." << std::endl;
		return true;
	}
}
