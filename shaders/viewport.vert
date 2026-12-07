#version 450

struct LightData {
    vec4 pos;           // eye-space position (w==0 => directional)
    vec4 ambient;
    vec4 diffuse;
    vec4 specular;
    vec4 spotDirCutoff; // xyz = spotDir, w = cos(cutoff) (or -2.0 if disabled)
    vec4 attenEnabled;  // x = const, y = linear, z = quad, w = enabled (>0.5)
};

layout(set = 0, binding = 0) uniform SceneUBO {
    mat4 proj;
    vec4 sceneAmbient;
    vec4 alphaParams;   // x = alphaRef, y = alphaFunc, z = texEnvMode, w = stippleFactor
    uvec4 extraParams;  // x = stipplePattern
    LightData lights[8];
} ubo;

layout(push_constant) uniform PushConst {
    mat4 modelView;        // Identity for eye-space dynamic batches; current MV for GPU-resident Display Lists
    vec4 overrideColor;    // Current glColor4f when display list inherits caller color
    uint overrideFlags;    // Current GL state flags when replaying GPU-resident Display Lists
    uint controlMask;      // bit 0: use overrideColor, bit 1: use overrideFlags
} pc;

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec4 inColor;
layout(location = 3) in vec2 inUV;
layout(location = 4) in uint inFlags;
layout(location = 5) in float inLineDist;

layout(location = 0) out vec3 outEyePos;
layout(location = 1) out vec3 outEyeNormal;
layout(location = 2) out vec4 outColor;
layout(location = 3) out vec2 outUV;
layout(location = 4) flat out uint outFlags;
layout(location = 5) out float outLineDist;

void main() {
    vec3 eyePos = (pc.modelView * vec4(inPos, 1.0)).xyz;

    // Exact cofactor (adjugate) normal matrix on GPU: safe even for singular scale (e.g. z=0)
    mat3 m3 = mat3(pc.modelView);
    mat3 cof = mat3(
        cross(m3[1], m3[2]),
        cross(m3[2], m3[0]),
        cross(m3[0], m3[1])
    );
    float det = dot(m3[0], cof[0]);
    float detSign = (det < 0.0) ? -1.0 : 1.0;
    vec3 rawN = (cof * inNormal) * detSign;
    float nLen = length(rawN);
    vec3 eyeNormal = (nLen > 1e-6) ? (rawN / nLen) : inNormal;

    vec4 clip = ubo.proj * vec4(eyePos, 1.0);
    // ubo.proj already maps directly into Vulkan Reversed-Z clip space [0, +w] (near=+w, far=0)
    gl_Position = clip;
    gl_PointSize = 2.0;

    outEyePos = eyePos;
    outEyeNormal = eyeNormal;
    outColor = ((pc.controlMask & 1u) != 0u) ? pc.overrideColor : inColor;
    outUV = inUV;
    outFlags = ((pc.controlMask & 2u) != 0u) ? pc.overrideFlags : inFlags;
    outLineDist = inLineDist;
}
