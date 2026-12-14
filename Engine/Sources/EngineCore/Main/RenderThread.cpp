#include "RenderThread.h"
#include <RHI/IRRHIDevice.h>
#include <Renderer/RenderScene.h>
#include <Renderer/SceneRenderer.h>
#include <RenderResourceLifetime.h>
#include <Development/Profiler.h>

namespace PigeonEngine
{

	RRenderThread::RRenderThread(IRRHIDevice* InRenderDevice, RScene* InScene, RSceneRenderer* InSceneRenderer)
		: RenderDevice(InRenderDevice)
		, Scene(InScene)
		, SceneRenderer(InSceneRenderer)
		, Worker(EString("PigeonRenderThread"))
		, GameDoneEvent(FALSE)
		, RenderDoneEvent(TRUE)		// initially signaled so the first WaitForRenderIdle returns immediately
		, bStopRequested(FALSE)
		, bStarted(FALSE)
	{
	}

	RRenderThread::~RRenderThread()
	{
		Stop();
	}

	void RRenderThread::Start()
	{
		if (bStarted)
		{
			return;
		}
		bStopRequested.Store(FALSE);
		bStarted = TRUE;
		Worker.Start([this]() -> void
		{
			this->WorkerEntry();
		});
	}

	void RRenderThread::Stop()
	{
		if (!bStarted)
		{
			return;
		}
		bStopRequested.Store(TRUE);
		// Wake the worker so it can observe the stop flag even if no game
		// frame is currently in flight.
		GameDoneEvent.Signal();
		Worker.Join();
		bStarted = FALSE;
	}

	void RRenderThread::KickRender()
	{
		GameDoneEvent.Signal();
	}

	void RRenderThread::WaitForRenderIdle()
	{
		RenderDoneEvent.Wait();
		RenderDoneEvent.Reset();
	}

	void RRenderThread::RequestResize(UINT32 InWidth, UINT32 InHeight)
	{
		if ((InWidth == 0u) || (InHeight == 0u))
		{
			return;
		}
		EScopedLock Lock(ResizeMutex);
		PendingResizeWidth = InWidth;
		PendingResizeHeight = InHeight;
		bResizePending = TRUE;
	}

	void RRenderThread::ApplyPendingResize()
	{
		UINT32 Width = 0u;
		UINT32 Height = 0u;
		{
			EScopedLock Lock(ResizeMutex);
			if (bResizePending == FALSE)
			{
				return;
			}
			Width = PendingResizeWidth;
			Height = PendingResizeHeight;
			bResizePending = FALSE;
		}

		// The device resize is a sync command on the RHI thread and returns once every
		// earlier packet retired. The targets are rebuilt after it so they are created
		// against the size the swap chain now has.
		if ((SceneRenderer != nullptr) && (RenderDevice->ResizeSwapChain(Width, Height) != FALSE))
		{
			SceneRenderer->RebuildTargets(Width, Height);
		}
	}

	void RRenderThread::SetAfterRenderCallback(const FAfterRenderCallback& InCallback)
	{
		AfterRenderCallback = InCallback;
	}

	void RRenderThread::SetPreSceneRenderCallback(const FAfterRenderCallback& InCallback)
	{
		PreSceneRenderCallback = InCallback;
	}

	BOOL8 RRenderThread::IsRunning() const
	{
		return bStarted;
	}

	void RRenderThread::WorkerEntry()
	{
		while (!bStopRequested.Load())
		{
			GameDoneEvent.Wait();
			GameDoneEvent.Reset();

			if (bStopRequested.Load())
			{
				break;
			}

			// A lost device never signals its fences: the frame below would wait forever.
			// Answer the game thread's idle wait and leave the loop; ShutDown does the rest.
			if (RenderDevice->IsDeviceLost() != FALSE)
			{
				RenderDoneEvent.Signal();
				break;
			}

			// A resize is a frame boundary operation: the swap chain and the views'
			// targets are rebuilt before BeginFramePacket captures the back buffer and the
			// frame's slot. The game thread has already updated the viewport state it
			// owns, so the rebuilt targets and the frame agree on the new size.
			ApplyPendingResize();

			// Starts the frame. The slot is leased later, explicitly once the resolve below
			// finishes; uploads recorded until then are buffered instead of touching the
			// slot's region.
			RenderDevice->BeginFramePacket();
			RenderDevice->BeginDeferredUploads();

			// Render tier resources are created and destroyed here, before the scene
			// commands run: a proxy added in the same frame then finds the resource its
			// asset asked for already built. This has its own trace because the game thread
			// waits for the frame's RenderDoneEvent and that wait would otherwise carry the
			// cost unseen.
			{
				PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_RESOURCE_COMMANDS);
				RRenderResourceManager::GetManagerSingleton()->DoCommands();
			}

			// Covers the rendered frame from command recording through the packet handover:
			// scene passes, the ImGui replay and the frame's submission. The guard lives to
			// the end of the loop body.
			PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_THREAD);
			{
				PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_INIT_NEW_FRAME);
				SceneRenderer->InitNewFrame();
			}
			// Secondary renderers record after the main resolve but before the main scene
			// records, so the overlay the main pass submits this frame samples what they wrote
			// this frame rather than the previous one. Keeping them after the resolve is what
			// lets their first upload share the same deferred flush as the main frame.
			if (PreSceneRenderCallback.IsValid())
			{
				PreSceneRenderCallback();
			}
			{
				// Everything above is CPU-only resolve. The uploads and the record pass need
				// the slot, so the GPU backpressure wait is taken here and overlaps that
				// resolve instead of sitting at the frame boundary.
				PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_ACQUIRE_SLOT);
				RenderDevice->AcquireFrameSlot();
			}
			{
				// The slot is leased: write the resolve-time uploads into its region now.
				PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_UPLOAD);
				RenderDevice->FlushDeferredUploads();
			}
			SceneRenderer->Render();
			if (AfterRenderCallback.IsValid())
			{
				PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_AFTER);
				AfterRenderCallback();
			}
			{
				// Submission, the fence wait and present run on the RHI thread now; EndFramePacket
				// hands the frame packet over and advances the slot.
				PE_PROFILE_SCOPE(PROFILER_SCOPE_RENDER_END_FRAME);
				RenderDevice->EndFramePacket();
			}

			RenderDoneEvent.Signal();
		}
	}

};
