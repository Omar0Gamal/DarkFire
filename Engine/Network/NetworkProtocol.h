#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Result.h"
#include "Engine/Core/Math/Math.h"
#include <cstdint>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>
#include <array>
#include <optional>
#include <utility>

namespace df::net
{
	static constexpr uint16_t kNetworkProtocolVersion = 1;
	static constexpr size_t kMaxPacketMTU = 1200;
	static constexpr size_t kMaxReassembledSize = 32768;
	static constexpr size_t kMaxPendingAssemblies = 16;
	static constexpr uint8_t kMaxFragmentsPerPacket = 32;

	enum class NetChannel : uint8_t
	{
		UnreliableSequenced = 0,
		ReliableOrdered = 1
	};

	enum class NetPacketFlags : uint8_t
	{
		None = 0,
		Fragmented = 1 << 0,
		Encrypted = 1 << 1,
		Handshake = 1 << 2
	};

	inline NetPacketFlags operator|(NetPacketFlags a, NetPacketFlags b) noexcept
	{
		return static_cast<NetPacketFlags>(static_cast<uint8_t>(a) | static_cast<uint8_t>(b));
	}

	inline NetPacketFlags operator&(NetPacketFlags a, NetPacketFlags b) noexcept
	{
		return static_cast<NetPacketFlags>(static_cast<uint8_t>(a) & static_cast<uint8_t>(b));
	}

	class DF_API NetBitWriter
	{
	public:
		NetBitWriter();
		explicit NetBitWriter(size_t initialByteCapacity);

		void writeBits(uint64_t value, uint32_t numBits);
		void writeBytes(const void* data, size_t numBytes);
		void writeString(std::string_view str, uint32_t maxLen = 256);

		void writeBool(bool value) { writeBits(value ? 1ULL : 0ULL, 1); }
		void writeUInt8(uint8_t value) { writeBits(value, 8); }
		void writeUInt16(uint16_t value) { writeBits(value, 16); }
		void writeUInt32(uint32_t value) { writeBits(value, 32); }
		void writeUInt64(uint64_t value) { writeBits(value, 64); }
		void writeInt8(int8_t value) { writeBits(static_cast<uint8_t>(value), 8); }
		void writeInt16(int16_t value) { writeBits(static_cast<uint16_t>(value), 16); }
		void writeInt32(int32_t value) { writeBits(static_cast<uint32_t>(value), 32); }
		void writeInt64(int64_t value) { writeBits(static_cast<uint64_t>(value), 64); }
		void writeFloat(float value);
		void writeQuantizedFloat(float val, float minVal, float maxVal, uint32_t numBits);
		void writeVector3(const Vector3& vec);
		void writeQuantizedVector3(const Vector3& vec, float minVal, float maxVal, uint32_t numBits);
		void writeQuaternion(const Quaternion& q);

		void flushBits();

		const uint8_t* getData() const noexcept { return m_buffer.data(); }
		size_t getByteSize() const noexcept { return (m_bitPosition + 7) / 8; }
		size_t getBitPosition() const noexcept { return m_bitPosition; }
		const std::vector<uint8_t>& getBuffer() const noexcept { return m_buffer; }
		std::vector<uint8_t> copyBytes() const;
		void clear();

	private:
		std::vector<uint8_t> m_buffer;
		size_t m_bitPosition = 0;
	};

	class DF_API NetBitReader
	{
	public:
		NetBitReader(const uint8_t* data, size_t numBytes);
		explicit NetBitReader(const std::vector<uint8_t>& buffer);

		bool hasError() const noexcept { return m_hasError; }
		size_t getRemainingBits() const noexcept;
		size_t getBitPosition() const noexcept { return m_bitPosition; }
		size_t getTotalBits() const noexcept { return m_totalBits; }

		df::Result<uint64_t, std::string> readBits(uint32_t numBits);
		df::Result<bool, std::string> readBool();
		df::Result<uint8_t, std::string> readUInt8();
		df::Result<uint16_t, std::string> readUInt16();
		df::Result<uint32_t, std::string> readUInt32();
		df::Result<uint64_t, std::string> readUInt64();
		df::Result<int8_t, std::string> readInt8();
		df::Result<int16_t, std::string> readInt16();
		df::Result<int32_t, std::string> readInt32();
		df::Result<int64_t, std::string> readInt64();
		df::Result<float, std::string> readFloat();
		df::Result<float, std::string> readQuantizedFloat(float minVal, float maxVal, uint32_t numBits);
		df::Result<Vector3, std::string> readVector3();
		df::Result<Vector3, std::string> readQuantizedVector3(float minVal, float maxVal, uint32_t numBits);
		df::Result<Quaternion, std::string> readQuaternion();
		df::Result<std::string, std::string> readString(uint32_t maxAllowedLen = 256);
		df::Result<std::vector<uint8_t>, std::string> readBytes(size_t numBytes);
		bool readBytes(void* outDest, size_t numBytes);

		void alignToByte();

	private:
		const uint8_t* m_data = nullptr;
		size_t m_totalBits = 0;
		size_t m_bitPosition = 0;
		bool m_hasError = false;
	};

	struct DF_API NetPacketHeader
	{
		uint16_t protocolMagic = 0xDF35;
		uint16_t protocolVersion = kNetworkProtocolVersion;
		NetChannel channel = NetChannel::UnreliableSequenced;
		uint8_t flags = 0;
		uint32_t sequence = 0;
		uint32_t ack = 0;
		uint32_t ackBitfield = 0;

		void serialize(NetBitWriter& writer) const;
		static df::Result<NetPacketHeader, std::string> deserialize(NetBitReader& reader);
	};

	class DF_API PacketFragmenter
	{
	public:
		struct FragmentHeader
		{
			uint16_t fragmentId = 0;
			uint8_t fragmentIndex = 0;
			uint8_t fragmentCount = 0;
			uint16_t totalPayloadSize = 0;
			uint16_t fragmentPayloadSize = 0;
		};

		static std::vector<std::vector<uint8_t>> fragmentPayload(uint16_t fragmentId, const uint8_t* payload,
			size_t payloadSize, size_t maxPacketSize = kMaxPacketMTU);

		df::Result<std::optional<std::vector<uint8_t>>, std::string> reassembleFragment(uint64_t clientId,
			uint16_t fragmentId, uint8_t fragmentIndex, uint8_t fragmentCount, uint16_t totalPayloadSize,
			const uint8_t* fragmentData, size_t fragmentSize, double currentTimeSec);

		void purgeStaleAssemblies(double currentTimeSec, double maxAgeSec = 5.0);
		void resetClient(uint64_t clientId);
		size_t getPendingAssemblyCount(uint64_t clientId) const;

	private:
		struct FragmentSlot
		{
			bool received = false;
			std::vector<uint8_t> data;
		};

		struct PendingAssembly
		{
			uint64_t clientId = 0;
			uint16_t fragmentId = 0;
			uint8_t fragmentCount = 0;
			uint16_t totalPayloadSize = 0;
			uint8_t receivedCount = 0;
			double startTimeSec = 0.0;
			std::vector<FragmentSlot> fragments;
		};

		std::vector<PendingAssembly> m_pendingAssemblies;
	};

	struct DF_API SessionKey256
	{
		std::array<uint8_t, 32> key{};

		bool operator==(const SessionKey256& other) const noexcept { return key == other.key; }

		bool operator!=(const SessionKey256& other) const noexcept { return !(*this == other); }
	};

	class DF_API PacketCipherAEAD
	{
	public:
		static constexpr size_t kKeyBytes = 32;
		static constexpr size_t kTagBytes = 16;
		static constexpr size_t kNonceBytes = 12;

		static void encrypt(const SessionKey256& sessionKey, uint64_t sequenceNonce, const uint8_t* aad, size_t aadLen,
			const uint8_t* plaintext, size_t plaintextLen, std::vector<uint8_t>& outCiphertext,
			std::array<uint8_t, kTagBytes>& outTag);

		static bool decrypt(const SessionKey256& sessionKey, uint64_t sequenceNonce, const uint8_t* aad, size_t aadLen,
			const uint8_t* ciphertext, size_t ciphertextLen, const std::array<uint8_t, kTagBytes>& tag,
			std::vector<uint8_t>& outPlaintext);

		static df::Result<std::vector<uint8_t>, std::string> decrypt(const SessionKey256& sessionKey,
			uint64_t sequenceNonce, const uint8_t* aad, size_t aadLen, const uint8_t* ciphertext, size_t ciphertextLen,
			const std::array<uint8_t, kTagBytes>& tag);

		static void chacha20(const uint8_t key[32], uint32_t counter, const uint8_t nonce[12], const uint8_t* in,
			uint8_t* out, size_t length);

		static void poly1305(const uint8_t key[32], const uint8_t* msg, size_t length, uint8_t tag[16]);

		static bool constantTimeEqual16(const uint8_t a[16], const uint8_t b[16]) noexcept;
	};

	class DF_API HandshakeManager
	{
	public:
		struct ClientHelloMsg
		{
			uint64_t clientNonce = 0;
		};

		struct ServerChallengeMsg
		{
			uint64_t clientNonce = 0;
			uint64_t serverNonce = 0;
			uint32_t timestampSec = 0;
			std::array<uint8_t, 16> cookie{};
		};

		struct ClientAuthRequestMsg
		{
			uint64_t clientNonce = 0;
			uint64_t serverNonce = 0;
			uint32_t timestampSec = 0;
			std::array<uint8_t, 16> cookie{};
			std::string clientPublicIdentity;
			std::array<uint8_t, 32> clientPublicKey{}; // client's ephemeral X25519 public key
		};

		struct ServerAuthResponseMsg
		{
			bool success = false;
			uint64_t assignedClientId = 0;
			uint32_t serverAck = 0;
			std::array<uint8_t, 32> serverPublicKey{}; // server's ephemeral X25519 public key
		};

		HandshakeManager();
		explicit HandshakeManager(const std::array<uint8_t, 32>& serverSecret);
		~HandshakeManager();
		HandshakeManager(const HandshakeManager&) = delete;
		HandshakeManager& operator=(const HandshakeManager&) = delete;
		HandshakeManager(HandshakeManager&& other) noexcept;
		HandshakeManager& operator=(HandshakeManager&& other) noexcept;

		ClientHelloMsg createClientHello();

		ServerChallengeMsg handleClientHello(const ClientHelloMsg& hello, uint64_t clientEndpointId,
			uint32_t currentTimestampSec);

		// Client side: generates this session's ephemeral X25519 key pair (kept until deriveClientSessionKey) and
		// puts its public half in the request.
		ClientAuthRequestMsg createAuthRequest(const ServerChallengeMsg& challenge, const std::string& publicIdentity);

		// Server side: verifies the cookie, then derives the session key from an ephemeral X25519 exchange with the
		// client's public key. The response carries the server's ephemeral public key.
		df::Result<std::pair<ServerAuthResponseMsg, SessionKey256>, std::string> handleAuthRequest(
			const ClientAuthRequestMsg& req, uint64_t clientEndpointId, uint32_t currentTimestampSec,
			uint32_t cookieMaxAgeSec = 10);

		// Client side: derives the same key from the server's public key and the private key made by
		// createAuthRequest. Everything sent on the wire is public, so an observer of the handshake (who lacks either
		// private key) cannot compute the key. Fails if this manager did not create the request.
		df::Result<SessionKey256, std::string> deriveClientSessionKey(const ClientAuthRequestMsg& req,
			const ServerAuthResponseMsg& resp);

	private:
		std::array<uint8_t, 16> generateCookie(uint64_t clientEndpointId, uint64_t clientNonce, uint64_t serverNonce,
			uint32_t timestampSec) const;

		std::array<uint8_t, 32> m_serverSecret{};
		uint64_t m_nextClientId = 1000;
		void* m_clientEphemeralKey = nullptr; // BCRYPT_KEY_HANDLE of the pending client key pair
	};

	class DF_API ReplayWindow
	{
	public:
		static constexpr uint64_t kWindowSize = 64;

		ReplayWindow() = default;

		bool checkSequence(uint64_t sequence) const noexcept;
		void updateWindow(uint64_t sequence) noexcept;
		void reset() noexcept;

		uint64_t getHighestSequence() const noexcept { return m_highestSequence; }
		uint64_t getWindowBitmask() const noexcept { return m_windowBitmask; }
		bool isInitialized() const noexcept { return m_initialized; }

	private:
		uint64_t m_highestSequence = 0;
		uint64_t m_windowBitmask = 0;
		bool m_initialized = false;
	};

	struct DF_API PlayerInputCommand
	{
		uint64_t tickIndex = 0;
		Vector3 moveInput = Vector3(0.0f, 0.0f, 0.0f);
		Quaternion viewRotation = Quaternion(0.0f, 0.0f, 0.0f, 1.0f);
		uint32_t actionButtons = 0;
		Vector3 clientClaimedPosition = Vector3(0.0f, 0.0f, 0.0f);
		double clientTimestamp = 0.0;
	};

	class DF_API ClientAbuseGuard
	{
	public:
		struct RateLimitConfig
		{
			double maxPacketsPerSec = 120.0;
			double maxBytesPerSec = 65536.0;
			double burstPackets = 60.0;
			double burstBytes = 32768.0;
			double maxClockDriftAheadSec = 2.0;
		};

		ClientAbuseGuard();
		explicit ClientAbuseGuard(const RateLimitConfig& cfg);

		bool checkAndConsumeRate(size_t packetBytes, double currentTimeSec);

		df::Result<void, std::string> validateClientInput(PlayerInputCommand& cmd, double currentServerTimeSec = 0.0,
			bool checkTimestamp = false);

		void reset();

	private:
		RateLimitConfig m_config;
		double m_packetTokens = 0.0;
		double m_byteTokens = 0.0;
		double m_lastReplenishTimeSec = 0.0;
	};
}
