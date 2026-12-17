#pragma once

#include "Engine/Core/Defines.h"
#include <windows.h>

namespace df::platform
{
	class DF_API CrashHandler
	{
	public:
		static void install();

	private:
		static LONG WINAPI exceptionFilter(EXCEPTION_POINTERS* pExceptionPointers);
	};
}
