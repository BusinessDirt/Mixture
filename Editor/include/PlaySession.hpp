#pragma once
#include "EditorContext.hpp"
#include "Mixture/Scripting/ScriptAsset.hpp"
#include "Mixture/Scripting/ScriptRuntime.hpp"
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

		bool Start(EditorContext& context, bool offline = false, bool trusted = false)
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
				const auto& player = (*world)->GetEntityByUUID(actor).GetComponent<MeshRendererComponent>();
				if (player.ScriptID.IsValid())
				{
					if (trusted && AssetRegistry::Get().Matches(player.ScriptID, AssetType::Script))
					{
						m_Script = player.ScriptID;
						m_Runtime.emplace(*world, true);
						m_ScriptTicket.emplace(AssetManager::Get().RequestAsset(m_Script, 100));
					}
					else
						OPAL_WARN("Play", "Script disabled. Verify the source and grant trust for this play session.");
				}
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

		/** Publish only the latest revision. Offline tools may wait without simulating an extra tick. */
		void RefreshScripts(bool wait = false)
		{
			if (m_Runtime)
			{
				const auto pin = AssetManager::Get().PinResident(m_Script);
				if (pin.Asset && pin.Revision != m_Revision)
				{
					if (auto script = std::dynamic_pointer_cast<const ScriptAsset>(pin.Asset))
					{
						auto loaded = m_Runtime->PollReload(m_Actor, pin.Revision, script->Source, wait);
						if (!loaded || *loaded)
							m_Revision = pin.Revision;
						if (!loaded)
							OPAL_ERROR("Script", "{}", loaded.error());
					}
				}
			}
		}

		bool Tick(float dt, const ActionState& input)
		{
			if (!Active())
				return false;
			auto entity = m_Context->GetScene()->GetEntityByUUID(m_Actor);
			if (!entity.IsValid())
				return false;
			bool click = input.TriggerPressed;
			RefreshScripts();
			if (m_Runtime && m_Runtime->Active(m_Actor))
			{
				auto* player = entity.TryGetComponent<MeshRendererComponent>();
				const float speed = player && player->ScriptParameters.contains("speed") ? player->ScriptParameters.at("speed") : 1.f;
				const auto result = m_Runtime->Update(m_Actor, dt, input, speed);
				if (!result)
				{
					OPAL_ERROR("Script", "{}", result.error());
					return false;
				}
				click = *result;
			}
			else
			{
				auto& pose = entity.GetComponent<TransformComponent>();
				pose.Position.x += input.MoveX * dt;
				pose.Position.y += input.MoveY * dt;
			}
			bool triggered = false;
			if (click)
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
			m_Runtime.reset();
			m_ScriptTicket.reset();
			m_Script = 0;
			m_Revision = 0;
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
		std::optional<ResidencyManager::Ticket> m_Ticket, m_ScriptTicket;
		std::optional<ScriptRuntime> m_Runtime;
		UUID m_Script = 0;
		uint64_t m_Revision = 0;
		std::optional<Mixer> m_Mixer;
		AudioDevice m_Device;
		bool m_Online = false;
	};
} // namespace Mixture
