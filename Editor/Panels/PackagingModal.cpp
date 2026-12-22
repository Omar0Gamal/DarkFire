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

	PackagingModal::~PackagingModal()
	{
		if (m_worker.joinable())
		{
			m_worker.join();
		}
	}

	void PackagingModal::setStatus(std::string message)
	{
		std::lock_guard lock(m_statusMutex);
		m_statusMessage = std::move(message);
	}

	std::string PackagingModal::getStatus() const
	{
		std::lock_guard lock(m_statusMutex);
		return m_statusMessage;
	}

	void PackagingModal::open(const std::filesystem::path& projectPath)
	{
		if (m_isPackaging)
		{
			// A job is still running: just show its progress again, do not reset it or allow a second one.
			m_isOpen = true;
			return;
		}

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
		setStatus("Ready to package project '" + m_projectName + "'.");
	}

	void PackagingModal::executePackaging()
	{
		if (m_isPackaging)
		{
			return;
		}
		if (m_worker.joinable())
		{
			m_worker.join(); // previous job already finished
		}

		m_isPackaging = true;
		m_packagingFinished = false;
		m_packagingSuccess = false;
		m_progress = 0.05f;
		setStatus("Starting packaging pipeline...");

		PackagingJob job;
		job.projectPath = m_projectPath;
		job.configName = (m_configIndex == 0) ? "Release" : ((m_configIndex == 1) ? "Debug" : "Dist");
		job.stagingDir = std::filesystem::path(m_outputDir) / m_projectName / "Package";
		job.useCookCache = m_useCookCache;
		m_finalOutputDir = job.stagingDir.string();

		m_worker = std::thread(
			[this, job = std::move(job)]()
			{
				const auto result = cookAndStage(job);
				if (result)
				{
					m_progress = 1.0f;
					setStatus("Packaging finished successfully!");
					m_packagingSuccess = true;
				}
				else
				{
					setStatus("Packaging error: " + result.error());
					m_packagingSuccess = false;
				}

				m_packagingFinished = true;
				m_isPackaging = false;
			});
	}

	Result<void, std::string> PackagingModal::cookAndStage(const PackagingJob& job)
	{
		const std::filesystem::path& stagingDir = job.stagingDir;
		const std::string& configName = job.configName;
		std::error_code ec;
		std::filesystem::create_directories(stagingDir, ec);

		// Run dfcook to cook incrementally, create .paks, and stage runtime files by hash
		m_progress = 0.25f;
		setStatus("Cooking assets, building PAK archives & staging...");

		std::string dfcookPath = "bin/" + configName + "-windows-x86_64/Tools/dfcook/dfcook.exe";
		if (!std::filesystem::exists(dfcookPath, ec))
		{
			dfcookPath = "bin/Debug-windows-x86_64/Tools/dfcook/dfcook.exe";
		}

		if (!std::filesystem::exists(dfcookPath, ec))
		{
			return Result<void, std::string>::error("dfcook.exe not found. Please build Tools/dfcook first.");
		}

		std::string cmd = "\"" + dfcookPath + "\" --project \"" + job.projectPath.string() + "\" --output \"" +
						  stagingDir.string() + "\" --all --stage " + configName;
		cmd += job.useCookCache ? " --cache" : " --force";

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

		// No close button while a job runs: the modal must stay the only way to observe and restart packaging.
		const bool packaging = m_isPackaging;
		if (ImGui::BeginPopupModal("Package Game##PackagingModalWindow", packaging ? nullptr : &m_isOpen,
				ImGuiWindowFlags_NoResize))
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
			ImGui::ProgressBar(m_progress.load(), ImVec2(-1, 24.0f));
			const std::string status = getStatus();
			ImGui::TextWrapped("%s", status.c_str());

			ImGui::Separator();

			if (!packaging && !m_packagingFinished)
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
