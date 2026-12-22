#include "Editor/EditorLayer.h"
#include "Engine/Runtime/Application.h"
#include "Engine/Core/EngineContext.h"
#include "Engine/Scripting/ScriptRegistry.h"
#include "Engine/Scripting/ScriptableEntity.h"
#include "Engine/Core/Log/Log.h"
#include <filesystem>
#include <cstdlib>
#include <string>

namespace df::editor
{
	void EditorLayer::buildAndReloadGameModule()
	{
		df::Log::get().info("Editor", "Starting C++ Project Build & Hot-Reload (F7)...");

		// 1. Unload the existing Game Module. Every instance in the active scene and in PlaySession's authored scene
		// was created by the DLL and must go first; exposed fields are saved so the rebind can restore them.
		auto teardown = [](df::Scene& scene)
		{
			scene.forEachScript(
				[](entt::entity, df::ScriptInstance& s)
				{
					if (s.instance)
					{
						s.serializedFieldsJson = s.instance->serializeExposedFields();
					}
				});
			scene.releaseScriptInstances();
		};
		if (m_gameModule && m_gameModule->isLoaded())
		{
			if (m_activeScene)
			{
				teardown(*m_activeScene);
			}
			if (df::Scene* editScene = m_playSession.getEditScene())
			{
				teardown(*editScene);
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
		df::Log::get().info("Editor", "Executing: {}", buildCmd);
		int exitCode = std::system(buildCmd.c_str());
		if (exitCode != 0)
		{
			// The DLL cannot be rebuilt while it is loaded, so it was unloaded above; reload the previous binary
			// (still on disk after a failed link) so the scene keeps its scripts.
			df::Log::get().error("Editor", "Build failed with exit code: {}. Reloading the previous module.", exitCode);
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
			auto& ctx = df::EngineContext::get();
			auto modRes = df::runtime::GameModuleLoader::load(modPath, ctx);
			if (modRes.isOk())
			{
				m_gameModule = std::make_unique<df::runtime::GameModuleLoader>(std::move(modRes.value()));
				df::Log::get().info("Editor", "Hot-reloaded Module '{}' successfully! ({} scripts registered)",
					m_gameModule->getInfo().name, df::ScriptRegistry::get().getRegisteredNames().size());

				// 4. Re-bind instances on the active scene. In Play mode they must also be started, or onUpdate
				// would run on objects whose onStart never did.
				if (m_activeScene)
				{
					const bool playing = m_playSession.getEditorMode() == EditorMode::Play;
					df::Scene* scene = m_activeScene.get();
					scene->forEachScript(
						[scene, playing](entt::entity e, df::ScriptInstance& s)
						{
							std::shared_ptr<df::ScriptableEntityBase> inst =
								df::ScriptRegistry::get().instantiate(s.scriptName);
							s.instance = inst;
							s.isStarted = false;
							if (!inst)
							{
								return;
							}
							const bool start = playing && s.isEnabled;
							if (start)
							{
								s.isStarted = true; // set before the hooks: they may reallocate the slot vector
							}
							const std::string fields = s.serializedFieldsJson;
							inst->bind(df::Entity(e, scene), scene);
							inst->onCreate();
							if (!fields.empty())
							{
								inst->deserializeExposedFields(fields);
							}
							if (start)
							{
								inst->onStart();
							}
						});
				}
			}
			else
			{
				df::Log::get().error("Editor", "Failed to hot-reload Game Module: {}", modRes.error());
			}
		}
	}
}
