#include "Engine/Network/NetworkKeyExchange.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <cstring>
#include <vector>

#pragma comment(lib, "bcrypt.lib")

// Windows CNG: X25519 key agreement and HMAC-SHA256 for the handshake key schedule.
namespace df::net::detail
{
	namespace
	{
		inline void store32Le(uint8_t* p, uint32_t val) noexcept
		{
			for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>((val >> (8 * i)) & 0xFF);
		}

		inline void store64Le(uint8_t* p, uint64_t val) noexcept
		{
			for (int i = 0; i < 8; ++i) p[i] = static_cast<uint8_t>((val >> (8 * i)) & 0xFF);
		}

		BCRYPT_ALG_HANDLE x25519Algorithm()
		{
			static BCRYPT_ALG_HANDLE s_alg = []() -> BCRYPT_ALG_HANDLE
			{
				BCRYPT_ALG_HANDLE alg = nullptr;
				if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDH_ALGORITHM, nullptr, 0)))
				{
					return nullptr;
				}
				if (!BCRYPT_SUCCESS(BCryptSetProperty(alg, BCRYPT_ECC_CURVE_NAME,
						reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_ECC_CURVE_25519)),
						static_cast<ULONG>(sizeof(BCRYPT_ECC_CURVE_25519)), 0)))
				{
					BCryptCloseAlgorithmProvider(alg, 0);
					return nullptr;
				}
				return alg;
			}();
			return s_alg;
		}

		bool hmacSha256(const uint8_t* key, size_t keyLen, const uint8_t* data, size_t dataLen,
			std::array<uint8_t, 32>& out)
		{
			return BCRYPT_SUCCESS(BCryptHash(BCRYPT_HMAC_SHA256_ALG_HANDLE, const_cast<PUCHAR>(key),
				static_cast<ULONG>(keyLen), const_cast<PUCHAR>(data), static_cast<ULONG>(dataLen), out.data(),
				static_cast<ULONG>(out.size())));
		}

	}

	void* generateX25519KeyPair()
	{
		BCRYPT_ALG_HANDLE alg = x25519Algorithm();
		BCRYPT_KEY_HANDLE key = nullptr;
		if (!alg || !BCRYPT_SUCCESS(BCryptGenerateKeyPair(alg, &key, 255, 0)))
		{
			return nullptr;
		}
		if (!BCRYPT_SUCCESS(BCryptFinalizeKeyPair(key, 0)))
		{
			BCryptDestroyKey(key);
			return nullptr;
		}
		return key;
	}

	bool exportX25519PublicKey(void* keyHandle, std::array<uint8_t, 32>& out)
	{
		auto key = static_cast<BCRYPT_KEY_HANDLE>(keyHandle);
		if (!key) return false;
		uint8_t blob[sizeof(BCRYPT_ECCKEY_BLOB) + 64] = {};
		ULONG written = 0;
		if (!BCRYPT_SUCCESS(BCryptExportKey(key, nullptr, BCRYPT_ECCPUBLIC_BLOB, blob, sizeof(blob), &written, 0)) ||
			written < sizeof(BCRYPT_ECCKEY_BLOB) + 32)
		{
			return false;
		}
		const auto* header = reinterpret_cast<const BCRYPT_ECCKEY_BLOB*>(blob);
		if (header->cbKey != 32)
		{
			return false;
		}
		std::memcpy(out.data(), blob + sizeof(BCRYPT_ECCKEY_BLOB), 32);
		return true;
	}

	bool agreeX25519(void* privateKeyHandle, const std::array<uint8_t, 32>& peerPublic,
		std::array<uint8_t, 32>& outSecret)
	{
		auto privateKey = static_cast<BCRYPT_KEY_HANDLE>(privateKeyHandle);
		if (!privateKey || !x25519Algorithm()) return false;
		uint8_t blob[sizeof(BCRYPT_ECCKEY_BLOB) + 64] = {};
		auto* header = reinterpret_cast<BCRYPT_ECCKEY_BLOB*>(blob);
		header->dwMagic = BCRYPT_ECDH_PUBLIC_GENERIC_MAGIC;
		header->cbKey = 32;
		std::memcpy(blob + sizeof(BCRYPT_ECCKEY_BLOB), peerPublic.data(), 32);

		BCRYPT_KEY_HANDLE peer = nullptr;
		if (!BCRYPT_SUCCESS(BCryptImportKeyPair(x25519Algorithm(), nullptr, BCRYPT_ECCPUBLIC_BLOB, &peer, blob,
				static_cast<ULONG>(sizeof(blob)), 0)))
		{
			return false;
		}
		BCRYPT_SECRET_HANDLE secret = nullptr;
		bool ok = BCRYPT_SUCCESS(BCryptSecretAgreement(privateKey, peer, &secret, 0));
		ULONG written = 0;
		ok = ok && BCRYPT_SUCCESS(BCryptDeriveKey(secret, BCRYPT_KDF_RAW_SECRET, nullptr, outSecret.data(),
					   static_cast<ULONG>(outSecret.size()), &written, 0)) &&
			 written == outSecret.size();
		if (secret) BCryptDestroySecret(secret);
		BCryptDestroyKey(peer);
		// An all-zero result means the peer sent a low-order point: reject it.
		uint8_t acc = 0;
		for (uint8_t b : outSecret) acc |= b;
		return ok && acc != 0;
	}

	// HKDF-SHA256 (RFC 5869) for one 32-byte block: the ephemeral shared secret is the input key material, the
	// full handshake transcript is the info, so the key is bound to both public keys, nonces and identity.
	bool deriveHandshakeKey(const std::array<uint8_t, 32>& sharedSecret, const HandshakeManager::ClientAuthRequestMsg& req,
		const std::array<uint8_t, 32>& serverPublicKey, SessionKey256& outKey)
	{
		static constexpr char kSalt[] = "DarkFire-Handshake-X25519-HKDF-SHA256-v2";
		std::array<uint8_t, 32> prk{};
		if (!hmacSha256(reinterpret_cast<const uint8_t*>(kSalt), sizeof(kSalt) - 1, sharedSecret.data(),
				sharedSecret.size(), prk))
		{
			return false;
		}

		std::vector<uint8_t> info(8 + 8 + 4 + 16 + 32 + 32 + req.clientPublicIdentity.size() + 1);
		uint8_t* w = info.data();
		store64Le(w, req.clientNonce);
		store64Le(w + 8, req.serverNonce);
		store32Le(w + 16, req.timestampSec);
		std::memcpy(w + 20, req.cookie.data(), 16);
		std::memcpy(w + 36, req.clientPublicKey.data(), 32);
		std::memcpy(w + 68, serverPublicKey.data(), 32);
		if (!req.clientPublicIdentity.empty())
		{
			std::memcpy(w + 100, req.clientPublicIdentity.data(), req.clientPublicIdentity.size());
		}
		info.back() = 0x01; // HKDF block counter

		std::array<uint8_t, 32> okm{};
		if (!hmacSha256(prk.data(), prk.size(), info.data(), info.size(), okm))
		{
			return false;
		}
		outKey.key = okm;
		secureZero(prk.data(), prk.size());
		return true;
	}
	

	void destroyX25519Key(void* key) noexcept
	{
		if (key)
		{
			BCryptDestroyKey(static_cast<BCRYPT_KEY_HANDLE>(key));
		}
	}

	void secureZero(void* data, size_t size) noexcept
	{
		SecureZeroMemory(data, size);
	}
}
