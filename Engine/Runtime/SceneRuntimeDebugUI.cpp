#include "Engine/Runtime/SceneRuntimeAdvancedUI.h"
#include "Engine/Runtime/SceneRuntimeLayer.h"
#include "Engine/Runtime/Application.h"
#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Renderer/Validation/GraphicsValidationSuite.h"
#include "Engine/Platform/Input.h"
#include "Engine/Platform/KeyCodes.h"
#include <imgui.h>
#include <algorithm>
#include <cstdio>

namespace df::runtime
{
	static const char* kScreenshotDestination = "Docs/images/engine.png";
	static float s_screenshotToastTimer = 0.0f;
	static std::string s_screenshotToastText;

	// Capture happens in Application before ImGui/Present, so UI and overlays never end up in the image.
	static void requestRuntimeScreenshot()
	{
		Application::get().requestScreenshot(kScreenshotDestination,
			[](bool ok, const std::string& path)
			{
				s_screenshotToastText =
					ok ? ("Screenshot saved to " + path) : std::string("Failed to save screenshot!");
				s_screenshotToastTimer = 3.5f;
			});
	}

	void SceneRuntimeLayer::onImGuiRender()
	{
		if (!m_scene || !ImGui::GetCurrentContext()) return;

		// [F12] Take Screenshot
		if (df::platform::Input::isKeyJustPressed(df::platform::KeyCode::F12))
		{
			requestRuntimeScreenshot();
		}

		if (df::platform::Input::isKeyJustPressed(df::platform::KeyCode::G) ||
			df::platform::Input::isKeyJustPressed(df::platform::KeyCode::Tab))
		{
			m_showEffectsMenu = !m_showEffectsMenu;
		}

		if (!ImGui::GetIO().WantCaptureKeyboard)
		{
			if (df::platform::Input::isKeyJustPressed(df::platform::KeyCode::H))
			{
				m_showDDGIProbesGizmo = !m_showDDGIProbesGizmo;
			}
			if (df::platform::Input::isKeyJustPressed(df::platform::KeyCode::J))
			{
				m_showReflectionProbeGizmo = !m_showReflectionProbeGizmo;
			}

			const df::platform::KeyCode valKeys[6] = {df::platform::KeyCode::F1, df::platform::KeyCode::F2, df::platform::KeyCode::F3,
				df::platform::KeyCode::F4, df::platform::KeyCode::F5, df::platform::KeyCode::F6};
			for (int k = 0; k < 6; ++k)
			{
				if (df::platform::Input::isKeyJustPressed(valKeys[k]))
				{
					int requested = k + 1;
					m_activeValidationTestId = (m_activeValidationTestId == requested) ? 0 : requested;
					m_validationSceneDirty = true;
					Application::get().getRenderer().resetDDGIHistory();
					break;
				}
			}
		}

		drawProbePlacementGizmos(*m_scene, m_showDDGIProbesGizmo, m_showReflectionProbeGizmo);

		if (df::platform::Input::isKeyJustPressed(df::platform::KeyCode::R))
		{
			auto camView = m_scene->view<df::CameraComponent, df::TransformComponent>();
			for (auto ce : camView)
			{
				auto& cc = camView.get<df::CameraComponent>(ce);
				if (cc.isPrimary)
				{
					auto& tc = camView.get<df::TransformComponent>(ce);
					tc.position = df::Vector3(-12.70f, 1.42f, 0.356f);
					tc.setEulerDegrees(df::Vector3(-9.2f, 90.0f, 0.0f));
					cc.fov = 51.0f;
					break;
				}
			}
		}

		auto view = m_scene->view<df::HUDTelemetryComponent>();
		for (auto entity : view)
		{
			const auto& hud = view.get<df::HUDTelemetryComponent>(entity);
			if (!hud.showOverlay) continue;

			ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
									 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
									 ImGuiWindowFlags_NoNav;
			ImGui::SetNextWindowPos(ImVec2(16.0f, 16.0f), ImGuiCond_Always);
			ImGui::SetNextWindowBgAlpha(0.75f);
			if (ImGui::Begin("##InGameHUDTelemetry", nullptr, flags))
			{
				ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f), "%s", hud.customBannerText.c_str());
				ImGui::Separator();
				float fps = ImGui::GetIO().Framerate;
				float ms = 1000.0f / (fps > 0.0f ? fps : 60.0f);
				auto& app = Application::get();
				ImGui::TextColored(ImVec4(0.4f, 0.9f, 0.4f, 1.0f), "GPU: %s (%u MB VRAM)",
					app.getDevice().getAdapterName().c_str(), app.getDevice().getDedicatedVramMB());
				ImGui::Text("FPS: %.1f (%.2f ms) | %s", fps, ms, app.isVSync() ? "VSync: ON" : "VSync: OFF");
				const auto& r = Application::get().getRenderer();
				ImGui::Text("Draw Calls: %u | Batches: %u | Instances: %u", r.getDrawCallCount(), r.getBatchCount(),
					r.getInstanceCount());

				ImGui::Spacing();
				ImGui::Spacing();
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.6f, 0.35f, 1.0f));
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.25f, 0.72f, 0.42f, 1.0f));
				ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.15f, 0.5f, 0.28f, 1.0f));
				if (ImGui::Button("Take Screenshot [F12]", ImVec2(-1.0f, 28.0f)))
				{
					requestRuntimeScreenshot();
				}
				ImGui::PopStyleColor(3);

				ImGui::Spacing();
				if (ImGui::Button(m_showEffectsMenu ? "Hide Effects & Shaders Menu [G / Tab]"
													: "Open Effects & Shaders Menu [G / Tab]",
						ImVec2(-1.0f, 26.0f)))
				{
					m_showEffectsMenu = !m_showEffectsMenu;
				}

				if (hud.showHotkeys)
				{
					ImGui::Spacing();
					ImGui::TextDisabled("Controls / Hotkeys:");
					ImGui::BulletText("WASD + RMB: Flycam Movement / Look");
					ImGui::BulletText("Shift: Sprint (Flycam)");
					ImGui::BulletText("[R]: Reset Camera to Screenshot Pose");
					ImGui::BulletText("[F1]: Reload Sponza Scene");
					ImGui::BulletText("[G / Tab]: Toggle Effects Menu | [F3 - F12]: Toggle Effects");
					ImGui::BulletText("[H]: Show DDGI Probe Grid | [J]: Show Baked Probe Box");
					ImGui::BulletText("[F9]: Toggle Hi-Z SSR | [C]: Toggle GPU Culling | [0 - 8]: Debug Views");
				}
			}
			ImGui::End();
			break;
		}

		if (m_showEffectsMenu)
		{
			df::PostProcessingComponent* pp = nullptr;
			auto ppView = m_scene->view<df::PostProcessingComponent>();
			if (auto it = ppView.begin(); it != ppView.end())
			{
				pp = &ppView.get<df::PostProcessingComponent>(*it);
			}

			df::EnvironmentComponent* env = nullptr;
			auto envView = m_scene->view<df::EnvironmentComponent>();
			if (auto it = envView.begin(); it != envView.end())
			{
				env = &envView.get<df::EnvironmentComponent>(*it);
			}

			if (pp || env)
			{
				const ImGuiIO& io = ImGui::GetIO();
				ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - 16.0f, 16.0f), ImGuiCond_FirstUseEver,
					ImVec2(1.0f, 0.0f));
				ImGui::SetNextWindowSize(ImVec2(410.0f, 0.0f), ImGuiCond_FirstUseEver);
				ImGui::SetNextWindowBgAlpha(0.85f);

				if (ImGui::Begin("Graphics & Lighting Options", &m_showEffectsMenu,
						ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
				{
					auto* m_renderer = &Application::get().getRenderer();
					ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f), "Draw Calls: %u | Batches: %u | Instances: %u",
						m_renderer->getDrawCallCount(), m_renderer->getBatchCount(), m_renderer->getInstanceCount());
					ImGui::Separator();

					if (ImGui::BeginTabBar("GraphicsOptionsTabBar", ImGuiTabBarFlags_None))
					{
						// =========================================================================
						// TAB 1: Simplified Game Settings (Clean, curated, non-conflicting)
						// =========================================================================
						if (ImGui::BeginTabItem("Game Settings"))
						{
							ImGui::Spacing();
							ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "Quality Presets:");
							if (ImGui::Button("Low", ImVec2(90.0f, 26.0f)))
							{
								if (pp)
								{
									pp->enableShadows = true;
									pp->enablePCSS = false;
									pp->enableContactShadows = false;
									pp->enableSSAO = false;
									pp->enableSSR = false;
									pp->enableBloom = false;
									pp->enableMotionBlur = false;
									pp->enableFXAA = true;
									pp->enableTAA = false;
									pp->enableTessellation = false;
								}
								if (env) env->enableFog = false;
								auto ddgiView = m_scene->view<df::DDGIProbeVolumeComponent>();
								for (auto de : ddgiView)
									ddgiView.get<df::DDGIProbeVolumeComponent>(de).enabled = false;
							}
							ImGui::SameLine();
							if (ImGui::Button("Medium", ImVec2(90.0f, 26.0f)))
							{
								if (pp)
								{
									pp->enableShadows = true;
									pp->enablePCSS = false;
									pp->enableContactShadows = false;
									pp->enableSSAO = true;
									pp->ssaoIntensity = 0.5f;
									pp->enableSSR = false;
									pp->enableBloom = true;
									pp->enableMotionBlur = true;
									pp->enableFXAA = false;
									pp->enableTAA = true;
									pp->enableTessellation = false;
								}
								if (env) env->enableFog = false;
								auto ddgiView = m_scene->view<df::DDGIProbeVolumeComponent>();
								for (auto de : ddgiView)
									ddgiView.get<df::DDGIProbeVolumeComponent>(de).enabled = false;
							}
							ImGui::SameLine();
							if (ImGui::Button("High", ImVec2(90.0f, 26.0f)))
							{
								if (pp)
								{
									pp->enableShadows = true;
									pp->enablePCSS = true;
									pp->enableContactShadows = false;
									pp->enableSSAO = true;
									pp->ssaoIntensity = 0.65f;
									pp->enableSSR = true;
									pp->enableBloom = true;
									pp->enableMotionBlur = true;
									pp->enableFXAA = false;
									pp->enableTAA = true;
									pp->enableTessellation = false;
								}
								if (env)
								{
									env->enableFog = true;
									env->fogDensity = 0.0015f;
								}
								auto ddgiView = m_scene->view<df::DDGIProbeVolumeComponent>();
								for (auto de : ddgiView)
								{
									auto& d = ddgiView.get<df::DDGIProbeVolumeComponent>(de);
									d.enabled = true;
									d.intensity = 1.0f;
								}
							}
							ImGui::SameLine();
							if (ImGui::Button("Ultra", ImVec2(90.0f, 26.0f)))
							{
								if (pp)
								{
									pp->enableShadows = true;
									pp->enablePCSS = true;
									pp->enableContactShadows = true;
									pp->enableSSAO = true;
									pp->ssaoIntensity = 0.85f;
									pp->enableSSR = true;
									pp->enableBloom = true;
									pp->enableMotionBlur = true;
									pp->enableFXAA = false;
									pp->enableTAA = true;
									pp->enableTessellation = false;
								}
								if (env)
								{
									env->enableFog = true;
									env->fogDensity = 0.0020f;
								}
								auto ddgiView = m_scene->view<df::DDGIProbeVolumeComponent>();
								for (auto de : ddgiView)
								{
									auto& d = ddgiView.get<df::DDGIProbeVolumeComponent>(de);
									d.enabled = true;
									d.intensity = 1.25f;
								}
							}

							ImGui::Separator();
							if (pp)
							{
								ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "Display & Pipeline:");
								int curPipeline = static_cast<int>(pp->renderPipeline);
								if (ImGui::Combo("Render Pipeline", &curPipeline,
										"Forward+ (High Framerate)\0Deferred PBR (G-Buffer Fidelity)\0\0"))
								{
									pp->renderPipeline = static_cast<uint8_t>(curPipeline);
								}
								bool vsync = Application::get().isVSync();
								if (ImGui::Checkbox("VSync (Vertical Sync)", &vsync))
								{
									Application::get().setVSync(vsync);
								}

								ImGui::Separator();
								ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "Anti-Aliasing:");
								const char* aaModes[] = {"Disabled", "FXAA (Fast)", "TAA (Filmic Temporal)"};
								int curAA = pp->enableTAA ? 2 : (pp->enableFXAA ? 1 : 0);
								if (ImGui::Combo("Anti-Aliasing Mode", &curAA, aaModes, 3))
								{
									pp->enableFXAA = (curAA == 1);
									pp->enableTAA = (curAA == 2);
								}
								if (pp->enableTAA || pp->enableFXAA)
								{
									ImGui::SliderFloat("Texture Sharpness (CAS)", &pp->casSharpening, 0.0f, 1.0f,
										"%.2f");
									ImGui::SliderFloat("Local Exposure", &pp->localExposure, 0.0f, 1.0f, "%.2f");
								}

								ImGui::Separator();
								ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "Lighting & Visuals:");
								const char* shadowModes[] = {"Disabled", "Standard (4-CSM)", "PCSS Soft Shadows",
									"Ultra (PCSS + Contact)"};
								int curShadow =
									!pp->enableShadows ? 0 : (pp->enableContactShadows ? 3 : (pp->enablePCSS ? 2 : 1));
								if (ImGui::Combo("Shadow Quality", &curShadow, shadowModes, 4))
								{
									pp->enableShadows = (curShadow > 0);
									pp->enablePCSS = (curShadow >= 2);
									pp->enableContactShadows = (curShadow == 3);
								}

								ImGui::Checkbox("Ambient Occlusion (SSAO)", &pp->enableSSAO);
								ImGui::Checkbox("Screen-Space Reflections (SSR)", &pp->enableSSR);

								renderProbeLiveEditingControls(m_scene, pp, m_showDDGIProbesGizmo,
									m_showReflectionProbeGizmo, true);

								if (env)
								{
									ImGui::Checkbox("Volumetric Atmospheric Fog", &env->enableFog);
									if (env->enableFog)
									{
										ImGui::Indent();
										ImGui::SliderFloat("Fog Density", &env->fogDensity, 0.0f, 0.01f, "%.4f");
										ImGui::Unindent();
									}
								}

								ImGui::Checkbox("Motion Blur", &pp->enableMotionBlur);
								ImGui::Checkbox("HDR Bloom", &pp->enableBloom);

								ImGui::Separator();
								ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "Camera Exposure & Tonemapping:");
								ImGui::Checkbox("Auto-Exposure (Eye Adaptation)", &pp->enableAutoExposure);
								if (!pp->enableAutoExposure)
								{
									ImGui::SliderFloat("Manual Exposure", &pp->exposure, 0.1f, 3.0f, "%.2f");
								}
								const char* tonemappers[] = {"ACES Filmic (Vibrant)", "Reinhard", "Linear", "AgX",
									"Khronos Neutral", "Reinhard-Jodie"};
								int curTm = static_cast<int>(pp->tonemapper);
								if (ImGui::Combo("Tonemapper Mode", &curTm, tonemappers, 6))
								{
									pp->tonemapper = static_cast<df::TonemapperType>(curTm);
								}
							}

							ImGui::EndTabItem();
						}

						// =========================================================================
						// TAB 2: Advanced Developer Tools (Full engine knobs, debug views)
						// =========================================================================
						if (ImGui::BeginTabItem("Advanced"))
						{
							renderAdvancedDeveloperToolsTab(m_scene, pp, env, m_showDDGIProbesGizmo,
								m_showReflectionProbeGizmo);
							ImGui::EndTabItem();
						}

						ImGui::EndTabBar();
					}
				}
				ImGui::End();
			}
		}

		{
			auto ppView = m_scene->view<df::PostProcessingComponent>();
			if (auto it = ppView.begin(); it != ppView.end())
			{
				auto& activePP = ppView.get<df::PostProcessingComponent>(*it);
				m_validationDebugView = activePP.debugView;
			}
		}

		if (m_activeValidationTestId >= 1 && m_activeValidationTestId <= 6)
		{
			ImGui::SetNextWindowPos(ImVec2(16.0f, 320.0f), ImGuiCond_FirstUseEver);
			ImGui::SetNextWindowBgAlpha(0.85f);
			if (ImGui::Begin("Graphics Validation HUD [F1-F6]", nullptr,
					ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
			{
				ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.55f, 1.0f), "%s",
					df::renderer::validation::GraphicsValidationSuite::getTestDisplayName(
						static_cast<uint32_t>(m_activeValidationTestId))
						.c_str());
				ImGui::Text("Debug View: %s",
					df::renderer::validation::GraphicsValidationSuite::getDebugViewDisplayName(m_validationDebugView)
						.c_str());
				int dv = static_cast<int>(m_validationDebugView);
				const char* valViews[] = {"0: Final Lit + Tonemapped", "1: Albedo Clay Override (0.8)",
					"2: Raw SSAO Buffer", "3: Raw DDGI Irradiance", "4: DDGI Probe Debug Spheres",
					"5: White Furnace Heatmap"};
				if (ImGui::Combo("Validation Debug View", &dv, valViews, 6))
				{
					m_validationDebugView = static_cast<uint32_t>(dv);
					auto ppView = m_scene->view<df::PostProcessingComponent>();
					for (auto e : ppView)
					{
						ppView.get<df::PostProcessingComponent>(e).debugView = m_validationDebugView;
					}
				}
				if (ImGui::Button("Restore World Scene"))
				{
					m_activeValidationTestId = 0;
				}
			}
			ImGui::End();
		}

		if (s_screenshotToastTimer > 0.0f)
		{
			s_screenshotToastTimer -= ImGui::GetIO().DeltaTime;
			ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x * 0.5f, 24.0f), ImGuiCond_Always,
				ImVec2(0.5f, 0.0f));
			ImGui::SetNextWindowBgAlpha(0.9f);
			if (ImGui::Begin("##ScreenshotToast", nullptr,
					ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
						ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
						ImGuiWindowFlags_NoNav))
			{
				ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.5f, 1.0f), " %s ", s_screenshotToastText.c_str());
			}
			ImGui::End();
		}
	}
}