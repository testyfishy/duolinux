#version 450
layout(location = 0) in highp vec2 vUv;
layout(set = 0, binding = 0) uniform sampler2D uSrc;
layout(location = 0) out mediump vec4 outColor;

layout(push_constant) uniform Push {
    float strength;
    float invW;
    float invH;
} pc;

void main() {
    highp vec2 inv = vec2(pc.invW, pc.invH);
    mediump vec4 e4 = texture(uSrc, vUv);
    mediump vec3 e = e4.rgb;
    mediump vec3 b = texture(uSrc, vUv + vec2( 0.0, -inv.y)).rgb;
    mediump vec3 d = texture(uSrc, vUv + vec2(-inv.x,  0.0)).rgb;
    mediump vec3 f = texture(uSrc, vUv + vec2( inv.x,  0.0)).rgb;
    mediump vec3 h = texture(uSrc, vUv + vec2( 0.0,  inv.y)).rgb;

    mediump vec3 mn = min(min(min(b, d), min(f, h)), e);
    mediump vec3 mx = max(max(max(b, d), max(f, h)), e);

    mediump vec3 hitMin = mn / max(4.0 * mx, vec3(1e-4));
    mediump vec3 hitMax = (vec3(1.0) - mx) / min(4.0 * mn - vec3(4.0), vec3(-1e-4));
    mediump vec3 lobeRGB = max(-hitMin, hitMax);
    mediump float lobe = clamp(max(lobeRGB.r, max(lobeRGB.g, lobeRGB.b)), -0.1875, 0.0);

    mediump float strength = pc.strength;
    mediump float w = lobe * strength;
    mediump vec3 outC = (e + w * (b + d + f + h)) / (1.0 + 4.0 * w);
    outColor = vec4(clamp(outC, vec3(0.0), vec3(1.0)), e4.a);
}
