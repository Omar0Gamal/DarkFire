#pragma once

#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Entity.h"
#include "Editor/Commands/CommandHistory.h"
#include <vector>
#include <string>

namespace Editor
{
	class Clipboard
	{
	public:
		static void copy(const std::vector<Core::Entity>& entities, Core::Scene* scene);
		static std::vector<Core::Entity> cut(const std::vector<Core::Entity>& entities, Core::Scene* scene,
			CommandHistory& history);
		static std::vector<Core::Entity> paste(Core::Scene* scene, CommandHistory& history);
		static std::vector<Core::Entity> duplicate(const std::vector<Core::Entity>& entities, Core::Scene* scene,
			CommandHistory& history);

		static bool hasClipboardData();
		static const std::string& getInternalClipboard() noexcept { return s_clipboardJson; }

	private:
		static std::string s_clipboardJson;
	};
}
