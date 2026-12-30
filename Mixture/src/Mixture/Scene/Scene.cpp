#include "mxpch.hpp"
#include "Mixture/Render/SceneRenderer.hpp"
#include <algorithm>
#include "Mixture/Core/Threading/FlecsTasks.hpp"
#include "Mixture/Scene/Scene.hpp"
#include "Mixture/Scene/Entity.hpp"

namespace Mixture
{
	Scene::Scene(const std::string& name)
		: m_World((FlecsTasks::Install(), flecs::world{})), m_Name(name)
	{
	}

	Ref<Scene> Scene::Create(const std::string& name)
	{
		return CreateRef<Scene>(name);
	}

	Entity Scene::CreateEntity(const std::string& name)
	{
		return CreateEntityWithUUID(UUID(), name);
	}

	Entity Scene::CreateEntityWithUUID(UUID uuid, const std::string& name)
	{
		flecs::entity handle = m_World.entity();
		Entity entity(handle, this);

		entity.AddComponent<IDComponent>(uuid);
		entity.AddComponent<TagComponent>(name.empty() ? "Entity" : name);
		entity.AddComponent<TransformComponent>();

		return entity;
	}

	void Scene::DestroyEntity(Entity entity)
	{
		if (entity.IsValid())
		{
			entity.GetFlecsEntity().destruct();
		}
	}

	Entity Scene::GetEntityByUUID(UUID uuid)
	{
		Entity result{};
		m_World.each([&](flecs::entity e, const IDComponent& idComp)
					 {
            if (idComp.ID == uuid)
            {
                result = Entity(e, this);
            } });
		return result;
	}

	Entity Scene::GetEntityByName(std::string_view name)
	{
		Entity result{};
		m_World.each([&](flecs::entity e, const TagComponent& tagComp)
					 {
            if (tagComp.Name == name)
            {
                result = Entity(e, this);
            } });
		return result;
	}

	Entity Scene::GetEntityByFlecsID(uint64_t id)
	{
		flecs::entity handle = m_World.entity(static_cast<flecs::entity_t>(id));
		if (handle.is_valid() && handle.is_alive())
		{
			return Entity(handle, this);
		}
		return Entity{};
	}

	std::vector<Entity> Scene::GetAllEntities()
	{
		std::vector<Entity> entities;
		m_World.each([&](flecs::entity e, const IDComponent&)
					 {
            if (e.is_valid() && e.is_alive())
            {
                entities.push_back(Entity(e, this));
            } });
		return entities;
	}

	std::vector<Entity> Scene::GetRootEntities()
	{
		std::vector<Entity> rootEntities;
		m_World.each([&](flecs::entity e, const IDComponent&)
					 {
            if (e.is_valid() && e.is_alive())
            {
                flecs::entity parent = e.parent();
                if (!parent.is_valid() || !parent.is_alive())
                {
                    rootEntities.push_back(Entity(e, this));
                }
            } });
		return rootEntities;
	}

	void Scene::OnUpdate(float dt)
	{
		m_Previous.clear();
        Each([this](flecs::entity entity, const TransformComponent& transform)
        {
            m_Previous.emplace(entity.id(), transform);
        });
        FlecsTasks::Progress(m_World, dt);
	}

	SceneView Scene::Freeze(float alpha, float aspect)
    {
        return SceneView::Interpolate(*this, aspect, std::clamp(alpha, 0.0f, 1.0f));
    }

    void Scene::Teleport(Entity entity, const TransformComponent& transform)
    {
        if (entity.GetScene() != this || !entity.IsValid() || !entity.HasComponent<TransformComponent>())
            return;
        entity.GetComponent<TransformComponent>() = transform;
        m_Previous.erase(entity.GetID());
    }

    TransformComponent Scene::Sample(uint64_t id, const TransformComponent& current, float alpha) const
    {
        const auto it = m_Previous.find(id);
        if (it == m_Previous.end() || alpha >= 1)
            return current;
        const auto& previous = it->second;
        return {glm::mix(previous.Position, current.Position, alpha),
                glm::slerp(previous.Rotation, current.Rotation, alpha),
                glm::mix(previous.Scale, current.Scale, alpha)};
    }

    void Scene::OnRender()
	{
		// Render processing pass
	}
} // namespace Mixture
