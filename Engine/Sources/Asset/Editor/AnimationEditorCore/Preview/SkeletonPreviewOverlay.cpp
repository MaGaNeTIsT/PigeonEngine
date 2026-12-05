#include <Editor/AnimationEditorCore/Preview/SkeletonPreviewOverlay.h>

#if ENGINE_EDITOR_ONLY

#include <Editor/PreviewScene/AssetPreviewScene.h>
#include <cstdio>

namespace PigeonEngine
{

	void FSkeletonPreviewOverlay::DrawToggle()
	{
		ImGui::PushID(this);
		ImGui::Checkbox("Skeleton", &m_bVisible);
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("Show bone lines; click a bone in the preview to inspect it.");
		}
		ImGui::PopID();
	}

	void FSkeletonPreviewOverlay::ClearSelection()
	{
		m_SelectedBoneName = EString();
	}

	BOOL32 FSkeletonPreviewOverlay::IsVisible() const
	{
		return m_bVisible;
	}

	void FSkeletonPreviewOverlay::Draw(const EAssetPreviewScene& InScene
		, const ImVec2& InImageMin, const ImVec2& InImageSize)
	{
		if ((m_bVisible == FALSE) || (InImageSize.x <= 0.0f) || (InImageSize.y <= 0.0f))
		{
			return;
		}

		INT32 SelectedBoneIndex = InScene.FindPreviewBoneIndex(m_SelectedBoneName);
		if (SelectedBoneIndex < 0)
		{
			m_SelectedBoneName = EString();
		}

		// ImGui::Image alone has no stable item ID for hover/click. Put an invisible button
		// over the same rect; it also leaves the cursor at the image bottom.
		ImGui::SetCursorScreenPos(InImageMin);
		ImGui::PushID(this);
		ImGui::InvisibleButton("##skeleton_pick", InImageSize);
		const BOOL32 bImageClicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
		ImGui::PopID();
		if (bImageClicked != FALSE)
		{
			const ImGuiIO& IO = ImGui::GetIO();
			const FLOAT LocalX = IO.MousePos.x - InImageMin.x;
			const FLOAT LocalY = IO.MousePos.y - InImageMin.y;
			INT32 PickedBoneIndex = -1;
			if (InScene.PickPreviewBone(LocalX, LocalY, InImageSize, PickedBoneIndex) != FALSE)
			{
				EString PickedName;
				if (InScene.GetPreviewBoneName(PickedBoneIndex, PickedName) != FALSE)
				{
					m_SelectedBoneName = PickedName;
					SelectedBoneIndex = PickedBoneIndex;
				}
			}
			else
			{
				m_SelectedBoneName = EString();
				SelectedBoneIndex = -1;
			}
		}

		ImDrawList* DrawList = ImGui::GetWindowDrawList();
		DrawList->PushClipRect(InImageMin, ImVec2(InImageMin.x + InImageSize.x, InImageMin.y + InImageSize.y)
			, true);

		const INT32 BoneCount = InScene.GetPreviewBoneCount();
		for (INT32 BoneIndex = 0; BoneIndex < BoneCount; BoneIndex++)
		{
			ImVec2 BonePoint;
			FLOAT BoneDepth = 0.0f;
			BOOL32 bBoneInside = FALSE;
			if (InScene.ProjectPreviewBoneToImage(BoneIndex, InImageSize, BonePoint, BoneDepth, bBoneInside) == FALSE)
			{
				continue;
			}
			const ImVec2 ScreenBone(InImageMin.x + BonePoint.x, InImageMin.y + BonePoint.y);
			const INT32 ParentIndex = InScene.GetPreviewBoneParent(BoneIndex);
			const BOOL32 bSelected = ((BoneIndex == SelectedBoneIndex)
				|| (ParentIndex == SelectedBoneIndex)) ? TRUE : FALSE;
			const ImU32 BoneColor = ((bSelected != FALSE) ? IM_COL32(255, 205, 90, 255)
				: IM_COL32(80, 220, 255, 190));
			if (ParentIndex >= 0)
			{
				ImVec2 ParentPoint;
				FLOAT ParentDepth = 0.0f;
				BOOL32 bParentInside = FALSE;
				if (InScene.ProjectPreviewBoneToImage(ParentIndex, InImageSize, ParentPoint, ParentDepth
					, bParentInside) != FALSE)
				{
					const ImVec2 ScreenParent(InImageMin.x + ParentPoint.x, InImageMin.y + ParentPoint.y);
					DrawList->AddLine(ScreenParent, ScreenBone, BoneColor
						, ((bSelected != FALSE) ? 3.0f : 1.5f));
				}
			}
			DrawList->AddCircleFilled(ScreenBone, ((BoneIndex == SelectedBoneIndex) ? 4.0f : 2.5f)
				, BoneColor);
			if (BoneIndex == SelectedBoneIndex)
			{
				DrawList->AddCircle(ScreenBone, 8.0f, IM_COL32(255, 205, 90, 255), 0, 2.0f);
			}
		}

		if (SelectedBoneIndex >= 0)
		{
			EString BoneName;
			EString ParentName;
			(void)InScene.GetPreviewBoneName(SelectedBoneIndex, BoneName);
			const INT32 ParentIndex = InScene.GetPreviewBoneParent(SelectedBoneIndex);
			if (ParentIndex >= 0)
			{
				(void)InScene.GetPreviewBoneName(ParentIndex, ParentName);
			}
			else
			{
				ParentName = EString("(root)");
			}
			Vector3 LocalPosition = Vector3::Zero();
			Vector3 WorldPosition = Vector3::Zero();
			(void)InScene.GetPreviewBoneComponentPosition(SelectedBoneIndex, LocalPosition);
			(void)InScene.GetPreviewBoneWorldPosition(SelectedBoneIndex, WorldPosition);

			CHAR LineBone[256] = "";
			CHAR LineParent[256] = "";
			CHAR LineLocal[256] = "";
			CHAR LineWorld[256] = "";
			::sprintf_s(LineBone, sizeof(LineBone), "Bone: %s", *BoneName);
			::sprintf_s(LineParent, sizeof(LineParent), "Parent: %s", *ParentName);
			::sprintf_s(LineLocal, sizeof(LineLocal), "Local: %.2f %.2f %.2f"
				, LocalPosition.x, LocalPosition.y, LocalPosition.z);
			::sprintf_s(LineWorld, sizeof(LineWorld), "World: %.2f %.2f %.2f"
				, WorldPosition.x, WorldPosition.y, WorldPosition.z);

			const FLOAT LineHeight = ImGui::GetTextLineHeight() + 2.0f;
			const FLOAT TextWidth = EMath::Max(EMath::Max(ImGui::CalcTextSize(LineBone).x
				, ImGui::CalcTextSize(LineParent).x)
				, EMath::Max(ImGui::CalcTextSize(LineLocal).x, ImGui::CalcTextSize(LineWorld).x));
			const ImVec2 BoxMin(InImageMin.x + 8.0f, InImageMin.y + 8.0f);
			const ImVec2 BoxMax(BoxMin.x + TextWidth + 12.0f, BoxMin.y + LineHeight * 4.0f + 8.0f);
			DrawList->AddRectFilled(BoxMin, BoxMax, IM_COL32(20, 22, 28, 210), 4.0f);
			DrawList->AddRect(BoxMin, BoxMax, IM_COL32(120, 190, 255, 180), 4.0f);
			const ImU32 TextColor = IM_COL32(230, 235, 245, 255);
			DrawList->AddText(ImVec2(BoxMin.x + 6.0f, BoxMin.y + 4.0f), TextColor, LineBone);
			DrawList->AddText(ImVec2(BoxMin.x + 6.0f, BoxMin.y + 4.0f + LineHeight), TextColor, LineParent);
			DrawList->AddText(ImVec2(BoxMin.x + 6.0f, BoxMin.y + 4.0f + LineHeight * 2.0f)
				, IM_COL32(170, 190, 210, 255), LineLocal);
			DrawList->AddText(ImVec2(BoxMin.x + 6.0f, BoxMin.y + 4.0f + LineHeight * 3.0f)
				, IM_COL32(170, 190, 210, 255), LineWorld);
		}

		DrawList->PopClipRect();
	}

}

#endif
