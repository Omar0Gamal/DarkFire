#pragma once

#include "Engine/Core/Scene/Entity.h"
#include <vector>
#include <unordered_set>
#include <algorithm>

namespace Editor
{
	class SelectionContext
	{
	public:
		SelectionContext() = default;

		void select(Core::Entity entity, bool additive = false)
		{
			if (!entity.isValid())
			{
				if (!additive)
				{
					clear();
				}
				return;
			}

			if (isLocked(entity))
			{
				return;
			}

			if (!additive)
			{
				m_selectedEntities.clear();
				m_selectedEntities.push_back(entity);
				m_primaryEntity = entity;
				return;
			}

			// Additive mode: toggle
			auto it = std::find(m_selectedEntities.begin(), m_selectedEntities.end(), entity);
			if (it != m_selectedEntities.end())
			{
				m_selectedEntities.erase(it);
				if (m_primaryEntity == entity)
				{
					m_primaryEntity = m_selectedEntities.empty() ? Core::Entity{} : m_selectedEntities.back();
				}
			}
			else
			{
				m_selectedEntities.push_back(entity);
				m_primaryEntity = entity;
			}
		}

		void toggleSelection(Core::Entity entity)
		{
			select(entity, true);
		}

		void selectRange(const std::vector<Core::Entity>& entities)
		{
			for (const auto& e : entities)
			{
				if (e.isValid() && !isLocked(e) && !isSelected(e))
				{
					m_selectedEntities.push_back(e);
				}
			}
			if (!m_selectedEntities.empty())
			{
				m_primaryEntity = m_selectedEntities.back();
			}
		}

		void deselect(Core::Entity entity)
		{
			auto it = std::find(m_selectedEntities.begin(), m_selectedEntities.end(), entity);
			if (it != m_selectedEntities.end())
			{
				m_selectedEntities.erase(it);
				if (m_primaryEntity == entity)
				{
					m_primaryEntity = m_selectedEntities.empty() ? Core::Entity{} : m_selectedEntities.back();
				}
			}
		}

		void clear()
		{
			m_selectedEntities.clear();
			m_primaryEntity = {};
		}

		bool isSelected(Core::Entity entity) const
		{
			if (!entity.isValid()) return false;
			return std::find(m_selectedEntities.begin(), m_selectedEntities.end(), entity) != m_selectedEntities.end();
		}

		Core::Entity getPrimary() const noexcept { return m_primaryEntity; }
		const std::vector<Core::Entity>& getEntities() const noexcept { return m_selectedEntities; }
		size_t getCount() const noexcept { return m_selectedEntities.size(); }
		bool isEmpty() const noexcept { return m_selectedEntities.empty(); }
		bool hasSelection() const noexcept { return !m_selectedEntities.empty(); }

		// Entity Locking
		void setLocked(Core::Entity entity, bool locked)
		{
			if (!entity.isValid()) return;
			setEntityLocked(entity.getUUID(), locked);
			if (locked && isSelected(entity))
			{
				deselect(entity);
			}
		}

		bool isLocked(Core::Entity entity) const
		{
			if (!entity.isValid()) return false;
			return isEntityLocked(entity.getUUID());
		}

		void setEntityLocked(Core::UUID uuid, bool locked)
		{
			if (locked) m_lockedEntities.insert(uuid);
			else m_lockedEntities.erase(uuid);
		}

		bool isEntityLocked(Core::UUID uuid) const
		{
			return m_lockedEntities.find(uuid) != m_lockedEntities.end();
		}

		// Entity Visibility
		void setVisible(Core::Entity entity, bool visible)
		{
			if (!entity.isValid()) return;
			setEntityVisible(entity.getUUID(), visible);
		}

		bool isVisible(Core::Entity entity) const
		{
			if (!entity.isValid()) return true;
			return isEntityVisible(entity.getUUID());
		}

		void setEntityVisible(Core::UUID uuid, bool visible)
		{
			if (!visible) m_hiddenEntities.insert(uuid);
			else m_hiddenEntities.erase(uuid);
		}

		bool isEntityVisible(Core::UUID uuid) const
		{
			return m_hiddenEntities.find(uuid) == m_hiddenEntities.end();
		}

		void removeInvalidEntities()
		{
			m_selectedEntities.erase(
				std::remove_if(m_selectedEntities.begin(), m_selectedEntities.end(), [](const Core::Entity& e) {
					return !e.isValid();
				}),
				m_selectedEntities.end()
			);

			if (!m_primaryEntity.isValid())
			{
				m_primaryEntity = m_selectedEntities.empty() ? Core::Entity{} : m_selectedEntities.back();
			}
		}

	private:
		std::vector<Core::Entity> m_selectedEntities;
		Core::Entity m_primaryEntity{};
		std::unordered_set<Core::UUID> m_lockedEntities;
		std::unordered_set<Core::UUID> m_hiddenEntities;
	};
}
