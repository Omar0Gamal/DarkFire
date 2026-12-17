#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Assets/AssetTypes.h"
#include "Engine/Core/Assets/AssetGuid.h"
#include <string>
#include <string_view>

namespace df::editor
{
	constexpr const char* kAssetDragDropPayloadKey = "DF_ASSET_PAYLOAD";

	struct AssetDragDropPayload
	{
		df::AssetType type = df::AssetType::Unknown;
		df::AssetGuid guid = df::AssetGuid::Empty;
		char path[260]{};
	};

	class AssetDragDropValidator
	{
	public:
		// ImGui-integrated drag-and-drop
		static bool acceptDrop(df::AssetType expectedType, df::AssetGuid& outGuid, std::string& outPath);
		static void beginSource(df::AssetType type, df::AssetGuid guid, std::string_view path);
		static bool isValidTarget(df::AssetType expectedType);

		// Programmatic simulation helpers for headless & unit tests
		static void simulateBeginDrag(df::AssetType type, df::AssetGuid guid, std::string_view path);
		static void simulateEndDrag();
		static bool canAcceptPayload(df::AssetType sourceType, df::AssetType targetType);
		static bool getSimulatedPayload(df::AssetType& outType, df::AssetGuid& outGuid, std::string& outPath);
		static bool isSimulatingDrag() noexcept { return s_isSimulating; }

	private:
		static bool s_isSimulating;
		static AssetDragDropPayload s_simulatedPayload;
	};
}
