#version 430 core

layout(location = 0) in vec2 fragUv;
layout(location = 1) in vec4 fragColor;

uniform sampler2D diffuseMap;
// The PS2 BLIP packet is replayed as two complementary alpha-test passes:
// solid texels write Z first, then translucent fringe texels blend without Z.
uniform int alphaPass;
#ifdef CANE_MULTIPLAYER
uniform vec4 auraColor;
#endif

layout(location = 0) out vec4 outColor;

void main()
{
    vec4 texel = texture(diffuseMap, fragUv);
    float alpha = texel.a * fragColor.a;

    if (alpha <= 0.001)
        discard;

    const float alphaRef = 128.0 / 255.0;
    if (alphaPass == 1 && alpha < alphaRef)
        discard;
    if (alphaPass == 2 && alpha >= alphaRef)
        discard;

    // DrawSw uses SRC_ALPHA, ONE for the BLIP pass, so RGB remains straight
    // rather than premultiplied.
    outColor = vec4(texel.rgb * fragColor.rgb, alpha);
#ifdef CANE_MULTIPLAYER
    if (auraColor.a > 0.0)
    {
        // Keep the authored intensity, neutral sparkle core and transparency.
        float neutral = min(outColor.r, min(outColor.g, outColor.b));
        float brightness = max(outColor.r, max(outColor.g, outColor.b));
        outColor.rgb = vec3(neutral) + (brightness - neutral) * auraColor.rgb;
    }
#endif
}
