#pragma once
#include "EditorContext.hpp"
#include "Mixture/Scene/SceneDocument.hpp"
#include "Mixture/Audio/Mixer.hpp"
#include "Mixture/Assets/AssetManager.hpp"
#include "Mixture/Input/Actions.hpp"
#include <array>
#include <optional>

namespace Mixture
{
	/** Owner-thread disposable simulation. The borrowed context must outlive Stop. */
	class PlaySession
	{
	public:
		~PlaySession()
		{
			Stop();
		}

		bool Active() const
		{
			return m_Context != nullptr;
		}

		bool Start(EditorContext& context, bool offline = false)
		{
			if (Active() || !context.GetScene())
				return false;
			try
			{
				auto document = CaptureScene(*context.GetScene());
				auto world = InstantiateScene(*document);
				if (!world)
				{
					OPAL_ERROR("Play", "{}", world.error());
					return false;
				}
				UUID actor = 0, clip = 0;
				for (const auto& r : document->Records)
					if (r.HasRenderer && r.Enabled && r.Tag.Active && r.TriggerClip.IsValid())
					{
						if (actor.IsValid())
						{
							OPAL_WARN("Play", "Assign a trigger clip to just one player");
							return false;
						}
						actor = r.ID;
						clip = r.TriggerClip;
					}
				if (!actor.IsValid() || !AssetRegistry::Get().Matches(clip, AssetType::AudioClip))
				{
					OPAL_WARN("Play", "Assign a registered trigger clip to the player mesh");
					return false;
				}
				auto ticket = AssetManager::Get().RequestAsset(clip, 100);
				EditorContext simulation(*world);
				if (auto selected = context.GetSelectedEntity(); selected.IsValid())
					simulation.Select((*world)->GetEntityByUUID(selected.GetUUID()));
				m_Original.emplace(std::move(context));
				context = std::move(simulation);
				m_Context = &context;
				m_Actor = actor;
				m_Clip = clip;
				m_Ticket.emplace(std::move(ticket));
				m_Mixer.emplace();
				m_Online = !offline && m_Device.Start(*m_Mixer);
				if (!offline && !m_Online)
					OPAL_WARN("Play", "Audio device unavailable, continuing silently");
				return true;
			}
			catch (const std::exception& error)
			{
				Stop();
				OPAL_ERROR("Play", "{}", error.what());
				return false;
			}
		}

		bool Ready() const
		{
			return Active() && AssetManager::Get().PinResident(m_Clip).Asset != nullptr;
		}

		bool Tick(float dt, const ActionState& input)
		{
			if (!Active())
				return false;
			auto entity = m_Context->GetScene()->GetEntityByUUID(m_Actor);
			if (!entity.IsValid())
				return false;
			auto& pose = entity.GetComponent<TransformComponent>();
			pose.Position.x += input.MoveX * dt;
			pose.Position.y += input.MoveY * dt;
			bool triggered = false;
			if (input.TriggerPressed)
			{
				auto clip = std::dynamic_pointer_cast<const AudioClip>(AssetManager::Get().PinResident(m_Clip).Asset);
				triggered = static_cast<bool>(m_Mixer->Play(std::move(clip), 1, false));
				if (!triggered)
					OPAL_WARN("Play", "Clip not resident or no free voices");
			}
			if (!m_Online)
			{
				std::array<float, 1600> samples{};
				m_Mixer->Render(samples);
				if (triggered)
					triggered = std::ranges::any_of(samples, [](float sample)
													{ return sample != 0; });
			}
			return triggered;
		}

		void Stop()
		{
			if (!Active())
				return;
			m_Device.Stop();
			m_Mixer.reset();

			m_Ticket.reset();
			*m_Context = std::move(*m_Original);
			m_Original.reset();
			m_Context = nullptr;
		}

	private:
		EditorContext* m_Context = nullptr;
		std::optional<EditorContext> m_Original;
		UUID m_Actor = 0, m_Clip = 0;
		std::optional<ResidencyManager::Ticket> m_Ticket;
		std::optional<Mixer> m_Mixer;
		AudioDevice m_Device;
		bool m_Online = false;
	};
} // namespace Mixture
