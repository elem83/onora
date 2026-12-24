#include "runtime/application.hpp"

#include <chrono>
#include <cstdlib>

#include <GLFW/glfw3.h>
#include <algorithm>
#include "gfx/api/presenter.hpp"
#include "gfx/backend/vulkan/context_vulkan.hpp"
#include "gfx/backend/vulkan/device_creation.hpp"
#include "gfx/backend/vulkan/command_encoder_vulkan.hpp"
#include "gfx/backend/vulkan/mapping.hpp"
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#include <print>
#include <string_view>
#include <vector>

using vkw::chk;

#if defined(BLUTMOND_BACKEND_METAL)
extern "C" void* onoraMetalCreateDevice(void** queueOut);
extern "C" void onoraMetalRelease(void* object);

namespace gfx::backend::metal {
auto makeAdoptedMetal(void* device, void* queue) -> std::shared_ptr<void>;
}
#endif

namespace onora {

namespace {

[[noreturn]] void fatal(const std::string_view msg) {
    std::println(stderr, "onora: {}", msg);
    std::exit(1);
}

void imguiCheckVk(const VkResult err) {
    if (err != VK_SUCCESS) {
        std::println(stderr, "imgui Vulkan error: {}", static_cast<int>(err));
        std::abort();
    }
}

void transitionImage(gfx::CommandEncoder& cmd, const gfx::Image& image, const gfx::ImageState oldLayout,
                     const gfx::ImageState newLayout, const gfx::Stage srcStage, const gfx::Access srcAccess,
                     const gfx::Stage dstStage, const gfx::Access dstAccess) {
    cmd.pipelineBarriers({},
                         std::array{gfx::ImageBarrier{.image = &image,
                                            .range = {.aspect = gfx::Aspect::Color,
                                                      .mipLevelCount = 1,
                                                      .layerCount = 1},
                                            .srcStage = srcStage,
                                            .srcAccess = srcAccess,
                                            .dstStage = dstStage,
                                            .dstAccess = dstAccess,
                                            .oldState = oldLayout,
                                            .newState = newLayout}},
                         {});
}

struct HostVulkan {
    std::unique_ptr<vkw::GlfwGuard> glfw;
    vkw::Window window;
    vkw::Instance instance;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    uint32_t queueFamily = 0;
    vkw::Device device;
    VkQueue queue = VK_NULL_HANDLE;
    bool framebufferResized = false;
};

void framebufferSizeCallback(GLFWwindow* window, int /*w*/, int /*h*/) {
    auto* host = static_cast<HostVulkan*>(glfwGetWindowUserPointer(window));
    if (host != nullptr) {
        host->framebufferResized = true;
    }
}

auto createHostVulkan(const ApplicationConfig& config) -> HostVulkan {
    HostVulkan host;
    const bool needSwapchain = !config.headless;

    std::vector<const char*> instanceExts;
    if (needSwapchain) {
        if (glfwInit() == GLFW_FALSE) {
            fatal("glfwInit failed");
        }
        host.glfw = std::make_unique<vkw::GlfwGuard>();

        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);
        int winW = static_cast<int>(config.extent.width);
        int winH = static_cast<int>(config.extent.height);
        if (config.mode == AppMode::Editor) {
            glfwWindowHint(GLFW_MAXIMIZED, GLFW_TRUE);
            if (GLFWmonitor* monitor = glfwGetPrimaryMonitor(); monitor != nullptr) {
                int wx = 0;
                int wy = 0;
                int ww = 0;
                int wh = 0;
                glfwGetMonitorWorkarea(monitor, &wx, &wy, &ww, &wh);
                if (ww > 0 && wh > 0) {
                    winW = ww;
                    winH = wh;
                }
            }
        }
        host.window = vkw::Window{glfwCreateWindow(winW, winH, config.title.c_str(), nullptr, nullptr)};
        if (!host.window) {
            fatal("glfwCreateWindow failed");
        }
        glfwSetWindowUserPointer(host.window.get(), &host);
        glfwSetFramebufferSizeCallback(host.window.get(), framebufferSizeCallback);
    }

    chk(volkInitialize() == VK_SUCCESS);
    if (const uint32_t apiVer = volkGetInstanceVersion(); apiVer < VK_API_VERSION_1_3) {
        fatal("Vulkan 1.3 required");
    }

    if (needSwapchain) {
        uint32_t glfwExtCount = 0;
        const char** glfwExts = glfwGetRequiredInstanceExtensions(&glfwExtCount);
        if (glfwExts == nullptr) {
            fatal("glfwGetRequiredInstanceExtensions returned null");
        }
        instanceExts.assign(glfwExts, glfwExts + glfwExtCount);
    } else {
        instanceExts.push_back(VK_KHR_SURFACE_EXTENSION_NAME);
    }

    std::vector<const char*> layers;
#ifdef BLUTMOND_VALIDATION
    constexpr const char* kValidationLayer = "VK_LAYER_KHRONOS_validation";
    uint32_t layerCount = 0;
    chk(vkEnumerateInstanceLayerProperties(&layerCount, nullptr));
    std::vector<VkLayerProperties> availableLayers(layerCount);
    chk(vkEnumerateInstanceLayerProperties(&layerCount, availableLayers.data()));
    const bool hasValidation = std::ranges::any_of(availableLayers, [](const VkLayerProperties& p) {
        return std::string_view{&p.layerName[0]} == kValidationLayer;
    });
    if (hasValidation) {
        layers.push_back(kValidationLayer);
        instanceExts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }
#endif

    const VkApplicationInfo appInfo{
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = config.title.c_str(),
        .applicationVersion = VK_MAKE_VERSION(0, 1, 0),
        .pEngineName = "Onora",
        .engineVersion = VK_MAKE_VERSION(0, 1, 0),
        .apiVersion = VK_API_VERSION_1_3,
    };
    const VkInstanceCreateInfo instanceCI{
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &appInfo,
        .enabledLayerCount = static_cast<uint32_t>(layers.size()),
        .ppEnabledLayerNames = layers.data(),
        .enabledExtensionCount = static_cast<uint32_t>(instanceExts.size()),
        .ppEnabledExtensionNames = instanceExts.data(),
    };
    host.instance = vkw::create<vkw::Instance>(instanceCI, vkCreateInstance);
    volkLoadInstance(host.instance.get());

    uint32_t devCount = 0;
    chk(vkEnumeratePhysicalDevices(host.instance.get(), &devCount, nullptr));
    std::vector<VkPhysicalDevice> devices(devCount);
    chk(vkEnumeratePhysicalDevices(host.instance.get(), &devCount, devices.data()));

    int64_t chosenFamily = -1;
    VkPhysicalDevice chosen = VK_NULL_HANDLE;
    bool chosenDiscrete = false;
    for (VkPhysicalDevice d : devices) {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(d, &props);
        if (props.apiVersion < VK_API_VERSION_1_3) {
            continue;
        }
        const int64_t family = gfx::findQueueFamily(host.instance.get(), d, needSwapchain);
        if (family < 0 || !gfx::checkFeatures(d, needSwapchain).empty()) {
            continue;
        }
        const bool discrete = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
        if (chosen == VK_NULL_HANDLE || (discrete && !chosenDiscrete)) {
            chosen = d;
            chosenFamily = family;
            chosenDiscrete = discrete;
        }
    }
    if (chosen == VK_NULL_HANDLE) {
        fatal("no Vulkan 1.3 GPU supporting blutmond features found");
    }

    host.phys = chosen;
    host.queueFamily = static_cast<uint32_t>(chosenFamily);

    const gfx::DeviceCaps caps = gfx::queryDeviceCaps(host.phys, needSwapchain);
    gfx::EnabledDevice created = gfx::createDeviceFromCaps(host.phys, host.queueFamily, caps, needSwapchain);
    host.device = std::move(created.device);
    volkLoadDevice(host.device.get());
    vkGetDeviceQueue(host.device.get(), host.queueFamily, 0, &host.queue);
    if (host.queue == VK_NULL_HANDLE) {
        fatal("vkGetDeviceQueue returned null");
    }
    return host;
}

auto initialFbExtent(GLFWwindow* window, const gfx::Extent2D fallback) -> gfx::Extent2D {
    if (window == nullptr) {
        return fallback;
    }
    int w = 0;
    int h = 0;
    glfwGetFramebufferSize(window, &w, &h);
    return {.width = static_cast<uint32_t>(std::max(w, 1)), .height = static_cast<uint32_t>(std::max(h, 1))};
}

struct ImGuiGuard {
    bool initialized = false;
    bool hasGlfw = false;

    ImGuiGuard() = default;
    ImGuiGuard(const ImGuiGuard&) = delete;
    auto operator=(const ImGuiGuard&) -> ImGuiGuard& = delete;
    ImGuiGuard(ImGuiGuard&&) = delete;
    auto operator=(ImGuiGuard&&) -> ImGuiGuard& = delete;
    ~ImGuiGuard() {
        if (initialized) {
#ifdef BLUTMOND_BACKEND_VULKAN
            ImGui_ImplVulkan_Shutdown();
#endif
            if (hasGlfw) {
                ImGui_ImplGlfw_Shutdown();
            }
            ImGui::DestroyContext();
            initialized = false;
        }
    }
};

}  // namespace

#ifdef BLUTMOND_BACKEND_VULKAN
struct Application::EditorHostState {
    HostVulkan host;
    std::unique_ptr<Runtime> runtime;
    std::unique_ptr<Swapchain> swapchain;
    blutmond::Image offscreenTarget;
    gfx::Extent2D offscreenExtent{};
    FrameRing frames;
    std::array<blutmond::Image, kFramesInFlight> panelImages;
    std::array<VkDescriptorSet, kFramesInFlight> panelDescriptors{};
    uint32_t activePanelSlot = 0;
    ImGuiGuard imgui;
    bool hasRenderedPanel = false;

    EditorHostState(const ApplicationConfig& config, const gfx::Extent2D panelExtent)
        : host(createHostVulkan(config)),
          runtime(std::make_unique<Runtime>(RuntimeConfig{
              .title = config.title,
              .initialScene = config.initialScene,
              .extent = panelExtent,
              .validationLayers = config.validationLayers,
              .headless = true,
              .taa = config.taa,
              .adoptedContext =
                  blutmond::ContextConfig{
                      .validationStrict = config.validationLayers,
                      .headless = true,
                      .needSwapchain = false,
                      .adopted = gfx::makeAdopted(host.instance.get(), host.phys, host.device.get(), host.queue,
                                                   host.queueFamily),
                  },
          })),
          offscreenExtent(initialFbExtent(host.window.get(), config.extent)),
          frames(runtime->context()) {
        if (!config.headless) {
            swapchain = std::make_unique<Swapchain>(runtime->context(), host.window.get(), offscreenExtent.width,
                                                    offscreenExtent.height);
        } else {
            offscreenTarget = blutmond::createImage(
                runtime->context(),
                blutmond::ImageDesc{
                    .format = blutmond::kLdrFormat,
                    .extent = {.width = offscreenExtent.width, .height = offscreenExtent.height, .depth = 1},
                    .usage = gfx::ImageUsage::ColorAttachment | gfx::ImageUsage::TransferSrc,
                });
        }
        frames.setBindless(&runtime->bindless());
        initImGui(config.headless);
        createPanelImages(panelExtent);
    }

    ~EditorHostState() {
        if (host.device) {
            chk(vkDeviceWaitIdle(host.device.get()));
        }
        if (imgui.initialized) {
            for (VkDescriptorSet& desc : panelDescriptors) {
                if (desc != VK_NULL_HANDLE) {
                    ImGui_ImplVulkan_RemoveTexture(desc);
                    desc = VK_NULL_HANDLE;
                }
            }
        }
    }

    EditorHostState(const EditorHostState&) = delete;
    auto operator=(const EditorHostState&) -> EditorHostState& = delete;
    EditorHostState(EditorHostState&&) = delete;
    auto operator=(EditorHostState&&) -> EditorHostState& = delete;

    auto targetFormat() const -> gfx::Format {
        return swapchain ? swapchain->format() : blutmond::kLdrFormat;
    }

    void recreateSwapchain() {
        if (!swapchain) {
            return;
        }
        int w = 0;
        int h = 0;
        glfwGetFramebufferSize(host.window.get(), &w, &h);
        while ((w == 0 || h == 0) && glfwWindowShouldClose(host.window.get()) == GLFW_FALSE) {
            glfwWaitEvents();
            glfwGetFramebufferSize(host.window.get(), &w, &h);
        }
        if (w == 0 || h == 0) {
            return;
        }
        chk(vkDeviceWaitIdle(host.device.get()));
        swapchain->recreate(static_cast<uint32_t>(w), static_cast<uint32_t>(h));
        host.framebufferResized = false;
    }

    void initImGui(const bool headless) {
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        imgui.initialized = true;
        imgui.hasGlfw = !headless;

        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        if (headless) {
            io.IniFilename = nullptr;
            io.DisplaySize =
                ImVec2{static_cast<float>(offscreenExtent.width), static_cast<float>(offscreenExtent.height)};
        }

        const auto loader = [](const char* name, void* user) {
            return vkGetInstanceProcAddr(static_cast<VkInstance>(user), name);
        };
        if (!ImGui_ImplVulkan_LoadFunctions(VK_API_VERSION_1_3, loader, host.instance.get())) {
            fatal("ImGui_ImplVulkan_LoadFunctions failed");
        }
        if (!headless && !ImGui_ImplGlfw_InitForVulkan(host.window.get(), true)) {
            fatal("ImGui_ImplGlfw_InitForVulkan failed");
        }

        const VkFormat colorFormat = gfx::backend::vulkan::toVkFormat(targetFormat());
        const VkPipelineRenderingCreateInfoKHR rendering{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR,
            .colorAttachmentCount = 1,
            .pColorAttachmentFormats = &colorFormat,
        };

        ImGui_ImplVulkan_InitInfo init{};
        init.ApiVersion = VK_API_VERSION_1_3;
        init.Instance = host.instance.get();
        init.PhysicalDevice = host.phys;
        init.Device = host.device.get();
        init.QueueFamily = host.queueFamily;
        init.Queue = host.queue;
        init.DescriptorPoolSize = 32;
        init.MinImageCount = 2;
        init.ImageCount = swapchain ? static_cast<uint32_t>(std::max<size_t>(2U, swapchain->images().size())) : 2U;
        init.UseDynamicRendering = true;
        init.PipelineInfoMain.PipelineRenderingCreateInfo = rendering;
        init.CheckVkResultFn = imguiCheckVk;
        if (!ImGui_ImplVulkan_Init(&init)) {
            fatal("ImGui_ImplVulkan_Init failed");
        }
    }

    void createPanelImages(const gfx::Extent2D extent) {
        for (size_t i = 0; i < panelImages.size(); ++i) {
            if (panelDescriptors[i] != VK_NULL_HANDLE) {
                ImGui_ImplVulkan_RemoveTexture(panelDescriptors[i]);
                panelDescriptors[i] = VK_NULL_HANDLE;
            }
            panelImages[i] = blutmond::createImage(
                runtime->context(),
                blutmond::ImageDesc{
                    .format = blutmond::kLdrFormat,
                    .extent = {.width = extent.width, .height = extent.height, .depth = 1},
                    .usage = gfx::ImageUsage::Sampled | gfx::ImageUsage::TransferDst | gfx::ImageUsage::TransferSrc,
                });
            panelDescriptors[i] =
                ImGui_ImplVulkan_AddTexture(gfx::backend::vulkan::vkImageView(panelImages[i].view),
                                            gfx::backend::vulkan::toVkImageState(gfx::ImageState::ShaderReadOnly));
        }
        activePanelSlot = 0;
        hasRenderedPanel = false;
    }
};
#elif defined(BLUTMOND_BACKEND_METAL)
struct Application::EditorHostState {
    struct CpuVertex {
        float x = 0.0F;
        float y = 0.0F;
        float u = 0.0F;
        float v = 0.0F;
        uint32_t color = 0;
    };
    static_assert(sizeof(CpuVertex) == 20);

    struct CpuPush {
        uint32_t vertsSlot = 0;
        uint32_t vertsElem = 0;
        float scaleX = 1.0F;
        float scaleY = 1.0F;
        float translateX = 0.0F;
        float translateY = 0.0F;
        uint32_t texSlot = 0;
        uint32_t samplerSlot = 0;
    };
    static_assert(sizeof(CpuPush) == 32);

    struct DrawRange {
        uint32_t base = 0;
        uint32_t count = 0;
        uint32_t texSlot = 0;
        ImVec4 clip{0.0F, 0.0F, 0.0F, 0.0F};
    };

    struct MetalParts {
        void* device = nullptr;
        void* queue = nullptr;
        GLFWwindow* window = nullptr;
        bool glfwInited = false;
    };

    static constexpr uint32_t kMaxSoupVerts = 1U << 18U;

    static auto createParts(const ApplicationConfig& config) -> MetalParts {
        MetalParts parts;
        parts.device = onoraMetalCreateDevice(&parts.queue);
        if (parts.device == nullptr) {
            fatal("failed to create Metal device");
        }
        if (!config.headless) {
            if (glfwInit() == GLFW_FALSE) {
                fatal("glfwInit failed");
            }
            parts.glfwInited = true;
            glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
            glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);
            int winW = static_cast<int>(config.extent.width);
            int winH = static_cast<int>(config.extent.height);
            glfwWindowHint(GLFW_MAXIMIZED, GLFW_TRUE);
            if (GLFWmonitor* monitor = glfwGetPrimaryMonitor(); monitor != nullptr) {
                int wx = 0;
                int wy = 0;
                int ww = 0;
                int wh = 0;
                glfwGetMonitorWorkarea(monitor, &wx, &wy, &ww, &wh);
                if (ww > 0 && wh > 0) {
                    winW = ww;
                    winH = wh;
                }
            }
            parts.window = glfwCreateWindow(winW, winH, config.title.c_str(), nullptr, nullptr);
            if (parts.window == nullptr) {
                fatal("glfwCreateWindow failed");
            }
        }
        return parts;
    }

    static auto fontTexKey() -> ImTextureID {
        return static_cast<ImTextureID>(0xF017U);
    }

    static auto panelTexKey(const uint32_t slot) -> ImTextureID {
        return static_cast<ImTextureID>(0x9A00U + slot);
    }

    MetalParts parts;
    std::unique_ptr<Runtime> runtime;
    std::unique_ptr<Swapchain> swapchain;
    blutmond::Image offscreenTarget;
    gfx::Extent2D offscreenExtent{};
    std::unique_ptr<FrameRing> frames;
    std::array<blutmond::Image, kFramesInFlight> panelImages;
    std::array<uint32_t, kFramesInFlight> panelSlots{0xFFFFFFFFU, 0xFFFFFFFFU};
    uint32_t activePanelSlot = 0;
    blutmond::Buffer vertexBuffer;
    uint32_t vertexSlot = 0xFFFFFFFFU;
    blutmond::Image fontImage;
    gfx::Sampler fontSampler;
    uint32_t fontSlot = 0;
    uint32_t samplerSlot = 0;
    gfx::Pipeline pipeline;
    ImGuiGuard imgui;
    bool hasRenderedPanel = false;
    std::vector<CpuVertex> soupScratch;
    std::vector<DrawRange> drawRanges;

    EditorHostState(const ApplicationConfig& config, const gfx::Extent2D panelExtent)
        : parts(createParts(config)),
          runtime(std::make_unique<Runtime>(RuntimeConfig{
              .title = config.title,
              .initialScene = config.initialScene,
              .extent = panelExtent,
              .validationLayers = config.validationLayers,
              .headless = true,
              .taa = config.taa,
              .adoptedContext = blutmond::ContextConfig{
                  .validationStrict = config.validationLayers,
                  .headless = true,
                  .needSwapchain = false,
                  .adopted = gfx::backend::metal::makeAdoptedMetal(parts.device, parts.queue),
              },
          })),
          offscreenExtent(initialFbExtent(parts.window, config.extent)) {
        frames = std::make_unique<FrameRing>(runtime->context());
        if (!config.headless) {
            swapchain = std::make_unique<Swapchain>(runtime->context(), parts.window,
                                                    static_cast<uint32_t>(offscreenExtent.width),
                                                    static_cast<uint32_t>(offscreenExtent.height));
        } else {
            offscreenTarget = blutmond::createImage(
                runtime->context(),
                blutmond::ImageDesc{
                    .format = blutmond::kLdrFormat,
                    .extent = {.width = offscreenExtent.width, .height = offscreenExtent.height, .depth = 1},
                    .usage = gfx::ImageUsage::ColorAttachment | gfx::ImageUsage::TransferSrc,
                });
        }
        frames->setBindless(&runtime->bindless());
        initImGui(config.headless);
        createPanelImages(panelExtent);
    }

    EditorHostState(const EditorHostState&) = delete;
    auto operator=(const EditorHostState&) -> EditorHostState& = delete;
    EditorHostState(EditorHostState&&) = delete;
    auto operator=(EditorHostState&&) -> EditorHostState& = delete;

    ~EditorHostState() {
        if (runtime) {
            gfx::waitIdle(runtime->context());
            if (imgui.initialized) {
                if (imgui.hasGlfw) {
                    ImGui_ImplGlfw_Shutdown();
                }
                ImGui::DestroyContext();
                imgui.initialized = false;
            }
            frames.reset();
            for (auto& image : panelImages) {
                image = blutmond::Image{};
            }
            swapchain.reset();
            runtime.reset();
        }
        if (parts.window != nullptr) {
            glfwDestroyWindow(parts.window);
            parts.window = nullptr;
        }
        if (parts.glfwInited) {
            glfwTerminate();
            parts.glfwInited = false;
        }
        if (parts.queue != nullptr) {
            onoraMetalRelease(parts.queue);
            parts.queue = nullptr;
        }
        if (parts.device != nullptr) {
            onoraMetalRelease(parts.device);
            parts.device = nullptr;
        }
    }

    auto targetFormat() const -> gfx::Format {
        return swapchain ? swapchain->format() : blutmond::kLdrFormat;
    }

    void recreateSwapchain() {
        if (!swapchain) {
            return;
        }
        int w = 0;
        int h = 0;
        glfwGetFramebufferSize(parts.window, &w, &h);
        while ((w == 0 || h == 0) && glfwWindowShouldClose(parts.window) == GLFW_FALSE) {
            glfwWaitEvents();
            glfwGetFramebufferSize(parts.window, &w, &h);
        }
        if (w == 0 || h == 0) {
            return;
        }
        gfx::waitIdle(runtime->context());
        swapchain->recreate(static_cast<uint32_t>(w), static_cast<uint32_t>(h));
    }

    void initImGui(const bool headless) {
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        imgui.initialized = true;

        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        if (headless) {
            io.IniFilename = nullptr;
            io.DisplaySize =
                ImVec2{static_cast<float>(offscreenExtent.width), static_cast<float>(offscreenExtent.height)};
        }
        if (!headless) {
            if (!ImGui_ImplGlfw_InitForOther(parts.window, true)) {
                fatal("ImGui_ImplGlfw_InitForOther failed");
            }
            imgui.hasGlfw = true;
        }

        fontSampler = gfx::createSampler(runtime->context(),
                                         gfx::SamplerDesc{
                                             .magFilter = gfx::Filter::Linear,
                                             .minFilter = gfx::Filter::Linear,
                                             .mipmapMode = gfx::MipmapMode::Nearest,
                                             .addressU = gfx::AddressMode::ClampToEdge,
                                             .addressV = gfx::AddressMode::ClampToEdge,
                                             .addressW = gfx::AddressMode::ClampToEdge,
                                             .maxLod = 0.0F,
                                         });
        samplerSlot = runtime->bindless().addSampler(fontSampler);

        vertexBuffer = blutmond::createBuffer(runtime->context(), sizeof(CpuVertex) * kMaxSoupVerts,
                                              gfx::BufferUsage::Storage | gfx::BufferUsage::TransferDst,
                                              blutmond::MemKind::Device);
        vertexSlot = runtime->bindless()
                         .addHeapBuffer(::BufferHeapKind::ImguiVertex, vertexBuffer)
                         .value_or(0xFFFFFFFFU);

        const blutmond::BlendDesc blend{
            .enable = true,
            .srcColor = gfx::BlendFactor::SrcAlpha,
            .dstColor = gfx::BlendFactor::OneMinusSrcAlpha,
            .srcAlpha = gfx::BlendFactor::One,
            .dstAlpha = gfx::BlendFactor::OneMinusSrcAlpha,
        };
        pipeline = blutmond::createRasterPipeline(runtime->context(), runtime->bindless(),
                                                  blutmond::loadShader(runtime->context(), "imgui"), "vsMain", "fsMain",
                                                  targetFormat(), gfx::Format::Undefined, false, blend);
    }

    void initFontTexture() {
        ImGuiIO& io = ImGui::GetIO();
        unsigned char* pixels = nullptr;
        int texW = 0;
        int texH = 0;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &texW, &texH);
        fontImage = blutmond::createImage(
            runtime->context(),
            blutmond::ImageDesc{
                .format = gfx::Format::R8G8B8A8Unorm,
                .extent = {.width = static_cast<uint32_t>(texW), .height = static_cast<uint32_t>(texH), .depth = 1},
                .usage = gfx::ImageUsage::Sampled | gfx::ImageUsage::TransferDst,
            });
        runtime->upload().uploadImage2D(
            fontImage,
            std::as_bytes(std::span<const unsigned char>{
                pixels, static_cast<size_t>(texW) * static_cast<size_t>(texH) * 4U}));
        runtime->upload().flush();
        fontSlot = runtime->bindless().addSampled(fontImage.view).value_or(0);
        io.Fonts->SetTexID(fontTexKey());
    }

    void createPanelImages(const gfx::Extent2D extent) {
        for (size_t i = 0; i < panelImages.size(); ++i) {
            if (panelSlots[i] != 0xFFFFFFFFU) {
                runtime->bindless().remove(panelSlots[i]);
                panelSlots[i] = 0xFFFFFFFFU;
            }
            panelImages[i] = blutmond::createImage(
                runtime->context(),
                blutmond::ImageDesc{
                    .format = blutmond::kLdrFormat,
                    .extent = {.width = extent.width, .height = extent.height, .depth = 1},
                    .usage = gfx::ImageUsage::Sampled | gfx::ImageUsage::TransferDst | gfx::ImageUsage::TransferSrc,
                });
            panelSlots[i] = runtime->bindless().addSampled(panelImages[i].view).value_or(0xFFFFFFFFU);
        }
        activePanelSlot = 0;
        hasRenderedPanel = false;
    }

    void uploadDrawData(gfx::CommandEncoder& cmd) {
        drawRanges.clear();
        soupScratch.clear();
        ImDrawData* drawData = ImGui::GetDrawData();
        if (drawData == nullptr) {
            return;
        }
        soupScratch.reserve(std::min<size_t>(static_cast<size_t>(drawData->TotalIdxCount), kMaxSoupVerts));
        bool overflow = false;
        for (int listIndex = 0; listIndex < drawData->CmdListsCount && !overflow; ++listIndex) {
            const ImDrawList* list = drawData->CmdLists[listIndex];
            for (int cmdIndex = 0; cmdIndex < list->CmdBuffer.Size; ++cmdIndex) {
                const ImDrawCmd& drawCmd = list->CmdBuffer[cmdIndex];
                if (drawCmd.ElemCount == 0) {
                    continue;
                }
                uint32_t slot = 0xFFFFFFFFU;
                if (drawCmd.GetTexID() == fontTexKey()) {
                    slot = fontSlot;
                } else {
                    for (uint32_t panel = 0; panel < kFramesInFlight; ++panel) {
                        if (drawCmd.GetTexID() == panelTexKey(panel)) {
                            slot = panelSlots[panel];
                        }
                    }
                }
                if (slot == 0xFFFFFFFFU) {
                    continue;
                }
                if (soupScratch.size() + drawCmd.ElemCount > kMaxSoupVerts) {
                    overflow = true;
                    break;
                }
                const uint32_t base = static_cast<uint32_t>(soupScratch.size());
                for (uint32_t n = 0; n < drawCmd.ElemCount; ++n) {
                    const ImDrawIdx index = list->IdxBuffer[drawCmd.IdxOffset + n];
                    const ImDrawVert& vert = list->VtxBuffer[drawCmd.VtxOffset + index];
                    soupScratch.push_back(CpuVertex{vert.pos.x, vert.pos.y, vert.uv.x, vert.uv.y, vert.col});
                }
                drawRanges.push_back(DrawRange{.base = base, .count = drawCmd.ElemCount, .texSlot = slot, .clip = drawCmd.ClipRect});
            }
        }
        if (soupScratch.empty()) {
            return;
        }
        cmd.updateBuffer(vertexBuffer, 0, std::as_bytes(std::span<const CpuVertex>{soupScratch}));
        cmd.pipelineBarriers(std::array{gfx::BufferBarrier{.buffer = &vertexBuffer,
                                                 .size = soupScratch.size() * sizeof(CpuVertex),
                                                 .srcStage = gfx::Stage::AllTransfer,
                                                 .srcAccess = gfx::Access::TransferWrite,
                                                 .dstStage = gfx::Stage::VertexShader,
                                                 .dstAccess = gfx::Access::ShaderStorageRead}},
                             {},
                             {});
    }

    void recordDrawData(gfx::CommandEncoder& cmd, const gfx::Extent2D targetExtent) {
        if (drawRanges.empty()) {
            return;
        }
        const ImGuiIO& io = ImGui::GetIO();
        cmd.setViewport(gfx::Viewport{.x = 0.0F,
                                      .y = 0.0F,
                                      .width = static_cast<float>(targetExtent.width),
                                      .height = static_cast<float>(targetExtent.height),
                                      .minDepth = 0.0F,
                                      .maxDepth = 1.0F});
        cmd.bindBindless(gfx::BindPoint::Graphics);
        cmd.bindPipeline(pipeline);
        const float scaleX = 2.0F / io.DisplaySize.x;
        const float scaleY = 2.0F / io.DisplaySize.y;
        const float fbScaleX = io.DisplayFramebufferScale.x;
        const float fbScaleY = io.DisplayFramebufferScale.y;
        for (const DrawRange& range : drawRanges) {
            const int32_t x0 = std::max<int32_t>(
                0, static_cast<int32_t>(std::floor(range.clip.x * fbScaleX)));
            const int32_t y0 = std::max<int32_t>(
                0, static_cast<int32_t>(std::floor(range.clip.y * fbScaleY)));
            const int32_t x1 = std::min<int32_t>(static_cast<int32_t>(targetExtent.width),
                                                 static_cast<int32_t>(std::ceil(range.clip.z * fbScaleX)));
            const int32_t y1 = std::min<int32_t>(static_cast<int32_t>(targetExtent.height),
                                                 static_cast<int32_t>(std::ceil(range.clip.w * fbScaleY)));
            if (x1 <= x0 || y1 <= y0) {
                continue;
            }
            cmd.setScissor(gfx::Rect2D{.offset = {.x = x0, .y = y0},
                                       .extent = {.width = static_cast<uint32_t>(x1 - x0),
                                                  .height = static_cast<uint32_t>(y1 - y0)}});
            const CpuPush push{.vertsSlot = vertexSlot,
                               .vertsElem = range.base,
                               .scaleX = scaleX,
                               .scaleY = -scaleY,
                               .translateX = -1.0F,
                               .translateY = 1.0F,
                               .texSlot = range.texSlot,
                               .samplerSlot = samplerSlot};
            cmd.pushConstants(std::as_bytes(std::span<const CpuPush>{&push, 1}));
            cmd.draw(range.count, 1, 0, 0);
        }
        cmd.setScissor(gfx::Rect2D{.offset = {.x = 0, .y = 0}, .extent = targetExtent});
    }
};
#else
struct Application::EditorHostState {
    ~EditorHostState() = default;
};
#endif

Application::Application(ApplicationConfig config) : config_(std::move(config)) {
    if (config_.mode == AppMode::Editor) {
#if defined(BLUTMOND_BACKEND_VULKAN) || defined(BLUTMOND_BACKEND_METAL)
        editorHost_ = std::make_unique<EditorHostState>(config_, panelExtent_);
#else
        fatal("editor mode requires the Vulkan backend");
#endif
    } else {
        runtime_ = std::make_unique<Runtime>(RuntimeConfig{
            .title = config_.title,
            .initialScene = config_.initialScene,
            .extent = config_.extent,
            .validationLayers = config_.validationLayers,
            .headless = config_.headless,
            .taa = config.taa,
            .adoptedContext = std::nullopt,
        });
    }
}

Application::~Application() {
    runtime_.reset();
    editorHost_.reset();
}

auto Application::runtime() -> Runtime& {
#if defined(BLUTMOND_BACKEND_VULKAN) || defined(BLUTMOND_BACKEND_METAL)
    return editorHost_ ? *editorHost_->runtime : *runtime_;
#else
    return *runtime_;
#endif
}

auto Application::runtime() const -> const Runtime& {
#if defined(BLUTMOND_BACKEND_VULKAN) || defined(BLUTMOND_BACKEND_METAL)
    return editorHost_ ? *editorHost_->runtime : *runtime_;
#else
    return *runtime_;
#endif
}

auto Application::window() -> GLFWwindow* {
#ifdef BLUTMOND_BACKEND_VULKAN
    if (editorHost_) {
        return editorHost_->host.window.get();
    }
#elif defined(BLUTMOND_BACKEND_METAL)
    if (editorHost_) {
        return editorHost_->parts.window;
    }
#endif
    return runtime_->device() != nullptr ? runtime_->device()->window() : nullptr;
}

auto Application::panelTextureId() const -> ImTextureID {
#ifdef BLUTMOND_BACKEND_VULKAN
    if (!editorHost_) {
        return 0;
    }
    return static_cast<ImTextureID>(
        reinterpret_cast<uintptr_t>(editorHost_->panelDescriptors[editorHost_->activePanelSlot]));
#elif defined(BLUTMOND_BACKEND_METAL)
    if (!editorHost_) {
        return 0;
    }
    return EditorHostState::panelTexKey(editorHost_->activePanelSlot);
#else
    return 0;
#endif
}

void Application::setDesiredPanelExtent(const gfx::Extent2D extent) {
    desiredPanelExtent_ = {.width = std::max(extent.width, 64U), .height = std::max(extent.height, 64U)};
}

auto Application::run() -> int {
    return config_.mode == AppMode::Editor ? runEditor() : runStandalone();
}

auto Application::runStandalone() -> int {
    runtime_->rebuildPhysics();
    onInit();

    blutmond::Device* dev = runtime_->device();
    if (dev == nullptr) {
        fatal("standalone Application requires a Device");
    }

    blutmond::Image headlessTarget;
    if (config_.headless) {
        const gfx::Extent2D ext = dev->extent();
        headlessTarget = blutmond::createImage(
            runtime_->context(),
            blutmond::ImageDesc{
                .format = blutmond::kLdrFormat,
                .extent = {.width = ext.width, .height = ext.height, .depth = 1},
                .usage = gfx::ImageUsage::Sampled | gfx::ImageUsage::TransferDst | gfx::ImageUsage::TransferSrc,
            });
    }

    uint64_t frameIndex = 0;
    auto prevTime = std::chrono::steady_clock::now();

    while (!dev->shouldClose()) {
        dev->pollEvents();
        if (dev->framebufferResized() || dev->swapchainOutOfDate()) {
            if (!dev->onResize()) {
                break;
            }
            runtime_->scene().afterResize();
            runtime_->view().afterResize();
        }

        const auto now = std::chrono::steady_clock::now();
        const float dt = config_.headless
                             ? (1.0F / 60.0F)
                             : std::clamp(std::chrono::duration<float>(now - prevTime).count(), 1e-4F, 0.1F);
        prevTime = now;
        smoothedMs_ = (0.9F * smoothedMs_) + (0.1F * dt * 1000.0F);

        runtime_->input().beginFrame(dev->window());
        onUpdate(dt);
        runtime_->pollShaders();
        runtime_->stepSimulation(dt, true);
        runtime_->view().setFrameDt(dt);

        if (!config_.headless && dev->hasSwapchain()) {
            const blutmond::FrameStatus status = blutmond::renderSwapchainFrame(
                *dev, runtime_->renderer(), runtime_->view(), frameIndex, dt, smoothedMs_);
            if (status == blutmond::FrameStatus::OutOfDate) {
                if (!dev->onResize()) {
                    break;
                }
                runtime_->scene().afterResize();
                runtime_->view().afterResize();
                continue;
            }
        } else {
            const ::Frame frame = dev->frames().current();
            gfx::waitFence(frame.fence);
            dev->bindless().advanceFrame(frameIndex);
            runtime_->renderer().collectGpuTimers(dev->frames().index(), frameIndex);

            gfx::resetFence(frame.fence);
            frame.encoder->reset();
            frame.encoder->begin();
            runtime_->renderToTarget(*frame.encoder, dev->frames().index(), frameIndex, dt,
                                     blutmond::imageTarget(headlessTarget, blutmond::kLdrFormat, dev->extent(),
                                                           gfx::ImageState::TransferSrc),
                                     smoothedMs_);
            frame.encoder->end();
            gfx::submitFrame(dev->context(), nullptr, frame, 0);
            dev->frames().advance();
        }

        ++frameIndex;
        if (config_.maxFrames > 0 && frameIndex >= config_.maxFrames) {
            break;
        }
    }

    dev->waitIdle();
    if (!config_.screenshotPath.empty() && config_.headless) {
        blutmond::ImageReadback readback{runtime_->context()};
        std::vector<uint8_t> rgba;
        if (readback.read(runtime_->upload(), headlessTarget, gfx::ImageState::TransferSrc,
                          dev->extent(), blutmond::kLdrFormat, rgba)) {
            blutmond::writePng(config_.screenshotPath, dev->extent(), rgba);
        }
    }
    if (std::getenv("ONORA_PRINT_GPU_TIMERS") != nullptr) {
        runtime_->renderer().printGpuTimers();
    }
    onShutdown();
    return 0;
}

#ifdef BLUTMOND_BACKEND_VULKAN
auto Application::runEditor() -> int {
    onInit();

    uint64_t frameIndex = 0;
    uint64_t loopIndex = 0;
    auto prevTime = std::chrono::steady_clock::now();
    EditorHostState& ed = *editorHost_;
    const bool headless = config_.headless;

    while (headless || glfwWindowShouldClose(ed.host.window.get()) == GLFW_FALSE) {
        const ::Frame frame = ed.frames.current();
        const uint32_t slot = ed.frames.index();
        gfx::waitFence(frame.fence);

        if (desiredPanelExtent_.width != panelExtent_.width || desiredPanelExtent_.height != panelExtent_.height) {
            gfx::waitIdle(ed.runtime->context());
            ed.createPanelImages(desiredPanelExtent_);
            panelExtent_ = desiredPanelExtent_;
            ed.runtime->bindless().flushRetired();
            ed.runtime->resize(panelExtent_);
        }

        const bool willRenderPanelEarly = !renderViewPaused_ || !ed.hasRenderedPanel;
        if (willRenderPanelEarly) {
            ed.runtime->bindless().advanceFrame(frameIndex);
            ed.runtime->renderer().collectGpuTimers(slot, frameIndex);
            ed.activePanelSlot = slot;
        }

        gfx::SwapchainAcquired acquired{};
        if (!headless) {
            acquired = gfx::acquireSwapchainImage(*ed.swapchain, frame);
            if (acquired.outOfDate) {
                ed.recreateSwapchain();
                continue;
            }
            glfwPollEvents();
            if (ed.host.framebufferResized) {
                ed.recreateSwapchain();
            }
        }

        const auto now = std::chrono::steady_clock::now();
        const float dt =
            headless ? (1.0F / 60.0F) : std::clamp(std::chrono::duration<float>(now - prevTime).count(), 1e-4F, 0.1F);
        prevTime = now;
        smoothedMs_ = (0.9F * smoothedMs_) + (0.1F * dt * 1000.0F);

        const bool willRenderPanel = willRenderPanelEarly;

        ed.runtime->input().beginFrame(headless ? nullptr : ed.host.window.get());
        onUpdate(dt);
        ed.runtime->pollShaders();

        ImGui_ImplVulkan_NewFrame();
        if (!headless) {
            ImGui_ImplGlfw_NewFrame();
        } else {
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize =
                ImVec2{static_cast<float>(ed.offscreenExtent.width), static_cast<float>(ed.offscreenExtent.height)};
            io.DeltaTime = dt;
        }
        ImGui::NewFrame();
        onUi();
        ImGui::Render();

        gfx::resetFence(frame.fence);
        frame.encoder->reset();
        frame.encoder->begin();

        if (willRenderPanel) {
            ed.runtime->renderToTarget(
                *frame.encoder, slot, frameIndex, dt,
                blutmond::imageTarget(ed.panelImages[slot], blutmond::kLdrFormat, panelExtent_), smoothedMs_);
            ed.hasRenderedPanel = true;
        }

        const gfx::Image& targetImage = headless ? ed.offscreenTarget : ed.swapchain->images()[acquired.index];
        const gfx::ImageView targetView = headless ? ed.offscreenTarget.view : targetImage.view;
        const gfx::Extent2D targetExtent = headless ? ed.offscreenExtent : ed.swapchain->extent();
        const gfx::ImageState finalLayout =
            headless ? gfx::ImageState::TransferSrc : gfx::ImageState::Present;
        const gfx::Stage finalStage =
            headless ? gfx::Stage::AllTransfer : gfx::Stage::None;
        const gfx::Access finalAccess = headless ? gfx::Access::TransferRead : gfx::Access::None;

        transitionImage(*frame.encoder, targetImage, gfx::ImageState::Undefined, gfx::ImageState::ColorAttachment,
                        gfx::Stage::ColorAttachmentOutput, gfx::Access::None,
                        gfx::Stage::ColorAttachmentOutput, gfx::Access::ColorAttachmentWrite);

        const gfx::RenderingDesc renderingInfo{
            .area = {.extent = targetExtent},
            .colorAttachments = {gfx::RenderingAttachment{
                .view = targetView,
                .layout = gfx::ImageState::ColorAttachment,
                .loadOp = gfx::LoadOp::Clear,
                .clear = gfx::ClearValue::fromFloat({0.024F, 0.024F, 0.027F, 1.0F})}},
            .colorAttachmentCount = 1,
        };
        frame.encoder->beginRendering(renderingInfo);
        ImGui_ImplVulkan_RenderDrawData(
            ImGui::GetDrawData(),
            static_cast<gfx::backend::vulkan::VulkanCommandEncoder&>(*frame.encoder).cmd());
        frame.encoder->endRendering();

        transitionImage(*frame.encoder, targetImage, gfx::ImageState::ColorAttachment, finalLayout,
                        gfx::Stage::ColorAttachmentOutput, gfx::Access::ColorAttachmentWrite,
                        finalStage, finalAccess);

        frame.encoder->end();
        gfx::submitFrame(ed.runtime->context(), headless ? nullptr : ed.swapchain.get(), frame, acquired.index);
        if (!headless) {
            const gfx::PresentResult presented = gfx::presentFrame(ed.runtime->context(), *ed.swapchain, acquired.index);
            if (presented == gfx::PresentResult::OutOfDate || presented == gfx::PresentResult::Suboptimal) {
                ed.recreateSwapchain();
            }
        }

        ed.frames.advance();
        if (willRenderPanel) {
            ++frameIndex;
        }
        ++loopIndex;

        if (config_.maxFrames > 0 && loopIndex >= config_.maxFrames) {
            break;
        }
    }

    gfx::waitIdle(ed.runtime->context());
    if (headless && !config_.screenshotPath.empty()) {
        blutmond::ImageReadback readback{ed.runtime->context()};
        std::vector<uint8_t> rgba;
        if (readback.read(ed.runtime->upload(), ed.offscreenTarget, gfx::ImageState::TransferSrc,
                          ed.offscreenExtent, blutmond::kLdrFormat, rgba)) {
            blutmond::writePng(config_.screenshotPath, ed.offscreenExtent, rgba);
        }
    }
    if (std::getenv("ONORA_PRINT_GPU_TIMERS") != nullptr) {
        ed.runtime->renderer().printGpuTimers();
    }
    onShutdown();
    return 0;
}
#elif defined(BLUTMOND_BACKEND_METAL)
auto Application::runEditor() -> int {
    onInit();

    uint64_t frameIndex = 0;
    uint64_t loopIndex = 0;
    auto prevTime = std::chrono::steady_clock::now();
    EditorHostState& ed = *editorHost_;
    ed.initFontTexture();
    const bool headless = config_.headless;

    while (headless || glfwWindowShouldClose(ed.parts.window) == GLFW_FALSE) {
        const ::Frame frame = ed.frames->current();
        const uint32_t slot = ed.frames->index();
        gfx::waitFence(frame.fence);

        if (desiredPanelExtent_.width != panelExtent_.width || desiredPanelExtent_.height != panelExtent_.height) {
            gfx::waitIdle(ed.runtime->context());
            ed.createPanelImages(desiredPanelExtent_);
            panelExtent_ = desiredPanelExtent_;
            ed.runtime->bindless().flushRetired();
            ed.runtime->resize(panelExtent_);
        }

        const bool willRenderPanelEarly = !renderViewPaused_ || !ed.hasRenderedPanel;
        if (willRenderPanelEarly) {
            ed.runtime->bindless().advanceFrame(frameIndex);
            ed.runtime->renderer().collectGpuTimers(slot, frameIndex);
            ed.activePanelSlot = slot;
        }

        gfx::SwapchainAcquired acquired{};
        if (!headless) {
            int fbW = 0;
            int fbH = 0;
            glfwGetFramebufferSize(ed.parts.window, &fbW, &fbH);
            const gfx::Extent2D swapExtent = ed.swapchain->extent();
            if (static_cast<uint32_t>(std::max(fbW, 0)) != swapExtent.width ||
                static_cast<uint32_t>(std::max(fbH, 0)) != swapExtent.height) {
                ed.recreateSwapchain();
            }
            acquired = gfx::acquireSwapchainImage(*ed.swapchain, frame);
            if (acquired.outOfDate) {
                ed.recreateSwapchain();
                continue;
            }
            glfwPollEvents();
        }

        const auto now = std::chrono::steady_clock::now();
        const float dt =
            headless ? (1.0F / 60.0F) : std::clamp(std::chrono::duration<float>(now - prevTime).count(), 1e-4F, 0.1F);
        prevTime = now;
        smoothedMs_ = (0.9F * smoothedMs_) + (0.1F * dt * 1000.0F);

        const bool willRenderPanel = willRenderPanelEarly;

        ed.runtime->input().beginFrame(headless ? nullptr : ed.parts.window);
        onUpdate(dt);
        ed.runtime->pollShaders();

        if (!headless) {
            ImGui_ImplGlfw_NewFrame();
        } else {
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize =
                ImVec2{static_cast<float>(ed.offscreenExtent.width), static_cast<float>(ed.offscreenExtent.height)};
            io.DeltaTime = dt;
        }
        ImGui::NewFrame();
        onUi();
        ImGui::Render();

        const gfx::Image& targetImage = headless ? ed.offscreenTarget : ed.swapchain->images()[acquired.index];
        const gfx::ImageView targetView = headless ? ed.offscreenTarget.view : targetImage.view;
        const gfx::Extent2D targetExtent = headless ? ed.offscreenExtent : ed.swapchain->extent();
        const gfx::ImageState finalLayout =
            headless ? gfx::ImageState::TransferSrc : gfx::ImageState::Present;
        const gfx::Stage finalStage =
            headless ? gfx::Stage::AllTransfer : gfx::Stage::None;
        const gfx::Access finalAccess = headless ? gfx::Access::TransferRead : gfx::Access::None;

        gfx::resetFence(frame.fence);
        frame.encoder->reset();
        frame.encoder->begin();

        if (willRenderPanel) {
            ed.runtime->renderToTarget(
                *frame.encoder, slot, frameIndex, dt,
                blutmond::imageTarget(ed.panelImages[slot], blutmond::kLdrFormat, panelExtent_), smoothedMs_);
            ed.hasRenderedPanel = true;
        }

        ed.uploadDrawData(*frame.encoder);

        transitionImage(*frame.encoder, targetImage, gfx::ImageState::Undefined, gfx::ImageState::ColorAttachment,
                        gfx::Stage::ColorAttachmentOutput, gfx::Access::None,
                        gfx::Stage::ColorAttachmentOutput, gfx::Access::ColorAttachmentWrite);

        const gfx::RenderingDesc renderingInfo{
            .area = {.extent = targetExtent},
            .colorAttachments = {gfx::RenderingAttachment{
                .view = targetView,
                .layout = gfx::ImageState::ColorAttachment,
                .loadOp = gfx::LoadOp::Clear,
                .clear = gfx::ClearValue::fromFloat({0.024F, 0.024F, 0.027F, 1.0F})}},
            .colorAttachmentCount = 1,
        };
        frame.encoder->beginRendering(renderingInfo);
        ed.recordDrawData(*frame.encoder, targetExtent);
        frame.encoder->endRendering();

        transitionImage(*frame.encoder, targetImage, gfx::ImageState::ColorAttachment, finalLayout,
                        gfx::Stage::ColorAttachmentOutput, gfx::Access::ColorAttachmentWrite,
                        finalStage, finalAccess);

        frame.encoder->end();
        gfx::submitFrame(ed.runtime->context(), headless ? nullptr : ed.swapchain.get(), frame, acquired.index);
        if (!headless) {
            const gfx::PresentResult presented = gfx::presentFrame(ed.runtime->context(), *ed.swapchain, acquired.index);
            if (presented == gfx::PresentResult::OutOfDate || presented == gfx::PresentResult::Suboptimal) {
                ed.recreateSwapchain();
            }
        }

        ed.frames->advance();
        if (willRenderPanel) {
            ++frameIndex;
        }
        ++loopIndex;

        if (config_.maxFrames > 0 && loopIndex >= config_.maxFrames) {
            break;
        }
    }

    gfx::waitIdle(ed.runtime->context());
    if (headless && !config_.screenshotPath.empty()) {
        blutmond::ImageReadback readback{ed.runtime->context()};
        std::vector<uint8_t> rgba;
        if (readback.read(ed.runtime->upload(), ed.offscreenTarget, gfx::ImageState::TransferSrc,
                          ed.offscreenExtent, blutmond::kLdrFormat, rgba)) {
            blutmond::writePng(config_.screenshotPath, ed.offscreenExtent, rgba);
        }
    }
    if (std::getenv("ONORA_PRINT_GPU_TIMERS") != nullptr) {
        ed.runtime->renderer().printGpuTimers();
    }
    onShutdown();
    return 0;
}
#else
auto Application::runEditor() -> int {
    fatal("editor mode requires the Vulkan backend");
}
#endif

}  // namespace onora
