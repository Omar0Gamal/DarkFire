#include "Engine/Network/NetworkProtocol.h"
#include "Engine/Core/Profiling/Profiler.h"
#include <algorithm>
#include <memory>
#include <cmath>
#include <cstring>
#include <vector>
#include <array>

namespace Core::Network
{
	static uint32_t rotl32(uint32_t v, int c) noexcept
	{
		return (v << c) | (v >> (32 - c));
	}

	static void chachaQuarterRound(uint32_t& a, uint32_t& b, uint32_t& c, uint32_t& d) noexcept
	{
		a += b;
		d ^= a;
		d = rotl32(d, 16);
		c += d;
		b ^= c;
		b = rotl32(b, 12);
		a += b;
		d ^= a;
		d = rotl32(d, 8);
		c += d;
		b ^= c;
		b = rotl32(b, 7);
	}

	static uint32_t load32Le(const uint8_t* p) noexcept
	{
		return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
			   (static_cast<uint32_t>(p[3]) << 24);
	}

	static void store32Le(uint8_t* p, uint32_t val) noexcept
	{
		p[0] = static_cast<uint8_t>(val & 0xFF);
		p[1] = static_cast<uint8_t>((val >> 8) & 0xFF);
		p[2] = static_cast<uint8_t>((val >> 16) & 0xFF);
		p[3] = static_cast<uint8_t>((val >> 24) & 0xFF);
	}

	static uint64_t load64Le(const uint8_t* p) noexcept
	{
		return static_cast<uint64_t>(p[0]) | (static_cast<uint64_t>(p[1]) << 8) | (static_cast<uint64_t>(p[2]) << 16) |
			   (static_cast<uint64_t>(p[3]) << 24) | (static_cast<uint64_t>(p[4]) << 32) |
			   (static_cast<uint64_t>(p[5]) << 40) | (static_cast<uint64_t>(p[6]) << 48) |
			   (static_cast<uint64_t>(p[7]) << 56);
	}

	static void store64Le(uint8_t* p, uint64_t val) noexcept
	{
		p[0] = static_cast<uint8_t>(val & 0xFF);
		p[1] = static_cast<uint8_t>((val >> 8) & 0xFF);
		p[2] = static_cast<uint8_t>((val >> 16) & 0xFF);
		p[3] = static_cast<uint8_t>((val >> 24) & 0xFF);
		p[4] = static_cast<uint8_t>((val >> 32) & 0xFF);
		p[5] = static_cast<uint8_t>((val >> 40) & 0xFF);
		p[6] = static_cast<uint8_t>((val >> 48) & 0xFF);
		p[7] = static_cast<uint8_t>((val >> 56) & 0xFF);
	}

	// -------------------------------------------------------------------------
	// PacketCipherAEAD (RFC 8439 ChaCha20-Poly1305)
	// -------------------------------------------------------------------------
	bool PacketCipherAEAD::constantTimeEqual16(const uint8_t a[16], const uint8_t b[16]) noexcept
	{
		uint8_t diff = 0;
		for (size_t i = 0; i < 16; ++i)
		{
			diff |= static_cast<uint8_t>(a[i] ^ b[i]);
		}
		return diff == 0;
	}

	void PacketCipherAEAD::chacha20(const uint8_t key[32], uint32_t counter, const uint8_t nonce[12], const uint8_t* in,
		uint8_t* out, size_t length)
	{
		uint32_t keyWords[8];
		for (int i = 0; i < 8; ++i)
		{
			keyWords[i] = load32Le(key + i * 4);
		}

		uint32_t nonceWords[3];
		for (int i = 0; i < 3; ++i)
		{
			nonceWords[i] = load32Le(nonce + i * 4);
		}

		size_t offset = 0;
		while (offset < length)
		{
			uint32_t state[16] = {0x61707865, 0x3320646e, 0x79622d32, 0x6b206574, keyWords[0], keyWords[1], keyWords[2],
				keyWords[3], keyWords[4], keyWords[5], keyWords[6], keyWords[7], counter, nonceWords[0], nonceWords[1],
				nonceWords[2]};

			uint32_t workingState[16];
			for (int i = 0; i < 16; ++i)
			{
				workingState[i] = state[i];
			}

			for (int i = 0; i < 10; ++i)
			{
				// Column round
				chachaQuarterRound(workingState[0], workingState[4], workingState[8], workingState[12]);
				chachaQuarterRound(workingState[1], workingState[5], workingState[9], workingState[13]);
				chachaQuarterRound(workingState[2], workingState[6], workingState[10], workingState[14]);
				chachaQuarterRound(workingState[3], workingState[7], workingState[11], workingState[15]);
				// Diagonal round
				chachaQuarterRound(workingState[0], workingState[5], workingState[10], workingState[15]);
				chachaQuarterRound(workingState[1], workingState[6], workingState[11], workingState[12]);
				chachaQuarterRound(workingState[2], workingState[7], workingState[8], workingState[13]);
				chachaQuarterRound(workingState[3], workingState[4], workingState[9], workingState[14]);
			}

			uint8_t block[64];
			for (int i = 0; i < 16; ++i)
			{
				store32Le(block + i * 4, workingState[i] + state[i]);
			}

			size_t toXor = std::min<size_t>(64, length - offset);
			for (size_t i = 0; i < toXor; ++i)
			{
				out[offset + i] = static_cast<uint8_t>(in[offset + i] ^ block[i]);
			}

			offset += toXor;
			++counter;
		}
	}

	void PacketCipherAEAD::poly1305(const uint8_t key[32], const uint8_t* msg, size_t length, uint8_t tag[16])
	{
		// D. J. Bernstein base 2^26 Poly1305
		uint32_t r0 = load32Le(key) & 0x03FFFFFF;
		uint32_t r1 = (load32Le(key + 3) >> 2) & 0x03FFFF03;
		uint32_t r2 = (load32Le(key + 6) >> 4) & 0x03FFC0FF;
		uint32_t r3 = (load32Le(key + 9) >> 6) & 0x03F03FFF;
		uint32_t r4 = (load32Le(key + 12) >> 8) & 0x000FFFFF;

		uint32_t s1 = r1 * 5;
		uint32_t s2 = r2 * 5;
		uint32_t s3 = r3 * 5;
		uint32_t s4 = r4 * 5;

		uint32_t h0 = 0;
		uint32_t h1 = 0;
		uint32_t h2 = 0;
		uint32_t h3 = 0;
		uint32_t h4 = 0;

		size_t offset = 0;
		while (offset < length)
		{
			size_t blockLen = std::min<size_t>(16, length - offset);
			uint8_t blockBuf[17] = {0};
			std::memcpy(blockBuf, msg + offset, blockLen);
			blockBuf[blockLen] = 1;

			uint32_t w0 = load32Le(blockBuf) & 0x03FFFFFF;
			uint32_t w1 = (load32Le(blockBuf + 3) >> 2) & 0x03FFFFFF;
			uint32_t w2 = (load32Le(blockBuf + 6) >> 4) & 0x03FFFFFF;
			uint32_t w3 = (load32Le(blockBuf + 9) >> 6) & 0x03FFFFFF;
			uint32_t w4 = (load32Le(blockBuf + 12) >> 8) | (static_cast<uint32_t>(blockBuf[16]) << 24);

			h0 += w0;
			h1 += w1;
			h2 += w2;
			h3 += w3;
			h4 += w4;

			uint64_t d0 = static_cast<uint64_t>(h0) * r0 + static_cast<uint64_t>(h1) * s4 +
						  static_cast<uint64_t>(h2) * s3 + static_cast<uint64_t>(h3) * s2 +
						  static_cast<uint64_t>(h4) * s1;
			uint64_t d1 = static_cast<uint64_t>(h0) * r1 + static_cast<uint64_t>(h1) * r0 +
						  static_cast<uint64_t>(h2) * s4 + static_cast<uint64_t>(h3) * s3 +
						  static_cast<uint64_t>(h4) * s2;
			uint64_t d2 = static_cast<uint64_t>(h0) * r2 + static_cast<uint64_t>(h1) * r1 +
						  static_cast<uint64_t>(h2) * r0 + static_cast<uint64_t>(h3) * s4 +
						  static_cast<uint64_t>(h4) * s3;
			uint64_t d3 = static_cast<uint64_t>(h0) * r3 + static_cast<uint64_t>(h1) * r2 +
						  static_cast<uint64_t>(h2) * r1 + static_cast<uint64_t>(h3) * r0 +
						  static_cast<uint64_t>(h4) * s4;
			uint64_t d4 = static_cast<uint64_t>(h0) * r4 + static_cast<uint64_t>(h1) * r3 +
						  static_cast<uint64_t>(h2) * r2 + static_cast<uint64_t>(h3) * r1 +
						  static_cast<uint64_t>(h4) * r0;

			uint64_t c = d0 >> 26;
			h0 = static_cast<uint32_t>(d0 & 0x03FFFFFF);
			d1 += c;
			c = d1 >> 26;
			h1 = static_cast<uint32_t>(d1 & 0x03FFFFFF);
			d2 += c;
			c = d2 >> 26;
			h2 = static_cast<uint32_t>(d2 & 0x03FFFFFF);
			d3 += c;
			c = d3 >> 26;
			h3 = static_cast<uint32_t>(d3 & 0x03FFFFFF);
			d4 += c;
			c = d4 >> 26;
			h4 = static_cast<uint32_t>(d4 & 0x03FFFFFF);
			h0 += static_cast<uint32_t>(c * 5);
			c = h0 >> 26;
			h0 &= 0x03FFFFFF;
			h1 += static_cast<uint32_t>(c);

			offset += blockLen;
		}

		uint64_t c = h1 >> 26;
		h1 &= 0x03FFFFFF;
		h2 += static_cast<uint32_t>(c);
		c = h2 >> 26;
		h2 &= 0x03FFFFFF;
		h3 += static_cast<uint32_t>(c);
		c = h3 >> 26;
		h3 &= 0x03FFFFFF;
		h4 += static_cast<uint32_t>(c);
		c = h4 >> 26;
		h4 &= 0x03FFFFFF;
		h0 += static_cast<uint32_t>(c * 5);
		c = h0 >> 26;
		h0 &= 0x03FFFFFF;
		h1 += static_cast<uint32_t>(c);

		// Compute h - p to check if h >= 2^130 - 5
		uint32_t g0 = h0 + 5;
		c = g0 >> 26;
		g0 &= 0x03FFFFFF;
		uint32_t g1 = h1 + static_cast<uint32_t>(c);
		c = g1 >> 26;
		g1 &= 0x03FFFFFF;
		uint32_t g2 = h2 + static_cast<uint32_t>(c);
		c = g2 >> 26;
		g2 &= 0x03FFFFFF;
		uint32_t g3 = h3 + static_cast<uint32_t>(c);
		c = g3 >> 26;
		g3 &= 0x03FFFFFF;
		uint32_t g4 = h4 + static_cast<uint32_t>(c) - (1 << 26);

		uint32_t mask = (g4 >> 31) - 1;
		g0 &= mask;
		g1 &= mask;
		g2 &= mask;
		g3 &= mask;
		g4 &= mask;
		mask = ~mask;
		h0 = (h0 & mask) | g0;
		h1 = (h1 & mask) | g1;
		h2 = (h2 & mask) | g2;
		h3 = (h3 & mask) | g3;
		h4 = (h4 & mask) | (g4 + (1 << 26));

		uint64_t f0 = static_cast<uint64_t>(h0) | (static_cast<uint64_t>(h1) << 26) | (static_cast<uint64_t>(h2) << 52);
		uint64_t f1 =
			(static_cast<uint64_t>(h2) >> 12) | (static_cast<uint64_t>(h3) << 14) | (static_cast<uint64_t>(h4) << 40);

		uint64_t s0 = load64Le(key + 16);
		uint64_t s1_val = load64Le(key + 24);

		f0 += s0;
		f1 += s1_val + (f0 < s0 ? 1 : 0);

		store64Le(tag, f0);
		store64Le(tag + 8, f1);
	}

	void PacketCipherAEAD::encrypt(const SessionKey256& sessionKey, uint64_t sequenceNonce, const uint8_t* aad,
		size_t aadLen, const uint8_t* plaintext, size_t plaintextLen, std::vector<uint8_t>& outCiphertext,
		std::array<uint8_t, kTagBytes>& outTag)
	{
		DF_PROFILE_SCOPE("PacketCipherAEAD::Encrypt");
		uint8_t nonce[12] = {0};
		store64Le(nonce + 4, sequenceNonce);

		// 1. One-time Poly1305 key from ChaCha20 block 0
		uint8_t zeroBlock[64] = {0};
		uint8_t polyKeyBlock[64] = {0};
		chacha20(sessionKey.key.data(), 0, nonce, zeroBlock, polyKeyBlock, 64);

		// 2. Encrypt plaintext starting at counter 1
		outCiphertext.resize(plaintextLen);
		if (plaintextLen > 0 && plaintext)
		{
			chacha20(sessionKey.key.data(), 1, nonce, plaintext, outCiphertext.data(), plaintextLen);
		}

		// 3. Poly1305 tag over AAD || pad16 || Ciphertext || pad16 || len(AAD) || len(Ciphertext)
		size_t padAad = (16 - (aadLen % 16)) % 16;
		size_t padCt = (16 - (plaintextLen % 16)) % 16;
		size_t macDataSize = aadLen + padAad + plaintextLen + padCt + 16;

		constexpr size_t kStackMacLimit = 1536;
		uint8_t stackMacData[kStackMacLimit];
		std::unique_ptr<uint8_t[]> heapMacBuffer;
		uint8_t* pMac = stackMacData;
		if (macDataSize > kStackMacLimit)
		{
			heapMacBuffer = std::make_unique<uint8_t[]>(macDataSize);
			pMac = heapMacBuffer.get();
		}
		std::memset(pMac, 0, macDataSize);

		size_t cursor = 0;
		if (aadLen > 0 && aad)
		{
			std::memcpy(pMac + cursor, aad, aadLen);
		}
		cursor += aadLen + padAad;

		if (plaintextLen > 0)
		{
			std::memcpy(pMac + cursor, outCiphertext.data(), plaintextLen);
		}
		cursor += plaintextLen + padCt;

		store64Le(pMac + cursor, static_cast<uint64_t>(aadLen));
		cursor += 8;
		store64Le(pMac + cursor, static_cast<uint64_t>(plaintextLen));

		poly1305(polyKeyBlock, pMac, macDataSize, outTag.data());
	}

	bool PacketCipherAEAD::decrypt(const SessionKey256& sessionKey, uint64_t sequenceNonce, const uint8_t* aad,
		size_t aadLen, const uint8_t* ciphertext, size_t ciphertextLen, const std::array<uint8_t, kTagBytes>& tag,
		std::vector<uint8_t>& outPlaintext)
	{
		DF_PROFILE_SCOPE("PacketCipherAEAD::Decrypt");
		uint8_t nonce[12] = {0};
		store64Le(nonce + 4, sequenceNonce);

		uint8_t zeroBlock[64] = {0};
		uint8_t polyKeyBlock[64] = {0};
		chacha20(sessionKey.key.data(), 0, nonce, zeroBlock, polyKeyBlock, 64);

		size_t padAad = (16 - (aadLen % 16)) % 16;
		size_t padCt = (16 - (ciphertextLen % 16)) % 16;
		size_t macDataSize = aadLen + padAad + ciphertextLen + padCt + 16;

		constexpr size_t kStackMacLimit = 1536;
		uint8_t stackMacData[kStackMacLimit];
		std::unique_ptr<uint8_t[]> heapMacBuffer;
		uint8_t* pMac = stackMacData;
		if (macDataSize > kStackMacLimit)
		{
			heapMacBuffer = std::make_unique<uint8_t[]>(macDataSize);
			pMac = heapMacBuffer.get();
		}
		std::memset(pMac, 0, macDataSize);

		size_t cursor = 0;
		if (aadLen > 0 && aad)
		{
			std::memcpy(pMac + cursor, aad, aadLen);
		}
		cursor += aadLen + padAad;

		if (ciphertextLen > 0 && ciphertext)
		{
			std::memcpy(pMac + cursor, ciphertext, ciphertextLen);
		}
		cursor += ciphertextLen + padCt;

		store64Le(pMac + cursor, static_cast<uint64_t>(aadLen));
		cursor += 8;
		store64Le(pMac + cursor, static_cast<uint64_t>(ciphertextLen));

		std::array<uint8_t, kTagBytes> expectedTag{};
		poly1305(polyKeyBlock, pMac, macDataSize, expectedTag.data());

		if (!constantTimeEqual16(expectedTag.data(), tag.data()))
		{
			return false;
		}

		outPlaintext.resize(ciphertextLen);
		if (ciphertextLen > 0 && ciphertext)
		{
			chacha20(sessionKey.key.data(), 1, nonce, ciphertext, outPlaintext.data(), ciphertextLen);
		}
		return true;
	}

	Core::Result<std::vector<uint8_t>, std::string> PacketCipherAEAD::decrypt(const SessionKey256& sessionKey,
		uint64_t sequenceNonce, const uint8_t* aad, size_t aadLen, const uint8_t* ciphertext, size_t ciphertextLen,
		const std::array<uint8_t, kTagBytes>& tag)
	{
		std::vector<uint8_t> plaintext;
		if (!decrypt(sessionKey, sequenceNonce, aad, aadLen, ciphertext, ciphertextLen, tag, plaintext))
		{
			return Core::Result<std::vector<uint8_t>, std::string>::error(
				"AEAD MAC tag mismatch: packet corrupted or forged");
		}
		return Core::Result<std::vector<uint8_t>, std::string>::ok(std::move(plaintext));
	}
}
