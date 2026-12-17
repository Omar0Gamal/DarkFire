#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/RHI/IRHI.h"
#include <vector>
#include <string_view>
#include <cstring>
#include <algorithm>
#include <cmath>

namespace Core::Renderer
{
	struct DF_API MipStreamRequest
	{
		static constexpr size_t MAX_PATH_LENGTH = 128;
		char texturePath[MAX_PATH_LENGTH]{};
		uint32_t desiredMipLevel = 0;
		uint32_t currentMipLevel = 0;
		float priority = 0.0f;
		Vector3 worldPosition = Vector3::Zero;
		size_t estimatedBytes = 0;
		bool isCompleted = false;
		bool isCancelled = false;

		MipStreamRequest() = default;
		MipStreamRequest(std::string_view path, uint32_t desiredMip, float prio,
			const Vector3& worldPos = Vector3::Zero, size_t bytes = 0)
			: desiredMipLevel(desiredMip)
			, priority(prio)
			, worldPosition(worldPos)
			, estimatedBytes(bytes)
		{
			setPath(path);
		}

		void setPath(std::string_view path) noexcept
		{
			const size_t copyLen = (std::min)(path.size(), MAX_PATH_LENGTH - 1);
			std::memcpy(texturePath, path.data(), copyLen);
			texturePath[copyLen] = '\0';
		}

		[[nodiscard]] std::string_view getPath() const noexcept { return std::string_view(texturePath); }
	};

	class DF_API TextureStreamer
	{
	public:
		static constexpr uint32_t FALLBACK_RESIDENT_MIPS = 3;
		static constexpr size_t DEFAULT_MAX_UPLOAD_BYTES_PER_FRAME = 8 * 1024 * 1024; // 8 MB

		explicit TextureStreamer(RHI::IRHIDevice& device,
			size_t maxUploadBytesPerFrame = DEFAULT_MAX_UPLOAD_BYTES_PER_FRAME);
		~TextureStreamer();

		static uint32_t calculateDesiredMipLevel(float distance, float thresholdDistance = 10.0f,
			uint32_t maxMipLevels = 10) noexcept;

		void requestMipResidency(std::string_view texturePath, uint32_t desiredMipLevel, float priority,
			const Vector3& worldPos = Vector3::Zero, size_t estimatedBytes = 0);

		void update(const Vector3& cameraPosition, float dt);

		void cancelPendingRequests() noexcept;

		void cancelOutOfViewRequests(const Vector3& cameraPos, const Vector3& cameraForward,
			float maxDistance) noexcept;

		[[nodiscard]] size_t getActiveTransferBytes() const noexcept { return m_activeTransferBytes; }
		[[nodiscard]] uint32_t getPendingRequestCount() const noexcept;
		[[nodiscard]] size_t getMaxUploadBytesPerFrame() const noexcept { return m_maxUploadBytesPerFrame; }
		void setMaxUploadBytesPerFrame(size_t bytes) noexcept { m_maxUploadBytesPerFrame = bytes; }

		[[nodiscard]] static bool isFallbackMip(uint32_t mipLevel, uint32_t totalMipLevels) noexcept
		{
			if (totalMipLevels <= FALLBACK_RESIDENT_MIPS) return true;
			return mipLevel >= (totalMipLevels - FALLBACK_RESIDENT_MIPS);
		}

	private:
		RHI::IRHIDevice& m_device;
		size_t m_maxUploadBytesPerFrame;
		size_t m_activeTransferBytes = 0;
		std::vector<MipStreamRequest> m_requestQueue;
	};
}
