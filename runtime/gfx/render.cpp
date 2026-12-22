// The native renderer's back end: gfx::Draw to Vulkan 1.3, one pipeline per program, material and state.
//
// Render targets keep the console's orientation (screens on their side); row y of an image is the target's y, so
// a target drawn before is sampled as any other texture. The console's y goes up from the end of the memory: what is
// drawn or shown in part of an image is at its last rows, not at its first ones.
#include <SDL3/SDL.h>
#include <vulkan/vulkan.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <shaderc/shaderc.hpp>
#include <unordered_map>

#include "gfx/draw.h"
#include "rt.h"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Weverything"
#define VMA_IMPLEMENTATION
#include "vma/vk_mem_alloc.h"
#pragma GCC diagnostic pop

namespace gfx {
namespace {
constexpr VkFormat kColor = VK_FORMAT_R8G8B8A8_UNORM, kDepth = VK_FORMAT_D32_SFLOAT_S8_UINT;
constexpr VkImageAspectFlags kDepthAspects = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
constexpr u32 kBindings = 6, kLightBinding = 5;
constexpr VkDeviceSize kRing = 32 << 20;

void check(VkResult r, const char *what) {
    if (r != VK_SUCCESS) FATAL("gfx: %s failed (%d)\n", what, r);
}

struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VmaAllocation memory = nullptr;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    u32 w = 0, h = 0;
    u32 used_w = 0, used_h = 0;  // of a target, what the engine says it measures
};

struct Buffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation memory = nullptr;
    u8 *data = nullptr;
    VkDeviceSize used = 0;
};

VkDevice dev;
VkQueue queue;
VmaAllocator vma;
VkCommandPool pool;
VkCommandBuffer cb;
VkFence fence;
VkDescriptorSetLayout set_layout;
VkPipelineLayout layout;
VkPhysicalDeviceProperties props;
PFN_vkCmdPushDescriptorSetKHR push_descriptors;
Buffer ring, readback;
bool open_commands, in_pass;
Image *pass_color, *pass_depth;
Image blank;
std::map<u32, Image> targets;                      // by physical address
std::map<std::array<u32, 3>, Image> depths;        // by physical address and its colour image's size, to line up with it
struct Loaded {
    Image image;
    u64 used = 0;
};
std::unordered_map<u64, Loaded> textures;
std::map<std::array<u32, 8>, VkSampler> samplers;

std::mutex shown_m;
struct Shown {
    std::vector<u32> px;
    int w, h;
    u64 version;
};
std::map<u32, Shown> shown;  // by the framebuffer's physical address
std::set<u32> target_addresses;

struct PipelineKey {
    int program;
    u32 primitive;
    Combiner combiner;
    State state;
    bool operator==(const PipelineKey &) const = default;
};
struct KeyHash {
    size_t operator()(const PipelineKey &k) const {
        size_t h = k.program * 31 + k.primitive;
        const auto mix = [&](const void *p, size_t n) {
            for (size_t i = 0; i < n; i++) h = (h ^ ((const u8 *)p)[i]) * 0x100000001B3ull;
        };
        mix(&k.combiner, sizeof k.combiner), mix(&k.state, sizeof k.state);
        return h;
    }
};
static_assert(std::has_unique_object_representations_v<Combiner> && std::has_unique_object_representations_v<State>);
std::unordered_map<PipelineKey, VkPipeline, KeyHash> pipelines;

Buffer make_buffer(VkDeviceSize size, VkBufferUsageFlags usage, bool read) {
    Buffer b;
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size, bi.usage = usage;
    VmaAllocationCreateInfo ai{};
    ai.usage = VMA_MEMORY_USAGE_AUTO;
    ai.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | (read ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT
                                                        : VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
    ai.requiredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    VmaAllocationInfo info;
    check(vmaCreateBuffer(vma, &bi, &ai, &b.buffer, &b.memory, &info), "a buffer");
    b.data = (u8 *)info.pMappedData;
    return b;
}

Image make_image(u32 w, u32 h, VkFormat format, VkImageUsageFlags usage, u32 levels = 1) {
    Image i;
    i.w = w, i.h = h;
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D, ii.format = format, ii.extent = {w, h, 1};
    ii.mipLevels = levels, ii.arrayLayers = 1, ii.samples = VK_SAMPLE_COUNT_1_BIT, ii.usage = usage;
    VmaAllocationCreateInfo ai{};
    ai.usage = VMA_MEMORY_USAGE_AUTO;
    check(vmaCreateImage(vma, &ii, &ai, &i.image, &i.memory, nullptr), "an image");
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = i.image, vi.viewType = VK_IMAGE_VIEW_TYPE_2D, vi.format = format;
    const bool depth = format == kDepth;
    vi.subresourceRange = {depth ? kDepthAspects : (VkImageAspectFlags)VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1};
    check(vkCreateImageView(dev, &vi, nullptr, &i.view), "an image view");
    return i;
}

void init() {
    if (dev) return;
#ifdef _WIN32  // loaded on its first call (CMakeLists.txt), so that a PC without it is told in words
    if (!SDL_LoadObject("vulkan-1.dll")) FATAL("This PC has no Vulkan: install your graphics card's driver.\n");
#endif
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    static const char *const validation = "VK_LAYER_KHRONOS_validation";
    if (getenv("GPU_VALIDATE")) ici.enabledLayerCount = 1, ici.ppEnabledLayerNames = &validation;
    VkInstance inst;
    check(vkCreateInstance(&ici, nullptr, &inst), "Vulkan");
    u32 n = 0;
    vkEnumeratePhysicalDevices(inst, &n, nullptr);
    std::vector<VkPhysicalDevice> found(n);
    vkEnumeratePhysicalDevices(inst, &n, found.data());
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    for (VkPhysicalDevice p : found) {  // the first discrete one, else the first
        VkPhysicalDeviceProperties q;
        vkGetPhysicalDeviceProperties(p, &q);
        if (q.apiVersion < VK_API_VERSION_1_3) continue;
        if (!phys || (q.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU && props.deviceType != q.deviceType))
            phys = p, props = q;
    }
    if (!phys) FATAL("No graphics card with Vulkan 1.3: update its driver.\n");
    LOG("[gfx] native renderer on %s\n", props.deviceName);
    vkGetPhysicalDeviceQueueFamilyProperties(phys, &n, nullptr);
    std::vector<VkQueueFamilyProperties> families(n);
    vkGetPhysicalDeviceQueueFamilyProperties(phys, &n, families.data());
    u32 family = 0;
    while (family < n && !(families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) family++;
    const float priority = 1;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = family, qi.queueCount = 1, qi.pQueuePriorities = &priority;
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    f13.dynamicRendering = f13.synchronization2 = f13.shaderDemoteToHelperInvocation = VK_TRUE;  // (the last: discard)
    static const char *const extension = VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    di.pNext = &f13, di.queueCreateInfoCount = 1, di.pQueueCreateInfos = &qi;
    di.enabledExtensionCount = 1, di.ppEnabledExtensionNames = &extension;
    check(vkCreateDevice(phys, &di, nullptr, &dev), "the device");
    vkGetDeviceQueue(dev, family, 0, &queue);
    push_descriptors = (PFN_vkCmdPushDescriptorSetKHR)vkGetDeviceProcAddr(dev, "vkCmdPushDescriptorSetKHR");
    VmaAllocatorCreateInfo vi{};
    vi.physicalDevice = phys, vi.device = dev, vi.instance = inst, vi.vulkanApiVersion = VK_API_VERSION_1_3;
    check(vmaCreateAllocator(&vi, &vma), "the allocator");
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, pi.queueFamilyIndex = family;
    check(vkCreateCommandPool(dev, &pi, nullptr, &pool), "the command pool");
    VkCommandBufferAllocateInfo ci{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ci.commandPool = pool, ci.commandBufferCount = 1;
    check(vkAllocateCommandBuffers(dev, &ci, &cb), "the command buffer");
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    check(vkCreateFence(dev, &fi, nullptr, &fence), "the fence");
    VkDescriptorSetLayoutBinding b[kBindings]{};
    for (u32 i = 0; i < kBindings; i++) {
        b[i].binding = i, b[i].descriptorCount = 1;
        b[i].descriptorType = i < 2                ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER
                              : i == kLightBinding ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
                                                   : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        b[i].stageFlags = i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT;
    }
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR, li.bindingCount = kBindings, li.pBindings = b;
    check(vkCreateDescriptorSetLayout(dev, &li, nullptr, &set_layout), "the descriptor layout");
    VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pli.setLayoutCount = 1, pli.pSetLayouts = &set_layout;
    check(vkCreatePipelineLayout(dev, &pli, nullptr, &layout), "the pipeline layout");
    ring = make_buffer(kRing, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                                  VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                  VK_BUFFER_USAGE_TRANSFER_SRC_BIT, false);
    readback = make_buffer(1024 * 1024 * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);
    blank = make_image(1, 1, kColor, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
}

void begin() {
    init();
    if (open_commands) return;
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(cb, &bi), "recording");
    open_commands = true;
}

void end_pass() {
    if (in_pass) vkCmdEndRendering(cb);
    in_pass = false;
    pass_color = pass_depth = nullptr;
}

void finish() {  // everything recorded, done
    if (!open_commands) return;
    end_pass();
    check(vkEndCommandBuffer(cb), "recording");
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1, si.pCommandBuffers = &cb;
    check(vkQueueSubmit(queue, 1, &si, fence), "the submission");
    check(vkWaitForFences(dev, 1, &fence, VK_TRUE, ~0ull), "the wait");
    vkResetFences(dev, 1, &fence);
    ring.used = 0;
    open_commands = false;
    static u64 swept;
    if (g_frame < swept + kKeepFrames) return;
    swept = g_frame;
    std::erase_if(textures, [](const auto &t) {  // (nothing recorded uses them now)
        const Loaded &l = t.second;
        if (l.used + kKeepFrames >= g_frame) return false;
        vkDestroyImageView(dev, l.image.view, nullptr);
        vmaDestroyImage(vma, l.image.image, l.image.memory);
        return true;
    });
}

VkDeviceSize put(const void *data, VkDeviceSize n) {  // (room was checked: see reserve)
    const VkDeviceSize a = std::max<VkDeviceSize>(
        {props.limits.minUniformBufferOffsetAlignment, props.limits.minStorageBufferOffsetAlignment, 16});
    const VkDeviceSize at = (ring.used + a - 1) & ~(a - 1);
    memcpy(ring.data + at, data, n);
    ring.used = at + n;
    return at;
}

void reserve(VkDeviceSize n) {
    if (n > kRing) FATAL("gfx: %llu bytes in one draw\n", (unsigned long long)n);
    if (ring.used + n > kRing) finish();
    begin();
}

void to_layout(Image &i, VkImageLayout to, bool depth = false) {
    if (i.layout == to && to == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) return;
    end_pass();
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.oldLayout = i.layout, b.newLayout = to, b.image = i.image;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.subresourceRange = {depth ? kDepthAspects : (VkImageAspectFlags)VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, 1};
    VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    d.imageMemoryBarrierCount = 1, d.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cb, &d);
    i.layout = to;
}

void clear_color(Image &i, const VkClearColorValue &v) {
    to_layout(i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    const VkImageSubresourceRange r{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(cb, i.image, i.layout, &v, 1, &r);
}

void clear_depth(Image &i, VkClearDepthStencilValue d) {
    to_layout(i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, true);
    const VkImageSubresourceRange r{kDepthAspects, 0, 1, 0, 1};
    vkCmdClearDepthStencilImage(cb, i.image, i.layout, &d, 1, &r);
}

// clears seen before the target was first drawn to
std::map<u32, std::pair<u32, u32>> early;  // address -> value, bytes per pixel

VkClearColorValue color_of(u32 v) {  // RGBA8, red in the high byte
    return {{(v >> 24) / 255.0f, (v >> 16 & 255) / 255.0f, (v >> 8 & 255) / 255.0f, (v & 255) / 255.0f}};
}
VkClearDepthStencilValue depth_of(u32 v, u32 bytes) {
    return {bytes == 2 ? (v & 0xFFFF) / 65535.0f : (v & 0xFFFFFF) / 16777215.0f, bytes == 4 ? v >> 24 : 0};
}

Image &surface(u32 address, u32 w, u32 h, bool depth) {
    Image &i = depth ? depths[{address, w, h}] : targets[address];
    if (i.w >= w && i.h >= h) return i;
    begin();
    end_pass();
    Image old = i;
    i = make_image(std::max(w, i.w), std::max(h, i.h), depth ? kDepth : kColor,
                   VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                       (depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
                              : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT) |
                       VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    if (!depth) {
        std::lock_guard<std::mutex> lk(shown_m);
        target_addresses.insert(address);
    }
    const auto e = early.find(address);
    if (depth) clear_depth(i, e == early.end() ? VkClearDepthStencilValue{1.0f, 0} : depth_of(e->second.first, e->second.second));
    else clear_color(i, color_of(e == early.end() ? 0 : e->second.first));
    if (old.image) {  // what was drawn stays
        to_layout(old, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, depth);
        to_layout(i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, depth);
        VkImageCopy c{};
        c.srcSubresource = {depth ? kDepthAspects : (VkImageAspectFlags)VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        c.dstSubresource = c.srcSubresource, c.extent = {old.w, old.h, 1};
        c.dstOffset.y = (s32)(i.h - old.h);
        vkCmdCopyImage(cb, old.image, old.layout, i.image, i.layout, 1, &c);
        finish();
        begin();
        vkDestroyImageView(dev, old.view, nullptr);
        vmaDestroyImage(vma, old.image, old.memory);
    }
    return i;
}

Image &texture(const Texture &t) {
    if (!t.address) {
        if (blank.layout == VK_IMAGE_LAYOUT_UNDEFINED) clear_color(blank, {{1, 1, 1, 1}});
        return blank;
    }
    // the engine draws 480 x 800 in a texture of 512 x 1024: the target's own size is only what it draws in
    if (!t.pixels) {
        Image &i = surface(t.address, t.w, t.h, false);
        static std::set<u32> said;
        if ((i.w != t.w || i.h != t.h) && said.insert(t.address).second)
            LOG("[gfx] not drawn natively: target %X of %ux%u read as %ux%u\n", t.address, i.w, i.h, t.w, t.h);
        return i;
    }
    Loaded &loaded = textures[t.hash];
    loaded.used = g_frame;
    Image &i = loaded.image;
    if (i.image) return i;
    end_pass();
    i = make_image(t.w, t.h, kColor, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, t.levels);
    to_layout(i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkDeviceSize at = put(t.pixels->data(), t.pixels->size() * 4);
    for (u32 l = 0; l < t.levels; l++) {
        VkBufferImageCopy c{};
        c.bufferOffset = at;
        c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, 1}, c.imageExtent = {t.w >> l, t.h >> l, 1};
        vkCmdCopyBufferToImage(cb, ring.buffer, i.image, i.layout, 1, &c);
        at += (VkDeviceSize)(t.w >> l) * (t.h >> l) * 4;
    }
    return i;
}

VkSampler sampler(const Texture &t) {
    std::array<u32, 8> key{t.wrap_s | t.levels << 8, t.wrap_t, (u32)t.mag_linear | t.min_linear << 1 | t.mip_linear << 2};
    memcpy(&key[3], &t.lod_bias, 4);
    memcpy(&key[4], t.border.data(), 16);
    VkSampler &s = samplers[key];
    if (s) return s;
    static const VkSamplerAddressMode modes[4] = {VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER,
                                                  VK_SAMPLER_ADDRESS_MODE_REPEAT, VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT};
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = t.mag_linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    si.minFilter = t.min_linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    si.mipmapMode = t.mip_linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    // (with a top of 0 the reduction filter would never be used)
    si.mipLodBias = t.lod_bias, si.maxLod = t.levels > 1 ? (float)(t.levels - 1) : 0.25f;
    si.addressModeU = modes[t.wrap_s & 3], si.addressModeV = modes[t.wrap_t & 3], si.addressModeW = si.addressModeU;
    si.borderColor = t.border[3] < 0.5f  ? VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK
                     : t.border[0] < 0.5f ? VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK
                                          : VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    check(vkCreateSampler(dev, &si, nullptr, &s), "a sampler");
    return s;
}

VkShaderModule module(const u32 *words, size_t bytes) {
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mi.codeSize = bytes, mi.pCode = words;
    VkShaderModule s;
    check(vkCreateShaderModule(dev, &mi, nullptr, &s), "a shader");
    return s;
}

VkPipeline pipeline(const Draw &d) {
    VkPipeline &made = pipelines[{d.program, d.primitive, d.combiner, d.state}];
    if (made) return made;
    const GuestShader &p = shaders[d.program];
    const std::string glsl = fragment_glsl(d.combiner);
    shaderc::Compiler compiler;
    shaderc::CompileOptions options;
    options.SetTargetEnvironment(shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
    options.SetOptimizationLevel(shaderc_optimization_level_performance);
    const auto spirv = compiler.CompileGlslToSpv(glsl, shaderc_fragment_shader, "material", options);
    if (spirv.GetCompilationStatus() != shaderc_compilation_status_success)
        FATAL("gfx: a material's shader: %s\n%s\n", spirv.GetErrorMessage().c_str(), glsl.c_str());
    const std::vector<u32> words(spirv.begin(), spirv.end());
    VkPipelineShaderStageCreateInfo stages[2]{};
    for (int i = 0; i < 2; i++) {
        stages[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[i].stage = i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT;
        stages[i].module = i ? module(words.data(), words.size() * 4) : module(p.spirv, p.bytes);
        stages[i].pName = "main";
    }
    VkVertexInputBindingDescription vb{0, 0, VK_VERTEX_INPUT_RATE_VERTEX};
    std::vector<VkVertexInputAttributeDescription> attributes;
    for (u32 i = 0; i < kAttributes; i++)
        if (p.attributes >> i & 1) attributes.push_back({i, 0, VK_FORMAT_R32G32B32A32_SFLOAT, vb.stride}), vb.stride += 16;
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount = 1, vi.pVertexBindingDescriptions = &vb;
    vi.vertexAttributeDescriptionCount = (u32)attributes.size(), vi.pVertexAttributeDescriptions = attributes.data();
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = d.primitive == 4   ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST
                  : d.primitive == 5 ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP
                                     : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.cullMode = d.state.cull == 1 ? VK_CULL_MODE_FRONT_BIT : d.state.cull == 2 ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_CLOCKWISE;  // (y goes down the image, but up the console's: the winding is mirrored)
    rs.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    static const VkCompareOp compare[8] = {VK_COMPARE_OP_NEVER, VK_COMPARE_OP_ALWAYS, VK_COMPARE_OP_EQUAL, VK_COMPARE_OP_NOT_EQUAL,
                                           VK_COMPARE_OP_LESS, VK_COMPARE_OP_LESS_OR_EQUAL, VK_COMPARE_OP_GREATER,
                                           VK_COMPARE_OP_GREATER_OR_EQUAL};
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = d.state.depth_test || d.state.depth_write, ds.depthWriteEnable = d.state.depth_write;
    ds.depthCompareOp = d.state.depth_test ? compare[d.state.depth_func & 7] : VK_COMPARE_OP_ALWAYS;
    ds.stencilTestEnable = d.state.stencil;  // (the codes of its operations are Vulkan's)
    ds.front = {(VkStencilOp)d.state.stencil_fail, (VkStencilOp)d.state.stencil_pass, (VkStencilOp)d.state.stencil_depth_fail,
                compare[d.state.stencil_func & 7], d.state.stencil_mask, d.state.stencil_write ? 0xFFu : 0u, d.state.stencil_ref};
    ds.back = ds.front;
    VkPipelineColorBlendAttachmentState ba{};
    ba.blendEnable = d.state.blend, ba.colorWriteMask = d.state.color_mask;
    // the engine's codes for factors and operations go in Vulkan's order
    ba.srcColorBlendFactor = (VkBlendFactor)d.state.src_rgb, ba.dstColorBlendFactor = (VkBlendFactor)d.state.dst_rgb;
    ba.srcAlphaBlendFactor = (VkBlendFactor)d.state.src_a, ba.dstAlphaBlendFactor = (VkBlendFactor)d.state.dst_a;
    ba.colorBlendOp = (VkBlendOp)d.state.blend_op_rgb, ba.alphaBlendOp = (VkBlendOp)d.state.blend_op_a;
    VkPipelineColorBlendStateCreateInfo bs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    bs.attachmentCount = 1, bs.pAttachments = &ba;
    static const VkDynamicState dynamic[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dy.dynamicStateCount = 2, dy.pDynamicStates = dynamic;
    VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ri.colorAttachmentCount = 1, ri.pColorAttachmentFormats = &kColor, ri.depthAttachmentFormat = ri.stencilAttachmentFormat = kDepth;
    VkGraphicsPipelineCreateInfo gi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gi.pNext = &ri, gi.stageCount = 2, gi.pStages = stages, gi.pVertexInputState = &vi, gi.pInputAssemblyState = &ia;
    gi.pViewportState = &vp, gi.pRasterizationState = &rs, gi.pMultisampleState = &ms, gi.pDepthStencilState = &ds;
    gi.pColorBlendState = &bs, gi.pDynamicState = &dy, gi.layout = layout;
    check(vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gi, nullptr, &made), "a pipeline");
    for (auto &s : stages) vkDestroyShaderModule(dev, s.module, nullptr);
    return made;
}

void draw(const Draw &d) {
    if (tracing()) {
        LOG("[gfxtrace]     buffer %g %g %g %g, alpha %d %g\n", d.buffer_color[0], d.buffer_color[1], d.buffer_color[2],
            d.buffer_color[3], d.combiner.alpha_func, d.alpha_ref);
        for (int i = 0; i < kStages; i++) {
            const Stage &t = d.combiner.stages[i];
            const auto &c = d.stage_color[i];
            LOG("[gfxtrace]     stage %d: rgb %d(%d/%d %d/%d %d/%d)<<%d a %d(%d/%d %d/%d %d/%d)<<%d buffer %d %d colour %g %g %g %g\n",
                i, t.combine_rgb, t.source_rgb[0], t.operand_rgb[0], t.source_rgb[1], t.operand_rgb[1], t.source_rgb[2],
                t.operand_rgb[2], t.scale_rgb, t.combine_a, t.source_a[0], t.operand_a[0], t.source_a[1], t.operand_a[1],
                t.source_a[2], t.operand_a[2], t.scale_a, t.buffer_rgb, t.buffer_a, c[0], c[1], c[2], c[3]);
        }
        const State &t = d.state;
        LOG("[gfxtrace]     blend rgb %d(%d %d) a %d(%d %d), depth write %d\n", t.blend_op_rgb, t.src_rgb, t.dst_rgb,
            t.blend_op_a, t.src_a, t.dst_a, t.depth_write);
    }
    if (tracing())
        for (int i = 0; i < 18; i++)
            LOG("[gfxtrace]     c%d %g %g %g %g\n", i, d.constants[i][0], d.constants[i][1], d.constants[i][2], d.constants[i][3]);
    if (tracing())
        LOG("[gfxtrace]   %s to %X (%ux%u), %zu indices, texture %X %ux%u f%u, viewport %d %d, blend %d mask %X depth %d/%d cull %d, "
            "stage0 %d*%d, first vertex %g %g %g %g, c0 %g %g %g %g\n",
            shaders[d.program].name, d.target.color, d.target.w, d.target.h, d.indices.size(), d.textures[0].address, d.textures[0].w,
            d.textures[0].h, d.textures[0].format, d.viewport[2], d.viewport[3], d.state.blend, d.state.color_mask,
            d.state.depth_test, d.state.depth_func, d.state.cull, d.combiner.stages[0].source_rgb[0],
            d.combiner.stages[0].source_rgb[1], d.vertices[0], d.vertices[1], d.vertices[2], d.vertices[3], d.constants[0][0],
            d.constants[0][1], d.constants[0][2], d.constants[0][3]);
    struct {
        float stage[kStages][4], buffer[4], fog_color[4], fog[132], alpha_ref, pad[3];
    } material{};
    if (d.combiner.fog) {
        memcpy(material.fog_color, d.fog_color.data(), sizeof material.fog_color);
        memcpy(material.fog, d.fog.data(), sizeof material.fog);
    }
    memcpy(material.stage, d.stage_color.data(), sizeof material.stage);
    memcpy(material.buffer, d.buffer_color.data(), sizeof material.buffer);
    material.alpha_ref = d.alpha_ref;
    VkDeviceSize need = d.vertices.size() * 4 + d.indices.size() * 2 + sizeof d.constants + sizeof material + sizeof d.light + d.light_tables.size() * 4 + 4096;
    for (const Texture &t : d.textures) need += t.pixels ? t.pixels->size() * 4 : 0;
    reserve(need);
    const VkPipeline p = pipeline(d);
    Image &color = surface(d.target.color, d.target.w, d.target.h, false);
    color.used_w = d.target.w, color.used_h = d.target.h;
    Image &depth = surface(d.target.depth, color.w, color.h, true);
    VkDescriptorImageInfo images[kTextures];
    for (int i = 0; i < kTextures; i++) {
        Image &t = texture(d.textures[i].address == d.target.color ? Texture{} : d.textures[i]);
        to_layout(t, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        images[i] = {sampler(d.textures[i]), t.view, t.layout};
    }
    if (!in_pass || pass_color != &color || pass_depth != &depth) {
        end_pass();
        to_layout(color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        to_layout(depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, true);
        VkRenderingAttachmentInfo c{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO}, z{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        c.imageView = color.view, c.imageLayout = color.layout, z.imageView = depth.view, z.imageLayout = depth.layout;
        c.loadOp = z.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD, c.storeOp = z.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
        ri.renderArea.extent = {color.w, color.h};
        ri.layerCount = 1, ri.colorAttachmentCount = 1, ri.pColorAttachments = &c, ri.pDepthAttachment = ri.pStencilAttachment = &z;
        vkCmdBeginRendering(cb, &ri);
        in_pass = true, pass_color = &color, pass_depth = &depth;
    }
    const s32 top = (s32)color.h - d.viewport[1] - d.viewport[3];
    const VkViewport vp{(float)d.viewport[0], (float)top, (float)d.viewport[2], (float)d.viewport[3], 0, 1};
    const VkRect2D sc{{0, 0}, {color.w, color.h}};
    vkCmdSetViewport(cb, 0, 1, &vp);
    vkCmdSetScissor(cb, 0, 1, &sc);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
    struct {
        std::array<std::array<float, 4>, kConstants> constants;
        float depth_offset, pad[3];
    } vertex{d.constants, d.depth_offset, {}};
    VkDescriptorBufferInfo buffers[2] = {{ring.buffer, put(&vertex, sizeof vertex), sizeof vertex},
                                         {ring.buffer, put(&material, sizeof material), sizeof material}};
    VkWriteDescriptorSet w[kBindings]{};
    for (u32 i = 0; i < kBindings; i++) {
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, w[i].dstBinding = i, w[i].descriptorCount = 1;
        w[i].descriptorType = i < 2 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        if (i < 2) w[i].pBufferInfo = &buffers[i];
        else if (i < kLightBinding) w[i].pImageInfo = &images[i - 2];
    }
    VkDescriptorBufferInfo light{};
    if (d.combiner.light.on) {
        light = {ring.buffer, put(&d.light, sizeof d.light), sizeof d.light + d.light_tables.size() * 4};
        memcpy(ring.data + ring.used, d.light_tables.data(), d.light_tables.size() * 4);  // (right after it)
        ring.used += d.light_tables.size() * 4;
        w[kLightBinding].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, w[kLightBinding].pBufferInfo = &light;
    }
    push_descriptors(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, d.combiner.light.on ? kBindings : kLightBinding, w);
    const VkDeviceSize vertices = put(d.vertices.data(), d.vertices.size() * 4);
    const VkDeviceSize indices = put(d.indices.data(), d.indices.size() * 2);
    vkCmdBindVertexBuffers(cb, 0, 1, &ring.buffer, &vertices);
    vkCmdBindIndexBuffer(cb, ring.buffer, indices, VK_INDEX_TYPE_UINT16);
    vkCmdDrawIndexed(cb, (u32)d.indices.size(), 1, 0, 0, 0);
}
const u32 *read_target(Image &i, u32 w, u32 h) {  // (valid until the next one)
    begin();
    to_layout(i, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy c{};
    c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, c.imageExtent = {w, h, 1};
    c.imageOffset.y = (s32)(i.h - h);
    vkCmdCopyImageToBuffer(cb, i.image, i.layout, readback.buffer, 1, &c);
    finish();
    return (const u32 *)readback.data;
}
}  // namespace

bool is_target(u32 paddr) {
    std::lock_guard<std::mutex> lk(shown_m);
    return target_addresses.contains(paddr);
}

void render(const std::vector<std::shared_ptr<const Draw>> &draws) {
    for (const auto &d : draws) draw(*d);
}

void clear(u32 paddr, u32 value, u32 bytes_per_pixel) {
    early[paddr] = {value, bytes_per_pixel};
    if (auto t = targets.find(paddr); t != targets.end()) begin(), clear_color(t->second, color_of(value));
    for (auto &[key, z] : depths)
        if (key[0] == paddr) begin(), clear_depth(z, depth_of(value, bytes_per_pixel));
}

void present(u32 from, u32 to, u32 w, u32 h, bool flip) {
    const auto t = targets.find(from);
    if (tracing()) LOG("[gfxtrace] present %X to %X, %ux%u%s\n", from, to, w, h, t == targets.end() ? ", no target" : "");
    if (t == targets.end() || t->second.w < w || t->second.h < h) return;
    const u32 *px = read_target(t->second, w, h);
    Shown s{std::vector<u32>((size_t)w * h), (int)h, (int)w, 0};  // turned upright
    for (u32 y = 0; y < w; y++)
        for (u32 x = 0; x < h; x++) s.px[(size_t)y * h + x] = px[(size_t)(flip ? x : h - 1 - x) * w + (w - 1 - y)] | 0xFF000000u;
    if (tracing()) {
        size_t lit = 0;
        for (u32 p : s.px) lit += (p & 0xFFFFFF) != 0;
        LOG("[gfxtrace] shown %X: %zu of %zu pixels lit\n", to, lit, s.px.size());
    }
    static u64 versions;
    s.version = ++versions;
    std::lock_guard<std::mutex> lk(shown_m);
    shown[to] = std::move(s);
}

void fetch(u32 paddr, u32 to) {
    const auto t = targets.find(paddr);
    if (t == targets.end() || !t->second.used_w) return;
    Image &i = t->second;
    if (const auto e = early.find(paddr); e != early.end() && e->second.second != 4)
        LOG("[gfx] copy of a target of %u bytes per pixel: not done\n", e->second.second);
    store_target(to, read_target(i, i.used_w, i.used_h), i.used_w, i.used_h);
}

void forget_image(u32 framebuffer) {
    std::lock_guard<std::mutex> lk(shown_m);
    shown.erase(framebuffer);
}

u64 display_image(u32 framebuffer, const u32 **rgba, int *w, int *h) {
    static thread_local std::vector<u32> copy;
    std::lock_guard<std::mutex> lk(shown_m);
    const auto s = shown.find(framebuffer);
    if (tracing()) LOG("[gfxtrace] asked for %X%s\n", framebuffer, s == shown.end() ? ": not there" : "");
    if (s == shown.end()) return 0;
    copy = s->second.px;
    *rgba = copy.data(), *w = s->second.w, *h = s->second.h;
    return s->second.version;
}
}  // namespace gfx
