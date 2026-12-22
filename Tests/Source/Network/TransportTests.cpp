#include <doctest/doctest.h>
#include "Engine/Network/NetworkProtocol.h"
#include "Engine/Network/NetworkPredictionAndReplication.h"
#include <vector>
#include <random>
#include <cmath>
#include <cstring>
#include <limits>

using namespace df;
using namespace df::net;

namespace
{
	// 1. Primitive bitstream serialization round-trip
	void checkPrimitiveBitstreamSerializationRoundTrip()
	{
		NetBitWriter writer(256);
		writer.writeBool(true);
		writer.writeBool(false);
		writer.writeUInt8(0xAB);
		writer.writeUInt16(0xDF35);
		writer.writeUInt32(0x12345678);
		writer.writeUInt64(0xFEDCBA9876543210ULL);
		writer.writeInt8(-42);
		writer.writeInt16(-1337);
		writer.writeInt32(-987654);
		writer.writeInt64(-1234567890123LL);
		writer.writeFloat(3.1415927f);
		writer.writeString("DarkFireEngineMilestone5");
		writer.flushBits();

		NetBitReader reader(writer.getData(), writer.getByteSize());
		CHECK(reader.readBool().value() == true);
		CHECK(reader.readBool().value() == false);
		CHECK(reader.readUInt8().value() == 0xAB);
		CHECK(reader.readUInt16().value() == 0xDF35);
		CHECK(reader.readUInt32().value() == 0x12345678);
		CHECK(reader.readUInt64().value() == 0xFEDCBA9876543210ULL);
		CHECK(reader.readInt8().value() == -42);
		CHECK(reader.readInt16().value() == -1337);
		CHECK(reader.readInt32().value() == -987654);
		CHECK(reader.readInt64().value() == -1234567890123LL);
		CHECK(reader.readFloat().value() == doctest::Approx(3.1415927f));
		CHECK(reader.readString().value() == "DarkFireEngineMilestone5");
		CHECK(!reader.hasError());
	}

	// 2. Quantized ranged float round-trip
	void checkQuantizedRangedFloatRoundTrip()
	{
		NetBitWriter writer;
		writer.writeQuantizedFloat(0.0f, -100.0f, 100.0f, 12);
		writer.writeQuantizedFloat(45.5f, 0.0f, 100.0f, 10);
		writer.writeQuantizedFloat(-78.25f, -100.0f, 100.0f, 14);
		writer.flushBits();

		NetBitReader reader(writer.getData(), writer.getByteSize());
		auto f1 = reader.readQuantizedFloat(-100.0f, 100.0f, 12);
		auto f2 = reader.readQuantizedFloat(0.0f, 100.0f, 10);
		auto f3 = reader.readQuantizedFloat(-100.0f, 100.0f, 14);

		REQUIRE(f1.isOk());
		REQUIRE(f2.isOk());
		REQUIRE(f3.isOk());

		CHECK(f1.value() == doctest::Approx(0.0f).epsilon(0.1f));
		CHECK(f2.value() == doctest::Approx(45.5f).epsilon(0.2f));
		CHECK(f3.value() == doctest::Approx(-78.25f).epsilon(0.05f));
	}

	// 3. Vector3 and Smallest-Three 48-bit Quaternion compression
	void checkVector3SmallestThreeBitQuaternionCompression()
	{
		NetBitWriter writer;
		Vector3 originalVec(12.5f, -99.25f, 1024.125f);
		writer.writeVector3(originalVec);

		// Rotations: Identity, 90 deg yaw, and arbitrary normalized orientation
		Quaternion qIdentity(0.0f, 0.0f, 0.0f, 1.0f);
		Quaternion qYaw = Quaternion::CreateFromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), 1.5707963f);
		Quaternion qArbitrary(0.267f, -0.535f, 0.802f, 0.0f);
		qArbitrary.Normalize();

		writer.writeQuaternion(qIdentity);
		writer.writeQuaternion(qYaw);
		writer.writeQuaternion(qArbitrary);
		writer.flushBits();

		NetBitReader reader(writer.getData(), writer.getByteSize());
		auto vRes = reader.readVector3();
		REQUIRE(vRes.isOk());
		CHECK(vRes.value().x == doctest::Approx(originalVec.x));
		CHECK(vRes.value().y == doctest::Approx(originalVec.y));
		CHECK(vRes.value().z == doctest::Approx(originalVec.z));

		auto qRes1 = reader.readQuaternion();
		auto qRes2 = reader.readQuaternion();
		auto qRes3 = reader.readQuaternion();

		REQUIRE(qRes1.isOk());
		REQUIRE(qRes2.isOk());
		REQUIRE(qRes3.isOk());

		CHECK(std::abs(qRes1.value().Dot(qIdentity)) > 0.999f);
		CHECK(std::abs(qRes2.value().Dot(qYaw)) > 0.999f);
		CHECK(std::abs(qRes3.value().Dot(qArbitrary)) > 0.999f);
	}

	// 4. NetPacketHeader Sequence / Ack
	void checkNetPacketHeaderSequenceAck()
	{
		NetPacketHeader header;
		header.protocolMagic = 0xDF35;
		header.protocolVersion = kNetworkProtocolVersion;
		header.channel = NetChannel::ReliableOrdered;
		header.flags = static_cast<uint8_t>(NetPacketFlags::Encrypted | NetPacketFlags::Handshake);
		header.sequence = 42;
		header.ack = 38;
		header.ackBitfield = 0b00001101;

		NetBitWriter writer;
		header.serialize(writer);
		writer.flushBits();

		NetBitReader reader(writer.getData(), writer.getByteSize());
		auto deserRes = NetPacketHeader::deserialize(reader);
		REQUIRE(deserRes.isOk());
		const auto& h = deserRes.value();
		CHECK(h.protocolMagic == 0xDF35);
		CHECK(h.protocolVersion == kNetworkProtocolVersion);
		CHECK(h.channel == NetChannel::ReliableOrdered);
		CHECK(h.flags == header.flags);
		CHECK(h.sequence == 42);
		CHECK(h.ack == 38);
		CHECK(h.ackBitfield == 0b00001101);

		// Corrupted magic rejection
		std::vector<uint8_t> corruptedBytes = writer.copyBytes();
		corruptedBytes[0] ^= 0xFF;
		NetBitReader corruptedReader(corruptedBytes.data(), corruptedBytes.size());
		auto corruptRes = NetPacketHeader::deserialize(corruptedReader);
		CHECK(!corruptRes.isOk());
	}

	// 5. MTU Fragmentation and Out-of-Order Reassembly
	void checkMTUFragmentationOutOrderReassembly()
	{
		// 5,000-byte test payload
		std::vector<uint8_t> largePayload(5000);
		for (size_t i = 0; i < largePayload.size(); ++i)
		{
			largePayload[i] = static_cast<uint8_t>((i * 37 + 11) & 0xFF);
		}

		uint16_t fragId = 77;
		auto fragments = PacketFragmenter::fragmentPayload(fragId, largePayload.data(), largePayload.size(), 1200);
		REQUIRE(fragments.size() >= 5);

		for (const auto& frag : fragments)
		{
			CHECK(frag.size() <= 1200);
		}

		// Reassemble in reverse order
		PacketFragmenter fragmenter;
		uint64_t clientId = 1001;
		std::optional<std::vector<uint8_t>> finalPayload = std::nullopt;

		for (int i = static_cast<int>(fragments.size()) - 1; i >= 0; --i)
		{
			NetBitReader r(fragments[i].data(), fragments[i].size());
			uint16_t fId = r.readUInt16().value();
			uint8_t fIdx = r.readUInt8().value();
			uint8_t fCount = r.readUInt8().value();
			uint16_t totalSize = r.readUInt16().value();
			uint16_t fragPayloadSize = r.readUInt16().value();
			auto payloadBytes = r.readBytes(fragPayloadSize).value();

			auto res = fragmenter.reassembleFragment(clientId, fId, fIdx, fCount, totalSize, payloadBytes.data(),
				payloadBytes.size(), 10.0);

			REQUIRE(res.isOk());
			if (res.value().has_value())
			{
				finalPayload = std::move(res.value());
			}
		}

		REQUIRE(finalPayload.has_value());
		CHECK(finalPayload.value().size() == 5000);
		CHECK(finalPayload.value() == largePayload);

		// Assembly Quota Enforcement: Flooding more than 16 incomplete assemblies
		PacketFragmenter quotaFragmenter;
		uint64_t spammerClient = 9999;
		for (uint16_t id = 1; id <= 16; ++id)
		{
			uint8_t dummy = 0xAA;
			auto res = quotaFragmenter.reassembleFragment(spammerClient, id, 0, 4, 100, &dummy, 1, 1.0);
			CHECK(res.isOk());
		}

		// 17th pending assembly must be rejected with quota exceeded
		uint8_t dummy = 0xAA;
		auto quotaRes = quotaFragmenter.reassembleFragment(spammerClient, 17, 0, 4, 100, &dummy, 1, 1.0);
		CHECK(!quotaRes.isOk());

		// Reassembled size > 32768 must be rejected
		auto hugeRes = quotaFragmenter.reassembleFragment(spammerClient, 99, 0, 30, 40000, &dummy, 1, 1.0);
		CHECK(!hugeRes.isOk());
	}
}

TEST_CASE("Milestone 5.1: Versioned BitStream Serialization, Sequence/Ack & MTU Fragmentation")
{
	// 1. Primitive bitstream serialization round-trip
	checkPrimitiveBitstreamSerializationRoundTrip();

	// 2. Quantized ranged float round-trip
	checkQuantizedRangedFloatRoundTrip();

	// 3. Vector3 and Smallest-Three 48-bit Quaternion compression
	checkVector3SmallestThreeBitQuaternionCompression();

	// 4. NetPacketHeader Sequence / Ack
	checkNetPacketHeaderSequenceAck();

	// 5. MTU Fragmentation and Out-of-Order Reassembly
	checkMTUFragmentationOutOrderReassembly();
}

namespace
{
	// 1. 4-Way Stateless Cookie Handshake
	void checkWayStatelessCookieHandshake()
	{
		std::array<uint8_t, 32> serverSecret{};
		for (size_t i = 0; i < 32; ++i) serverSecret[i] = static_cast<uint8_t>(i ^ 0xA5);

		HandshakeManager server(serverSecret);
		HandshakeManager client;

		uint64_t clientEndpointId = 0x7F00000104D2ULL; // 127.0.0.1:1234
		uint32_t tNowSec = 1000;

		// Step 1: ClientHello
		auto hello = client.createClientHello();

		// Step 2: ServerChallenge with stateless keyed cookie
		auto challenge = server.handleClientHello(hello, clientEndpointId, tNowSec);

		// Step 3: ClientAuthRequest
		std::string identity = "PlayerAuthUUID_9876";
		auto authReq = client.createAuthRequest(challenge, identity);

		// Step 4: Server verifies cookie and produces session key
		auto authRes = server.handleAuthRequest(authReq, clientEndpointId, tNowSec + 2);
		REQUIRE(authRes.isOk());
		auto [respMsg, serverSessionKey] = authRes.value();
		CHECK(respMsg.success);
		CHECK(respMsg.assignedClientId >= 1000);

		// Client derives session key from the server's ephemeral public key and its own private key
		auto clientSessionKey = client.deriveClientSessionKey(authReq, respMsg);
		REQUIRE(clientSessionKey.isOk());
		CHECK(clientSessionKey.value() == serverSessionKey);

		// Verify forged cookie is rejected
		auto forgedReq = authReq;
		forgedReq.cookie[0] ^= 0x77;
		auto forgedRes = server.handleAuthRequest(forgedReq, clientEndpointId, tNowSec + 2);
		CHECK(!forgedRes.isOk());

		// Verify expired cookie (> 10s) is rejected
		auto expiredRes = server.handleAuthRequest(authReq, clientEndpointId, tNowSec + 15, 10);
		CHECK(!expiredRes.isOk());
	}

	// 2. RFC 8439 ChaCha20 and Poly1305 Standard Test Vectors
	void checkRFCChaCha20Poly1305StandardTestVectors()
	{
		// Poly1305 Test Vector (RFC 8439 Section 2.5.2)
		uint8_t polyKey[32] = {0x85, 0xd6, 0xbe, 0x78, 0x57, 0x55, 0x6d, 0x33, 0x7f, 0x44, 0x52, 0xfe, 0x42, 0xd5, 0x06,
			0xa8, 0x01, 0x03, 0x80, 0x8a, 0xfb, 0x0d, 0xb2, 0xfd, 0x4a, 0xbf, 0xf6, 0xaf, 0x41, 0x49, 0xf5, 0x1b};
		const char* polyMsg = "Cryptographic Forum Research Group";
		uint8_t expectedTag[16] = {0xa8, 0x06, 0x1d, 0xc1, 0x30, 0x51, 0x36, 0xc6, 0xc2, 0x2b, 0x8b, 0xaf, 0x0c, 0x01,
			0x27, 0xa9};
		uint8_t computedTag[16] = {0};
		PacketCipherAEAD::poly1305(polyKey, reinterpret_cast<const uint8_t*>(polyMsg), std::strlen(polyMsg),
			computedTag);
		CHECK(std::memcmp(computedTag, expectedTag, 16) == 0);

		// ChaCha20 stream cipher round-trip
		uint8_t chachaKey[32] = {0};
		uint8_t nonce[12] = {0};
		const char* plaintext = "DarkFire authoritative networked physics and prediction engine.";
		size_t ptLen = std::strlen(plaintext);
		std::vector<uint8_t> cipher(ptLen);
		std::vector<uint8_t> decrypted(ptLen);

		PacketCipherAEAD::chacha20(chachaKey, 1, nonce, reinterpret_cast<const uint8_t*>(plaintext), cipher.data(),
			ptLen);
		PacketCipherAEAD::chacha20(chachaKey, 1, nonce, cipher.data(), decrypted.data(), ptLen);
		CHECK(std::memcmp(decrypted.data(), plaintext, ptLen) == 0);
	}

	// 3. AEAD Packet Protection & 1-Bit Corruption Tamper Resistance
	void checkAEADPacketProtectionBitCorruptionTamper()
	{
		SessionKey256 sessionKey;
		for (size_t i = 0; i < 32; ++i) sessionKey.key[i] = static_cast<uint8_t>((i * 13 + 7) & 0xFF);

		uint64_t sequenceNonce = 1042;
		std::vector<uint8_t> aad = {0xDF, 0x35, 0x01, 0x02, 0x00, 0x00, 0x04, 0x12};
		std::string payloadStr = "StateSnapshot:Position=(10.0, 2.5, -4.0),Velocity=(0, 0, 0)";
		std::vector<uint8_t> plaintext(payloadStr.begin(), payloadStr.end());

		std::vector<uint8_t> ciphertext;
		std::array<uint8_t, 16> tag{};
		PacketCipherAEAD::encrypt(sessionKey, sequenceNonce, aad.data(), aad.size(), plaintext.data(), plaintext.size(),
			ciphertext, tag);

		// Clean decrypt
		auto decRes = PacketCipherAEAD::decrypt(sessionKey, sequenceNonce, aad.data(), aad.size(), ciphertext.data(),
			ciphertext.size(), tag);
		REQUIRE(decRes.isOk());
		CHECK(decRes.value() == plaintext);

		// 1-Bit Flip in AAD header fails MAC verification
		auto corruptedAad = aad;
		corruptedAad[2] ^= 0x01;
		auto failAad = PacketCipherAEAD::decrypt(sessionKey, sequenceNonce, corruptedAad.data(), corruptedAad.size(),
			ciphertext.data(), ciphertext.size(), tag);
		CHECK(!failAad.isOk());

		// 1-Bit Flip in Ciphertext payload fails MAC verification
		auto corruptedCt = ciphertext;
		corruptedCt[corruptedCt.size() / 2] ^= 0x80;
		auto failCt = PacketCipherAEAD::decrypt(sessionKey, sequenceNonce, aad.data(), aad.size(), corruptedCt.data(),
			corruptedCt.size(), tag);
		CHECK(!failCt.isOk());

		// 1-Bit Flip in Tag fails MAC verification
		auto corruptedTag = tag;
		corruptedTag[7] ^= 0x04;
		auto failTag = PacketCipherAEAD::decrypt(sessionKey, sequenceNonce, aad.data(), aad.size(), ciphertext.data(),
			ciphertext.size(), corruptedTag);
		CHECK(!failTag.isOk());
	}

	// 4. 64-Packet Sliding-Window Anti-Replay Filter
	void checkPacketSlidingWindowAntiReplayFilter()
	{
		ReplayWindow window;

		// Initial sequential packets
		CHECK(window.checkSequence(1));
		window.updateWindow(1);
		CHECK(window.checkSequence(2));
		window.updateWindow(2);
		CHECK(window.checkSequence(3));
		window.updateWindow(3);

		// Replay of sequence 2 must be rejected
		CHECK(!window.checkSequence(2));
		CHECK(!window.checkSequence(1));

		// Advance to sequence 60
		CHECK(window.checkSequence(60));
		window.updateWindow(60);

		// Out-of-order sequence 10 is within 64-window (60 - 10 = 50 < 64) -> accepted
		CHECK(window.checkSequence(10));
		window.updateWindow(10);
		// Duplicate of 10 -> rejected
		CHECK(!window.checkSequence(10));

		// Advance to sequence 100
		CHECK(window.checkSequence(100));
		window.updateWindow(100);

		// Sequence 35 is now outside 64-window (100 - 35 = 65 >= 64) -> rejected
		CHECK(!window.checkSequence(35));
		CHECK(!window.checkSequence(20));

		// Sequence 70 is inside 64-window (100 - 70 = 30 < 64) -> accepted
		CHECK(window.checkSequence(70));
		window.updateWindow(70);
		CHECK(!window.checkSequence(70));
	}

	// 5. 1000-Packet Malformed Fuzzing (Zero Crashes & Overreads)
	void checkPacketMalformedFuzzingZeroCrashesOverreads()
	{
		std::mt19937 rng(0x1337BEEF);
		std::uniform_int_distribution<size_t> lenDist(0, 512);
		std::uniform_int_distribution<uint32_t> byteDist(0, 255);

		PacketFragmenter fragmenter;
		ClientAbuseGuard abuseGuard;

		for (int iteration = 0; iteration < 1000; ++iteration)
		{
			size_t bufLen = lenDist(rng);
			std::vector<uint8_t> fuzzedBuffer(bufLen);
			for (size_t b = 0; b < bufLen; ++b)
			{
				fuzzedBuffer[b] = static_cast<uint8_t>(byteDist(rng));
			}

			// Fuzz NetBitReader
			NetBitReader reader(fuzzedBuffer.data(), fuzzedBuffer.size());
			(void)reader.readBool();
			(void)reader.readUInt8();
			(void)reader.readUInt16();
			(void)reader.readUInt32();
			(void)reader.readUInt64();
			(void)reader.readFloat();
			(void)reader.readQuantizedFloat(-50.0f, 50.0f, 10);
			(void)reader.readVector3();
			(void)reader.readQuaternion();
			(void)reader.readString(128);

			// Fuzz PacketFragmenter reassemble
			if (bufLen >= 8)
			{
				uint16_t fragId = static_cast<uint16_t>(fuzzedBuffer[0] | (fuzzedBuffer[1] << 8));
				uint8_t fIdx = fuzzedBuffer[2];
				uint8_t fCount = fuzzedBuffer[3];
				uint16_t totalSize = static_cast<uint16_t>(fuzzedBuffer[4] | (fuzzedBuffer[5] << 8));
				(void)fragmenter.reassembleFragment(999, fragId, fIdx, fCount, totalSize, fuzzedBuffer.data() + 6,
					bufLen - 6, 100.0);
			}

			// Fuzz ClientAbuseGuard input validation with random / NaN / Inf floats
			PlayerInputCommand cmd;
			if ((iteration % 5) == 0)
			{
				// Inject NaN/Inf
				cmd.moveInput.x = std::numeric_limits<float>::quiet_NaN();
			}
			else if ((iteration % 7) == 0)
			{
				cmd.clientTimestamp = std::numeric_limits<double>::infinity();
			}
			else
			{
				cmd.moveInput = Vector3(2.5f, -3.0f, 0.5f);
				cmd.viewRotation = Quaternion(0.0f, 0.0f, 0.0f, 1.0f);
				cmd.clientTimestamp = 10.0;
			}

			auto valRes = abuseGuard.validateClientInput(cmd, 10.0, true);
			if ((iteration % 5) == 0 || (iteration % 7) == 0)
			{
				CHECK(!valRes.isOk());
			}
			else
			{
				// Valid input should be clamped
				if (valRes.isOk())
				{
					CHECK(cmd.moveInput.x <= 1.0f);
					CHECK(cmd.moveInput.x >= -1.0f);
					CHECK(cmd.moveInput.y <= 1.0f);
					CHECK(cmd.moveInput.y >= -1.0f);
				}
			}
		}
	}
}

TEST_CASE("Milestone 5.2: 4-Way Handshake, ChaCha20-Poly1305 AEAD, Anti-Replay & 1000-Packet Malformed Fuzzing")
{
	// 1. 4-Way Stateless Cookie Handshake
	checkWayStatelessCookieHandshake();

	// 2. RFC 8439 ChaCha20 and Poly1305 Standard Test Vectors
	checkRFCChaCha20Poly1305StandardTestVectors();

	// 3. AEAD Packet Protection & 1-Bit Corruption Tamper Resistance
	checkAEADPacketProtectionBitCorruptionTamper();

	// 4. 64-Packet Sliding-Window Anti-Replay Filter
	checkPacketSlidingWindowAntiReplayFilter();

	// 5. 1000-Packet Malformed Fuzzing (Zero Crashes & Overreads)
	checkPacketMalformedFuzzingZeroCrashesOverreads();
}
