#include "capi/onora_capi.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <exception>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "runtime/components.hpp"
#include "runtime/runtime.hpp"

#ifdef BLUTMOND_BACKEND_VULKAN
#include <volk.h>

#include "gfx/backend/vulkan/command_encoder_vulkan.hpp"
#include "gfx/backend/vulkan/context_vulkan.hpp"
#include "gfx/backend/vulkan/device_creation.hpp"
#include "gfx/backend/vulkan/mapping.hpp"
#include "gfx/render_target.hpp"
#include "gfx/resources.hpp"
#endif

#if defined(__linux__)
#include <unistd.h>
#endif

namespace {

#ifdef BLUTMOND_BACKEND_VULKAN
auto has_instance_extension(const std::vector<VkExtensionProperties>& exts, std::string_view name) -> bool {
    return std::ranges::any_of(exts, [name](const VkExtensionProperties& e) {
        return std::string_view{e.extensionName} == name;
    });
}

auto has_device_extension(const std::vector<VkExtensionProperties>& exts, std::string_view name) -> bool {
    return std::ranges::any_of(exts, [name](const VkExtensionProperties& e) {
        return std::string_view{e.extensionName} == name;
    });
}

auto query_device_extensions(VkPhysicalDevice phys) -> std::vector<VkExtensionProperties> {
    uint32_t count = 0;
    if (vkEnumerateDeviceExtensionProperties(phys, nullptr, &count, nullptr) != VK_SUCCESS) {
        return {};
    }
    std::vector<VkExtensionProperties> props(count);
    if (vkEnumerateDeviceExtensionProperties(phys, nullptr, &count, props.data()) != VK_SUCCESS) {
        return {};
    }
    return props;
}

auto find_memory_type(VkPhysicalDevice phys, uint32_t type_bits, VkMemoryPropertyFlags required)
    -> int32_t {
    VkPhysicalDeviceMemoryProperties mem_props{};
    vkGetPhysicalDeviceMemoryProperties(phys, &mem_props);
    for (uint32_t i = 0; i < mem_props.memoryTypeCount; ++i) {
        if ((type_bits & (1U << i)) != 0 &&
            (mem_props.memoryTypes[i].propertyFlags & required) == required) {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

struct AdoptedFeatureChain {
    VkPhysicalDeviceFeatures2 f2{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    VkPhysicalDeviceVulkan11Features v11{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
    VkPhysicalDeviceVulkan12Features v12{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceVulkan13Features v13{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceMeshShaderFeaturesEXT mesh{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT};
    VkPhysicalDeviceRayQueryFeaturesKHR ray_query{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
    VkPhysicalDeviceAccelerationStructureFeaturesKHR accel{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR};
    VkPhysicalDeviceShaderImageAtomicInt64FeaturesEXT image_atomic{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_IMAGE_ATOMIC_INT64_FEATURES_EXT};

    AdoptedFeatureChain() = default;
    AdoptedFeatureChain(const AdoptedFeatureChain&) = delete;
    auto operator=(const AdoptedFeatureChain&) -> AdoptedFeatureChain& = delete;

    void link(bool have_mesh, bool have_ray_query, bool have_as, bool have_image_atomic) {
        void** tail = &f2.pNext;
        auto append = [&tail](auto& s) {
            *tail = &s;
            tail = &s.pNext;
        };
        append(v11);
        append(v12);
        append(v13);
        if (have_mesh) {
            append(mesh);
        }
        if (have_ray_query) {
            append(ray_query);
        }
        if (have_as) {
            append(accel);
        }
        if (have_image_atomic) {
            append(image_atomic);
        }
    }
};

struct AdoptedVulkan {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t queue_family = 0;
    bool has_dmabuf = false;
    bool has_ext_sem_fd = false;
    bool has_metal_objects = false;
    bool has_win32_ext_mem = false;

    auto create(bool validation_layers, std::string& out_error) -> bool {
        if (volkInitialize() != VK_SUCCESS) {
            out_error = "volkInitialize failed";
            return false;
        }
        if (volkGetInstanceVersion() < VK_API_VERSION_1_3) {
            out_error = "Vulkan 1.3 required for adopted device";
            return false;
        }

        uint32_t ext_count = 0;
        if (vkEnumerateInstanceExtensionProperties(nullptr, &ext_count, nullptr) != VK_SUCCESS) {
            out_error = "vkEnumerateInstanceExtensionProperties failed";
            return false;
        }
        std::vector<VkExtensionProperties> inst_exts(ext_count);
        if (vkEnumerateInstanceExtensionProperties(nullptr, &ext_count, inst_exts.data()) != VK_SUCCESS) {
            out_error = "vkEnumerateInstanceExtensionProperties failed";
            return false;
        }

        std::vector<const char*> enabled_inst_exts;
        if (has_instance_extension(inst_exts, VK_KHR_SURFACE_EXTENSION_NAME) &&
            has_instance_extension(inst_exts, VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME)) {
            enabled_inst_exts.push_back(VK_KHR_SURFACE_EXTENSION_NAME);
            enabled_inst_exts.push_back(VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME);
        }
        VkInstanceCreateFlags inst_flags = 0;
        if (has_instance_extension(inst_exts, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
            enabled_inst_exts.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
            inst_flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
        }

        std::vector<const char*> enabled_layers;
        if (validation_layers) {
            uint32_t layer_count = 0;
            if (vkEnumerateInstanceLayerProperties(&layer_count, nullptr) == VK_SUCCESS) {
                std::vector<VkLayerProperties> layers(layer_count);
                if (vkEnumerateInstanceLayerProperties(&layer_count, layers.data()) == VK_SUCCESS) {
                    const bool have_val = std::ranges::any_of(layers, [](const VkLayerProperties& l) {
                        return std::string_view{l.layerName} == "VK_LAYER_KHRONOS_validation";
                    });
                    if (have_val) {
                        enabled_layers.push_back("VK_LAYER_KHRONOS_validation");
                    }
                }
            }
        }

        const VkApplicationInfo app_info{
            .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
            .pApplicationName = "onora_editor",
            .applicationVersion = VK_MAKE_VERSION(0, 1, 0),
            .pEngineName = "onora",
            .engineVersion = VK_MAKE_VERSION(0, 1, 0),
            .apiVersion = VK_API_VERSION_1_3,
        };
        const VkInstanceCreateInfo inst_ci{
            .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
            .flags = inst_flags,
            .pApplicationInfo = &app_info,
            .enabledLayerCount = static_cast<uint32_t>(enabled_layers.size()),
            .ppEnabledLayerNames = enabled_layers.data(),
            .enabledExtensionCount = static_cast<uint32_t>(enabled_inst_exts.size()),
            .ppEnabledExtensionNames = enabled_inst_exts.data(),
        };
        if (vkCreateInstance(&inst_ci, nullptr, &instance) != VK_SUCCESS) {
            out_error = "vkCreateInstance failed";
            return false;
        }
        volkLoadInstance(instance);

        uint32_t dev_count = 0;
        if (vkEnumeratePhysicalDevices(instance, &dev_count, nullptr) != VK_SUCCESS || dev_count == 0) {
            out_error = "no Vulkan physical devices found";
            destroy();
            return false;
        }
        std::vector<VkPhysicalDevice> devices(dev_count);
        if (vkEnumeratePhysicalDevices(instance, &dev_count, devices.data()) != VK_SUCCESS) {
            out_error = "vkEnumeratePhysicalDevices failed";
            destroy();
            return false;
        }

        VkPhysicalDevice chosen = VK_NULL_HANDLE;
        uint32_t chosen_family = 0;
        bool chosen_discrete = false;
        constexpr VkQueueFlags kWanted = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT;
        for (VkPhysicalDevice d : devices) {
            VkPhysicalDeviceProperties props{};
            vkGetPhysicalDeviceProperties(d, &props);
            if (props.apiVersion < VK_API_VERSION_1_3) {
                continue;
            }
            uint32_t fam_count = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(d, &fam_count, nullptr);
            std::vector<VkQueueFamilyProperties> fams(fam_count);
            vkGetPhysicalDeviceQueueFamilyProperties(d, &fam_count, fams.data());
            int64_t found_family = -1;
            for (uint32_t i = 0; i < fam_count; ++i) {
                if ((fams[i].queueFlags & kWanted) == kWanted) {
                    found_family = static_cast<int64_t>(i);
                    break;
                }
            }
            if (found_family < 0) {
                continue;
            }
            const bool discrete = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
            if (chosen == VK_NULL_HANDLE || (discrete && !chosen_discrete)) {
                chosen = d;
                chosen_family = static_cast<uint32_t>(found_family);
                chosen_discrete = discrete;
            }
        }
        if (chosen == VK_NULL_HANDLE) {
            out_error = "no Vulkan 1.3 device with graphics+compute+transfer queue found";
            destroy();
            return false;
        }

        phys = chosen;
        queue_family = chosen_family;

        const auto dev_exts = query_device_extensions(phys);
        const bool have_mesh_ext = has_device_extension(dev_exts, VK_EXT_MESH_SHADER_EXTENSION_NAME);
        const bool have_rq_ext = has_device_extension(dev_exts, VK_KHR_RAY_QUERY_EXTENSION_NAME);
        const bool have_as_ext = has_device_extension(dev_exts, VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
        const bool have_dho_ext = has_device_extension(dev_exts, VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
        const bool have_img_atomic_ext =
            has_device_extension(dev_exts, VK_EXT_SHADER_IMAGE_ATOMIC_INT64_EXTENSION_NAME);

        AdoptedFeatureChain chain;
        chain.link(have_mesh_ext, have_rq_ext, have_as_ext, have_img_atomic_ext);
        vkGetPhysicalDeviceFeatures2(phys, &chain.f2);

        const bool has_required =
            chain.f2.features.samplerAnisotropy != VK_FALSE &&
            chain.f2.features.shaderInt64 != VK_FALSE &&
            chain.f2.features.fragmentStoresAndAtomics != VK_FALSE &&
            chain.v11.shaderDrawParameters != VK_FALSE &&
            chain.v12.bufferDeviceAddress != VK_FALSE &&
            chain.v12.scalarBlockLayout != VK_FALSE &&
            chain.v12.runtimeDescriptorArray != VK_FALSE &&
            chain.v12.descriptorBindingPartiallyBound != VK_FALSE &&
            chain.v12.descriptorBindingSampledImageUpdateAfterBind != VK_FALSE &&
            chain.v12.descriptorBindingStorageImageUpdateAfterBind != VK_FALSE &&
            chain.v12.descriptorBindingStorageBufferUpdateAfterBind != VK_FALSE &&
            chain.v12.descriptorBindingUpdateUnusedWhilePending != VK_FALSE &&
            chain.v12.shaderSampledImageArrayNonUniformIndexing != VK_FALSE &&
            chain.v12.shaderStorageImageArrayNonUniformIndexing != VK_FALSE &&
            chain.v12.shaderStorageBufferArrayNonUniformIndexing != VK_FALSE &&
            chain.v13.dynamicRendering != VK_FALSE &&
            chain.v13.synchronization2 != VK_FALSE &&
            chain.v13.subgroupSizeControl != VK_FALSE &&
            chain.v13.computeFullSubgroups != VK_FALSE &&
            chain.v13.shaderDemoteToHelperInvocation != VK_FALSE;
        if (!has_required) {
            out_error = "adopted Vulkan device is missing required blutmond features";
            destroy();
            return false;
        }

        std::vector<const char*> enabled_dev_exts;
        const bool enable_mesh = have_mesh_ext && chain.mesh.meshShader != VK_FALSE;
        const bool enable_rt = have_rq_ext && have_as_ext && have_dho_ext &&
                               chain.ray_query.rayQuery != VK_FALSE &&
                               chain.accel.accelerationStructure != VK_FALSE &&
                               chain.accel.descriptorBindingAccelerationStructureUpdateAfterBind != VK_FALSE;
        if (enable_mesh) {
            enabled_dev_exts.push_back(VK_EXT_MESH_SHADER_EXTENSION_NAME);
        }
        if (enable_rt) {
            enabled_dev_exts.push_back(VK_KHR_RAY_QUERY_EXTENSION_NAME);
            enabled_dev_exts.push_back(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
            enabled_dev_exts.push_back(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
        }
        if (have_img_atomic_ext) {
            enabled_dev_exts.push_back(VK_EXT_SHADER_IMAGE_ATOMIC_INT64_EXTENSION_NAME);
        }

#if defined(__linux__)
        if (has_device_extension(dev_exts, VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME) &&
            has_device_extension(dev_exts, VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME)) {
            enabled_dev_exts.push_back(VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME);
            enabled_dev_exts.push_back(VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME);
            has_dmabuf = true;
        }
        if (has_device_extension(dev_exts, VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME)) {
            enabled_dev_exts.push_back(VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME);
            has_ext_sem_fd = true;
        }
#elif defined(__APPLE__)
#ifdef VK_EXT_METAL_OBJECTS_EXTENSION_NAME
        if (has_device_extension(dev_exts, VK_EXT_METAL_OBJECTS_EXTENSION_NAME)) {
            enabled_dev_exts.push_back(VK_EXT_METAL_OBJECTS_EXTENSION_NAME);
            has_metal_objects = true;
        }
#endif
#elif defined(_WIN32)
#ifdef VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME
        if (has_device_extension(dev_exts, VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME)) {
            enabled_dev_exts.push_back(VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME);
            has_win32_ext_mem = true;
        }
#endif
#endif

        AdoptedFeatureChain enable_chain;
        enable_chain.link(enable_mesh, enable_rt, enable_rt, have_img_atomic_ext);
        enable_chain.f2.features = chain.f2.features;
        enable_chain.v11 = chain.v11;
        enable_chain.v12 = chain.v12;
        enable_chain.v13 = chain.v13;
        enable_chain.mesh = chain.mesh;
        enable_chain.ray_query = chain.ray_query;
        enable_chain.accel = chain.accel;
        enable_chain.image_atomic = chain.image_atomic;
        enable_chain.f2.pNext = nullptr;
        enable_chain.v11.pNext = nullptr;
        enable_chain.v12.pNext = nullptr;
        enable_chain.v13.pNext = nullptr;
        enable_chain.mesh.pNext = nullptr;
        enable_chain.ray_query.pNext = nullptr;
        enable_chain.accel.pNext = nullptr;
        enable_chain.image_atomic.pNext = nullptr;
        enable_chain.link(enable_mesh, enable_rt, enable_rt, have_img_atomic_ext);

        const float priority = 1.0F;
        const VkDeviceQueueCreateInfo queue_ci{
            .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
            .queueFamilyIndex = queue_family,
            .queueCount = 1,
            .pQueuePriorities = &priority,
        };
        const VkDeviceCreateInfo dev_ci{
            .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
            .pNext = &enable_chain.f2,
            .queueCreateInfoCount = 1,
            .pQueueCreateInfos = &queue_ci,
            .enabledExtensionCount = static_cast<uint32_t>(enabled_dev_exts.size()),
            .ppEnabledExtensionNames = enabled_dev_exts.data(),
        };
        if (vkCreateDevice(phys, &dev_ci, nullptr, &device) != VK_SUCCESS) {
            out_error = "vkCreateDevice failed for adopted Vulkan context";
            destroy();
            return false;
        }
        volkLoadDevice(device);
        vkGetDeviceQueue(device, queue_family, 0, &queue);
        if (queue == VK_NULL_HANDLE) {
            out_error = "vkGetDeviceQueue returned null";
            destroy();
            return false;
        }
        return true;
    }

    void destroy() {
        if (device != VK_NULL_HANDLE) {
            vkDeviceWaitIdle(device);
            vkDestroyDevice(device, nullptr);
            device = VK_NULL_HANDLE;
            queue = VK_NULL_HANDLE;
        }
        if (instance != VK_NULL_HANDLE) {
            vkDestroyInstance(instance, nullptr);
            instance = VK_NULL_HANDLE;
            phys = VK_NULL_HANDLE;
        }
        has_dmabuf = false;
        has_ext_sem_fd = false;
        has_metal_objects = false;
        has_win32_ext_mem = false;
    }

    ~AdoptedVulkan() {
        destroy();
    }
};
#endif

struct ExportedSurface {
#ifdef BLUTMOND_BACKEND_VULKAN
    VkDevice device = VK_NULL_HANDLE;
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkCommandPool cmd_pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd_buf = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_B8G8R8A8_UNORM;
    gfx::Image gfx_image{};
#endif
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    uint64_t offset = 0;
    uint64_t modifier = 0;
    int64_t native_handle = -1;
    int64_t sync_handle = -1;
    OnoraSurfaceKind kind = ONORA_SURFACE_NONE;
    uint64_t generation = 0;

    void destroy() {
#ifdef BLUTMOND_BACKEND_VULKAN
        if (device != VK_NULL_HANDLE) {
            vkDeviceWaitIdle(device);
            gfx_image = {};
            if (fence != VK_NULL_HANDLE) {
                vkDestroyFence(device, fence, nullptr);
                fence = VK_NULL_HANDLE;
            }
            if (cmd_pool != VK_NULL_HANDLE) {
                vkDestroyCommandPool(device, cmd_pool, nullptr);
                cmd_pool = VK_NULL_HANDLE;
                cmd_buf = VK_NULL_HANDLE;
            }
            if (image != VK_NULL_HANDLE) {
                vkDestroyImage(device, image, nullptr);
                image = VK_NULL_HANDLE;
            }
            if (memory != VK_NULL_HANDLE) {
                vkFreeMemory(device, memory, nullptr);
                memory = VK_NULL_HANDLE;
            }
            device = VK_NULL_HANDLE;
        }
#endif
#if defined(__linux__)
        if (native_handle >= 0) {
            close(static_cast<int>(native_handle));
            native_handle = -1;
        }
        if (sync_handle >= 0) {
            close(static_cast<int>(sync_handle));
            sync_handle = -1;
        }
#endif
        width = 0;
        height = 0;
        stride = 0;
        offset = 0;
        modifier = 0;
        kind = ONORA_SURFACE_NONE;
    }

    ~ExportedSurface() {
        destroy();
    }
};

}

struct OnoraEngine {
#ifdef BLUTMOND_BACKEND_VULKAN
    AdoptedVulkan adopted_vk;
#endif
    std::unique_ptr<onora::Runtime> runtime;
    std::thread::id owner_thread;
    std::string last_error;
    std::vector<OnoraEntityInfo> snapshot_cache;
    std::vector<std::string> name_cache;
    std::vector<std::string> mesh_cache;
    ExportedSurface surface;
    uint64_t state_generation = 1;
    uint64_t snapshot_generation = 0;
    uint64_t render_frame_index = 0;
    float last_step_ms = 0.0F;

    ~OnoraEngine() {
        surface.destroy();
        runtime.reset();
#ifdef BLUTMOND_BACKEND_VULKAN
        adopted_vk.destroy();
#endif
    }
};

namespace {

auto check_thread(OnoraEngine* engine) -> bool {
    if (engine == nullptr) {
        return false;
    }
    if (std::this_thread::get_id() != engine->owner_thread) {
        engine->last_error = "onora_capi called from non-owning thread";
        return false;
    }
    return true;
}

auto check_thread_const(const OnoraEngine* engine) -> bool {
    if (engine == nullptr) {
        return false;
    }
    return std::this_thread::get_id() == engine->owner_thread;
}

auto pack_entity_id(const onora::Entity e) -> OnoraEntityId {
    return e.raw;
}

auto unpack_entity_id(const OnoraEntityId id) -> onora::Entity {
    return onora::Entity{id};
}

void set_error(OnoraEngine* engine, const char* msg) {
    if (engine != nullptr) {
        engine->last_error = msg != nullptr ? msg : "unknown error";
    }
}

void set_error(OnoraEngine* engine, const std::string& msg) {
    if (engine != nullptr) {
        engine->last_error = msg;
    }
}

void rebuild_snapshot_cache(OnoraEngine* engine) {
    auto& world = engine->runtime->world();
    engine->snapshot_cache.clear();
    engine->name_cache.clear();
    engine->mesh_cache.clear();

    size_t count = 0;
    world.each<onora::TransformComponent>([&](onora::Entity, const onora::TransformComponent&) { ++count; });
    engine->snapshot_cache.reserve(count);
    engine->name_cache.reserve(count);
    engine->mesh_cache.reserve(count);

    world.each<onora::TransformComponent>([&](onora::Entity entity, const onora::TransformComponent& tf) {
        std::string name = "Entity";
        if (const auto* nc = world.tryGet<onora::NameComponent>(entity)) {
            name = nc->name;
        }
        std::string mesh;
        uint8_t has_mesh = 0;
        uint8_t visible = 1;
        uint8_t cast_shadows = 1;
        if (const auto* mc = world.tryGet<onora::MeshComponent>(entity)) {
            mesh = mc->asset;
            has_mesh = 1;
            visible = mc->visible ? 1 : 0;
            cast_shadows = mc->castShadows ? 1 : 0;
        }
        OnoraEntityId parent_id = ONORA_ENTITY_NULL;
        if (const auto* hc = world.tryGet<onora::HierarchyComponent>(entity)) {
            parent_id = pack_entity_id(hc->parent);
        }
        const uint8_t has_light = world.tryGet<onora::PointLightComponent>(entity) != nullptr ? 1 : 0;
        const uint8_t has_camera = world.tryGet<onora::CameraComponent>(entity) != nullptr ? 1 : 0;
        const uint8_t has_fog_volume = world.tryGet<onora::FogVolumeComponent>(entity) != nullptr ? 1 : 0;
        const uint8_t has_animation = world.tryGet<onora::AnimationComponent>(entity) != nullptr ? 1 : 0;
        const uint8_t has_rigid_body = world.tryGet<onora::RigidBodyComponent>(entity) != nullptr ? 1 : 0;

        engine->name_cache.push_back(std::move(name));
        engine->mesh_cache.push_back(std::move(mesh));
        const auto& stored_name = engine->name_cache.back();
        const auto& stored_mesh = engine->mesh_cache.back();

        OnoraEntityInfo info{};
        info.id = pack_entity_id(entity);
        info.parent_id = parent_id;
        info.transform.position = {tf.position.x, tf.position.y, tf.position.z};
        info.transform.rotation_deg = {tf.rotationDeg.x, tf.rotationDeg.y, tf.rotationDeg.z};
        info.transform.scale = {tf.scale.x, tf.scale.y, tf.scale.z};
        info.name_ptr = stored_name.data();
        info.name_len = stored_name.size();
        info.mesh_ptr = stored_mesh.data();
        info.mesh_len = stored_mesh.size();
        info.visible = visible;
        info.has_mesh = has_mesh;
        info.has_light = has_light;
        info.has_camera = has_camera;
        info.cast_shadows = cast_shadows;
        info.has_fog_volume = has_fog_volume;
        info.has_animation = has_animation;
        info.has_rigid_body = has_rigid_body;
        engine->snapshot_cache.push_back(info);
    });

    engine->snapshot_generation = engine->state_generation;
}

auto ensure_exported_surface(OnoraEngine* engine, uint32_t width, uint32_t height) -> OnoraStatus {
#ifdef BLUTMOND_BACKEND_VULKAN
    auto& vk = gfx::vulkanImpl(engine->runtime->context());
    if (engine->surface.image != VK_NULL_HANDLE && engine->surface.width == width &&
        engine->surface.height == height) {
        return ONORA_STATUS_OK;
    }

#if defined(__linux__)
    if (!engine->adopted_vk.has_dmabuf || vkGetMemoryFdKHR == nullptr) {
        set_error(engine,
                  "adopted VkDevice does not have VK_KHR_external_memory_fd and VK_EXT_external_memory_dma_buf");
        return ONORA_STATUS_UNSUPPORTED;
    }

    engine->surface.destroy();
    const VkFormat format = VK_FORMAT_B8G8R8A8_UNORM;

    VkExternalMemoryImageCreateInfo ext_img_ci{};
    ext_img_ci.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO;
    ext_img_ci.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;

    VkImageCreateInfo img_ci{};
    img_ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    img_ci.pNext = &ext_img_ci;
    img_ci.imageType = VK_IMAGE_TYPE_2D;
    img_ci.format = format;
    img_ci.extent = {width, height, 1};
    img_ci.mipLevels = 1;
    img_ci.arrayLayers = 1;
    img_ci.samples = VK_SAMPLE_COUNT_1_BIT;
    img_ci.tiling = VK_IMAGE_TILING_LINEAR;
    img_ci.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                   VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    img_ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    img_ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VkImage image = VK_NULL_HANDLE;
    if (vkCreateImage(vk.device.get(), &img_ci, nullptr, &image) != VK_SUCCESS) {
        set_error(engine, "vkCreateImage for DMA-BUF surface failed");
        return ONORA_STATUS_ENGINE_ERROR;
    }

    VkMemoryRequirements mem_req{};
    vkGetImageMemoryRequirements(vk.device.get(), image, &mem_req);
    const int32_t mem_type =
        find_memory_type(vk.phys, mem_req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mem_type < 0) {
        vkDestroyImage(vk.device.get(), image, nullptr);
        set_error(engine, "no device-local memory type for DMA-BUF surface");
        return ONORA_STATUS_ENGINE_ERROR;
    }

    VkExportMemoryAllocateInfo export_ai{};
    export_ai.sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO;
    export_ai.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;

    VkMemoryDedicatedAllocateInfo dedicated_ai{};
    dedicated_ai.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
    dedicated_ai.pNext = &export_ai;
    dedicated_ai.image = image;

    VkMemoryAllocateInfo alloc_ci{};
    alloc_ci.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc_ci.pNext = &dedicated_ai;
    alloc_ci.allocationSize = mem_req.size;
    alloc_ci.memoryTypeIndex = static_cast<uint32_t>(mem_type);

    VkDeviceMemory memory = VK_NULL_HANDLE;
    if (vkAllocateMemory(vk.device.get(), &alloc_ci, nullptr, &memory) != VK_SUCCESS) {
        vkDestroyImage(vk.device.get(), image, nullptr);
        set_error(engine, "vkAllocateMemory for DMA-BUF surface failed");
        return ONORA_STATUS_ENGINE_ERROR;
    }
    if (vkBindImageMemory(vk.device.get(), image, memory, 0) != VK_SUCCESS) {
        vkFreeMemory(vk.device.get(), memory, nullptr);
        vkDestroyImage(vk.device.get(), image, nullptr);
        set_error(engine, "vkBindImageMemory for DMA-BUF surface failed");
        return ONORA_STATUS_ENGINE_ERROR;
    }

    VkMemoryGetFdInfoKHR fd_info{};
    fd_info.sType = VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR;
    fd_info.memory = memory;
    fd_info.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
    int dmabuf_fd = -1;
    if (vkGetMemoryFdKHR(vk.device.get(), &fd_info, &dmabuf_fd) != VK_SUCCESS || dmabuf_fd < 0) {
        vkFreeMemory(vk.device.get(), memory, nullptr);
        vkDestroyImage(vk.device.get(), image, nullptr);
        set_error(engine, "vkGetMemoryFdKHR for DMA-BUF failed");
        return ONORA_STATUS_ENGINE_ERROR;
    }

    VkCommandPoolCreateInfo pool_ci{};
    pool_ci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool_ci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool_ci.queueFamilyIndex = vk.queueFamily;
    VkCommandPool cmd_pool = VK_NULL_HANDLE;
    if (vkCreateCommandPool(vk.device.get(), &pool_ci, nullptr, &cmd_pool) != VK_SUCCESS) {
        close(dmabuf_fd);
        vkFreeMemory(vk.device.get(), memory, nullptr);
        vkDestroyImage(vk.device.get(), image, nullptr);
        set_error(engine, "vkCreateCommandPool for surface failed");
        return ONORA_STATUS_ENGINE_ERROR;
    }

    VkCommandBufferAllocateInfo cb_ai{};
    cb_ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cb_ai.commandPool = cmd_pool;
    cb_ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cb_ai.commandBufferCount = 1;
    VkCommandBuffer cmd_buf = VK_NULL_HANDLE;
    if (vkAllocateCommandBuffers(vk.device.get(), &cb_ai, &cmd_buf) != VK_SUCCESS) {
        vkDestroyCommandPool(vk.device.get(), cmd_pool, nullptr);
        close(dmabuf_fd);
        vkFreeMemory(vk.device.get(), memory, nullptr);
        vkDestroyImage(vk.device.get(), image, nullptr);
        set_error(engine, "vkAllocateCommandBuffers for surface failed");
        return ONORA_STATUS_ENGINE_ERROR;
    }

    VkFenceCreateInfo fence_ci{};
    fence_ci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    VkFence fence = VK_NULL_HANDLE;
    if (vkCreateFence(vk.device.get(), &fence_ci, nullptr, &fence) != VK_SUCCESS) {
        vkDestroyCommandPool(vk.device.get(), cmd_pool, nullptr);
        close(dmabuf_fd);
        vkFreeMemory(vk.device.get(), memory, nullptr);
        vkDestroyImage(vk.device.get(), image, nullptr);
        set_error(engine, "vkCreateFence for surface failed");
        return ONORA_STATUS_ENGINE_ERROR;
    }

    VkImageSubresource subresource{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0};
    VkSubresourceLayout layout{};
    vkGetImageSubresourceLayout(vk.device.get(), image, &subresource, &layout);

    gfx::Image gfx_image = gfx::backend::vulkan::makeRawImageHandle(image);
    gfx_image.desc = gfx::ImageDesc{
        .format = gfx::Format::B8G8R8A8Unorm,
        .extent = {.width = width, .height = height, .depth = 1},
        .mips = 1,
        .layers = 1,
        .samples = 1,
        .usage = gfx::ImageUsage::ColorAttachment | gfx::ImageUsage::TransferSrc |
                 gfx::ImageUsage::TransferDst | gfx::ImageUsage::Sampled,
        .viewType = gfx::ViewType::View2D,
        .dedicated = true,
    };
    gfx_image.view = gfx::createImageView(engine->runtime->context(), gfx_image, gfx_image.desc);

    engine->surface.device = vk.device.get();
    engine->surface.image = image;
    engine->surface.memory = memory;
    engine->surface.cmd_pool = cmd_pool;
    engine->surface.cmd_buf = cmd_buf;
    engine->surface.fence = fence;
    engine->surface.format = format;
    engine->surface.gfx_image = std::move(gfx_image);
    engine->surface.width = width;
    engine->surface.height = height;
    engine->surface.stride = static_cast<uint32_t>(layout.rowPitch);
    engine->surface.offset = layout.offset;
    engine->surface.modifier = 0;
    engine->surface.native_handle = dmabuf_fd;
    engine->surface.sync_handle = -1;
    engine->surface.kind = ONORA_SURFACE_LINUX_DMABUF;
    ++engine->surface.generation;
    return ONORA_STATUS_OK;
#elif defined(__APPLE__)
    (void)vk;
    set_error(engine, "macOS IOSurface export path is not yet implemented");
    return ONORA_STATUS_UNSUPPORTED;
#elif defined(_WIN32)
    (void)vk;
    set_error(engine, "Windows shared handle export path is not yet implemented");
    return ONORA_STATUS_UNSUPPORTED;
#else
    (void)vk;
    set_error(engine, "unsupported platform for external surface export");
    return ONORA_STATUS_UNSUPPORTED;
#endif
#else
    (void)engine;
    (void)width;
    (void)height;
    return ONORA_STATUS_UNSUPPORTED;
#endif
}

}

extern "C" {

uint32_t onora_capi_abi_version(void) {
    return ONORA_CAPI_ABI_VERSION;
}

const char* onora_capi_last_error(const OnoraEngine* engine) {
    if (engine == nullptr) {
        return "engine pointer is null";
    }
    return engine->last_error.c_str();
}

OnoraStatus onora_engine_create(const OnoraEngineConfig* config, OnoraEngine** out_engine) {
    if (config == nullptr || out_engine == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (config->struct_size != sizeof(OnoraEngineConfig) || config->abi_version != ONORA_CAPI_ABI_VERSION) {
        return ONORA_STATUS_ABI_MISMATCH;
    }
    *out_engine = nullptr;
    try {
        auto engine = std::make_unique<OnoraEngine>();
        engine->owner_thread = std::this_thread::get_id();

        onora::RuntimeConfig rt_cfg{};
        if (config->title != nullptr) {
            rt_cfg.title = config->title;
        }
        if (config->initial_scene != nullptr) {
            rt_cfg.initialScene = config->initial_scene;
        }
        rt_cfg.extent = gfx::Extent2D{.width = config->width, .height = config->height};
        rt_cfg.validationLayers = config->validation_layers != 0;
        rt_cfg.headless = true;
        rt_cfg.taa = config->taa != 0;

#ifdef BLUTMOND_BACKEND_VULKAN
        if (!engine->adopted_vk.create(rt_cfg.validationLayers, engine->last_error)) {
            return ONORA_STATUS_UNSUPPORTED;
        }
        rt_cfg.adoptedContext = blutmond::ContextConfig{
            .validationStrict = false,
            .headless = true,
            .needSwapchain = false,
            .adopted = gfx::makeAdopted(engine->adopted_vk.instance, engine->adopted_vk.phys,
                                        engine->adopted_vk.device, engine->adopted_vk.queue,
                                        engine->adopted_vk.queue_family),
            .disableRayTracing = false,
        };
#else
        rt_cfg.headless = config->headless != 0;
#endif

        engine->runtime = std::make_unique<onora::Runtime>(rt_cfg);
        engine->state_generation = 1;
        *out_engine = engine.release();
        return ONORA_STATUS_OK;
    } catch (const std::exception&) {
        return ONORA_STATUS_ENGINE_ERROR;
    }
}

void onora_engine_destroy(OnoraEngine* engine) {
    delete engine;
}

OnoraStatus onora_engine_load_scene(OnoraEngine* engine, const char* path) {
    if (engine == nullptr || path == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    try {
        if (!engine->runtime->loadScene(path)) {
            set_error(engine, engine->runtime->lastLoadError());
            return ONORA_STATUS_ENGINE_ERROR;
        }
        ++engine->state_generation;
        return ONORA_STATUS_OK;
    } catch (const std::exception& e) {
        set_error(engine, e.what());
        return ONORA_STATUS_ENGINE_ERROR;
    }
}

OnoraStatus onora_engine_save_scene(OnoraEngine* engine, const char* path) {
    if (engine == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    try {
        const bool ok = path != nullptr ? engine->runtime->saveScene(path) : engine->runtime->saveScene();
        if (!ok) {
            set_error(engine, "failed to save scene");
            return ONORA_STATUS_ENGINE_ERROR;
        }
        return ONORA_STATUS_OK;
    } catch (const std::exception& e) {
        set_error(engine, e.what());
        return ONORA_STATUS_ENGINE_ERROR;
    }
}

OnoraStatus onora_engine_resize(OnoraEngine* engine, uint32_t width, uint32_t height) {
    if (engine == nullptr || width == 0 || height == 0) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    try {
        engine->surface.destroy();
        engine->runtime->resize(gfx::Extent2D{.width = width, .height = height});
        ++engine->state_generation;
        return ONORA_STATUS_OK;
    } catch (const std::exception& e) {
        set_error(engine, e.what());
        return ONORA_STATUS_ENGINE_ERROR;
    }
}

OnoraStatus onora_engine_step(OnoraEngine* engine, float dt, uint8_t run_scripts) {
    if (engine == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    try {
        const auto start = std::chrono::steady_clock::now();
        engine->runtime->stepSimulation(dt, run_scripts != 0);
        const auto end = std::chrono::steady_clock::now();
        engine->last_step_ms = std::chrono::duration<float, std::milli>(end - start).count();
        ++engine->state_generation;
        return ONORA_STATUS_OK;
    } catch (const std::exception& e) {
        set_error(engine, e.what());
        return ONORA_STATUS_ENGINE_ERROR;
    }
}

OnoraStatus onora_engine_focus_scene(OnoraEngine* engine) {
    if (engine == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    try {
        engine->runtime->focusCameraOnScene();
        ++engine->state_generation;
        return ONORA_STATUS_OK;
    } catch (const std::exception& e) {
        set_error(engine, e.what());
        return ONORA_STATUS_ENGINE_ERROR;
    }
}

uint64_t onora_engine_state_generation(const OnoraEngine* engine) {
    if (engine == nullptr) {
        return 0;
    }
    return engine->state_generation;
}

OnoraStatus onora_engine_frame_stats(const OnoraEngine* engine, OnoraFrameStats* out_stats) {
    if (engine == nullptr || out_stats == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread_const(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    const auto extent = engine->runtime->viewportExtent();
    uint32_t entity_count = 0;
    engine->runtime->world().each<onora::TransformComponent>(
        [&](onora::Entity, const onora::TransformComponent&) { ++entity_count; });

    const auto counts = engine->runtime->scene().counts();
    out_stats->frame_count = engine->runtime->frameCount();
    out_stats->state_generation = engine->state_generation;
    out_stats->triangle_count = counts.triangles;
    out_stats->elapsed_time = engine->runtime->elapsedTime();
    out_stats->last_step_ms = engine->last_step_ms;
    out_stats->viewport_width = extent.x;
    out_stats->viewport_height = extent.y;
    out_stats->entity_count = entity_count;
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_entities_snapshot(OnoraEngine* engine, OnoraEntitySnapshot* out_snapshot) {
    if (engine == nullptr || out_snapshot == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    try {
        if (engine->snapshot_generation != engine->state_generation) {
            rebuild_snapshot_cache(engine);
        }
        out_snapshot->ptr = engine->snapshot_cache.data();
        out_snapshot->len = engine->snapshot_cache.size();
        out_snapshot->generation = engine->snapshot_generation;
        return ONORA_STATUS_OK;
    } catch (const std::exception& e) {
        set_error(engine, e.what());
        return ONORA_STATUS_ENGINE_ERROR;
    }
}

OnoraStatus onora_engine_set_transform(OnoraEngine* engine, OnoraEntityId id,
                                       const OnoraTransform* transform) {
    if (engine == nullptr || transform == nullptr || id == ONORA_ENTITY_NULL) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    const auto entity = unpack_entity_id(id);
    auto* tf = engine->runtime->world().tryGet<onora::TransformComponent>(entity);
    if (tf == nullptr) {
        set_error(engine, "entity has no TransformComponent");
        return ONORA_STATUS_OUT_OF_RANGE;
    }
    tf->position = {transform->position.x, transform->position.y, transform->position.z};
    tf->rotationDeg = {transform->rotation_deg.x, transform->rotation_deg.y, transform->rotation_deg.z};
    tf->scale = {transform->scale.x, transform->scale.y, transform->scale.z};
    engine->runtime->syncEntity(entity);
    ++engine->state_generation;
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_set_transforms_batch(OnoraEngine* engine, const OnoraEntityId* ids,
                                              const OnoraTransform* transforms, size_t count) {
    if (engine == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (count > 0 && (ids == nullptr || transforms == nullptr)) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    auto& world = engine->runtime->world();
    for (size_t i = 0; i < count; ++i) {
        const auto entity = unpack_entity_id(ids[i]);
        auto* tf = world.tryGet<onora::TransformComponent>(entity);
        if (tf == nullptr) {
            set_error(engine, "batch transform entity missing TransformComponent");
            return ONORA_STATUS_OUT_OF_RANGE;
        }
        tf->position = {transforms[i].position.x, transforms[i].position.y, transforms[i].position.z};
        tf->rotationDeg = {transforms[i].rotation_deg.x, transforms[i].rotation_deg.y,
                           transforms[i].rotation_deg.z};
        tf->scale = {transforms[i].scale.x, transforms[i].scale.y, transforms[i].scale.z};
        engine->runtime->syncEntity(entity);
    }
    if (count > 0) {
        ++engine->state_generation;
    }
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_spawn_entity(OnoraEngine* engine, const char* name, const char* mesh_asset,
                                      const OnoraTransform* transform, OnoraEntityId* out_id) {
    if (engine == nullptr || out_id == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    try {
        onora::SceneEntity desc{};
        if (name != nullptr) {
            desc.name = name;
        }
        if (mesh_asset != nullptr) {
            desc.asset = mesh_asset;
        }
        if (transform != nullptr) {
            desc.position = {transform->position.x, transform->position.y, transform->position.z};
            desc.rotationDeg = {transform->rotation_deg.x, transform->rotation_deg.y,
                                transform->rotation_deg.z};
            desc.scale = {transform->scale.x, transform->scale.y, transform->scale.z};
        }
        const auto entity = engine->runtime->spawnEntity(desc);
        *out_id = pack_entity_id(entity);
        ++engine->state_generation;
        return ONORA_STATUS_OK;
    } catch (const std::exception& e) {
        set_error(engine, e.what());
        return ONORA_STATUS_ENGINE_ERROR;
    }
}

OnoraStatus onora_engine_remove_entity(OnoraEngine* engine, OnoraEntityId id) {
    if (engine == nullptr || id == ONORA_ENTITY_NULL) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    try {
        engine->runtime->removeEntity(unpack_entity_id(id));
        ++engine->state_generation;
        return ONORA_STATUS_OK;
    } catch (const std::exception& e) {
        set_error(engine, e.what());
        return ONORA_STATUS_ENGINE_ERROR;
    }
}

OnoraStatus onora_engine_screen_point_to_ray(const OnoraEngine* engine, OnoraVec2 screen_px,
                                             OnoraRay* out_ray) {
    if (engine == nullptr || out_ray == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread_const(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    glm::vec3 origin{};
    glm::vec3 dir{};
    if (!engine->runtime->screenPointToRay(glm::vec2{screen_px.x, screen_px.y}, origin, dir)) {
        return ONORA_STATUS_ENGINE_ERROR;
    }
    out_ray->origin = {origin.x, origin.y, origin.z};
    out_ray->direction = {dir.x, dir.y, dir.z};
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_world_to_screen(const OnoraEngine* engine, OnoraVec3 world_pos,
                                         OnoraVec2* out_screen_px) {
    if (engine == nullptr || out_screen_px == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread_const(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    glm::vec2 px{};
    if (!engine->runtime->worldToScreen(glm::vec3{world_pos.x, world_pos.y, world_pos.z}, px)) {
        return ONORA_STATUS_OUT_OF_RANGE;
    }
    out_screen_px->x = px.x;
    out_screen_px->y = px.y;
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_render_frame(OnoraEngine* engine, float dt) {
    if (engine == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
#ifdef BLUTMOND_BACKEND_VULKAN
    try {
        const auto extent = engine->runtime->viewportExtent();
        if (extent.x == 0 || extent.y == 0) {
            set_error(engine, "viewport extent is zero");
            return ONORA_STATUS_INVALID_ARGUMENT;
        }
        const auto status = ensure_exported_surface(engine, extent.x, extent.y);
        if (status != ONORA_STATUS_OK) {
            return status;
        }
        auto& vk = gfx::vulkanImpl(engine->runtime->context());
        const uint32_t slot = static_cast<uint32_t>(engine->render_frame_index % 2ULL);

        if (vkResetFences(vk.device.get(), 1, &engine->surface.fence) != VK_SUCCESS) {
            set_error(engine, "vkResetFences failed");
            return ONORA_STATUS_ENGINE_ERROR;
        }

        gfx::backend::vulkan::VulkanCommandEncoder encoder(
            engine->surface.cmd_buf, engine->runtime->context(), &engine->runtime->bindless());
        encoder.reset();
        encoder.begin();

        const gfx::RenderTarget target = gfx::imageTarget(
            engine->surface.gfx_image, engine->surface.gfx_image.desc.format,
            gfx::Extent2D{.width = extent.x, .height = extent.y}, gfx::ImageState::General);
        engine->runtime->renderToTarget(encoder, slot, engine->render_frame_index, dt, target,
                                        engine->last_step_ms);

        encoder.end();

        const VkSubmitInfo submit_info{
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
            .commandBufferCount = 1,
            .pCommandBuffers = &engine->surface.cmd_buf,
        };
        if (vkQueueSubmit(vk.queue, 1, &submit_info, engine->surface.fence) != VK_SUCCESS) {
            set_error(engine, "vkQueueSubmit failed");
            return ONORA_STATUS_ENGINE_ERROR;
        }
        if (vkWaitForFences(vk.device.get(), 1, &engine->surface.fence, VK_TRUE, UINT64_MAX) != VK_SUCCESS) {
            set_error(engine, "vkWaitForFences failed");
            return ONORA_STATUS_ENGINE_ERROR;
        }
        ++engine->render_frame_index;
        return ONORA_STATUS_OK;
    } catch (const std::exception& e) {
        set_error(engine, e.what());
        return ONORA_STATUS_ENGINE_ERROR;
    }
#else
    (void)dt;
    set_error(engine, "render_frame requires BLUTMOND_BACKEND_VULKAN");
    return ONORA_STATUS_UNSUPPORTED;
#endif
}

OnoraStatus onora_engine_surface_export(OnoraEngine* engine, OnoraSharedSurfaceHandle* out_handle) {
    if (engine == nullptr || out_handle == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    const auto extent = engine->runtime->viewportExtent();
    if (extent.x == 0 || extent.y == 0) {
        set_error(engine, "viewport extent is zero");
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    const auto status = ensure_exported_surface(engine, extent.x, extent.y);
    if (status != ONORA_STATUS_OK) {
        return status;
    }
    out_handle->kind = engine->surface.kind;
    out_handle->width = engine->surface.width;
    out_handle->height = engine->surface.height;
    out_handle->format = static_cast<uint32_t>(engine->surface.format);
    out_handle->stride = engine->surface.stride;
    out_handle->offset = engine->surface.offset;
    out_handle->modifier = engine->surface.modifier;
    out_handle->native_handle = engine->surface.native_handle;
    out_handle->sync_handle = engine->surface.sync_handle;
    out_handle->generation = engine->surface.generation;
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_get_environment(const OnoraEngine* engine, OnoraEnvironment* out_env) {
    if (engine == nullptr || out_env == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread_const(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    const auto& env = engine->runtime->environment();
    out_env->sun_elevation_deg = env.sunElevationDeg;
    out_env->sun_azimuth_deg = env.sunAzimuthDeg;
    out_env->sun_intensity = env.sunIntensity;
    out_env->ambient = env.ambient;
    out_env->exposure_ev = env.exposureEv;
    out_env->bloom_strength = env.bloomStrength;
    out_env->debug_view = static_cast<int32_t>(engine->runtime->view().debugView().view);
    out_env->taa_enabled = engine->runtime->taaEnabled() ? 1 : 0;
    out_env->reserved[0] = 0;
    out_env->reserved[1] = 0;
    out_env->reserved[2] = 0;
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_set_environment(OnoraEngine* engine, const OnoraEnvironment* env_in) {
    if (engine == nullptr || env_in == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    auto& env = engine->runtime->environment();
    env.sunElevationDeg = env_in->sun_elevation_deg;
    env.sunAzimuthDeg = env_in->sun_azimuth_deg;
    env.sunIntensity = env_in->sun_intensity;
    env.ambient = env_in->ambient;
    env.exposureEv = env_in->exposure_ev;
    env.bloomStrength = env_in->bloom_strength;
    engine->runtime->syncEnvironment();
    const int32_t dv = std::max(env_in->debug_view, 0);
    engine->runtime->settings().debugView = dv;
    engine->runtime->view().debugView().view = static_cast<uint32_t>(dv);
    engine->runtime->setTaaEnabled(env_in->taa_enabled != 0);
    ++engine->state_generation;
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_get_scene_name(const OnoraEngine* engine, char* out_buf, size_t buf_len) {
    if (engine == nullptr || out_buf == nullptr || buf_len == 0) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread_const(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    const auto& name = engine->runtime->sceneName();
    const size_t n = std::min(name.size(), buf_len - 1);
    std::memcpy(out_buf, name.data(), n);
    out_buf[n] = '\0';
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_set_scene_name(OnoraEngine* engine, const char* name) {
    if (engine == nullptr || name == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    engine->runtime->sceneName() = name;
    ++engine->state_generation;
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_rename_entity(OnoraEngine* engine, OnoraEntityId id, const char* name) {
    if (engine == nullptr || name == nullptr || id == ONORA_ENTITY_NULL) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    auto& world = engine->runtime->world();
    const auto entity = unpack_entity_id(id);
    if (!world.valid(entity)) {
        return ONORA_STATUS_OUT_OF_RANGE;
    }
    auto& nc = world.emplaceOrReplace<onora::NameComponent>(entity);
    nc.name = name;
    ++engine->state_generation;
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_duplicate_entity(OnoraEngine* engine, OnoraEntityId id, OnoraEntityId* out_id) {
    if (engine == nullptr || out_id == nullptr || id == ONORA_ENTITY_NULL) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    auto& world = engine->runtime->world();
    const auto src = unpack_entity_id(id);
    if (!world.valid(src) || !world.has<onora::TransformComponent>(src)) {
        return ONORA_STATUS_OUT_OF_RANGE;
    }
    try {
        const auto& xf = world.get<onora::TransformComponent>(src);
        onora::SceneEntity desc{};
        if (const auto* nc = world.tryGet<onora::NameComponent>(src)) {
            desc.name = nc->name + " Copy";
        }
        desc.position = xf.position + glm::vec3{0.5F, 0.0F, 0.0F};
        desc.rotationDeg = xf.rotationDeg;
        desc.scale = xf.scale;
        if (const auto* mc = world.tryGet<onora::MeshComponent>(src)) {
            desc.asset = mc->asset;
            desc.visible = mc->visible;
            desc.castShadows = mc->castShadows;
        }
        if (const auto* rb = world.tryGet<onora::RigidBodyComponent>(src)) {
            desc.motion = rb->motion;
            desc.mass = rb->mass;
            desc.restitution = rb->restitution;
            desc.friction = rb->friction;
            desc.lockRotationX = rb->lockRotationX;
            desc.lockRotationY = rb->lockRotationY;
            desc.lockRotationZ = rb->lockRotationZ;
        }
        if (const auto* col = world.tryGet<onora::ColliderComponent>(src)) {
            desc.colliderShape = col->shape;
            desc.colliderHalfExtents = col->halfExtents;
            desc.colliderRadius = col->radius;
            desc.colliderHalfHeight = col->halfHeight;
            desc.colliderOffset = col->offset;
            desc.isTrigger = col->isTrigger;
        }
        if (const auto* anim = world.tryGet<onora::AnimationComponent>(src)) {
            desc.hasAnimation = true;
            desc.animClip = anim->clip;
            desc.animMode = anim->mode;
            desc.animSpeed = anim->speed;
            desc.animBlendClip = anim->blendClip;
            desc.animBlendWeight = anim->blendWeight;
            desc.animRootMotion = anim->rootMotion;
            desc.animState = anim->state;
        }
        const auto spawned = engine->runtime->spawnEntity(desc);
        *out_id = pack_entity_id(spawned);
        ++engine->state_generation;
        return ONORA_STATUS_OK;
    } catch (const std::exception& e) {
        set_error(engine, e.what());
        return ONORA_STATUS_ENGINE_ERROR;
    }
}

OnoraStatus onora_engine_get_light(const OnoraEngine* engine, OnoraEntityId id,
                                   OnoraLightProps* out_light) {
    if (engine == nullptr || out_light == nullptr || id == ONORA_ENTITY_NULL) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread_const(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    const auto* light = engine->runtime->world().tryGet<onora::PointLightComponent>(unpack_entity_id(id));
    if (light == nullptr) {
        return ONORA_STATUS_OUT_OF_RANGE;
    }
    out_light->color = {light->color.x, light->color.y, light->color.z};
    out_light->intensity = light->intensity;
    out_light->radius = light->radius;
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_set_light(OnoraEngine* engine, OnoraEntityId id,
                                   const OnoraLightProps* light_in) {
    if (engine == nullptr || light_in == nullptr || id == ONORA_ENTITY_NULL) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    const auto entity = unpack_entity_id(id);
    auto* light = engine->runtime->world().tryGet<onora::PointLightComponent>(entity);
    if (light == nullptr) {
        return ONORA_STATUS_OUT_OF_RANGE;
    }
    light->color = {light_in->color.x, light_in->color.y, light_in->color.z};
    light->intensity = std::max(light_in->intensity, 0.0F);
    light->radius = std::max(light_in->radius, 0.1F);
    engine->runtime->syncLight(entity);
    ++engine->state_generation;
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_add_point_light(OnoraEngine* engine, const char* name,
                                         OnoraVec3 position, OnoraEntityId* out_id) {
    if (engine == nullptr || out_id == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    try {
        onora::SceneLight light{};
        light.name = (name != nullptr && name[0] != '\0') ? name : "Point Light";
        light.position = {position.x, position.y, position.z};
        const auto spawned = engine->runtime->addPointLight(light);
        *out_id = pack_entity_id(spawned);
        ++engine->state_generation;
        return ONORA_STATUS_OK;
    } catch (const std::exception& e) {
        set_error(engine, e.what());
        return ONORA_STATUS_ENGINE_ERROR;
    }
}

OnoraStatus onora_engine_set_mesh_props(OnoraEngine* engine, OnoraEntityId id,
                                        const OnoraMeshProps* props) {
    if (engine == nullptr || props == nullptr || id == ONORA_ENTITY_NULL) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    const auto entity = unpack_entity_id(id);
    auto* mesh = engine->runtime->world().tryGet<onora::MeshComponent>(entity);
    if (mesh == nullptr) {
        return ONORA_STATUS_OUT_OF_RANGE;
    }
    mesh->visible = props->visible != 0;
    mesh->castShadows = props->cast_shadows != 0;
    engine->runtime->syncEntity(entity);
    ++engine->state_generation;
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_remove_mesh(OnoraEngine* engine, OnoraEntityId id) {
    if (engine == nullptr || id == ONORA_ENTITY_NULL) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    auto& world = engine->runtime->world();
    const auto entity = unpack_entity_id(id);
    auto* mesh = world.tryGet<onora::MeshComponent>(entity);
    if (mesh == nullptr) {
        return ONORA_STATUS_OUT_OF_RANGE;
    }
    for (const auto& inst : mesh->instances) {
        engine->runtime->scene().despawn(inst.handle);
    }
    world.remove<onora::MeshComponent>(entity);
    ++engine->state_generation;
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_get_physics(const OnoraEngine* engine, OnoraEntityId id,
                                     OnoraPhysicsProps* out_props) {
    if (engine == nullptr || out_props == nullptr || id == ONORA_ENTITY_NULL) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread_const(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    const auto& world = engine->runtime->world();
    const auto entity = unpack_entity_id(id);
    if (!world.valid(entity)) {
        return ONORA_STATUS_OUT_OF_RANGE;
    }
    std::memset(out_props, 0, sizeof(*out_props));
    out_props->half_extents = {0.5F, 0.5F, 0.5F};
    out_props->radius = 0.5F;
    out_props->half_height = 0.5F;
    out_props->mass = 1.0F;
    out_props->restitution = 0.25F;
    out_props->friction = 0.6F;
    if (const auto* rb = world.tryGet<onora::RigidBodyComponent>(entity)) {
        out_props->motion = static_cast<uint8_t>(rb->motion);
        out_props->mass = rb->mass;
        out_props->restitution = rb->restitution;
        out_props->friction = rb->friction;
        out_props->lock_rot_x = rb->lockRotationX ? 1 : 0;
        out_props->lock_rot_y = rb->lockRotationY ? 1 : 0;
        out_props->lock_rot_z = rb->lockRotationZ ? 1 : 0;
    }
    if (const auto* col = world.tryGet<onora::ColliderComponent>(entity)) {
        out_props->collider_shape = static_cast<uint8_t>(col->shape);
        out_props->half_extents = {col->halfExtents.x, col->halfExtents.y, col->halfExtents.z};
        out_props->offset = {col->offset.x, col->offset.y, col->offset.z};
        out_props->radius = col->radius;
        out_props->half_height = col->halfHeight;
        out_props->is_trigger = col->isTrigger ? 1 : 0;
    }
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_set_physics(OnoraEngine* engine, OnoraEntityId id,
                                     const OnoraPhysicsProps* props) {
    if (engine == nullptr || props == nullptr || id == ONORA_ENTITY_NULL) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    auto& world = engine->runtime->world();
    const auto entity = unpack_entity_id(id);
    if (!world.valid(entity)) {
        return ONORA_STATUS_OUT_OF_RANGE;
    }
    const auto motion = static_cast<onora::BodyMotion>(std::min<uint8_t>(props->motion, 3));
    if (motion == onora::BodyMotion::None) {
        world.remove<onora::RigidBodyComponent>(entity);
        world.remove<onora::ColliderComponent>(entity);
    } else {
        auto& rb = world.emplaceOrReplace<onora::RigidBodyComponent>(entity);
        rb.motion = motion;
        rb.mass = std::max(props->mass, 0.01F);
        rb.restitution = std::clamp(props->restitution, 0.0F, 1.0F);
        rb.friction = std::clamp(props->friction, 0.0F, 2.0F);
        rb.lockRotationX = props->lock_rot_x != 0;
        rb.lockRotationY = props->lock_rot_y != 0;
        rb.lockRotationZ = props->lock_rot_z != 0;
        auto& col = world.emplaceOrReplace<onora::ColliderComponent>(entity);
        col.shape = static_cast<onora::ColliderShape>(std::min<uint8_t>(props->collider_shape, 4));
        col.halfExtents = {props->half_extents.x, props->half_extents.y, props->half_extents.z};
        col.offset = {props->offset.x, props->offset.y, props->offset.z};
        col.radius = std::max(props->radius, 0.01F);
        col.halfHeight = std::max(props->half_height, 0.01F);
        col.isTrigger = props->is_trigger != 0;
    }
    ++engine->state_generation;
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_get_animation(const OnoraEngine* engine, OnoraEntityId id,
                                       OnoraAnimationProps* out_props) {
    if (engine == nullptr || out_props == nullptr || id == ONORA_ENTITY_NULL) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread_const(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    const auto* anim = engine->runtime->world().tryGet<onora::AnimationComponent>(unpack_entity_id(id));
    if (anim == nullptr) {
        return ONORA_STATUS_OUT_OF_RANGE;
    }
    std::memset(out_props, 0, sizeof(*out_props));
    std::memcpy(out_props->clip, anim->clip.data(), std::min(anim->clip.size(), sizeof(out_props->clip) - 1));
    std::memcpy(out_props->blend_clip, anim->blendClip.data(),
                std::min(anim->blendClip.size(), sizeof(out_props->blend_clip) - 1));
    out_props->mode = static_cast<uint8_t>(anim->mode);
    out_props->state = static_cast<uint8_t>(anim->state);
    out_props->speed = anim->speed;
    out_props->blend_weight = anim->blendWeight;
    out_props->root_motion = anim->rootMotion;
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_set_animation(OnoraEngine* engine, OnoraEntityId id,
                                       const OnoraAnimationProps* props) {
    if (engine == nullptr || props == nullptr || id == ONORA_ENTITY_NULL) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    auto& world = engine->runtime->world();
    const auto entity = unpack_entity_id(id);
    if (!world.valid(entity)) {
        return ONORA_STATUS_OUT_OF_RANGE;
    }
    auto& anim = world.emplaceOrReplace<onora::AnimationComponent>(entity);
    anim.clip = std::string(props->clip, strnlen(props->clip, sizeof(props->clip)));
    anim.blendClip = std::string(props->blend_clip, strnlen(props->blend_clip, sizeof(props->blend_clip)));
    anim.mode = static_cast<onora::AnimationMode>(std::min<uint8_t>(props->mode, 2));
    anim.state = static_cast<onora::AnimationState>(std::min<uint8_t>(props->state, 2));
    anim.speed = std::clamp(props->speed, -4.0F, 4.0F);
    anim.blendWeight = std::clamp(props->blend_weight, 0.0F, 1.0F);
    anim.rootMotion = std::clamp(props->root_motion, 0.0F, 1.0F);
    anim.dirty = true;
    engine->runtime->syncEntity(entity);
    ++engine->state_generation;
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_remove_animation(OnoraEngine* engine, OnoraEntityId id) {
    if (engine == nullptr || id == ONORA_ENTITY_NULL) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    auto& world = engine->runtime->world();
    const auto entity = unpack_entity_id(id);
    if (!world.valid(entity)) {
        return ONORA_STATUS_OUT_OF_RANGE;
    }
    world.remove<onora::AnimationComponent>(entity);
    ++engine->state_generation;
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_get_fog_volume(const OnoraEngine* engine, OnoraEntityId id,
                                        OnoraFogVolumeProps* out_props) {
    if (engine == nullptr || out_props == nullptr || id == ONORA_ENTITY_NULL) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread_const(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    const auto* fv = engine->runtime->world().tryGet<onora::FogVolumeComponent>(unpack_entity_id(id));
    if (fv == nullptr) {
        return ONORA_STATUS_OUT_OF_RANGE;
    }
    out_props->color = {fv->color.x, fv->color.y, fv->color.z};
    out_props->density = fv->density;
    out_props->emission = {fv->emission.x, fv->emission.y, fv->emission.z};
    out_props->anisotropy = fv->anisotropy;
    out_props->edge_falloff = fv->edgeFalloff;
    out_props->blend = fv->blend;
    out_props->shape = static_cast<uint8_t>(fv->shape);
    out_props->additive = fv->additive ? 1 : 0;
    out_props->use_height_falloff = fv->useHeightFalloff ? 1 : 0;
    out_props->use_noise = fv->useNoise ? 1 : 0;
    out_props->base_height = fv->baseHeight;
    out_props->height_falloff = fv->heightFalloff;
    out_props->noise_strength = fv->noiseStrength;
    out_props->noise_scale = fv->noiseScale;
    out_props->noise_speed = {fv->noiseSpeed.x, fv->noiseSpeed.y, fv->noiseSpeed.z};
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_set_fog_volume(OnoraEngine* engine, OnoraEntityId id,
                                        const OnoraFogVolumeProps* props) {
    if (engine == nullptr || props == nullptr || id == ONORA_ENTITY_NULL) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    const auto entity = unpack_entity_id(id);
    auto* fv = engine->runtime->world().tryGet<onora::FogVolumeComponent>(entity);
    if (fv == nullptr) {
        return ONORA_STATUS_OUT_OF_RANGE;
    }
    fv->color = {props->color.x, props->color.y, props->color.z};
    fv->density = std::clamp(props->density, 0.0F, 5.0F);
    fv->emission = {props->emission.x, props->emission.y, props->emission.z};
    fv->anisotropy = std::clamp(props->anisotropy, -0.95F, 0.95F);
    fv->edgeFalloff = std::clamp(props->edge_falloff, 0.01F, 1.0F);
    fv->blend = std::clamp(props->blend, 0.0F, 1.0F);
    fv->shape = static_cast<onora::FogVolumeShape>(std::min<uint8_t>(props->shape, 2));
    fv->additive = props->additive != 0;
    fv->useHeightFalloff = props->use_height_falloff != 0;
    fv->useNoise = props->use_noise != 0;
    fv->baseHeight = props->base_height;
    fv->heightFalloff = std::max(props->height_falloff, 0.0F);
    fv->noiseStrength = std::clamp(props->noise_strength, 0.0F, 1.0F);
    fv->noiseScale = std::max(props->noise_scale, 0.05F);
    fv->noiseSpeed = {props->noise_speed.x, props->noise_speed.y, props->noise_speed.z};
    engine->runtime->syncFogVolume(entity);
    ++engine->state_generation;
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_add_fog_volume(OnoraEngine* engine, const char* name,
                                        OnoraVec3 position, OnoraEntityId* out_id) {
    if (engine == nullptr || out_id == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    try {
        onora::SceneFogVolume vol{};
        vol.name = (name != nullptr && name[0] != '\0') ? name : "Fog Volume";
        vol.position = {position.x, position.y, position.z};
        const auto spawned = engine->runtime->addFogVolume(vol);
        *out_id = pack_entity_id(spawned);
        ++engine->state_generation;
        return ONORA_STATUS_OK;
    } catch (const std::exception& e) {
        set_error(engine, e.what());
        return ONORA_STATUS_ENGINE_ERROR;
    }
}

OnoraStatus onora_engine_get_camera(const OnoraEngine* engine, OnoraEntityId id,
                                    OnoraCameraProps* out_props) {
    if (engine == nullptr || out_props == nullptr || id == ONORA_ENTITY_NULL) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread_const(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    const auto& world = engine->runtime->world();
    const auto entity = unpack_entity_id(id);
    const auto* xf = world.tryGet<onora::TransformComponent>(entity);
    const auto* cc = world.tryGet<onora::CameraComponent>(entity);
    if (xf == nullptr || cc == nullptr) {
        return ONORA_STATUS_OUT_OF_RANGE;
    }
    out_props->position = {xf->position.x, xf->position.y, xf->position.z};
    out_props->rotation_deg = {xf->rotationDeg.x, xf->rotationDeg.y, xf->rotationDeg.z};
    out_props->fov_deg = cc->fovDeg;
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_set_camera(OnoraEngine* engine, OnoraEntityId id,
                                    const OnoraCameraProps* props) {
    if (engine == nullptr || props == nullptr || id == ONORA_ENTITY_NULL) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    auto& world = engine->runtime->world();
    const auto entity = unpack_entity_id(id);
    auto* xf = world.tryGet<onora::TransformComponent>(entity);
    auto* cc = world.tryGet<onora::CameraComponent>(entity);
    if (xf == nullptr || cc == nullptr) {
        return ONORA_STATUS_OUT_OF_RANGE;
    }
    xf->position = {props->position.x, props->position.y, props->position.z};
    xf->rotationDeg = {props->rotation_deg.x, props->rotation_deg.y, props->rotation_deg.z};
    cc->fovDeg = std::clamp(props->fov_deg, 25.0F, 110.0F);
    ++engine->state_generation;
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_match_camera_to_preview(OnoraEngine* engine, OnoraEntityId id) {
    if (engine == nullptr || id == ONORA_ENTITY_NULL) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    auto& world = engine->runtime->world();
    const auto entity = unpack_entity_id(id);
    auto* xf = world.tryGet<onora::TransformComponent>(entity);
    auto* cc = world.tryGet<onora::CameraComponent>(entity);
    if (xf == nullptr || cc == nullptr) {
        return ONORA_STATUS_OUT_OF_RANGE;
    }
    const auto pose = engine->runtime->view().camera().pose();
    xf->position = pose.position;
    xf->rotationDeg = {glm::degrees(pose.pitch), glm::degrees(pose.yaw), 0.0F};
    cc->fovDeg = glm::degrees(engine->runtime->view().camera().fovY);
    ++engine->state_generation;
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_snap_preview_to_camera(OnoraEngine* engine, OnoraEntityId id) {
    if (engine == nullptr || id == ONORA_ENTITY_NULL) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    const auto& world = engine->runtime->world();
    const auto entity = unpack_entity_id(id);
    const auto* xf = world.tryGet<onora::TransformComponent>(entity);
    const auto* cc = world.tryGet<onora::CameraComponent>(entity);
    if (xf == nullptr || cc == nullptr) {
        return ONORA_STATUS_OUT_OF_RANGE;
    }
    engine->runtime->view().camera().setPose({
        .position = xf->position,
        .yaw = glm::radians(xf->rotationDeg.y),
        .pitch = glm::radians(xf->rotationDeg.x),
    });
    engine->runtime->view().camera().fovY = glm::radians(cc->fovDeg);
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_preview_camera_orbit(OnoraEngine* engine, float dx_deg, float dy_deg) {
    if (engine == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    auto& cam = engine->runtime->view().camera();
    auto pose = cam.pose();
    pose.yaw += glm::radians(dx_deg);
    pose.pitch = std::clamp(pose.pitch + glm::radians(dy_deg), -1.52F, 1.52F);
    cam.setPose(pose);
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_preview_camera_pan(OnoraEngine* engine, float dx, float dy) {
    if (engine == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    auto& cam = engine->runtime->view().camera();
    auto pose = cam.pose();
    const glm::vec3 forward{
        std::cos(pose.pitch) * std::cos(pose.yaw),
        std::sin(pose.pitch),
        std::cos(pose.pitch) * std::sin(pose.yaw),
    };
    const glm::vec3 right = glm::normalize(glm::cross(forward, glm::vec3{0.0F, 1.0F, 0.0F}));
    const glm::vec3 up = glm::normalize(glm::cross(right, forward));
    pose.position += (-right * dx) + (up * dy);
    cam.setPose(pose);
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_preview_camera_zoom(OnoraEngine* engine, float delta) {
    if (engine == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    auto& cam = engine->runtime->view().camera();
    auto pose = cam.pose();
    const glm::vec3 forward{
        std::cos(pose.pitch) * std::cos(pose.yaw),
        std::sin(pose.pitch),
        std::cos(pose.pitch) * std::sin(pose.yaw),
    };
    pose.position += forward * delta;
    cam.setPose(pose);
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_preview_camera_forward(const OnoraEngine* engine, float distance,
                                                OnoraVec3* out_pos) {
    if (engine == nullptr || out_pos == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread_const(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    const auto pose = engine->runtime->view().camera().pose();
    const glm::vec3 forward{
        std::cos(pose.pitch) * std::cos(pose.yaw),
        std::sin(pose.pitch),
        std::cos(pose.pitch) * std::sin(pose.yaw),
    };
    const glm::vec3 pos = pose.position + forward * distance;
    *out_pos = {pos.x, pos.y, pos.z};
    return ONORA_STATUS_OK;
}

OnoraStatus onora_engine_spawn_preset(OnoraEngine* engine, uint32_t preset_kind,
                                      OnoraVec3 position, OnoraEntityId* out_id) {
    if (engine == nullptr || out_id == nullptr) {
        return ONORA_STATUS_INVALID_ARGUMENT;
    }
    if (!check_thread(engine)) {
        return ONORA_STATUS_WRONG_THREAD;
    }
    try {
        auto& world = engine->runtime->world();
        const size_t ent_count = world.aliveCount();
        const glm::vec3 pos{position.x, position.y, position.z};
        onora::SceneEntity ent{};
        ent.position = pos;
        onora::Entity spawned = onora::Entity::null();
        switch (preset_kind) {
            case 0:
                ent.name = "Cube " + std::to_string(ent_count);
                ent.asset = "assets/cube.gltf";
                ent.motion = onora::BodyMotion::Dynamic;
                spawned = engine->runtime->spawnEntity(ent);
                break;
            case 1:
                ent.name = "Platform " + std::to_string(ent_count);
                ent.asset = "assets/cube.gltf";
                ent.scale = {3.0F, 0.35F, 3.0F};
                ent.motion = onora::BodyMotion::Static;
                spawned = engine->runtime->spawnEntity(ent);
                break;
            case 2:
                ent.name = "Ramp " + std::to_string(ent_count);
                ent.asset = "assets/cube.gltf";
                ent.rotationDeg = {-20.0F, 0.0F, 0.0F};
                ent.scale = {2.5F, 0.25F, 4.0F};
                ent.motion = onora::BodyMotion::Static;
                spawned = engine->runtime->spawnEntity(ent);
                break;
            case 3:
                ent.name = "Trigger " + std::to_string(ent_count);
                ent.scale = {2.0F, 2.0F, 2.0F};
                ent.visible = false;
                ent.castShadows = false;
                ent.motion = onora::BodyMotion::Static;
                ent.isTrigger = true;
                spawned = engine->runtime->spawnEntity(ent);
                break;
            case 4:
                ent.name = "Sphere " + std::to_string(ent_count);
                ent.asset = "assets/cube.gltf";
                ent.motion = onora::BodyMotion::Dynamic;
                ent.colliderShape = onora::ColliderShape::Sphere;
                spawned = engine->runtime->spawnEntity(ent);
                break;
            case 5:
                ent.name = "Capsule " + std::to_string(ent_count);
                ent.asset = "assets/cube.gltf";
                ent.scale = {0.7F, 1.2F, 0.7F};
                ent.motion = onora::BodyMotion::Dynamic;
                ent.colliderShape = onora::ColliderShape::Capsule;
                ent.colliderRadius = 0.45F;
                ent.colliderHalfHeight = 0.30F;
                ent.lockRotationX = true;
                ent.lockRotationZ = true;
                spawned = engine->runtime->spawnEntity(ent);
                break;
            case 6: {
                ent.name = "Empty " + std::to_string(ent_count);
                spawned = world.create();
                world.emplace<onora::NameComponent>(spawned, onora::NameComponent{.name = ent.name});
                auto& xf = world.emplace<onora::TransformComponent>(
                    spawned, onora::TransformComponent{.position = ent.position});
                xf.worldMatrix = xf.localMatrix();
                break;
            }
            default:
                return ONORA_STATUS_INVALID_ARGUMENT;
        }
        *out_id = pack_entity_id(spawned);
        ++engine->state_generation;
        return ONORA_STATUS_OK;
    } catch (const std::exception& e) {
        set_error(engine, e.what());
        return ONORA_STATUS_ENGINE_ERROR;
    }
}

}
