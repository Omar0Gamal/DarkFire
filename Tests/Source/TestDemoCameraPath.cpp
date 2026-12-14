#ifdef _MSC_VER
#pragma warning(disable: 5285)
#endif
#include "doctest/doctest.h"
#include "Templates/GraphicsTest3D/Source/DemoCameraPath.h"
#include <cmath>

using GraphicsTest3D::DemoCameraKey;
using GraphicsTest3D::DemoCameraPath;
using GraphicsTest3D::DemoCameraPose;

namespace
{
	float distance(const DemoCameraPose& a, const DemoCameraPose& b)
	{
		return (a.position - b.position).Length();
	}
}

TEST_CASE("DemoCameraPath: endpoints, holds and clamping")
{
	const DemoCameraPath path({
		{ 0.0f, Core::Vector3(0.0f, 0.0f, 0.0f), 0.0f, 0.0f },
		{ 2.0f, Core::Vector3(0.0f, 0.0f, 0.0f), 0.0f, 0.0f },   // hold
		{ 6.0f, Core::Vector3(8.0f, 2.0f, 0.0f), -10.0f, 90.0f },
		{ 10.0f, Core::Vector3(8.0f, 2.0f, 8.0f), 0.0f, 180.0f },
	});

	CHECK(path.duration() == doctest::Approx(10.0f));

	const DemoCameraPose start = path.evaluate(-1.0f);
	CHECK(start.position.Length() == doctest::Approx(0.0f));

	// Inside the hold the camera does not move.
	CHECK(path.evaluate(1.0f).position.Length() == doctest::Approx(0.0f).epsilon(1e-5));

	// Keys are interpolated exactly.
	const DemoCameraPose atKey = path.evaluate(6.0f);
	CHECK(atKey.position.x == doctest::Approx(8.0f));
	CHECK(atKey.yawDegrees == doctest::Approx(90.0f));

	const DemoCameraPose end = path.evaluate(100.0f);
	CHECK(end.position.z == doctest::Approx(8.0f));
	CHECK(end.yawDegrees == doctest::Approx(180.0f));
}

TEST_CASE("DemoCameraPath: Sponza tour is continuous and loops on the reference pose")
{
	const DemoCameraPath tour = DemoCameraPath::SponzaTour();
	REQUIRE(tour.keys().size() >= 4);
	CHECK(tour.duration() > 30.0f);

	const DemoCameraPose first = tour.evaluate(0.0f);
	const DemoCameraPose last = tour.evaluate(tour.duration());
	CHECK(distance(first, last) < 1e-3f);
	CHECK(std::fmod(last.yawDegrees - first.yawDegrees + 720.0f, 360.0f) == doctest::Approx(0.0f).epsilon(1e-3));
	CHECK(first.position.x == doctest::Approx(-12.70f));

	// No teleports: at 60 fps the camera never moves more than 0.5 m or turns more than 5 degrees per frame.
	const float dt = 1.0f / 60.0f;
	DemoCameraPose prev = first;
	for (float t = dt; t <= tour.duration(); t += dt)
	{
		const DemoCameraPose cur = tour.evaluate(t);
		CHECK(distance(cur, prev) < 0.5f);
		CHECK(std::abs(cur.yawDegrees - prev.yawDegrees) < 5.0f);
		CHECK(std::abs(cur.pitchDegrees - prev.pitchDegrees) < 5.0f);
		prev = cur;
	}
}
