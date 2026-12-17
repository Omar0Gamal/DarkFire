#include <iostream>
#include <string>
#include <string_view>
#include <filesystem>
#include <fstream>
#include <vector>
#include <cctype>

namespace fs = std::filesystem;

static std::string toLowerCopy(std::string_view text)
{
	std::string result(text);
	for (char& c : result)
	{
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	}
	return result;
}

static bool isExcludedTemplateDirectory(const fs::path& dirPath)
{
	const std::string name = toLowerCopy(dirPath.filename().string());
	return name == "bin" || name == "bin-int" || name == "build" || name == "intermediate" || name == ".vs" ||
		   name == ".git";
}

static bool isNonProjectArtifactExtension(std::string_view ext)
{
	return ext == ".vcxproj" || ext == ".filters" || ext == ".user" || ext == ".sln" || ext == ".slnx" ||
		   ext == ".pdb" || ext == ".dll" || ext == ".exe" || ext == ".ilk" || ext == ".exp" || ext == ".log" ||
		   ext == ".ini";
}

static bool shouldSkipTemplateFile(const fs::path& filePath)
{
	const std::string ext = toLowerCopy(filePath.extension().string());
	if (isNonProjectArtifactExtension(ext))
	{
		return true;
	}

	if (ext == ".meta")
	{
		const fs::path underlying = filePath.stem();
		const std::string underlyingExt = toLowerCopy(underlying.extension().string());
		if (isNonProjectArtifactExtension(underlyingExt) || underlyingExt == ".dfproj" || underlyingExt == ".cpp" ||
			underlyingExt == ".c" || underlyingExt == ".cc" || underlyingExt == ".h" || underlyingExt == ".hpp" ||
			underlyingExt == ".inl")
		{
			return true;
		}
	}

	return false;
}

static void replaceAllInFile(const fs::path& filePath, const std::string& from, const std::string& to)
{
	if (!fs::is_regular_file(filePath))
	{
		return;
	}

	std::ifstream inFile(filePath, std::ios::in | std::ios::binary);
	if (!inFile.is_open())
	{
		return;
	}

	std::string content((std::istreambuf_iterator<char>(inFile)), std::istreambuf_iterator<char>());
	inFile.close();

	size_t pos = 0;
	bool changed = false;
	while ((pos = content.find(from, pos)) != std::string::npos)
	{
		content.replace(pos, from.length(), to);
		pos += to.length();
		changed = true;
	}

	if (changed)
	{
		std::ofstream outFile(filePath, std::ios::out | std::ios::binary | std::ios::trunc);
		if (outFile.is_open())
		{
			outFile << content;
			outFile.close();
		}
	}
}

int main(int argc, char** argv)
{
	std::string projectName;
	std::string templateName = "Empty3D";
	std::string targetPath;

	for (int i = 1; i < argc; ++i)
	{
		std::string arg = argv[i];
		if (arg == "--template" && i + 1 < argc)
		{
			templateName = argv[++i];
		}
		else if (arg == "--path" && i + 1 < argc)
		{
			targetPath = argv[++i];
		}
		else if (projectName.empty() && arg.rfind("--", 0) != 0)
		{
			projectName = arg;
		}
	}

	if (projectName.empty())
	{
		std::cout << "Usage: dfnew <ProjectName> [--template <Empty3D|Playground3D|GraphicsTest3D>] [--path "
					 "<DestinationPath>]\n";
		return 1;
	}

	if (targetPath.empty())
	{
		targetPath = projectName;
	}

	fs::path templateDir = fs::path("Templates") / templateName;
	if (!fs::exists(templateDir))
	{
		std::cerr << "[dfnew] Error: Template not found at '" << templateDir.string() << "'\n";
		return 1;
	}

	fs::path destDir = targetPath;
	if (fs::exists(destDir) && !fs::is_empty(destDir))
	{
		std::cerr << "[dfnew] Error: Target directory '" << destDir.string() << "' already exists and is not empty!\n";
		return 1;
	}

	std::cout << "[dfnew] Creating project '" << projectName << "' from template '" << templateName << "'...\n";
	fs::create_directories(destDir);

	// Copy recursively, excluding generated IDE/build artifacts and non-asset .meta files
	for (auto it = fs::recursive_directory_iterator(templateDir); it != fs::recursive_directory_iterator(); ++it)
	{
		const auto& entry = *it;
		if (entry.is_directory())
		{
			if (isExcludedTemplateDirectory(entry.path()))
			{
				it.disable_recursion_pending();
				continue;
			}

			fs::path relPath = fs::relative(entry.path(), templateDir);
			fs::create_directories(destDir / relPath);
			continue;
		}

		if (entry.is_regular_file() && !shouldSkipTemplateFile(entry.path()))
		{
			fs::path relPath = fs::relative(entry.path(), templateDir);
			fs::path targetFilePath = destDir / relPath;

			fs::create_directories(targetFilePath.parent_path());
			fs::copy_file(entry.path(), targetFilePath, fs::copy_options::overwrite_existing);

			// Rename if file contains templateName in its filename
			std::string oldFilename = targetFilePath.filename().string();
			size_t namePos = oldFilename.find(templateName);
			if (namePos != std::string::npos)
			{
				std::string newFilename = oldFilename;
				newFilename.replace(namePos, templateName.length(), projectName);
				fs::path renamedPath = targetFilePath.parent_path() / newFilename;
				fs::rename(targetFilePath, renamedPath);
				targetFilePath = renamedPath;
			}

			// Replace template occurrences in text file contents
			std::string ext = toLowerCopy(targetFilePath.extension().string());
			if (ext == ".dfproj" || ext == ".cpp" || ext == ".h" || ext == ".lua" || ext == ".scene")
			{
				replaceAllInFile(targetFilePath, templateName, projectName);
			}
		}
	}

	std::cout << "[dfnew] Successfully generated project '" << projectName << "' at '" << destDir.string() << "'!\n";
	return 0;
}
