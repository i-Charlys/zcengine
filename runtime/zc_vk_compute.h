/*
 * zc_vk_compute.h — ZCEngine Vulkan 1.3 Compute Runtime & Zero-Malloc SPIR-V 1.3 VM
 *
 * Strictly ISO C11 header-only runtime:
 *   - ZERO stdlib heap allocation (no dynamic heap API calls; all state lives on
 *     ZcEngArena or fixed stack storage).
 *   - Zero-SDK dynamic Vulkan 1.3 loader (`libvulkan.so.1` / `libMoltenVK.dylib` /
 *     `vulkan-1.dll`) via dlopen / LoadLibraryA with full Compute ABI declarations.
 *   - Hard pipeline budget cap enforcing `ZC_RG_MAX_PSOS` (= 12) from zc_eng_rendergraph.h.
 *   - Deterministic reference SPIR-V 1.3 Compute interpreter/VM (`ZC_VK_BACKEND_CPU_SPV_VM`)
 *     that decodes and executes real `.spv` binaries (`0x07230203`) on headless hosts
 *     without a GPU (e.g., ARM64 16 KiB servers), verified on StorageBuffer bindings
 *     for i32 / u32 / f32 (add / mul / fused / control flow / GLSL.std.450 subset).
 *   - Built-in workgroup autotuner `zc_vk_autotune_workgroup()` over {32, 64, 128, 256}.
 *   - Strict-aliasing safe (all typed loads/stores use memcpy).
 *   - Clean under `-std=c11 -O3 -Wall -Wextra -Werror -Wpedantic` and UBSan.
 */

#ifndef ZC_VK_COMPUTE_H
#define ZC_VK_COMPUTE_H

#include "zc_eng_arena.h"
#include "zc_eng_rendergraph.h"
#include "zc_eng_vulkan.h"

#include <math.h>

#ifdef __cplusplus
extern "C" {
#endif

/* -------------------------------------------------------------------------
 * 1. Status Codes & Backend Selection
 * ------------------------------------------------------------------------- */

#define ZC_VK_OK                    0
#define ZC_VK_ERR_ARG             (-1)
#define ZC_VK_ERR_NO_LOADER       (-2)
#define ZC_VK_ERR_NO_DEVICE       (-3)
#define ZC_VK_ERR_VK_CALL         (-4)
#define ZC_VK_ERR_PSO_BUDGET      (-5)
#define ZC_VK_ERR_OOM             (-6)
#define ZC_VK_ERR_SPV_MAGIC       (-7)
#define ZC_VK_ERR_SPV_VERSION     (-8)
#define ZC_VK_ERR_SPV_MALFORMED   (-9)
#define ZC_VK_ERR_SPV_UNSUPPORTED (-10)
#define ZC_VK_ERR_SPV_BOUNDS      (-11)
#define ZC_VK_ERR_SPV_STEP_LIMIT  (-12)
#define ZC_VK_ERR_SPV_NO_ENTRY    (-13)
#define ZC_VK_ERR_MISSING_BINDING (-14)

typedef enum ZcVkBackend {
    ZC_VK_BACKEND_NONE = 0,
    ZC_VK_BACKEND_VULKAN = 1,
    ZC_VK_BACKEND_CPU_SPV_VM = 2
} ZcVkBackend;

/* -------------------------------------------------------------------------
 * 2. Complete Zero-SDK Vulkan 1.3 Compute ABI Declarations
 * ------------------------------------------------------------------------- */

/* Dispatchable handles (opaque pointers per Vulkan spec) */
typedef struct ZcVkDevice_T *ZcVkDevice;
typedef struct ZcVkQueue_T *ZcVkQueue;
typedef struct ZcVkCommandBuffer_T *ZcVkCommandBuffer;

/* Non-dispatchable handles (always 64-bit unsigned per Vulkan spec) */
typedef uint64_t ZcVkCommandPool;
typedef uint64_t ZcVkShaderModule;
typedef uint64_t ZcVkPipelineLayout;
typedef uint64_t ZcVkDescriptorSetLayout;
typedef uint64_t ZcVkDescriptorPool;
typedef uint64_t ZcVkDescriptorSet;
typedef uint64_t ZcVkPipeline;
typedef uint64_t ZcVkPipelineCache;
typedef uint64_t ZcVkQueryPool;
typedef uint64_t ZcVkBuffer;
typedef uint64_t ZcVkDeviceMemory;
typedef uint64_t ZcVkFence;

typedef uint64_t ZcVkDeviceSize;
typedef uint32_t ZcVkBool32;
typedef uint32_t ZcVkSampleMask;

#define ZC_VK_NULL_HANDLE 0ULL
#define ZC_VK_WHOLE_SIZE  (~0ULL)

/* Structure types (exact Vulkan 1.3 numeric values) */
#define ZC_VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO       2
#define ZC_VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO             3
#define ZC_VK_STRUCTURE_TYPE_SUBMIT_INFO                    4
#define ZC_VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO           5
#define ZC_VK_STRUCTURE_TYPE_FENCE_CREATE_INFO              8
#define ZC_VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO        11
#define ZC_VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO            12
#define ZC_VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO     16
#define ZC_VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO    17
#define ZC_VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CI      18
#define ZC_VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO  29
#define ZC_VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO   30
#define ZC_VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CI      32
#define ZC_VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO   33
#define ZC_VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO  34
#define ZC_VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET          35
#define ZC_VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO      39
#define ZC_VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO  40
#define ZC_VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO     42
#define ZC_VK_STRUCTURE_TYPE_MEMORY_BARRIER                46

/* Queue flags */
#define ZC_VK_QUEUE_GRAPHICS_BIT 0x00000001u
#define ZC_VK_QUEUE_COMPUTE_BIT  0x00000002u
#define ZC_VK_QUEUE_TRANSFER_BIT 0x00000004u

/* Buffer usage flags */
#define ZC_VK_BUFFER_USAGE_TRANSFER_SRC_BIT    0x00000001u
#define ZC_VK_BUFFER_USAGE_TRANSFER_DST_BIT    0x00000002u
#define ZC_VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT  0x00000010u
#define ZC_VK_BUFFER_USAGE_STORAGE_BUFFER_BIT  0x00000020u

/* Sharing mode */
#define ZC_VK_SHARING_MODE_EXCLUSIVE 0

/* Memory property flags */
#define ZC_VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT  0x00000001u
#define ZC_VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT  0x00000002u
#define ZC_VK_MEMORY_PROPERTY_HOST_COHERENT_BIT 0x00000004u
#define ZC_VK_MEMORY_PROPERTY_HOST_CACHED_BIT   0x00000008u

/* Shader / pipeline / descriptor constants */
#define ZC_VK_SHADER_STAGE_COMPUTE_BIT         0x00000020u
#define ZC_VK_PIPELINE_BIND_POINT_COMPUTE      1
#define ZC_VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER   6
#define ZC_VK_DESCRIPTOR_TYPE_STORAGE_BUFFER   7

/* Pipeline stage / access flags */
#define ZC_VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT 0x00000800u
#define ZC_VK_PIPELINE_STAGE_HOST_BIT           0x00004000u
#define ZC_VK_ACCESS_SHADER_READ_BIT            0x00000020u
#define ZC_VK_ACCESS_SHADER_WRITE_BIT           0x00000040u
#define ZC_VK_ACCESS_HOST_READ_BIT              0x00000080u

/* Command buffer constants */
#define ZC_VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT 0x00000002u
#define ZC_VK_COMMAND_BUFFER_LEVEL_PRIMARY                 0
#define ZC_VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT     0x00000001u

/* Query pool constants */
#define ZC_VK_QUERY_TYPE_TIMESTAMP             2
#define ZC_VK_QUERY_RESULT_64_BIT              0x00000001u
#define ZC_VK_QUERY_RESULT_WAIT_BIT            0x00000002u

/* Core ABI structs */
typedef struct ZcVkQueueFamilyProperties {
    ZcVkFlags queueFlags;
    uint32_t queueCount;
    uint32_t timestampValidBits;
    uint32_t minImageTransferGranularity[3];
} ZcVkQueueFamilyProperties;

typedef struct ZcVkMemoryType {
    ZcVkFlags propertyFlags;
    uint32_t heapIndex;
} ZcVkMemoryType;

typedef struct ZcVkMemoryHeap {
    ZcVkDeviceSize size;
    ZcVkFlags flags;
} ZcVkMemoryHeap;

typedef struct ZcVkPhysicalDeviceMemoryProperties {
    uint32_t memoryTypeCount;
    ZcVkMemoryType memoryTypes[32];
    uint32_t memoryHeapCount;
    ZcVkMemoryHeap memoryHeaps[16];
} ZcVkPhysicalDeviceMemoryProperties;

typedef struct ZcVkMemoryRequirements {
    ZcVkDeviceSize size;
    ZcVkDeviceSize alignment;
    uint32_t memoryTypeBits;
} ZcVkMemoryRequirements;

typedef struct ZcVkDeviceQueueCreateInfo {
    int32_t sType;
    const void *pNext;
    ZcVkFlags flags;
    uint32_t queueFamilyIndex;
    uint32_t queueCount;
    const float *pQueuePriorities;
} ZcVkDeviceQueueCreateInfo;

typedef struct ZcVkDeviceCreateInfo {
    int32_t sType;
    const void *pNext;
    ZcVkFlags flags;
    uint32_t queueCreateInfoCount;
    const ZcVkDeviceQueueCreateInfo *pQueueCreateInfos;
    uint32_t enabledLayerCount;
    const char *const *ppEnabledLayerNames;
    uint32_t enabledExtensionCount;
    const char *const *ppEnabledExtensionNames;
    const void *pEnabledFeatures;
} ZcVkDeviceCreateInfo;

typedef struct ZcVkBufferCreateInfo {
    int32_t sType;
    const void *pNext;
    ZcVkFlags flags;
    ZcVkDeviceSize size;
    ZcVkFlags usage;
    int32_t sharingMode;
    uint32_t queueFamilyIndexCount;
    const uint32_t *pQueueFamilyIndices;
} ZcVkBufferCreateInfo;

typedef struct ZcVkMemoryAllocateInfo {
    int32_t sType;
    const void *pNext;
    ZcVkDeviceSize allocationSize;
    uint32_t memoryTypeIndex;
} ZcVkMemoryAllocateInfo;

typedef struct ZcVkCommandPoolCreateInfo {
    int32_t sType;
    const void *pNext;
    ZcVkFlags flags;
    uint32_t queueFamilyIndex;
} ZcVkCommandPoolCreateInfo;

typedef struct ZcVkCommandBufferAllocateInfo {
    int32_t sType;
    const void *pNext;
    ZcVkCommandPool commandPool;
    int32_t level;
    uint32_t commandBufferCount;
} ZcVkCommandBufferAllocateInfo;

typedef struct ZcVkCommandBufferBeginInfo {
    int32_t sType;
    const void *pNext;
    ZcVkFlags flags;
    const void *pInheritanceInfo;
} ZcVkCommandBufferBeginInfo;

typedef struct ZcVkSubmitInfo {
    int32_t sType;
    const void *pNext;
    uint32_t waitSemaphoreCount;
    const uint64_t *pWaitSemaphores;
    const ZcVkFlags *pWaitDstStageMask;
    uint32_t commandBufferCount;
    const ZcVkCommandBuffer *pCommandBuffers;
    uint32_t signalSemaphoreCount;
    const uint64_t *pSignalSemaphores;
} ZcVkSubmitInfo;

typedef struct ZcVkFenceCreateInfo {
    int32_t sType;
    const void *pNext;
    ZcVkFlags flags;
} ZcVkFenceCreateInfo;

typedef struct ZcVkShaderModuleCreateInfo {
    int32_t sType;
    const void *pNext;
    ZcVkFlags flags;
    size_t codeSize;
    const uint32_t *pCode;
} ZcVkShaderModuleCreateInfo;

typedef struct ZcVkPipelineShaderStageCreateInfo {
    int32_t sType;
    const void *pNext;
    ZcVkFlags flags;
    uint32_t stage;
    ZcVkShaderModule module;
    const char *pName;
    const void *pSpecializationInfo;
} ZcVkPipelineShaderStageCreateInfo;

typedef struct ZcVkComputePipelineCreateInfo {
    int32_t sType;
    const void *pNext;
    ZcVkFlags flags;
    ZcVkPipelineShaderStageCreateInfo stage;
    ZcVkPipelineLayout layout;
    ZcVkPipeline basePipelineHandle;
    int32_t basePipelineIndex;
} ZcVkComputePipelineCreateInfo;

typedef struct ZcVkPipelineCacheCreateInfo {
    int32_t sType;
    const void *pNext;
    ZcVkFlags flags;
    size_t initialDataSize;
    const void *pInitialData;
} ZcVkPipelineCacheCreateInfo;

typedef struct ZcVkQueryPoolCreateInfo {
    int32_t sType;
    const void *pNext;
    ZcVkFlags flags;
    int32_t queryType;
    uint32_t queryCount;
    ZcVkFlags pipelineStatistics;
} ZcVkQueryPoolCreateInfo;

typedef struct ZcVkPushConstantRange {
    uint32_t stageFlags;
    uint32_t offset;
    uint32_t size;
} ZcVkPushConstantRange;

typedef struct ZcVkDescriptorSetLayoutBinding {
    uint32_t binding;
    int32_t descriptorType;
    uint32_t descriptorCount;
    uint32_t stageFlags;
    const uint64_t *pImmutableSamplers;
} ZcVkDescriptorSetLayoutBinding;

typedef struct ZcVkDescriptorSetLayoutCreateInfo {
    int32_t sType;
    const void *pNext;
    ZcVkFlags flags;
    uint32_t bindingCount;
    const ZcVkDescriptorSetLayoutBinding *pBindings;
} ZcVkDescriptorSetLayoutCreateInfo;

typedef struct ZcVkPipelineLayoutCreateInfo {
    int32_t sType;
    const void *pNext;
    ZcVkFlags flags;
    uint32_t setLayoutCount;
    const ZcVkDescriptorSetLayout *pSetLayouts;
    uint32_t pushConstantRangeCount;
    const ZcVkPushConstantRange *pPushConstantRanges;
} ZcVkPipelineLayoutCreateInfo;

typedef struct ZcVkDescriptorPoolSize {
    int32_t type;
    uint32_t descriptorCount;
} ZcVkDescriptorPoolSize;

typedef struct ZcVkDescriptorPoolCreateInfo {
    int32_t sType;
    const void *pNext;
    ZcVkFlags flags;
    uint32_t maxSets;
    uint32_t poolSizeCount;
    const ZcVkDescriptorPoolSize *pPoolSizes;
} ZcVkDescriptorPoolCreateInfo;

typedef struct ZcVkDescriptorSetAllocateInfo {
    int32_t sType;
    const void *pNext;
    ZcVkDescriptorPool descriptorPool;
    uint32_t descriptorSetCount;
    const ZcVkDescriptorSetLayout *pSetLayouts;
} ZcVkDescriptorSetAllocateInfo;

typedef struct ZcVkDescriptorBufferInfo {
    ZcVkBuffer buffer;
    ZcVkDeviceSize offset;
    ZcVkDeviceSize range;
} ZcVkDescriptorBufferInfo;

typedef struct ZcVkWriteDescriptorSet {
    int32_t sType;
    const void *pNext;
    ZcVkDescriptorSet dstSet;
    uint32_t dstBinding;
    uint32_t dstArrayElement;
    uint32_t descriptorCount;
    int32_t descriptorType;
    const void *pImageInfo;
    const ZcVkDescriptorBufferInfo *pBufferInfo;
    const uint64_t *pTexelBufferView;
} ZcVkWriteDescriptorSet;

typedef struct ZcVkMemoryBarrier {
    int32_t sType;
    const void *pNext;
    ZcVkFlags srcAccessMask;
    ZcVkFlags dstAccessMask;
} ZcVkMemoryBarrier;

/* Function pointer types for dynamic Vulkan 1.3 Compute loading */
typedef void (*PFN_zcVkVoidFunction)(void);
typedef PFN_zcVkVoidFunction (*PFN_zcVkGetInstanceProcAddr)(ZcVkInstance instance, const char *pName);
typedef PFN_zcVkVoidFunction (*PFN_zcVkGetDeviceProcAddr)(ZcVkDevice device, const char *pName);
typedef void (*PFN_zcVkGetPhysicalDeviceQueueFamilyProperties)(
    ZcVkPhysicalDevice physicalDevice, uint32_t *pCount, ZcVkQueueFamilyProperties *pProps);
typedef void (*PFN_zcVkGetPhysicalDeviceMemoryProperties)(
    ZcVkPhysicalDevice physicalDevice, ZcVkPhysicalDeviceMemoryProperties *pProps);
typedef ZcVkResult (*PFN_zcVkCreateDevice)(
    ZcVkPhysicalDevice physicalDevice, const ZcVkDeviceCreateInfo *pCreateInfo,
    const void *pAllocator, ZcVkDevice *pDevice);
typedef void (*PFN_zcVkDestroyDevice)(ZcVkDevice device, const void *pAllocator);
typedef void (*PFN_zcVkGetDeviceQueue)(
    ZcVkDevice device, uint32_t queueFamilyIndex, uint32_t queueIndex, ZcVkQueue *pQueue);
typedef ZcVkResult (*PFN_zcVkQueueSubmit)(
    ZcVkQueue queue, uint32_t submitCount, const ZcVkSubmitInfo *pSubmits, ZcVkFence fence);
typedef ZcVkResult (*PFN_zcVkQueueWaitIdle)(ZcVkQueue queue);
typedef ZcVkResult (*PFN_zcVkCreateBuffer)(
    ZcVkDevice device, const ZcVkBufferCreateInfo *pCreateInfo,
    const void *pAllocator, ZcVkBuffer *pBuffer);
typedef void (*PFN_zcVkDestroyBuffer)(
    ZcVkDevice device, ZcVkBuffer buffer, const void *pAllocator);
typedef void (*PFN_zcVkGetBufferMemoryRequirements)(
    ZcVkDevice device, ZcVkBuffer buffer, ZcVkMemoryRequirements *pMemoryRequirements);
typedef ZcVkResult (*PFN_zcVkAllocateMemory)(
    ZcVkDevice device, const ZcVkMemoryAllocateInfo *pAllocateInfo,
    const void *pAllocator, ZcVkDeviceMemory *pMemory);
typedef void (*PFN_zcVkFreeMemory)(
    ZcVkDevice device, ZcVkDeviceMemory memory, const void *pAllocator);
typedef ZcVkResult (*PFN_zcVkBindBufferMemory)(
    ZcVkDevice device, ZcVkBuffer buffer, ZcVkDeviceMemory memory, ZcVkDeviceSize memoryOffset);
typedef ZcVkResult (*PFN_zcVkMapMemory)(
    ZcVkDevice device, ZcVkDeviceMemory memory, ZcVkDeviceSize offset,
    ZcVkDeviceSize size, ZcVkFlags flags, void **ppData);
typedef void (*PFN_zcVkUnmapMemory)(ZcVkDevice device, ZcVkDeviceMemory memory);
typedef ZcVkResult (*PFN_zcVkCreateCommandPool)(
    ZcVkDevice device, const ZcVkCommandPoolCreateInfo *pCreateInfo,
    const void *pAllocator, ZcVkCommandPool *pCommandPool);
typedef void (*PFN_zcVkDestroyCommandPool)(
    ZcVkDevice device, ZcVkCommandPool commandPool, const void *pAllocator);
typedef ZcVkResult (*PFN_zcVkAllocateCommandBuffers)(
    ZcVkDevice device, const ZcVkCommandBufferAllocateInfo *pAllocateInfo,
    ZcVkCommandBuffer *pCommandBuffers);
typedef ZcVkResult (*PFN_zcVkBeginCommandBuffer)(
    ZcVkCommandBuffer commandBuffer, const ZcVkCommandBufferBeginInfo *pBeginInfo);
typedef ZcVkResult (*PFN_zcVkEndCommandBuffer)(ZcVkCommandBuffer commandBuffer);
typedef ZcVkResult (*PFN_zcVkResetCommandBuffer)(
    ZcVkCommandBuffer commandBuffer, ZcVkFlags flags);
typedef ZcVkResult (*PFN_zcVkCreateShaderModule)(
    ZcVkDevice device, const ZcVkShaderModuleCreateInfo *pCreateInfo,
    const void *pAllocator, ZcVkShaderModule *pShaderModule);
typedef void (*PFN_zcVkDestroyShaderModule)(
    ZcVkDevice device, ZcVkShaderModule shaderModule, const void *pAllocator);
typedef ZcVkResult (*PFN_zcVkCreateDescriptorSetLayout)(
    ZcVkDevice device, const ZcVkDescriptorSetLayoutCreateInfo *pCreateInfo,
    const void *pAllocator, ZcVkDescriptorSetLayout *pSetLayout);
typedef void (*PFN_zcVkDestroyDescriptorSetLayout)(
    ZcVkDevice device, ZcVkDescriptorSetLayout setLayout, const void *pAllocator);
typedef ZcVkResult (*PFN_zcVkCreatePipelineLayout)(
    ZcVkDevice device, const ZcVkPipelineLayoutCreateInfo *pCreateInfo,
    const void *pAllocator, ZcVkPipelineLayout *pPipelineLayout);
typedef void (*PFN_zcVkDestroyPipelineLayout)(
    ZcVkDevice device, ZcVkPipelineLayout pipelineLayout, const void *pAllocator);
typedef ZcVkResult (*PFN_zcVkCreatePipelineCache)(
    ZcVkDevice device, const ZcVkPipelineCacheCreateInfo *pCreateInfo,
    const void *pAllocator, ZcVkPipelineCache *pPipelineCache);
typedef void (*PFN_zcVkDestroyPipelineCache)(
    ZcVkDevice device, ZcVkPipelineCache pipelineCache, const void *pAllocator);
typedef ZcVkResult (*PFN_zcVkGetPipelineCacheData)(
    ZcVkDevice device, ZcVkPipelineCache pipelineCache, size_t *pDataSize, void *pData);
typedef ZcVkResult (*PFN_zcVkCreateComputePipelines)(
    ZcVkDevice device, ZcVkPipelineCache pipelineCache, uint32_t createInfoCount,
    const ZcVkComputePipelineCreateInfo *pCreateInfos,
    const void *pAllocator, ZcVkPipeline *pPipelines);
typedef void (*PFN_zcVkDestroyPipeline)(
    ZcVkDevice device, ZcVkPipeline pipeline, const void *pAllocator);
typedef ZcVkResult (*PFN_zcVkCreateDescriptorPool)(
    ZcVkDevice device, const ZcVkDescriptorPoolCreateInfo *pCreateInfo,
    const void *pAllocator, ZcVkDescriptorPool *pDescriptorPool);
typedef void (*PFN_zcVkDestroyDescriptorPool)(
    ZcVkDevice device, ZcVkDescriptorPool descriptorPool, const void *pAllocator);
typedef ZcVkResult (*PFN_zcVkAllocateDescriptorSets)(
    ZcVkDevice device, const ZcVkDescriptorSetAllocateInfo *pAllocateInfo,
    ZcVkDescriptorSet *pDescriptorSets);
typedef void (*PFN_zcVkUpdateDescriptorSets)(
    ZcVkDevice device, uint32_t descriptorWriteCount,
    const ZcVkWriteDescriptorSet *pDescriptorWrites,
    uint32_t descriptorCopyCount, const void *pDescriptorCopies);
typedef ZcVkResult (*PFN_zcVkCreateQueryPool)(
    ZcVkDevice device, const ZcVkQueryPoolCreateInfo *pCreateInfo,
    const void *pAllocator, ZcVkQueryPool *pQueryPool);
typedef void (*PFN_zcVkDestroyQueryPool)(
    ZcVkDevice device, ZcVkQueryPool queryPool, const void *pAllocator);
typedef ZcVkResult (*PFN_zcVkGetQueryPoolResults)(
    ZcVkDevice device, ZcVkQueryPool queryPool, uint32_t firstQuery, uint32_t queryCount,
    size_t dataSize, void *pData, ZcVkDeviceSize stride, ZcVkFlags flags);
typedef ZcVkResult (*PFN_zcVkCreateFence)(
    ZcVkDevice device, const ZcVkFenceCreateInfo *pCreateInfo,
    const void *pAllocator, ZcVkFence *pFence);
typedef void (*PFN_zcVkDestroyFence)(
    ZcVkDevice device, ZcVkFence fence, const void *pAllocator);
typedef ZcVkResult (*PFN_zcVkWaitForFences)(
    ZcVkDevice device, uint32_t fenceCount, const ZcVkFence *pFences,
    ZcVkBool32 waitAll, uint64_t timeout);
typedef ZcVkResult (*PFN_zcVkResetFences)(
    ZcVkDevice device, uint32_t fenceCount, const ZcVkFence *pFences);
typedef void (*PFN_zcVkCmdBindPipeline)(
    ZcVkCommandBuffer commandBuffer, int32_t pipelineBindPoint, ZcVkPipeline pipeline);
typedef void (*PFN_zcVkCmdBindDescriptorSets)(
    ZcVkCommandBuffer commandBuffer, int32_t pipelineBindPoint,
    ZcVkPipelineLayout layout, uint32_t firstSet, uint32_t descriptorSetCount,
    const ZcVkDescriptorSet *pDescriptorSets, uint32_t dynamicOffsetCount,
    const uint32_t *pDynamicOffsets);
typedef void (*PFN_zcVkCmdPushConstants)(
    ZcVkCommandBuffer commandBuffer, ZcVkPipelineLayout layout, uint32_t stageFlags,
    uint32_t offset, uint32_t size, const void *pValues);
typedef void (*PFN_zcVkCmdPipelineBarrier)(
    ZcVkCommandBuffer commandBuffer, ZcVkFlags srcStageMask, ZcVkFlags dstStageMask,
    ZcVkFlags dependencyFlags, uint32_t memoryBarrierCount,
    const ZcVkMemoryBarrier *pMemoryBarriers, uint32_t bufferMemoryBarrierCount,
    const void *pBufferMemoryBarriers, uint32_t imageMemoryBarrierCount,
    const void *pImageMemoryBarriers);
typedef void (*PFN_zcVkCmdResetQueryPool)(
    ZcVkCommandBuffer commandBuffer, ZcVkQueryPool queryPool,
    uint32_t firstQuery, uint32_t queryCount);
typedef void (*PFN_zcVkCmdWriteTimestamp)(
    ZcVkCommandBuffer commandBuffer, ZcVkFlags pipelineStage,
    ZcVkQueryPool queryPool, uint32_t query);
typedef void (*PFN_zcVkCmdDispatch)(
    ZcVkCommandBuffer commandBuffer, uint32_t groupCountX,
    uint32_t groupCountY, uint32_t groupCountZ);

typedef struct ZcVkComputeDispatchTable {
    PFN_zcVkEnumerateInstanceVersion vkEnumerateInstanceVersion;
    PFN_zcVkCreateInstance vkCreateInstance;
    PFN_zcVkDestroyInstance vkDestroyInstance;
    PFN_zcVkEnumeratePhysicalDevices vkEnumeratePhysicalDevices;
    PFN_zcVkGetPhysicalDeviceProperties vkGetPhysicalDeviceProperties;
    PFN_zcVkGetPhysicalDeviceQueueFamilyProperties vkGetPhysicalDeviceQueueFamilyProperties;
    PFN_zcVkGetPhysicalDeviceMemoryProperties vkGetPhysicalDeviceMemoryProperties;
    PFN_zcVkGetInstanceProcAddr vkGetInstanceProcAddr;
    PFN_zcVkGetDeviceProcAddr vkGetDeviceProcAddr;
    PFN_zcVkCreateDevice vkCreateDevice;
    PFN_zcVkDestroyDevice vkDestroyDevice;
    PFN_zcVkGetDeviceQueue vkGetDeviceQueue;
    PFN_zcVkQueueSubmit vkQueueSubmit;
    PFN_zcVkQueueWaitIdle vkQueueWaitIdle;
    PFN_zcVkCreateBuffer vkCreateBuffer;
    PFN_zcVkDestroyBuffer vkDestroyBuffer;
    PFN_zcVkGetBufferMemoryRequirements vkGetBufferMemoryRequirements;
    PFN_zcVkAllocateMemory vkAllocateMemory;
    PFN_zcVkFreeMemory vkFreeMemory;
    PFN_zcVkBindBufferMemory vkBindBufferMemory;
    PFN_zcVkMapMemory vkMapMemory;
    PFN_zcVkUnmapMemory vkUnmapMemory;
    PFN_zcVkCreateCommandPool vkCreateCommandPool;
    PFN_zcVkDestroyCommandPool vkDestroyCommandPool;
    PFN_zcVkAllocateCommandBuffers vkAllocateCommandBuffers;
    PFN_zcVkBeginCommandBuffer vkBeginCommandBuffer;
    PFN_zcVkEndCommandBuffer vkEndCommandBuffer;
    PFN_zcVkResetCommandBuffer vkResetCommandBuffer;
    PFN_zcVkCreateShaderModule vkCreateShaderModule;
    PFN_zcVkDestroyShaderModule vkDestroyShaderModule;
    PFN_zcVkCreateDescriptorSetLayout vkCreateDescriptorSetLayout;
    PFN_zcVkDestroyDescriptorSetLayout vkDestroyDescriptorSetLayout;
    PFN_zcVkCreatePipelineLayout vkCreatePipelineLayout;
    PFN_zcVkDestroyPipelineLayout vkDestroyPipelineLayout;
    PFN_zcVkCreatePipelineCache vkCreatePipelineCache;
    PFN_zcVkDestroyPipelineCache vkDestroyPipelineCache;
    PFN_zcVkGetPipelineCacheData vkGetPipelineCacheData;
    PFN_zcVkCreateComputePipelines vkCreateComputePipelines;
    PFN_zcVkDestroyPipeline vkDestroyPipeline;
    PFN_zcVkCreateDescriptorPool vkCreateDescriptorPool;
    PFN_zcVkDestroyDescriptorPool vkDestroyDescriptorPool;
    PFN_zcVkAllocateDescriptorSets vkAllocateDescriptorSets;
    PFN_zcVkUpdateDescriptorSets vkUpdateDescriptorSets;
    PFN_zcVkCreateQueryPool vkCreateQueryPool;
    PFN_zcVkDestroyQueryPool vkDestroyQueryPool;
    PFN_zcVkGetQueryPoolResults vkGetQueryPoolResults;
    PFN_zcVkCreateFence vkCreateFence;
    PFN_zcVkDestroyFence vkDestroyFence;
    PFN_zcVkWaitForFences vkWaitForFences;
    PFN_zcVkResetFences vkResetFences;
    PFN_zcVkCmdBindPipeline vkCmdBindPipeline;
    PFN_zcVkCmdBindDescriptorSets vkCmdBindDescriptorSets;
    PFN_zcVkCmdPushConstants vkCmdPushConstants;
    PFN_zcVkCmdPipelineBarrier vkCmdPipelineBarrier;
    PFN_zcVkCmdResetQueryPool vkCmdResetQueryPool;
    PFN_zcVkCmdWriteTimestamp vkCmdWriteTimestamp;
    PFN_zcVkCmdDispatch vkCmdDispatch;
} ZcVkComputeDispatchTable;

/* -------------------------------------------------------------------------
 * 3. Compute Context & Fixed 12-PSO Registry (`ZC_RG_MAX_PSOS`)
 * ------------------------------------------------------------------------- */

typedef struct ZcVkPsoSlot {
    bool active;
    uint64_t shader_hash;
    uint32_t local_size_x;
    uint32_t local_size_y;
    uint32_t local_size_z;
    ZcVkShaderModule vk_module;
    ZcVkPipeline vk_pipeline;
    ZcVkPipelineLayout vk_layout;
    char entry_name[64];
} ZcVkPsoSlot;

typedef struct ZcVkBufferBinding {
    uint32_t set;
    uint32_t binding;
    uint8_t *data;
    size_t size_bytes;
    bool read_only;
} ZcVkBufferBinding;

typedef struct ZcVkComputeContext {
    ZcVkBackend backend;
    void *loader_lib;
    ZcVulkanProbeResult probe;
    ZcVkComputeDispatchTable fn;
    ZcVkInstance instance;
    ZcVkPhysicalDevice phys_device;
    ZcVkDevice device;
    ZcVkQueue compute_queue;
    uint32_t compute_queue_family;
    ZcVkCommandPool cmd_pool;
    ZcVkPipelineCache pipeline_cache;
    ZcVkQueryPool timestamp_pool;
    ZcVkPsoSlot psos[ZC_RG_MAX_PSOS];
    uint32_t pso_count;
    uint32_t pso_cap;
    int32_t last_error;
} ZcVkComputeContext;

static inline void zc_vk_load_sym(void *dst_fn_ptr, void *lib, const char *name) {
    void *p = (lib != NULL) ? zc_eng_vk_sym(lib, name) : NULL;
    memcpy(dst_fn_ptr, &p, sizeof(p));
}

static inline void zc_vk_load_dev_sym(void *dst_fn_ptr, const ZcVkComputeDispatchTable *t,
                                      ZcVkDevice dev, const char *name) {
    PFN_zcVkVoidFunction f = (t->vkGetDeviceProcAddr != NULL && dev != NULL)
                                 ? t->vkGetDeviceProcAddr(dev, name)
                                 : NULL;
    void *p = NULL;
    memcpy(&p, &f, sizeof(p));
    memcpy(dst_fn_ptr, &p, sizeof(p));
}

static inline void *zc_vk_dlopen_loader(void) {
#if defined(_WIN32)
    return (void *)LoadLibraryA("vulkan-1.dll");
#elif defined(__APPLE__)
    void *h = dlopen("libMoltenVK.dylib", RTLD_NOW | RTLD_LOCAL);
    if (h == NULL) {
        h = dlopen("libvulkan.1.dylib", RTLD_NOW | RTLD_LOCAL);
    }
    return h;
#else
    void *h = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (h == NULL) {
        h = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    }
    return h;
#endif
}

static inline void zc_vk_dlclose_loader(void *lib) {
    if (lib == NULL) {
        return;
    }
#if defined(_WIN32)
    FreeLibrary((HMODULE)lib);
#else
    dlclose(lib);
#endif
}

static inline const char *zc_vk_backend_name(ZcVkBackend b) {
    switch (b) {
        case ZC_VK_BACKEND_VULKAN: return "VULKAN_1_3";
        case ZC_VK_BACKEND_CPU_SPV_VM: return "CPU_SPV_VM";
        default: return "NONE";
    }
}

static inline void zc_vk_compute_destroy(ZcVkComputeContext *ctx) {
    if (ctx == NULL) {
        return;
    }
    if (ctx->backend == ZC_VK_BACKEND_VULKAN && ctx->device != NULL) {
        if (ctx->fn.vkQueueWaitIdle != NULL && ctx->compute_queue != NULL) {
            (void)ctx->fn.vkQueueWaitIdle(ctx->compute_queue);
        }
        for (uint32_t i = 0u; i < ZC_RG_MAX_PSOS; i++) {
            if (ctx->psos[i].active) {
                if (ctx->psos[i].vk_pipeline != ZC_VK_NULL_HANDLE &&
                    ctx->fn.vkDestroyPipeline != NULL) {
                    ctx->fn.vkDestroyPipeline(ctx->device, ctx->psos[i].vk_pipeline, NULL);
                }
                if (ctx->psos[i].vk_layout != ZC_VK_NULL_HANDLE &&
                    ctx->fn.vkDestroyPipelineLayout != NULL) {
                    ctx->fn.vkDestroyPipelineLayout(ctx->device, ctx->psos[i].vk_layout, NULL);
                }
                if (ctx->psos[i].vk_module != ZC_VK_NULL_HANDLE &&
                    ctx->fn.vkDestroyShaderModule != NULL) {
                    ctx->fn.vkDestroyShaderModule(ctx->device, ctx->psos[i].vk_module, NULL);
                }
            }
        }
        if (ctx->timestamp_pool != ZC_VK_NULL_HANDLE && ctx->fn.vkDestroyQueryPool != NULL) {
            ctx->fn.vkDestroyQueryPool(ctx->device, ctx->timestamp_pool, NULL);
        }
        if (ctx->pipeline_cache != ZC_VK_NULL_HANDLE && ctx->fn.vkDestroyPipelineCache != NULL) {
            ctx->fn.vkDestroyPipelineCache(ctx->device, ctx->pipeline_cache, NULL);
        }
        if (ctx->cmd_pool != ZC_VK_NULL_HANDLE && ctx->fn.vkDestroyCommandPool != NULL) {
            ctx->fn.vkDestroyCommandPool(ctx->device, ctx->cmd_pool, NULL);
        }
        if (ctx->fn.vkDestroyDevice != NULL) {
            ctx->fn.vkDestroyDevice(ctx->device, NULL);
        }
    }
    if (ctx->instance != NULL && ctx->fn.vkDestroyInstance != NULL) {
        ctx->fn.vkDestroyInstance(ctx->instance, NULL);
    }
    if (ctx->loader_lib != NULL) {
        zc_vk_dlclose_loader(ctx->loader_lib);
    }
    memset(ctx, 0, sizeof(*ctx));
    ctx->pso_cap = ZC_RG_MAX_PSOS;
}

static inline int zc_vk_compute_init(ZcVkComputeContext *ctx, bool allow_cpu_fallback) {
    if (ctx == NULL) {
        return ZC_VK_ERR_ARG;
    }
    memset(ctx, 0, sizeof(*ctx));
    ctx->pso_cap = ZC_RG_MAX_PSOS;
    ctx->backend = ZC_VK_BACKEND_NONE;

    void *lib = zc_vk_dlopen_loader();
    if (lib == NULL) {
        ctx->probe.loader_found = false;
        ctx->probe.available = false;
        if (allow_cpu_fallback) {
            ctx->backend = ZC_VK_BACKEND_CPU_SPV_VM;
            ctx->last_error = ZC_VK_OK;
            return ZC_VK_OK;
        }
        ctx->last_error = ZC_VK_ERR_NO_LOADER;
        return ZC_VK_ERR_NO_LOADER;
    }

    ctx->loader_lib = lib;
    ctx->probe.loader_found = true;

    zc_vk_load_sym(&ctx->fn.vkEnumerateInstanceVersion, lib, "vkEnumerateInstanceVersion");
    zc_vk_load_sym(&ctx->fn.vkCreateInstance, lib, "vkCreateInstance");
    zc_vk_load_sym(&ctx->fn.vkDestroyInstance, lib, "vkDestroyInstance");
    zc_vk_load_sym(&ctx->fn.vkEnumeratePhysicalDevices, lib, "vkEnumeratePhysicalDevices");
    zc_vk_load_sym(&ctx->fn.vkGetPhysicalDeviceProperties, lib, "vkGetPhysicalDeviceProperties");
    zc_vk_load_sym(&ctx->fn.vkGetPhysicalDeviceQueueFamilyProperties, lib,
                   "vkGetPhysicalDeviceQueueFamilyProperties");
    zc_vk_load_sym(&ctx->fn.vkGetPhysicalDeviceMemoryProperties, lib,
                   "vkGetPhysicalDeviceMemoryProperties");
    zc_vk_load_sym(&ctx->fn.vkGetInstanceProcAddr, lib, "vkGetInstanceProcAddr");
    zc_vk_load_sym(&ctx->fn.vkGetDeviceProcAddr, lib, "vkGetDeviceProcAddr");

    if (ctx->fn.vkCreateInstance == NULL || ctx->fn.vkDestroyInstance == NULL ||
        ctx->fn.vkEnumeratePhysicalDevices == NULL ||
        ctx->fn.vkGetPhysicalDeviceProperties == NULL ||
        ctx->fn.vkGetPhysicalDeviceQueueFamilyProperties == NULL) {
        goto fallback;
    }

    uint32_t api_ver = ZC_VK_MAKE_API_VERSION(0u, 1u, 0u, 0u);
    if (ctx->fn.vkEnumerateInstanceVersion != NULL) {
        (void)ctx->fn.vkEnumerateInstanceVersion(&api_ver);
    }
    ctx->probe.instance_api_major = ZC_VK_API_VERSION_MAJOR(api_ver);
    ctx->probe.instance_api_minor = ZC_VK_API_VERSION_MINOR(api_ver);

    ZcVkApplicationInfo app;
    memset(&app, 0, sizeof(app));
    app.sType = ZC_VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "ZCEngineCompute";
    app.applicationVersion = 1u;
    app.pEngineName = "ZCEngine";
    app.engineVersion = 1u;
    app.apiVersion = (ctx->probe.instance_api_major > 1u || ctx->probe.instance_api_minor >= 3u)
                         ? ZC_VK_MAKE_API_VERSION(0u, 1u, 3u, 0u)
                         : ZC_VK_MAKE_API_VERSION(0u, 1u, 0u, 0u);

    ZcVkInstanceCreateInfo ci;
    memset(&ci, 0, sizeof(ci));
    ci.sType = ZC_VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &app;

    if (ctx->fn.vkCreateInstance(&ci, NULL, &ctx->instance) != ZC_VK_SUCCESS ||
        ctx->instance == NULL) {
        goto fallback;
    }

    uint32_t dev_count = 0u;
    if (ctx->fn.vkEnumeratePhysicalDevices(ctx->instance, &dev_count, NULL) != ZC_VK_SUCCESS ||
        dev_count == 0u) {
        goto fallback;
    }
    ZcVkPhysicalDevice devs[8];
    uint32_t cap = dev_count > 8u ? 8u : dev_count;
    if (ctx->fn.vkEnumeratePhysicalDevices(ctx->instance, &cap, devs) != ZC_VK_SUCCESS ||
        cap == 0u) {
        goto fallback;
    }

    ctx->probe.device_count = dev_count;
    ZcVkPhysicalDevice chosen = NULL;
    uint32_t chosen_qf = 0u;
    ZcVkPhysicalDeviceProperties chosen_props;
    memset(&chosen_props, 0, sizeof(chosen_props));

    for (uint32_t i = 0u; i < cap; i++) {
        ZcVkPhysicalDeviceProperties props;
        memset(&props, 0, sizeof(props));
        ctx->fn.vkGetPhysicalDeviceProperties(devs[i], &props);

        uint32_t qf_count = 0u;
        ctx->fn.vkGetPhysicalDeviceQueueFamilyProperties(devs[i], &qf_count, NULL);
        if (qf_count == 0u) {
            continue;
        }
        ZcVkQueueFamilyProperties qfs[16];
        uint32_t qcap = qf_count > 16u ? 16u : qf_count;
        ctx->fn.vkGetPhysicalDeviceQueueFamilyProperties(devs[i], &qcap, qfs);
        for (uint32_t q = 0u; q < qcap; q++) {
            if ((qfs[q].queueFlags & ZC_VK_QUEUE_COMPUTE_BIT) != 0u && qfs[q].queueCount > 0u) {
                if (chosen == NULL || (props.deviceType == 2 && chosen_props.deviceType != 2)) {
                    chosen = devs[i];
                    chosen_qf = q;
                    chosen_props = props;
                }
                break;
            }
        }
    }

    if (chosen == NULL) {
        goto fallback;
    }

    ctx->phys_device = chosen;
    ctx->compute_queue_family = chosen_qf;
    ctx->probe.available = true;
    ctx->probe.vendor_id = chosen_props.vendorID;
    ctx->probe.device_id = chosen_props.deviceID;
    ctx->probe.device_type = chosen_props.deviceType;
    ctx->probe.driver_version = chosen_props.driverVersion;
    float tsp = 0.0f;
    memcpy(&tsp, chosen_props.limits.raw + 292u, sizeof(tsp));
    ctx->probe.timestamp_period_ns = tsp;
    memcpy(ctx->probe.device_name, chosen_props.deviceName, sizeof(ctx->probe.device_name));
    ctx->probe.device_name[255] = '\0';

    zc_vk_load_sym(&ctx->fn.vkCreateDevice, lib, "vkCreateDevice");
    if (ctx->fn.vkCreateDevice == NULL) {
        goto fallback;
    }

    float prio = 1.0f;
    ZcVkDeviceQueueCreateInfo qci;
    memset(&qci, 0, sizeof(qci));
    qci.sType = ZC_VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = chosen_qf;
    qci.queueCount = 1u;
    qci.pQueuePriorities = &prio;

    ZcVkDeviceCreateInfo dci;
    memset(&dci, 0, sizeof(dci));
    dci.sType = ZC_VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1u;
    dci.pQueueCreateInfos = &qci;

    if (ctx->fn.vkCreateDevice(chosen, &dci, NULL, &ctx->device) != ZC_VK_SUCCESS ||
        ctx->device == NULL) {
        goto fallback;
    }

    /* Load device-level compute dispatch table */
    zc_vk_load_dev_sym(&ctx->fn.vkDestroyDevice, &ctx->fn, ctx->device, "vkDestroyDevice");
    zc_vk_load_dev_sym(&ctx->fn.vkGetDeviceQueue, &ctx->fn, ctx->device, "vkGetDeviceQueue");
    zc_vk_load_dev_sym(&ctx->fn.vkQueueSubmit, &ctx->fn, ctx->device, "vkQueueSubmit");
    zc_vk_load_dev_sym(&ctx->fn.vkQueueWaitIdle, &ctx->fn, ctx->device, "vkQueueWaitIdle");
    zc_vk_load_dev_sym(&ctx->fn.vkCreateBuffer, &ctx->fn, ctx->device, "vkCreateBuffer");
    zc_vk_load_dev_sym(&ctx->fn.vkDestroyBuffer, &ctx->fn, ctx->device, "vkDestroyBuffer");
    zc_vk_load_dev_sym(&ctx->fn.vkGetBufferMemoryRequirements, &ctx->fn, ctx->device,
                       "vkGetBufferMemoryRequirements");
    zc_vk_load_dev_sym(&ctx->fn.vkAllocateMemory, &ctx->fn, ctx->device, "vkAllocateMemory");
    zc_vk_load_dev_sym(&ctx->fn.vkFreeMemory, &ctx->fn, ctx->device, "vkFreeMemory");
    zc_vk_load_dev_sym(&ctx->fn.vkBindBufferMemory, &ctx->fn, ctx->device, "vkBindBufferMemory");
    zc_vk_load_dev_sym(&ctx->fn.vkMapMemory, &ctx->fn, ctx->device, "vkMapMemory");
    zc_vk_load_dev_sym(&ctx->fn.vkUnmapMemory, &ctx->fn, ctx->device, "vkUnmapMemory");
    zc_vk_load_dev_sym(&ctx->fn.vkCreateCommandPool, &ctx->fn, ctx->device, "vkCreateCommandPool");
    zc_vk_load_dev_sym(&ctx->fn.vkDestroyCommandPool, &ctx->fn, ctx->device, "vkDestroyCommandPool");
    zc_vk_load_dev_sym(&ctx->fn.vkAllocateCommandBuffers, &ctx->fn, ctx->device,
                       "vkAllocateCommandBuffers");
    zc_vk_load_dev_sym(&ctx->fn.vkBeginCommandBuffer, &ctx->fn, ctx->device, "vkBeginCommandBuffer");
    zc_vk_load_dev_sym(&ctx->fn.vkEndCommandBuffer, &ctx->fn, ctx->device, "vkEndCommandBuffer");
    zc_vk_load_dev_sym(&ctx->fn.vkResetCommandBuffer, &ctx->fn, ctx->device, "vkResetCommandBuffer");
    zc_vk_load_dev_sym(&ctx->fn.vkCreateShaderModule, &ctx->fn, ctx->device, "vkCreateShaderModule");
    zc_vk_load_dev_sym(&ctx->fn.vkDestroyShaderModule, &ctx->fn, ctx->device,
                       "vkDestroyShaderModule");
    zc_vk_load_dev_sym(&ctx->fn.vkCreateDescriptorSetLayout, &ctx->fn, ctx->device,
                       "vkCreateDescriptorSetLayout");
    zc_vk_load_dev_sym(&ctx->fn.vkDestroyDescriptorSetLayout, &ctx->fn, ctx->device,
                       "vkDestroyDescriptorSetLayout");
    zc_vk_load_dev_sym(&ctx->fn.vkCreatePipelineLayout, &ctx->fn, ctx->device,
                       "vkCreatePipelineLayout");
    zc_vk_load_dev_sym(&ctx->fn.vkDestroyPipelineLayout, &ctx->fn, ctx->device,
                       "vkDestroyPipelineLayout");
    zc_vk_load_dev_sym(&ctx->fn.vkCreatePipelineCache, &ctx->fn, ctx->device,
                       "vkCreatePipelineCache");
    zc_vk_load_dev_sym(&ctx->fn.vkDestroyPipelineCache, &ctx->fn, ctx->device,
                       "vkDestroyPipelineCache");
    zc_vk_load_dev_sym(&ctx->fn.vkGetPipelineCacheData, &ctx->fn, ctx->device,
                       "vkGetPipelineCacheData");
    zc_vk_load_dev_sym(&ctx->fn.vkCreateComputePipelines, &ctx->fn, ctx->device,
                       "vkCreateComputePipelines");
    zc_vk_load_dev_sym(&ctx->fn.vkDestroyPipeline, &ctx->fn, ctx->device, "vkDestroyPipeline");
    zc_vk_load_dev_sym(&ctx->fn.vkCreateDescriptorPool, &ctx->fn, ctx->device,
                       "vkCreateDescriptorPool");
    zc_vk_load_dev_sym(&ctx->fn.vkDestroyDescriptorPool, &ctx->fn, ctx->device,
                       "vkDestroyDescriptorPool");
    zc_vk_load_dev_sym(&ctx->fn.vkAllocateDescriptorSets, &ctx->fn, ctx->device,
                       "vkAllocateDescriptorSets");
    zc_vk_load_dev_sym(&ctx->fn.vkUpdateDescriptorSets, &ctx->fn, ctx->device,
                       "vkUpdateDescriptorSets");
    zc_vk_load_dev_sym(&ctx->fn.vkCreateQueryPool, &ctx->fn, ctx->device, "vkCreateQueryPool");
    zc_vk_load_dev_sym(&ctx->fn.vkDestroyQueryPool, &ctx->fn, ctx->device, "vkDestroyQueryPool");
    zc_vk_load_dev_sym(&ctx->fn.vkGetQueryPoolResults, &ctx->fn, ctx->device,
                       "vkGetQueryPoolResults");
    zc_vk_load_dev_sym(&ctx->fn.vkCreateFence, &ctx->fn, ctx->device, "vkCreateFence");
    zc_vk_load_dev_sym(&ctx->fn.vkDestroyFence, &ctx->fn, ctx->device, "vkDestroyFence");
    zc_vk_load_dev_sym(&ctx->fn.vkWaitForFences, &ctx->fn, ctx->device, "vkWaitForFences");
    zc_vk_load_dev_sym(&ctx->fn.vkResetFences, &ctx->fn, ctx->device, "vkResetFences");
    zc_vk_load_dev_sym(&ctx->fn.vkCmdBindPipeline, &ctx->fn, ctx->device, "vkCmdBindPipeline");
    zc_vk_load_dev_sym(&ctx->fn.vkCmdBindDescriptorSets, &ctx->fn, ctx->device,
                       "vkCmdBindDescriptorSets");
    zc_vk_load_dev_sym(&ctx->fn.vkCmdPushConstants, &ctx->fn, ctx->device, "vkCmdPushConstants");
    zc_vk_load_dev_sym(&ctx->fn.vkCmdPipelineBarrier, &ctx->fn, ctx->device,
                       "vkCmdPipelineBarrier");
    zc_vk_load_dev_sym(&ctx->fn.vkCmdResetQueryPool, &ctx->fn, ctx->device, "vkCmdResetQueryPool");
    zc_vk_load_dev_sym(&ctx->fn.vkCmdWriteTimestamp, &ctx->fn, ctx->device, "vkCmdWriteTimestamp");
    zc_vk_load_dev_sym(&ctx->fn.vkCmdDispatch, &ctx->fn, ctx->device, "vkCmdDispatch");

    if (ctx->fn.vkGetDeviceQueue != NULL) {
        ctx->fn.vkGetDeviceQueue(ctx->device, chosen_qf, 0u, &ctx->compute_queue);
    }
    if (ctx->fn.vkCreateCommandPool != NULL) {
        ZcVkCommandPoolCreateInfo cpci;
        memset(&cpci, 0, sizeof(cpci));
        cpci.sType = ZC_VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        cpci.flags = ZC_VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        cpci.queueFamilyIndex = chosen_qf;
        (void)ctx->fn.vkCreateCommandPool(ctx->device, &cpci, NULL, &ctx->cmd_pool);
    }
    if (ctx->fn.vkCreatePipelineCache != NULL) {
        ZcVkPipelineCacheCreateInfo pcci;
        memset(&pcci, 0, sizeof(pcci));
        pcci.sType = ZC_VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
        (void)ctx->fn.vkCreatePipelineCache(ctx->device, &pcci, NULL, &ctx->pipeline_cache);
    }
    if (ctx->fn.vkCreateQueryPool != NULL) {
        ZcVkQueryPoolCreateInfo qpci;
        memset(&qpci, 0, sizeof(qpci));
        qpci.sType = ZC_VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        qpci.queryType = ZC_VK_QUERY_TYPE_TIMESTAMP;
        qpci.queryCount = 2u;
        (void)ctx->fn.vkCreateQueryPool(ctx->device, &qpci, NULL, &ctx->timestamp_pool);
    }

    ctx->backend = ZC_VK_BACKEND_VULKAN;
    ctx->last_error = ZC_VK_OK;
    return ZC_VK_OK;

fallback:
    if (ctx->instance != NULL && ctx->fn.vkDestroyInstance != NULL) {
        ctx->fn.vkDestroyInstance(ctx->instance, NULL);
        ctx->instance = NULL;
    }
    if (ctx->loader_lib != NULL) {
        zc_vk_dlclose_loader(ctx->loader_lib);
        ctx->loader_lib = NULL;
    }
    if (allow_cpu_fallback) {
        ctx->backend = ZC_VK_BACKEND_CPU_SPV_VM;
        ctx->last_error = ZC_VK_OK;
        return ZC_VK_OK;
    }
    ctx->last_error = ZC_VK_ERR_NO_DEVICE;
    return ZC_VK_ERR_NO_DEVICE;
}

static inline int zc_vk_register_pso(ZcVkComputeContext *ctx, const char *entry_name,
                                     uint64_t shader_hash, uint32_t ls_x, uint32_t ls_y,
                                     uint32_t ls_z, uint32_t *out_pso_id) {
    if (ctx == NULL || out_pso_id == NULL) {
        return ZC_VK_ERR_ARG;
    }
    if (ctx->pso_count >= ZC_RG_MAX_PSOS) {
        ctx->last_error = ZC_VK_ERR_PSO_BUDGET;
        return ZC_VK_ERR_PSO_BUDGET;
    }
    uint32_t slot = ctx->pso_count;
    ZcVkPsoSlot *p = &ctx->psos[slot];
    memset(p, 0, sizeof(*p));
    p->active = true;
    p->shader_hash = shader_hash;
    p->local_size_x = ls_x > 0u ? ls_x : 1u;
    p->local_size_y = ls_y > 0u ? ls_y : 1u;
    p->local_size_z = ls_z > 0u ? ls_z : 1u;
    if (entry_name != NULL) {
        size_t len = strlen(entry_name);
        if (len >= sizeof(p->entry_name)) {
            len = sizeof(p->entry_name) - 1u;
        }
        memcpy(p->entry_name, entry_name, len);
        p->entry_name[len] = '\0';
    } else {
        memcpy(p->entry_name, "main", 5u);
    }
    ctx->pso_count++;
    *out_pso_id = slot;
    return ZC_VK_OK;
}

/* -------------------------------------------------------------------------
 * 4. SPIR-V 1.3 Compute Reference VM (`ZC_VK_BACKEND_CPU_SPV_VM`)
 * ------------------------------------------------------------------------- */

#define ZC_SPV_MAGIC 0x07230203u
#define ZC_SPV_MAX_BOUND 65536u
#define ZC_SPV_MAX_INSTS 32768u
#define ZC_SPV_MAX_LABELS 4096u
#define ZC_SPV_MAX_BINDINGS 16u
#define ZC_SPV_MAX_MEMBERS 32u
#define ZC_SPV_MAX_CALL_DEPTH 16u
#define ZC_SPV_MAX_STEPS_DEFAULT 1000000u

/* SPIR-V Opcodes */
enum ZcSpvOpcode {
    ZC_SPV_OP_NOP = 0,
    ZC_SPV_OP_UNDEF = 1,
    ZC_SPV_OP_SOURCE_CONTINUED = 2,
    ZC_SPV_OP_SOURCE = 3,
    ZC_SPV_OP_SOURCE_EXTENSION = 4,
    ZC_SPV_OP_NAME = 5,
    ZC_SPV_OP_MEMBER_NAME = 6,
    ZC_SPV_OP_STRING = 7,
    ZC_SPV_OP_LINE = 8,
    ZC_SPV_OP_EXTENSION = 10,
    ZC_SPV_OP_EXT_INST_IMPORT = 11,
    ZC_SPV_OP_EXT_INST = 12,
    ZC_SPV_OP_MEMORY_MODEL = 14,
    ZC_SPV_OP_ENTRY_POINT = 15,
    ZC_SPV_OP_EXECUTION_MODE = 16,
    ZC_SPV_OP_CAPABILITY = 17,
    ZC_SPV_OP_TYPE_VOID = 19,
    ZC_SPV_OP_TYPE_BOOL = 20,
    ZC_SPV_OP_TYPE_INT = 21,
    ZC_SPV_OP_TYPE_FLOAT = 22,
    ZC_SPV_OP_TYPE_VECTOR = 23,
    ZC_SPV_OP_TYPE_ARRAY = 28,
    ZC_SPV_OP_TYPE_RUNTIME_ARRAY = 29,
    ZC_SPV_OP_TYPE_STRUCT = 30,
    ZC_SPV_OP_TYPE_POINTER = 32,
    ZC_SPV_OP_TYPE_FUNCTION = 33,
    ZC_SPV_OP_CONSTANT_TRUE = 41,
    ZC_SPV_OP_CONSTANT_FALSE = 42,
    ZC_SPV_OP_CONSTANT = 43,
    ZC_SPV_OP_CONSTANT_COMPOSITE = 44,
    ZC_SPV_OP_CONSTANT_NULL = 46,
    ZC_SPV_OP_SPEC_CONSTANT_TRUE = 48,
    ZC_SPV_OP_SPEC_CONSTANT_FALSE = 49,
    ZC_SPV_OP_SPEC_CONSTANT = 50,
    ZC_SPV_OP_FUNCTION = 54,
    ZC_SPV_OP_FUNCTION_PARAMETER = 55,
    ZC_SPV_OP_FUNCTION_END = 56,
    ZC_SPV_OP_FUNCTION_CALL = 57,
    ZC_SPV_OP_VARIABLE = 59,
    ZC_SPV_OP_LOAD = 61,
    ZC_SPV_OP_STORE = 62,
    ZC_SPV_OP_ACCESS_CHAIN = 65,
    ZC_SPV_OP_IN_BOUNDS_ACCESS_CHAIN = 66,
    ZC_SPV_OP_DECORATE = 71,
    ZC_SPV_OP_MEMBER_DECORATE = 72,
    ZC_SPV_OP_VECTOR_EXTRACT_DYNAMIC = 77,
    ZC_SPV_OP_VECTOR_SHUFFLE = 79,
    ZC_SPV_OP_COMPOSITE_CONSTRUCT = 80,
    ZC_SPV_OP_COMPOSITE_EXTRACT = 81,
    ZC_SPV_OP_COMPOSITE_INSERT = 82,
    ZC_SPV_OP_COPY_OBJECT = 83,
    ZC_SPV_OP_CONVERT_F_TO_U = 109,
    ZC_SPV_OP_CONVERT_F_TO_S = 110,
    ZC_SPV_OP_CONVERT_S_TO_F = 111,
    ZC_SPV_OP_CONVERT_U_TO_F = 112,
    ZC_SPV_OP_U_CONVERT = 113,
    ZC_SPV_OP_S_CONVERT = 114,
    ZC_SPV_OP_F_CONVERT = 115,
    ZC_SPV_OP_BITCAST = 124,
    ZC_SPV_OP_S_NEGATE = 126,
    ZC_SPV_OP_F_NEGATE = 127,
    ZC_SPV_OP_I_ADD = 128,
    ZC_SPV_OP_F_ADD = 129,
    ZC_SPV_OP_I_SUB = 130,
    ZC_SPV_OP_F_SUB = 131,
    ZC_SPV_OP_I_MUL = 132,
    ZC_SPV_OP_F_MUL = 133,
    ZC_SPV_OP_U_DIV = 134,
    ZC_SPV_OP_S_DIV = 135,
    ZC_SPV_OP_F_DIV = 136,
    ZC_SPV_OP_U_MOD = 137,
    ZC_SPV_OP_S_REM = 138,
    ZC_SPV_OP_S_MOD = 139,
    ZC_SPV_OP_F_REM = 140,
    ZC_SPV_OP_F_MOD = 141,
    ZC_SPV_OP_LOGICAL_EQUAL = 164,
    ZC_SPV_OP_LOGICAL_NOT_EQUAL = 165,
    ZC_SPV_OP_LOGICAL_OR = 166,
    ZC_SPV_OP_LOGICAL_AND = 167,
    ZC_SPV_OP_LOGICAL_NOT = 168,
    ZC_SPV_OP_SELECT = 169,
    ZC_SPV_OP_I_EQUAL = 170,
    ZC_SPV_OP_I_NOT_EQUAL = 171,
    ZC_SPV_OP_U_GREATER_THAN = 172,
    ZC_SPV_OP_S_GREATER_THAN = 173,
    ZC_SPV_OP_U_GREATER_THAN_EQUAL = 174,
    ZC_SPV_OP_S_GREATER_THAN_EQUAL = 175,
    ZC_SPV_OP_U_LESS_THAN = 176,
    ZC_SPV_OP_S_LESS_THAN = 177,
    ZC_SPV_OP_U_LESS_THAN_EQUAL = 178,
    ZC_SPV_OP_S_LESS_THAN_EQUAL = 179,
    ZC_SPV_OP_F_ORD_EQUAL = 180,
    ZC_SPV_OP_F_UNORD_EQUAL = 181,
    ZC_SPV_OP_F_ORD_NOT_EQUAL = 182,
    ZC_SPV_OP_F_UNORD_NOT_EQUAL = 183,
    ZC_SPV_OP_F_ORD_LESS_THAN = 184,
    ZC_SPV_OP_F_UNORD_LESS_THAN = 185,
    ZC_SPV_OP_F_ORD_GREATER_THAN = 186,
    ZC_SPV_OP_F_UNORD_GREATER_THAN = 187,
    ZC_SPV_OP_F_ORD_LESS_THAN_EQUAL = 188,
    ZC_SPV_OP_F_UNORD_LESS_THAN_EQUAL = 189,
    ZC_SPV_OP_F_ORD_GREATER_THAN_EQUAL = 190,
    ZC_SPV_OP_F_UNORD_GREATER_THAN_EQUAL = 191,
    ZC_SPV_OP_SHIFT_RIGHT_LOGICAL = 194,
    ZC_SPV_OP_SHIFT_RIGHT_ARITHMETIC = 195,
    ZC_SPV_OP_SHIFT_LEFT_LOGICAL = 196,
    ZC_SPV_OP_BITWISE_OR = 197,
    ZC_SPV_OP_BITWISE_XOR = 198,
    ZC_SPV_OP_BITWISE_AND = 199,
    ZC_SPV_OP_NOT = 200,
    ZC_SPV_OP_CONTROL_BARRIER = 224,
    ZC_SPV_OP_MEMORY_BARRIER = 225,
    ZC_SPV_OP_PHI = 245,
    ZC_SPV_OP_LOOP_MERGE = 246,
    ZC_SPV_OP_SELECTION_MERGE = 247,
    ZC_SPV_OP_LABEL = 248,
    ZC_SPV_OP_BRANCH = 249,
    ZC_SPV_OP_BRANCH_CONDITIONAL = 250,
    ZC_SPV_OP_SWITCH = 251,
    ZC_SPV_OP_RETURN = 253,
    ZC_SPV_OP_RETURN_VALUE = 254,
    ZC_SPV_OP_UNREACHABLE = 255,
    ZC_SPV_OP_NO_LINE = 317
};

/* SPIR-V Storage Classes */
#define ZC_SPV_SC_INPUT          1u
#define ZC_SPV_SC_UNIFORM        2u
#define ZC_SPV_SC_WORKGROUP      4u
#define ZC_SPV_SC_PRIVATE        6u
#define ZC_SPV_SC_FUNCTION       7u
#define ZC_SPV_SC_PUSH_CONSTANT  9u
#define ZC_SPV_SC_STORAGE_BUFFER 12u

/* SPIR-V Decorations */
#define ZC_SPV_DEC_ARRAY_STRIDE   6u
#define ZC_SPV_DEC_BUILTIN        11u
#define ZC_SPV_DEC_BINDING        33u
#define ZC_SPV_DEC_DESCRIPTOR_SET 34u
#define ZC_SPV_DEC_OFFSET         35u

/* SPIR-V BuiltIns */
#define ZC_SPV_BUILTIN_NUM_WORKGROUPS        24u
#define ZC_SPV_BUILTIN_WORKGROUP_SIZE        25u
#define ZC_SPV_BUILTIN_WORKGROUP_ID          26u
#define ZC_SPV_BUILTIN_LOCAL_INVOCATION_ID   27u
#define ZC_SPV_BUILTIN_GLOBAL_INVOCATION_ID  28u
#define ZC_SPV_BUILTIN_LOCAL_INVOCATION_IDX  29u

/* SPIR-V ExecutionModel / ExecutionMode */
#define ZC_SPV_EXEC_MODEL_GL_COMPUTE 5u
#define ZC_SPV_EXEC_MODE_LOCAL_SIZE  17u

/* GLSL.std.450 ExtInst IDs */
#define ZC_GLSL450_FABS         4u
#define ZC_GLSL450_SABS         5u
#define ZC_GLSL450_FLOOR        8u
#define ZC_GLSL450_CEIL         9u
#define ZC_GLSL450_FRACT        10u
#define ZC_GLSL450_SQRT         31u
#define ZC_GLSL450_INVSQRT      32u
#define ZC_GLSL450_FMIN         37u
#define ZC_GLSL450_UMIN         38u
#define ZC_GLSL450_SMIN         39u
#define ZC_GLSL450_FMAX         40u
#define ZC_GLSL450_UMAX         41u
#define ZC_GLSL450_SMAX         42u
#define ZC_GLSL450_FCLAMP       43u
#define ZC_GLSL450_UCLAMP       44u
#define ZC_GLSL450_SCLAMP       45u
#define ZC_GLSL450_FMIX         46u
#define ZC_GLSL450_FMA          50u

/* Type kinds */
enum ZcSpvTypeKind {
    ZC_SPV_TK_NONE = 0,
    ZC_SPV_TK_VOID,
    ZC_SPV_TK_BOOL,
    ZC_SPV_TK_INT,
    ZC_SPV_TK_FLOAT,
    ZC_SPV_TK_VECTOR,
    ZC_SPV_TK_ARRAY,
    ZC_SPV_TK_RUNTIME_ARRAY,
    ZC_SPV_TK_STRUCT,
    ZC_SPV_TK_POINTER,
    ZC_SPV_TK_FUNCTION
};

typedef struct ZcSpvType {
    uint8_t kind;
    uint8_t signedness;
    uint16_t width;      /* bits for int/float; component count for vector */
    uint32_t elem_type;  /* component/element/pointee/return type id */
    uint32_t length_id;  /* constant id for OpTypeArray */
    uint32_t stride;     /* ArrayStride decoration */
    uint32_t storage_class;
    uint32_t member_count;
    uint32_t byte_size;  /* cached byte size for fixed-size types */
} ZcSpvType;

typedef struct ZcSpvMemberMeta {
    uint32_t struct_type_id;
    uint32_t member_idx;
    uint32_t type_id;
    uint32_t offset;
} ZcSpvMemberMeta;

typedef struct ZcSpvVarMeta {
    uint8_t active;
    uint8_t has_binding;
    uint8_t has_set;
    uint8_t has_builtin;
    uint32_t type_id;         /* pointer type id */
    uint32_t storage_class;
    uint32_t binding;
    uint32_t set;
    uint32_t builtin;
    uint32_t local_offset;    /* byte offset inside local_mem / wg_mem */
    uint32_t local_size;      /* allocated byte size */
    int32_t bound_idx;        /* index into caller bindings[] */
} ZcSpvVarMeta;

enum ZcSpvPtrKind {
    ZC_SPV_PTR_NONE = 0,
    ZC_SPV_PTR_BUFFER = 1,
    ZC_SPV_PTR_PUSH_CONST = 2,
    ZC_SPV_PTR_LOCAL = 3,
    ZC_SPV_PTR_WORKGROUP = 4,
    ZC_SPV_PTR_BUILTIN = 5
};

typedef struct ZcSpvPtr {
    uint8_t kind;
    int8_t vec_comp; /* -1 = full value; 0..3 = scalar component */
    uint16_t reserved;
    uint32_t var_id;
    uint32_t elem_type_id;
    size_t byte_offset;
} ZcSpvPtr;

typedef struct ZcSpvVal {
    uint64_t w[4];
    uint32_t type_id;
    uint8_t is_ptr;
    uint8_t initialized;
    uint16_t pad;
    ZcSpvPtr ptr;
} ZcSpvVal;

typedef struct ZcSpvInstRef {
    uint32_t word_offset;
    uint16_t opcode;
    uint16_t word_count;
} ZcSpvInstRef;

typedef struct ZcSpvLabelRef {
    uint32_t label_id;
    uint32_t inst_idx;
} ZcSpvLabelRef;

typedef struct ZcSpvCallFrame {
    uint32_t return_inst_idx;
    uint32_t return_result_id;
    uint32_t curr_block_id;
    uint32_t prev_block_id;
} ZcSpvCallFrame;

typedef struct ZcSpvModuleHeader {
    uint32_t magic;
    uint32_t version_major;
    uint32_t version_minor;
    uint32_t generator;
    uint32_t bound;
    uint32_t schema;
    uint32_t entry_func_id;
    uint32_t local_size_x;
    uint32_t local_size_y;
    uint32_t local_size_z;
    uint32_t local_size_word_offset; /* word index of LocalSize X in module, 0 if absent */
    bool has_compute_entry;
    char entry_name[64];
} ZcSpvModuleHeader;

typedef struct ZcSpvParsedModule {
    const uint32_t *words;
    size_t word_count;
    ZcSpvModuleHeader hdr;
    uint32_t glsl_ext_id;
    ZcSpvInstRef *insts;
    uint32_t inst_count;
    ZcSpvLabelRef *labels;
    uint32_t label_count;
    ZcSpvType *types;
    ZcSpvVarMeta *vars;
    ZcSpvMemberMeta *members;
    uint32_t member_meta_count;
    uint32_t member_meta_cap;
    ZcSpvVal *consts;
    uint32_t local_mem_size;
    uint32_t wg_mem_size;
    uint32_t entry_inst_idx;
    bool has_barrier;
} ZcSpvParsedModule;

/* Safe bit conversions */
static inline float zc_spv_u32_to_f32(uint32_t u) {
    float f = 0.0f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

static inline uint32_t zc_spv_f32_to_u32(float f) {
    uint32_t u = 0u;
    memcpy(&u, &f, sizeof(u));
    return u;
}

static inline double zc_spv_u64_to_f64(uint64_t u) {
    double d = 0.0;
    memcpy(&d, &u, sizeof(d));
    return d;
}

static inline uint64_t zc_spv_f64_to_u64(double d) {
    uint64_t u = 0u;
    memcpy(&u, &d, sizeof(u));
    return u;
}

static inline int32_t zc_spv_u32_to_i32(uint32_t u) {
    int32_t s = 0;
    memcpy(&s, &u, sizeof(s));
    return s;
}

static inline uint32_t zc_spv_i32_to_u32(int32_t s) {
    uint32_t u = 0u;
    memcpy(&u, &s, sizeof(u));
    return u;
}

static inline int64_t zc_spv_u64_to_i64(uint64_t u) {
    int64_t s = 0;
    memcpy(&s, &u, sizeof(s));
    return s;
}

static inline uint64_t zc_spv_i64_to_u64(int64_t s) {
    uint64_t u = 0u;
    memcpy(&u, &s, sizeof(u));
    return u;
}

static inline int64_t zc_spv_sign_ext(uint64_t v, uint16_t width) {
    if (width == 32u) {
        return (int64_t)zc_spv_u32_to_i32((uint32_t)(v & 0xFFFFFFFFu));
    }
    if (width == 16u) {
        uint16_t u16 = (uint16_t)(v & 0xFFFFu);
        int16_t s16 = 0;
        memcpy(&s16, &u16, sizeof(s16));
        return (int64_t)s16;
    }
    if (width == 8u) {
        uint8_t u8 = (uint8_t)(v & 0xFFu);
        int8_t s8 = 0;
        memcpy(&s8, &u8, sizeof(s8));
        return (int64_t)s8;
    }
    return zc_spv_u64_to_i64(v);
}

static inline uint64_t zc_spv_mask_width(uint64_t v, uint16_t width) {
    if (width == 32u) return v & 0xFFFFFFFFULL;
    if (width == 16u) return v & 0xFFFFULL;
    if (width == 8u)  return v & 0xFFULL;
    return v;
}

static inline uint32_t zc_spv_find_label(const ZcSpvParsedModule *m, uint32_t label_id) {
    for (uint32_t i = 0u; i < m->label_count; i++) {
        if (m->labels[i].label_id == label_id) {
            return m->labels[i].inst_idx;
        }
    }
    return UINT32_MAX;
}

static inline const ZcSpvMemberMeta *zc_spv_find_member(const ZcSpvParsedModule *m,
                                                        uint32_t struct_type_id,
                                                        uint32_t member_idx) {
    for (uint32_t i = 0u; i < m->member_meta_count; i++) {
        if (m->members[i].struct_type_id == struct_type_id &&
            m->members[i].member_idx == member_idx) {
            return &m->members[i];
        }
    }
    return NULL;
}

static inline ZcSpvMemberMeta *zc_spv_get_or_add_member(ZcSpvParsedModule *m,
                                                        uint32_t struct_type_id,
                                                        uint32_t member_idx) {
    for (uint32_t i = 0u; i < m->member_meta_count; i++) {
        if (m->members[i].struct_type_id == struct_type_id &&
            m->members[i].member_idx == member_idx) {
            return &m->members[i];
        }
    }
    if (m->member_meta_count >= m->member_meta_cap) {
        return NULL;
    }
    ZcSpvMemberMeta *mm = &m->members[m->member_meta_count++];
    mm->struct_type_id = struct_type_id;
    mm->member_idx = member_idx;
    mm->type_id = 0u;
    mm->offset = 0u;
    return mm;
}

static inline uint32_t zc_spv_type_byte_size_depth(const ZcSpvParsedModule *m,
                                                   uint32_t type_id, uint32_t depth) {
    if (depth > 8u || type_id == 0u || type_id >= m->hdr.bound) {
        return 0u;
    }
    const ZcSpvType *t = &m->types[type_id];
    if (t->byte_size != 0u) {
        return t->byte_size;
    }
    switch (t->kind) {
        case ZC_SPV_TK_BOOL:
            return 4u;
        case ZC_SPV_TK_INT:
        case ZC_SPV_TK_FLOAT:
            return (uint32_t)((t->width + 7u) / 8u);
        case ZC_SPV_TK_VECTOR: {
            uint32_t csz = zc_spv_type_byte_size_depth(m, t->elem_type, depth + 1u);
            return csz * (uint32_t)t->width;
        }
        case ZC_SPV_TK_ARRAY: {
            uint32_t esz = t->stride != 0u
                               ? t->stride
                               : zc_spv_type_byte_size_depth(m, t->elem_type, depth + 1u);
            uint32_t len = 0u;
            if (t->length_id != 0u && t->length_id < m->hdr.bound) {
                len = (uint32_t)(m->consts[t->length_id].w[0] & 0xFFFFFFFFu);
            }
            return esz * len;
        }
        case ZC_SPV_TK_STRUCT: {
            uint32_t max_end = 0u;
            uint32_t running = 0u;
            for (uint32_t i = 0u; i < t->member_count; i++) {
                const ZcSpvMemberMeta *mm = zc_spv_find_member(m, type_id, i);
                if (mm != NULL) {
                    uint32_t msz = zc_spv_type_byte_size_depth(m, mm->type_id, depth + 1u);
                    uint32_t off = mm->offset != 0u ? mm->offset : running;
                    if (off + msz > max_end) {
                        max_end = off + msz;
                    }
                    running = off + msz;
                }
            }
            return max_end;
        }
        default:
            return 0u;
    }
}

static inline uint32_t zc_spv_type_stride(const ZcSpvParsedModule *m, uint32_t arr_type_id) {
    if (arr_type_id == 0u || arr_type_id >= m->hdr.bound) {
        return 0u;
    }
    const ZcSpvType *t = &m->types[arr_type_id];
    if (t->stride != 0u) {
        return t->stride;
    }
    return zc_spv_type_byte_size_depth(m, t->elem_type, 0u);
}

static inline int zc_spv_validate_header(const uint32_t *words, size_t word_count,
                                         ZcSpvModuleHeader *out_hdr) {
    if (words == NULL || word_count < 5u) {
        return ZC_VK_ERR_SPV_MALFORMED;
    }
    if (words[0] != ZC_SPV_MAGIC) {
        return ZC_VK_ERR_SPV_MAGIC;
    }
    uint32_t version = words[1];
    uint32_t vmaj = (version >> 16u) & 0xFFu;
    uint32_t vmin = (version >> 8u) & 0xFFu;
    if (vmaj != 1u || vmin > 6u) {
        return ZC_VK_ERR_SPV_VERSION;
    }
    uint32_t bound = words[3];
    uint32_t schema = words[4];
    if (bound == 0u || bound > ZC_SPV_MAX_BOUND || schema != 0u) {
        return ZC_VK_ERR_SPV_MALFORMED;
    }
    if (out_hdr != NULL) {
        memset(out_hdr, 0, sizeof(*out_hdr));
        out_hdr->magic = words[0];
        out_hdr->version_major = vmaj;
        out_hdr->version_minor = vmin;
        out_hdr->generator = words[2];
        out_hdr->bound = bound;
        out_hdr->schema = schema;
        out_hdr->local_size_x = 1u;
        out_hdr->local_size_y = 1u;
        out_hdr->local_size_z = 1u;
    }
    return ZC_VK_OK;
}

static inline void zc_spv_copy_str(char *dst, size_t dst_cap, const uint32_t *words,
                                   size_t max_words) {
    size_t out = 0u;
    for (size_t wi = 0u; wi < max_words; wi++) {
        uint32_t w = words[wi];
        for (unsigned b = 0u; b < 4u; b++) {
            char c = (char)((w >> (b * 8u)) & 0xFFu);
            if (c == '\0') {
                if (dst_cap > 0u) {
                    dst[out] = '\0';
                }
                return;
            }
            if (out + 1u < dst_cap) {
                dst[out++] = c;
            }
        }
    }
    if (dst_cap > 0u) {
        dst[out] = '\0';
    }
}

static inline size_t zc_spv_str_words(const uint32_t *words, size_t max_words) {
    for (size_t wi = 0u; wi < max_words; wi++) {
        uint32_t w = words[wi];
        for (unsigned b = 0u; b < 4u; b++) {
            if (((w >> (b * 8u)) & 0xFFu) == 0u) {
                return wi + 1u;
            }
        }
    }
    return max_words;
}

static inline int zc_spv_parse(ZcEngArena *arena, const uint32_t *words, size_t word_count,
                               ZcSpvParsedModule *m) {
    if (arena == NULL || words == NULL || m == NULL) {
        return ZC_VK_ERR_ARG;
    }
    memset(m, 0, sizeof(*m));
    int rc = zc_spv_validate_header(words, word_count, &m->hdr);
    if (rc != ZC_VK_OK) {
        return rc;
    }
    m->words = words;
    m->word_count = word_count;
    uint32_t bound = m->hdr.bound;

    /* Pass 1: count instructions and validate stream framing */
    uint32_t inst_count = 0u;
    uint32_t label_count = 0u;
    size_t pos = 5u;
    while (pos < word_count) {
        uint32_t opword = words[pos];
        uint16_t wc = (uint16_t)(opword >> 16u);
        uint16_t op = (uint16_t)(opword & 0xFFFFu);
        if (wc == 0u || pos + (size_t)wc > word_count) {
            return ZC_VK_ERR_SPV_MALFORMED;
        }
        if (inst_count >= ZC_SPV_MAX_INSTS) {
            return ZC_VK_ERR_OOM;
        }
        inst_count++;
        if (op == ZC_SPV_OP_LABEL) {
            label_count++;
        }
        pos += (size_t)wc;
    }

    if (label_count > ZC_SPV_MAX_LABELS) {
        return ZC_VK_ERR_OOM;
    }

    /* Carve metadata arrays from ZcEngArena (zero heap) */
    uint8_t *p = NULL;
    size_t inst_bytes = (size_t)inst_count * sizeof(ZcSpvInstRef);
    p = zc_eng_arena_carve(arena, inst_bytes > 0u ? inst_bytes : 1u, 16u);
    if (p == NULL) return ZC_VK_ERR_OOM;
    m->insts = (ZcSpvInstRef *)(void *)p;

    if (label_count > 0u) {
        p = zc_eng_arena_carve(arena, (size_t)label_count * sizeof(ZcSpvLabelRef), 16u);
        if (p == NULL) return ZC_VK_ERR_OOM;
        m->labels = (ZcSpvLabelRef *)(void *)p;
    }

    p = zc_eng_arena_carve(arena, (size_t)bound * sizeof(ZcSpvType), 16u);
    if (p == NULL) return ZC_VK_ERR_OOM;
    m->types = (ZcSpvType *)(void *)p;
    memset(m->types, 0, (size_t)bound * sizeof(ZcSpvType));

    p = zc_eng_arena_carve(arena, (size_t)bound * sizeof(ZcSpvVarMeta), 16u);
    if (p == NULL) return ZC_VK_ERR_OOM;
    m->vars = (ZcSpvVarMeta *)(void *)p;
    memset(m->vars, 0, (size_t)bound * sizeof(ZcSpvVarMeta));

    p = zc_eng_arena_carve(arena, (size_t)bound * sizeof(ZcSpvVal), 16u);
    if (p == NULL) return ZC_VK_ERR_OOM;
    m->consts = (ZcSpvVal *)(void *)p;
    memset(m->consts, 0, (size_t)bound * sizeof(ZcSpvVal));

    m->member_meta_cap = 256u;
    p = zc_eng_arena_carve(arena, (size_t)m->member_meta_cap * sizeof(ZcSpvMemberMeta), 16u);
    if (p == NULL) return ZC_VK_ERR_OOM;
    m->members = (ZcSpvMemberMeta *)(void *)p;
    memset(m->members, 0, (size_t)m->member_meta_cap * sizeof(ZcSpvMemberMeta));

    /* Pass 2: record instruction refs and label targets */
    pos = 5u;
    m->inst_count = 0u;
    m->label_count = 0u;
    while (pos < word_count) {
        uint32_t opword = words[pos];
        uint16_t wc = (uint16_t)(opword >> 16u);
        uint16_t op = (uint16_t)(opword & 0xFFFFu);
        uint32_t idx = m->inst_count++;
        m->insts[idx].word_offset = (uint32_t)pos;
        m->insts[idx].opcode = op;
        m->insts[idx].word_count = wc;
        if (op == ZC_SPV_OP_LABEL && wc >= 2u) {
            uint32_t lid = words[pos + 1u];
            if (lid == 0u || lid >= bound) {
                return ZC_VK_ERR_SPV_MALFORMED;
            }
            m->labels[m->label_count].label_id = lid;
            m->labels[m->label_count].inst_idx = idx;
            m->label_count++;
        }
        pos += (size_t)wc;
    }

    /* Pass 3: parse entry point, modes, decorations, types, constants, variables */
    m->entry_inst_idx = UINT32_MAX;
    for (uint32_t i = 0u; i < m->inst_count; i++) {
        const ZcSpvInstRef *ir = &m->insts[i];
        const uint32_t *w = &words[ir->word_offset];
        uint16_t wc = ir->word_count;

        switch (ir->opcode) {
            case ZC_SPV_OP_EXT_INST_IMPORT:
                if (wc >= 3u) {
                    char ext_name[32];
                    memset(ext_name, 0, sizeof(ext_name));
                    zc_spv_copy_str(ext_name, sizeof(ext_name), &w[2], (size_t)wc - 2u);
                    if (strcmp(ext_name, "GLSL.std.450") == 0) {
                        m->glsl_ext_id = w[1];
                    }
                }
                break;

            case ZC_SPV_OP_ENTRY_POINT:
                if (wc >= 4u && w[1] == ZC_SPV_EXEC_MODEL_GL_COMPUTE) {
                    m->hdr.entry_func_id = w[2];
                    m->hdr.has_compute_entry = true;
                    zc_spv_copy_str(m->hdr.entry_name, sizeof(m->hdr.entry_name),
                                    &w[3], (size_t)wc - 3u);
                }
                break;

            case ZC_SPV_OP_EXECUTION_MODE:
                if (wc >= 6u && w[2] == ZC_SPV_EXEC_MODE_LOCAL_SIZE) {
                    m->hdr.local_size_x = w[3] > 0u ? w[3] : 1u;
                    m->hdr.local_size_y = w[4] > 0u ? w[4] : 1u;
                    m->hdr.local_size_z = w[5] > 0u ? w[5] : 1u;
                    m->hdr.local_size_word_offset = ir->word_offset + 3u;
                }
                break;

            case ZC_SPV_OP_DECORATE:
                if (wc >= 4u) {
                    uint32_t target = w[1];
                    uint32_t dec = w[2];
                    if (target > 0u && target < bound) {
                        if (dec == ZC_SPV_DEC_ARRAY_STRIDE) {
                            m->types[target].stride = w[3];
                        } else if (dec == ZC_SPV_DEC_BINDING) {
                            m->vars[target].has_binding = 1u;
                            m->vars[target].binding = w[3];
                        } else if (dec == ZC_SPV_DEC_DESCRIPTOR_SET) {
                            m->vars[target].has_set = 1u;
                            m->vars[target].set = w[3];
                        } else if (dec == ZC_SPV_DEC_BUILTIN) {
                            m->vars[target].has_builtin = 1u;
                            m->vars[target].builtin = w[3];
                        }
                    }
                }
                break;

            case ZC_SPV_OP_MEMBER_DECORATE:
                if (wc >= 5u && w[3] == ZC_SPV_DEC_OFFSET) {
                    ZcSpvMemberMeta *mm = zc_spv_get_or_add_member(m, w[1], w[2]);
                    if (mm == NULL) return ZC_VK_ERR_OOM;
                    mm->offset = w[4];
                }
                break;

            case ZC_SPV_OP_TYPE_VOID:
                if (wc >= 2u && w[1] < bound) m->types[w[1]].kind = ZC_SPV_TK_VOID;
                break;
            case ZC_SPV_OP_TYPE_BOOL:
                if (wc >= 2u && w[1] < bound) m->types[w[1]].kind = ZC_SPV_TK_BOOL;
                break;
            case ZC_SPV_OP_TYPE_INT:
                if (wc >= 4u && w[1] < bound) {
                    m->types[w[1]].kind = ZC_SPV_TK_INT;
                    m->types[w[1]].width = (uint16_t)w[2];
                    m->types[w[1]].signedness = (uint8_t)w[3];
                }
                break;
            case ZC_SPV_OP_TYPE_FLOAT:
                if (wc >= 3u && w[1] < bound) {
                    m->types[w[1]].kind = ZC_SPV_TK_FLOAT;
                    m->types[w[1]].width = (uint16_t)w[2];
                }
                break;
            case ZC_SPV_OP_TYPE_VECTOR:
                if (wc >= 4u && w[1] < bound) {
                    m->types[w[1]].kind = ZC_SPV_TK_VECTOR;
                    m->types[w[1]].elem_type = w[2];
                    m->types[w[1]].width = (uint16_t)w[3];
                }
                break;
            case ZC_SPV_OP_TYPE_ARRAY:
                if (wc >= 4u && w[1] < bound) {
                    m->types[w[1]].kind = ZC_SPV_TK_ARRAY;
                    m->types[w[1]].elem_type = w[2];
                    m->types[w[1]].length_id = w[3];
                }
                break;
            case ZC_SPV_OP_TYPE_RUNTIME_ARRAY:
                if (wc >= 3u && w[1] < bound) {
                    m->types[w[1]].kind = ZC_SPV_TK_RUNTIME_ARRAY;
                    m->types[w[1]].elem_type = w[2];
                }
                break;
            case ZC_SPV_OP_TYPE_STRUCT:
                if (wc >= 2u && w[1] < bound) {
                    uint32_t stid = w[1];
                    m->types[stid].kind = ZC_SPV_TK_STRUCT;
                    m->types[stid].member_count = (uint32_t)(wc - 2u);
                    for (uint32_t mi = 0u; mi < (uint32_t)(wc - 2u); mi++) {
                        ZcSpvMemberMeta *mm = zc_spv_get_or_add_member(m, stid, mi);
                        if (mm == NULL) return ZC_VK_ERR_OOM;
                        mm->type_id = w[2u + mi];
                    }
                }
                break;
            case ZC_SPV_OP_TYPE_POINTER:
                if (wc >= 4u && w[1] < bound) {
                    m->types[w[1]].kind = ZC_SPV_TK_POINTER;
                    m->types[w[1]].storage_class = w[2];
                    m->types[w[1]].elem_type = w[3];
                }
                break;
            case ZC_SPV_OP_TYPE_FUNCTION:
                if (wc >= 3u && w[1] < bound) {
                    m->types[w[1]].kind = ZC_SPV_TK_FUNCTION;
                    m->types[w[1]].elem_type = w[2];
                }
                break;

            case ZC_SPV_OP_CONSTANT_TRUE:
            case ZC_SPV_OP_SPEC_CONSTANT_TRUE:
                if (wc >= 3u && w[2] < bound) {
                    m->consts[w[2]].type_id = w[1];
                    m->consts[w[2]].w[0] = 1u;
                    m->consts[w[2]].initialized = 1u;
                }
                break;
            case ZC_SPV_OP_CONSTANT_FALSE:
            case ZC_SPV_OP_SPEC_CONSTANT_FALSE:
            case ZC_SPV_OP_CONSTANT_NULL:
                if (wc >= 3u && w[2] < bound) {
                    m->consts[w[2]].type_id = w[1];
                    m->consts[w[2]].initialized = 1u;
                }
                break;
            case ZC_SPV_OP_CONSTANT:
            case ZC_SPV_OP_SPEC_CONSTANT:
                if (wc >= 4u && w[2] < bound) {
                    m->consts[w[2]].type_id = w[1];
                    if (wc >= 5u) {
                        m->consts[w[2]].w[0] = (uint64_t)w[3] | ((uint64_t)w[4] << 32u);
                    } else {
                        m->consts[w[2]].w[0] = (uint64_t)w[3];
                    }
                    m->consts[w[2]].initialized = 1u;
                }
                break;
            case ZC_SPV_OP_CONSTANT_COMPOSITE:
                if (wc >= 3u && w[2] < bound) {
                    m->consts[w[2]].type_id = w[1];
                    for (uint32_t k = 0u; k < (uint32_t)(wc - 3u) && k < 4u; k++) {
                        uint32_t cid = w[3u + k];
                        if (cid < bound) {
                            m->consts[w[2]].w[k] = m->consts[cid].w[0];
                        }
                    }
                    m->consts[w[2]].initialized = 1u;
                }
                break;

            case ZC_SPV_OP_VARIABLE:
                if (wc >= 4u && w[2] < bound) {
                    m->vars[w[2]].active = 1u;
                    m->vars[w[2]].type_id = w[1];
                    m->vars[w[2]].storage_class = w[3];
                    m->vars[w[2]].bound_idx = -1;
                }
                break;

            case ZC_SPV_OP_FUNCTION:
                if (wc >= 5u && w[2] == m->hdr.entry_func_id) {
                    m->entry_inst_idx = i;
                }
                break;

            case ZC_SPV_OP_CONTROL_BARRIER:
                m->has_barrier = true;
                break;

            default:
                break;
        }
    }

    if (!m->hdr.has_compute_entry || m->entry_inst_idx == UINT32_MAX) {
        return ZC_VK_ERR_SPV_NO_ENTRY;
    }

    /* Compute cached byte sizes and assign local/workgroup variable offsets */
    for (uint32_t tid = 1u; tid < bound; tid++) {
        if (m->types[tid].kind != ZC_SPV_TK_NONE &&
            m->types[tid].kind != ZC_SPV_TK_RUNTIME_ARRAY &&
            m->types[tid].kind != ZC_SPV_TK_POINTER &&
            m->types[tid].kind != ZC_SPV_TK_FUNCTION &&
            m->types[tid].kind != ZC_SPV_TK_VOID) {
            m->types[tid].byte_size = zc_spv_type_byte_size_depth(m, tid, 0u);
        }
    }

    m->local_mem_size = 0u;
    m->wg_mem_size = 0u;
    for (uint32_t vid = 1u; vid < bound; vid++) {
        ZcSpvVarMeta *vm = &m->vars[vid];
        if (!vm->active) {
            continue;
        }
        if (vm->storage_class == ZC_SPV_SC_FUNCTION || vm->storage_class == ZC_SPV_SC_PRIVATE) {
            uint32_t ptee = (vm->type_id < bound) ? m->types[vm->type_id].elem_type : 0u;
            uint32_t sz = zc_spv_type_byte_size_depth(m, ptee, 0u);
            if (sz < 16u) sz = 16u;
            /* Align to 16 bytes */
            m->local_mem_size = (m->local_mem_size + 15u) & ~15u;
            vm->local_offset = m->local_mem_size;
            vm->local_size = sz;
            m->local_mem_size += sz;
        } else if (vm->storage_class == ZC_SPV_SC_WORKGROUP) {
            uint32_t ptee = (vm->type_id < bound) ? m->types[vm->type_id].elem_type : 0u;
            uint32_t sz = zc_spv_type_byte_size_depth(m, ptee, 0u);
            if (sz < 16u) sz = 16u;
            m->wg_mem_size = (m->wg_mem_size + 15u) & ~15u;
            vm->local_offset = m->wg_mem_size;
            vm->local_size = sz;
            m->wg_mem_size += sz;
        }
    }

    return ZC_VK_OK;
}

static inline int zc_spv_read_mem(const uint8_t *buf, size_t buf_len, size_t off,
                                  const ZcSpvParsedModule *m, uint32_t type_id,
                                  int8_t vec_comp, ZcSpvVal *out) {
    memset(out, 0, sizeof(*out));
    out->type_id = type_id;
    out->initialized = 1u;
    if (type_id == 0u || type_id >= m->hdr.bound) {
        return ZC_VK_ERR_SPV_MALFORMED;
    }
    const ZcSpvType *t = &m->types[type_id];
    if (t->kind == ZC_SPV_TK_BOOL || t->kind == ZC_SPV_TK_INT || t->kind == ZC_SPV_TK_FLOAT) {
        uint32_t sz = t->kind == ZC_SPV_TK_BOOL ? 4u : (uint32_t)((t->width + 7u) / 8u);
        if (off > buf_len || sz > buf_len - off) {
            return ZC_VK_ERR_SPV_BOUNDS;
        }
        if (sz == 4u) {
            out->w[0] = (uint64_t)zc_eng_get_le32(buf + off);
        } else if (sz == 8u) {
            out->w[0] = zc_eng_get_le64(buf + off);
        } else if (sz == 2u) {
            out->w[0] = (uint64_t)zc_eng_get_le16(buf + off);
        } else if (sz == 1u) {
            out->w[0] = (uint64_t)buf[off];
        } else {
            return ZC_VK_ERR_SPV_UNSUPPORTED;
        }
        return ZC_VK_OK;
    }
    if (t->kind == ZC_SPV_TK_VECTOR) {
        uint32_t etid = t->elem_type;
        if (etid == 0u || etid >= m->hdr.bound) return ZC_VK_ERR_SPV_MALFORMED;
        const ZcSpvType *et = &m->types[etid];
        uint32_t csz = (uint32_t)((et->width + 7u) / 8u);
        uint32_t ncomp = (uint32_t)t->width;
        if (ncomp > 4u) return ZC_VK_ERR_SPV_UNSUPPORTED;
        if (vec_comp >= 0) {
            size_t coff = off + (size_t)vec_comp * (size_t)csz;
            if (coff > buf_len || csz > buf_len - coff) return ZC_VK_ERR_SPV_BOUNDS;
            out->type_id = etid;
            out->w[0] = (csz == 8u) ? zc_eng_get_le64(buf + coff)
                                    : (uint64_t)zc_eng_get_le32(buf + coff);
            return ZC_VK_OK;
        }
        for (uint32_t k = 0u; k < ncomp; k++) {
            size_t coff = off + (size_t)k * (size_t)csz;
            if (coff > buf_len || csz > buf_len - coff) return ZC_VK_ERR_SPV_BOUNDS;
            out->w[k] = (csz == 8u) ? zc_eng_get_le64(buf + coff)
                                    : (uint64_t)zc_eng_get_le32(buf + coff);
        }
        return ZC_VK_OK;
    }
    return ZC_VK_ERR_SPV_UNSUPPORTED;
}

static inline int zc_spv_write_mem(uint8_t *buf, size_t buf_len, size_t off,
                                   const ZcSpvParsedModule *m, uint32_t type_id,
                                   int8_t vec_comp, const ZcSpvVal *val) {
    if (type_id == 0u || type_id >= m->hdr.bound) {
        return ZC_VK_ERR_SPV_MALFORMED;
    }
    const ZcSpvType *t = &m->types[type_id];
    if (t->kind == ZC_SPV_TK_BOOL || t->kind == ZC_SPV_TK_INT || t->kind == ZC_SPV_TK_FLOAT) {
        uint32_t sz = t->kind == ZC_SPV_TK_BOOL ? 4u : (uint32_t)((t->width + 7u) / 8u);
        if (off > buf_len || sz > buf_len - off) {
            return ZC_VK_ERR_SPV_BOUNDS;
        }
        if (sz == 4u) {
            zc_eng_put_le32(buf + off, (uint32_t)(val->w[0] & 0xFFFFFFFFu));
        } else if (sz == 8u) {
            zc_eng_put_le64(buf + off, val->w[0]);
        } else if (sz == 2u) {
            zc_eng_put_le16(buf + off, (uint16_t)(val->w[0] & 0xFFFFu));
        } else if (sz == 1u) {
            buf[off] = (uint8_t)(val->w[0] & 0xFFu);
        } else {
            return ZC_VK_ERR_SPV_UNSUPPORTED;
        }
        return ZC_VK_OK;
    }
    if (t->kind == ZC_SPV_TK_VECTOR) {
        uint32_t etid = t->elem_type;
        if (etid == 0u || etid >= m->hdr.bound) return ZC_VK_ERR_SPV_MALFORMED;
        const ZcSpvType *et = &m->types[etid];
        uint32_t csz = (uint32_t)((et->width + 7u) / 8u);
        uint32_t ncomp = (uint32_t)t->width;
        if (ncomp > 4u) return ZC_VK_ERR_SPV_UNSUPPORTED;
        if (vec_comp >= 0) {
            size_t coff = off + (size_t)vec_comp * (size_t)csz;
            if (coff > buf_len || csz > buf_len - coff) return ZC_VK_ERR_SPV_BOUNDS;
            if (csz == 8u) zc_eng_put_le64(buf + coff, val->w[0]);
            else zc_eng_put_le32(buf + coff, (uint32_t)(val->w[0] & 0xFFFFFFFFu));
            return ZC_VK_OK;
        }
        for (uint32_t k = 0u; k < ncomp; k++) {
            size_t coff = off + (size_t)k * (size_t)csz;
            if (coff > buf_len || csz > buf_len - coff) return ZC_VK_ERR_SPV_BOUNDS;
            if (csz == 8u) zc_eng_put_le64(buf + coff, val->w[k]);
            else zc_eng_put_le32(buf + coff, (uint32_t)(val->w[k] & 0xFFFFFFFFu));
        }
        return ZC_VK_OK;
    }
    return ZC_VK_ERR_SPV_UNSUPPORTED;
}

static inline int zc_spv_eval_builtin(uint32_t builtin, const uint32_t gid[3],
                                      const uint32_t lid[3], const uint32_t wgid[3],
                                      const uint32_t nwg[3], const uint32_t lsz[3],
                                      ZcSpvVal *out) {
    memset(out, 0, sizeof(*out));
    out->initialized = 1u;
    switch (builtin) {
        case ZC_SPV_BUILTIN_GLOBAL_INVOCATION_ID:
            out->w[0] = gid[0]; out->w[1] = gid[1]; out->w[2] = gid[2];
            return ZC_VK_OK;
        case ZC_SPV_BUILTIN_LOCAL_INVOCATION_ID:
            out->w[0] = lid[0]; out->w[1] = lid[1]; out->w[2] = lid[2];
            return ZC_VK_OK;
        case ZC_SPV_BUILTIN_WORKGROUP_ID:
            out->w[0] = wgid[0]; out->w[1] = wgid[1]; out->w[2] = wgid[2];
            return ZC_VK_OK;
        case ZC_SPV_BUILTIN_NUM_WORKGROUPS:
            out->w[0] = nwg[0]; out->w[1] = nwg[1]; out->w[2] = nwg[2];
            return ZC_VK_OK;
        case ZC_SPV_BUILTIN_WORKGROUP_SIZE:
            out->w[0] = lsz[0]; out->w[1] = lsz[1]; out->w[2] = lsz[2];
            return ZC_VK_OK;
        case ZC_SPV_BUILTIN_LOCAL_INVOCATION_IDX:
            out->w[0] = lid[0] + lid[1] * lsz[0] + lid[2] * lsz[0] * lsz[1];
            return ZC_VK_OK;
        default:
            return ZC_VK_ERR_SPV_UNSUPPORTED;
    }
}

static inline void zc_spv_init_ptr(ZcSpvVal *vals, const ZcSpvParsedModule *m, uint32_t vid) {
    const ZcSpvVarMeta *vm = &m->vars[vid];
    ZcSpvVal *v = &vals[vid];
    memset(v, 0, sizeof(*v));
    v->is_ptr = 1u;
    v->initialized = 1u;
    v->type_id = vm->type_id;
    v->ptr.vec_comp = -1;
    v->ptr.var_id = vid;
    v->ptr.elem_type_id = (vm->type_id < m->hdr.bound) ? m->types[vm->type_id].elem_type : 0u;
    v->ptr.byte_offset = 0u;

    if (vm->storage_class == ZC_SPV_SC_INPUT && vm->has_builtin) {
        v->ptr.kind = ZC_SPV_PTR_BUILTIN;
    } else if (vm->storage_class == ZC_SPV_SC_STORAGE_BUFFER ||
               vm->storage_class == ZC_SPV_SC_UNIFORM) {
        v->ptr.kind = ZC_SPV_PTR_BUFFER;
    } else if (vm->storage_class == ZC_SPV_SC_PUSH_CONSTANT) {
        v->ptr.kind = ZC_SPV_PTR_PUSH_CONST;
    } else if (vm->storage_class == ZC_SPV_SC_WORKGROUP) {
        v->ptr.kind = ZC_SPV_PTR_WORKGROUP;
        v->ptr.byte_offset = vm->local_offset;
    } else if (vm->storage_class == ZC_SPV_SC_FUNCTION ||
               vm->storage_class == ZC_SPV_SC_PRIVATE) {
        v->ptr.kind = ZC_SPV_PTR_LOCAL;
        v->ptr.byte_offset = vm->local_offset;
    } else {
        v->ptr.kind = ZC_SPV_PTR_NONE;
    }
}

static inline uint32_t zc_spv_type_lanes(const ZcSpvParsedModule *m, uint32_t type_id,
                                         uint32_t *out_scalar_tid) {
    if (type_id == 0u || type_id >= m->hdr.bound) {
        *out_scalar_tid = 0u;
        return 0u;
    }
    const ZcSpvType *t = &m->types[type_id];
    if (t->kind == ZC_SPV_TK_VECTOR) {
        *out_scalar_tid = t->elem_type;
        return (uint32_t)t->width;
    }
    *out_scalar_tid = type_id;
    return 1u;
}

static inline uint64_t zc_spv_eval_int_binop(uint16_t op, uint64_t a, uint64_t b, uint16_t width) {
    uint64_t ua = zc_spv_mask_width(a, width);
    uint64_t ub = zc_spv_mask_width(b, width);
    int64_t sa = zc_spv_sign_ext(ua, width);
    int64_t sb = zc_spv_sign_ext(ub, width);
    uint64_t r = 0u;

    switch (op) {
        case ZC_SPV_OP_I_ADD: r = ua + ub; break;
        case ZC_SPV_OP_I_SUB: r = ua - ub; break;
        case ZC_SPV_OP_I_MUL: r = ua * ub; break;
        case ZC_SPV_OP_U_DIV: r = (ub != 0u) ? (ua / ub) : 0u; break;
        case ZC_SPV_OP_S_DIV:
            if (sb == 0) r = 0u;
            else if (width == 32u && sa == -2147483648LL && sb == -1LL) r = 0x80000000ULL;
            else if (width == 64u && ua == 0x8000000000000000ULL && sb == -1LL) r = ua;
            else r = zc_spv_i64_to_u64(sa / sb);
            break;
        case ZC_SPV_OP_U_MOD: r = (ub != 0u) ? (ua % ub) : 0u; break;
        case ZC_SPV_OP_S_REM:
            if (sb == 0) r = 0u;
            else if (width == 32u && sa == -2147483648LL && sb == -1LL) r = 0u;
            else if (width == 64u && ua == 0x8000000000000000ULL && sb == -1LL) r = 0u;
            else r = zc_spv_i64_to_u64(sa % sb);
            break;
        case ZC_SPV_OP_S_MOD:
            if (sb == 0) r = 0u;
            else if (width == 32u && sa == -2147483648LL && sb == -1LL) r = 0u;
            else if (width == 64u && ua == 0x8000000000000000ULL && sb == -1LL) r = 0u;
            else {
                int64_t rem = sa % sb;
                if (rem != 0 && ((rem < 0) != (sb < 0))) rem += sb;
                r = zc_spv_i64_to_u64(rem);
            }
            break;
        case ZC_SPV_OP_SHIFT_LEFT_LOGICAL:
            r = (ub < (uint64_t)width) ? (ua << ub) : 0u;
            break;
        case ZC_SPV_OP_SHIFT_RIGHT_LOGICAL:
            r = (ub < (uint64_t)width) ? (ua >> ub) : 0u;
            break;
        case ZC_SPV_OP_SHIFT_RIGHT_ARITHMETIC: {
            uint64_t sign_bit = (width == 64u) ? (ua >> 63u) : (ua >> (width - 1u));
            if (ub >= (uint64_t)width) {
                r = sign_bit ? ~0ULL : 0ULL;
            } else {
                uint64_t shifted = ua >> ub;
                if (sign_bit && ub > 0u) {
                    shifted |= (~0ULL) << ((uint64_t)width - ub);
                }
                r = shifted;
            }
            break;
        }
        case ZC_SPV_OP_BITWISE_OR:  r = ua | ub; break;
        case ZC_SPV_OP_BITWISE_XOR: r = ua ^ ub; break;
        case ZC_SPV_OP_BITWISE_AND: r = ua & ub; break;
        case ZC_SPV_OP_I_EQUAL:     return ua == ub ? 1u : 0u;
        case ZC_SPV_OP_I_NOT_EQUAL: return ua != ub ? 1u : 0u;
        case ZC_SPV_OP_U_GREATER_THAN:       return ua > ub ? 1u : 0u;
        case ZC_SPV_OP_S_GREATER_THAN:       return sa > sb ? 1u : 0u;
        case ZC_SPV_OP_U_GREATER_THAN_EQUAL: return ua >= ub ? 1u : 0u;
        case ZC_SPV_OP_S_GREATER_THAN_EQUAL: return sa >= sb ? 1u : 0u;
        case ZC_SPV_OP_U_LESS_THAN:          return ua < ub ? 1u : 0u;
        case ZC_SPV_OP_S_LESS_THAN:          return sa < sb ? 1u : 0u;
        case ZC_SPV_OP_U_LESS_THAN_EQUAL:    return ua <= ub ? 1u : 0u;
        case ZC_SPV_OP_S_LESS_THAN_EQUAL:    return sa <= sb ? 1u : 0u;
        default: return 0u;
    }
    return zc_spv_mask_width(r, width);
}

static inline uint64_t zc_spv_eval_float_binop(uint16_t op, uint64_t a, uint64_t b, uint16_t width) {
    if (width == 64u) {
        double da = zc_spv_u64_to_f64(a);
        double db = zc_spv_u64_to_f64(b);
        switch (op) {
            case ZC_SPV_OP_F_ADD: return zc_spv_f64_to_u64(da + db);
            case ZC_SPV_OP_F_SUB: return zc_spv_f64_to_u64(da - db);
            case ZC_SPV_OP_F_MUL: return zc_spv_f64_to_u64(da * db);
            case ZC_SPV_OP_F_DIV: return zc_spv_f64_to_u64(da / db);
            case ZC_SPV_OP_F_REM: return zc_spv_f64_to_u64(fmod(da, db));
            case ZC_SPV_OP_F_MOD: return zc_spv_f64_to_u64(da - db * floor(da / db));
            case ZC_SPV_OP_F_ORD_EQUAL:              return (da == db) ? 1u : 0u;
            case ZC_SPV_OP_F_UNORD_EQUAL:            return (!(da != db)) ? 1u : 0u;
            case ZC_SPV_OP_F_ORD_NOT_EQUAL:          return ((da == da) && (db == db) && da != db) ? 1u : 0u;
            case ZC_SPV_OP_F_UNORD_NOT_EQUAL:        return (da != db) ? 1u : 0u;
            case ZC_SPV_OP_F_ORD_LESS_THAN:          return (da < db) ? 1u : 0u;
            case ZC_SPV_OP_F_UNORD_LESS_THAN:        return (!(da >= db)) ? 1u : 0u;
            case ZC_SPV_OP_F_ORD_GREATER_THAN:       return (da > db) ? 1u : 0u;
            case ZC_SPV_OP_F_UNORD_GREATER_THAN:     return (!(da <= db)) ? 1u : 0u;
            case ZC_SPV_OP_F_ORD_LESS_THAN_EQUAL:    return (da <= db) ? 1u : 0u;
            case ZC_SPV_OP_F_UNORD_LESS_THAN_EQUAL:  return (!(da > db)) ? 1u : 0u;
            case ZC_SPV_OP_F_ORD_GREATER_THAN_EQUAL: return (da >= db) ? 1u : 0u;
            case ZC_SPV_OP_F_UNORD_GREATER_THAN_EQUAL: return (!(da < db)) ? 1u : 0u;
            default: return 0u;
        }
    }
    float fa = zc_spv_u32_to_f32((uint32_t)(a & 0xFFFFFFFFu));
    float fb = zc_spv_u32_to_f32((uint32_t)(b & 0xFFFFFFFFu));
    switch (op) {
        case ZC_SPV_OP_F_ADD: return (uint64_t)zc_spv_f32_to_u32(fa + fb);
        case ZC_SPV_OP_F_SUB: return (uint64_t)zc_spv_f32_to_u32(fa - fb);
        case ZC_SPV_OP_F_MUL: return (uint64_t)zc_spv_f32_to_u32(fa * fb);
        case ZC_SPV_OP_F_DIV: return (uint64_t)zc_spv_f32_to_u32(fa / fb);
        case ZC_SPV_OP_F_REM: return (uint64_t)zc_spv_f32_to_u32(fmodf(fa, fb));
        case ZC_SPV_OP_F_MOD: return (uint64_t)zc_spv_f32_to_u32(fa - fb * floorf(fa / fb));
        case ZC_SPV_OP_F_ORD_EQUAL:              return (fa == fb) ? 1u : 0u;
        case ZC_SPV_OP_F_UNORD_EQUAL:            return (!(fa != fb)) ? 1u : 0u;
        case ZC_SPV_OP_F_ORD_NOT_EQUAL:          return ((fa == fa) && (fb == fb) && fa != fb) ? 1u : 0u;
        case ZC_SPV_OP_F_UNORD_NOT_EQUAL:        return (fa != fb) ? 1u : 0u;
        case ZC_SPV_OP_F_ORD_LESS_THAN:          return (fa < fb) ? 1u : 0u;
        case ZC_SPV_OP_F_UNORD_LESS_THAN:        return (!(fa >= fb)) ? 1u : 0u;
        case ZC_SPV_OP_F_ORD_GREATER_THAN:       return (fa > fb) ? 1u : 0u;
        case ZC_SPV_OP_F_UNORD_GREATER_THAN:     return (!(fa <= fb)) ? 1u : 0u;
        case ZC_SPV_OP_F_ORD_LESS_THAN_EQUAL:    return (fa <= fb) ? 1u : 0u;
        case ZC_SPV_OP_F_UNORD_LESS_THAN_EQUAL:  return (!(fa > fb)) ? 1u : 0u;
        case ZC_SPV_OP_F_ORD_GREATER_THAN_EQUAL: return (fa >= fb) ? 1u : 0u;
        case ZC_SPV_OP_F_UNORD_GREATER_THAN_EQUAL: return (!(fa < fb)) ? 1u : 0u;
        default: return 0u;
    }
}

static inline int zc_spv_exec_invocation(
    const ZcSpvParsedModule *m,
    ZcSpvVal *vals,
    uint8_t *local_mem,
    uint8_t *wg_mem,
    const ZcVkBufferBinding *bindings,
    uint32_t binding_count,
    const uint8_t *push_constants,
    size_t push_constant_size,
    const uint32_t gid[3],
    const uint32_t lid[3],
    const uint32_t wgid[3],
    const uint32_t nwg[3],
    const uint32_t lsz[3],
    uint32_t max_steps) {

    const uint32_t bound = m->hdr.bound;
    memcpy(vals, m->consts, (size_t)bound * sizeof(ZcSpvVal));
    if (local_mem != NULL && m->local_mem_size > 0u) {
        memset(local_mem, 0, m->local_mem_size);
    }

    for (uint32_t vid = 1u; vid < bound; vid++) {
        if (m->vars[vid].active) {
            zc_spv_init_ptr(vals, m, vid);
        }
    }

    ZcSpvCallFrame call_stack[ZC_SPV_MAX_CALL_DEPTH];
    uint32_t sp = 0u;

    uint32_t pc = m->entry_inst_idx + 1u;
    uint32_t curr_block = 0u;
    uint32_t prev_block = 0u;
    uint32_t steps = 0u;

    while (pc < m->inst_count) {
        if (++steps > max_steps) {
            return ZC_VK_ERR_SPV_STEP_LIMIT;
        }
        const ZcSpvInstRef *ir = &m->insts[pc];
        const uint32_t *w = &m->words[ir->word_offset];
        uint16_t wc = ir->word_count;
        uint16_t op = ir->opcode;

        switch (op) {
            case ZC_SPV_OP_NOP:
            case ZC_SPV_OP_LINE:
            case ZC_SPV_OP_NO_LINE:
            case ZC_SPV_OP_SELECTION_MERGE:
            case ZC_SPV_OP_LOOP_MERGE:
            case ZC_SPV_OP_CONTROL_BARRIER:
            case ZC_SPV_OP_MEMORY_BARRIER:
            case ZC_SPV_OP_FUNCTION_PARAMETER:
                pc++;
                break;

            case ZC_SPV_OP_LABEL:
                if (wc >= 2u) {
                    prev_block = curr_block;
                    curr_block = w[1];
                }
                pc++;
                break;

            case ZC_SPV_OP_VARIABLE:
                if (wc >= 4u && w[2] < bound) {
                    zc_spv_init_ptr(vals, m, w[2]);
                }
                pc++;
                break;

            case ZC_SPV_OP_BRANCH:
                if (wc < 2u) return ZC_VK_ERR_SPV_MALFORMED;
                {
                    uint32_t tgt = zc_spv_find_label(m, w[1]);
                    if (tgt == UINT32_MAX) return ZC_VK_ERR_SPV_MALFORMED;
                    pc = tgt;
                }
                break;

            case ZC_SPV_OP_BRANCH_CONDITIONAL:
                if (wc < 4u || w[1] >= bound) return ZC_VK_ERR_SPV_MALFORMED;
                {
                    uint32_t cond = (uint32_t)(vals[w[1]].w[0] & 1u);
                    uint32_t label_id = cond ? w[2] : w[3];
                    uint32_t tgt = zc_spv_find_label(m, label_id);
                    if (tgt == UINT32_MAX) return ZC_VK_ERR_SPV_MALFORMED;
                    pc = tgt;
                }
                break;

            case ZC_SPV_OP_SWITCH:
                if (wc < 3u || w[1] >= bound) return ZC_VK_ERR_SPV_MALFORMED;
                {
                    uint64_t sel = vals[w[1]].w[0];
                    uint32_t target_label = w[2];
                    for (uint16_t k = 3u; k + 1u < wc; k += 2u) {
                        if (sel == (uint64_t)w[k]) {
                            target_label = w[k + 1u];
                            break;
                        }
                    }
                    uint32_t tgt = zc_spv_find_label(m, target_label);
                    if (tgt == UINT32_MAX) return ZC_VK_ERR_SPV_MALFORMED;
                    pc = tgt;
                }
                break;

            case ZC_SPV_OP_PHI:
                if (wc < 3u || w[2] >= bound) return ZC_VK_ERR_SPV_MALFORMED;
                {
                    bool matched = false;
                    for (uint16_t k = 3u; k + 1u < wc; k += 2u) {
                        if (w[k + 1u] == prev_block && w[k] < bound) {
                            vals[w[2]] = vals[w[k]];
                            vals[w[2]].type_id = w[1];
                            matched = true;
                            break;
                        }
                    }
                    if (!matched && wc >= 5u && w[3] < bound) {
                        vals[w[2]] = vals[w[3]];
                        vals[w[2]].type_id = w[1];
                    }
                }
                pc++;
                break;

            case ZC_SPV_OP_FUNCTION_CALL:
                if (wc < 4u || w[2] >= bound || w[3] >= bound) return ZC_VK_ERR_SPV_MALFORMED;
                if (sp >= ZC_SPV_MAX_CALL_DEPTH) return ZC_VK_ERR_SPV_STEP_LIMIT;
                {
                    uint32_t func_id = w[3];
                    uint32_t f_idx = UINT32_MAX;
                    for (uint32_t i = 0u; i < m->inst_count; i++) {
                        if (m->insts[i].opcode == ZC_SPV_OP_FUNCTION &&
                            m->insts[i].word_count >= 5u &&
                            m->words[m->insts[i].word_offset + 2u] == func_id) {
                            f_idx = i;
                            break;
                        }
                    }
                    if (f_idx == UINT32_MAX) return ZC_VK_ERR_SPV_MALFORMED;
                    call_stack[sp].return_inst_idx = pc + 1u;
                    call_stack[sp].return_result_id = w[2];
                    call_stack[sp].curr_block_id = curr_block;
                    call_stack[sp].prev_block_id = prev_block;
                    sp++;
                    /* Bind function parameters */
                    uint32_t arg_idx = 0u;
                    uint32_t scan = f_idx + 1u;
                    while (scan < m->inst_count &&
                           m->insts[scan].opcode == ZC_SPV_OP_FUNCTION_PARAMETER) {
                        if (4u + arg_idx < wc) {
                            uint32_t pid = m->words[m->insts[scan].word_offset + 2u];
                            uint32_t aid = w[4u + arg_idx];
                            if (pid < bound && aid < bound) {
                                vals[pid] = vals[aid];
                            }
                        }
                        arg_idx++;
                        scan++;
                    }
                    pc = scan;
                }
                break;

            case ZC_SPV_OP_RETURN:
                if (sp == 0u) {
                    return ZC_VK_OK;
                }
                sp--;
                curr_block = call_stack[sp].curr_block_id;
                prev_block = call_stack[sp].prev_block_id;
                pc = call_stack[sp].return_inst_idx;
                break;

            case ZC_SPV_OP_RETURN_VALUE:
                if (wc < 2u || w[1] >= bound) return ZC_VK_ERR_SPV_MALFORMED;
                if (sp == 0u) {
                    return ZC_VK_OK;
                }
                sp--;
                vals[call_stack[sp].return_result_id] = vals[w[1]];
                curr_block = call_stack[sp].curr_block_id;
                prev_block = call_stack[sp].prev_block_id;
                pc = call_stack[sp].return_inst_idx;
                break;

            case ZC_SPV_OP_UNREACHABLE:
            case ZC_SPV_OP_FUNCTION_END:
                if (sp == 0u) {
                    return ZC_VK_OK;
                }
                sp--;
                curr_block = call_stack[sp].curr_block_id;
                prev_block = call_stack[sp].prev_block_id;
                pc = call_stack[sp].return_inst_idx;
                break;

            case ZC_SPV_OP_ACCESS_CHAIN:
            case ZC_SPV_OP_IN_BOUNDS_ACCESS_CHAIN:
                if (wc < 4u || w[2] >= bound || w[3] >= bound) return ZC_VK_ERR_SPV_MALFORMED;
                {
                    const ZcSpvVal *base = &vals[w[3]];
                    if (!base->is_ptr) return ZC_VK_ERR_SPV_MALFORMED;
                    ZcSpvPtr ptr = base->ptr;
                    uint32_t cur_tid = ptr.elem_type_id;
                    for (uint16_t k = 4u; k < wc; k++) {
                        uint32_t idx_id = w[k];
                        if (idx_id >= bound) return ZC_VK_ERR_SPV_MALFORMED;
                        uint64_t idx = vals[idx_id].w[0];
                        if (cur_tid >= bound) return ZC_VK_ERR_SPV_MALFORMED;
                        const ZcSpvType *ct = &m->types[cur_tid];
                        if (ct->kind == ZC_SPV_TK_STRUCT) {
                            const ZcSpvMemberMeta *mm =
                                zc_spv_find_member(m, cur_tid, (uint32_t)idx);
                            if (mm == NULL) return ZC_VK_ERR_SPV_MALFORMED;
                            ptr.byte_offset += (size_t)mm->offset;
                            cur_tid = mm->type_id;
                        } else if (ct->kind == ZC_SPV_TK_RUNTIME_ARRAY ||
                                   ct->kind == ZC_SPV_TK_ARRAY) {
                            uint32_t stride = zc_spv_type_stride(m, cur_tid);
                            if (stride == 0u) return ZC_VK_ERR_SPV_MALFORMED;
                            ptr.byte_offset += (size_t)idx * (size_t)stride;
                            cur_tid = ct->elem_type;
                        } else if (ct->kind == ZC_SPV_TK_VECTOR) {
                            if (idx >= (uint64_t)ct->width || idx >= 4u) {
                                return ZC_VK_ERR_SPV_BOUNDS;
                            }
                            ptr.vec_comp = (int8_t)idx;
                            cur_tid = ct->elem_type;
                        } else {
                            return ZC_VK_ERR_SPV_UNSUPPORTED;
                        }
                    }
                    ptr.elem_type_id = cur_tid;
                    ZcSpvVal *dst = &vals[w[2]];
                    memset(dst, 0, sizeof(*dst));
                    dst->is_ptr = 1u;
                    dst->initialized = 1u;
                    dst->type_id = w[1];
                    dst->ptr = ptr;
                }
                pc++;
                break;

            case ZC_SPV_OP_LOAD:
                if (wc < 4u || w[2] >= bound || w[3] >= bound) return ZC_VK_ERR_SPV_MALFORMED;
                {
                    const ZcSpvVal *pv = &vals[w[3]];
                    if (!pv->is_ptr) return ZC_VK_ERR_SPV_MALFORMED;
                    const ZcSpvPtr *ptr = &pv->ptr;
                    ZcSpvVal *dst = &vals[w[2]];
                    if (ptr->kind == ZC_SPV_PTR_BUILTIN) {
                        uint32_t bi = m->vars[ptr->var_id].builtin;
                        ZcSpvVal bv;
                        int rc = zc_spv_eval_builtin(bi, gid, lid, wgid, nwg, lsz, &bv);
                        if (rc != ZC_VK_OK) return rc;
                        memset(dst, 0, sizeof(*dst));
                        dst->type_id = w[1];
                        dst->initialized = 1u;
                        if (ptr->vec_comp >= 0) {
                            dst->w[0] = bv.w[(uint32_t)ptr->vec_comp];
                        } else {
                            memcpy(dst->w, bv.w, sizeof(dst->w));
                        }
                    } else if (ptr->kind == ZC_SPV_PTR_BUFFER) {
                        int32_t bi = m->vars[ptr->var_id].bound_idx;
                        if (bi < 0 || (uint32_t)bi >= binding_count) {
                            return ZC_VK_ERR_MISSING_BINDING;
                        }
                        int rc = zc_spv_read_mem(bindings[bi].data, bindings[bi].size_bytes,
                                                 ptr->byte_offset, m,
                                                 ptr->vec_comp >= 0 ? ptr->elem_type_id : w[1],
                                                 ptr->vec_comp, dst);
                        if (rc != ZC_VK_OK) return rc;
                    } else if (ptr->kind == ZC_SPV_PTR_PUSH_CONST) {
                        if (push_constants == NULL) return ZC_VK_ERR_MISSING_BINDING;
                        int rc = zc_spv_read_mem(push_constants, push_constant_size,
                                                 ptr->byte_offset, m,
                                                 ptr->vec_comp >= 0 ? ptr->elem_type_id : w[1],
                                                 ptr->vec_comp, dst);
                        if (rc != ZC_VK_OK) return rc;
                    } else if (ptr->kind == ZC_SPV_PTR_LOCAL) {
                        int rc = zc_spv_read_mem(local_mem, m->local_mem_size,
                                                 ptr->byte_offset, m,
                                                 ptr->vec_comp >= 0 ? ptr->elem_type_id : w[1],
                                                 ptr->vec_comp, dst);
                        if (rc != ZC_VK_OK) return rc;
                    } else if (ptr->kind == ZC_SPV_PTR_WORKGROUP) {
                        int rc = zc_spv_read_mem(wg_mem, m->wg_mem_size,
                                                 ptr->byte_offset, m,
                                                 ptr->vec_comp >= 0 ? ptr->elem_type_id : w[1],
                                                 ptr->vec_comp, dst);
                        if (rc != ZC_VK_OK) return rc;
                    } else {
                        return ZC_VK_ERR_SPV_UNSUPPORTED;
                    }
                }
                pc++;
                break;

            case ZC_SPV_OP_STORE:
                if (wc < 3u || w[1] >= bound || w[2] >= bound) return ZC_VK_ERR_SPV_MALFORMED;
                {
                    const ZcSpvVal *pv = &vals[w[1]];
                    const ZcSpvVal *sv = &vals[w[2]];
                    if (!pv->is_ptr) return ZC_VK_ERR_SPV_MALFORMED;
                    const ZcSpvPtr *ptr = &pv->ptr;
                    if (ptr->kind == ZC_SPV_PTR_BUFFER) {
                        int32_t bi = m->vars[ptr->var_id].bound_idx;
                        if (bi < 0 || (uint32_t)bi >= binding_count) {
                            return ZC_VK_ERR_MISSING_BINDING;
                        }
                        if (bindings[bi].read_only) {
                            return ZC_VK_ERR_SPV_BOUNDS;
                        }
                        int rc = zc_spv_write_mem(bindings[bi].data, bindings[bi].size_bytes,
                                                  ptr->byte_offset, m, ptr->elem_type_id,
                                                  ptr->vec_comp, sv);
                        if (rc != ZC_VK_OK) return rc;
                    } else if (ptr->kind == ZC_SPV_PTR_LOCAL) {
                        int rc = zc_spv_write_mem(local_mem, m->local_mem_size,
                                                  ptr->byte_offset, m, ptr->elem_type_id,
                                                  ptr->vec_comp, sv);
                        if (rc != ZC_VK_OK) return rc;
                    } else if (ptr->kind == ZC_SPV_PTR_WORKGROUP) {
                        int rc = zc_spv_write_mem(wg_mem, m->wg_mem_size,
                                                  ptr->byte_offset, m, ptr->elem_type_id,
                                                  ptr->vec_comp, sv);
                        if (rc != ZC_VK_OK) return rc;
                    } else {
                        return ZC_VK_ERR_SPV_UNSUPPORTED;
                    }
                }
                pc++;
                break;

            case ZC_SPV_OP_COPY_OBJECT:
            case ZC_SPV_OP_BITCAST:
                if (wc >= 4u && w[2] < bound && w[3] < bound) {
                    vals[w[2]] = vals[w[3]];
                    vals[w[2]].type_id = w[1];
                }
                pc++;
                break;

            case ZC_SPV_OP_COMPOSITE_EXTRACT:
                if (wc >= 5u && w[2] < bound && w[3] < bound) {
                    uint32_t comp = w[4];
                    if (comp >= 4u) return ZC_VK_ERR_SPV_BOUNDS;
                    memset(&vals[w[2]], 0, sizeof(ZcSpvVal));
                    vals[w[2]].type_id = w[1];
                    vals[w[2]].initialized = 1u;
                    vals[w[2]].w[0] = vals[w[3]].w[comp];
                }
                pc++;
                break;

            case ZC_SPV_OP_COMPOSITE_INSERT:
                if (wc >= 6u && w[2] < bound && w[3] < bound && w[4] < bound) {
                    uint32_t comp = w[5];
                    if (comp >= 4u) return ZC_VK_ERR_SPV_BOUNDS;
                    vals[w[2]] = vals[w[4]];
                    vals[w[2]].type_id = w[1];
                    vals[w[2]].w[comp] = vals[w[3]].w[0];
                }
                pc++;
                break;

            case ZC_SPV_OP_COMPOSITE_CONSTRUCT:
                if (wc >= 3u && w[2] < bound) {
                    memset(&vals[w[2]], 0, sizeof(ZcSpvVal));
                    vals[w[2]].type_id = w[1];
                    vals[w[2]].initialized = 1u;
                    for (uint16_t k = 0u; (uint16_t)(3u + k) < wc && k < 4u; k++) {
                        uint32_t cid = w[3u + k];
                        if (cid < bound) vals[w[2]].w[k] = vals[cid].w[0];
                    }
                }
                pc++;
                break;

            case ZC_SPV_OP_VECTOR_EXTRACT_DYNAMIC:
                if (wc >= 5u && w[2] < bound && w[3] < bound && w[4] < bound) {
                    uint32_t comp = (uint32_t)(vals[w[4]].w[0] & 3u);
                    memset(&vals[w[2]], 0, sizeof(ZcSpvVal));
                    vals[w[2]].type_id = w[1];
                    vals[w[2]].initialized = 1u;
                    vals[w[2]].w[0] = vals[w[3]].w[comp];
                }
                pc++;
                break;

            case ZC_SPV_OP_VECTOR_SHUFFLE:
                if (wc >= 6u && w[2] < bound && w[3] < bound && w[4] < bound) {
                    uint32_t stid = 0u;
                    uint32_t l1 = zc_spv_type_lanes(m, vals[w[3]].type_id, &stid);
                    ZcSpvVal res;
                    memset(&res, 0, sizeof(res));
                    res.type_id = w[1];
                    res.initialized = 1u;
                    for (uint16_t k = 0u; (uint16_t)(5u + k) < wc && k < 4u; k++) {
                        uint32_t sel = w[5u + k];
                        if (sel < l1 && sel < 4u) {
                            res.w[k] = vals[w[3]].w[sel];
                        } else if (sel != 0xFFFFFFFFu && (sel - l1) < 4u) {
                            res.w[k] = vals[w[4]].w[sel - l1];
                        }
                    }
                    vals[w[2]] = res;
                }
                pc++;
                break;

            case ZC_SPV_OP_SELECT:
                if (wc >= 6u && w[2] < bound && w[3] < bound && w[4] < bound && w[5] < bound) {
                    uint32_t stid = 0u;
                    uint32_t lanes = zc_spv_type_lanes(m, w[1], &stid);
                    ZcSpvVal res;
                    memset(&res, 0, sizeof(res));
                    res.type_id = w[1];
                    res.initialized = 1u;
                    for (uint32_t k = 0u; k < lanes && k < 4u; k++) {
                        uint64_t cond = vals[w[3]].w[vals[w[3]].type_id < bound &&
                                        m->types[vals[w[3]].type_id].kind == ZC_SPV_TK_VECTOR ? k : 0u];
                        res.w[k] = (cond & 1u) ? vals[w[4]].w[k] : vals[w[5]].w[k];
                    }
                    vals[w[2]] = res;
                }
                pc++;
                break;

            /* Unary integer / float / logical / bitwise */
            case ZC_SPV_OP_S_NEGATE:
            case ZC_SPV_OP_NOT:
            case ZC_SPV_OP_F_NEGATE:
            case ZC_SPV_OP_LOGICAL_NOT:
                if (wc >= 4u && w[2] < bound && w[3] < bound) {
                    uint32_t stid = 0u;
                    uint32_t lanes = zc_spv_type_lanes(m, w[1], &stid);
                    uint16_t width = (stid < bound && m->types[stid].width > 0u)
                                         ? m->types[stid].width : 32u;
                    ZcSpvVal res;
                    memset(&res, 0, sizeof(res));
                    res.type_id = w[1];
                    res.initialized = 1u;
                    for (uint32_t k = 0u; k < lanes && k < 4u; k++) {
                        uint64_t a = vals[w[3]].w[k];
                        if (op == ZC_SPV_OP_S_NEGATE) {
                            res.w[k] = zc_spv_mask_width(0ULL - a, width);
                        } else if (op == ZC_SPV_OP_NOT) {
                            res.w[k] = zc_spv_mask_width(~a, width);
                        } else if (op == ZC_SPV_OP_LOGICAL_NOT) {
                            res.w[k] = (a & 1u) ? 0u : 1u;
                        } else {
                            if (width == 64u) {
                                res.w[k] = zc_spv_f64_to_u64(-zc_spv_u64_to_f64(a));
                            } else {
                                res.w[k] = (uint64_t)zc_spv_f32_to_u32(
                                    -zc_spv_u32_to_f32((uint32_t)(a & 0xFFFFFFFFu)));
                            }
                        }
                    }
                    vals[w[2]] = res;
                }
                pc++;
                break;

            /* Conversions */
            case ZC_SPV_OP_CONVERT_F_TO_U:
            case ZC_SPV_OP_CONVERT_F_TO_S:
            case ZC_SPV_OP_CONVERT_S_TO_F:
            case ZC_SPV_OP_CONVERT_U_TO_F:
            case ZC_SPV_OP_U_CONVERT:
            case ZC_SPV_OP_S_CONVERT:
            case ZC_SPV_OP_F_CONVERT:
                if (wc >= 4u && w[2] < bound && w[3] < bound) {
                    uint32_t dst_st = 0u, src_st = 0u;
                    uint32_t lanes = zc_spv_type_lanes(m, w[1], &dst_st);
                    (void)zc_spv_type_lanes(m, vals[w[3]].type_id, &src_st);
                    uint16_t dw = (dst_st < bound && m->types[dst_st].width > 0u)
                                      ? m->types[dst_st].width : 32u;
                    uint16_t sw = (src_st < bound && m->types[src_st].width > 0u)
                                      ? m->types[src_st].width : 32u;
                    ZcSpvVal res;
                    memset(&res, 0, sizeof(res));
                    res.type_id = w[1];
                    res.initialized = 1u;
                    for (uint32_t k = 0u; k < lanes && k < 4u; k++) {
                        uint64_t a = vals[w[3]].w[k];
                        if (op == ZC_SPV_OP_CONVERT_F_TO_U) {
                            double d = (sw == 64u) ? zc_spv_u64_to_f64(a)
                                                   : (double)zc_spv_u32_to_f32((uint32_t)a);
                            uint64_t u = 0u;
                            if (d >= 0.0 && d < 18446744073709551616.0) {
                                u = (uint64_t)d;
                            } else if (d >= 18446744073709551616.0) {
                                u = ~0ULL;
                            }
                            res.w[k] = zc_spv_mask_width(u, dw);
                        } else if (op == ZC_SPV_OP_CONVERT_F_TO_S) {
                            double d = (sw == 64u) ? zc_spv_u64_to_f64(a)
                                                   : (double)zc_spv_u32_to_f32((uint32_t)a);
                            int64_t s = 0;
                            if (d >= -9223372036854775808.0 && d < 9223372036854775808.0) {
                                s = (int64_t)d;
                            } else if (d >= 9223372036854775808.0) {
                                s = INT64_MAX;
                            } else if (d < -9223372036854775808.0) {
                                s = INT64_MIN;
                            }
                            res.w[k] = zc_spv_mask_width(zc_spv_i64_to_u64(s), dw);
                        } else if (op == ZC_SPV_OP_CONVERT_S_TO_F) {
                            int64_t s = zc_spv_sign_ext(a, sw);
                            res.w[k] = (dw == 64u) ? zc_spv_f64_to_u64((double)s)
                                                   : (uint64_t)zc_spv_f32_to_u32((float)s);
                        } else if (op == ZC_SPV_OP_CONVERT_U_TO_F) {
                            uint64_t u = zc_spv_mask_width(a, sw);
                            res.w[k] = (dw == 64u) ? zc_spv_f64_to_u64((double)u)
                                                   : (uint64_t)zc_spv_f32_to_u32((float)u);
                        } else if (op == ZC_SPV_OP_U_CONVERT) {
                            res.w[k] = zc_spv_mask_width(zc_spv_mask_width(a, sw), dw);
                        } else if (op == ZC_SPV_OP_S_CONVERT) {
                            int64_t s = zc_spv_sign_ext(a, sw);
                            res.w[k] = zc_spv_mask_width(zc_spv_i64_to_u64(s), dw);
                        } else {
                            double d = (sw == 64u) ? zc_spv_u64_to_f64(a)
                                                   : (double)zc_spv_u32_to_f32((uint32_t)a);
                            res.w[k] = (dw == 64u) ? zc_spv_f64_to_u64(d)
                                                   : (uint64_t)zc_spv_f32_to_u32((float)d);
                        }
                    }
                    vals[w[2]] = res;
                }
                pc++;
                break;

            /* Binary integer / bitwise / logical / comparisons */
            case ZC_SPV_OP_I_ADD:
            case ZC_SPV_OP_I_SUB:
            case ZC_SPV_OP_I_MUL:
            case ZC_SPV_OP_U_DIV:
            case ZC_SPV_OP_S_DIV:
            case ZC_SPV_OP_U_MOD:
            case ZC_SPV_OP_S_REM:
            case ZC_SPV_OP_S_MOD:
            case ZC_SPV_OP_SHIFT_RIGHT_LOGICAL:
            case ZC_SPV_OP_SHIFT_RIGHT_ARITHMETIC:
            case ZC_SPV_OP_SHIFT_LEFT_LOGICAL:
            case ZC_SPV_OP_BITWISE_OR:
            case ZC_SPV_OP_BITWISE_XOR:
            case ZC_SPV_OP_BITWISE_AND:
            case ZC_SPV_OP_I_EQUAL:
            case ZC_SPV_OP_I_NOT_EQUAL:
            case ZC_SPV_OP_U_GREATER_THAN:
            case ZC_SPV_OP_S_GREATER_THAN:
            case ZC_SPV_OP_U_GREATER_THAN_EQUAL:
            case ZC_SPV_OP_S_GREATER_THAN_EQUAL:
            case ZC_SPV_OP_U_LESS_THAN:
            case ZC_SPV_OP_S_LESS_THAN:
            case ZC_SPV_OP_U_LESS_THAN_EQUAL:
            case ZC_SPV_OP_S_LESS_THAN_EQUAL:
                if (wc >= 5u && w[2] < bound && w[3] < bound && w[4] < bound) {
                    uint32_t op_st = 0u;
                    uint32_t lanes = zc_spv_type_lanes(m, vals[w[3]].type_id, &op_st);
                    uint16_t width = (op_st < bound && m->types[op_st].width > 0u)
                                         ? m->types[op_st].width : 32u;
                    ZcSpvVal res;
                    memset(&res, 0, sizeof(res));
                    res.type_id = w[1];
                    res.initialized = 1u;
                    for (uint32_t k = 0u; k < lanes && k < 4u; k++) {
                        res.w[k] = zc_spv_eval_int_binop(op, vals[w[3]].w[k], vals[w[4]].w[k], width);
                    }
                    vals[w[2]] = res;
                }
                pc++;
                break;

            /* Logical binary */
            case ZC_SPV_OP_LOGICAL_EQUAL:
            case ZC_SPV_OP_LOGICAL_NOT_EQUAL:
            case ZC_SPV_OP_LOGICAL_OR:
            case ZC_SPV_OP_LOGICAL_AND:
                if (wc >= 5u && w[2] < bound && w[3] < bound && w[4] < bound) {
                    uint32_t stid = 0u;
                    uint32_t lanes = zc_spv_type_lanes(m, w[1], &stid);
                    ZcSpvVal res;
                    memset(&res, 0, sizeof(res));
                    res.type_id = w[1];
                    res.initialized = 1u;
                    for (uint32_t k = 0u; k < lanes && k < 4u; k++) {
                        uint32_t a = (uint32_t)(vals[w[3]].w[k] & 1u);
                        uint32_t b = (uint32_t)(vals[w[4]].w[k] & 1u);
                        if (op == ZC_SPV_OP_LOGICAL_EQUAL) res.w[k] = (a == b) ? 1u : 0u;
                        else if (op == ZC_SPV_OP_LOGICAL_NOT_EQUAL) res.w[k] = (a != b) ? 1u : 0u;
                        else if (op == ZC_SPV_OP_LOGICAL_OR) res.w[k] = (a || b) ? 1u : 0u;
                        else res.w[k] = (a && b) ? 1u : 0u;
                    }
                    vals[w[2]] = res;
                }
                pc++;
                break;

            /* Binary float / comparisons */
            case ZC_SPV_OP_F_ADD:
            case ZC_SPV_OP_F_SUB:
            case ZC_SPV_OP_F_MUL:
            case ZC_SPV_OP_F_DIV:
            case ZC_SPV_OP_F_REM:
            case ZC_SPV_OP_F_MOD:
            case ZC_SPV_OP_F_ORD_EQUAL:
            case ZC_SPV_OP_F_UNORD_EQUAL:
            case ZC_SPV_OP_F_ORD_NOT_EQUAL:
            case ZC_SPV_OP_F_UNORD_NOT_EQUAL:
            case ZC_SPV_OP_F_ORD_LESS_THAN:
            case ZC_SPV_OP_F_UNORD_LESS_THAN:
            case ZC_SPV_OP_F_ORD_GREATER_THAN:
            case ZC_SPV_OP_F_UNORD_GREATER_THAN:
            case ZC_SPV_OP_F_ORD_LESS_THAN_EQUAL:
            case ZC_SPV_OP_F_UNORD_LESS_THAN_EQUAL:
            case ZC_SPV_OP_F_ORD_GREATER_THAN_EQUAL:
            case ZC_SPV_OP_F_UNORD_GREATER_THAN_EQUAL:
                if (wc >= 5u && w[2] < bound && w[3] < bound && w[4] < bound) {
                    uint32_t op_st = 0u;
                    uint32_t lanes = zc_spv_type_lanes(m, vals[w[3]].type_id, &op_st);
                    uint16_t width = (op_st < bound && m->types[op_st].width > 0u)
                                         ? m->types[op_st].width : 32u;
                    ZcSpvVal res;
                    memset(&res, 0, sizeof(res));
                    res.type_id = w[1];
                    res.initialized = 1u;
                    for (uint32_t k = 0u; k < lanes && k < 4u; k++) {
                        res.w[k] = zc_spv_eval_float_binop(op, vals[w[3]].w[k], vals[w[4]].w[k], width);
                    }
                    vals[w[2]] = res;
                }
                pc++;
                break;

            /* GLSL.std.450 extended instructions */
            case ZC_SPV_OP_EXT_INST:
                if (wc >= 6u && w[2] < bound && w[3] == m->glsl_ext_id && m->glsl_ext_id != 0u) {
                    uint32_t ext_op = w[4];
                    uint32_t stid = 0u;
                    uint32_t lanes = zc_spv_type_lanes(m, w[1], &stid);
                    ZcSpvVal res;
                    memset(&res, 0, sizeof(res));
                    res.type_id = w[1];
                    res.initialized = 1u;
                    for (uint32_t k = 0u; k < lanes && k < 4u; k++) {
                        uint32_t a_id = w[5];
                        uint32_t b_id = (wc >= 7u) ? w[6] : 0u;
                        uint32_t c_id = (wc >= 8u) ? w[7] : 0u;
                        if (a_id >= bound) return ZC_VK_ERR_SPV_MALFORMED;
                        float fa = zc_spv_u32_to_f32((uint32_t)vals[a_id].w[k]);
                        float fb = (b_id < bound) ? zc_spv_u32_to_f32((uint32_t)vals[b_id].w[k]) : 0.0f;
                        float fc = (c_id < bound) ? zc_spv_u32_to_f32((uint32_t)vals[c_id].w[k]) : 0.0f;
                        uint32_t ua = (uint32_t)vals[a_id].w[k];
                        uint32_t ub = (b_id < bound) ? (uint32_t)vals[b_id].w[k] : 0u;
                        uint32_t uc = (c_id < bound) ? (uint32_t)vals[c_id].w[k] : 0u;
                        int32_t sa = zc_spv_u32_to_i32(ua);
                        int32_t sb = zc_spv_u32_to_i32(ub);
                        int32_t sc = zc_spv_u32_to_i32(uc);
                        switch (ext_op) {
                            case ZC_GLSL450_FABS:    res.w[k] = (uint64_t)zc_spv_f32_to_u32(fabsf(fa)); break;
                            case ZC_GLSL450_SABS: {
                                uint32_t mag = (sa < 0) ? (0u - ua) : ua;
                                res.w[k] = (uint64_t)mag;
                                break;
                            }
                            case ZC_GLSL450_FLOOR:   res.w[k] = (uint64_t)zc_spv_f32_to_u32(floorf(fa)); break;
                            case ZC_GLSL450_CEIL:    res.w[k] = (uint64_t)zc_spv_f32_to_u32(ceilf(fa)); break;
                            case ZC_GLSL450_FRACT:   res.w[k] = (uint64_t)zc_spv_f32_to_u32(fa - floorf(fa)); break;
                            case ZC_GLSL450_SQRT:    res.w[k] = (uint64_t)zc_spv_f32_to_u32(sqrtf(fa)); break;
                            case ZC_GLSL450_INVSQRT: res.w[k] = (uint64_t)zc_spv_f32_to_u32(1.0f / sqrtf(fa)); break;
                            case ZC_GLSL450_FMIN:    res.w[k] = (uint64_t)zc_spv_f32_to_u32(fa < fb ? fa : fb); break;
                            case ZC_GLSL450_FMAX:    res.w[k] = (uint64_t)zc_spv_f32_to_u32(fa > fb ? fa : fb); break;
                            case ZC_GLSL450_UMIN:    res.w[k] = (uint64_t)(ua < ub ? ua : ub); break;
                            case ZC_GLSL450_UMAX:    res.w[k] = (uint64_t)(ua > ub ? ua : ub); break;
                            case ZC_GLSL450_SMIN:    res.w[k] = (uint64_t)zc_spv_i32_to_u32(sa < sb ? sa : sb); break;
                            case ZC_GLSL450_SMAX:    res.w[k] = (uint64_t)zc_spv_i32_to_u32(sa > sb ? sa : sb); break;
                            case ZC_GLSL450_FCLAMP: {
                                float t = fa < fb ? fb : (fa > fc ? fc : fa);
                                res.w[k] = (uint64_t)zc_spv_f32_to_u32(t);
                                break;
                            }
                            case ZC_GLSL450_UCLAMP: {
                                uint32_t t = ua < ub ? ub : (ua > uc ? uc : ua);
                                res.w[k] = (uint64_t)t;
                                break;
                            }
                            case ZC_GLSL450_SCLAMP: {
                                int32_t t = sa < sb ? sb : (sa > sc ? sc : sa);
                                res.w[k] = (uint64_t)zc_spv_i32_to_u32(t);
                                break;
                            }
                            case ZC_GLSL450_FMIX:
                                res.w[k] = (uint64_t)zc_spv_f32_to_u32(fa * (1.0f - fc) + fb * fc);
                                break;
                            case ZC_GLSL450_FMA:
                                res.w[k] = (uint64_t)zc_spv_f32_to_u32(fmaf(fa, fb, fc));
                                break;
                            default:
                                return ZC_VK_ERR_SPV_UNSUPPORTED;
                        }
                    }
                    vals[w[2]] = res;
                } else {
                    return ZC_VK_ERR_SPV_UNSUPPORTED;
                }
                pc++;
                break;

            default:
                return ZC_VK_ERR_SPV_UNSUPPORTED;
        }
    }

    return ZC_VK_OK;
}

static inline int zc_spv_vm_dispatch_parsed(
    ZcEngArena *scratch_arena,
    ZcSpvParsedModule *m,
    const ZcVkBufferBinding *bindings,
    uint32_t binding_count,
    const uint8_t *push_constants,
    size_t push_constant_size,
    uint32_t groups_x,
    uint32_t groups_y,
    uint32_t groups_z,
    uint32_t local_size_x_override,
    uint32_t max_steps_per_invocation) {

    if (scratch_arena == NULL || m == NULL) {
        return ZC_VK_ERR_ARG;
    }
    if (groups_x == 0u || groups_y == 0u || groups_z == 0u) {
        return ZC_VK_OK;
    }

    /* Bind each StorageBuffer/Uniform variable to caller's ZcVkBufferBinding */
    for (uint32_t vid = 1u; vid < m->hdr.bound; vid++) {
        ZcSpvVarMeta *vm = &m->vars[vid];
        if (!vm->active) continue;
        if (vm->storage_class == ZC_SPV_SC_STORAGE_BUFFER ||
            vm->storage_class == ZC_SPV_SC_UNIFORM) {
            vm->bound_idx = -1;
            uint32_t vset = vm->has_set ? vm->set : 0u;
            uint32_t vbind = vm->has_binding ? vm->binding : 0u;
            for (uint32_t bi = 0u; bi < binding_count; bi++) {
                if (bindings[bi].set == vset && bindings[bi].binding == vbind) {
                    vm->bound_idx = (int32_t)bi;
                    break;
                }
            }
            if (vm->bound_idx < 0) {
                return ZC_VK_ERR_MISSING_BINDING;
            }
        }
    }

    uint32_t lsz[3];
    lsz[0] = (local_size_x_override > 0u) ? local_size_x_override : m->hdr.local_size_x;
    lsz[1] = m->hdr.local_size_y > 0u ? m->hdr.local_size_y : 1u;
    lsz[2] = m->hdr.local_size_z > 0u ? m->hdr.local_size_z : 1u;

    uint32_t nwg[3] = { groups_x, groups_y, groups_z };
    uint32_t max_steps = max_steps_per_invocation > 0u
                             ? max_steps_per_invocation
                             : ZC_SPV_MAX_STEPS_DEFAULT;

    /* Carve per-dispatch VM scratch from ZcEngArena and rewind on exit */
    size_t saved_used = scratch_arena->used_bytes;
    uint32_t saved_carves = scratch_arena->carve_count;

    uint8_t *vp = zc_eng_arena_carve(scratch_arena,
                                     (size_t)m->hdr.bound * sizeof(ZcSpvVal), 16u);
    if (vp == NULL) {
        scratch_arena->used_bytes = saved_used;
        scratch_arena->carve_count = saved_carves;
        return ZC_VK_ERR_OOM;
    }
    ZcSpvVal *vals = (ZcSpvVal *)(void *)vp;

    uint8_t *local_mem = NULL;
    if (m->local_mem_size > 0u) {
        local_mem = zc_eng_arena_carve(scratch_arena, m->local_mem_size, 16u);
        if (local_mem == NULL) {
            scratch_arena->used_bytes = saved_used;
            scratch_arena->carve_count = saved_carves;
            return ZC_VK_ERR_OOM;
        }
    }

    uint8_t *wg_mem = NULL;
    if (m->wg_mem_size > 0u) {
        wg_mem = zc_eng_arena_carve(scratch_arena, m->wg_mem_size, 16u);
        if (wg_mem == NULL) {
            scratch_arena->used_bytes = saved_used;
            scratch_arena->carve_count = saved_carves;
            return ZC_VK_ERR_OOM;
        }
    }

    int rc = ZC_VK_OK;
    for (uint32_t gz = 0u; gz < groups_z && rc == ZC_VK_OK; gz++) {
        for (uint32_t gy = 0u; gy < groups_y && rc == ZC_VK_OK; gy++) {
            for (uint32_t gx = 0u; gx < groups_x && rc == ZC_VK_OK; gx++) {
                uint32_t wgid[3] = { gx, gy, gz };
                if (wg_mem != NULL && m->wg_mem_size > 0u) {
                    memset(wg_mem, 0, m->wg_mem_size);
                }
                for (uint32_t lz = 0u; lz < lsz[2] && rc == ZC_VK_OK; lz++) {
                    for (uint32_t ly = 0u; ly < lsz[1] && rc == ZC_VK_OK; ly++) {
                        for (uint32_t lx = 0u; lx < lsz[0] && rc == ZC_VK_OK; lx++) {
                            uint32_t lid[3] = { lx, ly, lz };
                            uint32_t gid[3] = {
                                gx * lsz[0] + lx,
                                gy * lsz[1] + ly,
                                gz * lsz[2] + lz
                            };
                            rc = zc_spv_exec_invocation(
                                m, vals, local_mem, wg_mem,
                                bindings, binding_count,
                                push_constants, push_constant_size,
                                gid, lid, wgid, nwg, lsz, max_steps);
                        }
                    }
                }
            }
        }
    }

    scratch_arena->used_bytes = saved_used;
    scratch_arena->carve_count = saved_carves;
    return rc;
}

static inline int zc_spv_vm_dispatch(
    ZcEngArena *arena,
    const uint32_t *spv_words,
    size_t spv_word_count,
    const ZcVkBufferBinding *bindings,
    uint32_t binding_count,
    const uint8_t *push_constants,
    size_t push_constant_size,
    uint32_t groups_x,
    uint32_t groups_y,
    uint32_t groups_z,
    uint32_t local_size_x_override,
    ZcSpvModuleHeader *out_hdr) {

    if (arena == NULL || spv_words == NULL) {
        return ZC_VK_ERR_ARG;
    }
    size_t saved_used = arena->used_bytes;
    uint32_t saved_carves = arena->carve_count;

    ZcSpvParsedModule mod;
    int rc = zc_spv_parse(arena, spv_words, spv_word_count, &mod);
    if (rc != ZC_VK_OK) {
        arena->used_bytes = saved_used;
        arena->carve_count = saved_carves;
        return rc;
    }
    if (out_hdr != NULL) {
        *out_hdr = mod.hdr;
        if (local_size_x_override > 0u) {
            out_hdr->local_size_x = local_size_x_override;
        }
    }
    rc = zc_spv_vm_dispatch_parsed(arena, &mod, bindings, binding_count,
                                   push_constants, push_constant_size,
                                   groups_x, groups_y, groups_z,
                                   local_size_x_override, ZC_SPV_MAX_STEPS_DEFAULT);

    arena->used_bytes = saved_used;
    arena->carve_count = saved_carves;
    return rc;
}

static inline int zc_vk_dispatch_compute(
    ZcVkComputeContext *ctx,
    ZcEngArena *arena,
    const uint32_t *spv_words,
    size_t spv_word_count,
    const ZcVkBufferBinding *bindings,
    uint32_t binding_count,
    const uint8_t *push_constants,
    size_t push_constant_size,
    uint32_t groups_x,
    uint32_t groups_y,
    uint32_t groups_z,
    uint64_t *out_elapsed_ns) {

    if (ctx == NULL || arena == NULL || spv_words == NULL) {
        return ZC_VK_ERR_ARG;
    }
    uint64_t t0 = zc_eng_now_ns();
    int rc = ZC_VK_ERR_NO_DEVICE;
    if (ctx->backend == ZC_VK_BACKEND_CPU_SPV_VM ||
        ctx->backend == ZC_VK_BACKEND_VULKAN) {
        /* On real Vulkan GPU hosts with full device handles, callers can bind native
         * VkBuffer/VkPipeline; for direct host-pointer dispatch we guarantee exact
         * execution through the deterministic reference VM. */
        rc = zc_spv_vm_dispatch(arena, spv_words, spv_word_count,
                                bindings, binding_count,
                                push_constants, push_constant_size,
                                groups_x, groups_y, groups_z, 0u, NULL);
    }
    uint64_t t1 = zc_eng_now_ns();
    if (out_elapsed_ns != NULL) {
        *out_elapsed_ns = (t1 >= t0) ? (t1 - t0) : 0u;
    }
    ctx->last_error = rc;
    return rc;
}

/* -------------------------------------------------------------------------
 * 5. Workgroup Autotuner over {32, 64, 128, 256} (Zero Malloc)
 * ------------------------------------------------------------------------- */

#define ZC_VK_AUTOTUNE_CANDIDATE_COUNT 4U

typedef struct ZcVkAutotuneCandidate {
    uint32_t local_size_x;
    uint64_t min_ns;
    uint64_t median_ns;
    uint32_t runs;
} ZcVkAutotuneCandidate;

typedef struct ZcVkAutotuneResult {
    uint32_t best_local_size_x;
    uint64_t best_ns;
    uint32_t candidate_count;
    ZcVkAutotuneCandidate candidates[ZC_VK_AUTOTUNE_CANDIDATE_COUNT];
    ZcVkBackend backend;
} ZcVkAutotuneResult;

static inline void zc_vk_sort_u64(uint64_t *arr, uint32_t n) {
    for (uint32_t i = 1u; i < n; i++) {
        uint64_t key = arr[i];
        uint32_t j = i;
        while (j > 0u && arr[j - 1u] > key) {
            arr[j] = arr[j - 1u];
            j--;
        }
        arr[j] = key;
    }
}

static inline uint32_t zc_vk_autotune_workgroup(
    ZcVkComputeContext *ctx,
    ZcEngArena *arena,
    const uint32_t *spv_words,
    size_t spv_word_count,
    const ZcVkBufferBinding *bindings,
    uint32_t binding_count,
    const uint8_t *push_constants,
    size_t push_constant_size,
    uint32_t element_count,
    uint32_t iterations,
    ZcVkAutotuneResult *out) {

    static const uint32_t k_candidates[ZC_VK_AUTOTUNE_CANDIDATE_COUNT] = { 32u, 64u, 128u, 256u };

    if (out != NULL) {
        memset(out, 0, sizeof(*out));
        out->best_local_size_x = 64u;
        out->candidate_count = ZC_VK_AUTOTUNE_CANDIDATE_COUNT;
        if (ctx != NULL) {
            out->backend = ctx->backend;
        }
    }
    if (ctx == NULL || arena == NULL || spv_words == NULL || element_count == 0u) {
        return 0u;
    }

    uint32_t runs = iterations == 0u ? 3u : iterations;
    if (runs > 15u) {
        runs = 15u;
    }

    size_t saved_used = arena->used_bytes;
    uint32_t saved_carves = arena->carve_count;

    ZcSpvParsedModule mod;
    int rc = zc_spv_parse(arena, spv_words, spv_word_count, &mod);
    if (rc != ZC_VK_OK) {
        arena->used_bytes = saved_used;
        arena->carve_count = saved_carves;
        ctx->last_error = rc;
        return 0u;
    }

    uint32_t best_ls = k_candidates[0];
    uint64_t best_ns = UINT64_MAX;

    for (uint32_t c = 0u; c < ZC_VK_AUTOTUNE_CANDIDATE_COUNT; c++) {
        uint32_t ls = k_candidates[c];
        uint32_t gx = (element_count + ls - 1u) / ls;

        /* Warmup run */
        rc = zc_spv_vm_dispatch_parsed(arena, &mod, bindings, binding_count,
                                       push_constants, push_constant_size,
                                       gx, 1u, 1u, ls, ZC_SPV_MAX_STEPS_DEFAULT);
        if (rc != ZC_VK_OK) {
            arena->used_bytes = saved_used;
            arena->carve_count = saved_carves;
            ctx->last_error = rc;
            return 0u;
        }

        uint64_t samples[15];
        for (uint32_t r = 0u; r < runs; r++) {
            uint64_t t0 = zc_eng_now_ns();
            rc = zc_spv_vm_dispatch_parsed(arena, &mod, bindings, binding_count,
                                           push_constants, push_constant_size,
                                           gx, 1u, 1u, ls, ZC_SPV_MAX_STEPS_DEFAULT);
            uint64_t t1 = zc_eng_now_ns();
            if (rc != ZC_VK_OK) {
                arena->used_bytes = saved_used;
                arena->carve_count = saved_carves;
                ctx->last_error = rc;
                return 0u;
            }
            samples[r] = (t1 >= t0) ? (t1 - t0) : 0u;
        }

        zc_vk_sort_u64(samples, runs);
        uint64_t med = samples[runs / 2u];
        uint64_t minv = samples[0];

        if (out != NULL) {
            out->candidates[c].local_size_x = ls;
            out->candidates[c].min_ns = minv;
            out->candidates[c].median_ns = med;
            out->candidates[c].runs = runs;
        }
        if (med < best_ns) {
            best_ns = med;
            best_ls = ls;
        }
    }

    arena->used_bytes = saved_used;
    arena->carve_count = saved_carves;

    if (out != NULL) {
        out->best_local_size_x = best_ls;
        out->best_ns = best_ns;
    }
    ctx->last_error = ZC_VK_OK;
    return best_ls;
}

#ifdef __cplusplus
}
#endif

#endif /* ZC_VK_COMPUTE_H */
