#pragma once

#include <CoreMinimal.h>
#include <Config/EngineConfig.h>
#include <Base/Timer/Timer.h>
#include <Base/DataStructure/Text/Name.h>
#include <MultiThread/Mutex.h>

// ---------------------------------------------------------------------------
// Profiler enable switches
//
// Three layers of compile-time on/off:
//   ENGINE_ENABLE_PROFILER        - master switch. Defined by CMake via the
//                             PIGEON_ENABLE_PROFILER option (defaults ON for
//                             Debug / DebugEditor / Develop / DevelopEditor;
//                             always forced 0 for Shipping). If no CMake
//                             define reaches the translation unit the
//                             fallback here keeps it OFF - never silently
//                             turn it on without the build system's say.
//   ENGINE_ENABLE_CPU_PROFILER    - CPU-side scope timer + counter macros.
//   ENGINE_ENABLE_GPU_PROFILER    - GPU timestamp queries + draw-event macros.
//   ENGINE_ENABLE_GPU_MARKERS     - pass level debug markers. Independent of the timestamp
//                             profiler: a capture needs the pass names even when no
//                             timestamps are recorded, so every non-shipping build keeps
//                             them and Shipping drops them.
//
// When a layer is off the matching PE_PROFILE_* / PE_GPU_EVENT_* macros
// expand to literally nothing - the argument expression is not parsed for
// side-effects and emits zero code.
// ---------------------------------------------------------------------------
#ifndef ENGINE_ENABLE_PROFILER
#define ENGINE_ENABLE_PROFILER 0
#endif
#ifndef ENGINE_ENABLE_CPU_PROFILER
#define ENGINE_ENABLE_CPU_PROFILER (ENGINE_ENABLE_PROFILER)
#endif
#ifndef ENGINE_ENABLE_GPU_PROFILER
#define ENGINE_ENABLE_GPU_PROFILER (ENGINE_ENABLE_PROFILER)
#endif
#ifndef ENGINE_ENABLE_GPU_MARKERS
#define ENGINE_ENABLE_GPU_MARKERS (!ENGINE_SHIPPING_MODE)
#endif

#define PE_PROFILER_CONCAT_INNER(__Left, __Right)  __Left##__Right
#define PE_PROFILER_CONCAT(__Left, __Right)        PE_PROFILER_CONCAT_INNER(__Left, __Right)

namespace PigeonEngine
{

	class IRCommandList;

	// -----------------------------------------------------------------------
	// Trace names shared by the instrumentation sites and the Profiler panel.
	// Both ends spell the name through these constants, so a rename cannot
	// leave the panel looking for a trace nothing records.
	//
	// The thread scopes are whole-thread brackets rather than subsystem
	// timers: each frames one pass of its thread's main loop. Physics and the
	// asset loads currently run on the game thread, so their brackets nest
	// inside GameThread; when either moves to its own thread the bracket keeps
	// reporting the same way without a call-site change.
	// -----------------------------------------------------------------------

	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_GAME_THREAD		= PE_TEXT("GameThread");
	// The part of GameThread spent waiting for the previous render frame. A child by name, so
	// the panel nests it under GameThread without a second grouping declaration.
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_GAME_WAIT_RENDER	= PE_TEXT("GameThread.WaitRender");
	// Editor work placed after WaitForRenderIdle. The render frame it would overlap has not been
	// kicked yet, so this time is serialized into the frame rather than hidden under the wait.
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_GAME_EDITOR_POST_WAIT	= PE_TEXT("GameThread.EditorPostWait");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_THREAD	= PE_TEXT("RenderThread");
	// Render-thread work that runs before the RenderThread bracket opens: the resource
	// commands the game thread queued. The game thread waits for it through RenderDoneEvent,
	// so without this row its cost shows up as GameThread wait and is attributed to nobody.
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_RESOURCE_COMMANDS	= PE_TEXT("RenderThread.ResourceCommands");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_PHYSICS_THREAD	= PE_TEXT("PhysicsThread");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_LOAD_THREAD		= PE_TEXT("LoadThread");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_GPU_FRAME		= PE_TEXT("GPU Frame");

	// Animation evaluation, all on the game thread today. The parent row is the per character
	// Update; the children split it into the parts a worker can own later (Advance and Pose)
	// and the parts that must stay on the game thread (Notify). BoneToRoot is called from
	// inside Pose and is kept as its own row because it is usually the largest part of it.
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_ANIM					= PE_TEXT("GameThread.Anim");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_ANIM_ADVANCE			= PE_TEXT("GameThread.Anim.Advance");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_ANIM_POSE			= PE_TEXT("GameThread.Anim.Pose");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_ANIM_GRAPH			= PE_TEXT("GameThread.Anim.Graph");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_ANIM_IK				= PE_TEXT("GameThread.Anim.IK");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_ANIM_NOTIFY			= PE_TEXT("GameThread.Anim.Notify");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_ANIM_BONE_TO_ROOT	= PE_TEXT("GameThread.Anim.BoneToRoot");
	// Compact containers build only the active chain; dense materialization is a fallback for
	// editor/test/default-pose consumers and should stay out of the steady-state runtime path.
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_ANIM_BONE_TO_ROOT_COMPACT	= PE_TEXT("GameThread.Anim.BoneToRootCompact");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_ANIM_DENSE_MATERIALIZE		= PE_TEXT("GameThread.Anim.DenseMaterialize");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_ANIM_SNAPSHOT		= PE_TEXT("GameThread.Anim.Snapshot");
	// The render thread's half of the same pipeline: turning bone-to-root matrices into the
	// palette and uploading it. Kept separate so a slow game thread and a slow palette build
	// do not look like the same problem.
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_SKELETON_PALETTE	= PE_TEXT("RenderThread.SkeletonPalette");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_SKELETON_PALETTE_MAPPING	= PE_TEXT("RenderThread.SkeletonPalette.Mapping");

	// Navmesh bake. Synchronous on the game thread today, so the row is a direct child of the
	// game thread and its cost is visible as a frame spike rather than as steady work.
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_NAVIGATION				= PE_TEXT("GameThread.Navigation");

	// World tick split. RenderTree is deferred asset applies / transform cache / render-state
	// sends; Gameplay is the actor/component Tick walk. Keeping them as children of WorldTick
	// lets performance work distinguish transform cost from gameplay cost.
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_WORLD_TICK				= PE_TEXT("GameThread.WorldTick");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_WORLD_RENDER_TREE		= PE_TEXT("GameThread.WorldTick.RenderTree");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_WORLD_GAMEPLAY			= PE_TEXT("GameThread.WorldTick.Gameplay");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_WORLD_TICK_SCHEDULER		= PE_TEXT("GameThread.WorldTick.Scheduler");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_WORLD_FIXED_TICK			= PE_TEXT("GameThread.WorldFixedTick");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_WORLD_FIXED_SCHEDULER	= PE_TEXT("GameThread.WorldFixedTick.Scheduler");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_WORLD_POST_PHYSICS_TICK	= PE_TEXT("GameThread.WorldPostPhysicsTick");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_WORLD_POST_PHYSICS_SCHEDULER = PE_TEXT("GameThread.WorldPostPhysicsTick.Scheduler");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_WORLD_ANIMATION_TICK		= PE_TEXT("GameThread.WorldAnimTick");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_WORLD_ANIMATION_SCHEDULER	= PE_TEXT("GameThread.WorldAnimTick.Scheduler");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_WORLD_EDITOR_TICK		= PE_TEXT("GameThread.WorldEditorTick");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_WORLD_EDITOR_SCHEDULER	= PE_TEXT("GameThread.WorldEditorTick.Scheduler");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_COUNTER_WORLD_ACTOR_NUM		= PE_TEXT("WorldActorNum");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_COUNTER_WORLD_COMPONENT_NUM	= PE_TEXT("WorldComponentNum");

	// Render-thread sub-brackets. The whole-thread row above says how long the frame took;
	// these say where it went. They are separate rows rather than nested children because the
	// profiler records each scope as an independent trace.
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_ACQUIRE_SLOT	= PE_TEXT("RenderThread.AcquireSlot");
	// The buffered resolve-time uploads written after the slot lease.
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_UPLOAD		= PE_TEXT("RenderThread.Upload");
	// Frame boundary: view requests, view culling/shadow views, light lists. Separate from
	// PrepareFrame below, which resolves the pass instances after the slot is known.
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_INIT_NEW_FRAME	= PE_TEXT("RenderThread.InitNewFrame");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_INIT_VIEWS		= PE_TEXT("RenderThread.InitNewFrame.Views");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_INIT_VIEW_COMMANDS = PE_TEXT("RenderThread.InitNewFrame.Views.Commands");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_INIT_CASTER_BOUNDS = PE_TEXT("RenderThread.InitNewFrame.Views.CasterBounds");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_INIT_BOUND_CACHE	= PE_TEXT("RenderThread.InitNewFrame.Views.BoundCache");
	// Builds the per primitive collect filter table when a view contributes a signature the
	// table does not hold yet. Samples per build, not per frame.
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_INIT_FILTER_CACHE	= PE_TEXT("RenderThread.InitNewFrame.Views.FilterCache");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_INIT_SHADOW_VIEWS	= PE_TEXT("RenderThread.InitNewFrame.Views.ShadowViews");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_INIT_SHADOW_REQUESTS = PE_TEXT("RenderThread.InitNewFrame.Views.ShadowViews.Requests");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_INIT_SHADOW_CULL	= PE_TEXT("RenderThread.InitNewFrame.Views.ShadowViews.Cull");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_INIT_CULL			= PE_TEXT("RenderThread.InitNewFrame.Views.Cull");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_INIT_ENSURE_DATA	= PE_TEXT("RenderThread.InitNewFrame.Views.EnsureData");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_INIT_LIGHTS		= PE_TEXT("RenderThread.InitNewFrame.Lights");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_INIT_LIGHTS_DIR	= PE_TEXT("RenderThread.InitNewFrame.Lights.Directional");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_INIT_LIGHTS_LOCAL	= PE_TEXT("RenderThread.InitNewFrame.Lights.Local");
	// The world/frame pass instances and their items. This is the CPU Resolve half of Render.
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_PREPARE_FRAME		= PE_TEXT("RenderThread.PrepareFrame");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_PREPARE_WORLD		= PE_TEXT("RenderThread.PrepareFrame.WorldPasses");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_PREPARE_BUILD_INSTANCES = PE_TEXT("RenderThread.PrepareFrame.BuildPassInstances");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_PREPARE_INSTANCES	= PE_TEXT("RenderThread.PrepareFrame.PreparePassInstances");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_PREPARE_COLLECT	= PE_TEXT("RenderThread.PrepareFrame.CollectItems");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_PREPARE_ITEMS		= PE_TEXT("RenderThread.PrepareFrame.PrepareItems");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_PREPARE_ENSURE_BLOCKS = PE_TEXT("RenderThread.PrepareFrame.EnsureBlocks");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_PREPARE_ENSURE_VIEW_DATA = PE_TEXT("RenderThread.PrepareFrame.EnsureViewData");
	// Actual recording: task streams, tail passes and packet assembly.
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_RECORD		= PE_TEXT("RenderThread.Record");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_RECORD_STAGE_SYNC = PE_TEXT("RenderThread.Record.StageSync");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_RECORD_STAGE_TASKS = PE_TEXT("RenderThread.Record.StageTasks");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_RECORD_ITEMS	= PE_TEXT("RenderThread.Record.Items");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_AFTER			= PE_TEXT("RenderThread.AfterRender");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_SETUP			= PE_TEXT("RenderThread.Setup");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_SHADOWS		= PE_TEXT("RenderThread.ShadowViews");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_BASE_PASS		= PE_TEXT("RenderThread.BasePass");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_FINAL_OUTPUT	= PE_TEXT("RenderThread.FinalOutput");
	// Assembling the frame packet: closing the recorders and appending them. The real
	// submission is RHIThread.Submit.
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_SUBMIT_PACKET	= PE_TEXT("RenderThread.SubmitPacket");
	// EndFramePacket hands the frame packet to the RHI thread; presentation and the fence wait
	// that used to live here are on that thread now.
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RENDER_END_FRAME		= PE_TEXT("RenderThread.EndFrame");

	// RHI-thread sub-brackets. The thread owns submission, the frame fence and present, so
	// these are where a GPU-bound frame shows up after the move.
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RHI_THREAD			= PE_TEXT("RHIThread");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RHI_EXECUTE			= PE_TEXT("RHIThread.Execute");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RHI_SUBMIT			= PE_TEXT("RHIThread.Submit");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RHI_FENCE			= PE_TEXT("RHIThread.Fence");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_SCOPE_RHI_PRESENT			= PE_TEXT("RHIThread.Present");

	// Per-frame counters. Counts rather than timings: the first question about a slow render
	// thread is how much work it was asked to record, and a shadow pass multiplies that number
	// by its view count.
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_COUNTER_BASE_DRAW_CALLS	= PE_TEXT("BaseDrawCalls");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_COUNTER_SHADOW_DRAW_CALLS	= PE_TEXT("ShadowDrawCalls");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_COUNTER_SHADOW_VIEW_NUM	= PE_TEXT("ShadowViewNum");
	// Characters whose animation actually ran this frame. The animation cost is linear in this
	// number, so a timing row without it cannot be compared between runs.
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_COUNTER_ANIMATED_CHARACTER_NUM	= PE_TEXT("AnimatedCharacterNum");
	// Skeletal palette entries refreshed this frame, summed over every skeletal proxy. Active
	// drops with bone LOD while Total tracks the mesh-compact palette size.
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_COUNTER_ANIM_PALETTE_ACTIVE	= PE_TEXT("AnimPaletteActive");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_COUNTER_ANIM_PALETTE_TOTAL	= PE_TEXT("AnimPaletteTotal");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_COUNTER_ANIM_PALETTE_REBUILDS	= PE_TEXT("AnimPaletteRebuilds");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_COUNTER_ANIM_PALETTE_COMPACT_CHARACTERS	= PE_TEXT("AnimPaletteCompactCharacters");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_COUNTER_ANIM_PALETTE_DENSE_CHARACTERS	= PE_TEXT("AnimPaletteDenseCharacters");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_COUNTER_VIEW_NUM			= PE_TEXT("ViewNum");
	PE_CONSTEXPR_STATIC const CHAR*	PROFILER_COUNTER_PASS_INSTANCE_NUM	= PE_TEXT("PassInstanceNum");

	// -----------------------------------------------------------------------
	// Snapshot result types returned by the EProfiler query API
	// -----------------------------------------------------------------------

	struct EProfileScopeStat
	{
		DOUBLE  AverageSeconds  = 0.0;
		DOUBLE  LastSeconds     = 0.0;
		DOUBLE  MinSeconds      = 0.0;
		DOUBLE  MaxSeconds      = 0.0;
		UINT64  SampleCount     = 0u;
	};

	struct EProfileCounterStat
	{
		DOUBLE  AverageValue    = 0.0;
		DOUBLE  LastValue       = 0.0;
		DOUBLE  MinValue        = 0.0;
		DOUBLE  MaxValue        = 0.0;
		UINT64  SampleCount     = 0u;
	};

	// -----------------------------------------------------------------------
	// Internal ring buffer: rolling window of the last N samples per trace,
	// plus running total / min / max for O(1) Get* queries. N comes from
	// EEngineSettings::ENGINE_PROFILER_AVERAGE_NUM.
	// -----------------------------------------------------------------------
	struct EProfilerRing
	{
		DOUBLE  Samples[EEngineSettings::ENGINE_PROFILER_AVERAGE_NUM] = {};
		UINT32  Head            = 0u;     // next write slot in Samples
		UINT32  WindowCount     = 0u;     // valid samples in Samples (<= N)
		UINT64  TotalSamples    = 0u;     // lifetime counter
		DOUBLE  WindowSum       = 0.0;    // sum of Samples[0..WindowCount-1]
		DOUBLE  LastValue       = 0.0;
		DOUBLE  MinValue        = 0.0;
		DOUBLE  MaxValue        = 0.0;
	};

	// -----------------------------------------------------------------------
	// EProfiler - singleton manager for CPU scope timers, CPU counters and
	// (future) resolved GPU scope timings.
	//
	// Trace identity is EName: the PE_PROFILE_* macros declare a `static
	// EName` at each call site, so the engine-wide string pool is hit only
	// once per call site at first execution. All subsequent lookups are
	// SIZE_T index compares - std::map<EName, ...> ordering also reduces to
	// integer compare.
	//
	// Thread-safety: every public mutator and reader serialises through
	// StatsMutex. The snapshot APIs copy out under the lock so ImGui / log
	// dumps don't hold the mutex while iterating.
	// -----------------------------------------------------------------------
	class EProfiler : public EManagerBase
	{
	public:
		virtual void	Initialize() override;
		virtual void	ShutDown() override;
	public:
		void			ClearTraces();

	public:
		// CPU
		void			RecordScopeSample(const EName& InName, DOUBLE InSeconds);
		void			RecordCounterSample(const EName& InName, DOUBLE InValue);

		PE_NODISCARD BOOL8 GetScopeStat(const EName& InName, EProfileScopeStat& OutStat) const;
		PE_NODISCARD BOOL8 GetCounterStat(const EName& InName, EProfileCounterStat& OutStat) const;

		void			SnapshotScopes(TArray<TPair<EName, EProfileScopeStat>>& OutSnapshot) const;
		void			SnapshotCounters(TArray<TPair<EName, EProfileCounterStat>>& OutSnapshot) const;

	public:
		// GPU (P.c onward will fill these; declared now so callers can target
		// a single query surface regardless of which backend resolves the
		// timestamps).
		void			RecordGPUSample(const EName& InName, DOUBLE InSeconds);
		PE_NODISCARD BOOL8 GetGPUStat(const EName& InName, EProfileScopeStat& OutStat) const;
		void			SnapshotGPUScopes(TArray<TPair<EName, EProfileScopeStat>>& OutSnapshot) const;

	private:
		void			RecordSampleInternal(TMap<EName, EProfilerRing>& InOutMap, const EName& InName, DOUBLE InValue);
		BOOL8			GetRingStatsInternal(const TMap<EName, EProfilerRing>& InMap, const EName& InName, EProfileScopeStat& OutStat) const;
		void			SnapshotRingsInternal(const TMap<EName, EProfilerRing>& InMap, TArray<TPair<EName, EProfileScopeStat>>& OutSnapshot) const;

	private:
		mutable EMutex				StatsMutex;
		TMap<EName, EProfilerRing>	ScopeRings;
		TMap<EName, EProfilerRing>	CounterRings;
		TMap<EName, EProfilerRing>	GPURings;

		CLASS_MANAGER_SINGLETON_BODY(EProfiler)

	};

	// -----------------------------------------------------------------------
	// CPU scope macros
	//
	// PE_PROFILE_SCOPE emits two declarations into the surrounding scope:
	//   (1) a function-local `static EName` initialised once on first hit
	//   (2) a stack EProfileScopeGuard that lives until the scope ends
	//
	// Because PE_PROFILE_SCOPE is NOT wrapped in `do { } while(0)`, putting
	// it inside a brace-less `if` / `for` body would only bind the static
	// declaration to that body and let the guard escape - always use it
	// inside a proper `{}` block.
	// -----------------------------------------------------------------------
#if ENGINE_ENABLE_CPU_PROFILER

	class EProfileScopeGuard final
	{
	public:
		EProfileScopeGuard(const EName& InName) noexcept
			: Name(InName), StartTicks(EBaseTimer::GetClockTicks()) {}
		~EProfileScopeGuard()
		{
			const UINT64 NowTicks = EBaseTimer::GetClockTicks();
			const DOUBLE Elapsed  = EBaseTimer::TicksToSeconds(NowTicks - StartTicks);
			EProfiler::GetManagerSingleton()->RecordScopeSample(Name, Elapsed);
		}
	public:
		EProfileScopeGuard(const EProfileScopeGuard&) = delete;
		EProfileScopeGuard& operator=(const EProfileScopeGuard&) = delete;
	private:
		EName	Name;
		UINT64	StartTicks;
	};

	#define PE_PROFILE_SCOPE(__Name) \
		static ::PigeonEngine::EName PE_PROFILER_CONCAT(_PEProfileTag_, __LINE__){(__Name)}; \
		::PigeonEngine::EProfileScopeGuard PE_PROFILER_CONCAT(_PEProfileGuard_, __LINE__)(PE_PROFILER_CONCAT(_PEProfileTag_, __LINE__))

	#define PE_PROFILE_COUNTER(__Name, __Value) \
		do { \
			static ::PigeonEngine::EName PE_PROFILER_CONCAT(_PEProfileCnt_, __LINE__){(__Name)}; \
			::PigeonEngine::EProfiler::GetManagerSingleton()->RecordCounterSample( \
				PE_PROFILER_CONCAT(_PEProfileCnt_, __LINE__), static_cast<DOUBLE>(__Value)); \
		} while(0)

#else

	#define PE_PROFILE_SCOPE(__Name)
	#define PE_PROFILE_COUNTER(__Name, __Value)

#endif

	// -----------------------------------------------------------------------
	// GPU draw-grain event scope
	//
	// Wraps IRCommandList::BeginGPUEvent / EndGPUEvent so render code can
	// name a Draw / Dispatch block once and have it show up in PIX /
	// RenderDoc / Nsight as a contiguous scope. The implementation lives in
	// Profiler.cpp so this header doesn't drag IRCommandList.h into every
	// CPU-only translation unit that uses PE_PROFILE_SCOPE.
	// -----------------------------------------------------------------------
#if ENGINE_ENABLE_GPU_PROFILER

	class EGPUEventScope final
	{
	public:
		// InEnabled lets a draw decide at run time whether its own marker is emitted. Pass level
		// markers always pass TRUE; a per draw marker is the one an editor can turn off, because
		// a shadow pass emits one per caster per view.
		//
		// The ctor / dtor are forced inline so the disabled case costs a pointer and a bool
		// compare at the call site: a draw that does not emit a marker must not pay two
		// out-of-line calls for it. The command list calls stay in Profiler.cpp, which is the
		// only place that includes IRCommandList.h.
		PE_FORCEINLINE EGPUEventScope(IRCommandList* InCmd, const EString& InName, const BOOL32 InEnabled = TRUE) noexcept
			: Cmd(InCmd), bEnabled(InEnabled)
		{
			if ((Cmd) && (bEnabled != FALSE))
			{
				BeginEvent(InName);
			}
		}
		PE_FORCEINLINE ~EGPUEventScope() noexcept
		{
			if ((Cmd) && (bEnabled != FALSE))
			{
				EndEvent();
			}
		}
	public:
		EGPUEventScope(const EGPUEventScope&) = delete;
		EGPUEventScope& operator=(const EGPUEventScope&) = delete;
	private:
		void	BeginEvent(const EString& InName) noexcept;
		void	EndEvent() noexcept;
	private:
		IRCommandList* Cmd;
		BOOL32 bEnabled;
	};

	#define PE_GPU_EVENT_SCOPE(__CommandList, __Name) \
		::PigeonEngine::EGPUEventScope PE_PROFILER_CONCAT(_PEGPUEvent_, __LINE__)((__CommandList), (__Name))
	#define PE_GPU_EVENT_SCOPE_IF(__CommandList, __Name, __Enabled) \
		::PigeonEngine::EGPUEventScope PE_PROFILER_CONCAT(_PEGPUEvent_, __LINE__)((__CommandList), (__Name), (__Enabled))

#else

	#define PE_GPU_EVENT_SCOPE(__CommandList, __Name)
	#define PE_GPU_EVENT_SCOPE_IF(__CommandList, __Name, __Enabled)

#endif

};
