#include "Scene.h"
#include "Engine/Core/Reflection/Reflection.h"
#include "Engine/Core/EngineContext.h"
#include "Engine/Core/Scene/ScriptableEntityBase.h"
#include <algorithm>
#include <memory_resource>

namespace df
{
	Scene::Scene()
	{
	}

	Scene::~Scene()
	{
		m_entityMap.clear();
		m_registry.clear();
	}

	Entity Scene::createEntity(const std::string& name)
	{
		return createEntityWithUUID(UUID(), name);
	}

	Entity Scene::createEntityWithUUID(UUID uuid, const std::string& name)
	{
		if (!uuid.isValid())
		{
			uuid = UUID();
		}
		if (m_entityMap.find(uuid) != m_entityMap.end())
		{
			// Checked at runtime (not only by DF_ASSERT): overwriting the map entry would orphan the first entity.
			const UUID requested = uuid;
			do
			{
				uuid = UUID();
			} while (m_entityMap.find(uuid) != m_entityMap.end());
			DF_LOG_WARN("Scene", "Entity '{}' requested duplicate UUID {}; assigned {} instead.", name,
				requested.value(), uuid.value());
		}

		entt::entity handle = m_registry.create();
		Entity entity(handle, this);

		entity.addComponent<IdentityComponent>(uuid, name);
		entity.addComponent<TransformComponent>();
		entity.addComponent<HierarchyComponent>();
		entity.addComponent<WorldTransform>();

		m_entityMap[uuid] = handle;
		return entity;
	}

	void Scene::destroyEntity(Entity entity)
	{
		if (!entity.isValid()) return;

		const entt::entity handle = entity.getHandle();
		if (!isPendingDestroy(handle))
		{
			m_pendingDestroy.push_back(handle);
		}
		if (m_dispatchDepth == 0)
		{
			flushPendingDestroys();
		}
	}

	bool Scene::isPendingDestroy(entt::entity handle) const noexcept
	{
		return !m_pendingDestroy.empty() &&
			   std::find(m_pendingDestroy.begin(), m_pendingDestroy.end(), handle) != m_pendingDestroy.end();
	}

	void Scene::flushPendingDestroys()
	{
		while (!m_pendingDestroy.empty())
		{
			// onDestroy callbacks run inside a dispatch scope, so destroys they request land in m_pendingDestroy
			// and are handled by the next iteration instead of freeing entities this loop is still visiting.
			std::vector<entt::entity> batch = std::move(m_pendingDestroy);
			m_pendingDestroy.clear();
			++m_dispatchDepth;
			for (entt::entity e : batch)
			{
				if (m_registry.valid(e))
				{
					notifyScriptsDestroyed(e);
				}
			}
			--m_dispatchDepth;
			for (entt::entity e : batch)
			{
				if (m_registry.valid(e))
				{
					destroyEntityNow(e);
				}
			}
		}
	}

	void Scene::releaseScriptInstances()
	{
		{
			ScriptDispatchScope scope(*this);
			forEachScript(
				[](entt::entity, ScriptInstance& s)
				{
					if (s.isStarted && s.instance)
					{
						s.isStarted = false;
						std::shared_ptr<ScriptableEntityBase> inst = s.instance;
						inst->onDestroy();
					}
				});
		}
		for (auto e : m_registry.view<ScriptsComponent>())
		{
			for (auto& s : m_registry.get<ScriptsComponent>(e).scripts)
			{
				s.instance.reset();
				s.isStarted = false;
			}
		}
	}

	void Scene::notifyScriptsDestroyed(entt::entity handle)
	{
		if (const auto* h = m_registry.try_get<HierarchyComponent>(handle))
		{
			const auto children = h->children;
			for (entt::entity child : children)
			{
				if (m_registry.valid(child))
				{
					notifyScriptsDestroyed(child);
				}
			}
		}
		for (size_t i = 0;; ++i)
		{
			if (!m_registry.valid(handle))
			{
				break;
			}
			auto* sc = m_registry.try_get<ScriptsComponent>(handle);
			if (!sc || i >= sc->scripts.size())
			{
				break;
			}
			auto& slot = sc->scripts[i];
			if (!slot.isStarted || !slot.instance)
			{
				continue;
			}
			slot.isStarted = false;
			std::shared_ptr<ScriptableEntityBase> keepAlive = slot.instance;
			keepAlive->onDestroy();
		}
	}

	void Scene::destroyEntityNow(entt::entity handle)
	{
		auto& h = m_registry.get<HierarchyComponent>(handle);

		// Recursively destroy all children
		auto childrenCopy = h.children;
		for (auto child : childrenCopy)
		{
			if (m_registry.valid(child))
			{
				destroyEntityNow(child);
			}
		}

		// Detach from parent
		if (h.parent != entt::null && m_registry.valid(h.parent))
		{
			auto& parentH = m_registry.get<HierarchyComponent>(h.parent);
			auto it = std::find(parentH.children.begin(), parentH.children.end(), handle);
			if (it != parentH.children.end())
			{
				parentH.children.erase(it);
			}
		}

		const UUID id = m_registry.get<IdentityComponent>(handle).id;
		auto mapIt = m_entityMap.find(id);
		if (mapIt != m_entityMap.end() && mapIt->second == handle)
		{
			m_entityMap.erase(mapIt);
		}
		m_registry.destroy(handle);
	}

	Entity Scene::findEntityByUUID(UUID uuid) const
	{
		auto it = m_entityMap.find(uuid);
		if (it != m_entityMap.end() && m_registry.valid(it->second))
		{
			return Entity(it->second, const_cast<Scene*>(this));
		}
		return Entity{};
	}

	Entity Scene::findEntityByName(std::string_view name) const
	{
		auto view = m_registry.view<IdentityComponent>();
		for (auto entity : view)
		{
			const auto& idComp = view.get<IdentityComponent>(entity);
			if (idComp.name == name)
			{
				return Entity(entity, const_cast<Scene*>(this));
			}
		}
		return Entity{};
	}

	bool Scene::containsEntity(UUID uuid) const
	{
		return m_entityMap.find(uuid) != m_entityMap.end();
	}

	void Scene::reparent(Entity entity, Entity newParent, bool keepWorldTransform)
	{
		DF_ASSERT(entity.isValid(), "Entity must be valid to reparent!");
		entt::entity handle = entity.getHandle();
		entt::entity newParentHandle = newParent ? newParent.getHandle() : entt::null;

		if (handle == newParentHandle) return; // Cannot parent to self

		auto& h = m_registry.get<HierarchyComponent>(handle);
		if (h.parent == newParentHandle) return; // Already parented to this

		// Prevent parenting to a descendant (cycle prevention)
		if (newParentHandle != entt::null)
		{
			entt::entity ancestor = newParentHandle;
			while (ancestor != entt::null && m_registry.valid(ancestor))
			{
				if (ancestor == handle)
				{
					DF_ASSERT(false, "Cannot reparent an entity to one of its own descendants!");
					return;
				}
				ancestor = m_registry.get<HierarchyComponent>(ancestor).parent;
			}
		}

		if (keepWorldTransform)
		{
			updateTransforms();
			Matrix worldMat = m_registry.get<WorldTransform>(handle).worldMatrix;

			if (newParentHandle != entt::null)
			{
				Matrix parentWorld = m_registry.get<WorldTransform>(newParentHandle).worldMatrix;
				Matrix invParent = math::affineInverse(parentWorld);
				Matrix localMat = worldMat * invParent;

				auto& tc = m_registry.get<TransformComponent>(handle);
				math::decomposeTRS(localMat, tc.position, tc.rotation, tc.scale);
				Vector3 rads = tc.rotation.ToEuler();
				tc.eulerDegrees = Vector3(math::toDegrees(rads.x), math::toDegrees(rads.y), math::toDegrees(rads.z));
			}
			else
			{
				auto& tc = m_registry.get<TransformComponent>(handle);
				math::decomposeTRS(worldMat, tc.position, tc.rotation, tc.scale);
				Vector3 rads = tc.rotation.ToEuler();
				tc.eulerDegrees = Vector3(math::toDegrees(rads.x), math::toDegrees(rads.y), math::toDegrees(rads.z));
			}
		}

		// Remove from old parent
		if (h.parent != entt::null && m_registry.valid(h.parent))
		{
			auto& oldParentH = m_registry.get<HierarchyComponent>(h.parent);
			auto it = std::find(oldParentH.children.begin(), oldParentH.children.end(), handle);
			if (it != oldParentH.children.end())
			{
				oldParentH.children.erase(it);
			}
		}

		// Attach to new parent
		h.parent = newParentHandle;
		if (newParentHandle != entt::null)
		{
			auto& newParentH = m_registry.get<HierarchyComponent>(newParentHandle);
			newParentH.children.push_back(handle);
		}

		m_registry.get<WorldTransform>(handle).isDirty = true;
	}

	void Scene::updateTransforms()
	{
		DF_PROFILE_SCOPE("Scene::updateTransforms");

		// Member worklist: this runs many times per frame (every reparent with keepWorld, every deserialize), so a
		// frame-arena allocation per call could exhaust the arena; the member keeps its capacity instead.
		auto& worklist = m_transformWorklist;
		worklist.clear();
		worklist.reserve(m_entityMap.size());

		Matrix identity = DirectX::XMMatrixIdentity();
		auto view = m_registry.view<HierarchyComponent, TransformComponent, WorldTransform>();

		for (auto entity : view)
		{
			const auto& h = view.get<HierarchyComponent>(entity);
			if (h.parent == entt::null)
			{
				worklist.push_back({identity, entity});
			}
		}

		while (!worklist.empty())
		{
			TransformWorkItem item = worklist.back();
			worklist.pop_back();

			if (!m_registry.valid(item.entity))
			{
				continue;
			}

			auto* tc = m_registry.try_get<TransformComponent>(item.entity);
			auto* wt = m_registry.try_get<WorldTransform>(item.entity);
			Matrix currentWorld = item.parentWorld;

			if (tc && wt)
			{
				Matrix local = tc->getLocalMatrix();
				wt->worldMatrix = local * item.parentWorld;
				wt->isDirty = false;
				currentWorld = wt->worldMatrix;
			}

			const auto* h = m_registry.try_get<HierarchyComponent>(item.entity);
			if (h)
			{
				for (auto it = h->children.rbegin(); it != h->children.rend(); ++it)
				{
					entt::entity child = *it;
					if (m_registry.valid(child))
					{
						worklist.push_back({currentWorld, child});
					}
				}
			}
		}
	}

	void Scene::updateTransformRecursive(entt::entity e, const Matrix& parentWorld, bool parentDirty)
	{
		(void)parentDirty;
		auto& tc = m_registry.get<TransformComponent>(e);
		auto& wt = m_registry.get<WorldTransform>(e);

		Matrix local = tc.getLocalMatrix();
		wt.worldMatrix = local * parentWorld;
		wt.isDirty = false;

		const auto& h = m_registry.get<HierarchyComponent>(e);
		for (auto child : h.children)
		{
			if (m_registry.valid(child))
			{
				updateTransformRecursive(child, wt.worldMatrix, false);
			}
		}
	}

	std::unique_ptr<Scene> Scene::copy(const Scene& src)
	{
		auto dst = std::make_unique<Scene>();
		auto& registry = ComponentRegistry::get();
		registry.registerBuiltinTypes();

		// 1. Create all entities with identical UUIDs
		for (const auto& [uuid, srcHandle] : src.m_entityMap)
		{
			const auto& idComp = src.m_registry.get<IdentityComponent>(srcHandle);
			dst->createEntityWithUUID(uuid, idComp.name);
		}

		// 2. Copy all authored components for each entity
		const auto& allComponents = registry.getAll();
		for (const auto& [uuid, srcHandle] : src.m_entityMap)
		{
			entt::entity dstHandle = dst->m_entityMap.at(uuid);

			for (const auto& desc : allComponents)
			{
				if (desc.isAuthored && desc.hasComponent(src, srcHandle))
				{
					desc.copyComponent(src, srcHandle, *dst, dstHandle);
				}
			}

			// Remap HierarchyComponent handles
			const auto& srcH = src.m_registry.get<HierarchyComponent>(srcHandle);
			auto& dstH = dst->m_registry.get<HierarchyComponent>(dstHandle);

			if (srcH.parent != entt::null && src.m_registry.valid(srcH.parent))
			{
				UUID parentUUID = src.m_registry.get<IdentityComponent>(srcH.parent).id;
				dstH.parent = dst->m_entityMap.at(parentUUID);
			}
			else
			{
				dstH.parent = entt::null;
			}

			dstH.children.clear();
			dstH.children.reserve(srcH.children.size());
			for (auto srcChild : srcH.children)
			{
				if (src.m_registry.valid(srcChild))
				{
					UUID childUUID = src.m_registry.get<IdentityComponent>(srcChild).id;
					dstH.children.push_back(dst->m_entityMap.at(childUUID));
				}
			}
		}

		// 3. Rebuild world transforms fresh in dst
		dst->updateTransforms();
		return dst;
	}
}
