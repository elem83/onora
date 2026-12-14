#include "runtime/application.hpp"

#include <chrono>
#include <cstdlib>

#include <GLFW/glfw3.h>
#include <algorithm>
#include <gfx/device_creation.hpp>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#include <print>
#include <string_view>
#include <vector>

using vkw::chk;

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

void transitionImage(const VkCommandBuffer cmd, const VkImage image, const VkImageLayout oldLayout,
                     const VkImageLayout newLayout, const VkPipelineStageFlags2 srcStage,
                     const VkAccessFlags2 srcAccess, const VkPipelineStageFlags2 dstStage,
                     const VkAccessFlags2 dstAccess) {
    const VkImageMemoryBarrier2 barrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = srcStage,
        .srcAccessMask = srcAccess,
        .dstStageMask = dstStage,
        .dstAccessMask = dstAccess,
        .oldLayout = oldLayout,
        .newLayout = newLayout,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image,
        .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                             .baseMipLevel = 0,
                             .levelCount = 1,
                             .baseArrayLayer = 0,
                             .layerCount = 1},
    };
    const VkDependencyInfo dep{
        .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .imageMemoryBarrierCount = 1,
        .pImageMemoryBarriers = &barrier,
    };
    vkCmdPipelineBarrier2(cmd, &dep);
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
        const int64_t family = findQueueFamily(host.instance.get(), d, needSwapchain);
        if (family < 0 || !checkFeatures(d, needSwapchain).empty()) {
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

    const DeviceCaps caps = queryDeviceCaps(host.phys, needSwapchain);
    EnabledDevice created = createDeviceFromCaps(host.phys, host.queueFamily, caps, needSwapchain);
    host.device = std::move(created.device);
    volkLoadDevice(host.device.get());
    vkGetDeviceQueue(host.device.get(), host.queueFamily, 0, &host.queue);
    if (host.queue == VK_NULL_HANDLE) {
        fatal("vkGetDeviceQueue returned null");
    }
    return host;
}

auto initialFbExtent(GLFWwindow* window, const VkExtent2D fallback) -> VkExtent2D {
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
            ImGui_ImplVulkan_Shutdown();
            if (hasGlfw) {
                ImGui_ImplGlfw_Shutdown();
            }
            ImGui::DestroyContext();
            initialized = false;
        }
    }
};

}  // namespace

struct Application::EditorHostState {
    HostVulkan host;
    std::unique_ptr<Runtime> runtime;
    std::unique_ptr<Swapchain> swapchain;
    std::vector<vkw::ImageView> swapchainViews;
    blutmond::Image offscreenTarget;
    VkExtent2D offscreenExtent{};
    FrameRing frames;
    std::array<blutmond::Image, kFramesInFlight> panelImages;
    std::array<VkDescriptorSet, kFramesInFlight> panelDescriptors{};
    uint32_t activePanelSlot = 0;
    ImGuiGuard imgui;
    bool hasRenderedPanel = false;

    EditorHostState(const ApplicationConfig& config, const VkExtent2D panelExtent)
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
                      .instance = host.instance.get(),
                      .phys = host.phys,
                      .device = host.device.get(),
                      .queue = host.queue,
                      .queueFamily = host.queueFamily,
                  },
          })),
          offscreenExtent(initialFbExtent(host.window.get(), config.extent)),
          frames(runtime->context()) {
        if (!config.headless) {
            swapchain = std::make_unique<Swapchain>(runtime->context(), host.window.get(), offscreenExtent.width,
                                                    offscreenExtent.height);
            createSwapchainViews();
        } else {
            offscreenTarget = blutmond::createImage(
                runtime->context(),
                blutmond::ImageDesc{
                    .format = blutmond::kLdrFormat,
                    .extent = {.width = offscreenExtent.width, .height = offscreenExtent.height, .depth = 1},
                    .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                });
        }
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

    auto targetFormat() const -> VkFormat {
        return swapchain ? swapchain->format() : blutmond::kLdrFormat;
    }

    void createSwapchainViews() {
        swapchainViews.clear();
        const VkDevice dev = host.device.get();
        const VkFormat fmt = swapchain->format();
        for (VkImage img : swapchain->images()) {
            const VkImageViewCreateInfo ci{
                .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                .image = img,
                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                .format = fmt,
                .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                                     .baseMipLevel = 0,
                                     .levelCount = 1,
                                     .baseArrayLayer = 0,
                                     .layerCount = 1},
            };
            swapchainViews.push_back(vkw::create<vkw::ImageView>(dev, ci, vkCreateImageView));
        }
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
        swapchainViews.clear();
        swapchain->recreate(static_cast<uint32_t>(w), static_cast<uint32_t>(h));
        createSwapchainViews();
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

        const VkFormat colorFormat = targetFormat();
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

    void createPanelImages(const VkExtent2D extent) {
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
                    .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                });
            panelDescriptors[i] =
                ImGui_ImplVulkan_AddTexture(panelImages[i].view.get(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
        activePanelSlot = 0;
        hasRenderedPanel = false;
    }
};

Application::Application(ApplicationConfig config) : config_(std::move(config)) {
    if (config_.mode == AppMode::Editor) {
        editorHost_ = std::make_unique<EditorHostState>(config_, panelExtent_);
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
    return editorHost_ ? *editorHost_->runtime : *runtime_;
}

auto Application::runtime() const -> const Runtime& {
    return editorHost_ ? *editorHost_->runtime : *runtime_;
}

auto Application::window() -> GLFWwindow* {
    if (editorHost_) {
        return editorHost_->host.window.get();
    }
    return runtime_->device() != nullptr ? runtime_->device()->window() : nullptr;
}

auto Application::panelTextureId() const -> ImTextureID {
    if (!editorHost_) {
        return 0;
    }
    return static_cast<ImTextureID>(
        reinterpret_cast<uintptr_t>(editorHost_->panelDescriptors[editorHost_->activePanelSlot]));
}

void Application::setDesiredPanelExtent(const VkExtent2D extent) {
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
        const VkExtent2D ext = dev->extent();
        headlessTarget = blutmond::createImage(
            runtime_->context(),
            blutmond::ImageDesc{
                .format = blutmond::kLdrFormat,
                .extent = {.width = ext.width, .height = ext.height, .depth = 1},
                .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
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
            const VkDevice vkDev = dev->context().device.get();
            chk(vkWaitForFences(vkDev, 1, &frame.fence, VK_TRUE, UINT64_MAX));
            dev->bindless().advanceFrame(frameIndex);
            runtime_->renderer().collectGpuTimers(dev->frames().index(), frameIndex);

            chk(vkResetFences(vkDev, 1, &frame.fence));
            chk(vkResetCommandBuffer(frame.cmd, 0));
            const VkCommandBufferBeginInfo begin{
                .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
            };
            chk(vkBeginCommandBuffer(frame.cmd, &begin));
            runtime_->renderToTarget(frame.cmd, dev->frames().index(), frameIndex, dt,
                                     blutmond::imageTarget(headlessTarget.handle(), blutmond::kLdrFormat, dev->extent(),
                                                           VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL),
                                     smoothedMs_);
            chk(vkEndCommandBuffer(frame.cmd));

            const VkCommandBufferSubmitInfo cmdInfo{
                .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
                .commandBuffer = frame.cmd,
            };
            const VkSubmitInfo2 submit{
                .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
                .commandBufferInfoCount = 1,
                .pCommandBufferInfos = &cmdInfo,
            };
            chk(vkQueueSubmit2(dev->context().queue, 1, &submit, frame.fence));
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
        if (readback.read(runtime_->upload(), headlessTarget.handle(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          dev->extent(), blutmond::kLdrFormat, rgba)) {
            blutmond::writePng(config_.screenshotPath, dev->extent(), rgba);
        }
    }
    onShutdown();
    return 0;
}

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
        const VkDevice dev = ed.host.device.get();
        chk(vkWaitForFences(dev, 1, &frame.fence, VK_TRUE, UINT64_MAX));
        const bool willRenderPanelEarly = !renderViewPaused_ || !ed.hasRenderedPanel;
        if (willRenderPanelEarly) {
            ed.runtime->bindless().advanceFrame(frameIndex);
            ed.runtime->renderer().collectGpuTimers(slot, frameIndex);
            ed.activePanelSlot = slot;
        }

        if (desiredPanelExtent_.width != panelExtent_.width || desiredPanelExtent_.height != panelExtent_.height) {
            chk(vkDeviceWaitIdle(dev));
            ed.createPanelImages(desiredPanelExtent_);
            panelExtent_ = desiredPanelExtent_;
            ed.runtime->bindless().flushRetired();
            ed.runtime->resize(panelExtent_);
        }

        Swapchain::Acquired acquired{};
        if (!headless) {
            acquired = ed.swapchain->acquire(frame.imageAvailable);
            if (acquired.result == VK_ERROR_OUT_OF_DATE_KHR) {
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

        chk(vkResetFences(dev, 1, &frame.fence));
        chk(vkResetCommandBuffer(frame.cmd, 0));
        const VkCommandBufferBeginInfo beginInfo{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
        };
        chk(vkBeginCommandBuffer(frame.cmd, &beginInfo));

        if (willRenderPanel) {
            ed.runtime->renderToTarget(
                frame.cmd, slot, frameIndex, dt,
                blutmond::imageTarget(ed.panelImages[slot].handle(), blutmond::kLdrFormat, panelExtent_), smoothedMs_);
            ed.hasRenderedPanel = true;
        }

        const VkImage targetImage = headless ? ed.offscreenTarget.handle() : ed.swapchain->images()[acquired.index];
        const VkImageView targetView =
            headless ? ed.offscreenTarget.view.get() : ed.swapchainViews[acquired.index].get();
        const VkExtent2D targetExtent = headless ? ed.offscreenExtent : ed.swapchain->extent();
        const VkImageLayout finalLayout =
            headless ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        const VkPipelineStageFlags2 finalStage =
            headless ? VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT : VK_PIPELINE_STAGE_2_NONE;
        const VkAccessFlags2 finalAccess = headless ? VK_ACCESS_2_TRANSFER_READ_BIT : 0;

        transitionImage(frame.cmd, targetImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0,
                        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

        const VkClearValue clearColor{.color = {.float32 = {0.043F, 0.043F, 0.051F, 1.0F}}};
        const VkRenderingAttachmentInfo colorAttachment{
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = targetView,
            .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .clearValue = clearColor,
        };
        const VkRenderingInfo renderingInfo{
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = {.extent = targetExtent},
            .layerCount = 1,
            .colorAttachmentCount = 1,
            .pColorAttachments = &colorAttachment,
        };
        vkCmdBeginRendering(frame.cmd, &renderingInfo);
        ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), frame.cmd);
        vkCmdEndRendering(frame.cmd);

        transitionImage(frame.cmd, targetImage, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, finalLayout,
                        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                        finalStage, finalAccess);

        chk(vkEndCommandBuffer(frame.cmd));

        const VkCommandBufferSubmitInfo cmdInfo{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
            .commandBuffer = frame.cmd,
        };
        if (!headless) {
            const VkSemaphoreSubmitInfo waitInfo{
                .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
                .semaphore = frame.imageAvailable,
                .stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            };
            const VkSemaphoreSubmitInfo signalInfo{
                .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
                .semaphore = ed.swapchain->renderFinished(acquired.index),
                .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
            };
            const VkSubmitInfo2 submitInfo{
                .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
                .waitSemaphoreInfoCount = 1,
                .pWaitSemaphoreInfos = &waitInfo,
                .commandBufferInfoCount = 1,
                .pCommandBufferInfos = &cmdInfo,
                .signalSemaphoreInfoCount = 1,
                .pSignalSemaphoreInfos = &signalInfo,
            };
            chk(vkQueueSubmit2(ed.host.queue, 1, &submitInfo, frame.fence));

            const VkResult presented = ed.swapchain->present(ed.host.queue, acquired.index);
            if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR) {
                ed.recreateSwapchain();
            }
        } else {
            const VkSubmitInfo2 submitInfo{
                .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
                .commandBufferInfoCount = 1,
                .pCommandBufferInfos = &cmdInfo,
            };
            chk(vkQueueSubmit2(ed.host.queue, 1, &submitInfo, frame.fence));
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

    chk(vkDeviceWaitIdle(ed.host.device.get()));
    if (headless && !config_.screenshotPath.empty()) {
        blutmond::ImageReadback readback{ed.runtime->context()};
        std::vector<uint8_t> rgba;
        if (readback.read(ed.runtime->upload(), ed.offscreenTarget.handle(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          ed.offscreenExtent, blutmond::kLdrFormat, rgba)) {
            blutmond::writePng(config_.screenshotPath, ed.offscreenExtent, rgba);
        }
    }
    onShutdown();
    return 0;
}

}  // namespace onora
