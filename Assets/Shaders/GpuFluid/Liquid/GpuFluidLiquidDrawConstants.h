#pragma once

// Push constants of the liquid surface draws (LiquidSurface.plShader), the depth copy (LiquidDepthCopy.plShader) and
// the underwater fog (LiquidUnderwaterFog.plShader). Shared between C++ and HLSL.

#include <Shaders/Common/ConstantBufferMacros.h>

BEGIN_PUSH_CONSTANTS(plGpuFluidLiquidDrawConstants)
{
  FLOAT4(GpuFluidDrawOrigin);     // xyz: world position of the domain's minimum corner, w: index of refraction
  FLOAT4(GpuFluidDrawAbsorption); // xyz: absorption coefficient sigma_a (1/m), w: refraction strength (m of offset per m of thickness)
  FLOAT4(GpuFluidDrawScatter);    // xyz: in-scatter colour (albedo of the water's own glow), w: roughness
  FLOAT4(GpuFluidDrawParams);     // x: largest thickness used (m), y: debug view (0 off), z: screen reflection steps (0 off), w: unused
  FLOAT4(GpuFluidDrawSurface);    // x: world height of a flat water level (flood basins; below -1e20: none), y: ripples, z: unused, w: caustics (strengths, 0 off)
}
END_PUSH_CONSTANTS(plGpuFluidLiquidDrawConstants)

// The underwater fog: the camera's basin (0) and one neighbour (1, a level below its box's floor: none), whose water
// the view looks through.
BEGIN_PUSH_CONSTANTS(plGpuFluidLiquidFogConstants)
{
  FLOAT4(GpuFluidFogBox0Min);    // xyz: world box minimum, w: world water level
  FLOAT4(GpuFluidFogBox0Max);    // xyz: world box maximum, w: unused
  FLOAT4(GpuFluidFogBox1Min);
  FLOAT4(GpuFluidFogBox1Max);
  FLOAT4(GpuFluidFogAbsorption); // xyz: sigma_a (1/m), w: caustics strength
  FLOAT4(GpuFluidFogScatter);    // xyz: in-scatter colour, w: unused
}
END_PUSH_CONSTANTS(plGpuFluidLiquidFogConstants)
