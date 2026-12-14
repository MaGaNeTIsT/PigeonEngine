#include "WorldRenderManager.h"

#include <Renderer/RenderPass.h>

namespace PigeonEngine
{

	RWorldRenderManager::~RWorldRenderManager()
	{
		Uninit();
		Passes.SetNum(0);
	}

	void RWorldRenderManager::Init(RScene* InScene)
	{
		// A soft restart calls Init after Uninit, so the previous registration is dropped first.
		Uninit();
		Scene = InScene;
	}

	void RWorldRenderManager::Uninit()
	{
		// Features are dropped so a soft restart can register them again. The passes stay
		// alive: a pass owns per-frame request bookkeeping that has to survive the restart.
		Features.SetNum(0);
		FrameRequests.SetNum(0);
		OutputStatuses.Empty();
		LastFrameIndex = 0ull;
		bHasFrame = FALSE;
		Scene = nullptr;
	}

	void RWorldRenderManager::RegisterFeature(IWorldRenderFeature* InFeature)
	{
		if ((InFeature != nullptr) && (Features.Contains(InFeature) == FALSE))
		{
			Features.Add(InFeature);
		}
	}

	void RWorldRenderManager::UnregisterFeature(IWorldRenderFeature* InFeature)
	{
		Features.Remove(InFeature);
	}

	void RWorldRenderManager::RegisterPass(TUniquePtr<FRenderPass> InPass)
	{
		if (InPass)
		{
			Passes.Add(EMemory::Move(InPass));
		}
	}

	void RWorldRenderManager::CollectPasses(TArray<const FRenderPass*>& OutPasses) const
	{
		for (UINT32 Index = 0u, Num = Passes.Num<UINT32>(); Index < Num; Index++)
		{
			const FRenderPass* Pass = Passes[Index].get();
			if (Pass != nullptr)
			{
				OutPasses.Add(Pass);
			}
		}
	}

	void RWorldRenderManager::BeginWorldFrame(const FWorldFrameContext& InContext)
	{
		if (Scene == nullptr)
		{
			return;
		}
		// A repeated call for the same world frame is a no-op: the features run once.
		if ((bHasFrame != FALSE) && (LastFrameIndex == InContext.FrameIndex))
		{
			return;
		}
		LastFrameIndex = InContext.FrameIndex;
		bHasFrame = TRUE;
		FrameRequests.SetNum(0);
		OutputStatuses.Empty();
		for (UINT32 Index = 0u, Num = Features.Num<UINT32>(); Index < Num; Index++)
		{
			IWorldRenderFeature* Feature = Features[Index];
			if (Feature != nullptr)
			{
				Feature->BeginWorldFrame(InContext, FrameRequests);
			}
		}
	}

	void RWorldRenderManager::CollectRequestedPasses(TArray<const FRenderPass*>& OutPasses) const
	{
		for (UINT32 Index = 0u, Num = Passes.Num<UINT32>(); Index < Num; Index++)
		{
			const FRenderPass* Pass = Passes[Index].get();
			if ((Pass != nullptr) && (IsPassRequested(*Pass) != FALSE))
			{
				OutPasses.Add(Pass);
			}
		}
	}

	BOOL32 RWorldRenderManager::IsPassRequested(const FRenderPass& InPass) const
	{
		const FRenderPassDesc& PassDesc = InPass.GetPassDesc();
		// A dependency pass is pulled in by a frame read, never by a root request.
		if ((PassDesc.bIsDependencyPass != FALSE) || (PassDesc.PassName == nullptr))
		{
			return FALSE;
		}
		const EName PassName(PassDesc.PassName);
		for (UINT32 Index = 0u, Num = FrameRequests.Num<UINT32>(); Index < Num; Index++)
		{
			if ((FrameRequests[Index].Key == PassName) && (FrameRequests[Index].bRequested != FALSE))
			{
				return TRUE;
			}
		}
		return FALSE;
	}

	void RWorldRenderManager::PublishOutputStatus(const EName& InOutputKey, const FWorldOutputStatus& InStatus)
	{
		FWorldOutputStatus* Existing = OutputStatuses.FindValueAsPtr(InOutputKey);
		if (Existing != nullptr)
		{
			*Existing = InStatus;
		}
		else
		{
			OutputStatuses.Add(InOutputKey, InStatus);
		}
	}

	FWorldOutputStatus RWorldRenderManager::GetOutputStatus(const EName& InOutputKey) const
	{
		const FWorldOutputStatus* Found = OutputStatuses.FindValueAsPtr(InOutputKey);
		return ((Found != nullptr) ? *Found : FWorldOutputStatus());
	}

}	// namespace PigeonEngine
