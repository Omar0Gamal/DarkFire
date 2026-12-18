#include "Engine/Runtime/SceneRuntimeAdvancedUI.h"
#include "Engine/Renderer/DebugRenderer.h"
#include "Engine/Core/Serialization/SceneSerializer.h"
#include <imgui.h>
#include <algorithm>
#include <filesystem>
#include <string>

namespace df::runtime
{
	namespace
	{
		void clampDDGIProbeCounts(int counts[3], const df::Vector3& previous)
		{
			constexpr int kMaxProbes = 2048;
			for (int i = 0; i < 3; ++i)
			{
				counts[i] = std::clamp(counts[i], 2, 32);
			}
			int prev[3] = {std::clamp(static_cast<int>(previous.x + 0.5f), 2, 32),
				std::clamp(static_cast<int>(previous.y + 0.5f), 2, 32),
				std::clamp(static_cast<int>(previous.z + 0.5f), 2, 32)};
			while (counts[0] * counts[1] * counts[2] > kMaxProbes)
			{
				// Prefer shrinking unchanged axes first so the actively dragged slider takes priority.
				int shrinkAxis = -1;
				int maxUnchanged = 2;
				for (int i = 0; i < 3; ++i)
				{
					if (counts[i] == prev[i] && counts[i] > maxUnchanged)
					{
						maxUnchanged = counts[i];
						shrinkAxis = i;
					}
				}
				if (shrinkAxis < 0)
				{
					shrinkAxis = 0;
					for (int i = 1; i < 3; ++i)
					{
						if (counts[i] > counts[shrinkAxis]) shrinkAxis = i;
					}
				}
				if (counts[shrinkAxis] <= 2) break;
				--counts[shrinkAxis];
			}
		}

		df::Vector3 resolveEntityWorldPosition(const df::Scene& scene, entt::entity entity,
			const df::TransformComponent*& outTc)
		{
			const auto& registry = scene.getRegistry();
			outTc = registry.try_get<df::TransformComponent>(entity);
			if (const auto* wt = registry.try_get<df::WorldTransform>(entity))
			{
				return df::math::getTranslation(wt->worldMatrix);
			}
			return outTc ? outTc->position : df::Vector3(0.0f, 0.0f, 0.0f);
		}
	}

	void drawProbePlacementGizmos(df::Scene& scene, bool showDDGIProbesGizmo, bool showReflectionProbeGizmo)
	{
		if (!showDDGIProbesGizmo && !showReflectionProbeGizmo) return;

		using df::renderer::DebugRenderer;

		if (showDDGIProbesGizmo)
		{
			auto ddgiView = scene.view<df::DDGIProbeVolumeComponent>();
			for (auto de : ddgiView)
			{
				const auto& ddgi = ddgiView.get<df::DDGIProbeVolumeComponent>(de);
				const df::TransformComponent* tc = nullptr;
				df::Vector3 entityPos = resolveEntityWorldPosition(scene, de, tc);
				df::Vector3 gridOrigin = entityPos + ddgi.origin;

				int cx = std::clamp(static_cast<int>(ddgi.probeCounts.x + 0.5f), 1, 32);
				int cy = std::clamp(static_cast<int>(ddgi.probeCounts.y + 0.5f), 1, 32);
				int cz = std::clamp(static_cast<int>(ddgi.probeCounts.z + 0.5f), 1, 32);
				float spacing = std::max(ddgi.probeSpacing, 0.1f);

				df::Vector3 countsF(static_cast<float>(cx), static_cast<float>(cy), static_cast<float>(cz));
				df::Vector3 volumeFullSize = countsF * spacing;
				df::Vector4 volumeColor =
					ddgi.enabled ? df::Vector4(0.15f, 0.90f, 1.0f, 1.0f) : df::Vector4(0.45f, 0.50f, 0.55f, 1.0f);

				DebugRenderer::drawBox(gridOrigin, volumeFullSize, df::Quaternion::Identity, volumeColor);

				// Origin crosshair
				DebugRenderer::drawLine(gridOrigin - df::Vector3(0.6f, 0.0f, 0.0f),
					gridOrigin + df::Vector3(0.6f, 0.0f, 0.0f), df::Vector4(1.0f, 1.0f, 1.0f, 1.0f));
				DebugRenderer::drawLine(gridOrigin - df::Vector3(0.0f, 0.6f, 0.0f),
					gridOrigin + df::Vector3(0.0f, 0.6f, 0.0f), df::Vector4(1.0f, 1.0f, 1.0f, 1.0f));
				DebugRenderer::drawLine(gridOrigin - df::Vector3(0.0f, 0.0f, 0.6f),
					gridOrigin + df::Vector3(0.0f, 0.0f, 0.6f), df::Vector4(1.0f, 1.0f, 1.0f, 1.0f));

				// Draw each probe marker using exact HLSL grid formula (Lighting.hlsli)
				for (int iz = 0; iz < cz; ++iz)
				{
					for (int iy = 0; iy < cy; ++iy)
					{
						for (int ix = 0; ix < cx; ++ix)
						{
							df::Vector3 offset((static_cast<float>(ix) - countsF.x * 0.5f + 0.5f) * spacing,
								(static_cast<float>(iy) - countsF.y * 0.5f + 0.5f) * spacing,
								(static_cast<float>(iz) - countsF.z * 0.5f + 0.5f) * spacing);
							df::Vector3 probePos = gridOrigin + offset;
							df::Vector4 probeColor = ddgi.enabled
														 ? ((probePos.y > 4.5f) ? df::Vector4(0.20f, 0.92f, 1.0f, 1.0f)
																				: df::Vector4(0.25f, 1.0f, 0.55f, 1.0f))
														 : df::Vector4(0.5f, 0.5f, 0.5f, 1.0f);
							DebugRenderer::drawSphere(probePos, 0.14f, probeColor, 6);
						}
					}
				}
			}
		}

		if (showReflectionProbeGizmo)
		{
			auto probeView = scene.view<df::ReflectionProbeComponent>();
			for (auto pe : probeView)
			{
				const auto& pr = probeView.get<df::ReflectionProbeComponent>(pe);
				const df::TransformComponent* tc = nullptr;
				df::Vector3 center = resolveEntityWorldPosition(scene, pe, tc);
				df::Quaternion rot = tc ? tc->rotation : df::Quaternion::Identity;

				df::Vector4 boxColor = pr.bakedCubemapPath.empty() ? df::Vector4(0.6f, 0.5f, 0.35f, 1.0f)
																   : df::Vector4(1.0f, 0.78f, 0.15f, 1.0f);
				df::Vector3 fullSize = pr.boxExtents * 2.0f;
				DebugRenderer::drawBox(center, fullSize, rot, boxColor);

				df::Vector4 coreColor(1.0f, 0.90f, 0.25f, 1.0f);
				DebugRenderer::drawSphere(center, 0.35f, coreColor, 12);
				DebugRenderer::drawLine(center - df::Vector3(1.0f, 0.0f, 0.0f), center + df::Vector3(1.0f, 0.0f, 0.0f),
					df::Vector4(1.0f, 0.35f, 0.25f, 1.0f));
				DebugRenderer::drawLine(center - df::Vector3(0.0f, 1.0f, 0.0f), center + df::Vector3(0.0f, 1.0f, 0.0f),
					df::Vector4(0.35f, 1.0f, 0.35f, 1.0f));
				DebugRenderer::drawLine(center - df::Vector3(0.0f, 0.0f, 1.0f), center + df::Vector3(0.0f, 0.0f, 1.0f),
					df::Vector4(0.35f, 0.65f, 1.0f, 1.0f));
			}
		}
	}

	void renderProbeLiveEditingControls(std::shared_ptr<df::Scene>& scene, df::PostProcessingComponent* pp,
		bool& showDDGIProbesGizmo, bool& showReflectionProbeGizmo, bool includeFineTuning)
	{
		if (!scene) return;

		ImGui::Checkbox("Show DDGI Probe Grid [H]", &showDDGIProbesGizmo);
		ImGui::Checkbox("Show Baked Probe Box [J]", &showReflectionProbeGizmo);

		int probeUiId = 0;
		auto probeView = scene->view<df::ReflectionProbeComponent>();
		for (auto pe : probeView)
		{
			ImGui::PushID(probeUiId++);
			auto& pr = probeView.get<df::ReflectionProbeComponent>(pe);
			bool hasProbe = !pr.bakedCubemapPath.empty();
			if (ImGui::Checkbox("Baked Reflection Probe", &hasProbe))
			{
				pr.bakedCubemapPath = hasProbe ? "Assets/Textures/SponzaAtrium_BakedProbe.dds" : "";
				pr.boxProjection = hasProbe;
				if (pp) pp->enableBoxProjectedIBL = hasProbe;
			}
			if (hasProbe)
			{
				ImGui::Indent();
				ImGui::SliderFloat("Probe Specular Intensity", &pr.intensity, 0.0f, 2.0f, "%.2f");
				if (ImGui::Checkbox("Box Projection", &pr.boxProjection) && pp)
				{
					pp->enableBoxProjectedIBL = pr.boxProjection;
				}
				if (auto* tc = scene->getRegistry().try_get<df::TransformComponent>(pe))
				{
					if (ImGui::DragFloat3("Probe Center", &tc->position.x, 0.05f, -50.0f, 50.0f, "%.2f m"))
					{
						tc->syncPreviousTransform();
						if (auto* wt = scene->getRegistry().try_get<df::WorldTransform>(pe)) wt->isDirty = true;
						if (pp) pp->iblBoxCenter = tc->position;
					}
				}
				if (ImGui::DragFloat3("Probe Half-Extents", &pr.boxExtents.x, 0.05f, 0.5f, 60.0f, "%.2f m"))
				{
					pr.boxExtents.x = std::max(pr.boxExtents.x, 0.5f);
					pr.boxExtents.y = std::max(pr.boxExtents.y, 0.5f);
					pr.boxExtents.z = std::max(pr.boxExtents.z, 0.5f);
					if (pp) pp->iblBoxExtents = pr.boxExtents;
				}
				ImGui::Unindent();
			}
			ImGui::PopID();
		}

		auto ddgiView = scene->view<df::DDGIProbeVolumeComponent>();
		for (auto de : ddgiView)
		{
			ImGui::PushID(probeUiId++);
			auto& ddgi = ddgiView.get<df::DDGIProbeVolumeComponent>(de);
			ImGui::Checkbox("Dynamic Global Illumination (DDGI)", &ddgi.enabled);
			if (ddgi.enabled)
			{
				ImGui::Indent();
				ImGui::SliderFloat("GI Bounce Intensity", &ddgi.intensity, 0.0f, 3.0f, "%.2f");
				ImGui::DragFloat3("DDGI Grid Origin", &ddgi.origin.x, 0.05f, -50.0f, 50.0f, "%.2f m");
				ImGui::SliderFloat("DDGI Probe Spacing", &ddgi.probeSpacing, 0.5f, 6.0f, "%.2f m");

				int counts[3] = {std::clamp(static_cast<int>(ddgi.probeCounts.x + 0.5f), 2, 32),
					std::clamp(static_cast<int>(ddgi.probeCounts.y + 0.5f), 2, 32),
					std::clamp(static_cast<int>(ddgi.probeCounts.z + 0.5f), 2, 32)};
				if (ImGui::SliderInt3("DDGI Probe Counts", counts, 2, 32))
				{
					clampDDGIProbeCounts(counts, ddgi.probeCounts);
					ddgi.probeCounts = df::Vector3(static_cast<float>(counts[0]), static_cast<float>(counts[1]),
						static_cast<float>(counts[2]));
				}
				ImGui::TextDisabled("Active Probes: %d / 2048", counts[0] * counts[1] * counts[2]);

				if (includeFineTuning)
				{
					ImGui::SliderFloat("Normal Bias", &ddgi.normalBias, 0.01f, 0.5f, "%.2f m");
					ImGui::SliderFloat("Temporal Hysteresis", &ddgi.hysteresis, 0.5f, 0.99f, "%.2f");
					ImGui::SliderFloat("Energy Preservation", &ddgi.energyPreservation, 0.1f, 1.5f, "%.2f");
					ImGui::SliderFloat("Bounce Albedo Boost", &ddgi.albedoBoost, 1.0f, 10.0f, "%.2f");
					ImGui::SliderFloat("Unoccluded Sky Fraction", &ddgi.unoccludedSkyFraction, 0.0f, 1.0f, "%.2f");
				}
				ImGui::Unindent();
			}
			ImGui::PopID();
		}

		static float s_saveMsgTimer = 0.0f;
		static std::string s_saveMsg;
		if (ImGui::Button("Save Tuned Scene to Disk", ImVec2(-1.0f, 26.0f)))
		{
			df::SceneSerializer serializer(scene.get());
			int savedCount = 0;
			std::string savedWhere;
			const std::filesystem::path candidates[] = {"Scenes/SponzaAtrium.scene",
				"Templates/GraphicsTest3D/Scenes/SponzaAtrium.scene"};
			for (const auto& candidate : candidates)
			{
				if (candidate.has_parent_path() && std::filesystem::exists(candidate.parent_path()))
				{
					if (serializer.serializeToFile(candidate))
					{
						++savedCount;
						if (!savedWhere.empty()) savedWhere += " & ";
						savedWhere += candidate.generic_string();
					}
				}
			}
			if (savedCount == 0 && serializer.serializeToFile("Scenes/SponzaAtrium.scene"))
			{
				++savedCount;
				savedWhere = "Scenes/SponzaAtrium.scene";
			}
			s_saveMsg = (savedCount > 0) ? ("Saved: " + savedWhere) : "Save failed!";
			s_saveMsgTimer = 4.0f;
		}
		if (s_saveMsgTimer > 0.0f)
		{
			s_saveMsgTimer -= ImGui::GetIO().DeltaTime;
			ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.55f, 1.0f), "%s", s_saveMsg.c_str());
		}
	}

	namespace
	{
		void resetCameraToScreenshotPose(df::Scene& scene)
		{
			auto camView = scene.view<df::CameraComponent, df::TransformComponent>();
			for (auto ce : camView)
			{
				auto& cc = camView.get<df::CameraComponent>(ce);
				if (cc.isPrimary)
				{
					auto& tc = camView.get<df::TransformComponent>(ce);
					tc.position = df::Vector3(-11.68f, 0.75f, 0.356f);
					tc.setEulerDegrees(df::Vector3(-12.55f, 90.0f, 0.0f));
					cc.fov = 40.0f;
					break;
				}
			}
		}

		void drawDebugViewSelector(df::PostProcessingComponent& pp)
		{
			ImGui::Separator();
			ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "Debug Validation Views [Keys 0 - 11]:");
			int curDbg = static_cast<int>(pp.debugView);
			if (curDbg < 0 || curDbg > 11) curDbg = 0;
			if (ImGui::Combo("Debug Buffer", &curDbg,
					"0: Lit (Final)\0"
					"1: Albedo Clay (0.8)\0"
					"2: Raw SSAO (R8)\0"
					"3: Raw DDGI Irradiance\0"
					"4: DDGI Probe Spheres\0"
					"5: White Furnace Error\0"
					"6: Bloom\0"
					"7: Shadow Map\0"
					"8: World Normals\0"
					"9: Albedo\0"
					"10: Metal / Rough\0"
					"11: Velocity / SSR\0\0"))
			{
				pp.debugView = static_cast<uint32_t>(curDbg);
			}

			static const char* const s_dbgLabels[] = {"0: Lit", "1: Clay 0.8", "2: Raw SSAO", "3: DDGI Irrad",
				"4: Probes", "5: Furnace Err", "6: Bloom", "7: Shadows", "8: Normals", "9: Albedo", "10: M/R",
				"11: Velocity"};
			for (uint32_t i = 0; i < 12; ++i)
			{
				if (i % 4 != 0) ImGui::SameLine();
				bool active = (pp.debugView == i);
				if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.55f, 0.85f, 1.0f));
				if (ImGui::Button(s_dbgLabels[i], ImVec2(92.0f, 22.0f)))
				{
					pp.debugView = i;
				}
				if (active) ImGui::PopStyleColor();
			}
		}

		void drawGeometryControls(df::PostProcessingComponent& pp)
		{
			ImGui::Separator();
			ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "Geometry & Culling:");
			ImGui::Combo("Mesh LOD Mode", &pp.meshLodBias,
				"Auto (Distance LOD0-LOD2)\0Force LOD0 (Full Detail)\0Force LOD1 (Medium ~50%)\0Force LOD2 (Coarse "
				"~25%)\0\0");
			ImGui::Checkbox("Hardware Tessellation (PN-Triangles)", &pp.enableTessellation);
			if (pp.enableTessellation)
			{
				ImGui::Indent();
				ImGui::SliderFloat("Tessellation Factor", &pp.tessellationFactor, 1.0f, 12.0f, "%.1f");
				ImGui::Unindent();
			}
			ImGui::Checkbox("GPU-Driven Frustum Culling", &pp.enableGpuCulling);
			ImGui::Checkbox("Clustered Light Culling (16x16x24)", &pp.enableClusteredLighting);
		}

		// Pitch/yaw and intensity of the first directional light.
		void drawSunControls(df::Scene& scene)
		{
			auto lightView = scene.view<df::LightComponent, df::TransformComponent>();
			for (auto le : lightView)
			{
				auto& lc = lightView.get<df::LightComponent>(le);
				if (lc.type == df::LightType::Directional)
				{
					auto& tc = lightView.get<df::TransformComponent>(le);
					df::Vector3 degs = tc.eulerDegrees;
					bool changed = false;
					if (ImGui::SliderFloat("Elevation (Pitch)", &degs.x, 5.0f, 89.0f, "%.1f deg")) changed = true;
					if (ImGui::SliderFloat("Azimuth (Yaw)", &degs.y, 0.0f, 360.0f, "%.1f deg")) changed = true;
					if (changed) tc.setEulerDegrees(degs);
					ImGui::SliderFloat("Sun Radiance Intensity", &lc.intensity, 0.0f, 12.0f, "%.2f");
					break;
				}
			}
		}

		void drawEnvironmentControls(df::EnvironmentComponent& env)
		{
			ImGui::Separator();
			ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "Environment & Atmosphere:");
			int skyMode = (env.skyType == df::SkyType::SkyboxTexture) ? 1 : 0;
			if (ImGui::Combo("Sky Type", &skyMode, "Procedural Physical Sky\0HDRI Skybox (05-18_Day_D.hdr)\0\0"))
			{
				env.skyType = (skyMode == 1) ? df::SkyType::SkyboxTexture : df::SkyType::ProceduralGradient;
				if (skyMode == 1) env.skyboxTexturePath = "Assets/Textures/05-18_Day_D.hdr";
			}
			ImGui::SliderFloat("Sky Intensity", &env.skyIntensity, 0.0f, 100.0f, "%.2f");
			ImGui::SliderFloat("Sky Lighting Scale", &env.skyLightingScale, 0.0f, 2.0f, "%.2f");
			ImGui::SliderFloat("Fog Sun Scattering", &env.fogSunScattering, 0.0f, 2.0f, "%.2f");
			ImGui::SliderFloat("Fog Height Falloff", &env.fogHeightFalloff, 0.001f, 0.5f, "%.3f");
		}
	}

	void renderAdvancedDeveloperToolsTab(std::shared_ptr<df::Scene>& scene, df::PostProcessingComponent* pp,
		df::EnvironmentComponent* env, bool& showDDGIProbesGizmo, bool& showReflectionProbeGizmo)
	{
		ImGui::Spacing();
		if (ImGui::Button("Reset Camera to Screenshot Pose [R]", ImVec2(-1.0f, 26.0f)))
		{
			resetCameraToScreenshotPose(*scene);
		}

		if (pp)
		{
			drawDebugViewSelector(*pp);

			drawGeometryControls(*pp);

			ImGui::Separator();
			ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "Directional Sun:");
			drawSunControls(*scene);

			ImGui::Separator();
			ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "SSAO & Micro-Occlusion:");
			ImGui::SliderFloat("SSAO Radius", &pp->ssaoRadius, 0.1f, 2.0f, "%.2f m");
			ImGui::SliderFloat("SSAO Bias", &pp->ssaoBias, 0.001f, 0.1f, "%.4f");
			ImGui::SliderFloat("SSAO Direct Influence", &pp->ssaoDirectLightInfluence, 0.0f, 1.0f, "%.2f");

			ImGui::Separator();
			ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "Screen-Space Reflections (SSR):");
			ImGui::SliderFloat("SSR Max Distance", &pp->ssrMaxDistance, 5.0f, 150.0f, "%.1f m");
			ImGui::SliderFloat("SSR Thickness", &pp->ssrThickness, 0.05f, 2.0f, "%.2f");
			ImGui::SliderFloat("SSR Roughness Cutoff", &pp->ssrRoughnessCutoff, 0.1f, 1.0f, "%.2f");
			ImGui::SliderFloat("SSR Intensity", &pp->ssrIntensity, 0.0f, 2.0f, "%.2f");

			ImGui::Separator();
			ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "Probe Placement & Live Fine-Tuning:");
			renderProbeLiveEditingControls(scene, pp, showDDGIProbesGizmo, showReflectionProbeGizmo, true);

			ImGui::Separator();
			ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "Motion Blur & Bloom:");
			ImGui::SliderFloat("Shutter Angle", &pp->motionBlurShutterAngle, 0.0f, 1.0f, "%.2f");
			ImGui::SliderFloat("Max Blur Radius", &pp->motionBlurMaxRadius, 1.0f, 64.0f, "%.0f px");
			ImGui::SliderFloat("Bloom Threshold", &pp->bloomThreshold, 0.1f, 4.0f, "%.2f");
			ImGui::SliderFloat("Bloom Intensity", &pp->bloomIntensity, 0.0f, 0.5f, "%.3f");

			ImGui::Separator();
			ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "Color Grading:");
			ImGui::SliderFloat("Contrast", &pp->contrast, 0.5f, 1.8f, "%.2f");
			ImGui::SliderFloat("Saturation", &pp->saturation, 0.0f, 2.0f, "%.2f");
			ImGui::SliderFloat("Color Temperature", &pp->colorTemperature, -1.0f, 1.0f, "%.2f");
			ImGui::SliderFloat("Optical Vignette", &pp->vignetteIntensity, 0.0f, 1.0f, "%.2f");
		}

		if (env)
		{
			drawEnvironmentControls(*env);
		}

		ImGui::EndTabItem();
	}
}
