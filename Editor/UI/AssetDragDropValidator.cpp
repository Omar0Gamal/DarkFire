#include "Editor/UI/AssetDragDropValidator.h"
#include <imgui.h>
#include <cstring>

namespace Editor
{
	bool AssetDragDropValidator::s_isSimulating = false;
	AssetDragDropPayload AssetDragDropValidator::s_simulatedPayload{};

	bool AssetDragDropValidator::canAcceptPayload(Core::AssetType sourceType, Core::AssetType targetType)
	{
		if (targetType == Core::AssetType::Unknown)
		{
			return true;
		}
		return sourceType == targetType;
	}

	void AssetDragDropValidator::simulateBeginDrag(Core::AssetType type, Core::AssetGuid guid, std::string_view path)
	{
		s_isSimulating = true;
		s_simulatedPayload.type = type;
		s_simulatedPayload.guid = guid;
		std::memset(s_simulatedPayload.path, 0, sizeof(s_simulatedPayload.path));
		size_t len = std::min(path.size(), sizeof(s_simulatedPayload.path) - 1);
		if (len > 0)
		{
			std::memcpy(s_simulatedPayload.path, path.data(), len);
		}
	}

	void AssetDragDropValidator::simulateEndDrag()
	{
		s_isSimulating = false;
		s_simulatedPayload = {};
	}

	bool AssetDragDropValidator::getSimulatedPayload(Core::AssetType& outType, Core::AssetGuid& outGuid,
		std::string& outPath)
	{
		if (!s_isSimulating) return false;
		outType = s_simulatedPayload.type;
		outGuid = s_simulatedPayload.guid;
		outPath = s_simulatedPayload.path;
		return true;
	}

	bool AssetDragDropValidator::acceptDrop(Core::AssetType expectedType, Core::AssetGuid& outGuid,
		std::string& outPath)
	{
		if (s_isSimulating)
		{
			if (canAcceptPayload(s_simulatedPayload.type, expectedType))
			{
				outGuid = s_simulatedPayload.guid;
				outPath = s_simulatedPayload.path;
				return true;
			}
			return false;
		}

		if (ImGui::GetCurrentContext() && ImGui::BeginDragDropTarget())
		{
			if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kAssetDragDropPayloadKey))
			{
				if (payload->DataSize == sizeof(AssetDragDropPayload))
				{
					const auto* data = static_cast<const AssetDragDropPayload*>(payload->Data);
					if (canAcceptPayload(data->type, expectedType))
					{
						outGuid = data->guid;
						outPath = data->path;
						ImGui::EndDragDropTarget();
						return true;
					}
				}
			}
			ImGui::EndDragDropTarget();
		}

		return false;
	}

	void AssetDragDropValidator::beginSource(Core::AssetType type, Core::AssetGuid guid, std::string_view path)
	{
		if (!ImGui::GetCurrentContext()) return;

		if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID))
		{
			AssetDragDropPayload payload{};
			payload.type = type;
			payload.guid = guid;
			size_t len = std::min(path.size(), sizeof(payload.path) - 1);
			if (len > 0)
			{
				std::memcpy(payload.path, path.data(), len);
			}

			ImGui::SetDragDropPayload(kAssetDragDropPayloadKey, &payload, sizeof(payload));
			ImGui::Text("Asset: %s", payload.path);
			ImGui::EndDragDropSource();
		}
	}

	bool AssetDragDropValidator::isValidTarget(Core::AssetType expectedType)
	{
		if (s_isSimulating)
		{
			return canAcceptPayload(s_simulatedPayload.type, expectedType);
		}

		if (ImGui::GetCurrentContext())
		{
			const ImGuiPayload* payload = ImGui::GetDragDropPayload();
			if (payload && payload->IsDataType(kAssetDragDropPayloadKey) &&
				payload->DataSize == sizeof(AssetDragDropPayload))
			{
				const auto* data = static_cast<const AssetDragDropPayload*>(payload->Data);
				return canAcceptPayload(data->type, expectedType);
			}
		}

		return false;
	}
}
