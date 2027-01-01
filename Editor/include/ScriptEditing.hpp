#pragma once
#include "Mixture/Scene/Components.hpp"
#include <cmath>
#include <string>
#include <string_view>

namespace Mixture
{
	inline constexpr std::string_view PlayerTemplate = R"cs(public sealed class Player : Script
{
    public override (float X, float Y, bool Click) Update(
        float dt, float x, float y, bool trigger, float speed)
    {
        float step = dt * speed * Parameter("boost", 1f);
        return (x * step, y * step, trigger);
    }
}
)cs";

	/** Return true when the Inspector must commit its edited component copy. */
	inline bool SetScriptParameter(MeshRendererComponent& mesh, const std::string& name, float value)
	{
		auto& fields = mesh.ScriptParameters;
		if (name.empty() || name.size() > 64 || !std::isfinite(value))
			return false;
		auto it = fields.find(name);
		if (it == fields.end() ? fields.size() >= 32 : it->second == value)
			return false;
		fields.insert_or_assign(name, value);
		return true;
	}
} // namespace Mixture
