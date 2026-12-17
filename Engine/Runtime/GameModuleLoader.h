#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Result.h"
#include "Engine/Platform/DynamicLibrary.h"
#include "Engine/Runtime/Module.h"
#include <filesystem>
#include <string>

namespace df::runtime
{
	class DF_API GameModuleLoader
	{
	public:
		GameModuleLoader() = default;
		~GameModuleLoader();

		GameModuleLoader(const GameModuleLoader&) = delete;
		GameModuleLoader& operator=(const GameModuleLoader&) = delete;

		GameModuleLoader(GameModuleLoader&& other) noexcept;
		GameModuleLoader& operator=(GameModuleLoader&& other) noexcept;

		static df::Result<GameModuleLoader, std::string> load(const std::filesystem::path& modulePath,
			df::EngineContext& ctx);

		void unload();

		bool isLoaded() const noexcept { return m_library.isLoaded(); }
		const df::ModuleInfo& getInfo() const noexcept { return m_info; }
		df::platform::DynamicLibrary& getLibrary() noexcept { return m_library; }

	private:
		df::platform::DynamicLibrary m_library;
		df::ModuleInfo m_info{};
		PFN_DF_OnUnload m_pfnOnUnload = nullptr;
	};
}
