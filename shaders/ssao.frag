#version 450

layout(set = 0, binding = 0) uniform sampler2D uDepth;

layout(push_constant) uniform SsaoPush {
    mat4 invProj;  // Exact inverse of Vulkan Reversed-Z projection matrix
    vec4 vpRect;   // xy = viewport top-left px, zw = inv viewport size (1/vw, 1/vh)
    vec4 params;   // xy = inv depth texture size (1/texW, 1/texH), z = world radius, w = intensity
} pc;

layout(location = 0) out vec4 fragColor;

vec3 reconstructViewPos(vec2 texUV, float depth) {
    vec2 fragPx = texUV / pc.params.xy;
    vec2 vpUV   = (fragPx - pc.vpRect.xy) * pc.vpRect.zw;
    vec4 ndc    = vec4(vpUV.x * 2.0 - 1.0, 1.0 - vpUV.y * 2.0, depth, 1.0);
    vec4 v      = pc.invProj * ndc;
    return v.xyz / v.w;
}

// Interleaved Gradient Noise (Jorge Jimenez) — high-frequency blue-noise-like rotation
float ign(vec2 p) {
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

void main() {
    vec2 texel = pc.params.xy;
    vec2 uv    = gl_FragCoord.xy * texel;
    float dC   = texture(uDepth, uv).r;

    // Sky / background in Reversed-Z is depth == 0.0 -> no occlusion
    if (dC <= 1e-6) {
        fragColor = vec4(1.0);
        return;
    }

    vec3 P = reconstructViewPos(uv, dC);

    // Edge-preserving view-space normal reconstruction (avoids silhouette halos!)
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
    // Ensure normal faces toward camera (+Z in OpenGL eye space)
    vec3 V = normalize(-P);
    if (dot(N, V) < 0.0) {
        N = -N;
    }

    // Project world-space radius to screen pixels (clamped for cache locality & clean look)
    float worldRadius = pc.params.z;
    float viewDist    = max(-P.z, 0.1);
    float pxPerMeter  = 1.0 / max(length(dPdx), 1e-4);
    float screenRadPx = clamp(worldRadius * pxPerMeter, 4.0, 56.0);
    vec2  radUV       = screenRadPx * texel;

    // Clamp sample coordinates strictly within the active viewport sub-rect
    vec2 vpMinUV = (pc.vpRect.xy + vec2(1.0)) * texel;
    vec2 vpMaxUV = (pc.vpRect.xy + (vec2(1.0) / pc.vpRect.zw) - vec2(1.0)) * texel;

    // 16-tap Golden-Angle Vogel spiral rotated per-pixel with IGN
    const int   kSamples = 16;
    const float kGolden  = 2.39996323;
    float baseAngle      = ign(gl_FragCoord.xy) * 6.2831853;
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
        // Soften tight <0.16m micro-crevices (character faces, necks, joints) while keeping
        // full rich AO on medium/large environment corners, walls, and floor contact shadows!
        float nearFade  = smoothstep(0.02, 0.17, dist);
        float localBias = mix(0.15, bias, nearFade);
        float nearWeight = mix(0.42, 1.0, nearFade);
        float falloff = max(0.0, 1.0 - d2 * invR2);
        occ += max(0.0, ndotv - localBias) * falloff * sqrt(falloff) * nearWeight;
    }

    float intensity = pc.params.w;
    float dark = clamp((occ / float(kSamples)) * intensity * 3.6, 0.0, 0.78);
    float ao   = 1.0 - dark;
    fragColor  = vec4(ao, ao, ao, 1.0);
}
