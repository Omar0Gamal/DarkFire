#include "Engine/Network/NetworkProtocol.h"
#include <algorithm>
#include <vector>
#include <optional>
#include <string>

namespace Core::Network
{
	// -------------------------------------------------------------------------
	// NetPacketHeader
	// -------------------------------------------------------------------------
	void NetPacketHeader::serialize(NetBitWriter& writer) const
	{
		writer.writeUInt16(protocolMagic);
		writer.writeUInt16(protocolVersion);
		writer.writeUInt8(static_cast<uint8_t>(channel));
		writer.writeUInt8(flags);
		writer.writeUInt32(sequence);
		writer.writeUInt32(ack);
		writer.writeUInt32(ackBitfield);
	}

	Core::Result<NetPacketHeader, std::string> NetPacketHeader::deserialize(NetBitReader& reader)
	{
		NetPacketHeader h;
		auto magicRes = reader.readUInt16();
		if (!magicRes.isOk())
		{
			return Core::Result<NetPacketHeader, std::string>::error("Failed to read header magic");
		}
		h.protocolMagic = magicRes.value();
		if (h.protocolMagic != 0xDF35)
		{
			return Core::Result<NetPacketHeader, std::string>::error("Invalid protocol magic");
		}

		auto verRes = reader.readUInt16();
		if (!verRes.isOk())
		{
			return Core::Result<NetPacketHeader, std::string>::error("Failed to read header version");
		}
		h.protocolVersion = verRes.value();
		if (h.protocolVersion != kNetworkProtocolVersion)
		{
			return Core::Result<NetPacketHeader, std::string>::error("Protocol version mismatch");
		}

		auto chanRes = reader.readUInt8();
		if (!chanRes.isOk())
		{
			return Core::Result<NetPacketHeader, std::string>::error("Failed to read channel");
		}
		h.channel = static_cast<NetChannel>(chanRes.value());

		auto flagsRes = reader.readUInt8();
		if (!flagsRes.isOk())
		{
			return Core::Result<NetPacketHeader, std::string>::error("Failed to read flags");
		}
		h.flags = flagsRes.value();

		auto seqRes = reader.readUInt32();
		if (!seqRes.isOk())
		{
			return Core::Result<NetPacketHeader, std::string>::error("Failed to read sequence");
		}
		h.sequence = seqRes.value();

		auto ackRes = reader.readUInt32();
		if (!ackRes.isOk())
		{
			return Core::Result<NetPacketHeader, std::string>::error("Failed to read ack");
		}
		h.ack = ackRes.value();

		auto ackBfRes = reader.readUInt32();
		if (!ackBfRes.isOk())
		{
			return Core::Result<NetPacketHeader, std::string>::error("Failed to read ack bitfield");
		}
		h.ackBitfield = ackBfRes.value();

		return Core::Result<NetPacketHeader, std::string>::ok(h);
	}

	// -------------------------------------------------------------------------
	// PacketFragmenter
	// -------------------------------------------------------------------------
	std::vector<std::vector<uint8_t>> PacketFragmenter::fragmentPayload(uint16_t fragmentId, const uint8_t* payload,
		size_t payloadSize, size_t maxPacketSize)
	{
		std::vector<std::vector<uint8_t>> fragments;
		if (!payload || payloadSize == 0)
		{
			return fragments;
		}

		if (payloadSize > kMaxReassembledSize)
		{
			return fragments;
		}

		size_t cappedMTU = std::min(maxPacketSize, kMaxPacketMTU);
		// 8 bytes overhead for fragment header: id(2), index(1), count(1), totalSize(2), fragSize(2)
		if (cappedMTU <= 8)
		{
			return fragments;
		}

		size_t maxChunk = cappedMTU - 8;
		size_t count = (payloadSize + maxChunk - 1) / maxChunk;
		if (count == 0 || count > kMaxFragmentsPerPacket)
		{
			return fragments;
		}

		fragments.reserve(count);
		for (size_t i = 0; i < count; ++i)
		{
			size_t offset = i * maxChunk;
			size_t chunkBytes = std::min(maxChunk, payloadSize - offset);

			NetBitWriter writer(cappedMTU);
			writer.writeUInt16(fragmentId);
			writer.writeUInt8(static_cast<uint8_t>(i));
			writer.writeUInt8(static_cast<uint8_t>(count));
			writer.writeUInt16(static_cast<uint16_t>(payloadSize));
			writer.writeUInt16(static_cast<uint16_t>(chunkBytes));
			writer.writeBytes(payload + offset, chunkBytes);

			fragments.push_back(writer.copyBytes());
		}

		return fragments;
	}

	Core::Result<std::optional<std::vector<uint8_t>>, std::string> PacketFragmenter::reassembleFragment(
		uint64_t clientId, uint16_t fragmentId, uint8_t fragmentIndex, uint8_t fragmentCount, uint16_t totalPayloadSize,
		const uint8_t* fragmentData, size_t fragmentSize, double currentTimeSec)
	{
		if (fragmentCount == 0 || fragmentCount > kMaxFragmentsPerPacket || fragmentIndex >= fragmentCount)
		{
			return Core::Result<std::optional<std::vector<uint8_t>>, std::string>::error(
				"Invalid fragment index or count");
		}

		if (totalPayloadSize == 0 || totalPayloadSize > kMaxReassembledSize)
		{
			return Core::Result<std::optional<std::vector<uint8_t>>, std::string>::error(
				"Total payload size exceeds bounds");
		}

		if (fragmentSize > totalPayloadSize)
		{
			return Core::Result<std::optional<std::vector<uint8_t>>, std::string>::error(
				"Fragment size exceeds total payload size");
		}

		PendingAssembly* assembly = nullptr;
		for (auto& pending : m_pendingAssemblies)
		{
			if (pending.clientId == clientId && pending.fragmentId == fragmentId)
			{
				assembly = &pending;
				break;
			}
		}

		if (!assembly)
		{
			size_t clientPending = getPendingAssemblyCount(clientId);
			if (clientPending >= kMaxPendingAssemblies)
			{
				return Core::Result<std::optional<std::vector<uint8_t>>, std::string>::error(
					"Client assembly quota exceeded");
			}

			PendingAssembly newAss;
			newAss.clientId = clientId;
			newAss.fragmentId = fragmentId;
			newAss.fragmentCount = fragmentCount;
			newAss.totalPayloadSize = totalPayloadSize;
			newAss.receivedCount = 0;
			newAss.startTimeSec = currentTimeSec;
			newAss.fragments.resize(fragmentCount);

			m_pendingAssemblies.push_back(std::move(newAss));
			assembly = &m_pendingAssemblies.back();
		}

		if (assembly->totalPayloadSize != totalPayloadSize || assembly->fragmentCount != fragmentCount)
		{
			return Core::Result<std::optional<std::vector<uint8_t>>, std::string>::error(
				"Fragment assembly parameter mismatch");
		}

		if (!assembly->fragments[fragmentIndex].received)
		{
			assembly->fragments[fragmentIndex].received = true;
			assembly->fragments[fragmentIndex].data.assign(fragmentData, fragmentData + fragmentSize);
			++assembly->receivedCount;
		}

		if (assembly->receivedCount == assembly->fragmentCount)
		{
			std::vector<uint8_t> reassembled;
			reassembled.reserve(assembly->totalPayloadSize);

			for (uint8_t i = 0; i < assembly->fragmentCount; ++i)
			{
				const auto& chunk = assembly->fragments[i].data;
				reassembled.insert(reassembled.end(), chunk.begin(), chunk.end());
			}

			if (reassembled.size() != assembly->totalPayloadSize)
			{
				resetClient(clientId);
				return Core::Result<std::optional<std::vector<uint8_t>>, std::string>::error(
					"Reassembled payload size mismatch");
			}

			for (auto it = m_pendingAssemblies.begin(); it != m_pendingAssemblies.end(); ++it)
			{
				if (it->clientId == clientId && it->fragmentId == fragmentId)
				{
					m_pendingAssemblies.erase(it);
					break;
				}
			}

			return Core::Result<std::optional<std::vector<uint8_t>>, std::string>::ok(std::move(reassembled));
		}

		return Core::Result<std::optional<std::vector<uint8_t>>, std::string>::ok(std::nullopt);
	}

	void PacketFragmenter::purgeStaleAssemblies(double currentTimeSec, double maxAgeSec)
	{
		for (auto it = m_pendingAssemblies.begin(); it != m_pendingAssemblies.end();)
		{
			if (currentTimeSec - it->startTimeSec > maxAgeSec)
			{
				it = m_pendingAssemblies.erase(it);
			}
			else
			{
				++it;
			}
		}
	}

	void PacketFragmenter::resetClient(uint64_t clientId)
	{
		for (auto it = m_pendingAssemblies.begin(); it != m_pendingAssemblies.end();)
		{
			if (it->clientId == clientId)
			{
				it = m_pendingAssemblies.erase(it);
			}
			else
			{
				++it;
			}
		}
	}

	size_t PacketFragmenter::getPendingAssemblyCount(uint64_t clientId) const
	{
		size_t count = 0;
		for (const auto& a : m_pendingAssemblies)
		{
			if (a.clientId == clientId)
			{
				++count;
			}
		}
		return count;
	}
}
