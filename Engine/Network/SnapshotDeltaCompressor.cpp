#include "Engine/Network/NetworkPredictionAndReplication.h"
#include "Engine/Network/NetworkProtocol.h"
#include <cmath>
#include <vector>
#include <algorithm>

namespace Core::Network
{
	void SnapshotDeltaCompressor::compressEntity(NetBitWriter& writer, const EntityReplicationState& current,
		const EntityReplicationState* baseline)
	{
		writer.writeUInt64(current.entityUuid);

		EntityDirtyFlags flags = EntityDirtyFlags::None;
		if (!baseline)
		{
			flags = EntityDirtyFlags::PositionChanged | EntityDirtyFlags::RotationChanged |
					EntityDirtyFlags::VelocityChanged | EntityDirtyFlags::SleepStateChanged |
					EntityDirtyFlags::TeleportChanged;
		}
		else
		{
			if ((current.position - baseline->position).LengthSquared() > 0.00001f)
			{
				flags = flags | EntityDirtyFlags::PositionChanged;
			}
			if (std::abs(current.rotation.Dot(baseline->rotation)) < 0.9999f)
			{
				flags = flags | EntityDirtyFlags::RotationChanged;
			}
			if ((current.linearVelocity - baseline->linearVelocity).LengthSquared() > 0.00001f)
			{
				flags = flags | EntityDirtyFlags::VelocityChanged;
			}
			if (current.isSleeping != baseline->isSleeping)
			{
				flags = flags | EntityDirtyFlags::SleepStateChanged;
			}
			if (current.teleportGeneration != baseline->teleportGeneration)
			{
				flags = flags | EntityDirtyFlags::TeleportChanged;
			}
		}

		writer.writeUInt8(static_cast<uint8_t>(flags));

		if ((flags & EntityDirtyFlags::PositionChanged) != EntityDirtyFlags::None)
		{
			writer.writeVector3(current.position);
		}

		if ((flags & EntityDirtyFlags::RotationChanged) != EntityDirtyFlags::None)
		{
			writer.writeQuaternion(current.rotation);
		}

		if ((flags & EntityDirtyFlags::VelocityChanged) != EntityDirtyFlags::None)
		{
			writer.writeVector3(current.linearVelocity);
		}

		if ((flags & EntityDirtyFlags::SleepStateChanged) != EntityDirtyFlags::None)
		{
			writer.writeBool(current.isSleeping);
		}

		if ((flags & EntityDirtyFlags::TeleportChanged) != EntityDirtyFlags::None)
		{
			writer.writeUInt32(current.teleportGeneration);
		}
	}

	Core::Result<EntityReplicationState, std::string> SnapshotDeltaCompressor::decompressEntity(NetBitReader& reader,
		const EntityReplicationState* baseline)
	{
		auto uuidRes = reader.readUInt64();
		if (!uuidRes.isOk())
		{
			return Core::Result<EntityReplicationState, std::string>::error("Failed to read entity UUID");
		}

		auto flagsRes = reader.readUInt8();
		if (!flagsRes.isOk())
		{
			return Core::Result<EntityReplicationState, std::string>::error("Failed to read dirty flags");
		}

		EntityReplicationState state;
		if (baseline)
		{
			state = *baseline;
		}
		state.entityUuid = uuidRes.value();

		EntityDirtyFlags flags = static_cast<EntityDirtyFlags>(flagsRes.value());

		if ((flags & EntityDirtyFlags::PositionChanged) != EntityDirtyFlags::None)
		{
			auto posRes = reader.readVector3();
			if (!posRes.isOk())
			{
				return Core::Result<EntityReplicationState, std::string>::error("Failed to read decompressed position");
			}
			state.position = posRes.value();
		}

		if ((flags & EntityDirtyFlags::RotationChanged) != EntityDirtyFlags::None)
		{
			auto rotRes = reader.readQuaternion();
			if (!rotRes.isOk())
			{
				return Core::Result<EntityReplicationState, std::string>::error("Failed to read decompressed rotation");
			}
			state.rotation = rotRes.value();
		}

		if ((flags & EntityDirtyFlags::VelocityChanged) != EntityDirtyFlags::None)
		{
			auto velRes = reader.readVector3();
			if (!velRes.isOk())
			{
				return Core::Result<EntityReplicationState, std::string>::error("Failed to read decompressed velocity");
			}
			state.linearVelocity = velRes.value();
		}

		if ((flags & EntityDirtyFlags::SleepStateChanged) != EntityDirtyFlags::None)
		{
			auto sleepRes = reader.readBool();
			if (!sleepRes.isOk())
			{
				return Core::Result<EntityReplicationState, std::string>::error("Failed to read sleep state");
			}
			state.isSleeping = sleepRes.value();
		}

		if ((flags & EntityDirtyFlags::TeleportChanged) != EntityDirtyFlags::None)
		{
			auto teleRes = reader.readUInt32();
			if (!teleRes.isOk())
			{
				return Core::Result<EntityReplicationState, std::string>::error("Failed to read teleport generation");
			}
			state.teleportGeneration = teleRes.value();
		}

		return Core::Result<EntityReplicationState, std::string>::ok(state);
	}

	void SnapshotDeltaCompressor::compressWorldSnapshot(NetBitWriter& writer,
		const std::vector<EntityReplicationState>& currentEntities,
		const std::vector<EntityReplicationState>* baselineEntities)
	{
		writer.writeUInt32(static_cast<uint32_t>(currentEntities.size()));

		for (const auto& current : currentEntities)
		{
			const EntityReplicationState* baselinePtr = nullptr;
			if (baselineEntities)
			{
				for (const auto& base : *baselineEntities)
				{
					if (base.entityUuid == current.entityUuid)
					{
						baselinePtr = &base;
						break;
					}
				}
			}

			compressEntity(writer, current, baselinePtr);
		}
	}

	Core::Result<std::vector<EntityReplicationState>, std::string> SnapshotDeltaCompressor::decompressWorldSnapshot(
		NetBitReader& reader, const std::vector<EntityReplicationState>* baselineEntities)
	{
		auto countRes = reader.readUInt32();
		if (!countRes.isOk())
		{
			return Core::Result<std::vector<EntityReplicationState>, std::string>::error(
				"Failed to read world entity count");
		}

		uint32_t count = countRes.value();
		std::vector<EntityReplicationState> outEntities;
		outEntities.reserve(count);

		for (uint32_t i = 0; i < count; ++i)
		{
			auto uuidRes = reader.readUInt64();
			if (!uuidRes.isOk())
			{
				return Core::Result<std::vector<EntityReplicationState>, std::string>::error(
					"Failed to read UUID in decompressWorldSnapshot");
			}

			const EntityReplicationState* baselinePtr = nullptr;
			if (baselineEntities)
			{
				for (const auto& base : *baselineEntities)
				{
					if (base.entityUuid == uuidRes.value())
					{
						baselinePtr = &base;
						break;
					}
				}
			}

			auto flagsRes = reader.readUInt8();
			if (!flagsRes.isOk())
			{
				return Core::Result<std::vector<EntityReplicationState>, std::string>::error(
					"Failed to read flags in world snapshot");
			}

			EntityReplicationState state;
			if (baselinePtr)
			{
				state = *baselinePtr;
			}
			state.entityUuid = uuidRes.value();

			EntityDirtyFlags flags = static_cast<EntityDirtyFlags>(flagsRes.value());

			if ((flags & EntityDirtyFlags::PositionChanged) != EntityDirtyFlags::None)
			{
				auto posRes = reader.readVector3();
				if (!posRes.isOk())
				{
					return Core::Result<std::vector<EntityReplicationState>, std::string>::error(
						"Failed to read position in world snapshot");
				}
				state.position = posRes.value();
			}

			if ((flags & EntityDirtyFlags::RotationChanged) != EntityDirtyFlags::None)
			{
				auto rotRes = reader.readQuaternion();
				if (!rotRes.isOk())
				{
					return Core::Result<std::vector<EntityReplicationState>, std::string>::error(
						"Failed to read rotation in world snapshot");
				}
				state.rotation = rotRes.value();
			}

			if ((flags & EntityDirtyFlags::VelocityChanged) != EntityDirtyFlags::None)
			{
				auto velRes = reader.readVector3();
				if (!velRes.isOk())
				{
					return Core::Result<std::vector<EntityReplicationState>, std::string>::error(
						"Failed to read velocity in world snapshot");
				}
				state.linearVelocity = velRes.value();
			}

			if ((flags & EntityDirtyFlags::SleepStateChanged) != EntityDirtyFlags::None)
			{
				auto sleepRes = reader.readBool();
				if (!sleepRes.isOk())
				{
					return Core::Result<std::vector<EntityReplicationState>, std::string>::error(
						"Failed to read sleep state in world snapshot");
				}
				state.isSleeping = sleepRes.value();
			}

			if ((flags & EntityDirtyFlags::TeleportChanged) != EntityDirtyFlags::None)
			{
				auto teleRes = reader.readUInt32();
				if (!teleRes.isOk())
				{
					return Core::Result<std::vector<EntityReplicationState>, std::string>::error(
						"Failed to read teleport generation in world snapshot");
				}
				state.teleportGeneration = teleRes.value();
			}

			outEntities.push_back(state);
		}

		return Core::Result<std::vector<EntityReplicationState>, std::string>::ok(std::move(outEntities));
	}
}
