#version 450

struct LightData {
    vec4 pos;
    vec4 ambient;
    vec4 diffuse;
    vec4 specular;
    vec4 spotDirCutoff;
    vec4 attenEnabled;
};

layout(set = 0, binding = 0) uniform SceneUBO {
    mat4 proj;
    vec4 sceneAmbient;
    vec4 alphaParams;   // x = alphaRef, y = alphaFunc, z = texEnvMode, w = stippleFactor
    uvec4 extraParams;  // x = stipplePattern
    LightData lights[8];
} ubo;

layout(set = 0, binding = 1) uniform sampler2D uTex;

layout(location = 0) in vec3 inEyePos;
layout(location = 1) in vec3 inEyeNormal;
layout(location = 2) in vec4 inColor;
layout(location = 3) in vec2 inUV;
layout(location = 4) flat in uint inFlags;
layout(location = 5) in float inLineDist;

layout(location = 0) out vec4 fragColor;

// Flag bits:
// 0x01: GL_LIGHTING
// 0x02: GL_TEXTURE_2D
// 0x04: GL_ALPHA_TEST
// 0x08: FONT_ATLAS (alpha-only glyph mask tinted by inColor)
// 0x10: GL_LIGHT_MODEL_TWO_SIDE
// 0x20: GL_LIGHT_MODEL_LOCAL_VIEWER
// 0x40: GL_LINE_STIPPLE

bool passAlphaTest(float a, float refVal, int func) {
    // OpenGL alpha func enum values: 0x0200..0x0207
    if (func == 0x0200) return false;         // GL_NEVER
    if (func == 0x0201) return a < refVal;    // GL_LESS
    if (func == 0x0202) return a == refVal;   // GL_EQUAL
    if (func == 0x0203) return a <= refVal;   // GL_LEQUAL
    if (func == 0x0204) return a > refVal;    // GL_GREATER
    if (func == 0x0205) return a != refVal;   // GL_NOTEQUAL
    if (func == 0x0206) return a >= refVal;   // GL_GEQUAL
    return true;                              // GL_ALWAYS (0x0207)
}

void main() {
    if ((inFlags & 0x40u) != 0u) {
        float factor = max(ubo.alphaParams.w, 1.0);
        uint bit = uint(floor(inLineDist / factor)) & 15u;
        if (((ubo.extraParams.x >> bit) & 1u) == 0u) {
            discard;
        }
    }

    vec4 col = inColor;

    if ((inFlags & 0x01u) != 0u) {
        // OpenGL 1.1 fixed-function lighting with GL_COLOR_MATERIAL(GL_DIFFUSE)
        vec3 N = inEyeNormal;
        float nLen = length(N);
        N = (nLen > 1e-6) ? (N / nLen) : vec3(0.0, 0.0, 1.0);
        if (((inFlags & 0x10u) != 0u) && !gl_FrontFacing) {
            N = -N;
        }

        // Default GL material ambient is (0.2, 0.2, 0.2); diffuse tracks inColor.rgb
        vec3 matAmbient = vec3(0.2);
        vec3 matDiffuse = inColor.rgb;
        vec3 acc = matAmbient * ubo.sceneAmbient.rgb;

        for (int i = 0; i < 8; ++i) {
            if (ubo.lights[i].attenEnabled.w < 0.5) continue;

            vec3 L;
            float atten = 1.0;
            if (ubo.lights[i].pos.w == 0.0) {
                float lLen = length(ubo.lights[i].pos.xyz);
                L = (lLen > 1e-6) ? (ubo.lights[i].pos.xyz / lLen) : vec3(0.0, 0.0, 1.0);
            } else {
                vec3 d = ubo.lights[i].pos.xyz - inEyePos;
                float dist = length(d);
                L = (dist > 1e-6) ? (d / dist) : vec3(0.0, 0.0, 1.0);
                vec3 a = ubo.lights[i].attenEnabled.xyz;
                atten = 1.0 / max(a.x + a.y * dist + a.z * dist * dist, 1e-6);
            }

            float ndotl = max(dot(N, L), 0.0);
            acc += atten * (ubo.lights[i].ambient.rgb * matAmbient +
                            ubo.lights[i].diffuse.rgb * matDiffuse * ndotl);
        }

        col = vec4(clamp(acc, 0.0, 1.0), inColor.a);
    }

    if ((inFlags & 0x08u) != 0u) {
        float mask = texture(uTex, inUV).a;
        if (mask < 0.05) discard;
        col = vec4(inColor.rgb, inColor.a * mask);
    } else if ((inFlags & 0x02u) != 0u) {
        vec4 tex = texture(uTex, inUV);
        int envMode = int(ubo.alphaParams.z + 0.5);
        if (envMode == 0x1E01) {          // GL_REPLACE
            col = tex;
        } else if (envMode == 0x2101) {   // GL_DECAL
            col = vec4(mix(col.rgb, tex.rgb, tex.a), col.a);
        } else {                          // GL_MODULATE (0x2100)
            col = col * tex;
        }
    }

    if ((inFlags & 0x04u) != 0u) {
        if (!passAlphaTest(col.a, ubo.alphaParams.x, int(ubo.alphaParams.y + 0.5))) {
            discard;
        }
    }

    fragColor = col;
}
