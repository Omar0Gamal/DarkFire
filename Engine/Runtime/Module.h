#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Runtime/EngineContext.h"
#include <cstdint>

namespace df
{
	struct ModuleInfo
	{
		const char* name;
		const char* version;
		uint32_t apiVersion;
	};

	inline constexpr uint32_t DARKFIRE_API_VERSION = 200; // v2.0
}

// Module boundary function pointer types
using PFN_DF_GetModuleInfo = df::ModuleInfo (*)();
using PFN_DF_RegisterTypes = void (*)(df::EngineContext&);
using PFN_DF_OnLoad = void (*)(df::EngineContext&);
using PFN_DF_OnUnload = void (*)();
using PFN_DF_RegisterEditorTools = void (*)(df::EditorContext&);
