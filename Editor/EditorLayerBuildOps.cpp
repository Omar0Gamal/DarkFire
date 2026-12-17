#include "Editor/EditorLayer.h"
#include "Engine/Runtime/Application.h"
#include "Engine/Runtime/EngineContext.h"
#include "Engine/Core/Scripting/ScriptRegistry.h"
#include "Engine/Core/Scripting/ScriptableEntity.h"
#include "Engine/Core/Log/Log.h"
#include <filesystem>
#include <cstdlib>
#include <string>

namespace Editor
{
	void EditorLayer::buildAndReloadGameModule()
	{
		Core::Log::get().info("Editor", "Starting C++ Project Build & Hot-Reload (F7)...");

		// 1. Unload existing Game Module safely
		if (m_gameModule && m_gameModule->isLoaded())
		{
			if (m_activeScene)
			{
				auto view = m_activeScene->view<Core::ScriptsComponent>();
				for (auto e : view)
				{
					auto& sc = view.get<Core::ScriptsComponent>(e);
					for (auto& s : sc.scripts)
					{
						if (s.instance)
						{
							s.serializedFieldsJson = s.instance->serializeExposedFields();
							if (s.isStarted)
							{
								s.instance->onDestroy();
							}
							s.instance.reset();
						}
					}
				}
			}
			m_gameModule->unload();
			m_gameModule.reset();
		}

		// 2. Invoke Build script synchronously
		std::string configName = "Debug";
#if defined(DF_RELEASE)
		configName = "Release";
#elif defined(DF_DIST)
		configName = "Dist";
#endif

		std::string buildCmd = "cmd.exe /c Scripts\\Build.bat " + configName;
		Core::Log::get().info("Editor", "Executing: {}", buildCmd);
		int exitCode = std::system(buildCmd.c_str());
		if (exitCode != 0)
		{
			Core::Log::get().error("Editor", "Build failed with exit code: {}", exitCode);
			return;
		}

		// 3. Reload Game Module
		std::filesystem::path projectDir =
			m_currentProjectPath.empty() ? std::filesystem::current_path() : m_currentProjectPath.parent_path();
		std::string modPathStr = m_projectConfig.modulePath;
		size_t pos = modPathStr.find("%CONFIG%");
		if (pos != std::string::npos)
		{
			modPathStr.replace(pos, 8, configName);
		}

		std::filesystem::path modPath = projectDir / modPathStr;
		if (!std::filesystem::exists(modPath) || std::filesystem::is_directory(modPath))
		{
			modPath = modPathStr;
		}
		if (!std::filesystem::exists(modPath) || std::filesystem::is_directory(modPath))
		{
			modPath = "bin/" + configName + "-windows-x86_64/Templates/" + m_projectConfig.name + "/" +
					  m_projectConfig.name + ".dll";
		}
		if (!std::filesystem::exists(modPath) || std::filesystem::is_directory(modPath))
		{
			modPath =
				"bin/" + configName + "-windows-x86_64/" + m_projectConfig.name + "/" + m_projectConfig.name + ".dll";
		}

		if (std::filesystem::exists(modPath) && !std::filesystem::is_directory(modPath))
		{
			auto& ctx = Core::EngineContext::get();
			auto modRes = Runtime::GameModuleLoader::load(modPath, ctx);
			if (modRes.isOk())
			{
				m_gameModule = std::make_unique<Runtime::GameModuleLoader>(std::move(modRes.value()));
				Core::Log::get().info("Editor", "Hot-reloaded Module '{}' successfully! ({} scripts registered)",
					m_gameModule->getInfo().name, Core::ScriptRegistry::get().getRegisteredNames().size());

				// 4. Re-bind instances on scene
				if (m_activeScene)
				{
					auto view = m_activeScene->view<Core::ScriptsComponent>();
					for (auto e : view)
					{
						auto& sc = view.get<Core::ScriptsComponent>(e);
						for (auto& s : sc.scripts)
						{
							s.instance = Core::ScriptRegistry::get().instantiate(s.scriptName);
							if (s.instance)
							{
								s.instance->bind(Core::Entity(e, m_activeScene.get()), m_activeScene.get());
								s.instance->onCreate();
								if (!s.serializedFieldsJson.empty())
								{
									s.instance->deserializeExposedFields(s.serializedFieldsJson);
								}
							}
						}
					}
				}
			}
			else
			{
				Core::Log::get().error("Editor", "Failed to hot-reload Game Module: {}", modRes.error());
			}
		}
	}
}
