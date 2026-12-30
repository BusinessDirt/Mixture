#include "mxpch.hpp"
#include "Mixture/Core/Version.hpp"

namespace Mixture
{
	auto GetVersion() -> Version
	{
		return {
			.Major = MIXTURE_VERSION_MAJOR,
			.Minor = MIXTURE_VERSION_MINOR,
			.Patch = MIXTURE_VERSION_PATCH};
	}

	auto GetVersionString() -> std::string_view
	{
		return MIXTURE_VERSION;
	}
} // namespace Mixture
