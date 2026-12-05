#pragma once
#include "Main.h"
#include "FrameRenderer.h"
#include <Base/DataStructure/BuiltInType.h>
#include <Base/DataStructure/BaseType.h>
#include <Base/Timer/Timer.h>
#include <Base/DataStructure/ObjectBase.h>

namespace PigeonEngine
{
	// One device's descriptor budget snapshot. Defined by the RHI types; the engine only carries
	// it from the active back-end to whoever asked.
	struct RRHIDescriptorStats;

	struct RResolutionItem
	{
		UINT32 Width;
		UINT32 Height;
		BOOL32 operator==(const RResolutionItem& InOther) const
		{
			return (Width == InOther.Width && Height == InOther.Height);
		}
	};

	// How much of the engine a controlled restart rebuilds. Session keeps the device, the
	// renderer and every GPU resource; Engine tears them all down and recreates them, which
	// is the form the editor uses after a backend or configuration change.
	enum class EEngineRestartScopeType : UINT8
	{
		ENGINE_RESTART_SCOPE_SESSION	= 0,
		ENGINE_RESTART_SCOPE_ENGINE		= 1
	};

	class EMainManager : public EManagerBase
	{
	public:
		virtual void	Initialize() override;
		virtual void	ShutDown() override;
		void			SetInitializer(HWND hWnd);
		void			UpdateManager();
	public:
		/*
		* Asset manager registration. A registered manager is initialized during
		* EMainManager::Initialize and shut down in reverse registration order during
		* ShutDown, which is what gives every asset an owner that is torn down before the
		* device goes away.
		*
		* Registration is explicit rather than done by the manager's own constructor: it keeps
		* the construction of every manager inside the engine lifetime, so a manager can never
		* be built - and therefore never create shared state - before Main starts.
		*/
		void			RegisterAssetManager(EManagerBase* InManager);
		void			UnregisterAssetManager(EManagerBase* InManager);
		/*
		* Secondary frame renderers. See IEngineFrameRenderer for what the two calls mean and
		* when they run. The editor asset previews register here in Initialize and unregister
		* in Shutdown, so the registry never outlives the renderer it names.
		*/
		void			RegisterFrameRenderer(IEngineFrameRenderer* InRenderer);
		void			UnregisterFrameRenderer(IEngineFrameRenderer* InRenderer);
		// RenderThread: forwards a replaced shader to every registered secondary renderer, so
		// their derived state is dropped together with the main renderer's.
		void			NotifyFrameRenderersShaderReplaced(const EName& InShaderName);
		/*
		* TRUE between Initialize and the end of ShutDown. Render resources assert on it: a
		* resource may not outlive EMainManager. This is an assertion only, it never changes
		* behaviour - releasing a resource is the same call inside and outside the window.
		*/
		PE_NODISCARD BOOL32	IsEngineLifetimeActive() const { return bEngineLifetimeActive; }
	public:
		void			Init();
		void			Uninit();
		void			Update();
		void			FixedUpdate();
		void			Draw();

	public:
		// Queues a controlled restart. The main loop performs it at the next frame boundary,
		// outside Update/Draw, so no frame is recorded against state that is being torn down.
		BOOL32			RequestRestart(EEngineRestartScopeType InScope);
		// Main loop: performs a queued restart. FALSE means the engine could not come back.
		BOOL32			ProcessRestartRequest();
		// TRUE once the device reported an unrecoverable loss. The main loop stops and the
		// normal teardown runs; there is no rebuild after a loss.
		PE_NODISCARD BOOL32	IsDeviceLost() const { return bDeviceLost; }
#if ENGINE_EDITOR_ONLY
		// Debug entry: asks the active back-end to report a loss through the normal detection
		// path, so the shutdown can be exercised on demand. The editor calls this rather than
		// the device: which back-end is live is the engine's answer, not the editor's.
		void			SimulateDeviceLost();
		// Descriptor budget snapshot of the active back-end, for the diagnostics panel. Same
		// rule as above: the editor reads numbers through the engine, never the device object.
		void			GetDescriptorStats(RRHIDescriptorStats& OutStats) const;
#endif

	public:
#if ENGINE_EDITOR_ONLY
		void            EditorInit();
		void            EditorUpdate();
#endif

	public:
		HWND						GetWindowHandle();
		const Vector2Int&			GetWindowSize() const;
		const EBaseTimer&			GetWindowTimer();
		const EGameTimer*			GetGameTimer();
		// Active RHI device (D3D11 or D3D12 depending on ENGINE_GRAPHICS_API).
		class IRRHIDevice*			GetRenderDevice() const { return RenderDevice; }
		// The frame renderer. Proxies reach the pipeline state cache and the per frame
		// parameter block through it, so neither has to be a singleton of its own.
		class RSceneRenderer*		GetSceneRenderer() const { return SceneRenderer; }
		// The renderer that is recording passes right now. The main scene and the editor's
		// asset previews are recorded one after another on the render thread, and a proxy
		// binds the blocks of whichever renderer is drawing it. Reading the main renderer
		// unconditionally is wrong for a preview: the main renderer's current view is null
		// until the main scene records, so the preview's ViewParams would never be bound and
		// every vertex would collapse into one point - a black panel with nothing reported.
		// Nothing published falls back to the main scene, which is the only renderer there is
		// for the runtime build and for the frames before the first Render call.
		class RSceneRenderer*		GetActiveSceneRenderer() const { return (ActiveSceneRenderer != nullptr) ? ActiveSceneRenderer : SceneRenderer; }
		void						SetActiveSceneRenderer(class RSceneRenderer* InRenderer) { ActiveSceneRenderer = InRenderer; }

		// Phase 2 transition: the per-frame command list set by SceneRenderer
		// at the start of Render() and cleared at the end. Proxies pick it up
		// during their Bind / Draw without changing all signatures.
		class IRCommandList*		GetActiveCommandList() const { return ActiveCommandList; }
		void						SetActiveCommandList(class IRCommandList* InCmdList) { ActiveCommandList = InCmdList; }

	public:
		void							GatherSupportedResolutions();
		void							ApplyResolution(UINT32 InWidth, UINT32 InHeight, BOOL32 InIsFullscreen);
		void							OnWindowResized(UINT32 InNewWidth, UINT32 InNewHeight);
		const TArray<RResolutionItem>&	GetSupportedResolutions() const;
		BOOL32							GetIsFullscreen() const;

	private:
		HWND						WindowHandle;
		Vector2Int					WindowSize;
		UINT32						GraphicDepth;
		UINT32						FrameRate;
		EBaseTimer					WindowTimer;
		BOOL32						bWindowed;
		EGameTimer*					GameTimer			= nullptr;
	private:
		TArray<RResolutionItem>		SupportedResolutions;
		BOOL32						bPendingResize      = FALSE;
		UINT32						PendingResizeWidth  = 0u;
		UINT32						PendingResizeHeight = 0u;
		BOOL32						bIsFullscreen       = FALSE;
	private:
		class FPhysicsManager*				PhysicsManager				= nullptr;

		// Render region START
		class IRRHIDevice*					RenderDevice					= nullptr;
		class IRCommandList*				ActiveCommandList				= nullptr;
		class RScene*						RenderScene						= nullptr;
		class RSceneRenderer*				SceneRenderer					= nullptr;
		class RSceneRenderer*				ActiveSceneRenderer				= nullptr;
		class RRenderThread*				RenderThread					= nullptr;
		// Render region END

#if ENGINE_EDITOR_ONLY
		class CImGUIManager*				ImGUIManager					= nullptr;
		class CAssimpManager*				AssimpManager					= nullptr;
		class EEditorManager*               EditorManager					= nullptr;
		class EEditorGlobalPanel*			EditorGlobalPanel				= nullptr;
		class EEditorProfilerPanel*			EditorProfilerPanel			= nullptr;
#endif
		class EClassTypeRegisterManager*	ClassTypeRegisterManager		= nullptr;
		class EClassFactoryRegisterManager*	ClassFactoryRegisterManager	= nullptr;

		class EWorldManager*                WorldManager					= nullptr;
		// Owns the navigation providers the world's navigation volumes published. Initialized
		// after the world and torn down after it, so a provider never outlives the actors that
		// asked for it.
		class ENavigationManager*			NavigationManager				= nullptr;

		class EMessageManager*				MessageManager = nullptr;

		/*
		* Asset managers, in registration order. Shut down in reverse: a manager registered
		* later may hold references into one registered earlier.
		*/
		TArray<class EManagerBase*>			AssetManagers;
		// Secondary frame renderers, in registration order. Read on the render thread inside
		// the frame callbacks and written on the game thread between frames, never at the same
		// time - the frame boundary is a handshake between the two threads.
		TArray<IEngineFrameRenderer*>		FrameRenderers;
		BOOL32								bEngineLifetimeActive = FALSE;

		// Restart request state. A request is only a flag until the main loop reaches its
		// frame boundary; the scope says how much of the engine that boundary rebuilds.
		BOOL32								bRestartRequested = FALSE;
		EEngineRestartScopeType				PendingRestartScope = EEngineRestartScopeType::ENGINE_RESTART_SCOPE_SESSION;
		// Class and factory metadata is process wide and registered once. A soft restart
		// reuses it instead of running the register functions a second time.
		BOOL32								bClassTypesRegistered = FALSE;
		// Set when the render device reports an unrecoverable loss. The engine does not try
		// to rebuild after it: the main loop stops and the normal teardown runs.
		BOOL32								bDeviceLost = FALSE;

		// Releases every registered manager. Split out so Initialize's failure path and
		// ShutDown run the same teardown.
		void			ShutDownAssetManagers();
		// Game thread: records the loss and stops the render thread so the main loop can
		// leave before any further frame is recorded.
		void			HandleDeviceLost();

	public:
		static LRESULT HandleMsg(HWND hWnd, UINT32 msg, WPARAM wParam, LPARAM lParam);

		CLASS_MANAGER_SINGLETON_BODY(EMainManager)

	};
};
