#version 450

layout(set = 0, binding = 0) uniform sampler2D uSsaoRaw;
layout(set = 0, binding = 1) uniform sampler2D uDepth;

layout(push_constant) uniform SsaoBlurPush {
    vec4 texelAndVp; // xy = invTexSize (1/w, 1/h), zw = unused
} pc;

layout(location = 0) out vec4 fragColor;

void main() {
    vec2 texel = pc.texelAndVp.xy;
    vec2 uv    = gl_FragCoord.xy * texel;
    float dC   = texture(uDepth, uv).r;

    // Sky / background -> untouched
    if (dC <= 1e-6) {
        fragColor = vec4(1.0);
        return;
    }

    // 5x5 edge-preserving bilateral Gaussian blur (completely removes IGN dither noise
    // while keeping crisp edges at character silhouettes and geometry boundaries!)
    const float kWeights[3] = float[](1.0, 0.72, 0.32);
    // Relative depth tolerance in Reversed-Z (scales automatically with distance!)
    float depthThresh = max(dC * 0.08, 1e-5);

    float sumAo = 0.0;
    float sumW  = 0.0;

    for (int dy = -2; dy <= 2; ++dy) {
        float wy = kWeights[abs(dy)];
        for (int dx = -2; dx <= 2; ++dx) {
            float wx  = kWeights[abs(dx)];
            vec2  sUV = uv + vec2(float(dx), float(dy)) * texel;
            float sD  = texture(uDepth, sUV).r;
            if (sD <= 1e-6) continue;

            float dd = abs(sD - dC) / depthThresh;
            float wd = exp(-dd * dd);
            float w  = wx * wy * wd;

            sumAo += texture(uSsaoRaw, sUV).r * w;
            sumW  += w;
        }
    }

    float ao = (sumW > 1e-5) ? (sumAo / sumW) : texture(uSsaoRaw, uv).r;
    fragColor = vec4(ao, ao, ao, 1.0);
}
