#pragma once

// The water's look beyond its own surface, shared by the liquid surface draws (LiquidSurface.plShader) and the
// underwater fog (LiquidUnderwaterFog.plShader): Fresnel on both sides of the surface, small ripples, sunlight focused
// on the ground under the water, reflections traced through the screen, and the water between the eye and what it sees.
//
// The including shader includes Lighting.h and declares GpuFluidLiqSceneColor (the scene before the liquid,
// pre-exposed) and LoadOpaqueLinearDepth(pixel) (its linear depth).

/// Fresnel reflectance of a dielectric boundary (unpolarised), light arriving in the medium of index n1 and meeting n2.
/// 1 past the critical angle: from water into air, total internal reflection.
float WaterFresnel(float cosI, float n1, float n2)
{
  const float eta = n1 / n2;
  const float sinT2 = eta * eta * (1.0 - cosI * cosI);
  if (sinT2 >= 1.0)
    return 1.0;
  const float cosT = sqrt(1.0 - sinT2);
  const float rs = (n1 * cosI - n2 * cosT) / (n1 * cosI + n2 * cosT);
  const float rp = (n2 * cosI - n1 * cosT) / (n2 * cosI + n1 * cosT);
  return saturate(0.5 * (rs * rs + rp * rp));
}

float WaterHash(float2 p)
{
  float3 p3 = frac(float3(p.xyx) * 0.1031);
  p3 += dot(p3, p3.yzx + 33.33);
  return frac((p3.x + p3.y) * p3.z);
}

/// Value noise in [0, 1] (x) with its gradient (yz).
float3 WaterNoise(float2 p)
{
  const float2 i = floor(p);
  const float2 f = p - i;
  const float2 u = f * f * (3.0 - 2.0 * f);
  const float2 du = 6.0 * f * (1.0 - f);
  const float a = WaterHash(i);
  const float b = WaterHash(i + float2(1.0, 0.0));
  const float c = WaterHash(i + float2(0.0, 1.0));
  const float d = WaterHash(i + float2(1.0, 1.0));
  const float k = a - b - c + d;
  const float value = a + (b - a) * u.x + (c - a) * u.y + k * u.x * u.y;
  const float2 gradient = du * float2(b - a + k * u.y, c - a + k * u.x);
  return float3(value, gradient);
}

/// The slope (dh/dx, dh/dy) of small ripples at a world position: two drifting octaves, 5 and 2.5 mm high, scaled by
/// strength. They break up the reflections of water the simulation leaves flat.
float2 WaterRippleSlope(float2 p, float time, float strength)
{
  const float3 a = WaterNoise(p * 4.0 + time * float2(0.35, 0.22));
  // The second octave turned by 90 degrees: d/dp of noise(9 * (-p.y, p.x)) is 9 * (g.y, -g.x).
  const float3 b = WaterNoise(float2(-p.y, p.x) * 9.0 + time * float2(-0.3, 0.45));
  return strength * (a.yz * (4.0 * 0.005) + float2(b.z, -b.y) * (9.0 * 0.0025));
}

/// Sunlight focused by the waves into threads on the ground under water: a factor around 1 for the sunlit share of the
/// ground's light, at the point where the sun's ray to the ground crosses the surface.
float WaterCaustics(float2 p, float time)
{
  const float a = 1.0 - abs(WaterNoise(p * 2.3 + time * float2(0.21, 0.13)).x * 2.0 - 1.0);
  const float b = 1.0 - abs(WaterNoise(float2(p.y, -p.x) * 2.9 - time * float2(0.17, 0.24) + 7.1).x * 2.0 - 1.0);
  return 0.55 + 3.0 * pow(a * b, 5.0);
}

/// The water between the eye and something dist metres away: Beer-Lambert absorption of what lies behind it, and the
/// light the water scatters towards the eye (a grey 2/m of scattering building up towards glow).
float3 WaterFog(float3 behind, float dist, float3 sigma, float3 glow)
{
  return behind * exp(-sigma * dist) + glow * (1.0 - exp(-2.0 * dist));
}

/// The brightest directional light: its direction (towards the light) and radiance, shadowed at a world position.
/// False (and no light) without one.
bool WaterSun(float3 worldPosition, float3 normal, float2 pixel, out float3 out_direction, out float3 out_radiance)
{
  out_direction = float3(0, 0, 1);
  out_radiance = float3(0, 0, 0);
  if (BrightestDirectionalLightIndex >= NumLights)
    return false;
  const plPerLightData lightData = perLightDataBuffer[BrightestDirectionalLightIndex];
  if (GetLightType(lightData) != LIGHT_TYPE_DIR)
    return false;

  out_direction = GetLightDirection(lightData);
  float shadow = 1.0;
  if (lightData.shadowDataOffsetAndFadeOut != 0)
  {
    const float noise = InterleavedGradientNoise(pixel);
    float2 randomAngle;
    sincos(noise * 2.0 * PI, randomAngle.x, randomAngle.y);
    const float2x2 randomRotation = {randomAngle.x, -randomAngle.y, randomAngle.y, randomAngle.x};
    float subsurfaceShadow = 1.0;
    float3 debugColor;
    shadow = saturate(CalculateShadowTerm(worldPosition, normal, out_direction, 1.0, LIGHT_TYPE_DIR, lightData.shadowDataOffsetAndFadeOut, noise, randomRotation, 1.0,
      subsurfaceShadow, debugColor));
  }
  out_radiance = GetLightColor(lightData) * GetIntensity(lightData) * shadow;
  return true;
}

/// The light the water scatters (an albedo of scatterColor) at depth metres below a flat surface: the sky and the sun
/// (shadowed where they enter at surfacePoint) coming down through the water above.
float3 WaterGlow(float3 surfacePoint, float depth, float3 sigma, float3 scatterColor, float2 pixel)
{
  float3 sunDirection, sunRadiance;
  WaterSun(surfacePoint, float3(0, 0, 1), pixel, sunDirection, sunRadiance);
  const float3 skyIrradiance = EvaluateAmbientCube(SkyIrradianceTexture, SkyIrradianceIndex, float3(0, 0, 1)).rgb;
  const float3 irradiance = skyIrradiance + sunRadiance * saturate(sunDirection.z);
  return scatterColor * irradiance * INV_PI * exp(-sigma * max(depth, 0.0));
}

/// The ground under water lit through the water: the light coming down depth metres is absorbed on the way, and the
/// sun's share is focused into caustics.
float3 WaterSubmergedLight(float3 color, float3 groundPoint, float depth, float3 sigma, float causticStrength, float time, float2 pixel)
{
  if (depth <= 0.0)
    return color;
  float factor = 1.0;
  float3 sunDirection, sunRadiance;
  if (causticStrength > 0.0 && WaterSun(groundPoint, float3(0, 0, 1), pixel, sunDirection, sunRadiance) && sunDirection.z > 0.05)
  {
    // The sunlit share of the ground's light, from how bright the sun is against the sky here.
    const float3 skyIrradiance = EvaluateAmbientCube(SkyIrradianceTexture, SkyIrradianceIndex, float3(0, 0, 1)).rgb;
    const float sun = dot(sunRadiance * sunDirection.z, float3(0.2126, 0.7152, 0.0722));
    const float sky = dot(skyIrradiance, float3(0.2126, 0.7152, 0.0722));
    const float sunShare = sun / max(sun + sky, 1.0e-6);
    // Up along the sun's ray to the surface; deep water blurs the threads.
    const float2 entry = groundPoint.xy + sunDirection.xy / sunDirection.z * depth;
    const float caustics = WaterCaustics(entry, time);
    factor = 1.0 + (caustics - 1.0) * sunShare * causticStrength * saturate(depth * 4.0) * exp(-0.35 * depth);
  }
  return color * factor * exp(-sigma * depth);
}

/// Follows a ray through the scene before the liquid, in screen space. True where it meets the opaque depth: the hit's
/// screen position, its distance along the ray and a confidence fading at the screen's edges and the ray's far end.
bool WaterTraceScreen(float3 origin, float3 direction, float maxDistance, uint steps, float jitter, out float2 out_uv, out float out_distance, out float out_confidence)
{
  out_uv = float2(0, 0);
  out_distance = maxDistance;
  out_confidence = 0.0;
  if (steps == 0)
    return false;

  const float3 camera = GetCameraPosition();
  const float3 forward = normalize(GetCameraDirForwards());

  float prevT = 0.0;
  [loop] for (uint i = 1; i <= steps; ++i)
  {
    // Denser near the origin, where the reflected things are close and small.
    const float s = (float(i) - jitter) / float(steps);
    const float t = maxDistance * s * s;
    const float3 p = origin + direction * t;
    const float4 clip = mul(GetWorldToScreenMatrix(), float4(p, 1.0));
    if (clip.w <= 1.0e-3)
      return false;
    const float2 uv = clip.xy / clip.w * float2(0.5, -0.5) + 0.5;
    if (any(uv < 0.0) || any(uv > 1.0))
      return false;

    const float rayDepth = dot(p - camera, forward);
    const float sceneDepth = LoadOpaqueLinearDepth(int2(uv * ViewportSize.xy));
    if (rayDepth > sceneDepth && rayDepth - sceneDepth < max(0.25, t - prevT))
    {
      // Bisect between the last step in front of the scene and this one.
      float lo = prevT, hi = t;
      [unroll] for (uint j = 0; j < 5; ++j)
      {
        const float mid = 0.5 * (lo + hi);
        const float3 q = origin + direction * mid;
        const float4 qClip = mul(GetWorldToScreenMatrix(), float4(q, 1.0));
        const float2 qUv = saturate(qClip.xy / max(qClip.w, 1.0e-3) * float2(0.5, -0.5) + 0.5);
        if (dot(q - camera, forward) > LoadOpaqueLinearDepth(int2(qUv * ViewportSize.xy)))
          hi = mid;
        else
          lo = mid;
      }
      const float3 hit = origin + direction * hi;
      const float4 hitClip = mul(GetWorldToScreenMatrix(), float4(hit, 1.0));
      out_uv = saturate(hitClip.xy / max(hitClip.w, 1.0e-3) * float2(0.5, -0.5) + 0.5);
      out_distance = hi;
      const float2 edge = saturate(min(out_uv, 1.0 - out_uv) / 0.08);
      out_confidence = edge.x * edge.y * saturate((1.0 - s) * 4.0);
      return true;
    }
    prevT = t;
  }
  return false;
}

/// Where a pixel's view ray starts: on a lens 2 cm in front of the camera's centre. Under or above the water is decided
/// there, so the waterline across the view sits where the water meets the view (the near plane, often several
/// centimetres out, would put it well below that).
float3 WaterLensPoint(float2 uv)
{
  const float3 camera = GetCameraPosition();
  const float3 nearPoint = ScreenCoordToWorldSpace(uv, 0.0);
  return camera + (nearPoint - camera) * (0.02 / max(ClipPlanes.x, 1.0e-4));
}

/// The scene before the liquid at a screen position, absolute (not pre-exposed).
float3 WaterSceneColor(float2 uv, uint eye)
{
  return GpuFluidLiqSceneColor.SampleLevel(LinearClampSampler, float3(uv, eye), 0).rgb * SceneColorToAbsolute();
}
