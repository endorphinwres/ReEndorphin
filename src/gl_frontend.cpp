#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include "vk_backend.h"
#include "profiler.h"
#include "runtime_opts.h"

#include <cmath>
#include <cstring>
#include <cstdint>
#include <cstdio>
#include <vector>
#include <deque>
#include <unordered_map>
#include <string>
#include <algorithm>

#ifndef GL_BGR_EXT
#define GL_BGR_EXT  0x80E0
#define GL_BGRA_EXT 0x80E1
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_CONSTANT_COLOR
#define GL_CONSTANT_COLOR           0x8001
#define GL_ONE_MINUS_CONSTANT_COLOR 0x8002
#define GL_CONSTANT_ALPHA           0x8003
#define GL_ONE_MINUS_CONSTANT_ALPHA 0x8004
#endif

static constexpr float kPi = 3.14159265358979323846f;

// ============================================================================
// Column-major 4x4 Matrix Math (matching OpenGL convention 1:1)
// ============================================================================
struct Mat4 {
    float m[16];

    static Mat4 identity() {
        Mat4 r = {};
        r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
        return r;
    }
};

static Mat4 matMul(const Mat4& a, const Mat4& b) {
    Mat4 r;
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            r.m[c * 4 + row] =
                a.m[0 * 4 + row] * b.m[c * 4 + 0] +
                a.m[1 * 4 + row] * b.m[c * 4 + 1] +
                a.m[2 * 4 + row] * b.m[c * 4 + 2] +
                a.m[3 * 4 + row] * b.m[c * 4 + 3];
        }
    }
    return r;
}

static void matTransformPos(const Mat4& m, float x, float y, float z, float out[3]) {
    out[0] = m.m[0] * x + m.m[4] * y + m.m[8]  * z + m.m[12];
    out[1] = m.m[1] * x + m.m[5] * y + m.m[9]  * z + m.m[13];
    out[2] = m.m[2] * x + m.m[6] * y + m.m[10] * z + m.m[14];
}

static void matTransformVec4(const Mat4& m, const float v[4], float out[4]) {
    out[0] = m.m[0] * v[0] + m.m[4] * v[1] + m.m[8]  * v[2] + m.m[12] * v[3];
    out[1] = m.m[1] * v[0] + m.m[5] * v[1] + m.m[9]  * v[2] + m.m[13] * v[3];
    out[2] = m.m[2] * v[0] + m.m[6] * v[1] + m.m[10] * v[2] + m.m[14] * v[3];
    out[3] = m.m[3] * v[0] + m.m[7] * v[1] + m.m[11] * v[2] + m.m[15] * v[3];
}

// Compute inverse-transpose of upper 3x3 of ModelView for exact eye-space normals
static void computeNormalMatrix(const Mat4& mv, float n3[9]) {
    float a00 = mv.m[0], a01 = mv.m[4], a02 = mv.m[8];
    float a10 = mv.m[1], a11 = mv.m[5], a12 = mv.m[9];
    float a20 = mv.m[2], a21 = mv.m[6], a22 = mv.m[10];

    float c00 = a11 * a22 - a12 * a21;
    float c01 = -(a10 * a22 - a12 * a20);
    float c02 = a10 * a21 - a11 * a20;
    float c10 = -(a01 * a22 - a02 * a21);
    float c11 = a00 * a22 - a02 * a20;
    float c12 = -(a00 * a21 - a01 * a20);
    float c20 = a01 * a12 - a02 * a11;
    float c21 = -(a00 * a12 - a02 * a10);
    float c22 = a00 * a11 - a01 * a10;

    float det = a00 * c00 + a01 * c01 + a02 * c02;
    if (fabsf(det) < 1e-12f) {
        n3[0] = 1; n3[1] = 0; n3[2] = 0;
        n3[3] = 0; n3[4] = 1; n3[5] = 0;
        n3[6] = 0; n3[7] = 0; n3[8] = 1;
        return;
    }
    float inv = 1.0f / det;
    // Column-major transpose(inv(A)) == cofactors stored row-wise -> directly dot with (nx,ny,nz)
    n3[0] = c00 * inv; n3[1] = c01 * inv; n3[2] = c02 * inv;
    n3[3] = c10 * inv; n3[4] = c11 * inv; n3[5] = c12 * inv;
    n3[6] = c20 * inv; n3[7] = c21 * inv; n3[8] = c22 * inv;
}

static void transformNormal(const float n3[9], float nx, float ny, float nz, float out[3]) {
    float rx = n3[0] * nx + n3[1] * ny + n3[2] * nz;
    float ry = n3[3] * nx + n3[4] * ny + n3[5] * nz;
    float rz = n3[6] * nx + n3[7] * ny + n3[8] * nz;
    float len = sqrtf(rx * rx + ry * ry + rz * rz);
    if (len > 1e-6f) {
        float inv = 1.0f / len;
        out[0] = rx * inv; out[1] = ry * inv; out[2] = rz * inv;
    } else {
        out[0] = 0.0f; out[1] = 0.0f; out[2] = 1.0f;
    }
}

// ============================================================================
// Blend factor & Depth func conversion
// ============================================================================
static uint8_t glToVkBlendFactor(GLenum f) {
    switch (f) {
        case GL_ZERO: return VK_BLEND_FACTOR_ZERO;
        case GL_ONE: return VK_BLEND_FACTOR_ONE;
        case GL_SRC_COLOR: return VK_BLEND_FACTOR_SRC_COLOR;
        case GL_ONE_MINUS_SRC_COLOR: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
        case GL_SRC_ALPHA: return VK_BLEND_FACTOR_SRC_ALPHA;
        case GL_ONE_MINUS_SRC_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        case GL_DST_ALPHA: return VK_BLEND_FACTOR_DST_ALPHA;
        case GL_ONE_MINUS_DST_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
        case GL_DST_COLOR: return VK_BLEND_FACTOR_DST_COLOR;
        case GL_ONE_MINUS_DST_COLOR: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
        case GL_SRC_ALPHA_SATURATE: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
        case GL_CONSTANT_COLOR: return VK_BLEND_FACTOR_CONSTANT_COLOR;
        case GL_ONE_MINUS_CONSTANT_COLOR: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
        case GL_CONSTANT_ALPHA: return VK_BLEND_FACTOR_CONSTANT_ALPHA;
        case GL_ONE_MINUS_CONSTANT_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
        default: return VK_BLEND_FACTOR_ONE;
    }
}

static uint8_t glToVkCompareOp(GLenum f) {
    // Reversed-Z D32_SFLOAT depth buffer (near=1.0, far=0.0): flip LESS<->GREATER & LEQUAL<->GEQUAL
    switch (f) {
        case GL_NEVER:    return 0; // VK_COMPARE_OP_NEVER
        case GL_LESS:     return 4; // VK_COMPARE_OP_GREATER
        case GL_EQUAL:    return 2; // VK_COMPARE_OP_EQUAL
        case GL_LEQUAL:   return 6; // VK_COMPARE_OP_GREATER_OR_EQUAL
        case GL_GREATER:  return 1; // VK_COMPARE_OP_LESS
        case GL_NOTEQUAL: return 5; // VK_COMPARE_OP_NOT_EQUAL
        case GL_GEQUAL:   return 3; // VK_COMPARE_OP_LESS_OR_EQUAL
        case GL_ALWAYS:   return 7; // VK_COMPARE_OP_ALWAYS
        default:          return 4; // VK_COMPARE_OP_GREATER (GL_LESS)
    }
}

// ============================================================================
// Display List Command Recording
// ============================================================================
enum class DLCmdType : uint8_t {
    Begin, End, Vertex3f, Normal3f, Color4f, TexCoord2f,
    PushMatrix, PopMatrix, LoadIdentity, LoadMatrix, MultMatrix, MatrixMode,
    Translate, Rotate, Scale,
    Enable, Disable,
    PushAttrib, PopAttrib,
    PolygonMode, LineWidth, LineStipple, CullFace, FrontFace,
    PolygonOffset, DepthFunc, DepthMask, BlendFunc, BlendColor,
    AlphaFunc, ShadeModel, BindTexture, TexEnvf, DrawBuffer,
    PushName, PopName, CallList, EdgeFlag, FontGlyph
};

// Compact 24-byte display list command (was 76 bytes!) so 500k+ triangle .obj models never OOM 32-bit VA space.
// LoadMatrix / MultMatrix store their 16 floats in DisplayListObj::matrices[u0].
struct DLCmd {
    DLCmdType type;
    uint32_t u0 = 0;
    uint32_t u1 = 0;
    float f[4] = {};
};

struct FontGlyphInfo {
    uint32_t atlasTexId = 0;
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
    float w = 0, h = 0;
    float ascent = 0;
    float advanceX = 0;
};

struct FontAtlasEntry {
    uint32_t atlasTexId = 0;
    FontGlyphInfo glyphs[256];
};

struct BakedSubDraw {
    StaticVramSlice slice;
    uint8_t topo = 0;               // 0=TRI, 1=LINE, 2=POINT
    float lineWidth = -1.0f;        // <0 => inherit caller lineWidth
    bool useCallerColor = true;
    int8_t cullEnableOverride = -1; // -1=inherit, 0=off, 1=on
    int8_t cullModeOverride = -1;   // -1=inherit, 1=FRONT, 2=BACK
    int8_t polyModeOverride = -1;   // -1=inherit, 0=FILL, 1=LINE
    int8_t frontFaceOverride = -1;  // -1=inherit, 0=CCW, 1=CW
    int8_t lightingOverride = -1;   // -1=inherit, 0=off, 1=on
    bool pickIsAABB = false;
    std::vector<float> pickPos;     // x,y,z triples for CPU GL_SELECT picking only
};

struct DisplayListObj {
    bool isFontGlyph = false;
    bool isBaked = false;
    bool hasNetMatrix = false;
    Mat4 netMatrix = Mat4::identity();
    FontGlyphInfo glyph;
    std::vector<BakedSubDraw> bakedDraws;
    std::deque<DLCmd> cmds;      // Chunked storage: zero huge contiguous reallocations in 32-bit VA space
    std::vector<Mat4> matrices;  // Side storage for LoadMatrix / MultMatrix commands (indexed by cmd.u0)
};

// ============================================================================
// Saved Attribute State (glPushAttrib / glPopAttrib)
// ============================================================================
struct SavedAttrib {
    GLbitfield mask = 0;
    // Current
    float color[4];
    float normal[3];
    float texCoord[2];
    // Enable / Polygon / Line / Depth / Color / List
    bool depthTest, lighting, cullFace, blend, alphaTest, scissorTest, texture2D;
    bool colorMaterial, lineStipple, polyOffsetFill, polyOffsetLine, normalize;
    bool lightEnabled[8];
    GLenum frontPolyMode, backPolyMode, cullFaceMode, frontFace;
    GLenum depthFunc, blendSrc, blendDst, alphaFunc, shadeModel, drawBuffer;
    bool depthMask;
    float alphaRef, lineWidth, polyOffsetFactor, polyOffsetUnits;
    float blendConst[4];
    GLint stippleFactor;
    GLushort stipplePattern;
    GLuint listBase;
};

// ============================================================================
// CPU GL_SELECT Clip-Space Picking
// ============================================================================
struct ClipVert {
    float x, y, z, w;
};

static bool clipTriangleToUnitCube(const ClipVert inTri[3], float& outMinZ, float& outMaxZ) {
    ClipVert bufA[16], bufB[16];
    int n = 3;
    bufA[0] = inTri[0]; bufA[1] = inTri[1]; bufA[2] = inTri[2];

    for (int plane = 0; plane < 6; ++plane) {
        if (n == 0) return false;
        int outN = 0;
        for (int i = 0; i < n; ++i) {
            const ClipVert& a = bufA[i];
            const ClipVert& b = bufA[(i + 1) % n];
            auto eval = [plane](const ClipVert& v) -> float {
                switch (plane) {
                    case 0: return v.x + v.w;
                    case 1: return v.w - v.x;
                    case 2: return v.y + v.w;
                    case 3: return v.w - v.y;
                    case 4: return v.z + v.w;
                    default: return v.w - v.z;
                }
            };
            float da = eval(a), db = eval(b);
            bool inA = (da >= 0.0f), inB = (db >= 0.0f);
            if (inA && inB) {
                if (outN < 16) bufB[outN++] = b;
            } else if (inA && !inB) {
                float t = da / (da - db);
                if (outN < 16) bufB[outN++] = { a.x + t * (b.x - a.x), a.y + t * (b.y - a.y),
                                                a.z + t * (b.z - a.z), a.w + t * (b.w - a.w) };
            } else if (!inA && inB) {
                float t = da / (da - db);
                if (outN < 16) bufB[outN++] = { a.x + t * (b.x - a.x), a.y + t * (b.y - a.y),
                                                a.z + t * (b.z - a.z), a.w + t * (b.w - a.w) };
                if (outN < 16) bufB[outN++] = b;
            }
        }
        n = outN;
        for (int i = 0; i < n; ++i) bufA[i] = bufB[i];
    }
    if (n == 0) return false;
    bool any = false;
    for (int i = 0; i < n; ++i) {
        if (bufA[i].w > 1e-7f) {
            float z01 = std::clamp((bufA[i].z / bufA[i].w) * 0.5f + 0.5f, 0.0f, 1.0f);
            outMinZ = std::min(outMinZ, z01);
            outMaxZ = std::max(outMaxZ, z01);
            any = true;
        }
    }
    return any;
}

static bool clipSegmentToUnitCube(const ClipVert& a, const ClipVert& b, float& outMinZ, float& outMaxZ) {
    float t0 = 0.0f, t1 = 1.0f;
    for (int plane = 0; plane < 6; ++plane) {
        auto eval = [plane](const ClipVert& v) -> float {
            switch (plane) {
                case 0: return v.x + v.w;
                case 1: return v.w - v.x;
                case 2: return v.y + v.w;
                case 3: return v.w - v.y;
                case 4: return v.z + v.w;
                default: return v.w - v.z;
            }
        };
        float da = eval(a), db = eval(b);
        if (da < 0.0f && db < 0.0f) return false;
        if (da < 0.0f || db < 0.0f) {
            float t = da / (da - db);
            if (da < 0.0f) t0 = std::max(t0, t);
            else           t1 = std::min(t1, t);
            if (t0 > t1) return false;
        }
    }
    auto sample = [&](float t) {
        float w = a.w + t * (b.w - a.w);
        if (w > 1e-7f) {
            float z = a.z + t * (b.z - a.z);
            float z01 = std::clamp((z / w) * 0.5f + 0.5f, 0.0f, 1.0f);
            outMinZ = std::min(outMinZ, z01);
            outMaxZ = std::max(outMaxZ, z01);
        }
    };
    sample(t0);
    sample(t1);
    return true;
}

// ============================================================================
// Main OpenGL 1.1 State Machine backed by VkBackend
// ============================================================================
struct GlContext {
    VkBackend vk;
    HDC boundDC = nullptr;
    HWND hwnd = nullptr;

    // Matrix stacks
    GLenum matrixMode = GL_MODELVIEW;
    std::vector<Mat4> mvStack;
    std::vector<Mat4> projStack;
    std::vector<Mat4> texStack;
    float normalMat[9] = { 1,0,0, 0,1,0, 0,0,1 };
    bool normalMatDirty = true;

    // Current vertex attributes
    float curColor[4] = { 1, 1, 1, 1 };
    float curNormal[3] = { 0, 0, 1 };
    float curTexCoord[2] = { 0, 0 };

    // Viewport & Scissor
    int vpX = 0, vpY = 0, vpW = 800, vpH = 600;
    int scX = 0, scY = 0, scW = 800, scH = 600;
    bool vpExplicit = false;

    // Clear state
    float clearColor[4] = { 0, 0, 0, 1 };
    float clearDepth = 1.0f;

    // Enables
    bool depthTest = false;
    bool lighting = false;
    bool cullFace = false;
    bool blend = false;
    bool alphaTest = false;
    bool scissorTest = false;
    bool texture2D = false;
    bool colorMaterial = false;
    bool lineStipple = false;
    bool polyOffsetFill = false;
    bool polyOffsetLine = false;
    bool normalize = false;
    bool twoSidedLight = false;
    bool localViewer = false;

    // Raster / Depth / Blend state
    GLenum frontPolyMode = GL_FILL;
    GLenum backPolyMode = GL_FILL;
    GLenum cullFaceMode = GL_BACK;
    GLenum frontFace = GL_CCW;
    GLenum depthFunc = GL_LESS;
    bool depthMask = true;
    GLenum blendSrc = GL_ONE;
    GLenum blendDst = GL_ZERO;
    float blendConst[4] = { 0, 0, 0, 0 };
    GLenum alphaFunc = GL_ALWAYS;
    float alphaRef = 0.0f;
    GLenum shadeModel = GL_SMOOTH;
    GLenum drawBuffer = GL_BACK;
    GLenum readBuffer = GL_BACK;
    float lineWidth = 1.0f;
    float polyOffsetFactor = 0.0f;
    float polyOffsetUnits = 0.0f;
    GLint stippleFactor = 1;
    GLushort stipplePattern = 0xFFFF;
    GLenum texEnvMode = GL_MODULATE;

    // Lighting
    float sceneAmbient[4] = { 0.2f, 0.2f, 0.2f, 1.0f };
    LightDataUBO lights[8] = {};

    // Textures
    GLuint boundTex = 0;
    GLuint nextTexId = 1;
    struct TexParamCache {
        VkFilter minF = VK_FILTER_LINEAR;
        VkFilter magF = VK_FILTER_LINEAR;
        VkSamplerAddressMode wrapS = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        VkSamplerAddressMode wrapT = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    };
    std::unordered_map<GLuint, TexParamCache> texParams;

    // Client vertex array state
    bool vertexArrayEnabled = false;
    GLint vaSize = 3;
    GLenum vaType = GL_FLOAT;
    GLsizei vaStride = 0;
    const void* vaPtr = nullptr;

    // Immediate mode assembly
    bool inBegin = false;
    GLenum beginMode = GL_TRIANGLES;
    std::vector<VkVert> primVerts;
    std::vector<VkVert> scratchVerts;
    float lineAccumDist = 0.0f;

    // Batch state (accumulates vertices across glBegin/glEnd + matrix changes!)
    std::vector<VkVert> batchVerts;
    bool batchActive = false;
    PipelineStateKey batchKey = {};
    uint32_t batchTexId = 0;
    SceneUBO batchUbo = {};
    int batchVp[4] = {};
    bool batchScissor = false;
    int batchSc[4] = {};
    float batchLineWidth = 1.0f;
    float batchBiasF = 0.0f, batchBiasU = 0.0f;
    float batchBlendConst[4] = {};

    // Display lists
    GLuint nextListId = 1;
    GLuint listBase = 0;
    GLuint compilingList = 0;
    GLenum compileMode = 0;
    int nestedNewListDepth = 0;
    std::unordered_map<GLuint, DisplayListObj> lists;

    // Cached GDI Font Atlases (prevents Endorphin's 2x/frame font rebuild stall!)
    std::unordered_map<std::string, FontAtlasEntry> fontCache;
    float rasterX = 0.0f, rasterY = 0.0f;
    bool rasterValid = false;

    // Attribute stack
    std::vector<SavedAttrib> attribStack;

    // Selection (GL_SELECT)
    GLenum renderMode = GL_RENDER;
    GLuint* selectBuf = nullptr;
    GLsizei selectBufSize = 0;
    GLsizei selectCursor = 0;
    GLint selectHits = 0;
    bool selectOverflow = false;
    std::vector<GLuint> nameStack;
    bool pendingHit = false;
    float pendingMinZ = 1.0f;
    float pendingMaxZ = 0.0f;

    // Pixel pack/unpack
    GLint unpackAlignment = 4;

    GlContext() {
        mvStack.push_back(Mat4::identity());
        projStack.push_back(Mat4::identity());
        texStack.push_back(Mat4::identity());
        for (int i = 0; i < 8; ++i) {
            lights[i].pos[2] = 1.0f; // (0, 0, 1, 0) default directional
            lights[i].ambient[3] = 1.0f;
            if (i == 0) {
                lights[i].diffuse[0] = lights[i].diffuse[1] = lights[i].diffuse[2] = lights[i].diffuse[3] = 1.0f;
                lights[i].specular[0] = lights[i].specular[1] = lights[i].specular[2] = lights[i].specular[3] = 1.0f;
            } else {
                lights[i].diffuse[3] = 1.0f;
                lights[i].specular[3] = 1.0f;
            }
            lights[i].spotDirCutoff[2] = -1.0f;
            lights[i].spotDirCutoff[3] = -2.0f;
            lights[i].attenEnabled[0] = 1.0f;
            lights[i].attenEnabled[3] = 0.0f;
        }
    }

    std::vector<Mat4>& activeStack() {
        if (matrixMode == GL_PROJECTION) return projStack;
        if (matrixMode == GL_TEXTURE) return texStack;
        return mvStack;
    }

    const Mat4& mv() const { return mvStack.back(); }
    const Mat4& proj() const { return projStack.back(); }

    // Eliminates Endorphin's short camera far-clipping plane on large environments while
    // keeping exact zNear, D32_SFLOAT depth precision (0.02% delta), and untouched 2D overlays.
    static Mat4 extendFarClip(const Mat4& p) {
        static const bool disabled = (GetEnvironmentVariableA("ENDORPHIN_NO_FAR_CLIP_EXTEND", nullptr, 0) > 0);
        if (disabled) return p;

        // 1. Right-handed perspective projection (including gluPickMatrix * gluPerspective):
        //    Convert finite zFar to an infinite far plane (m[10] = -1, m[14] = -2*zNear).
        //    In viewport.vert, clip.z_vk = (clip.z + clip.w)*0.5 = d - zNear => z_ndc = 1 - zNear/d < 1.
        if (fabsf(p.m[3]) < 1e-6f && fabsf(p.m[7]) < 1e-6f &&
            fabsf(p.m[11] + 1.0f) < 1e-5f && fabsf(p.m[15]) < 1e-6f &&
            p.m[10] < -1.0f && p.m[14] < 0.0f) {
            double denomNear = (double)p.m[10] - 1.0;
            double denomFar  = (double)p.m[10] + 1.0;
            if (denomNear < -1.0 && denomFar < -1e-9) {
                double zNear = (double)p.m[14] / denomNear;
                double zFar  = (double)p.m[14] / denomFar;
                if (zNear > 1e-6 && zFar > zNear && zFar >= 5.0) {
                    Mat4 out = p;
                    out.m[10] = -1.0f;
                    out.m[14] = (float)(-2.0 * zNear);
                    return out;
                }
            }
        }

        // 2. 3D Orthographic projection (Top / Front / Side cameras):
        //    Skip 2D HUD overlays where (zFar - zNear) <= 10.0 (e.g. glOrtho(0,w,0,h,-1,1)).
        if (fabsf(p.m[3]) < 1e-6f && fabsf(p.m[7]) < 1e-6f &&
            fabsf(p.m[11]) < 1e-6f && fabsf(p.m[15] - 1.0f) < 1e-5f &&
            p.m[10] < -1e-9f && fabsf(p.m[2]) < 1e-6f && fabsf(p.m[6]) < 1e-6f) {
            double fn = -2.0 / (double)p.m[10];
            if (fn >= 10.0 && fn < 50000.0) {
                double mid = -(double)p.m[14] * 0.5 * fn;
                double halfNew = 25000.0;
                double newNear = mid - halfNew;
                double newFar  = mid + halfNew;
                double newFn   = newFar - newNear;
                Mat4 out = p;
                out.m[10] = (float)(-2.0 / newFn);
                out.m[14] = (float)(-(newFar + newNear) / newFn);
                return out;
            }
        }
        return p;
    }

    bool  camBaseProcessed = false;
    bool  camFovOverridden = false;
    float camBaseFovY      = 45.0f;
    float camOverrideFovY  = 45.0f;

    bool is3dPerspectiveViewport() const {
        const Mat4& p = proj();
        return (vpW > 150 && vpH > 150 &&
                fabsf(p.m[3]) < 1e-6f && fabsf(p.m[7]) < 1e-6f &&
                fabsf(p.m[11] + 1.0f) < 1e-5f && fabsf(p.m[15]) < 1e-6f &&
                p.m[5] > 0.1f);
    }

    void syncCameraKeyframeBase() {
        if (camBaseProcessed || mvStack.size() != 1 || !is3dPerspectiveViewport()) return;
        camBaseProcessed = true;
        const Mat4& p = proj();
        // Only record base camera pose & FOV during GL_RENDER (GL_SELECT multiplies gluPickMatrix
        // onto proj, which scales p.m[5] by vpH/pickH and would corrupt curFovYDeg!).
        if (renderMode == GL_RENDER) {
            float curFovYDeg = (p.m[5] > 0.1f) ? (2.0f * atanf(1.0f / p.m[5]) * 57.2957795f) : 45.0f;
            if (curFovYDeg >= 5.0f && curFovYDeg <= 170.0f) {
                camBaseFovY = curFovYDeg;
            }
            const Mat4& mv0 = mvStack[0];
            bool isIdent = (fabsf(mv0.m[0] - 1.0f) < 1e-5f && fabsf(mv0.m[5] - 1.0f) < 1e-5f &&
                            fabsf(mv0.m[10] - 1.0f) < 1e-5f && fabsf(mv0.m[12]) < 1e-5f &&
                            fabsf(mv0.m[13]) < 1e-5f && fabsf(mv0.m[14]) < 1e-5f);
            if (!isIdent) {
                EndorphinCamKeys::recordLiveViewportCamera(mv0.m, camBaseFovY);
            }
        }
        float overView[16];
        float overFovY = camBaseFovY;
        if (EndorphinCamKeys::evaluateCameraOverride(overView, overFovY)) {
            memcpy(mvStack[0].m, overView, 64);
            normalMatDirty = true;
            camFovOverridden = true;
            camOverrideFovY = overFovY;
        } else {
            float overRollDeg = 0.0f;
            if (EndorphinCamKeys::getManualRollOverride(overRollDeg)) {
                EndorphinCamKeys::applyRollToViewMatrix(mvStack[0].m, overRollDeg);
                normalMatDirty = true;
            }
            if (EndorphinCamKeys::getManualFovOverride(overFovY)) {
                camFovOverridden = true;
                camOverrideFovY = overFovY;
            } else {
                camFovOverridden = false;
            }
        }
        vk.setCameraViewMatrix(mvStack[0].m);
    }

    Mat4 effectiveProj() const {
        Mat4 p = extendFarClip(proj());
        if (camFovOverridden && is3dPerspectiveViewport() && p.m[5] > 0.1f) {
            // Scale m[0] & m[5] by tan(baseFov/2)/tan(overrideFov/2) instead of overwriting m[5]:
            // preserves gluPickMatrix's (vpW/pickW, vpH/pickH) scale during GL_SELECT picking!
            float fovScale = tanf(camBaseFovY * 0.5f * 0.0174532925f) /
                             tanf(camOverrideFovY * 0.5f * 0.0174532925f);
            p.m[0] *= fovScale;
            p.m[5] *= fovScale;
        }
        return p;
    }

    void ensureNormalMat() {
        if (normalMatDirty) {
            computeNormalMatrix(mv(), normalMat);
            normalMatDirty = false;
        }
    }

    void initBackendIfNeeded(HDC hdc) {
        if (vk.isInitialized()) return;
        HWND w = hdc ? WindowFromDC(hdc) : nullptr;
        if (w) {
            hwnd = w;
            EndorphinSplash::applyAppIconToRootOf(w);
            EndorphinCamKeys::attachViewportHwnd(w);
            vk.init(w);
            if (!vpExplicit && vk.isInitialized()) {
                vpX = 0; vpY = 0;
                vpW = (int)vk.width();
                vpH = (int)vk.height();
                scX = 0; scY = 0; scW = vpW; scH = vpH;
            }
        }
    }

    // Convert an OpenGL projection matrix (NDC Z in [-1,+1], near=-1, far=+1) into
    // Vulkan Reversed-Z clip space (NDC Z in [0,+1], near=+1, far=0) in double precision.
    // For infinite perspective (m[10]==-1, m[11]==-1, m[14]==-2*zNear), row2 becomes
    // [0, 0, 0, +zNear], yielding z_ndc = zNear / d with ZERO float32 cancellation
    // and full 23-bit mantissa precision across all distances (eliminates far Z-fighting).
    static Mat4 toVulkanReversedZProj(const Mat4& p) {
        Mat4 out = p;
        if (fabsf(p.m[3]) < 1e-6f && fabsf(p.m[7]) < 1e-6f &&
            fabsf(p.m[11] + 1.0f) < 1e-5f && fabsf(p.m[15]) < 1e-6f &&
            fabsf(p.m[10] + 1.0f) < 1e-6f && p.m[14] < 0.0f) {
            // Exact infinite Reversed-Z: clip.z = +zNear, clip.w = -eye.z => z_ndc = zNear / d
            out.m[2]  = 0.0f;
            out.m[6]  = 0.0f;
            out.m[10] = 0.0f;
            out.m[14] = (float)(-0.5 * (double)p.m[14]);
            return out;
        }
        // General Reversed-Z mapping: clip_vk.z = 0.5 * (clip_gl.w - clip_gl.z)
        out.m[2]  = (float)(0.5 * ((double)p.m[3]  - (double)p.m[2]));
        out.m[6]  = (float)(0.5 * ((double)p.m[7]  - (double)p.m[6]));
        out.m[10] = (float)(0.5 * ((double)p.m[11] - (double)p.m[10]));
        out.m[14] = (float)(0.5 * ((double)p.m[15] - (double)p.m[14]));
        return out;
    }

    SceneUBO buildSceneUBO(const Mat4* overrideProj = nullptr) const {
        SceneUBO u = {};
        Mat4 ep = toVulkanReversedZProj(overrideProj ? *overrideProj : effectiveProj());
        memcpy(u.proj, ep.m, sizeof(u.proj));
        memcpy(u.sceneAmbient, sceneAmbient, sizeof(u.sceneAmbient));
        u.alphaParams[0] = alphaRef;
        u.alphaParams[1] = (float)alphaFunc;
        u.alphaParams[2] = (float)texEnvMode;
        u.alphaParams[3] = (float)stippleFactor;
        u.extraParams[0] = (uint32_t)stipplePattern;
        memcpy(u.lights, lights, sizeof(u.lights));
        return u;
    }

    uint32_t currentVertFlags() const {
        uint32_t f = 0;
        if (lighting) f |= 0x01u;
        if (texture2D && boundTex != 0) f |= 0x02u;
        if (alphaTest) f |= 0x04u;
        if (twoSidedLight) f |= 0x10u;
        if (localViewer) f |= 0x20u;
        if (lineStipple) f |= 0x40u;
        return f;
    }

    uint8_t effectivePolyMode() const {
        if (cullFace && cullFaceMode == GL_BACK) return (frontPolyMode == GL_LINE) ? 1 : 0;
        if (cullFace && cullFaceMode == GL_FRONT) return (backPolyMode == GL_LINE) ? 1 : 0;
        return (frontPolyMode == GL_LINE || backPolyMode == GL_LINE) ? 1 : 0;
    }

    PipelineStateKey buildPipelineKey(uint8_t topology) const {
        PipelineStateKey k = {};
        k.topology = topology;
        k.polygonMode = (topology == 0) ? effectivePolyMode() : 0;
        if (topology == 0 && cullFace) {
            if (cullFaceMode == GL_FRONT) k.cullMode = 1;
            else if (cullFaceMode == GL_BACK) k.cullMode = 2;
            else k.cullMode = 0;
        } else {
            k.cullMode = 0;
        }
        k.frontFace = (frontFace == GL_CW) ? 1 : 0;
        k.depthTest = depthTest ? 1 : 0;
        k.depthWrite = depthMask ? 1 : 0;
        k.depthOp = glToVkCompareOp(depthFunc);
        k.depthBias = ((k.polygonMode == 1 && polyOffsetLine) || (k.polygonMode == 0 && polyOffsetFill)) ? 1 : 0;
        k.blendEnable = blend ? 1 : 0;
        k.blendSrc = glToVkBlendFactor(blendSrc);
        k.blendDst = glToVkBlendFactor(blendDst);
        k.colorWrite = (drawBuffer != GL_NONE) ? 1 : 0;
        return k;
    }

    void flushBatch() {
        if (batchVerts.empty()) {
            batchActive = false;
            return;
        }
        if (!vk.isInitialized()) {
            batchVerts.clear();
            batchActive = false;
            return;
        }
        if (!vk.ensureFrameStarted(clearColor, 1.0f - clearDepth)) {
            batchVerts.clear();
            batchActive = false;
            return;
        }
        // Chunk by multiple of 6 verts (<= MAX_VERTS_PER_FRAME) so primitives never split and verts never drop!
        constexpr uint32_t kMaxChunk = (MAX_VERTS_PER_FRAME / 6u) * 6u;
        size_t total = batchVerts.size();
        size_t offset = 0;
        while (offset < total) {
            uint32_t chunk = (uint32_t)std::min<size_t>(total - offset, kMaxChunk);
            uint32_t firstVert = 0;
            VkVert* dst = vk.reserveVerts(chunk, firstVert);
            if (!dst) break;
            memcpy(dst, batchVerts.data() + offset, chunk * sizeof(VkVert));
            vk.submitDraw(batchKey, batchUbo, batchTexId,
                          batchVp[0], batchVp[1], batchVp[2], batchVp[3],
                          batchScissor, batchSc[0], batchSc[1], batchSc[2], batchSc[3],
                          batchLineWidth, batchBiasF, batchBiasU, batchBlendConst,
                          firstVert, chunk);
            offset += chunk;
        }
        batchVerts.clear();
        batchActive = false;
    }

    void ensureBatchCompatible(const PipelineStateKey& key, const SceneUBO& ubo, uint32_t texId,
                               float lw, float bf, float bu, const float bc[4]) {
        if (batchActive) {
            bool same = (batchKey.pack() == key.pack())
                && (batchTexId == texId)
                && (batchVp[0] == vpX && batchVp[1] == vpY && batchVp[2] == vpW && batchVp[3] == vpH)
                && (batchScissor == scissorTest)
                && (!scissorTest || (batchSc[0] == scX && batchSc[1] == scY && batchSc[2] == scW && batchSc[3] == scH))
                && (batchLineWidth == lw)
                && (batchBiasF == bf && batchBiasU == bu)
                && (memcmp(batchBlendConst, bc, 16) == 0)
                && (memcmp(&batchUbo, &ubo, sizeof(SceneUBO)) == 0)
                && (batchVerts.size() < 65536);
            if (!same) flushBatch();
        }
        if (!batchActive) {
            batchActive = true;
            batchKey = key;
            batchTexId = texId;
            batchUbo = ubo;
            batchVp[0] = vpX; batchVp[1] = vpY; batchVp[2] = vpW; batchVp[3] = vpH;
            batchScissor = scissorTest;
            batchSc[0] = scX; batchSc[1] = scY; batchSc[2] = scW; batchSc[3] = scH;
            batchLineWidth = lw;
            batchBiasF = bf; batchBiasU = bu;
            memcpy(batchBlendConst, bc, 16);
        }
    }

    // ---- Selection hit helpers ----
    void flushSelectHit() {
        if (!pendingHit) return;
        pendingHit = false;
        if (!selectBuf || selectOverflow) return;
        GLsizei needed = 3 + (GLsizei)nameStack.size();
        if (selectCursor + needed > selectBufSize) {
            selectOverflow = true;
            return;
        }
        selectBuf[selectCursor++] = (GLuint)nameStack.size();
        selectBuf[selectCursor++] = (GLuint)((double)pendingMinZ * 4294967295.0);
        selectBuf[selectCursor++] = (GLuint)((double)pendingMaxZ * 4294967295.0);
        for (GLuint nm : nameStack) selectBuf[selectCursor++] = nm;
        selectHits++;
        pendingMinZ = 1.0f;
        pendingMaxZ = 0.0f;
    }

    void recordSelectVerts(uint8_t topo, const VkVert* verts, size_t count) {
        const Mat4 ep = effectiveProj();
        auto toClip = [&](const VkVert& v) -> ClipVert {
            float in4[4] = { v.pos[0], v.pos[1], v.pos[2], 1.0f };
            float out4[4];
            matTransformVec4(ep, in4, out4);
            return { out4[0], out4[1], out4[2], out4[3] };
        };
        if (topo == 0) {
            for (size_t i = 0; i + 2 < count; i += 3) {
                ClipVert tri[3] = { toClip(verts[i]), toClip(verts[i + 1]), toClip(verts[i + 2]) };
                float mn = 1.0f, mx = 0.0f;
                if (clipTriangleToUnitCube(tri, mn, mx)) {
                    if (!pendingHit) { pendingHit = true; pendingMinZ = mn; pendingMaxZ = mx; }
                    else { pendingMinZ = std::min(pendingMinZ, mn); pendingMaxZ = std::max(pendingMaxZ, mx); }
                }
            }
        } else if (topo == 1) {
            for (size_t i = 0; i + 1 < count; i += 2) {
                float mn = 1.0f, mx = 0.0f;
                if (clipSegmentToUnitCube(toClip(verts[i]), toClip(verts[i + 1]), mn, mx)) {
                    if (!pendingHit) { pendingHit = true; pendingMinZ = mn; pendingMaxZ = mx; }
                    else { pendingMinZ = std::min(pendingMinZ, mn); pendingMaxZ = std::max(pendingMaxZ, mx); }
                }
            }
        } else {
            for (size_t i = 0; i < count; ++i) {
                ClipVert c = toClip(verts[i]);
                if (c.w > 1e-7f && fabsf(c.x) <= c.w && fabsf(c.y) <= c.w && fabsf(c.z) <= c.w) {
                    float z01 = std::clamp((c.z / c.w) * 0.5f + 0.5f, 0.0f, 1.0f);
                    if (!pendingHit) { pendingHit = true; pendingMinZ = z01; pendingMaxZ = z01; }
                    else { pendingMinZ = std::min(pendingMinZ, z01); pendingMaxZ = std::max(pendingMaxZ, z01); }
                }
            }
        }
    }

    void emitPrimitives(uint8_t topo, const VkVert* verts, size_t count) {
        if (count == 0) return;
        if (renderMode == GL_SELECT) {
            recordSelectVerts(topo, verts, count);
            return;
        }
        PipelineStateKey key = buildPipelineKey(topo);
        SceneUBO ubo = buildSceneUBO();
        uint32_t texId = (texture2D && boundTex != 0) ? boundTex : 0;
        ensureBatchCompatible(key, ubo, texId, lineWidth, polyOffsetFactor, polyOffsetUnits, blendConst);
        batchVerts.insert(batchVerts.end(), verts, verts + count);
    }

    float screenEdgeLen(const VkVert& a, const VkVert& b) const {
        const Mat4& P = proj();
        float inA[4] = { a.pos[0], a.pos[1], a.pos[2], 1.0f };
        float inB[4] = { b.pos[0], b.pos[1], b.pos[2], 1.0f };
        float cA[4], cB[4];
        matTransformVec4(P, inA, cA);
        matTransformVec4(P, inB, cB);
        float wA = (fabsf(cA[3]) > 1e-6f) ? cA[3] : 1.0f;
        float wB = (fabsf(cB[3]) > 1e-6f) ? cB[3] : 1.0f;
        float vw = (vpW > 0) ? (float)vpW : (float)vk.width();
        float vh = (vpH > 0) ? (float)vpH : (float)vk.height();
        float dx = ((cB[0] / wB) - (cA[0] / wA)) * 0.5f * vw;
        float dy = ((cB[1] / wB) - (cA[1] / wA)) * 0.5f * vh;
        return sqrtf(dx * dx + dy * dy);
    }

    void flushImmediateMode() {
        size_t n = primVerts.size();
        if (n == 0) return;

        // Special case: wireframe GL_QUADS or GL_POLYGON (including Endorphin's stippled 2D
        // selection marquee box & camera safe frame) -> emit clean perimeter lines with exact
        // screen-pixel lineDist (no interior diagonal, works in all drag directions!).
        bool suppressDiag = (effectivePolyMode() == 1 &&
                             (beginMode == GL_QUADS || beginMode == GL_POLYGON) &&
                             (!cullFace || lineStipple));

        auto& out = scratchVerts;
        out.clear();
        uint8_t topo = 0;

        auto pushEdge = [&](VkVert a, VkVert b, float& dist) {
            if (lineStipple) {
                float len = screenEdgeLen(a, b);
                a.lineDist = dist;
                dist += len;
                b.lineDist = dist;
            }
            out.push_back(a);
            out.push_back(b);
        };

        if (beginMode == GL_POINTS) {
            topo = 2;
            emitPrimitives(2, primVerts.data(), n);
            primVerts.clear();
            return;
        }
        if (beginMode == GL_LINES) {
            topo = 1;
            size_t count = n & ~size_t(1);
            if (lineStipple && count >= 2) {
                out.reserve(count);
                for (size_t i = 0; i < count; i += 2) {
                    float dist = 0.0f;
                    pushEdge(primVerts[i], primVerts[i + 1], dist);
                }
                emitPrimitives(1, out.data(), out.size());
            } else {
                emitPrimitives(1, primVerts.data(), count);
            }
            primVerts.clear();
            return;
        }
        if (beginMode == GL_LINE_STRIP || beginMode == GL_LINE_LOOP) {
            topo = 1;
            if (n >= 2) {
                out.reserve(n * 2);
                float dist = 0.0f;
                for (size_t i = 0; i + 1 < n; ++i) pushEdge(primVerts[i], primVerts[i + 1], dist);
                if (beginMode == GL_LINE_LOOP && n >= 3) pushEdge(primVerts[n - 1], primVerts[0], dist);
                emitPrimitives(1, out.data(), out.size());
            }
            primVerts.clear();
            return;
        }

        if (suppressDiag) {
            topo = 1;
            if (beginMode == GL_QUADS) {
                out.reserve(n * 2);
                for (size_t i = 0; i + 3 < n; i += 4) {
                    float dist = 0.0f;
                    pushEdge(primVerts[i],     primVerts[i + 1], dist);
                    pushEdge(primVerts[i + 1], primVerts[i + 2], dist);
                    pushEdge(primVerts[i + 2], primVerts[i + 3], dist);
                    pushEdge(primVerts[i + 3], primVerts[i],     dist);
                }
            } else { // GL_POLYGON
                out.reserve(n * 2);
                float dist = 0.0f;
                for (size_t i = 0; i < n; ++i) {
                    pushEdge(primVerts[i], primVerts[(i + 1) % n], dist);
                }
            }
            emitPrimitives(1, out.data(), out.size());
            primVerts.clear();
            return;
        }

        topo = 0;
        switch (beginMode) {
            case GL_TRIANGLES:
                emitPrimitives(0, primVerts.data(), (n / 3) * 3);
                primVerts.clear();
                return;
            case GL_TRIANGLE_STRIP:
                if (n >= 3) {
                    out.reserve((n - 2) * 3);
                    for (size_t i = 0; i + 2 < n; ++i) {
                        if ((i & 1) == 0) {
                            out.push_back(primVerts[i]); out.push_back(primVerts[i + 1]); out.push_back(primVerts[i + 2]);
                        } else {
                            out.push_back(primVerts[i + 1]); out.push_back(primVerts[i]); out.push_back(primVerts[i + 2]);
                        }
                    }
                }
                break;
            case GL_TRIANGLE_FAN:
            case GL_POLYGON:
                if (n >= 3) {
                    out.reserve((n - 2) * 3);
                    for (size_t i = 1; i + 1 < n; ++i) {
                        out.push_back(primVerts[0]); out.push_back(primVerts[i]); out.push_back(primVerts[i + 1]);
                    }
                }
                break;
            case GL_QUADS:
                if (n >= 4) {
                    out.reserve((n / 4) * 6);
                    for (size_t i = 0; i + 3 < n; i += 4) {
                        out.push_back(primVerts[i]);     out.push_back(primVerts[i + 1]); out.push_back(primVerts[i + 2]);
                        out.push_back(primVerts[i]);     out.push_back(primVerts[i + 2]); out.push_back(primVerts[i + 3]);
                    }
                }
                break;
            case GL_QUAD_STRIP:
                if (n >= 4) {
                    out.reserve(((n / 2) - 1) * 6);
                    for (size_t i = 0; i + 3 < n; i += 2) {
                        out.push_back(primVerts[i]);     out.push_back(primVerts[i + 1]); out.push_back(primVerts[i + 3]);
                        out.push_back(primVerts[i]);     out.push_back(primVerts[i + 3]); out.push_back(primVerts[i + 2]);
                    }
                }
                break;
            default:
                break;
        }
        if (!out.empty()) emitPrimitives(0, out.data(), out.size());
        primVerts.clear();
    }

    void pushVertex(float x, float y, float z) {
        ensureNormalMat();
        VkVert v = {};
        matTransformPos(mv(), x, y, z, v.pos);
        transformNormal(normalMat, curNormal[0], curNormal[1], curNormal[2], v.normal);
        memcpy(v.color, curColor, 16);
        v.uv[0] = curTexCoord[0];
        v.uv[1] = curTexCoord[1];
        v.flags = currentVertFlags();
        v.lineDist = 0.0f;
        primVerts.push_back(v);
    }

    // ---- Cached GDI Font Atlas Builder ----
    const FontAtlasEntry* getOrBuildFontAtlas(HDC hdc) {
        HFONT hFont = (HFONT)GetCurrentObject(hdc, OBJ_FONT);
        LOGFONTA lf = {};
        if (!hFont || GetObjectA(hFont, sizeof(lf), &lf) == 0) {
            lf.lfHeight = -14;
            lf.lfWeight = 400;
            strcpy_s(lf.lfFaceName, "Arial");
        }
        char keyBuf[128];
        snprintf(keyBuf, sizeof(keyBuf), "%s|%ld|%ld|%u", lf.lfFaceName, lf.lfHeight, lf.lfWeight, (unsigned)lf.lfItalic);
        std::string key(keyBuf);

        auto it = fontCache.find(key);
        if (it != fontCache.end()) return &it->second;

        // Build 512x256 RGBA8 atlas for ASCII 32..127
        const int atlasW = 512, atlasH = 256;
        HDC memDC = CreateCompatibleDC(hdc);
        BITMAPINFO bmi = {};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = atlasW;
        bmi.bmiHeader.biHeight = -atlasH; // top-down
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        void* bits = nullptr;
        HBITMAP bmp = CreateDIBSection(memDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        HGDIOBJ oldBmp = SelectObject(memDC, bmp);
        HGDIOBJ oldFont = hFont ? SelectObject(memDC, hFont) : nullptr;

        memset(bits, 0, atlasW * atlasH * 4);
        SetBkMode(memDC, TRANSPARENT);
        SetTextColor(memDC, RGB(255, 255, 255));

        TEXTMETRICA tm = {};
        GetTextMetricsA(memDC, &tm);
        int cellH = std::max((int)tm.tmHeight + 4, 16);

        FontAtlasEntry entry = {};
        uint32_t texId = vk.allocInternalTexId();
        entry.atlasTexId = texId;

        int penX = 2, penY = 2;
        for (int c = 32; c < 128; ++c) {
            char ch = (char)c;
            SIZE sz = {};
            GetTextExtentPoint32A(memDC, &ch, 1, &sz);
            int gw = std::max((int)sz.cx, 1);
            int gh = std::max((int)sz.cy, 1);
            if (penX + gw + 2 >= atlasW) {
                penX = 2;
                penY += cellH;
                if (penY + gh + 2 >= atlasH) break;
            }
            TextOutA(memDC, penX, penY, &ch, 1);

            FontGlyphInfo& g = entry.glyphs[c];
            g.atlasTexId = texId;
            g.u0 = (float)penX / (float)atlasW;
            g.v0 = (float)penY / (float)atlasH;
            g.u1 = (float)(penX + gw) / (float)atlasW;
            g.v1 = (float)(penY + gh) / (float)atlasH;
            g.w = (float)gw;
            g.h = (float)gh;
            g.ascent = (float)tm.tmAscent;
            g.advanceX = (float)gw;
            penX += gw + 3;
        }
        GdiFlush();

        // Convert BGR white pixels into RGBA white-with-luminance-alpha
        std::vector<uint8_t> rgba(atlasW * atlasH * 4);
        const uint8_t* src = reinterpret_cast<const uint8_t*>(bits);
        for (int i = 0; i < atlasW * atlasH; ++i) {
            uint8_t lum = std::max({ src[i * 4 + 0], src[i * 4 + 1], src[i * 4 + 2] });
            rgba[i * 4 + 0] = 255;
            rgba[i * 4 + 1] = 255;
            rgba[i * 4 + 2] = 255;
            rgba[i * 4 + 3] = lum;
        }

        if (oldFont) SelectObject(memDC, oldFont);
        SelectObject(memDC, oldBmp);
        DeleteObject(bmp);
        DeleteDC(memDC);

        vk.createTexture(texId, atlasW, atlasH, rgba.data(),
                         VK_FILTER_NEAREST, VK_FILTER_NEAREST,
                         VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);

        auto res = fontCache.emplace(std::move(key), entry);
        return &res.first->second;
    }

    void drawFontGlyph(const FontGlyphInfo& g) {
        if (!rasterValid || renderMode == GL_SELECT || g.atlasTexId == 0) return;

        // Build screen-space ortho projection over current viewport [vpX, vpX+vpW] x [vpY, vpY+vpH]
        Mat4 ortho = Mat4::identity();
        float w = (float)std::max(vpW, 1);
        float h = (float)std::max(vpH, 1);
        ortho.m[0] = 2.0f / w;
        ortho.m[5] = 2.0f / h;
        ortho.m[10] = -1.0f;
        ortho.m[12] = -(2.0f * vpX + w) / w;
        ortho.m[13] = -(2.0f * vpY + h) / h;

        PipelineStateKey key = {};
        key.topology = 0;
        key.polygonMode = 0;
        key.cullMode = 0;
        key.frontFace = 0;
        key.depthTest = 0;
        key.depthWrite = 0;
        key.depthOp = 7;
        key.depthBias = 0;
        key.blendEnable = 1;
        key.blendSrc = VK_BLEND_FACTOR_SRC_ALPHA;
        key.blendDst = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        key.colorWrite = 1;

        SceneUBO ubo = buildSceneUBO(&ortho);
        ensureBatchCompatible(key, ubo, g.atlasTexId, 1.0f, 0.0f, 0.0f, blendConst);

        float x0 = floorf(rasterX);
        float y0 = floorf(rasterY - (g.h - g.ascent));
        float x1 = x0 + g.w;
        float y1 = y0 + g.h;

        auto mk = [&](float px, float py, float u, float v) -> VkVert {
            VkVert vt = {};
            vt.pos[0] = px; vt.pos[1] = py; vt.pos[2] = 0.0f;
            vt.normal[2] = 1.0f;
            memcpy(vt.color, curColor, 16);
            vt.uv[0] = u; vt.uv[1] = v;
            vt.flags = 0x08u; // FONT_ATLAS
            return vt;
        };
        // Note: GDI atlas is top-down (v0=top, v1=bottom), OpenGL screen Y is bottom-up (y1=top, y0=bottom)
        VkVert vBL = mk(x0, y0, g.u0, g.v1);
        VkVert vBR = mk(x1, y0, g.u1, g.v1);
        VkVert vTR = mk(x1, y1, g.u1, g.v0);
        VkVert vTL = mk(x0, y1, g.u0, g.v0);
        batchVerts.push_back(vBL); batchVerts.push_back(vBR); batchVerts.push_back(vTR);
        batchVerts.push_back(vBL); batchVerts.push_back(vTR); batchVerts.push_back(vTL);

        rasterX += g.advanceX;
    }

    // Forward declaration for display list baking & replay
    void freeDisplayListVram(DisplayListObj& obj);
    void bakeDisplayList(DisplayListObj& obj);
    void replayDisplayList(GLuint id, int depth = 0);
};

// ============================================================================
// Global Context & Lock
// ============================================================================
static CRITICAL_SECTION g_cs;
static bool g_csInit = false;
static GlContext* g_curCtx = nullptr;
static bool g_movieCaptureActive = false;
static uint32_t g_movieCaptureW = 0;
static uint32_t g_movieCaptureH = 0;
static int g_movieSavedVp[4] = { 0, 0, 800, 600 };
static std::unordered_map<HGLRC, GlContext*> g_contexts;
static std::unordered_map<HWND, int> g_pixelFormats;
static uintptr_t g_nextHglrc = 0x1001;

struct ScopedLock {
    ScopedLock() { if (g_csInit) EnterCriticalSection(&g_cs); }
    ~ScopedLock() { if (g_csInit) LeaveCriticalSection(&g_cs); }
};

static inline bool isRecording() { return g_curCtx && g_curCtx->compilingList != 0; }
static inline bool shouldExec() { return g_curCtx && (g_curCtx->compilingList == 0 || g_curCtx->compileMode == GL_COMPILE_AND_EXECUTE); }
static inline void recMatrixCmd(DLCmdType type, const GLfloat* m) {
    if (g_curCtx && g_curCtx->compilingList != 0 && m) {
        auto& obj = g_curCtx->lists[g_curCtx->compilingList];
        Mat4 mat;
        memcpy(mat.m, m, 64);
        uint32_t idx = static_cast<uint32_t>(obj.matrices.size());
        obj.matrices.push_back(mat);
        obj.cmds.push_back({type, idx, 0});
    }
}

static inline void recCmd(const DLCmd& c) {
    if (g_curCtx && g_curCtx->compilingList != 0) {
        g_curCtx->lists[g_curCtx->compilingList].cmds.push_back(c);
    }
}

// ============================================================================
// Internal implementations (used by both GL API and Display List replay)
// ============================================================================
static void implEnable(GlContext* c, GLenum cap, bool val) {
    switch (cap) {
        case GL_DEPTH_TEST: c->depthTest = val; break;
        case GL_LIGHTING: c->lighting = val; break;
        case GL_CULL_FACE: c->cullFace = val; break;
        case GL_BLEND: c->blend = val; break;
        case GL_ALPHA_TEST: c->alphaTest = val; break;
        case GL_SCISSOR_TEST: c->scissorTest = val; break;
        case GL_TEXTURE_2D: c->texture2D = val; break;
        case GL_COLOR_MATERIAL: c->colorMaterial = val; break;
        case GL_LINE_STIPPLE: c->lineStipple = val; break;
        case GL_POLYGON_OFFSET_FILL: c->polyOffsetFill = val; break;
        case GL_POLYGON_OFFSET_LINE: c->polyOffsetLine = val; break;
        case GL_NORMALIZE: c->normalize = val; break;
        default:
            if (cap >= GL_LIGHT0 && cap <= GL_LIGHT7) {
                c->lights[cap - GL_LIGHT0].attenEnabled[3] = val ? 1.0f : 0.0f;
            }
            break;
    }
}

static void implPushAttrib(GlContext* c, GLbitfield mask) {
    SavedAttrib a = {};
    a.mask = mask;
    memcpy(a.color, c->curColor, 16);
    memcpy(a.normal, c->curNormal, 12);
    memcpy(a.texCoord, c->curTexCoord, 8);
    a.depthTest = c->depthTest; a.lighting = c->lighting; a.cullFace = c->cullFace;
    a.blend = c->blend; a.alphaTest = c->alphaTest; a.scissorTest = c->scissorTest;
    a.texture2D = c->texture2D; a.colorMaterial = c->colorMaterial; a.lineStipple = c->lineStipple;
    a.polyOffsetFill = c->polyOffsetFill; a.polyOffsetLine = c->polyOffsetLine; a.normalize = c->normalize;
    for (int i = 0; i < 8; ++i) a.lightEnabled[i] = c->lights[i].attenEnabled[3] > 0.5f;
    a.frontPolyMode = c->frontPolyMode; a.backPolyMode = c->backPolyMode;
    a.cullFaceMode = c->cullFaceMode; a.frontFace = c->frontFace;
    a.depthFunc = c->depthFunc; a.depthMask = c->depthMask;
    a.blendSrc = c->blendSrc; a.blendDst = c->blendDst; memcpy(a.blendConst, c->blendConst, 16);
    a.alphaFunc = c->alphaFunc; a.alphaRef = c->alphaRef; a.shadeModel = c->shadeModel;
    a.drawBuffer = c->drawBuffer; a.lineWidth = c->lineWidth;
    a.polyOffsetFactor = c->polyOffsetFactor; a.polyOffsetUnits = c->polyOffsetUnits;
    a.stippleFactor = c->stippleFactor; a.stipplePattern = c->stipplePattern;
    a.listBase = c->listBase;
    c->attribStack.push_back(a);
}

static void implPopAttrib(GlContext* c) {
    if (c->attribStack.empty()) return;
    SavedAttrib a = c->attribStack.back();
    c->attribStack.pop_back();
    GLbitfield m = a.mask;
    if (m & GL_CURRENT_BIT) {
        memcpy(c->curColor, a.color, 16);
        memcpy(c->curNormal, a.normal, 12);
        memcpy(c->curTexCoord, a.texCoord, 8);
    }
    if (m & GL_ENABLE_BIT) {
        c->depthTest = a.depthTest; c->lighting = a.lighting; c->cullFace = a.cullFace;
        c->blend = a.blend; c->alphaTest = a.alphaTest; c->scissorTest = a.scissorTest;
        c->texture2D = a.texture2D; c->colorMaterial = a.colorMaterial; c->lineStipple = a.lineStipple;
        c->polyOffsetFill = a.polyOffsetFill; c->polyOffsetLine = a.polyOffsetLine; c->normalize = a.normalize;
        for (int i = 0; i < 8; ++i) c->lights[i].attenEnabled[3] = a.lightEnabled[i] ? 1.0f : 0.0f;
    }
    if (m & GL_LINE_BIT) {
        c->lineWidth = a.lineWidth; c->lineStipple = a.lineStipple;
        c->stippleFactor = a.stippleFactor; c->stipplePattern = a.stipplePattern;
    }
    if (m & GL_POLYGON_BIT) {
        c->frontPolyMode = a.frontPolyMode; c->backPolyMode = a.backPolyMode;
        c->cullFace = a.cullFace; c->cullFaceMode = a.cullFaceMode; c->frontFace = a.frontFace;
        c->polyOffsetFill = a.polyOffsetFill; c->polyOffsetLine = a.polyOffsetLine;
        c->polyOffsetFactor = a.polyOffsetFactor; c->polyOffsetUnits = a.polyOffsetUnits;
    }
    if (m & GL_DEPTH_BUFFER_BIT) {
        c->depthTest = a.depthTest; c->depthFunc = a.depthFunc; c->depthMask = a.depthMask;
    }
    if (m & GL_COLOR_BUFFER_BIT) {
        c->blend = a.blend; c->blendSrc = a.blendSrc; c->blendDst = a.blendDst;
        memcpy(c->blendConst, a.blendConst, 16);
        c->alphaTest = a.alphaTest; c->alphaFunc = a.alphaFunc; c->alphaRef = a.alphaRef;
        c->drawBuffer = a.drawBuffer;
    }
    if (m & GL_LIGHTING_BIT) {
        c->lighting = a.lighting; c->colorMaterial = a.colorMaterial; c->shadeModel = a.shadeModel;
        for (int i = 0; i < 8; ++i) c->lights[i].attenEnabled[3] = a.lightEnabled[i] ? 1.0f : 0.0f;
    }
    if (m & GL_LIST_BIT) {
        c->listBase = a.listBase;
    }
}

static void implTranslate(GlContext* c, float x, float y, float z) {
    Mat4 t = Mat4::identity();
    t.m[12] = x; t.m[13] = y; t.m[14] = z;
    auto& st = c->activeStack();
    st.back() = matMul(st.back(), t);
    if (c->matrixMode == GL_MODELVIEW) c->normalMatDirty = true;
}

static void implScale(GlContext* c, float x, float y, float z) {
    Mat4 s = Mat4::identity();
    s.m[0] = x; s.m[5] = y; s.m[10] = z;
    auto& st = c->activeStack();
    st.back() = matMul(st.back(), s);
    if (c->matrixMode == GL_MODELVIEW) c->normalMatDirty = true;
}

static void implRotate(GlContext* c, float deg, float x, float y, float z) {
    float len = sqrtf(x * x + y * y + z * z);
    if (len < 1e-7f) return;
    x /= len; y /= len; z /= len;
    float rad = deg * (kPi / 180.0f);
    float co = cosf(rad), si = sinf(rad), ic = 1.0f - co;
    Mat4 r = Mat4::identity();
    r.m[0]  = x * x * ic + co;     r.m[4]  = x * y * ic - z * si; r.m[8]  = x * z * ic + y * si;
    r.m[1]  = y * x * ic + z * si; r.m[5]  = y * y * ic + co;     r.m[9]  = y * z * ic - x * si;
    r.m[2]  = z * x * ic - y * si; r.m[6]  = z * y * ic + x * si; r.m[10] = z * z * ic + co;
    auto& st = c->activeStack();
    st.back() = matMul(st.back(), r);
    if (c->matrixMode == GL_MODELVIEW) c->normalMatDirty = true;
}

void GlContext::freeDisplayListVram(DisplayListObj& obj) {
    for (const auto& sub : obj.bakedDraws) {
        vk.freeStaticVerts(sub.slice);
    }
    obj.bakedDraws.clear();
    obj.isBaked = false;
}

static void buildAABBTriangles(const VkVert* verts, size_t count, std::vector<float>& outPos) {
    float minX = verts[0].pos[0], maxX = verts[0].pos[0];
    float minY = verts[0].pos[1], maxY = verts[0].pos[1];
    float minZ = verts[0].pos[2], maxZ = verts[0].pos[2];
    for (size_t i = 1; i < count; ++i) {
        const float* p = verts[i].pos;
        if (p[0] < minX) minX = p[0]; if (p[0] > maxX) maxX = p[0];
        if (p[1] < minY) minY = p[1]; if (p[1] > maxY) maxY = p[1];
        if (p[2] < minZ) minZ = p[2]; if (p[2] > maxZ) maxZ = p[2];
    }
    const float c[8][3] = {
        {minX, minY, minZ}, {maxX, minY, minZ}, {maxX, maxY, minZ}, {minX, maxY, minZ},
        {minX, minY, maxZ}, {maxX, minY, maxZ}, {maxX, maxY, maxZ}, {minX, maxY, maxZ},
    };
    static const int idx[36] = {
        0,2,1, 0,3,2, // -Z
        4,5,6, 4,6,7, // +Z
        0,1,5, 0,5,4, // -Y
        2,3,7, 2,7,6, // +Y
        0,4,7, 0,7,3, // -X
        1,2,6, 1,6,5  // +X
    };
    outPos.resize(36 * 3);
    for (int i = 0; i < 36; ++i) {
        outPos[i * 3 + 0] = c[idx[i]][0];
        outPos[i * 3 + 1] = c[idx[i]][1];
        outPos[i * 3 + 2] = c[idx[i]][2];
    }
}

void GlContext::bakeDisplayList(DisplayListObj& obj) {
    freeDisplayListVram(obj);
    obj.hasNetMatrix = false;
    obj.netMatrix = Mat4::identity();
    if (!vk.isInitialized() || obj.isFontGlyph || obj.cmds.size() < 12) return;

    // Count vertices so diagnostics only report rejected geometry lists (not tiny composite CallList wrappers)
    size_t vertCmdCount = 0;
    for (const auto& cmd : obj.cmds) {
        if (cmd.type == DLCmdType::Vertex3f) vertCmdCount++;
    }
    if (vertCmdCount == 0) return;

    auto rejectBake = [&](const DLCmd& cmd) {
        if (vertCmdCount >= 10) {
            vk.diagStats().bakeRejected++;
            vk.diagStats().lastRejectedCmd = ((uint32_t)cmd.type << 16) | (cmd.u0 & 0xFFFFu);
        }
    };

    // Verify all commands in this display list are bakeable geometry/transform/raster-override commands
    constexpr GLbitfield kAllowedAttribMask =
        GL_LINE_BIT | GL_POLYGON_BIT | GL_CURRENT_BIT | GL_ENABLE_BIT | GL_LIGHTING_BIT;
    for (const auto& cmd : obj.cmds) {
        switch (cmd.type) {
            case DLCmdType::Begin:
            case DLCmdType::End:
            case DLCmdType::Vertex3f:
            case DLCmdType::Normal3f:
            case DLCmdType::Color4f:
            case DLCmdType::TexCoord2f:
            case DLCmdType::PushMatrix:
            case DLCmdType::PopMatrix:
            case DLCmdType::MultMatrix:
            case DLCmdType::Translate:
            case DLCmdType::Rotate:
            case DLCmdType::Scale:
            case DLCmdType::LineWidth:
            case DLCmdType::PolygonMode:
            case DLCmdType::CullFace:
            case DLCmdType::FrontFace:
            case DLCmdType::ShadeModel:
            case DLCmdType::EdgeFlag:
                break;
            case DLCmdType::Enable:
            case DLCmdType::Disable:
                if (cmd.u0 != GL_NORMALIZE && cmd.u0 != 0x803Au &&
                    cmd.u0 != GL_CULL_FACE && cmd.u0 != GL_LIGHTING) {
                    rejectBake(cmd);
                    return;
                }
                break;
            case DLCmdType::PushAttrib:
                if ((cmd.u0 & ~kAllowedAttribMask) != 0) {
                    rejectBake(cmd);
                    return;
                }
                break;
            case DLCmdType::PopAttrib:
                break;
            default:
                rejectBake(cmd);
                return;
        }
    }

    std::vector<Mat4> localStack;
    localStack.push_back(Mat4::identity());
    float localN3[9] = { 1,0,0, 0,1,0, 0,0,1 };
    bool localN3Dirty = false;
    float lNorm[3] = { 0, 0, 1 };
    float lCol[4] = { 1, 1, 1, 1 };
    float lUV[2] = { 0, 0 };
    bool hasOwnColor = false;
    float curLW = -1.0f;
    int8_t curCullEnable = -1;
    int8_t curCullMode = -1;
    int8_t curPolyMode = -1;
    int8_t curFrontFace = -1;
    int8_t curLighting = -1;

    struct BakeAttribFrame {
        GLbitfield mask;
        float lw;
        int8_t cullEnable, cullMode, polyMode, frontFace, lighting;
        bool hasOwnColor;
        float col[4], norm[3], uv[2];
    };
    std::vector<BakeAttribFrame> attrStack;

    // Stream baked geometry into VRAM in <= 262,140-vertex chunks (~12.5 MB each, multiple of 6)
    // so ultra-dense meshes (500k+ tris) never allocate a giant contiguous 150 MB CPU vector in 32-bit VA!
    constexpr uint32_t kMaxBakeChunk = (262144u / 6u) * 6u;
    struct StreamState {
        bool valid = false;
        uint8_t topo = 0;
        float lineWidth = -1.0f;
        bool useCallerColor = true;
        int8_t cullEnable = -1;
        int8_t cullMode = -1;
        int8_t polyMode = -1;
        int8_t frontFace = -1;
        int8_t lighting = -1;
    } curStream;
    std::vector<VkVert> chunkVerts;
    std::vector<BakedSubDraw> baked;
    bool uploadFailed = false;

    auto flushChunkToVram = [&]() {
        if (chunkVerts.empty() || uploadFailed) {
            chunkVerts.clear();
            return;
        }
        size_t total = chunkVerts.size();
        size_t off = 0;
        while (off < total) {
            uint32_t chunk = (uint32_t)std::min<size_t>(total - off, kMaxBakeChunk);
            StaticVramSlice slice = {};
            if (!vk.uploadStaticVerts(chunkVerts.data() + off, chunk, slice)) {
                uploadFailed = true;
                break;
            }
            BakedSubDraw b;
            b.slice = slice;
            b.topo = curStream.topo;
            b.lineWidth = curStream.lineWidth;
            b.useCallerColor = curStream.useCallerColor;
            b.cullEnableOverride = curStream.cullEnable;
            b.cullModeOverride = curStream.cullMode;
            b.polyModeOverride = curStream.polyMode;
            b.frontFaceOverride = curStream.frontFace;
            b.lightingOverride = curStream.lighting;
            if (chunk > 20000u) {
                b.pickIsAABB = true;
                buildAABBTriangles(chunkVerts.data() + off, chunk, b.pickPos);
            } else {
                b.pickIsAABB = false;
                b.pickPos.resize((size_t)chunk * 3);
                for (uint32_t i = 0; i < chunk; ++i) {
                    const VkVert& vt = chunkVerts[off + i];
                    b.pickPos[i * 3 + 0] = vt.pos[0];
                    b.pickPos[i * 3 + 1] = vt.pos[1];
                    b.pickPos[i * 3 + 2] = vt.pos[2];
                }
            }
            baked.push_back(std::move(b));
            off += chunk;
        }
        chunkVerts.clear();
    };

    std::vector<VkVert> pVerts;
    GLenum bMode = GL_TRIANGLES;

    auto emitLocal = [&](uint8_t topo, const VkVert* vs, size_t cnt) {
        if (cnt == 0 || uploadFailed) return;
        bool useCaller = !hasOwnColor;
        if (!curStream.valid ||
            curStream.topo != topo ||
            curStream.lineWidth != curLW ||
            curStream.useCallerColor != useCaller ||
            curStream.cullEnable != curCullEnable ||
            curStream.cullMode != curCullMode ||
            curStream.polyMode != curPolyMode ||
            curStream.frontFace != curFrontFace ||
            curStream.lighting != curLighting) {
            flushChunkToVram();
            curStream = { true, topo, curLW, useCaller, curCullEnable, curCullMode, curPolyMode, curFrontFace, curLighting };
        }
        if (chunkVerts.size() + cnt > kMaxBakeChunk && !chunkVerts.empty()) {
            flushChunkToVram();
        }
        chunkVerts.insert(chunkVerts.end(), vs, vs + cnt);
        if (chunkVerts.size() >= kMaxBakeChunk) {
            flushChunkToVram();
        }
    };

    auto flushLocalPrim = [&]() {
        size_t n = pVerts.size();
        if (n == 0) return;
        if (bMode == GL_POINTS) { emitLocal(2, pVerts.data(), n); pVerts.clear(); return; }
        if (bMode == GL_LINES) {
            size_t count = n & ~size_t(1);
            for (size_t i = 0; i < count; i += 2) {
                float dx = pVerts[i+1].pos[0] - pVerts[i].pos[0];
                float dy = pVerts[i+1].pos[1] - pVerts[i].pos[1];
                float dz = pVerts[i+1].pos[2] - pVerts[i].pos[2];
                pVerts[i].lineDist = 0.0f;
                pVerts[i+1].lineDist = sqrtf(dx * dx + dy * dy + dz * dz) * 100.0f;
            }
            emitLocal(1, pVerts.data(), count);
            pVerts.clear(); return;
        }
        if (bMode == GL_LINE_STRIP || bMode == GL_LINE_LOOP) {
            if (n >= 2) {
                std::vector<VkVert> tmp; tmp.reserve(n * 2);
                float dist = 0.0f;
                auto pushLocalEdge = [&](VkVert a, VkVert b) {
                    float dx = b.pos[0] - a.pos[0], dy = b.pos[1] - a.pos[1], dz = b.pos[2] - a.pos[2];
                    a.lineDist = dist;
                    dist += sqrtf(dx * dx + dy * dy + dz * dz) * 100.0f;
                    b.lineDist = dist;
                    tmp.push_back(a); tmp.push_back(b);
                };
                for (size_t i = 0; i + 1 < n; ++i) pushLocalEdge(pVerts[i], pVerts[i + 1]);
                if (bMode == GL_LINE_LOOP && n >= 3) pushLocalEdge(pVerts[n - 1], pVerts[0]);
                emitLocal(1, tmp.data(), tmp.size());
            }
            pVerts.clear(); return;
        }
        if (bMode == GL_TRIANGLES) { emitLocal(0, pVerts.data(), (n / 3) * 3); pVerts.clear(); return; }
        std::vector<VkVert> tmp;
        if (bMode == GL_TRIANGLE_STRIP && n >= 3) {
            tmp.reserve((n - 2) * 3);
            for (size_t i = 0; i + 2 < n; ++i) {
                if ((i & 1) == 0) { tmp.push_back(pVerts[i]); tmp.push_back(pVerts[i+1]); tmp.push_back(pVerts[i+2]); }
                else              { tmp.push_back(pVerts[i+1]); tmp.push_back(pVerts[i]); tmp.push_back(pVerts[i+2]); }
            }
        } else if ((bMode == GL_TRIANGLE_FAN || bMode == GL_POLYGON) && n >= 3) {
            tmp.reserve((n - 2) * 3);
            for (size_t i = 1; i + 1 < n; ++i) { tmp.push_back(pVerts[0]); tmp.push_back(pVerts[i]); tmp.push_back(pVerts[i+1]); }
        } else if (bMode == GL_QUADS && n >= 4) {
            tmp.reserve((n / 4) * 6);
            for (size_t i = 0; i + 3 < n; i += 4) {
                tmp.push_back(pVerts[i]); tmp.push_back(pVerts[i+1]); tmp.push_back(pVerts[i+2]);
                tmp.push_back(pVerts[i]); tmp.push_back(pVerts[i+2]); tmp.push_back(pVerts[i+3]);
            }
        } else if (bMode == GL_QUAD_STRIP && n >= 4) {
            tmp.reserve(((n / 2) - 1) * 6);
            for (size_t i = 0; i + 3 < n; i += 2) {
                tmp.push_back(pVerts[i]); tmp.push_back(pVerts[i+1]); tmp.push_back(pVerts[i+3]);
                tmp.push_back(pVerts[i]); tmp.push_back(pVerts[i+3]); tmp.push_back(pVerts[i+2]);
            }
        }
        if (!tmp.empty()) emitLocal(0, tmp.data(), tmp.size());
        pVerts.clear();
    };

    for (const auto& cmd : obj.cmds) {
        switch (cmd.type) {
            case DLCmdType::Begin: bMode = cmd.u0; pVerts.clear(); break;
            case DLCmdType::End: flushLocalPrim(); break;
            case DLCmdType::Normal3f: lNorm[0] = cmd.f[0]; lNorm[1] = cmd.f[1]; lNorm[2] = cmd.f[2]; break;
            case DLCmdType::Color4f: lCol[0]=cmd.f[0]; lCol[1]=cmd.f[1]; lCol[2]=cmd.f[2]; lCol[3]=cmd.f[3]; hasOwnColor = true; break;
            case DLCmdType::TexCoord2f: lUV[0] = cmd.f[0]; lUV[1] = cmd.f[1]; break;
            case DLCmdType::Vertex3f: {
                if (localN3Dirty) { computeNormalMatrix(localStack.back(), localN3); localN3Dirty = false; }
                VkVert v = {};
                matTransformPos(localStack.back(), cmd.f[0], cmd.f[1], cmd.f[2], v.pos);
                transformNormal(localN3, lNorm[0], lNorm[1], lNorm[2], v.normal);
                memcpy(v.color, lCol, 16);
                v.uv[0] = lUV[0]; v.uv[1] = lUV[1];
                pVerts.push_back(v);
                break;
            }
            case DLCmdType::PushMatrix: if (localStack.size() < 64) localStack.push_back(localStack.back()); break;
            case DLCmdType::PopMatrix: if (localStack.size() > 1) { localStack.pop_back(); localN3Dirty = true; } break;
            case DLCmdType::MultMatrix: {
                if (cmd.u0 < obj.matrices.size()) {
                    localStack.back() = matMul(localStack.back(), obj.matrices[cmd.u0]);
                    localN3Dirty = true;
                }
                break;
            }
            case DLCmdType::Translate: { Mat4 t = Mat4::identity(); t.m[12]=cmd.f[0]; t.m[13]=cmd.f[1]; t.m[14]=cmd.f[2]; localStack.back() = matMul(localStack.back(), t); localN3Dirty = true; break; }
            case DLCmdType::Scale: { Mat4 s = Mat4::identity(); s.m[0]=cmd.f[0]; s.m[5]=cmd.f[1]; s.m[10]=cmd.f[2]; localStack.back() = matMul(localStack.back(), s); localN3Dirty = true; break; }
            case DLCmdType::Rotate: {
                float len = sqrtf(cmd.f[1]*cmd.f[1] + cmd.f[2]*cmd.f[2] + cmd.f[3]*cmd.f[3]);
                if (len > 1e-7f) {
                    float x=cmd.f[1]/len, y=cmd.f[2]/len, z=cmd.f[3]/len;
                    float rad = cmd.f[0] * (kPi / 180.0f), co = cosf(rad), si = sinf(rad), ic = 1.0f - co;
                    Mat4 r = Mat4::identity();
                    r.m[0]=x*x*ic+co; r.m[4]=x*y*ic-z*si; r.m[8]=x*z*ic+y*si;
                    r.m[1]=y*x*ic+z*si; r.m[5]=y*y*ic+co; r.m[9]=y*z*ic-x*si;
                    r.m[2]=z*x*ic-y*si; r.m[6]=z*y*ic+x*si; r.m[10]=z*z*ic+co;
                    localStack.back() = matMul(localStack.back(), r); localN3Dirty = true;
                }
                break;
            }
            case DLCmdType::LineWidth: curLW = cmd.f[0]; break;
            case DLCmdType::Enable:
                if (cmd.u0 == GL_CULL_FACE) curCullEnable = 1;
                else if (cmd.u0 == GL_LIGHTING) curLighting = 1;
                break;
            case DLCmdType::Disable:
                if (cmd.u0 == GL_CULL_FACE) curCullEnable = 0;
                else if (cmd.u0 == GL_LIGHTING) curLighting = 0;
                break;
            case DLCmdType::PolygonMode:
                if (cmd.u0 == GL_FRONT_AND_BACK || cmd.u0 == GL_FRONT) {
                    curPolyMode = (cmd.u1 == GL_LINE) ? 1 : 0;
                }
                break;
            case DLCmdType::CullFace:
                if (cmd.u0 == GL_FRONT) curCullMode = 1;
                else if (cmd.u0 == GL_BACK) curCullMode = 2;
                else curCullMode = 0;
                break;
            case DLCmdType::FrontFace:
                curFrontFace = (cmd.u0 == GL_CW) ? 1 : 0;
                break;
            case DLCmdType::PushAttrib: {
                BakeAttribFrame fr = {};
                fr.mask = cmd.u0;
                fr.lw = curLW;
                fr.cullEnable = curCullEnable;
                fr.cullMode = curCullMode;
                fr.polyMode = curPolyMode;
                fr.frontFace = curFrontFace;
                fr.lighting = curLighting;
                fr.hasOwnColor = hasOwnColor;
                memcpy(fr.col, lCol, 16);
                memcpy(fr.norm, lNorm, 12);
                memcpy(fr.uv, lUV, 8);
                attrStack.push_back(fr);
                break;
            }
            case DLCmdType::PopAttrib:
                if (!attrStack.empty()) {
                    const auto& fr = attrStack.back();
                    if (fr.mask & GL_LINE_BIT) curLW = fr.lw;
                    if (fr.mask & GL_POLYGON_BIT) {
                        curCullEnable = fr.cullEnable;
                        curCullMode = fr.cullMode;
                        curPolyMode = fr.polyMode;
                        curFrontFace = fr.frontFace;
                    }
                    if (fr.mask & GL_ENABLE_BIT) {
                        curCullEnable = fr.cullEnable;
                        curLighting = fr.lighting;
                    }
                    if (fr.mask & GL_LIGHTING_BIT) {
                        curLighting = fr.lighting;
                    }
                    if (fr.mask & GL_CURRENT_BIT) {
                        hasOwnColor = fr.hasOwnColor;
                        memcpy(lCol, fr.col, 16);
                        memcpy(lNorm, fr.norm, 12);
                        memcpy(lUV, fr.uv, 8);
                    }
                    attrStack.pop_back();
                }
                break;
            default: break;
        }
    }

    // Reject only if raster/lighting state leaked unbalanced out of the display list
    if (curCullEnable != -1 || curCullMode != -1 || curPolyMode != -1 ||
        curFrontFace != -1 || curLighting != -1) {
        for (const auto& prev : baked) vk.freeStaticVerts(prev.slice);
        if (vertCmdCount >= 10) {
            vk.diagStats().bakeRejected++;
            vk.diagStats().lastRejectedCmd = 0xFFFF0001u;
        }
        return;
    }

    // Flush final partial chunk into VRAM
    flushChunkToVram();

    if (uploadFailed) {
        for (const auto& prev : baked) vk.freeStaticVerts(prev.slice);
        if (vertCmdCount >= 10) {
            vk.diagStats().bakeRejected++;
            vk.diagStats().lastRejectedCmd = 0xFFFF0002u; // VRAM upload failed
        }
        return;
    }

    if (baked.empty()) return;

    Mat4 idM = Mat4::identity();
    bool isId = true;
    for (int i = 0; i < 16; ++i) {
        if (fabsf(localStack.back().m[i] - idM.m[i]) > 1e-5f) { isId = false; break; }
    }
    obj.hasNetMatrix = !isId;
    obj.netMatrix = localStack.back();
    obj.bakedDraws = std::move(baked);
    obj.isBaked = true;
    // Free bulky DLCmd deque & matrix side buffer to save 32-bit process RAM!
    obj.cmds.clear();
    obj.cmds.shrink_to_fit();
    obj.matrices.clear();
    obj.matrices.shrink_to_fit();
}

void GlContext::replayDisplayList(GLuint id, int depth) {
    if (depth > 32) return;
    auto it = lists.find(id);
    if (it == lists.end()) return;
    auto& obj = it->second;
    if (obj.isFontGlyph) {
        drawFontGlyph(obj.glyph);
        return;
    }

    // FAST PATH: GPU-resident VRAM Display List (ZERO CPU vertex loop, ZERO PCIe upload!)
    if (obj.isBaked) {
        if (renderMode == GL_SELECT) {
            Mat4 mvp = matMul(effectiveProj(), mv());
            for (const auto& sub : obj.bakedDraws) {
                size_t vc = sub.pickPos.size() / 3;
                auto toClip = [&](size_t idx) -> ClipVert {
                    float in4[4] = { sub.pickPos[idx*3], sub.pickPos[idx*3+1], sub.pickPos[idx*3+2], 1.0f };
                    float out4[4];
                    matTransformVec4(mvp, in4, out4);
                    return { out4[0], out4[1], out4[2], out4[3] };
                };
                if (sub.pickIsAABB || sub.topo == 0) {
                    for (size_t i = 0; i + 2 < vc; i += 3) {
                        ClipVert tri[3] = { toClip(i), toClip(i+1), toClip(i+2) };
                        float mn = 1.0f, mx = 0.0f;
                        if (clipTriangleToUnitCube(tri, mn, mx)) {
                            if (!pendingHit) { pendingHit = true; pendingMinZ = mn; pendingMaxZ = mx; }
                            else { pendingMinZ = std::min(pendingMinZ, mn); pendingMaxZ = std::max(pendingMaxZ, mx); }
                        }
                    }
                } else if (sub.topo == 1) {
                    for (size_t i = 0; i + 1 < vc; i += 2) {
                        float mn = 1.0f, mx = 0.0f;
                        if (clipSegmentToUnitCube(toClip(i), toClip(i+1), mn, mx)) {
                            if (!pendingHit) { pendingHit = true; pendingMinZ = mn; pendingMaxZ = mx; }
                            else { pendingMinZ = std::min(pendingMinZ, mn); pendingMaxZ = std::max(pendingMaxZ, mx); }
                        }
                    }
                }
            }
        } else if (vk.isInitialized()) {
            flushBatch();
            if (vk.ensureFrameStarted(clearColor, 1.0f - clearDepth)) {
                SceneUBO ubo = buildSceneUBO();
                uint32_t texId = (texture2D && boundTex != 0) ? boundTex : 0;
                uint32_t baseFlags = currentVertFlags();
                PushConst pc = {};
                memcpy(pc.modelView, mv().m, 64);
                memcpy(pc.overrideColor, curColor, 16);

                for (const auto& sub : obj.bakedDraws) {
                    PipelineStateKey key = buildPipelineKey(sub.topo);
                    if (sub.topo == 0) {
                        if (sub.polyModeOverride >= 0) key.polygonMode = (uint8_t)sub.polyModeOverride;
                        bool effCull = (sub.cullEnableOverride >= 0) ? (sub.cullEnableOverride != 0) : cullFace;
                        if (!effCull) {
                            key.cullMode = 0;
                        } else if (sub.cullModeOverride >= 0) {
                            key.cullMode = (uint8_t)sub.cullModeOverride;
                        } else if (sub.cullEnableOverride == 1) {
                            key.cullMode = (cullFaceMode == GL_FRONT) ? 1 : (cullFaceMode == GL_BACK ? 2 : 0);
                        }
                        if (sub.frontFaceOverride >= 0) key.frontFace = (uint8_t)sub.frontFaceOverride;
                        key.depthBias = ((key.polygonMode == 1 && polyOffsetLine) || (key.polygonMode == 0 && polyOffsetFill)) ? 1 : 0;
                    }
                    uint32_t subFlags = baseFlags;
                    if (sub.lightingOverride == 0) subFlags &= ~0x01u;
                    else if (sub.lightingOverride == 1) subFlags |= 0x01u;
                    pc.overrideFlags = subFlags;
                    pc.controlMask = (sub.useCallerColor ? 1u : 0u) | 2u;
                    float lw = (sub.lineWidth > 0.0f) ? sub.lineWidth : lineWidth;
                    vk.submitStaticDraw(sub.slice, pc, key, ubo, texId,
                                        vpX, vpY, vpW, vpH,
                                        scissorTest, scX, scY, scW, scH,
                                        lw, polyOffsetFactor, polyOffsetUnits, blendConst);
                }
            }
        }
        if (obj.hasNetMatrix) {
            activeStack().back() = matMul(activeStack().back(), obj.netMatrix);
            if (matrixMode == GL_MODELVIEW) normalMatDirty = true;
        }
        return;
    }

    // Zero-copy reference iteration for composite/state-changing display lists!
    const auto& cmds = obj.cmds;
    for (size_t ci = 0; ci < cmds.size(); ++ci) {
        const auto& cmd = cmds[ci];
        switch (cmd.type) {
            case DLCmdType::Begin: inBegin = true; beginMode = cmd.u0; primVerts.clear(); break;
            case DLCmdType::End: inBegin = false; flushImmediateMode(); break;
            case DLCmdType::Vertex3f: pushVertex(cmd.f[0], cmd.f[1], cmd.f[2]); break;
            case DLCmdType::Normal3f: curNormal[0] = cmd.f[0]; curNormal[1] = cmd.f[1]; curNormal[2] = cmd.f[2]; break;
            case DLCmdType::Color4f: curColor[0] = cmd.f[0]; curColor[1] = cmd.f[1]; curColor[2] = cmd.f[2]; curColor[3] = cmd.f[3]; break;
            case DLCmdType::TexCoord2f: curTexCoord[0] = cmd.f[0]; curTexCoord[1] = cmd.f[1]; break;
            case DLCmdType::PushMatrix: { auto& st = activeStack(); if (st.size() < 64) st.push_back(st.back()); break; }
            case DLCmdType::PopMatrix: { auto& st = activeStack(); if (st.size() > 1) st.pop_back(); if (matrixMode == GL_MODELVIEW) normalMatDirty = true; break; }
            case DLCmdType::LoadIdentity: activeStack().back() = Mat4::identity(); if (matrixMode == GL_MODELVIEW) normalMatDirty = true; break;
            case DLCmdType::LoadMatrix:
                if (cmd.u0 < obj.matrices.size()) {
                    memcpy(activeStack().back().m, obj.matrices[cmd.u0].m, 64);
                    if (matrixMode == GL_MODELVIEW) normalMatDirty = true;
                }
                break;
            case DLCmdType::MultMatrix:
                if (cmd.u0 < obj.matrices.size()) {
                    activeStack().back() = matMul(activeStack().back(), obj.matrices[cmd.u0]);
                    if (matrixMode == GL_MODELVIEW) normalMatDirty = true;
                }
                break;
            case DLCmdType::MatrixMode: matrixMode = cmd.u0; break;
            case DLCmdType::Translate: implTranslate(this, cmd.f[0], cmd.f[1], cmd.f[2]); break;
            case DLCmdType::Rotate: implRotate(this, cmd.f[0], cmd.f[1], cmd.f[2], cmd.f[3]); break;
            case DLCmdType::Scale: implScale(this, cmd.f[0], cmd.f[1], cmd.f[2]); break;
            case DLCmdType::Enable: implEnable(this, cmd.u0, true); break;
            case DLCmdType::Disable: implEnable(this, cmd.u0, false); break;
            case DLCmdType::PushAttrib: implPushAttrib(this, cmd.u0); break;
            case DLCmdType::PopAttrib: implPopAttrib(this); break;
            case DLCmdType::PolygonMode:
                if (cmd.u0 == GL_FRONT || cmd.u0 == GL_FRONT_AND_BACK) frontPolyMode = cmd.u1;
                if (cmd.u0 == GL_BACK || cmd.u0 == GL_FRONT_AND_BACK) backPolyMode = cmd.u1;
                break;
            case DLCmdType::LineWidth: lineWidth = cmd.f[0]; break;
            case DLCmdType::LineStipple: stippleFactor = (GLint)cmd.u0; stipplePattern = (GLushort)cmd.u1; break;
            case DLCmdType::CullFace: cullFaceMode = cmd.u0; break;
            case DLCmdType::FrontFace: frontFace = cmd.u0; break;
            case DLCmdType::PolygonOffset: polyOffsetFactor = cmd.f[0]; polyOffsetUnits = cmd.f[1]; break;
            case DLCmdType::DepthFunc: depthFunc = cmd.u0; break;
            case DLCmdType::DepthMask: depthMask = (cmd.u0 != 0); break;
            case DLCmdType::BlendFunc: blendSrc = cmd.u0; blendDst = cmd.u1; break;
            case DLCmdType::BlendColor: memcpy(blendConst, cmd.f, 16); break;
            case DLCmdType::AlphaFunc: alphaFunc = cmd.u0; alphaRef = cmd.f[0]; break;
            case DLCmdType::ShadeModel: shadeModel = cmd.u0; break;
            case DLCmdType::BindTexture: boundTex = cmd.u0; break;
            case DLCmdType::TexEnvf: texEnvMode = (GLenum)(int)cmd.f[0]; break;
            case DLCmdType::DrawBuffer: drawBuffer = cmd.u0; break;
            case DLCmdType::PushName: if (renderMode == GL_SELECT) { flushSelectHit(); nameStack.push_back(cmd.u0); } break;
            case DLCmdType::PopName: if (renderMode == GL_SELECT) { flushSelectHit(); if (!nameStack.empty()) nameStack.pop_back(); } break;
            case DLCmdType::CallList: replayDisplayList(cmd.u0, depth + 1); break;
            default: break;
        }
    }
}

// ============================================================================
// Exported OpenGL 1.1 + GL_ARB_imaging + WGL API
// ============================================================================
extern "C" {

static void APIENTRY impl_glBlendColor(GLclampf r, GLclampf g, GLclampf b, GLclampf a) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) { DLCmd c{DLCmdType::BlendColor}; c.f[0]=r; c.f[1]=g; c.f[2]=b; c.f[3]=a; recCmd(c); }
    if (shouldExec()) {
        g_curCtx->blendConst[0] = r; g_curCtx->blendConst[1] = g;
        g_curCtx->blendConst[2] = b; g_curCtx->blendConst[3] = a;
    }
}

// ---- WGL & GDI32 Pixel Format / SwapBuffers hooks ----
int APIENTRY vk_wglChoosePixelFormat(HDC hdc, const PIXELFORMATDESCRIPTOR* ppfd) {
    (void)hdc; (void)ppfd;
    return 1; // Always succeed; Vulkan uses BGRA8 + D32_SFLOAT!
}

int APIENTRY vk_wglDescribePixelFormat(HDC hdc, int iPixelFormat, UINT nBytes, LPPIXELFORMATDESCRIPTOR ppfd) {
    (void)hdc;
    if (ppfd && nBytes >= sizeof(PIXELFORMATDESCRIPTOR) && iPixelFormat >= 1) {
        memset(ppfd, 0, sizeof(PIXELFORMATDESCRIPTOR));
        ppfd->nSize = sizeof(PIXELFORMATDESCRIPTOR);
        ppfd->nVersion = 1;
        ppfd->dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        ppfd->iPixelType = PFD_TYPE_RGBA;
        ppfd->cColorBits = 32;
        ppfd->cRedBits = 8; ppfd->cGreenBits = 8; ppfd->cBlueBits = 8; ppfd->cAlphaBits = 8;
        ppfd->cDepthBits = 32;
        ppfd->cStencilBits = 8;
        ppfd->iLayerType = PFD_MAIN_PLANE;
    }
    return 1;
}

int APIENTRY vk_wglGetPixelFormat(HDC hdc) {
    ScopedLock lk;
    HWND w = hdc ? WindowFromDC(hdc) : nullptr;
    auto it = g_pixelFormats.find(w);
    return (it != g_pixelFormats.end()) ? it->second : 1;
}

BOOL APIENTRY vk_wglSetPixelFormat(HDC hdc, int iPixelFormat, const PIXELFORMATDESCRIPTOR* ppfd) {
    (void)ppfd;
    ScopedLock lk;
    HWND w = hdc ? WindowFromDC(hdc) : nullptr;
    if (w) g_pixelFormats[w] = (iPixelFormat > 0) ? iPixelFormat : 1;
    return TRUE;
}

HGLRC APIENTRY vk_wglCreateContext(HDC hdc) {
    ScopedLock lk;
    GlContext* ctx = new GlContext();
    ctx->boundDC = hdc;
    ctx->initBackendIfNeeded(hdc);
    HGLRC h = (HGLRC)(g_nextHglrc++);
    g_contexts[h] = ctx;
    return h;
}

BOOL APIENTRY vk_wglDeleteContext(HGLRC hglrc) {
    ScopedLock lk;
    auto it = g_contexts.find(hglrc);
    if (it == g_contexts.end()) return FALSE;
    if (g_curCtx == it->second) g_curCtx = nullptr;
    delete it->second;
    g_contexts.erase(it);
    return TRUE;
}

BOOL APIENTRY vk_wglMakeCurrent(HDC hdc, HGLRC hglrc) {
    ScopedLock lk;
    // Endorphin calls wglMakeCurrent(NULL, NULL) at the end of EVERY frame!
    // Keep the Vulkan context hot with zero driver flush overhead.
    if (!hglrc) return TRUE;
    auto it = g_contexts.find(hglrc);
    if (it == g_contexts.end()) return FALSE;
    g_curCtx = it->second;
    if (hdc) {
        g_curCtx->boundDC = hdc;
        g_curCtx->initBackendIfNeeded(hdc);
    }
    if (g_movieCaptureActive && g_curCtx && g_curCtx->vk.isInitialized()) {
        g_curCtx->vk.beginOffscreenCapture(g_movieCaptureW, g_movieCaptureH);
        g_curCtx->vpX = 0;
        g_curCtx->vpY = 0;
        g_curCtx->vpW = (int)g_movieCaptureW;
        g_curCtx->vpH = (int)g_movieCaptureH;
        g_curCtx->vpExplicit = true;
    }
    return TRUE;
}

HGLRC APIENTRY vk_wglGetCurrentContext(void) {
    ScopedLock lk;
    for (auto& kv : g_contexts) {
        if (kv.second == g_curCtx) return kv.first;
    }
    return nullptr;
}

HDC APIENTRY vk_wglGetCurrentDC(void) {
    ScopedLock lk;
    return g_curCtx ? g_curCtx->boundDC : nullptr;
}

BOOL APIENTRY vk_wglSwapBuffers(HDC hdc) {
    (void)hdc;
    ScopedLock lk;
    if (!g_curCtx) return TRUE;
    g_curCtx->flushBatch();
    g_curCtx->vk.present();
    EndorphinOpts::syncViewportFpsMode();
    if ((g_curCtx->vk.diagStats().frameCount % 60) == 1) {
        EndorphinOpts::flushDiagLog();
    }
    return TRUE;
}

BOOL APIENTRY vk_wglSwapLayerBuffers(HDC hdc, UINT fuPlanes) {
    (void)fuPlanes;
    return vk_wglSwapBuffers(hdc);
}

DWORD APIENTRY vk_wglSwapMultipleBuffers(UINT n, const void* ps) {
    (void)n; (void)ps;
    return 0;
}

PROC APIENTRY vk_wglGetProcAddress(LPCSTR name) {
    if (!name) return nullptr;
    if (strcmp(name, "glBlendColor") == 0 || strcmp(name, "glBlendColorEXT") == 0 || strcmp(name, "glBlendColorARB") == 0) {
        return (PROC)impl_glBlendColor;
    }
    return nullptr;
}

BOOL APIENTRY vk_wglUseFontBitmapsA(HDC hdc, DWORD first, DWORD count, DWORD listBase) {
    ScopedLock lk;
    if (!g_curCtx || !hdc) return FALSE;
    g_curCtx->initBackendIfNeeded(hdc);
    const FontAtlasEntry* atlas = g_curCtx->getOrBuildFontAtlas(hdc);
    if (!atlas) return FALSE;
    for (DWORD i = 0; i < count; ++i) {
        DWORD ch = first + i;
        DisplayListObj& obj = g_curCtx->lists[listBase + i];
        g_curCtx->freeDisplayListVram(obj);
        obj.cmds.clear();
        obj.isFontGlyph = true;
        if (ch < 256) obj.glyph = atlas->glyphs[ch];
        else obj.glyph = {};
    }
    return TRUE;
}

BOOL APIENTRY vk_wglUseFontBitmapsW(HDC hdc, DWORD first, DWORD count, DWORD listBase) {
    return vk_wglUseFontBitmapsA(hdc, first, count, listBase);
}

BOOL APIENTRY vk_wglShareLists(HGLRC a, HGLRC b) { (void)a; (void)b; return TRUE; }
BOOL APIENTRY vk_wglCopyContext(HGLRC a, HGLRC b, UINT m) { (void)a; (void)b; (void)m; return TRUE; }

// ---- Core GL State & Clear ----
void APIENTRY vk_glClearColor(GLclampf r, GLclampf g, GLclampf b, GLclampf a) {
    ScopedLock lk;
    if (!g_curCtx) return;
    g_curCtx->clearColor[0] = r; g_curCtx->clearColor[1] = g;
    g_curCtx->clearColor[2] = b; g_curCtx->clearColor[3] = a;
}

void APIENTRY vk_glClearDepth(GLclampd d) {
    ScopedLock lk;
    if (!g_curCtx) return;
    g_curCtx->clearDepth = (float)d;
}

void APIENTRY vk_glClear(GLbitfield mask) {
    ScopedLock lk;
    if (!g_curCtx || g_curCtx->renderMode == GL_SELECT) return;
    g_curCtx->camBaseProcessed = false;
    g_curCtx->camFovOverridden = false;
    g_curCtx->flushBatch();
    g_curCtx->vk.clearAttachments(mask, g_curCtx->clearColor, 1.0f - g_curCtx->clearDepth,
                                  g_curCtx->scissorTest, g_curCtx->scX, g_curCtx->scY, g_curCtx->scW, g_curCtx->scH);
}

void APIENTRY vk_glViewport(GLint x, GLint y, GLsizei w, GLsizei h) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (g_movieCaptureActive && g_movieCaptureW > 0 && g_movieCaptureH > 0 &&
        x == 0 && y == 0 && w > 150 && h > 150) {
        g_curCtx->vpX = 0; g_curCtx->vpY = 0;
        g_curCtx->vpW = (int)g_movieCaptureW;
        g_curCtx->vpH = (int)g_movieCaptureH;
        g_curCtx->vpExplicit = true;
        return;
    }
    g_curCtx->vpX = x; g_curCtx->vpY = y;
    g_curCtx->vpW = std::max((int)w, 1);
    g_curCtx->vpH = std::max((int)h, 1);
    g_curCtx->vpExplicit = true;
}

void APIENTRY vk_glScissor(GLint x, GLint y, GLsizei w, GLsizei h) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (g_movieCaptureActive && g_movieCaptureW > 0 && g_movieCaptureH > 0 &&
        x == 0 && y == 0 && w > 150 && h > 150) {
        g_curCtx->scX = 0; g_curCtx->scY = 0;
        g_curCtx->scW = (int)g_movieCaptureW;
        g_curCtx->scH = (int)g_movieCaptureH;
        return;
    }
    g_curCtx->scX = x; g_curCtx->scY = y;
    g_curCtx->scW = std::max((int)w, 0);
    g_curCtx->scH = std::max((int)h, 0);
}

void APIENTRY vk_glEnable(GLenum cap) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::Enable, cap, 0});
    if (shouldExec()) implEnable(g_curCtx, cap, true);
}

void APIENTRY vk_glDisable(GLenum cap) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::Disable, cap, 0});
    if (shouldExec()) implEnable(g_curCtx, cap, false);
}

GLboolean APIENTRY vk_glIsEnabled(GLenum cap) {
    ScopedLock lk;
    if (!g_curCtx) return GL_FALSE;
    switch (cap) {
        case GL_DEPTH_TEST: return g_curCtx->depthTest ? GL_TRUE : GL_FALSE;
        case GL_LIGHTING: return g_curCtx->lighting ? GL_TRUE : GL_FALSE;
        case GL_CULL_FACE: return g_curCtx->cullFace ? GL_TRUE : GL_FALSE;
        case GL_BLEND: return g_curCtx->blend ? GL_TRUE : GL_FALSE;
        case GL_ALPHA_TEST: return g_curCtx->alphaTest ? GL_TRUE : GL_FALSE;
        case GL_SCISSOR_TEST: return g_curCtx->scissorTest ? GL_TRUE : GL_FALSE;
        case GL_TEXTURE_2D: return g_curCtx->texture2D ? GL_TRUE : GL_FALSE;
        case GL_COLOR_MATERIAL: return g_curCtx->colorMaterial ? GL_TRUE : GL_FALSE;
        case GL_LINE_STIPPLE: return g_curCtx->lineStipple ? GL_TRUE : GL_FALSE;
        case GL_POLYGON_OFFSET_FILL: return g_curCtx->polyOffsetFill ? GL_TRUE : GL_FALSE;
        case GL_POLYGON_OFFSET_LINE: return g_curCtx->polyOffsetLine ? GL_TRUE : GL_FALSE;
        default:
            if (cap >= GL_LIGHT0 && cap <= GL_LIGHT7)
                return (g_curCtx->lights[cap - GL_LIGHT0].attenEnabled[3] > 0.5f) ? GL_TRUE : GL_FALSE;
            return GL_FALSE;
    }
}

void APIENTRY vk_glPushAttrib(GLbitfield mask) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::PushAttrib, mask, 0});
    if (shouldExec()) implPushAttrib(g_curCtx, mask);
}

void APIENTRY vk_glPopAttrib(void) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::PopAttrib});
    if (shouldExec()) implPopAttrib(g_curCtx);
}

void APIENTRY vk_glPolygonMode(GLenum face, GLenum mode) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::PolygonMode, face, mode});
    if (shouldExec()) {
        if (face == GL_FRONT || face == GL_FRONT_AND_BACK) g_curCtx->frontPolyMode = mode;
        if (face == GL_BACK || face == GL_FRONT_AND_BACK) g_curCtx->backPolyMode = mode;
    }
}

void APIENTRY vk_glCullFace(GLenum mode) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::CullFace, mode});
    if (shouldExec()) g_curCtx->cullFaceMode = mode;
}

void APIENTRY vk_glFrontFace(GLenum mode) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::FrontFace, mode});
    if (shouldExec()) g_curCtx->frontFace = mode;
}

void APIENTRY vk_glDepthFunc(GLenum func) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::DepthFunc, func});
    if (shouldExec()) g_curCtx->depthFunc = func;
}

void APIENTRY vk_glDepthMask(GLboolean flag) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::DepthMask, flag ? 1u : 0u});
    if (shouldExec()) g_curCtx->depthMask = (flag != GL_FALSE);
}

void APIENTRY vk_glBlendFunc(GLenum sfactor, GLenum dfactor) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::BlendFunc, sfactor, dfactor});
    if (shouldExec()) { g_curCtx->blendSrc = sfactor; g_curCtx->blendDst = dfactor; }
}

void APIENTRY vk_glAlphaFunc(GLenum func, GLclampf ref) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) { DLCmd c{DLCmdType::AlphaFunc, func}; c.f[0] = ref; recCmd(c); }
    if (shouldExec()) { g_curCtx->alphaFunc = func; g_curCtx->alphaRef = ref; }
}

void APIENTRY vk_glShadeModel(GLenum mode) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::ShadeModel, mode});
    if (shouldExec()) g_curCtx->shadeModel = mode;
}

void APIENTRY vk_glColorMaterial(GLenum face, GLenum mode) { (void)face; (void)mode; }

void APIENTRY vk_glPolygonOffset(GLfloat factor, GLfloat units) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) { DLCmd c{DLCmdType::PolygonOffset}; c.f[0] = factor; c.f[1] = units; recCmd(c); }
    if (shouldExec()) { g_curCtx->polyOffsetFactor = factor; g_curCtx->polyOffsetUnits = units; }
}

void APIENTRY vk_glLineWidth(GLfloat width) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) { DLCmd c{DLCmdType::LineWidth}; c.f[0] = width; recCmd(c); }
    if (shouldExec()) g_curCtx->lineWidth = (width > 0.0f) ? width : 1.0f;
}

void APIENTRY vk_glLineStipple(GLint factor, GLushort pattern) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::LineStipple, (uint32_t)factor, (uint32_t)pattern});
    if (shouldExec()) { g_curCtx->stippleFactor = std::max(factor, 1); g_curCtx->stipplePattern = pattern; }
}

void APIENTRY vk_glDrawBuffer(GLenum mode) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::DrawBuffer, mode});
    if (shouldExec()) g_curCtx->drawBuffer = mode;
}

void APIENTRY vk_glReadBuffer(GLenum mode) {
    ScopedLock lk;
    if (g_curCtx) g_curCtx->readBuffer = mode;
}

void APIENTRY vk_glEdgeFlag(GLboolean flag) { (void)flag; }

// ---- Zero-stall Flush / Finish ----
void APIENTRY vk_glFlush(void) {
    ScopedLock lk;
    if (g_curCtx && g_curCtx->renderMode == GL_RENDER) {
        g_curCtx->flushBatch();
    }
}

void APIENTRY vk_glFinish(void) {
    // Eliminates Endorphin's per-frame glFinish() pipeline stall right before SwapBuffers!
    ScopedLock lk;
    if (g_curCtx && g_curCtx->renderMode == GL_RENDER) {
        g_curCtx->flushBatch();
    }
}

// ---- Lighting ----
void APIENTRY vk_glLightfv(GLenum light, GLenum pname, const GLfloat* params) {
    ScopedLock lk;
    if (!g_curCtx || !params || light < GL_LIGHT0 || light > GL_LIGHT7) return;
    auto& L = g_curCtx->lights[light - GL_LIGHT0];
    switch (pname) {
        case GL_AMBIENT: memcpy(L.ambient, params, 16); break;
        case GL_DIFFUSE: memcpy(L.diffuse, params, 16); break;
        case GL_SPECULAR: memcpy(L.specular, params, 16); break;
        case GL_POSITION: matTransformVec4(g_curCtx->mv(), params, L.pos); break;
        case GL_SPOT_DIRECTION: {
            float d4[4] = { params[0], params[1], params[2], 0.0f };
            float out[4];
            matTransformVec4(g_curCtx->mv(), d4, out);
            L.spotDirCutoff[0] = out[0]; L.spotDirCutoff[1] = out[1]; L.spotDirCutoff[2] = out[2];
            break;
        }
        case GL_SPOT_CUTOFF: L.spotDirCutoff[3] = (*params >= 180.0f) ? -2.0f : cosf((*params) * kPi / 180.0f); break;
        case GL_CONSTANT_ATTENUATION: L.attenEnabled[0] = *params; break;
        case GL_LINEAR_ATTENUATION: L.attenEnabled[1] = *params; break;
        case GL_QUADRATIC_ATTENUATION: L.attenEnabled[2] = *params; break;
        default: break;
    }
}

void APIENTRY vk_glLightModelfv(GLenum pname, const GLfloat* params) {
    ScopedLock lk;
    if (!g_curCtx || !params) return;
    if (pname == GL_LIGHT_MODEL_AMBIENT) memcpy(g_curCtx->sceneAmbient, params, 16);
}

void APIENTRY vk_glLightModeli(GLenum pname, GLint param) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (pname == GL_LIGHT_MODEL_TWO_SIDE) g_curCtx->twoSidedLight = (param != 0);
    else if (pname == GL_LIGHT_MODEL_LOCAL_VIEWER) g_curCtx->localViewer = (param != 0);
}

// ---- Matrix Stack ----
void APIENTRY vk_glMatrixMode(GLenum mode) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::MatrixMode, mode});
    if (shouldExec()) g_curCtx->matrixMode = mode;
}

void APIENTRY vk_glLoadIdentity(void) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::LoadIdentity});
    if (shouldExec()) {
        g_curCtx->activeStack().back() = Mat4::identity();
        if (g_curCtx->matrixMode == GL_MODELVIEW) {
            g_curCtx->normalMatDirty = true;
            if (g_curCtx->mvStack.size() == 1) {
                g_curCtx->camBaseProcessed = false;
                g_curCtx->camFovOverridden = false;
            }
        }
    }
}

void APIENTRY vk_glPushMatrix(void) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::PushMatrix});
    if (shouldExec()) {
        if (g_curCtx->matrixMode == GL_MODELVIEW && g_curCtx->mvStack.size() == 1) {
            g_curCtx->syncCameraKeyframeBase();
        }
        auto& st = g_curCtx->activeStack();
        if (st.size() < 64) st.push_back(st.back());
    }
}

void APIENTRY vk_glPopMatrix(void) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::PopMatrix});
    if (shouldExec()) {
        auto& st = g_curCtx->activeStack();
        if (st.size() > 1) st.pop_back();
        if (g_curCtx->matrixMode == GL_MODELVIEW) g_curCtx->normalMatDirty = true;
    }
}

void APIENTRY vk_glLoadMatrixf(const GLfloat* m) {
    ScopedLock lk;
    if (!g_curCtx || !m) return;
    if (isRecording()) recMatrixCmd(DLCmdType::LoadMatrix, m);
    if (shouldExec()) {
        memcpy(g_curCtx->activeStack().back().m, m, 64);
        if (g_curCtx->matrixMode == GL_MODELVIEW) {
            g_curCtx->normalMatDirty = true;
            if (g_curCtx->mvStack.size() == 1) {
                g_curCtx->camBaseProcessed = false;
                g_curCtx->camFovOverridden = false;
            }
        }
    }
}

void APIENTRY vk_glLoadMatrixd(const GLdouble* m) {
    if (!m) return;
    float mf[16];
    for (int i = 0; i < 16; ++i) mf[i] = (float)m[i];
    vk_glLoadMatrixf(mf);
}

void APIENTRY vk_glMultMatrixf(const GLfloat* m) {
    ScopedLock lk;
    if (!g_curCtx || !m) return;
    if (isRecording()) recMatrixCmd(DLCmdType::MultMatrix, m);
    if (shouldExec()) {
        Mat4 mm; memcpy(mm.m, m, 64);
        auto& st = g_curCtx->activeStack();
        st.back() = matMul(st.back(), mm);
        if (g_curCtx->matrixMode == GL_MODELVIEW) g_curCtx->normalMatDirty = true;
    }
}

void APIENTRY vk_glMultMatrixd(const GLdouble* m) {
    if (!m) return;
    float mf[16];
    for (int i = 0; i < 16; ++i) mf[i] = (float)m[i];
    vk_glMultMatrixf(mf);
}

void APIENTRY vk_glTranslatef(GLfloat x, GLfloat y, GLfloat z) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) { DLCmd c{DLCmdType::Translate}; c.f[0]=x; c.f[1]=y; c.f[2]=z; recCmd(c); }
    if (shouldExec()) implTranslate(g_curCtx, x, y, z);
}

void APIENTRY vk_glTranslated(GLdouble x, GLdouble y, GLdouble z) {
    vk_glTranslatef((GLfloat)x, (GLfloat)y, (GLfloat)z);
}

void APIENTRY vk_glScalef(GLfloat x, GLfloat y, GLfloat z) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) { DLCmd c{DLCmdType::Scale}; c.f[0]=x; c.f[1]=y; c.f[2]=z; recCmd(c); }
    if (shouldExec()) implScale(g_curCtx, x, y, z);
}

void APIENTRY vk_glScaled(GLdouble x, GLdouble y, GLdouble z) {
    vk_glScalef((GLfloat)x, (GLfloat)y, (GLfloat)z);
}

void APIENTRY vk_glRotatef(GLfloat angle, GLfloat x, GLfloat y, GLfloat z) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) { DLCmd c{DLCmdType::Rotate}; c.f[0]=angle; c.f[1]=x; c.f[2]=y; c.f[3]=z; recCmd(c); }
    if (shouldExec()) implRotate(g_curCtx, angle, x, y, z);
}

void APIENTRY vk_glRotated(GLdouble angle, GLdouble x, GLdouble y, GLdouble z) {
    vk_glRotatef((GLfloat)angle, (GLfloat)x, (GLfloat)y, (GLfloat)z);
}

void APIENTRY vk_glOrtho(GLdouble left, GLdouble right, GLdouble bottom, GLdouble top, GLdouble zNear, GLdouble zFar) {
    Mat4 o = {};
    double rl = right - left, tb = top - bottom, fn = zFar - zNear;
    if (fabs(rl) < 1e-12 || fabs(tb) < 1e-12 || fabs(fn) < 1e-12) return;
    o.m[0]  = (float)(2.0 / rl);
    o.m[5]  = (float)(2.0 / tb);
    o.m[10] = (float)(-2.0 / fn);
    o.m[12] = (float)(-(right + left) / rl);
    o.m[13] = (float)(-(top + bottom) / tb);
    o.m[14] = (float)(-(zFar + zNear) / fn);
    o.m[15] = 1.0f;
    vk_glMultMatrixf(o.m);
}

void APIENTRY vk_glFrustum(GLdouble left, GLdouble right, GLdouble bottom, GLdouble top, GLdouble zNear, GLdouble zFar) {
    Mat4 f = {};
    double rl = right - left, tb = top - bottom, fn = zFar - zNear;
    if (fabs(rl) < 1e-12 || fabs(tb) < 1e-12 || fabs(fn) < 1e-12) return;
    f.m[0]  = (float)(2.0 * zNear / rl);
    f.m[5]  = (float)(2.0 * zNear / tb);
    f.m[8]  = (float)((right + left) / rl);
    f.m[9]  = (float)((top + bottom) / tb);
    f.m[10] = (float)(-(zFar + zNear) / fn);
    f.m[11] = -1.0f;
    f.m[14] = (float)(-2.0 * zFar * zNear / fn);
    vk_glMultMatrixf(f.m);
}

// ---- Immediate Mode Geometry ----
void APIENTRY vk_glBegin(GLenum mode) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::Begin, mode});
    if (shouldExec()) { g_curCtx->syncCameraKeyframeBase(); g_curCtx->inBegin = true; g_curCtx->beginMode = mode; g_curCtx->primVerts.clear(); }
}

void APIENTRY vk_glEnd(void) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::End});
    if (shouldExec()) { g_curCtx->inBegin = false; g_curCtx->flushImmediateMode(); }
}

void APIENTRY vk_glVertex3f(GLfloat x, GLfloat y, GLfloat z) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) { DLCmd c{DLCmdType::Vertex3f}; c.f[0]=x; c.f[1]=y; c.f[2]=z; recCmd(c); }
    if (shouldExec()) g_curCtx->pushVertex(x, y, z);
}

void APIENTRY vk_glVertex3fv(const GLfloat* v) { if (v) vk_glVertex3f(v[0], v[1], v[2]); }
void APIENTRY vk_glVertex3d(GLdouble x, GLdouble y, GLdouble z) { vk_glVertex3f((GLfloat)x, (GLfloat)y, (GLfloat)z); }
void APIENTRY vk_glVertex2f(GLfloat x, GLfloat y) { vk_glVertex3f(x, y, 0.0f); }
void APIENTRY vk_glVertex2d(GLdouble x, GLdouble y) { vk_glVertex3f((GLfloat)x, (GLfloat)y, 0.0f); }
void APIENTRY vk_glVertex2i(GLint x, GLint y) { vk_glVertex3f((GLfloat)x, (GLfloat)y, 0.0f); }

void APIENTRY vk_glNormal3f(GLfloat nx, GLfloat ny, GLfloat nz) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) { DLCmd c{DLCmdType::Normal3f}; c.f[0]=nx; c.f[1]=ny; c.f[2]=nz; recCmd(c); }
    if (shouldExec()) { g_curCtx->curNormal[0] = nx; g_curCtx->curNormal[1] = ny; g_curCtx->curNormal[2] = nz; }
}

void APIENTRY vk_glNormal3fv(const GLfloat* v) { if (v) vk_glNormal3f(v[0], v[1], v[2]); }
void APIENTRY vk_glNormal3d(GLdouble nx, GLdouble ny, GLdouble nz) { vk_glNormal3f((GLfloat)nx, (GLfloat)ny, (GLfloat)nz); }

void APIENTRY vk_glColor4f(GLfloat r, GLfloat g, GLfloat b, GLfloat a) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) { DLCmd c{DLCmdType::Color4f}; c.f[0]=r; c.f[1]=g; c.f[2]=b; c.f[3]=a; recCmd(c); }
    if (shouldExec()) { g_curCtx->curColor[0] = r; g_curCtx->curColor[1] = g; g_curCtx->curColor[2] = b; g_curCtx->curColor[3] = a; }
}

void APIENTRY vk_glColor3f(GLfloat r, GLfloat g, GLfloat b) { vk_glColor4f(r, g, b, 1.0f); }
void APIENTRY vk_glColor3fv(const GLfloat* v) { if (v) vk_glColor4f(v[0], v[1], v[2], 1.0f); }
void APIENTRY vk_glColor4fv(const GLfloat* v) { if (v) vk_glColor4f(v[0], v[1], v[2], v[3]); }

void APIENTRY vk_glTexCoord2f(GLfloat s, GLfloat t) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) { DLCmd c{DLCmdType::TexCoord2f}; c.f[0]=s; c.f[1]=t; recCmd(c); }
    if (shouldExec()) { g_curCtx->curTexCoord[0] = s; g_curCtx->curTexCoord[1] = t; }
}

void APIENTRY vk_glTexCoord2fv(const GLfloat* v) { if (v) vk_glTexCoord2f(v[0], v[1]); }
void APIENTRY vk_glTexCoord2d(GLdouble s, GLdouble t) { vk_glTexCoord2f((GLfloat)s, (GLfloat)t); }

// ---- Vertex Arrays ----
void APIENTRY vk_glEnableClientState(GLenum arr) {
    ScopedLock lk;
    if (g_curCtx && arr == GL_VERTEX_ARRAY) g_curCtx->vertexArrayEnabled = true;
}

void APIENTRY vk_glDisableClientState(GLenum arr) {
    ScopedLock lk;
    if (g_curCtx && arr == GL_VERTEX_ARRAY) g_curCtx->vertexArrayEnabled = false;
}

void APIENTRY vk_glVertexPointer(GLint size, GLenum type, GLsizei stride, const GLvoid* ptr) {
    ScopedLock lk;
    if (!g_curCtx) return;
    g_curCtx->vaSize = size; g_curCtx->vaType = type; g_curCtx->vaStride = stride; g_curCtx->vaPtr = ptr;
}

void APIENTRY vk_glDrawArrays(GLenum mode, GLint first, GLsizei count) {
    ScopedLock lk;
    if (!g_curCtx || !g_curCtx->vertexArrayEnabled || !g_curCtx->vaPtr || count <= 0) return;
    int compBytes = (g_curCtx->vaType == GL_DOUBLE) ? 8 : 4;
    int step = (g_curCtx->vaStride > 0) ? g_curCtx->vaStride : (g_curCtx->vaSize * compBytes);
    const uint8_t* base = reinterpret_cast<const uint8_t*>(g_curCtx->vaPtr);

    if (isRecording()) recCmd({DLCmdType::Begin, mode});
    if (shouldExec()) {
        g_curCtx->inBegin = true;
        g_curCtx->beginMode = mode;
        g_curCtx->primVerts.clear();
    }
    for (GLsizei i = 0; i < count; ++i) {
        const uint8_t* p = base + (first + i) * step;
        float x = 0, y = 0, z = 0;
        if (g_curCtx->vaType == GL_FLOAT) {
            const float* fp = reinterpret_cast<const float*>(p);
            x = fp[0]; y = (g_curCtx->vaSize >= 2) ? fp[1] : 0.0f; z = (g_curCtx->vaSize >= 3) ? fp[2] : 0.0f;
        } else if (g_curCtx->vaType == GL_DOUBLE) {
            const double* dp = reinterpret_cast<const double*>(p);
            x = (float)dp[0]; y = (g_curCtx->vaSize >= 2) ? (float)dp[1] : 0.0f; z = (g_curCtx->vaSize >= 3) ? (float)dp[2] : 0.0f;
        }
        if (isRecording()) { DLCmd c{DLCmdType::Vertex3f}; c.f[0]=x; c.f[1]=y; c.f[2]=z; recCmd(c); }
        if (shouldExec()) g_curCtx->pushVertex(x, y, z);
    }
    if (isRecording()) recCmd({DLCmdType::End});
    if (shouldExec()) {
        g_curCtx->inBegin = false;
        g_curCtx->flushImmediateMode();
    }
}

// ---- Display Lists & Bitmap Text ----
GLuint APIENTRY vk_glGenLists(GLsizei range) {
    ScopedLock lk;
    if (!g_curCtx || range <= 0) return 0;
    GLuint base = g_curCtx->nextListId;
    g_curCtx->nextListId += (GLuint)range;
    return base;
}

void APIENTRY vk_glDeleteLists(GLuint list, GLsizei range) {
    ScopedLock lk;
    if (!g_curCtx || range <= 0) return;
    for (GLsizei i = 0; i < range; ++i) {
        auto it = g_curCtx->lists.find(list + (GLuint)i);
        if (it != g_curCtx->lists.end()) {
            g_curCtx->freeDisplayListVram(it->second);
            g_curCtx->lists.erase(it);
        }
    }
}

void APIENTRY vk_glNewList(GLuint list, GLenum mode) {
    ScopedLock lk;
    if (!g_curCtx || list == 0) return;
    // Per OpenGL 1.1 spec: nested glNewList is invalid and must NOT clobber the active outer display list!
    if (g_curCtx->compilingList != 0) {
        g_curCtx->nestedNewListDepth++;
        g_curCtx->vk.diagStats().nestedNewListBlocked++;
        return;
    }
    g_curCtx->compilingList = list;
    g_curCtx->compileMode = mode;
    auto& obj = g_curCtx->lists[list];
    g_curCtx->freeDisplayListVram(obj);
    obj.isFontGlyph = false;
    obj.hasNetMatrix = false;
    obj.cmds.clear();
    obj.matrices.clear();
}

void APIENTRY vk_glEndList(void) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (g_curCtx->nestedNewListDepth > 0) {
        g_curCtx->nestedNewListDepth--;
        return;
    }
    GLuint finishedId = g_curCtx->compilingList;
    g_curCtx->compilingList = 0;
    g_curCtx->compileMode = 0;
    if (finishedId != 0) {
        auto it = g_curCtx->lists.find(finishedId);
        if (it != g_curCtx->lists.end() && !it->second.isBaked) {
            g_curCtx->bakeDisplayList(it->second);
        }
    }
}

void APIENTRY vk_glCallList(GLuint list) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::CallList, list});
    if (shouldExec()) { g_curCtx->syncCameraKeyframeBase(); g_curCtx->replayDisplayList(list); }
}

void APIENTRY vk_glListBase(GLuint base) {
    ScopedLock lk;
    if (g_curCtx) g_curCtx->listBase = base;
}

void APIENTRY vk_glCallLists(GLsizei n, GLenum type, const GLvoid* lists) {
    ScopedLock lk;
    if (!g_curCtx || !lists || n <= 0) return;
    for (GLsizei i = 0; i < n; ++i) {
        GLuint offset = 0;
        switch (type) {
            case GL_UNSIGNED_BYTE: offset = reinterpret_cast<const uint8_t*>(lists)[i]; break;
            case GL_BYTE: offset = (GLuint)(int)reinterpret_cast<const int8_t*>(lists)[i]; break;
            case GL_UNSIGNED_SHORT: offset = reinterpret_cast<const uint16_t*>(lists)[i]; break;
            case GL_SHORT: offset = (GLuint)(int)reinterpret_cast<const int16_t*>(lists)[i]; break;
            case GL_UNSIGNED_INT: offset = reinterpret_cast<const uint32_t*>(lists)[i]; break;
            case GL_INT: offset = (GLuint)reinterpret_cast<const int32_t*>(lists)[i]; break;
            default: offset = reinterpret_cast<const uint8_t*>(lists)[i]; break;
        }
        g_curCtx->replayDisplayList(g_curCtx->listBase + offset);
    }
}

void APIENTRY vk_glRasterPos2f(GLfloat x, GLfloat y) {
    ScopedLock lk;
    if (!g_curCtx) return;
    float eye[4] = {};
    matTransformPos(g_curCtx->mv(), x, y, 0.0f, eye);
    eye[3] = 1.0f;
    float clip[4] = {};
    matTransformVec4(g_curCtx->proj(), eye, clip);
    if (clip[3] > 1e-7f) {
        float nx = clip[0] / clip[3];
        float ny = clip[1] / clip[3];
        float nz = clip[2] / clip[3];
        if (nx >= -1.0f && nx <= 1.0f && ny >= -1.0f && ny <= 1.0f && nz >= -1.0f && nz <= 1.0f) {
            g_curCtx->rasterX = g_curCtx->vpX + (nx * 0.5f + 0.5f) * g_curCtx->vpW;
            g_curCtx->rasterY = g_curCtx->vpY + (ny * 0.5f + 0.5f) * g_curCtx->vpH;
            g_curCtx->rasterValid = true;
            return;
        }
    }
    g_curCtx->rasterValid = false;
}

void APIENTRY vk_glRasterPos2d(GLdouble x, GLdouble y) {
    vk_glRasterPos2f((GLfloat)x, (GLfloat)y);
}

// ---- Textures ----
void APIENTRY vk_glGenTextures(GLsizei n, GLuint* textures) {
    ScopedLock lk;
    if (!g_curCtx || !textures || n <= 0) return;
    for (GLsizei i = 0; i < n; ++i) textures[i] = g_curCtx->nextTexId++;
}

void APIENTRY vk_glDeleteTextures(GLsizei n, const GLuint* textures) {
    ScopedLock lk;
    if (!g_curCtx || !textures || n <= 0) return;
    for (GLsizei i = 0; i < n; ++i) {
        if (textures[i] != 0) g_curCtx->vk.destroyTexture(textures[i]);
    }
}

void APIENTRY vk_glBindTexture(GLenum target, GLuint texture) {
    (void)target;
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::BindTexture, texture});
    if (shouldExec()) g_curCtx->boundTex = texture;
}

void APIENTRY vk_glTexParameteri(GLenum target, GLenum pname, GLint param) {
    (void)target;
    ScopedLock lk;
    if (!g_curCtx || g_curCtx->boundTex == 0) return;
    auto& tp = g_curCtx->texParams[g_curCtx->boundTex];
    if (pname == GL_TEXTURE_MIN_FILTER) tp.minF = (param == GL_NEAREST) ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
    else if (pname == GL_TEXTURE_MAG_FILTER) tp.magF = (param == GL_NEAREST) ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
    else if (pname == GL_TEXTURE_WRAP_S) tp.wrapS = (param == GL_REPEAT) ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    else if (pname == GL_TEXTURE_WRAP_T) tp.wrapT = (param == GL_REPEAT) ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    g_curCtx->vk.setTextureParams(g_curCtx->boundTex, tp.minF, tp.magF, tp.wrapS, tp.wrapT);
}

void APIENTRY vk_glTexEnvf(GLenum target, GLenum pname, GLfloat param) {
    (void)target;
    ScopedLock lk;
    if (!g_curCtx) return;
    if (pname == GL_TEXTURE_ENV_MODE) {
        if (isRecording()) { DLCmd c{DLCmdType::TexEnvf}; c.f[0] = param; recCmd(c); }
        if (shouldExec()) g_curCtx->texEnvMode = (GLenum)(int)(param + 0.5f);
    }
}

static void convertPixelsToRGBA(GLsizei w, GLsizei h, GLenum format, const void* pixels, std::vector<uint8_t>& out, GLint align) {
    out.resize((size_t)w * h * 4);
    if (!pixels) { memset(out.data(), 0, out.size()); return; }
    int bpp = 4;
    if (format == GL_RGB || format == GL_BGR_EXT) bpp = 3;
    else if (format == GL_ALPHA || format == GL_LUMINANCE) bpp = 1;
    int rowStride = (w * bpp + align - 1) & ~(align - 1);
    const uint8_t* src = reinterpret_cast<const uint8_t*>(pixels);
    for (int y = 0; y < h; ++y) {
        const uint8_t* sr = src + (size_t)y * rowStride;
        uint8_t* dr = out.data() + (size_t)y * w * 4;
        for (int x = 0; x < w; ++x) {
            if (format == GL_RGBA) {
                dr[x*4+0] = sr[x*4+0]; dr[x*4+1] = sr[x*4+1]; dr[x*4+2] = sr[x*4+2]; dr[x*4+3] = sr[x*4+3];
            } else if (format == GL_BGRA_EXT) {
                dr[x*4+0] = sr[x*4+2]; dr[x*4+1] = sr[x*4+1]; dr[x*4+2] = sr[x*4+0]; dr[x*4+3] = sr[x*4+3];
            } else if (format == GL_RGB) {
                dr[x*4+0] = sr[x*3+0]; dr[x*4+1] = sr[x*3+1]; dr[x*4+2] = sr[x*3+2]; dr[x*4+3] = 255;
            } else if (format == GL_BGR_EXT) {
                dr[x*4+0] = sr[x*3+2]; dr[x*4+1] = sr[x*3+1]; dr[x*4+2] = sr[x*3+0]; dr[x*4+3] = 255;
            } else if (format == GL_ALPHA) {
                dr[x*4+0] = 255; dr[x*4+1] = 255; dr[x*4+2] = 255; dr[x*4+3] = sr[x];
            } else {
                dr[x*4+0] = sr[x]; dr[x*4+1] = sr[x]; dr[x*4+2] = sr[x]; dr[x*4+3] = 255;
            }
        }
    }
}

void APIENTRY vk_glTexImage2D(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height,
                              GLint border, GLenum format, GLenum type, const GLvoid* pixels) {
    (void)target; (void)internalformat; (void)border; (void)type;
    ScopedLock lk;
    if (!g_curCtx || level != 0 || width <= 0 || height <= 0) return;
    if (g_curCtx->boundTex == 0) return;
    std::vector<uint8_t> rgba;
    convertPixelsToRGBA(width, height, format, pixels, rgba, g_curCtx->unpackAlignment);
    auto& tp = g_curCtx->texParams[g_curCtx->boundTex];
    g_curCtx->vk.createTexture(g_curCtx->boundTex, (uint32_t)width, (uint32_t)height,
                               rgba.data(), tp.minF, tp.magF, tp.wrapS, tp.wrapT);
}

void APIENTRY vk_glTexSubImage2D(GLenum target, GLint level, GLint xoff, GLint yoff, GLsizei width, GLsizei height,
                                 GLenum format, GLenum type, const GLvoid* pixels) {
    (void)target; (void)type;
    ScopedLock lk;
    if (!g_curCtx || level != 0 || width <= 0 || height <= 0 || !pixels || g_curCtx->boundTex == 0) return;
    std::vector<uint8_t> rgba;
    convertPixelsToRGBA(width, height, format, pixels, rgba, g_curCtx->unpackAlignment);
    g_curCtx->vk.updateTextureSubRegion(g_curCtx->boundTex, xoff, yoff, (uint32_t)width, (uint32_t)height, rgba.data());
}

void APIENTRY vk_glPixelStorei(GLenum pname, GLint param) {
    ScopedLock lk;
    if (g_curCtx && pname == GL_UNPACK_ALIGNMENT && param > 0) g_curCtx->unpackAlignment = param;
}

// ---- Selection (GL_SELECT) ----
void APIENTRY vk_glSelectBuffer(GLsizei size, GLuint* buffer) {
    ScopedLock lk;
    if (!g_curCtx) return;
    g_curCtx->selectBuf = buffer;
    g_curCtx->selectBufSize = size;
}

GLint APIENTRY vk_glRenderMode(GLenum mode) {
    ScopedLock lk;
    if (!g_curCtx) return 0;
    GLint ret = 0;
    if (g_curCtx->renderMode == GL_SELECT) {
        g_curCtx->flushSelectHit();
        ret = g_curCtx->selectOverflow ? -1 : g_curCtx->selectHits;
    } else {
        g_curCtx->flushBatch();
    }
    g_curCtx->renderMode = mode;
    if (mode == GL_SELECT) {
        g_curCtx->selectCursor = 0;
        g_curCtx->selectHits = 0;
        g_curCtx->selectOverflow = false;
        g_curCtx->pendingHit = false;
        g_curCtx->pendingMinZ = 1.0f;
        g_curCtx->pendingMaxZ = 0.0f;
    }
    return ret;
}

void APIENTRY vk_glInitNames(void) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (g_curCtx->renderMode == GL_SELECT) g_curCtx->flushSelectHit();
    g_curCtx->nameStack.clear();
}

void APIENTRY vk_glPushName(GLuint name) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::PushName, name});
    if (shouldExec() && g_curCtx->renderMode == GL_SELECT) {
        g_curCtx->flushSelectHit();
        g_curCtx->nameStack.push_back(name);
    }
}

void APIENTRY vk_glPopName(void) {
    ScopedLock lk;
    if (!g_curCtx) return;
    if (isRecording()) recCmd({DLCmdType::PopName});
    if (shouldExec() && g_curCtx->renderMode == GL_SELECT) {
        g_curCtx->flushSelectHit();
        if (!g_curCtx->nameStack.empty()) g_curCtx->nameStack.pop_back();
    }
}

void APIENTRY vk_glLoadName(GLuint name) {
    ScopedLock lk;
    if (!g_curCtx || g_curCtx->renderMode != GL_SELECT) return;
    g_curCtx->flushSelectHit();
    if (!g_curCtx->nameStack.empty()) g_curCtx->nameStack.back() = name;
}

// ---- Queries & ReadPixels ----
const GLubyte* APIENTRY vk_glGetString(GLenum name) {
    ScopedLock lk;
    switch (name) {
        case GL_VENDOR: return (const GLubyte*)"EndorphinVk";
        case GL_RENDERER: return (const GLubyte*)(g_curCtx ? g_curCtx->vk.rendererString() : "Endorphin Native Vulkan");
        case GL_VERSION: return (const GLubyte*)"1.4 EndorphinVk";
        case GL_EXTENSIONS: return (const GLubyte*)"GL_ARB_imaging GL_EXT_blend_color GL_EXT_bgra";
        default: return (const GLubyte*)"";
    }
}

GLenum APIENTRY vk_glGetError(void) { return GL_NO_ERROR; }

void APIENTRY vk_glGetIntegerv(GLenum pname, GLint* params) {
    ScopedLock lk;
    if (!g_curCtx || !params) return;
    switch (pname) {
        case GL_VIEWPORT:
            params[0] = g_curCtx->vpX; params[1] = g_curCtx->vpY;
            params[2] = g_curCtx->vpW; params[3] = g_curCtx->vpH;
            break;
        case GL_MAX_MODELVIEW_STACK_DEPTH: *params = 64; break;
        case GL_MAX_PROJECTION_STACK_DEPTH: *params = 16; break;
        case GL_MAX_TEXTURE_SIZE: *params = 4096; break;
        case GL_MATRIX_MODE: *params = (GLint)g_curCtx->matrixMode; break;
        case GL_DEPTH_BITS: *params = 32; break;
        default: *params = 0; break;
    }
}

void APIENTRY vk_glGetFloatv(GLenum pname, GLfloat* params) {
    ScopedLock lk;
    if (!g_curCtx || !params) return;
    switch (pname) {
        case GL_MODELVIEW_MATRIX: memcpy(params, g_curCtx->mv().m, 64); break;
        case GL_PROJECTION_MATRIX: memcpy(params, g_curCtx->proj().m, 64); break;
        case GL_CURRENT_COLOR: memcpy(params, g_curCtx->curColor, 16); break;
        case GL_VIEWPORT:
            params[0] = (float)g_curCtx->vpX; params[1] = (float)g_curCtx->vpY;
            params[2] = (float)g_curCtx->vpW; params[3] = (float)g_curCtx->vpH;
            break;
        default: *params = 0.0f; break;
    }
}

void APIENTRY vk_glReadPixels(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, GLvoid* pixels) {
    ScopedLock lk;
    if (!g_curCtx) return;
    g_curCtx->flushBatch();
    g_curCtx->vk.readPixels(x, y, width, height, format, type, pixels);
}

// ---- Safe stubs for unused GLU32 NURBS/1D-tex imports ----
void APIENTRY vk_glTexImage1D(GLenum a, GLint b, GLint c, GLsizei d, GLint e, GLenum f, GLenum g, const GLvoid* h) { (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h; }
void APIENTRY vk_glMap1f(GLenum a, GLfloat b, GLfloat c, GLint d, GLint e, const GLfloat* f) { (void)a;(void)b;(void)c;(void)d;(void)e;(void)f; }
void APIENTRY vk_glMap2f(GLenum a, GLfloat b, GLfloat c, GLint d, GLint e, GLfloat f, GLfloat g, GLint h, GLint i, const GLfloat* j) { (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h;(void)i;(void)j; }
void APIENTRY vk_glMapGrid1f(GLint a, GLfloat b, GLfloat c) { (void)a;(void)b;(void)c; }
void APIENTRY vk_glMapGrid2d(GLint a, GLdouble b, GLdouble c, GLint d, GLdouble e, GLdouble f) { (void)a;(void)b;(void)c;(void)d;(void)e;(void)f; }
void APIENTRY vk_glEvalCoord1f(GLfloat a) { (void)a; }
void APIENTRY vk_glEvalCoord2f(GLfloat a, GLfloat b) { (void)a;(void)b; }
void APIENTRY vk_glEvalMesh1(GLenum a, GLint b, GLint c) { (void)a;(void)b;(void)c; }
void APIENTRY vk_glEvalMesh2(GLenum a, GLint b, GLint c, GLint d, GLint e) { (void)a;(void)b;(void)c;(void)d;(void)e; }
void APIENTRY vk_glEvalPoint2(GLint a, GLint b) { (void)a;(void)b; }

} // extern "C"

// Direct Vulkan display-list baker called from EndorphinMeshFast::hook_PrimMeshDraw (bypasses 4M+ GL calls & 108 MB DLCmd!)
static bool reendoDirectBakeMesh(const float* verts, size_t vCount,
                                 const float* norms, size_t nCount,
                                 const float* uvs,   size_t uvCount,
                                 const uint8_t* facesBegin, size_t fCount,
                                 const float scale[3],
                                 size_t* outTriCount) {
    if (!verts || !facesBegin || vCount < 3 || fCount == 0) return false;
    ScopedLock lk;
    GlContext* ctx = g_curCtx;
    if (!ctx || !ctx->vk.isInitialized() || ctx->compilingList == 0) return false;
    auto& obj = ctx->lists[ctx->compilingList];
    // Only take the direct-bake fast path when this display list has no prior recorded commands
    if (!obj.cmds.empty() || obj.isFontGlyph) return false;

    const float sx = (scale && fabsf(scale[0]) > 1e-7f) ? scale[0] : 1.0f;
    const float sy = (scale && fabsf(scale[1]) > 1e-7f) ? scale[1] : 1.0f;
    const float sz = (scale && fabsf(scale[2]) > 1e-7f) ? scale[2] : 1.0f;
    const float invSx = 1.0f / sx;
    const float invSy = 1.0f / sy;
    const float invSz = 1.0f / sz;

    constexpr uint32_t kMaxBakeChunk = (262144u / 6u) * 6u;
    std::vector<VkVert> chunkVerts;
    std::vector<BakedSubDraw> baked;
    size_t totalTris = 0;
    bool uploadFailed = false;

    auto flushChunk = [&]() {
        if (chunkVerts.empty() || uploadFailed) {
            chunkVerts.clear();
            return;
        }
        uint32_t cnt = static_cast<uint32_t>(chunkVerts.size());
        StaticVramSlice slice = {};
        if (!ctx->vk.uploadStaticVerts(chunkVerts.data(), cnt, slice)) {
            uploadFailed = true;
            chunkVerts.clear();
            return;
        }
        BakedSubDraw b;
        b.slice = slice;
        b.topo = 0; // triangles
        b.lineWidth = -1.0f;
        b.useCallerColor = true;
        b.cullEnableOverride = -1;
        b.cullModeOverride = -1;
        b.polyModeOverride = -1;
        b.frontFaceOverride = -1;
        b.lightingOverride = -1;
        if (cnt > 20000u) {
            b.pickIsAABB = true;
            buildAABBTriangles(chunkVerts.data(), cnt, b.pickPos);
        } else {
            b.pickIsAABB = false;
            b.pickPos.resize(static_cast<size_t>(cnt) * 3);
            for (uint32_t i = 0; i < cnt; ++i) {
                b.pickPos[i * 3 + 0] = chunkVerts[i].pos[0];
                b.pickPos[i * 3 + 1] = chunkVerts[i].pos[1];
                b.pickPos[i * 3 + 2] = chunkVerts[i].pos[2];
            }
        }
        baked.push_back(std::move(b));
        chunkVerts.clear();
    };

    try {
        chunkVerts.reserve(std::min<size_t>(fCount * 6, kMaxBakeChunk));
        std::vector<VkVert> polyBuf;
        polyBuf.reserve(8);

        for (size_t f = 0; f < fCount && !uploadFailed; ++f) {
            const uint8_t* face = facesBegin + f * 0x30;
            const int* viBeg  = *reinterpret_cast<const int* const*>(face + 0x04);
            const int* viEnd  = *reinterpret_cast<const int* const*>(face + 0x08);
            const int* vtiBeg = *reinterpret_cast<const int* const*>(face + 0x14);
            const int* vtiEnd = *reinterpret_cast<const int* const*>(face + 0x18);
            const int* vniBeg = *reinterpret_cast<const int* const*>(face + 0x24);
            const int* vniEnd = *reinterpret_cast<const int* const*>(face + 0x28);

            if (!viBeg || !viEnd || viEnd <= viBeg) continue;
            size_t nv = static_cast<size_t>(viEnd - viBeg);
            if (nv < 3 || nv > 1024) continue;
            size_t nvt = (vtiBeg && vtiEnd > vtiBeg) ? static_cast<size_t>(vtiEnd - vtiBeg) : 0;
            size_t nvn = (vniBeg && vniEnd > vniBeg) ? static_cast<size_t>(vniEnd - vniBeg) : 0;

            polyBuf.clear();
            bool faceValid = true;
            for (size_t k = 0; k < nv; ++k) {
                int vi = viBeg[k];
                if (vi < 0 || static_cast<size_t>(vi) >= vCount) { faceValid = false; break; }
                VkVert v = {};
                v.pos[0] = verts[vi * 3 + 0] * sx;
                v.pos[1] = verts[vi * 3 + 1] * sy;
                v.pos[2] = verts[vi * 3 + 2] * sz;

                if (k < nvn && norms) {
                    int ni = vniBeg[k];
                    if (ni >= 0 && static_cast<size_t>(ni) < nCount) {
                        float nx = norms[ni * 3 + 0] * invSx;
                        float ny = norms[ni * 3 + 1] * invSy;
                        float nz = norms[ni * 3 + 2] * invSz;
                        float l2 = nx * nx + ny * ny + nz * nz;
                        if (l2 > 1e-12f) {
                            float il = 1.0f / sqrtf(l2);
                            v.normal[0] = nx * il;
                            v.normal[1] = ny * il;
                            v.normal[2] = nz * il;
                        } else {
                            v.normal[2] = 1.0f;
                        }
                    } else {
                        v.normal[2] = 1.0f;
                    }
                } else {
                    v.normal[2] = 1.0f;
                }

                if (k < nvt && uvs) {
                    int ti = vtiBeg[k];
                    if (ti >= 0 && static_cast<size_t>(ti) < uvCount) {
                        v.uv[0] = uvs[ti * 3 + 0];
                        v.uv[1] = uvs[ti * 3 + 1];
                    }
                }
                v.color[0] = v.color[1] = v.color[2] = v.color[3] = 1.0f;
                polyBuf.push_back(v);
            }
            if (!faceValid || polyBuf.size() < 3) continue;

            // Compute flat geometric normal if face lacked vertex normals
            if (nvn == 0) {
                float e1x = polyBuf[1].pos[0] - polyBuf[0].pos[0];
                float e1y = polyBuf[1].pos[1] - polyBuf[0].pos[1];
                float e1z = polyBuf[1].pos[2] - polyBuf[0].pos[2];
                float e2x = polyBuf[2].pos[0] - polyBuf[0].pos[0];
                float e2y = polyBuf[2].pos[1] - polyBuf[0].pos[1];
                float e2z = polyBuf[2].pos[2] - polyBuf[0].pos[2];
                float nx = e1y * e2z - e1z * e2y;
                float ny = e1z * e2x - e1x * e2z;
                float nz = e1x * e2y - e1y * e2x;
                float l2 = nx * nx + ny * ny + nz * nz;
                if (l2 > 1e-12f) {
                    float il = 1.0f / sqrtf(l2);
                    nx *= il; ny *= il; nz *= il;
                    for (auto& pv : polyBuf) { pv.normal[0] = nx; pv.normal[1] = ny; pv.normal[2] = nz; }
                }
            }

            size_t trisInFace = polyBuf.size() - 2;
            if (chunkVerts.size() + trisInFace * 3 > kMaxBakeChunk && !chunkVerts.empty()) {
                flushChunk();
                if (uploadFailed) break;
            }
            for (size_t k = 1; k + 1 < polyBuf.size(); ++k) {
                chunkVerts.push_back(polyBuf[0]);
                chunkVerts.push_back(polyBuf[k]);
                chunkVerts.push_back(polyBuf[k + 1]);
            }
            totalTris += trisInFace;
        }
        flushChunk();
    } catch (...) {
        uploadFailed = true;
    }

    if (uploadFailed || baked.empty()) {
        for (const auto& prev : baked) ctx->vk.freeStaticVerts(prev.slice);
        return false;
    }

    obj.hasNetMatrix = false;
    obj.netMatrix = Mat4::identity();
    obj.bakedDraws = std::move(baked);
    obj.isBaked = true;
    obj.cmds.clear();
    obj.matrices.clear();

    // If GL_COMPILE_AND_EXECUTE, replay straight from the freshly uploaded GPU VRAM slices (0 ms CPU cost!)
    if (ctx->compileMode == GL_COMPILE_AND_EXECUTE) {
        ctx->replayDisplayList(ctx->compilingList);
    }

    if (outTriCount) *outTriCount = totalTris;
    return true;
}

namespace ReEndoMovieBridge {

bool beginCapture(uint32_t w, uint32_t h) {
    ScopedLock lk;
    GlContext* ctx = g_curCtx;
    if (!ctx) {
        for (auto& kv : g_contexts) {
            if (kv.second && kv.second->vk.isInitialized()) {
                ctx = kv.second;
                break;
            }
        }
    }
    if (!ctx || !ctx->vk.isInitialized()) return false;
    ctx->flushBatch();
    if (!ctx->vk.beginOffscreenCapture(w, h)) return false;
    g_movieSavedVp[0] = ctx->vpX;
    g_movieSavedVp[1] = ctx->vpY;
    g_movieSavedVp[2] = ctx->vpW;
    g_movieSavedVp[3] = ctx->vpH;
    g_movieCaptureW = w;
    g_movieCaptureH = h;
    g_movieCaptureActive = true;
    ctx->vpX = 0;
    ctx->vpY = 0;
    ctx->vpW = (int)w;
    ctx->vpH = (int)h;
    ctx->vpExplicit = true;
    return true;
}

void suspendCapture() {
    ScopedLock lk;
    g_movieCaptureActive = false;
    for (auto& kv : g_contexts) {
        GlContext* ctx = kv.second;
        if (!ctx) continue;
        if (ctx->vk.isOffscreenCaptureActive()) {
            ctx->flushBatch();
            ctx->vk.suspendOffscreenCapture();
            ctx->vpX = g_movieSavedVp[0];
            ctx->vpY = g_movieSavedVp[1];
            ctx->vpW = g_movieSavedVp[2];
            ctx->vpH = g_movieSavedVp[3];
        }
    }
}

void endCapture() {
    ScopedLock lk;
    g_movieCaptureActive = false;
    g_movieCaptureW = 0;
    g_movieCaptureH = 0;
    for (auto& kv : g_contexts) {
        GlContext* ctx = kv.second;
        if (!ctx) continue;
        if (ctx->vk.isInitialized()) {
            ctx->flushBatch();
            ctx->vk.destroyOffscreenCapture();
        }
    }
}

void getViewportSize(uint32_t& outW, uint32_t& outH, uint32_t& outMaxDim) {
    ScopedLock lk;
    outW = 0;
    outH = 0;
    outMaxDim = 4096u;
    GlContext* ctx = g_curCtx;
    if (!ctx) {
        for (auto& kv : g_contexts) {
            if (kv.second && kv.second->vk.isInitialized()) {
                ctx = kv.second;
                break;
            }
        }
    }
    if (ctx && ctx->vk.isInitialized()) {
        outW = ctx->vk.swapchainWidth();
        outH = ctx->vk.swapchainHeight();
        uint32_t m = ctx->vk.maxOffscreenDim();
        outMaxDim = (m > 4096u) ? 4096u : m;
    } else if (ctx) {
        outW = (ctx->vpW > 0) ? (uint32_t)ctx->vpW : 0u;
        outH = (ctx->vpH > 0) ? (uint32_t)ctx->vpH : 0u;
    }
}

void setDirectBGRA(bool enabled) {
    ScopedLock lk;
    for (auto& kv : g_contexts) {
        GlContext* ctx = kv.second;
        if (ctx && ctx->vk.isInitialized()) {
            ctx->vk.setOffscreenDirectBGRA(enabled);
        }
    }
}

const uint8_t* getOffscreenBGRA(uint32_t& outW, uint32_t& outH) {
    ScopedLock lk;
    outW = 0;
    outH = 0;
    GlContext* ctx = g_curCtx;
    if (!ctx || !ctx->vk.isInitialized()) {
        for (auto& kv : g_contexts) {
            if (kv.second && kv.second->vk.isInitialized()) {
                const uint8_t* p = kv.second->vk.offscreenBGRA(outW, outH);
                if (p) return p;
            }
        }
        return nullptr;
    }
    return ctx->vk.offscreenBGRA(outW, outH);
}

HWND getViewportOwnerWindow() {
    ScopedLock lk;
    GlContext* ctx = g_curCtx;
    if (!ctx || !ctx->vk.isInitialized()) {
        for (auto& kv : g_contexts) {
            if (kv.second && kv.second->vk.isInitialized()) {
                ctx = kv.second;
                break;
            }
        }
    }
    if (ctx && ctx->vk.hwnd()) {
        HWND root = GetAncestor(ctx->vk.hwnd(), GA_ROOT);
        return root ? root : ctx->vk.hwnd();
    }
    return GetForegroundWindow();
}

} // namespace ReEndoMovieBridge

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved) {
    (void)hinst; (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        if (GetEnvironmentVariableA("VK_LOADER_LAYERS_DISABLE", nullptr, 0) == 0) {
            SetEnvironmentVariableA("VK_LOADER_LAYERS_DISABLE", "~implicit~");
        }
        InitializeCriticalSection(&g_cs);
        g_csInit = true;
        DisableThreadLibraryCalls(hinst);
        EndorphinMeshFast::setDirectBakeCallback(&reendoDirectBakeMesh);
        EndorphinOpts::initDiagPath(hinst);
        EndorphinOpts::install();
        EndorphinOpts::flushDiagLog();
        EndorphinProf::start(hinst);
    } else if (reason == DLL_PROCESS_DETACH) {
        EndorphinOpts::flushDiagLog();
        EndorphinOpts::shutdown(reserved != nullptr);
        if (!reserved) {
            EndorphinProf::stop();
            for (auto& kv : g_contexts) delete kv.second;
            g_contexts.clear();
            g_curCtx = nullptr;
            if (g_csInit) { DeleteCriticalSection(&g_cs); g_csInit = false; }
        }
    }
    return TRUE;
}
