#include "Editor/Commands/EntityCommands.h"
#include "Engine/Core/Serialization/SceneSerializer.h"

namespace df::editor
{
	static void collectSubtree(df::Entity root, std::vector<df::Entity>& outList)
	{
		if (!root.isValid()) return;
		outList.push_back(root);
		for (auto child : root.getChildren())
		{
			collectSubtree(child, outList);
		}
	}

	// -------------------------------------------------------------
	// CreateEntityCommand
	// -------------------------------------------------------------
	CreateEntityCommand::CreateEntityCommand(df::Scene* scene, df::Entity entity)
		: m_scene(scene)
		, m_uuid(entity.getUUID())
	{
		df::SceneSerializer serializer(m_scene);
		std::vector<df::Entity> subtree;
		collectSubtree(entity, subtree);
		m_snapshotJson = serializer.serializeEntities(subtree);
	}

	CreateEntityCommand::CreateEntityCommand(df::Scene* scene, df::UUID uuid, std::string snapshotJson)
		: m_scene(scene)
		, m_uuid(uuid)
		, m_snapshotJson(std::move(snapshotJson))
	{
	}

	void CreateEntityCommand::execute()
	{
		if (!m_scene) return;
		df::Entity existing = m_scene->findEntityByUUID(m_uuid);
		if (!existing.isValid())
		{
			df::SceneSerializer serializer(m_scene);
			serializer.deserializeEntities(m_snapshotJson, false, df::Vector3(0.0f, 0.0f, 0.0f));
		}
	}

	void CreateEntityCommand::undo()
	{
		if (!m_scene) return;
		df::Entity entity = m_scene->findEntityByUUID(m_uuid);
		if (entity.isValid())
		{
			entity.destroy();
		}
	}

	size_t CreateEntityCommand::getMemorySize() const
	{
		return sizeof(*this) + m_snapshotJson.capacity();
	}

	// -------------------------------------------------------------
	// DeleteEntityCommand
	// -------------------------------------------------------------
	DeleteEntityCommand::DeleteEntityCommand(df::Scene* scene, df::Entity entity)
		: m_scene(scene)
		, m_uuid(entity.getUUID())
	{
		df::SceneSerializer serializer(m_scene);
		std::vector<df::Entity> subtree;
		collectSubtree(entity, subtree);
		m_snapshotJson = serializer.serializeEntities(subtree);
	}

	void DeleteEntityCommand::execute()
	{
		if (!m_scene) return;
		df::Entity entity = m_scene->findEntityByUUID(m_uuid);
		if (entity.isValid())
		{
			entity.destroy();
		}
	}

	void DeleteEntityCommand::undo()
	{
		if (!m_scene) return;
		df::Entity existing = m_scene->findEntityByUUID(m_uuid);
		if (!existing.isValid())
		{
			df::SceneSerializer serializer(m_scene);
			serializer.deserializeEntities(m_snapshotJson, false, df::Vector3(0.0f, 0.0f, 0.0f));
		}
	}

	size_t DeleteEntityCommand::getMemorySize() const
	{
		return sizeof(*this) + m_snapshotJson.capacity();
	}

	// -------------------------------------------------------------
	// ModifyTransformCommand
	// -------------------------------------------------------------
	ModifyTransformCommand::ModifyTransformCommand(df::Scene* scene, df::UUID uuid,
		const df::TransformComponent& oldTransform, const df::TransformComponent& newTransform,
		bool isContinuousDrag)
		: m_scene(scene)
		, m_uuid(uuid)
		, m_oldTransform(oldTransform)
		, m_newTransform(newTransform)
		, m_isContinuousDrag(isContinuousDrag)
	{
	}

	void ModifyTransformCommand::execute()
	{
		if (!m_scene) return;
		df::Entity entity = m_scene->findEntityByUUID(m_uuid);
		if (entity.isValid())
		{
			auto& tc = entity.getTransform();
			tc = m_newTransform;
			m_scene->updateTransforms();
		}
	}

	void ModifyTransformCommand::undo()
	{
		if (!m_scene) return;
		df::Entity entity = m_scene->findEntityByUUID(m_uuid);
		if (entity.isValid())
		{
			auto& tc = entity.getTransform();
			tc = m_oldTransform;
			m_scene->updateTransforms();
		}
	}

	size_t ModifyTransformCommand::getMemorySize() const
	{
		return sizeof(*this);
	}

	bool ModifyTransformCommand::mergeWith(const ICommand& other)
	{
		const auto* otherCmd = dynamic_cast<const ModifyTransformCommand*>(&other);
		if (!otherCmd)
		{
			return false;
		}

		if (m_uuid == otherCmd->m_uuid && m_isContinuousDrag && otherCmd->m_isContinuousDrag)
		{
			m_newTransform = otherCmd->m_newTransform;
			return true;
		}

		return false;
	}

	// -------------------------------------------------------------
	// ReparentCommand
	// -------------------------------------------------------------
	ReparentCommand::ReparentCommand(df::Scene* scene, df::UUID entityUuid, df::UUID oldParentUuid,
		df::UUID newParentUuid)
		: m_scene(scene)
		, m_entityUuid(entityUuid)
		, m_oldParentUuid(oldParentUuid)
		, m_newParentUuid(newParentUuid)
	{
		if (m_scene)
		{
			df::Entity entity = m_scene->findEntityByUUID(m_entityUuid);
			if (entity.isValid())
			{
				m_oldTransform = entity.getTransform();
				df::Matrix worldMat = entity.getWorldMatrix();
				if (m_newParentUuid.value() != 0)
				{
					df::Entity newParent = m_scene->findEntityByUUID(m_newParentUuid);
					if (newParent.isValid())
					{
						df::Matrix parentWorldInv = newParent.getWorldMatrix().Invert();
						df::Matrix newLocal = worldMat * parentWorldInv;
						df::math::decomposeTRS(newLocal, m_newTransform.position, m_newTransform.rotation,
							m_newTransform.scale);
						df::Vector3 rads = m_newTransform.rotation.ToEuler();
						m_newTransform.eulerDegrees = df::Vector3(df::math::toDegrees(rads.x),
							df::math::toDegrees(rads.y), df::math::toDegrees(rads.z));
					}
					else
					{
						m_newTransform = m_oldTransform;
					}
				}
				else
				{
					df::math::decomposeTRS(worldMat, m_newTransform.position, m_newTransform.rotation,
						m_newTransform.scale);
					df::Vector3 rads = m_newTransform.rotation.ToEuler();
					m_newTransform.eulerDegrees = df::Vector3(df::math::toDegrees(rads.x),
						df::math::toDegrees(rads.y), df::math::toDegrees(rads.z));
				}
			}
		}
	}

	void ReparentCommand::execute()
	{
		if (!m_scene) return;
		df::Entity entity = m_scene->findEntityByUUID(m_entityUuid);
		if (!entity.isValid()) return;

		df::Entity newParent =
			(m_newParentUuid.value() != 0) ? m_scene->findEntityByUUID(m_newParentUuid) : df::Entity{};
		entity.setParent(newParent, false);
		entity.getTransform() = m_newTransform;
		m_scene->updateTransforms();
	}

	void ReparentCommand::undo()
	{
		if (!m_scene) return;
		df::Entity entity = m_scene->findEntityByUUID(m_entityUuid);
		if (!entity.isValid()) return;

		df::Entity oldParent =
			(m_oldParentUuid.value() != 0) ? m_scene->findEntityByUUID(m_oldParentUuid) : df::Entity{};
		entity.setParent(oldParent, false);
		entity.getTransform() = m_oldTransform;
		m_scene->updateTransforms();
	}

	size_t ReparentCommand::getMemorySize() const
	{
		return sizeof(*this);
	}

	// -------------------------------------------------------------
	// TransactionCommand
	// -------------------------------------------------------------
	TransactionCommand::TransactionCommand(std::string name)
		: m_name(std::move(name))
	{
	}

	void TransactionCommand::addCommand(std::unique_ptr<ICommand> command)
	{
		if (command)
		{
			m_commands.push_back(std::move(command));
		}
	}

	void TransactionCommand::execute()
	{
		for (auto& cmd : m_commands)
		{
			if (cmd)
			{
				cmd->execute();
			}
		}
	}

	void TransactionCommand::undo()
	{
		for (auto it = m_commands.rbegin(); it != m_commands.rend(); ++it)
		{
			if (*it)
			{
				(*it)->undo();
			}
		}
	}

	size_t TransactionCommand::getMemorySize() const
	{
		size_t total = sizeof(*this) + m_name.capacity() + m_commands.capacity() * sizeof(std::unique_ptr<ICommand>);
		for (const auto& cmd : m_commands)
		{
			if (cmd)
			{
				total += cmd->getMemorySize();
			}
		}
		return total;
	}

	// -------------------------------------------------------------
	// GroupEntitiesCommand
	// -------------------------------------------------------------
	GroupEntitiesCommand::GroupEntitiesCommand(df::Scene* scene, const std::vector<df::Entity>& entitiesToGroup,
		std::string groupName)
		: m_scene(scene)
		, m_entities(entitiesToGroup)
		, m_groupName(std::move(groupName))
	{
	}

	void GroupEntitiesCommand::execute()
	{
		if (!m_scene || m_entities.empty()) return;

		df::Vector3 centroid(0.0f, 0.0f, 0.0f);
		float validCount = 0.0f;
		for (const auto& e : m_entities)
		{
			if (e.isValid())
			{
				centroid += e.getTransform().position;
				validCount += 1.0f;
			}
		}
		if (validCount > 0.0f)
		{
			centroid /= validCount;
		}

		m_groupEntity = m_scene->createEntity(m_groupName);
		m_groupEntity.getTransform().position = centroid;

		m_previousParents.clear();
		m_previousTransforms.clear();
		m_previousParents.reserve(m_entities.size());
		m_previousTransforms.reserve(m_entities.size());

		for (auto& e : m_entities)
		{
			if (e.isValid())
			{
				m_previousParents.push_back(e.getParent());
				m_previousTransforms.push_back(e.getTransform());
				m_scene->reparent(e, m_groupEntity, true);
			}
		}
	}

	void GroupEntitiesCommand::undo()
	{
		if (!m_scene || !m_groupEntity.isValid()) return;

		for (size_t i = 0; i < m_entities.size(); ++i)
		{
			auto& e = m_entities[i];
			if (e.isValid() && i < m_previousParents.size() && i < m_previousTransforms.size())
			{
				m_scene->reparent(e, m_previousParents[i], false);
				e.getTransform() = m_previousTransforms[i];
			}
		}

		m_groupEntity.destroy();
		m_groupEntity = df::Entity{};
		m_previousParents.clear();
		m_previousTransforms.clear();
	}

	size_t GroupEntitiesCommand::getMemorySize() const
	{
		return sizeof(*this) + m_entities.capacity() * sizeof(df::Entity) +
			   m_previousParents.capacity() * sizeof(df::Entity) +
			   m_previousTransforms.capacity() * sizeof(df::TransformComponent) + m_groupName.capacity();
	}
}
