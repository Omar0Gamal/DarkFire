#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Renderer/Animation/Skeleton.h"
#include "Engine/Renderer/Animation/AnimationClip.h"
#include <string>
#include <vector>

namespace Core::Renderer
{
	DF_API bool LoadFbxSkeleton(const std::string& filePath, Skeleton& outSkeleton);
	DF_API bool LoadFbxAnimationClips(const std::string& filePath, const Skeleton& skeleton,
		std::vector<AnimationClip>& outClips);
}
