#include "Engine/Renderer/Animation/Skeleton.h"

namespace Core::Renderer
{
	uint32_t Skeleton::addBone(std::string_view name, int32_t parentIndex, const Matrix4x4& localBind)
	{
		BoneInfo bone{};
		bone.name = std::string(name);
		bone.parentIndex = parentIndex;
		bone.localBindPose = localBind;
		bone.globalBindPose = localBind;
		bone.inverseBindPose = Matrix4x4::Identity;

		m_bones.push_back(std::move(bone));
		const uint32_t index = static_cast<uint32_t>(m_bones.size() - 1);
		computeGlobalBindPoses();
		return index;
	}

	int32_t Skeleton::findBoneIndex(std::string_view name) const noexcept
	{
		for (size_t i = 0; i < m_bones.size(); ++i)
		{
			if (m_bones[i].name == name)
			{
				return static_cast<int32_t>(i);
			}
		}
		return -1;
	}

	const BoneInfo* Skeleton::getBone(size_t index) const noexcept
	{
		if (index < m_bones.size())
		{
			return &m_bones[index];
		}
		return nullptr;
	}

	void Skeleton::computeGlobalBindPoses()
	{
		for (size_t i = 0; i < m_bones.size(); ++i)
		{
			auto& bone = m_bones[i];
			if (bone.parentIndex >= 0 && static_cast<size_t>(bone.parentIndex) < i)
			{
				// DirectX SimpleMath row-vector convention: local * parentGlobal
				bone.globalBindPose = bone.localBindPose * m_bones[bone.parentIndex].globalBindPose;
			}
			else
			{
				bone.globalBindPose = bone.localBindPose;
			}

			// Invert to get inverse bind pose
			bone.inverseBindPose = bone.globalBindPose.Invert();
		}
	}
}
