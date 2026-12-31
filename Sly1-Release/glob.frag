#version 430 core
// NOKILL (the Switch): no alpha test, so depth and stencil tests run before shading.
#ifdef NOKILL
layout(early_fragment_tests) in;
#endif
#define RKO_OneWay   0
#define RKO_ThreeWay 1

#define FOG_NONE 0
#define FOG_PS2  1
#define FOG_PS3  2
#define FOG_MAP  3   // a converted map's, by the depth of each pixel

#ifdef CANE_MULTIPLAYER
#define MAX_OBJECT_SHADOWS 32   // (a party standing on one floor piece)
#else
#define MAX_OBJECT_SHADOWS 12
#endif

uniform sampler2D ambientMap;
uniform sampler2D diffuseMap;
uniform sampler2D saturateMap;
uniform sampler2DArray shadowTextureArray;

struct SWP
{
    float uShadow;
    float uMidtone;
    int   fogType;
    float fogNear;
    float fogFar;
    float fogMax;
    vec4  fogColor;
};
uniform SWP swp;

struct SHADOW
{
    mat4  matWorldToUv;
    mat4  matClipToUv;
    vec4  rgba;
    float wMin;
    float wMax;
    float gReserved;
    float wFadeMin;
    int   textureSlot;
    int   clampS;
    int   clampT;
    int   padTexture2;
    vec4  posEffect;
    float sRadiusEffect;
    int   fDynamic;
    int   shdk;
    int   _pad1;
    vec4  normalCast;
};

struct MATERIAL
{
    float ambient;
    vec4  midtone;
    vec4  light;
};

// The RO fields this stage reads, passed flat from the vertex shader.
struct ROFRAG
{
    float uAlpha;
    float darken;
};
ROFRAG op;

layout(std430, binding = 4) readonly buffer SHADOWBLK
{
    int numLevelShadows;
    int padShadowBlk[3];
    SHADOW shadows[];
};

uniform float alphaCutOff;
// 0.5 / size of shadowTextureArray.
uniform vec2  shadowHalfTexel;

int   fAlphaTest;
int   rko;
vec4  projectedVolumeColor;
int   projectedVolumeFinalPass;

layout(location = 0) in vec4 worldPos;
layout(location = 1) in vec3 worldNormal;
layout(location = 2) in vec4 vertexColor;
layout(location = 3) in vec2 texcoord;

layout(location = 4)  in MATERIAL material; // locations 4-6, one per member
layout(location = 7)  flat in vec4  vProjectedVolumeColor;
layout(location = 8)  flat in vec2  vDarkenAlpha;
layout(location = 9)  flat in ivec4 vDrawFlags;
layout(location = 10) flat in uvec4 vShadowList;
layout(location = 11) in float fogIntensity;
#ifdef CANE_MULTIPLAYER
layout(location = 12) flat in vec4 vOutfitColor;
layout(location = 13) flat in uvec4 vShadowListMore;
#endif

layout(location = 0) out vec4 FragColor;

void AlphaTest();
void DrawOneWay();
void DrawThreeWay();
bool ShadowIntersectsSphere(vec3 objectCenter, float objectRadius, vec3 shadowCenter, float shadowRadius);
vec3 ApplyProjectedShadow(SHADOW shadow);
float SampleShadowTexture(SHADOW shadow, vec2 uv);
void ApplyFog();
#ifdef CANE_MULTIPLAYER
// The personal outfit's colour on the blue pigment (vOutfitColor.a: 1 Sly's cloth, 2 the van's paint).
float ClothMask(vec3 pigment)
{
    if (vOutfitColor.a < 0.5)
        return 0.0;
    float blue = pigment.b - max(pigment.r, pigment.g);
    // Van paint is the bright, strongly blue texels only: the darker gang
    // emblem, the pale cyan glass and every neutral/warm decal stay authored.
    if (vOutfitColor.a > 1.5)
        return smoothstep(0.24, 0.32, blue) * smoothstep(0.80, 0.90, pigment.b);
    return smoothstep(0.06, 0.18, blue);
}

vec3 DyeCloth(vec3 pigment, float mask)
{
    float neutral = min(pigment.r, min(pigment.g, pigment.b));
    // The van's pastel paint keeps half its white: full strength washes out.
    if (vOutfitColor.a > 1.5)
        neutral *= 0.5;
    float brightness = max(pigment.r, max(pigment.g, pigment.b));
    return mix(pigment, vec3(neutral) + (brightness - neutral) * vOutfitColor.rgb, mask);
}
#endif
int ShadowListIndex(int i);

int AvailableShadowCount()
{
    return min(max(numLevelShadows, 0), shadows.length());
}

void main()
{
    op.darken = vDarkenAlpha.x;
    op.uAlpha = vDarkenAlpha.y;
    rko = vDrawFlags.x;
    fAlphaTest = vDrawFlags.y;
    projectedVolumeFinalPass = vDrawFlags.z;
    projectedVolumeColor = vProjectedVolumeColor;

#ifndef NOKILL
    if (fAlphaTest == 1)
        AlphaTest();
#endif

    FragColor = vec4(0.0);

    switch (rko)
    {
        case RKO_OneWay:
        DrawOneWay();
        break;

        case RKO_ThreeWay:
        DrawThreeWay();
        break;
    }

    if (swp.fogType != FOG_NONE)
        ApplyFog();
}

void AlphaTest()
{
    vec4  diffuse = texture(diffuseMap, texcoord);
    float alphaIn = diffuse.a * vertexColor.a;

    if (alphaIn < alphaCutOff)
        discard;
}

void DrawOneWay()
{
    vec4 diffuseTex = texture(diffuseMap, texcoord);

    if (projectedVolumeFinalPass == 1)
    {
        FragColor = vec4(projectedVolumeColor.rgb * op.darken,
                         clamp(projectedVolumeColor.a * op.uAlpha, 0.0, 1.0));
        return;
    }

    // The middle projected-volume packet has no constant RGBA payload. Its
    // source color and alpha are the VU-generated per-vertex values only.
    // rgbaVolume belongs exclusively to the final untextured packet.
    if (projectedVolumeFinalPass == 2)
    {
        FragColor = vec4(vertexColor.rgb * diffuseTex.rgb * op.darken,
                         clamp(vertexColor.a * diffuseTex.a * op.uAlpha, 0.0, 1.0));
        return;
    }

#ifdef CANE_MULTIPLAYER
    // A converted map's light, a picture of its own (SUBGLOB::glLightMap); never with the game's own data.
    if (projectedVolumeFinalPass == 3)
        FragColor.rgb = (texture(ambientMap, vertexColor.rg).rgb * diffuseTex.rgb) * projectedVolumeColor.rgb * op.darken;
    else if (projectedVolumeFinalPass == 4 || projectedVolumeFinalPass == 5)
    {
        // Its alpha is how much of it shines by itself (SUBGLOB::fAlphaGlows), without and with such a picture.
        vec3 light = projectedVolumeFinalPass == 5
            ? mix(texture(ambientMap, vertexColor.rg).rgb, vec3(projectedVolumeColor.a), diffuseTex.a) * projectedVolumeColor.rgb
            : mix(vertexColor.rgb, projectedVolumeColor.rgb, diffuseTex.a);
        FragColor.rgb = light * diffuseTex.rgb * op.darken;
        diffuseTex.a = 1.0;
        projectedVolumeColor.a = 1.0;
    }
    else
#endif
    FragColor.rgb = (vertexColor.rgb * diffuseTex.rgb) * projectedVolumeColor.rgb * op.darken;

    float alpha = diffuseTex.a * vertexColor.a * projectedVolumeColor.a;

    if (alpha > 0.9)
    {
        for (int i = 0; i < vDrawFlags.w; ++i)
        {
            int idx = ShadowListIndex(i);
            FragColor.rgb *= ApplyProjectedShadow(shadows[idx]);
        }
    }

    FragColor.a = clamp(alpha * op.uAlpha, 0.0, 1.0);
}

void DrawThreeWay()
{
    vec4 ambientTex  = texture(ambientMap,  texcoord);
    vec4 diffuseTex  = texture(diffuseMap,  texcoord);
    vec4 saturateTex = texture(saturateMap, texcoord);

#ifdef CANE_MULTIPLAYER
    // Use the diffuse pigment mask for every lighting map, keeping shading,
    // neutral fur/face texels, alpha and the separate eye atlas intact.
    if (vOutfitColor.a > 0.5)
    {
        float mask = ClothMask(diffuseTex.rgb);
        ambientTex.rgb = DyeCloth(ambientTex.rgb, mask);
        diffuseTex.rgb = DyeCloth(diffuseTex.rgb, mask);
        saturateTex.rgb = DyeCloth(saturateTex.rgb, mask);
    }
#endif

    vec3  lit = ambientTex.rgb * material.ambient + diffuseTex.rgb * material.midtone.rgb + saturateTex.rgb * material.light.rgb;
    float alpha = clamp(vertexColor.a * diffuseTex.a, 0.0, 1.0);

    if (alpha > 0.9)
    {
        for (int i = 0; i < vDrawFlags.w; ++i)
        {
            int idx = ShadowListIndex(i);
            lit.rgb *= ApplyProjectedShadow(shadows[idx]);
        }
    }

    FragColor.rgb = lit * op.darken;
    FragColor.a = clamp(alpha * op.uAlpha, 0.0, 1.0);
}

int ShadowListIndex(int i)
{
#ifdef CANE_MULTIPLAYER
    if (i >= 16)
        return int((vShadowListMore[(i >> 2) - 4] >> ((i & 3) * 8)) & 0xFFu);
#endif
    return int((vShadowList[i >> 2] >> ((i & 3) * 8)) & 0xFFu);
}

bool ShadowIntersectsSphere(vec3 objectCenter, float objectRadius, vec3 shadowCenter, float shadowRadius)
{
    vec3  d = objectCenter - shadowCenter;
    float r = objectRadius + shadowRadius;

    return dot(d, d) <= r * r;
}

vec3 ApplyProjectedShadow(SHADOW shadow)
{
    vec4 proj = shadow.matWorldToUv * vec4(worldPos.xyz, 1.0);

    // A caster may disappear between shadow preparation and geometry drawing.
    // Never allow an invalid projection to contaminate the material color.
    if (any(isnan(proj)) || any(isinf(proj)))
        return vec3(1.0);

    vec4 rgba = clamp(shadow.rgba, 0.0, 1.0);

    float q = proj.w;
    float depth = proj.w;
    float oldDepth = depth;

    vec2 uvq = proj.xy;

    if (shadow.wMax < depth)
    {
        float dw = shadow.wMax - depth;
        float duv = dw * 0.5;

        uvq.x += duv;
        uvq.y += duv;
        depth += dw;
    }
    else if (depth < shadow.wMin)
    {
        float dw = shadow.wMin - depth;
        float duv = dw * 0.5;

        uvq.x += duv;
        uvq.y += duv;
        depth += dw;

        if (oldDepth < shadow.wFadeMin)
            rgba.a = 0.0;
    }

    if (isnan(depth) || isinf(depth) || abs(depth) < 0.00001)
        return vec3(1.0);

    vec2 uv = uvq / depth;

    if (any(isnan(uv)) || any(isinf(uv)))
        return vec3(1.0);
    
    float mask = SampleShadowTexture(shadow, uv);
    float As = mask * rgba.a;

    return (shadow.fDynamic == 1) ? vec3(1.0 - As) : vec3(1.0 + As);
}

float SampleShadowTexture(SHADOW shadow, vec2 uv)
{
    int layerCount = textureSize(shadowTextureArray, 0).z;
    if (shadow.textureSlot < 0 || shadow.textureSlot >= layerCount)
        return 0.0;

    // A dynamic layer is a single frame-local silhouette render target. It
    // must be transparent beyond that image; repeating it tiles the character
    // shadow over every surface touched by the projector.
    if (shadow.fDynamic != 0 &&
        (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0))
        return 0.0;

    // Bindless textures carried independent GL_REPEAT/GL_CLAMP_TO_EDGE state.
    // The array itself repeats. Clamp exceptional layers to texel centers so
    // linear filtering cannot wrap across the opposite edge.
    vec2 halfTexel = shadowHalfTexel;
    if (shadow.fDynamic != 0 || shadow.clampS != 0)
        uv.x = clamp(uv.x, halfTexel.x, 1.0 - halfTexel.x);
    if (shadow.fDynamic != 0 || shadow.clampT != 0)
        uv.y = clamp(uv.y, halfTexel.y, 1.0 - halfTexel.y);

#ifdef DEKO3D
    // Implicit derivatives are undefined in this loop; the layers have one level.
    return textureLod(shadowTextureArray, vec3(uv, float(shadow.textureSlot)), 0.0).a;
#else
    return texture(shadowTextureArray,
        vec3(uv, float(shadow.textureSlot))).a;
#endif
}

void ApplyFog()
{
#ifdef CANE_MULTIPLAYER
    if (swp.fogType == FOG_MAP)
    {
        float fog = clamp((abs(fogIntensity) - swp.fogNear) / max(swp.fogFar - swp.fogNear, 1.0), 0.0, 1.0) * swp.fogMax;
        // Light that is added gets lost in the fog instead of taking its colour.
        if (fogIntensity < 0.0)
            FragColor.a *= 1.0 - fog;
        else
            FragColor.rgb = mix(FragColor.rgb, swp.fogColor.rgb, fog);
        return;
    }
#endif
    FragColor.rgb = mix(FragColor.rgb, swp.fogColor.rgb, fogIntensity);
}
