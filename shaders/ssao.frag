#version 450

layout(set = 0, binding = 0) uniform sampler2D uDepth;
layout(set = 0, binding = 1) uniform sampler2D uShadowMap;
layout(set = 0, binding = 2) uniform SsaoUBO {
    mat4 invProj;       // Exact inverse of Vulkan Reversed-Z projection matrix
    mat4 viewToLight;   // Camera view-space -> Overhead shadow map clip space (xy in [-1,1], z in [0,1])
    vec4 vpRect;        // xy = viewport top-left px, zw = inv viewport size (1/vw, 1/vh)
    vec4 params;        // xy = inv depth texture size, z = AO world radius, w = AO intensity (0 = off)
    vec4 shadowParams;  // xyz = view-space light dir (normalized), w = shadow strength (0 = off)
} ubo;

layout(location = 0) out vec4 fragColor;

vec3 reconstructViewPos(vec2 texUV, float depth) {
    vec2 fragPx = texUV / ubo.params.xy;
    vec2 vpUV   = (fragPx - ubo.vpRect.xy) * ubo.vpRect.zw;
    vec4 ndc    = vec4(vpUV.x * 2.0 - 1.0, 1.0 - vpUV.y * 2.0, depth, 1.0);
    vec4 v      = ubo.invProj * ndc;
    return v.xyz / v.w;
}

// Interleaved Gradient Noise (Jorge Jimenez) — high-frequency blue-noise-like rotation
float ign(vec2 p) {
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

void main() {
    vec2 texel = ubo.params.xy;
    vec2 uv    = gl_FragCoord.xy * texel;
    float dC   = texture(uDepth, uv).r;

    // Sky / background in Reversed-Z is depth == 0.0 -> no occlusion/shadow
    if (dC <= 1e-6) {
        fragColor = vec4(1.0);
        return;
    }

    vec3 P = reconstructViewPos(uv, dC);

    // Edge-preserving view-space normal reconstruction
    float dL = texture(uDepth, uv - vec2(texel.x, 0.0)).r;
    float dR = texture(uDepth, uv + vec2(texel.x, 0.0)).r;
    float dU = texture(uDepth, uv - vec2(0.0, texel.y)).r;
    float dD = texture(uDepth, uv + vec2(0.0, texel.y)).r;

    vec3 dPdx;
    if (abs(dR - dC) < abs(dL - dC) && dR > 1e-6) {
        dPdx = reconstructViewPos(uv + vec2(texel.x, 0.0), dR) - P;
    } else if (dL > 1e-6) {
        dPdx = P - reconstructViewPos(uv - vec2(texel.x, 0.0), dL);
    } else {
        dPdx = vec3(1.0, 0.0, 0.0);
    }

    vec3 dPdy;
    if (abs(dU - dC) < abs(dD - dC) && dU > 1e-6) {
        dPdy = reconstructViewPos(uv - vec2(0.0, texel.y), dU) - P;
    } else if (dD > 1e-6) {
        dPdy = P - reconstructViewPos(uv + vec2(0.0, texel.y), dD);
    } else {
        dPdy = vec3(0.0, 1.0, 0.0);
    }

    vec3 N = cross(dPdx, dPdy);
    float nLen = length(N);
    if (nLen < 1e-7) {
        fragColor = vec4(1.0);
        return;
    }
    N /= nLen;
    vec3 V = normalize(-P);
    if (dot(N, V) < 0.0) {
        N = -N;
    }

    vec2 vpMinUV = (ubo.vpRect.xy + vec2(1.0)) * texel;
    vec2 vpMaxUV = (ubo.vpRect.xy + (vec2(1.0) / ubo.vpRect.zw) - vec2(1.0)) * texel;
    float noise  = ign(gl_FragCoord.xy);

    // 1. Screen-Space Ambient Occlusion (SSAO)
    float ao = 1.0;
    float aoIntensity = ubo.params.w;
    if (aoIntensity > 0.001) {
        float worldRadius = ubo.params.z;
        float pxPerMeter  = 1.0 / max(length(dPdx), 1e-4);
        float screenRadPx = clamp(worldRadius * pxPerMeter, 4.0, 56.0);
        vec2  radUV       = screenRadPx * texel;

        const int   kSamples = 16;
        const float kGolden  = 2.39996323;
        float baseAngle      = noise * 6.2831853;
        float invR2          = 1.0 / (worldRadius * worldRadius);
        float bias           = 0.045;

        float occ = 0.0;
        for (int i = 0; i < kSamples; ++i) {
            float t     = (float(i) + 0.5) / float(kSamples);
            float r     = sqrt(t);
            float theta = float(i) * kGolden + baseAngle;
            vec2  off   = vec2(cos(theta), sin(theta)) * (r * radUV);
            vec2  sUV   = clamp(uv + off, vpMinUV, vpMaxUV);

            float sD = texture(uDepth, sUV).r;
            if (sD <= 1e-6) continue;

            vec3  S    = reconstructViewPos(sUV, sD);
            vec3  diff = S - P;
            float d2   = dot(diff, diff);
            if (d2 < 1e-6) continue;

            float dist    = sqrt(d2);
            float invD    = 1.0 / dist;
            float ndotv   = dot(N, diff * invD);
            float nearFade   = smoothstep(0.02, 0.17, dist);
            float localBias  = mix(0.15, bias, nearFade);
            float nearWeight = mix(0.42, 1.0, nearFade);
            float falloff    = max(0.0, 1.0 - d2 * invR2);
            occ += max(0.0, ndotv - localBias) * falloff * sqrt(falloff) * nearWeight;
        }
        float dark = clamp((occ / float(kSamples)) * aoIntensity * 3.6, 0.0, 0.78);
        ao = 1.0 - dark;
    }

    // 2. Real Overhead Shadow Map (2048x2048 depth map + 9-tap rotated soft PCF)
    float shadow = 1.0;
    float shadowStrength = ubo.shadowParams.w;
    if (shadowStrength > 0.001) {
        vec3 L = ubo.shadowParams.xyz;
        float ndotl = dot(N, L);
        if (ndotl > 0.08) {
            // Slight normal offset prevents self-shadowing acne cleanly
            vec4 sc = ubo.viewToLight * vec4(P + N * 0.025, 1.0);
            vec2 shUV = sc.xy * 0.5 + 0.5;
            float curZ = sc.z;

            if (shUV.x > 0.01 && shUV.x < 0.99 && shUV.y > 0.01 && shUV.y < 0.99 &&
                curZ > 0.005 && curZ < 0.995) {
                // Smooth fade near edges of the 16m x 16m shadow box
                vec2 edgeDist = min(shUV, 1.0 - shUV);
                float boxFade = smoothstep(0.01, 0.08, min(edgeDist.x, edgeDist.y));

                float rot = noise * 6.2831853;
                float cR = cos(rot), sR = sin(rot);
                const float kShadowTexel = 1.0 / 4096.0;
                const float kPcfRadius = 2.4 * kShadowTexel;
                const vec2 poisson[9] = vec2[9](
                    vec2( 0.000,  0.000),
                    vec2( 0.520,  0.180), vec2(-0.480,  0.290),
                    vec2( 0.140, -0.560), vec2(-0.220, -0.490),
                    vec2( 0.880, -0.310), vec2(-0.840, -0.250),
                    vec2( 0.340,  0.860), vec2(-0.360,  0.820)
                );

                float bias = 0.0022 + (1.0 - ndotl) * 0.0035;
                float litSum = 0.0;
                for (int i = 0; i < 9; ++i) {
                    vec2 p = poisson[i];
                    vec2 rp = vec2(p.x * cR - p.y * sR, p.x * sR + p.y * cR);
                    float mapZ = texture(uShadowMap, shUV + rp * kPcfRadius).r;
                    litSum += (curZ - bias <= mapZ) ? 1.0 : 0.0;
                }
                float shadowFactor = (1.0 - litSum / 9.0) * boxFade;
                float surfaceMask  = smoothstep(0.08, 0.35, ndotl);
                shadow = 1.0 - shadowFactor * shadowStrength * surfaceMask;
            }
        }
    }

    float combined = ao * shadow;
    fragColor = vec4(combined, combined, combined, 1.0);
}
