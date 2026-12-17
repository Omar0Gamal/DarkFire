#include "Engine/Runtime/EngineContext.h"
#include "Engine/Core/Memory/DoubleBufferedArena.h"
#include "Engine/Core/Memory/MemorySystem.h"

namespace Core
{
	EngineContext& EngineContext::get()
	{
		static VirtualFileSystem s_vfs;
		static ThreadPool s_threadPool;
		static Random s_random;
		static FrameArena s_frameArena;
		static DoubleBufferedArena s_doubleBufferedArena;

		static EngineContext s_context{Log::get(), s_vfs, s_threadPool, s_random, s_frameArena, s_doubleBufferedArena,
			MemorySystem::get()};
		return s_context;
	}

	EditorContext& EditorContext::get()
	{
		static EditorContext s_editorContext;
		return s_editorContext;
	}
}
