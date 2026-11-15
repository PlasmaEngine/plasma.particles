#pragma once

#include <Core/World/World.h>
#include <ParticlePlugin/GpuFluid/Gpu/GpuFluidBasinColumns.h>
#include <ParticlePlugin/GpuFluid/Gpu/GpuFluidGpuManager.h>
#include <ParticlePlugin/GpuFluid/GpuFluidDeclarations.h>

struct plMsgUpdateLocalBounds;
struct plMsgExtractRenderData;
class plGpuFluidGpuManager;

using plGpuFluidFloodBasinComponentManager = plComponentManagerSimple<class plGpuFluidFloodBasinComponent, plComponentUpdateType::Always>;

/// \brief A room that fills with water: a water level tracked from the volume poured in, drawn as a water surface with
/// simulated waves on it. For floods over large floors, where particles everywhere would cost too much.
///
/// The basin is a box (Extents, axis aligned, centred on the owner) whose bottom is the room's floor. Its water is one
/// number, the volume: the level is the height that volume reaches over the free floor, with the room's collision
/// geometry (furniture, pillars, a raised floor; the same meshes the liquid bakes) taking up its share. What changes the
/// volume:
/// - GpuFluid Liquid Source components in the box pour into it (those inside a GpuFluid Liquid Volume pour particles
///   instead, which drain into the basin when they reach its water);
/// - open GpuFluid Liquid Drain components below the level take water out (an orifice: Cd * area * sqrt(2 g head));
/// - GpuFluid Flood Opening components between two basins let the higher water flow into the lower (a weir).
///
/// The surface is a grid of columns (ColumnSize) running the shallow-water wave equation: jets landing in the water,
/// moving GpuFluid colliders crossing it and the flow toward drains make waves, which reflect off walls and furniture.
/// It is drawn by the liquid surface pass, with the same look settings as a liquid volume plus small ripples and caustics on the ground under water. With the camera in the water, the surface is
/// drawn as seen from below and the view is fogged by the water.
///
/// Dynamic physics bodies in the water float: probes over each body's bounds take buoyancy against the simulated wave
/// surface, the push of the waves' slope, drag against the water's motion (the waves' rise and fall, the currents
/// towards drains and openings and away from sources) and the push of jets landing on them, all as impulses through
/// plMsgPhysicsAddImpulse, so any physics engine takes them. Moving through the surface they make waves.
///
/// Not simulated: the water spreading across a dry floor (the whole basin rises at once), breaking waves, and water
/// flowing on top of water (a GpuFluid Liquid Volume there does that).
class PL_PARTICLEPLUGIN_DLL plGpuFluidFloodBasinComponent final : public plComponent
{
  PL_DECLARE_COMPONENT_TYPE(plGpuFluidFloodBasinComponent, plComponent, plGpuFluidFloodBasinComponentManager);

  //////////////////////////////////////////////////////////////////////////
  // plComponent

public:
  virtual void SerializeComponent(plWorldWriter& inout_stream) const override;
  virtual void DeserializeComponent(plWorldReader& inout_stream) override;

protected:
  virtual void OnActivated() override;
  virtual void OnDeactivated() override;

  //////////////////////////////////////////////////////////////////////////
  // plGpuFluidFloodBasinComponent

public:
  plGpuFluidFloodBasinComponent();
  ~plGpuFluidFloodBasinComponent();

  plVec3 m_vExtents = plVec3(15.0f, 15.0f, 2.0f);       // [ property ] metres; the bottom is the floor
  float m_fColumnSize = 0.05f;                          // [ property ] metres, the wave grid
  float m_fInitialLevel = 0.0f;                         // [ property ] metres above the floor at the start
  float m_fDrainCoefficient = 0.6f;                     // [ property ] orifice discharge coefficient of drains and openings
  float m_fWaveDamping = 0.003f;                        // [ property ] share of the wave motion lost per step
  float m_fMaxWaveHeight = 0.3f;                        // [ property ] metres
  float m_fWaveStrength = 1.0f;                         // [ property ] scales every wave source

  plVec3 m_vAbsorption = plVec3(2.5f, 1.0f, 0.7f);      // [ property ] sigma_a per colour, 1/m (flood water)
  plColor m_ScatterColor = plColor(0.035f, 0.075f, 0.075f); // [ property ]
  float m_fSurfaceRoughness = 0.05f;                    // [ property ]
  float m_fRefractionStrength = 1.0f;                   // [ property ]
  float m_fRipples = 1.0f;                              // [ property ] small ripples on the surface (0 off)
  float m_fCaustics = 1.0f;                             // [ property ] sunlight focused on the ground under water (0 off)
  float m_fBuoyancy = 1.0f;                             // [ property ] scales the lift on dynamic physics bodies (0: they sink, no water forces)
  float m_fWaterDrag = 1.0f;                            // [ property ] drag coefficient of the water on them
  float m_fCurrents = 1.0f;                             // [ property ] scales the currents towards drains and openings and away from sources

  /// The water's level above the floor (m) and in world space, and its volume (m^3).
  float GetLevel() const { return m_fLevel; }
  float GetWorldLevel() const;
  double GetVolume() const { return m_fVolume; }

  /// Adds (or with a negative value removes) water, in m^3. Used by liquid volumes draining into the basin and by
  /// openings.
  void AddVolume(double fCubicMetres);

  /// Free water area at the current level (m^2): a cubic metre raises the level by 1 / this.
  float GetFreeArea() const;

  /// A wave at a world position: radius (m) and height (m, negative pushes the water down). A negative radius holds the
  /// water there towards that height instead (call it every frame for a crater or a mound that stays). Collected for
  /// the next frame; at most 32 a frame.
  void AddWave(const plVec3& vWorldPosition, float fRadius, float fHeight);

  /// The water surface's height (world z) at a world position: the level plus the waves there, as last read back from
  /// the GPU (two to three frames late).
  float GetWaterHeightAt(const plVec2& vWorldPosition) const;

  /// The horizontal current (m/s) at a world position: towards open drains and openings the water leaves through, away
  /// from sources and openings it comes in through.
  plVec2 GetCurrentAt(const plVec2& vWorldPosition) const;

  /// A flow into (positive) or out of (negative) the water at a world position, m^3/s, for the next update's currents.
  /// Openings report theirs.
  void AddCurrent(const plVec3& vWorldPosition, float fFlow);

  /// Empties the basin to its initial level and stills its waves.
  void ResetWater();

  /// Bakes the solid profile again on the next update (furniture moved).
  void RebakeSolids() { m_bColumnsDirty = true; }

  /// The world box of the basin.
  plBoundingBox GetWorldBox() const;

  /// The basin whose box holds a world position, or null.
  static plGpuFluidFloodBasinComponent* FindBasinAt(plWorld& ref_world, const plVec3& vWorldPosition);
  static const plGpuFluidFloodBasinComponent* FindBasinAt(const plWorld& world, const plVec3& vWorldPosition);

protected:
  void Update();
  void OnUpdateLocalBounds(plMsgUpdateLocalBounds& msg);
  void OnMsgExtractRenderData(plMsgExtractRenderData& msg) const;

private:
  plVec2U32 GetColumns() const;
  void UpdateColumns();
  void UpdateFlows(float fDt);
  void GatherWaves(float fDt);
  void UpdateFloating(float fDt);

  plGpuFluidGpuManager* m_pManager = nullptr;
  plGpuFluidVolumeId m_BasinId = 0;
  plVec2U32 m_vActiveColumns = plVec2U32::MakeZero();
  float m_fActiveColumnSize = 0.0f;

  plSharedPtr<plGpuFluidBasinColumns> m_pColumns;
  bool m_bColumnsDirty = true;
  plInt32 m_iLastRebakeCVar = 0;
  plUInt64 m_uiColliderHash = 0;
  plUInt32 m_uiBakedObjects = 0;    ///< collision mesh objects of the last bake
  plUInt32 m_uiBakeCheckFrames = 0; ///< frames left in which a change in that count bakes again

  double m_fVolume = 0.0;
  float m_fLevel = 0.0f;
  bool m_bVolumeFromInitialLevel = true;
  plSharedPtr<plGpuFluidBasinDepths> m_pDepths;
  float m_fDepthsLevel = -1.0f;

  plHybridArray<plVec4, 32> m_PendingWaves; // xy basin-relative, z radius, w height
  plHybridArray<plVec4, 16> m_Currents;        // this update's sources and sinks: xy world, z flow (m^3/s, negative out)
  plHybridArray<plVec4, 16> m_PendingCurrents; // reported by openings for the next update
  plHybridArray<plVec4, 4> m_Jets;             // where jets land: xy world, z radius, w force (N)
  plSharedPtr<const plGpuFluidBasinWaveField> m_pWaveField;

  struct FloatState
  {
    plVec3 m_vProbes[27]; // last frame's probe positions, for their velocities
  };
  plHashTable<plUInt64, FloatState> m_FloatStates; // per floating body (game object id)
  plUInt32 m_uiFloating = 0;
  plUInt64 m_uiTick = 0;
  plUInt64 m_uiRandom = 0x9E3779B97F4A7C15ull;
  plHashTable<plUInt64, plVec3> m_ColliderPositions;

  plVec3 m_vBoundsSize = plVec3::MakeZero();
};

//////////////////////////////////////////////////////////////////////////

using plGpuFluidFloodOpeningComponentManager = plComponentManagerSimple<class plGpuFluidFloodOpeningComponent, plComponentUpdateType::Always>;

/// \brief An opening between two flood basins (a doorway, a hole in a wall): the box (HalfExtents, its world bounds)
/// overlaps both basins, its bottom is the sill and its top the lintel. The higher water flows through it into the lower
/// basin: over the sill as over a weir while the lower side is shallow, and through the drowned opening (driven by the
/// difference of the levels) where the lower water stands in it, never past the point where both stand level. Open
/// switches it (plMsgSetPlaying too: a door closing).
class PL_PARTICLEPLUGIN_DLL plGpuFluidFloodOpeningComponent final : public plComponent
{
  PL_DECLARE_COMPONENT_TYPE(plGpuFluidFloodOpeningComponent, plComponent, plGpuFluidFloodOpeningComponentManager);

public:
  virtual void SerializeComponent(plWorldWriter& inout_stream) const override;
  virtual void DeserializeComponent(plWorldReader& inout_stream) override;

  plGpuFluidFloodOpeningComponent();
  ~plGpuFluidFloodOpeningComponent();

  plVec3 m_vHalfExtents = plVec3(0.3f, 0.6f, 1.0f); // [ property ] metres
  bool m_bOpen = true;                              // [ property ]

  /// m^3/s through the opening last frame, positive from the first basin to the second it found.
  float GetLastFlow() const { return m_fLastFlow; }

protected:
  void Update();
  void OnMsgSetPlaying(struct plMsgSetPlaying& ref_msg);

private:
  float m_fLastFlow = 0.0f;
};
