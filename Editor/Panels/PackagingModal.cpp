#include "Editor/Panels/PackagingModal.h"
#include "Engine/Core/Log/Log.h"
#include <imgui.h>
#include <windows.h>
#include <shellapi.h>
#include <fstream>
#include <thread>
#include <nlohmann/json.hpp>

namespace df::editor
{
	PackagingModal::PackagingModal() = default;

	void PackagingModal::open(const std::filesystem::path& projectPath)
	{
		m_projectPath = projectPath;
		m_projectName = projectPath.parent_path().filename().string();
		if (m_projectName.empty()) m_projectName = "Game";

		// Try loading name from .dfproj
		if (std::filesystem::exists(projectPath))
		{
			std::ifstream f(projectPath);
			if (f.is_open())
			{
				try
				{
					nlohmann::json j;
					f >> j;
					if (j.contains("Project") && j["Project"].contains("Name"))
					{
						m_projectName = j["Project"]["Name"].get<std::string>();
					}
				}
				catch (const nlohmann::json::exception& e)
				{
					DF_LOG_WARN("Editor", "Could not read the project name from {}: {}", projectPath.string(),
						e.what());
				}
			}
		}

		m_isOpen = true;
		m_isPackaging = false;
		m_packagingFinished = false;
		m_packagingSuccess = false;
		m_progress = 0.0f;
		m_statusMessage = "Ready to package project '" + m_projectName + "'.";
	}

	void PackagingModal::executePackaging()
	{
		m_isPackaging = true;
		m_packagingFinished = false;
		m_packagingSuccess = false;
		m_progress = 0.05f;
		m_statusMessage = "Starting packaging pipeline...";

		std::string configName = (m_configIndex == 0) ? "Release" : ((m_configIndex == 1) ? "Debug" : "Dist");
		std::filesystem::path stagingDir = std::filesystem::path(m_outputDir) / m_projectName / "Package";
		m_finalOutputDir = stagingDir.string();

		std::thread(
			[this, stagingDir, configName]()
			{
				const auto result = cookAndStage(stagingDir, configName);
				if (result)
				{
					m_progress = 1.0f;
					m_statusMessage = "Packaging finished successfully!";
					m_packagingSuccess = true;
				}
				else
				{
					m_statusMessage = "Packaging error: " + result.error();
					m_packagingSuccess = false;
				}

				m_isPackaging = false;
				m_packagingFinished = true;
			})
			.detach();
	}

	Result<void, std::string> PackagingModal::cookAndStage(const std::filesystem::path& stagingDir,
		const std::string& configName)
	{
		std::error_code ec;
		std::filesystem::create_directories(stagingDir, ec);

		// Run dfcook to cook incrementally, create .paks, and stage runtime files by hash
		m_progress = 0.25f;
		m_statusMessage = "Cooking assets, building PAK archives & staging...";

		std::string dfcookPath = "bin/" + configName + "-windows-x86_64/Tools/dfcook/dfcook.exe";
		if (!std::filesystem::exists(dfcookPath, ec))
		{
			dfcookPath = "bin/Debug-windows-x86_64/Tools/dfcook/dfcook.exe";
		}

		if (!std::filesystem::exists(dfcookPath, ec))
		{
			return Result<void, std::string>::error("dfcook.exe not found. Please build Tools/dfcook first.");
		}

		std::string cmd = "\"" + dfcookPath + "\" --project \"" + m_projectPath.string() + "\" --output \"" +
						  stagingDir.string() + "\" --all --stage " + configName;
		cmd += m_useCookCache ? " --cache" : " --force";

		STARTUPINFOA si{};
		si.cb = sizeof(si);
		si.dwFlags |= STARTF_USESHOWWINDOW;
		si.wShowWindow = SW_HIDE;
		PROCESS_INFORMATION pi{};

		if (!CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
		{
			return Result<void, std::string>::error("Failed to launch dfcook.exe.");
		}

		WaitForSingleObject(pi.hProcess, INFINITE);
		DWORD exitCode = 1;
		GetExitCodeProcess(pi.hProcess, &exitCode);
		CloseHandle(pi.hProcess);
		CloseHandle(pi.hThread);

		if (exitCode != 0)
		{
			return Result<void, std::string>::error("dfcook failed with exit code " + std::to_string(exitCode));
		}
		return Result<void, std::string>::ok();
	}

	void PackagingModal::draw()
	{
		if (!m_isOpen) return;

		ImGui::OpenPopup("Package Game##PackagingModalWindow");
		ImGui::SetNextWindowSize(ImVec2(550.0f, 320.0f), ImGuiCond_Appearing);

		if (ImGui::BeginPopupModal("Package Game##PackagingModalWindow", &m_isOpen, ImGuiWindowFlags_NoResize))
		{
			ImGui::Text("Target Game: %s", m_projectName.c_str());
			ImGui::Text("Project File: %s", m_projectPath.string().c_str());
			ImGui::Separator();

			const char* configs[] = {"Release", "Debug", "Dist (Shipping)"};
			ImGui::Combo("Build Configuration", &m_configIndex, configs, IM_ARRAYSIZE(configs));

			char outBuf[256]{};
			strncpy_s(outBuf, m_outputDir.c_str(), sizeof(outBuf) - 1);
			if (ImGui::InputText("Staging Directory", outBuf, sizeof(outBuf)))
			{
				m_outputDir = outBuf;
			}

			ImGui::Checkbox("Use Incremental Cook Cache (.cookcache)", &m_useCookCache);
			ImGui::Separator();

			// Progress bar & status
			ImGui::ProgressBar(m_progress, ImVec2(-1, 24.0f));
			ImGui::TextWrapped("%s", m_statusMessage.c_str());

			ImGui::Separator();

			if (!m_isPackaging && !m_packagingFinished)
			{
				if (ImGui::Button("Package Game", ImVec2(130.0f, 28.0f)))
				{
					executePackaging();
				}
				ImGui::SameLine();
				if (ImGui::Button("Cancel", ImVec2(80.0f, 28.0f)))
				{
					m_isOpen = false;
					ImGui::CloseCurrentPopup();
				}
			}
			else if (m_packagingFinished)
			{
				if (m_packagingSuccess)
				{
					if (ImGui::Button("Open Package Folder", ImVec2(160.0f, 28.0f)))
					{
						ShellExecuteA(nullptr, "open", m_finalOutputDir.c_str(), nullptr, nullptr, SW_SHOW);
					}
					ImGui::SameLine();
				}
				if (ImGui::Button("Close", ImVec2(80.0f, 28.0f)))
				{
					m_isOpen = false;
					ImGui::CloseCurrentPopup();
				}
			}
			else
			{
				ImGui::BeginDisabled();
				ImGui::Button("Packaging in progress...", ImVec2(180.0f, 28.0f));
				ImGui::EndDisabled();
			}

			ImGui::EndPopup();
		}
	}
}
