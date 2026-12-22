#include "Engine/Network/NetworkProtocol.h"
#include "Engine/Network/NetworkKeyExchange.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>
#include <array>
#include <string>

namespace df::net
{
	namespace
	{
		inline void store32Le(uint8_t* p, uint32_t val) noexcept
		{
			p[0] = static_cast<uint8_t>(val & 0xFF);
			p[1] = static_cast<uint8_t>((val >> 8) & 0xFF);
			p[2] = static_cast<uint8_t>((val >> 16) & 0xFF);
			p[3] = static_cast<uint8_t>((val >> 24) & 0xFF);
		}

		inline void store64Le(uint8_t* p, uint64_t val) noexcept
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

	}

	// -------------------------------------------------------------------------
	// HandshakeManager
	// -------------------------------------------------------------------------
	HandshakeManager::HandshakeManager()
	{
		for (size_t i = 0; i < m_serverSecret.size(); ++i)
		{
			m_serverSecret[i] = static_cast<uint8_t>((i * 79 + 17) & 0xFF);
		}
	}

	HandshakeManager::HandshakeManager(const std::array<uint8_t, 32>& serverSecret)
		: m_serverSecret(serverSecret)
	{
	}

	HandshakeManager::~HandshakeManager()
	{
		if (m_clientEphemeralKey)
		{
			detail::destroyX25519Key(m_clientEphemeralKey);
		}
	}

	HandshakeManager::HandshakeManager(HandshakeManager&& other) noexcept
		: m_serverSecret(other.m_serverSecret)
		, m_nextClientId(other.m_nextClientId)
		, m_clientEphemeralKey(std::exchange(other.m_clientEphemeralKey, nullptr))
	{
	}

	HandshakeManager& HandshakeManager::operator=(HandshakeManager&& other) noexcept
	{
		if (this != &other)
		{
			if (m_clientEphemeralKey)
			{
				detail::destroyX25519Key(m_clientEphemeralKey);
			}
			m_serverSecret = other.m_serverSecret;
			m_nextClientId = other.m_nextClientId;
			m_clientEphemeralKey = std::exchange(other.m_clientEphemeralKey, nullptr);
		}
		return *this;
	}

	HandshakeManager::ClientHelloMsg HandshakeManager::createClientHello()
	{
		static uint64_t counter = 1001;
		ClientHelloMsg msg;
		auto now = std::chrono::steady_clock::now().time_since_epoch();
		msg.clientNonce = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count()) ^
						  (++counter * 0x9E3779B97F4A7C15ULL);
		return msg;
	}

	std::array<uint8_t, 16> HandshakeManager::generateCookie(uint64_t clientEndpointId, uint64_t clientNonce,
		uint64_t serverNonce, uint32_t timestampSec) const
	{
		uint8_t cookieInput[28];
		store64Le(cookieInput, clientEndpointId);
		store64Le(cookieInput + 8, clientNonce);
		store64Le(cookieInput + 16, serverNonce);
		store32Le(cookieInput + 24, timestampSec);

		std::array<uint8_t, 16> cookieTag{};
		PacketCipherAEAD::poly1305(m_serverSecret.data(), cookieInput, sizeof(cookieInput), cookieTag.data());
		return cookieTag;
	}

	df::Result<SessionKey256, std::string> HandshakeManager::deriveClientSessionKey(const ClientAuthRequestMsg& req,
		const ServerAuthResponseMsg& resp)
	{
		using R = df::Result<SessionKey256, std::string>;
		if (!m_clientEphemeralKey)
		{
			return R::error("No pending client key pair (createAuthRequest was not called on this manager)");
		}
		std::array<uint8_t, 32> shared{};
		const bool agreed = detail::agreeX25519(m_clientEphemeralKey, resp.serverPublicKey, shared);
		// Ephemeral: one key pair per handshake.
		detail::destroyX25519Key(m_clientEphemeralKey);
		m_clientEphemeralKey = nullptr;
		SessionKey256 key;
		const bool derived = agreed && detail::deriveHandshakeKey(shared, req, resp.serverPublicKey, key);
		detail::secureZero(shared.data(), shared.size());
		if (!derived)
		{
			return R::error("X25519 key agreement failed");
		}
		return R::ok(key);
	}

	HandshakeManager::ServerChallengeMsg HandshakeManager::handleClientHello(const ClientHelloMsg& hello,
		uint64_t clientEndpointId, uint32_t currentTimestampSec)
	{
		static uint64_t serverCounter = 5001;
		ServerChallengeMsg challenge;
		challenge.clientNonce = hello.clientNonce;
		auto now = std::chrono::steady_clock::now().time_since_epoch();
		challenge.serverNonce =
			static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count()) ^
			(++serverCounter * 0x517CC1B727220A95ULL);
		challenge.timestampSec = currentTimestampSec;
		challenge.cookie =
			generateCookie(clientEndpointId, challenge.clientNonce, challenge.serverNonce, currentTimestampSec);
		return challenge;
	}

	HandshakeManager::ClientAuthRequestMsg HandshakeManager::createAuthRequest(const ServerChallengeMsg& challenge,
		const std::string& publicIdentity)
	{
		ClientAuthRequestMsg req;
		req.clientNonce = challenge.clientNonce;
		req.serverNonce = challenge.serverNonce;
		req.timestampSec = challenge.timestampSec;
		req.cookie = challenge.cookie;
		req.clientPublicIdentity = publicIdentity;

		if (m_clientEphemeralKey)
		{
			detail::destroyX25519Key(m_clientEphemeralKey);
			m_clientEphemeralKey = nullptr;
		}
		void* key = detail::generateX25519KeyPair();
		if (key && detail::exportX25519PublicKey(key, req.clientPublicKey))
		{
			m_clientEphemeralKey = key;
		}
		else if (key)
		{
			detail::destroyX25519Key(key);
		}
		return req;
	}

	df::Result<std::pair<HandshakeManager::ServerAuthResponseMsg, SessionKey256>, std::string>
	HandshakeManager::handleAuthRequest(const ClientAuthRequestMsg& req, uint64_t clientEndpointId,
		uint32_t currentTimestampSec, uint32_t cookieMaxAgeSec)
	{
		if (currentTimestampSec < req.timestampSec || (currentTimestampSec - req.timestampSec) > cookieMaxAgeSec)
		{
			return df::Result<std::pair<ServerAuthResponseMsg, SessionKey256>, std::string>::error(
				"Handshake cookie expired");
		}

		auto expectedCookie = generateCookie(clientEndpointId, req.clientNonce, req.serverNonce, req.timestampSec);
		if (!PacketCipherAEAD::constantTimeEqual16(expectedCookie.data(), req.cookie.data()))
		{
			return df::Result<std::pair<ServerAuthResponseMsg, SessionKey256>, std::string>::error(
				"Invalid or forged handshake cookie");
		}

		using R = df::Result<std::pair<ServerAuthResponseMsg, SessionKey256>, std::string>;
		ServerAuthResponseMsg resp;
		void* serverKey = detail::generateX25519KeyPair();
		if (!serverKey || !detail::exportX25519PublicKey(serverKey, resp.serverPublicKey))
		{
			if (serverKey) detail::destroyX25519Key(serverKey);
			return R::error("Could not create the server's ephemeral key pair");
		}
		std::array<uint8_t, 32> shared{};
		const bool agreed = detail::agreeX25519(serverKey, req.clientPublicKey, shared);
		detail::destroyX25519Key(serverKey);
		SessionKey256 sessionKey;
		const bool derived = agreed && detail::deriveHandshakeKey(shared, req, resp.serverPublicKey, sessionKey);
		detail::secureZero(shared.data(), shared.size());
		if (!derived)
		{
			return R::error("Invalid client public key");
		}

		resp.success = true;
		resp.assignedClientId = ++m_nextClientId;
		resp.serverAck = 1;

		return df::Result<std::pair<ServerAuthResponseMsg, SessionKey256>, std::string>::ok(
			std::make_pair(resp, sessionKey));
	}

	// -------------------------------------------------------------------------
	// ReplayWindow
	// -------------------------------------------------------------------------
	bool ReplayWindow::checkSequence(uint64_t sequence) const noexcept
	{
		if (!m_initialized)
		{
			return true;
		}

		if (sequence > m_highestSequence)
		{
			return true;
		}

		uint64_t diff = m_highestSequence - sequence;
		if (diff >= kWindowSize)
		{
			return false; // Packet too old
		}

		if ((m_windowBitmask & (1ULL << diff)) != 0)
		{
			return false; // Replay duplicate
		}

		return true;
	}

	void ReplayWindow::updateWindow(uint64_t sequence) noexcept
	{
		if (!m_initialized)
		{
			m_highestSequence = sequence;
			m_windowBitmask = 1ULL;
			m_initialized = true;
			return;
		}

		if (sequence > m_highestSequence)
		{
			uint64_t shift = sequence - m_highestSequence;
			if (shift >= kWindowSize)
			{
				m_windowBitmask = 1ULL;
			}
			else
			{
				m_windowBitmask = (m_windowBitmask << shift) | 1ULL;
			}
			m_highestSequence = sequence;
		}
		else
		{
			uint64_t diff = m_highestSequence - sequence;
			if (diff < kWindowSize)
			{
				m_windowBitmask |= (1ULL << diff);
			}
		}
	}

	void ReplayWindow::reset() noexcept
	{
		m_highestSequence = 0;
		m_windowBitmask = 0;
		m_initialized = false;
	}

	// -------------------------------------------------------------------------
	// ClientAbuseGuard
	// -------------------------------------------------------------------------
	ClientAbuseGuard::ClientAbuseGuard()
		: m_config(RateLimitConfig{})
		, m_packetTokens(m_config.burstPackets)
		, m_byteTokens(m_config.burstBytes)
		, m_lastReplenishTimeSec(0.0)
	{
	}

	ClientAbuseGuard::ClientAbuseGuard(const RateLimitConfig& cfg)
		: m_config(cfg)
		, m_packetTokens(cfg.burstPackets)
		, m_byteTokens(cfg.burstBytes)
		, m_lastReplenishTimeSec(0.0)
	{
	}

	bool ClientAbuseGuard::checkAndConsumeRate(size_t packetBytes, double currentTimeSec)
	{
		if (m_lastReplenishTimeSec <= 0.0)
		{
			m_lastReplenishTimeSec = currentTimeSec;
			m_packetTokens = m_config.burstPackets;
			m_byteTokens = m_config.burstBytes;
		}
		else
		{
			double elapsed = currentTimeSec - m_lastReplenishTimeSec;
			if (elapsed > 0.0)
			{
				m_packetTokens = std::min(m_config.burstPackets, m_packetTokens + elapsed * m_config.maxPacketsPerSec);
				m_byteTokens = std::min(m_config.burstBytes, m_byteTokens + elapsed * m_config.maxBytesPerSec);
				m_lastReplenishTimeSec = currentTimeSec;
			}
		}

		if (m_packetTokens < 1.0 || m_byteTokens < static_cast<double>(packetBytes))
		{
			return false;
		}

		m_packetTokens -= 1.0;
		m_byteTokens -= static_cast<double>(packetBytes);
		return true;
	}

	df::Result<void, std::string> ClientAbuseGuard::validateClientInput(PlayerInputCommand& cmd,
		double currentServerTimeSec, bool checkTimestamp)
	{
		auto isBadFloat = [](float val) noexcept { return std::isnan(val) || std::isinf(val); };

		if (isBadFloat(cmd.moveInput.x) || isBadFloat(cmd.moveInput.y) || isBadFloat(cmd.moveInput.z))
		{
			return df::Result<void, std::string>::error("Move input contains NaN or Inf");
		}

		if (isBadFloat(cmd.viewRotation.x) || isBadFloat(cmd.viewRotation.y) || isBadFloat(cmd.viewRotation.z) ||
			isBadFloat(cmd.viewRotation.w))
		{
			return df::Result<void, std::string>::error("View rotation contains NaN or Inf");
		}

		if (isBadFloat(cmd.clientClaimedPosition.x) || isBadFloat(cmd.clientClaimedPosition.y) ||
			isBadFloat(cmd.clientClaimedPosition.z))
		{
			return df::Result<void, std::string>::error("Claimed position contains NaN or Inf");
		}

		if (std::isnan(cmd.clientTimestamp) || std::isinf(cmd.clientTimestamp))
		{
			return df::Result<void, std::string>::error("Client timestamp is NaN or Inf");
		}

		// Clamp movement axes
		cmd.moveInput.x = std::clamp(cmd.moveInput.x, -1.0f, 1.0f);
		cmd.moveInput.y = std::clamp(cmd.moveInput.y, -1.0f, 1.0f);
		cmd.moveInput.z = std::clamp(cmd.moveInput.z, -1.0f, 1.0f);

		// Validate quaternion normalization
		float lenSq = cmd.viewRotation.x * cmd.viewRotation.x + cmd.viewRotation.y * cmd.viewRotation.y +
					  cmd.viewRotation.z * cmd.viewRotation.z + cmd.viewRotation.w * cmd.viewRotation.w;

		if (lenSq < 0.25f || lenSq > 4.0f)
		{
			return df::Result<void, std::string>::error("View rotation quaternion is not normalized");
		}
		cmd.viewRotation.Normalize();

		if (checkTimestamp)
		{
			if (cmd.clientTimestamp < 0.0)
			{
				return df::Result<void, std::string>::error("Negative client timestamp");
			}

			if (cmd.clientTimestamp > currentServerTimeSec + m_config.maxClockDriftAheadSec)
			{
				return df::Result<void, std::string>::error("Client timestamp excessively ahead of server authority");
			}
		}

		return df::Result<void, std::string>::ok();
	}

	void ClientAbuseGuard::reset()
	{
		m_packetTokens = m_config.burstPackets;
		m_byteTokens = m_config.burstBytes;
		m_lastReplenishTimeSec = 0.0;
	}
}
