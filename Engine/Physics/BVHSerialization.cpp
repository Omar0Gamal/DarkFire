#include "Engine/Physics/BVH.h"
#include <cstring>
#include <cmath>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

namespace Physics
{
	bool BVH::serialize(std::vector<uint8_t>& outBytes) const
	{
		const uint8_t MAGIC[4] = { 'D', 'B', 'V', 'H' };
		const uint32_t version = 1;
		const uint32_t nodeCount = static_cast<uint32_t>(m_nodes.size());
		const uint32_t triangleCount = static_cast<uint32_t>(m_triangles.size());
		const uint32_t indexCount = static_cast<uint32_t>(m_triangleIndices.size());

		const size_t totalSize = 4
			+ sizeof(uint32_t)
			+ sizeof(Vector3)
			+ sizeof(Vector3)
			+ sizeof(uint32_t)
			+ nodeCount * sizeof(BVHNode)
			+ sizeof(uint32_t)
			+ triangleCount * sizeof(Core::CollisionTriangle)
			+ sizeof(uint32_t)
			+ indexCount * sizeof(uint32_t);

		outBytes.resize(totalSize);
		uint8_t* ptr = outBytes.data();

		std::memcpy(ptr, MAGIC, 4);
		ptr += 4;

		std::memcpy(ptr, &version, sizeof(uint32_t));
		ptr += sizeof(uint32_t);

		std::memcpy(ptr, &m_boundsMin, sizeof(Vector3));
		ptr += sizeof(Vector3);

		std::memcpy(ptr, &m_boundsMax, sizeof(Vector3));
		ptr += sizeof(Vector3);

		std::memcpy(ptr, &nodeCount, sizeof(uint32_t));
		ptr += sizeof(uint32_t);
		if (nodeCount > 0)
		{
			std::memcpy(ptr, m_nodes.data(), nodeCount * sizeof(BVHNode));
			ptr += nodeCount * sizeof(BVHNode);
		}

		std::memcpy(ptr, &triangleCount, sizeof(uint32_t));
		ptr += sizeof(uint32_t);
		if (triangleCount > 0)
		{
			std::memcpy(ptr, m_triangles.data(), triangleCount * sizeof(Core::CollisionTriangle));
			ptr += triangleCount * sizeof(Core::CollisionTriangle);
		}

		std::memcpy(ptr, &indexCount, sizeof(uint32_t));
		ptr += sizeof(uint32_t);
		if (indexCount > 0)
		{
			std::memcpy(ptr, m_triangleIndices.data(), indexCount * sizeof(uint32_t));
			ptr += indexCount * sizeof(uint32_t);
		}

		return true;
	}

	bool BVH::deserialize(const void* data, size_t sizeBytes)
	{
		if (!data)
		{
			return false;
		}

		const size_t headerSize = 4 + sizeof(uint32_t) + 2 * sizeof(Vector3) + 3 * sizeof(uint32_t);
		if (sizeBytes < headerSize)
		{
			return false;
		}

		const uint8_t* ptr = static_cast<const uint8_t*>(data);
		size_t remaining = sizeBytes;

		if (std::memcmp(ptr, "DBVH", 4) != 0)
		{
			return false;
		}
		ptr += 4;
		remaining -= 4;

		uint32_t version = 0;
		std::memcpy(&version, ptr, sizeof(uint32_t));
		ptr += sizeof(uint32_t);
		remaining -= sizeof(uint32_t);
		if (version != 1)
		{
			return false;
		}

		Vector3 bMin;
		std::memcpy(&bMin, ptr, sizeof(Vector3));
		ptr += sizeof(Vector3);
		remaining -= sizeof(Vector3);

		Vector3 bMax;
		std::memcpy(&bMax, ptr, sizeof(Vector3));
		ptr += sizeof(Vector3);
		remaining -= sizeof(Vector3);

		if (!std::isfinite(bMin.x) || !std::isfinite(bMin.y) || !std::isfinite(bMin.z) ||
			!std::isfinite(bMax.x) || !std::isfinite(bMax.y) || !std::isfinite(bMax.z))
		{
			return false;
		}

		if (remaining < sizeof(uint32_t)) return false;
		uint32_t nodeCount = 0;
		std::memcpy(&nodeCount, ptr, sizeof(uint32_t));
		ptr += sizeof(uint32_t);
		remaining -= sizeof(uint32_t);

		const size_t nodesByteSize = static_cast<size_t>(nodeCount) * sizeof(BVHNode);
		if (remaining < nodesByteSize + sizeof(uint32_t))
		{
			return false;
		}

		std::vector<BVHNode> nodes(nodeCount);
		if (nodeCount > 0)
		{
			std::memcpy(nodes.data(), ptr, nodesByteSize);
			ptr += nodesByteSize;
			remaining -= nodesByteSize;
		}

		if (remaining < sizeof(uint32_t)) return false;
		uint32_t triangleCount = 0;
		std::memcpy(&triangleCount, ptr, sizeof(uint32_t));
		ptr += sizeof(uint32_t);
		remaining -= sizeof(uint32_t);

		const size_t trianglesByteSize = static_cast<size_t>(triangleCount) * sizeof(Core::CollisionTriangle);
		if (remaining < trianglesByteSize + sizeof(uint32_t))
		{
			return false;
		}

		std::vector<Core::CollisionTriangle> triangles(triangleCount);
		if (triangleCount > 0)
		{
			std::memcpy(triangles.data(), ptr, trianglesByteSize);
			ptr += trianglesByteSize;
			remaining -= trianglesByteSize;
		}

		if (remaining < sizeof(uint32_t)) return false;
		uint32_t indexCount = 0;
		std::memcpy(&indexCount, ptr, sizeof(uint32_t));
		ptr += sizeof(uint32_t);
		remaining -= sizeof(uint32_t);

		const size_t indicesByteSize = static_cast<size_t>(indexCount) * sizeof(uint32_t);
		if (remaining < indicesByteSize)
		{
			return false;
		}

		std::vector<uint32_t> triangleIndices(indexCount);
		if (indexCount > 0)
		{
			std::memcpy(triangleIndices.data(), ptr, indicesByteSize);
			ptr += indicesByteSize;
			remaining -= indicesByteSize;
		}

		if (remaining != 0)
		{
			return false;
		}

		if (triangleCount > 0)
		{
			if (bMin.x > bMax.x || bMin.y > bMax.y || bMin.z > bMax.z)
			{
				return false;
			}
		}

		for (uint32_t idx : triangleIndices)
		{
			if (idx >= triangleCount)
			{
				return false;
			}
		}

		for (const auto& node : nodes)
		{
			if (node.leftChild >= static_cast<int>(nodeCount) || node.rightChild >= static_cast<int>(nodeCount))
			{
				return false;
			}
			if (node.isLeaf())
			{
				if (static_cast<uint64_t>(node.firstTriangle) + node.triangleCount > indexCount)
				{
					return false;
				}
			}
			if (!std::isfinite(node.aabbMin.x) || !std::isfinite(node.aabbMin.y) || !std::isfinite(node.aabbMin.z) ||
				!std::isfinite(node.aabbMax.x) || !std::isfinite(node.aabbMax.y) || !std::isfinite(node.aabbMax.z))
			{
				return false;
			}
		}

		m_boundsMin = bMin;
		m_boundsMax = bMax;
		m_nodes = std::move(nodes);
		m_triangles = std::move(triangles);
		m_triangleIndices = std::move(triangleIndices);

		return true;
	}
}
