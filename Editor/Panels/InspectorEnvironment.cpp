#include "Editor/Panels/InspectorPanel.h"
#include "Editor/UI/AssetDragDropValidator.h"
#include "Engine/Core/Scene/Components.h"
#include <imgui.h>
#include <cstring>
#include <string>

namespace Editor
{
	void InspectorPanel::drawEnvironmentTab()
	{
		ImGui::TextColored(ImVec4{ 0.35f, 0.7f, 1.0f, 1.0f }, "World Environment & Post-Processing");
		ImGui::Spacing();

		if (!m_scene)
		{
			ImGui::TextDisabled("No active scene.");
			return;
		}

		// Find EnvironmentComponent entity in scene
		Core::Entity envEntity{};
		auto envView = m_scene->view<Core::EnvironmentComponent>();
		if (auto it = envView.begin(); it != envView.end())
		{
			envEntity = Core::Entity{ *it, m_scene.get() };
		}

		// Find PostProcessingComponent entity in scene
		Core::Entity ppEntity{};
		auto ppView = m_scene->view<Core::PostProcessingComponent>();
		if (auto it = ppView.begin(); it != ppView.end())
		{
			ppEntity = Core::Entity{ *it, m_scene.get() };
		}

		if (!envEntity.isValid() && !ppEntity.isValid())
		{
			ImGui::TextDisabled("No Environment or Post-Processing components found in scene.");
			ImGui::Spacing();
			if (ImGui::Button("+ Create World Environment Entity", ImVec2(-1.0f, 30.0f)))
			{
				auto entity = m_scene->createEntity("World Environment");
				entity.addComponent<Core::EnvironmentComponent>();
				entity.addComponent<Core::PostProcessingComponent>();
			}
			return;
		}

		if (envEntity.isValid())
		{
			auto& env = envEntity.getComponent<Core::EnvironmentComponent>();
			if (ImGui::CollapsingHeader("Sky & Atmosphere", ImGuiTreeNodeFlags_DefaultOpen))
			{
				const char* skyTypes[] = { "Procedural Gradient", "Skybox Texture", "Custom Color" };
				int curSky = static_cast<int>(env.skyType);
				if (ImGui::Combo("Sky Mode", &curSky, skyTypes, 3))
				{
					env.skyType = static_cast<Core::SkyType>(curSky);
				}

				float skyCol[4] = { env.skyColor.R(), env.skyColor.G(), env.skyColor.B(), env.skyColor.A() };
				if (ImGui::ColorEdit3("Sky Zenith Color", skyCol))
				{
					env.skyColor = Core::Color(skyCol[0], skyCol[1], skyCol[2], skyCol[3]);
				}

				float horCol[4] = { env.horizonColor.R(), env.horizonColor.G(), env.horizonColor.B(), env.horizonColor.A() };
				if (ImGui::ColorEdit3("Horizon Color", horCol))
				{
					env.horizonColor = Core::Color(horCol[0], horCol[1], horCol[2], horCol[3]);
				}

				float gndCol[4] = { env.groundColor.R(), env.groundColor.G(), env.groundColor.B(), env.groundColor.A() };
				if (ImGui::ColorEdit3("Ground / Nadir Color", gndCol))
				{
					env.groundColor = Core::Color(gndCol[0], gndCol[1], gndCol[2], gndCol[3]);
				}

				float ambCol[4] = { env.ambientColor.R(), env.ambientColor.G(), env.ambientColor.B(), env.ambientColor.A() };
				if (ImGui::ColorEdit3("Ambient Color", ambCol))
				{
					env.ambientColor = Core::Color(ambCol[0], ambCol[1], ambCol[2], ambCol[3]);
				}

				ImGui::SliderFloat("Sky Intensity", &env.skyIntensity, 0.0f, 100.0f, "%.2f");
				ImGui::SliderFloat("Sky Lighting Scale", &env.skyLightingScale, 0.0f, 2.0f, "%.2f");

				char texBuf[260]{};
				strncpy_s(texBuf, env.skyboxTexturePath.c_str(), sizeof(texBuf) - 1);
				if (ImGui::InputText("Skybox Texture", texBuf, sizeof(texBuf)))
				{
					env.skyboxTexturePath = texBuf;
				}

				// Asset Drag & Drop target for Skybox Texture
				Core::AssetGuid dropGuid;
				std::string dropPath;
				if (AssetDragDropValidator::acceptDrop(Core::AssetType::Texture, dropGuid, dropPath))
				{
					env.skyboxTexturePath = dropPath;
				}
			}
		}

		if (ppEntity.isValid())
		{
			auto& pp = ppEntity.getComponent<Core::PostProcessingComponent>();
			if (ImGui::CollapsingHeader("Tonemapping & Color (SDR)", ImGuiTreeNodeFlags_DefaultOpen))
			{
				ImGui::Checkbox("Enable Tonemapping", &pp.enableTonemapping);
				const char* tonemappers[] = { "ACES Filmic (Unreal / Godot 4)", "Reinhard", "Linear" };
				int curTm = static_cast<int>(pp.tonemapper);
				if (ImGui::Combo("Tonemapper", &curTm, tonemappers, 3))
				{
					pp.tonemapper = static_cast<Core::TonemapperType>(curTm);
				}

				ImGui::SliderFloat("Exposure", &pp.exposure, 0.1f, 5.0f, "%.2f");
				ImGui::SliderFloat("Gamma (sRGB)", &pp.gamma, 1.0f, 3.0f, "%.2f");
			}

			if (ImGui::CollapsingHeader("Anti-Aliasing (FXAA 3.11)", ImGuiTreeNodeFlags_DefaultOpen))
			{
				ImGui::Checkbox("Enable FXAA", &pp.enableFXAA);
				ImGui::SliderFloat("Subpixel Quality", &pp.fxaaSubpix, 0.0f, 1.0f, "%.2f");
				ImGui::SliderFloat("Edge Threshold", &pp.fxaaEdgeThreshold, 0.063f, 0.333f, "%.3f");
				ImGui::SliderFloat("Edge Threshold Min", &pp.fxaaEdgeThresholdMin, 0.0312f, 0.0833f, "%.4f");
			}

			if (ImGui::CollapsingHeader("Ambient Occlusion (SSAO)", ImGuiTreeNodeFlags_DefaultOpen))
			{
				ImGui::Checkbox("Enable SSAO", &pp.enableSSAO);
				ImGui::SliderFloat("Radius", &pp.ssaoRadius, 0.1f, 2.0f, "%.2f");
				ImGui::SliderFloat("Bias", &pp.ssaoBias, 0.001f, 0.1f, "%.3f");
				ImGui::SliderFloat("Intensity", &pp.ssaoIntensity, 0.0f, 4.0f, "%.2f");
			}

			if (ImGui::CollapsingHeader("Bloom (Physically-based)", ImGuiTreeNodeFlags_DefaultOpen))
			{
				ImGui::Checkbox("Enable Bloom", &pp.enableBloom);
				ImGui::SliderFloat("Threshold", &pp.bloomThreshold, 0.1f, 5.0f, "%.2f");
				ImGui::SliderFloat("Intensity (UE subtle)", &pp.bloomIntensity, 0.0f, 0.5f, "%.3f");
			}
		}

		// Sun / Directional Light quick overview
		auto lightView = m_scene->view<Core::LightComponent, Core::TransformComponent>();
		for (auto handle : lightView)
		{
			auto& light = lightView.get<Core::LightComponent>(handle);
			if (light.type == Core::LightType::Directional)
			{
				if (ImGui::CollapsingHeader("Directional Sunlight Overview", ImGuiTreeNodeFlags_DefaultOpen))
				{
					float sunCol[4] = { light.color.R(), light.color.G(), light.color.B(), light.color.A() };
					if (ImGui::ColorEdit3("Sunlight Color", sunCol))
					{
						light.color = Core::Color(sunCol[0], sunCol[1], sunCol[2], sunCol[3]);
					}
					ImGui::SliderFloat("Sunlight Intensity", &light.intensity, 0.0f, 10.0f, "%.2f");
					ImGui::Checkbox("Cast Sunlight Shadows", &light.castShadows);
				}
				break;
			}
		}
	}

	void InspectorPanel::drawHistoryTab()
	{
		ImGui::TextColored(ImVec4{ 0.35f, 0.7f, 1.0f, 1.0f }, "Command History");
		ImGui::Spacing();
		if (!m_history)
		{
			ImGui::TextDisabled("No history attached.");
			return;
		}

		ImGui::Text("Undo Count: %zu | Redo Count: %zu", m_history->getUndoCount(), m_history->getRedoCount());
		ImGui::Text("Memory: %.2f KB", m_history->getMemoryUsage() / 1024.0f);
		ImGui::Separator();

		if (ImGui::Button("Undo", ImVec2{ 80.0f, 0.0f }) && m_history->canUndo())
		{
			m_history->undo();
		}
		ImGui::SameLine();
		if (ImGui::Button("Redo", ImVec2{ 80.0f, 0.0f }) && m_history->canRedo())
		{
			m_history->redo();
		}
		ImGui::SameLine();
		if (ImGui::Button("Clear"))
		{
			m_history->clear();
		}

		ImGui::Spacing();
		ImGui::TextDisabled("Recent Commands:");
		for (const auto& cmd : m_history->getUndoStack())
		{
			ImGui::BulletText("%s", std::string(cmd->getName()).c_str());
		}
	}
}
