#include "mxpch.hpp"
#include "Mixture/Assets/AssetFileResolver.hpp"

#if defined(OPAL_PLATFORM_DARWIN)
#include <mach-o/dyld.h>
#include <array>
#include <climits>
#endif

namespace Mixture
{
	namespace
	{
		auto IsPathWithin(const std::filesystem::path& root, const std::filesystem::path& candidate) -> bool
		{
			auto rootIt = root.begin();
			auto candidateIt = candidate.begin();
			for (; rootIt != root.end(); ++rootIt, ++candidateIt)
			{
				if (candidateIt == candidate.end() || *candidateIt != *rootIt)
					return false;
			}
			return true;
		}

		class FileSystemAssetFileResolver final : public IAssetFileResolver
		{
		public:
			explicit FileSystemAssetFileResolver(std::filesystem::path root)
				: m_Root(std::move(root))
			{
			}

			[[nodiscard]] auto Resolve(AssetType type, const std::filesystem::path& path) const -> std::optional<std::filesystem::path> override
			{
				if (m_Root.empty() || path.empty() || path.is_absolute() || type <= AssetType::None || type >= AssetType::Count)
					return std::nullopt;

				std::error_code error;
				const std::filesystem::path typeRoot = std::filesystem::weakly_canonical(
					m_Root / Utils::AssetTypeToString(type), error);
				if (error)
					return std::nullopt;

				const std::filesystem::path candidate = std::filesystem::weakly_canonical(typeRoot / path, error);
				if (error || !IsPathWithin(typeRoot, candidate))
					return std::nullopt;
				return candidate;
			}

		private:
			std::filesystem::path m_Root;
		};

	} // namespace

	auto IAssetFileResolver::DefaultRoot() -> std::filesystem::path
	{
		const std::filesystem::path local = "Assets";
#if defined(OPAL_PLATFORM_DARWIN)
		if (!std::filesystem::is_directory(local))
		{
			std::array<char, PATH_MAX> path;
			uint32_t size = path.size();
			if (_NSGetExecutablePath(path.data(), &size) == 0)
			{
				const auto executable = std::filesystem::weakly_canonical(path.data());
				return executable.parent_path().parent_path() / "Resources" / "Assets";
			}
		}
#endif
		return local;
	}

	auto IAssetFileResolver::Create(const std::filesystem::path& root) -> Ref<IAssetFileResolver>
	{
		return CreateRef<FileSystemAssetFileResolver>(root);
	}
} // namespace Mixture
