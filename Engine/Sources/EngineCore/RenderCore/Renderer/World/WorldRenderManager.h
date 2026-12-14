#pragma once

#include <CoreMinimal.h>
#include <EngineCommon.h>

namespace PigeonEngine
{

	class RScene;
	class RSceneRenderer;
	class FRenderPass;
	class RWorldRenderManager;

	enum EWorldOutputStateType : UINT8
	{
		WORLD_OUTPUT_STATE_DISABLED = 0,
		WORLD_OUTPUT_STATE_PAUSED,
		WORLD_OUTPUT_STATE_PENDING,
		WORLD_OUTPUT_STATE_READY,
		WORLD_OUTPUT_STATE_FAILED
	};

	struct FWorldOutputStatus
	{
		EWorldOutputStateType	State = EWorldOutputStateType::WORLD_OUTPUT_STATE_DISABLED;
		// Whether this frame's output can be drawn. A frozen image counts; a body that never
		// produced one does not.
		BOOL32					bHasDrawableOutput = FALSE;
	};

	struct FWorldRenderRequest
	{
		EName	Key;
		BOOL32	bRequested = FALSE;
	};

	struct FWorldFrameContext
	{
		RScene*			Scene = nullptr;
		RSceneRenderer*	Renderer = nullptr;
		UINT64			FrameIndex = 0ull;
		FLOAT			DeltaTime = 0.f;
	};

	/*
	* A world level render feature: it owns the world state, declares the world passes the
	* manager runs, and publishes the output status a view pass reads.
	*/
	class IWorldRenderFeature
	{
	public:
		virtual ~IWorldRenderFeature() = default;

		virtual void Init(RWorldRenderManager& InManager) = 0;
		virtual void Uninit(RWorldRenderManager& InManager) = 0;

		virtual void BeginWorldFrame(const FWorldFrameContext& InContext, TArray<FWorldRenderRequest>& OutRequests)
		{
			(void)InContext;
			(void)OutRequests;
		}
	};

	/*
	* The world level pass registry and feature list. A pass registered here runs once per
	* world frame and owns no view. RenderThread only.
	*/
	class RWorldRenderManager final
	{
	public:
		RWorldRenderManager() = default;
		~RWorldRenderManager();
		RWorldRenderManager(const RWorldRenderManager&) = delete;
		RWorldRenderManager& operator=(const RWorldRenderManager&) = delete;

		void Init(RScene* InScene);
		void Uninit();

		void RegisterFeature(IWorldRenderFeature* InFeature);
		void UnregisterFeature(IWorldRenderFeature* InFeature);
		void RegisterPass(TUniquePtr<FRenderPass> InPass);

		// Collects the frame's root requests from every feature. Re-entering with the same
		// FrameIndex does nothing.
		void BeginWorldFrame(const FWorldFrameContext& InContext);
		void CollectPasses(TArray<const FRenderPass*>& OutPasses) const;
		void CollectRequestedPasses(TArray<const FRenderPass*>& OutPasses) const;
		PE_NODISCARD BOOL32 IsPassRequested(const FRenderPass& InPass) const;

		// The frame's world output statuses. A feature publishes them while it prepares; a
		// view pass reads them through this one query instead of reaching into the feature.
		void PublishOutputStatus(const EName& InOutputKey, const FWorldOutputStatus& InStatus);
		PE_NODISCARD FWorldOutputStatus GetOutputStatus(const EName& InOutputKey) const;

		PE_NODISCARD RScene* GetScene() const { return Scene; }

	private:
		RScene*							Scene = nullptr;
		TArray<IWorldRenderFeature*>	Features;
		TArray<TUniquePtr<FRenderPass>>	Passes;
		TArray<FWorldRenderRequest>		FrameRequests;
		TMap<EName, FWorldOutputStatus>	OutputStatuses;
		UINT64							LastFrameIndex = 0ull;
		BOOL32							bHasFrame = FALSE;
	};

}	// namespace PigeonEngine
