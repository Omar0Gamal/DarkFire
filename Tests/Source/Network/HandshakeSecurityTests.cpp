#include <doctest/doctest.h>
#include "Engine/Network/NetworkProtocol.h"
#include "Engine/Network/NetworkPredictionAndReplication.h"
#include <array>
#include <string>

using namespace df;
using namespace df::net;

// BUGS.md #30 (session key derived from public handshake data) and #31 (untrusted snapshot entity count).
TEST_SUITE("Network - Handshake key exchange")
{
	TEST_CASE("Handshake session key is ephemeral and not derivable from the transcript")
	{
		std::array<uint8_t, 32> serverSecret{};
		for (size_t i = 0; i < 32; ++i) serverSecret[i] = static_cast<uint8_t>(i ^ 0x5A);
		HandshakeManager server(serverSecret);
		HandshakeManager client;
		const uint64_t clientEndpointId = 0x7F00000104D2ULL;
		const uint32_t tNowSec = 2000;
		const std::string identity = "PlayerAuthUUID_1234";

		auto challenge = server.handleClientHello(client.createClientHello(), clientEndpointId, tNowSec);
		auto authReq = client.createAuthRequest(challenge, identity);
		auto authRes = server.handleAuthRequest(authReq, clientEndpointId, tNowSec + 1);
		REQUIRE(authRes.isOk());
		auto [respMsg, serverSessionKey] = authRes.value();
		auto clientKey = client.deriveClientSessionKey(authReq, respMsg);
		REQUIRE(clientKey.isOk());
		CHECK(clientKey.value() == serverSessionKey);

		// Regression (BUGS.md #30): the key used to be computable from the public handshake fields alone. A passive
		// observer that saw every message (but holds neither ephemeral private key) must not be able to derive it.
		{
			HandshakeManager observer;
			auto observed = observer.deriveClientSessionKey(authReq, respMsg);
			CHECK_FALSE(observed.isOk());

			// Nor by running its own exchange against the server's public key with the same transcript.
			auto replayReq = observer.createAuthRequest(challenge, identity);
			replayReq.clientPublicKey = authReq.clientPublicKey; // transcript as seen on the wire
			auto attempt = observer.deriveClientSessionKey(replayReq, respMsg);
			if (attempt.isOk())
			{
				CHECK(attempt.value() != serverSessionKey);
			}
		}

		// Every handshake uses fresh ephemeral keys, so the same transcript yields a different key.
		{
			auto authReq2 = client.createAuthRequest(challenge, identity);
			auto authRes2 = server.handleAuthRequest(authReq2, clientEndpointId, tNowSec + 2);
			REQUIRE(authRes2.isOk());
			CHECK(authRes2.value().second != serverSessionKey);
			auto clientKey2 = client.deriveClientSessionKey(authReq2, authRes2.value().first);
			REQUIRE(clientKey2.isOk());
			CHECK(clientKey2.value() == authRes2.value().second);
		}

		// A tampered server public key yields a different (unusable) key, never the real one
		{
			auto authReq3 = client.createAuthRequest(challenge, identity);
			auto authRes3 = server.handleAuthRequest(authReq3, clientEndpointId, tNowSec + 2);
			REQUIRE(authRes3.isOk());
			auto tampered = authRes3.value().first;
			tampered.serverPublicKey[5] ^= 0x40;
			auto clientKey3 = client.deriveClientSessionKey(authReq3, tampered);
			if (clientKey3.isOk())
			{
				CHECK(clientKey3.value() != authRes3.value().second);
			}
		}
	}

	TEST_CASE("A forged client public key is rejected or yields an unrelated key")
	{
		HandshakeManager server;
		HandshakeManager client;
		auto challenge = server.handleClientHello(client.createClientHello(), 1, 100);
		auto req = client.createAuthRequest(challenge, "id");
		req.clientPublicKey.fill(0); // low-order point: shared secret would be all zero
		auto res = server.handleAuthRequest(req, 1, 101);
		CHECK_FALSE(res.isOk());
	}
}

TEST_SUITE("Network - Snapshot decoding")
{
	TEST_CASE("A snapshot whose entity count exceeds the payload is rejected without allocating")
	{
		NetBitWriter writer(64);
		writer.writeUInt32(0xFFFFFFFFu); // claims 4 billion entities
		writer.writeUInt64(42);
		writer.writeUInt8(0);
		NetBitReader reader(writer.getBuffer());
		auto res = SnapshotDeltaCompressor::decompressWorldSnapshot(reader, nullptr);
		CHECK_FALSE(res.isOk());
	}
}
