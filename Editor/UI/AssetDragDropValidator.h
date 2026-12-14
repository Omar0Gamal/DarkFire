#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Assets/AssetTypes.h"
#include "Engine/Core/Assets/AssetGuid.h"
#include <string>
#include <string_view>

namespace Editor
{
	constexpr const char* kAssetDragDropPayloadKey = "DF_ASSET_PAYLOAD";

	struct AssetDragDropPayload
	{
		Core::AssetType type = Core::AssetType::Unknown;
		Core::AssetGuid guid = Core::AssetGuid::Empty;
		char path[260]{};
	};

	class AssetDragDropValidator
	{
	public:
		// ImGui-integrated drag-and-drop
		static bool acceptDrop(Core::AssetType expectedType, Core::AssetGuid& outGuid, std::string& outPath);
		static void beginSource(Core::AssetType type, Core::AssetGuid guid, std::string_view path);
		static bool isValidTarget(Core::AssetType expectedType);

		// Programmatic simulation helpers for headless & unit tests
		static void simulateBeginDrag(Core::AssetType type, Core::AssetGuid guid, std::string_view path);
		static void simulateEndDrag();
		static bool canAcceptPayload(Core::AssetType sourceType, Core::AssetType targetType);
		static bool getSimulatedPayload(Core::AssetType& outType, Core::AssetGuid& outGuid, std::string& outPath);
		static bool isSimulatingDrag() noexcept { return s_isSimulating; }

	private:
		static bool s_isSimulating;
		static AssetDragDropPayload s_simulatedPayload;
	};
}
