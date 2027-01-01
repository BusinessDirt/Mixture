#pragma once
#include "Mixture/Core/Base.hpp"
#include "Mixture/Input/Actions.hpp"
#include "Mixture/Util/UUID.hpp"
#include <expected>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

namespace Mixture
{
	class Scene;

	/** Owner-thread only. Grant trust from editor UI for the lifetime of one play world. */
	class ScriptRuntime
	{
	public:
		explicit ScriptRuntime(Ref<Scene> scene, bool trusted = false);
		~ScriptRuntime();
		auto Start(UUID entity, std::string_view source) -> std::expected<void, std::string>;
		auto Reload(UUID entity, std::string_view source) -> std::expected<void, std::string>;
		/** Call on the owner thread until true or error, passing the latest source revision.
		 * False means compiling. Superseded candidates never execute. Use wait only for offline replay. */
		auto PollReload(UUID entity, uint64_t revision, std::string_view source, bool wait = false) -> std::expected<bool, std::string>;
		/** Returns a click request. An error destroys just this instance. */
		auto Update(UUID entity, float dt, ActionState actions, float speed) -> std::expected<bool, std::string>;
		void Destroy(UUID entity);

		bool Active(UUID entity) const
		{
			return m_Instances.contains(entity);
		}

		static auto Validate(std::string_view source) -> std::expected<void, std::string>;

	private:
		struct Instance;
		struct Pending;
		std::unordered_map<UUID, std::unique_ptr<Pending>> m_Pending;
		Ref<Scene> m_Scene;
		bool m_Trusted;
		std::unordered_map<UUID, std::unique_ptr<Instance>> m_Instances;
	};
} // namespace Mixture
