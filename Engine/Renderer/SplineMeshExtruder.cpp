#include "Engine/Renderer/SplineMeshExtruder.h"
#include "Engine/Core/Math/Spline.h"
#include <cmath>

namespace df::renderer
{
	SplineCrossSection SplineCrossSection::createCircle(float radius, uint32_t segments)
	{
		SplineCrossSection cs;
		cs.isClosed = true;
		const uint32_t segs = (std::max)(3u, segments);
		cs.points.reserve(segs);

		for (uint32_t i = 0; i < segs; ++i)
		{
			const float angle = (static_cast<float>(i) / static_cast<float>(segs)) * DirectX::XM_2PI;
			cs.points.emplace_back(std::cos(angle) * radius, std::sin(angle) * radius);
		}
		return cs;
	}

	SplineCrossSection SplineCrossSection::createRectangle(float width, float height)
	{
		SplineCrossSection cs;
		cs.isClosed = true;
		const float hw = width * 0.5f;
		const float hh = height * 0.5f;
		cs.points.reserve(4);
		cs.points.emplace_back(-hw, -hh);
		cs.points.emplace_back(hw, -hh);
		cs.points.emplace_back(hw, hh);
		cs.points.emplace_back(-hw, hh);
		return cs;
	}

	namespace
	{
		struct RingFrame
		{
			Vector3 normal{0.0f, 1.0f, 0.0f};
			Vector3 binormal{1.0f, 0.0f, 0.0f};
		};

		RingFrame initialFrame(const std::vector<Vector3>& splinePoints, bool isClosedLoop)
		{
			RingFrame frame;
			Vector3& prevNormal = frame.normal;
			Vector3& prevBinormal = frame.binormal;
			Vector3 initialTangent = df::math::evaluateSplineTangent(splinePoints, isClosedLoop, 0.0f);
			if (initialTangent.LengthSquared() < 1e-6f) initialTangent = Vector3(0.0f, 0.0f, 1.0f);
			else initialTangent.Normalize();

			Vector3 up(0.0f, 1.0f, 0.0f);
			if (std::abs(initialTangent.Dot(up)) > 0.99f)
			{
				up = Vector3(1.0f, 0.0f, 0.0f);
			}

			prevNormal = initialTangent.Cross(up);
			prevNormal.Normalize();
			prevBinormal = initialTangent.Cross(prevNormal);
			prevBinormal.Normalize();
			return frame;
		}

		// Rotation-minimizing frame: parallel-transports the previous frame onto the new tangent.
		void transportFrame(RingFrame& frame, const Vector3& tangent)
		{
			Vector3& prevNormal = frame.normal;
			Vector3& prevBinormal = frame.binormal;
			// Rotation Minimizing Frame (parallel transport)
			Vector3 normal = prevNormal - tangent * tangent.Dot(prevNormal);
			if (normal.LengthSquared() > 1e-6f)
			{
				normal.Normalize();
			}
			else
			{
				normal = prevNormal;
			}

			Vector3 binormal = tangent.Cross(normal);
			if (binormal.LengthSquared() > 1e-6f)
			{
				binormal.Normalize();
			}
			else
			{
				binormal = prevBinormal;
			}

			prevNormal = normal;
			prevBinormal = binormal;
		}

		void appendRing(MeshData& mesh, const SplineCrossSection& crossSection, const RingFrame& frame,
			const Vector3& splinePos, const Vector3& tangent, float vCoord)
		{
			const Vector3& prevNormal = frame.normal;
			const Vector3& prevBinormal = frame.binormal;
			const size_t contourSize = crossSection.points.size();
			const size_t effectiveContourSize = crossSection.isClosed ? (contourSize + 1) : contourSize;
			for (size_t c = 0; c < effectiveContourSize; ++c)
			{
				const size_t ptIdx = c % contourSize;
				const auto& pt = crossSection.points[ptIdx];

				const Vector3 offset = prevNormal * pt.x + prevBinormal * pt.y;
				Vector3 vertNormal = offset;
				if (vertNormal.LengthSquared() > 1e-6f)
				{
					vertNormal.Normalize();
				}
				else
				{
					vertNormal = prevNormal;
				}

				const float uCoord = static_cast<float>(c) / static_cast<float>(contourSize);

				VertexMesh vm{};
				vm.position = splinePos + offset;
				vm.normal = vertNormal;
				vm.texcoord = Vector2(uCoord, vCoord);
				vm.tangent = Vector4(tangent.x, tangent.y, tangent.z, 1.0f);
				vm.color = Vector4(1.0f, 1.0f, 1.0f, 1.0f);

				mesh.vertices.push_back(vm);
			}
		}

		// Two triangles per quad between consecutive rings; a closed loop also joins the last ring to the first.
		void connectRings(MeshData& mesh, uint32_t totalRings, size_t effectiveContourSize, bool isClosedLoop)
		{
			// Connect rings with triangle indices
			const uint32_t numRingsToConnect = isClosedLoop ? totalRings : (totalRings - 1);

			for (uint32_t ring = 0; ring < numRingsToConnect; ++ring)
			{
				const uint32_t nextRing = (ring + 1) % totalRings;
				const uint32_t ringOffsetA = ring * static_cast<uint32_t>(effectiveContourSize);
				const uint32_t ringOffsetB = nextRing * static_cast<uint32_t>(effectiveContourSize);

				for (size_t c = 0; c + 1 < effectiveContourSize; ++c)
				{
					const uint32_t i0 = ringOffsetA + static_cast<uint32_t>(c);
					const uint32_t i1 = ringOffsetA + static_cast<uint32_t>(c + 1);
					const uint32_t i2 = ringOffsetB + static_cast<uint32_t>(c);
					const uint32_t i3 = ringOffsetB + static_cast<uint32_t>(c + 1);

					mesh.indices.push_back(i0);
					mesh.indices.push_back(i2);
					mesh.indices.push_back(i1);

					mesh.indices.push_back(i1);
					mesh.indices.push_back(i2);
					mesh.indices.push_back(i3);
				}
			}
		}
	}

	MeshData SplineMeshExtruder::extrude(const std::vector<Vector3>& splinePoints,
		const SplineCrossSection& crossSection, bool isClosedLoop, uint32_t segmentsPerCurve, float textureVScale)
	{
		MeshData mesh;
		if (splinePoints.size() < 2 || crossSection.points.size() < 2)
		{
			return mesh;
		}

		const uint32_t curveSegments =
			isClosedLoop ? static_cast<uint32_t>(splinePoints.size()) : static_cast<uint32_t>(splinePoints.size() - 1);
		const uint32_t subsegs = (std::max)(1u, segmentsPerCurve);
		const uint32_t totalRings = isClosedLoop ? (curveSegments * subsegs) : (curveSegments * subsegs + 1);
		const size_t contourSize = crossSection.points.size();

		mesh.vertices.reserve(totalRings * (contourSize + (crossSection.isClosed ? 1 : 0)));
		mesh.indices.reserve(totalRings * contourSize * 6);

		Vector3 prevSplinePos = df::math::evaluateSplinePosition(splinePoints, isClosedLoop, 0.0f);
		float accumulatedArcLength = 0.0f;
		RingFrame frame = initialFrame(splinePoints, isClosedLoop);

		const size_t effectiveContourSize = crossSection.isClosed ? (contourSize + 1) : contourSize;
		for (uint32_t ring = 0; ring < totalRings; ++ring)
		{
			const float normalizedT = static_cast<float>(ring) / static_cast<float>(curveSegments * subsegs);
			const Vector3 splinePos = df::math::evaluateSplinePosition(splinePoints, isClosedLoop, normalizedT);
			Vector3 tangent = df::math::evaluateSplineTangent(splinePoints, isClosedLoop, normalizedT);

			if (tangent.LengthSquared() < 1e-6f) tangent = Vector3(0.0f, 0.0f, 1.0f);
			else tangent.Normalize();

			if (ring > 0)
			{
				accumulatedArcLength += Vector3::Distance(prevSplinePos, splinePos);
				prevSplinePos = splinePos;
				transportFrame(frame, tangent);
			}

			appendRing(mesh, crossSection, frame, splinePos, tangent, accumulatedArcLength * textureVScale);
		}

		connectRings(mesh, totalRings, effectiveContourSize, isClosedLoop);

		Submesh submesh{};
		submesh.startIndexLocation = 0;
		submesh.indexCount = static_cast<uint32_t>(mesh.indices.size());
		submesh.name = "SplineExtruded";
		mesh.submeshes.push_back(submesh);

		computeLocalBounds(mesh);
		return mesh;
	}

	std::shared_ptr<df::physics::BVH> SplineMeshExtruder::generateCollision(const MeshData& meshData)
	{
		auto bvh = std::make_shared<df::physics::BVH>();
		if (meshData.vertices.empty() || meshData.indices.empty())
		{
			return bvh;
		}

		std::vector<Vector3> verts;
		verts.reserve(meshData.vertices.size());
		for (const auto& v : meshData.vertices)
		{
			verts.push_back(v.position);
		}

		bvh->build(verts, meshData.indices);
		return bvh;
	}
}
