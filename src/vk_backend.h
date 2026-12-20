#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#define VK_USE_PLATFORM_WIN32_KHR
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include <cstdint>
#include <vector>
#include <unordered_map>
#include <string>

static constexpr int MAX_FRAMES_IN_FLIGHT = 2;
static constexpr uint32_t MAX_VERTS_PER_FRAME = 524288;  // ~29 MB per frame ring buffer (auto-flushes mid-frame if exceeded, never drops!)
static constexpr uint32_t UBO_SLOT_STRIDE = 1024;        // >= minUniformBufferOffsetAlignment (256)
static constexpr uint32_t MAX_UBO_SLOTS_PER_FRAME = 8192;
static constexpr uint32_t STATIC_SLAB_VERTS = 1048576;   // ~58 MB GPU DEVICE_LOCAL VRAM slab (0 bytes of 32-bit CPU VA!)
static constexpr uint32_t MAX_STATIC_SLABS = 32;         // up to 33.5M static vertices in RTX 3060 VRAM

struct PushConst {
    float modelView[16];
    float overrideColor[4];
    uint32_t overrideFlags;
    uint32_t controlMask; // bit 0: use overrideColor, bit 1: use overrideFlags
};

struct StaticVramSlice {
    uint32_t slabIdx = UINT32_MAX;
    uint32_t firstVertex = 0;
    uint32_t vertexCount = 0;
    bool valid() const { return slabIdx != UINT32_MAX && vertexCount > 0; }
};

struct VramFreeRange {
    uint32_t offset;
    uint32_t count;
};

struct StaticVramSlab {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    uint32_t cursor = 0;
    std::vector<VramFreeRange> freeList;
};

struct VkVert {
    float pos[3];
    float normal[3];
    float color[4];
    float uv[2];
    uint32_t flags;
    float lineDist;
};

struct alignas(16) LightDataUBO {
    float pos[4];
    float ambient[4];
    float diffuse[4];
    float specular[4];
    float spotDirCutoff[4];
    float attenEnabled[4]; // x=const, y=lin, z=quad, w=enabled
};

struct alignas(16) SceneUBO {
    float proj[16];
    float sceneAmbient[4];
    float alphaParams[4];  // x=alphaRef, y=alphaFunc, z=texEnvMode, w=stippleFactor
    uint32_t extraParams[4]; // x=stipplePattern
    LightDataUBO lights[8];
};

struct PipelineStateKey {
    uint8_t topology;      // 0=TRI, 1=LINE, 2=POINT
    uint8_t polygonMode;   // 0=FILL, 1=LINE
    uint8_t cullMode;      // 0=NONE, 1=FRONT, 2=BACK
    uint8_t frontFace;     // 0=CCW, 1=CW
    uint8_t depthTest;     // 0/1
    uint8_t depthWrite;    // 0/1
    uint8_t depthOp;       // 0..7 (GL_NEVER..GL_ALWAYS -> 0..7)
    uint8_t depthBias;     // 0/1
    uint8_t blendEnable;   // 0/1
    uint8_t blendSrc;      // VkBlendFactor
    uint8_t blendDst;      // VkBlendFactor
    uint8_t colorWrite;    // 0/1

    uint64_t pack() const {
        return (uint64_t(topology) & 3ULL)
            | ((uint64_t(polygonMode) & 1ULL) << 2)
            | ((uint64_t(cullMode) & 3ULL) << 3)
            | ((uint64_t(frontFace) & 1ULL) << 5)
            | ((uint64_t(depthTest) & 1ULL) << 6)
            | ((uint64_t(depthWrite) & 1ULL) << 7)
            | ((uint64_t(depthOp) & 7ULL) << 8)
            | ((uint64_t(depthBias) & 1ULL) << 11)
            | ((uint64_t(blendEnable) & 1ULL) << 12)
            | ((uint64_t(blendSrc) & 31ULL) << 13)
            | ((uint64_t(blendDst) & 31ULL) << 18)
            | ((uint64_t(colorWrite) & 1ULL) << 23);
    }
};

struct VkTextureObj {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    VkDescriptorSet descSets[MAX_FRAMES_IN_FLIGHT] = {};
    uint32_t width = 0;
    uint32_t height = 0;
    VkFilter minFilter = VK_FILTER_LINEAR;
    VkFilter magFilter = VK_FILTER_LINEAR;
    VkSamplerAddressMode wrapS = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkSamplerAddressMode wrapT = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    bool samplerDirty = false;
};

struct PendingStaticCopy {
    uint32_t slabIdx;
    VkDeviceSize srcOffset;
    VkDeviceSize dstOffset;
    VkDeviceSize size;
};

struct FrameSync {
    VkCommandPool cmdPool = VK_NULL_HANDLE;
    VkCommandBuffer cmdBuf = VK_NULL_HANDLE;
    VkCommandBuffer uploadCmdBuf = VK_NULL_HANDLE;
    VkSemaphore imageAvailable = VK_NULL_HANDLE;
    VkSemaphore renderFinished = VK_NULL_HANDLE;
    VkFence inFlight = VK_NULL_HANDLE;
    bool fenceWaited = false;

    VkBuffer vb = VK_NULL_HANDLE;
    VkDeviceMemory vbMem = VK_NULL_HANDLE;
    VkVert* vbMapped = nullptr;
    uint32_t vbCursor = 0;

    VkBuffer ubo = VK_NULL_HANDLE;
    VkDeviceMemory uboMem = VK_NULL_HANDLE;
    uint8_t* uboMapped = nullptr;
    uint32_t uboCursor = 0;
    bool hasLastUbo = false;
    uint32_t lastUboDynOffset = 0;
    SceneUBO lastUbo = {};

    VkBuffer uploadStaging = VK_NULL_HANDLE;
    VkDeviceMemory uploadStagingMem = VK_NULL_HANDLE;
    uint8_t* uploadStagingMapped = nullptr;
    VkDeviceSize uploadStagingSize = 0;
    VkDeviceSize uploadStagingCursor = 0;
    std::vector<PendingStaticCopy> pendingUploads;
};

struct VkDiagStats {
    double initMs = 0.0;
    uint32_t frameCount = 0;
    uint32_t lastFrameVerts = 0;
    uint32_t lastFrameDraws = 0;
    uint32_t lastFrameUboSlots = 0;
    uint32_t totalDroppedVerts = 0;
    uint32_t totalDroppedDraws = 0;
    uint32_t lastBlendDraws = 0;
    uint32_t lastAlphaTestDraws = 0;
    uint32_t lastDepthNoWriteDraws = 0;
    uint32_t lastCullFrontDraws = 0;
    uint32_t lastCullBackDraws = 0;
    uint32_t lastCullNoneDraws = 0;
    uint32_t lastPolyLineDraws = 0;
    uint32_t nestedNewListBlocked = 0;
    uint32_t lastStaticDraws = 0;
    uint32_t lastStaticVerts = 0;
    uint32_t vramSlabs = 0;
    uint32_t vramReuses = 0;
    uint32_t midFrameFlushes = 0;
    uint32_t uploadBatches = 0;
    uint32_t uploadCopies = 0;
    uint32_t bakeRejected = 0;
    uint32_t lastRejectedCmd = 0;
    double lastFrameCpuMs = 0.0;
    int presentMode = 0;
    const char* lastStage = "init";
};

class VkBackend {
public:
    VkBackend();
    ~VkBackend();

    bool init(HWND hwnd);
    void shutdown();
    bool isInitialized() const { return m_initialized; }
    const char* rendererString() const { return m_rendererStr.c_str(); }

    uint32_t width() const { return m_offscreenActive ? m_offscreenExtent.width : m_extent.width; }
    uint32_t height() const { return m_offscreenActive ? m_offscreenExtent.height : m_extent.height; }
    uint32_t swapchainWidth() const { return m_extent.width; }
    uint32_t swapchainHeight() const { return m_extent.height; }
    uint32_t maxOffscreenDim() const { return m_limits.maxImageDimension2D ? m_limits.maxImageDimension2D : 4096u; }
    bool beginOffscreenCapture(uint32_t w, uint32_t h);
    void suspendOffscreenCapture();
    void destroyOffscreenCapture();
    bool isOffscreenCaptureActive() const { return m_offscreenActive; }
    void setOffscreenDirectBGRA(bool enabled) { m_offscreenDirectBGRA = enabled; }
    const uint8_t* offscreenBGRA(uint32_t& outW, uint32_t& outH) const;
    HWND hwnd() const { return m_hwnd; }
    VkDiagStats& diagStats() { return m_diag; }
    void flushDiagLog();

    // Frame lifecycle
    bool ensureFrameStarted(const float clearColor[4], float clearDepth);
    void clearAttachments(uint32_t glMask, const float clearColor[4], float clearDepth,
                          bool scissorEnabled, int sx, int sy, int sw, int sh);

    // Draw submission
    VkVert* reserveVerts(uint32_t count, uint32_t& outFirstVertex);
    void submitDraw(const PipelineStateKey& key,
                    const SceneUBO& ubo,
                    uint32_t texId,
                    int vx, int vy, int vw, int vh,
                    bool scissorEnabled, int sx, int sy, int sw, int sh,
                    float lineWidth,
                    float depthBiasFactor, float depthBiasUnits,
                    const float blendConst[4],
                    uint32_t firstVertex, uint32_t vertexCount);

    bool uploadStaticVerts(const VkVert* verts, uint32_t count, StaticVramSlice& outSlice);
    void freeStaticVerts(const StaticVramSlice& slice);
    void reclaimSliceToSlab(const StaticVramSlice& slice);
    bool midFrameFlush();
    void submitStaticDraw(const StaticVramSlice& slice,
                          const PushConst& pc,
                          const PipelineStateKey& key,
                          const SceneUBO& ubo,
                          uint32_t texId,
                          int vx, int vy, int vw, int vh,
                          bool scissorEnabled, int sx, int sy, int sw, int sh,
                          float lineWidth,
                          float depthBiasFactor, float depthBiasUnits,
                          const float blendConst[4]);

    void present();
    void readPixels(int x, int y, int w, int h, uint32_t glFormat, uint32_t glType, void* outPixels);

    // Toggleable Screen-Space Ambient Occlusion (SSAO) & Subtle Overhead Soft Shadows
    static void setSsaoEnabled(bool enabled);
    static bool isSsaoEnabled();
    static void setSsaoStrength(float strength);
    static float getSsaoStrength();
    static void setSoftShadowsEnabled(bool enabled);
    static bool isSoftShadowsEnabled();
    static void setShadowConfig(float azimuthDeg, float tiltDeg, float strength, float heightM = 10.0f);
    static void getShadowConfig(float& outAzimuthDeg, float& outTiltDeg, float& outStrength, float& outHeightM);
    void setCameraViewMatrix(const float viewMat[16]);

    // Textures
    uint32_t createTexture(uint32_t texId, uint32_t w, uint32_t h, const uint8_t* rgbaData,
                           VkFilter minF = VK_FILTER_LINEAR, VkFilter magF = VK_FILTER_LINEAR,
                           VkSamplerAddressMode wrapS = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                           VkSamplerAddressMode wrapT = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    void updateTextureSubRegion(uint32_t texId, int xoff, int yoff, uint32_t w, uint32_t h, const uint8_t* rgbaData);
    void setTextureParams(uint32_t texId, VkFilter minF, VkFilter magF,
                          VkSamplerAddressMode wrapS, VkSamplerAddressMode wrapT);
    void destroyTexture(uint32_t texId);
    uint32_t allocInternalTexId() { return m_nextInternalTexId++; }

private:
    bool loadVulkanFunctions();
    bool createInstance();
    bool createSurfaceAndDevice();
    bool createRenderPasses();
    bool ensureFrameUploadStaging(FrameSync& f, VkDeviceSize neededBytes);
    void flushFrameUploadsSync(FrameSync& f);
    void recordFrameUploadCmdBuf(FrameSync& f);
    bool createSwapchainAndDepth();
    void destroySwapchainAndDepth();
    bool recreateSwapchain();
    bool ensureOffscreenTarget(uint32_t w, uint32_t h);
    inline VkExtent2D activeExtent() const { return m_frameIsOffscreen ? m_offscreenExtent : m_extent; }
    inline VkFramebuffer activeFramebuffer() const { return m_frameIsOffscreen ? m_offscreenFB : m_framebuffers[m_curImageIdx]; }
    bool createDescriptorResources();
    bool createFrameResources();
    bool createShaderModules();
    bool createDefaultWhiteTexture();
    bool createSsaoResources();
    void destroySsaoResources();
    bool ensureSsaoRawTarget(uint32_t w, uint32_t h);
    void destroySsaoRawTarget();
    void updateSsaoDepthDescriptor(bool offscreen);
    void updateSsaoBlurDescriptor(VkImageView depthView);
    void recordSsaoView(int vx, int vy, int vw, int vh, const PipelineStateKey& key, const SceneUBO& ubo);
    void recordShadowDraw(VkBuffer vb, uint32_t firstVertex, uint32_t vertexCount,
                          const PipelineStateKey& key, const SceneUBO& ubo, const float* staticModelMat);
    void recordShadowMapPass(VkCommandBuffer cmd);
    void recordSsaoPass(VkCommandBuffer cmd);
    VkPipeline getOrCreatePipeline(const PipelineStateKey& key);

    uint32_t findMemoryType(uint32_t typeBits, VkMemoryPropertyFlags props) const;
    bool createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props,
                      VkBuffer& outBuf, VkDeviceMemory& outMem);
    VkCommandBuffer beginOneTimeCmd();
    void endOneTimeCmd(VkCommandBuffer cmd);
    void uploadToImage(VkImage image, uint32_t xoff, uint32_t yoff, uint32_t w, uint32_t h,
                       const uint8_t* rgba, VkImageLayout oldLayout);
    void updateTextureDescriptorSets(VkTextureObj& tex);
    void rebuildSamplerIfNeeded(VkTextureObj& tex);

    bool m_initialized = false;
    HWND m_hwnd = nullptr;
    HMODULE m_vkDll = nullptr;
    std::string m_rendererStr = "Endorphin Native Vulkan";

    VkInstance m_instance = VK_NULL_HANDLE;
    VkSurfaceKHR m_surface = VK_NULL_HANDLE;
    VkPhysicalDevice m_physDev = VK_NULL_HANDLE;
    VkDevice m_device = VK_NULL_HANDLE;
    VkQueue m_queue = VK_NULL_HANDLE;
    uint32_t m_queueFamily = 0;
    VkPhysicalDeviceMemoryProperties m_memProps = {};
    VkPhysicalDeviceFeatures m_supportedFeatures = {};
    VkPhysicalDeviceLimits m_limits = {};

    VkSwapchainKHR m_swapchain = VK_NULL_HANDLE;
    VkFormat m_colorFormat = VK_FORMAT_B8G8R8A8_UNORM;
    VkFormat m_depthFormat = VK_FORMAT_D32_SFLOAT;
    VkExtent2D m_extent = {0, 0};
    std::vector<VkImage> m_swapImages;
    std::vector<VkImageView> m_swapViews;
    std::vector<VkFramebuffer> m_framebuffers;

    VkImage m_depthImage = VK_NULL_HANDLE;
    VkDeviceMemory m_depthMem = VK_NULL_HANDLE;
    VkImageView m_depthView = VK_NULL_HANDLE;

    VkRenderPass m_renderPass = VK_NULL_HANDLE;
    VkRenderPass m_renderPassLoad = VK_NULL_HANDLE;
    VkFence m_midFlushFence = VK_NULL_HANDLE;
    bool m_midFlushedThisFrame = false;
    VkDescriptorSetLayout m_descLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_descPool = VK_NULL_HANDLE;
    VkPipelineLayout m_pipeLayout = VK_NULL_HANDLE;
    VkShaderModule m_vertShader = VK_NULL_HANDLE;
    VkShaderModule m_fragShader = VK_NULL_HANDLE;
    std::unordered_map<uint64_t, VkPipeline> m_pipelines;

    FrameSync m_frames[MAX_FRAMES_IN_FLIGHT];
    VkCommandPool m_uploadPool = VK_NULL_HANDLE;
    int m_curFrame = 0;
    uint32_t m_curImageIdx = 0;
    bool m_frameActive = false;
    bool m_frameIsOffscreen = false;
    bool m_offscreenActive = false;
    bool m_swapchainDirty = false;
    bool m_isIntelGpu = false;
    bool m_useGdiPresent = false;
    bool m_canTransferSrc = false;
    bool m_canTransferDst = false;
    bool m_offscreenDirectBGRA = false;
    bool m_offscreenStagingValid = false;

    // Reusable offscreen target + persistently-mapped readback staging for high-res movie export
    VkExtent2D m_offscreenExtent = {0, 0};
    VkImage m_offscreenColorImg = VK_NULL_HANDLE;
    VkDeviceMemory m_offscreenColorMem = VK_NULL_HANDLE;
    VkImageView m_offscreenColorView = VK_NULL_HANDLE;
    VkImage m_offscreenDepthImg = VK_NULL_HANDLE;
    VkDeviceMemory m_offscreenDepthMem = VK_NULL_HANDLE;
    VkImageView m_offscreenDepthView = VK_NULL_HANDLE;
    VkFramebuffer m_offscreenFB = VK_NULL_HANDLE;
    VkFramebuffer m_ssaoOffscreenFB = VK_NULL_HANDLE;
    VkBuffer m_offscreenStaging = VK_NULL_HANDLE;
    VkDeviceMemory m_offscreenStagingMem = VK_NULL_HANDLE;
    uint8_t* m_offscreenStagingMapped = nullptr;
    VkDeviceSize m_offscreenStagingSize = 0;

    // Screen-Space Ambient Occlusion (SSAO) post-pass resources
    struct SsaoViewEntry {
        int vx, vy, vw, vh;
        float proj[16];
        bool isPersp;
    };
    std::vector<SsaoViewEntry> m_ssaoViews;
    float m_camViewMat[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    bool  m_hasCamViewMat  = false;
    struct ShadowDrawCmd {
        VkBuffer vb;
        uint32_t firstVertex;
        uint32_t vertexCount;
        float    mv[16];
    };
    std::vector<ShadowDrawCmd> m_shadowDraws;
    float m_shadowViewToLight[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    float m_shadowLightDirView[3] = { 0.14f, 0.98f, 0.14f };
    bool  m_shadowMapRendered = false;

    static constexpr uint32_t SHADOW_MAP_SIZE = 4096;
    VkImage          m_shadowImg = VK_NULL_HANDLE;
    VkDeviceMemory   m_shadowMem = VK_NULL_HANDLE;
    VkImageView      m_shadowView = VK_NULL_HANDLE;
    VkRenderPass     m_shadowRenderPass = VK_NULL_HANDLE;
    VkFramebuffer    m_shadowFB = VK_NULL_HANDLE;
    VkPipelineLayout m_shadowPipeLayout = VK_NULL_HANDLE;
    VkShaderModule   m_shadowVertShader = VK_NULL_HANDLE;
    VkPipeline       m_shadowPipeline = VK_NULL_HANDLE;

    VkBuffer         m_ssaoUboBuf = VK_NULL_HANDLE;
    VkDeviceMemory   m_ssaoUboMem = VK_NULL_HANDLE;
    uint8_t*         m_ssaoUboMapped = nullptr;
    VkRenderPass m_ssaoRenderPass = VK_NULL_HANDLE;
    VkRenderPass m_ssaoRawRenderPass = VK_NULL_HANDLE;
    std::vector<VkFramebuffer> m_ssaoFramebuffers;
    VkExtent2D m_ssaoRawExtent = {0, 0};
    VkImage m_ssaoRawImg = VK_NULL_HANDLE;
    VkDeviceMemory m_ssaoRawMem = VK_NULL_HANDLE;
    VkImageView m_ssaoRawView = VK_NULL_HANDLE;
    VkFramebuffer m_ssaoRawFB = VK_NULL_HANDLE;
    VkSampler m_ssaoSampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_ssaoDescLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_ssaoBlurDescLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_ssaoDescPool = VK_NULL_HANDLE;
    VkDescriptorSet m_ssaoDepthDescSet = VK_NULL_HANDLE;
    VkDescriptorSet m_ssaoOffscreenDepthDescSet = VK_NULL_HANDLE;
    VkDescriptorSet m_ssaoBlurDescSet = VK_NULL_HANDLE;
    VkImageView m_ssaoBlurBoundDepth = VK_NULL_HANDLE;
    VkPipelineLayout m_ssaoPipeLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_ssaoBlurPipeLayout = VK_NULL_HANDLE;
    VkShaderModule m_ssaoVertShader = VK_NULL_HANDLE;
    VkShaderModule m_ssaoFragShader = VK_NULL_HANDLE;
    VkShaderModule m_ssaoBlurFragShader = VK_NULL_HANDLE;
    VkPipeline m_ssaoPipeline = VK_NULL_HANDLE;
    VkPipeline m_ssaoBlurPipeline = VK_NULL_HANDLE;

    std::unordered_map<uint32_t, VkTextureObj> m_textures;
    uint32_t m_nextInternalTexId = 0x40000000u;
    std::vector<StaticVramSlab> m_staticSlabs;
    std::vector<StaticVramSlice> m_deferredFrees[MAX_FRAMES_IN_FLIGHT];
    VkBuffer m_boundVB = VK_NULL_HANDLE;
    VkPipeline m_boundPipe = VK_NULL_HANDLE;
    LARGE_INTEGER m_qpcFreq = {};
    LARGE_INTEGER m_frameStartQpc = {};
    VkDiagStats m_diag = {};
    uint32_t m_curDynVerts = 0;
    uint32_t m_curFrameDraws = 0;
    uint32_t m_curStaticDraws = 0;
    uint32_t m_curStaticVerts = 0;
    uint32_t m_curBlendDraws = 0;
    uint32_t m_curDepthNoWriteDraws = 0;
    uint32_t m_curCullFrontDraws = 0;
    uint32_t m_curCullBackDraws = 0;
    uint32_t m_curCullNoneDraws = 0;
    uint32_t m_curPolyLineDraws = 0;

    // Vulkan function pointers (loaded dynamically from vulkan-1.dll)
    PFN_vkGetInstanceProcAddr pfnGetInstanceProcAddr = nullptr;
    PFN_vkCreateInstance pfnCreateInstance = nullptr;
    PFN_vkDestroyInstance pfnDestroyInstance = nullptr;
    PFN_vkCreateWin32SurfaceKHR pfnCreateWin32SurfaceKHR = nullptr;
    PFN_vkDestroySurfaceKHR pfnDestroySurfaceKHR = nullptr;
    PFN_vkEnumeratePhysicalDevices pfnEnumeratePhysicalDevices = nullptr;
    PFN_vkGetPhysicalDeviceProperties pfnGetPhysicalDeviceProperties = nullptr;
    PFN_vkGetPhysicalDeviceFeatures pfnGetPhysicalDeviceFeatures = nullptr;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties pfnGetPhysicalDeviceQueueFamilyProperties = nullptr;
    PFN_vkGetPhysicalDeviceMemoryProperties pfnGetPhysicalDeviceMemoryProperties = nullptr;
    PFN_vkGetPhysicalDeviceFormatProperties pfnGetPhysicalDeviceFormatProperties = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceSupportKHR pfnGetPhysicalDeviceSurfaceSupportKHR = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR pfnGetPhysicalDeviceSurfaceCapabilitiesKHR = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceFormatsKHR pfnGetPhysicalDeviceSurfaceFormatsKHR = nullptr;
    PFN_vkGetPhysicalDeviceSurfacePresentModesKHR pfnGetPhysicalDeviceSurfacePresentModesKHR = nullptr;
    PFN_vkCreateDevice pfnCreateDevice = nullptr;
    PFN_vkGetDeviceProcAddr pfnGetDeviceProcAddr = nullptr;

    PFN_vkDestroyDevice pfnDestroyDevice = nullptr;
    PFN_vkGetDeviceQueue pfnGetDeviceQueue = nullptr;
    PFN_vkDeviceWaitIdle pfnDeviceWaitIdle = nullptr;
    PFN_vkCreateSwapchainKHR pfnCreateSwapchainKHR = nullptr;
    PFN_vkDestroySwapchainKHR pfnDestroySwapchainKHR = nullptr;
    PFN_vkGetSwapchainImagesKHR pfnGetSwapchainImagesKHR = nullptr;
    PFN_vkAcquireNextImageKHR pfnAcquireNextImageKHR = nullptr;
    PFN_vkQueuePresentKHR pfnQueuePresentKHR = nullptr;
    PFN_vkCreateImage pfnCreateImage = nullptr;
    PFN_vkDestroyImage pfnDestroyImage = nullptr;
    PFN_vkGetImageMemoryRequirements pfnGetImageMemoryRequirements = nullptr;
    PFN_vkBindImageMemory pfnBindImageMemory = nullptr;
    PFN_vkCreateImageView pfnCreateImageView = nullptr;
    PFN_vkDestroyImageView pfnDestroyImageView = nullptr;
    PFN_vkCreateSampler pfnCreateSampler = nullptr;
    PFN_vkDestroySampler pfnDestroySampler = nullptr;
    PFN_vkCreateBuffer pfnCreateBuffer = nullptr;
    PFN_vkDestroyBuffer pfnDestroyBuffer = nullptr;
    PFN_vkGetBufferMemoryRequirements pfnGetBufferMemoryRequirements = nullptr;
    PFN_vkBindBufferMemory pfnBindBufferMemory = nullptr;
    PFN_vkAllocateMemory pfnAllocateMemory = nullptr;
    PFN_vkFreeMemory pfnFreeMemory = nullptr;
    PFN_vkMapMemory pfnMapMemory = nullptr;
    PFN_vkUnmapMemory pfnUnmapMemory = nullptr;
    PFN_vkCreateRenderPass pfnCreateRenderPass = nullptr;
    PFN_vkDestroyRenderPass pfnDestroyRenderPass = nullptr;
    PFN_vkCreateFramebuffer pfnCreateFramebuffer = nullptr;
    PFN_vkDestroyFramebuffer pfnDestroyFramebuffer = nullptr;
    PFN_vkCreateShaderModule pfnCreateShaderModule = nullptr;
    PFN_vkDestroyShaderModule pfnDestroyShaderModule = nullptr;
    PFN_vkCreateDescriptorSetLayout pfnCreateDescriptorSetLayout = nullptr;
    PFN_vkDestroyDescriptorSetLayout pfnDestroyDescriptorSetLayout = nullptr;
    PFN_vkCreateDescriptorPool pfnCreateDescriptorPool = nullptr;
    PFN_vkDestroyDescriptorPool pfnDestroyDescriptorPool = nullptr;
    PFN_vkAllocateDescriptorSets pfnAllocateDescriptorSets = nullptr;
    PFN_vkFreeDescriptorSets pfnFreeDescriptorSets = nullptr;
    PFN_vkUpdateDescriptorSets pfnUpdateDescriptorSets = nullptr;
    PFN_vkCreatePipelineLayout pfnCreatePipelineLayout = nullptr;
    PFN_vkDestroyPipelineLayout pfnDestroyPipelineLayout = nullptr;
    PFN_vkCreateGraphicsPipelines pfnCreateGraphicsPipelines = nullptr;
    PFN_vkDestroyPipeline pfnDestroyPipeline = nullptr;
    PFN_vkCreateCommandPool pfnCreateCommandPool = nullptr;
    PFN_vkDestroyCommandPool pfnDestroyCommandPool = nullptr;
    PFN_vkResetCommandPool pfnResetCommandPool = nullptr;
    PFN_vkAllocateCommandBuffers pfnAllocateCommandBuffers = nullptr;
    PFN_vkFreeCommandBuffers pfnFreeCommandBuffers = nullptr;
    PFN_vkBeginCommandBuffer pfnBeginCommandBuffer = nullptr;
    PFN_vkEndCommandBuffer pfnEndCommandBuffer = nullptr;
    PFN_vkCreateSemaphore pfnCreateSemaphore = nullptr;
    PFN_vkDestroySemaphore pfnDestroySemaphore = nullptr;
    PFN_vkCreateFence pfnCreateFence = nullptr;
    PFN_vkDestroyFence pfnDestroyFence = nullptr;
    PFN_vkWaitForFences pfnWaitForFences = nullptr;
    PFN_vkResetFences pfnResetFences = nullptr;
    PFN_vkQueueSubmit pfnQueueSubmit = nullptr;
    PFN_vkQueueWaitIdle pfnQueueWaitIdle = nullptr;
    PFN_vkCmdBeginRenderPass pfnCmdBeginRenderPass = nullptr;
    PFN_vkCmdEndRenderPass pfnCmdEndRenderPass = nullptr;
    PFN_vkCmdBindPipeline pfnCmdBindPipeline = nullptr;
    PFN_vkCmdBindDescriptorSets pfnCmdBindDescriptorSets = nullptr;
    PFN_vkCmdBindVertexBuffers pfnCmdBindVertexBuffers = nullptr;
    PFN_vkCmdSetViewport pfnCmdSetViewport = nullptr;
    PFN_vkCmdSetScissor pfnCmdSetScissor = nullptr;
    PFN_vkCmdSetLineWidth pfnCmdSetLineWidth = nullptr;
    PFN_vkCmdSetDepthBias pfnCmdSetDepthBias = nullptr;
    PFN_vkCmdSetBlendConstants pfnCmdSetBlendConstants = nullptr;
    PFN_vkCmdDraw pfnCmdDraw = nullptr;
    PFN_vkCmdPushConstants pfnCmdPushConstants = nullptr;
    PFN_vkCmdCopyBuffer pfnCmdCopyBuffer = nullptr;
    PFN_vkCmdClearAttachments pfnCmdClearAttachments = nullptr;
    PFN_vkCmdPipelineBarrier pfnCmdPipelineBarrier = nullptr;
    PFN_vkCmdCopyBufferToImage pfnCmdCopyBufferToImage = nullptr;
    PFN_vkCmdCopyImageToBuffer pfnCmdCopyImageToBuffer = nullptr;
    PFN_vkCmdBlitImage pfnCmdBlitImage = nullptr;
    PFN_vkCmdClearColorImage pfnCmdClearColorImage = nullptr;
};
