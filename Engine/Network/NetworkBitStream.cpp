#include "Engine/Network/NetworkProtocol.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>
#include <string>

namespace Core::Network
{
	// -------------------------------------------------------------------------
	// NetBitWriter
	// -------------------------------------------------------------------------
	NetBitWriter::NetBitWriter()
	{
		m_buffer.reserve(128);
	}

	NetBitWriter::NetBitWriter(size_t initialByteCapacity)
	{
		m_buffer.reserve(initialByteCapacity);
	}

	void NetBitWriter::writeBits(uint64_t value, uint32_t numBits)
	{
		if (numBits == 0) return;

		for (uint32_t i = 0; i < numBits; ++i)
		{
			uint8_t bit = static_cast<uint8_t>((value >> i) & 1ULL);
			size_t byteIdx = m_bitPosition / 8;
			uint8_t bitOffset = static_cast<uint8_t>(m_bitPosition % 8);

			if (byteIdx >= m_buffer.size())
			{
				m_buffer.resize(byteIdx + 1, 0);
			}

			m_buffer[byteIdx] |= static_cast<uint8_t>(bit << bitOffset);
			++m_bitPosition;
		}
	}

	void NetBitWriter::writeBytes(const void* data, size_t numBytes)
	{
		if (!data || numBytes == 0) return;
		const uint8_t* bytePtr = static_cast<const uint8_t*>(data);
		for (size_t i = 0; i < numBytes; ++i)
		{
			writeBits(bytePtr[i], 8);
		}
	}

	void NetBitWriter::writeString(std::string_view str, uint32_t maxLen)
	{
		uint16_t len = static_cast<uint16_t>(std::min<size_t>(str.size(), static_cast<size_t>(maxLen)));
		writeUInt16(len);
		if (len > 0)
		{
			writeBytes(str.data(), len);
		}
	}

	void NetBitWriter::writeFloat(float value)
	{
		uint32_t raw = 0;
		std::memcpy(&raw, &value, sizeof(float));
		writeBits(raw, 32);
	}

	void NetBitWriter::writeQuantizedFloat(float val, float minVal, float maxVal, uint32_t numBits)
	{
		if (numBits == 0) return;
		float clamped = std::clamp(val, minVal, maxVal);
		float range = maxVal - minVal;
		float norm = (range > 0.000001f) ? ((clamped - minVal) / range) : 0.0f;
		uint64_t maxInt = (numBits >= 64) ? 0xFFFFFFFFFFFFFFFFULL : ((1ULL << numBits) - 1ULL);
		uint64_t q = static_cast<uint64_t>(std::round(norm * static_cast<float>(maxInt)));
		writeBits(q, numBits);
	}

	void NetBitWriter::writeVector3(const Vector3& vec)
	{
		writeFloat(vec.x);
		writeFloat(vec.y);
		writeFloat(vec.z);
	}

	void NetBitWriter::writeQuantizedVector3(const Vector3& vec, float minVal, float maxVal, uint32_t numBits)
	{
		writeQuantizedFloat(vec.x, minVal, maxVal, numBits);
		writeQuantizedFloat(vec.y, minVal, maxVal, numBits);
		writeQuantizedFloat(vec.z, minVal, maxVal, numBits);
	}

	void NetBitWriter::writeQuaternion(const Quaternion& q)
	{
		Quaternion normQ = q;
		float len = normQ.Length();
		if (len > 0.000001f)
		{
			normQ.Normalize();
		}
		else
		{
			normQ = Quaternion(0.0f, 0.0f, 0.0f, 1.0f);
		}

		float comps[4] = {normQ.x, normQ.y, normQ.z, normQ.w};
		uint32_t maxIdx = 0;
		float maxAbs = std::abs(comps[0]);
		for (uint32_t i = 1; i < 4; ++i)
		{
			if (std::abs(comps[i]) > maxAbs)
			{
				maxAbs = std::abs(comps[i]);
				maxIdx = i;
			}
		}

		if (comps[maxIdx] < 0.0f)
		{
			comps[0] = -comps[0];
			comps[1] = -comps[1];
			comps[2] = -comps[2];
			comps[3] = -comps[3];
		}

		// Smallest-three 48-bit compression:
		// 2 bits for largest index, 1 bit padding, and 3 * 15-bit quantized components = 48 bits
		writeBits(maxIdx, 2);
		writeBits(0, 1);

		static constexpr float kInvSqrt2 = 0.7071067811865475f;
		for (uint32_t i = 0; i < 4; ++i)
		{
			if (i == maxIdx) continue;
			writeQuantizedFloat(comps[i], -kInvSqrt2, kInvSqrt2, 15);
		}
	}

	void NetBitWriter::flushBits()
	{
		m_bitPosition = (m_bitPosition + 7) & ~7ULL;
		if (m_buffer.size() < (m_bitPosition / 8))
		{
			m_buffer.resize(m_bitPosition / 8, 0);
		}
	}

	std::vector<uint8_t> NetBitWriter::copyBytes() const
	{
		size_t bytes = getByteSize();
		std::vector<uint8_t> res(bytes);
		if (bytes > 0 && !m_buffer.empty())
		{
			std::memcpy(res.data(), m_buffer.data(), bytes);
		}
		return res;
	}

	void NetBitWriter::clear()
	{
		m_buffer.clear();
		m_bitPosition = 0;
	}

	// -------------------------------------------------------------------------
	// NetBitReader
	// -------------------------------------------------------------------------
	NetBitReader::NetBitReader(const uint8_t* data, size_t numBytes)
		: m_data(data)
		, m_totalBits(numBytes * 8)
		, m_bitPosition(0)
		, m_hasError(false)
	{
	}

	NetBitReader::NetBitReader(const std::vector<uint8_t>& buffer)
		: m_data(buffer.data())
		, m_totalBits(buffer.size() * 8)
		, m_bitPosition(0)
		, m_hasError(false)
	{
	}

	size_t NetBitReader::getRemainingBits() const noexcept
	{
		return (m_bitPosition < m_totalBits) ? (m_totalBits - m_bitPosition) : 0;
	}

	Core::Result<uint64_t, std::string> NetBitReader::readBits(uint32_t numBits)
	{
		if (m_hasError || numBits == 0 || numBits > 64 || (m_bitPosition + numBits > m_totalBits))
		{
			m_hasError = true;
			return Core::Result<uint64_t, std::string>::error("BitReader buffer underflow or invalid bit count");
		}

		uint64_t val = 0;
		for (uint32_t i = 0; i < numBits; ++i)
		{
			size_t byteIdx = m_bitPosition / 8;
			uint8_t bitOffset = static_cast<uint8_t>(m_bitPosition % 8);
			uint8_t bit = (m_data[byteIdx] >> bitOffset) & 1;
			val |= (static_cast<uint64_t>(bit) << i);
			++m_bitPosition;
		}

		return Core::Result<uint64_t, std::string>::ok(val);
	}

	Core::Result<bool, std::string> NetBitReader::readBool()
	{
		auto res = readBits(1);
		if (!res.isOk()) return Core::Result<bool, std::string>::error(res.error());
		return Core::Result<bool, std::string>::ok(res.value() != 0);
	}

	Core::Result<uint8_t, std::string> NetBitReader::readUInt8()
	{
		auto res = readBits(8);
		if (!res.isOk()) return Core::Result<uint8_t, std::string>::error(res.error());
		return Core::Result<uint8_t, std::string>::ok(static_cast<uint8_t>(res.value()));
	}

	Core::Result<uint16_t, std::string> NetBitReader::readUInt16()
	{
		auto res = readBits(16);
		if (!res.isOk()) return Core::Result<uint16_t, std::string>::error(res.error());
		return Core::Result<uint16_t, std::string>::ok(static_cast<uint16_t>(res.value()));
	}

	Core::Result<uint32_t, std::string> NetBitReader::readUInt32()
	{
		auto res = readBits(32);
		if (!res.isOk()) return Core::Result<uint32_t, std::string>::error(res.error());
		return Core::Result<uint32_t, std::string>::ok(static_cast<uint32_t>(res.value()));
	}

	Core::Result<uint64_t, std::string> NetBitReader::readUInt64()
	{
		return readBits(64);
	}

	Core::Result<int8_t, std::string> NetBitReader::readInt8()
	{
		auto res = readBits(8);
		if (!res.isOk()) return Core::Result<int8_t, std::string>::error(res.error());
		return Core::Result<int8_t, std::string>::ok(static_cast<int8_t>(res.value()));
	}

	Core::Result<int16_t, std::string> NetBitReader::readInt16()
	{
		auto res = readBits(16);
		if (!res.isOk()) return Core::Result<int16_t, std::string>::error(res.error());
		return Core::Result<int16_t, std::string>::ok(static_cast<int16_t>(res.value()));
	}

	Core::Result<int32_t, std::string> NetBitReader::readInt32()
	{
		auto res = readBits(32);
		if (!res.isOk()) return Core::Result<int32_t, std::string>::error(res.error());
		return Core::Result<int32_t, std::string>::ok(static_cast<int32_t>(res.value()));
	}

	Core::Result<int64_t, std::string> NetBitReader::readInt64()
	{
		auto res = readBits(64);
		if (!res.isOk()) return Core::Result<int64_t, std::string>::error(res.error());
		return Core::Result<int64_t, std::string>::ok(static_cast<int64_t>(res.value()));
	}

	Core::Result<float, std::string> NetBitReader::readFloat()
	{
		auto res = readBits(32);
		if (!res.isOk()) return Core::Result<float, std::string>::error(res.error());
		uint32_t raw = static_cast<uint32_t>(res.value());
		float val = 0.0f;
		std::memcpy(&val, &raw, sizeof(float));
		return Core::Result<float, std::string>::ok(val);
	}

	Core::Result<float, std::string> NetBitReader::readQuantizedFloat(float minVal, float maxVal, uint32_t numBits)
	{
		auto res = readBits(numBits);
		if (!res.isOk()) return Core::Result<float, std::string>::error(res.error());
		uint64_t maxInt = (numBits >= 64) ? 0xFFFFFFFFFFFFFFFFULL : ((1ULL << numBits) - 1ULL);
		float norm = (maxInt > 0) ? (static_cast<float>(res.value()) / static_cast<float>(maxInt)) : 0.0f;
		float val = minVal + norm * (maxVal - minVal);
		return Core::Result<float, std::string>::ok(val);
	}

	Core::Result<Vector3, std::string> NetBitReader::readVector3()
	{
		auto xRes = readFloat();
		if (!xRes.isOk()) return Core::Result<Vector3, std::string>::error(xRes.error());
		auto yRes = readFloat();
		if (!yRes.isOk()) return Core::Result<Vector3, std::string>::error(yRes.error());
		auto zRes = readFloat();
		if (!zRes.isOk()) return Core::Result<Vector3, std::string>::error(zRes.error());
		return Core::Result<Vector3, std::string>::ok(Vector3(xRes.value(), yRes.value(), zRes.value()));
	}

	Core::Result<Vector3, std::string> NetBitReader::readQuantizedVector3(float minVal, float maxVal, uint32_t numBits)
	{
		auto xRes = readQuantizedFloat(minVal, maxVal, numBits);
		if (!xRes.isOk()) return Core::Result<Vector3, std::string>::error(xRes.error());
		auto yRes = readQuantizedFloat(minVal, maxVal, numBits);
		if (!yRes.isOk()) return Core::Result<Vector3, std::string>::error(yRes.error());
		auto zRes = readQuantizedFloat(minVal, maxVal, numBits);
		if (!zRes.isOk()) return Core::Result<Vector3, std::string>::error(zRes.error());
		return Core::Result<Vector3, std::string>::ok(Vector3(xRes.value(), yRes.value(), zRes.value()));
	}

	Core::Result<Quaternion, std::string> NetBitReader::readQuaternion()
	{
		auto maxIdxRes = readBits(2);
		if (!maxIdxRes.isOk()) return Core::Result<Quaternion, std::string>::error("Failed to read quat maxIdx");
		uint32_t maxIdx = static_cast<uint32_t>(maxIdxRes.value());

		auto padRes = readBits(1);
		if (!padRes.isOk()) return Core::Result<Quaternion, std::string>::error("Failed to read quat pad");

		static constexpr float kInvSqrt2 = 0.7071067811865475f;
		float comps[4] = {0.0f, 0.0f, 0.0f, 0.0f};
		float sumSq = 0.0f;

		for (uint32_t i = 0; i < 4; ++i)
		{
			if (i == maxIdx) continue;
			auto compRes = readQuantizedFloat(-kInvSqrt2, kInvSqrt2, 15);
			if (!compRes.isOk()) return Core::Result<Quaternion, std::string>::error("Failed to read quat comp");
			comps[i] = compRes.value();
			sumSq += comps[i] * comps[i];
		}

		comps[maxIdx] = std::sqrt(std::max(0.0f, 1.0f - sumSq));
		Quaternion q(comps[0], comps[1], comps[2], comps[3]);
		if (q.Length() > 0.000001f)
		{
			q.Normalize();
		}
		return Core::Result<Quaternion, std::string>::ok(q);
	}

	Core::Result<std::string, std::string> NetBitReader::readString(uint32_t maxAllowedLen)
	{
		auto lenRes = readUInt16();
		if (!lenRes.isOk()) return Core::Result<std::string, std::string>::error("Failed to read string length");

		uint16_t len = lenRes.value();
		if (len > maxAllowedLen)
		{
			m_hasError = true;
			return Core::Result<std::string, std::string>::error("String length exceeds maximum allowed limit");
		}

		if (m_bitPosition + static_cast<size_t>(len) * 8 > m_totalBits)
		{
			m_hasError = true;
			return Core::Result<std::string, std::string>::error("Buffer underflow reading string payload");
		}

		std::string str;
		str.resize(len);
		for (uint16_t i = 0; i < len; ++i)
		{
			auto bRes = readUInt8();
			if (!bRes.isOk()) return Core::Result<std::string, std::string>::error("Failed to read string character");
			str[i] = static_cast<char>(bRes.value());
		}
		return Core::Result<std::string, std::string>::ok(std::move(str));
	}

	Core::Result<std::vector<uint8_t>, std::string> NetBitReader::readBytes(size_t numBytes)
	{
		if (m_hasError || m_bitPosition + numBytes * 8 > m_totalBits)
		{
			m_hasError = true;
			return Core::Result<std::vector<uint8_t>, std::string>::error("Buffer underflow reading byte sequence");
		}

		std::vector<uint8_t> bytes(numBytes);
		for (size_t i = 0; i < numBytes; ++i)
		{
			auto bRes = readUInt8();
			if (!bRes.isOk()) return Core::Result<std::vector<uint8_t>, std::string>::error(bRes.error());
			bytes[i] = bRes.value();
		}
		return Core::Result<std::vector<uint8_t>, std::string>::ok(std::move(bytes));
	}

	bool NetBitReader::readBytes(void* outDest, size_t numBytes)
	{
		if (!outDest || m_hasError || m_bitPosition + numBytes * 8 > m_totalBits)
		{
			m_hasError = true;
			return false;
		}

		uint8_t* p = static_cast<uint8_t*>(outDest);
		for (size_t i = 0; i < numBytes; ++i)
		{
			auto bRes = readUInt8();
			if (!bRes.isOk()) return false;
			p[i] = bRes.value();
		}
		return true;
	}

	void NetBitReader::alignToByte()
	{
		m_bitPosition = (m_bitPosition + 7) & ~7ULL;
	}
}
