#include "Engine/Renderer/TextureStreamer.h"
#include "Engine/Core/Profiling/Profiler.h"

namespace Core::Renderer
{
	TextureStreamer::TextureStreamer(RHI::IRHIDevice& device, size_t maxUploadBytesPerFrame)
		: m_device(device)
		, m_maxUploadBytesPerFrame(maxUploadBytesPerFrame)
		, m_activeTransferBytes(0)
	{
		m_requestQueue.reserve(256);
	}

	TextureStreamer::~TextureStreamer()
	{
		cancelPendingRequests();
	}

	uint32_t TextureStreamer::calculateDesiredMipLevel(float distance, float thresholdDistance,
		uint32_t maxMipLevels) noexcept
	{
		const float safeThreshold = (thresholdDistance > 1e-4f) ? thresholdDistance : 1.0f;
		const float safeDistance = (distance >= 0.0f) ? distance : 0.0f;

		if (safeDistance <= safeThreshold)
		{
			return 0;
		}

		const float ratio = safeDistance / safeThreshold;
		const float logVal = std::log2(ratio);
		int mip = static_cast<int>(std::floor(logVal));
		if (mip < 0)
		{
			mip = 0;
		}

		if (maxMipLevels > 0)
		{
			const int maxValid = static_cast<int>(maxMipLevels - 1);
			if (mip > maxValid)
			{
				mip = maxValid;
			}
		}

		return static_cast<uint32_t>(mip);
	}

	void TextureStreamer::requestMipResidency(std::string_view texturePath, uint32_t desiredMipLevel, float priority,
		const Vector3& worldPos, size_t estimatedBytes)
	{
		// Check for existing request to update in place
		for (auto& req : m_requestQueue)
		{
			if (!req.isCompleted && !req.isCancelled && req.getPath() == texturePath)
			{
				if (desiredMipLevel < req.desiredMipLevel)
				{
					req.desiredMipLevel = desiredMipLevel;
				}
				if (priority > req.priority)
				{
					req.priority = priority;
				}
				req.worldPosition = worldPos;
				if (estimatedBytes > 0)
				{
					req.estimatedBytes = estimatedBytes;
				}
				return;
			}
		}

		if (m_requestQueue.size() < m_requestQueue.capacity())
		{
			m_requestQueue.emplace_back(texturePath, desiredMipLevel, priority, worldPos, estimatedBytes);
		}
	}

	void TextureStreamer::update(const Vector3& cameraPosition, float dt)
	{
		DF_PROFILE_SCOPE("TextureStreamer::update");
		(void)dt;
		m_activeTransferBytes = 0;

		if (m_requestQueue.empty())
		{
			return;
		}

		// Re-evaluate priorities based on distance to camera
		for (auto& req : m_requestQueue)
		{
			if (req.isCompleted || req.isCancelled)
			{
				continue;
			}
			const float dist = Vector3::Distance(cameraPosition, req.worldPosition);
			// Higher priority for closer textures
			req.priority += 1.0f / (1.0f + dist);
		}

		// Sort in-place by priority descending
		std::sort(m_requestQueue.begin(), m_requestQueue.end(),
			[](const MipStreamRequest& a, const MipStreamRequest& b) noexcept { return a.priority > b.priority; });

		size_t budgetRemaining = m_maxUploadBytesPerFrame;

		for (auto& req : m_requestQueue)
		{
			if (req.isCompleted || req.isCancelled)
			{
				continue;
			}

			const size_t bytes = (req.estimatedBytes > 0) ? req.estimatedBytes : 64 * 1024;
			if (bytes <= budgetRemaining)
			{
				budgetRemaining -= bytes;
				m_activeTransferBytes += bytes;
				req.currentMipLevel = req.desiredMipLevel;
				req.isCompleted = true;
			}
			else
			{
				// Frame budget exhausted
				break;
			}
		}

		// Remove completed and cancelled requests in-place (no heap allocations)
		const auto it = std::remove_if(m_requestQueue.begin(), m_requestQueue.end(),
			[](const MipStreamRequest& req) noexcept { return req.isCompleted || req.isCancelled; });
		m_requestQueue.erase(it, m_requestQueue.end());
	}

	void TextureStreamer::cancelPendingRequests() noexcept
	{
		m_requestQueue.clear();
		m_activeTransferBytes = 0;
	}

	void TextureStreamer::cancelOutOfViewRequests(const Vector3& cameraPos, const Vector3& cameraForward,
		float maxDistance) noexcept
	{
		for (auto& req : m_requestQueue)
		{
			if (req.isCompleted || req.isCancelled)
			{
				continue;
			}

			const Vector3 toReq = req.worldPosition - cameraPos;
			const float dist = toReq.Length();

			if (dist > maxDistance)
			{
				req.isCancelled = true;
				continue;
			}

			if (dist > 0.05f)
			{
				Vector3 dir = toReq;
				dir.Normalize();
				if (dir.Dot(cameraForward) < 0.0f)
				{
					req.isCancelled = true;
				}
			}
		}
	}

	uint32_t TextureStreamer::getPendingRequestCount() const noexcept
	{
		uint32_t count = 0;
		for (const auto& req : m_requestQueue)
		{
			if (!req.isCompleted && !req.isCancelled)
			{
				++count;
			}
		}
		return count;
	}
}
