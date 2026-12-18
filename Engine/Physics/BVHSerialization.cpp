#include "Engine/Physics/BVH.h"
#include <cstring>
#include <cmath>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

namespace df::physics
{
	bool BVH::serialize(std::vector<uint8_t>& outBytes) const
	{
		const uint8_t MAGIC[4] = {'D', 'B', 'V', 'H'};
		const uint32_t version = 1;
		const uint32_t nodeCount = static_cast<uint32_t>(m_nodes.size());
		const uint32_t triangleCount = static_cast<uint32_t>(m_triangles.size());
		const uint32_t indexCount = static_cast<uint32_t>(m_triangleIndices.size());

		const size_t totalSize = 4 + sizeof(uint32_t) + sizeof(Vector3) + sizeof(Vector3) + sizeof(uint32_t) +
								 nodeCount * sizeof(BVHNode) + sizeof(uint32_t) +
								 triangleCount * sizeof(df::CollisionTriangle) + sizeof(uint32_t) +
								 indexCount * sizeof(uint32_t);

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
			std::memcpy(ptr, m_triangles.data(), triangleCount * sizeof(df::CollisionTriangle));
			ptr += triangleCount * sizeof(df::CollisionTriangle);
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

	namespace
	{
		// Sequential reads from a byte buffer; every read fails, and reads nothing, if it would run past the end.
		struct ByteReader
		{
			const uint8_t* ptr;
			size_t remaining;

			bool take(void* dst, size_t size)
			{
				if (remaining < size)
				{
					return false;
				}
				if (size > 0)
				{
					std::memcpy(dst, ptr, size);
				}
				ptr += size;
				remaining -= size;
				return true;
			}

			template<typename T>
			bool takeArray(std::vector<T>& out, uint32_t count)
			{
				const size_t size = static_cast<size_t>(count) * sizeof(T);
				if (remaining < size)
				{
					return false; // check before allocating: a corrupt count must not trigger a huge resize
				}
				out.resize(count);
				return take(out.data(), size);
			}
		};

		bool isFinite(const Vector3& v)
		{
			return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
		}

		// Rejects child links, leaf ranges or bounds that would make traversal read out of range.
		bool nodesAreValid(const std::vector<BVHNode>& nodes, uint32_t indexCount)
		{
			const uint32_t nodeCount = static_cast<uint32_t>(nodes.size());
			for (const auto& node : nodes)
			{
				if (node.leftChild >= static_cast<int>(nodeCount) || node.rightChild >= static_cast<int>(nodeCount))
				{
					return false;
				}
				if (node.isLeaf() && static_cast<uint64_t>(node.firstTriangle) + node.triangleCount > indexCount)
				{
					return false;
				}
				if (!isFinite(node.aabbMin) || !isFinite(node.aabbMax))
				{
					return false;
				}
			}
			return true;
		}
	}

	// Layout: "DBVH", version 1, bounds min/max, then node, triangle and index arrays, each prefixed by a u32 count.
	bool BVH::deserialize(const void* data, size_t sizeBytes)
	{
		if (!data)
		{
			return false;
		}

		ByteReader reader{static_cast<const uint8_t*>(data), sizeBytes};

		char magic[4] = {};
		uint32_t version = 0;
		if (!reader.take(magic, 4) || std::memcmp(magic, "DBVH", 4) != 0 || !reader.take(&version, sizeof(version)) ||
			version != 1)
		{
			return false;
		}

		Vector3 bMin;
		Vector3 bMax;
		if (!reader.take(&bMin, sizeof(Vector3)) || !reader.take(&bMax, sizeof(Vector3)) || !isFinite(bMin) ||
			!isFinite(bMax))
		{
			return false;
		}

		uint32_t nodeCount = 0;
		uint32_t triangleCount = 0;
		uint32_t indexCount = 0;
		std::vector<BVHNode> nodes;
		std::vector<df::CollisionTriangle> triangles;
		std::vector<uint32_t> triangleIndices;
		if (!reader.take(&nodeCount, sizeof(uint32_t)) || !reader.takeArray(nodes, nodeCount) ||
			!reader.take(&triangleCount, sizeof(uint32_t)) || !reader.takeArray(triangles, triangleCount) ||
			!reader.take(&indexCount, sizeof(uint32_t)) || !reader.takeArray(triangleIndices, indexCount) ||
			reader.remaining != 0)
		{
			return false;
		}

		if (triangleCount > 0 && (bMin.x > bMax.x || bMin.y > bMax.y || bMin.z > bMax.z))
		{
			return false;
		}

		for (uint32_t idx : triangleIndices)
		{
			if (idx >= triangleCount)
			{
				return false;
			}
		}

		if (!nodesAreValid(nodes, indexCount))
		{
			return false;
		}

		m_boundsMin = bMin;
		m_boundsMax = bMax;
		m_nodes = std::move(nodes);
		m_triangles = std::move(triangles);
		m_triangleIndices = std::move(triangleIndices);

		return true;
	}
}
