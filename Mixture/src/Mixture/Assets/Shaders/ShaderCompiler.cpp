#include "mxpch.hpp"
#include "Mixture/Assets/Shaders/ShaderCompiler.hpp"
#include "Mixture/Assets/Shaders/SlangShaderReflector.hpp"

#include "Mixture/Assets/AssetManager.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <optional>
#include <vector>

#include <slang/slang.h>
#include <slang/slang-com-ptr.h>

namespace Mixture
{
	namespace
	{
		struct CompilerState
		{
			Slang::ComPtr<slang::IGlobalSession> GlobalSession;
			bool Available = false;

			CompilerState()
			{
				// Create the Slang global session once during engine initialization
				const SlangResult res = slang::createGlobalSession(GlobalSession.writeRef());
				Available = SLANG_SUCCEEDED(res) && GlobalSession != nullptr;
			}
		};

		auto GetCompilerState() -> CompilerState&
		{
			static CompilerState state;
			return state;
		}

		auto GetReflector() -> SlangShaderReflector*
		{
			static Scope<SlangShaderReflector> reflector = CreateScope<SlangShaderReflector>();
			return reflector.get();
		}
	} // namespace

	auto ShaderCompiler::IsAvailable() -> bool
	{
		return GetCompilerState().Available;
	}

	auto ShaderCompiler::Compile(const std::string& source) -> Vector<uint8_t>
	{
		return CompileDetailed(source).Bytecode;
	}

	auto ShaderCompiler::Compile(const std::string& source, RHI::GraphicsAPI graphicsAPI) -> Vector<uint8_t>
	{
		return CompileDetailed(source, graphicsAPI).Bytecode;
	}

	auto ShaderCompiler::CompileDetailed(const std::string& source) -> ShaderCompileResult
	{
		return CompileDetailed(source, AssetManager::Get().GetGraphicsAPI());
	}

	static auto CompileProgram(const std::string& source, RHI::GraphicsAPI graphicsAPI, std::optional<RHI::ShaderStage> stage) -> ShaderCompileResult
	{
		ShaderCompileResult result;
		if (source.size() > std::numeric_limits<uint32_t>::max())
		{
			result.Diagnostics = "Shader source exceeds size limit";
			return result;
		}

		// Initialize Global Session
		Slang::ComPtr<slang::IGlobalSession> globalSession;
		if (SLANG_FAILED(slang::createGlobalSession(globalSession.writeRef())))
		{
			result.Diagnostics = "Failed to create Slang Global Session";
			return result;
		}

		// Configure the Target
		slang::TargetDesc targetDesc = {};
		targetDesc.profile = globalSession->findProfile("sm_6_5"); // Shader Model 6.5

		switch (graphicsAPI)
		{
		case RHI::GraphicsAPI::Vulkan:
			targetDesc.format = SLANG_SPIRV;
			break;
		case RHI::GraphicsAPI::Metal:
			targetDesc.format = SLANG_METAL;
			break;
		case RHI::GraphicsAPI::D3D12:
			targetDesc.format = SLANG_DXIL;
			break;

		case RHI::GraphicsAPI::None:
		default:
			result.Diagnostics = "No valid RHI::GraphicsAPI was selected";
			return result;
		}

		targetDesc.flags = 0;
#ifdef OPAL_DEBUG
		if (!stage)
			targetDesc.flags |= SLANG_TARGET_FLAG_GENERATE_WHOLE_PROGRAM;
#endif

		// Configure and Create the Compilation Session
		slang::SessionDesc sessionDesc = {};
		// Metal flattens descriptor sets. Ask the same Slang program for the
		// logical layout as well, without generating a second shader binary.
		std::array targets{targetDesc, targetDesc};
		targets[1].format = SLANG_SPIRV;
		sessionDesc.targets = targets.data();
		sessionDesc.targetCount = graphicsAPI == RHI::GraphicsAPI::Metal ? 2 : 1;
		sessionDesc.defaultMatrixLayoutMode = SLANG_MATRIX_LAYOUT_COLUMN_MAJOR;

		Slang::ComPtr<slang::ISession> session;
		if (SLANG_FAILED(globalSession->createSession(sessionDesc, session.writeRef())) || !session)
		{
			result.Diagnostics = "Failed to create Slang compilation session";
			return result;
		}

		// Load and Compile the Shader Module
		Slang::ComPtr<slang::IBlob> diagnosticsBlob;
		slang::IModule* module = session->loadModuleFromSourceString(
			"ShaderModule",
			"Shader.slang",
			source.c_str(),
			diagnosticsBlob.writeRef());

		if (diagnosticsBlob && diagnosticsBlob->getBufferSize() > 0)
		{
			result.Diagnostics.assign(
				static_cast<const char*>(diagnosticsBlob->getBufferPointer()),
				diagnosticsBlob->getBufferSize());
		}

		if (!module)
		{
			if (!result.Diagnostics.empty())
				OPAL_ERROR("AssetManager", "Shader compile error: {}", result.Diagnostics);
			else
				result.Diagnostics = "Slang failed to compile the module without diagnostics";
			return result;
		}

		std::vector<slang::IComponentType*> components;
		components.push_back(module);

		SlangInt definedEpCount = module->getDefinedEntryPointCount();
		std::vector<Slang::ComPtr<slang::IEntryPoint>> entryPoints(definedEpCount);

		for (SlangInt32 i = 0; i < definedEpCount; i++)
		{
			module->getDefinedEntryPoint(i, entryPoints[i].writeRef());
			components.push_back(entryPoints[i].get());
		}

		Slang::ComPtr<slang::IComponentType> linkedProgram;
		const auto linkResult = session->createCompositeComponentType(
			components.data(),
			components.size(),
			linkedProgram.writeRef());

		if (SLANG_FAILED(linkResult) || !linkedProgram)
		{
			result.Diagnostics = "Failed to compose Slang shader program";
			return result;
		}

		// Generate Target Code
		Slang::ComPtr<slang::IBlob> codeBlob;
		Slang::ComPtr<slang::IBlob> targetDiagnosticsBlob;

		std::optional<SlangInt> index;
		if (stage)
		{
			auto* layout = linkedProgram->getLayout();
			for (SlangInt i = 0; layout && i < definedEpCount; ++i)
			{
				auto* entry = layout->getEntryPointByIndex(static_cast<unsigned>(i));
				if (!entry)
					continue;
				auto kind = entry->getStage();
				if (!((*stage == RHI::ShaderStage::Vertex && kind == SLANG_STAGE_VERTEX) ||
					  (*stage == RHI::ShaderStage::Fragment && kind == SLANG_STAGE_FRAGMENT) ||
					  (*stage == RHI::ShaderStage::Compute && kind == SLANG_STAGE_COMPUTE)))
					continue;
				if (index)
				{
					result.Diagnostics = "Ambiguous DXIL stage";
					return result;
				}
				index = i;
			}
			if (!index)
			{
				result.Diagnostics = "Missing DXIL stage";
				return result;
			}
		}
		const SlangResult targetResult = index ? linkedProgram->getEntryPointCode(*index, 0, codeBlob.writeRef(), targetDiagnosticsBlob.writeRef()) : linkedProgram->getTargetCode(0, codeBlob.writeRef(), targetDiagnosticsBlob.writeRef());

		if (targetDiagnosticsBlob && targetDiagnosticsBlob->getBufferSize() > 0)
		{
			std::string targetDiag(
				static_cast<const char*>(targetDiagnosticsBlob->getBufferPointer()),
				targetDiagnosticsBlob->getBufferSize());

			if (result.Diagnostics.empty())
				result.Diagnostics = targetDiag;
			else
				result.Diagnostics += "\n" + targetDiag;
		}

		if (SLANG_FAILED(targetResult) || !codeBlob)
		{
			if (!result.Diagnostics.empty())
				OPAL_ERROR("AssetManager", "Shader target generation error: {}", result.Diagnostics);
			else
				result.Diagnostics = "Slang failed to generate target bytecode";
			return result;
		}

		if (!result.Diagnostics.empty())
			OPAL_WARN("AssetManager", "Shader compile diagnostics: {}", result.Diagnostics);

		result.Bytecode.resize(codeBlob->getBufferSize());
		memcpy(result.Bytecode.data(), codeBlob->getBufferPointer(), codeBlob->getBufferSize());

		if (const auto reflector = GetReflector())
		{
			result.Reflection = reflector->Reflect(linkedProgram->getLayout());
			if (graphicsAPI == RHI::GraphicsAPI::Metal)
			{
				const auto logical = reflector->Reflect(linkedProgram->getLayout(1));
				auto mapSlots = [&](auto& resources, const auto& declarations) -> bool
				{
					for (auto& resource : resources)
					{
						const auto it = std::ranges::find(declarations, resource.Name,
														  [](const auto& decl) -> const auto&
														  { return decl.Name; });
						if (it == declarations.end())
						{
							result.Diagnostics += "Missing logical binding for " + resource.Name;
							return false;
						}
						resource.NativeBinding = resource.Binding;
						resource.Binding = it->Binding;
						resource.Set = it->Set;
					}
					return true;
				};
				auto& native = result.Reflection;
				if (native.Material.Mode != logical.Material.Mode)
				{
					result.Diagnostics += "Material argument buffer does not match its logical layout";
					result.Bytecode.clear();
				}
				if (!mapSlots(native.UniformBuffers, logical.UniformBuffers) || !mapSlots(native.Textures, logical.Textures) || !mapSlots(native.Samplers, logical.Samplers) || !mapSlots(native.StorageBuffers, logical.StorageBuffers) || !mapSlots(native.StorageImages, logical.StorageImages))
					result.Bytecode.clear();
			}
		}
		else
		{
			result.Diagnostics += result.Diagnostics.empty() ? "Shader reflection is unavailable" : "\nShader reflection is unavailable";
		}

		if (!result.Reflection.ValidMaterialLayout())
		{
			result.Diagnostics += "Material shader requires matched image and sampler bindings at set 3";
			result.Bytecode.clear();
		}
		return result;
	}

	auto ShaderCompiler::CompileDetailed(const std::string& source, RHI::GraphicsAPI graphicsAPI) -> ShaderCompileResult
	{
		return CompileProgram(source, graphicsAPI, std::nullopt);
	}

	auto ShaderCompiler::CompileDxilStage(const std::string& source, RHI::ShaderStage stage) -> ShaderCompileResult
	{
		return CompileProgram(source, RHI::GraphicsAPI::D3D12, stage);
	}
} // namespace Mixture
