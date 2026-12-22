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

	namespace
	{
		ImVec4 getAssetColor(df::AssetType type)
		{
			using namespace df;
			switch (type)
			{
				case AssetType::Texture:
					return ImVec4(0.85f, 0.35f, 0.45f, 1.0f); // Rose
				case AssetType::Mesh:
					return ImVec4(0.25f, 0.65f, 0.95f, 1.0f); // Blue
				case AssetType::Material:
					return ImVec4(0.95f, 0.75f, 0.20f, 1.0f); // Amber
				case AssetType::Shader:
					return ImVec4(0.30f, 0.85f, 0.55f, 1.0f); // Emerald
				case AssetType::Scene:
					return ImVec4(0.65f, 0.40f, 0.90f, 1.0f); // Purple
				case AssetType::Prefab:
					return ImVec4(0.20f, 0.85f, 0.85f, 1.0f); // Cyan
				default:
					return ImVec4(0.50f, 0.50f, 0.55f, 1.0f); // Gray
			}
		}

		const char* assetBadge(bool isDir, df::AssetType assetType)
		{
			if (isDir) return "[DIR]";
			switch (assetType)
			{
				case df::AssetType::Texture:
					return "[TEX]";
				case df::AssetType::Mesh:
					return "[MESH]";
				case df::AssetType::Material:
					return "[MAT]";
				case df::AssetType::Scene:
					return "[SCENE]";
				case df::AssetType::Prefab:
					return "[PREFAB]";
				default:
					return "[FILE]";
			}
		}
	}

	// Icon button (drag source for files), double-click handling, context menu and label for one entry.
	void ContentBrowserPanel::drawGridItem(const std::filesystem::path& path, const std::string& filename, bool isDir)
	{
		df::AssetType assetType = isDir ? df::AssetType::Unknown : df::detectAssetTypeFromExtension(path);

		// Render icon button
		ImVec4 color = isDir ? ImVec4(0.95f, 0.80f, 0.30f, 1.0f) : getAssetColor(assetType);
		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(color.x * 0.35f, color.y * 0.35f, color.z * 0.35f, 0.6f));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(color.x * 0.5f, color.y * 0.5f, color.z * 0.5f, 0.8f));
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(color.x * 0.7f, color.y * 0.7f, color.z * 0.7f, 1.0f));

		const char* iconBadge = assetBadge(isDir, assetType);

		ImGui::Button(iconBadge, ImVec2(m_thumbnailSize, m_thumbnailSize));
		ImGui::PopStyleColor(3);

		// Drag & Drop Source
		if (!isDir && ImGui::BeginDragDropSource())
		{
			std::string pathStr = path.generic_string();
			ImGui::SetDragDropPayload("DARKFIRE_ASSET_PATH", pathStr.c_str(), pathStr.size() + 1);
			ImGui::Text("%s", filename.c_str());
			ImGui::EndDragDropSource();
		}

		// Double-click navigation / open
		if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0))
		{
			openGridItem(path, isDir);
		}

		// Context menu on item
		drawGridItemContextMenu(path, filename, isDir);

		// File label or inline rename input
		drawGridItemLabel(path, filename, isDir);
	}

	// Directories are entered (and pushed on the history); scenes are opened.
	void ContentBrowserPanel::openGridItem(const std::filesystem::path& path, bool isDir)
	{
		if (isDir)
		{
			m_currentDirectory = path;
			m_history.erase(m_history.begin() + (m_historyIndex + 1), m_history.end());
			m_history.push_back(m_currentDirectory);
			m_historyIndex = static_cast<int>(m_history.size()) - 1;
		}
		else if (path.extension() == ".scene")
		{
			if (m_openSceneCallback)
			{
				m_openSceneCallback(path);
			}
		}
	}

	void ContentBrowserPanel::drawGridItemContextMenu(const std::filesystem::path& path, const std::string& filename,
		bool isDir)
	{
		if (!ImGui::BeginPopupContextItem()) return;
		if (ImGui::MenuItem("Rename"))
		{
			m_renamingPath = path;
			strncpy_s(m_renameBuffer, filename.c_str(), sizeof(m_renameBuffer) - 1);
		}
		if (ImGui::MenuItem("Delete"))
		{
			if (isDir)
			{
				std::error_code ec;
				std::filesystem::remove_all(path, ec);
				if (ec)
				{
					DF_LOG_WARN("ContentBrowser", "Cannot delete {}: {}", path.string(), ec.message());
				}
			}
			else
			{
				df::AssetManager::get().deleteAsset(path);
			}
		}
		ImGui::Separator();
		if (ImGui::MenuItem("Show in Explorer"))
		{
			ShellExecuteA(nullptr, "explore", m_currentDirectory.string().c_str(), nullptr, nullptr, SW_SHOW);
		}
		ImGui::EndPopup();
	}

	// The file name, or the inline rename box while this entry is being renamed.
	void ContentBrowserPanel::drawGridItemLabel(const std::filesystem::path& path, const std::string& filename,
		bool isDir)
	{
		if (m_renamingPath == path)
		{
			ImGui::SetNextItemWidth(m_thumbnailSize);
			if (ImGui::InputText("##RenameInput", m_renameBuffer, sizeof(m_renameBuffer),
					ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll))
			{
				const std::string newName = m_renameBuffer;
				std::filesystem::path newPath = path.parent_path() / newName;
				if (!isValidEntryName(newName))
				{
					DF_LOG_WARN("ContentBrowser", "'{}' is not a valid file or folder name", newName);
				}
				else if (newPath != path && pathExists(newPath))
				{
					DF_LOG_WARN("ContentBrowser", "Cannot rename: {} already exists", newPath.string());
				}
				else if (isDir)
				{
					std::error_code ec;
					std::filesystem::rename(path, newPath, ec);
					if (ec)
					{
						DF_LOG_WARN("ContentBrowser", "Cannot rename {}: {}", path.string(), ec.message());
					}
				}
				else
				{
					df::AssetManager::get().renameAsset(path, newPath);
				}
				m_renamingPath.clear();
			}
			if (!ImGui::IsItemActive() && ImGui::IsMouseClicked(0))
			{
				m_renamingPath.clear();
			}
		}
		else
		{
			ImGui::TextWrapped("%s", filename.c_str());
		}
	}
}
