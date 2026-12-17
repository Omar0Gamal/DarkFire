#pragma once

#include <string>
#include <filesystem>

namespace df::editor
{
	class FileDialogs
	{
	public:
		static std::string openFile(const char* filter);
		static std::string saveFile(const char* filter);
		static std::string selectFolder();

		static std::filesystem::path getDocumentsPath();
		static std::filesystem::path getDefaultProjectsDirectory();
	};
}
