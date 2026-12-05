#include <Editor/AnimationEditorCore/Preview/PreviewRotationControl.h>

#if ENGINE_EDITOR_ONLY

#include <Asset/AssetSourceRegistry.h>
#include <SkeletonAsset/SkeletonAsset.h>
#include <Editor/PreviewScene/AssetPreviewScene.h>
#include <imgui.h>

namespace PigeonEngine
{
	namespace
	{
		struct FPreviewRotationControlState
		{
			EString	SkeletonName;
			Euler	EulerDegrees = Euler::Zero();
			BOOL32	bEulerInitialized = FALSE;
			EString	StatusMessage;
			BOOL32	bStatusSucceeded = TRUE;
		};

		EString MakeControlKey(const CHAR* InPanelId, const EString& InSkeletonName)
		{
			return EString(InPanelId) + EString(PE_TEXT("|")) + InSkeletonName;
		}

		Quaternion MakePreviewPresetRotation(const EString& InPreset)
		{
			if (InPreset == EString(PE_TEXT("x90")))
			{
				return Quaternion::Normalize(MakeQuaternion(Vector3::XVector(), EMath::DegreesToRadians(90.0f)));
			}
			if (InPreset == EString(PE_TEXT("y180")))
			{
				return Quaternion::Normalize(MakeQuaternion(Vector3::YVector(), EMath::DegreesToRadians(180.0f)));
			}
			return Quaternion::Identity();
		}

		BOOL32 IsSameRotation(const Quaternion& InA, const Quaternion& InB)
		{
			const FLOAT Dot = (InA.x * InB.x) + (InA.y * InB.y) + (InA.z * InB.z) + (InA.w * InB.w);
			return (EMath::Abs(Dot) > 0.99999f) ? TRUE : FALSE;
		}

		void ApplyRotation(EAssetPreviewScene& InScene, FPreviewRotationControlState& InOutState
			, const Quaternion& InRotation, BOOL32 bResetEuler)
		{
			InScene.SetPreviewRotation(InRotation);
			if (bResetEuler != FALSE)
			{
				InOutState.EulerDegrees = MakeEuler(InScene.GetPreviewRotation());
				InOutState.bEulerInitialized = TRUE;
			}
		}
	}

	void DrawPreviewRotationControl(const ESkeletonAsset* InSkeletonAsset
		, EAssetPreviewScene& InScene, const CHAR* InPanelId)
	{
		if (!InSkeletonAsset)
		{
			return;
		}
		const EString SkeletonName = InSkeletonAsset->GetAssetName();
		if (SkeletonName.Length() <= 0u)
		{
			return;
		}
		InScene.RefreshPreviewRotationFromRegistry();

		static TMap<EString, FPreviewRotationControlState> States;
		const EString Key = MakeControlKey(InPanelId, SkeletonName);
		FPreviewRotationControlState* StatePtr = States.FindValueAsPtr(Key);
		if (!StatePtr)
		{
			FPreviewRotationControlState NewState;
			NewState.SkeletonName = SkeletonName;
			States.Add(Key, NewState);
			StatePtr = States.FindValueAsPtr(Key);
		}
		if (!StatePtr)
		{
			return;
		}
		FPreviewRotationControlState& State = *StatePtr;
		const Quaternion SceneRotation = InScene.GetPreviewRotation();
		if ((State.bEulerInitialized == FALSE)
			|| (IsSameRotation(MakeQuaternion(State.EulerDegrees), SceneRotation) == FALSE))
		{
			State.EulerDegrees = MakeEuler(SceneRotation);
			State.bEulerInitialized = TRUE;
		}

		ImGui::PushID(InPanelId);
		if (ImGui::Button("Preview Rotation..."))
		{
			ImGui::OpenPopup("##preview_rotation_popup");
		}
		if (ImGui::BeginPopup("##preview_rotation_popup"))
		{
			ImGui::TextDisabled("Skeleton: %s", *SkeletonName);
			FLOAT Degrees[3] = { State.EulerDegrees.Pitch, State.EulerDegrees.Yaw, State.EulerDegrees.Roll };
			ImGui::SetNextItemWidth(240.0f);
			if (ImGui::DragFloat3("Pitch/Yaw/Roll", Degrees, 0.25f, -180.0f, 180.0f, "%.1f deg"))
			{
				const Euler NewEuler(Degrees[0], Degrees[1], Degrees[2]);
				State.EulerDegrees = NewEuler;
				ApplyRotation(InScene, State, MakeQuaternion(NewEuler), FALSE);
			}
			if (ImGui::Button("Identity"))
			{
				ApplyRotation(InScene, State, Quaternion::Identity(), TRUE);
				State.StatusMessage = EString("Identity applied to preview.");
				State.bStatusSucceeded = TRUE;
			}
			ImGui::SameLine();
			if (ImGui::Button("X+90"))
			{
				ApplyRotation(InScene, State, MakePreviewPresetRotation(EString(PE_TEXT("x90"))), TRUE);
				State.StatusMessage = EString("X+90 preset applied to preview.");
				State.bStatusSucceeded = TRUE;
			}
			ImGui::SameLine();
			if (ImGui::Button("Y180"))
			{
				ApplyRotation(InScene, State, MakePreviewPresetRotation(EString(PE_TEXT("y180"))), TRUE);
				State.StatusMessage = EString("Y180 preset applied to preview.");
				State.bStatusSucceeded = TRUE;
			}
			ImGui::Separator();
			if (ImGui::Button("Save to AssetSources"))
			{
				EString Error;
				if (EAssetSourceRegistry::UpdateSkeletonPreviewRotation(SkeletonName
					, InScene.GetPreviewRotation(), Error))
				{
					State.StatusMessage = EString("PreviewRotation saved to AssetSources.");
					State.bStatusSucceeded = TRUE;
				}
				else
				{
					State.StatusMessage = EString("Save failed: ") + Error;
					State.bStatusSucceeded = FALSE;
				}
			}
			ImGui::SameLine();
			if (ImGui::Button("Reload"))
			{
				ApplyRotation(InScene, State, EAssetSourceRegistry::GetPreviewRotation(SkeletonName), TRUE);
				State.StatusMessage = EString("PreviewRotation reloaded from AssetSources.");
				State.bStatusSucceeded = TRUE;
			}
			if (State.StatusMessage.Length() > 0u)
			{
				if (State.bStatusSucceeded != FALSE)
				{
					ImGui::TextDisabled("%s", *State.StatusMessage);
				}
				else
				{
					ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s", *State.StatusMessage);
				}
			}
			ImGui::EndPopup();
		}
		ImGui::PopID();
	}
}

#endif
