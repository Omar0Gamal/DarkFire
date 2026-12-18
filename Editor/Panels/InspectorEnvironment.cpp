#include "Editor/Panels/InspectorPanel.h"
#include "Editor/UI/AssetDragDropValidator.h"
#include "Engine/Core/Scene/Components.h"
#include <imgui.h>
#include <cstring>
#include <string>

namespace df::editor
{
	namespace
	{
		void colorEdit3(const char* label, df::Color& color)
		{
			float rgba[4] = {color.R(), color.G(), color.B(), color.A()};
			if (ImGui::ColorEdit3(label, rgba))
			{
				color = df::Color(rgba[0], rgba[1], rgba[2], rgba[3]);
			}
		}

		void drawSkySettings(df::EnvironmentComponent& env)
		{
			if (!ImGui::CollapsingHeader("Sky & Atmosphere", ImGuiTreeNodeFlags_DefaultOpen)) return;
			const char* skyTypes[] = {"Procedural Gradient", "Skybox Texture", "Custom Color"};
			int curSky = static_cast<int>(env.skyType);
			if (ImGui::Combo("Sky Mode", &curSky, skyTypes, 3))
			{
				env.skyType = static_cast<df::SkyType>(curSky);
			}

			colorEdit3("Sky Zenith Color", env.skyColor);
			colorEdit3("Horizon Color", env.horizonColor);
			colorEdit3("Ground / Nadir Color", env.groundColor);
			colorEdit3("Ambient Color", env.ambientColor);

			ImGui::SliderFloat("Sky Intensity", &env.skyIntensity, 0.0f, 100.0f, "%.2f");
			ImGui::SliderFloat("Sky Lighting Scale", &env.skyLightingScale, 0.0f, 2.0f, "%.2f");

			char texBuf[260]{};
			strncpy_s(texBuf, env.skyboxTexturePath.c_str(), sizeof(texBuf) - 1);
			if (ImGui::InputText("Skybox Texture", texBuf, sizeof(texBuf)))
			{
				env.skyboxTexturePath = texBuf;
			}

			// Asset Drag & Drop target for Skybox Texture
			df::AssetGuid dropGuid;
			std::string dropPath;
			if (AssetDragDropValidator::acceptDrop(df::AssetType::Texture, dropGuid, dropPath))
			{
				env.skyboxTexturePath = dropPath;
			}
		}

		void drawPostProcessSettings(df::PostProcessingComponent& pp)
		{
			if (ImGui::CollapsingHeader("Tonemapping & Color (SDR)", ImGuiTreeNodeFlags_DefaultOpen))
			{
				ImGui::Checkbox("Enable Tonemapping", &pp.enableTonemapping);
				const char* tonemappers[] = {"ACES Filmic (Unreal / Godot 4)", "Reinhard", "Linear"};
				int curTm = static_cast<int>(pp.tonemapper);
				if (ImGui::Combo("Tonemapper", &curTm, tonemappers, 3))
				{
					pp.tonemapper = static_cast<df::TonemapperType>(curTm);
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

		// Color, intensity and shadows of the first directional light.
		void drawSunOverview(df::Scene& scene)
		{
			// Sun / Directional Light quick overview
			auto lightView = scene.view<df::LightComponent, df::TransformComponent>();
			for (auto handle : lightView)
			{
				auto& light = lightView.get<df::LightComponent>(handle);
				if (light.type == df::LightType::Directional)
				{
					if (ImGui::CollapsingHeader("Directional Sunlight Overview", ImGuiTreeNodeFlags_DefaultOpen))
					{
						colorEdit3("Sunlight Color", light.color);
						ImGui::SliderFloat("Sunlight Intensity", &light.intensity, 0.0f, 10.0f, "%.2f");
						ImGui::Checkbox("Cast Sunlight Shadows", &light.castShadows);
					}
					break;
				}
			}
		}
	}

	void InspectorPanel::drawEnvironmentTab()
	{
		ImGui::TextColored(ImVec4{0.35f, 0.7f, 1.0f, 1.0f}, "World Environment & Post-Processing");
		ImGui::Spacing();

		if (!m_scene)
		{
			ImGui::TextDisabled("No active scene.");
			return;
		}

		// Find EnvironmentComponent entity in scene
		df::Entity envEntity{};
		auto envView = m_scene->view<df::EnvironmentComponent>();
		if (auto it = envView.begin(); it != envView.end())
		{
			envEntity = df::Entity{*it, m_scene.get()};
		}

		// Find PostProcessingComponent entity in scene
		df::Entity ppEntity{};
		auto ppView = m_scene->view<df::PostProcessingComponent>();
		if (auto it = ppView.begin(); it != ppView.end())
		{
			ppEntity = df::Entity{*it, m_scene.get()};
		}

		if (!envEntity.isValid() && !ppEntity.isValid())
		{
			ImGui::TextDisabled("No Environment or Post-Processing components found in scene.");
			ImGui::Spacing();
			if (ImGui::Button("+ Create World Environment Entity", ImVec2(-1.0f, 30.0f)))
			{
				auto entity = m_scene->createEntity("World Environment");
				entity.addComponent<df::EnvironmentComponent>();
				entity.addComponent<df::PostProcessingComponent>();
			}
			return;
		}

		if (envEntity.isValid())
		{
			drawSkySettings(envEntity.getComponent<df::EnvironmentComponent>());
		}

		if (ppEntity.isValid())
		{
			drawPostProcessSettings(ppEntity.getComponent<df::PostProcessingComponent>());
		}

		drawSunOverview(*m_scene);
	}

	void InspectorPanel::drawHistoryTab()
	{
		ImGui::TextColored(ImVec4{0.35f, 0.7f, 1.0f, 1.0f}, "Command History");
		ImGui::Spacing();
		if (!m_history)
		{
			ImGui::TextDisabled("No history attached.");
			return;
		}

		ImGui::Text("Undo Count: %zu | Redo Count: %zu", m_history->getUndoCount(), m_history->getRedoCount());
		ImGui::Text("Memory: %.2f KB", m_history->getMemoryUsage() / 1024.0f);
		ImGui::Separator();

		if (ImGui::Button("Undo", ImVec2{80.0f, 0.0f}) && m_history->canUndo())
		{
			m_history->undo();
		}
		ImGui::SameLine();
		if (ImGui::Button("Redo", ImVec2{80.0f, 0.0f}) && m_history->canRedo())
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
