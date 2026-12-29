#include "mxpch.hpp"
#include "Mixture/Core/Version.hpp"

namespace Mixture
{
	Version GetVersion()
	{
		return {
			.Major = MIXTURE_VERSION_MAJOR,
			.Minor = MIXTURE_VERSION_MINOR,
			.Patch = MIXTURE_VERSION_PATCH};
	}

	std::string_view GetVersionString()
	{
		return MIXTURE_VERSION;
	}
} // namespace Mixture
