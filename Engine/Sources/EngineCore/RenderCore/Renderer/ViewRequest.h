#pragma once

#include <CoreMinimal.h>
#include <PigeonBase/Object/Component/ViewDescription.h>
#include <Renderer/ScenePass.h>

namespace PigeonEngine
{

	/*
	* One view a render thread consumer asks the frame to run.
	*
	* A request is how a Pass or a render thread system - the water simulation, a reflection
	* capture, the editor preview - states that it needs a view without a scene component on
	* the game thread. Key identifies the request across frames: the same key reuses the same
	* view and its targets, which is what makes an on-request capture cost nothing while idle.
	*/
	struct FViewRequest
	{
		UINT64					Key				= 0ull;
		EName					Name;
		FRenderViewDescription	Description;
		// TRUE on the frame the requester needs a fresh image. An idle request keeps its
		// targets and records nothing.
		BOOL32					bRequestRender	= FALSE;
	};

	// Stable key for a request owned by a pass: (owner type, request name). A render thread
	// system that is not a pass uses its own identity as the owner.
	PE_NODISCARD inline UINT64 MakeViewRequestKey(const ERenderPassType InOwnerType, const EName& InName)
	{
		const UINT64 OwnerBits = static_cast<UINT64>(InOwnerType) << 40u;
		const UINT64 NameBits = static_cast<UINT64>(InName.GetIndex());
		return (OwnerBits ^ (NameBits * 1099511628211ull));
	}

	// The same key for a request owned per scene object: one capture view per water body, stable
	// across frames so its targets survive while the request stays idle.
	PE_NODISCARD inline UINT64 MakeViewRequestKey(const ERenderPassType InOwnerType, const ObjectIdentityType InIdentity)
	{
		const UINT64 OwnerBits = static_cast<UINT64>(InOwnerType) << 40u;
		return (OwnerBits ^ (static_cast<UINT64>(InIdentity) * 1099511628211ull));
	}

}	// namespace PigeonEngine
