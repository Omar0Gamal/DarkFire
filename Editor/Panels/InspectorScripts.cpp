#include "Editor/Panels/InspectorPanel.h"
#include "Editor/Commands/EntityCommands.h"
#include "Editor/UI/DockLayout.h"
#include "Editor/FileDialogs.h"
#include "Editor/Inspector/FieldDrawers.h"
#include "Editor/UI/AssetDragDropValidator.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Scene/NestedPrefabSystem.h"
#include "Engine/Core/Reflection/Reflection.h"
#include "Engine/Scripting/ScriptRegistry.h"
#include "Engine/Scripting/ScriptableEntity.h"
#include "Engine/Renderer/Material.h"
#include "Engine/Renderer/PBRTextureImporter.h"
#include <imgui.h>
#include <string>
#include <vector>

namespace df::editor
{

	void InspectorPanel::drawScriptsComponent(df::Entity entity)
	{
		auto& sc = entity.getComponent<df::ScriptsComponent>();
		if (!sc.missingScripts.empty())
		{
			ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{1.0f, 0.8f, 0.2f, 1.0f});
			for (const auto& ms : sc.missingScripts) ImGui::Text("! Missing Script: %s", ms.scriptName.c_str());
			ImGui::PopStyleColor();
			ImGui::Separator();
		}

		int scriptToDelete = -1;
		for (size_t i = 0; i < sc.scripts.size(); ++i)
		{
			drawScriptEntry(entity, sc, i, scriptToDelete);
		}

		if (scriptToDelete >= 0) sc.scripts.erase(sc.scripts.begin() + scriptToDelete);

		if (ImGui::Button("+ Add Script...")) ImGui::OpenPopup("AddScriptPopup");

		// Typed asset drag & drop target for Script files
		df::AssetGuid scriptDropGuid;
		std::string scriptDropPath;
		if (AssetDragDropValidator::acceptDrop(df::AssetType::Script, scriptDropGuid, scriptDropPath))
			sc.addScript(scriptDropPath);

		if (ImGui::BeginPopup("AddScriptPopup"))
		{
			const auto& registeredNames = df::ScriptRegistry::get().getRegisteredNames();
			if (registeredNames.empty()) ImGui::TextDisabled("No scripts registered.");
			else
			{
				for (const auto& name : registeredNames)
				{
					if (ImGui::MenuItem(name.c_str())) sc.addScript(name);
				}
			}
			ImGui::EndPopup();
		}
	}

	void InspectorPanel::drawScriptEntry(df::Entity entity, df::ScriptsComponent& sc, size_t i, int& scriptToDelete)
	{
		ImGui::PushID(static_cast<int>(i));
		auto& scr = sc.scripts[i];
		ImGui::Checkbox("##Enabled", &scr.isEnabled);
		ImGui::SameLine();
		ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), "%s", scr.scriptName.c_str());
		ImGui::SameLine();
		if (ImGui::SmallButton("X")) scriptToDelete = static_cast<int>(i);

		if (!scr.instance && !scr.scriptName.empty())
		{
			scr.instance = df::ScriptRegistry::get().instantiate(scr.scriptName);
			if (scr.instance)
			{
				scr.instance->bind(entity, entity.getScene());
				scr.instance->onCreate();
				if (!scr.serializedFieldsJson.empty()) scr.instance->deserializeExposedFields(scr.serializedFieldsJson);
			}
		}

		if (scr.instance)
		{
			ImGui::Indent(16.0f);
			bool changed = false;
			for (auto& prop : scr.instance->getExposedProperties())
			{
				if (!prop.dataPtr) continue;
				ImGui::PushID(prop.name.c_str());
				switch (prop.type)
				{
					case df::ScriptPropertyType::Float:
						if (ImGui::DragFloat(prop.name.c_str(), reinterpret_cast<float*>(prop.dataPtr), prop.speed,
								prop.minVal, prop.maxVal))
							changed = true;
						break;
					case df::ScriptPropertyType::Int:
						if (ImGui::DragInt(prop.name.c_str(), reinterpret_cast<int*>(prop.dataPtr), prop.speed,
								static_cast<int>(prop.minVal), static_cast<int>(prop.maxVal)))
							changed = true;
						break;
					case df::ScriptPropertyType::Bool:
						if (ImGui::Checkbox(prop.name.c_str(), reinterpret_cast<bool*>(prop.dataPtr))) changed = true;
						break;
					case df::ScriptPropertyType::Vec2:
					{
						auto* v = reinterpret_cast<df::Vector2*>(prop.dataPtr);
						float a[2] = {v->x, v->y};
						if (ImGui::DragFloat2(prop.name.c_str(), a, prop.speed))
						{
							v->x = a[0];
							v->y = a[1];
							changed = true;
						}
						break;
					}
					case df::ScriptPropertyType::Vec3:
					{
						auto* v = reinterpret_cast<df::Vector3*>(prop.dataPtr);
						float a[3] = {v->x, v->y, v->z};
						if (ImGui::DragFloat3(prop.name.c_str(), a, prop.speed))
						{
							v->x = a[0];
							v->y = a[1];
							v->z = a[2];
							changed = true;
						}
						break;
					}
					case df::ScriptPropertyType::Color:
					{
						auto* c = reinterpret_cast<df::Color*>(prop.dataPtr);
						float col[4] = {c->R(), c->G(), c->B(), c->A()};
						if (ImGui::ColorEdit4(prop.name.c_str(), col))
						{
							*c = df::Color(col[0], col[1], col[2], col[3]);
							changed = true;
						}
						break;
					}
					case df::ScriptPropertyType::String:
					{
						auto* s = reinterpret_cast<std::string*>(prop.dataPtr);
						char b[256]{};
						strncpy_s(b, s->c_str(), sizeof(b) - 1);
						if (ImGui::InputText(prop.name.c_str(), b, sizeof(b)))
						{
							*s = b;
							changed = true;
						}
						break;
					}
					default:
						break;
				}
				ImGui::PopID();
			}
			if (changed)
			{
				scr.serializedFieldsJson = scr.instance->serializeExposedFields();
				scr.instance->onValidate();
			}
			ImGui::Unindent(16.0f);
		}
		ImGui::PopID();
	}
}
