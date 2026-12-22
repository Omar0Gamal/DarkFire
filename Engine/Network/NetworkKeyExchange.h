#pragma once

#include "Engine/Network/NetworkProtocol.h"
#include <array>
#include <cstddef>
#include <cstdint>

// Ephemeral X25519 key agreement and the HKDF-SHA256 key schedule used by HandshakeManager. Key handles are opaque
// (BCRYPT_KEY_HANDLE) so this header does not pull in windows.h.
namespace df::net::detail
{
	// A fresh X25519 key pair, or null on failure. Release with destroyX25519Key.
	void* generateX25519KeyPair();
	void destroyX25519Key(void* key) noexcept;
	bool exportX25519PublicKey(void* key, std::array<uint8_t, 32>& out);

	// Shared secret with the peer's public key; false on failure or for a low-order (all-zero result) peer key.
	bool agreeX25519(void* privateKey, const std::array<uint8_t, 32>& peerPublic, std::array<uint8_t, 32>& outSecret);

	// HKDF-SHA256 with the shared secret as input key material and the whole handshake transcript (nonces,
	// timestamp, cookie, both public keys, identity) as info.
	bool deriveHandshakeKey(const std::array<uint8_t, 32>& sharedSecret, const HandshakeManager::ClientAuthRequestMsg& req,
		const std::array<uint8_t, 32>& serverPublicKey, SessionKey256& outKey);

	void secureZero(void* data, size_t size) noexcept;
}
