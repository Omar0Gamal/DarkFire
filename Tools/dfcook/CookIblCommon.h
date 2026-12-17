#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace dfcook
{
	constexpr float PI = 3.14159265358979323846f;

	struct Vec2
	{
		float x = 0.0f;
		float y = 0.0f;
	};

	struct Vec3
	{
		float x = 0.0f;
		float y = 0.0f;
		float z = 0.0f;

		constexpr Vec3() = default;
		constexpr Vec3(float inX, float inY, float inZ)
			: x(inX)
			, y(inY)
			, z(inZ)
		{
		}

		Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
		Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
		Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
		Vec3 operator*(const Vec3& o) const { return {x * o.x, y * o.y, z * o.z}; }
		Vec3& operator+=(const Vec3& o)
		{
			x += o.x;
			y += o.y;
			z += o.z;
			return *this;
		}
		Vec3& operator*=(float s)
		{
			x *= s;
			y *= s;
			z *= s;
			return *this;
		}

		float Dot(const Vec3& o) const { return x * o.x + y * o.y + z * o.z; }
		Vec3 Cross(const Vec3& o) const { return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x}; }
		float LengthSquared() const { return x * x + y * y + z * z; }
		float Length() const { return std::sqrt(LengthSquared()); }
		void Normalize()
		{
			float len = Length();
			if (len > 1e-6f)
			{
				float inv = 1.0f / len;
				x *= inv;
				y *= inv;
				z *= inv;
			}
		}

		static Vec3 Lerp(const Vec3& a, const Vec3& b, float t)
		{
			return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
		}
	};

	inline float RadicalInverse_VdC(uint32_t bits)
	{
		bits = (bits << 16u) | (bits >> 16u);
		bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
		bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
		bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
		bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
		return static_cast<float>(bits) * 2.3283064365386963e-10f;
	}

	inline Vec2 Hammersley(uint32_t i, uint32_t N)
	{
		return {static_cast<float>(i) / static_cast<float>(N), RadicalInverse_VdC(i)};
	}

	inline Vec3 ImportanceSampleGGX(Vec2 Xi, Vec3 N, float roughness)
	{
		float a = roughness * roughness;
		float phi = 2.0f * PI * Xi.x;
		float cosTheta = std::sqrt((1.0f - Xi.y) / (1.0f + (a * a - 1.0f) * Xi.y));
		float sinTheta = std::sqrt(std::max(0.0f, 1.0f - cosTheta * cosTheta));

		Vec3 H(std::cos(phi) * sinTheta, std::sin(phi) * sinTheta, cosTheta);
		Vec3 up = std::abs(N.z) < 0.999f ? Vec3(0.0f, 0.0f, 1.0f) : Vec3(1.0f, 0.0f, 0.0f);
		Vec3 tangent = up.Cross(N);
		tangent.Normalize();
		Vec3 bitangent = N.Cross(tangent);

		return tangent * H.x + bitangent * H.y + N * H.z;
	}

	inline uint16_t FloatToHalf(float f)
	{
		uint32_t x = 0;
		std::memcpy(&x, &f, sizeof(float));
		uint32_t sign = (x >> 16) & 0x8000;
		int32_t exp = static_cast<int32_t>((x >> 23) & 0xFF) - 127 + 15;
		uint32_t mant = x & 0x7FFFFF;

		if (exp <= 0)
		{
			return static_cast<uint16_t>(sign);
		}
		else if (exp >= 31)
		{
			return static_cast<uint16_t>(sign | 0x7C00);
		}
		return static_cast<uint16_t>(sign | (static_cast<uint32_t>(exp) << 10) | (mant >> 13));
	}
}
