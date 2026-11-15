#include <ParticlePlugin/ParticlePluginPCH.h>

#include <Core/ResourceManager/ResourceManager.h>
#include <ParticlePlugin/GpuFluid/Rendering/GpuFluidLiquidSurfaceRenderer.h>
#include <RendererCore/Pipeline/RenderDataBatch.h>
#include <RendererCore/Pipeline/SortingFunctions.h>
#include <RendererCore/RenderContext/RenderContext.h>
#include <Core/Graphics/Camera.h>
#include <Foundation/Configuration/CVar.h>
#include <Shaders/GpuFluid/Liquid/GpuFluidLiquidConstants.h>
#include <Shaders/GpuFluid/Liquid/GpuFluidLiquidDrawConstants.h>

// clang-format off
PL_BEGIN_DYNAMIC_REFLECTED_TYPE(plGpuFluidLiquidSurfaceRenderData, 1, plRTTINoAllocator)
PL_END_DYNAMIC_REFLECTED_TYPE;

PL_BEGIN_DYNAMIC_REFLECTED_TYPE(plGpuFluidLiquidSurfaceRenderer, 1, plRTTIDefaultAllocator<plGpuFluidLiquidSurfaceRenderer>)
PL_END_DYNAMIC_REFLECTED_TYPE;
// clang-format on

plRenderData::Category plGpuFluidLiquidSurfaceRenderData::LiquidSurface = plRenderData::RegisterCategory("GpuFluidLiquidSurface", &plRenderSortingFunctions::BackToFrontThenByRenderData);
plRenderData::Category plGpuFluidLiquidSurfaceRenderData::LiquidUnderside = plRenderData::RegisterCategory("GpuFluidLiquidUnderside", &plRenderSortingFunctions::BackToFrontThenByRenderData);

plCVarInt cvar_GpuFluidLiquidScreenReflections("GpuFluid.Liquid.ScreenReflections", 24, plCVarFlags::Default, "Steps of the screen-space reflection trace on liquid surfaces (0: probes and sky only)");

plGpuFluidLiquidSurfaceRenderer::plGpuFluidLiquidSurfaceRenderer()
{
  m_hShader = plResourceManager::LoadResource<plShaderResource>("Shaders/GpuFluid/Liquid/LiquidSurface.plShader");
}

plGpuFluidLiquidSurfaceRenderer::~plGpuFluidLiquidSurfaceRenderer() = default;

void plGpuFluidLiquidSurfaceRenderer::GetSupportedRenderDataTypes(plHybridArray<const plRTTI*, 8>& ref_types) const
{
  ref_types.PushBack(plGetStaticRTTI<plGpuFluidLiquidSurfaceRenderData>());
}

void plGpuFluidLiquidSurfaceRenderer::GetSupportedRenderDataCategories(plHybridArray<plRenderData::Category, 8>& ref_categories) const
{
  ref_categories.PushBack(plGpuFluidLiquidSurfaceRenderData::LiquidSurface);
  ref_categories.PushBack(plGpuFluidLiquidSurfaceRenderData::LiquidUnderside);
}

void plGpuFluidLiquidSurfaceRenderer::RenderBatch(const plRenderViewContext& renderViewContext, const plRenderPipelinePass* pPass, const plRenderDataBatch& batch) const
{
  PL_IGNORE_UNUSED(pPass);
  plRenderContext* pContext = renderViewContext.m_pRenderContext;

  for (auto it = batch.GetIterator<plGpuFluidLiquidSurfaceRenderData>(); it.IsValid(); ++it)
  {
    const plGpuFluidLiquidSurfaceRenderData* pRenderData = it;
    if (pRenderData->m_hVertices.IsInvalidated() || pRenderData->m_hQuads.IsInvalidated() || pRenderData->m_hDrawArgs.IsInvalidated() || pRenderData->m_uiMaxQuads == 0)
      continue;

    pContext->BindShader(m_hShader);

    plGpuFluidLiquidDrawConstants constants = {};
    constants.GpuFluidDrawOrigin = plVec4(pRenderData->m_vDomainOrigin.x, pRenderData->m_vDomainOrigin.y, pRenderData->m_vDomainOrigin.z, pRenderData->m_fIndexOfRefraction);
    constants.GpuFluidDrawAbsorption = plVec4(pRenderData->m_vAbsorption.x, pRenderData->m_vAbsorption.y, pRenderData->m_vAbsorption.z, pRenderData->m_fRefractionStrength);
    constants.GpuFluidDrawScatter = plVec4(pRenderData->m_vScatterColor.x, pRenderData->m_vScatterColor.y, pRenderData->m_vScatterColor.z, pRenderData->m_fRoughness);
    const float fReflectionSteps = static_cast<float>(plMath::Clamp(cvar_GpuFluidLiquidScreenReflections.GetValue(), 0, 128));
    constants.GpuFluidDrawParams = plVec4(pRenderData->m_fMaxThickness, static_cast<float>(pRenderData->m_uiDebugView), fReflectionSteps, 0.0f);
    const float fLevel = pRenderData->m_fLevel > -1.0e20f ? pRenderData->m_fLevel : -1.0e30f;
    constants.GpuFluidDrawSurface = plVec4(fLevel, pRenderData->m_fRipples, 0.0f, pRenderData->m_fCaustics);
    pContext->SetPushConstants("plGpuFluidLiquidDrawConstants", constants);

    plBindGroupBuilder& bindGroup = pContext->GetBindGroup(PL_GAL_BIND_GROUP_DRAW_CALL);
    bindGroup.BindBuffer("GpuFluidLiqSurfVertices", pRenderData->m_hVertices);
    bindGroup.BindBuffer("GpuFluidLiqSurfQuads", pRenderData->m_hQuads);

    // Six vertices per quad; the indirect arguments carry the quad count, the primitive count only sizes the null mesh.
    // A stereo view takes the record with two instances (the vertex shader picks the eye with SV_InstanceID % 2).
    const bool bStereo = renderViewContext.m_pCamera != nullptr && renderViewContext.m_pCamera->IsStereoscopic();
    pContext->BindNullMeshBuffer(plGALPrimitiveTopology::Triangles, pRenderData->m_uiMaxQuads * 2);
    pContext->DrawMeshBufferIndirect(pRenderData->m_hDrawArgs, bStereo ? GPU_FLUID_LIQUID_DRAW_ARGS_STEREO_OFFSET : 0).IgnoreResult();
  }
}

PL_STATICLINK_FILE(ParticlePlugin, ParticlePlugin_GpuFluid_Rendering_GpuFluidLiquidSurfaceRenderer);
