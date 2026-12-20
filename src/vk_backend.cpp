#include "vk_backend.h"
#include "viewport_vert_spv.h"
#include "viewport_frag_spv.h"
#include "ssao_vert_spv.h"
#include "ssao_frag_spv.h"
#include "ssao_blur_frag_spv.h"
#include "shadow_vert_spv.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>

static volatile LONG g_vkSsaoEnabled = 0;
static float g_vkSsaoStrength = 0.85f;
static volatile LONG g_vkSoftShadowsEnabled = 0;
static float g_vkShadowAzimuthDeg = 45.0f;
static float g_vkShadowTiltDeg    = 4.0f;
static float g_vkShadowStrength   = 0.32f;
static float g_vkShadowHeightM    = 10.0f;

void VkBackend::setSsaoEnabled(bool enabled) {
    InterlockedExchange(&g_vkSsaoEnabled, enabled ? 1 : 0);
}

bool VkBackend::isSsaoEnabled() {
    return InterlockedCompareExchange(&g_vkSsaoEnabled, 0, 0) != 0;
}

void VkBackend::setSsaoStrength(float strength) {
    if (strength < 0.0f) strength = 0.0f;
    if (strength > 2.0f) strength = 2.0f;
    g_vkSsaoStrength = strength;
}

float VkBackend::getSsaoStrength() {
    return g_vkSsaoStrength;
}

void VkBackend::setSoftShadowsEnabled(bool enabled) {
    InterlockedExchange(&g_vkSoftShadowsEnabled, enabled ? 1 : 0);
}

bool VkBackend::isSoftShadowsEnabled() {
    return InterlockedCompareExchange(&g_vkSoftShadowsEnabled, 0, 0) != 0;
}

void VkBackend::setShadowConfig(float azimuthDeg, float tiltDeg, float strength, float heightM) {
    if (azimuthDeg < 0.0f) azimuthDeg = fmodf(azimuthDeg, 360.0f) + 360.0f;
    if (azimuthDeg >= 360.0f) azimuthDeg = fmodf(azimuthDeg, 360.0f);
    if (tiltDeg < 0.0f) tiltDeg = 0.0f;
    if (tiltDeg > 55.0f) tiltDeg = 55.0f;
    if (strength < 0.05f) strength = 0.05f;
    if (strength > 0.70f) strength = 0.70f;
    if (heightM < 3.0f) heightM = 3.0f;
    if (heightM > 22.0f) heightM = 22.0f;
    g_vkShadowAzimuthDeg = azimuthDeg;
    g_vkShadowTiltDeg = tiltDeg;
    g_vkShadowStrength = strength;
    g_vkShadowHeightM = heightM;
}

void VkBackend::getShadowConfig(float& outAzimuthDeg, float& outTiltDeg, float& outStrength, float& outHeightM) {
    outAzimuthDeg = g_vkShadowAzimuthDeg;
    outTiltDeg = g_vkShadowTiltDeg;
    outStrength = g_vkShadowStrength;
    outHeightM = g_vkShadowHeightM;
}

void VkBackend::setCameraViewMatrix(const float viewMat[16]) {
    if (!viewMat) return;
    memcpy(m_camViewMat, viewMat, sizeof(m_camViewMat));
    m_hasCamViewMat = true;
}

static bool invertMat4f(const float m[16], float invOut[16]) {
    double inv[16];
    inv[0]  =  (double)m[5]*m[10]*m[15] - (double)m[5]*m[11]*m[14] - (double)m[9]*m[6]*m[15] + (double)m[9]*m[7]*m[14] + (double)m[13]*m[6]*m[11] - (double)m[13]*m[7]*m[10];
    inv[4]  = -(double)m[4]*m[10]*m[15] + (double)m[4]*m[11]*m[14] + (double)m[8]*m[6]*m[15] - (double)m[8]*m[7]*m[14] - (double)m[12]*m[6]*m[11] + (double)m[12]*m[7]*m[10];
    inv[8]  =  (double)m[4]*m[9]*m[15]  - (double)m[4]*m[11]*m[13] - (double)m[8]*m[5]*m[15] + (double)m[8]*m[7]*m[13] + (double)m[12]*m[5]*m[11] - (double)m[12]*m[7]*m[9];
    inv[12] = -(double)m[4]*m[9]*m[14]  + (double)m[4]*m[10]*m[13] + (double)m[8]*m[5]*m[14] - (double)m[8]*m[6]*m[13] - (double)m[12]*m[5]*m[10] + (double)m[12]*m[6]*m[9];

    inv[1]  = -(double)m[1]*m[10]*m[15] + (double)m[1]*m[11]*m[14] + (double)m[9]*m[2]*m[15] - (double)m[9]*m[3]*m[14] - (double)m[13]*m[2]*m[11] + (double)m[13]*m[3]*m[10];
    inv[5]  =  (double)m[0]*m[10]*m[15] - (double)m[0]*m[11]*m[14] - (double)m[8]*m[2]*m[15] + (double)m[8]*m[3]*m[14] + (double)m[12]*m[2]*m[11] - (double)m[12]*m[3]*m[10];
    inv[9]  = -(double)m[0]*m[9]*m[15]  + (double)m[0]*m[11]*m[13] + (double)m[8]*m[1]*m[15] - (double)m[8]*m[3]*m[13] - (double)m[12]*m[1]*m[11] + (double)m[12]*m[3]*m[9];
    inv[13] =  (double)m[0]*m[9]*m[14]  - (double)m[0]*m[10]*m[13] - (double)m[8]*m[1]*m[14] + (double)m[8]*m[2]*m[13] + (double)m[12]*m[1]*m[10] - (double)m[12]*m[2]*m[9];

    inv[2]  =  (double)m[1]*m[6]*m[15]  - (double)m[1]*m[7]*m[14]  - (double)m[5]*m[2]*m[15] + (double)m[5]*m[3]*m[14] + (double)m[13]*m[2]*m[7]  - (double)m[13]*m[3]*m[6];
    inv[6]  = -(double)m[0]*m[6]*m[15]  + (double)m[0]*m[7]*m[14]  + (double)m[4]*m[2]*m[15] - (double)m[4]*m[3]*m[14] - (double)m[12]*m[2]*m[7]  + (double)m[12]*m[3]*m[6];
    inv[10] =  (double)m[0]*m[5]*m[15]  - (double)m[0]*m[7]*m[13]  - (double)m[4]*m[1]*m[15] + (double)m[4]*m[3]*m[13] + (double)m[12]*m[1]*m[7]  - (double)m[12]*m[3]*m[5];
    inv[14] = -(double)m[0]*m[5]*m[14]  + (double)m[0]*m[6]*m[13]  + (double)m[4]*m[1]*m[14] - (double)m[4]*m[2]*m[13] - (double)m[12]*m[1]*m[6]  + (double)m[12]*m[2]*m[5];

    inv[3]  = -(double)m[1]*m[6]*m[11]  + (double)m[1]*m[7]*m[10]  + (double)m[5]*m[2]*m[11] - (double)m[5]*m[3]*m[10] - (double)m[9]*m[2]*m[7]   + (double)m[9]*m[3]*m[6];
    inv[7]  =  (double)m[0]*m[6]*m[11]  - (double)m[0]*m[7]*m[10]  - (double)m[4]*m[2]*m[11] + (double)m[4]*m[3]*m[10] + (double)m[8]*m[2]*m[7]   - (double)m[8]*m[3]*m[6];
    inv[11] = -(double)m[0]*m[5]*m[11]  + (double)m[0]*m[7]*m[9]   + (double)m[4]*m[1]*m[11] - (double)m[4]*m[3]*m[9]  - (double)m[8]*m[1]*m[7]   + (double)m[8]*m[3]*m[5];
    inv[15] =  (double)m[0]*m[5]*m[10]  - (double)m[0]*m[6]*m[9]   - (double)m[4]*m[1]*m[10] + (double)m[4]*m[2]*m[9]  + (double)m[8]*m[1]*m[6]   - (double)m[8]*m[2]*m[5];

    double det = (double)m[0]*inv[0] + (double)m[1]*inv[4] + (double)m[2]*inv[8] + (double)m[3]*inv[12];
    if (fabs(det) < 1e-12) return false;
    double invDet = 1.0 / det;
    for (int i = 0; i < 16; ++i) invOut[i] = static_cast<float>(inv[i] * invDet);
    return true;
}

static void mulMat4f(const float a[16], const float b[16], float out[16]) {
    float r[16];
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            r[c * 4 + row] =
                a[0 * 4 + row] * b[c * 4 + 0] +
                a[1 * 4 + row] * b[c * 4 + 1] +
                a[2 * 4 + row] * b[c * 4 + 2] +
                a[3 * 4 + row] * b[c * 4 + 3];
        }
    }
    memcpy(out, r, 64);
}

#define LOAD_INST(name) pfn##name = reinterpret_cast<PFN_vk##name>(pfnGetInstanceProcAddr(m_instance, "vk" #name))
#define LOAD_DEV(name)  pfn##name = reinterpret_cast<PFN_vk##name>(pfnGetDeviceProcAddr(m_device, "vk" #name))

VkBackend::VkBackend() = default;

VkBackend::~VkBackend() {
    shutdown();
}

bool VkBackend::loadVulkanFunctions() {
    // Skip broken third-party implicit Vulkan layers (Overwolf, Steam, OBS, MediaSDK) for fast startup!
    if (GetEnvironmentVariableA("VK_LOADER_LAYERS_DISABLE", nullptr, 0) == 0) {
        SetEnvironmentVariableA("VK_LOADER_LAYERS_DISABLE", "~implicit~");
    }
    m_vkDll = LoadLibraryW(L"vulkan-1.dll");
    if (!m_vkDll) return false;
    pfnGetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(
        GetProcAddress(m_vkDll, "vkGetInstanceProcAddr"));
    if (!pfnGetInstanceProcAddr) return false;
    pfnCreateInstance = reinterpret_cast<PFN_vkCreateInstance>(
        pfnGetInstanceProcAddr(nullptr, "vkCreateInstance"));
    return pfnCreateInstance != nullptr;
}

bool VkBackend::createInstance() {
    VkApplicationInfo appInfo = {};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = "NaturalMotion Endorphin";
    appInfo.applicationVersion = VK_MAKE_VERSION(2, 7, 1);
    appInfo.pEngineName = "EndorphinVk";
    appInfo.engineVersion = VK_MAKE_VERSION(1, 0, 0);
    appInfo.apiVersion = VK_API_VERSION_1_1;

    const char* exts[] = {
        VK_KHR_SURFACE_EXTENSION_NAME,
        VK_KHR_WIN32_SURFACE_EXTENSION_NAME,
    };

    VkInstanceCreateInfo ci = {};
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &appInfo;
    ci.enabledExtensionCount = 2;
    ci.ppEnabledExtensionNames = exts;

    if (pfnCreateInstance(&ci, nullptr, &m_instance) != VK_SUCCESS) {
        return false;
    }

    LOAD_INST(DestroyInstance);
    LOAD_INST(CreateWin32SurfaceKHR);
    LOAD_INST(DestroySurfaceKHR);
    LOAD_INST(EnumeratePhysicalDevices);
    LOAD_INST(GetPhysicalDeviceProperties);
    LOAD_INST(GetPhysicalDeviceFeatures);
    LOAD_INST(GetPhysicalDeviceQueueFamilyProperties);
    LOAD_INST(GetPhysicalDeviceMemoryProperties);
    LOAD_INST(GetPhysicalDeviceFormatProperties);
    LOAD_INST(GetPhysicalDeviceSurfaceSupportKHR);
    LOAD_INST(GetPhysicalDeviceSurfaceCapabilitiesKHR);
    LOAD_INST(GetPhysicalDeviceSurfaceFormatsKHR);
    LOAD_INST(GetPhysicalDeviceSurfacePresentModesKHR);
    LOAD_INST(CreateDevice);
    LOAD_INST(GetDeviceProcAddr);
    return pfnCreateWin32SurfaceKHR && pfnEnumeratePhysicalDevices && pfnCreateDevice;
}

bool VkBackend::createSurfaceAndDevice() {
    VkWin32SurfaceCreateInfoKHR sci = {};
    sci.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
    sci.hinstance = GetModuleHandleW(nullptr);
    sci.hwnd = m_hwnd;
    if (pfnCreateWin32SurfaceKHR(m_instance, &sci, nullptr, &m_surface) != VK_SUCCESS) {
        return false;
    }

    uint32_t devCount = 0;
    pfnEnumeratePhysicalDevices(m_instance, &devCount, nullptr);
    if (devCount == 0) return false;
    std::vector<VkPhysicalDevice> devs(devCount);
    pfnEnumeratePhysicalDevices(m_instance, &devCount, devs.data());

    int bestScore = -1;
    VkPhysicalDeviceProperties bestProps = {};
    for (VkPhysicalDevice pd : devs) {
        uint32_t qCount = 0;
        pfnGetPhysicalDeviceQueueFamilyProperties(pd, &qCount, nullptr);
        std::vector<VkQueueFamilyProperties> qProps(qCount);
        pfnGetPhysicalDeviceQueueFamilyProperties(pd, &qCount, qProps.data());

        int foundQ = -1;
        for (uint32_t i = 0; i < qCount; ++i) {
            VkBool32 presentOk = VK_FALSE;
            pfnGetPhysicalDeviceSurfaceSupportKHR(pd, i, m_surface, &presentOk);
            if ((qProps[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && presentOk) {
                foundQ = (int)i;
                break;
            }
        }
        if (foundQ < 0) continue;

        VkPhysicalDeviceProperties props = {};
        pfnGetPhysicalDeviceProperties(pd, &props);
        int score = 10;
        if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) score = 1000;
        else if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) score = 100;
        if (score > bestScore) {
            bestScore = score;
            m_physDev = pd;
            m_queueFamily = (uint32_t)foundQ;
            bestProps = props;
        }
    }
    if (m_physDev == VK_NULL_HANDLE) return false;

    pfnGetPhysicalDeviceMemoryProperties(m_physDev, &m_memProps);
    pfnGetPhysicalDeviceFeatures(m_physDev, &m_supportedFeatures);
    m_limits = bestProps.limits;
    m_isIntelGpu = (bestProps.vendorID == 0x8086u);
    {
        char gdiEnv[16] = {};
        DWORD n = GetEnvironmentVariableA("ENDORPHIN_GDI_PRESENT", gdiEnv, sizeof(gdiEnv));
        if (n > 0 && gdiEnv[0] == '1')      m_useGdiPresent = true;
        else if (n > 0 && gdiEnv[0] == '0') m_useGdiPresent = false;
        else                                m_useGdiPresent = m_isIntelGpu;
    }

    char buf[256];
    snprintf(buf, sizeof(buf), "Endorphin Native Vulkan %u.%u (%s)",
             VK_VERSION_MAJOR(bestProps.apiVersion),
             VK_VERSION_MINOR(bestProps.apiVersion),
             bestProps.deviceName);
    m_rendererStr = buf;

    // Pick best depth format: prefer 32-bit float depth (eliminates 16-bit depth clipping!)
    VkFormat depthCandidates[] = {
        VK_FORMAT_D32_SFLOAT,
        VK_FORMAT_D24_UNORM_S8_UINT,
        VK_FORMAT_D32_SFLOAT_S8_UINT,
    };
    m_depthFormat = VK_FORMAT_D32_SFLOAT;
    for (VkFormat fmt : depthCandidates) {
        VkFormatProperties fp = {};
        pfnGetPhysicalDeviceFormatProperties(m_physDev, fmt, &fp);
        if (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) {
            m_depthFormat = fmt;
            break;
        }
    }

    float qPrio = 1.0f;
    VkDeviceQueueCreateInfo qci = {};
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = m_queueFamily;
    qci.queueCount = 1;
    qci.pQueuePriorities = &qPrio;

    VkPhysicalDeviceFeatures enableFeats = {};
    enableFeats.fillModeNonSolid = m_supportedFeatures.fillModeNonSolid;
    enableFeats.wideLines = m_supportedFeatures.wideLines;
    enableFeats.depthBiasClamp = m_supportedFeatures.depthBiasClamp;

    const char* devExts[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };

    VkDeviceCreateInfo dci = {};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = 1;
    dci.ppEnabledExtensionNames = devExts;
    dci.pEnabledFeatures = &enableFeats;

    if (pfnCreateDevice(m_physDev, &dci, nullptr, &m_device) != VK_SUCCESS) {
        return false;
    }

    LOAD_DEV(DestroyDevice);
    LOAD_DEV(GetDeviceQueue);
    LOAD_DEV(DeviceWaitIdle);
    LOAD_DEV(CreateSwapchainKHR);
    LOAD_DEV(DestroySwapchainKHR);
    LOAD_DEV(GetSwapchainImagesKHR);
    LOAD_DEV(AcquireNextImageKHR);
    LOAD_DEV(QueuePresentKHR);
    LOAD_DEV(CreateImage);
    LOAD_DEV(DestroyImage);
    LOAD_DEV(GetImageMemoryRequirements);
    LOAD_DEV(BindImageMemory);
    LOAD_DEV(CreateImageView);
    LOAD_DEV(DestroyImageView);
    LOAD_DEV(CreateSampler);
    LOAD_DEV(DestroySampler);
    LOAD_DEV(CreateBuffer);
    LOAD_DEV(DestroyBuffer);
    LOAD_DEV(GetBufferMemoryRequirements);
    LOAD_DEV(BindBufferMemory);
    LOAD_DEV(AllocateMemory);
    LOAD_DEV(FreeMemory);
    LOAD_DEV(MapMemory);
    LOAD_DEV(UnmapMemory);
    LOAD_DEV(CreateRenderPass);
    LOAD_DEV(DestroyRenderPass);
    LOAD_DEV(CreateFramebuffer);
    LOAD_DEV(DestroyFramebuffer);
    LOAD_DEV(CreateShaderModule);
    LOAD_DEV(DestroyShaderModule);
    LOAD_DEV(CreateDescriptorSetLayout);
    LOAD_DEV(DestroyDescriptorSetLayout);
    LOAD_DEV(CreateDescriptorPool);
    LOAD_DEV(DestroyDescriptorPool);
    LOAD_DEV(AllocateDescriptorSets);
    LOAD_DEV(FreeDescriptorSets);
    LOAD_DEV(UpdateDescriptorSets);
    LOAD_DEV(CreatePipelineLayout);
    LOAD_DEV(DestroyPipelineLayout);
    LOAD_DEV(CreateGraphicsPipelines);
    LOAD_DEV(DestroyPipeline);
    LOAD_DEV(CreateCommandPool);
    LOAD_DEV(DestroyCommandPool);
    LOAD_DEV(ResetCommandPool);
    LOAD_DEV(AllocateCommandBuffers);
    LOAD_DEV(FreeCommandBuffers);
    LOAD_DEV(BeginCommandBuffer);
    LOAD_DEV(EndCommandBuffer);
    LOAD_DEV(CreateSemaphore);
    LOAD_DEV(DestroySemaphore);
    LOAD_DEV(CreateFence);
    LOAD_DEV(DestroyFence);
    LOAD_DEV(WaitForFences);
    LOAD_DEV(ResetFences);
    LOAD_DEV(QueueSubmit);
    LOAD_DEV(QueueWaitIdle);
    LOAD_DEV(CmdBeginRenderPass);
    LOAD_DEV(CmdEndRenderPass);
    LOAD_DEV(CmdBindPipeline);
    LOAD_DEV(CmdBindDescriptorSets);
    LOAD_DEV(CmdBindVertexBuffers);
    LOAD_DEV(CmdSetViewport);
    LOAD_DEV(CmdSetScissor);
    LOAD_DEV(CmdSetLineWidth);
    LOAD_DEV(CmdSetDepthBias);
    LOAD_DEV(CmdSetBlendConstants);
    LOAD_DEV(CmdDraw);
    LOAD_DEV(CmdPushConstants);
    LOAD_DEV(CmdCopyBuffer);
    LOAD_DEV(CmdClearAttachments);
    LOAD_DEV(CmdPipelineBarrier);
    LOAD_DEV(CmdCopyBufferToImage);
    LOAD_DEV(CmdCopyImageToBuffer);
    LOAD_DEV(CmdBlitImage);
    LOAD_DEV(CmdClearColorImage);

    pfnGetDeviceQueue(m_device, m_queueFamily, 0, &m_queue);
    return m_queue != VK_NULL_HANDLE;
}

uint32_t VkBackend::findMemoryType(uint32_t typeBits, VkMemoryPropertyFlags props) const {
    for (uint32_t i = 0; i < m_memProps.memoryTypeCount; ++i) {
        if ((typeBits & (1u << i)) && ((m_memProps.memoryTypes[i].propertyFlags & props) == props)) {
            return i;
        }
    }
    return UINT32_MAX;
}

bool VkBackend::createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props,
                             VkBuffer& outBuf, VkDeviceMemory& outMem) {
    VkBufferCreateInfo bci = {};
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = size;
    bci.usage = usage;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (pfnCreateBuffer(m_device, &bci, nullptr, &outBuf) != VK_SUCCESS) return false;

    VkMemoryRequirements req = {};
    pfnGetBufferMemoryRequirements(m_device, outBuf, &req);
    uint32_t memIdx = findMemoryType(req.memoryTypeBits, props);
    if (memIdx == UINT32_MAX) return false;

    VkMemoryAllocateInfo mai = {};
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = memIdx;
    if (pfnAllocateMemory(m_device, &mai, nullptr, &outMem) != VK_SUCCESS) return false;
    return pfnBindBufferMemory(m_device, outBuf, outMem, 0) == VK_SUCCESS;
}

bool VkBackend::createRenderPasses() {
    if (m_renderPass == VK_NULL_HANDLE) {
        VkAttachmentDescription atts[2] = {};
        atts[0].format = m_colorFormat;
        atts[0].samples = VK_SAMPLE_COUNT_1_BIT;
        atts[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        atts[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        atts[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        atts[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        atts[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        atts[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        atts[1].format = m_depthFormat;
        atts[1].samples = VK_SAMPLE_COUNT_1_BIT;
        atts[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        atts[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        atts[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        atts[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        atts[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        atts[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkAttachmentReference colorRef = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        VkAttachmentReference depthRef = { 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };

        VkSubpassDescription subpass = {};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &colorRef;
        subpass.pDepthStencilAttachment = &depthRef;

        VkSubpassDependency dep = {};
        dep.srcSubpass = VK_SUBPASS_EXTERNAL;
        dep.dstSubpass = 0;
        dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

        VkRenderPassCreateInfo rpci = {};
        rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        rpci.attachmentCount = 2;
        rpci.pAttachments = atts;
        rpci.subpassCount = 1;
        rpci.pSubpasses = &subpass;
        rpci.dependencyCount = 1;
        rpci.pDependencies = &dep;
        if (pfnCreateRenderPass(m_device, &rpci, nullptr, &m_renderPass) != VK_SUCCESS) return false;
    }

    if (m_renderPassLoad == VK_NULL_HANDLE) {
        VkAttachmentDescription atts[2] = {};
        atts[0].format = m_colorFormat;
        atts[0].samples = VK_SAMPLE_COUNT_1_BIT;
        atts[0].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        atts[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        atts[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        atts[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        atts[0].initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        atts[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        atts[1].format = m_depthFormat;
        atts[1].samples = VK_SAMPLE_COUNT_1_BIT;
        atts[1].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        atts[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        atts[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        atts[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        atts[1].initialLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        atts[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkAttachmentReference colorRef = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        VkAttachmentReference depthRef = { 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };

        VkSubpassDescription subpass = {};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &colorRef;
        subpass.pDepthStencilAttachment = &depthRef;

        VkSubpassDependency dep = {};
        dep.srcSubpass = VK_SUBPASS_EXTERNAL;
        dep.dstSubpass = 0;
        dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

        VkRenderPassCreateInfo rpci = {};
        rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        rpci.attachmentCount = 2;
        rpci.pAttachments = atts;
        rpci.subpassCount = 1;
        rpci.pSubpasses = &subpass;
        rpci.dependencyCount = 1;
        rpci.pDependencies = &dep;
        if (pfnCreateRenderPass(m_device, &rpci, nullptr, &m_renderPassLoad) != VK_SUCCESS) return false;
    }

    if (m_ssaoRenderPass == VK_NULL_HANDLE) {
        VkAttachmentDescription att = {};
        att.format = m_colorFormat;
        att.samples = VK_SAMPLE_COUNT_1_BIT;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        att.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkAttachmentReference colorRef = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        VkSubpassDescription subpass = {};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &colorRef;

        VkSubpassDependency dep = {};
        dep.srcSubpass = VK_SUBPASS_EXTERNAL;
        dep.dstSubpass = 0;
        dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

        VkRenderPassCreateInfo rpci = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
        rpci.attachmentCount = 1;
        rpci.pAttachments = &att;
        rpci.subpassCount = 1;
        rpci.pSubpasses = &subpass;
        rpci.dependencyCount = 1;
        rpci.pDependencies = &dep;
        if (pfnCreateRenderPass(m_device, &rpci, nullptr, &m_ssaoRenderPass) != VK_SUCCESS) return false;
    }

    if (m_ssaoRawRenderPass == VK_NULL_HANDLE) {
        VkAttachmentDescription att = {};
        att.format = VK_FORMAT_R8_UNORM;
        att.samples = VK_SAMPLE_COUNT_1_BIT;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        att.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkAttachmentReference colorRef = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        VkSubpassDescription subpass = {};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &colorRef;

        VkSubpassDependency dep = {};
        dep.srcSubpass = 0;
        dep.dstSubpass = VK_SUBPASS_EXTERNAL;
        dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dep.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dep.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

        VkRenderPassCreateInfo rpci = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
        rpci.attachmentCount = 1;
        rpci.pAttachments = &att;
        rpci.subpassCount = 1;
        rpci.pSubpasses = &subpass;
        rpci.dependencyCount = 1;
        rpci.pDependencies = &dep;
        if (pfnCreateRenderPass(m_device, &rpci, nullptr, &m_ssaoRawRenderPass) != VK_SUCCESS) return false;
    }
    return true;
}

bool VkBackend::ensureFrameUploadStaging(FrameSync& f, VkDeviceSize neededBytes) {
    if (f.uploadStaging != VK_NULL_HANDLE && f.uploadStagingMapped && neededBytes <= f.uploadStagingSize) {
        if (f.uploadStagingCursor + neededBytes <= f.uploadStagingSize) {
            return true;
        }
        // Staging batch is full (>16 MB in a single frame): flush accumulated copies in ONE batch!
        flushFrameUploadsSync(f);
        if (neededBytes <= f.uploadStagingSize) {
            return true;
        }
    }
    if (!f.pendingUploads.empty()) {
        flushFrameUploadsSync(f);
    }
    if (f.uploadStagingMem) {
        pfnUnmapMemory(m_device, f.uploadStagingMem);
        f.uploadStagingMapped = nullptr;
    }
    if (f.uploadStaging) {
        pfnDestroyBuffer(m_device, f.uploadStaging, nullptr);
        f.uploadStaging = VK_NULL_HANDLE;
    }
    if (f.uploadStagingMem) {
        pfnFreeMemory(m_device, f.uploadStagingMem, nullptr);
        f.uploadStagingMem = VK_NULL_HANDLE;
    }
    f.uploadStagingSize = 0;
    f.uploadStagingCursor = 0;

    VkDeviceSize allocSize = std::max<VkDeviceSize>(neededBytes, 16u * 1024u * 1024u);
    if (!createBuffer(allocSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                      f.uploadStaging, f.uploadStagingMem)) {
        return false;
    }
    void* mapped = nullptr;
    if (pfnMapMemory(m_device, f.uploadStagingMem, 0, allocSize, 0, &mapped) != VK_SUCCESS) {
        pfnDestroyBuffer(m_device, f.uploadStaging, nullptr);
        pfnFreeMemory(m_device, f.uploadStagingMem, nullptr);
        f.uploadStaging = VK_NULL_HANDLE;
        f.uploadStagingMem = VK_NULL_HANDLE;
        return false;
    }
    f.uploadStagingMapped = reinterpret_cast<uint8_t*>(mapped);
    f.uploadStagingSize = allocSize;
    f.uploadStagingCursor = 0;
    return true;
}

void VkBackend::recordFrameUploadCmdBuf(FrameSync& f) {
    VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    pfnBeginCommandBuffer(f.uploadCmdBuf, &bi);
    for (const auto& u : f.pendingUploads) {
        if (u.slabIdx >= m_staticSlabs.size()) continue;
        VkBufferCopy region = { u.srcOffset, u.dstOffset, u.size };
        pfnCmdCopyBuffer(f.uploadCmdBuf, f.uploadStaging, m_staticSlabs[u.slabIdx].buffer, 1, &region);
    }
    VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT;
    pfnCmdPipelineBarrier(f.uploadCmdBuf,
                          VK_PIPELINE_STAGE_TRANSFER_BIT,
                          VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
                          0, 1, &mb, 0, nullptr, 0, nullptr);
    pfnEndCommandBuffer(f.uploadCmdBuf);
    m_diag.uploadBatches++;
    m_diag.uploadCopies += (uint32_t)f.pendingUploads.size();
}

void VkBackend::flushFrameUploadsSync(FrameSync& f) {
    if (f.pendingUploads.empty()) return;
    // Uses m_uploadPool (independent of f.cmdPool so safe even mid-frame!) + ONE fence wait for the whole batch
    VkCommandBuffer cmd = beginOneTimeCmd();
    for (const auto& u : f.pendingUploads) {
        if (u.slabIdx >= m_staticSlabs.size()) continue;
        VkBufferCopy region = { u.srcOffset, u.dstOffset, u.size };
        pfnCmdCopyBuffer(cmd, f.uploadStaging, m_staticSlabs[u.slabIdx].buffer, 1, &region);
    }
    VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT;
    pfnCmdPipelineBarrier(cmd,
                          VK_PIPELINE_STAGE_TRANSFER_BIT,
                          VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
                          0, 1, &mb, 0, nullptr, 0, nullptr);
    pfnEndCommandBuffer(cmd);

    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    pfnQueueSubmit(m_queue, 1, &si, m_midFlushFence);
    pfnWaitForFences(m_device, 1, &m_midFlushFence, VK_TRUE, UINT64_MAX);
    pfnResetFences(m_device, 1, &m_midFlushFence);
    pfnFreeCommandBuffers(m_device, m_uploadPool, 1, &cmd);

    m_diag.uploadBatches++;
    m_diag.uploadCopies += (uint32_t)f.pendingUploads.size();
    f.pendingUploads.clear();
    f.uploadStagingCursor = 0;
    if (!m_shadowDraws.empty()) {
        VkBuffer dynVb = f.vb;
        m_shadowDraws.erase(
            std::remove_if(m_shadowDraws.begin(), m_shadowDraws.end(),
                           [dynVb](const ShadowDrawCmd& d) { return d.vb == dynVb; }),
            m_shadowDraws.end());
    }
}

bool VkBackend::createSwapchainAndDepth() {
    VkSurfaceCapabilitiesKHR caps = {};
    if (pfnGetPhysicalDeviceSurfaceCapabilitiesKHR(m_physDev, m_surface, &caps) != VK_SUCCESS) {
        return false;
    }

    RECT rc = {};
    GetClientRect(m_hwnd, &rc);
    uint32_t cw = (rc.right > rc.left) ? (uint32_t)(rc.right - rc.left) : 0;
    uint32_t ch = (rc.bottom > rc.top) ? (uint32_t)(rc.bottom - rc.top) : 0;
    if (cw == 0 || ch == 0 || caps.maxImageExtent.width == 0 || caps.maxImageExtent.height == 0 ||
        (GetParent(m_hwnd) != nullptr && !IsWindowVisible(m_hwnd))) {
        m_extent = { 0, 0 };
        m_swapchainDirty = true;
        return false;
    }
    if (caps.currentExtent.width != UINT32_MAX && caps.currentExtent.width > 0 && caps.currentExtent.height > 0) {
        m_extent = caps.currentExtent;
    } else {
        m_extent.width = std::clamp(cw, std::max(caps.minImageExtent.width, 1u), caps.maxImageExtent.width);
        m_extent.height = std::clamp(ch, std::max(caps.minImageExtent.height, 1u), caps.maxImageExtent.height);
    }
    if (m_extent.width == 0 || m_extent.height == 0) {
        m_swapchainDirty = true;
        return false;
    }

    uint32_t fmtCount = 0;
    pfnGetPhysicalDeviceSurfaceFormatsKHR(m_physDev, m_surface, &fmtCount, nullptr);
    std::vector<VkSurfaceFormatKHR> fmts(fmtCount);
    pfnGetPhysicalDeviceSurfaceFormatsKHR(m_physDev, m_surface, &fmtCount, fmts.data());
    VkSurfaceFormatKHR chosenFmt = fmts[0];
    for (const auto& f : fmts) {
        if (f.format == VK_FORMAT_B8G8R8A8_UNORM && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosenFmt = f;
            break;
        }
    }
    m_colorFormat = chosenFmt.format;

    uint32_t pmCount = 0;
    pfnGetPhysicalDeviceSurfacePresentModesKHR(m_physDev, m_surface, &pmCount, nullptr);
    std::vector<VkPresentModeKHR> pms(pmCount);
    pfnGetPhysicalDeviceSurfacePresentModesKHR(m_physDev, m_surface, &pmCount, pms.data());
    // Prefer non-blocking present modes on NVIDIA/AMD so SwapBuffers never stalls simulation;
    // on Intel integrated GPUs (0x8086), FIFO + minImageCount+1 avoids Win10 Gen9 WSI deadlocks on child HWNDs.
    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
    if (!m_isIntelGpu) {
        for (auto pm : pms) {
            if (pm == VK_PRESENT_MODE_IMMEDIATE_KHR) { presentMode = pm; break; }
        }
        if (presentMode == VK_PRESENT_MODE_FIFO_KHR) {
            for (auto pm : pms) {
                if (pm == VK_PRESENT_MODE_MAILBOX_KHR) { presentMode = pm; break; }
            }
        }
    }
    m_diag.presentMode = (int)presentMode;

    uint32_t imgCount = caps.minImageCount + (m_isIntelGpu ? 1u : 2u);
    if (caps.maxImageCount > 0 && imgCount > caps.maxImageCount) imgCount = caps.maxImageCount;

    m_canTransferSrc = !m_isIntelGpu && ((caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0);
    m_canTransferDst = !m_isIntelGpu && ((caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) != 0);
    VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (m_canTransferSrc) usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (m_canTransferDst) usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;

    VkSwapchainCreateInfoKHR sci = {};
    sci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    sci.surface = m_surface;
    sci.minImageCount = imgCount;
    sci.imageFormat = chosenFmt.format;
    sci.imageColorSpace = chosenFmt.colorSpace;
    sci.imageExtent = m_extent;
    sci.imageArrayLayers = 1;
    sci.imageUsage = usage;
    sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    sci.preTransform = caps.currentTransform;
    sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    sci.presentMode = presentMode;
    sci.clipped = VK_TRUE;

    if (m_diag.frameCount == 0) { m_diag.lastStage = "createSwapchain"; flushDiagLog(); }
    if (pfnCreateSwapchainKHR(m_device, &sci, nullptr, &m_swapchain) != VK_SUCCESS) {
        m_diag.lastStage = "createSwapchain_fail";
        flushDiagLog();
        return false;
    }

    uint32_t actualCount = 0;
    pfnGetSwapchainImagesKHR(m_device, m_swapchain, &actualCount, nullptr);
    m_swapImages.resize(actualCount);
    pfnGetSwapchainImagesKHR(m_device, m_swapchain, &actualCount, m_swapImages.data());

    m_swapViews.resize(actualCount);
    for (uint32_t i = 0; i < actualCount; ++i) {
        VkImageViewCreateInfo ivci = {};
        ivci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        ivci.image = m_swapImages[i];
        ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        ivci.format = m_colorFormat;
        ivci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        ivci.subresourceRange.levelCount = 1;
        ivci.subresourceRange.layerCount = 1;
        if (pfnCreateImageView(m_device, &ivci, nullptr, &m_swapViews[i]) != VK_SUCCESS) return false;
    }

    // Create 32-bit float depth image
    VkImageCreateInfo dici = {};
    dici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    dici.imageType = VK_IMAGE_TYPE_2D;
    dici.format = m_depthFormat;
    dici.extent = { m_extent.width, m_extent.height, 1 };
    dici.mipLevels = 1;
    dici.arrayLayers = 1;
    dici.samples = VK_SAMPLE_COUNT_1_BIT;
    dici.tiling = VK_IMAGE_TILING_OPTIMAL;
    dici.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    dici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    dici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (pfnCreateImage(m_device, &dici, nullptr, &m_depthImage) != VK_SUCCESS) return false;

    VkMemoryRequirements dreq = {};
    pfnGetImageMemoryRequirements(m_device, m_depthImage, &dreq);
    uint32_t dMemIdx = findMemoryType(dreq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VkMemoryAllocateInfo dmai = {};
    dmai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    dmai.allocationSize = dreq.size;
    dmai.memoryTypeIndex = dMemIdx;
    if (pfnAllocateMemory(m_device, &dmai, nullptr, &m_depthMem) != VK_SUCCESS) return false;
    pfnBindImageMemory(m_device, m_depthImage, m_depthMem, 0);

    VkImageViewCreateInfo divci = {};
    divci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    divci.image = m_depthImage;
    divci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    divci.format = m_depthFormat;
    divci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    divci.subresourceRange.levelCount = 1;
    divci.subresourceRange.layerCount = 1;
    if (pfnCreateImageView(m_device, &divci, nullptr, &m_depthView) != VK_SUCCESS) return false;

    if (!createRenderPasses()) return false;

    m_framebuffers.resize(actualCount);
    for (uint32_t i = 0; i < actualCount; ++i) {
        VkImageView views[2] = { m_swapViews[i], m_depthView };
        VkFramebufferCreateInfo fbci = {};
        fbci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fbci.renderPass = m_renderPass;
        fbci.attachmentCount = 2;
        fbci.pAttachments = views;
        fbci.width = m_extent.width;
        fbci.height = m_extent.height;
        fbci.layers = 1;
        if (pfnCreateFramebuffer(m_device, &fbci, nullptr, &m_framebuffers[i]) != VK_SUCCESS) return false;
    }

    m_ssaoFramebuffers.resize(actualCount, VK_NULL_HANDLE);
    if (m_ssaoRenderPass != VK_NULL_HANDLE) {
        for (uint32_t i = 0; i < actualCount; ++i) {
            VkFramebufferCreateInfo fbci = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
            fbci.renderPass = m_ssaoRenderPass;
            fbci.attachmentCount = 1;
            fbci.pAttachments = &m_swapViews[i];
            fbci.width = m_extent.width;
            fbci.height = m_extent.height;
            fbci.layers = 1;
            pfnCreateFramebuffer(m_device, &fbci, nullptr, &m_ssaoFramebuffers[i]);
        }
    }
    updateSsaoDepthDescriptor(false);

    m_swapchainDirty = false;
    return true;
}

void VkBackend::destroySwapchainAndDepth() {
    for (auto fb : m_ssaoFramebuffers) {
        if (fb) pfnDestroyFramebuffer(m_device, fb, nullptr);
    }
    m_ssaoFramebuffers.clear();
    for (auto fb : m_framebuffers) pfnDestroyFramebuffer(m_device, fb, nullptr);
    m_framebuffers.clear();
    if (m_depthView) { pfnDestroyImageView(m_device, m_depthView, nullptr); m_depthView = VK_NULL_HANDLE; }
    if (m_depthImage) { pfnDestroyImage(m_device, m_depthImage, nullptr); m_depthImage = VK_NULL_HANDLE; }
    if (m_depthMem) { pfnFreeMemory(m_device, m_depthMem, nullptr); m_depthMem = VK_NULL_HANDLE; }
    for (auto v : m_swapViews) pfnDestroyImageView(m_device, v, nullptr);
    m_swapViews.clear();
    m_swapImages.clear();
    if (m_swapchain) { pfnDestroySwapchainKHR(m_device, m_swapchain, nullptr); m_swapchain = VK_NULL_HANDLE; }
}

bool VkBackend::recreateSwapchain() {
    pfnDeviceWaitIdle(m_device);
    m_frameActive = false;
    destroySwapchainAndDepth();
    return createSwapchainAndDepth();
}

bool VkBackend::createDescriptorResources() {
    VkDescriptorSetLayoutBinding bindings[2] = {};
    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo dslci = {};
    dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dslci.bindingCount = 2;
    dslci.pBindings = bindings;
    if (pfnCreateDescriptorSetLayout(m_device, &dslci, nullptr, &m_descLayout) != VK_SUCCESS) return false;

    VkDescriptorPoolSize poolSizes[2] = {
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 512 },
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 512 },
    };
    VkDescriptorPoolCreateInfo dpci = {};
    dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dpci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    dpci.maxSets = 512;
    dpci.poolSizeCount = 2;
    dpci.pPoolSizes = poolSizes;
    if (pfnCreateDescriptorPool(m_device, &dpci, nullptr, &m_descPool) != VK_SUCCESS) return false;

    VkPushConstantRange pcRange = {};
    pcRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    pcRange.offset = 0;
    pcRange.size = sizeof(PushConst);

    VkPipelineLayoutCreateInfo plci = {};
    plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &m_descLayout;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &pcRange;
    return pfnCreatePipelineLayout(m_device, &plci, nullptr, &m_pipeLayout) == VK_SUCCESS;
}

bool VkBackend::createFrameResources() {
    VkCommandPoolCreateInfo upci = {};
    upci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    upci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    upci.queueFamilyIndex = m_queueFamily;
    if (pfnCreateCommandPool(m_device, &upci, nullptr, &m_uploadPool) != VK_SUCCESS) return false;

    for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        auto& f = m_frames[i];
        VkCommandPoolCreateInfo cpci = {};
        cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        cpci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        cpci.queueFamilyIndex = m_queueFamily;
        if (pfnCreateCommandPool(m_device, &cpci, nullptr, &f.cmdPool) != VK_SUCCESS) return false;

        VkCommandBuffer cbs[2] = {};
        VkCommandBufferAllocateInfo cbai = {};
        cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        cbai.commandPool = f.cmdPool;
        cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cbai.commandBufferCount = 2;
        if (pfnAllocateCommandBuffers(m_device, &cbai, cbs) != VK_SUCCESS) return false;
        f.cmdBuf = cbs[0];
        f.uploadCmdBuf = cbs[1];
        f.fenceWaited = false;

        VkSemaphoreCreateInfo sci = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
        VkFenceCreateInfo fci = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT };
        if (pfnCreateSemaphore(m_device, &sci, nullptr, &f.imageAvailable) != VK_SUCCESS) return false;
        if (pfnCreateSemaphore(m_device, &sci, nullptr, &f.renderFinished) != VK_SUCCESS) return false;
        if (pfnCreateFence(m_device, &fci, nullptr, &f.inFlight) != VK_SUCCESS) return false;

        VkDeviceSize vbSize = (VkDeviceSize)MAX_VERTS_PER_FRAME * sizeof(VkVert);
        if (!createBuffer(vbSize, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                          f.vb, f.vbMem)) return false;
        pfnMapMemory(m_device, f.vbMem, 0, vbSize, 0, reinterpret_cast<void**>(&f.vbMapped));

        VkDeviceSize uboSize = (VkDeviceSize)MAX_UBO_SLOTS_PER_FRAME * UBO_SLOT_STRIDE;
        if (!createBuffer(uboSize, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                          f.ubo, f.uboMem)) return false;
        pfnMapMemory(m_device, f.uboMem, 0, uboSize, 0, reinterpret_cast<void**>(&f.uboMapped));
    }
    VkFenceCreateInfo mfci = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    if (pfnCreateFence(m_device, &mfci, nullptr, &m_midFlushFence) != VK_SUCCESS) return false;
    return true;
}

bool VkBackend::createShaderModules() {
    VkShaderModuleCreateInfo vci = {};
    vci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    vci.codeSize = sizeof(kViewportVertSpv);
    vci.pCode = kViewportVertSpv;
    if (pfnCreateShaderModule(m_device, &vci, nullptr, &m_vertShader) != VK_SUCCESS) return false;

    VkShaderModuleCreateInfo fci = {};
    fci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    fci.codeSize = sizeof(kViewportFragSpv);
    fci.pCode = kViewportFragSpv;
    return pfnCreateShaderModule(m_device, &fci, nullptr, &m_fragShader) == VK_SUCCESS;
}

bool VkBackend::createDefaultWhiteTexture() {
    const uint8_t white[4] = { 255, 255, 255, 255 };
    createTexture(0, 1, 1, white, VK_FILTER_NEAREST, VK_FILTER_NEAREST);
    return m_textures.find(0) != m_textures.end();
}

bool VkBackend::init(HWND hwnd) {
    if (m_initialized) return true;
    LARGE_INTEGER freq, t0, t1;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    m_hwnd = hwnd;
    if (!loadVulkanFunctions()) return false;
    if (!createInstance()) return false;
    if (!createSurfaceAndDevice()) return false;
    // Create swapchain now if window already has non-zero size; otherwise create lazily on first frame.
    // On Intel iGPUs (or ENDORPHIN_GDI_PRESENT=1), bypass vkCreateSwapchainKHR completely and render
    // via our GPU offscreen target + fast GDI SetDIBitsToDevice (avoids Win10 Gen9 WSI deadlocks!).
    if (m_useGdiPresent) {
        if (!createRenderPasses()) return false;
        m_swapchainDirty = false;
        m_diag.presentMode = -1; // GDI blit present
    } else if (!createSwapchainAndDepth()) {
        // Still create render passes with default BGRA8 + depth format so pipelines/textures can initialize cleanly
        if (!createRenderPasses()) return false;
        m_swapchainDirty = true;
    }
    if (!createDescriptorResources()) return false;
    if (!createFrameResources()) return false;
    if (!createShaderModules()) return false;
    createSsaoResources();
    m_initialized = true;
    if (!createDefaultWhiteTexture()) { m_initialized = false; return false; }
    QueryPerformanceCounter(&t1);
    m_diag.initMs = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;
    flushDiagLog();
    return true;
}

void VkBackend::flushDiagLog() {
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&kViewportVertSpv), &self);
    WCHAR path[MAX_PATH * 2] = {};
    DWORD len = GetModuleFileNameW(self, path, MAX_PATH * 2);
    if (len == 0 || len >= MAX_PATH * 2 - 40) return;
    WCHAR* slash = path;
    for (WCHAR* p = path; *p; ++p) if (*p == L'\\' || *p == L'/') slash = p;
    wcscpy_s(slash + 1, 40, L"endorphin_vk_diag.log");

    FILE* fp = nullptr;
    _wfopen_s(&fp, path, L"w");
    if (!fp) return;
    fprintf(fp,
            "renderer=%s\n"
            "initMs=%.2f\n"
            "extent=%ux%u\n"
            "presentMode=%d\n"
            "frames=%u\n"
            "lastFrameCpuMs=%.3f\n"
            "lastFrameDynamicVerts=%u\n"
            "lastFrameStaticVerts=%u\n"
            "lastFrameDraws=%u\n"
            "lastFrameStaticDraws=%u\n"
            "lastFrameUboSlots=%u\n"
            "vramSlabs=%u\n"
            "vramReuses=%u\n"
            "midFrameFlushes=%u\n"
            "uploadBatches=%u\n"
            "uploadCopies=%u\n"
            "bakeRejected=%u\n"
            "lastRejectedCmd=%u\n"
            "totalDroppedVerts=%u\n"
            "totalDroppedDraws=%u\n"
            "nestedNewListBlocked=%u\n"
            "lastBlendDraws=%u\n"
            "lastDepthNoWriteDraws=%u\n"
            "lastCullFrontDraws=%u\n"
            "lastCullBackDraws=%u\n"
            "lastCullNoneDraws=%u\n"
            "lastPolyLineDraws=%u\n"
            "lastStage=%s\n",
            m_rendererStr.c_str(),
            m_diag.initMs,
            m_extent.width, m_extent.height,
            m_diag.presentMode,
            m_diag.frameCount,
            m_diag.lastFrameCpuMs,
            m_diag.lastFrameVerts,
            m_diag.lastStaticVerts,
            m_diag.lastFrameDraws,
            m_diag.lastStaticDraws,
            m_diag.lastFrameUboSlots,
            m_diag.vramSlabs,
            m_diag.vramReuses,
            m_diag.midFrameFlushes,
            m_diag.uploadBatches,
            m_diag.uploadCopies,
            m_diag.bakeRejected,
            m_diag.lastRejectedCmd,
            m_diag.totalDroppedVerts,
            m_diag.totalDroppedDraws,
            m_diag.nestedNewListBlocked,
            m_diag.lastBlendDraws,
            m_diag.lastDepthNoWriteDraws,
            m_diag.lastCullFrontDraws,
            m_diag.lastCullBackDraws,
            m_diag.lastCullNoneDraws,
            m_diag.lastPolyLineDraws,
            m_diag.lastStage ? m_diag.lastStage : "none");
    fclose(fp);
}

void VkBackend::shutdown() {
    if (!m_device) return;
    pfnDeviceWaitIdle(m_device);
    destroyOffscreenCapture();
    destroySsaoResources();

    for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        m_deferredFrees[i].clear();
        m_frames[i].pendingUploads.clear();
        if (m_frames[i].uploadStagingMem) {
            pfnUnmapMemory(m_device, m_frames[i].uploadStagingMem);
            m_frames[i].uploadStagingMapped = nullptr;
        }
        if (m_frames[i].uploadStaging) { pfnDestroyBuffer(m_device, m_frames[i].uploadStaging, nullptr); m_frames[i].uploadStaging = VK_NULL_HANDLE; }
        if (m_frames[i].uploadStagingMem) { pfnFreeMemory(m_device, m_frames[i].uploadStagingMem, nullptr); m_frames[i].uploadStagingMem = VK_NULL_HANDLE; }
        m_frames[i].uploadStagingSize = 0;
        m_frames[i].uploadStagingCursor = 0;
    }
    if (m_midFlushFence) { pfnDestroyFence(m_device, m_midFlushFence, nullptr); m_midFlushFence = VK_NULL_HANDLE; }

    for (auto& s : m_staticSlabs) {
        if (s.buffer) pfnDestroyBuffer(m_device, s.buffer, nullptr);
        if (s.memory) pfnFreeMemory(m_device, s.memory, nullptr);
    }
    m_staticSlabs.clear();

    for (auto& kv : m_textures) {
        auto& t = kv.second;
        if (t.sampler) pfnDestroySampler(m_device, t.sampler, nullptr);
        if (t.view) pfnDestroyImageView(m_device, t.view, nullptr);
        if (t.image) pfnDestroyImage(m_device, t.image, nullptr);
        if (t.memory) pfnFreeMemory(m_device, t.memory, nullptr);
    }
    m_textures.clear();

    for (auto& kv : m_pipelines) pfnDestroyPipeline(m_device, kv.second, nullptr);
    m_pipelines.clear();

    if (m_vertShader) { pfnDestroyShaderModule(m_device, m_vertShader, nullptr); m_vertShader = VK_NULL_HANDLE; }
    if (m_fragShader) { pfnDestroyShaderModule(m_device, m_fragShader, nullptr); m_fragShader = VK_NULL_HANDLE; }

    for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        auto& f = m_frames[i];
        if (f.vbMem) { pfnUnmapMemory(m_device, f.vbMem); pfnFreeMemory(m_device, f.vbMem, nullptr); f.vbMem = VK_NULL_HANDLE; }
        if (f.vb) { pfnDestroyBuffer(m_device, f.vb, nullptr); f.vb = VK_NULL_HANDLE; }
        if (f.uboMem) { pfnUnmapMemory(m_device, f.uboMem); pfnFreeMemory(m_device, f.uboMem, nullptr); f.uboMem = VK_NULL_HANDLE; }
        if (f.ubo) { pfnDestroyBuffer(m_device, f.ubo, nullptr); f.ubo = VK_NULL_HANDLE; }
        if (f.inFlight) { pfnDestroyFence(m_device, f.inFlight, nullptr); f.inFlight = VK_NULL_HANDLE; }
        if (f.imageAvailable) { pfnDestroySemaphore(m_device, f.imageAvailable, nullptr); f.imageAvailable = VK_NULL_HANDLE; }
        if (f.renderFinished) { pfnDestroySemaphore(m_device, f.renderFinished, nullptr); f.renderFinished = VK_NULL_HANDLE; }
        if (f.cmdPool) { pfnDestroyCommandPool(m_device, f.cmdPool, nullptr); f.cmdPool = VK_NULL_HANDLE; }
    }
    if (m_uploadPool) { pfnDestroyCommandPool(m_device, m_uploadPool, nullptr); m_uploadPool = VK_NULL_HANDLE; }

    if (m_pipeLayout) { pfnDestroyPipelineLayout(m_device, m_pipeLayout, nullptr); m_pipeLayout = VK_NULL_HANDLE; }
    if (m_descPool) { pfnDestroyDescriptorPool(m_device, m_descPool, nullptr); m_descPool = VK_NULL_HANDLE; }
    if (m_descLayout) { pfnDestroyDescriptorSetLayout(m_device, m_descLayout, nullptr); m_descLayout = VK_NULL_HANDLE; }

    destroySwapchainAndDepth();
    if (m_renderPassLoad) { pfnDestroyRenderPass(m_device, m_renderPassLoad, nullptr); m_renderPassLoad = VK_NULL_HANDLE; }
    if (m_renderPass) { pfnDestroyRenderPass(m_device, m_renderPass, nullptr); m_renderPass = VK_NULL_HANDLE; }

    pfnDestroyDevice(m_device, nullptr);
    m_device = VK_NULL_HANDLE;
    if (m_surface) { pfnDestroySurfaceKHR(m_instance, m_surface, nullptr); m_surface = VK_NULL_HANDLE; }
    if (m_instance) { pfnDestroyInstance(m_instance, nullptr); m_instance = VK_NULL_HANDLE; }
    if (m_vkDll) { FreeLibrary(m_vkDll); m_vkDll = nullptr; }
    m_initialized = false;
}

VkCommandBuffer VkBackend::beginOneTimeCmd() {
    VkCommandBufferAllocateInfo ai = {};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = m_uploadPool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    pfnAllocateCommandBuffers(m_device, &ai, &cmd);
    VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    pfnBeginCommandBuffer(cmd, &bi);
    return cmd;
}

void VkBackend::endOneTimeCmd(VkCommandBuffer cmd) {
    pfnEndCommandBuffer(cmd);
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    pfnQueueSubmit(m_queue, 1, &si, VK_NULL_HANDLE);
    pfnQueueWaitIdle(m_queue);
    pfnFreeCommandBuffers(m_device, m_uploadPool, 1, &cmd);
}

void VkBackend::uploadToImage(VkImage image, uint32_t xoff, uint32_t yoff, uint32_t w, uint32_t h,
                              const uint8_t* rgba, VkImageLayout oldLayout) {
    VkDeviceSize sz = (VkDeviceSize)w * h * 4;
    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory stagingMem = VK_NULL_HANDLE;
    if (!createBuffer(sz, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                      staging, stagingMem)) return;

    void* ptr = nullptr;
    pfnMapMemory(m_device, stagingMem, 0, sz, 0, &ptr);
    memcpy(ptr, rgba, (size_t)sz);
    pfnUnmapMemory(m_device, stagingMem);

    VkCommandBuffer cmd = beginOneTimeCmd();
    VkImageMemoryBarrier b1 = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    b1.oldLayout = oldLayout;
    b1.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b1.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b1.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b1.image = image;
    b1.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    b1.srcAccessMask = (oldLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) ? VK_ACCESS_SHADER_READ_BIT : 0;
    b1.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    pfnCmdPipelineBarrier(cmd,
                          (oldLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                          VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b1);

    VkBufferImageCopy region = {};
    region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.imageOffset = { (int32_t)xoff, (int32_t)yoff, 0 };
    region.imageExtent = { w, h, 1 };
    pfnCmdCopyBufferToImage(cmd, staging, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    VkImageMemoryBarrier b2 = b1;
    b2.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b2.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    b2.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b2.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    pfnCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                          0, 0, nullptr, 0, nullptr, 1, &b2);

    endOneTimeCmd(cmd);
    pfnDestroyBuffer(m_device, staging, nullptr);
    pfnFreeMemory(m_device, stagingMem, nullptr);
}

void VkBackend::updateTextureDescriptorSets(VkTextureObj& tex) {
    for (int f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
        VkDescriptorBufferInfo bi = { m_frames[f].ubo, 0, sizeof(SceneUBO) };
        VkDescriptorImageInfo ii = { tex.sampler, tex.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };

        VkWriteDescriptorSet writes[2] = {};
        writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[0].dstSet = tex.descSets[f];
        writes[0].dstBinding = 0;
        writes[0].descriptorCount = 1;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        writes[0].pBufferInfo = &bi;

        writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[1].dstSet = tex.descSets[f];
        writes[1].dstBinding = 1;
        writes[1].descriptorCount = 1;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[1].pImageInfo = &ii;

        pfnUpdateDescriptorSets(m_device, 2, writes, 0, nullptr);
    }
}

void VkBackend::rebuildSamplerIfNeeded(VkTextureObj& tex) {
    if (!tex.samplerDirty) return;
    pfnDeviceWaitIdle(m_device);
    if (tex.sampler) pfnDestroySampler(m_device, tex.sampler, nullptr);
    VkSamplerCreateInfo sci = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    sci.magFilter = tex.magFilter;
    sci.minFilter = tex.minFilter;
    sci.addressModeU = tex.wrapS;
    sci.addressModeV = tex.wrapT;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    pfnCreateSampler(m_device, &sci, nullptr, &tex.sampler);
    updateTextureDescriptorSets(tex);
    tex.samplerDirty = false;
}

uint32_t VkBackend::createTexture(uint32_t texId, uint32_t w, uint32_t h, const uint8_t* rgbaData,
                                  VkFilter minF, VkFilter magF,
                                  VkSamplerAddressMode wrapS, VkSamplerAddressMode wrapT) {
    if (!m_initialized || w == 0 || h == 0) return 0;

    auto it = m_textures.find(texId);
    if (it != m_textures.end()) {
        // Reuse existing image if dimensions match
        if (it->second.width == w && it->second.height == h) {
            if (rgbaData) uploadToImage(it->second.image, 0, 0, w, h, rgbaData, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            return texId;
        }
        destroyTexture(texId);
    }

    VkTextureObj tex;
    tex.width = w;
    tex.height = h;
    tex.minFilter = minF;
    tex.magFilter = magF;
    tex.wrapS = wrapS;
    tex.wrapT = wrapT;

    VkImageCreateInfo ici = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = VK_FORMAT_R8G8B8A8_UNORM;
    ici.extent = { w, h, 1 };
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (pfnCreateImage(m_device, &ici, nullptr, &tex.image) != VK_SUCCESS) return 0;

    VkMemoryRequirements req = {};
    pfnGetImageMemoryRequirements(m_device, tex.image, &req);
    VkMemoryAllocateInfo mai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, req.size,
                                 findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
    if (pfnAllocateMemory(m_device, &mai, nullptr, &tex.memory) != VK_SUCCESS) return 0;
    pfnBindImageMemory(m_device, tex.image, tex.memory, 0);

    if (rgbaData) {
        uploadToImage(tex.image, 0, 0, w, h, rgbaData, VK_IMAGE_LAYOUT_UNDEFINED);
    } else {
        std::vector<uint8_t> zeros((size_t)w * h * 4, 0);
        uploadToImage(tex.image, 0, 0, w, h, zeros.data(), VK_IMAGE_LAYOUT_UNDEFINED);
    }

    VkImageViewCreateInfo ivci = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    ivci.image = tex.image;
    ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    ivci.format = VK_FORMAT_R8G8B8A8_UNORM;
    ivci.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    pfnCreateImageView(m_device, &ivci, nullptr, &tex.view);

    VkSamplerCreateInfo sci = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    sci.magFilter = magF;
    sci.minFilter = minF;
    sci.addressModeU = wrapS;
    sci.addressModeV = wrapT;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    pfnCreateSampler(m_device, &sci, nullptr, &tex.sampler);

    VkDescriptorSetLayout layouts[MAX_FRAMES_IN_FLIGHT] = { m_descLayout, m_descLayout };
    VkDescriptorSetAllocateInfo dsai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    dsai.descriptorPool = m_descPool;
    dsai.descriptorSetCount = MAX_FRAMES_IN_FLIGHT;
    dsai.pSetLayouts = layouts;
    pfnAllocateDescriptorSets(m_device, &dsai, tex.descSets);

    updateTextureDescriptorSets(tex);
    m_textures[texId] = tex;
    return texId;
}

void VkBackend::updateTextureSubRegion(uint32_t texId, int xoff, int yoff, uint32_t w, uint32_t h, const uint8_t* rgbaData) {
    auto it = m_textures.find(texId);
    if (it == m_textures.end() || !rgbaData || w == 0 || h == 0) return;
    if (xoff < 0 || yoff < 0 || (uint32_t)xoff + w > it->second.width || (uint32_t)yoff + h > it->second.height) return;
    uploadToImage(it->second.image, (uint32_t)xoff, (uint32_t)yoff, w, h, rgbaData, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void VkBackend::setTextureParams(uint32_t texId, VkFilter minF, VkFilter magF,
                                 VkSamplerAddressMode wrapS, VkSamplerAddressMode wrapT) {
    auto it = m_textures.find(texId);
    if (it == m_textures.end()) return;
    auto& t = it->second;
    if (t.minFilter != minF || t.magFilter != magF || t.wrapS != wrapS || t.wrapT != wrapT) {
        t.minFilter = minF;
        t.magFilter = magF;
        t.wrapS = wrapS;
        t.wrapT = wrapT;
        t.samplerDirty = true;
    }
}

void VkBackend::destroyTexture(uint32_t texId) {
    auto it = m_textures.find(texId);
    if (it == m_textures.end()) return;
    pfnDeviceWaitIdle(m_device);
    auto& t = it->second;
    if (t.descSets[0]) pfnFreeDescriptorSets(m_device, m_descPool, MAX_FRAMES_IN_FLIGHT, t.descSets);
    if (t.sampler) pfnDestroySampler(m_device, t.sampler, nullptr);
    if (t.view) pfnDestroyImageView(m_device, t.view, nullptr);
    if (t.image) pfnDestroyImage(m_device, t.image, nullptr);
    if (t.memory) pfnFreeMemory(m_device, t.memory, nullptr);
    m_textures.erase(it);
}

VkPipeline VkBackend::getOrCreatePipeline(const PipelineStateKey& key) {
    uint64_t packed = key.pack();
    auto it = m_pipelines.find(packed);
    if (it != m_pipelines.end()) return it->second;

    VkPipelineShaderStageCreateInfo stages[2] = {};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = m_vertShader;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = m_fragShader;
    stages[1].pName = "main";

    VkVertexInputBindingDescription binding = { 0, sizeof(VkVert), VK_VERTEX_INPUT_RATE_VERTEX };
    VkVertexInputAttributeDescription attrs[6] = {
        { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(VkVert, pos) },
        { 1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(VkVert, normal) },
        { 2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(VkVert, color) },
        { 3, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(VkVert, uv) },
        { 4, 0, VK_FORMAT_R32_UINT, offsetof(VkVert, flags) },
        { 5, 0, VK_FORMAT_R32_SFLOAT, offsetof(VkVert, lineDist) },
    };

    VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &binding;
    vi.vertexAttributeDescriptionCount = 6;
    vi.pVertexAttributeDescriptions = attrs;

    VkPrimitiveTopology topo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    if (key.topology == 1) topo = VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    else if (key.topology == 2) topo = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;

    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    ia.topology = topo;

    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.polygonMode = (key.polygonMode == 1 && m_supportedFeatures.fillModeNonSolid)
                     ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
    if (key.cullMode == 1) rs.cullMode = VK_CULL_MODE_FRONT_BIT;
    else if (key.cullMode == 2) rs.cullMode = VK_CULL_MODE_BACK_BIT;
    else rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = (key.frontFace == 1) ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.depthBiasEnable = key.depthBias ? VK_TRUE : VK_FALSE;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    static const VkCompareOp kCompareOps[8] = {
        VK_COMPARE_OP_NEVER, VK_COMPARE_OP_LESS, VK_COMPARE_OP_EQUAL, VK_COMPARE_OP_LESS_OR_EQUAL,
        VK_COMPARE_OP_GREATER, VK_COMPARE_OP_NOT_EQUAL, VK_COMPARE_OP_GREATER_OR_EQUAL, VK_COMPARE_OP_ALWAYS
    };
    VkPipelineDepthStencilStateCreateInfo ds = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
    ds.depthTestEnable = key.depthTest ? VK_TRUE : VK_FALSE;
    ds.depthWriteEnable = key.depthWrite ? VK_TRUE : VK_FALSE;
    ds.depthCompareOp = kCompareOps[key.depthOp & 7];

    VkPipelineColorBlendAttachmentState cba = {};
    cba.colorWriteMask = key.colorWrite
        ? (VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT)
        : 0;
    cba.blendEnable = key.blendEnable ? VK_TRUE : VK_FALSE;
    cba.srcColorBlendFactor = (VkBlendFactor)key.blendSrc;
    cba.dstColorBlendFactor = (VkBlendFactor)key.blendDst;
    cba.colorBlendOp = VK_BLEND_OP_ADD;
    cba.srcAlphaBlendFactor = (VkBlendFactor)key.blendSrc;
    cba.dstAlphaBlendFactor = (VkBlendFactor)key.blendDst;
    cba.alphaBlendOp = VK_BLEND_OP_ADD;

    VkPipelineColorBlendStateCreateInfo cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;

    VkDynamicState dynStates[] = {
        VK_DYNAMIC_STATE_VIEWPORT,
        VK_DYNAMIC_STATE_SCISSOR,
        VK_DYNAMIC_STATE_LINE_WIDTH,
        VK_DYNAMIC_STATE_DEPTH_BIAS,
        VK_DYNAMIC_STATE_BLEND_CONSTANTS,
    };
    VkPipelineDynamicStateCreateInfo dyn = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dyn.dynamicStateCount = 5;
    dyn.pDynamicStates = dynStates;

    VkGraphicsPipelineCreateInfo pci = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    pci.stageCount = 2;
    pci.pStages = stages;
    pci.pVertexInputState = &vi;
    pci.pInputAssemblyState = &ia;
    pci.pViewportState = &vp;
    pci.pRasterizationState = &rs;
    pci.pMultisampleState = &ms;
    pci.pDepthStencilState = &ds;
    pci.pColorBlendState = &cb;
    pci.pDynamicState = &dyn;
    pci.layout = m_pipeLayout;
    pci.renderPass = m_renderPass;
    pci.subpass = 0;

    VkPipeline pipe = VK_NULL_HANDLE;
    if (pfnCreateGraphicsPipelines(m_device, VK_NULL_HANDLE, 1, &pci, nullptr, &pipe) == VK_SUCCESS) {
        m_pipelines[packed] = pipe;
    }
    return pipe;
}

bool VkBackend::ensureOffscreenTarget(uint32_t w, uint32_t h) {
    if (!m_initialized || w == 0 || h == 0) return false;
    uint32_t maxDim = maxOffscreenDim();
    if (w > maxDim || h > maxDim) return false;
    if (m_offscreenFB != VK_NULL_HANDLE && m_offscreenExtent.width == w && m_offscreenExtent.height == h) {
        return true;
    }

    destroyOffscreenCapture();
    if (!m_renderPass && !createRenderPasses()) return false;

    // Offscreen color image (same format as swapchain so all pipelines & m_renderPass match 1:1!)
    VkImageCreateInfo cici = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    cici.imageType = VK_IMAGE_TYPE_2D;
    cici.format = m_colorFormat;
    cici.extent = { w, h, 1 };
    cici.mipLevels = 1;
    cici.arrayLayers = 1;
    cici.samples = VK_SAMPLE_COUNT_1_BIT;
    cici.tiling = VK_IMAGE_TILING_OPTIMAL;
    cici.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    cici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    cici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (pfnCreateImage(m_device, &cici, nullptr, &m_offscreenColorImg) != VK_SUCCESS) {
        destroyOffscreenCapture();
        return false;
    }

    VkMemoryRequirements creq = {};
    pfnGetImageMemoryRequirements(m_device, m_offscreenColorImg, &creq);
    VkMemoryAllocateInfo cmai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    cmai.allocationSize = creq.size;
    cmai.memoryTypeIndex = findMemoryType(creq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (pfnAllocateMemory(m_device, &cmai, nullptr, &m_offscreenColorMem) != VK_SUCCESS) {
        destroyOffscreenCapture();
        return false;
    }
    pfnBindImageMemory(m_device, m_offscreenColorImg, m_offscreenColorMem, 0);

    VkImageViewCreateInfo civci = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    civci.image = m_offscreenColorImg;
    civci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    civci.format = m_colorFormat;
    civci.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    if (pfnCreateImageView(m_device, &civci, nullptr, &m_offscreenColorView) != VK_SUCCESS) {
        destroyOffscreenCapture();
        return false;
    }

    // Offscreen depth image
    VkImageCreateInfo dici = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    dici.imageType = VK_IMAGE_TYPE_2D;
    dici.format = m_depthFormat;
    dici.extent = { w, h, 1 };
    dici.mipLevels = 1;
    dici.arrayLayers = 1;
    dici.samples = VK_SAMPLE_COUNT_1_BIT;
    dici.tiling = VK_IMAGE_TILING_OPTIMAL;
    dici.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    dici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    dici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (pfnCreateImage(m_device, &dici, nullptr, &m_offscreenDepthImg) != VK_SUCCESS) {
        destroyOffscreenCapture();
        return false;
    }

    VkMemoryRequirements dreq = {};
    pfnGetImageMemoryRequirements(m_device, m_offscreenDepthImg, &dreq);
    VkMemoryAllocateInfo dmai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    dmai.allocationSize = dreq.size;
    dmai.memoryTypeIndex = findMemoryType(dreq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (pfnAllocateMemory(m_device, &dmai, nullptr, &m_offscreenDepthMem) != VK_SUCCESS) {
        destroyOffscreenCapture();
        return false;
    }
    pfnBindImageMemory(m_device, m_offscreenDepthImg, m_offscreenDepthMem, 0);

    VkImageViewCreateInfo divci = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    divci.image = m_offscreenDepthImg;
    divci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    divci.format = m_depthFormat;
    divci.subresourceRange = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1 };
    if (pfnCreateImageView(m_device, &divci, nullptr, &m_offscreenDepthView) != VK_SUCCESS) {
        destroyOffscreenCapture();
        return false;
    }

    VkImageView views[2] = { m_offscreenColorView, m_offscreenDepthView };
    VkFramebufferCreateInfo fbci = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
    fbci.renderPass = m_renderPass;
    fbci.attachmentCount = 2;
    fbci.pAttachments = views;
    fbci.width = w;
    fbci.height = h;
    fbci.layers = 1;
    if (pfnCreateFramebuffer(m_device, &fbci, nullptr, &m_offscreenFB) != VK_SUCCESS) {
        destroyOffscreenCapture();
        return false;
    }

    if (m_ssaoRenderPass != VK_NULL_HANDLE) {
        VkFramebufferCreateInfo sfbci = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
        sfbci.renderPass = m_ssaoRenderPass;
        sfbci.attachmentCount = 1;
        sfbci.pAttachments = &m_offscreenColorView;
        sfbci.width = w;
        sfbci.height = h;
        sfbci.layers = 1;
        pfnCreateFramebuffer(m_device, &sfbci, nullptr, &m_ssaoOffscreenFB);
    }
    updateSsaoDepthDescriptor(true);

    VkDeviceSize bufSize = (VkDeviceSize)w * h * 4;
    // Prefer HOST_CACHED + HOST_COHERENT for 50x-100x faster CPU readback (avoids uncached WC PCIe stalls!)
    bool stagingOk = createBuffer(bufSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                                  VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
                                  m_offscreenStaging, m_offscreenStagingMem);
    if (!stagingOk) {
        stagingOk = createBuffer(bufSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                 m_offscreenStaging, m_offscreenStagingMem);
    }
    if (!stagingOk) {
        destroyOffscreenCapture();
        return false;
    }
    if (pfnMapMemory(m_device, m_offscreenStagingMem, 0, bufSize, 0,
                     reinterpret_cast<void**>(&m_offscreenStagingMapped)) != VK_SUCCESS) {
        destroyOffscreenCapture();
        return false;
    }
    m_offscreenStagingSize = bufSize;
    m_offscreenExtent = { w, h };
    return true;
}

bool VkBackend::beginOffscreenCapture(uint32_t w, uint32_t h) {
    if (!m_initialized) return false;
    if (m_frameActive && !m_frameIsOffscreen) {
        present();
    }
    if (!ensureOffscreenTarget(w, h)) return false;
    m_offscreenActive = true;
    return true;
}

void VkBackend::suspendOffscreenCapture() {
    if (m_frameActive && m_frameIsOffscreen) {
        present();
    }
    m_offscreenActive = false;
}

void VkBackend::destroyOffscreenCapture() {
    m_offscreenActive = false;
    m_offscreenDirectBGRA = false;
    m_offscreenStagingValid = false;
    if (m_frameActive && m_frameIsOffscreen) {
        present();
    }
    if (!m_device) return;
    if (m_offscreenFB || m_offscreenColorImg || m_offscreenDepthImg || m_offscreenStaging) {
        pfnDeviceWaitIdle(m_device);
    }
    if (m_offscreenStagingMem && m_offscreenStagingMapped) {
        pfnUnmapMemory(m_device, m_offscreenStagingMem);
        m_offscreenStagingMapped = nullptr;
    }
    if (m_offscreenStaging) { pfnDestroyBuffer(m_device, m_offscreenStaging, nullptr); m_offscreenStaging = VK_NULL_HANDLE; }
    if (m_offscreenStagingMem) { pfnFreeMemory(m_device, m_offscreenStagingMem, nullptr); m_offscreenStagingMem = VK_NULL_HANDLE; }
    m_offscreenStagingSize = 0;
    if (m_ssaoOffscreenFB) { pfnDestroyFramebuffer(m_device, m_ssaoOffscreenFB, nullptr); m_ssaoOffscreenFB = VK_NULL_HANDLE; }
    if (m_offscreenFB) { pfnDestroyFramebuffer(m_device, m_offscreenFB, nullptr); m_offscreenFB = VK_NULL_HANDLE; }
    if (m_offscreenDepthView) { pfnDestroyImageView(m_device, m_offscreenDepthView, nullptr); m_offscreenDepthView = VK_NULL_HANDLE; }
    if (m_offscreenDepthImg) { pfnDestroyImage(m_device, m_offscreenDepthImg, nullptr); m_offscreenDepthImg = VK_NULL_HANDLE; }
    if (m_offscreenDepthMem) { pfnFreeMemory(m_device, m_offscreenDepthMem, nullptr); m_offscreenDepthMem = VK_NULL_HANDLE; }
    if (m_offscreenColorView) { pfnDestroyImageView(m_device, m_offscreenColorView, nullptr); m_offscreenColorView = VK_NULL_HANDLE; }
    if (m_offscreenColorImg) { pfnDestroyImage(m_device, m_offscreenColorImg, nullptr); m_offscreenColorImg = VK_NULL_HANDLE; }
    if (m_offscreenColorMem) { pfnFreeMemory(m_device, m_offscreenColorMem, nullptr); m_offscreenColorMem = VK_NULL_HANDLE; }
    m_offscreenExtent = { 0, 0 };
}

bool VkBackend::ensureFrameStarted(const float clearColor[4], float clearDepth) {
    if (!m_initialized) return false;
    if (m_frameActive) return true;

    const bool useOffscreenMovie = (m_offscreenActive && m_offscreenFB != VK_NULL_HANDLE);
    bool useOffscreen = useOffscreenMovie;
    if (!useOffscreenMovie && m_useGdiPresent) {
        if (GetParent(m_hwnd) != nullptr && !IsWindowVisible(m_hwnd)) return false;
        RECT rc = {};
        GetClientRect(m_hwnd, &rc);
        uint32_t cw = (rc.right > rc.left) ? (uint32_t)(rc.right - rc.left) : 0;
        uint32_t ch = (rc.bottom > rc.top) ? (uint32_t)(rc.bottom - rc.top) : 0;
        if (cw == 0 || ch == 0) return false;
        if (!ensureOffscreenTarget(cw, ch)) return false;
        m_extent = { cw, ch };
        useOffscreen = true;
    } else if (!useOffscreenMovie) {
        if (GetParent(m_hwnd) != nullptr && !IsWindowVisible(m_hwnd)) return false;
        RECT rc = {};
        GetClientRect(m_hwnd, &rc);
        uint32_t cw = (rc.right > rc.left) ? (uint32_t)(rc.right - rc.left) : 0;
        uint32_t ch = (rc.bottom > rc.top) ? (uint32_t)(rc.bottom - rc.top) : 0;
        if (cw == 0 || ch == 0) return false;

        if (m_swapchainDirty || cw != m_extent.width || ch != m_extent.height) {
            if (!recreateSwapchain()) {
                flushDiagLog();
                return false;
            }
        }
    }

    auto& f = m_frames[m_curFrame];
    if (!f.fenceWaited) {
        pfnWaitForFences(m_device, 1, &f.inFlight, VK_TRUE, UINT64_MAX);
        // Reclaim any VRAM slices freed during this frame slot's previous execution (guaranteed idle on GPU now!)
        if (!m_deferredFrees[m_curFrame].empty()) {
            for (const auto& s : m_deferredFrees[m_curFrame]) {
                reclaimSliceToSlab(s);
            }
            m_deferredFrees[m_curFrame].clear();
        }
        pfnResetCommandPool(m_device, f.cmdPool, 0);
        f.fenceWaited = true;
    }

    if (!useOffscreen) {
        // Finite timeout (100 ms) so a stalled WSI driver (e.g. Intel Gen9 on Win10) never deadlocks the UI thread
        constexpr uint64_t kAcquireTimeoutNs = 100000000ULL;
        if (m_diag.frameCount == 0) { m_diag.lastStage = "acquire"; flushDiagLog(); }
        VkResult res = pfnAcquireNextImageKHR(m_device, m_swapchain, kAcquireTimeoutNs, f.imageAvailable, VK_NULL_HANDLE, &m_curImageIdx);
        if (res == VK_ERROR_OUT_OF_DATE_KHR) {
            if (!recreateSwapchain()) return false;
            res = pfnAcquireNextImageKHR(m_device, m_swapchain, kAcquireTimeoutNs, f.imageAvailable, VK_NULL_HANDLE, &m_curImageIdx);
        }
        if (res != VK_SUCCESS && res != VK_SUBOPTIMAL_KHR) {
            if (m_diag.frameCount == 0) { m_diag.lastStage = "acquire_fail"; flushDiagLog(); }
            return false;
        }
    }

    if (m_qpcFreq.QuadPart == 0) QueryPerformanceFrequency(&m_qpcFreq);
    QueryPerformanceCounter(&m_frameStartQpc);

    pfnResetFences(m_device, 1, &f.inFlight);
    f.vbCursor = 0;
    f.uboCursor = 0;
    f.hasLastUbo = false;
    m_midFlushedThisFrame = false;
    m_boundVB = VK_NULL_HANDLE;
    m_boundPipe = VK_NULL_HANDLE;
    m_curDynVerts = 0;
    m_curFrameDraws = 0;
    m_curStaticDraws = 0;
    m_curStaticVerts = 0;
    m_curBlendDraws = 0;
    m_curDepthNoWriteDraws = 0;
    m_curCullFrontDraws = 0;
    m_curCullBackDraws = 0;
    m_curCullNoneDraws = 0;
    m_curPolyLineDraws = 0;
    m_ssaoViews.clear();
    m_shadowDraws.clear();
    m_shadowMapRendered = false;

    VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    pfnBeginCommandBuffer(f.cmdBuf, &bi);

    VkClearValue clears[2] = {};
    clears[0].color.float32[0] = clearColor[0];
    clears[0].color.float32[1] = clearColor[1];
    clears[0].color.float32[2] = clearColor[2];
    clears[0].color.float32[3] = clearColor[3];
    clears[1].depthStencil.depth = clearDepth;
    clears[1].depthStencil.stencil = 0;

    m_frameIsOffscreen = useOffscreen;

    VkRenderPassBeginInfo rpbi = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
    rpbi.renderPass = m_renderPass;
    rpbi.framebuffer = activeFramebuffer();
    rpbi.renderArea.offset = { 0, 0 };
    rpbi.renderArea.extent = activeExtent();
    rpbi.clearValueCount = 2;
    rpbi.pClearValues = clears;
    pfnCmdBeginRenderPass(f.cmdBuf, &rpbi, VK_SUBPASS_CONTENTS_INLINE);

    VkDeviceSize zeroOff = 0;
    pfnCmdBindVertexBuffers(f.cmdBuf, 0, 1, &f.vb, &zeroOff);
    m_boundVB = f.vb;

    m_frameActive = true;
    return true;
}

void VkBackend::clearAttachments(uint32_t glMask, const float clearColor[4], float clearDepth,
                                 bool scissorEnabled, int sx, int sy, int sw, int sh) {
    if (!m_initialized) return;
    if (!m_frameActive) {
        if (!ensureFrameStarted(clearColor, clearDepth)) return;
        // Render pass just started with full color + depth clear!
        if (!scissorEnabled) return;
    }

    VkClearAttachment atts[2] = {};
    uint32_t count = 0;
    if (glMask & 0x00004000u) { // GL_COLOR_BUFFER_BIT
        atts[count].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        atts[count].colorAttachment = 0;
        atts[count].clearValue.color.float32[0] = clearColor[0];
        atts[count].clearValue.color.float32[1] = clearColor[1];
        atts[count].clearValue.color.float32[2] = clearColor[2];
        atts[count].clearValue.color.float32[3] = clearColor[3];
        count++;
    }
    if (glMask & 0x00000100u) { // GL_DEPTH_BUFFER_BIT
        atts[count].aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        atts[count].clearValue.depthStencil.depth = clearDepth;
        atts[count].clearValue.depthStencil.stencil = 0;
        count++;
    }
    if (count == 0) return;

    VkExtent2D ext = activeExtent();
    VkClearRect rect = {};
    rect.layerCount = 1;
    if (scissorEnabled) {
        int x0 = std::clamp(sx, 0, (int)ext.width);
        int yTop = std::clamp((int)ext.height - (sy + sh), 0, (int)ext.height);
        int x1 = std::clamp(sx + sw, x0, (int)ext.width);
        int yBot = std::clamp((int)ext.height - sy, yTop, (int)ext.height);
        rect.rect.offset = { x0, yTop };
        rect.rect.extent = { (uint32_t)(x1 - x0), (uint32_t)(yBot - yTop) };
    } else {
        rect.rect.offset = { 0, 0 };
        rect.rect.extent = ext;
    }
    if (rect.rect.extent.width == 0 || rect.rect.extent.height == 0) return;
    pfnCmdClearAttachments(m_frames[m_curFrame].cmdBuf, count, atts, 1, &rect);
}

bool VkBackend::midFrameFlush() {
    if (!m_initialized || !m_frameActive) return false;
    auto& f = m_frames[m_curFrame];

    pfnCmdEndRenderPass(f.cmdBuf);
    pfnEndCommandBuffer(f.cmdBuf);

    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    if (!m_frameIsOffscreen && !m_midFlushedThisFrame) {
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &f.imageAvailable;
        si.pWaitDstStageMask = &waitStage;
        m_midFlushedThisFrame = true;
    }
    VkCommandBuffer cmds[2] = {};
    uint32_t cmdCount = 0;
    if (!f.pendingUploads.empty()) {
        recordFrameUploadCmdBuf(f);
        cmds[cmdCount++] = f.uploadCmdBuf;
    }
    cmds[cmdCount++] = f.cmdBuf;

    si.commandBufferCount = cmdCount;
    si.pCommandBuffers = cmds;
    pfnQueueSubmit(m_queue, 1, &si, m_midFlushFence);
    pfnWaitForFences(m_device, 1, &m_midFlushFence, VK_TRUE, UINT64_MAX);
    pfnResetFences(m_device, 1, &m_midFlushFence);

    f.pendingUploads.clear();
    f.uploadStagingCursor = 0;
    if (!m_shadowDraws.empty()) {
        VkBuffer dynVb = f.vb;
        m_shadowDraws.erase(
            std::remove_if(m_shadowDraws.begin(), m_shadowDraws.end(),
                           [dynVb](const ShadowDrawCmd& d) { return d.vb == dynVb; }),
            m_shadowDraws.end());
    }
    pfnResetCommandPool(m_device, f.cmdPool, 0);
    f.vbCursor = 0;
    f.uboCursor = 0;
    f.hasLastUbo = false;
    m_boundVB = VK_NULL_HANDLE;
    m_boundPipe = VK_NULL_HANDLE;

    VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    pfnBeginCommandBuffer(f.cmdBuf, &bi);

    VkRenderPassBeginInfo rpbi = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
    rpbi.renderPass = m_renderPassLoad;
    rpbi.framebuffer = activeFramebuffer();
    rpbi.renderArea.offset = { 0, 0 };
    rpbi.renderArea.extent = activeExtent();
    pfnCmdBeginRenderPass(f.cmdBuf, &rpbi, VK_SUBPASS_CONTENTS_INLINE);

    VkDeviceSize zeroOff = 0;
    pfnCmdBindVertexBuffers(f.cmdBuf, 0, 1, &f.vb, &zeroOff);
    m_boundVB = f.vb;
    m_diag.midFrameFlushes++;
    return true;
}

VkVert* VkBackend::reserveVerts(uint32_t count, uint32_t& outFirstVertex) {
    if (!m_frameActive || count == 0) return nullptr;
    if (count > MAX_VERTS_PER_FRAME) {
        m_diag.totalDroppedVerts += count;
        return nullptr;
    }
    auto& f = m_frames[m_curFrame];
    if (f.vbCursor + count > MAX_VERTS_PER_FRAME || f.uboCursor >= MAX_UBO_SLOTS_PER_FRAME - 1) {
        if (!midFrameFlush()) {
            m_diag.totalDroppedVerts += count;
            return nullptr;
        }
    }
    outFirstVertex = f.vbCursor;
    f.vbCursor += count;
    m_curDynVerts += count;
    return f.vbMapped + outFirstVertex;
}

void VkBackend::submitDraw(const PipelineStateKey& key,
                           const SceneUBO& ubo,
                           uint32_t texId,
                           int vx, int vy, int vw, int vh,
                           bool scissorEnabled, int sx, int sy, int sw, int sh,
                           float lineWidth,
                           float depthBiasFactor, float depthBiasUnits,
                           const float blendConst[4],
                           uint32_t firstVertex, uint32_t vertexCount) {
    if (!m_frameActive || vertexCount == 0 || vw <= 0 || vh <= 0) return;

    auto& f = m_frames[m_curFrame];
    uint32_t dynOffset = 0;
    if (f.hasLastUbo && memcmp(&f.lastUbo, &ubo, sizeof(SceneUBO)) == 0) {
        dynOffset = f.lastUboDynOffset;
    } else {
        if (f.uboCursor >= MAX_UBO_SLOTS_PER_FRAME) {
            m_diag.totalDroppedDraws++;
            return;
        }
        dynOffset = f.uboCursor * UBO_SLOT_STRIDE;
        memcpy(f.uboMapped + dynOffset, &ubo, sizeof(SceneUBO));
        f.lastUbo = ubo;
        f.lastUboDynOffset = dynOffset;
        f.hasLastUbo = true;
        f.uboCursor++;
    }

    VkPipeline pipe = getOrCreatePipeline(key);
    if (!pipe) { m_diag.totalDroppedDraws++; return; }

    auto it = m_textures.find(texId);
    if (it == m_textures.end()) it = m_textures.find(0);
    if (it == m_textures.end()) { m_diag.totalDroppedDraws++; return; }
    rebuildSamplerIfNeeded(it->second);

    m_curFrameDraws++;
    recordSsaoView(vx, vy, vw, vh, key, ubo);
    recordShadowDraw(f.vb, firstVertex, vertexCount, key, ubo, nullptr);
    if (key.blendEnable) m_curBlendDraws++;
    if (!key.depthWrite) m_curDepthNoWriteDraws++;
    if (key.cullMode == 1) m_curCullFrontDraws++;
    else if (key.cullMode == 2) m_curCullBackDraws++;
    else m_curCullNoneDraws++;
    if (key.polygonMode == 1) m_curPolyLineDraws++;

    VkCommandBuffer cmd = f.cmdBuf;
    if (m_boundVB != f.vb) {
        VkDeviceSize zeroOff = 0;
        pfnCmdBindVertexBuffers(cmd, 0, 1, &f.vb, &zeroOff);
        m_boundVB = f.vb;
    }
    if (m_boundPipe != pipe) {
        pfnCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        m_boundPipe = pipe;
    }
    pfnCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeLayout,
                             0, 1, &it->second.descSets[m_curFrame], 1, &dynOffset);

    PushConst idPc = {};
    idPc.modelView[0] = idPc.modelView[5] = idPc.modelView[10] = idPc.modelView[15] = 1.0f;
    pfnCmdPushConstants(cmd, m_pipeLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(PushConst), &idPc);

    // Negative viewport height (Vulkan 1.1+) flips Y to match OpenGL 1:1 with exact winding order!
    VkExtent2D ext = activeExtent();
    VkViewport vp = {};
    vp.x = (float)vx;
    vp.y = (float)((int)ext.height - vy);
    vp.width = (float)vw;
    vp.height = -(float)vh;
    vp.minDepth = 0.0f;
    vp.maxDepth = 1.0f;
    pfnCmdSetViewport(cmd, 0, 1, &vp);

    VkRect2D sc = {};
    if (scissorEnabled) {
        int x0 = std::clamp(sx, 0, (int)ext.width);
        int yTop = std::clamp((int)ext.height - (sy + sh), 0, (int)ext.height);
        int x1 = std::clamp(sx + sw, x0, (int)ext.width);
        int yBot = std::clamp((int)ext.height - sy, yTop, (int)ext.height);
        sc.offset = { x0, yTop };
        sc.extent = { (uint32_t)(x1 - x0), (uint32_t)(yBot - yTop) };
    } else {
        sc.offset = { 0, 0 };
        sc.extent = ext;
    }
    pfnCmdSetScissor(cmd, 0, 1, &sc);

    float lw = 1.0f;
    if (m_supportedFeatures.wideLines) {
        lw = std::clamp(lineWidth, m_limits.lineWidthRange[0], m_limits.lineWidthRange[1]);
    }
    pfnCmdSetLineWidth(cmd, lw);
    // Reversed-Z: negate polygon offset so positive GL offset pushes fragments away from camera (toward 0.0)
    pfnCmdSetDepthBias(cmd, -depthBiasUnits, 0.0f, -depthBiasFactor);
    pfnCmdSetBlendConstants(cmd, blendConst);
    pfnCmdDraw(cmd, vertexCount, 1, firstVertex, 0);
}

void VkBackend::reclaimSliceToSlab(const StaticVramSlice& slice) {
    if (!slice.valid() || slice.slabIdx >= m_staticSlabs.size()) return;
    m_diag.vramReuses++;
    auto& slab = m_staticSlabs[slice.slabIdx];
    VramFreeRange nr = { slice.firstVertex, slice.vertexCount };

    // Insert sorted by offset and coalesce adjacent ranges
    auto it = slab.freeList.begin();
    while (it != slab.freeList.end() && it->offset < nr.offset) ++it;
    it = slab.freeList.insert(it, nr);

    // Coalesce with previous
    if (it != slab.freeList.begin()) {
        auto prev = it - 1;
        if (prev->offset + prev->count == it->offset) {
            prev->count += it->count;
            it = slab.freeList.erase(it);
            --it;
        }
    }
    // Coalesce with next
    if (it + 1 != slab.freeList.end()) {
        auto next = it + 1;
        if (it->offset + it->count == next->offset) {
            it->count += next->count;
            slab.freeList.erase(next);
        }
    }
    // Trim tail range directly into slab.cursor
    while (!slab.freeList.empty()) {
        auto& back = slab.freeList.back();
        if (back.offset + back.count == slab.cursor) {
            slab.cursor = back.offset;
            slab.freeList.pop_back();
        } else {
            break;
        }
    }
}

void VkBackend::freeStaticVerts(const StaticVramSlice& slice) {
    if (!m_initialized || !slice.valid() || slice.slabIdx >= m_staticSlabs.size()) return;
    if (m_frameActive || m_diag.frameCount > 0 || !m_frames[m_curFrame].pendingUploads.empty()) {
        m_deferredFrees[m_curFrame].push_back(slice);
    } else {
        reclaimSliceToSlab(slice);
    }
}

bool VkBackend::uploadStaticVerts(const VkVert* verts, uint32_t count, StaticVramSlice& outSlice) {
    outSlice = {};
    if (!m_initialized || !verts || count == 0 || count > STATIC_SLAB_VERTS) return false;

    auto& curF = m_frames[m_curFrame];
    if (!m_frameActive && !curF.fenceWaited) {
        pfnWaitForFences(m_device, 1, &curF.inFlight, VK_TRUE, UINT64_MAX);
        if (!m_deferredFrees[m_curFrame].empty()) {
            for (const auto& s : m_deferredFrees[m_curFrame]) {
                reclaimSliceToSlab(s);
            }
            m_deferredFrees[m_curFrame].clear();
        }
        pfnResetCommandPool(m_device, curF.cmdPool, 0);
        curF.fenceWaited = true;
    }

    uint32_t slabIdx = UINT32_MAX;
    uint32_t firstVert = 0;
    size_t freeIdx = SIZE_MAX;

    // Step 1: First-fit search in free lists of existing slabs
    for (uint32_t i = 0; i < (uint32_t)m_staticSlabs.size(); ++i) {
        auto& fl = m_staticSlabs[i].freeList;
        for (size_t j = 0; j < fl.size(); ++j) {
            if (fl[j].count >= count) {
                slabIdx = i;
                firstVert = fl[j].offset;
                freeIdx = j;
                break;
            }
        }
        if (slabIdx != UINT32_MAX) break;
    }

    // Step 2: Linear bump allocation in existing slabs
    if (slabIdx == UINT32_MAX) {
        for (uint32_t i = 0; i < (uint32_t)m_staticSlabs.size(); ++i) {
            if (m_staticSlabs[i].cursor + count <= STATIC_SLAB_VERTS) {
                slabIdx = i;
                firstVert = m_staticSlabs[i].cursor;
                break;
            }
        }
    }

    // Step 3: If between frames and we have deferred frees, drain them now before allocating a new slab
    if (slabIdx == UINT32_MAX && !m_frameActive) {
        bool anyDeferred = false;
        for (int f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
            if (!m_deferredFrees[f].empty()) { anyDeferred = true; break; }
        }
        if (anyDeferred) {
            flushFrameUploadsSync(curF);
            pfnDeviceWaitIdle(m_device);
            for (int f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
                for (const auto& s : m_deferredFrees[f]) reclaimSliceToSlab(s);
                m_deferredFrees[f].clear();
            }
            for (uint32_t i = 0; i < (uint32_t)m_staticSlabs.size(); ++i) {
                auto& fl = m_staticSlabs[i].freeList;
                for (size_t j = 0; j < fl.size(); ++j) {
                    if (fl[j].count >= count) {
                        slabIdx = i;
                        firstVert = fl[j].offset;
                        freeIdx = j;
                        break;
                    }
                }
                if (slabIdx != UINT32_MAX) break;
                if (m_staticSlabs[i].cursor + count <= STATIC_SLAB_VERTS) {
                    slabIdx = i;
                    firstVert = m_staticSlabs[i].cursor;
                    break;
                }
            }
        }
    }

    // Step 4: Allocate a new DEVICE_LOCAL VRAM slab (0 bytes of 32-bit CPU address space!)
    if (slabIdx == UINT32_MAX) {
        if (m_staticSlabs.size() >= MAX_STATIC_SLABS) return false;
        StaticVramSlab slab = {};
        VkDeviceSize slabBytes = (VkDeviceSize)STATIC_SLAB_VERTS * sizeof(VkVert);
        if (!createBuffer(slabBytes,
                          VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                          VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                          slab.buffer, slab.memory)) {
            return false;
        }
        slabIdx = (uint32_t)m_staticSlabs.size();
        m_staticSlabs.push_back(std::move(slab));
        m_diag.vramSlabs = (uint32_t)m_staticSlabs.size();
        firstVert = 0;
    }

    VkDeviceSize copyBytes = (VkDeviceSize)count * sizeof(VkVert);
    VkDeviceSize dstOffset = (VkDeviceSize)firstVert * sizeof(VkVert);
    if (!ensureFrameUploadStaging(curF, copyBytes)) return false;

    VkDeviceSize srcOffset = curF.uploadStagingCursor;
    memcpy(curF.uploadStagingMapped + srcOffset, verts, (size_t)copyBytes);
    curF.pendingUploads.push_back({ slabIdx, srcOffset, dstOffset, copyBytes });
    curF.uploadStagingCursor = (srcOffset + copyBytes + 15) & ~VkDeviceSize(15);

    auto& slab = m_staticSlabs[slabIdx];

    if (freeIdx != SIZE_MAX) {
        auto& entry = slab.freeList[freeIdx];
        if (entry.count == count) {
            slab.freeList.erase(slab.freeList.begin() + freeIdx);
        } else {
            entry.offset += count;
            entry.count -= count;
        }
    } else {
        slab.cursor = firstVert + count;
    }

    outSlice.slabIdx = slabIdx;
    outSlice.firstVertex = firstVert;
    outSlice.vertexCount = count;
    return true;
}

void VkBackend::submitStaticDraw(const StaticVramSlice& slice,
                                 const PushConst& pc,
                                 const PipelineStateKey& key,
                                 const SceneUBO& ubo,
                                 uint32_t texId,
                                 int vx, int vy, int vw, int vh,
                                 bool scissorEnabled, int sx, int sy, int sw, int sh,
                                 float lineWidth,
                                 float depthBiasFactor, float depthBiasUnits,
                                 const float blendConst[4]) {
    if (!m_frameActive || !slice.valid() || slice.slabIdx >= m_staticSlabs.size() || vw <= 0 || vh <= 0) return;

    auto& f = m_frames[m_curFrame];
    uint32_t dynOffset = 0;
    if (f.hasLastUbo && memcmp(&f.lastUbo, &ubo, sizeof(SceneUBO)) == 0) {
        dynOffset = f.lastUboDynOffset;
    } else {
        if (f.uboCursor >= MAX_UBO_SLOTS_PER_FRAME) {
            if (!midFrameFlush()) {
                m_diag.totalDroppedDraws++;
                return;
            }
        }
        dynOffset = f.uboCursor * UBO_SLOT_STRIDE;
        memcpy(f.uboMapped + dynOffset, &ubo, sizeof(SceneUBO));
        f.lastUbo = ubo;
        f.lastUboDynOffset = dynOffset;
        f.hasLastUbo = true;
        f.uboCursor++;
    }

    VkPipeline pipe = getOrCreatePipeline(key);
    if (!pipe) { m_diag.totalDroppedDraws++; return; }

    auto it = m_textures.find(texId);
    if (it == m_textures.end()) it = m_textures.find(0);
    if (it == m_textures.end()) { m_diag.totalDroppedDraws++; return; }
    rebuildSamplerIfNeeded(it->second);

    m_curFrameDraws++;
    m_curStaticDraws++;
    m_curStaticVerts += slice.vertexCount;
    recordSsaoView(vx, vy, vw, vh, key, ubo);
    recordShadowDraw(m_staticSlabs[slice.slabIdx].buffer, slice.firstVertex, slice.vertexCount, key, ubo, pc.modelView);
    if (key.blendEnable) m_curBlendDraws++;
    if (!key.depthWrite) m_curDepthNoWriteDraws++;
    if (key.cullMode == 1) m_curCullFrontDraws++;
    else if (key.cullMode == 2) m_curCullBackDraws++;
    else m_curCullNoneDraws++;
    if (key.polygonMode == 1) m_curPolyLineDraws++;

    VkCommandBuffer cmd = f.cmdBuf;
    VkBuffer slabBuf = m_staticSlabs[slice.slabIdx].buffer;
    if (m_boundVB != slabBuf) {
        VkDeviceSize zeroOff = 0;
        pfnCmdBindVertexBuffers(cmd, 0, 1, &slabBuf, &zeroOff);
        m_boundVB = slabBuf;
    }
    if (m_boundPipe != pipe) {
        pfnCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        m_boundPipe = pipe;
    }
    pfnCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeLayout,
                             0, 1, &it->second.descSets[m_curFrame], 1, &dynOffset);

    VkExtent2D ext = activeExtent();
    VkViewport vp = {};
    vp.x = (float)vx;
    vp.y = (float)((int)ext.height - vy);
    vp.width = (float)vw;
    vp.height = -(float)vh;
    vp.minDepth = 0.0f;
    vp.maxDepth = 1.0f;
    pfnCmdSetViewport(cmd, 0, 1, &vp);

    VkRect2D sc = {};
    if (scissorEnabled) {
        int x0 = std::clamp(sx, 0, (int)ext.width);
        int yTop = std::clamp((int)ext.height - (sy + sh), 0, (int)ext.height);
        int x1 = std::clamp(sx + sw, x0, (int)ext.width);
        int yBot = std::clamp((int)ext.height - sy, yTop, (int)ext.height);
        sc.offset = { x0, yTop };
        sc.extent = { (uint32_t)(x1 - x0), (uint32_t)(yBot - yTop) };
    } else {
        sc.offset = { 0, 0 };
        sc.extent = ext;
    }
    pfnCmdSetScissor(cmd, 0, 1, &sc);

    float lw = 1.0f;
    if (m_supportedFeatures.wideLines) {
        lw = std::clamp(lineWidth, m_limits.lineWidthRange[0], m_limits.lineWidthRange[1]);
    }
    pfnCmdSetLineWidth(cmd, lw);
    // Reversed-Z: negate polygon offset so positive GL offset pushes fragments away from camera (toward 0.0)
    pfnCmdSetDepthBias(cmd, -depthBiasUnits, 0.0f, -depthBiasFactor);
    pfnCmdSetBlendConstants(cmd, blendConst);
    pfnCmdPushConstants(cmd, m_pipeLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(PushConst), &pc);
    pfnCmdDraw(cmd, slice.vertexCount, 1, slice.firstVertex, 0);
}

void VkBackend::present() {
    if (!m_initialized || !m_frameActive) return;

    auto& f = m_frames[m_curFrame];
    pfnCmdEndRenderPass(f.cmdBuf);

    if ((isSsaoEnabled() || isSoftShadowsEnabled()) && m_ssaoPipeline != VK_NULL_HANDLE && !m_ssaoViews.empty()) {
        recordSsaoPass(f.cmdBuf);
    }

    if (m_frameIsOffscreen) {
        const bool doGdiBlit = (m_useGdiPresent && !m_offscreenActive &&
                                m_offscreenColorImg != VK_NULL_HANDLE &&
                                m_offscreenStaging != VK_NULL_HANDLE &&
                                m_offscreenStagingMapped != nullptr);
        if (doGdiBlit) {
            VkImageMemoryBarrier b1 = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
            b1.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            b1.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            b1.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b1.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b1.image = m_offscreenColorImg;
            b1.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            b1.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            b1.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            pfnCmdPipelineBarrier(f.cmdBuf, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                  0, 0, nullptr, 0, nullptr, 1, &b1);

            VkBufferImageCopy region = {};
            region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            region.imageExtent = { m_offscreenExtent.width, m_offscreenExtent.height, 1 };
            pfnCmdCopyImageToBuffer(f.cmdBuf, m_offscreenColorImg, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                    m_offscreenStaging, 1, &region);

            VkImageMemoryBarrier b2 = b1;
            b2.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            b2.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            b2.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            b2.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            pfnCmdPipelineBarrier(f.cmdBuf, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                  0, 0, nullptr, 0, nullptr, 1, &b2);
        }

        pfnEndCommandBuffer(f.cmdBuf);
        VkCommandBuffer cmds[2] = {};
        uint32_t cmdCount = 0;
        if (!f.pendingUploads.empty()) {
            recordFrameUploadCmdBuf(f);
            cmds[cmdCount++] = f.uploadCmdBuf;
        }
        cmds[cmdCount++] = f.cmdBuf;
        VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
        si.commandBufferCount = cmdCount;
        si.pCommandBuffers = cmds;
        if (doGdiBlit && m_diag.frameCount == 0) { m_diag.lastStage = "gdi_submit"; flushDiagLog(); }
        pfnQueueSubmit(m_queue, 1, &si, f.inFlight);
        f.pendingUploads.clear();
        f.uploadStagingCursor = 0;
        f.fenceWaited = false;

        if (doGdiBlit) {
            pfnWaitForFences(m_device, 1, &f.inFlight, VK_TRUE, 2000000000ULL);
            m_offscreenStagingValid = true;
            if (m_hwnd && IsWindow(m_hwnd)) {
                HDC hdc = GetDC(m_hwnd);
                if (hdc) {
                    BITMAPINFO bmi = {};
                    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
                    bmi.bmiHeader.biWidth       = static_cast<LONG>(m_offscreenExtent.width);
                    bmi.bmiHeader.biHeight      = -static_cast<LONG>(m_offscreenExtent.height); // top-down BGRA
                    bmi.bmiHeader.biPlanes      = 1;
                    bmi.bmiHeader.biBitCount    = 32;
                    bmi.bmiHeader.biCompression = BI_RGB;
                    SetDIBitsToDevice(hdc, 0, 0, m_offscreenExtent.width, m_offscreenExtent.height,
                                      0, 0, 0, m_offscreenExtent.height,
                                      m_offscreenStagingMapped, &bmi, DIB_RGB_COLORS);
                    ReleaseDC(m_hwnd, hdc);
                }
            }
            LARGE_INTEGER nowQpc = {};
            QueryPerformanceCounter(&nowQpc);
            if (m_qpcFreq.QuadPart > 0) {
                m_diag.lastFrameCpuMs = (double)(nowQpc.QuadPart - m_frameStartQpc.QuadPart) * 1000.0 / (double)m_qpcFreq.QuadPart;
            }
            m_diag.frameCount++;
            m_diag.lastFrameVerts = m_curDynVerts;
            m_diag.lastFrameDraws = m_curFrameDraws;
            m_diag.lastStaticDraws = m_curStaticDraws;
            m_diag.lastStaticVerts = m_curStaticVerts;
            m_diag.lastFrameUboSlots = f.uboCursor;
            m_diag.lastStage = "gdi_ok";
            if (m_diag.frameCount == 1 || (m_diag.frameCount % 30) == 0) {
                flushDiagLog();
            }
        }

        m_frameActive = false;
        m_frameIsOffscreen = false;
        m_curFrame = (m_curFrame + 1) % MAX_FRAMES_IN_FLIGHT;
        return;
    }

    // Transition swapchain image COLOR_ATTACHMENT_OPTIMAL -> PRESENT_SRC_KHR
    VkImageMemoryBarrier pb = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    pb.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    pb.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    pb.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    pb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    pb.image = m_swapImages[m_curImageIdx];
    pb.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    pb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    pb.dstAccessMask = 0;
    pfnCmdPipelineBarrier(f.cmdBuf,
                          VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                          VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                          0, 0, nullptr, 0, nullptr, 1, &pb);

    pfnEndCommandBuffer(f.cmdBuf);

    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    if (!m_midFlushedThisFrame) {
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &f.imageAvailable;
        si.pWaitDstStageMask = &waitStage;
    }
    VkCommandBuffer cmds[2] = {};
    uint32_t cmdCount = 0;
    if (!f.pendingUploads.empty()) {
        recordFrameUploadCmdBuf(f);
        cmds[cmdCount++] = f.uploadCmdBuf;
    }
    cmds[cmdCount++] = f.cmdBuf;

    si.commandBufferCount = cmdCount;
    si.pCommandBuffers = cmds;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &f.renderFinished;
    if (m_diag.frameCount == 0) { m_diag.lastStage = "submit"; flushDiagLog(); }
    pfnQueueSubmit(m_queue, 1, &si, f.inFlight);
    f.pendingUploads.clear();
    f.uploadStagingCursor = 0;
    if (!m_shadowDraws.empty()) {
        VkBuffer dynVb = f.vb;
        m_shadowDraws.erase(
            std::remove_if(m_shadowDraws.begin(), m_shadowDraws.end(),
                           [dynVb](const ShadowDrawCmd& d) { return d.vb == dynVb; }),
            m_shadowDraws.end());
    }
    f.fenceWaited = false;

    VkPresentInfoKHR pi = { VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &f.renderFinished;
    pi.swapchainCount = 1;
    pi.pSwapchains = &m_swapchain;
    pi.pImageIndices = &m_curImageIdx;
    if (m_diag.frameCount == 0) { m_diag.lastStage = "present"; flushDiagLog(); }
    VkResult res = pfnQueuePresentKHR(m_queue, &pi);
    if (m_diag.frameCount == 0) { m_diag.lastStage = "ok"; }
    if (res == VK_ERROR_OUT_OF_DATE_KHR || res == VK_SUBOPTIMAL_KHR) {
        m_swapchainDirty = true;
    }

    LARGE_INTEGER nowQpc = {};
    QueryPerformanceCounter(&nowQpc);
    if (m_qpcFreq.QuadPart > 0) {
        m_diag.lastFrameCpuMs = (double)(nowQpc.QuadPart - m_frameStartQpc.QuadPart) * 1000.0 / (double)m_qpcFreq.QuadPart;
    }
    m_diag.frameCount++;
    m_diag.lastFrameVerts = m_curDynVerts;
    m_diag.lastFrameDraws = m_curFrameDraws;
    m_diag.lastStaticDraws = m_curStaticDraws;
    m_diag.lastStaticVerts = m_curStaticVerts;
    m_diag.lastFrameUboSlots = f.uboCursor;
    m_diag.lastBlendDraws = m_curBlendDraws;
    m_diag.lastDepthNoWriteDraws = m_curDepthNoWriteDraws;
    m_diag.lastCullFrontDraws = m_curCullFrontDraws;
    m_diag.lastCullBackDraws = m_curCullBackDraws;
    m_diag.lastCullNoneDraws = m_curCullNoneDraws;
    m_diag.lastPolyLineDraws = m_curPolyLineDraws;
    if (m_diag.frameCount == 1 || (m_diag.frameCount % 30) == 0) {
        flushDiagLog();
    }

    m_frameActive = false;
    m_curFrame = (m_curFrame + 1) % MAX_FRAMES_IN_FLIGHT;
}

const uint8_t* VkBackend::offscreenBGRA(uint32_t& outW, uint32_t& outH) const {
    outW = 0;
    outH = 0;
    const bool isBGRA = (m_colorFormat == VK_FORMAT_B8G8R8A8_UNORM || m_colorFormat == VK_FORMAT_B8G8R8A8_SRGB);
    if (!isBGRA || !m_offscreenStagingValid || !m_offscreenStagingMapped) return nullptr;
    outW = m_offscreenExtent.width;
    outH = m_offscreenExtent.height;
    return m_offscreenStagingMapped;
}

void VkBackend::readPixels(int x, int y, int w, int h, uint32_t glFormat, uint32_t glType, void* outPixels) {
    if (!m_initialized || !outPixels || w <= 0 || h <= 0) return;
    if (glType != 0x1401u) return; // GL_UNSIGNED_BYTE

    const bool readOffscreen = ((m_offscreenActive || m_useGdiPresent) && m_offscreenColorImg != VK_NULL_HANDLE && m_offscreenStagingMapped != nullptr);
    if (!readOffscreen && !m_canTransferSrc) return;

    uint32_t rw = 0, rh = 0;
    const uint8_t* src = nullptr;
    VkBuffer tempStaging = VK_NULL_HANDLE;
    VkDeviceMemory tempStagingMem = VK_NULL_HANDLE;

    if (readOffscreen) {
        rw = m_offscreenExtent.width;
        rh = m_offscreenExtent.height;
        m_offscreenStagingValid = false;
        if (m_frameActive && m_frameIsOffscreen) {
            // Fast single-submit path: end render pass + copy offscreen color -> HOST_CACHED staging
            // + live aspect-preserving GPU blit preview to the viewport swapchain in ONE submit!
            auto& f = m_frames[m_curFrame];
            pfnCmdEndRenderPass(f.cmdBuf);

            if ((isSsaoEnabled() || isSoftShadowsEnabled()) && m_ssaoPipeline != VK_NULL_HANDLE && !m_ssaoViews.empty()) {
                recordSsaoPass(f.cmdBuf);
            }

            VkImageMemoryBarrier b1 = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
            b1.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            b1.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            b1.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b1.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b1.image = m_offscreenColorImg;
            b1.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            b1.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            b1.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            pfnCmdPipelineBarrier(f.cmdBuf, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                  0, 0, nullptr, 0, nullptr, 1, &b1);

            VkBufferImageCopy region = {};
            region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            region.imageExtent = { rw, rh, 1 };
            pfnCmdCopyImageToBuffer(f.cmdBuf, m_offscreenColorImg, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                    m_offscreenStaging, 1, &region);

            // Live frame-by-frame viewport preview blit (0.1ms GPU blit, zero extra 3D rendering!)
            uint32_t previewIdx = UINT32_MAX;
            bool doPreview = false;
            if (m_canTransferDst && m_swapchain != VK_NULL_HANDLE && !m_swapchainDirty &&
                m_extent.width > 0 && m_extent.height > 0 && pfnCmdBlitImage != nullptr &&
                m_hwnd && IsWindowVisible(m_hwnd) && !IsIconic(m_hwnd)) {
                VkResult acq = pfnAcquireNextImageKHR(m_device, m_swapchain, 50000000ull,
                                                      f.imageAvailable, VK_NULL_HANDLE, &previewIdx);
                if ((acq == VK_SUCCESS || acq == VK_SUBOPTIMAL_KHR) && previewIdx < m_swapImages.size()) {
                    doPreview = true;
                    VkImageMemoryBarrier sb1 = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
                    sb1.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                    sb1.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                    sb1.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    sb1.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    sb1.image = m_swapImages[previewIdx];
                    sb1.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
                    sb1.srcAccessMask = 0;
                    sb1.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                    pfnCmdPipelineBarrier(f.cmdBuf, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                          0, 0, nullptr, 0, nullptr, 1, &sb1);

                    // Fit offscreen aspect ratio cleanly into viewport (letterbox/pillarbox with dark bars if different)
                    double srcAsp = (double)rw / (double)rh;
                    double dstAsp = (double)m_extent.width / (double)m_extent.height;
                    int32_t dx0 = 0, dy0 = 0, dx1 = (int32_t)m_extent.width, dy1 = (int32_t)m_extent.height;
                    bool needClear = false;
                    if (fabs(srcAsp - dstAsp) > 0.01) {
                        needClear = true;
                        if (srcAsp > dstAsp) {
                            int32_t fitH = (int32_t)((double)m_extent.width / srcAsp + 0.5);
                            if (fitH < 1) fitH = 1;
                            if (fitH > (int32_t)m_extent.height) fitH = (int32_t)m_extent.height;
                            dy0 = ((int32_t)m_extent.height - fitH) / 2;
                            dy1 = dy0 + fitH;
                        } else {
                            int32_t fitW = (int32_t)((double)m_extent.height * srcAsp + 0.5);
                            if (fitW < 1) fitW = 1;
                            if (fitW > (int32_t)m_extent.width) fitW = (int32_t)m_extent.width;
                            dx0 = ((int32_t)m_extent.width - fitW) / 2;
                            dx1 = dx0 + fitW;
                        }
                    }
                    if (needClear && pfnCmdClearColorImage) {
                        VkClearColorValue dark = {};
                        dark.float32[0] = 0.06f; dark.float32[1] = 0.06f; dark.float32[2] = 0.07f; dark.float32[3] = 1.0f;
                        VkImageSubresourceRange clrRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
                        pfnCmdClearColorImage(f.cmdBuf, m_swapImages[previewIdx], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                              &dark, 1, &clrRange);
                    }

                    VkImageBlit blit = {};
                    blit.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
                    blit.srcOffsets[0] = { 0, 0, 0 };
                    blit.srcOffsets[1] = { (int32_t)rw, (int32_t)rh, 1 };
                    blit.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
                    blit.dstOffsets[0] = { dx0, dy0, 0 };
                    blit.dstOffsets[1] = { dx1, dy1, 1 };
                    pfnCmdBlitImage(f.cmdBuf,
                                    m_offscreenColorImg, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                    m_swapImages[previewIdx], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                    1, &blit, VK_FILTER_LINEAR);

                    VkImageMemoryBarrier sb2 = sb1;
                    sb2.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                    sb2.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
                    sb2.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                    sb2.dstAccessMask = 0;
                    pfnCmdPipelineBarrier(f.cmdBuf, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                                          0, 0, nullptr, 0, nullptr, 1, &sb2);
                } else if (acq == VK_ERROR_OUT_OF_DATE_KHR) {
                    m_swapchainDirty = true;
                }
            }

            VkImageMemoryBarrier b2 = b1;
            b2.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            b2.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            b2.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            b2.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            pfnCmdPipelineBarrier(f.cmdBuf, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                  0, 0, nullptr, 0, nullptr, 1, &b2);

            pfnEndCommandBuffer(f.cmdBuf);

            VkCommandBuffer cmds[2] = {};
            uint32_t cmdCount = 0;
            if (!f.pendingUploads.empty()) {
                recordFrameUploadCmdBuf(f);
                cmds[cmdCount++] = f.uploadCmdBuf;
            }
            cmds[cmdCount++] = f.cmdBuf;

            VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
            VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
            si.commandBufferCount = cmdCount;
            si.pCommandBuffers = cmds;
            if (doPreview) {
                si.waitSemaphoreCount = 1;
                si.pWaitSemaphores = &f.imageAvailable;
                si.pWaitDstStageMask = &waitStage;
                si.signalSemaphoreCount = 1;
                si.pSignalSemaphores = &f.renderFinished;
            }
            pfnQueueSubmit(m_queue, 1, &si, f.inFlight);

            if (doPreview) {
                VkPresentInfoKHR pi = { VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
                pi.waitSemaphoreCount = 1;
                pi.pWaitSemaphores = &f.renderFinished;
                pi.swapchainCount = 1;
                pi.pSwapchains = &m_swapchain;
                pi.pImageIndices = &previewIdx;
                VkResult pres = pfnQueuePresentKHR(m_queue, &pi);
                if (pres == VK_ERROR_OUT_OF_DATE_KHR || pres == VK_SUBOPTIMAL_KHR) {
                    m_swapchainDirty = true;
                }
            }

            pfnWaitForFences(m_device, 1, &f.inFlight, VK_TRUE, UINT64_MAX);
            pfnResetCommandPool(m_device, f.cmdPool, 0);
            f.pendingUploads.clear();
            f.uploadStagingCursor = 0;
            f.fenceWaited = true;
            m_frameActive = false;
            m_frameIsOffscreen = false;
            if (doPreview) {
                m_curFrame = (m_curFrame + 1) % MAX_FRAMES_IN_FLIGHT;
            }
        } else {
            if (m_frameActive) present();
            pfnDeviceWaitIdle(m_device);
            VkCommandBuffer cmd = beginOneTimeCmd();
            VkImageMemoryBarrier b1 = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
            b1.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            b1.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            b1.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b1.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b1.image = m_offscreenColorImg;
            b1.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            b1.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            b1.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            pfnCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                  0, 0, nullptr, 0, nullptr, 1, &b1);

            VkBufferImageCopy region = {};
            region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            region.imageExtent = { rw, rh, 1 };
            pfnCmdCopyImageToBuffer(cmd, m_offscreenColorImg, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                    m_offscreenStaging, 1, &region);

            VkImageMemoryBarrier b2 = b1;
            b2.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            b2.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            b2.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            b2.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            pfnCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                  0, 0, nullptr, 0, nullptr, 1, &b2);
            endOneTimeCmd(cmd);
        }
        src = m_offscreenStagingMapped;
        m_offscreenStagingValid = true;

        // Direct MP4 zero-conversion fast path: skip slow BGR24 swizzle + vertical flip into DIB!
        bool isBGRAFast = (m_colorFormat == VK_FORMAT_B8G8R8A8_UNORM || m_colorFormat == VK_FORMAT_B8G8R8A8_SRGB);
        if (m_offscreenDirectBGRA && isBGRAFast && x == 0 && y == 0 && w == (int)rw && h == (int)rh) {
            return;
        }
    } else {
        uint32_t imgIdx = m_curImageIdx;
        if (m_frameActive) {
            // Finish and present the active frame first so the image is in PRESENT_SRC_KHR and cleanly released
            present();
        }
        pfnDeviceWaitIdle(m_device);

        if (imgIdx >= m_swapImages.size()) return;
        rw = m_extent.width;
        rh = m_extent.height;
        VkDeviceSize bufSize = (VkDeviceSize)rw * rh * 4;

        bool tmpOk = createBuffer(bufSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                                  VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
                                  tempStaging, tempStagingMem);
        if (!tmpOk) {
            tmpOk = createBuffer(bufSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                 tempStaging, tempStagingMem);
        }
        if (!tmpOk) return;

        VkCommandBuffer cmd = beginOneTimeCmd();
        VkImageMemoryBarrier b1 = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
        b1.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        b1.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        b1.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b1.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b1.image = m_swapImages[imgIdx];
        b1.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        b1.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT;
        b1.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        pfnCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                              0, 0, nullptr, 0, nullptr, 1, &b1);

        VkBufferImageCopy region = {};
        region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        region.imageExtent = { rw, rh, 1 };
        pfnCmdCopyImageToBuffer(cmd, m_swapImages[imgIdx], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, tempStaging, 1, &region);

        VkImageMemoryBarrier b2 = b1;
        b2.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        b2.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        b2.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        b2.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT;
        pfnCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                              0, 0, nullptr, 0, nullptr, 1, &b2);
        endOneTimeCmd(cmd);

        uint8_t* mapped = nullptr;
        pfnMapMemory(m_device, tempStagingMem, 0, bufSize, 0, reinterpret_cast<void**>(&mapped));
        src = mapped;
    }

    int bpp = (glFormat == 0x1908u || glFormat == 0x80E1u) ? 4 : 3;
    int dstStride = (w * bpp + 3) & ~3; // default GL_PACK_ALIGNMENT = 4
    uint8_t* dst = reinterpret_cast<uint8_t*>(outPixels);

    bool isBGRA = (m_colorFormat == VK_FORMAT_B8G8R8A8_UNORM || m_colorFormat == VK_FORMAT_B8G8R8A8_SRGB);
    if (isBGRA && glFormat == 0x80E0u && x == 0 && y == 0 && w == (int)rw && h == (int)rh) {
        // Hot fast path for 24-bit BGR AVI movie capture (avoids per-pixel branch & bounds checks)
        for (int row = 0; row < h; ++row) {
            const uint8_t* s = src + (size_t)(rh - 1 - row) * rw * 4;
            uint8_t* d = dst + (size_t)row * dstStride;
            for (int col = 0; col < w; ++col) {
                d[0] = s[0];
                d[1] = s[1];
                d[2] = s[2];
                s += 4;
                d += 3;
            }
        }
    } else {
        for (int row = 0; row < h; ++row) {
            int glY = y + row;
            int fbY = (int)rh - 1 - glY; // OpenGL bottom-up -> Vulkan top-down
            uint8_t* dstRow = dst + (size_t)row * dstStride;
            if (fbY < 0 || fbY >= (int)rh) {
                memset(dstRow, 0, (size_t)w * bpp);
                continue;
            }
            const uint8_t* srcRow = src + (size_t)fbY * rw * 4;
            for (int col = 0; col < w; ++col) {
                int gx = x + col;
                uint8_t r = 0, g = 0, b = 0, a = 255;
                if (gx >= 0 && gx < (int)rw) {
                    const uint8_t* p = srcRow + (size_t)gx * 4;
                    if (isBGRA) { b = p[0]; g = p[1]; r = p[2]; a = p[3]; }
                    else        { r = p[0]; g = p[1]; b = p[2]; a = p[3]; }
                }
                uint8_t* d = dstRow + (size_t)col * bpp;
                if (glFormat == 0x1907u) { d[0] = r; d[1] = g; d[2] = b; }                  // GL_RGB
                else if (glFormat == 0x80E0u) { d[0] = b; d[1] = g; d[2] = r; }             // GL_BGR_EXT
                else if (glFormat == 0x1908u) { d[0] = r; d[1] = g; d[2] = b; d[3] = a; }   // GL_RGBA
                else if (glFormat == 0x80E1u) { d[0] = b; d[1] = g; d[2] = r; d[3] = a; }   // GL_BGRA_EXT
            }
        }
    }

    if (tempStagingMem) {
        pfnUnmapMemory(m_device, tempStagingMem);
        pfnDestroyBuffer(m_device, tempStaging, nullptr);
        pfnFreeMemory(m_device, tempStagingMem, nullptr);
    }
}


// ============================================================================
// Screen-Space Ambient Occlusion (SSAO) & Overhead Shadow Map Post-Pass
// ============================================================================
struct SsaoUboData {
    float invProj[16];
    float viewToLight[16];
    float vpRect[4];       // xy = vpTopLeftPx, zw = invVpSize
    float params[4];       // xy = invTexSize, z = worldRadius, w = AO intensity (0 = off)
    float shadowParams[4]; // xyz = view-space overhead light dir, w = shadow strength (0 = off)
};
static_assert(sizeof(SsaoUboData) == 176, "SsaoUboData must be 176 bytes");
static constexpr VkDeviceSize kSsaoUboStride = 256;

struct SsaoBlurPushConst {
    float texelAndVp[4]; // xy = invTexSize (1/w, 1/h)
};

bool VkBackend::createSsaoResources() {
    if (!m_device || !m_ssaoRenderPass || !m_ssaoRawRenderPass) return false;

    VkSamplerCreateInfo sci = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    sci.magFilter = VK_FILTER_NEAREST;
    sci.minFilter = VK_FILTER_NEAREST;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.maxLod = 1.0f;
    if (pfnCreateSampler(m_device, &sci, nullptr, &m_ssaoSampler) != VK_SUCCESS) return false;

    // Create 2048x2048 Overhead Shadow Map (D32_SFLOAT)
    {
        VkImageCreateInfo sici = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
        sici.imageType = VK_IMAGE_TYPE_2D;
        sici.format = m_depthFormat;
        sici.extent = { SHADOW_MAP_SIZE, SHADOW_MAP_SIZE, 1 };
        sici.mipLevels = 1;
        sici.arrayLayers = 1;
        sici.samples = VK_SAMPLE_COUNT_1_BIT;
        sici.tiling = VK_IMAGE_TILING_OPTIMAL;
        sici.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        sici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        sici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (pfnCreateImage(m_device, &sici, nullptr, &m_shadowImg) != VK_SUCCESS) return false;

        VkMemoryRequirements req = {};
        pfnGetImageMemoryRequirements(m_device, m_shadowImg, &req);
        VkMemoryAllocateInfo mai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        mai.allocationSize = req.size;
        mai.memoryTypeIndex = findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (pfnAllocateMemory(m_device, &mai, nullptr, &m_shadowMem) != VK_SUCCESS) return false;
        pfnBindImageMemory(m_device, m_shadowImg, m_shadowMem, 0);

        VkImageViewCreateInfo ivci = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        ivci.image = m_shadowImg;
        ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        ivci.format = m_depthFormat;
        ivci.subresourceRange = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1 };
        if (pfnCreateImageView(m_device, &ivci, nullptr, &m_shadowView) != VK_SUCCESS) return false;

        VkAttachmentDescription att = {};
        att.format = m_depthFormat;
        att.samples = VK_SAMPLE_COUNT_1_BIT;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        att.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkAttachmentReference depthRef = { 0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
        VkSubpassDescription subpass = {};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.pDepthStencilAttachment = &depthRef;

        VkSubpassDependency dep = {};
        dep.srcSubpass = 0;
        dep.dstSubpass = VK_SUBPASS_EXTERNAL;
        dep.srcStageMask = VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        dep.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        dep.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        dep.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

        VkRenderPassCreateInfo rpci = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
        rpci.attachmentCount = 1;
        rpci.pAttachments = &att;
        rpci.subpassCount = 1;
        rpci.pSubpasses = &subpass;
        rpci.dependencyCount = 1;
        rpci.pDependencies = &dep;
        if (pfnCreateRenderPass(m_device, &rpci, nullptr, &m_shadowRenderPass) != VK_SUCCESS) return false;

        VkFramebufferCreateInfo fbci = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
        fbci.renderPass = m_shadowRenderPass;
        fbci.attachmentCount = 1;
        fbci.pAttachments = &m_shadowView;
        fbci.width = SHADOW_MAP_SIZE;
        fbci.height = SHADOW_MAP_SIZE;
        fbci.layers = 1;
        if (pfnCreateFramebuffer(m_device, &fbci, nullptr, &m_shadowFB) != VK_SUCCESS) return false;

        // Shadow pass pipeline (depth-only, 1 vertex stage, 64-byte mat4 push constant)
        VkPushConstantRange spcr = { VK_SHADER_STAGE_VERTEX_BIT, 0, 64 };
        VkPipelineLayoutCreateInfo splci = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        splci.pushConstantRangeCount = 1;
        splci.pPushConstantRanges = &spcr;
        if (pfnCreatePipelineLayout(m_device, &splci, nullptr, &m_shadowPipeLayout) != VK_SUCCESS) return false;

        VkShaderModuleCreateInfo svci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
        svci.codeSize = sizeof(kShadowVertSpv);
        svci.pCode = kShadowVertSpv;
        if (pfnCreateShaderModule(m_device, &svci, nullptr, &m_shadowVertShader) != VK_SUCCESS) return false;

        VkPipelineShaderStageCreateInfo sStage = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO };
        sStage.stage = VK_SHADER_STAGE_VERTEX_BIT;
        sStage.module = m_shadowVertShader;
        sStage.pName = "main";

        VkVertexInputBindingDescription vbind = { 0, sizeof(VkVert), VK_VERTEX_INPUT_RATE_VERTEX };
        VkVertexInputAttributeDescription vattr = { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(VkVert, pos) };
        VkPipelineVertexInputStateCreateInfo svis = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
        svis.vertexBindingDescriptionCount = 1;
        svis.pVertexBindingDescriptions = &vbind;
        svis.vertexAttributeDescriptionCount = 1;
        svis.pVertexAttributeDescriptions = &vattr;

        VkPipelineInputAssemblyStateCreateInfo sias = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
        sias.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

        VkViewport svp = { 0.0f, 0.0f, (float)SHADOW_MAP_SIZE, (float)SHADOW_MAP_SIZE, 0.0f, 1.0f };
        VkRect2D ssc = { {0, 0}, {SHADOW_MAP_SIZE, SHADOW_MAP_SIZE} };
        VkPipelineViewportStateCreateInfo svps = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
        svps.viewportCount = 1;
        svps.pViewports = &svp;
        svps.scissorCount = 1;
        svps.pScissors = &ssc;

        VkPipelineRasterizationStateCreateInfo srs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
        srs.polygonMode = VK_POLYGON_MODE_FILL;
        srs.cullMode = VK_CULL_MODE_NONE;
        srs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        srs.depthBiasEnable = VK_TRUE;
        srs.depthBiasConstantFactor = 2.0f;
        srs.depthBiasSlopeFactor = 1.8f;
        srs.lineWidth = 1.0f;

        VkPipelineMultisampleStateCreateInfo sms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
        sms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

        VkPipelineDepthStencilStateCreateInfo sdss = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
        sdss.depthTestEnable = VK_TRUE;
        sdss.depthWriteEnable = VK_TRUE;
        sdss.depthCompareOp = VK_COMPARE_OP_LESS;

        VkPipelineColorBlendStateCreateInfo scbs = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
        scbs.attachmentCount = 0;

        VkGraphicsPipelineCreateInfo sgpci = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
        sgpci.stageCount = 1;
        sgpci.pStages = &sStage;
        sgpci.pVertexInputState = &svis;
        sgpci.pInputAssemblyState = &sias;
        sgpci.pViewportState = &svps;
        sgpci.pRasterizationState = &srs;
        sgpci.pMultisampleState = &sms;
        sgpci.pDepthStencilState = &sdss;
        sgpci.pColorBlendState = &scbs;
        sgpci.layout = m_shadowPipeLayout;
        sgpci.renderPass = m_shadowRenderPass;
        sgpci.subpass = 0;
        if (pfnCreateGraphicsPipelines(m_device, VK_NULL_HANDLE, 1, &sgpci, nullptr, &m_shadowPipeline) != VK_SUCCESS) return false;
    }

    // Create persistently-mapped SsaoUBO buffer (4 viewport slots x 256 bytes)
    if (!createBuffer(4 * kSsaoUboStride, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                      m_ssaoUboBuf, m_ssaoUboMem)) {
        return false;
    }
    void* mappedUbo = nullptr;
    if (pfnMapMemory(m_device, m_ssaoUboMem, 0, 4 * kSsaoUboStride, 0, &mappedUbo) != VK_SUCCESS) return false;
    m_ssaoUboMapped = reinterpret_cast<uint8_t*>(mappedUbo);

    // Pass 1 layout: binding 0 = uDepth, binding 1 = uShadowMap, binding 2 = SsaoUBO (dynamic)
    VkDescriptorSetLayoutBinding bRaw[3] = {};
    bRaw[0].binding = 0;
    bRaw[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bRaw[0].descriptorCount = 1;
    bRaw[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bRaw[1].binding = 1;
    bRaw[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bRaw[1].descriptorCount = 1;
    bRaw[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bRaw[2].binding = 2;
    bRaw[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    bRaw[2].descriptorCount = 1;
    bRaw[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo dslci = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    dslci.bindingCount = 3;
    dslci.pBindings = bRaw;
    if (pfnCreateDescriptorSetLayout(m_device, &dslci, nullptr, &m_ssaoDescLayout) != VK_SUCCESS) return false;

    // Pass 2 layout: binding 0 = uSsaoRaw, binding 1 = uDepth
    VkDescriptorSetLayoutBinding bBlur[2] = {};
    bBlur[0].binding = 0;
    bBlur[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bBlur[0].descriptorCount = 1;
    bBlur[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bBlur[1].binding = 1;
    bBlur[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bBlur[1].descriptorCount = 1;
    bBlur[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo bdslci = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    bdslci.bindingCount = 2;
    bdslci.pBindings = bBlur;
    if (pfnCreateDescriptorSetLayout(m_device, &bdslci, nullptr, &m_ssaoBlurDescLayout) != VK_SUCCESS) return false;

    VkDescriptorPoolSize ps[2] = {
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 8 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 4 }
    };
    VkDescriptorPoolCreateInfo dpci = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    dpci.maxSets = 3;
    dpci.poolSizeCount = 2;
    dpci.pPoolSizes = ps;
    if (pfnCreateDescriptorPool(m_device, &dpci, nullptr, &m_ssaoDescPool) != VK_SUCCESS) return false;

    VkDescriptorSetLayout layouts[3] = { m_ssaoDescLayout, m_ssaoDescLayout, m_ssaoBlurDescLayout };
    VkDescriptorSetAllocateInfo dsai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    dsai.descriptorPool = m_ssaoDescPool;
    dsai.descriptorSetCount = 3;
    dsai.pSetLayouts = layouts;
    VkDescriptorSet sets[3] = {};
    if (pfnAllocateDescriptorSets(m_device, &dsai, sets) != VK_SUCCESS) return false;
    m_ssaoDepthDescSet = sets[0];
    m_ssaoOffscreenDepthDescSet = sets[1];
    m_ssaoBlurDescSet = sets[2];

    // Pass 1 pipeline layout (raw SSAO + Shadow -> R8_UNORM, uses dynamic UBO)
    VkPipelineLayoutCreateInfo plci = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &m_ssaoDescLayout;
    if (pfnCreatePipelineLayout(m_device, &plci, nullptr, &m_ssaoPipeLayout) != VK_SUCCESS) return false;

    // Pass 2 pipeline layout (bilateral blur -> multiplicative blend onto color)
    VkPushConstantRange bpcr = {};
    bpcr.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bpcr.offset = 0;
    bpcr.size = sizeof(SsaoBlurPushConst);
    VkPipelineLayoutCreateInfo bplci = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    bplci.setLayoutCount = 1;
    bplci.pSetLayouts = &m_ssaoBlurDescLayout;
    bplci.pushConstantRangeCount = 1;
    bplci.pPushConstantRanges = &bpcr;
    if (pfnCreatePipelineLayout(m_device, &bplci, nullptr, &m_ssaoBlurPipeLayout) != VK_SUCCESS) return false;

    VkShaderModuleCreateInfo vci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    vci.codeSize = sizeof(kSsaoVertSpv);
    vci.pCode = kSsaoVertSpv;
    if (pfnCreateShaderModule(m_device, &vci, nullptr, &m_ssaoVertShader) != VK_SUCCESS) return false;

    VkShaderModuleCreateInfo fci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    fci.codeSize = sizeof(kSsaoFragSpv);
    fci.pCode = kSsaoFragSpv;
    if (pfnCreateShaderModule(m_device, &fci, nullptr, &m_ssaoFragShader) != VK_SUCCESS) return false;

    VkShaderModuleCreateInfo bfci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    bfci.codeSize = sizeof(kSsaoBlurFragSpv);
    bfci.pCode = kSsaoBlurFragSpv;
    if (pfnCreateShaderModule(m_device, &bfci, nullptr, &m_ssaoBlurFragShader) != VK_SUCCESS) return false;

    VkPipelineShaderStageCreateInfo stages[2] = {};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = m_ssaoVertShader;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = m_ssaoFragShader;
    stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vis = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ias = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    ias.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vps = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    vps.viewportCount = 1;
    vps.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo dss = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
    dss.depthTestEnable = VK_FALSE;
    dss.depthWriteEnable = VK_FALSE;

    VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo ds = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    ds.dynamicStateCount = 2;
    ds.pDynamicStates = dynStates;

    // Pass 1 pipeline: opaque write into R8_UNORM
    VkPipelineColorBlendAttachmentState cbaRaw = {};
    cbaRaw.blendEnable = VK_FALSE;
    cbaRaw.colorWriteMask = VK_COLOR_COMPONENT_R_BIT;
    VkPipelineColorBlendStateCreateInfo cbsRaw = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cbsRaw.attachmentCount = 1;
    cbsRaw.pAttachments = &cbaRaw;

    VkGraphicsPipelineCreateInfo gpci = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    gpci.stageCount = 2;
    gpci.pStages = stages;
    gpci.pVertexInputState = &vis;
    gpci.pInputAssemblyState = &ias;
    gpci.pViewportState = &vps;
    gpci.pRasterizationState = &rs;
    gpci.pMultisampleState = &ms;
    gpci.pDepthStencilState = &dss;
    gpci.pColorBlendState = &cbsRaw;
    gpci.pDynamicState = &ds;
    gpci.layout = m_ssaoPipeLayout;
    gpci.renderPass = m_ssaoRawRenderPass;
    gpci.subpass = 0;

    if (pfnCreateGraphicsPipelines(m_device, VK_NULL_HANDLE, 1, &gpci, nullptr, &m_ssaoPipeline) != VK_SUCCESS) {
        return false;
    }

    // Pass 2 pipeline: 5x5 bilateral blur + multiplicative blend onto scene color
    stages[1].module = m_ssaoBlurFragShader;
    VkPipelineColorBlendAttachmentState cbaBlur = {};
    cbaBlur.blendEnable = VK_TRUE;
    cbaBlur.srcColorBlendFactor = VK_BLEND_FACTOR_DST_COLOR;
    cbaBlur.dstColorBlendFactor = VK_BLEND_FACTOR_ZERO;
    cbaBlur.colorBlendOp = VK_BLEND_OP_ADD;
    cbaBlur.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    cbaBlur.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cbaBlur.alphaBlendOp = VK_BLEND_OP_ADD;
    cbaBlur.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
    VkPipelineColorBlendStateCreateInfo cbsBlur = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cbsBlur.attachmentCount = 1;
    cbsBlur.pAttachments = &cbaBlur;

    gpci.pColorBlendState = &cbsBlur;
    gpci.layout = m_ssaoBlurPipeLayout;
    gpci.renderPass = m_ssaoRenderPass;
    if (pfnCreateGraphicsPipelines(m_device, VK_NULL_HANDLE, 1, &gpci, nullptr, &m_ssaoBlurPipeline) != VK_SUCCESS) {
        return false;
    }

    if (m_depthView != VK_NULL_HANDLE) {
        updateSsaoDepthDescriptor(false);
    }
    return true;
}

bool VkBackend::ensureSsaoRawTarget(uint32_t w, uint32_t h) {
    if (!m_device || !m_ssaoRawRenderPass || w == 0 || h == 0) return false;
    if (m_ssaoRawImg && m_ssaoRawExtent.width == w && m_ssaoRawExtent.height == h) return true;
    pfnDeviceWaitIdle(m_device);
    destroySsaoRawTarget();

    VkImageCreateInfo ici = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = VK_FORMAT_R8_UNORM;
    ici.extent = { w, h, 1 };
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (pfnCreateImage(m_device, &ici, nullptr, &m_ssaoRawImg) != VK_SUCCESS) return false;

    VkMemoryRequirements req = {};
    pfnGetImageMemoryRequirements(m_device, m_ssaoRawImg, &req);
    VkMemoryAllocateInfo mai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (pfnAllocateMemory(m_device, &mai, nullptr, &m_ssaoRawMem) != VK_SUCCESS) {
        destroySsaoRawTarget();
        return false;
    }
    pfnBindImageMemory(m_device, m_ssaoRawImg, m_ssaoRawMem, 0);

    VkImageViewCreateInfo ivci = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    ivci.image = m_ssaoRawImg;
    ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    ivci.format = VK_FORMAT_R8_UNORM;
    ivci.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    if (pfnCreateImageView(m_device, &ivci, nullptr, &m_ssaoRawView) != VK_SUCCESS) {
        destroySsaoRawTarget();
        return false;
    }

    VkFramebufferCreateInfo fbci = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
    fbci.renderPass = m_ssaoRawRenderPass;
    fbci.attachmentCount = 1;
    fbci.pAttachments = &m_ssaoRawView;
    fbci.width = w;
    fbci.height = h;
    fbci.layers = 1;
    if (pfnCreateFramebuffer(m_device, &fbci, nullptr, &m_ssaoRawFB) != VK_SUCCESS) {
        destroySsaoRawTarget();
        return false;
    }

    m_ssaoRawExtent = { w, h };
    m_ssaoBlurBoundDepth = VK_NULL_HANDLE; // force descriptor refresh
    return true;
}

void VkBackend::destroySsaoRawTarget() {
    if (!m_device) return;
    if (m_ssaoRawFB)   { pfnDestroyFramebuffer(m_device, m_ssaoRawFB, nullptr); m_ssaoRawFB = VK_NULL_HANDLE; }
    if (m_ssaoRawView) { pfnDestroyImageView(m_device, m_ssaoRawView, nullptr); m_ssaoRawView = VK_NULL_HANDLE; }
    if (m_ssaoRawImg)  { pfnDestroyImage(m_device, m_ssaoRawImg, nullptr); m_ssaoRawImg = VK_NULL_HANDLE; }
    if (m_ssaoRawMem)  { pfnFreeMemory(m_device, m_ssaoRawMem, nullptr); m_ssaoRawMem = VK_NULL_HANDLE; }
    m_ssaoRawExtent = { 0, 0 };
    m_ssaoBlurBoundDepth = VK_NULL_HANDLE;
}

void VkBackend::destroySsaoResources() {
    if (!m_device) return;
    destroySsaoRawTarget();
    if (m_shadowPipeline)     { pfnDestroyPipeline(m_device, m_shadowPipeline, nullptr); m_shadowPipeline = VK_NULL_HANDLE; }
    if (m_shadowVertShader)   { pfnDestroyShaderModule(m_device, m_shadowVertShader, nullptr); m_shadowVertShader = VK_NULL_HANDLE; }
    if (m_shadowPipeLayout)   { pfnDestroyPipelineLayout(m_device, m_shadowPipeLayout, nullptr); m_shadowPipeLayout = VK_NULL_HANDLE; }
    if (m_shadowFB)           { pfnDestroyFramebuffer(m_device, m_shadowFB, nullptr); m_shadowFB = VK_NULL_HANDLE; }
    if (m_shadowRenderPass)   { pfnDestroyRenderPass(m_device, m_shadowRenderPass, nullptr); m_shadowRenderPass = VK_NULL_HANDLE; }
    if (m_shadowView)         { pfnDestroyImageView(m_device, m_shadowView, nullptr); m_shadowView = VK_NULL_HANDLE; }
    if (m_shadowImg)          { pfnDestroyImage(m_device, m_shadowImg, nullptr); m_shadowImg = VK_NULL_HANDLE; }
    if (m_shadowMem)          { pfnFreeMemory(m_device, m_shadowMem, nullptr); m_shadowMem = VK_NULL_HANDLE; }
    if (m_ssaoUboMapped && m_ssaoUboMem) { pfnUnmapMemory(m_device, m_ssaoUboMem); m_ssaoUboMapped = nullptr; }
    if (m_ssaoUboBuf)         { pfnDestroyBuffer(m_device, m_ssaoUboBuf, nullptr); m_ssaoUboBuf = VK_NULL_HANDLE; }
    if (m_ssaoUboMem)         { pfnFreeMemory(m_device, m_ssaoUboMem, nullptr); m_ssaoUboMem = VK_NULL_HANDLE; }
    if (m_ssaoBlurPipeline)   { pfnDestroyPipeline(m_device, m_ssaoBlurPipeline, nullptr); m_ssaoBlurPipeline = VK_NULL_HANDLE; }
    if (m_ssaoPipeline)       { pfnDestroyPipeline(m_device, m_ssaoPipeline, nullptr); m_ssaoPipeline = VK_NULL_HANDLE; }
    if (m_ssaoBlurFragShader) { pfnDestroyShaderModule(m_device, m_ssaoBlurFragShader, nullptr); m_ssaoBlurFragShader = VK_NULL_HANDLE; }
    if (m_ssaoVertShader)     { pfnDestroyShaderModule(m_device, m_ssaoVertShader, nullptr); m_ssaoVertShader = VK_NULL_HANDLE; }
    if (m_ssaoFragShader)     { pfnDestroyShaderModule(m_device, m_ssaoFragShader, nullptr); m_ssaoFragShader = VK_NULL_HANDLE; }
    if (m_ssaoBlurPipeLayout) { pfnDestroyPipelineLayout(m_device, m_ssaoBlurPipeLayout, nullptr); m_ssaoBlurPipeLayout = VK_NULL_HANDLE; }
    if (m_ssaoPipeLayout)     { pfnDestroyPipelineLayout(m_device, m_ssaoPipeLayout, nullptr); m_ssaoPipeLayout = VK_NULL_HANDLE; }
    if (m_ssaoDescPool)       { pfnDestroyDescriptorPool(m_device, m_ssaoDescPool, nullptr); m_ssaoDescPool = VK_NULL_HANDLE; }
    m_ssaoDepthDescSet = VK_NULL_HANDLE;
    m_ssaoOffscreenDepthDescSet = VK_NULL_HANDLE;
    m_ssaoBlurDescSet = VK_NULL_HANDLE;
    if (m_ssaoBlurDescLayout) { pfnDestroyDescriptorSetLayout(m_device, m_ssaoBlurDescLayout, nullptr); m_ssaoBlurDescLayout = VK_NULL_HANDLE; }
    if (m_ssaoDescLayout)     { pfnDestroyDescriptorSetLayout(m_device, m_ssaoDescLayout, nullptr); m_ssaoDescLayout = VK_NULL_HANDLE; }
    if (m_ssaoSampler)        { pfnDestroySampler(m_device, m_ssaoSampler, nullptr); m_ssaoSampler = VK_NULL_HANDLE; }
    for (auto fb : m_ssaoFramebuffers) {
        if (fb) pfnDestroyFramebuffer(m_device, fb, nullptr);
    }
    m_ssaoFramebuffers.clear();
    if (m_ssaoRawRenderPass)  { pfnDestroyRenderPass(m_device, m_ssaoRawRenderPass, nullptr); m_ssaoRawRenderPass = VK_NULL_HANDLE; }
    if (m_ssaoRenderPass)     { pfnDestroyRenderPass(m_device, m_ssaoRenderPass, nullptr); m_ssaoRenderPass = VK_NULL_HANDLE; }
}

void VkBackend::updateSsaoDepthDescriptor(bool offscreen) {
    if (!m_device || !m_ssaoSampler || !m_shadowView || !m_ssaoUboBuf) return;
    VkDescriptorSet dst = offscreen ? m_ssaoOffscreenDepthDescSet : m_ssaoDepthDescSet;
    VkImageView view = offscreen ? m_offscreenDepthView : m_depthView;
    if (!dst || !view) return;

    VkDescriptorImageInfo dii[2] = {};
    dii[0].sampler = m_ssaoSampler;
    dii[0].imageView = view;
    dii[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    dii[1].sampler = m_ssaoSampler;
    dii[1].imageView = m_shadowView;
    dii[1].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkDescriptorBufferInfo dbi = {};
    dbi.buffer = m_ssaoUboBuf;
    dbi.offset = 0;
    dbi.range = sizeof(SsaoUboData);

    VkWriteDescriptorSet w[3] = {};
    w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[0].dstSet = dst;
    w[0].dstBinding = 0;
    w[0].descriptorCount = 1;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[0].pImageInfo = &dii[0];

    w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[1].dstSet = dst;
    w[1].dstBinding = 1;
    w[1].descriptorCount = 1;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[1].pImageInfo = &dii[1];

    w[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[2].dstSet = dst;
    w[2].dstBinding = 2;
    w[2].descriptorCount = 1;
    w[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    w[2].pBufferInfo = &dbi;

    pfnUpdateDescriptorSets(m_device, 3, w, 0, nullptr);
    m_ssaoBlurBoundDepth = VK_NULL_HANDLE;
}

void VkBackend::updateSsaoBlurDescriptor(VkImageView depthView) {
    if (!m_device || !m_ssaoSampler || !m_ssaoBlurDescSet || !m_ssaoRawView || !depthView) return;
    if (m_ssaoBlurBoundDepth == depthView) return;

    VkDescriptorImageInfo dii[2] = {};
    dii[0].sampler = m_ssaoSampler;
    dii[0].imageView = m_ssaoRawView;
    dii[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    dii[1].sampler = m_ssaoSampler;
    dii[1].imageView = depthView;
    dii[1].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkWriteDescriptorSet w[2] = {};
    w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[0].dstSet = m_ssaoBlurDescSet;
    w[0].dstBinding = 0;
    w[0].descriptorCount = 1;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[0].pImageInfo = &dii[0];

    w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[1].dstSet = m_ssaoBlurDescSet;
    w[1].dstBinding = 1;
    w[1].descriptorCount = 1;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[1].pImageInfo = &dii[1];

    pfnUpdateDescriptorSets(m_device, 2, w, 0, nullptr);
    m_ssaoBlurBoundDepth = depthView;
}

void VkBackend::recordSsaoView(int vx, int vy, int vw, int vh, const PipelineStateKey& key, const SceneUBO& ubo) {
    if (!isSsaoEnabled() && !isSoftShadowsEnabled()) return;
    if (!key.depthTest || !key.depthWrite || vw < 64 || vh < 64) return;
    // Only capture 3D projections (perspective has proj[11] == -1; 3D ortho draws solid triangles)
    bool isPersp = (fabsf(ubo.proj[11] + 1.0f) < 0.01f && fabsf(ubo.proj[15]) < 0.01f);
    bool isOrtho3D = (!isPersp && key.topology == 0 && fabsf(ubo.proj[15] - 1.0f) < 0.01f && fabsf(ubo.proj[10]) > 1e-6f);
    if (!isPersp && !isOrtho3D) return;

    for (auto& e : m_ssaoViews) {
        if (e.vx == vx && e.vy == vy && e.vw == vw && e.vh == vh) {
            // Prefer perspective projection over ortho if both appear in the same rect
            if (isPersp && !e.isPersp) {
                memcpy(e.proj, ubo.proj, sizeof(e.proj));
                e.isPersp = true;
            }
            return;
        }
    }
    if (m_ssaoViews.size() < 4) {
        SsaoViewEntry e = {};
        e.vx = vx; e.vy = vy; e.vw = vw; e.vh = vh;
        memcpy(e.proj, ubo.proj, sizeof(e.proj));
        e.isPersp = isPersp;
        m_ssaoViews.push_back(e);
    }
}

void VkBackend::recordShadowDraw(VkBuffer vb, uint32_t firstVertex, uint32_t vertexCount,
                                 const PipelineStateKey& key, const SceneUBO& ubo, const float* staticModelMat) {
    if (!isSoftShadowsEnabled() || !m_shadowPipeline || !vb || vertexCount == 0) return;
    if (!key.depthTest || !key.depthWrite || key.topology != 0 || key.blendEnable) return;
    // Only capture 3D perspective draws (skip 2D HUD/UI/ortho overlays)
    if (fabsf(ubo.proj[11] + 1.0f) >= 0.01f || fabsf(ubo.proj[15]) >= 0.01f) return;
    if (m_shadowDraws.size() >= 8192u) return;

    ShadowDrawCmd cmd = {};
    cmd.vb = vb;
    cmd.firstVertex = firstVertex;
    cmd.vertexCount = vertexCount;
    if (staticModelMat) {
        memcpy(cmd.mv, staticModelMat, sizeof(cmd.mv));
    } else {
        // Dynamic vertices in f.vb are already pre-transformed into camera view space (identity MV)
        static const float kIdent[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
        memcpy(cmd.mv, kIdent, sizeof(cmd.mv));
    }
    m_shadowDraws.push_back(cmd);
}

void VkBackend::recordShadowMapPass(VkCommandBuffer cmd) {
    if (!m_shadowRenderPass || !m_shadowFB || !m_shadowPipeline) return;

    // Build overhead orthographic shadow matrix centered on camera focus point (16m x 16m coverage)
    bool hasMatrix = false;
    if (isSoftShadowsEnabled() && m_hasCamViewMat && !m_shadowDraws.empty()) {
        float invV[16];
        if (invertMat4f(m_camViewMat, invV)) {
            // Camera world position & forward vector (-Z in camera space)
            float camX = invV[12], camY = invV[13], camZ = invV[14];
            float fwdX = -invV[8], fwdY = -invV[9], fwdZ = -invV[10];
            // Center shadow box on where the camera ray hits the floor (y = 0),
            // clamped to [4m, 36m] so zoomed-out arena shots stay centered on the action
            // instead of sliding a shadow-box edge across nearby walls.
            float focusDist = 10.0f;
            if (fwdY < -0.08f && camY > 0.2f) {
                focusDist = -camY / fwdY;
                if (focusDist < 4.0f)  focusDist = 4.0f;
                if (focusDist > 36.0f) focusDist = 36.0f;
            }
            float cx = camX + fwdX * focusDist;
            float cy = 0.0f; // Fixed world floor reference so zooming/tilting NEVER pops roofs/cages in & out!
            float cz = camZ + fwdZ * focusDist;

            // 48m x 48m arena-scale coverage at 4096x4096 (1.17cm/texel - catches thin cage wires cleanly!)
            const float halfExt = 24.0f;
            const float texelWorld = (2.0f * halfExt) / (float)SHADOW_MAP_SIZE;
            cx = floorf(cx / texelWorld + 0.5f) * texelWorld;
            cz = floorf(cz / texelWorld + 0.5f) * texelWorld;

            // User-adjustable overhead light direction (azimuth 0..360 deg, tilt 0..55 deg from straight up)
            constexpr float kDeg2Rad = 0.0174532925f;
            float azRad   = g_vkShadowAzimuthDeg * kDeg2Rad;
            float tiltRad = g_vkShadowTiltDeg * kDeg2Rad;
            float sinT    = sinf(tiltRad);
            float lx = sinT * cosf(azRad);
            float ly = cosf(tiltRad);
            float lz = sinT * sinf(azRad);
            float lLen = sqrtf(lx * lx + ly * ly + lz * lz);
            if (lLen > 1e-5f) { lx /= lLen; ly /= lLen; lz /= lLen; }

            // Store view-space light dir for ssao.frag surface normal mask
            float vlx = m_camViewMat[0] * lx + m_camViewMat[4] * ly + m_camViewMat[8]  * lz;
            float vly = m_camViewMat[1] * lx + m_camViewMat[5] * ly + m_camViewMat[9]  * lz;
            float vlz = m_camViewMat[2] * lx + m_camViewMat[6] * ly + m_camViewMat[10] * lz;
            float vlLen = sqrtf(vlx * vlx + vly * vly + vlz * vlz);
            if (vlLen > 1e-5f) { vlx /= vlLen; vly /= vlLen; vlz /= vlLen; }
            m_shadowLightDirView[0] = vlx;
            m_shadowLightDirView[1] = vly;
            m_shadowLightDirView[2] = vlz;

            // Fixed world-space light height (adjustable 3m..22m in Shadow Settings; default 10m = above Hell in a Cell!)
            const float lightDist = g_vkShadowHeightM;
            float ex = cx + lx * lightDist;
            float ey = cy + ly * lightDist;
            float ez = cz + lz * lightDist;

            // Light lookAt matrix (forward = -lightDir, upRef = (0, 0, -1))
            float fx = -lx, fy = -ly, fz = -lz;
            float ux = 0.0f, uy = 0.0f, uz = -1.0f;
            // right = normalize(cross(f, upRef))
            float rx = fy * uz - fz * uy;
            float ry = fz * ux - fx * uz;
            float rz = fx * uy - fy * ux;
            float rLen = sqrtf(rx * rx + ry * ry + rz * rz);
            if (rLen > 1e-5f) { rx /= rLen; ry /= rLen; rz /= rLen; }
            // trueUp = cross(r, f)
            float tux = ry * fz - rz * fy;
            float tuy = rz * fx - rx * fz;
            float tuz = rx * fy - ry * fx;

            float lView[16] = {
                rx,  tux, -fx, 0.0f,
                ry,  tuy, -fy, 0.0f,
                rz,  tuz, -fz, 0.0f,
                -(rx * ex + ry * ey + rz * ez),
                -(tux * ex + tuy * ey + tuz * ez),
                +(fx * ex + fy * ey + fz * ez),
                1.0f
            };

            // Vulkan ortho projection (z in [0, 1], Y-down to match texture UV directly)
            const float zNear = 0.2f;
            const float zFar  = lightDist + 8.0f;
            float lProj[16] = {};
            lProj[0]  =  1.0f / halfExt;
            lProj[5]  = -1.0f / halfExt;
            lProj[10] = -1.0f / (zFar - zNear);
            lProj[14] = -zNear / (zFar - zNear);
            lProj[15] =  1.0f;

            float lVP[16];
            mulMat4f(lProj, lView, lVP);
            mulMat4f(lVP, invV, m_shadowViewToLight);
            hasMatrix = true;
        }
    }

    VkClearValue clearDepth = {};
    clearDepth.depthStencil.depth = 1.0f;
    VkRenderPassBeginInfo rpbi = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
    rpbi.renderPass = m_shadowRenderPass;
    rpbi.framebuffer = m_shadowFB;
    rpbi.renderArea.offset = { 0, 0 };
    rpbi.renderArea.extent = { SHADOW_MAP_SIZE, SHADOW_MAP_SIZE };
    rpbi.clearValueCount = 1;
    rpbi.pClearValues = &clearDepth;
    pfnCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);

    if (hasMatrix) {
        pfnCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_shadowPipeline);
        VkBuffer boundVb = VK_NULL_HANDLE;
        VkDeviceSize zeroOff = 0;
        for (const auto& d : m_shadowDraws) {
            if (d.vb != boundVb) {
                pfnCmdBindVertexBuffers(cmd, 0, 1, &d.vb, &zeroOff);
                boundVb = d.vb;
            }
            float lightMVP[16];
            mulMat4f(m_shadowViewToLight, d.mv, lightMVP);
            pfnCmdPushConstants(cmd, m_shadowPipeLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, 64, lightMVP);
            pfnCmdDraw(cmd, d.vertexCount, 1, d.firstVertex, 0);
        }
    }

    pfnCmdEndRenderPass(cmd);
    m_shadowMapRendered = hasMatrix;
}

void VkBackend::recordSsaoPass(VkCommandBuffer cmd) {
    VkImage depthImg = m_frameIsOffscreen ? m_offscreenDepthImg : m_depthImage;
    VkImageView depthView = m_frameIsOffscreen ? m_offscreenDepthView : m_depthView;
    VkFramebuffer fb = m_frameIsOffscreen
        ? m_ssaoOffscreenFB
        : ((m_curImageIdx < m_ssaoFramebuffers.size()) ? m_ssaoFramebuffers[m_curImageIdx] : VK_NULL_HANDLE);
    VkDescriptorSet desc = m_frameIsOffscreen ? m_ssaoOffscreenDepthDescSet : m_ssaoDepthDescSet;
    VkExtent2D ext = activeExtent();
    if (!depthImg || !depthView || !fb || !desc || !m_ssaoBlurPipeline || !m_ssaoUboMapped || ext.width == 0 || ext.height == 0) return;
    if (!ensureSsaoRawTarget(ext.width, ext.height)) return;
    updateSsaoBlurDescriptor(depthView);

    // 0. Render (or clear) the 2048x2048 overhead shadow map -> auto-transitions to SHADER_READ_ONLY_OPTIMAL
    recordShadowMapPass(cmd);

    // 1. Transition depth image: DEPTH_STENCIL_ATTACHMENT_OPTIMAL -> SHADER_READ_ONLY_OPTIMAL
    VkImageMemoryBarrier bToRead = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    bToRead.oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    bToRead.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    bToRead.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bToRead.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bToRead.image = depthImg;
    bToRead.subresourceRange = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1 };
    bToRead.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    bToRead.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    pfnCmdPipelineBarrier(cmd,
                          VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                          VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                          0, 0, nullptr, 0, nullptr, 1, &bToRead);

    // 2. Pass 1: Render raw SSAO + Overhead Shadow Map PCF into R8_UNORM buffer (auto-transitions to SHADER_READ_ONLY_OPTIMAL)
    VkClearValue rawClear = {};
    rawClear.color.float32[0] = 1.0f;
    VkRenderPassBeginInfo rawRpbi = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
    rawRpbi.renderPass = m_ssaoRawRenderPass;
    rawRpbi.framebuffer = m_ssaoRawFB;
    rawRpbi.renderArea.offset = { 0, 0 };
    rawRpbi.renderArea.extent = ext;
    rawRpbi.clearValueCount = 1;
    rawRpbi.pClearValues = &rawClear;
    pfnCmdBeginRenderPass(cmd, &rawRpbi, VK_SUBPASS_CONTENTS_INLINE);

    pfnCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_ssaoPipeline);

    uint32_t slotIdx = 0;
    for (const auto& v : m_ssaoViews) {
        if (slotIdx >= 4u) break;
        SsaoUboData uboData = {};
        if (!invertMat4f(v.proj, uboData.invProj)) continue;
        memcpy(uboData.viewToLight, m_shadowViewToLight, sizeof(uboData.viewToLight));

        int topY = (int)ext.height - (v.vy + v.vh);
        int x0 = std::max(0, v.vx);
        int y0 = std::max(0, topY);
        int x1 = std::min((int)ext.width, v.vx + v.vw);
        int y1 = std::min((int)ext.height, topY + v.vh);
        if (x1 <= x0 || y1 <= y0) continue;

        VkViewport vp = {};
        vp.x = (float)v.vx;
        vp.y = (float)topY;
        vp.width = (float)v.vw;
        vp.height = (float)v.vh;
        vp.minDepth = 0.0f;
        vp.maxDepth = 1.0f;
        pfnCmdSetViewport(cmd, 0, 1, &vp);

        VkRect2D sc = {};
        sc.offset = { x0, y0 };
        sc.extent = { (uint32_t)(x1 - x0), (uint32_t)(y1 - y0) };
        pfnCmdSetScissor(cmd, 0, 1, &sc);

        uboData.vpRect[0] = (float)v.vx;
        uboData.vpRect[1] = (float)topY;
        uboData.vpRect[2] = 1.0f / (float)v.vw;
        uboData.vpRect[3] = 1.0f / (float)v.vh;
        uboData.params[0] = 1.0f / (float)ext.width;
        uboData.params[1] = 1.0f / (float)ext.height;
        uboData.params[2] = 0.55f; // world-space AO radius (meters)
        uboData.params[3] = isSsaoEnabled() ? g_vkSsaoStrength : 0.0f;

        uboData.shadowParams[0] = m_shadowLightDirView[0];
        uboData.shadowParams[1] = m_shadowLightDirView[1];
        uboData.shadowParams[2] = m_shadowLightDirView[2];
        uboData.shadowParams[3] = (isSoftShadowsEnabled() && m_shadowMapRendered && v.isPersp) ? g_vkShadowStrength : 0.0f;

        uint32_t dynOff = static_cast<uint32_t>(slotIdx * kSsaoUboStride);
        memcpy(m_ssaoUboMapped + dynOff, &uboData, sizeof(uboData));
        ++slotIdx;

        pfnCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_ssaoPipeLayout, 0, 1, &desc, 1, &dynOff);
        pfnCmdDraw(cmd, 3, 1, 0, 0);
    }

    pfnCmdEndRenderPass(cmd);

    // 3. Pass 2: 5x5 edge-preserving bilateral blur + multiplicative blend onto scene color
    VkRenderPassBeginInfo blurRpbi = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
    blurRpbi.renderPass = m_ssaoRenderPass;
    blurRpbi.framebuffer = fb;
    blurRpbi.renderArea.offset = { 0, 0 };
    blurRpbi.renderArea.extent = ext;
    pfnCmdBeginRenderPass(cmd, &blurRpbi, VK_SUBPASS_CONTENTS_INLINE);

    pfnCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_ssaoBlurPipeline);
    pfnCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_ssaoBlurPipeLayout, 0, 1, &m_ssaoBlurDescSet, 0, nullptr);

    VkViewport fullVp = { 0.0f, 0.0f, (float)ext.width, (float)ext.height, 0.0f, 1.0f };
    VkRect2D fullSc = { {0, 0}, ext };
    pfnCmdSetViewport(cmd, 0, 1, &fullVp);
    pfnCmdSetScissor(cmd, 0, 1, &fullSc);

    SsaoBlurPushConst bpc = {};
    bpc.texelAndVp[0] = 1.0f / (float)ext.width;
    bpc.texelAndVp[1] = 1.0f / (float)ext.height;
    pfnCmdPushConstants(cmd, m_ssaoBlurPipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(bpc), &bpc);
    pfnCmdDraw(cmd, 3, 1, 0, 0);

    pfnCmdEndRenderPass(cmd);

    // 4. Transition depth image back to DEPTH_STENCIL_ATTACHMENT_OPTIMAL
    VkImageMemoryBarrier bToDepth = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    bToDepth.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    bToDepth.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    bToDepth.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bToDepth.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bToDepth.image = depthImg;
    bToDepth.subresourceRange = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1 };
    bToDepth.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    bToDepth.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    pfnCmdPipelineBarrier(cmd,
                          VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                          VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
                          0, 0, nullptr, 0, nullptr, 1, &bToDepth);
}
