project "zstd"
	kind "StaticLib"
	language "C"
	warnings "Off"

	targetdir ("../../bin/" .. OutputDir .. "/%{prj.name}")
	objdir ("../../bin-int/" .. OutputDir .. "/%{prj.name}")

	files
	{
		"../zstd/lib/zstd.h",
		"../zstd/lib/zstd_errors.h",
		"../zstd/lib/common/*.h",
		"../zstd/lib/common/*.c",
		"../zstd/lib/compress/*.h",
		"../zstd/lib/compress/*.c",
		"../zstd/lib/decompress/*.h",
		"../zstd/lib/decompress/*.c"
	}

	includedirs
	{
		"../zstd/lib",
		"../zstd/lib/common"
	}

	-- MSVC cannot assemble huf_decompress_amd64.S; single-threaded compression is all dfcook needs.
	defines
	{
		"ZSTD_DISABLE_ASM",
		"XXH_NAMESPACE=ZSTD_"
	}

	filter "system:windows"
		systemversion "latest"

	filter "configurations:Debug"
		defines { "DEBUG", "_DEBUG" }
		runtime "Debug"
		staticruntime "Off"
		symbols "On"
		editandcontinue "Off"

	filter "configurations:Debug-ASan"
		defines { "DEBUG", "_DEBUG", "DF_ASAN" }
		runtime "Debug"
		staticruntime "Off"
		symbols "On"
		editandcontinue "Off"
		buildoptions { "/fsanitize=address" }

	filter "configurations:Release"
		defines { "NDEBUG", "RELEASE" }
		runtime "Release"
		staticruntime "Off"
		optimize "On"
		symbols "On"

	filter "configurations:Dist"
		defines { "NDEBUG", "DIST" }
		runtime "Release"
		staticruntime "On"
		optimize "On"
		symbols "Off"
