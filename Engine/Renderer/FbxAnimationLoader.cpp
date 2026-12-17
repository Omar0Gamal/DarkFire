#include "FbxAnimationLoader.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/VFS/AssetPathResolver.h"

#pragma warning(push)
#pragma warning(disable : 4244 4267 4456 4457 4701 4702)
#include <ufbx.h>
#pragma warning(pop)

#include <cmath>
#include <filesystem>
#include <vector>

namespace Core::Renderer
{
	static ufbx_scene* LoadUfbxScene(const std::string& filePath, std::vector<uint8_t>& outFbxBytes)
	{
		std::string resolvedPath = filePath;
		auto resolved = Core::AssetPathResolver::resolve(filePath);

		ufbx_load_opts opts{};
		opts.target_axes = ufbx_axes_left_handed_y_up;
		opts.target_unit_meters = 1.0f;
		ufbx_error error{};
		ufbx_scene* scene = nullptr;

		if (resolved.has_value() && resolved->isVFS)
		{
			auto binRes = Core::AssetPathResolver::readBinary(filePath);
			if (binRes.isOk())
			{
				outFbxBytes = std::move(binRes.value());
				scene = ufbx_load_memory(outFbxBytes.data(), outFbxBytes.size(), &opts, &error);
			}
		}
		else
		{
			if (resolved.has_value() && !resolved->isVFS)
			{
				resolvedPath = resolved->physicalPath.string();
			}
			else if (!std::filesystem::exists(resolvedPath))
			{
				if (std::filesystem::exists("Assets/" + filePath))
				{
					resolvedPath = "Assets/" + filePath;
				}
			}
			scene = ufbx_load_file(resolvedPath.c_str(), &opts, &error);
		}
		return scene;
	}

	static Matrix4x4 ConvertMatrix(const ufbx_matrix& m)
	{
		Matrix4x4 mat;
		mat._11 = static_cast<float>(m.m00);
		mat._12 = static_cast<float>(m.m01);
		mat._13 = static_cast<float>(m.m02);
		mat._14 = 0.0f;
		mat._21 = static_cast<float>(m.m10);
		mat._22 = static_cast<float>(m.m11);
		mat._23 = static_cast<float>(m.m12);
		mat._24 = 0.0f;
		mat._31 = static_cast<float>(m.m20);
		mat._32 = static_cast<float>(m.m21);
		mat._33 = static_cast<float>(m.m22);
		mat._34 = 0.0f;
		mat._41 = static_cast<float>(m.m03);
		mat._42 = static_cast<float>(m.m13);
		mat._43 = static_cast<float>(m.m23);
		mat._44 = 1.0f;
		return mat;
	}

	bool LoadFbxSkeleton(const std::string& filePath, Skeleton& outSkeleton)
	{
		std::vector<uint8_t> fbxBytes;
		ufbx_scene* scene = LoadUfbxScene(filePath, fbxBytes);
		if (!scene)
		{
			return false;
		}

		for (size_t i = 0; i < scene->nodes.count; ++i)
		{
			const ufbx_node* node = scene->nodes.data[i];
			if (node && (node->bone != nullptr))
			{
				std::string name(node->name.data, node->name.length);
				int32_t parentIdx = -1;
				if (node->parent && (node->parent->bone != nullptr))
				{
					std::string parentName(node->parent->name.data, node->parent->name.length);
					parentIdx = outSkeleton.findBoneIndex(parentName);
				}
				Matrix4x4 localBind = ConvertMatrix(node->node_to_parent);
				outSkeleton.addBone(name, parentIdx, localBind);
			}
		}

		outSkeleton.computeGlobalBindPoses();
		ufbx_free_scene(scene);
		return outSkeleton.getBoneCount() > 0;
	}

	bool LoadFbxAnimationClips(const std::string& filePath, const Skeleton& skeleton,
		std::vector<AnimationClip>& outClips)
	{
		std::vector<uint8_t> fbxBytes;
		ufbx_scene* scene = LoadUfbxScene(filePath, fbxBytes);
		if (!scene)
		{
			return false;
		}

		for (size_t s = 0; s < scene->anim_stacks.count; ++s)
		{
			const ufbx_anim_stack* stack = scene->anim_stacks.data[s];
			if (!stack) continue;

			std::string clipName(stack->name.data, stack->name.length);
			float duration = static_cast<float>(stack->time_end - stack->time_begin);
			if (duration <= 0.0f) duration = 1.0f;

			AnimationClip clip(clipName, duration, 30.0f);
			const float sampleRate = 30.0f;
			uint32_t numSamples = static_cast<uint32_t>(std::ceil(duration * sampleRate)) + 1;

			for (size_t b = 0; b < skeleton.getBoneCount(); ++b)
			{
				const BoneInfo* bone = skeleton.getBone(b);
				if (!bone) continue;

				ufbx_node* fbxNode = ufbx_find_node(scene, bone->name.c_str());
				if (!fbxNode) continue;

				for (uint32_t i = 0; i < numSamples; ++i)
				{
					float t = static_cast<float>(stack->time_begin + (static_cast<double>(i) / sampleRate));
					if (t > stack->time_end) t = static_cast<float>(stack->time_end);

					ufbx_transform xform = ufbx_evaluate_transform(stack->anim, fbxNode, t);
					Vector3 pos(static_cast<float>(xform.translation.x), static_cast<float>(xform.translation.y),
						static_cast<float>(xform.translation.z));
					Quaternion rot(static_cast<float>(xform.rotation.x), static_cast<float>(xform.rotation.y),
						static_cast<float>(xform.rotation.z), static_cast<float>(xform.rotation.w));
					Vector3 scale(static_cast<float>(xform.scale.x), static_cast<float>(xform.scale.y),
						static_cast<float>(xform.scale.z));

					float clipTime = static_cast<float>(i) / sampleRate;
					clip.addPositionKey(static_cast<int32_t>(b), clipTime, pos);
					clip.addRotationKey(static_cast<int32_t>(b), clipTime, rot);
					clip.addScaleKey(static_cast<int32_t>(b), clipTime, scale);
				}
			}

			outClips.push_back(std::move(clip));
		}

		ufbx_free_scene(scene);
		return !outClips.empty();
	}
}
