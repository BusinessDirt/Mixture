#include "mxpch.hpp"
#include "Mixture/Scripting/ScriptRuntime.hpp"
#include "Mixture/Scene/Scene.hpp"
#include "Mixture/Scene/Entity.hpp"
#include <cmath>
#include <cstdlib>
extern "C"
{
#include <lua.h>
#include <lauxlib.h>
}

namespace Mixture
{
	struct ScriptRuntime::Instance
	{
		size_t Used = 0;
		uint64_t Generation = 0;
		bool Created = false;

		static void* Allocate(void* owner, void* memory, size_t previous, size_t requested)
		{
			auto& used = static_cast<Instance*>(owner)->Used;
			if (!memory)
				previous = 0;
			if (!requested)
			{
				std::free(memory);
				used -= previous;
				return nullptr;
			}
			if (requested > 1024 * 1024 - (used - previous))
				return nullptr;
			auto* block = std::realloc(memory, requested);
			if (block)
				used = used - previous + requested;
			return block;
		}

		lua_State* VM = lua_newstate(Allocate, this);

		static void Limit(lua_State* vm, lua_Debug*)
		{
			luaL_error(vm, "Instruction limit exceeded");
		}

		int Call(int args, int results)
		{
			lua_sethook(VM, Limit, LUA_MASKCOUNT, 50000);
			return lua_pcall(VM, args, results, 0);
		}

		std::string Error() const
		{
			return lua_type(VM, -1) == LUA_TSTRING ? lua_tostring(VM, -1) : "Script error";
		}

		auto Load(std::string_view source) -> std::expected<void, std::string>
		{
			if (!VM || source.empty() || source.size() > 65536)
				return std::unexpected("Source empty or over script budget");
			if (luaL_loadbufferx(VM, source.data(), source.size(), "@player.lua", "t") != LUA_OK)
				return std::unexpected(Error());
			return {};
		}

		~Instance()
		{
			if (!VM)
				return;
			if (Created)
			{
				lua_settop(VM, 3);
				lua_pushvalue(VM, 3);
				if (Call(0, 0) != LUA_OK)
					OPAL_WARN("Script", "Destroy failed");
			}
			lua_close(VM);
		}
	};

	ScriptRuntime::ScriptRuntime(Ref<Scene> scene, bool trusted) : m_Scene(std::move(scene)), m_Trusted(trusted) {}

	ScriptRuntime::~ScriptRuntime() = default;

	auto ScriptRuntime::Validate(std::string_view source) -> std::expected<void, std::string>
	{
		Instance check;
		return check.Load(source);
	}

	auto ScriptRuntime::Start(UUID id, std::string_view source) -> std::expected<void, std::string>
	{
		if (Active(id))
			return std::unexpected("Already started");
		return Reload(id, source);
	}

	auto ScriptRuntime::Reload(UUID id, std::string_view source) -> std::expected<void, std::string>
	{
		if (!m_Trusted || !m_Scene)
			return std::unexpected("Script execution denied");
		auto entity = m_Scene->GetEntityByUUID(id);
		if (!entity.IsValid())
			return std::unexpected("Missing entity");
		auto candidate = std::make_unique<Instance>();
		candidate->Generation = entity.GetID();
		auto loaded = candidate->Load(source);
		if (!loaded)
			return loaded;
		auto* vm = candidate->VM;
		if (candidate->Call(0, 3) != LUA_OK)
			return std::unexpected(candidate->Error());
		for (int i = 1; i <= 3; ++i)
			if (!lua_isfunction(vm, i))
				return std::unexpected("Return create, update and destroy functions");
		lua_pushvalue(vm, 1);
		if (candidate->Call(0, 0) != LUA_OK)
			return std::unexpected(candidate->Error());
		candidate->Created = true;
		m_Instances.insert_or_assign(id, std::move(candidate));
		return {};
	}

	auto ScriptRuntime::Update(UUID id, float dt, ActionState actions, float speed) -> std::expected<bool, std::string>
	{
		auto it = m_Instances.find(id);
		if (it == m_Instances.end())
			return std::unexpected("No running script");
		auto& instance = *it->second;
		auto entity = m_Scene->GetEntityByUUID(id);
		auto fail = [&](std::string error) -> std::expected<bool, std::string>
		{Destroy(id);return std::unexpected(std::move(error)); };
		if (!entity.IsValid() || entity.GetID() != instance.Generation || !entity.HasComponent<TransformComponent>())
			return fail("Stale script entity");
		auto* vm = instance.VM;
		lua_pushvalue(vm, 2);
		lua_pushnumber(vm, dt);
		lua_pushnumber(vm, actions.MoveX);
		lua_pushnumber(vm, actions.MoveY);
		lua_pushboolean(vm, actions.TriggerPressed);
		lua_pushnumber(vm, speed);
		if (instance.Call(5, 3) != LUA_OK)
			return fail(instance.Error());
		if (lua_type(vm, 4) != LUA_TNUMBER || lua_type(vm, 5) != LUA_TNUMBER || !lua_isboolean(vm, 6))
			return fail("Expected numeric x/y and boolean click");
		auto& pose = entity.GetComponent<TransformComponent>();
		const double x = pose.Position.x + lua_tonumber(vm, 4), y = pose.Position.y + lua_tonumber(vm, 5);
		if (!std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 1e7 || std::abs(y) > 1e7)
			return fail("Invalid movement");
		pose.Position.x = static_cast<float>(x);
		pose.Position.y = static_cast<float>(y);
		const bool click = lua_toboolean(vm, 6) != 0;
		lua_settop(vm, 3);
		return click;
	}

	void ScriptRuntime::Destroy(UUID id)
	{
		m_Instances.erase(id);
	}
} // namespace Mixture
