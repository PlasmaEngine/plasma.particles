#pragma once

#include <Core/ResourceManager/ResourceHandle.h>
#include <Core/World/WorldModule.h>
#include <Foundation/Containers/IdTable.h>
#include <Foundation/Threading/AtomicInteger.h>
#include <Foundation/Threading/JobSystem.h>
#include <Foundation/Time/Time.h>
#include <ParticlePlugin/Effect/ParticleEffectInstance.h>
#include <ParticlePlugin/Events/ParticleEvent.h>
#include <ParticlePlugin/ParticlePluginDLL.h>

using plParticleEffectResourceHandle = plTypedResourceHandle<class plParticleEffectResource>;
class plParticleEffectInstance;
struct plResourceEvent;
class plParticleStream;
class plParticleStreamFactory;
class plParticleForceFieldComponent;
class plGALReadbackBufferHelper;

/// A per-frame snapshot of one active plParticleForceFieldComponent, in world space.
/// Rebuilt on the main thread before the update tasks start, so behaviors can read it lock-free.
struct plParticleForceFieldData
{
  plVec3 m_vCenter;
  plVec3 m_vAxis; // the component's world +Z: push direction / vortex axis
  plQuat m_qInvRotation;
  plVec3 m_vInvBoxHalfExtents;
  float m_fRadius;
  float m_fStrength;
  float m_fFalloffStart;
  plUInt8 m_uiType;  // plParticleForceFieldType
  plUInt8 m_uiShape; // plParticleForceFieldShape
};

/// \brief This world module stores all particle effect data that is active in a given plWorld instance
///
/// It is used to update all effects in one world and also to render them.
/// When an effect is stopped, it only stops emitting new particles, but it lives on until all particles are dead.
/// Therefore particle effects need to be managed outside of components. When a component dies, it only tells the
/// world module to 'destroy' it's effect, the rest is handled behind the scenes.
class PL_PARTICLEPLUGIN_DLL plParticleWorldModule final : public plWorldModule
{
  PL_DECLARE_WORLD_MODULE();
  PL_ADD_DYNAMIC_REFLECTION(plParticleWorldModule, plWorldModule);

public:
  plParticleWorldModule(plWorld* pWorld);
  ~plParticleWorldModule();

  virtual void Initialize() override;
  virtual void Deinitialize() override;

  plParticleEffectHandle CreateEffectInstance(const plParticleEffectResourceHandle& hResource, plUInt64 uiRandomSeed, const char* szSharedName /*= nullptr*/, const void*& inout_pSharedInstanceOwner, plArrayPtr<plParticleEffectFloatParam> floatParams, plArrayPtr<plParticleEffectColorParam> colorParams);

  /// \brief This does not actually the effect, it first stops it from emitting and destroys it once all particles have actually died of old age.
  void DestroyEffectInstance(const plParticleEffectHandle& hEffect, bool bInterruptImmediately, const void* pSharedInstanceOwner);

  bool TryGetEffectInstance(const plParticleEffectHandle& hEffect, plParticleEffectInstance*& out_pEffect);
  bool TryGetEffectInstance(const plParticleEffectHandle& hEffect, const plParticleEffectInstance*& out_pEffect) const;

  /// \brief Extracts render data for the given effect.
  void ExtractEffectRenderData(const plParticleEffectInstance* pEffect, plMsgExtractRenderData& ref_msg, const plTransform& systemTransform) const;

  plParticleSystemInstance* CreateSystemInstance(plUInt32 uiMaxParticles, plWorld* pWorld, plParticleEffectInstance* pOwnerEffect, float fSpawnMultiplier);
  void DestroySystemInstance(plParticleSystemInstance* pInstance);

  plParticleStream* CreateStreamDefaultInitializer(plParticleSystemInstance* pOwner, const char* szFullStreamName) const;

  /// \brief Can be called at any time (e.g. during plParticleBehaviorFactory::CopyBehaviorProperties()) to query a previously cached world module,
  /// even if that happens on a thread which would not be allowed to query this from the plWorld at that time.
  plWorldModule* GetCachedWorldModule(const plRTTI* pRtti) const;

  /// \brief Should be called by plParticleModule::RequestRequiredWorldModulesForCache() to cache a pointer to a world module that is needed later.
  template <class T>
  void CacheWorldModule()
  {
    CacheWorldModule(plGetStaticRTTI<T>());
  }

  /// \brief Should be called by plParticleModule::RequestRequiredWorldModulesForCache() to cache a pointer to a world module that is needed later.
  void CacheWorldModule(const plRTTI* pRtti);

  void RegisterForceField(const plParticleForceFieldComponent* pComponent);
  void UnregisterForceField(const plParticleForceFieldComponent* pComponent);

  /// \brief The per-frame force field snapshot. Only valid to read while the update tasks run
  /// (it is rebuilt at the start of every particle update).
  plArrayPtr<const plParticleForceFieldData> GetForceFieldData() const { return m_ForceFieldData; }

  /// \brief The main camera of this world, snapshotted at the start of every particle update so the
  /// update tasks can read it. Zero when the world has no main view.
  const plVec3& GetMainCameraPosition() const { return m_vMainCameraPosition; }

  /// \brief Takes over a GPU system's readback when the system goes away. The render thread may still
  /// record into it for a frame it has not finished, so it is freed a few frames later.
  void RetireReadback(plGALReadbackBufferHelper* pReadback);

private:
  void FreeRetiredReadbacks(bool bAll);

  virtual void WorldClear() override;

  void UpdateEffects(const plWorldModule::UpdateContext& context);
  void EnsureUpdatesFinished(const plWorldModule::UpdateContext& context);

  /// Finishes the effects in m_PhysicsEffects before the physics step starts. The step locks every body until it
  /// ends, so a ray cast during it would block its worker for the whole step.
  void FinishPhysicsEffects(const plWorldModule::UpdateContext& context);

  /// Updates effects from m_PhysicsEffects until all are taken. Runs on several threads at once.
  void ExecutePhysicsEffects();

  void DestroyFinishedEffects();
  void CreateFinisherComponent(plParticleEffectInstance* pEffect);
  void ResourceEventHandler(const plResourceEvent& e);
  void ReconfigureEffects();
  plParticleEffectHandle InternalCreateSharedEffectInstance(const char* szSharedName, const plParticleEffectResourceHandle& hResource, plUInt64 uiRandomSeed, const void* pSharedInstanceOwner);
  plParticleEffectHandle InternalCreateEffectInstance(const plParticleEffectResourceHandle& hResource, plUInt64 uiRandomSeed, bool bIsShared, plArrayPtr<plParticleEffectFloatParam> floatParams, plArrayPtr<plParticleEffectColorParam> colorParams);

  void ConfigureParticleStreamFactories();
  void ClearParticleStreamFactories();

  mutable plMutex m_Mutex;
  plDeque<plParticleEffectInstance> m_ParticleEffects;
  plDynamicArray<plParticleEffectInstance*> m_FinishingEffects;
  plDynamicArray<plParticleEffectInstance*> m_NeedFinisherComponent;
  plDynamicArray<plParticleEffectInstance*> m_EffectsToReconfigure;
  plDynamicArray<plParticleEffectInstance*> m_ParticleEffectsFreeList;
  plMap<plString, plParticleEffectHandle> m_SharedEffects;
  plIdTable<plParticleEffectId, plParticleEffectInstance*> m_ActiveEffects;
  plDeque<plParticleSystemInstance> m_ParticleSystems;
  plDynamicArray<plParticleSystemInstance*> m_ParticleSystemFreeList;
  Plasma::JobHandle m_EffectUpdateJob;
  plMap<plString, plParticleStreamFactory*> m_StreamFactories;
  plHashTable<const plRTTI*, plWorldModule*> m_WorldModuleCache;
  plDynamicArray<const plParticleForceFieldComponent*> m_ForceFields;
  plDynamicArray<plParticleForceFieldData> m_ForceFieldData;
  plVec3 m_vMainCameraPosition = plVec3::MakeZero();

  struct RetiredReadback
  {
    plUInt64 m_uiFrame = 0;
    plGALReadbackBufferHelper* m_pReadback = nullptr;
  };

  plMutex m_RetiredReadbacksMutex;
  plDynamicArray<RetiredReadback> m_RetiredReadbacks;

  // The effects of this update that cast rays into the physics world. Written before the update jobs start,
  // read-only while they run; each job takes the next index until none is left.
  plDynamicArray<plParticleEffectInstance*> m_PhysicsEffects;
  plTime m_PhysicsEffectsTimeStep;
  plAtomicInteger32 m_iNextPhysicsEffect;
  plAtomicInteger32 m_iUnfinishedPhysicsEffects;
};
