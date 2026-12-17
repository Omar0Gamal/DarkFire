#pragma once

#include "Editor/Commands/ICommand.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Entity.h"
#include "Engine/Core/Scene/UUID.h"
#include "Engine/Core/Scene/Components.h"
#include <string>
#include <vector>
#include <memory>

namespace df::editor
{
	class CreateEntityCommand : public ICommand
	{
	public:
		CreateEntityCommand(df::Scene* scene, df::Entity entity);
		CreateEntityCommand(df::Scene* scene, df::UUID uuid, std::string snapshotJson);

		void execute() override;
		void undo() override;
		size_t getMemorySize() const override;
		std::string_view getName() const override { return "Create Entity"; }

		df::UUID getEntityUUID() const noexcept { return m_uuid; }

	private:
		df::Scene* m_scene = nullptr;
		df::UUID m_uuid;
		std::string m_snapshotJson;
	};

	class DeleteEntityCommand : public ICommand
	{
	public:
		DeleteEntityCommand(df::Scene* scene, df::Entity entity);

		void execute() override;
		void undo() override;
		size_t getMemorySize() const override;
		std::string_view getName() const override { return "Delete Entity"; }

		df::UUID getEntityUUID() const noexcept { return m_uuid; }

	private:
		df::Scene* m_scene = nullptr;
		df::UUID m_uuid;
		std::string m_snapshotJson;
	};

	class ModifyTransformCommand : public ICommand
	{
	public:
		ModifyTransformCommand(df::Scene* scene, df::UUID uuid, const df::TransformComponent& oldTransform,
			const df::TransformComponent& newTransform, bool isContinuousDrag = false);

		void execute() override;
		void undo() override;
		size_t getMemorySize() const override;
		std::string_view getName() const override { return "Modify Transform"; }

		bool mergeWith(const ICommand& other) override;

	private:
		df::Scene* m_scene = nullptr;
		df::UUID m_uuid;
		df::TransformComponent m_oldTransform;
		df::TransformComponent m_newTransform;
		bool m_isContinuousDrag = false;
	};

	class ReparentCommand : public ICommand
	{
	public:
		ReparentCommand(df::Scene* scene, df::UUID entityUuid, df::UUID oldParentUuid, df::UUID newParentUuid);

		void execute() override;
		void undo() override;
		size_t getMemorySize() const override;
		std::string_view getName() const override { return "Reparent Entity"; }

	private:
		df::Scene* m_scene = nullptr;
		df::UUID m_entityUuid;
		df::UUID m_oldParentUuid;
		df::UUID m_newParentUuid;
		df::TransformComponent m_oldTransform;
		df::TransformComponent m_newTransform;
	};

	class TransactionCommand : public ICommand
	{
	public:
		explicit TransactionCommand(std::string name = "Compound Transaction");

		void addCommand(std::unique_ptr<ICommand> command);

		void execute() override;
		void undo() override;
		size_t getMemorySize() const override;
		std::string_view getName() const override { return m_name; }

		bool isEmpty() const noexcept { return m_commands.empty(); }

	private:
		std::string m_name;
		std::vector<std::unique_ptr<ICommand>> m_commands;
	};

	class GroupEntitiesCommand : public ICommand
	{
	public:
		GroupEntitiesCommand(df::Scene* scene, const std::vector<df::Entity>& entitiesToGroup,
			std::string groupName = "Group");

		void execute() override;
		void undo() override;
		size_t getMemorySize() const override;
		std::string_view getName() const override { return "Group Entities"; }

		df::Entity getGroupEntity() const noexcept { return m_groupEntity; }

	private:
		df::Scene* m_scene = nullptr;
		std::vector<df::Entity> m_entities;
		std::string m_groupName;
		df::Entity m_groupEntity{};
		std::vector<df::Entity> m_previousParents;
		std::vector<df::TransformComponent> m_previousTransforms;
	};
}
