#include "ViewWorkList.h"
#include <RenderProxy/BaseSceneProxy.h>

namespace PigeonEngine
{

	void RViewWorkBounds::Reset()
	{
		Bounds		= EBoundAABB(Vector3::Zero(), Vector3::Zero(), FALSE);
		bComplete	= TRUE;
	}

	void RViewWorkBounds::Add(const Vector3& InMin, const Vector3& InMax)
	{
		Bounds += EBoundAABB(InMin, InMax, TRUE);
	}

	void RViewWorkBounds::MarkUnknown()
	{
		// The primitive is collected, but its geometry cannot be bounded. The union no longer
		// describes everything the list holds, and a fit built from it could clip the primitive.
		bComplete = FALSE;
	}

	void RViewWorkList::Reset()
	{
		// SetNum(0) keeps the allocation: a view's primitive count is roughly stable from frame
		// to frame, so the storage the previous frame grew is the one this frame wants.
		Items.SetNum(0);
	}

	void RViewWorkList::Add(RBaseSceneProxy* InWorkItem, const EShaderInstance* InShaderInstanceOverride)
	{
		if (!InWorkItem)
		{
			return;
		}
		RViewWorkItem& Item = Items.AddDefaultGetRef();
		Item.WorkItem				= InWorkItem;
		Item.Identity				= InWorkItem->GetUniqueID();
		Item.ShaderInstanceOverride	= InShaderInstanceOverride;
		// The sort groups by the instance the view actually uses. A view override wins;
		// otherwise the item states its own key: a material primitive answers with its primary
		// report, and an item without a material answers with null.
		Item.SortKey				= ((InShaderInstanceOverride != nullptr)
			? InShaderInstanceOverride : InWorkItem->GetMaterialSortKey());
	}

	UINT32 RViewWorkList::Num() const
	{
		return Items.Num<UINT32>();
	}

	BOOL32 RViewWorkList::IsEmpty() const
	{
		return ((Items.Num<UINT32>() == 0u) ? TRUE : FALSE);
	}

	TArray<RViewWorkItem>& RViewWorkList::GetItems()
	{
		return Items;
	}

	const TArray<RViewWorkItem>& RViewWorkList::GetItems() const
	{
		return Items;
	}

	RViewWorkItem& RViewWorkList::operator[](const UINT32 InIndex)
	{
		return Items[InIndex];
	}

	const RViewWorkItem& RViewWorkList::operator[](const UINT32 InIndex) const
	{
		return Items[InIndex];
	}

}	// namespace PigeonEngine
