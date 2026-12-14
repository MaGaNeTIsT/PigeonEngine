#pragma once

#include <CoreMinimal.h>
#include <MultiThread/Thread.h>
#include <MultiThread/Event.h>
#include <MultiThread/Atomic.h>
#include <MultiThread/Mutex.h>

namespace PigeonEngine
{

	class IRRHIDevice;
	class RScene;
	class RSceneRenderer;

	/*
	* RenderThread worker.
	*
	* Frame layout (executed each engine update tick):
	*   GameThread:
	*     World.Tick, WaitForRenderIdle, SwapCommandSlots, KickRender
	*   RenderThread:
	*     BeginFramePacket, resource commands, InitNewFrame, AcquireFrameSlot,
	*     SceneRenderer.Render (records the command streams), EndFramePacket,
	*     signals RenderDoneEvent
	*   RHIThread:
	*     replays the packet, submits, waits the frame fence and presents
	*
	* The first call to WaitForRenderIdle returns immediately because
	* RenderDoneEvent is constructed in the signaled state.
	*/
	class RRenderThread final
	{
	public:
		using FAfterRenderCallback = TFunction<void()>;

		RRenderThread(IRRHIDevice* InRenderDevice, RScene* InScene, RSceneRenderer* InSceneRenderer);
		~RRenderThread();

		RRenderThread(const RRenderThread&) = delete;
		RRenderThread(RRenderThread&&) = delete;
		RRenderThread& operator=(const RRenderThread&) = delete;
		RRenderThread& operator=(RRenderThread&&) = delete;

		// Spawns the worker thread. No-op if already started.
		void Start();

		// Signals stop and joins the worker. Safe to call multiple times;
		// also called automatically by the destructor.
		void Stop();

		// GameThread -> RenderThread: signal that BackSlot/FrontSlot have
		// been swapped and the worker can render the freshly-published frame.
		void KickRender();

		// GameThread -> RenderThread: block until the previous frame's
		// Present has retired. Must be called once per frame before
		// SwapCommandSlots so that the RenderThread is no longer reading
		// the FrontSlot when GameThread reuses it as the next BackSlot.
		void WaitForRenderIdle();

		// GameThread -> RenderThread: asks the next frame to rebuild the swap chain and
		// the views' targets before it opens. The latest request wins, and the game
		// thread keeps owning the window, input and viewport state it updates.
		void RequestResize(UINT32 InWidth, UINT32 InHeight);

		// Optional callback invoked between SceneRenderer.Render and Present
		// on the RenderThread. Used by editor builds to draw ImGui without
		// touching the immediate context from the GameThread.
		void SetAfterRenderCallback(const FAfterRenderCallback& InCallback);

		// Optional callback invoked after the device frame opened and before the main scene
		// records, on the RenderThread. Secondary renderers use it to record their own frame
		// inside the same device frame; see IEngineFrameRenderer.
		void SetPreSceneRenderCallback(const FAfterRenderCallback& InCallback);

		BOOL8 IsRunning() const;

	private:
		void WorkerEntry();
		// Consumes the latest resize request at the frame boundary, before the device
		// frame opens: the swap chain and the views' targets are rebuilt there.
		void ApplyPendingResize();

	private:
		IRRHIDevice*			RenderDevice;
		RScene*					Scene;
		RSceneRenderer*			SceneRenderer;
		EThread					Worker;
		EEvent					GameDoneEvent;
		EEvent					RenderDoneEvent;
		FAfterRenderCallback	PreSceneRenderCallback;
		FAfterRenderCallback	AfterRenderCallback;
		TAtomic<BOOL8>			bStopRequested;
		BOOL8					bStarted;
		EMutex					ResizeMutex;
		UINT32					PendingResizeWidth	= 0u;
		UINT32					PendingResizeHeight	= 0u;
		BOOL8					bResizePending		= FALSE;
	};

};
