#pragma once

#include <CoreMinimal.h>
#include <Renderer/RenderPass.h>

namespace PigeonEngine
{

	class IRRHIDevice;
	class IRCommandList;

	/*
	* One recorder's share of a stage: a half open item range of one pass instance.
	*
	* A task is the scheduling unit, not a draw. The pass interprets its items, so the same
	* task shape serves a graphics pass, a per primitive compute pass and a future ray tracing
	* pass without the scheduler knowing which one it is.
	*/
	struct FRecordTask
	{
		const FRenderPass*			Pass		= nullptr;
		const FPassViewInstance*	Instance	= nullptr;
		UINT32						ItemBegin	= 0u;
		UINT32						ItemEnd		= 0u;
	};

	/*
	* Splits one stage's tasks across recorder streams.
	*
	* Every recorder owns one command stream per stage; the streams are closed by this thread
	* and handed to the renderer in submit order. The stage sync stream comes first, then the
	* recorder streams. The RHI thread replays the sync stream and then the recorder streams
	* in parallel, so the split is what decides the replay parallelism.
	*
	* Recording is serial on this thread: a command is a packet append, not a native call, so
	* the split exists to give the RHI lanes independent streams rather than to shorten the
	* append itself. A stage also owns one sync stream, recorded before the recorder streams
	* with IMMEDIATE state tracking; recorder streams run with EXTERNAL state and never touch
	* IRRHIResource::CurrentState.
	*/
	class FRenderRecordScheduler final
	{
	public:
		FRenderRecordScheduler();
		~FRenderRecordScheduler();

		FRenderRecordScheduler(const FRenderRecordScheduler&) = delete;
		FRenderRecordScheduler& operator=(const FRenderRecordScheduler&) = delete;

	public:
		// InRecorderNum is how many streams a stage is split into. 1 records the whole stage
		// into one stream, which is the D3D11 path.
		void	Initialize(IRRHIDevice* InDevice, UINT32 InRecorderNum);
		void	Shutdown();

		void	BeginFrame(FFrameRenderData& InFrameData);
		void	EndFrame();

		// Runs one stage. InRecordSync is called on the stage's sync stream before any task
		// stream is recorded; it applies the stage's transitions and clears.
		void	ExecuteStage(ERenderPassStageType InStage, const TArray<FRecordTask>& InTasks
			, const TFunction<void(IRCommandList*)>& InRecordSync);

		PE_NODISCARD const TArray<IRCommandList*>&	GetRecordedLists() const { return RecordedLists; }
		PE_NODISCARD UINT32							GetRecorderNum() const { return RecorderNum; }

	private:
		void	RecordOneTask(FPassViewContext& InOutContext, const FRecordTask& InTask) const;

	private:
		IRRHIDevice*			Device		= nullptr;
		FFrameRenderData*		FrameData	= nullptr;
		UINT32					RecorderNum	= 1u;
		TArray<IRCommandList*>	RecordedLists;

	};

}	// namespace PigeonEngine
