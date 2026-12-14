#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>
#include <RenderCommon.h>
#include <Pipeline/RPipelineStateDesc.h>
#include <RHI/RHITypes.h>
#include <Renderer/ViewData/ViewDataTypes.h>

namespace PigeonEngine
{

	class EShaderProgram;
	class IRCommandList;

	/*
	* RenderCore/Renderer - the pass contract.
	*
	* A pass is described once, as data, and both sides read that one description: the game
	* side asks which passes a material has to be assembled for, and the render side asks for
	* the fixed function state and the render targets a pass runs with. Adding a pass is
	* therefore one enum value, one table row and, for a pass with its own shaders, one
	* program descriptor under Assets/ShaderSources/Programs.
	*
	* The enum is append only. A value ends up in saved material data and in the pass tables,
	* so renumbering would silently repoint a pass at another one's state.
	*/

	enum ERenderPassType : UINT8
	{
		// Graphics, per primitive. Runs a material's own program, so a material has to be
		// assembled for it.
		RENDER_PASS_TYPE_BASE = 0,			// BasePass, GBuffer MRT, cull back
		RENDER_PASS_TYPE_BASE_GRASS,		// BezierGrass, GBuffer MRT, cull none
		RENDER_PASS_TYPE_BASE_GRASS_WIRE,	// BezierGrass, GBuffer MRT, cull none, wireframe
		RENDER_PASS_TYPE_DEPTH,				// DepthOnly, depth only, no colour target
		// Graphics, engine driven. The pass owns its program, so a material is not involved.
		RENDER_PASS_TYPE_FORWARD,			// reserved: forward geometry / editor primitives
		RENDER_PASS_TYPE_SKY,				// Sky, cull front, depth less equal
		RENDER_PASS_TYPE_LIGHTING,			// SceneLighting, full screen, additive
		RENDER_PASS_TYPE_FINAL_OUTPUT,		// Copy, full screen blit to the back buffer
		RENDER_PASS_TYPE_IMGUI,				// ImGui overlay
		// Compute. A pass with no per primitive work is recorded once per frame; a pass with
		// per primitive work is recorded per primitive that reports an instance for it.
		RENDER_PASS_TYPE_GRASS_CONSTRUCT,	// BezierGrassConstruct, per primitive
		// World level water passes. They keep the values the retired SWE pass types occupied,
		// because the enum is append only and a saved pass row addresses a value.
		RENDER_PASS_TYPE_WATER_GROUND_CAPTURE,	// WaterGroundCapture, per body, world level
		RENDER_PASS_TYPE_WATER_SIMULATE,		// SWE steps + modifiers, per body, world level
		RENDER_PASS_TYPE_COLOR_GRADE,		// ColorGrade, full screen
		// Graphics, engine driven: the directional shadow resolver. It reads the view's depth and
		// normal, walks the cascade slots of every directional light and writes one shadow term
		// per light channel into the screen space mask the lighting pass samples. Appended last
		// because the enum is append only - a value addresses a row of the pass table.
		RENDER_PASS_TYPE_DIRECTIONAL_SHADOW_MASK,	// ShadowMask, full screen, 1x RGBA8
		// Graphics, per primitive: the transparent water surface. It runs after the
		// lighting and forward passes, blends into the scene colour and writes no depth.
		RENDER_PASS_TYPE_WATER_SURFACE,		// WaterSurface, translucent, after lighting
		// Graphics, engine driven: the linear scene colour copy a translucent pass samples,
		// because a draw cannot read the colour target it writes. The copy runs before the draw
		// that reads it and is added to a view only when one of its passes reads the copy.
		RENDER_PASS_TYPE_SCENE_COLOR_COPY,	// SceneColorCopy, full screen, linear
		// Graphics, engine driven: the display referred copy a capture view hands to its
		// consumer. It reads the view's scene colour and applies the view's exposure, tone map
		// and transfer function, which is exactly what the final output does for the device.
		RENDER_PASS_TYPE_DISPLAY_COPY,		// DisplayCopy, full screen, display referred
		// Graphics, engine driven: the linear view depth a capture hands to its consumer. One
		// full screen pass reads the view's depth and writes the distance along the view axis,
		// which is what a thickness or a ground height is.
		RENDER_PASS_TYPE_DEPTH_LINEAR,		// DepthLinear, full screen, R32_FLOAT
		// Compute, world level: the water body's own signed distance field, generated on demand
		// from the ground and the water surface. Appended last because a saved pass row
		// addresses an enum value; its stage and order place it between ground and simulation.
		RENDER_PASS_TYPE_WATER_SDF,			// WaterSDF, per body, world level
		RENDER_PASS_TYPE_COUNT
	};

	/*
	* Execution stages, in the order the frame runs them.
	*
	* A stage is an ordering unit and a state barrier: every pass instance inside one stage is
	* independent of the others, and the renderer records one state sync list before the
	* stage's recorder lists. A pass that consumes another pass's output therefore lives in a
	* later stage.
	*
	* The order is also the tail order: the engine driven passes are recorded in this sequence
	* on the frame's tail list, so a pass's stage states where it sits relative to the others.
	*/
	enum ERenderPassStageType : UINT8
	{		RENDER_PASS_STAGE_SHADOW = 0,
		RENDER_PASS_STAGE_BASE,
		// The depth derived images a capture hands out. They read the depth the base stage
		// wrote and run before anything that shades.
		RENDER_PASS_STAGE_DEPTH_LINEAR,
		RENDER_PASS_STAGE_SKY,
		RENDER_PASS_STAGE_SHADOW_MASK,
		RENDER_PASS_STAGE_LIGHTING,
		RENDER_PASS_STAGE_FORWARD,
		// The linear scene colour copy a translucent pass reads. It runs after the shading
		// that wrote the scene colour and before the draw that samples the copy.
		RENDER_PASS_STAGE_SCENE_COLOR_COPY,
		// The water simulation compute bodies. Recorded before every graphics stage; the
		// value only places it in the state plan.
		RENDER_PASS_STAGE_SIMULATION,
		RENDER_PASS_STAGE_TRANSLUCENT,
		// The device output copy, after every view asset the frame produced.
		RENDER_PASS_STAGE_FINAL,
		RENDER_PASS_STAGE_OVERLAY,
		RENDER_PASS_STAGE_COUNT
	};

	// The name one stage's GPU event carries. A stage records on one list per recorder, so the
	// event groups every draw a stage recorded; the capture nests the passes under it.
	PE_NODISCARD const CHAR*	GetRenderPassStageName(ERenderPassStageType InStage);

	// Stage bits, in EShaderStageType order. They match ENGINE_SHADER_STAGE_MASK_* in
	// Shader/ShaderAssetBinding.h, which is what the assembly layer consumes.
	PE_CONSTEXPR_STATIC UINT32 RENDER_PASS_STAGE_MASK_VERTEX	= (1u << 0u);
	PE_CONSTEXPR_STATIC UINT32 RENDER_PASS_STAGE_MASK_PIXEL		= (1u << 1u);
	PE_CONSTEXPR_STATIC UINT32 RENDER_PASS_STAGE_MASK_COMPUTE	= (1u << 2u);
	PE_CONSTEXPR_STATIC UINT32 RENDER_PASS_STAGE_MASK_GRAPHICS	= (RENDER_PASS_STAGE_MASK_VERTEX | RENDER_PASS_STAGE_MASK_PIXEL);

	struct FRenderPassDesc
	{
	public:
		// Identity. PassName is the key callers look a pass up by and the name a GPU marker
		// shows; ProgramName is the program descriptor under Programs/P_<Name>.json, or null
		// when the pass owns no program.
		ERenderPassType		Type			= ERenderPassType::RENDER_PASS_TYPE_BASE;
		const CHAR*			PassName		= nullptr;
		const CHAR*			ProgramName		= nullptr;
		BOOL32				bIsCompute		= FALSE;
		// FALSE for a pass the renderer runs as a full screen or engine driven pass: a
		// material is only assembled for a pass that runs per primitive geometry.
		BOOL32				bMaterialPass	= FALSE;
		UINT32				StageMask		= RENDER_PASS_STAGE_MASK_GRAPHICS;
	public:
		// Graphics. A compute pass leaves these at their defaults.
		RRasterizerState	Rasterizer;
		RBlendState			Blend;
		RDepthState			Depth;
		RStencilState		Stencil;
		RPrimitiveTopologyType	Topology = RPrimitiveTopologyType::PRIMITIVE_TOPOLOGY_TRIANGLELIST;
		UINT32				DepthBits		= 0u;
		BOOL32				HasStencil		= FALSE;
	public:
		// Compute. Mirrors SHADER_THREAD_GROUP_X / Y / Z of the program descriptor: the
		// compiler writes no numthreads into the reflection, so the dispatcher has to state
		// the same numbers the shader was compiled with.
		UINT32				ThreadGroupX	= 0u;
		UINT32				ThreadGroupY	= 0u;
		UINT32				ThreadGroupZ	= 1u;
		// Filter inputs for the central registry. Zero means "no restriction"; a non zero
		// category mask requires an intersection with the primitive's category.
		UINT64				PrimitiveCategoryMask = 0ull;
	public:
		// The data this pass reads and writes, in both scopes. A pass never states where a read
		// comes from: a read with no writer among the enabled passes is produced by the pass
		// that declares the write, and the resolver adds that producer.
		const FRenderDataAccess*	DataAccesses	= nullptr;
		UINT32					DataAccessNum	= 0u;
		// TRUE for a pass that exists to produce data rather than to be selected by a view.
		// A dependency pass is never enabled through a view's pass mask; the resolver adds it
		// when a required key has no writer among the enabled passes. A world level pass also
		// uses this when its only reason to run is a frame read from a view pass.
		BOOL32					bIsDependencyPass	= FALSE;
		// The stage the pass runs in, and its position inside that stage. A per (pass, view)
		// instance may override the stage: the depth pass runs in SHADOW for a shadow view and
		// in BASE for a camera or capture view.
		ERenderPassStageType	Stage				= ERenderPassStageType::RENDER_PASS_STAGE_BASE;
		UINT32					Order				= 0u;
	};

	class FRenderPassRegistry
	{
	public:
		PE_NODISCARD static UINT32	GetPassNum();
		PE_NODISCARD static const FRenderPassDesc&	GetDesc(const ERenderPassType InType);
		// Lookup by name for callers that carry a pass name rather than an enum value, such as
		// the material pass table. Null when no pass carries that name.
		PE_NODISCARD static const FRenderPassDesc*	FindDescByPassName(const EName& InPassName);
		// The pass name as an interned EName, built once per pass. The draw path keys every pass
		// slot by this name, and interning the same literal per draw is a pool lock and a hash
		// lookup that the draw loop does not have to pay.
		PE_NODISCARD static const EName&	GetPassNameId(const FRenderPassDesc& InPassDesc);
		// The view data key of the filtered work list a pass reads, or 0 when it draws no
		// items. The list is the view's visible list narrowed by the pass's own draw filter.
		PE_NODISCARD static UINT32	GetFilteredWorkListKey(ERenderPassType InType);
		// Registers one filtered work list per item pass. Called once by the renderer before
		// the first frame; the registry keeps the description path, so the storage is static.
		static void	RegisterViewData();
		// Fills the pass facing pipeline state description of a pass. The program is an
		// argument because the two cases differ: a pass that owns its shaders passes the one
		// the register names, a per primitive pass passes the material's.
		static void	FillPipelineStateDesc(const FRenderPassDesc& InPassDesc, const EShaderProgram* InProgram, RGraphicsPipelineStateDesc& OutDesc);
	private:
		// The table is built on first use rather than at static init time: its entries carry
		// engine types with constructors, and a function local static is what keeps that
		// ordering well defined.
		PE_NODISCARD static const FRenderPassDesc*	GetTable();
	};

} // namespace PigeonEngine
