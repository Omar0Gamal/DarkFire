#include "Editor/Panels/ContentBrowserPanel.h"
#include "Editor/UI/DockLayout.h"
#include "Engine/Core/Assets/AssetManager.h"
#include "Engine/Core/Log/Log.h"
#include "Editor/Panels/ContentBrowserFileOps.h"
#include <imgui.h>
#include <algorithm>
#include <fstream>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

namespace df::editor
{
	using fsops::forEachDirectoryEntry;
	using fsops::isDirectoryEntry;
	using fsops::isValidEntryName;
	using fsops::pathExists;

	ContentBrowserPanel::ContentBrowserPanel()
		: ContentBrowserPanel("Templates/Playground3D/Assets")
	{
	}

	ContentBrowserPanel::ContentBrowserPanel(std::filesystem::path rootDirectory)
		: m_rootDirectory(std::move(rootDirectory))
	{
		if (!std::filesystem::exists(m_rootDirectory))
		{
			// Try fallback directory
			if (std::filesystem::exists("Engine/Content"))
			{
				m_rootDirectory = "Engine/Content";
			}
			else
			{
				m_rootDirectory = ".";
			}
		}

		m_currentDirectory = m_rootDirectory;
		m_history.push_back(m_currentDirectory);
		m_historyIndex = 0;
	}

	void ContentBrowserPanel::setRootDirectory(const std::filesystem::path& root)
	{
		m_rootDirectory = root;
		if (!pathExists(m_rootDirectory))
		{
			std::error_code ec;
			std::filesystem::create_directories(m_rootDirectory, ec);
			if (ec)
			{
				DF_LOG_WARN("ContentBrowser", "Cannot create {}: {}", m_rootDirectory.string(), ec.message());
			}
		}
		m_currentDirectory = m_rootDirectory;
		m_history.clear();
		m_history.push_back(m_currentDirectory);
		m_historyIndex = 0;
	}

	void ContentBrowserPanel::onImGuiRender(bool* p_open)
	{
		ImGui::Begin(ui::PanelNames::FileSystem, p_open);

		// Header navigation bar
		drawBreadcrumbs();
		ImGui::Separator();

		// Two column layout: Tree view on left, Asset grid on right
		ImGui::Columns(2, "ContentBrowserColumns", true);
		static bool initialSet = false;
		if (!initialSet)
		{
			ImGui::SetColumnWidth(0, 200.0f);
			initialSet = true;
		}

		// Left: Folder Tree
		ImGui::BeginChild("FolderTreeChild", ImVec2(0, 0), false);
		drawDirectoryTree(m_rootDirectory);
		if (std::filesystem::exists("Engine/Content") && m_rootDirectory != "Engine/Content")
		{
			drawDirectoryTree("Engine/Content");
		}
		ImGui::EndChild();

		ImGui::NextColumn();

		// Right: File Grid
		ImGui::BeginChild("FileGridChild", ImVec2(0, 0), false);
		drawFileGrid();
		ImGui::EndChild();

		ImGui::Columns(1);
		ImGui::End();
	}

	void ContentBrowserPanel::drawBreadcrumbs()
	{
		// Back button
		bool canGoBack = m_historyIndex > 0;
		if (!canGoBack) ImGui::BeginDisabled();
		if (ImGui::Button("<"))
		{
			if (canGoBack)
			{
				--m_historyIndex;
				m_currentDirectory = m_history[m_historyIndex];
			}
		}
		if (!canGoBack) ImGui::EndDisabled();

		ImGui::SameLine();

		// Forward button
		bool canGoForward = m_historyIndex >= 0 && m_historyIndex < static_cast<int>(m_history.size()) - 1;
		if (!canGoForward) ImGui::BeginDisabled();
		if (ImGui::Button(">"))
		{
			if (canGoForward)
			{
				++m_historyIndex;
				m_currentDirectory = m_history[m_historyIndex];
			}
		}
		if (!canGoForward) ImGui::EndDisabled();

		ImGui::SameLine();

		// Breadcrumbs path elements
		std::filesystem::path accumPath;
		int id = 0;
		for (const auto& part : m_currentDirectory)
		{
			if (id > 0)
			{
				accumPath /= part;
				ImGui::TextDisabled("/");
				ImGui::SameLine();
			}
			else
			{
				accumPath = part;
			}

			ImGui::PushID(id++);
			std::string label = part.string();
			if (ImGui::SmallButton(label.c_str()))
			{
				m_currentDirectory = accumPath;
				m_history.erase(m_history.begin() + (m_historyIndex + 1), m_history.end());
				m_history.push_back(m_currentDirectory);
				m_historyIndex = static_cast<int>(m_history.size()) - 1;
			}
			ImGui::PopID();
			ImGui::SameLine();
		}

		// Search Filter
		float searchWidth = 160.0f;
		float availX = ImGui::GetContentRegionAvail().x;
		if (availX > searchWidth + 20.0f)
		{
			ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (availX - searchWidth));
			ImGui::SetNextItemWidth(searchWidth);
			ImGui::InputTextWithHint("##AssetSearch", "Search...", m_searchFilter, sizeof(m_searchFilter));
		}
	}

	void ContentBrowserPanel::drawDirectoryTree(const std::filesystem::path& directory)
	{
		if (!pathExists(directory))
		{
			return;
		}

		ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
		if (m_currentDirectory == directory)
		{
			flags |= ImGuiTreeNodeFlags_Selected;
		}

		bool hasSubdirs = false;
		forEachDirectoryEntry(directory,
			[&](const std::filesystem::directory_entry& entry)
			{
				hasSubdirs = isDirectoryEntry(entry);
				return !hasSubdirs;
			});

		if (!hasSubdirs)
		{
			flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
		}

		std::string folderName = directory.filename().string();
		if (folderName.empty()) folderName = directory.string();

		bool opened = ImGui::TreeNodeEx((void*)(uint64_t)std::hash<std::string>{}(directory.generic_string()), flags,
			"%s", folderName.c_str());

		if (ImGui::IsItemClicked())
		{
			m_currentDirectory = directory;
			m_history.erase(m_history.begin() + (m_historyIndex + 1), m_history.end());
			m_history.push_back(m_currentDirectory);
			m_historyIndex = static_cast<int>(m_history.size()) - 1;
		}

		if (opened && hasSubdirs)
		{
			forEachDirectoryEntry(directory,
				[&](const std::filesystem::directory_entry& entry)
				{
					if (isDirectoryEntry(entry))
					{
						drawDirectoryTree(entry.path());
					}
					return true;
				});
			ImGui::TreePop();
		}
	}

	namespace
	{
		bool matchesSearch(const std::string& filename, const char* filter)
		{
			if (filter[0] == '\0') return true;
			std::string lowerName = filename;
			std::string lowerFilter = filter;
			std::transform(lowerName.begin(), lowerName.end(), lowerName.begin(), ::tolower);
			std::transform(lowerFilter.begin(), lowerFilter.end(), lowerFilter.begin(), ::tolower);
			return lowerName.find(lowerFilter) != std::string::npos;
		}
	}

	void ContentBrowserPanel::drawFileGrid()
	{
		// Context menu on empty space
		if (ImGui::BeginPopupContextWindow("ContentBrowserGridContextMenu",
				ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems))
		{
			drawContextMenu();
			ImGui::EndPopup();
		}

		if (!pathExists(m_currentDirectory))
		{
			ImGui::TextDisabled("Directory does not exist.");
			return;
		}

		float panelWidth = ImGui::GetContentRegionAvail().x;
		int columnCount = static_cast<int>(panelWidth / (m_thumbnailSize + m_padding));
		if (columnCount < 1) columnCount = 1;

		ImGui::Columns(columnCount, nullptr, false);

		// Snapshot first: the item context menu can delete or rename entries while the grid is drawn.
		std::vector<std::pair<std::filesystem::path, bool>> entries;
		forEachDirectoryEntry(m_currentDirectory,
			[&](const std::filesystem::directory_entry& entry)
			{
				entries.emplace_back(entry.path(), isDirectoryEntry(entry));
				return true;
			});

		int id = 0;
		for (const auto& [path, isDirEntry] : entries)
		{
			std::string filename = path.filename().string();

			// Skip meta files in grid
			if (path.extension() == ".meta")
			{
				continue;
			}

			if (!matchesSearch(filename, m_searchFilter)) continue;

			ImGui::PushID(id++);

			drawGridItem(path, filename, isDirEntry);

			ImGui::NextColumn();
			ImGui::PopID();
		}

		ImGui::Columns(1);
	}

	void ContentBrowserPanel::drawContextMenu()
	{
		if (ImGui::MenuItem("New Folder"))
		{
			std::filesystem::path newDir = m_currentDirectory / "NewFolder";
			int counter = 1;
			while (pathExists(newDir))
			{
				newDir = m_currentDirectory / ("NewFolder_" + std::to_string(counter++));
			}
			std::error_code ec;
			std::filesystem::create_directory(newDir, ec);
			if (ec)
			{
				DF_LOG_WARN("ContentBrowser", "Cannot create {}: {}", newDir.string(), ec.message());
			}
		}

		if (ImGui::MenuItem("New Material"))
		{
			std::filesystem::path matPath = m_currentDirectory / "NewMaterial.mat";
			int counter = 1;
			while (pathExists(matPath))
			{
				matPath = m_currentDirectory / ("NewMaterial_" + std::to_string(counter++) + ".mat");
			}

			std::ofstream matFile(matPath);
			if (matFile.is_open())
			{
				matFile
					<< "{\n  \"name\": \"NewMaterial\",\n  \"baseColor\": [1.0, 1.0, 1.0, 1.0],\n  \"roughness\": "
					   "0.5,\n  \"metallic\": 0.0,\n  \"emissive\": [0.0, 0.0, 0.0, 0.0],\n  \"tiling\": [1.0, 1.0],\n "
					   " \"albedoTexture\": \"\",\n  \"normalTexture\": \"\",\n  \"metallicRoughnessTexture\": \"\",\n "
					   " \"emissiveTexture\": \"\",\n  \"blendMode\": 0,\n  \"depthMode\": 0,\n  \"cullMode\": 1\n}\n";
			}
			df::AssetManager::get().registerAsset(matPath);
		}

		if (ImGui::MenuItem("New Scene"))
		{
			std::filesystem::path scenePath = m_currentDirectory / "NewScene.scene";
			int counter = 1;
			while (pathExists(scenePath))
			{
				scenePath = m_currentDirectory / ("NewScene_" + std::to_string(counter++) + ".scene");
			}

			std::ofstream scFile(scenePath);
			if (scFile.is_open())
			{
				scFile << "{\n  \"scene_version\": 1,\n  \"entities\": []\n}\n";
			}
			df::AssetManager::get().registerAsset(scenePath);
		}

		ImGui::Separator();

		if (ImGui::MenuItem("Show in Explorer"))
		{
			ShellExecuteA(nullptr, "explore", m_currentDirectory.string().c_str(), nullptr, nullptr, SW_SHOW);
		}
	}
}
