#pragma once

#define SHADOW_FORCE_LAST_CASCADE

#include <Shaders/Common/GlobalConstants.h>
#include <Shaders/Materials/MaterialInterpolator.h>
#include <Shaders/Particles/ParticleSystemConstants.h>
#include <Shaders/Particles/ParticleLookConstants.h>
#if SHADING_QUALITY == SHADING_QUALITY_NORMAL
// In the forward passes particles take their sky ambient from the GI volume (Lighting.h, LightingSkyAmbient). Masked and
// opaque particles with surface lighting receive the screen GI in the forward pass (DefaultQuadParticle.plShader), so
// they take it only where the pass binds none.
#  ifdef RENDER_PASS
#    if RENDER_PASS == RENDER_PASS_FORWARD || RENDER_PASS == RENDER_PASS_EDITOR
#      define LIGHTING_SKY_FROM_GI_VOLUME true
#      ifdef PARTICLE_LIGHTING_MODE
#        ifdef PARTICLE_RENDER_MODE
#          if RENDER_PASS == RENDER_PASS_FORWARD && PARTICLE_LIGHTING_MODE == PARTICLE_LIGHTING_MODE_SURFACE && (PARTICLE_RENDER_MODE == PARTICLE_RENDER_MODE_MASKED || PARTICLE_RENDER_MODE == PARTICLE_RENDER_MODE_OPAQUE)
#            undef LIGHTING_SKY_FROM_GI_VOLUME
#            define LIGHTING_SKY_FROM_GI_VOLUME (GIForwardEnabled == 0u)
#          endif
#        endif
#      endif
#    endif
#  endif
#  include <Shaders/Common/Lighting.h>
#elif SHADING_QUALITY == SHADING_QUALITY_SIMPLIFIED
#  include <Shaders/Common/LightingSimplified.h>
#elif SHADING_QUALITY == SHADING_QUALITY_MOBILE
#  include <Shaders/Common/LightingMobile.h>
#else
#  error "Unknown shading quality configuration."
#endif

static float2 QuadPosOffsets[6] =
  {
    float2(0.0, 0.0),
    float2(1.0, 0.0),
    float2(1.0, 1.0),
    float2(0.0, 0.0),
    float2(1.0, 1.0),
    float2(0.0, 1.0),
  };

static float2 QuadTexCoordsBillboard[6] =
  {
    float2(1.0, 0.0),
    float2(1.0, 1.0),
    float2(0.0, 1.0),
    float2(1.0, 0.0),
    float2(0.0, 1.0),
    float2(0.0, 0.0),
  };

static float2 QuadTexCoordsAxisAligned[6] =
  {
    float2(0.0, 1.0),
    float2(1.0, 1.0),
    float2(1.0, 0.0),
    float2(0.0, 1.0),
    float2(1.0, 0.0),
    float2(0.0, 0.0),
  };

uint CalcQuadParticleDataIndex(uint VertexID)
{
  return VertexID / 6;
}

uint CalcQuadParticleVertexIndex(uint VertexID)
{
  return VertexID % 6;
}

struct Quad
{
  float4 worldPosition;
  float4 screenPosition;
  float3 normal;
};

Quad CalcQuadOutputPositionWithTangents(uint vertexIndex, float3 inPosition, float3 inTangentX, float3 inTangentZ, float inSize)
{
  float3 offsetRight = inTangentX * ((QuadPosOffsets[vertexIndex].x - 0.5) * inSize);
  float3 offsetUp = inTangentZ * ((QuadPosOffsets[vertexIndex].y - 0.5) * -inSize);

  Quad quad;
  quad.worldPosition = mul(ObjectToWorldMatrix, float4(inPosition + offsetRight + offsetUp, 1));
  quad.screenPosition = mul(GetWorldToScreenMatrix(), quad.worldPosition);

  float3 centerNormal = normalize(mul((float3x3)ObjectToWorldMatrix, cross(inTangentZ, inTangentX)));
  float3 cornerNormal = normalize(quad.worldPosition.xyz - inPosition);
  quad.normal = normalize(lerp(centerNormal, cornerNormal, NormalCurvature));

  return quad;
}

// Per-particle emissive multiplier packed into the base data's Variation (see ParticleLookConstants.h).
float UnpackParticleEmissive(uint uiVariation)
{
  if ((LookFlags & PARTICLE_LOOK_FLAG_PER_PARTICLE_EMISSIVE) == 0 || (uiVariation & PARTICLE_VARIATION_EMISSIVE_BIT) == 0)
    return 1.0;

  return f16tof32(uiVariation >> 16);
}

Quad CalcQuadOutputPositionWithAlignedAxis(uint vertexIndex, float3 inPosition, float3 inTangentX, float3 inTangentZ, float inSize)
{
  float stretch = -inTangentZ.x;

  // the width multiplier of a per-axis size; 0 (the GPU simulation's value) means none
  float widthScale = inTangentZ.y > 0.0 ? inTangentZ.y : 1.0;

  float3 inTangentXws = mul((float3x3)ObjectToWorldMatrix, inTangentX);

  // a zero axis, or one pointing along the view, has no defined width direction: fall back to the camera's
  float axisLength = length(inTangentXws);
  float3 axisDir = axisLength > 1.0e-8 ? inTangentXws / axisLength : GetCameraDirUp();

  float3 ortho = cross(axisDir, GetCameraDirForwards());
  float orthoLength = length(ortho);
  float3 orthoDir = orthoLength > 1.0e-4 ? ortho / orthoLength : GetCameraDirRight();

  float3 offsetRight = orthoDir * ((QuadPosOffsets[vertexIndex].x - 0.5) * inSize * widthScale);
  float3 offsetUp = axisDir * (QuadPosOffsets[vertexIndex].y * inSize * -stretch);

  Quad quad;
  quad.worldPosition = mul(ObjectToWorldMatrix, float4(inPosition, 1));
  quad.worldPosition.xyz += offsetRight + offsetUp;
  quad.screenPosition = mul(GetWorldToScreenMatrix(), quad.worldPosition);

  float3 centerNormal = cross(axisDir, orthoDir);
  float3 cornerNormal = normalize(offsetRight);
  quad.normal = normalize(lerp(centerNormal, cornerNormal, NormalCurvature));

  return quad;
}

Quad CalcQuadOutputPositionAsBillboard(uint vertexIndex, float3 inPosition, float rotationOffset, float rotationSpeed, float inSize, float2 inAxisScale)
{
  float2 angles;
  sincos(rotationOffset + rotationSpeed * TotalEffectLifeTime, angles.x, angles.y);
  float2x2 rotation = {angles.x, -angles.y, angles.y, angles.x};

  // the per-axis scale stretches the quad in its OWN (pre-rotation) space, so a stretched
  // spark keeps its elongation axis while spinning
  float2 quadCorners = mul(rotation, (QuadPosOffsets[vertexIndex] - 0.5) * inAxisScale);

  float3 offsetRight = GetCameraDirRight() * (quadCorners.x * inSize);
  float3 offsetUp = GetCameraDirUp() * (quadCorners.y * -inSize);

  Quad quad;
  quad.worldPosition = mul(ObjectToWorldMatrix, float4(inPosition, 1)) + float4(offsetRight + offsetUp, 0);
  quad.screenPosition = mul(GetWorldToScreenMatrix(), quad.worldPosition);

  float3 cornerNormal = normalize(quad.worldPosition.xyz - inPosition);
  quad.normal = normalize(lerp(-GetCameraDirForwards(), cornerNormal, NormalCurvature));

  return quad;
}

float4 ComputeTextureAtlasRect(uint numVarsX, uint numVarsY, float varLerp, float4 texCoordOffsetAndSize)
{
  if (numVarsX > 1 || numVarsY > 1)
  {
    uint numVars = numVarsX * numVarsY;
    uint idxVar = (uint)(numVars * varLerp);
    uint varY = idxVar / numVarsX;
    uint varX = (idxVar - (varY * numVarsX));
    texCoordOffsetAndSize.zw = texCoordOffsetAndSize.zw / float2(numVarsX, numVarsY);
    texCoordOffsetAndSize.xy = texCoordOffsetAndSize.xy + texCoordOffsetAndSize.zw * float2(varX, varY);
  }

  return texCoordOffsetAndSize;
}

float4 ComputeAtlasRectRandomAnimated(uint numVarsX, uint numVarsY, float varLerp, uint numAnimsX, uint numAnimsY, float animLerp)
{
  float4 texCoordOffsetAndSize = float4(0, 0, 1, 1);

  texCoordOffsetAndSize = ComputeTextureAtlasRect(numVarsX, numVarsY, varLerp, texCoordOffsetAndSize);
  texCoordOffsetAndSize = ComputeTextureAtlasRect(numAnimsX, numAnimsY, animLerp, texCoordOffsetAndSize);

  return texCoordOffsetAndSize;
}

float2 ComputeAtlasTexCoordRandomAnimated(float2 baseTexCoord, uint numVarsX, uint numVarsY, float varLerp, uint numAnimsX, uint numAnimsY, float animLerp)
{
  float4 texCoordOffsetAndSize = ComputeAtlasRectRandomAnimated(numVarsX, numVarsY, varLerp, numAnimsX, numAnimsY, animLerp);

  return texCoordOffsetAndSize.xy + baseTexCoord * texCoordOffsetAndSize.zw;
}

// Pixel coordinates and linear depth (what a pixel shader's SV_Position.xyw holds) of a clip-space position.
float3 ClipToPixelPosition(float4 clipPosition)
{
  float2 normalizedScreenPos = (clipPosition.xy / clipPosition.w) * float2(0.5, -0.5) + 0.5;
  return float3(normalizedScreenPos * ViewportSize.xy, clipPosition.w);
}

// Six-way lighting needs the key light separately from the summed irradiance: the baked response
// maps are indexed by a direction, so they can only be driven by one light. The brightest
// shadowed contributor wins; everything else folds into the ambient term.
// pixelPosition is in pixels with linear depth in z: the light clusters are looked up with it.
float3 CalculateParticleLightingAtPixel(float3 pixelPosition, float3 worldPosition, float3 worldNormal, out float3 dominantLightDir, out float3 dominantLightColor)
{
  dominantLightDir = float3(0, 0, 1);
  dominantLightColor = 0.0f;
  float dominantWeight = 0.0f;

  float3 totalLight = 0.0f;
  float3 indirectLightModulation = 1.0f;

#if SHADING_QUALITY == SHADING_QUALITY_NORMAL
  plPerClusterData clusterData = GetClusterData(pixelPosition);

  float3 viewVector = normalize(GetCameraPosition() - worldPosition);

  uint firstItemIndex = clusterData.offset;
  uint lastItemIndex = firstItemIndex + GET_LIGHT_INDEX(clusterData.counts);

  [loop] for (uint i = firstItemIndex; i < lastItemIndex; ++i)
  {
    uint lightIndex = clusterItemBuffer[i];

    plPerLightData lightData = perLightDataBuffer[lightIndex];
    uint type = (lightData.colorAndType >> 24) & 0xFF;

    [branch] if (type != LIGHT_TYPE_FILL_ADDITIVE && type != LIGHT_TYPE_FILL_MODULATE_INDIRECT)
    {
      float3 lightVector;
      float attenuation = 1.0;
      float distanceToLight = 1.0;
      float NdotL = EvaluateLightAtPoint(worldPosition, worldNormal, lightData, type, lightVector, attenuation, distanceToLight);
      attenuation *= saturate(lerp(1, NdotL, LightDirectionality));

      [branch] if (attenuation > 0.0f)
      {
        float3 debugColor = 1.0f;
        float shadowTerm = 1.0;
        float subsurfaceShadow = 1.0;

        [branch] if (lightData.shadowDataOffsetAndFadeOut != 0)
        {
          // Zero normal effectively disables normal offset bias. Since our particles may have curved normals the
          // normal offset bias can create weird artifacts and we don't need this bias on particles as they can't have self-shadow issues.
          // Our usual noise also doesn't make sense with vertex lighting so we use a fixed shadow filter kernel rotation here.
          float3 vertexNormal = float3(0, 0, 0);
          float noise = 0.0;
          float2x2 fixedRotation = {1, 0, 0, 1};
          float extraPenumbraScale = 4.0;

          float particleThickness = 0.0;
          shadowTerm = CalculateShadowTerm(worldPosition, vertexNormal, lightVector, distanceToLight, type,
            lightData.shadowDataOffsetAndFadeOut, noise, fixedRotation, extraPenumbraScale, subsurfaceShadow, debugColor);
        }

        attenuation *= GetIntensity(lightData);
        float3 lightColor = RGB8ToFloat3(lightData.colorAndType);

        float3 contribution = lightColor * (attenuation * shadowTerm);
        totalLight += contribution;

        float weight = dot(contribution, float3(0.2126, 0.7152, 0.0722));
        if (weight > dominantWeight)
        {
          dominantWeight = weight;
          dominantLightDir = lightVector;
          dominantLightColor = contribution;
        }
      }
    }
    else // Fill Light
    {
      EvaluateFillLight(worldPosition, worldNormal, 1.0, LightDirectionality, lightData, type, totalLight, indirectLightModulation);
    }
  }

  // normalize brdf
  totalLight *= (1.0f / PI);
#elif SHADING_QUALITY == SHADING_QUALITY_MOBILE
  totalLight = CalculateMobileParticleDirectLight(worldPosition, worldNormal, LightDirectionality, dominantLightDir, dominantLightColor);

  // normalize brdf
  totalLight *= (1.0f / PI);
#endif

  // sky light in ambient cube basis, from the GI volume where Lighting.h takes it from there
#if SHADING_QUALITY == SHADING_QUALITY_NORMAL
  float3 skyLight = LightingSkyAmbient(worldPosition, worldNormal, EvaluateAmbientCube(SkyIrradianceTexture, SkyIrradianceIndex, worldNormal).rgb) * indirectLightModulation;
#else
  float3 skyLight = EvaluateAmbientCube(SkyIrradianceTexture, SkyIrradianceIndex, worldNormal).rgb * indirectLightModulation;
#endif
  totalLight += skyLight;

  return totalLight;
}

// For vertex shaders: screenPosition is the clip-space position.
float3 CalculateParticleLightingEx(float4 screenPosition, float3 worldPosition, float3 worldNormal, out float3 dominantLightDir, out float3 dominantLightColor)
{
  return CalculateParticleLightingAtPixel(ClipToPixelPosition(screenPosition), worldPosition, worldNormal, dominantLightDir, dominantLightColor);
}

// For vertex shaders: screenPosition is the clip-space position.
float3 CalculateParticleLighting(float4 screenPosition, float3 worldPosition, float3 worldNormal)
{
  float3 unusedDir;
  float3 unusedColor;
  return CalculateParticleLightingEx(screenPosition, worldPosition, worldNormal, unusedDir, unusedColor);
}

// For pixel shaders: pixelPosition is SV_Position.xyw.
float3 CalculateParticleLightingPS(float3 pixelPosition, float3 worldPosition, float3 worldNormal)
{
  float3 unusedDir;
  float3 unusedColor;
  return CalculateParticleLightingAtPixel(pixelPosition, worldPosition, worldNormal, unusedDir, unusedColor);
}

