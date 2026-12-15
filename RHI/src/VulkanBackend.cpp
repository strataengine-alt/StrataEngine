#include "RHI/VulkanBackend.hpp"
#include "Core/StrataCompat.hpp"

#if defined(STRATA_HAS_VULKAN) && STRATA_HAS_VULKAN
    #define VK_USE_PLATFORM_WIN32_KHR
    #include <Windows.h>
    #include <vulkan/vulkan.h>
    #include <algorithm>
    #include <cstring>
    #include <vector>
#endif

namespace StrataEngine::RHI {

bool VulkanRHIDevice::IsCompiledWithVulkanSDK() noexcept {
#if defined(STRATA_HAS_VULKAN) && STRATA_HAS_VULKAN
    return true;
#else
    return false;
#endif
}

#if defined(STRATA_HAS_VULKAN) && STRATA_HAS_VULKAN

namespace {

VkImageLayout ToVkImageLayout(ResourceState s) noexcept {
    switch (s) {
        case ResourceState::ShaderResource:  return VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        case ResourceState::UnorderedAccess: return VK_IMAGE_LAYOUT_GENERAL;
        case ResourceState::RenderTarget:    return VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        case ResourceState::DepthWrite:      return VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        case ResourceState::DepthRead:       return VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL;
        case ResourceState::CopySource:      return VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        case ResourceState::CopyDest:        return VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        case ResourceState::Present:         return VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        default:                             return VK_IMAGE_LAYOUT_UNDEFINED;
    }
}

struct VkBufferEntry {
    VkBuffer       buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    u64            size   = 0;
    u32            stride = 0;
    u32            generation = 0;
    void*          mapped = nullptr;
};

struct VkTextureEntry {
    VkImage        image  = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView    view   = VK_NULL_HANDLE;
    u32            width  = 0;
    u32            height = 0;
    u32            generation = 0;
};

struct VkPipelineEntry {
    VkPipeline       pipeline = VK_NULL_HANDLE;
    VkPipelineLayout layout   = VK_NULL_HANDLE;
    u32              generation = 0;
};

class VulkanRHICommandList final : public IRHICommandList {
public:
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    const std::vector<VkBufferEntry>*   buffers   = nullptr;
    const std::vector<VkTextureEntry>*  textures  = nullptr;
    const std::vector<VkPipelineEntry>* pipelines = nullptr;

    void SetViewport(const ViewportRect& vp) noexcept override {
        if (!cmd) return;
        VkViewport v{ vp.x, vp.y, vp.width, vp.height, vp.minDepth, vp.maxDepth };
        vkCmdSetViewport(cmd, 0, 1, &v);
    }

    void SetScissor(const ScissorRect& rect) noexcept override {
        if (!cmd) return;
        VkRect2D r{ { rect.left, rect.top }, { static_cast<uint32_t>(std::max(0, rect.right - rect.left)), static_cast<uint32_t>(std::max(0, rect.bottom - rect.top)) } };
        vkCmdSetScissor(cmd, 0, 1, &r);
    }

    void BindGraphicsPipeline(Handle pipeline) noexcept override {
        if (!cmd || !pipelines || !pipeline.Valid() || pipeline.id >= pipelines->size()) return;
        const auto& p = (*pipelines)[pipeline.id];
        if (p.pipeline && p.generation == pipeline.generation) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.pipeline);
        }
    }

    void BindComputePipeline(Handle pipeline) noexcept override {
        if (!cmd || !pipelines || !pipeline.Valid() || pipeline.id >= pipelines->size()) return;
        const auto& p = (*pipelines)[pipeline.id];
        if (p.pipeline && p.generation == pipeline.generation) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p.pipeline);
        }
    }

    void BindVertexBuffer(Handle buffer, u32 slot) noexcept override {
        if (!cmd || !buffers || !buffer.Valid() || buffer.id >= buffers->size()) return;
        const auto& b = (*buffers)[buffer.id];
        if (b.buffer && b.generation == buffer.generation) {
            VkDeviceSize offset = 0;
            vkCmdBindVertexBuffers(cmd, slot, 1, &b.buffer, &offset);
        }
    }

    void BindIndexBuffer(Handle buffer) noexcept override {
        if (!cmd || !buffers || !buffer.Valid() || buffer.id >= buffers->size()) return;
        const auto& b = (*buffers)[buffer.id];
        if (b.buffer && b.generation == buffer.generation) {
            vkCmdBindIndexBuffer(cmd, b.buffer, 0, VK_INDEX_TYPE_UINT32);
        }
    }

    void Draw(u32 vertexCount, u32 instanceCount, u32 startVertex, u32 startInstance) noexcept override {
        if (cmd) vkCmdDraw(cmd, vertexCount, instanceCount, startVertex, startInstance);
    }

    void DrawIndexed(u32 indexCount, u32 instanceCount, u32 startIndex, i32 baseVertex, u32 startInstance) noexcept override {
        if (cmd) vkCmdDrawIndexed(cmd, indexCount, instanceCount, startIndex, baseVertex, startInstance);
    }

    void Dispatch(u32 groupX, u32 groupY, u32 groupZ) noexcept override {
        if (cmd) vkCmdDispatch(cmd, groupX, groupY, groupZ);
    }

    void TransitionTexture(Handle texture, ResourceState before, ResourceState after) noexcept override {
        if (!cmd || !textures || !texture.Valid() || texture.id >= textures->size() || before == after) return;
        const auto& t = (*textures)[texture.id];
        if (!t.image || t.generation != texture.generation) return;

        VkImageMemoryBarrier2 barrier{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
        barrier.srcStageMask  = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        barrier.dstStageMask  = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        barrier.oldLayout     = ToVkImageLayout(before);
        barrier.newLayout     = ToVkImageLayout(after);
        barrier.image         = t.image;
        barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS };

        VkDependencyInfo dep{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
        dep.imageMemoryBarrierCount = 1;
        dep.pImageMemoryBarriers = &barrier;
        vkCmdPipelineBarrier2(cmd, &dep);
    }

    void TransitionBuffer(Handle buffer, ResourceState before, ResourceState after) noexcept override {
        if (!cmd || !buffers || !buffer.Valid() || buffer.id >= buffers->size() || before == after) return;
        const auto& b = (*buffers)[buffer.id];
        if (!b.buffer || b.generation != buffer.generation) return;

        VkBufferMemoryBarrier2 barrier{ VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2 };
        barrier.srcStageMask  = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        barrier.dstStageMask  = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        barrier.buffer        = b.buffer;
        barrier.size          = VK_WHOLE_SIZE;

        VkDependencyInfo dep{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
        dep.bufferMemoryBarrierCount = 1;
        dep.pBufferMemoryBarriers = &barrier;
        vkCmdPipelineBarrier2(cmd, &dep);
    }

    void UavBarrier(Handle resource) noexcept override {
        TransitionBuffer(resource, ResourceState::UnorderedAccess, ResourceState::ShaderResource);
    }
};

} // namespace

struct VulkanRHIDevice::Impl {
    static constexpr u32 FRAME_COUNT = 2;

    VkInstance       instance       = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice         device         = VK_NULL_HANDLE;
    VkQueue          graphicsQueue  = VK_NULL_HANDLE;
    u32              graphicsFamily = 0;

    VkCommandPool    cmdPools[FRAME_COUNT]{};
    VkCommandBuffer  cmdBuffers[FRAME_COUNT]{};
    VkFence          inFlightFences[FRAME_COUNT]{};
    u32              currentFrame = 0;

    VulkanRHICommandList cmdList{};
    std::vector<VkBufferEntry>   buffers;
    std::vector<u32>             freeBuffers;
    std::vector<VkTextureEntry>  textures;
    std::vector<u32>             freeTextures;
    std::vector<VkPipelineEntry> pipelines;
    std::vector<u32>             freePipelines;

    u32 FindMemoryType(u32 typeFilter, VkMemoryPropertyFlags props) const noexcept {
        VkPhysicalDeviceMemoryProperties memProps{};
        vkGetPhysicalDeviceMemoryProperties(physicalDevice, &memProps);
        for (u32 i = 0; i < memProps.memoryTypeCount; ++i) {
            if ((typeFilter & (1u << i)) && ((memProps.memoryTypes[i].propertyFlags & props) == props)) {
                return i;
            }
        }
        return 0;
    }
};

VulkanRHIDevice::VulkanRHIDevice() : impl_(std::make_unique<Impl>()) {}
VulkanRHIDevice::~VulkanRHIDevice() { Shutdown(); }

bool VulkanRHIDevice::Initialize() {
    if (impl_->device) return true;

    VkApplicationInfo appInfo{ VK_STRUCTURE_TYPE_APPLICATION_INFO };
    appInfo.pApplicationName   = "StrataEngine";
    appInfo.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    appInfo.pEngineName        = "StrataEngine";
    appInfo.engineVersion      = VK_MAKE_VERSION(1, 0, 0);
    appInfo.apiVersion         = VK_API_VERSION_1_3;

    std::vector<const char*> extensions = { VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME };
    std::vector<const char*> layers;
#if STRATA_DEBUG
    layers.push_back("VK_LAYER_KHRONOS_validation");
#endif

    VkInstanceCreateInfo instInfo{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    instInfo.pApplicationInfo        = &appInfo;
    instInfo.enabledExtensionCount   = static_cast<u32>(extensions.size());
    instInfo.ppEnabledExtensionNames = extensions.data();
    instInfo.enabledLayerCount       = static_cast<u32>(layers.size());
    instInfo.ppEnabledLayerNames     = layers.data();

    if (vkCreateInstance(&instInfo, nullptr, &impl_->instance) != VK_SUCCESS) {
        // Retry without validation layer if not installed on host
        instInfo.enabledLayerCount = 0;
        if (vkCreateInstance(&instInfo, nullptr, &impl_->instance) != VK_SUCCESS) {
            lastError_ = "vkCreateInstance failed.";
            return false;
        }
    }

    u32 gpuCount = 0;
    vkEnumeratePhysicalDevices(impl_->instance, &gpuCount, nullptr);
    if (gpuCount == 0) {
        lastError_ = "No Vulkan 1.3 capable GPU found.";
        Shutdown();
        return false;
    }
    std::vector<VkPhysicalDevice> gpus(gpuCount);
    vkEnumeratePhysicalDevices(impl_->instance, &gpuCount, gpus.data());

    // Prefer discrete GPU
    impl_->physicalDevice = gpus[0];
    for (auto gpu : gpus) {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(gpu, &props);
        if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
            impl_->physicalDevice = gpu;
            break;
        }
    }

    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(impl_->physicalDevice, &props);
    caps_.backend                  = GraphicsBackend::Vulkan;
    caps_.deviceName               = props.deviceName;
    caps_.supportsDynamicRendering = true;
    caps_.supportsBindless         = true;
    caps_.maxMsaaSamples           = 8;

    u32 qfCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(impl_->physicalDevice, &qfCount, nullptr);
    std::vector<VkQueueFamilyProperties> qfs(qfCount);
    vkGetPhysicalDeviceQueueFamilyProperties(impl_->physicalDevice, &qfCount, qfs.data());
    for (u32 i = 0; i < qfCount; ++i) {
        if (qfs[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
            impl_->graphicsFamily = i;
            break;
        }
    }

    const f32 queuePriority = 1.0f;
    VkDeviceQueueCreateInfo qInfo{ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
    qInfo.queueFamilyIndex = impl_->graphicsFamily;
    qInfo.queueCount       = 1;
    qInfo.pQueuePriorities = &queuePriority;

    VkPhysicalDeviceVulkan13Features feat13{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
    feat13.dynamicRendering = VK_TRUE;
    feat13.synchronization2 = VK_TRUE;

    VkPhysicalDeviceVulkan12Features feat12{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
    feat12.pNext = &feat13;
    feat12.descriptorIndexing = VK_TRUE;
    feat12.runtimeDescriptorArray = VK_TRUE;
    feat12.descriptorBindingPartiallyBound = VK_TRUE;

    const char* devExts[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
    VkDeviceCreateInfo devInfo{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
    devInfo.pNext                   = &feat12;
    devInfo.queueCreateInfoCount    = 1;
    devInfo.pQueueCreateInfos       = &qInfo;
    devInfo.enabledExtensionCount   = 1;
    devInfo.ppEnabledExtensionNames = devExts;

    if (vkCreateDevice(impl_->physicalDevice, &devInfo, nullptr, &impl_->device) != VK_SUCCESS) {
        lastError_ = "vkCreateDevice (Vulkan 1.3 Dynamic Rendering + Sync2) failed.";
        Shutdown();
        return false;
    }

    vkGetDeviceQueue(impl_->device, impl_->graphicsFamily, 0, &impl_->graphicsQueue);

    for (u32 i = 0; i < Impl::FRAME_COUNT; ++i) {
        VkCommandPoolCreateInfo cpInfo{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
        cpInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        cpInfo.queueFamilyIndex = impl_->graphicsFamily;
        vkCreateCommandPool(impl_->device, &cpInfo, nullptr, &impl_->cmdPools[i]);

        VkCommandBufferAllocateInfo cbInfo{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        cbInfo.commandPool = impl_->cmdPools[i];
        cbInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cbInfo.commandBufferCount = 1;
        vkAllocateCommandBuffers(impl_->device, &cbInfo, &impl_->cmdBuffers[i]);

        VkFenceCreateInfo fInfo{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        fInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        vkCreateFence(impl_->device, &fInfo, nullptr, &impl_->inFlightFences[i]);
    }

    impl_->cmdList.buffers   = &impl_->buffers;
    impl_->cmdList.textures  = &impl_->textures;
    impl_->cmdList.pipelines = &impl_->pipelines;
    return true;
}

void VulkanRHIDevice::Shutdown() noexcept {
    if (!impl_) return;
    if (impl_->device) {
        vkDeviceWaitIdle(impl_->device);
        for (auto& b : impl_->buffers) {
            if (b.mapped) vkUnmapMemory(impl_->device, b.memory);
            if (b.buffer) vkDestroyBuffer(impl_->device, b.buffer, nullptr);
            if (b.memory) vkFreeMemory(impl_->device, b.memory, nullptr);
        }
        impl_->buffers.clear();
        for (auto& t : impl_->textures) {
            if (t.view)   vkDestroyImageView(impl_->device, t.view, nullptr);
            if (t.image)  vkDestroyImage(impl_->device, t.image, nullptr);
            if (t.memory) vkFreeMemory(impl_->device, t.memory, nullptr);
        }
        impl_->textures.clear();
        for (auto& p : impl_->pipelines) {
            if (p.pipeline) vkDestroyPipeline(impl_->device, p.pipeline, nullptr);
            if (p.layout)   vkDestroyPipelineLayout(impl_->device, p.layout, nullptr);
        }
        impl_->pipelines.clear();
        for (u32 i = 0; i < Impl::FRAME_COUNT; ++i) {
            if (impl_->inFlightFences[i]) vkDestroyFence(impl_->device, impl_->inFlightFences[i], nullptr);
            if (impl_->cmdPools[i])       vkDestroyCommandPool(impl_->device, impl_->cmdPools[i], nullptr);
            impl_->inFlightFences[i] = VK_NULL_HANDLE;
            impl_->cmdPools[i] = VK_NULL_HANDLE;
        }
        vkDestroyDevice(impl_->device, nullptr);
        impl_->device = VK_NULL_HANDLE;
    }
    if (impl_->instance) {
        vkDestroyInstance(impl_->instance, nullptr);
        impl_->instance = VK_NULL_HANDLE;
    }
}

Handle VulkanRHIDevice::CreateBuffer(const BufferDesc& desc) {
    if (!impl_->device || desc.size == 0) return {};
    VkBufferCreateInfo bInfo{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bInfo.size = desc.size;
    bInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    bInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (desc.usage == BufferUsage::Vertex)   bInfo.usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    if (desc.usage == BufferUsage::Index)    bInfo.usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    if (desc.usage == BufferUsage::Constant) bInfo.usage |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    if (desc.usage == BufferUsage::Storage)  bInfo.usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;

    VkBuffer buf = VK_NULL_HANDLE;
    if (vkCreateBuffer(impl_->device, &bInfo, nullptr, &buf) != VK_SUCCESS) return {};

    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(impl_->device, buf, &req);
    const VkMemoryPropertyFlags memFlags = (desc.cpuAccess == CpuAccess::None)
        ? VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT
        : (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

    VkMemoryAllocateInfo aInfo{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    aInfo.allocationSize  = req.size;
    aInfo.memoryTypeIndex = impl_->FindMemoryType(req.memoryTypeBits, memFlags);

    VkDeviceMemory mem = VK_NULL_HANDLE;
    if (vkAllocateMemory(impl_->device, &aInfo, nullptr, &mem) != VK_SUCCESS) {
        vkDestroyBuffer(impl_->device, buf, nullptr);
        return {};
    }
    vkBindBufferMemory(impl_->device, buf, mem, 0);

    u32 idx = 0;
    if (!impl_->freeBuffers.empty()) { idx = impl_->freeBuffers.back(); impl_->freeBuffers.pop_back(); }
    else { idx = static_cast<u32>(impl_->buffers.size()); impl_->buffers.emplace_back(); }

    auto& e = impl_->buffers[idx];
    e.buffer = buf; e.memory = mem; e.size = desc.size; e.stride = desc.stride;
    e.generation = (e.generation == 0) ? 1u : e.generation;
    return Handle{ idx, e.generation };
}

Handle VulkanRHIDevice::CreateBufferWithData(const BufferDesc& desc, const void* initialData, u64 dataSize) {
    BufferDesc d = desc;
    d.cpuAccess = CpuAccess::Write;
    Handle h = CreateBuffer(d);
    if (h.Valid() && initialData && dataSize > 0) {
        if (void* ptr = MapBuffer(h)) {
            std::memcpy(ptr, initialData, static_cast<size_t>(std::min(desc.size, dataSize)));
            UnmapBuffer(h);
        }
    }
    return h;
}

Handle VulkanRHIDevice::CreateTexture(const TextureDesc&) { return {}; }
Handle VulkanRHIDevice::CreatePipeline(const PipelineDesc&) { return {}; }
Handle VulkanRHIDevice::CreateComputePipeline(const ComputePipelineDesc&) { return {}; }
Handle VulkanRHIDevice::CreateSampler(const SamplerDesc&) { return {}; }

void* VulkanRHIDevice::MapBuffer(Handle handle) noexcept {
    if (!impl_->device || !handle.Valid() || handle.id >= impl_->buffers.size()) return nullptr;
    auto& e = impl_->buffers[handle.id];
    if (!e.memory || e.generation != handle.generation) return nullptr;
    if (!e.mapped) {
        vkMapMemory(impl_->device, e.memory, 0, e.size, 0, &e.mapped);
    }
    return e.mapped;
}

void VulkanRHIDevice::UnmapBuffer(Handle handle) noexcept {
    if (!impl_->device || !handle.Valid() || handle.id >= impl_->buffers.size()) return;
    auto& e = impl_->buffers[handle.id];
    if (e.mapped && e.generation == handle.generation) {
        vkUnmapMemory(impl_->device, e.memory);
        e.mapped = nullptr;
    }
}

void VulkanRHIDevice::DestroyBuffer(Handle handle) noexcept {
    if (!impl_->device || !handle.Valid() || handle.id >= impl_->buffers.size()) return;
    auto& e = impl_->buffers[handle.id];
    if (e.buffer && e.generation == handle.generation) {
        vkDeviceWaitIdle(impl_->device);
        if (e.mapped) { vkUnmapMemory(impl_->device, e.memory); e.mapped = nullptr; }
        vkDestroyBuffer(impl_->device, e.buffer, nullptr);
        vkFreeMemory(impl_->device, e.memory, nullptr);
        e.buffer = VK_NULL_HANDLE; e.memory = VK_NULL_HANDLE;
        e.generation++;
        impl_->freeBuffers.push_back(handle.id);
    }
}

void VulkanRHIDevice::DestroyTexture(Handle) noexcept {}
void VulkanRHIDevice::DestroyPipeline(Handle) noexcept {}

void VulkanRHIDevice::BeginFrame() noexcept {
    if (!impl_->device) return;
    const u32 f = impl_->currentFrame;
    vkWaitForFences(impl_->device, 1, &impl_->inFlightFences[f], VK_TRUE, UINT64_MAX);
    vkResetFences(impl_->device, 1, &impl_->inFlightFences[f]);
    vkResetCommandPool(impl_->device, impl_->cmdPools[f], 0);
    VkCommandBufferBeginInfo bi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(impl_->cmdBuffers[f], &bi);
    impl_->cmdList.cmd = impl_->cmdBuffers[f];
}

void VulkanRHIDevice::EndFrame() noexcept {
    if (!impl_->device) return;
    const u32 f = impl_->currentFrame;
    vkEndCommandBuffer(impl_->cmdBuffers[f]);
    VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.commandBufferCount = 1;
    si.pCommandBuffers = &impl_->cmdBuffers[f];
    vkQueueSubmit(impl_->graphicsQueue, 1, &si, impl_->inFlightFences[f]);
    impl_->currentFrame = (impl_->currentFrame + 1u) % Impl::FRAME_COUNT;
}

void VulkanRHIDevice::WaitForGPU() noexcept {
    if (impl_->device) vkDeviceWaitIdle(impl_->device);
}

u32 VulkanRHIDevice::GetCurrentFrameIndex() const noexcept { return impl_->currentFrame; }
IRHICommandList* VulkanRHIDevice::GetCommandList() noexcept { return &impl_->cmdList; }
std::unique_ptr<IRHISwapChain> VulkanRHIDevice::CreateSwapChain() { return nullptr; }

#else

struct VulkanRHIDevice::Impl {};

VulkanRHIDevice::VulkanRHIDevice() : impl_(std::make_unique<Impl>()) {
    caps_.backend = GraphicsBackend::Vulkan;
    caps_.deviceName = "Vulkan 1.3 (SDK no instalado en host)";
}

VulkanRHIDevice::~VulkanRHIDevice() = default;

bool VulkanRHIDevice::Initialize() {
    lastError_ = "StrataRHI fue compilado sin LunarG Vulkan SDK (STRATA_HAS_VULKAN=0). Instala Vulkan SDK 1.3+ y reconfigura CMake.";
    return false;
}

void VulkanRHIDevice::Shutdown() noexcept {}
Handle VulkanRHIDevice::CreateBuffer(const BufferDesc&) { return {}; }
Handle VulkanRHIDevice::CreateBufferWithData(const BufferDesc&, const void*, u64) { return {}; }
Handle VulkanRHIDevice::CreateTexture(const TextureDesc&) { return {}; }
Handle VulkanRHIDevice::CreatePipeline(const PipelineDesc&) { return {}; }
Handle VulkanRHIDevice::CreateComputePipeline(const ComputePipelineDesc&) { return {}; }
Handle VulkanRHIDevice::CreateSampler(const SamplerDesc&) { return {}; }
void* VulkanRHIDevice::MapBuffer(Handle) noexcept { return nullptr; }
void  VulkanRHIDevice::UnmapBuffer(Handle) noexcept {}
void  VulkanRHIDevice::DestroyBuffer(Handle) noexcept {}
void  VulkanRHIDevice::DestroyTexture(Handle) noexcept {}
void  VulkanRHIDevice::DestroyPipeline(Handle) noexcept {}
void  VulkanRHIDevice::BeginFrame() noexcept {}
void  VulkanRHIDevice::EndFrame() noexcept {}
void  VulkanRHIDevice::WaitForGPU() noexcept {}
u32   VulkanRHIDevice::GetCurrentFrameIndex() const noexcept { return 0; }
IRHICommandList* VulkanRHIDevice::GetCommandList() noexcept { return nullptr; }
std::unique_ptr<IRHISwapChain> VulkanRHIDevice::CreateSwapChain() { return nullptr; }

#endif

} // namespace StrataEngine::RHI
