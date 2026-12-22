#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Scene/Components.h"
#include "Engine/Core/Scene/Entity.h"
#include <entt/entt.hpp>
#include <unordered_map>
#include <string_view>
#include <memory>
#include <vector>

namespace df
{
	class DF_API Scene
	{
	public:
		Scene();
		~Scene();

		// Entity Lifecycle
		Entity createEntity(const std::string& name = "Entity");
		Entity createEntityWithUUID(UUID uuid, const std::string& name = "Entity");

		// Destroys the entity and its children, calling onDestroy on their started scripts first. While a script or
		// physics callback is being dispatched (see ScriptDispatchScope) destruction is deferred until the outermost
		// dispatch ends, so a callback can safely destroy its own entity or any other.
		void destroyEntity(Entity entity);
		bool isPendingDestroy(entt::entity handle) const noexcept;

		// Script dispatch. Every loop that calls into gameplay scripts must hold a ScriptDispatchScope.
		class ScriptDispatchScope
		{
		public:
			explicit ScriptDispatchScope(Scene& scene) noexcept
				: m_scene(scene)
			{
				++m_scene.m_dispatchDepth;
			}
			~ScriptDispatchScope()
			{
				if (--m_scene.m_dispatchDepth == 0)
				{
					m_scene.flushPendingDestroys();
				}
			}
			ScriptDispatchScope(const ScriptDispatchScope&) = delete;
			ScriptDispatchScope& operator=(const ScriptDispatchScope&) = delete;

		private:
			Scene& m_scene;
		};
		bool isDispatchingScripts() const noexcept { return m_dispatchDepth > 0; }

		// Calls onDestroy on every started script, then drops every script instance (started or not) and clears
		// isStarted. Must run before the module that created the instances (the game DLL) is unloaded: the
		// instances' vtables and shared_ptr control blocks live in that module.
		void releaseScriptInstances();

		// Calls fn(entity, ScriptInstance&) for every script slot on the entity. Safe against the callback adding
		// scripts, adding/removing components or destroying entities: the component is re-fetched for each slot and
		// the instance is kept alive for the duration of the call. fn must not touch its ScriptInstance& after
		// calling into the script (the vector may have reallocated); set flags before invoking the script instead.
		template<typename Fn>
		void forEachScriptOn(entt::entity handle, Fn&& fn)
		{
			ScriptDispatchScope scope(*this);
			for (size_t i = 0;; ++i)
			{
				if (!m_registry.valid(handle) || isPendingDestroy(handle))
				{
					break;
				}
				auto* sc = m_registry.try_get<ScriptsComponent>(handle);
				if (!sc || i >= sc->scripts.size())
				{
					break;
				}
				std::shared_ptr<ScriptableEntityBase> keepAlive = sc->scripts[i].instance;
				fn(handle, sc->scripts[i]);
			}
		}

		// forEachScriptOn over every entity that had a ScriptsComponent when the call started.
		template<typename Fn>
		void forEachScript(Fn&& fn)
		{
			ScriptDispatchScope scope(*this);
			std::vector<entt::entity> handles;
			handles.swap(m_dispatchScratch); // reuse capacity; a nested call just allocates its own
			handles.clear();
			for (auto e : m_registry.view<ScriptsComponent>())
			{
				handles.push_back(e);
			}
			for (entt::entity e : handles)
			{
				forEachScriptOn(e, fn);
			}
			handles.clear();
			if (handles.capacity() > m_dispatchScratch.capacity())
			{
				m_dispatchScratch.swap(handles);
			}
		}

		// Queries
		Entity findEntityByUUID(UUID uuid) const;
		Entity findEntityByName(std::string_view name) const;
		bool containsEntity(UUID uuid) const;
		size_t getEntityCount() const noexcept { return m_entityMap.size(); }

		// Hierarchy & Transforms
		void reparent(Entity entity, Entity newParent, bool keepWorldTransform = true);
		void updateTransforms();

		// Deep Copy
		static std::unique_ptr<Scene> copy(const Scene& src);

		// Registry Access
		entt::registry& getRegistry() noexcept { return m_registry; }
		const entt::registry& getRegistry() const noexcept { return m_registry; }

		template<typename... Components>
		auto view()
		{
			return m_registry.view<Components...>();
		}

		template<typename... Components>
		auto view() const
		{
			return m_registry.view<Components...>();
		}

	private:
		void updateTransformRecursive(entt::entity e, const Matrix& parentWorld, bool parentDirty);
		void flushPendingDestroys();
		void notifyScriptsDestroyed(entt::entity handle);
		void destroyEntityNow(entt::entity handle);

	private:
		entt::registry m_registry;
		std::unordered_map<UUID, entt::entity> m_entityMap;
		std::vector<entt::entity> m_pendingDestroy;
		std::vector<entt::entity> m_dispatchScratch;
		struct TransformWorkItem
		{
			Matrix parentWorld;
			entt::entity entity;
		};
		std::vector<TransformWorkItem> m_transformWorklist;
		uint32_t m_dispatchDepth = 0;

		friend class Entity;
		friend class SceneSerializer;
	};

	// Template implementations for Entity
	template<typename T, typename... Args>
	inline T& Entity::addComponent(Args&&... args)
	{
		DF_ASSERT(isValid(), "Entity is invalid!");
		DF_ASSERT(!hasComponent<T>(), "Entity already has component!");
		return m_scene->m_registry.emplace<T>(m_handle, std::forward<Args>(args)...);
	}

	template<typename T>
	inline T& Entity::getComponent()
	{
		DF_ASSERT(isValid(), "Entity is invalid!");
		DF_ASSERT(hasComponent<T>(), "Entity does not have component!");
		return m_scene->m_registry.get<T>(m_handle);
	}

	template<typename T>
	inline const T& Entity::getComponent() const
	{
		DF_ASSERT(isValid(), "Entity is invalid!");
		DF_ASSERT(hasComponent<T>(), "Entity does not have component!");
		return m_scene->m_registry.get<T>(m_handle);
	}

	template<typename T>
	inline T* Entity::tryGetComponent()
	{
		if (!isValid()) return nullptr;
		return m_scene->m_registry.try_get<T>(m_handle);
	}

	template<typename T>
	inline const T* Entity::tryGetComponent() const
	{
		if (!isValid()) return nullptr;
		return m_scene->m_registry.try_get<T>(m_handle);
	}

	template<typename T>
	inline bool Entity::hasComponent() const
	{
		if (!isValid()) return false;
		return m_scene->m_registry.all_of<T>(m_handle);
	}

	template<typename T>
	inline void Entity::removeComponent()
	{
		DF_ASSERT(isValid(), "Entity is invalid!");
		DF_ASSERT(hasComponent<T>(), "Entity does not have component!");
		m_scene->m_registry.remove<T>(m_handle);
	}
}
