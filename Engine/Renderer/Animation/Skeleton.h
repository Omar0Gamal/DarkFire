#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include <string>
#include <string_view>
#include <vector>
#include <cstdint>

namespace Core::Renderer
{
	struct DF_API BoneInfo
	{
		std::string name;
		int32_t parentIndex = -1;
		Matrix4x4 localBindPose = Matrix4x4::Identity;
		Matrix4x4 inverseBindPose = Matrix4x4::Identity;
		Matrix4x4 globalBindPose = Matrix4x4::Identity;
	};

	class DF_API Skeleton
	{
	public:
		Skeleton() = default;
		~Skeleton() = default;

		uint32_t addBone(std::string_view name, int32_t parentIndex, const Matrix4x4& localBind);

		[[nodiscard]] int32_t findBoneIndex(std::string_view name) const noexcept;
		[[nodiscard]] size_t getBoneCount() const noexcept { return m_bones.size(); }
		[[nodiscard]] const std::vector<BoneInfo>& getBones() const noexcept { return m_bones; }
		[[nodiscard]] const BoneInfo* getBone(size_t index) const noexcept;

		void computeGlobalBindPoses();

	private:
		std::vector<BoneInfo> m_bones;
	};
}
