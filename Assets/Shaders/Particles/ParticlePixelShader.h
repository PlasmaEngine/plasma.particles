#include <Shaders/Particles/ParticleOITBegin.h>
#include <Shaders/Common/StandardMacros.h>
#include <Shaders/Particles/ParticleCommonPS.h>

void FillCustomGlobals();
float GetParticleOpacity();
float3 GetParticleColor();

// optional, for shaders that define the matching PARTICLE_HAS_* macro
float3 GetParticleEmissive();
float2 GetParticleDistortionOffset();
float3 GetParticleShadingNormal(); // valid after GetParticleColor
float GetParticleTextureAlpha();   // the texture's alpha without the particle colour's, which Masked erodes it by


#if PARTICLE_RENDER_MODE == PARTICLE_RENDER_MODE_NONE
struct TMP_PS_IN
{
  float4 Position : SV_Position;
  float2 TexCoord0 : TEXCOORD0;
  float4 Color0 : COLOR0;
  float FogAmount : FOG;
  float Life : TEXCOORD1;
  float Variation : TEXCOORD2;
};

struct PS_GLOBALS
{
  TMP_PS_IN Input;
};
static PS_GLOBALS G;

float4 main(TMP_PS_IN Input)
  : SV_Target
{
  G.Input = Input;
  FillCustomGlobals();
  return float4(PreExpose(GetParticleColor()), 1.0);
}

#else

struct PS_GLOBALS
{
  PS_IN Input;
};
static PS_GLOBALS G;

#  if PARTICLE_RENDER_MODE == PARTICLE_RENDER_MODE_MASKED || PARTICLE_RENDER_MODE == PARTICLE_RENDER_MODE_OPAQUE
// drawn with the opaque geometry: by the depth passes too, and into the forward pass's extra target
#    define PARTICLE_OPAQUE_OUTPUT
#  endif

#  if defined(PARTICLE_OPAQUE_OUTPUT) && (RENDER_PASS == RENDER_PASS_DEPTH_NORMAL || RENDER_PASS == RENDER_PASS_DEPTH_NORMAL_MATERIAL)
#    define PARTICLE_PREPASS_OUTPUT
#    include <Shaders/Common/GBufferEncoding.h>
#  endif

// ParticleOITEnd.h reads the forward colour out of this struct (GPU particle shaders return a float4 instead).
#  define PARTICLE_HAS_PS_OUT_STRUCT
struct PARTICLE_PS_OUT
{
#  if defined(PARTICLE_PREPASS_OUTPUT)
  // the same planes the thin prepass writes for materials (see plDepthOnlyPass)
  float4 NormalRoughness : SV_Target0;
#    if RENDER_PASS == RENDER_PASS_DEPTH_NORMAL_MATERIAL
  float4 BaseColor : SV_Target1;
#      ifdef GBUFFER_HAS_VELOCITY_TARGET
  float2 Velocity : SV_Target2;
#      endif
#    else
#      ifdef GBUFFER_HAS_VELOCITY_TARGET
  float2 Velocity : SV_Target1;
#      endif
#    endif
#  elif RENDER_PASS != RENDER_PASS_DEPTH_ONLY
  float4 Color : SV_Target0;
#    if defined(PARTICLE_OPAQUE_OUTPUT)
  float4 Subsurface : SV_Target1; // the forward opaque pass may bind the subsurface split; particles add none
#    endif
#  endif
};

// 4x4 ordered dither threshold in [0, 1), for fades that cannot blend
float ParticleDitherThreshold(float2 pixel)
{
  const float bayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
  const uint2 p = uint2(pixel) & 3;
  return (bayer[p.y * 4 + p.x] + 0.5) / 16.0;
}

float4 ShadeParticle(PS_IN Input, float opacity, float proximityFade);

PARTICLE_PS_OUT main(PS_IN Input)
{
  G.Input = Input;
  FillCustomGlobals();

#  if CAMERA_MODE == CAMERA_MODE_STEREO
  s_ActiveCameraEyeIndex = Input.RenderTargetArrayIndex;
#  endif

  PARTICLE_PS_OUT Output;

#  if defined(PARTICLE_OPAQUE_OUTPUT)
#    if PARTICLE_RENDER_MODE == PARTICLE_RENDER_MODE_MASKED
  // particle alpha erodes the texture's mask from its thin edges inwards, so fading out reads as dissolving;
  // a custom material's opacity is clipped as it computes it
#      if defined(PARTICLE_HAS_TEXTURE_ALPHA)
  clip(GetParticleTextureAlpha() - (1.0 - Input.Color0.a) - AlphaCutoff);
#      else
  clip(GetParticleOpacity() - AlphaCutoff);
#      endif
#    endif

  // nothing blends here: the camera fade dithers instead, the soft edge would move the clip edge and is off
#    if CAMERA_MODE != CAMERA_MODE_ORTHO
  clip(CalcCloseToCameraFadeOut(Input.Position) - ParticleDitherThreshold(Input.Position.xy));
#    endif

  const float opacity = 1.0;
  const float proximityFade = 1.0;
#  else
  float opacity = GetParticleOpacity();
  float proximityFade = 1.0;
#    if !(defined(RENDER_PASS) && (RENDER_PASS == RENDER_PASS_OVERDRAW || RENDER_PASS == RENDER_PASS_OVERDRAW_RAW)) && CAMERA_MODE != CAMERA_MODE_ORTHO
  proximityFade = CalcProximityFadeOut(Input.Position);
  opacity *= proximityFade;
#    endif
  if (opacity <= 1.0 / 255.0)
  {
    discard;
  }
#  endif

#  if RENDER_PASS == RENDER_PASS_DEPTH_ONLY
  return Output;
#  elif defined(PARTICLE_PREPASS_OUTPUT)
  // a card has no surface the screen-space effects could use; it faces the camera
  Output.NormalRoughness = float4(EncodeNormalOctahedral(-GetCameraDirForwards()), 1.0, float(GBUFFER_MATFLAG_DEFAULT) / 3.0);
#    if RENDER_PASS == RENDER_PASS_DEPTH_NORMAL_MATERIAL
  Output.BaseColor = float4(saturate(Input.Color0.rgb), 0.0);
#    endif
#    ifdef GBUFFER_HAS_VELOCITY_TARGET
  Output.Velocity = float2(0.0, 0.0);
#    endif
  return Output;
#  else
  Output.Color = ShadeParticle(Input, opacity, proximityFade);
#    if defined(PARTICLE_OPAQUE_OUTPUT)
  Output.Subsurface = float4(0.0, 0.0, 0.0, 0.0);
#    endif
  return Output;
#  endif
}

// The colour a forward pass writes, after the opacity tests in main.
float4 ShadeParticle(PS_IN Input, float opacity, float proximityFade)
{
#  if PARTICLE_RENDER_MODE == PARTICLE_RENDER_MODE_DISTORTION
  // The distortion pass adds up screen offsets into an RG target; it has no depth target, so occluded pixels are
  // rejected against the scene depth here. Only the normal shading quality has the scene depth to test against.
#    if CAMERA_MODE != CAMERA_MODE_ORTHO && SHADING_QUALITY == SHADING_QUALITY_NORMAL
  if (SampleSceneDepth(Input.Position.xy) < Input.Position.w)
  {
    discard;
  }
#    endif
#    if defined(PARTICLE_HAS_DISTORTION_OFFSET)
  return float4(GetParticleDistortionOffset() * opacity, 0.0, 0.0);
#    else
  return float4(0.0, 0.0, 0.0, 0.0);
#    endif
#  endif

#  if defined(RENDER_PASS) && (RENDER_PASS == RENDER_PASS_OVERDRAW || RENDER_PASS == RENDER_PASS_OVERDRAW_RAW)
  return float4(0.04, 0.01, 0.001, 0.0);
#  elif defined(RENDER_PASS) && RENDER_PASS == RENDER_PASS_GEOMETRY_ID
  return float4(0.08, 0.08, 0.08, 1.0);
#  endif

  float3 finalColor = GetParticleColor();

#  if defined(PARTICLE_HAS_EMISSIVE)
  finalColor += GetParticleEmissive();
#  endif

#  if PARTICLE_RENDER_MODE == PARTICLE_RENDER_MODE_BLENDADD
  // Blend Add adds its colour without scaling it by alpha, so the soft edges have to fade the colour as well
  finalColor *= proximityFade;
#  endif

// fog behavior
#  if PARTICLE_RENDER_MODE == PARTICLE_RENDER_MODE_ADDITIVE
  // for additive blending, color shouldn't be adjusted, just fade out
  opacity *= Input.FogAmount;
#  else
  finalColor = ApplyFog(finalColor, Input.FogAmount);
#  endif

#  if defined(RENDER_PASS) && RENDER_PASS == RENDER_PASS_EDITOR
  if (RenderPass == EDITOR_RENDER_PASS_DIFFUSE_LIT_ONLY)
  {
    return float4(SrgbToLinear(Input.Color0.rgb * Exposure), 1);
  }
  else if (RenderPass == EDITOR_RENDER_PASS_TEXCOORDS_UV0)
  {
    return float4(SrgbToLinear(float3(frac(Input.TexCoord0.xy), 0)), 1);
  }
  else if (RenderPass == EDITOR_RENDER_PASS_DIFFUSE_COLOR || RenderPass == EDITOR_RENDER_PASS_DIFFUSE_COLOR_RANGE)
  {
    return float4(finalColor, 1);
  }
  else if (RenderPass == EDITOR_RENDER_PASS_PIXEL_NORMALS || RenderPass == EDITOR_RENDER_PASS_VERTEX_NORMALS)
  {
#    if defined(PARTICLE_HAS_SHADING_NORMAL)
    return float4(SrgbToLinear(GetParticleShadingNormal() * 0.5 + 0.5), 1);
#    else
    return float4(SrgbToLinear(normalize(Input.Color0.rgb) * 0.5 + 0.5), 1);
#    endif
  }
  else if (RenderPass == EDITOR_RENDER_PASS_OCCLUSION)
  {
    return 1;
  }
  else if (RenderPass == EDITOR_RENDER_PASS_DEPTH)
  {
    // Logarithmic view distance, as in the material depth view.
    float depth = saturate(log2(1.0 + Input.Position.w) / log2(1.0 + ClipPlanes.y));
    return float4(SrgbToLinear(depth), 1);
  }
  else
  {
    return float4(0, 0, 0, 1);
  }
#  else
#    if !(defined(RENDER_PASS) && (RENDER_PASS == RENDER_PASS_WIREFRAME || RENDER_PASS == RENDER_PASS_PICKING || RENDER_PASS == RENDER_PASS_PICKING_WIREFRAME))
  // Radiance enters scene color pre-exposed; diagnostic passes keep the raw colour.
  finalColor = PreExpose(finalColor);
#    endif
  return float4(finalColor, opacity);
#  endif
}

#endif

#include <Shaders/Particles/ParticleOITEnd.h>
