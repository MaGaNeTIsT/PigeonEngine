#include <Editor/AnimationEditorCore/Clip/ClipEditorPanel.h>

#if ENGINE_EDITOR_ONLY

#include <AnimationAsset/AnimationAsset.h>
#include <Animation/Core/AnimationTypes.h>
#include <Animation/Runtime/AnimationNotify.h>
#include <AnimationNotifyAsset/AnimationNotifyAsset.h>
#include <Asset/AssetSourceRegistry.h>
#include <SkeletonAsset/SkeletonAsset.h>
#include <Editor/AnimationEditorCore/Preview/PreviewRotationControl.h>
#include <Editor/AnimationCurvePlot/AnimationCurvePlot.h>
#include <Config/EngineConfig.h>
#include <Base/DataStructure/Text/Path.h>
#include <imgui.h>
#include <cfloat>
#include <cstdio>

namespace PigeonEngine
{

	namespace
	{
		EString JoinClipTags(const TArray<EString>& InTags)
		{
			EString Result;
			for (INT32 Index = 0; Index < InTags.Num(); Index++)
			{
				if (InTags[Index].Length() <= 0u)
				{
					continue;
				}
				if (Result.Length() > 0u)
				{
					Result += EString(", ");
				}
				Result += InTags[Index];
			}
			return Result;
		}

		TArray<EString> SplitClipTags(const EString& InText)
		{
			TArray<EString> Result;
			EString Current;
			for (UINT32 Index = 0u; Index < InText.Length(); Index++)
			{
				const CHAR Character = InText[Index];
				if ((Character == ',') || (Character == ';'))
				{
					const EString Clean = Current.Replace(" ", "").Replace("	", "");
					if (Clean.Length() > 0u)
					{
						Result.Add(Clean);
					}
					Current = EString();
				}
				else
				{
					CHAR CharacterText[2] = { Character, 0 };
					Current += EString(CharacterText);
				}
			}
			const EString Clean = Current.Replace(" ", "").Replace("	", "");
			if (Clean.Length() > 0u)
			{
				Result.Add(Clean);
			}
			return Result;
		}

		FLOAT ClipDurationSeconds(const ESkeletonAnimationClip& InClip)
		{
			if (InClip.Duration <= 0.0f)
			{
				return 0.0f;
			}
			const FLOAT TicksPerSecond = (InClip.TicksPerSecond > 1e-3f)
				? InClip.TicksPerSecond
				: EEngineSettings::ENGINE_ANIMATION_DEFAULT_TICKS_PER_SECOND;
			return ((TicksPerSecond > 0.0f) ? (InClip.Duration / TicksPerSecond) : 0.0f);
		}

		INT32 CurveKeyCount(const EBoneAnimationCurve& InCurve)
		{
			return InCurve.PositionKeys.Num() + InCurve.RotationKeys.Num() + InCurve.ScalingKeys.Num();
		}

		EString DefaultNotifyName(const TArray<TArray<FAnimNotifyEvent>>& InNotifies, INT32 InClipIndex)
		{
			INT32 Suffix = 0;
			EString Name;
			BOOL32 bExists = TRUE;
			while (bExists != FALSE)
			{
				bExists = FALSE;
				Name = EString("Notify") + ToString(Suffix++);
				for (INT32 NotifyIndex = 0; NotifyIndex < InNotifies[InClipIndex].Num(); NotifyIndex++)
				{
					if (InNotifies[InClipIndex][NotifyIndex].NotifyName == Name)
					{
						bExists = TRUE;
						break;
					}
				}
			}
			return Name;
		}
	}

	FClipEditorPanel::FClipEditorPanel()
	{
		m_PreviewView.Initialize("ClipPreview");
		m_PreviewView.SetLayoutKind(EAnimationDocumentKind::CLIP);
	}

	FClipEditorPanel::~FClipEditorPanel()
	{
		m_PreviewView.Shutdown();
	}

	void FClipEditorPanel::Draw(FClipDocument& InDocument)
	{
		const ESkeletonAnimation* Animation = (InDocument.GetAsset()
			? InDocument.GetAsset()->GetStoragedResource() : nullptr);
		if (!Animation)
		{
			ImGui::TextDisabled("Animation asset has no clips.");
			return;
		}
		EnsureSelection(InDocument);
		BindPreview(InDocument);
		m_PreviewView.Tick(ImGui::GetIO().DeltaTime);
		SyncTransport(InDocument);
		DrawToolbar(InDocument);

		const ImVec2 Available = ImGui::GetContentRegionAvail();
		const FAnimationLayoutMetrics Layout = EAnimationEditorLayout::Resolve(
			EAnimationDocumentKind::CLIP, Available.x, Available.y);
		DrawLayout(InDocument, Layout);
	}

	void FClipEditorPanel::ClearFloatKeySelection()
	{
		m_SelectedFloatKeyIndices.Empty();
		m_SelectedFloatKeyIndex = -1;
	}

	void FClipEditorPanel::ClearFloatKeyDrag()
	{
		m_bFloatDragging = FALSE;
		m_bFloatDragMoved = FALSE;
		m_FloatDragKeyIndices.Empty();
		m_FloatDragBaseSeconds.Empty();
		m_FloatDragBaseValues.Empty();
		m_FloatDragDocument = nullptr;
	}

	BOOL32 FClipEditorPanel::IsFloatKeySelected(INT32 InKeyIndex)const
	{
		for (INT32 Index = 0; Index < m_SelectedFloatKeyIndices.Num(); Index++)
		{
			if (m_SelectedFloatKeyIndices[Index] == InKeyIndex)
			{
				return TRUE;
			}
		}
		return FALSE;
	}

	void FClipEditorPanel::EnsureSelection(FClipDocument& InDocument)
	{
		const ESkeletonAnimation* Animation = InDocument.GetAsset()->GetStoragedResource();
		if (!Animation)
		{
			return;
		}
		m_SelectedClipIndex = EMath::Clamp(m_SelectedClipIndex, 0, Animation->GetAnimationClipNum() - 1);
		const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(m_SelectedClipIndex);
		if (!Clip)
		{
			return;
		}
		m_SelectedCurveIndex = EMath::Clamp(m_SelectedCurveIndex, 0
			, EMath::Max(Clip->AnimationCurves.Num() - 1, 0));
		const TArray<EFloatAnimationCurve>& FloatCurves = InDocument.GetDraftFloatCurves()[m_SelectedClipIndex];
		if ((m_SelectedFloatCurveIndex < 0) || (m_SelectedFloatCurveIndex >= FloatCurves.Num()))
		{
			m_SelectedFloatCurveIndex = -1;
			ClearFloatKeySelection();
		}
		if ((InDocument.Selection.Is(EEditorSelectionType::NOTIFY))
			&& (InDocument.Selection.ObjectIndex == m_SelectedClipIndex)
			&& (InDocument.Selection.SubIndex >= 0)
			&& (InDocument.Selection.SubIndex < InDocument.GetDraftNotifies()[m_SelectedClipIndex].Num()))
		{
			m_SelectedNotifyIndex = InDocument.Selection.SubIndex;
		}
		else if ((m_SelectedNotifyIndex < 0)
			|| (m_SelectedNotifyIndex >= InDocument.GetDraftNotifies()[m_SelectedClipIndex].Num()))
		{
			m_SelectedNotifyIndex = -1;
		}
		if (InDocument.Selection.Type == EEditorSelectionType::NONE)
		{
			InDocument.Selection.Type = EEditorSelectionType::CLIP;
			InDocument.Selection.ObjectIndex = m_SelectedClipIndex;
		}
	}

	ESkeletonAnimationClip* FClipEditorPanel::GetSelectedClip(FClipDocument& InDocument)const
	{
		const ESkeletonAnimationAsset* Asset = InDocument.GetAsset();
		if (!Asset)
		{
			return nullptr;
		}
		const ESkeletonAnimation* Animation = Asset->GetStoragedResource();
		if (!Animation)
		{
			return nullptr;
		}
		return const_cast<ESkeletonAnimationClip*>(Animation->GetAnimationClip(m_SelectedClipIndex));
	}

	FLOAT FClipEditorPanel::GetSelectedClipDuration(FClipDocument& InDocument)const
	{
		const ESkeletonAnimationClip* Clip = GetSelectedClip(InDocument);
		return (Clip ? ClipDurationSeconds(*Clip) : 0.0f);
	}

	void FClipEditorPanel::DrawToolbar(FClipDocument& InDocument)
	{
		if (ImGui::Button("Apply"))
		{
			EString Error;
			if (InDocument.Apply(Error))
			{
				m_StatusMessage = EString("Applied notify draft to the live clip.");
				m_bStatusSucceeded = TRUE;
				m_SourceDocument = nullptr;
			}
			else
			{
				m_StatusMessage = Error;
				m_bStatusSucceeded = FALSE;
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("Save"))
		{
			EString Error;
			if (InDocument.Save(Error))
			{
				m_StatusMessage = EString("Saved to disk.");
				m_bStatusSucceeded = TRUE;
				m_SourceDocument = nullptr;
			}
			else
			{
				m_StatusMessage = Error;
				m_bStatusSucceeded = FALSE;
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("Reload"))
		{
			if (InDocument.IsDirty())
			{
				ImGui::OpenPopup("##clip_reload_confirm");
			}
			else
			{
				EString Error;
				if (InDocument.Reload(Error))
				{
					m_StatusMessage = EString("Reloaded from disk.");
					m_bStatusSucceeded = TRUE;
					ResetNotifyBuffers();
					m_SourceDocument = nullptr;
				}
				else
				{
					m_StatusMessage = Error;
					m_bStatusSucceeded = FALSE;
				}
			}
		}
		if (ImGui::BeginPopupModal("##clip_reload_confirm", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		{
			ImGui::Text("Reload will discard unsaved changes.");
			EString Error;
			if (ImGui::Button("Save and Reload"))
			{
				if (InDocument.Save(Error) && InDocument.Reload(Error))
				{
					m_StatusMessage = EString("Saved and reloaded.");
					m_bStatusSucceeded = TRUE;
					ResetNotifyBuffers();
				}
				else
				{
					m_StatusMessage = Error;
					m_bStatusSucceeded = FALSE;
				}
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if (ImGui::Button("Discard and Reload"))
			{
				if (InDocument.Discard(Error))
				{
					m_StatusMessage = EString("Discarded and reloaded.");
					m_bStatusSucceeded = TRUE;
					ResetNotifyBuffers();
				}
				else
				{
					m_StatusMessage = Error;
					m_bStatusSucceeded = FALSE;
				}
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel"))
			{
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(InDocument.Commands.CanUndo() == FALSE);
		if (ImGui::Button("Undo"))
		{
			FEditorSnapshot Snapshot;
			if (InDocument.Commands.Undo(InDocument.CaptureSnapshot(), Snapshot))
			{
				InDocument.RestoreSnapshot(Snapshot);
				ResetNotifyBuffers();
				m_SourceDocument = nullptr;
				m_StatusMessage = EString("Undo.");
				m_bStatusSucceeded = TRUE;
			}
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(InDocument.Commands.CanRedo() == FALSE);
		if (ImGui::Button("Redo"))
		{
			FEditorSnapshot Snapshot;
			if (InDocument.Commands.Redo(InDocument.CaptureSnapshot(), Snapshot))
			{
				InDocument.RestoreSnapshot(Snapshot);
				ResetNotifyBuffers();
				m_SourceDocument = nullptr;
				m_StatusMessage = EString("Redo.");
				m_bStatusSucceeded = TRUE;
			}
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		FAnimationLayoutState& Layout = EAnimationEditorLayout::State(EAnimationDocumentKind::CLIP);
		if (ImGui::Button((Layout.bBottomOpen != FALSE) ? "Hide Bottom" : "Show Bottom"))
		{
			Layout.bBottomOpen = (Layout.bBottomOpen != FALSE) ? FALSE : TRUE;
			EAnimationEditorLayout::MarkChanged(EAnimationDocumentKind::CLIP);
		}

		ImGui::SameLine();
		if (InDocument.IsDirty())
		{
			ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.25f, 1.0f), "UNSAVED");
		}
		else
		{
			ImGui::TextDisabled("SAVED");
		}
		ImGui::SameLine();
		ImGui::TextDisabled("%s", *InDocument.AssetPath);
		if (InDocument.LastError.Length() > 0u)
		{
			ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s", *InDocument.LastError);
		}
		if (m_StatusMessage.Length() > 0u)
		{
			const ImVec4 Color = (m_bStatusSucceeded != FALSE)
				? ImVec4(0.45f, 0.85f, 0.45f, 1.0f) : ImVec4(1.0f, 0.35f, 0.35f, 1.0f);
			ImGui::TextColored(Color, "%s", *m_StatusMessage);
		}
		ImGui::Separator();
	}

	void FClipEditorPanel::DrawLayout(FClipDocument& InDocument, const FAnimationLayoutMetrics& InLayout)
	{
		if (InLayout.bPreviewFocused != FALSE)
		{
			DrawPreviewArea(InDocument);
			return;
		}
		if (InLayout.ContentHeight <= 0.0f)
		{
			return;
		}
		FAnimationLayoutState& LayoutState = EAnimationEditorLayout::State(EAnimationDocumentKind::CLIP);
		const FAnimationLayoutState Defaults = EAnimationEditorLayout::GetDefaultState(EAnimationDocumentKind::CLIP);

		if (ImGui::BeginChild("##clip_main", ImVec2(0.0f, InLayout.ContentHeight), false))
		{
			FLOAT LeftWidth = InLayout.LeftWidth;
			if (InLayout.bLeftVisible != FALSE)
			{
				if (ImGui::BeginChild("##clip_left", ImVec2(LeftWidth, 0.0f), false))
				{
					DrawLeftPanel(InDocument);
				}
				ImGui::EndChild();
				ImGui::SameLine();
				const FLOAT LeftMinSecond = 180.0f + ((InLayout.bRightVisible != FALSE)
					? (InLayout.RightWidth + FEditorSplitter::GetVerticalCost()) : 0.0f);
				if (FEditorSplitter::Vertical("##clip_left_split", LeftWidth, 180.0f, LeftMinSecond
					, InLayout.TotalWidth, InLayout.ContentHeight
					, Defaults.LeftRatio * InLayout.TotalWidth) != FALSE)
				{
					LayoutState.LeftRatio = EMath::Clamp(LeftWidth / InLayout.TotalWidth, 0.10f, 0.40f);
					EAnimationEditorLayout::MarkChanged(EAnimationDocumentKind::CLIP);
				}
				ImGui::SameLine();
			}
			if (ImGui::BeginChild("##clip_center", ImVec2(InLayout.CenterWidth, 0.0f), false))
			{
				DrawCenter(InDocument, InLayout);
			}
			ImGui::EndChild();
			if (InLayout.bRightVisible != FALSE)
			{
				ImGui::SameLine();
				FLOAT RightWidth = InLayout.RightWidth;
				if (FEditorSplitter::VerticalInverted(PE_TEXT("##clip_right_split"), RightWidth, 240.0f, 180.0f
					, InLayout.TotalWidth, InLayout.ContentHeight
					, Defaults.RightRatio * InLayout.TotalWidth) != FALSE)
				{
					LayoutState.RightRatio = EMath::Clamp(RightWidth / InLayout.TotalWidth, 0.15f, 0.55f);
					EAnimationEditorLayout::MarkChanged(EAnimationDocumentKind::CLIP);
				}
				ImGui::SameLine();
				if (ImGui::BeginChild("##clip_right", ImVec2(InLayout.RightWidth, 0.0f), false))
				{
					DrawInspector(InDocument);
				}
				ImGui::EndChild();
			}
		}
		ImGui::EndChild();

		if ((InLayout.bBottomVisible != FALSE) && (InLayout.BottomHeight > 0.0f))
		{
			FLOAT BottomHeight = InLayout.BottomHeight;
			if (FEditorSplitter::HorizontalInverted("##clip_bottom_split", BottomHeight, 120.0f, 120.0f
				, InLayout.TotalHeight, Defaults.BottomRatio * InLayout.TotalHeight) != FALSE)
			{
				LayoutState.BottomRatio = EMath::Clamp(BottomHeight / InLayout.TotalHeight, 0.10f, 0.55f);
				EAnimationEditorLayout::MarkChanged(EAnimationDocumentKind::CLIP);
			}
			if (ImGui::BeginChild("##clip_bottom", ImVec2(0.0f, BottomHeight), true))
			{
				DrawBottomTabs(InDocument);
			}
			ImGui::EndChild();
		}
	}

	void FClipEditorPanel::DrawCenter(FClipDocument& InDocument, const FAnimationLayoutMetrics& InLayout)
	{
		(void)InLayout;
		if (ImGui::BeginChild("##clip_preview_area", ImVec2(0.0f, 0.0f), true))
		{
			DrawPreviewArea(InDocument);
		}
		ImGui::EndChild();
	}

	void FClipEditorPanel::DrawLeftPanel(FClipDocument& InDocument)
	{
		const ESkeletonAnimation* Animation = InDocument.GetAsset()->GetStoragedResource();
		ImGui::Text("Clips: %d", Animation->GetAnimationClipNum());
		ImGui::Separator();
		if (ImGui::BeginChild("##clip_list", ImVec2(0.0f, 180.0f), true))
		{
			for (INT32 ClipIndex = 0; ClipIndex < Animation->GetAnimationClipNum(); ClipIndex++)
			{
				const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(ClipIndex);
				if (!Clip)
				{
					continue;
				}
				ImGui::PushID(ClipIndex);
				CHAR Label[256] = "";
				::snprintf(Label, sizeof(Label), "%s  %.2fs", *Clip->ClipName, ClipDurationSeconds(*Clip));
				if ((InDocument.GetDraftTags().Num() > ClipIndex) && (InDocument.GetDraftTags()[ClipIndex].Num() > 0))
				{
					const EString TagText = JoinClipTags(InDocument.GetDraftTags()[ClipIndex]);
					if (TagText.Length() > 0u)
					{
						::snprintf(Label + ::strlen(Label), sizeof(Label) - ::strlen(Label), "  [%s]", *TagText);
					}
				}
				if (ImGui::Selectable(Label, (ClipIndex == m_SelectedClipIndex)))
				{
					m_SelectedClipIndex = ClipIndex;
					m_SelectedCurveIndex = 0;
					m_SelectedFloatCurveIndex = -1;
					ClearFloatKeySelection();
					m_SelectedNotifyIndex = -1;
					InDocument.Selection.Type = EEditorSelectionType::CLIP;
					InDocument.Selection.ObjectIndex = ClipIndex;
					ResetNotifyBuffers();
					m_PreviewView.GetScene().ResetPlayback();
				}
				ImGui::PopID();
			}
		}
		ImGui::EndChild();

		ImGui::Separator();
		ImGui::TextDisabled("Bone curves");
		const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(m_SelectedClipIndex);
		if ((!Clip) || (Clip->AnimationCurves.Num() <= 0))
		{
			ImGui::TextDisabled("No bone curves.");
		}
		else if (ImGui::BeginChild("##curve_list", ImVec2(0.0f, ImGui::GetTextLineHeightWithSpacing() * 6.0f), true))
		{
			for (INT32 CurveIndex = 0; CurveIndex < Clip->AnimationCurves.Num(); CurveIndex++)
			{
				const EBoneAnimationCurve& Curve = Clip->AnimationCurves[CurveIndex];
				ImGui::PushID(CurveIndex);
				CHAR Label[192] = "";
				::snprintf(Label, sizeof(Label), "%s  (%d keys)", *Curve.BoneName, CurveKeyCount(Curve));
				if (ImGui::Selectable(Label, (InDocument.Selection.Is(EEditorSelectionType::CURVE))
					&& (CurveIndex == m_SelectedCurveIndex)))
				{
					m_SelectedCurveIndex = CurveIndex;
					m_SelectedFloatCurveIndex = -1;
					ClearFloatKeySelection();
					InDocument.Selection.Type = EEditorSelectionType::CURVE;
					InDocument.Selection.ObjectId = Curve.BoneName;
					InDocument.Selection.ObjectIndex = CurveIndex;
					m_SelectedNotifyIndex = -1;
				}
				ImGui::PopID();
			}
		}
		if (Clip && (Clip->AnimationCurves.Num() > 0))
		{
			ImGui::EndChild();
		}

		ImGui::Separator();
		ImGui::TextDisabled("Float curves");
		const TArray<EFloatAnimationCurve>& FloatCurves = InDocument.GetDraftFloatCurves()[m_SelectedClipIndex];
		if (m_SelectedFloatCurveIndex >= FloatCurves.Num())
		{
			m_SelectedFloatCurveIndex = -1;
		}
		if (ImGui::BeginChild("##float_curve_list", ImVec2(0.0f, ImGui::GetTextLineHeightWithSpacing() * 6.0f), true))
		{
			for (INT32 CurveIndex = 0; CurveIndex < FloatCurves.Num(); CurveIndex++)
			{
				const EFloatAnimationCurve& Curve = FloatCurves[CurveIndex];
				ImGui::PushID(1000 + CurveIndex);
				CHAR Label[192] = "";
				::snprintf(Label, sizeof(Label), PE_TEXT("%s  (%d keys)"), Curve.Name.GetData(), Curve.Keys.Num());
				if (ImGui::Selectable(Label, (InDocument.Selection.Is(EEditorSelectionType::FLOAT_CURVE))
					&& (CurveIndex == m_SelectedFloatCurveIndex)))
				{
					m_SelectedFloatCurveIndex = CurveIndex;
					ClearFloatKeySelection();
					InDocument.Selection.Type = EEditorSelectionType::FLOAT_CURVE;
					InDocument.Selection.ObjectId = Curve.Name.ToString();
					InDocument.Selection.ObjectIndex = CurveIndex;
					m_SelectedNotifyIndex = -1;
				}
				ImGui::PopID();
			}
			if (FloatCurves.Num() <= 0)
			{
				ImGui::TextDisabled("No float curves.");
			}
		}
		ImGui::EndChild();
		ImGui::SetNextItemWidth(-80.0f);
		ImGui::InputTextWithHint("##float_curve_name", "Curve name", m_FloatCurveNameBuffer.GetData()
			, m_FloatCurveNameBuffer.GetCapacity());
		ImGui::SameLine();
		if (ImGui::Button("Add", ImVec2(-FLT_MIN, 0.0f)))
		{
			TArray<TArray<EFloatAnimationCurve>> NewCurves = InDocument.GetDraftFloatCurves();
			EFloatAnimationCurve Curve(m_FloatCurveNameBuffer.ToString());
			Curve.Keys.Add(EFloatAnimationCurve::TKey(0.0f, 0.0f));
			NewCurves[m_SelectedClipIndex].Add(Curve);
			RunMutation(InDocument, [&InDocument, &NewCurves](EString& OutError) -> BOOL32
			{
				return InDocument.CommitFloatCurves(NewCurves, OutError);
			}, EString("Float curve added."));
			m_SelectedFloatCurveIndex = NewCurves[m_SelectedClipIndex].Num() - 1;
			ClearFloatKeySelection();
		}
	}

	void FClipEditorPanel::BuildTimelineTracks(FClipDocument& InDocument, TArray<FTimelineTrack>& OutTracks)const
	{
		OutTracks.Empty();
		const ESkeletonAnimationClip* Clip = GetSelectedClip(InDocument);
		if (!Clip)
		{
			return;
		}
		FTimelineTrack Track;
		Track.Name = Clip->ClipName;
		const TArray<FAnimNotifyEvent>& Notifies = InDocument.GetDraftNotifies()[m_SelectedClipIndex];
		for (INT32 NotifyIndex = 0; NotifyIndex < Notifies.Num(); NotifyIndex++)
		{
			const FAnimNotifyEvent& Notify = Notifies[NotifyIndex];
			FTimelineMarker Marker;
			Marker.Label = ((Notify.NotifyName.Length() > 0u) ? Notify.NotifyName : Notify.NotifyClassName);
			Marker.Time = Notify.Time;
			Marker.Duration = (Notify.bIsState != FALSE) ? Notify.StateDuration : 0.0f;
			Marker.bRange = Notify.bIsState;
			Marker.bDraggable = TRUE;
			Marker.bResizable = Notify.bIsState;
			Marker.Color = (Notify.bIsState != FALSE)
				? IM_COL32(80, 150, 240, 220) : IM_COL32(235, 150, 60, 255);
			Marker.UserIndex = NotifyIndex;
			Track.Markers.Add(Marker);
		}
		OutTracks.Add(Track);
	}

	void FClipEditorPanel::DrawTimelineArea(FClipDocument& InDocument)
	{
		FTransportInteraction TransportInteraction;
		FTransportBar::Draw("##clip_transport", m_Transport, TransportInteraction);
		ApplyTransport(InDocument, TransportInteraction);

		if (ImGui::Button("Add Notify"))
		{
			AddNotify(InDocument);
			return;
		}
		ImGui::SameLine();
		ImGui::TextDisabled("Drag to retime; Shift+drag box select; Ctrl+click multi-select; Esc/empty click clears; Ctrl+Wheel zoom.");

		TArray<FTimelineTrack> Tracks;
		BuildTimelineTracks(InDocument, Tracks);
		FTimelineInteraction TimelineInteraction;
		m_Timeline.Draw("##clip_timeline", Tracks, GetSelectedClipDuration(InDocument)
			, m_Transport.Time, 0, m_SelectedNotifyIndex, TimelineInteraction);
		if (TimelineInteraction.bMarkerSelected != FALSE)
		{
			m_SelectedNotifyIndex = TimelineInteraction.SelectedMarker;
			if (m_SelectedNotifyIndex >= 0)
			{
				InDocument.Selection.Type = EEditorSelectionType::NOTIFY;
				InDocument.Selection.ObjectIndex = m_SelectedClipIndex;
				InDocument.Selection.SubIndex = m_SelectedNotifyIndex;
			}
			else
			{
				InDocument.Selection.Type = EEditorSelectionType::CLIP;
				InDocument.Selection.ObjectIndex = m_SelectedClipIndex;
				InDocument.Selection.SubIndex = -1;
			}
			ResetNotifyBuffers();
		}
		if (TimelineInteraction.bScrubbed != FALSE)
		{
			m_PreviewView.GetScene().SetPlaybackTimeSeconds(TimelineInteraction.ScrubbedTime);
			m_PreviewView.GetScene().SetPlayAnimation(FALSE);
			m_Transport.bPlaying = FALSE;
			m_Transport.Time = TimelineInteraction.ScrubbedTime;
		}
		if ((TimelineInteraction.bMarkerResizeFinished != FALSE)
			&& (m_SelectedNotifyIndex >= 0))
		{
			TArray<TArray<FAnimNotifyEvent>> NewNotifies = InDocument.GetDraftNotifies();
			if ((m_SelectedClipIndex >= 0) && (m_SelectedClipIndex < NewNotifies.Num())
				&& (m_SelectedNotifyIndex >= 0)
				&& (m_SelectedNotifyIndex < NewNotifies[m_SelectedClipIndex].Num()))
			{
				FAnimNotifyEvent& Notify = NewNotifies[m_SelectedClipIndex][m_SelectedNotifyIndex];
				if (Notify.bIsState != FALSE)
				{
					Notify.Time = EMath::Max(TimelineInteraction.MarkerResizeTime, 0.0f);
					Notify.StateDuration = EMath::Max(TimelineInteraction.MarkerResizeDuration, 0.01f);
					Notify.bStateDurationOverride = TRUE;
					RunMutation(InDocument, [&InDocument, &NewNotifies](EString& OutError) -> BOOL32
						{
							return InDocument.CommitNotifies(NewNotifies, OutError);
						}, EString("Notify duration updated."));
					ResetNotifyBuffers();
				}
			}
		}
		if ((TimelineInteraction.bMarkerDragFinished != FALSE)
			&& (m_SelectedNotifyIndex >= 0))
		{
			TArray<TArray<FAnimNotifyEvent>> NewNotifies = InDocument.GetDraftNotifies();
			if ((m_SelectedClipIndex >= 0) && (m_SelectedClipIndex < NewNotifies.Num())
				&& (m_SelectedNotifyIndex >= 0)
				&& (m_SelectedNotifyIndex < NewNotifies[m_SelectedClipIndex].Num()))
			{
				NewNotifies[m_SelectedClipIndex][m_SelectedNotifyIndex].Time =
					TimelineInteraction.MarkerDragTime;
				RunMutation(InDocument, [&InDocument, &NewNotifies](EString& OutError) -> BOOL32
					{
						return InDocument.CommitNotifies(NewNotifies, OutError);
					}, EString("Notify retimed."));
				ResetNotifyBuffers();
			}
		}
		if (TimelineInteraction.bMarkerMultiDragFinished != FALSE)
		{
			TArray<TArray<FAnimNotifyEvent>> NewNotifies = InDocument.GetDraftNotifies();
			if ((m_SelectedClipIndex >= 0) && (m_SelectedClipIndex < NewNotifies.Num()))
			{
				const FLOAT ClipDuration = GetSelectedClipDuration(InDocument);
				for (INT32 RefIndex = 0; RefIndex < TimelineInteraction.MultiDraggedMarkers.Num(); RefIndex++)
				{
					const FTimelineMarkerRef& Ref = TimelineInteraction.MultiDraggedMarkers[RefIndex];
					if ((Ref.TrackIndex != 0) || (Ref.MarkerIndex < 0)
						|| (Ref.MarkerIndex >= NewNotifies[m_SelectedClipIndex].Num()))
					{
						continue;
					}
					FAnimNotifyEvent& Notify = NewNotifies[m_SelectedClipIndex][Ref.MarkerIndex];
					const FLOAT RangeDuration = (Notify.bIsState != FALSE)
						? EMath::Max(Notify.StateDuration, 0.0f) : 0.0f;
					Notify.Time = EMath::Clamp(Notify.Time + TimelineInteraction.MarkerMultiDragDelta
						, 0.0f, EMath::Max(0.0f, ClipDuration - RangeDuration));
				}
				RunMutation(InDocument, [&InDocument, &NewNotifies](EString& OutError) -> BOOL32
					{
						return InDocument.CommitNotifies(NewNotifies, OutError);
					}, EString("Notifies retimed."));
				ResetNotifyBuffers();
			}
		}

		const ImGuiIO& IO = ImGui::GetIO();
		if ((TimelineInteraction.SelectedMarkers.Num() > 1)
			&& (InDocument.Selection.Type != EEditorSelectionType::FLOAT_CURVE)
			&& (IO.WantTextInput == false)
			&& (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) != false)
			&& (ImGui::IsKeyPressed(ImGuiKey_Delete, false) != false))
		{
			TArray<TArray<FAnimNotifyEvent>> NewNotifies = InDocument.GetDraftNotifies();
			if ((m_SelectedClipIndex >= 0) && (m_SelectedClipIndex < NewNotifies.Num()))
			{
				TArray<BOOL8> RemoveMask;
				RemoveMask.SetNum(NewNotifies[m_SelectedClipIndex].Num());
				for (INT32 NotifyIndex = 0; NotifyIndex < RemoveMask.Num(); NotifyIndex++)
				{
					RemoveMask[NotifyIndex] = FALSE;
				}
				for (INT32 RefIndex = 0; RefIndex < TimelineInteraction.SelectedMarkers.Num(); RefIndex++)
				{
					const FTimelineMarkerRef& Ref = TimelineInteraction.SelectedMarkers[RefIndex];
					if ((Ref.TrackIndex == 0) && (Ref.MarkerIndex >= 0)
						&& (Ref.MarkerIndex < RemoveMask.Num()))
					{
						RemoveMask[Ref.MarkerIndex] = TRUE;
					}
				}
				TArray<FAnimNotifyEvent> RemainingNotifies;
				for (INT32 NotifyIndex = 0; NotifyIndex < NewNotifies[m_SelectedClipIndex].Num(); NotifyIndex++)
				{
					if (RemoveMask[NotifyIndex] == FALSE)
					{
						RemainingNotifies.Add(NewNotifies[m_SelectedClipIndex][NotifyIndex]);
					}
				}
				NewNotifies[m_SelectedClipIndex] = RemainingNotifies;
				RunMutation(InDocument, [&InDocument, &NewNotifies](EString& OutError) -> BOOL32
					{
						return InDocument.CommitNotifies(NewNotifies, OutError);
					}, EString("Notifies deleted."));
				m_SelectedNotifyIndex = -1;
				InDocument.Selection.Type = EEditorSelectionType::CLIP;
				InDocument.Selection.ObjectIndex = m_SelectedClipIndex;
				InDocument.Selection.SubIndex = -1;
				ResetNotifyBuffers();
			}
		}
	}

	void FClipEditorPanel::DrawPreviewArea(FClipDocument& InDocument)
	{
		const ESkeletonAnimation* Animation = (InDocument.GetAsset()
			? InDocument.GetAsset()->GetStoragedResource() : nullptr);
		m_PreviewView.RefreshForSkeleton(Animation ? Animation->GetSkeletonName() : EString(), TRUE);
		const BOOL32 bAssetsChanged = m_PreviewView.DrawControls("Clip");
		if (bAssetsChanged != FALSE)
		{
			m_BoundAnimationAsset = nullptr;
			m_BoundClipIndex = -1;
			BindPreview(InDocument);
		}
		m_PreviewView.DrawViewport("Clip");
	}

	void FClipEditorPanel::DrawCurveArea(FClipDocument& InDocument)
	{
		const ESkeletonAnimationClip* Clip = GetSelectedClip(InDocument);
		if (!Clip)
		{
			ImGui::TextDisabled("No clip.");
			return;
		}
		const FLOAT Duration = ClipDurationSeconds(*Clip);
		const FLOAT Width = EMath::Max(ImGui::GetContentRegionAvail().x - 8.0f, 80.0f);
		const TArray<EFloatAnimationCurve>& FloatCurves = InDocument.GetDraftFloatCurves()[m_SelectedClipIndex];
		const BOOL32 bFloatSelected = ((InDocument.Selection.Is(EEditorSelectionType::FLOAT_CURVE))
			&& (m_SelectedFloatCurveIndex >= 0) && (m_SelectedFloatCurveIndex < FloatCurves.Num())) ? TRUE : FALSE;
		if (bFloatSelected)
		{
			const EFloatAnimationCurve& Curve = FloatCurves[m_SelectedFloatCurveIndex];
			for (INT32 Index = m_SelectedFloatKeyIndices.Num() - 1; Index >= 0; Index--)
			{
				if ((m_SelectedFloatKeyIndices[Index] < 0) || (m_SelectedFloatKeyIndices[Index] >= Curve.Keys.Num()))
				{
					m_SelectedFloatKeyIndices.RemoveAt(Index);
				}
			}
			if ((m_SelectedFloatKeyIndex < 0) || (m_SelectedFloatKeyIndex >= Curve.Keys.Num()))
			{
				m_SelectedFloatKeyIndex = ((m_SelectedFloatKeyIndices.Num() > 0)
					? m_SelectedFloatKeyIndices[m_SelectedFloatKeyIndices.Num() - 1] : -1);
			}
			ImGui::Text("Float curve: %s  (%d keys)", Curve.Name.GetData(), Curve.Keys.Num());
			const FLOAT TicksPerSecond = (Clip->TicksPerSecond > 1.0e-3f)
				? Clip->TicksPerSecond : EEngineSettings::ENGINE_ANIMATION_DEFAULT_TICKS_PER_SECOND;
			const ImVec2 PlotOrigin = ImGui::GetCursorScreenPos();
			EAnimationCurvePlot::DrawFloatKeys(Curve.Keys, Duration, TicksPerSecond, Width, 70.0f);

			// The plot is read-only; an invisible button on the same rect maps the mouse back
			// into time/value space for selection and group dragging.
			ImGui::SetCursorScreenPos(PlotOrigin);
			ImGui::InvisibleButton("##float_key_drag", ImVec2(Width, 70.0f));
			const ImGuiIO& IO = ImGui::GetIO();
			ImDrawList* DrawList = ImGui::GetWindowDrawList();
			const BOOL32 bCanvasHovered = ((ImGui::IsItemHovered() != false) || (ImGui::IsItemActive() != false)) ? TRUE : FALSE;
			if (Curve.Keys.Num() > 0)
			{
				FLOAT MinValue = Curve.Keys[0].Value;
				FLOAT MaxValue = Curve.Keys[0].Value;
				for (INT32 KeyIndex = 1; KeyIndex < Curve.Keys.Num(); KeyIndex++)
				{
					MinValue = EMath::Min(MinValue, Curve.Keys[KeyIndex].Value);
					MaxValue = EMath::Max(MaxValue, Curve.Keys[KeyIndex].Value);
				}
				if (MaxValue - MinValue < 1.0e-4f)
				{
					MinValue -= 0.5f;
					MaxValue += 0.5f;
				}
				const FLOAT Left = PlotOrigin.x + 80.0f;
				const FLOAT Right = PlotOrigin.x + Width - 8.0f;
				const FLOAT Top = PlotOrigin.y + 18.0f;
				const FLOAT Bottom = PlotOrigin.y + 70.0f - 6.0f;
				const FLOAT SafeDuration = EMath::Max(Duration, 0.001f);
				auto KeyScreenPosition = [&](const EFloatAnimationCurve::TKey& InKey) -> ImVec2
				{
					const FLOAT TimeRatio = EMath::Clamp((InKey.Time / TicksPerSecond) / SafeDuration, 0.0f, 1.0f);
					const FLOAT ValueRatio = EMath::Clamp((InKey.Value - MinValue) / (MaxValue - MinValue), 0.0f, 1.0f);
					return ImVec2(Left + TimeRatio * (Right - Left), Bottom - ValueRatio * (Bottom - Top));
				};
				auto PointToKey = [&](const ImVec2& InPoint, FLOAT& OutSeconds, FLOAT& OutValue) -> void
				{
					OutSeconds = EMath::Clamp((InPoint.x - Left) / EMath::Max(Right - Left, 1.0f), 0.0f, 1.0f) * SafeDuration;
					OutValue = MinValue + EMath::Clamp((Bottom - InPoint.y) / EMath::Max(Bottom - Top, 1.0f), 0.0f, 1.0f)
						* (MaxValue - MinValue);
				};
				auto IsInsidePlot = [&](const ImVec2& InPoint) -> BOOL32
				{
					return (((InPoint.x >= Left) && (InPoint.x <= Right) && (InPoint.y >= Top) && (InPoint.y <= Bottom))
						? TRUE : FALSE);
				};
				auto FindNearestKey = [&](const ImVec2& InPoint) -> INT32
				{
					INT32 NearestIndex = -1;
					FLOAT NearestDistance = 10.0f;
					for (INT32 KeyIndex = 0; KeyIndex < Curve.Keys.Num(); KeyIndex++)
					{
						const ImVec2 KeyPosition = KeyScreenPosition(Curve.Keys[KeyIndex]);
						const FLOAT Distance = EMath::Sqrt((KeyPosition.x - InPoint.x) * (KeyPosition.x - InPoint.x)
							+ (KeyPosition.y - InPoint.y) * (KeyPosition.y - InPoint.y));
						if (Distance < NearestDistance)
						{
							NearestDistance = Distance;
							NearestIndex = KeyIndex;
						}
					}
					return NearestIndex;
				};
				auto AddFloatKeyToSelection = [this](INT32 InKeyIndex) -> void
				{
					if ((InKeyIndex >= 0) && (!IsFloatKeySelected(InKeyIndex)))
					{
						m_SelectedFloatKeyIndices.Add(InKeyIndex);
					}
					m_SelectedFloatKeyIndex = InKeyIndex;
				};
				auto ToggleFloatKeySelection = [this, &AddFloatKeyToSelection](INT32 InKeyIndex) -> void
				{
					for (INT32 Index = m_SelectedFloatKeyIndices.Num() - 1; Index >= 0; Index--)
					{
						if (m_SelectedFloatKeyIndices[Index] == InKeyIndex)
						{
							m_SelectedFloatKeyIndices.RemoveAt(Index);
							m_SelectedFloatKeyIndex = ((m_SelectedFloatKeyIndices.Num() > 0)
								? m_SelectedFloatKeyIndices[m_SelectedFloatKeyIndices.Num() - 1] : -1);
							return;
						}
					}
					AddFloatKeyToSelection(InKeyIndex);
				};
				auto BeginFloatDrag = [this, &Curve, &InDocument, TicksPerSecond](const ImVec2& InMouse) -> void
				{
					m_bFloatDragging = TRUE;
					m_bFloatDragMoved = FALSE;
					m_FloatDragStartMouse = InMouse;
					m_FloatDragDocument = &InDocument;
					m_FloatDragKeyIndices = m_SelectedFloatKeyIndices;
					m_FloatDragBaseSeconds.Empty();
					m_FloatDragBaseValues.Empty();
					for (INT32 Index = 0; Index < m_FloatDragKeyIndices.Num(); Index++)
					{
						const INT32 KeyIndex = m_FloatDragKeyIndices[Index];
						if ((KeyIndex >= 0) && (KeyIndex < Curve.Keys.Num()))
						{
							m_FloatDragBaseSeconds.Add(Curve.Keys[KeyIndex].Time / TicksPerSecond);
							m_FloatDragBaseValues.Add(Curve.Keys[KeyIndex].Value);
						}
					}
				};
				auto ComputeDragDelta = [&](const ImVec2& InMouse, FLOAT& OutDeltaSeconds, FLOAT& OutDeltaValue) -> void
				{
					FLOAT MouseSeconds = 0.0f;
					FLOAT MouseValue = 0.0f;
					FLOAT StartSeconds = 0.0f;
					FLOAT StartValue = 0.0f;
					PointToKey(InMouse, MouseSeconds, MouseValue);
					PointToKey(m_FloatDragStartMouse, StartSeconds, StartValue);
					OutDeltaSeconds = MouseSeconds - StartSeconds;
					OutDeltaValue = MouseValue - StartValue;
					FLOAT MinBase = 0.0f;
					FLOAT MaxBase = 0.0f;
					if (m_FloatDragBaseSeconds.Num() > 0)
					{
						MinBase = m_FloatDragBaseSeconds[0];
						MaxBase = m_FloatDragBaseSeconds[0];
						for (INT32 Index = 1; Index < m_FloatDragBaseSeconds.Num(); Index++)
						{
							MinBase = EMath::Min(MinBase, m_FloatDragBaseSeconds[Index]);
							MaxBase = EMath::Max(MaxBase, m_FloatDragBaseSeconds[Index]);
						}
					}
					OutDeltaSeconds = EMath::Clamp(OutDeltaSeconds, -MinBase, EMath::Max(Duration - MaxBase, 0.0f));
				};

				if ((ImGui::IsItemClicked(ImGuiMouseButton_Left)) && (m_bFloatDragging == FALSE)
					&& (m_bFloatBoxSelecting == FALSE))
				{
					const INT32 HitKey = FindNearestKey(IO.MousePos);
					if (HitKey >= 0)
					{
						if (IO.KeyCtrl != false)
						{
							ToggleFloatKeySelection(HitKey);
						}
						else if (IO.KeyShift != false)
						{
							AddFloatKeyToSelection(HitKey);
						}
						else
						{
							if (!IsFloatKeySelected(HitKey))
							{
								ClearFloatKeySelection();
								AddFloatKeyToSelection(HitKey);
							}
							else
							{
								m_SelectedFloatKeyIndex = HitKey;
							}
							BeginFloatDrag(IO.MousePos);
						}
					}
					else if ((IO.KeyCtrl == false) && (IsInsidePlot(IO.MousePos) != FALSE))
					{
						m_bFloatBoxSelecting = TRUE;
						m_bFloatBoxAdditive = ((IO.KeyShift != false) ? TRUE : FALSE);
						m_FloatBoxStart = IO.MousePos;
						if (m_bFloatBoxAdditive == FALSE)
						{
							ClearFloatKeySelection();
						}
					}
				}

				if (m_bFloatBoxSelecting != FALSE)
				{
					if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
					{
						const ImVec2 BoxMin(EMath::Min(m_FloatBoxStart.x, IO.MousePos.x), EMath::Min(m_FloatBoxStart.y, IO.MousePos.y));
						const ImVec2 BoxMax(EMath::Max(m_FloatBoxStart.x, IO.MousePos.x), EMath::Max(m_FloatBoxStart.y, IO.MousePos.y));
						DrawList->AddRectFilled(BoxMin, BoxMax, IM_COL32(120, 190, 255, 40));
						DrawList->AddRect(BoxMin, BoxMax, IM_COL32(120, 190, 255, 210));
					}
					else if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
					{
						const FLOAT BoxMinX = EMath::Min(m_FloatBoxStart.x, IO.MousePos.x);
						const FLOAT BoxMaxX = EMath::Max(m_FloatBoxStart.x, IO.MousePos.x);
						const FLOAT BoxMinY = EMath::Min(m_FloatBoxStart.y, IO.MousePos.y);
						const FLOAT BoxMaxY = EMath::Max(m_FloatBoxStart.y, IO.MousePos.y);
						for (INT32 KeyIndex = 0; KeyIndex < Curve.Keys.Num(); KeyIndex++)
						{
							const ImVec2 KeyPosition = KeyScreenPosition(Curve.Keys[KeyIndex]);
							if ((KeyPosition.x >= BoxMinX) && (KeyPosition.x <= BoxMaxX)
								&& (KeyPosition.y >= BoxMinY) && (KeyPosition.y <= BoxMaxY))
							{
								AddFloatKeyToSelection(KeyIndex);
							}
						}
						m_bFloatBoxSelecting = FALSE;
					}
				}

				if ((m_bFloatDragging != FALSE) && (m_FloatDragDocument == &InDocument))
				{
					if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
					{
						FLOAT DeltaSeconds = 0.0f;
						FLOAT DeltaValue = 0.0f;
						ComputeDragDelta(IO.MousePos, DeltaSeconds, DeltaValue);
						if ((EMath::Abs(DeltaSeconds) > 1.0e-4f) || (EMath::Abs(DeltaValue) > 1.0e-4f))
						{
							m_bFloatDragMoved = TRUE;
						}
						for (INT32 Index = 0; Index < m_FloatDragKeyIndices.Num(); Index++)
						{
							if ((Index < m_FloatDragBaseSeconds.Num()) && (Index < m_FloatDragBaseValues.Num()))
							{
								const EFloatAnimationCurve::TKey PreviewKey(
									(m_FloatDragBaseSeconds[Index] + DeltaSeconds) * TicksPerSecond
									, m_FloatDragBaseValues[Index] + DeltaValue);
								DrawList->AddCircle(KeyScreenPosition(PreviewKey), 5.0f, IM_COL32(255, 205, 90, 255), 0, 1.5f);
							}
						}
					}
					else if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
					{
						if (m_bFloatDragMoved != FALSE)
						{
							FLOAT DeltaSeconds = 0.0f;
							FLOAT DeltaValue = 0.0f;
							ComputeDragDelta(IO.MousePos, DeltaSeconds, DeltaValue);
							TArray<TArray<EFloatAnimationCurve>> NewCurves = InDocument.GetDraftFloatCurves();
							if ((m_SelectedClipIndex >= 0) && (m_SelectedClipIndex < NewCurves.Num())
								&& (m_SelectedFloatCurveIndex >= 0)
								&& (m_SelectedFloatCurveIndex < NewCurves[m_SelectedClipIndex].Num()))
							{
								EFloatAnimationCurve& EditedCurve = NewCurves[m_SelectedClipIndex][m_SelectedFloatCurveIndex];
								for (INT32 Index = 0; Index < m_FloatDragKeyIndices.Num(); Index++)
								{
									const INT32 KeyIndex = m_FloatDragKeyIndices[Index];
									if ((KeyIndex >= 0) && (KeyIndex < EditedCurve.Keys.Num())
										&& (Index < m_FloatDragBaseSeconds.Num()) && (Index < m_FloatDragBaseValues.Num()))
									{
										EditedCurve.Keys[KeyIndex] = EFloatAnimationCurve::TKey(
											(m_FloatDragBaseSeconds[Index] + DeltaSeconds) * TicksPerSecond
											, m_FloatDragBaseValues[Index] + DeltaValue);
									}
								}
								EditedCurve.Keys.Sort([](const EFloatAnimationCurve::TKey& InA
									, const EFloatAnimationCurve::TKey& InB) -> BOOL32
									{
										return ((InA.Time < InB.Time) ? TRUE : FALSE);
									});
								RunMutation(InDocument, [&InDocument, &NewCurves](EString& OutError) -> BOOL32
								{
									return InDocument.CommitFloatCurves(NewCurves, OutError);
								}, EString("Float curve keys moved."));
							}
							ClearFloatKeyDrag();
							ClearFloatKeySelection();
							return;
						}
						ClearFloatKeyDrag();
					}
				}

				if (bCanvasHovered != FALSE)
				{
					if ((IO.WantTextInput == false) && (ImGui::IsKeyPressed(ImGuiKey_Escape, false) != false))
					{
						ClearFloatKeyDrag();
						m_bFloatBoxSelecting = FALSE;
						ClearFloatKeySelection();
					}
					if ((IO.WantTextInput == false) && (m_bFloatDragging == FALSE)
						&& (m_bFloatBoxSelecting == FALSE) && (m_SelectedFloatKeyIndices.Num() > 0)
						&& (ImGui::IsKeyPressed(ImGuiKey_Delete, false) != false))
					{
						TArray<TArray<EFloatAnimationCurve>> NewCurves = InDocument.GetDraftFloatCurves();
						if ((m_SelectedClipIndex >= 0) && (m_SelectedClipIndex < NewCurves.Num())
							&& (m_SelectedFloatCurveIndex >= 0)
							&& (m_SelectedFloatCurveIndex < NewCurves[m_SelectedClipIndex].Num()))
						{
							TArray<INT32> RemoveIndices = m_SelectedFloatKeyIndices;
							RemoveIndices.Sort([](const INT32 InA, const INT32 InB) -> BOOL32
							{
								return ((InA > InB) ? TRUE : FALSE);
							});
							EFloatAnimationCurve& EditedCurve = NewCurves[m_SelectedClipIndex][m_SelectedFloatCurveIndex];
							for (INT32 Index = 0; Index < RemoveIndices.Num(); Index++)
							{
								const INT32 KeyIndex = RemoveIndices[Index];
								if ((KeyIndex >= 0) && (KeyIndex < EditedCurve.Keys.Num()))
								{
									EditedCurve.Keys.RemoveAt(KeyIndex);
								}
							}
							const BOOL32 bCurveRemoved = ((EditedCurve.Keys.Num() <= 0) ? TRUE : FALSE);
							if (bCurveRemoved != FALSE)
							{
								NewCurves[m_SelectedClipIndex].RemoveAt(m_SelectedFloatCurveIndex);
							}
							RunMutation(InDocument, [&InDocument, &NewCurves](EString& OutError) -> BOOL32
							{
								return InDocument.CommitFloatCurves(NewCurves, OutError);
							}, ((bCurveRemoved != FALSE) ? EString("Float curve removed.")
								: EString("Float curve keys removed.")));
							if (bCurveRemoved != FALSE)
							{
								m_SelectedFloatCurveIndex = -1;
								InDocument.Selection.Type = EEditorSelectionType::CLIP;
								InDocument.Selection.ObjectIndex = m_SelectedClipIndex;
							}
							ClearFloatKeySelection();
							return;
						}
					}
				}

				for (INT32 Index = 0; Index < m_SelectedFloatKeyIndices.Num(); Index++)
				{
					const INT32 KeyIndex = m_SelectedFloatKeyIndices[Index];
					if ((KeyIndex >= 0) && (KeyIndex < Curve.Keys.Num()))
					{
						const ImVec2 KeyPosition = KeyScreenPosition(Curve.Keys[KeyIndex]);
						const FLOAT Radius = ((KeyIndex == m_SelectedFloatKeyIndex) ? 7.0f : 5.0f);
						DrawList->AddCircle(KeyPosition, Radius, IM_COL32(255, 205, 90, 255), 0, 1.5f);
					}
				}
			}
			ImGui::BeginChild("##float_key_list", ImVec2(0.0f, ImGui::GetTextLineHeightWithSpacing() * 7.0f), true);
			for (INT32 KeyIndex = 0; KeyIndex < Curve.Keys.Num(); KeyIndex++)
			{
				ImGui::PushID(KeyIndex);
				FLOAT KeySeconds = ((TicksPerSecond > 0.0f) ? (Curve.Keys[KeyIndex].Time / TicksPerSecond) : 0.0f);
				FLOAT KeyValue = Curve.Keys[KeyIndex].Value;
				BOOL32 bChanged = FALSE;
				ImGui::SetNextItemWidth(90.0f);
				if (ImGui::DragFloat("Time", &KeySeconds, 0.005f, 0.0f, Duration, "%.3fs"))
				{
					bChanged = TRUE;
				}
				ImGui::SameLine();
				ImGui::SetNextItemWidth(90.0f);
				if (ImGui::DragFloat("Value", &KeyValue, 0.01f, -100.0f, 100.0f, "%.3f"))
				{
					bChanged = TRUE;
				}
				ImGui::SameLine();
				const BOOL32 bDeleteKey = ImGui::SmallButton("x");
				if (bChanged)
				{
					TArray<TArray<EFloatAnimationCurve>> NewCurves = InDocument.GetDraftFloatCurves();
					NewCurves[m_SelectedClipIndex][m_SelectedFloatCurveIndex].Keys[KeyIndex]
						= EFloatAnimationCurve::TKey(KeySeconds * TicksPerSecond, KeyValue);
					RunMutation(InDocument, [&InDocument, &NewCurves](EString& OutError) -> BOOL32
					{
						return InDocument.CommitFloatCurves(NewCurves, OutError);
					}, EString("Float curve key updated."));
					ClearFloatKeySelection();
					ImGui::PopID();
					break;
				}
				if (bDeleteKey)
				{
					TArray<TArray<EFloatAnimationCurve>> NewCurves = InDocument.GetDraftFloatCurves();
					EFloatAnimationCurve& EditedCurve = NewCurves[m_SelectedClipIndex][m_SelectedFloatCurveIndex];
					EditedCurve.Keys.RemoveAt(KeyIndex);
					const BOOL32 bCurveRemoved = ((EditedCurve.Keys.Num() <= 0) ? TRUE : FALSE);
					if (bCurveRemoved != FALSE)
					{
						NewCurves[m_SelectedClipIndex].RemoveAt(m_SelectedFloatCurveIndex);
					}
					RunMutation(InDocument, [&InDocument, &NewCurves](EString& OutError) -> BOOL32
					{
						return InDocument.CommitFloatCurves(NewCurves, OutError);
					}, ((bCurveRemoved != FALSE) ? EString("Float curve removed.") : EString("Float curve key removed.")));
					if (bCurveRemoved != FALSE)
					{
						m_SelectedFloatCurveIndex = -1;
						ClearFloatKeySelection();
						InDocument.Selection.Type = EEditorSelectionType::CLIP;
						InDocument.Selection.ObjectIndex = m_SelectedClipIndex;
					}
					ImGui::PopID();
					break;
				}
				ImGui::PopID();
			}
			ImGui::EndChild();
			if (ImGui::Button("Add Key At Playhead"))
			{
				TArray<TArray<EFloatAnimationCurve>> NewCurves = InDocument.GetDraftFloatCurves();
				EFloatAnimationCurve& Edited = NewCurves[m_SelectedClipIndex][m_SelectedFloatCurveIndex];
				const FLOAT NewValue = (Edited.Keys.Num() > 0) ? Edited.Keys[Edited.Keys.Num() - 1].Value : 0.0f;
				const FLOAT KeySeconds = EMath::Clamp(m_Transport.Time, 0.0f, Duration);
				Edited.Keys.Add(EFloatAnimationCurve::TKey(KeySeconds * TicksPerSecond, NewValue));
				Edited.Keys.Sort([](const EFloatAnimationCurve::TKey& InA
					, const EFloatAnimationCurve::TKey& InB) -> BOOL32
					{
						return ((InA.Time < InB.Time) ? TRUE : FALSE);
					});
				RunMutation(InDocument, [&InDocument, &NewCurves](EString& OutError) -> BOOL32
				{
					return InDocument.CommitFloatCurves(NewCurves, OutError);
				}, EString("Float curve key added."));
				ClearFloatKeySelection();
			}
			ImGui::SameLine();
			if (ImGui::Button("Delete Curve"))
			{
				TArray<TArray<EFloatAnimationCurve>> NewCurves = InDocument.GetDraftFloatCurves();
				NewCurves[m_SelectedClipIndex].RemoveAt(m_SelectedFloatCurveIndex);
				RunMutation(InDocument, [&InDocument, &NewCurves](EString& OutError) -> BOOL32
				{
					return InDocument.CommitFloatCurves(NewCurves, OutError);
				}, EString("Float curve removed."));
				m_SelectedFloatCurveIndex = -1;
				ClearFloatKeySelection();
				InDocument.Selection.Type = EEditorSelectionType::CLIP;
			}
			return;
		}
		if (Clip->AnimationCurves.Num() <= 0)
		{
			ImGui::TextDisabled("No curves. Select a float curve or add one in the left panel.");
			return;
		}
		m_SelectedCurveIndex = EMath::Clamp(m_SelectedCurveIndex, 0, Clip->AnimationCurves.Num() - 1);
		const EBoneAnimationCurve& Curve = Clip->AnimationCurves[m_SelectedCurveIndex];
		ImGui::Text("Bone: %s  (%d keys)", *Curve.BoneName, CurveKeyCount(Curve));
		if (Curve.PositionKeys.Num() > 0)
		{
			EAnimationCurvePlot::DrawVectorKeys("Position", Curve.PositionKeys, Duration, Width, 60.0f);
		}
		if (Curve.RotationKeys.Num() > 0)
		{
			EAnimationCurvePlot::DrawRotationKeys(Curve.RotationKeys, Duration, Width, 60.0f);
		}
		if (Curve.ScalingKeys.Num() > 0)
		{
			EAnimationCurvePlot::DrawVectorKeys("Scaling", Curve.ScalingKeys, Duration, Width, 60.0f);
		}
	}

	void FClipEditorPanel::DrawInspector(FClipDocument& InDocument)
	{
		FImGuiIdScope InspectorScope("ClipInspector");
		ImGui::TextDisabled("Inspector");
		ImGui::Separator();
		if ((InDocument.Selection.Is(EEditorSelectionType::NOTIFY))
			&& (m_SelectedNotifyIndex >= 0))
		{
			DrawNotifyInspector(InDocument, m_SelectedNotifyIndex);
		}
		else if (InDocument.Selection.Is(EEditorSelectionType::FLOAT_CURVE))
		{
			const TArray<EFloatAnimationCurve>& FloatCurves = InDocument.GetDraftFloatCurves()[m_SelectedClipIndex];
			if ((m_SelectedFloatCurveIndex >= 0) && (m_SelectedFloatCurveIndex < FloatCurves.Num()))
			{
				const EFloatAnimationCurve& Curve = FloatCurves[m_SelectedFloatCurveIndex];
				ImGui::Text("Float curve: %s", Curve.Name.GetData());
				ImGui::TextDisabled("Keys: %d", Curve.Keys.Num());
				ImGui::TextDisabled("Edit keys in the Curves tab; Save writes the sidecar.");
			}
		}
		else if (InDocument.Selection.Is(EEditorSelectionType::CURVE))
		{
			const ESkeletonAnimationClip* Clip = GetSelectedClip(InDocument);
			if ((Clip) && (m_SelectedCurveIndex >= 0) && (m_SelectedCurveIndex < Clip->AnimationCurves.Num()))
			{
				const EBoneAnimationCurve& Curve = Clip->AnimationCurves[m_SelectedCurveIndex];
				ImGui::Text("Curve: %s", *Curve.BoneName);
				ImGui::TextDisabled("Keys: %d", CurveKeyCount(Curve));
				ImGui::TextDisabled("Use the Curves tab for the plot.");
			}
		}
		else
		{
			DrawClipInspector(InDocument);
		}
	}

	void FClipEditorPanel::DrawClipInspector(FClipDocument& InDocument)
	{
		const ESkeletonAnimationClip* Clip = GetSelectedClip(InDocument);
		if (!Clip)
		{
			return;
		}
		ImGui::Text("Clip: %s", *Clip->ClipName);
		ImGui::Text("Clip ID: %016llX", static_cast<unsigned long long>(Clip->ClipId));
		ImGui::Text("Key storage: %s", (Clip->KeyStorage == ANIMATION_KEY_STORAGE_FLOAT) ? "Float" : "Packed");
		const EString TagsSource = InDocument.AssetPath + EString(":clip_tags:") + ToString(m_SelectedClipIndex);
		if (m_ClipTagsBufferSource != TagsSource)
		{
			m_ClipTagsBuffer.SetText((InDocument.GetDraftTags().Num() > m_SelectedClipIndex)
				? JoinClipTags(InDocument.GetDraftTags()[m_SelectedClipIndex]) : EString());
			m_ClipTagsBufferSource = TagsSource;
		}
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputTextWithHint("##clip_tags", "Tags (comma separated)"
			, m_ClipTagsBuffer.GetData(), m_ClipTagsBuffer.GetCapacity());
		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			TArray<TArray<EString>> NewTags = InDocument.GetDraftTags();
			if ((m_SelectedClipIndex >= 0) && (m_SelectedClipIndex < NewTags.Num()))
			{
				NewTags[m_SelectedClipIndex] = SplitClipTags(m_ClipTagsBuffer.ToString());
				RunMutation(InDocument, [&InDocument, &NewTags](EString& OutError) -> BOOL32
				{
					return InDocument.CommitClipTags(NewTags, OutError);
				}, EString("Clip tags updated."));
			}
		}
		if (Clip->ClipId != 0u)
		{
			TArray<FAnimationClipReference> References;
			EAnimationManager::GetManagerSingleton()->FindClipReferences(Clip->ClipId, References);
			ImGui::TextDisabled("Clip references: %d", References.Num());
			if ((References.Num() > 0) && (ImGui::IsItemHovered()))
			{
				ImGui::BeginTooltip();
				for (INT32 ReferenceIndex = 0; ReferenceIndex < References.Num(); ReferenceIndex++)
				{
					ImGui::Text("%s / %s", *References[ReferenceIndex].AssetName, *References[ReferenceIndex].ClipName);
				}
				ImGui::EndTooltip();
			}
		}
		ImGui::Text("Duration: %.3fs", ClipDurationSeconds(*Clip));
		ImGui::Text("Curves: %d", Clip->AnimationCurves.Num());
		ImGui::Text("Notifies: %d", InDocument.GetDraftNotifies()[m_SelectedClipIndex].Num());
		ImGui::Separator();
		DrawRootMotionInspector(InDocument);
		ImGui::Separator();
		if (ImGui::Button("Add Notify", ImVec2(-FLT_MIN, 0.0f)))
		{
			AddNotify(InDocument);
			return;
		}
		ImGui::Separator();
		const TArray<FAnimNotifyEvent>& Notifies = InDocument.GetDraftNotifies()[m_SelectedClipIndex];
		for (INT32 NotifyIndex = 0; NotifyIndex < Notifies.Num(); NotifyIndex++)
		{
			const FAnimNotifyEvent& Notify = Notifies[NotifyIndex];
			ImGui::PushID(NotifyIndex);
			CHAR Label[192] = "";
			::snprintf(Label, sizeof(Label), "%s  @ %.3fs%s", *Notify.NotifyName, Notify.Time
				, (Notify.bIsState != FALSE ? "  [state]" : ""));
			if (ImGui::Selectable(Label, (NotifyIndex == m_SelectedNotifyIndex)))
			{
				m_SelectedNotifyIndex = NotifyIndex;
				InDocument.Selection.Type = EEditorSelectionType::NOTIFY;
				InDocument.Selection.ObjectIndex = m_SelectedClipIndex;
				InDocument.Selection.SubIndex = NotifyIndex;
				ResetNotifyBuffers();
			}
			ImGui::PopID();
		}
	}

	BOOL32 FClipEditorPanel::CommitRootMotionProfile(FClipDocument& InDocument
		, const FAnimationRootMotionProfile& InProfile)
	{
		const INT32 ClipIndex = m_SelectedClipIndex;
		RunMutation(InDocument, [&InDocument, ClipIndex, InProfile](EString& OutError) -> BOOL32
			{
				return InDocument.CommitRootMotion(ClipIndex, InProfile, OutError);
			}, EString("Root motion profile updated."));
		return ((m_bStatusSucceeded != FALSE) ? TRUE : FALSE);
	}

	void FClipEditorPanel::DrawRootMotionInspector(FClipDocument& InDocument)
	{
		const TArray<FAnimationRootMotionProfile>& DraftRootMotions = InDocument.GetDraftRootMotions();
		if ((m_SelectedClipIndex < 0) || (m_SelectedClipIndex >= DraftRootMotions.Num()))
		{
			ImGui::TextDisabled("Root motion profile is unavailable.");
			return;
		}
		const FAnimationRootMotionProfile Profile = DraftRootMotions[m_SelectedClipIndex];
		const EString BufferKey = InDocument.AssetPath + EString(PE_TEXT(":rootmotion:"))
			+ ToString(m_SelectedClipIndex) + EString(PE_TEXT(":")) + Profile.SourceBoneName;
		if (m_RootMotionBoneBufferSource != BufferKey)
		{
			m_RootMotionBoneBuffer.SetText(Profile.SourceBoneName);
			m_RootMotionBoneBufferSource = BufferKey;
		}
		ImGui::TextDisabled("Root Motion");
		bool bEnabled = (Profile.bEnabled != FALSE);
		if (ImGui::Checkbox("Enable Root Motion", &bEnabled))
		{
			FAnimationRootMotionProfile Edited = Profile;
			Edited.bEnabled = (bEnabled ? TRUE : FALSE);
			CommitRootMotionProfile(InDocument, Edited);
			return;
		}

		const ESkeleton* Skeleton = ((m_PreviewView.GetSkeletonAsset())
			? m_PreviewView.GetSkeletonAsset()->GetStoragedResource() : nullptr);
		if ((Skeleton) && (Skeleton->GetBoneCount() > 0))
		{
			const EString CurrentBoneLabel = ((Profile.SourceBoneName.Length() > 0u)
				? Profile.SourceBoneName : EString("Select source bone"));
			if (ImGui::BeginCombo("##root_motion_bone_combo", *CurrentBoneLabel))
			{
				INT32 PickedBoneIndex = -1;
				const ESkeleton::EBonePart& Bones = Skeleton->GetBonePart();
				for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
				{
					const EString& BoneName = Bones[BoneIndex].Name;
					const BOOL32 bSelected = (Profile.SourceBoneName == BoneName) ? TRUE : FALSE;
					ImGui::PushID(BoneIndex);
					if (ImGui::Selectable(((BoneName.Length() > 0u) ? *BoneName : "(unnamed)"), (bSelected != FALSE)))
					{
						PickedBoneIndex = BoneIndex;
					}
					if (bSelected != FALSE)
					{
						ImGui::SetItemDefaultFocus();
					}
					ImGui::PopID();
				}
				ImGui::EndCombo();
				if (PickedBoneIndex >= 0)
				{
					FAnimationRootMotionProfile Edited = Profile;
					Edited.SourceBoneName = Bones[PickedBoneIndex].Name;
					CommitRootMotionProfile(InDocument, Edited);
					return;
				}
			}
		}
		ImGui::SetNextItemWidth(-FLT_MIN);
		m_RootMotionBoneBuffer.InputText("##root_motion_bone");
		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			FAnimationRootMotionProfile Edited = Profile;
			Edited.SourceBoneName = m_RootMotionBoneBuffer.ToString();
			if (CommitRootMotionProfile(InDocument, Edited) == FALSE)
			{
				m_RootMotionBoneBuffer.SetText(Profile.SourceBoneName);
			}
			return;
		}

		const CHAR* TranslationLabel = "None";
		if (Profile.TranslationMode == EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_FULL3D)
		{
			TranslationLabel = "Full3D";
		}
		else if (Profile.TranslationMode == EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_GROUND_PLANE)
		{
			TranslationLabel = "GroundPlane";
		}
		ImGui::SetNextItemWidth(-FLT_MIN);
		if (ImGui::BeginCombo("##root_motion_translation", TranslationLabel))
		{
			BOOL32 bPicked = FALSE;
			EAnimationRootMotionTranslation PickedMode = Profile.TranslationMode;
			if (ImGui::Selectable("None", (Profile.TranslationMode == EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_NONE)))
			{
				PickedMode = EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_NONE;
				bPicked = TRUE;
			}
			if (ImGui::Selectable("GroundPlane", (Profile.TranslationMode == EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_GROUND_PLANE)))
			{
				PickedMode = EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_GROUND_PLANE;
				bPicked = TRUE;
			}
			if (ImGui::Selectable("Full3D", (Profile.TranslationMode == EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_FULL3D)))
			{
				PickedMode = EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_FULL3D;
				bPicked = TRUE;
			}
			ImGui::EndCombo();
			if (bPicked != FALSE)
			{
				FAnimationRootMotionProfile Edited = Profile;
				Edited.TranslationMode = PickedMode;
				CommitRootMotionProfile(InDocument, Edited);
				return;
			}
		}

		const CHAR* RotationLabel = "None";
		if (Profile.RotationMode == EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_FULL3D)
		{
			RotationLabel = "Full3D";
		}
		else if (Profile.RotationMode == EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_YAW)
		{
			RotationLabel = "Yaw";
		}
		ImGui::SetNextItemWidth(-FLT_MIN);
		if (ImGui::BeginCombo("##root_motion_rotation", RotationLabel))
		{
			BOOL32 bPicked = FALSE;
			EAnimationRootMotionRotation PickedMode = Profile.RotationMode;
			if (ImGui::Selectable("None", (Profile.RotationMode == EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_NONE)))
			{
				PickedMode = EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_NONE;
				bPicked = TRUE;
			}
			if (ImGui::Selectable("Yaw", (Profile.RotationMode == EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_YAW)))
			{
				PickedMode = EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_YAW;
				bPicked = TRUE;
			}
			if (ImGui::Selectable("Full3D", (Profile.RotationMode == EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_FULL3D)))
			{
				PickedMode = EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_FULL3D;
				bPicked = TRUE;
			}
			ImGui::EndCombo();
			if (bPicked != FALSE)
			{
				FAnimationRootMotionProfile Edited = Profile;
				Edited.RotationMode = PickedMode;
				CommitRootMotionProfile(InDocument, Edited);
				return;
			}
		}

		FLOAT GroundAxis[3] = { Profile.GroundAxis.x, Profile.GroundAxis.y, Profile.GroundAxis.z };
		ImGui::TextUnformatted("Ground Axis");
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputFloat3("##root_motion_ground_axis", GroundAxis, "%.3f");
		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			FAnimationRootMotionProfile Edited = Profile;
			Edited.GroundAxis = Vector3(GroundAxis[0], GroundAxis[1], GroundAxis[2]);
			CommitRootMotionProfile(InDocument, Edited);
			return;
		}

		FLOAT Scale = Profile.Scale;
		ImGui::TextUnformatted("Scale");
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputFloat("##root_motion_scale", &Scale, 0.0f, 0.0f, "%.3f");
		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			FAnimationRootMotionProfile Edited = Profile;
			Edited.Scale = Scale;
			CommitRootMotionProfile(InDocument, Edited);
			return;
		}
		if (Profile.bEnabled == FALSE)
		{
			ImGui::TextDisabled("Disabled clips emit no root motion delta.");
		}
	}

	void FClipEditorPanel::DrawNotifyInspector(FClipDocument& InDocument, INT32 InNotifyIndex)
	{
		const TArray<FAnimNotifyEvent>& Notifies = InDocument.GetDraftNotifies()[m_SelectedClipIndex];
		if ((InNotifyIndex < 0) || (InNotifyIndex >= Notifies.Num()))
		{
			return;
		}
		FAnimNotifyEvent Notify = Notifies[InNotifyIndex];
		const EString BufferSource = EString("clip:") + ToString(m_SelectedClipIndex)
			+ EString(":") + ToString(InNotifyIndex);
		if (m_NotifyBufferSource != BufferSource)
		{
			m_NotifyNameBuffer.SetText(Notify.NotifyName);
			m_NotifyClassBuffer.SetText(Notify.NotifyClassName);
			m_NotifyAssetBuffer.SetText(Notify.NotifyAssetName);
			m_NotifyPayloadBuffer.SetText(Notify.PayloadJson);
			m_NotifyBufferSource = BufferSource;
		}

		ImGui::Text("Notify: %s", *Notify.NotifyName);
		ImGui::SetNextItemWidth(-FLT_MIN);
		m_NotifyNameBuffer.InputText("##notify_name");
		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			Notify.NotifyName = m_NotifyNameBuffer.ToString();
			CommitSelectedNotify(InDocument, Notify, EString("Notify name updated."));
			return;
		}

		const TArray<EString> ClassNames = EAnimNotifyRegistry::GetRegisteredClassNames();
		// A resolved notify asset owns class/state; editing the class here would be overwritten
		// when the asset is reloaded. Show it read-only and offer an explicit "clear reference".
		const BOOL32 bUsesNotifyAsset = (Notify.NotifyAssetName.Length() > 0u);
		if (bUsesNotifyAsset != FALSE)
		{
			ImGui::Text("Class: %s (from asset)", ((Notify.NotifyClassName.Length() > 0u)
				? *Notify.NotifyClassName : "None"));
		}
		else
		{
			ImGui::SetNextItemWidth(-FLT_MIN);
			if (ImGui::BeginCombo("##notify_class", ((Notify.NotifyClassName.Length() > 0u)
				? *Notify.NotifyClassName : "None")))
			{
				BOOL32 bClassCommitted = FALSE;
				for (INT32 ClassIndex = 0; ClassIndex < ClassNames.Num(); ClassIndex++)
				{
					BOOL32 bClassIsState = FALSE;
					const BOOL32 bKnownClass = EAnimNotifyRegistry::IsStateClass(ClassNames[ClassIndex], bClassIsState);
					EString ClassLabel = ClassNames[ClassIndex];
					if (bKnownClass != FALSE)
					{
						ClassLabel += ((bClassIsState != FALSE) ? EString(" (State)") : EString(" (Instant)"));
					}
					const BOOL8 bSelected = (Notify.NotifyClassName == ClassNames[ClassIndex]);
					if (ImGui::Selectable(*ClassLabel, bSelected))
					{
						Notify.NotifyClassName = ClassNames[ClassIndex];
						// The class defines the event kind: state classes implement Begin/Tick/End,
						// instant classes implement Notify. Sync the flag before Compile() checks it.
						if (bKnownClass != FALSE)
						{
							Notify.bIsState = bClassIsState;
						}
						if (Notify.bIsState != FALSE)
						{
							Notify.StateDuration = EMath::Max(Notify.StateDuration, 0.1f);
							Notify.bStateDurationOverride = TRUE;
						}
						Notify.ResetCompiledNotify();
						Notify.Compile();
						bClassCommitted = TRUE;
						break;
					}
					if (bSelected)
					{
						ImGui::SetItemDefaultFocus();
					}
				}
				ImGui::EndCombo();
				if (bClassCommitted != FALSE)
				{
					CommitSelectedNotify(InDocument, Notify, EString("Notify class updated."));
					return;
				}
			}
		}

		ImGui::SetNextItemWidth(-FLT_MIN);
		m_NotifyAssetBuffer.InputText("##notify_asset");
		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			Notify.NotifyAssetName = m_NotifyAssetBuffer.ToString();
			CommitSelectedNotify(InDocument, Notify, EString("Notify asset updated."));
			return;
		}
		if ((bUsesNotifyAsset != FALSE) && (ImGui::Button("Clear Asset Reference")))
		{
			Notify.NotifyAssetName = EString();
			Notify.ResetCompiledNotify();
			Notify.Compile();
			CommitSelectedNotify(InDocument, Notify, EString("Notify asset reference cleared."));
			return;
		}

		FLOAT Time = Notify.Time;
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputFloat("##notify_time", &Time, 0.0f, 0.0f, "%.3f");
		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			Notify.Time = EMath::Clamp(Time, 0.0f, GetSelectedClipDuration(InDocument));
			CommitSelectedNotify(InDocument, Notify, EString("Notify time updated."));
			return;
		}

		// The class is the single source of truth for instant vs state. The old independent
		// checkbox could produce a state event with an instant class (or vice versa), which
		// Compile() then disabled.
		const CHAR* ClassNameText = ((Notify.NotifyClassName.Length() > 0u)
			? *Notify.NotifyClassName : "None");
		if (Notify.CachedNotify)
		{
			ImGui::Text("Kind: %s", (Notify.bIsState != FALSE) ? "State" : "Instant");
		}
		else
		{
			ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f)
				, "Class '%s' is missing or does not match its State flag.", ClassNameText);
			ImGui::TextDisabled("Select the class again to synchronize the event kind.");
		}
		if (Notify.bIsState != FALSE)
		{
			FLOAT Duration = Notify.StateDuration;
			ImGui::SetNextItemWidth(-FLT_MIN);
			ImGui::InputFloat("##notify_duration", &Duration, 0.0f, 0.0f, "%.3f");
			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				Notify.StateDuration = EMath::Max(Duration, 0.0f);
				Notify.bStateDurationOverride = TRUE;
				CommitSelectedNotify(InDocument, Notify, EString("Notify duration updated."));
				return;
			}
		}

		ImGui::SetNextItemWidth(-FLT_MIN);
		m_NotifyPayloadBuffer.InputText("##notify_payload");
		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			Notify.PayloadJson = m_NotifyPayloadBuffer.ToString();
			Notify.bPayloadOverride = TRUE;
			CommitSelectedNotify(InDocument, Notify, EString("Notify payload updated."));
			return;
		}

		if (ImGui::Button("Delete Notify", ImVec2(-FLT_MIN, 0.0f)))
		{
			DeleteSelectedNotify(InDocument);
		}
	}

	void FClipEditorPanel::DrawBottomTabs(FClipDocument& InDocument)
	{
		if (ImGui::BeginTabBar("##clip_bottom_tabs"))
		{
			if (ImGui::BeginTabItem("Timeline"))
			{
				DrawTimelineArea(InDocument);
				ImGui::EndTabItem();
			}
			if (ImGui::BeginTabItem("Curves"))
			{
				DrawCurveArea(InDocument);
				ImGui::EndTabItem();
			}
			if (ImGui::BeginTabItem("Diagnostics"))
			{
				DrawDiagnostics(InDocument);
				ImGui::EndTabItem();
			}
			if (ImGui::BeginTabItem("Import Settings"))
			{
				DrawImportSettings(InDocument);
				ImGui::EndTabItem();
			}
			if (ImGui::BeginTabItem("Source"))
			{
				DrawSource(InDocument);
				ImGui::EndTabItem();
			}
			ImGui::EndTabBar();
		}
	}

	void FClipEditorPanel::DrawImportSettings(FClipDocument& InDocument)
	{
		if (m_ImportSettingsAssetName != InDocument.AssetName)
		{
			m_ImportSettingsAssetName = InDocument.AssetName;
			m_bImportSettingsLoaded = EAssetSourceRegistry::Resolve(
				EAssetSourceFamilyType::ANIMATION, InDocument.AssetName, m_ImportSettingsSource);
			if (m_bImportSettingsLoaded != FALSE)
			{
				m_ImportSkeletonBuffer.SetText(m_ImportSettingsSource.SkeletonName);
				m_ImportRootBoneBuffer.SetText(m_ImportSettingsSource.RootBoneName);
				m_ImportClipBuffer.SetText(m_ImportSettingsSource.ClipName);
				m_ImportTagsBuffer.SetText(JoinClipTags(m_ImportSettingsSource.Tags));
				m_ImportSyncMarkersBuffer.SetText(m_ImportSettingsSource.SyncMarkers);
				m_bImportStripRootTranslation = m_ImportSettingsSource.bStripRootTranslation;
			}
		}
		if (m_bImportSettingsLoaded == FALSE)
		{
			ImGui::TextDisabled("No Animation entry in AssetSources for %s.", *InDocument.AssetName);
			return;
		}
		ImGui::Text("Source: %s%s.%s", *m_ImportSettingsSource.ImportPath
			, *m_ImportSettingsSource.ImportName, *m_ImportSettingsSource.ImportFileType);
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputTextWithHint("##import_skeleton", "Skeleton hint"
			, m_ImportSkeletonBuffer.GetData(), m_ImportSkeletonBuffer.GetCapacity());
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputTextWithHint("##import_root_bone", "Root bone hint"
			, m_ImportRootBoneBuffer.GetData(), m_ImportRootBoneBuffer.GetCapacity());
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputTextWithHint("##import_clip", "Clip filter (empty = all takes)"
			, m_ImportClipBuffer.GetData(), m_ImportClipBuffer.GetCapacity());
		bool bReduceKeys = (m_ImportSettingsSource.bReduceAnimationKeys != FALSE);
		if (ImGui::Checkbox("Reduce Keys", &bReduceKeys))
		{
			m_ImportSettingsSource.bReduceAnimationKeys = (bReduceKeys ? TRUE : FALSE);
		}
		ImGui::SameLine();
		bool bQuantizeKeys = (m_ImportSettingsSource.bQuantizeAnimationKeys != FALSE);
		if (ImGui::Checkbox("Quantize Keys", &bQuantizeKeys))
		{
			m_ImportSettingsSource.bQuantizeAnimationKeys = (bQuantizeKeys ? TRUE : FALSE);
		}
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputTextWithHint("##import_tags", "Tags (comma separated)"
			, m_ImportTagsBuffer.GetData(), m_ImportTagsBuffer.GetCapacity());
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputTextWithHint("##import_sync_markers", "Sync markers (Curve:t1,t2; Curve2:t1,t2)"
			, m_ImportSyncMarkersBuffer.GetData(), m_ImportSyncMarkersBuffer.GetCapacity());
		INT32 QuantizeBits = EMath::Clamp(m_ImportSettingsSource.QuantizeBits, 4, 16);
		ImGui::SetNextItemWidth(180.0f);
		if (ImGui::SliderInt("Quantize bits", &QuantizeBits, 4, 16))
		{
			m_ImportSettingsSource.QuantizeBits = QuantizeBits;
		}
		ImGui::SameLine();
		bool bStripRootTranslation = (m_bImportStripRootTranslation != FALSE);
		if (ImGui::Checkbox("Strip root translation", &bStripRootTranslation))
		{
			m_bImportStripRootTranslation = (bStripRootTranslation ? TRUE : FALSE);
		}
		m_ImportSettingsSource.bStripRootTranslation = m_bImportStripRootTranslation;
		INT32 ImportBoneLODDepth = EMath::Max(m_ImportSettingsSource.ImportBoneLODDepth, 0);
		ImGui::SetNextItemWidth(180.0f);
		if (ImGui::InputInt("Import bone LOD depth", &ImportBoneLODDepth))
		{
			m_ImportSettingsSource.ImportBoneLODDepth = EMath::Max(ImportBoneLODDepth, 0);
		}
		ImGui::SameLine();
		ImGui::TextDisabled("0 = all bones; deeper curves are dropped at import.");
		if (ImGui::Button("Save to AssetSources"))
		{
			m_ImportSettingsSource.SkeletonName = m_ImportSkeletonBuffer.ToString();
			m_ImportSettingsSource.RootBoneName = m_ImportRootBoneBuffer.ToString();
			m_ImportSettingsSource.ClipName = m_ImportClipBuffer.ToString();
			m_ImportSettingsSource.Tags = SplitClipTags(m_ImportTagsBuffer.ToString());
			m_ImportSettingsSource.SyncMarkers = m_ImportSyncMarkersBuffer.ToString();
			EString Error;
			if (EAssetSourceRegistry::UpdateAnimationSource(InDocument.AssetName
				, m_ImportSettingsSource, Error))
			{
				m_StatusMessage = EString("Import settings saved to AssetSources.");
				m_bStatusSucceeded = TRUE;
			}
			else
			{
				m_StatusMessage = Error;
				m_bStatusSucceeded = FALSE;
			}
		}
		auto ReimportFromSource = [&]()
		{
			m_ImportSettingsSource.SkeletonName = m_ImportSkeletonBuffer.ToString();
			m_ImportSettingsSource.RootBoneName = m_ImportRootBoneBuffer.ToString();
			m_ImportSettingsSource.ClipName = m_ImportClipBuffer.ToString();
			m_ImportSettingsSource.Tags = SplitClipTags(m_ImportTagsBuffer.ToString());
			m_ImportSettingsSource.SyncMarkers = m_ImportSyncMarkersBuffer.ToString();
			EString Error;
			if (!EAssetSourceRegistry::UpdateAnimationSource(InDocument.AssetName
				, m_ImportSettingsSource, Error))
			{
				m_StatusMessage = Error;
				m_bStatusSucceeded = FALSE;
				return;
			}
			if (!InDocument.Reimport(Error))
			{
				m_StatusMessage = Error;
				m_bStatusSucceeded = FALSE;
				return;
			}
			m_StatusMessage = EString("Reimported from source.");
			m_bStatusSucceeded = TRUE;
			ResetNotifyBuffers();
			m_SourceDocument = nullptr;
			m_BoundAnimationAsset = nullptr;
			m_BoundClipIndex = -1;
		};
		ImGui::SameLine();
		if (ImGui::Button("Reimport from Source"))
		{
			if (InDocument.IsDirty())
			{
				ImGui::OpenPopup("##clip_reimport_confirm");
			}
			else
			{
				ReimportFromSource();
			}
		}
		if (ImGui::BeginPopupModal("##clip_reimport_confirm", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		{
			ImGui::Text("Reimport will discard unsaved changes.");
			if (ImGui::Button("Discard and Reimport"))
			{
				ReimportFromSource();
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel"))
			{
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}
		ImGui::SameLine();
		ImGui::TextDisabled("Applied on the next import/reimport; the current PAsset is unchanged.");
		if (m_StatusMessage.Length() > 0u)
		{
			ImGui::TextColored((m_bStatusSucceeded != FALSE)
				? ImVec4(0.45f, 0.85f, 0.45f, 1.0f) : ImVec4(1.0f, 0.35f, 0.35f, 1.0f)
				, "%s", *m_StatusMessage);
		}
	}

	void FClipEditorPanel::DrawDiagnostics(FClipDocument& InDocument)
	{
		const TArray<FEditorDiagnostic>& Items = InDocument.Diagnostics.GetItems();
		if (Items.Num() <= 0)
		{
			ImGui::TextDisabled("No problems detected.");
			return;
		}
		for (INT32 DiagnosticIndex = 0; DiagnosticIndex < Items.Num(); DiagnosticIndex++)
		{
			const FEditorDiagnostic& Diagnostic = Items[DiagnosticIndex];
			const ImVec4 Color = (Diagnostic.Severity == EEditorDiagnosticSeverity::DIAGNOSTIC_ERROR)
				? ImVec4(1.0f, 0.35f, 0.35f, 1.0f)
				: ImVec4(1.0f, 0.8f, 0.35f, 1.0f);
			ImGui::PushID(DiagnosticIndex);
			ImGui::TextColored(Color, "%s", *Diagnostic.Message);
			ImGui::SameLine();
			if (ImGui::SmallButton("Locate"))
			{
				if ((Diagnostic.ObjectType == EEditorSelectionType::NOTIFY)
					&& (Diagnostic.ObjectIndex >= 0))
				{
					m_SelectedClipIndex = Diagnostic.ObjectIndex;
					m_SelectedNotifyIndex = Diagnostic.SubIndex;
					InDocument.Selection.Type = EEditorSelectionType::NOTIFY;
					InDocument.Selection.ObjectIndex = Diagnostic.ObjectIndex;
					InDocument.Selection.SubIndex = Diagnostic.SubIndex;
					ResetNotifyBuffers();
				}
			}
			ImGui::PopID();
		}
	}

	void FClipEditorPanel::DrawSource(FClipDocument& InDocument)
	{
		if (m_SourceDocument != &InDocument)
		{
			m_SourceBuffer.SetText(InDocument.DraftJson);
			m_SourceDocument = &InDocument;
		}
		if (ImGui::Button("Apply Text"))
		{
			const EString Text = m_SourceBuffer.ToString();
			RunMutation(InDocument, [&InDocument, Text](EString& OutError) -> BOOL32
				{
					return InDocument.CommitSourceText(Text, OutError);
				}, EString("Notify source applied."));
			if (InDocument.LastError.Length() <= 0u)
			{
				m_SourceBuffer.SetText(InDocument.DraftJson);
				ResetNotifyBuffers();
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("Revert Text"))
		{
			m_SourceBuffer.SetText(InDocument.DraftJson);
		}
		m_SourceBuffer.InputTextMultiline("##clip_source", ImVec2(-1.0f, -1.0f)
			, ImGuiInputTextFlags_AllowTabInput);
	}

	void FClipEditorPanel::BindPreview(FClipDocument& InDocument)
	{
		const ESkeletonAnimation* Animation = InDocument.GetAsset()->GetStoragedResource();
		if (!Animation)
		{
			return;
		}
		m_PreviewView.RefreshForSkeleton(Animation->GetSkeletonName(), TRUE);
		if (m_PreviewView.ConsumeAssetsChanged() != FALSE)
		{
			m_BoundAnimationAsset = nullptr;
			m_BoundClipIndex = -1;
		}
		if ((m_BoundAnimationAsset != InDocument.GetAsset())
			|| (m_BoundClipIndex != m_SelectedClipIndex))
		{
			m_PreviewView.GetScene().SetAnimationAsset(InDocument.GetAsset(), m_SelectedClipIndex);
			m_BoundAnimationAsset = InDocument.GetAsset();
			m_BoundClipIndex = m_SelectedClipIndex;
		}
		m_PreviewView.GetScene().SetPlayAnimation(m_Transport.bPlaying);
		m_PreviewView.GetScene().SetPlaybackRate(m_Transport.PlayRate);
		m_PreviewView.GetScene().SetPlaybackLoopMode(m_Transport.LoopMode);
	}

	void FClipEditorPanel::ApplyTransport(FClipDocument& InDocument
		, const FTransportInteraction& InInteraction)
	{
		m_PreviewView.GetScene().SetPlayAnimation(m_Transport.bPlaying);
		m_PreviewView.GetScene().SetPlaybackRate(m_Transport.PlayRate);
		m_PreviewView.GetScene().SetPlaybackLoopMode(m_Transport.LoopMode);
		if (InInteraction.bSeekRequested != FALSE)
		{
			m_Transport.Time = EMath::Clamp(InInteraction.SeekTime, 0.0f
				, EMath::Max(GetSelectedClipDuration(InDocument), 0.0f));
			m_Transport.bPlaying = FALSE;
			m_PreviewView.GetScene().SetPlayAnimation(FALSE);
			m_PreviewView.GetScene().SetPlaybackTimeSeconds(m_Transport.Time);
		}
	}

	void FClipEditorPanel::SyncTransport(FClipDocument& InDocument)
	{
		m_Transport.Duration = GetSelectedClipDuration(InDocument);
		if (!ImGui::IsAnyItemActive())
		{
			m_Transport.Time = m_PreviewView.GetScene().GetPlaybackTimeSeconds();
		}
		m_Transport.Time = EMath::Clamp(m_Transport.Time, 0.0f, m_Transport.Duration);
	}

	void FClipEditorPanel::RunMutation(FClipDocument& InDocument
		, const TFunction<BOOL32(EString&)>& InMutation, const EString& InSuccessMessage)
	{
		InDocument.Commands.BeginTransaction(InDocument.CaptureSnapshot());
		EString Error;
		if (InMutation(Error))
		{
			InDocument.Commands.CommitTransaction(InDocument.CaptureSnapshot());
			InDocument.LastError = EString();
			m_StatusMessage = InSuccessMessage;
			m_bStatusSucceeded = TRUE;
			m_SourceDocument = nullptr;
		}
		else
		{
			InDocument.Commands.CancelTransaction();
			InDocument.LastError = Error;
			m_StatusMessage = Error;
			m_bStatusSucceeded = FALSE;
		}
	}

	void FClipEditorPanel::CommitSelectedNotify(FClipDocument& InDocument, const FAnimNotifyEvent& InNotify
		, const EString& InSuccessMessage)
	{
		TArray<TArray<FAnimNotifyEvent>> NewNotifies = InDocument.GetDraftNotifies();
		if ((m_SelectedClipIndex < 0) || (m_SelectedClipIndex >= NewNotifies.Num())
			|| (m_SelectedNotifyIndex < 0)
			|| (m_SelectedNotifyIndex >= NewNotifies[m_SelectedClipIndex].Num()))
		{
			return;
		}
		NewNotifies[m_SelectedClipIndex][m_SelectedNotifyIndex] = InNotify;
		NewNotifies[m_SelectedClipIndex][m_SelectedNotifyIndex].ResetCompiledNotify();
		NewNotifies[m_SelectedClipIndex][m_SelectedNotifyIndex].Compile();
		RunMutation(InDocument, [&InDocument, &NewNotifies](EString& OutError) -> BOOL32
			{
				return InDocument.CommitNotifies(NewNotifies, OutError);
			}, InSuccessMessage);
		ResetNotifyBuffers();
	}

	void FClipEditorPanel::AddNotify(FClipDocument& InDocument)
	{
		TArray<TArray<FAnimNotifyEvent>> NewNotifies = InDocument.GetDraftNotifies();
		if ((m_SelectedClipIndex < 0) || (m_SelectedClipIndex >= NewNotifies.Num()))
		{
			return;
		}
		FAnimNotifyEvent Notify;
		Notify.NotifyName = DefaultNotifyName(NewNotifies, m_SelectedClipIndex);
		const TArray<EString> ClassNames = EAnimNotifyRegistry::GetRegisteredClassNames();
		// Prefer an instant class for a new event. The registry map has no stable order, and
		// picking a state class here would create an event whose State flag and class disagree.
		EString DefaultClass;
		BOOL32 bDefaultIsState = FALSE;
		for (INT32 ClassIndex = 0; ClassIndex < ClassNames.Num(); ClassIndex++)
		{
			BOOL32 bClassIsState = FALSE;
			if ((EAnimNotifyRegistry::IsStateClass(ClassNames[ClassIndex], bClassIsState) != FALSE)
				&& (bClassIsState == FALSE))
			{
				DefaultClass = ClassNames[ClassIndex];
				break;
			}
		}
		if ((DefaultClass.Length() <= 0u) && (ClassNames.Num() > 0))
		{
			DefaultClass = ClassNames[0];
			EAnimNotifyRegistry::IsStateClass(DefaultClass, bDefaultIsState);
		}
		if (DefaultClass.Length() > 0u)
		{
			Notify.NotifyClassName = DefaultClass;
			Notify.bIsState = bDefaultIsState;
		}
		if (Notify.bIsState != FALSE)
		{
			Notify.StateDuration = 0.1f;
			Notify.bStateDurationOverride = TRUE;
		}
		Notify.Time = EMath::Clamp(m_Transport.Time, 0.0f, GetSelectedClipDuration(InDocument));
		Notify.Compile();
		NewNotifies[m_SelectedClipIndex].Add(Notify);
		RunMutation(InDocument, [&InDocument, &NewNotifies](EString& OutError) -> BOOL32
			{
				return InDocument.CommitNotifies(NewNotifies, OutError);
			}, EString("Notify added."));
		m_SelectedNotifyIndex = NewNotifies[m_SelectedClipIndex].Num() - 1;
		InDocument.Selection.Type = EEditorSelectionType::NOTIFY;
		InDocument.Selection.ObjectIndex = m_SelectedClipIndex;
		InDocument.Selection.SubIndex = m_SelectedNotifyIndex;
		ResetNotifyBuffers();
	}

	void FClipEditorPanel::DeleteSelectedNotify(FClipDocument& InDocument)
	{
		TArray<TArray<FAnimNotifyEvent>> NewNotifies = InDocument.GetDraftNotifies();
		if ((m_SelectedClipIndex < 0) || (m_SelectedClipIndex >= NewNotifies.Num())
			|| (m_SelectedNotifyIndex < 0)
			|| (m_SelectedNotifyIndex >= NewNotifies[m_SelectedClipIndex].Num()))
		{
			return;
		}
		NewNotifies[m_SelectedClipIndex].RemoveAt(m_SelectedNotifyIndex);
		RunMutation(InDocument, [&InDocument, &NewNotifies](EString& OutError) -> BOOL32
			{
				return InDocument.CommitNotifies(NewNotifies, OutError);
			}, EString("Notify deleted."));
		m_SelectedNotifyIndex = -1;
		InDocument.Selection.Type = EEditorSelectionType::CLIP;
		InDocument.Selection.ObjectIndex = m_SelectedClipIndex;
		ResetNotifyBuffers();
	}

	void FClipEditorPanel::ResetNotifyBuffers()
	{
		m_NotifyBufferSource = EString();
	}

}

#endif
