#include <ParticlePlugin/ParticlePluginPCH.h>

#include <Core/Interfaces/PhysicsWorldModule.h>
#include <Core/ResourceManager/Resource.h>
#include <Core/ResourceManager/ResourceManager.h>
#include <Core/World/World.h>
#include <Foundation/Profiling/Profiling.h>
#include <Foundation/Threading/Lock.h>
#include <Foundation/Threading/JobSystem.h>
#include <ParticlePlugin/Components/ParticleComponent.h>
#include <ParticlePlugin/Components/ParticleFinisherComponent.h>
#include <ParticlePlugin/Components/ParticleForceFieldComponent.h>
#include <ParticlePlugin/System/ParticleFrameProgram.h>
#include <ParticlePlugin/Effect/ParticleEffectInstance.h>
#include <ParticlePlugin/Module/ParticleModule.h>
#include <ParticlePlugin/Resources/ParticleEffectResource.h>
#include <ParticlePlugin/Streams/ParticleStream.h>
#include <ParticlePlugin/WorldModule/ParticleWorldModule.h>
#include <RendererCore/Pipeline/ExtractedRenderData.h>
#include <RendererCore/RenderWorld/RenderWorld.h>
#include <RendererFoundation/Resources/ReadbackHelper.h>

// clang-format off
PL_IMPLEMENT_WORLD_MODULE(plParticleWorldModule);
PL_BEGIN_DYNAMIC_REFLECTED_TYPE(plParticleWorldModule, 1, plRTTINoAllocator)
PL_END_DYNAMIC_REFLECTED_TYPE;
// clang-format on

plParticleWorldModule::plParticleWorldModule(plWorld* pWorld)
  : plWorldModule(pWorld)
{
}

plParticleWorldModule::~plParticleWorldModule()
{
  ClearParticleStreamFactories();
  FreeRetiredReadbacks(true);
}

void plParticleWorldModule::RetireReadback(plGALReadbackBufferHelper* pReadback)
{
  if (pReadback == nullptr)
    return;

  PL_LOCK(m_RetiredReadbacksMutex);

  RetiredReadback& retired = m_RetiredReadbacks.ExpandAndGetRef();
  retired.m_uiFrame = plRenderWorld::GetFrameCounter();
  retired.m_pReadback = pReadback;
}

void plParticleWorldModule::FreeRetiredReadbacks(bool bAll)
{
  PL_LOCK(m_RetiredReadbacksMutex);

  // the render thread is at most a frame behind; three frames leave it done with any of them
  const plUInt64 uiFrame = plRenderWorld::GetFrameCounter();

  for (plUInt32 i = m_RetiredReadbacks.GetCount(); i-- > 0;)
  {
    if (bAll || uiFrame >= m_RetiredReadbacks[i].m_uiFrame + 3)
    {
      PL_DEFAULT_DELETE(m_RetiredReadbacks[i].m_pReadback);
      m_RetiredReadbacks.RemoveAtAndSwap(i);
    }
  }
}

void plParticleWorldModule::Initialize()
{
  ConfigureParticleStreamFactories();

  {
    auto updateDesc = PL_CREATE_MODULE_UPDATE_FUNCTION_DESC(plParticleWorldModule::UpdateEffects, this);
    updateDesc.m_Phase = plWorldModule::UpdateFunctionDesc::Phase::PreAsync;
    updateDesc.m_bOnlyUpdateWhenSimulating = true;
    updateDesc.m_fPriority = 1000.0f; // kick off particle tasks as early as possible

    RegisterUpdateFunction(updateDesc);
  }

  {
    auto raysDesc = PL_CREATE_MODULE_UPDATE_FUNCTION_DESC(plParticleWorldModule::FinishPhysicsEffects, this);
    raysDesc.m_Phase = plWorldModule::UpdateFunctionDesc::Phase::PreAsync;
    raysDesc.m_bOnlyUpdateWhenSimulating = true;
    raysDesc.m_fPriority = -99000.0f; // as late as possible, but before the physics step starts at -100000

    RegisterUpdateFunction(raysDesc);
  }

  {
    auto finishDesc = PL_CREATE_MODULE_UPDATE_FUNCTION_DESC(plParticleWorldModule::EnsureUpdatesFinished, this);
    finishDesc.m_Phase = plWorldModule::UpdateFunctionDesc::Phase::PostTransform;
    finishDesc.m_bOnlyUpdateWhenSimulating = true;
    finishDesc.m_fPriority = -1000.0f; // sync with particle tasks as late as possible

    RegisterUpdateFunction(finishDesc);
  }

  plResourceManager::GetResourceEvents().AddEventHandler(plMakeDelegate(&plParticleWorldModule::ResourceEventHandler, this));

  plRTTI::ForEachDerivedType<plParticleModule>(
    [this](const plRTTI* pRtti)
    {
      plUniquePtr<plParticleModule> pModule = pRtti->GetAllocator()->Allocate<plParticleModule>();
      pModule->RequestRequiredWorldModulesForCache(this);
    },
    plRTTI::ForEachOptions::ExcludeNonAllocatable);
}


void plParticleWorldModule::Deinitialize()
{
  PL_LOCK(m_Mutex);

  plResourceManager::GetResourceEvents().RemoveEventHandler(plMakeDelegate(&plParticleWorldModule::ResourceEventHandler, this));
  plParticleClearMainCameraAxes(GetWorld());

  WorldClear();
}

void plParticleWorldModule::EnsureUpdatesFinished(const plWorldModule::UpdateContext& context)
{
  // do NOT lock here, otherwise tasks cannot enter the lock
  {
    PL_PROFILE_SCOPE("Wait for Particle Updates");
    m_EffectUpdateJob.Wait();
  }

  {
    PL_PROFILE_SCOPE("Particle Bounds");
    PL_LOCK(m_Mutex);

    // The simulation tasks are done and the game objects have their global transform updated at this point, so we can push the transform
    // to the particle effects for the next simulation step and also ensure that the bounding volumes are correct for culling and rendering.
    if (plParticleComponentManager* pManager = GetWorld()->GetComponentManager<plParticleComponentManager>())
    {
      pManager->UpdatePfxTransformsAndBounds();
    }

    if (plParticleFinisherComponentManager* pManager = GetWorld()->GetComponentManager<plParticleFinisherComponentManager>())
    {
      pManager->UpdateBounds();
    }

    for (plUInt32 i = 0; i < m_NeedFinisherComponent.GetCount(); ++i)
    {
      CreateFinisherComponent(m_NeedFinisherComponent[i]);
    }

    m_NeedFinisherComponent.Clear();
  }
}

void plParticleWorldModule::ExtractEffectRenderData(const plParticleEffectInstance* pEffect, plMsgExtractRenderData& ref_msg, const plTransform& systemTransform) const
{
  PL_ASSERT_DEBUG(m_EffectUpdateJob.IsFinished(), "Particle Effect Update Task is not finished!");

  PL_LOCK(m_Mutex);

  for (plUInt32 i = 0; i < pEffect->GetParticleSystems().GetCount(); ++i)
  {
    const plParticleSystemInstance* pSystem = pEffect->GetParticleSystems()[i];

    if (pSystem == nullptr)
      continue;

    if (!pSystem->HasActiveParticles() || !pSystem->IsVisible())
      continue;

    pSystem->ExtractSystemRenderData(ref_msg, systemTransform);
  }
}

void plParticleWorldModule::ResourceEventHandler(const plResourceEvent& e)
{
  if (e.m_Type == plResourceEvent::Type::ResourceContentUnloading && e.m_pResource->GetDynamicRTTI()->IsDerivedFrom<plParticleEffectResource>())
  {
    PL_LOCK(m_Mutex);

    plParticleEffectResourceHandle hResource((plParticleEffectResource*)(e.m_pResource));

    plUInt32 uiQueued = 0;
    const plUInt32 numEffects = m_ParticleEffects.GetCount();
    for (plUInt32 i = 0; i < numEffects; ++i)
    {
      if (m_ParticleEffects[i].GetResource() == hResource)
      {
        m_EffectsToReconfigure.PushBack(&m_ParticleEffects[i]);
        ++uiQueued;
      }
    }

    plLog::Dev("Particle resource '{}' changed: {} of {} live effect(s) queued for reconfigure", e.m_pResource->GetResourceID(), uiQueued, numEffects);
  }
}

void plParticleWorldModule::ConfigureParticleStreamFactories()
{
  ClearParticleStreamFactories();

  plRTTI::ForEachDerivedType<plParticleStreamFactory>(
    [&](const plRTTI* pRtti)
    {
      plParticleStreamFactory* pFactory = pRtti->GetAllocator()->Allocate<plParticleStreamFactory>();

      m_StreamFactories[pFactory->GetStreamName()] = pFactory;
    },
    plRTTI::ForEachOptions::ExcludeNonAllocatable);
}

void plParticleWorldModule::ClearParticleStreamFactories()
{
  for (auto it : m_StreamFactories)
  {
    it.Value()->GetDynamicRTTI()->GetAllocator()->Deallocate(it.Value());
  }

  m_StreamFactories.Clear();
}

plParticleStream* plParticleWorldModule::CreateStreamDefaultInitializer(plParticleSystemInstance* pOwner, const char* szFullStreamName) const
{
  auto it = m_StreamFactories.Find(szFullStreamName);
  if (!it.IsValid())
    return nullptr;

  return it.Value()->CreateParticleStream(pOwner);
}

plWorldModule* plParticleWorldModule::GetCachedWorldModule(const plRTTI* pRtti) const
{
  plWorldModule* pModule = nullptr;
  m_WorldModuleCache.TryGetValue(pRtti, pModule);
  return pModule;
}

void plParticleWorldModule::CacheWorldModule(const plRTTI* pRtti)
{
  m_WorldModuleCache[pRtti] = GetWorld()->GetOrCreateModule(pRtti);
}

void plParticleWorldModule::RegisterForceField(const plParticleForceFieldComponent* pComponent)
{
  PL_LOCK(m_Mutex);

  if (!m_ForceFields.Contains(pComponent))
  {
    m_ForceFields.PushBack(pComponent);
  }
}

void plParticleWorldModule::UnregisterForceField(const plParticleForceFieldComponent* pComponent)
{
  PL_LOCK(m_Mutex);

  m_ForceFields.RemoveAndSwap(pComponent);
}

void plParticleWorldModule::CreateFinisherComponent(plParticleEffectInstance* pEffect)
{
  if (pEffect && !pEffect->IsSharedEffect())
  {
    pEffect->SetVisibleIf(nullptr);

    plWorld* pWorld = GetWorld();

    const plTransform transform = pEffect->GetTransform();

    plGameObjectDesc go;
    go.m_LocalPosition = transform.m_vPosition;
    go.m_LocalRotation = transform.m_qRotation;
    go.m_LocalScaling = transform.m_vScale;
    go.m_Tags = pEffect->GetOwnerTags(); // keeps tag-based rendering filters working on the dying effect

    plGameObject* pFinisher;
    pWorld->CreateObject(go, pFinisher);

    plParticleFinisherComponent* pFinisherComp;
    plParticleFinisherComponent::CreateComponent(pFinisher, pFinisherComp);

    pFinisherComp->m_EffectController = plParticleEffectController(this, pEffect->GetHandle());
    pFinisherComp->m_EffectController.SetTransform(transform, plVec3::MakeZero()); // clear the velocity
  }
}

void plParticleWorldModule::WorldClear()
{
  // make sure no particle update task is still in the pipeline
  m_EffectUpdateJob.Wait();

  PL_LOCK(m_Mutex);

  m_PhysicsEffects.Clear();
  m_FinishingEffects.Clear();
  m_NeedFinisherComponent.Clear();

  m_ActiveEffects.Clear();
  m_ParticleEffects.Clear();
  m_ParticleSystems.Clear();
  m_ParticleEffectsFreeList.Clear();
  m_ParticleSystemFreeList.Clear();
  m_ForceFieldData.Clear();
}

PL_STATICLINK_FILE(ParticlePlugin, ParticlePlugin_WorldModule_ParticleWorldModule);
