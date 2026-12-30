#include "mxpch.hpp"
#include "Mixture/Assets/Shaders/ShaderSerializer.hpp"

#include "Mixture/Assets/Shaders/ShaderAsset.hpp"
#include "Mixture/Assets/Shaders/ShaderCompiler.hpp"

namespace Mixture
{
	auto ShaderSerializer::Load(const Vector<char>& data, const AssetMetadata& metadata) -> Ref<IAsset>
	{
		if (data.empty())
			return nullptr;

		size_t fileSize = data.size();

		Ref<ShaderAsset> conventional, indexed;
        ShaderCompileResult compilation;
		std::vector<uint8_t> compiledBlob;
		std::string ext = metadata.FilePath.extension().string();

		if (ext == ".slang")
		{
			// --- PATH: COMPILE SOURCE ---
			// Construct string from data (careful if not null terminated)
			std::string sourceCode(data.begin(), data.end());

			compilation = ShaderCompiler::CompileDetailed(sourceCode);
			compiledBlob = std::move(compilation.Bytecode);
            if (!compiledBlob.empty() && sourceCode.contains("#ifndef MX_MATERIAL_MODE"))
            {
                auto variant = [&](RHI::MaterialMode mode) -> Ref<ShaderAsset>
                {
                    const std::string define = mode == RHI::MaterialMode::Indexed ?
                        "#define MX_MATERIAL_MODE 2\n" : "#define MX_MATERIAL_MODE 1\n";
                    auto result = ShaderCompiler::CompileDetailed(define + sourceCode);
                    if (!result.Succeeded() || result.Reflection.Material.Mode != mode)
                    {
                        OPAL_ERROR("AssetManager", "Invalid material layout for {}: {}", metadata.FilePath.string(), result.Diagnostics);
                        return {};
                    }
                    return CreateRef<ShaderAsset>(metadata.ID, metadata.FilePath.filename().string(),
                                                  std::move(result.Bytecode), std::move(result.Reflection));
                };
                conventional = variant(RHI::MaterialMode::Conventional);
                indexed = variant(RHI::MaterialMode::Indexed);
                if (!conventional || !indexed)
                    return {};
            }

			if (compiledBlob.empty())
			{
				OPAL_ERROR("AssetManager", "Shader Compilation Failed: {}", metadata.FilePath.string());
				return nullptr;
			}
		}
		else
		{
			compiledBlob.resize(fileSize);
			memcpy(compiledBlob.data(), data.data(), fileSize);
		}

		return CreateRef<ShaderAsset>(metadata.ID, metadata.FilePath.filename().string(),
									  std::move(compiledBlob), std::move(compilation.Reflection), std::move(conventional), std::move(indexed));
	}
} // namespace Mixture
