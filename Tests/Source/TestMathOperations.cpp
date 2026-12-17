#ifdef _MSC_VER
#pragma warning(disable : 5285)
#endif
#include "doctest/doctest.h"
#include "Engine/Core/Math/Math.h"
#include <cmath>

TEST_CASE("Math::ReversedZ - Left-Handed Reversed-Z Depth Mapping")
{
	float fovY = Core::Math::toRadians(60.0f);
	float aspect = 16.0f / 9.0f;
	float nearZ = 0.1f;
	float farZ = 1000.0f;

	auto proj = Core::Math::perspectiveFovLH_ReversedZ(fovY, aspect, nearZ, farZ);

	SUBCASE("Near plane maps to 1.0f")
	{
		DirectX::SimpleMath::Vector4 nearPoint(0.0f, 0.0f, nearZ, 1.0f);
		DirectX::SimpleMath::Vector4 clip = DirectX::SimpleMath::Vector4::Transform(nearPoint, proj);
		float ndcZ = clip.z / clip.w;
		CHECK(ndcZ == doctest::Approx(1.0f).epsilon(1e-5f));
	}

	SUBCASE("Far plane maps to 0.0f")
	{
		DirectX::SimpleMath::Vector4 farPoint(0.0f, 0.0f, farZ, 1.0f);
		DirectX::SimpleMath::Vector4 clip = DirectX::SimpleMath::Vector4::Transform(farPoint, proj);
		float ndcZ = clip.z / clip.w;
		CHECK(std::abs(ndcZ) < 1e-5f);
	}

	SUBCASE("Mid plane depth decreases monotonically")
	{
		DirectX::SimpleMath::Vector4 p1(0.0f, 0.0f, 1.0f, 1.0f);
		DirectX::SimpleMath::Vector4 p2(0.0f, 0.0f, 10.0f, 1.0f);
		DirectX::SimpleMath::Vector4 p3(0.0f, 0.0f, 100.0f, 1.0f);

		auto c1 = DirectX::SimpleMath::Vector4::Transform(p1, proj);
		auto c2 = DirectX::SimpleMath::Vector4::Transform(p2, proj);
		auto c3 = DirectX::SimpleMath::Vector4::Transform(p3, proj);

		float z1 = c1.z / c1.w;
		float z2 = c2.z / c2.w;
		float z3 = c3.z / c3.w;

		CHECK(z1 > z2);
		CHECK(z2 > z3);
		CHECK(z1 < 1.0f);
		CHECK(z3 > 0.0f);
	}

	SUBCASE("Orthographic Reversed-Z maps nearZ to 1.0f and farZ to 0.0f")
	{
		float width = 800.0f;
		float height = 600.0f;
		float oNear = 0.5f;
		float oFar = 50.0f;

		auto ortho = Core::Math::orthographicLH_ReversedZ(width, height, oNear, oFar);

		DirectX::SimpleMath::Vector4 pNear(0.0f, 0.0f, oNear, 1.0f);
		DirectX::SimpleMath::Vector4 pFar(0.0f, 0.0f, oFar, 1.0f);

		auto cNear = DirectX::SimpleMath::Vector4::Transform(pNear, ortho);
		auto cFar = DirectX::SimpleMath::Vector4::Transform(pFar, ortho);

		CHECK(cNear.z == doctest::Approx(1.0f).epsilon(1e-5f));
		CHECK(std::abs(cFar.z) < 1e-5f);
	}
}

TEST_CASE("Math::Operations - LookAtLH, TRS Decomposition, and Euler")
{
	SUBCASE("LookAtLH camera orientation")
	{
		DirectX::SimpleMath::Vector3 eye(0.0f, 0.0f, -10.0f);
		DirectX::SimpleMath::Vector3 target(0.0f, 0.0f, 0.0f);
		DirectX::SimpleMath::Vector3 up(0.0f, 1.0f, 0.0f);

		auto view = Core::Math::lookAtLH(eye, target, up);

		// Target should be at (0, 0, +10) in camera view space
		DirectX::SimpleMath::Vector4 targetWorld(0.0f, 0.0f, 0.0f, 1.0f);
		auto targetView = DirectX::SimpleMath::Vector4::Transform(targetWorld, view);
		CHECK(targetView.x == doctest::Approx(0.0f).epsilon(1e-4f));
		CHECK(targetView.y == doctest::Approx(0.0f).epsilon(1e-4f));
		CHECK(targetView.z == doctest::Approx(10.0f).epsilon(1e-4f));
	}

	SUBCASE("TRS decompose and reconstruct")
	{
		DirectX::SimpleMath::Vector3 origT(15.0f, -25.0f, 50.0f);
		DirectX::SimpleMath::Quaternion origR = DirectX::SimpleMath::Quaternion::CreateFromAxisAngle(
			DirectX::SimpleMath::Vector3(0, 1, 0), Core::Math::toRadians(45.0f));
		DirectX::SimpleMath::Vector3 origS(2.0f, 3.0f, 4.0f);

		auto trs = Core::Math::createTransformTRS(origT, origR, origS);

		DirectX::SimpleMath::Vector3 outT, outS;
		DirectX::SimpleMath::Quaternion outR;
		bool success = Core::Math::decomposeTRS(trs, outT, outR, outS);

		CHECK(success);
		CHECK(outT.x == doctest::Approx(origT.x).epsilon(1e-4f));
		CHECK(outT.y == doctest::Approx(origT.y).epsilon(1e-4f));
		CHECK(outT.z == doctest::Approx(origT.z).epsilon(1e-4f));

		CHECK(outS.x == doctest::Approx(origS.x).epsilon(1e-4f));
		CHECK(outS.y == doctest::Approx(origS.y).epsilon(1e-4f));
		CHECK(outS.z == doctest::Approx(origS.z).epsilon(1e-4f));

		// Reconstruct and compare
		auto recon = Core::Math::createTransformTRS(outT, outR, outS);
		for (int r = 0; r < 4; ++r)
		{
			for (int c = 0; c < 4; ++c)
			{
				CHECK(trs.m[r][c] == doctest::Approx(recon.m[r][c]).epsilon(1e-4f));
			}
		}
	}

	SUBCASE("Euler to Quaternion order Scale -> RotX -> RotY -> RotZ -> Translation")
	{
		DirectX::SimpleMath::Vector3 t(1.0f, 2.0f, 3.0f);
		DirectX::SimpleMath::Vector3 rotEuler(Core::Math::toRadians(30.0f), Core::Math::toRadians(45.0f),
			Core::Math::toRadians(60.0f));
		DirectX::SimpleMath::Vector3 s(1.0f, 1.0f, 1.0f);

		auto matEuler = Core::Math::createTransformEuler(t, rotEuler, s);
		auto q = Core::Math::eulerToQuaternion(rotEuler.x, rotEuler.y, rotEuler.z);
		auto matQuat = Core::Math::createTransformTRS(t, q, s);

		for (int r = 0; r < 4; ++r)
		{
			for (int c = 0; c < 4; ++c)
			{
				CHECK(matEuler.m[r][c] == doctest::Approx(matQuat.m[r][c]).epsilon(1e-4f));
			}
		}
	}

	SUBCASE("BoundingFrustum culling")
	{
		auto proj = Core::Math::perspectiveFovLH(Core::Math::toRadians(60.0f), 1.0f, 0.1f, 100.0f);
		DirectX::BoundingFrustum frustum;
		DirectX::BoundingFrustum::CreateFromMatrix(frustum, proj);

		// Inside frustum
		DirectX::BoundingBox boxInside(DirectX::SimpleMath::Vector3(0, 0, 10), DirectX::SimpleMath::Vector3(1, 1, 1));
		CHECK(frustum.Contains(boxInside) != DirectX::DISJOINT);

		// Behind camera
		DirectX::BoundingBox boxBehind(DirectX::SimpleMath::Vector3(0, 0, -10), DirectX::SimpleMath::Vector3(1, 1, 1));
		CHECK(frustum.Contains(boxBehind) == DirectX::DISJOINT);
	}
}
