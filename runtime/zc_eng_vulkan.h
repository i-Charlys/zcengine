/*
 * zc_eng_vulkan.h — ZCEngine Zero-SDK Dynamic Vulkan 1.3 Loader & Probe
 *
 * Strictly ISO C11:
 *   - Loads `libvulkan.so.1` / `libMoltenVK.dylib` / `vulkan-1.dll` dynamically at runtime
 *   - Compiles cleanly on headless systems WITHOUT vulkan-headers or Vulkan SDK installed
 *   - Probes real GPU name, API version, vendor, driver version, and timestampPeriod
 *   - Gracefully reports `available = false` when no Vulkan ICD/loader is present
 */

#ifndef ZC_ENG_VULKAN_H
#define ZC_ENG_VULKAN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#else
#  include <dlfcn.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t ZcVkFlags;
typedef int32_t ZcVkResult;
typedef struct ZcVkInstance_T *ZcVkInstance;
typedef struct ZcVkPhysicalDevice_T *ZcVkPhysicalDevice;

#define ZC_VK_SUCCESS 0
#define ZC_VK_STRUCTURE_TYPE_APPLICATION_INFO 0
#define ZC_VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO 1
#define ZC_VK_MAKE_API_VERSION(variant, major, minor, patch) \
    ((((uint32_t)(variant)) << 29u) | (((uint32_t)(major)) << 22u) | \
     (((uint32_t)(minor)) << 12u) | ((uint32_t)(patch)))
#define ZC_VK_API_VERSION_MAJOR(v) (((uint32_t)(v) >> 22u) & 0x7Fu)
#define ZC_VK_API_VERSION_MINOR(v) (((uint32_t)(v) >> 12u) & 0x3FFu)
#define ZC_VK_API_VERSION_PATCH(v) ((uint32_t)(v) & 0xFFFu)

typedef struct ZcVkApplicationInfo {
    int32_t sType;
    const void *pNext;
    const char *pApplicationName;
    uint32_t applicationVersion;
    const char *pEngineName;
    uint32_t engineVersion;
    uint32_t apiVersion;
} ZcVkApplicationInfo;

typedef struct ZcVkInstanceCreateInfo {
    int32_t sType;
    const void *pNext;
    ZcVkFlags flags;
    const ZcVkApplicationInfo *pApplicationInfo;
    uint32_t enabledLayerCount;
    const char *const *ppEnabledLayerNames;
    uint32_t enabledExtensionCount;
    const char *const *ppEnabledExtensionNames;
} ZcVkInstanceCreateInfo;

typedef struct ZcVkPhysicalDeviceLimits {
    uint8_t raw[504]; /* Full VkPhysicalDeviceLimits ABI size (Vulkan 1.0..1.4) */
} ZcVkPhysicalDeviceLimits;

typedef struct ZcVkPhysicalDeviceSparseProperties {
    uint32_t residencyStandard2DBlockShape;
    uint32_t residencyStandard2DMultisampleBlockShape;
    uint32_t residencyStandard3DBlockShape;
    uint32_t residencyAlignedMipSize;
    uint32_t residencyNonResidentStrict;
} ZcVkPhysicalDeviceSparseProperties;

typedef struct ZcVkPhysicalDeviceProperties {
    uint32_t apiVersion;
    uint32_t driverVersion;
    uint32_t vendorID;
    uint32_t deviceID;
    int32_t deviceType;
    char deviceName[256];
    uint8_t pipelineCacheUUID[16];
    ZcVkPhysicalDeviceLimits limits;
    ZcVkPhysicalDeviceSparseProperties sparseProperties;
} ZcVkPhysicalDeviceProperties;

typedef ZcVkResult (*PFN_zcVkEnumerateInstanceVersion)(uint32_t *pApiVersion);
typedef ZcVkResult (*PFN_zcVkCreateInstance)(const ZcVkInstanceCreateInfo *pCreateInfo,
                                             const void *pAllocator,
                                             ZcVkInstance *pInstance);
typedef void (*PFN_zcVkDestroyInstance)(ZcVkInstance instance, const void *pAllocator);
typedef ZcVkResult (*PFN_zcVkEnumeratePhysicalDevices)(ZcVkInstance instance,
                                                       uint32_t *pPhysicalDeviceCount,
                                                       ZcVkPhysicalDevice *pPhysicalDevices);
typedef void (*PFN_zcVkGetPhysicalDeviceProperties)(ZcVkPhysicalDevice physicalDevice,
                                                    ZcVkPhysicalDeviceProperties *pProperties);

typedef struct ZcVulkanProbeResult {
    bool loader_found;
    bool available;
    uint32_t instance_api_major;
    uint32_t instance_api_minor;
    uint32_t device_count;
    uint32_t vendor_id;
    uint32_t device_id;
    int32_t device_type;
    uint32_t driver_version;
    float timestamp_period_ns;
    char device_name[256];
} ZcVulkanProbeResult;

static inline const char *zc_eng_vk_device_type_str(int32_t t) {
    switch (t) {
        case 1: return "INTEGRATED_GPU";
        case 2: return "DISCRETE_GPU";
        case 3: return "VIRTUAL_GPU";
        case 4: return "CPU";
        default: return "OTHER";
    }
}

static inline void *zc_eng_vk_sym(void *lib, const char *name) {
#if defined(_WIN32)
    return (void *)(uintptr_t)GetProcAddress((HMODULE)lib, name);
#else
    return dlsym(lib, name);
#endif
}

static inline void zc_eng_vulkan_probe(ZcVulkanProbeResult *out) {
    memset(out, 0, sizeof(*out));
    void *lib = NULL;
#if defined(_WIN32)
    lib = (void *)LoadLibraryA("vulkan-1.dll");
#elif defined(__APPLE__)
    lib = dlopen("libMoltenVK.dylib", RTLD_NOW | RTLD_LOCAL);
    if (lib == NULL) lib = dlopen("libvulkan.1.dylib", RTLD_NOW | RTLD_LOCAL);
#else
    lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (lib == NULL) lib = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
#endif
    if (lib == NULL) {
        return;
    }
    out->loader_found = true;

    PFN_zcVkEnumerateInstanceVersion fn_ver = NULL;
    PFN_zcVkCreateInstance fn_create = NULL;
    PFN_zcVkDestroyInstance fn_destroy = NULL;
    PFN_zcVkEnumeratePhysicalDevices fn_enum = NULL;
    PFN_zcVkGetPhysicalDeviceProperties fn_props = NULL;

    void *p;
    p = zc_eng_vk_sym(lib, "vkEnumerateInstanceVersion"); memcpy(&fn_ver, &p, sizeof(p));
    p = zc_eng_vk_sym(lib, "vkCreateInstance"); memcpy(&fn_create, &p, sizeof(p));
    p = zc_eng_vk_sym(lib, "vkDestroyInstance"); memcpy(&fn_destroy, &p, sizeof(p));
    p = zc_eng_vk_sym(lib, "vkEnumeratePhysicalDevices"); memcpy(&fn_enum, &p, sizeof(p));
    p = zc_eng_vk_sym(lib, "vkGetPhysicalDeviceProperties"); memcpy(&fn_props, &p, sizeof(p));

    if (fn_create == NULL || fn_destroy == NULL || fn_enum == NULL || fn_props == NULL) {
        goto done;
    }

    uint32_t api_ver = ZC_VK_MAKE_API_VERSION(0u, 1u, 0u, 0u);
    if (fn_ver != NULL) {
        (void)fn_ver(&api_ver);
    }
    out->instance_api_major = ZC_VK_API_VERSION_MAJOR(api_ver);
    out->instance_api_minor = ZC_VK_API_VERSION_MINOR(api_ver);

    ZcVkApplicationInfo app;
    memset(&app, 0, sizeof(app));
    app.sType = ZC_VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "ZCEngine";
    app.applicationVersion = 1u;
    app.pEngineName = "ZCEngine";
    app.engineVersion = 1u;
    app.apiVersion = (out->instance_api_major > 1u || out->instance_api_minor >= 3u)
                         ? ZC_VK_MAKE_API_VERSION(0u, 1u, 3u, 0u)
                         : ZC_VK_MAKE_API_VERSION(0u, 1u, 0u, 0u);

    ZcVkInstanceCreateInfo ci;
    memset(&ci, 0, sizeof(ci));
    ci.sType = ZC_VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &app;

    ZcVkInstance inst = NULL;
    if (fn_create(&ci, NULL, &inst) != ZC_VK_SUCCESS || inst == NULL) {
        goto done;
    }

    uint32_t count = 0u;
    if (fn_enum(inst, &count, NULL) == ZC_VK_SUCCESS && count > 0u) {
        ZcVkPhysicalDevice devs[8];
        uint32_t cap = count > 8u ? 8u : count;
        if (fn_enum(inst, &cap, devs) == ZC_VK_SUCCESS && cap > 0u) {
            out->device_count = count;
            uint32_t best = 0u;
            ZcVkPhysicalDeviceProperties best_props;
            memset(&best_props, 0, sizeof(best_props));
            for (uint32_t i = 0u; i < cap; i++) {
                ZcVkPhysicalDeviceProperties props;
                memset(&props, 0, sizeof(props));
                fn_props(devs[i], &props);
                if (i == 0u || (props.deviceType == 2 && best_props.deviceType != 2)) {
                    best = i;
                    best_props = props;
                }
            }
            (void)best;
            out->available = true;
            out->vendor_id = best_props.vendorID;
            out->device_id = best_props.deviceID;
            out->device_type = best_props.deviceType;
            out->driver_version = best_props.driverVersion;
            /* timestampPeriod sits at offset 292 in VkPhysicalDeviceLimits (float) */
            float tsp = 0.0f;
            memcpy(&tsp, best_props.limits.raw + 292u, sizeof(tsp));
            out->timestamp_period_ns = tsp;
            memcpy(out->device_name, best_props.deviceName, sizeof(out->device_name));
            out->device_name[255] = '\0';
        }
    }

    fn_destroy(inst, NULL);
done:
#if defined(_WIN32)
    FreeLibrary((HMODULE)lib);
#else
    dlclose(lib);
#endif
}

#ifdef __cplusplus
}
#endif

#endif /* ZC_ENG_VULKAN_H */
