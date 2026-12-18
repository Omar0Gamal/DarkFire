#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/VFS/VirtualFileSystem.h"
#include "Engine/Core/Jobs/ThreadPool.h"
#include "Engine/Core/Random.h"
#include "Engine/Core/Memory/FrameArena.h"
#include "Engine/Core/Memory/DoubleBufferedArena.h"
#include "Engine/Core/Memory/MemorySystem.h"

struct ImGuiContext;

namespace df
{
	struct DF_API EngineContext
	{
		Log& log;
		VirtualFileSystem& vfs;
		ThreadPool& threadPool;
		Random& random;
		FrameArena& frameArena;
		DoubleBufferedArena& doubleBufferedArena;
		MemorySystem& memorySystem;

		static EngineContext& get();
	};

	// ImGui state handed to game modules (DF_RegisterEditorTools) so their tools draw into the host's context.
	struct DF_API EditorContext
	{
		// Same signatures as ImGuiMemAllocFunc / ImGuiMemFreeFunc; ImGui passes allocatorUserData back unchanged.
		using AllocFunc = void* (*)(size_t size, void* userData);
		using FreeFunc = void (*)(void* ptr, void* userData);

		ImGuiContext* imGuiContext = nullptr;
		AllocFunc allocFunc = nullptr;
		FreeFunc freeFunc = nullptr;
		void* allocatorUserData = nullptr;

		static EditorContext& get();
	};
}
