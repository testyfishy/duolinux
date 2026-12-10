/*
 * vk_layer_duo_rcas.c — Minimal Zero-Dependency ARM64 Vulkan Layer (VK_LAYER_DUO_rcas)
 *
 * Injects a pure FP16 (mediump) AMD FidelityFX RCAS contrast-adaptive sharpening pass
 * right before vkQueuePresentKHR on Adreno 610 (SM6125), preserving Wayland QSEED3
 * hardware direct scanout (0.00% KWin, XR24/XB24 UBWC on DRM plane-0).
 *
 * Controls (100% env-gated; zero overhead when disabled):
 *   DUO_VK_RCAS=1|0               Enable/disable layer (default: 0)
 *   DUO_VK_RCAS_SHARPNESS=<0..1>  RCAS sharpness strength (default: 0.35; 0.35 subtle, 0.85 strong)
 *   DUO_VK_RCAS_MODE=frag|compute Fragment GMEM pass (default, preserves UBWC/sRGB) or Compute pass
 *   DUO_VK_RCAS_MAX_W=<int>       Optional max swapchain width to sharpen (0 = all; e.g. 1440 skips 1080p)
 *   DUO_VK_RCAS_DEBUG=1           Log layer init / swapchain decisions to stderr
 */
#define _GNU_SOURCE
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rcas_vert_spv.h"
#include "rcas_frag_spv.h"
#include "rcas_comp_spv.h"

#define LAYER_NAME "VK_LAYER_DUO_rcas"
#define LAYER_DESC "DuoLinux Adreno 610 FP16 RCAS post-sharpen layer for Wayland QSEED3"
#define RING_SIZE 4
#define MAX_SWAPCHAIN_IMAGES 16
#define MAX_QUEUES 32

#define EXPORT __attribute__((visibility("default")))

typedef struct {
    float strength;
    float invW;
    float invH;
} RcasPush;

typedef struct {
    float strength;
    int32_t maxX;
    int32_t maxY;
} RcasCompPush;

typedef struct {
    int enabled;
    float sharpness;
    int use_compute;
    uint32_t max_w;
    int debug;
} RcasConfig;

static RcasConfig g_cfg;
static pthread_once_t g_cfg_once = PTHREAD_ONCE_INIT;

static void init_config(void) {
    const char *e = getenv("DUO_VK_RCAS");
    g_cfg.enabled = (e && e[0] != '\0' && e[0] != '0' && strcmp(e, "false") != 0 && strcmp(e, "off") != 0);
    const char *s = getenv("DUO_VK_RCAS_SHARPNESS");
    g_cfg.sharpness = 0.35f;
    if (s && *s) {
        float v = strtof(s, NULL);
        if (v < 0.0f) v = 0.0f;
        if (v > 1.0f) v = 1.0f;
        g_cfg.sharpness = v;
    }
    const char *m = getenv("DUO_VK_RCAS_MODE");
    g_cfg.use_compute = (m && strcmp(m, "compute") == 0);
    const char *mw = getenv("DUO_VK_RCAS_MAX_W");
    g_cfg.max_w = (mw && *mw) ? (uint32_t)strtoul(mw, NULL, 10) : 0;
    const char *d = getenv("DUO_VK_RCAS_DEBUG");
    g_cfg.debug = (d && d[0] == '1');
}

static void *dispatch_key(const void *obj) {
    return *(void *const *)obj;
}

typedef struct InstanceData {
    void *key;
    VkInstance instance;
    PFN_vkGetInstanceProcAddr gipa;
    PFN_vkDestroyInstance DestroyInstance;
    PFN_vkGetPhysicalDeviceMemoryProperties GetPhysicalDeviceMemoryProperties;
    PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR GetPhysicalDeviceSurfaceCapabilitiesKHR;
    PFN_vkEnumerateDeviceExtensionProperties EnumerateDeviceExtensionProperties;
    struct InstanceData *next;
} InstanceData;

typedef struct QueueEntry {
    VkQueue queue;
    uint32_t family;
} QueueEntry;

typedef struct DeviceData {
    void *key;
    VkDevice device;
    VkPhysicalDevice phys;
    InstanceData *inst;
    PFN_vkGetDeviceProcAddr gdpa;
    PFN_vkSetDeviceLoaderData set_loader_data;

    PFN_vkDestroyDevice DestroyDevice;
    PFN_vkGetDeviceQueue GetDeviceQueue;
    PFN_vkGetDeviceQueue2 GetDeviceQueue2;
    PFN_vkCreateSwapchainKHR CreateSwapchainKHR;
    PFN_vkDestroySwapchainKHR DestroySwapchainKHR;
    PFN_vkGetSwapchainImagesKHR GetSwapchainImagesKHR;
    PFN_vkQueuePresentKHR QueuePresentKHR;
    PFN_vkQueueSubmit QueueSubmit;
    PFN_vkDeviceWaitIdle DeviceWaitIdle;

    PFN_vkCreateImage CreateImage;
    PFN_vkDestroyImage DestroyImage;
    PFN_vkGetImageMemoryRequirements GetImageMemoryRequirements;
    PFN_vkAllocateMemory AllocateMemory;
    PFN_vkFreeMemory FreeMemory;
    PFN_vkBindImageMemory BindImageMemory;
    PFN_vkCreateImageView CreateImageView;
    PFN_vkDestroyImageView DestroyImageView;
    PFN_vkCreateSampler CreateSampler;
    PFN_vkDestroySampler DestroySampler;
    PFN_vkCreateShaderModule CreateShaderModule;
    PFN_vkDestroyShaderModule DestroyShaderModule;
    PFN_vkCreateDescriptorSetLayout CreateDescriptorSetLayout;
    PFN_vkDestroyDescriptorSetLayout DestroyDescriptorSetLayout;
    PFN_vkCreateDescriptorPool CreateDescriptorPool;
    PFN_vkDestroyDescriptorPool DestroyDescriptorPool;
    PFN_vkAllocateDescriptorSets AllocateDescriptorSets;
    PFN_vkUpdateDescriptorSets UpdateDescriptorSets;
    PFN_vkCreatePipelineLayout CreatePipelineLayout;
    PFN_vkDestroyPipelineLayout DestroyPipelineLayout;
    PFN_vkCreateRenderPass CreateRenderPass;
    PFN_vkDestroyRenderPass DestroyRenderPass;
    PFN_vkCreateGraphicsPipelines CreateGraphicsPipelines;
    PFN_vkCreateComputePipelines CreateComputePipelines;
    PFN_vkDestroyPipeline DestroyPipeline;
    PFN_vkCreateFramebuffer CreateFramebuffer;
    PFN_vkDestroyFramebuffer DestroyFramebuffer;
    PFN_vkCreateCommandPool CreateCommandPool;
    PFN_vkDestroyCommandPool DestroyCommandPool;
    PFN_vkAllocateCommandBuffers AllocateCommandBuffers;
    PFN_vkFreeCommandBuffers FreeCommandBuffers;
    PFN_vkResetCommandBuffer ResetCommandBuffer;
    PFN_vkBeginCommandBuffer BeginCommandBuffer;
    PFN_vkEndCommandBuffer EndCommandBuffer;
    PFN_vkCreateFence CreateFence;
    PFN_vkDestroyFence DestroyFence;
    PFN_vkWaitForFences WaitForFences;
    PFN_vkResetFences ResetFences;
    PFN_vkCreateSemaphore CreateSemaphore;
    PFN_vkDestroySemaphore DestroySemaphore;

    PFN_vkCmdPipelineBarrier CmdPipelineBarrier;
    PFN_vkCmdCopyImage CmdCopyImage;
    PFN_vkCmdBeginRenderPass CmdBeginRenderPass;
    PFN_vkCmdEndRenderPass CmdEndRenderPass;
    PFN_vkCmdBindPipeline CmdBindPipeline;
    PFN_vkCmdBindDescriptorSets CmdBindDescriptorSets;
    PFN_vkCmdPushConstants CmdPushConstants;
    PFN_vkCmdSetViewport CmdSetViewport;
    PFN_vkCmdSetScissor CmdSetScissor;
    PFN_vkCmdDraw CmdDraw;
    PFN_vkCmdDispatch CmdDispatch;

    QueueEntry queues[MAX_QUEUES];
    uint32_t queue_count;

    struct DeviceData *next;
} DeviceData;

typedef struct SwapchainData {
    VkSwapchainKHR swapchain;
    DeviceData *dev;
    VkFormat format;
    VkExtent2D extent;
    int active;
    int compute_mode;

    uint32_t image_count;
    VkImage images[MAX_SWAPCHAIN_IMAGES];
    VkImageView views[MAX_SWAPCHAIN_IMAGES];
    VkFramebuffer fbs[MAX_SWAPCHAIN_IMAGES];
    VkDescriptorSet comp_dsets[MAX_SWAPCHAIN_IMAGES];

    VkImage scratch_img;
    VkDeviceMemory scratch_mem;
    VkImageView scratch_view;
    VkSampler sampler;

    VkDescriptorSetLayout dsl;
    VkDescriptorPool dpool;
    VkDescriptorSet frag_dset;
    VkPipelineLayout playout;
    VkRenderPass rpass;
    VkPipeline pipeline;

    uint32_t cmd_queue_family;
    int cmd_ready;
    VkCommandPool cmd_pool;
    VkCommandBuffer cmd_bufs[RING_SIZE];
    VkFence fences[RING_SIZE];
    VkSemaphore done_sems[RING_SIZE];
    uint32_t ring_idx;

    struct SwapchainData *next;
} SwapchainData;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static InstanceData *g_insts = NULL;
static DeviceData *g_devs = NULL;
static SwapchainData *g_swaps = NULL;

static InstanceData *find_inst(void *key) {
    for (InstanceData *p = g_insts; p; p = p->next)
        if (p->key == key) return p;
    return NULL;
}
static DeviceData *find_dev(void *key) {
    for (DeviceData *p = g_devs; p; p = p->next)
        if (p->key == key) return p;
    return NULL;
}
static SwapchainData *find_swap(VkSwapchainKHR sc) {
    for (SwapchainData *p = g_swaps; p; p = p->next)
        if (p->swapchain == sc) return p;
    return NULL;
}

static uint32_t find_queue_family(DeviceData *dd, VkQueue q) {
    for (uint32_t i = 0; i < dd->queue_count; i++)
        if (dd->queues[i].queue == q) return dd->queues[i].family;
    return 0;
}

static uint32_t find_mem_type(DeviceData *dd, uint32_t typeBits, VkMemoryPropertyFlags props) {
    VkPhysicalDeviceMemoryProperties mp;
    dd->inst->GetPhysicalDeviceMemoryProperties(dd->phys, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++) {
        if ((typeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & props) == props)
            return i;
    }
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++) {
        if (typeBits & (1u << i)) return i;
    }
    return 0;
}

static void destroy_swapchain_resources(SwapchainData *sc) {
    DeviceData *dd = sc->dev;
    if (!dd || !sc->active) return;
    if (dd->DeviceWaitIdle) dd->DeviceWaitIdle(dd->device);

    if (sc->cmd_ready) {
        for (int i = 0; i < RING_SIZE; i++) {
            if (sc->fences[i]) dd->DestroyFence(dd->device, sc->fences[i], NULL);
            if (sc->done_sems[i]) dd->DestroySemaphore(dd->device, sc->done_sems[i], NULL);
        }
        if (sc->cmd_pool) dd->DestroyCommandPool(dd->device, sc->cmd_pool, NULL);
        sc->cmd_ready = 0;
    }
    if (sc->pipeline) dd->DestroyPipeline(dd->device, sc->pipeline, NULL);
    if (sc->rpass) dd->DestroyRenderPass(dd->device, sc->rpass, NULL);
    if (sc->playout) dd->DestroyPipelineLayout(dd->device, sc->playout, NULL);
    if (sc->dpool) dd->DestroyDescriptorPool(dd->device, sc->dpool, NULL);
    if (sc->dsl) dd->DestroyDescriptorSetLayout(dd->device, sc->dsl, NULL);
    if (sc->sampler) dd->DestroySampler(dd->device, sc->sampler, NULL);
    for (uint32_t i = 0; i < sc->image_count; i++) {
        if (sc->fbs[i]) dd->DestroyFramebuffer(dd->device, sc->fbs[i], NULL);
        if (sc->views[i]) dd->DestroyImageView(dd->device, sc->views[i], NULL);
    }
    if (sc->scratch_view) dd->DestroyImageView(dd->device, sc->scratch_view, NULL);
    if (sc->scratch_img) dd->DestroyImage(dd->device, sc->scratch_img, NULL);
    if (sc->scratch_mem) dd->FreeMemory(dd->device, sc->scratch_mem, NULL);
    sc->active = 0;
}

static int init_swapchain_cmd_ring(SwapchainData *sc, uint32_t qfamily) {
    DeviceData *dd = sc->dev;
    VkCommandPoolCreateInfo cpci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
    cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cpci.queueFamilyIndex = qfamily;
    if (dd->CreateCommandPool(dd->device, &cpci, NULL, &sc->cmd_pool) != VK_SUCCESS)
        return 0;

    VkCommandBufferAllocateInfo cbai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    cbai.commandPool = sc->cmd_pool;
    cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = RING_SIZE;
    if (dd->AllocateCommandBuffers(dd->device, &cbai, sc->cmd_bufs) != VK_SUCCESS)
        return 0;

    for (int i = 0; i < RING_SIZE; i++) {
        if (dd->set_loader_data)
            dd->set_loader_data(dd->device, sc->cmd_bufs[i]);
        VkFenceCreateInfo fci = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        if (dd->CreateFence(dd->device, &fci, NULL, &sc->fences[i]) != VK_SUCCESS)
            return 0;
        VkSemaphoreCreateInfo sci = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
        if (dd->CreateSemaphore(dd->device, &sci, NULL, &sc->done_sems[i]) != VK_SUCCESS)
            return 0;
    }
    sc->cmd_queue_family = qfamily;
    sc->cmd_ready = 1;
    sc->ring_idx = 0;
    return 1;
}

static int init_swapchain_resources(SwapchainData *sc, int compute_ok) {
    DeviceData *dd = sc->dev;
    uint32_t cnt = MAX_SWAPCHAIN_IMAGES;
    if (dd->GetSwapchainImagesKHR(dd->device, sc->swapchain, &cnt, sc->images) != VK_SUCCESS || cnt == 0)
        return 0;
    if (cnt > MAX_SWAPCHAIN_IMAGES) cnt = MAX_SWAPCHAIN_IMAGES;
    sc->image_count = cnt;
    sc->compute_mode = compute_ok;

    /* 1. Scratch sampled image matching swapchain format & extent */
    VkImageCreateInfo ici = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = sc->format;
    ici.extent.width = sc->extent.width;
    ici.extent.height = sc->extent.height;
    ici.extent.depth = 1;
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (dd->CreateImage(dd->device, &ici, NULL, &sc->scratch_img) != VK_SUCCESS)
        return 0;

    VkMemoryRequirements mr;
    dd->GetImageMemoryRequirements(dd->device, sc->scratch_img, &mr);
    VkMemoryAllocateInfo mai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    mai.allocationSize = mr.size;
    mai.memoryTypeIndex = find_mem_type(dd, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (dd->AllocateMemory(dd->device, &mai, NULL, &sc->scratch_mem) != VK_SUCCESS)
        return 0;
    if (dd->BindImageMemory(dd->device, sc->scratch_img, sc->scratch_mem, 0) != VK_SUCCESS)
        return 0;

    VkImageViewCreateInfo ivci = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    ivci.image = sc->scratch_img;
    ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    ivci.format = sc->format;
    ivci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    ivci.subresourceRange.levelCount = 1;
    ivci.subresourceRange.layerCount = 1;
    if (dd->CreateImageView(dd->device, &ivci, NULL, &sc->scratch_view) != VK_SUCCESS)
        return 0;

    VkSamplerCreateInfo smci = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    smci.magFilter = VK_FILTER_NEAREST;
    smci.minFilter = VK_FILTER_NEAREST;
    smci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    smci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    smci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (dd->CreateSampler(dd->device, &smci, NULL, &sc->sampler) != VK_SUCCESS)
        return 0;

    /* 2. Swapchain image views */
    for (uint32_t i = 0; i < cnt; i++) {
        ivci.image = sc->images[i];
        ivci.format = sc->format;
        if (dd->CreateImageView(dd->device, &ivci, NULL, &sc->views[i]) != VK_SUCCESS)
            return 0;
    }

    VkPushConstantRange pcr = { 0 };
    pcr.stageFlags = compute_ok ? VK_SHADER_STAGE_COMPUTE_BIT : VK_SHADER_STAGE_FRAGMENT_BIT;
    pcr.offset = 0;
    pcr.size = sizeof(RcasPush);

    if (compute_ok) {
        VkDescriptorSetLayoutBinding b[2] = { {0}, {0} };
        b[0].binding = 0;
        b[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        b[0].descriptorCount = 1;
        b[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        b[1].binding = 1;
        b[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        b[1].descriptorCount = 1;
        b[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

        VkDescriptorSetLayoutCreateInfo dslci = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
        dslci.bindingCount = 2;
        dslci.pBindings = b;
        if (dd->CreateDescriptorSetLayout(dd->device, &dslci, NULL, &sc->dsl) != VK_SUCCESS)
            return 0;

        VkDescriptorPoolSize ps[2] = {
            { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, cnt },
            { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, cnt },
        };
        VkDescriptorPoolCreateInfo dpci = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
        dpci.maxSets = cnt;
        dpci.poolSizeCount = 2;
        dpci.pPoolSizes = ps;
        if (dd->CreateDescriptorPool(dd->device, &dpci, NULL, &sc->dpool) != VK_SUCCESS)
            return 0;

        VkDescriptorSetLayout dsls[MAX_SWAPCHAIN_IMAGES];
        for (uint32_t i = 0; i < cnt; i++) dsls[i] = sc->dsl;
        VkDescriptorSetAllocateInfo dsai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        dsai.descriptorPool = sc->dpool;
        dsai.descriptorSetCount = cnt;
        dsai.pSetLayouts = dsls;
        if (dd->AllocateDescriptorSets(dd->device, &dsai, sc->comp_dsets) != VK_SUCCESS)
            return 0;

        for (uint32_t i = 0; i < cnt; i++) {
            VkDescriptorImageInfo srcInfo = { sc->sampler, sc->scratch_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
            VkDescriptorImageInfo dstInfo = { VK_NULL_HANDLE, sc->views[i], VK_IMAGE_LAYOUT_GENERAL };
            VkWriteDescriptorSet w[2] = {
                { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET },
                { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET },
            };
            w[0].dstSet = sc->comp_dsets[i];
            w[0].dstBinding = 0;
            w[0].descriptorCount = 1;
            w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            w[0].pImageInfo = &srcInfo;
            w[1].dstSet = sc->comp_dsets[i];
            w[1].dstBinding = 1;
            w[1].descriptorCount = 1;
            w[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            w[1].pImageInfo = &dstInfo;
            dd->UpdateDescriptorSets(dd->device, 2, w, 0, NULL);
        }

        VkPipelineLayoutCreateInfo plci = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        plci.setLayoutCount = 1;
        plci.pSetLayouts = &sc->dsl;
        plci.pushConstantRangeCount = 1;
        plci.pPushConstantRanges = &pcr;
        if (dd->CreatePipelineLayout(dd->device, &plci, NULL, &sc->playout) != VK_SUCCESS)
            return 0;

        VkShaderModuleCreateInfo smod = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
        smod.codeSize = sizeof(rcas_comp_spv);
        smod.pCode = rcas_comp_spv;
        VkShaderModule cs = VK_NULL_HANDLE;
        if (dd->CreateShaderModule(dd->device, &smod, NULL, &cs) != VK_SUCCESS)
            return 0;

        VkComputePipelineCreateInfo cpci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
        cpci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        cpci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        cpci.stage.module = cs;
        cpci.stage.pName = "main";
        cpci.layout = sc->playout;
        VkResult r = dd->CreateComputePipelines(dd->device, VK_NULL_HANDLE, 1, &cpci, NULL, &sc->pipeline);
        dd->DestroyShaderModule(dd->device, cs, NULL);
        if (r != VK_SUCCESS) return 0;
    } else {
        /* Fragment GMEM path (preserves UBWC + hardware sRGB + loadOp=DONT_CARE) */
        VkDescriptorSetLayoutBinding b = {0};
        b.binding = 0;
        b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        b.descriptorCount = 1;
        b.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        VkDescriptorSetLayoutCreateInfo dslci = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
        dslci.bindingCount = 1;
        dslci.pBindings = &b;
        if (dd->CreateDescriptorSetLayout(dd->device, &dslci, NULL, &sc->dsl) != VK_SUCCESS)
            return 0;

        VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1 };
        VkDescriptorPoolCreateInfo dpci = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
        dpci.maxSets = 1;
        dpci.poolSizeCount = 1;
        dpci.pPoolSizes = &ps;
        if (dd->CreateDescriptorPool(dd->device, &dpci, NULL, &sc->dpool) != VK_SUCCESS)
            return 0;

        VkDescriptorSetAllocateInfo dsai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        dsai.descriptorPool = sc->dpool;
        dsai.descriptorSetCount = 1;
        dsai.pSetLayouts = &sc->dsl;
        if (dd->AllocateDescriptorSets(dd->device, &dsai, &sc->frag_dset) != VK_SUCCESS)
            return 0;

        VkDescriptorImageInfo srcInfo = { sc->sampler, sc->scratch_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkWriteDescriptorSet w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        w.dstSet = sc->frag_dset;
        w.dstBinding = 0;
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w.pImageInfo = &srcInfo;
        dd->UpdateDescriptorSets(dd->device, 1, &w, 0, NULL);

        VkPipelineLayoutCreateInfo plci = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        plci.setLayoutCount = 1;
        plci.pSetLayouts = &sc->dsl;
        plci.pushConstantRangeCount = 1;
        plci.pPushConstantRanges = &pcr;
        if (dd->CreatePipelineLayout(dd->device, &plci, NULL, &sc->playout) != VK_SUCCESS)
            return 0;

        VkAttachmentDescription att = {0};
        att.format = sc->format;
        att.samples = VK_SAMPLE_COUNT_1_BIT;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        att.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

        VkAttachmentReference ref = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        VkSubpassDescription sp = {0};
        sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sp.colorAttachmentCount = 1;
        sp.pColorAttachments = &ref;

        VkSubpassDependency dep = {0};
        dep.srcSubpass = VK_SUBPASS_EXTERNAL;
        dep.dstSubpass = 0;
        dep.srcStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
        dep.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dep.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        dep.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

        VkRenderPassCreateInfo rpci = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
        rpci.attachmentCount = 1;
        rpci.pAttachments = &att;
        rpci.subpassCount = 1;
        rpci.pSubpasses = &sp;
        rpci.dependencyCount = 1;
        rpci.pDependencies = &dep;
        if (dd->CreateRenderPass(dd->device, &rpci, NULL, &sc->rpass) != VK_SUCCESS)
            return 0;

        for (uint32_t i = 0; i < cnt; i++) {
            VkFramebufferCreateInfo fbci = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
            fbci.renderPass = sc->rpass;
            fbci.attachmentCount = 1;
            fbci.pAttachments = &sc->views[i];
            fbci.width = sc->extent.width;
            fbci.height = sc->extent.height;
            fbci.layers = 1;
            if (dd->CreateFramebuffer(dd->device, &fbci, NULL, &sc->fbs[i]) != VK_SUCCESS)
                return 0;
        }

        VkShaderModuleCreateInfo vmod = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
        vmod.codeSize = sizeof(rcas_vert_spv);
        vmod.pCode = rcas_vert_spv;
        VkShaderModule vs = VK_NULL_HANDLE, fs = VK_NULL_HANDLE;
        if (dd->CreateShaderModule(dd->device, &vmod, NULL, &vs) != VK_SUCCESS)
            return 0;
        VkShaderModuleCreateInfo fmod = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
        fmod.codeSize = sizeof(rcas_frag_spv);
        fmod.pCode = rcas_frag_spv;
        if (dd->CreateShaderModule(dd->device, &fmod, NULL, &fs) != VK_SUCCESS) {
            dd->DestroyShaderModule(dd->device, vs, NULL);
            return 0;
        }

        VkPipelineShaderStageCreateInfo stages[2] = {
            { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", NULL },
            { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", NULL },
        };
        VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
        VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
        vp.viewportCount = 1;
        vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rs.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState cba = {0};
        cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                             VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
        cb.attachmentCount = 1;
        cb.pAttachments = &cba;
        VkDynamicState dyns[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
        VkPipelineDynamicStateCreateInfo ds = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
        ds.dynamicStateCount = 2;
        ds.pDynamicStates = dyns;

        VkGraphicsPipelineCreateInfo gpci = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
        gpci.stageCount = 2;
        gpci.pStages = stages;
        gpci.pVertexInputState = &vi;
        gpci.pInputAssemblyState = &ia;
        gpci.pViewportState = &vp;
        gpci.pRasterizationState = &rs;
        gpci.pMultisampleState = &ms;
        gpci.pColorBlendState = &cb;
        gpci.pDynamicState = &ds;
        gpci.layout = sc->playout;
        gpci.renderPass = sc->rpass;
        gpci.subpass = 0;

        VkResult r = dd->CreateGraphicsPipelines(dd->device, VK_NULL_HANDLE, 1, &gpci, NULL, &sc->pipeline);
        dd->DestroyShaderModule(dd->device, vs, NULL);
        dd->DestroyShaderModule(dd->device, fs, NULL);
        if (r != VK_SUCCESS) return 0;
    }

    sc->active = 1;
    if (g_cfg.debug) {
        fprintf(stderr, "[DUO_VK_RCAS] active on swapchain %ux%u fmt=%d mode=%s sharpness=%.2f imgs=%u\n",
                sc->extent.width, sc->extent.height, (int)sc->format,
                compute_ok ? "compute" : "frag-gmem", g_cfg.sharpness, cnt);
    }
    return 1;
}

/* ==================== Hooked Vulkan Functions ==================== */

static VKAPI_ATTR VkResult VKAPI_CALL hook_CreateInstance(
    const VkInstanceCreateInfo *pCreateInfo,
    const VkAllocationCallbacks *pAllocator,
    VkInstance *pInstance)
{
    pthread_once(&g_cfg_once, init_config);
    VkLayerInstanceCreateInfo *lci = (VkLayerInstanceCreateInfo *)pCreateInfo->pNext;
    while (lci && !(lci->sType == VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO && lci->function == VK_LAYER_LINK_INFO))
        lci = (VkLayerInstanceCreateInfo *)lci->pNext;
    if (!lci) return VK_ERROR_INITIALIZATION_FAILED;

    PFN_vkGetInstanceProcAddr gipa = lci->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    lci->u.pLayerInfo = lci->u.pLayerInfo->pNext;

    PFN_vkCreateInstance createInst = (PFN_vkCreateInstance)gipa(VK_NULL_HANDLE, "vkCreateInstance");
    if (!createInst) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult res = createInst(pCreateInfo, pAllocator, pInstance);
    if (res != VK_SUCCESS) return res;

    InstanceData *id = calloc(1, sizeof(*id));
    id->key = dispatch_key(*pInstance);
    id->instance = *pInstance;
    id->gipa = gipa;
    id->DestroyInstance = (PFN_vkDestroyInstance)gipa(*pInstance, "vkDestroyInstance");
    id->GetPhysicalDeviceMemoryProperties = (PFN_vkGetPhysicalDeviceMemoryProperties)gipa(*pInstance, "vkGetPhysicalDeviceMemoryProperties");
    id->GetPhysicalDeviceSurfaceCapabilitiesKHR = (PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR)gipa(*pInstance, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
    id->EnumerateDeviceExtensionProperties = (PFN_vkEnumerateDeviceExtensionProperties)gipa(*pInstance, "vkEnumerateDeviceExtensionProperties");

    pthread_mutex_lock(&g_lock);
    id->next = g_insts;
    g_insts = id;
    pthread_mutex_unlock(&g_lock);
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL hook_DestroyInstance(
    VkInstance instance, const VkAllocationCallbacks *pAllocator)
{
    if (!instance) return;
    void *key = dispatch_key(instance);
    pthread_mutex_lock(&g_lock);
    InstanceData **pp = &g_insts, *found = NULL;
    while (*pp) {
        if ((*pp)->key == key) { found = *pp; *pp = found->next; break; }
        pp = &(*pp)->next;
    }
    pthread_mutex_unlock(&g_lock);
    if (found) {
        if (found->DestroyInstance) found->DestroyInstance(instance, pAllocator);
        free(found);
    }
}

#define LOAD_DEV(dd, gdpa, dev, name) dd->name = (PFN_vk##name)gdpa(dev, "vk" #name)

static VKAPI_ATTR VkResult VKAPI_CALL hook_CreateDevice(
    VkPhysicalDevice physicalDevice,
    const VkDeviceCreateInfo *pCreateInfo,
    const VkAllocationCallbacks *pAllocator,
    VkDevice *pDevice)
{
    pthread_once(&g_cfg_once, init_config);
    VkLayerDeviceCreateInfo *lci = (VkLayerDeviceCreateInfo *)pCreateInfo->pNext;
    VkLayerDeviceCreateInfo *ldr = (VkLayerDeviceCreateInfo *)pCreateInfo->pNext;
    while (lci && !(lci->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO && lci->function == VK_LAYER_LINK_INFO))
        lci = (VkLayerDeviceCreateInfo *)lci->pNext;
    while (ldr && !(ldr->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO && ldr->function == VK_LOADER_DATA_CALLBACK))
        ldr = (VkLayerDeviceCreateInfo *)ldr->pNext;
    if (!lci) return VK_ERROR_INITIALIZATION_FAILED;

    PFN_vkGetInstanceProcAddr gipa = lci->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    PFN_vkGetDeviceProcAddr gdpa = lci->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    lci->u.pLayerInfo = lci->u.pLayerInfo->pNext;

    PFN_vkCreateDevice createDev = (PFN_vkCreateDevice)gipa(VK_NULL_HANDLE, "vkCreateDevice");
    if (!createDev) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult res = createDev(physicalDevice, pCreateInfo, pAllocator, pDevice);
    if (res != VK_SUCCESS) return res;

    DeviceData *dd = calloc(1, sizeof(*dd));
    dd->key = dispatch_key(*pDevice);
    dd->device = *pDevice;
    dd->phys = physicalDevice;
    dd->gdpa = gdpa;
    dd->set_loader_data = ldr ? ldr->u.pfnSetDeviceLoaderData : NULL;

    pthread_mutex_lock(&g_lock);
    dd->inst = find_inst(dispatch_key(physicalDevice));
    pthread_mutex_unlock(&g_lock);

    VkDevice d = *pDevice;
    LOAD_DEV(dd, gdpa, d, DestroyDevice);
    LOAD_DEV(dd, gdpa, d, GetDeviceQueue);
    LOAD_DEV(dd, gdpa, d, GetDeviceQueue2);
    LOAD_DEV(dd, gdpa, d, CreateSwapchainKHR);
    LOAD_DEV(dd, gdpa, d, DestroySwapchainKHR);
    LOAD_DEV(dd, gdpa, d, GetSwapchainImagesKHR);
    LOAD_DEV(dd, gdpa, d, QueuePresentKHR);
    LOAD_DEV(dd, gdpa, d, QueueSubmit);
    LOAD_DEV(dd, gdpa, d, DeviceWaitIdle);

    LOAD_DEV(dd, gdpa, d, CreateImage);
    LOAD_DEV(dd, gdpa, d, DestroyImage);
    LOAD_DEV(dd, gdpa, d, GetImageMemoryRequirements);
    LOAD_DEV(dd, gdpa, d, AllocateMemory);
    LOAD_DEV(dd, gdpa, d, FreeMemory);
    LOAD_DEV(dd, gdpa, d, BindImageMemory);
    LOAD_DEV(dd, gdpa, d, CreateImageView);
    LOAD_DEV(dd, gdpa, d, DestroyImageView);
    LOAD_DEV(dd, gdpa, d, CreateSampler);
    LOAD_DEV(dd, gdpa, d, DestroySampler);
    LOAD_DEV(dd, gdpa, d, CreateShaderModule);
    LOAD_DEV(dd, gdpa, d, DestroyShaderModule);
    LOAD_DEV(dd, gdpa, d, CreateDescriptorSetLayout);
    LOAD_DEV(dd, gdpa, d, DestroyDescriptorSetLayout);
    LOAD_DEV(dd, gdpa, d, CreateDescriptorPool);
    LOAD_DEV(dd, gdpa, d, DestroyDescriptorPool);
    LOAD_DEV(dd, gdpa, d, AllocateDescriptorSets);
    LOAD_DEV(dd, gdpa, d, UpdateDescriptorSets);
    LOAD_DEV(dd, gdpa, d, CreatePipelineLayout);
    LOAD_DEV(dd, gdpa, d, DestroyPipelineLayout);
    LOAD_DEV(dd, gdpa, d, CreateRenderPass);
    LOAD_DEV(dd, gdpa, d, DestroyRenderPass);
    LOAD_DEV(dd, gdpa, d, CreateGraphicsPipelines);
    LOAD_DEV(dd, gdpa, d, CreateComputePipelines);
    LOAD_DEV(dd, gdpa, d, DestroyPipeline);
    LOAD_DEV(dd, gdpa, d, CreateFramebuffer);
    LOAD_DEV(dd, gdpa, d, DestroyFramebuffer);
    LOAD_DEV(dd, gdpa, d, CreateCommandPool);
    LOAD_DEV(dd, gdpa, d, DestroyCommandPool);
    LOAD_DEV(dd, gdpa, d, AllocateCommandBuffers);
    LOAD_DEV(dd, gdpa, d, FreeCommandBuffers);
    LOAD_DEV(dd, gdpa, d, ResetCommandBuffer);
    LOAD_DEV(dd, gdpa, d, BeginCommandBuffer);
    LOAD_DEV(dd, gdpa, d, EndCommandBuffer);
    LOAD_DEV(dd, gdpa, d, CreateFence);
    LOAD_DEV(dd, gdpa, d, DestroyFence);
    LOAD_DEV(dd, gdpa, d, WaitForFences);
    LOAD_DEV(dd, gdpa, d, ResetFences);
    LOAD_DEV(dd, gdpa, d, CreateSemaphore);
    LOAD_DEV(dd, gdpa, d, DestroySemaphore);

    LOAD_DEV(dd, gdpa, d, CmdPipelineBarrier);
    LOAD_DEV(dd, gdpa, d, CmdCopyImage);
    LOAD_DEV(dd, gdpa, d, CmdBeginRenderPass);
    LOAD_DEV(dd, gdpa, d, CmdEndRenderPass);
    LOAD_DEV(dd, gdpa, d, CmdBindPipeline);
    LOAD_DEV(dd, gdpa, d, CmdBindDescriptorSets);
    LOAD_DEV(dd, gdpa, d, CmdPushConstants);
    LOAD_DEV(dd, gdpa, d, CmdSetViewport);
    LOAD_DEV(dd, gdpa, d, CmdSetScissor);
    LOAD_DEV(dd, gdpa, d, CmdDraw);
    LOAD_DEV(dd, gdpa, d, CmdDispatch);

    pthread_mutex_lock(&g_lock);
    dd->next = g_devs;
    g_devs = dd;
    pthread_mutex_unlock(&g_lock);
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL hook_DestroyDevice(
    VkDevice device, const VkAllocationCallbacks *pAllocator)
{
    if (!device) return;
    void *key = dispatch_key(device);
    pthread_mutex_lock(&g_lock);
    DeviceData **pp = &g_devs, *found = NULL;
    while (*pp) {
        if ((*pp)->key == key) { found = *pp; *pp = found->next; break; }
        pp = &(*pp)->next;
    }
    /* Clean up any swapchains owned by this device */
    SwapchainData **sp = &g_swaps;
    while (*sp) {
        if ((*sp)->dev == found) {
            SwapchainData *dead = *sp;
            *sp = dead->next;
            destroy_swapchain_resources(dead);
            free(dead);
        } else {
            sp = &(*sp)->next;
        }
    }
    pthread_mutex_unlock(&g_lock);
    if (found) {
        if (found->DestroyDevice) found->DestroyDevice(device, pAllocator);
        free(found);
    }
}

static VKAPI_ATTR void VKAPI_CALL hook_GetDeviceQueue(
    VkDevice device, uint32_t queueFamilyIndex, uint32_t queueIndex, VkQueue *pQueue)
{
    pthread_mutex_lock(&g_lock);
    DeviceData *dd = find_dev(dispatch_key(device));
    pthread_mutex_unlock(&g_lock);
    if (!dd || !dd->GetDeviceQueue) return;
    dd->GetDeviceQueue(device, queueFamilyIndex, queueIndex, pQueue);
    if (*pQueue) {
        pthread_mutex_lock(&g_lock);
        if (dd->queue_count < MAX_QUEUES) {
            dd->queues[dd->queue_count].queue = *pQueue;
            dd->queues[dd->queue_count].family = queueFamilyIndex;
            dd->queue_count++;
        }
        pthread_mutex_unlock(&g_lock);
    }
}

static VKAPI_ATTR void VKAPI_CALL hook_GetDeviceQueue2(
    VkDevice device, const VkDeviceQueueInfo2 *pQueueInfo, VkQueue *pQueue)
{
    pthread_mutex_lock(&g_lock);
    DeviceData *dd = find_dev(dispatch_key(device));
    pthread_mutex_unlock(&g_lock);
    if (!dd || !dd->GetDeviceQueue2) return;
    dd->GetDeviceQueue2(device, pQueueInfo, pQueue);
    if (*pQueue && pQueueInfo) {
        pthread_mutex_lock(&g_lock);
        if (dd->queue_count < MAX_QUEUES) {
            dd->queues[dd->queue_count].queue = *pQueue;
            dd->queues[dd->queue_count].family = pQueueInfo->queueFamilyIndex;
            dd->queue_count++;
        }
        pthread_mutex_unlock(&g_lock);
    }
}

static int format_supports_rgba8_storage(VkFormat fmt) {
    return fmt == VK_FORMAT_R8G8B8A8_UNORM || fmt == VK_FORMAT_B8G8R8A8_UNORM;
}

static VKAPI_ATTR VkResult VKAPI_CALL hook_CreateSwapchainKHR(
    VkDevice device,
    const VkSwapchainCreateInfoKHR *pCreateInfo,
    const VkAllocationCallbacks *pAllocator,
    VkSwapchainKHR *pSwapchain)
{
    pthread_once(&g_cfg_once, init_config);
    pthread_mutex_lock(&g_lock);
    DeviceData *dd = find_dev(dispatch_key(device));
    pthread_mutex_unlock(&g_lock);
    if (!dd || !dd->CreateSwapchainKHR) return VK_ERROR_INITIALIZATION_FAILED;

    if (!g_cfg.enabled || !pCreateInfo ||
        (g_cfg.max_w > 0 && pCreateInfo->imageExtent.width > g_cfg.max_w)) {
        return dd->CreateSwapchainKHR(device, pCreateInfo, pAllocator, pSwapchain);
    }

    VkSwapchainCreateInfoKHR ci = *pCreateInfo;
    VkSurfaceCapabilitiesKHR caps;
    VkImageUsageFlags supported = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (dd->inst && dd->inst->GetPhysicalDeviceSurfaceCapabilitiesKHR &&
        dd->inst->GetPhysicalDeviceSurfaceCapabilitiesKHR(dd->phys, ci.surface, &caps) == VK_SUCCESS) {
        supported = caps.supportedUsageFlags;
    }

    int want_compute = g_cfg.use_compute &&
                       format_supports_rgba8_storage(ci.imageFormat) &&
                       (supported & VK_IMAGE_USAGE_STORAGE_BIT) &&
                       (supported & VK_IMAGE_USAGE_TRANSFER_SRC_BIT);

    int can_frag = (supported & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) &&
                   (supported & VK_IMAGE_USAGE_TRANSFER_SRC_BIT);

    if (want_compute) {
        ci.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
    } else if (can_frag) {
        ci.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    } else {
        return dd->CreateSwapchainKHR(device, pCreateInfo, pAllocator, pSwapchain);
    }

    VkResult res = dd->CreateSwapchainKHR(device, &ci, pAllocator, pSwapchain);
    if (res != VK_SUCCESS) {
        /* Fallback transparently to unmodified swapchain if extra usage rejected */
        return dd->CreateSwapchainKHR(device, pCreateInfo, pAllocator, pSwapchain);
    }

    SwapchainData *sc = calloc(1, sizeof(*sc));
    sc->swapchain = *pSwapchain;
    sc->dev = dd;
    sc->format = ci.imageFormat;
    sc->extent = ci.imageExtent;

    if (!init_swapchain_resources(sc, want_compute)) {
        destroy_swapchain_resources(sc);
        free(sc);
        return VK_SUCCESS;
    }

    pthread_mutex_lock(&g_lock);
    sc->next = g_swaps;
    g_swaps = sc;
    pthread_mutex_unlock(&g_lock);
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL hook_DestroySwapchainKHR(
    VkDevice device, VkSwapchainKHR swapchain, const VkAllocationCallbacks *pAllocator)
{
    pthread_mutex_lock(&g_lock);
    DeviceData *dd = find_dev(dispatch_key(device));
    SwapchainData **pp = &g_swaps, *found = NULL;
    while (*pp) {
        if ((*pp)->swapchain == swapchain) { found = *pp; *pp = found->next; break; }
        pp = &(*pp)->next;
    }
    pthread_mutex_unlock(&g_lock);
    if (found) {
        destroy_swapchain_resources(found);
        free(found);
    }
    if (dd && dd->DestroySwapchainKHR)
        dd->DestroySwapchainKHR(device, swapchain, pAllocator);
}

static VKAPI_ATTR VkResult VKAPI_CALL hook_QueuePresentKHR(
    VkQueue queue, const VkPresentInfoKHR *pPresentInfo)
{
    pthread_mutex_lock(&g_lock);
    DeviceData *dd = find_dev(dispatch_key(queue));
    SwapchainData *sc = (pPresentInfo && pPresentInfo->swapchainCount == 1)
                        ? find_swap(pPresentInfo->pSwapchains[0]) : NULL;
    uint32_t qfamily = dd ? find_queue_family(dd, queue) : 0;
    pthread_mutex_unlock(&g_lock);

    if (!dd || !dd->QueuePresentKHR) return VK_ERROR_DEVICE_LOST;
    if (!g_cfg.enabled || !sc || !sc->active)
        return dd->QueuePresentKHR(queue, pPresentInfo);

    uint32_t imgIdx = pPresentInfo->pImageIndices[0];
    if (imgIdx >= sc->image_count)
        return dd->QueuePresentKHR(queue, pPresentInfo);

    if (!sc->cmd_ready) {
        if (!init_swapchain_cmd_ring(sc, qfamily))
            return dd->QueuePresentKHR(queue, pPresentInfo);
    }

    uint32_t slot = sc->ring_idx;
    sc->ring_idx = (sc->ring_idx + 1) % RING_SIZE;

    dd->WaitForFences(dd->device, 1, &sc->fences[slot], VK_TRUE, UINT64_MAX);
    dd->ResetFences(dd->device, 1, &sc->fences[slot]);

    VkCommandBuffer cb = sc->cmd_bufs[slot];
    dd->ResetCommandBuffer(cb, 0);
    VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    dd->BeginCommandBuffer(cb, &bi);

    /* 1. Copy swapchain image -> scratch image (UBWC DMA copy) */
    VkImageMemoryBarrier b1[2] = {
        { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER },
        { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER },
    };
    b1[0].srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b1[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    b1[0].oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    b1[0].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    b1[0].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b1[0].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b1[0].image = sc->images[imgIdx];
    b1[0].subresourceRange = (VkImageSubresourceRange){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };

    b1[1].srcAccessMask = 0;
    b1[1].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b1[1].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b1[1].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b1[1].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b1[1].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b1[1].image = sc->scratch_img;
    b1[1].subresourceRange = (VkImageSubresourceRange){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };

    dd->CmdPipelineBarrier(cb,
        VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
        0, 0, NULL, 0, NULL, 2, b1);

    VkImageCopy region = {0};
    region.srcSubresource = (VkImageSubresourceLayers){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.dstSubresource = (VkImageSubresourceLayers){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.extent = (VkExtent3D){ sc->extent.width, sc->extent.height, 1 };
    dd->CmdCopyImage(cb,
        sc->images[imgIdx], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        sc->scratch_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        1, &region);

    RcasPush pc = { g_cfg.sharpness, 1.0f / (float)sc->extent.width, 1.0f / (float)sc->extent.height };
    RcasCompPush cpc = { g_cfg.sharpness, (int32_t)sc->extent.width - 1, (int32_t)sc->extent.height - 1 };

    if (sc->compute_mode) {
        VkImageMemoryBarrier b2[2] = {
            { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER },
            { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER },
        };
        b2[0].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b2[0].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        b2[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b2[0].newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b2[0].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b2[0].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b2[0].image = sc->scratch_img;
        b2[0].subresourceRange = (VkImageSubresourceRange){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };

        b2[1].srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        b2[1].dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        b2[1].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        b2[1].newLayout = VK_IMAGE_LAYOUT_GENERAL;
        b2[1].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b2[1].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b2[1].image = sc->images[imgIdx];
        b2[1].subresourceRange = (VkImageSubresourceRange){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };

        dd->CmdPipelineBarrier(cb,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            0, 0, NULL, 0, NULL, 2, b2);

        dd->CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, sc->pipeline);
        dd->CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, sc->playout, 0, 1, &sc->comp_dsets[imgIdx], 0, NULL);
        dd->CmdPushConstants(cb, sc->playout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(cpc), &cpc);
        dd->CmdDispatch(cb, (sc->extent.width + 7) / 8, (sc->extent.height + 7) / 8, 1);

        VkImageMemoryBarrier b3 = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
        b3.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        b3.dstAccessMask = 0;
        b3.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
        b3.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        b3.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b3.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b3.image = sc->images[imgIdx];
        b3.subresourceRange = (VkImageSubresourceRange){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };

        dd->CmdPipelineBarrier(cb,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
            0, 0, NULL, 0, NULL, 1, &b3);
    } else {
        VkImageMemoryBarrier b2 = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
        b2.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b2.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        b2.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b2.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b2.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b2.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b2.image = sc->scratch_img;
        b2.subresourceRange = (VkImageSubresourceRange){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };

        dd->CmdPipelineBarrier(cb,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            0, 0, NULL, 0, NULL, 1, &b2);

        VkRenderPassBeginInfo rpbi = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
        rpbi.renderPass = sc->rpass;
        rpbi.framebuffer = sc->fbs[imgIdx];
        rpbi.renderArea.extent = sc->extent;
        dd->CmdBeginRenderPass(cb, &rpbi, VK_SUBPASS_CONTENTS_INLINE);

        VkViewport vp = { 0.0f, 0.0f, (float)sc->extent.width, (float)sc->extent.height, 0.0f, 1.0f };
        VkRect2D scRect = { {0, 0}, sc->extent };
        dd->CmdSetViewport(cb, 0, 1, &vp);
        dd->CmdSetScissor(cb, 0, 1, &scRect);
        dd->CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, sc->pipeline);
        dd->CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, sc->playout, 0, 1, &sc->frag_dset, 0, NULL);
        dd->CmdPushConstants(cb, sc->playout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
        dd->CmdDraw(cb, 3, 1, 0, 0);
        dd->CmdEndRenderPass(cb);
    }

    dd->EndCommandBuffer(cb);

    /* Submit RCAS pass waiting on app's present semaphores, signaling done_sems[slot] */
    VkPipelineStageFlags waitStages[16];
    uint32_t wcnt = pPresentInfo->waitSemaphoreCount;
    if (wcnt > 16) wcnt = 16;
    for (uint32_t i = 0; i < wcnt; i++)
        waitStages[i] = VK_PIPELINE_STAGE_TRANSFER_BIT;

    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.waitSemaphoreCount = wcnt;
    si.pWaitSemaphores = wcnt ? pPresentInfo->pWaitSemaphores : NULL;
    si.pWaitDstStageMask = wcnt ? waitStages : NULL;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cb;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &sc->done_sems[slot];

    if (dd->QueueSubmit(queue, 1, &si, sc->fences[slot]) != VK_SUCCESS)
        return dd->QueuePresentKHR(queue, pPresentInfo);

    VkPresentInfoKHR pi = *pPresentInfo;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &sc->done_sems[slot];
    return dd->QueuePresentKHR(queue, &pi);
}

/* ==================== Layer Boilerplate ==================== */

EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceLayerProperties(
    uint32_t *pPropertyCount, VkLayerProperties *pProperties)
{
    if (!pProperties) { *pPropertyCount = 1; return VK_SUCCESS; }
    if (*pPropertyCount < 1) { *pPropertyCount = 0; return VK_INCOMPLETE; }
    *pPropertyCount = 1;
    memset(pProperties, 0, sizeof(*pProperties));
    strncpy(pProperties->layerName, LAYER_NAME, VK_MAX_EXTENSION_NAME_SIZE - 1);
    pProperties->specVersion = VK_MAKE_VERSION(1, 3, 0);
    pProperties->implementationVersion = 1;
    strncpy(pProperties->description, LAYER_DESC, VK_MAX_DESCRIPTION_SIZE - 1);
    return VK_SUCCESS;
}

EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateDeviceLayerProperties(
    VkPhysicalDevice physicalDevice, uint32_t *pPropertyCount, VkLayerProperties *pProperties)
{
    (void)physicalDevice;
    return vkEnumerateInstanceLayerProperties(pPropertyCount, pProperties);
}

EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceExtensionProperties(
    const char *pLayerName, uint32_t *pPropertyCount, VkExtensionProperties *pProperties)
{
    (void)pProperties;
    if (pLayerName && strcmp(pLayerName, LAYER_NAME) == 0) {
        *pPropertyCount = 0;
        return VK_SUCCESS;
    }
    return VK_ERROR_LAYER_NOT_PRESENT;
}

EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateDeviceExtensionProperties(
    VkPhysicalDevice physicalDevice, const char *pLayerName,
    uint32_t *pPropertyCount, VkExtensionProperties *pProperties)
{
    if (pLayerName && strcmp(pLayerName, LAYER_NAME) == 0) {
        *pPropertyCount = 0;
        return VK_SUCCESS;
    }
    if (physicalDevice) {
        pthread_mutex_lock(&g_lock);
        InstanceData *id = find_inst(dispatch_key(physicalDevice));
        PFN_vkEnumerateDeviceExtensionProperties next_fn = id ? id->EnumerateDeviceExtensionProperties : NULL;
        pthread_mutex_unlock(&g_lock);
        if (next_fn)
            return next_fn(physicalDevice, pLayerName, pPropertyCount, pProperties);
    }
    return VK_ERROR_LAYER_NOT_PRESENT;
}

EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice device, const char *pName)
{
    if (!pName) return NULL;
    if (strcmp(pName, "vkGetDeviceProcAddr") == 0) return (PFN_vkVoidFunction)vkGetDeviceProcAddr;
    if (strcmp(pName, "vkDestroyDevice") == 0) return (PFN_vkVoidFunction)hook_DestroyDevice;
    if (strcmp(pName, "vkGetDeviceQueue") == 0) return (PFN_vkVoidFunction)hook_GetDeviceQueue;
    if (strcmp(pName, "vkGetDeviceQueue2") == 0) return (PFN_vkVoidFunction)hook_GetDeviceQueue2;
    if (strcmp(pName, "vkCreateSwapchainKHR") == 0) return (PFN_vkVoidFunction)hook_CreateSwapchainKHR;
    if (strcmp(pName, "vkDestroySwapchainKHR") == 0) return (PFN_vkVoidFunction)hook_DestroySwapchainKHR;
    if (strcmp(pName, "vkQueuePresentKHR") == 0) return (PFN_vkVoidFunction)hook_QueuePresentKHR;

    if (!device) return NULL;
    pthread_mutex_lock(&g_lock);
    DeviceData *dd = find_dev(dispatch_key(device));
    PFN_vkGetDeviceProcAddr gdpa = dd ? dd->gdpa : NULL;
    pthread_mutex_unlock(&g_lock);
    return gdpa ? gdpa(device, pName) : NULL;
}

EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance instance, const char *pName)
{
    if (!pName) return NULL;
    if (strcmp(pName, "vkGetInstanceProcAddr") == 0) return (PFN_vkVoidFunction)vkGetInstanceProcAddr;
    if (strcmp(pName, "vkCreateInstance") == 0) return (PFN_vkVoidFunction)hook_CreateInstance;
    if (strcmp(pName, "vkDestroyInstance") == 0) return (PFN_vkVoidFunction)hook_DestroyInstance;
    if (strcmp(pName, "vkCreateDevice") == 0) return (PFN_vkVoidFunction)hook_CreateDevice;
    if (strcmp(pName, "vkEnumerateInstanceLayerProperties") == 0) return (PFN_vkVoidFunction)vkEnumerateInstanceLayerProperties;
    if (strcmp(pName, "vkEnumerateDeviceLayerProperties") == 0) return (PFN_vkVoidFunction)vkEnumerateDeviceLayerProperties;
    if (strcmp(pName, "vkEnumerateInstanceExtensionProperties") == 0) return (PFN_vkVoidFunction)vkEnumerateInstanceExtensionProperties;
    if (strcmp(pName, "vkEnumerateDeviceExtensionProperties") == 0) return (PFN_vkVoidFunction)vkEnumerateDeviceExtensionProperties;
    /* Also expose device hooks via GIPA for callers resolving them from instance */
    PFN_vkVoidFunction df = vkGetDeviceProcAddr(VK_NULL_HANDLE, pName);
    if (df) return df;

    if (!instance) return NULL;
    pthread_mutex_lock(&g_lock);
    InstanceData *id = find_inst(dispatch_key(instance));
    PFN_vkGetInstanceProcAddr gipa = id ? id->gipa : NULL;
    pthread_mutex_unlock(&g_lock);
    return gipa ? gipa(instance, pName) : NULL;
}

EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkNegotiateLoaderLayerInterfaceVersion(
    VkNegotiateLayerInterface *pVersionStruct)
{
    if (!pVersionStruct || pVersionStruct->sType != LAYER_NEGOTIATE_INTERFACE_STRUCT)
        return VK_ERROR_INITIALIZATION_FAILED;
    if (pVersionStruct->loaderLayerInterfaceVersion > 2)
        pVersionStruct->loaderLayerInterfaceVersion = 2;
    pVersionStruct->pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
    pVersionStruct->pfnGetDeviceProcAddr = vkGetDeviceProcAddr;
    pVersionStruct->pfnGetPhysicalDeviceProcAddr = NULL;
    return VK_SUCCESS;
}
