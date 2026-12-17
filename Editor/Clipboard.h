#pragma once

#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Entity.h"
#include "Editor/Commands/CommandHistory.h"
#include <vector>
#include <string>

namespace df::editor
{
	class Clipboard
	{
	public:
		static void copy(const std::vector<df::Entity>& entities, df::Scene* scene);
		static std::vector<df::Entity> cut(const std::vector<df::Entity>& entities, df::Scene* scene,
			CommandHistory& history);
		static std::vector<df::Entity> paste(df::Scene* scene, CommandHistory& history);
		static std::vector<df::Entity> duplicate(const std::vector<df::Entity>& entities, df::Scene* scene,
			CommandHistory& history);

		static bool hasClipboardData();
		static const std::string& getInternalClipboard() noexcept { return s_clipboardJson; }

	private:
		static std::string s_clipboardJson;
	};
}
