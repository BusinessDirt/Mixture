#include "mxpch.hpp"
#include "Platform/Vulkan/Pipeline/Pipeline.hpp"

#include "Platform/Vulkan/Pipeline/Shader.hpp"

#include "Platform/Vulkan/Device.hpp"

#include <stdexcept>

namespace Mixture::Vulkan
{
    namespace
    {
        vk::DescriptorType MapDescriptorType(ShaderReflectionData::ResourceType type)
        {
            switch (type)
            {
                case ShaderReflectionData::ResourceType::UniformBuffer: return vk::DescriptorType::eUniformBuffer;
                case ShaderReflectionData::ResourceType::StorageBuffer: return vk::DescriptorType::eStorageBuffer;
                case ShaderReflectionData::ResourceType::StorageImage: return vk::DescriptorType::eStorageImage;
                case ShaderReflectionData::ResourceType::Sampler: return vk::DescriptorType::eSampler;
                case ShaderReflectionData::ResourceType::InputAttachment: return vk::DescriptorType::eInputAttachment;
                default: return vk::DescriptorType::eCombinedImageSampler;
            }
        }
    }

    PipelineLayoutDescription BuildPipelineLayoutDescription(
        const Vector<std::pair<const ShaderReflectionData*, RHI::ShaderStage>>& shaders)
    {
        PipelineLayoutDescription result;
        for (const auto& [reflection, stage] : shaders)
        {
            if (!reflection) continue;
            const vk::ShaderStageFlags stageFlags = EnumMapper::MapShaderStage(stage);
            auto addResources = [&](const auto& resources)
            {
                for (const auto& resource : resources)
                {
                    if (result.Sets.size() <= resource.Set) result.Sets.resize(resource.Set + 1);
                    auto& bindings = result.Sets[resource.Set];
                    const auto existing = std::find_if(bindings.begin(), bindings.end(),
                        [&](const auto& binding) { return binding.binding == resource.Binding; });
                    const vk::DescriptorType type = MapDescriptorType(resource.Type);
                    if (existing == bindings.end())
                    {
                        bindings.push_back(vk::DescriptorSetLayoutBinding(
                            resource.Binding, type, std::max(1u, resource.Count), stageFlags));
                    }
                    else
                    {
                        if (existing->descriptorType != type)
                            throw std::invalid_argument("Reflected descriptor binding type mismatch across shader stages");
                        existing->stageFlags |= stageFlags;
                        existing->descriptorCount = std::max(existing->descriptorCount, std::max(1u, resource.Count));
                    }
                }
            };
            addResources(reflection->UniformBuffers);
            addResources(reflection->StorageBuffers);
            addResources(reflection->Textures);
            addResources(reflection->StorageImages);
            addResources(reflection->Samplers);

            for (const auto& reflectedRange : reflection->PushConstants)
            {
                const auto existing = std::find_if(result.PushConstants.begin(), result.PushConstants.end(),
                    [&](const auto& range) { return range.offset == reflectedRange.Offset && range.size == reflectedRange.Size; });
                if (existing == result.PushConstants.end())
                    result.PushConstants.push_back(vk::PushConstantRange(stageFlags, reflectedRange.Offset, reflectedRange.Size));
                else
                    existing->stageFlags |= stageFlags;
            }
        }
        for (auto& set : result.Sets)
            std::sort(set.begin(), set.end(), [](const auto& a, const auto& b) { return a.binding < b.binding; });
        return result;
    }

    Pipeline::Pipeline(Ref<Device> device, const RHI::PipelineDesc& desc)
        : m_Device(std::move(device))
    {
        if (!m_Device) throw std::invalid_argument("Pipeline requires an owning device");
        vk::Device vkDevice = m_Device->GetHandle();

        Vector<vk::PipelineShaderStageCreateInfo> shaderStages;
        auto* vertexShader = dynamic_cast<Shader*>(desc.VertexShader);
        auto* fragmentShader = dynamic_cast<Shader*>(desc.FragmentShader);

        if (!vertexShader || !vertexShader->IsValid())
            throw std::invalid_argument("A valid Vulkan vertex shader is required");
        if (desc.FragmentShader && (!fragmentShader || !fragmentShader->IsValid()))
            throw std::invalid_argument("The fragment shader is not a valid Vulkan shader");

        if (&vertexShader->GetDevice() != m_Device.get()
            || (fragmentShader && &fragmentShader->GetDevice() != m_Device.get()))
        {
            throw std::invalid_argument("Pipeline shaders must belong to the pipeline device");
        }

        shaderStages.push_back(vertexShader->CreateInfo());
        if (fragmentShader) shaderStages.push_back(fragmentShader->CreateInfo());

        m_ReflectionData = &vertexShader->GetReflectionData();

        vk::PipelineVertexInputStateCreateInfo vertexInputInfo;
        Vector<vk::VertexInputBindingDescription> bindingDescriptions;
        Vector<vk::VertexInputAttributeDescription> attributeDescriptions;

        const auto layout = RHI::BuildVertexLayout(desc, *m_ReflectionData);
        if (!layout) throw std::invalid_argument("Invalid Vulkan vertex stream layout");
        const auto& limits = m_Device->GetPhysicalDevice().GetProperties().limits;
        for (const auto& attr : layout->Attributes)
        {
            const auto binding = desc.VertexBindings.empty() ? 0u : desc.VertexBindings[attr.Location];
            const auto format = EnumMapper::MapFormat(attr.PixelFormat);
            if (attr.Location >= limits.maxVertexInputAttributes || attr.Offset > limits.maxVertexInputAttributeOffset
                || binding >= limits.maxVertexInputBindings || layout->Strides[binding] > limits.maxVertexInputBindingStride
                || !(m_Device->GetPhysicalDevice().GetHandle().getFormatProperties(format).bufferFeatures
                    & vk::FormatFeatureFlagBits::eVertexBuffer))
                throw std::invalid_argument("Unsupported Vulkan vertex attribute or binding");
            attributeDescriptions.emplace_back(attr.Location, binding, format, attr.Offset);
        }
        for (uint32_t binding = 0; binding < layout->Strides.size(); ++binding)
        {
            if (layout->Strides[binding])
                bindingDescriptions.emplace_back(binding, layout->Strides[binding], vk::VertexInputRate::eVertex);
        }
        vertexInputInfo.setVertexBindingDescriptions(bindingDescriptions);
        vertexInputInfo.setVertexAttributeDescriptions(attributeDescriptions);

        // Input Assembly
        vk::PipelineInputAssemblyStateCreateInfo inputAssembly;
        inputAssembly.topology = EnumMapper::MapTopology(desc.Topology);
        inputAssembly.primitiveRestartEnable = VK_FALSE;

        // Dynamic viewport and scissor
        vk::PipelineViewportStateCreateInfo viewportState;
        viewportState.viewportCount = 1;
        viewportState.scissorCount = 1;

        Vector<vk::DynamicState> dynamicStates = { vk::DynamicState::eViewport, vk::DynamicState::eScissor };
        vk::PipelineDynamicStateCreateInfo dynamicStateInfo;
        dynamicStateInfo.setDynamicStates(dynamicStates);

        // Rasterizer
        vk::PipelineRasterizationStateCreateInfo rasterizer;
        rasterizer.depthClampEnable = VK_FALSE;
        rasterizer.rasterizerDiscardEnable = VK_FALSE;
        rasterizer.polygonMode = EnumMapper::MapPolygonMode(desc.Rasterizer.polygonMode);
        rasterizer.lineWidth = desc.Rasterizer.lineWidth;
        rasterizer.cullMode = EnumMapper::MapCullMode(desc.Rasterizer.cullMode);
        rasterizer.frontFace = EnumMapper::MapFrontFace(desc.Rasterizer.frontFace);
        rasterizer.depthBiasEnable = VK_FALSE;

        // TODO: add Multisampling support
        vk::PipelineMultisampleStateCreateInfo multisampling;
        multisampling.sampleShadingEnable = VK_FALSE;
        multisampling.rasterizationSamples = vk::SampleCountFlagBits::e1;

        vk::PipelineDepthStencilStateCreateInfo depthStencil;
        depthStencil.depthTestEnable = desc.DepthStencil.depthTest;
        depthStencil.depthWriteEnable = desc.DepthStencil.depthWrite;
        depthStencil.depthCompareOp = EnumMapper::MapCompareOp(desc.DepthStencil.depthCompareOp);
        const auto& state = desc.DepthStencil;
        if (state.stencilTest && !RHI::HasStencil(desc.DepthAttachmentFormat))
            throw std::invalid_argument("Stencil testing requires a combined depth/stencil attachment");
        depthStencil.stencilTestEnable = state.stencilTest;
        depthStencil.front.compareOp = EnumMapper::MapCompareOp(state.stencilCompareOp);
        depthStencil.front.passOp = state.replaceOnPass ? vk::StencilOp::eReplace : vk::StencilOp::eKeep;
        depthStencil.front.reference = state.stencilReference;
        depthStencil.front.compareMask = state.stencilReadMask;
        depthStencil.front.writeMask = state.stencilWriteMask;
        depthStencil.back = depthStencil.front;

        // Create one blend attachment per render target
        Vector<vk::PipelineColorBlendAttachmentState> blendAttachments;
        for (const auto& format : desc.ColorAttachmentFormats)
        {
            const auto native = EnumMapper::MapFormat(format);
            if (native == vk::Format::eUndefined || RHI::IsDepthFormat(format))
                throw std::invalid_argument("Invalid Vulkan color attachment format");
            const auto features = m_Device->GetPhysicalDevice().GetHandle().getFormatProperties(native).optimalTilingFeatures;
            if (!(features & vk::FormatFeatureFlagBits::eColorAttachment))
                throw std::invalid_argument("Device does not support this color attachment format");
            if (desc.Blend.enabled && (!RHI::IsBlendable(format)
                || !(features & vk::FormatFeatureFlagBits::eColorAttachmentBlend)))
                throw std::invalid_argument("Device does not support blending for " + std::string(RHI::ToString(format)));

            vk::PipelineColorBlendAttachmentState colorBlendAttachment;
            colorBlendAttachment.blendEnable = desc.Blend.enabled;
            colorBlendAttachment.colorWriteMask = vk::ColorComponentFlagBits::eR
                                                | vk::ColorComponentFlagBits::eG
                                                | vk::ColorComponentFlagBits::eB
                                                | vk::ColorComponentFlagBits::eA;

            if (desc.Blend.enabled)
            {
                colorBlendAttachment.srcColorBlendFactor = EnumMapper::MapBlendFactor(desc.Blend.srcColor);
                colorBlendAttachment.dstColorBlendFactor = EnumMapper::MapBlendFactor(desc.Blend.dstColor);
                colorBlendAttachment.colorBlendOp = EnumMapper::MapBlendOp(desc.Blend.colorOp);
                colorBlendAttachment.srcAlphaBlendFactor = EnumMapper::MapBlendFactor(desc.Blend.srcAlpha);
                colorBlendAttachment.dstAlphaBlendFactor = EnumMapper::MapBlendFactor(desc.Blend.dstAlpha);
                colorBlendAttachment.alphaBlendOp = EnumMapper::MapBlendOp(desc.Blend.alphaOp);
            }

            blendAttachments.push_back(colorBlendAttachment);
        }

        vk::PipelineColorBlendStateCreateInfo colorBlending;
        colorBlending.logicOpEnable = VK_FALSE;
        colorBlending.setAttachments(blendAttachments);

        Vector<std::pair<const ShaderReflectionData*, RHI::ShaderStage>> reflectedShaders{
            { &vertexShader->GetReflectionData(), RHI::ShaderStage::Vertex }
        };
        if (fragmentShader)
            reflectedShaders.push_back({ &fragmentShader->GetReflectionData(), RHI::ShaderStage::Fragment });
        const auto layoutDescription = BuildPipelineLayoutDescription(reflectedShaders);

        try
        {
            for (const auto& bindings : layoutDescription.Sets)
            {
                vk::DescriptorSetLayoutCreateInfo setInfo({}, bindings);
                m_DescriptorSetLayouts.push_back(vkDevice.createDescriptorSetLayout(setInfo));
            }

        vk::PipelineLayoutCreateInfo pipelineLayoutInfo;
        pipelineLayoutInfo.setSetLayouts(m_DescriptorSetLayouts);
        m_PushConstantRanges = layoutDescription.PushConstants;
        pipelineLayoutInfo.setPushConstantRanges(m_PushConstantRanges);

            m_Layout = vkDevice.createPipelineLayout(pipelineLayoutInfo);

        vk::PipelineRenderingCreateInfo renderingInfo;
        Vector<vk::Format> colorFormats;
        for(auto f : desc.ColorAttachmentFormats) colorFormats.push_back(EnumMapper::MapFormat(f));

        renderingInfo.setColorAttachmentFormats(colorFormats);
        if (desc.DepthAttachmentFormat != RHI::Format::Undefined)
            renderingInfo.depthAttachmentFormat = EnumMapper::MapFormat(desc.DepthAttachmentFormat);

        if (RHI::HasStencil(desc.DepthAttachmentFormat))
            renderingInfo.stencilAttachmentFormat = renderingInfo.depthAttachmentFormat;

        vk::GraphicsPipelineCreateInfo pipelineInfo;
        pipelineInfo.stageCount = static_cast<uint32_t>(shaderStages.size());
        pipelineInfo.pStages = shaderStages.data();
        pipelineInfo.pVertexInputState = &vertexInputInfo;
        pipelineInfo.pInputAssemblyState = &inputAssembly;
        pipelineInfo.pViewportState = &viewportState;
        pipelineInfo.pRasterizationState = &rasterizer;
        pipelineInfo.pMultisampleState = &multisampling;
        pipelineInfo.pDepthStencilState = &depthStencil;
        pipelineInfo.pColorBlendState = &colorBlending;
        pipelineInfo.pDynamicState = &dynamicStateInfo;
        pipelineInfo.layout = m_Layout;
        pipelineInfo.renderPass = nullptr;
        pipelineInfo.pNext = &renderingInfo;

        auto result = vkDevice.createGraphicsPipeline(nullptr, pipelineInfo);

        if (result.result != vk::Result::eSuccess)
            throw std::runtime_error("Failed to create Vulkan graphics pipeline: " + vk::to_string(result.result));
        else
            m_Handle = result.value;
        }
        catch (...)
        {
            if (m_Handle) vkDevice.destroyPipeline(m_Handle);
            if (m_Layout) vkDevice.destroyPipelineLayout(m_Layout);
            for (const auto layout : m_DescriptorSetLayouts) vkDevice.destroyDescriptorSetLayout(layout);
            m_Handle = nullptr;
            m_Layout = nullptr;
            m_DescriptorSetLayouts.clear();
            throw;
        }
    }

    Pipeline::~Pipeline()
    {
        vk::Device vkDevice = m_Device->GetHandle();

        if (m_Handle) vkDevice.destroyPipeline(m_Handle);
        if (m_Layout) vkDevice.destroyPipelineLayout(m_Layout);
        for (const auto layout : m_DescriptorSetLayouts) vkDevice.destroyDescriptorSetLayout(layout);
    }

    const vk::PushConstantRange* Pipeline::FindPushConstantRange(vk::ShaderStageFlags stage, uint32_t size) const
    {
        const auto range = std::find_if(m_PushConstantRanges.begin(), m_PushConstantRanges.end(),
            [&](const auto& candidate) { return (candidate.stageFlags & stage) == stage && size <= candidate.size; });
        return range == m_PushConstantRanges.end() ? nullptr : &*range;
    }
}
