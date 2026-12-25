// clang-format off
BlendingEnabled0 = true
SourceBlend0 = Blend_SrcAlpha
DepthTest = true
DepthTestFunc = CompareFunc_LessEqual
DepthWrite = false
CullMode = CullMode_None

#if PARTICLE_RENDER_MODE == PARTICLE_RENDER_MODE_NONE
      // this is the fallback permutation, which is used when the shader is used
      // on regular mesh materials (e.g. in the material preview)
      BlendingEnabled0 = false
      DepthWrite = true
#elif PARTICLE_RENDER_MODE == PARTICLE_RENDER_MODE_ADDITIVE
      DestBlend0 = Blend_One
      DestBlendAlpha0 = Blend_One
      SourceBlendAlpha0 = Blend_Zero
#elif PARTICLE_RENDER_MODE == PARTICLE_RENDER_MODE_BLENDED
      DestBlend0 = Blend_InvSrcAlpha
      DestBlendAlpha0 = Blend_InvSrcAlpha
#elif PARTICLE_RENDER_MODE == PARTICLE_RENDER_MODE_OPAQUE || PARTICLE_RENDER_MODE == PARTICLE_RENDER_MODE_MASKED
      BlendingEnabled0 = false
      DepthWrite = true
#elif PARTICLE_RENDER_MODE == PARTICLE_RENDER_MODE_DISTORTION
      // overlapping hazes add their screen offsets; the pass binds no depth target and tests depth in the shader
      SourceBlend0 = Blend_One
      DestBlend0 = Blend_One
      SourceBlendAlpha0 = Blend_One
      DestBlendAlpha0 = Blend_One
      DepthTest = false
#elif PARTICLE_RENDER_MODE == PARTICLE_RENDER_MODE_BLENDADD
      SourceBlend0 = Blend_One
      DestBlend0 = Blend_InvSrcAlpha
      DestBlendAlpha0 = Blend_InvSrcAlpha
#endif

// Order-independent transparency (ParticleOITBegin.h): the same targets and blending as Materials/MaterialState.h.
#if defined(OIT_PASS) && OIT_PASS != OIT_PASS_NONE && (!defined(RENDER_PASS) || RENDER_PASS == RENDER_PASS_FORWARD) && PARTICLE_RENDER_MODE != PARTICLE_RENDER_MODE_NONE
  #if OIT_PASS == OIT_PASS_MOMENTS || OIT_PASS == OIT_PASS_ACCUMULATE || OIT_PASS == OIT_PASS_VOXEL_ACCUMULATE
      DepthWrite = false
      BlendingEnabled0 = true
      BlendOp0 = BlendOp_Add
      SourceBlend0 = Blend_One
      DestBlend0 = Blend_One
      BlendOpAlpha0 = BlendOp_Add
      SourceBlendAlpha0 = Blend_One
      DestBlendAlpha0 = Blend_One
  #elif OIT_PASS == OIT_PASS_WEIGHTED
      DepthWrite = false
      IndependentBlend = true
      BlendingEnabled0 = true
      BlendOp0 = BlendOp_Add
      SourceBlend0 = Blend_One
      DestBlend0 = Blend_One
      BlendOpAlpha0 = BlendOp_Add
      SourceBlendAlpha0 = Blend_One
      DestBlendAlpha0 = Blend_One
      BlendingEnabled1 = true
      BlendOp1 = BlendOp_Add
      SourceBlend1 = Blend_One
      DestBlend1 = Blend_One
      BlendOpAlpha1 = BlendOp_Add
      SourceBlendAlpha1 = Blend_One
      DestBlendAlpha1 = Blend_One
      BlendingEnabled2 = true
      BlendOp2 = BlendOp_Add
      SourceBlend2 = Blend_Zero
      DestBlend2 = Blend_InvSrcColor
      BlendOpAlpha2 = BlendOp_Add
      SourceBlendAlpha2 = Blend_Zero
      DestBlendAlpha2 = Blend_InvSrcAlpha
  #elif OIT_PASS == OIT_PASS_PEEL
      BlendingEnabled0 = false
      DepthWrite = true
      DepthTestFunc = CompareFunc_Less
  #elif OIT_PASS == OIT_PASS_VOXELS
      // Grid resolution, no depth target: the splat writes the grid through atomics only.
      DepthTest = false
      DepthWrite = false
      BlendingEnabled0 = false
  #endif
#endif

#if defined(RENDER_PASS) && RENDER_PASS == RENDER_PASS_GEOMETRY_ID
      BlendingEnabled0 = false
      DepthWrite = true
#endif

#if defined(RENDER_PASS) && RENDER_PASS == RENDER_PASS_OVERDRAW
      // Game overdraw: particles count where they are in front of the opaque depth, which they do not write.
      BlendingEnabled0 = true
      SourceBlend0 = Blend_One
      DestBlend0 = Blend_One
      SourceBlendAlpha0 = Blend_One
      DestBlendAlpha0 = Blend_One
      DepthTest = true
      DepthTestFunc = CompareFunc_LessEqual
      DepthWrite = false
#elif defined(RENDER_PASS) && RENDER_PASS == RENDER_PASS_OVERDRAW_RAW
      BlendingEnabled0 = true
      SourceBlend0 = Blend_One
      DestBlend0 = Blend_One
      SourceBlendAlpha0 = Blend_One
      DestBlendAlpha0 = Blend_One
      DepthTest = false
      DepthWrite = false
#endif

  // clang-format on
