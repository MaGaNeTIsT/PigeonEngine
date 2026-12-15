#include <Editor/AnimationEditorCore/BlendSpace/BlendSpaceEditorPanel.h>

#if ENGINE_EDITOR_ONLY

#include <Animation/BlendSpace/AnimationBlendSpace.h>
#include <Editor/AnimationEditorCore/Preview/PreviewRotationControl.h>
#include <AnimationBlendSpaceAsset/AnimationBlendSpaceAsset.h>
#include <MeshAsset/MeshAsset.h>
#include <SkeletonAsset/SkeletonAsset.h>
#include <Base/DataStructure/Text/Path.h>
#include <imgui.h>

namespace PigeonEngine
{

	namespace
	{
		EString JoinSyncCurves(const TArray<EName>& InNames)
		{
			EString Result;
			for (INT32 Index = 0; Index < InNames.Num(); Index++)
			{
				if (InNames[Index].IsValid() == FALSE)
				{
					continue;
				}
				if (Result.Length() > 0u)
				{
					Result += EString(", ");
				}
				Result += InNames[Index].ToString();
			}
			return Result;
		}

		TArray<EString> SplitSyncCurves(const EString& InText)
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
	}

	FBlendSpaceEditorPanel::FBlendSpaceEditorPanel()
	{
		m_PreviewView.Initialize("BlendSpacePreview");
		m_PreviewView.SetLayoutKind(EAnimationDocumentKind::BLEND_SPACE);
	}

	FBlendSpaceEditorPanel::~FBlendSpaceEditorPanel()
	{
		m_PreviewView.Shutdown();
	}

	void FBlendSpaceEditorPanel::EnsureInitialized()
	{
		m_PreviewView.Initialize("BlendSpacePreview");
		m_PreviewView.SetLayoutKind(EAnimationDocumentKind::BLEND_SPACE);
	}

	void FBlendSpaceEditorPanel::Draw(FBlendSpaceDocument& InDocument)
	{
		EnsureInitialized();
		InDocument.BeginFrame();
		const EAnimBlendSpace* Draft = InDocument.GetDraftBlendSpace();
		const EString PreferredSkeleton = (Draft ? Draft->SkeletonName : EString());
		m_PreviewView.RefreshForSkeleton(PreferredSkeleton, TRUE);
		m_PreviewView.Tick(ImGui::GetIO().DeltaTime);
		if ((m_BufferRevision != InDocument.GetDraftRevision()) || (m_BufferDocumentName != InDocument.AssetPath))
		{
			m_BufferDocumentName = InDocument.AssetPath;
			m_BufferRevision = InDocument.GetDraftRevision();
			ResetBuffers(Draft);
			if (Draft)
			{
				m_PreviewX = EMath::Clamp(m_PreviewX, Draft->MinX, Draft->MaxX);
				m_PreviewY = EMath::Clamp(m_PreviewY, Draft->MinY, Draft->MaxY);
			}
		}
		RebindPreview(InDocument);
		DrawToolbar(InDocument);
		DrawLayout(InDocument);
	}

	void FBlendSpaceEditorPanel::ResetBuffers(const EAnimBlendSpace* InBlendSpace)
	{
		m_SkeletonBuffer.SetText(InBlendSpace ? InBlendSpace->SkeletonName : EString());
		m_AnimationBuffer.SetText(InBlendSpace ? InBlendSpace->AnimationAssetName : EString());
		m_AxisXBuffer.SetText(InBlendSpace ? InBlendSpace->AxisXName : EString());
		m_AxisYBuffer.SetText(InBlendSpace ? InBlendSpace->AxisYName : EString());
		m_SyncCurveBuffer.SetText(InBlendSpace ? InBlendSpace->SyncCurveName.ToString() : EString());
		m_SyncCurvesBuffer.SetText(InBlendSpace ? JoinSyncCurves(InBlendSpace->SyncCurveNames) : EString());
		const INT32 SampleCount = (InBlendSpace ? InBlendSpace->Samples.Num() : 0);
		m_SampleAssetBuffers.SetNum(SampleCount);
		m_SampleClipBuffers.SetNum(SampleCount);
		for (INT32 Index = 0; Index < SampleCount; Index++)
		{
			m_SampleAssetBuffers[Index].SetText(InBlendSpace->Samples[Index].AnimationAssetName);
			m_SampleClipBuffers[Index].SetText(InBlendSpace->Samples[Index].ClipName);
		}
		m_BufferSampleCount = SampleCount;
		if ((m_SelectedSampleIndex < 0) || (m_SelectedSampleIndex >= SampleCount))
		{
			m_SelectedSampleIndex = ((SampleCount > 0) ? 0 : -1);
		}
	}

	void FBlendSpaceEditorPanel::RebindPreview(FBlendSpaceDocument& InDocument)
	{
		if (m_PreviewView.ConsumeAssetsChanged() != FALSE)
		{
			m_BoundBlendSpace = nullptr;
		}
		const EAnimBlendSpace* Draft = InDocument.GetDraftBlendSpace();
		const UINT64 Revision = InDocument.GetDraftRevision();
		if ((m_BoundBlendSpace != Draft) || (m_BoundRevision != Revision))
		{
			m_PreviewView.GetScene().ClearBlendSpace();
			if (Draft)
			{
				m_PreviewView.GetScene().SetBlendSpace(Draft);
				m_PreviewX = EMath::Clamp(m_PreviewX, Draft->MinX, Draft->MaxX);
				m_PreviewY = EMath::Clamp(m_PreviewY, Draft->MinY, Draft->MaxY);
			}
			m_BoundBlendSpace = Draft;
			m_BoundRevision = Revision;
		}
		m_PreviewView.GetScene().SetPlayAnimation(TRUE);
		m_PreviewView.GetScene().SetBlendSpacePosition(m_PreviewX, m_PreviewY);
	}

	void FBlendSpaceEditorPanel::DrawToolbar(FBlendSpaceDocument& InDocument)
	{
		if (ImGui::Button("Apply"))
		{
			EString Error;
			if (InDocument.Apply(Error))
			{
				SetStatus(EString("Applied draft to the live blend space."), TRUE);
				InDocument.LastError = EString();
				m_BufferRevision = 0xFFFFFFFFFFFFFFFFull;
			}
			else
			{
				SetStatus(Error, FALSE);
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("Save"))
		{
			EString Error;
			if (InDocument.Save(Error))
			{
				SetStatus(EString("Saved to disk."), TRUE);
				InDocument.LastError = EString();
				m_BufferRevision = 0xFFFFFFFFFFFFFFFFull;
			}
			else
			{
				SetStatus(Error, FALSE);
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("Reload"))
		{
			EString Error;
			if (InDocument.Reload(Error))
			{
				SetStatus(EString("Reloaded from disk."), TRUE);
				m_BufferRevision = 0xFFFFFFFFFFFFFFFFull;
			}
			else
			{
				SetStatus(Error, FALSE);
			}
		}
		ImGui::SameLine();
		ImGui::BeginDisabled(InDocument.Commands.CanUndo() == FALSE);
		if (ImGui::Button("Undo"))
		{
			FEditorSnapshot Snapshot;
			if (InDocument.Commands.Undo(InDocument.CaptureSnapshot(), Snapshot))
			{
				InDocument.RestoreSnapshot(Snapshot);
				m_BufferRevision = 0xFFFFFFFFFFFFFFFFull;
				SetStatus(EString("Undo."), TRUE);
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
				m_BufferRevision = 0xFFFFFFFFFFFFFFFFull;
				SetStatus(EString("Redo."), TRUE);
			}
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		if (InDocument.IsDirty())
		{
			ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.25f, 1.0f), "UNSAVED");
		}
		else if (InDocument.IsApplied() == FALSE)
		{
			ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.45f, 1.0f), "NOT APPLIED");
		}
		else
		{
			ImGui::TextDisabled("SYNCED");
		}
		ImGui::SameLine();
		ImGui::TextDisabled("%s", *InDocument.AssetPath);
		if (m_StatusMessage.Length() > 0u)
		{
			ImGui::TextColored((m_bStatusSucceeded != FALSE)
				? ImVec4(0.45f, 0.85f, 0.45f, 1.0f) : ImVec4(1.0f, 0.35f, 0.35f, 1.0f)
				, "%s", *m_StatusMessage);
		}
		ImGui::Separator();
	}

	void FBlendSpaceEditorPanel::DrawLayout(FBlendSpaceDocument& InDocument)
	{
		const ImVec2 Available = ImGui::GetContentRegionAvail();
		const FAnimationLayoutMetrics Layout = EAnimationEditorLayout::Resolve(
			EAnimationDocumentKind::BLEND_SPACE, Available.x, Available.y);
		if (Layout.bPreviewFocused != FALSE)
		{
			DrawPreview(InDocument);
			return;
		}
		FAnimationLayoutState& LayoutState = EAnimationEditorLayout::State(EAnimationDocumentKind::BLEND_SPACE);
		const FAnimationLayoutState Defaults = EAnimationEditorLayout::GetDefaultState(EAnimationDocumentKind::BLEND_SPACE);

		if (ImGui::BeginChild("##blend_space_main", ImVec2(0.0f, Layout.ContentHeight), false))
		{
			FLOAT LeftWidth = Layout.LeftWidth;
			if (Layout.bLeftVisible != FALSE)
			{
				if (ImGui::BeginChild("##blend_space_left", ImVec2(LeftWidth, 0.0f), false))
				{
					DrawMetadata(InDocument);
					ImGui::Separator();
					DrawSampleList(InDocument);
				}
				ImGui::EndChild();
				ImGui::SameLine();
				const FLOAT LeftMinSecond = 180.0f + ((Layout.bRightVisible != FALSE)
					? (Layout.RightWidth + FEditorSplitter::GetVerticalCost()) : 0.0f);
				if (FEditorSplitter::Vertical("##blend_space_left_split", LeftWidth, 180.0f, LeftMinSecond
					, Layout.TotalWidth, Layout.ContentHeight
					, Defaults.LeftRatio * Layout.TotalWidth) != FALSE)
				{
					LayoutState.LeftRatio = EMath::Clamp(LeftWidth / Layout.TotalWidth, 0.10f, 0.40f);
					EAnimationEditorLayout::MarkChanged(EAnimationDocumentKind::BLEND_SPACE);
				}
				ImGui::SameLine();
			}
			if (ImGui::BeginChild("##blend_space_center", ImVec2(Layout.CenterWidth, 0.0f), true))
			{
				DrawPreview(InDocument);
			}
			ImGui::EndChild();
			if (Layout.bRightVisible != FALSE)
			{
				ImGui::SameLine();
				FLOAT RightWidth = Layout.RightWidth;
				if (FEditorSplitter::VerticalInverted(PE_TEXT("##blend_space_right_split"), RightWidth, 240.0f, 180.0f
					, Layout.TotalWidth, Layout.ContentHeight
					, Defaults.RightRatio * Layout.TotalWidth) != FALSE)
				{
					LayoutState.RightRatio = EMath::Clamp(RightWidth / Layout.TotalWidth, 0.15f, 0.55f);
					EAnimationEditorLayout::MarkChanged(EAnimationDocumentKind::BLEND_SPACE);
				}
				ImGui::SameLine();
				if (ImGui::BeginChild("##blend_space_right", ImVec2(Layout.RightWidth, 0.0f), false))
				{
					DrawPlot(InDocument);
				}
				ImGui::EndChild();
			}
		}
		ImGui::EndChild();

		if ((Layout.bBottomVisible != FALSE) && (Layout.BottomHeight > 0.0f))
		{
			FLOAT BottomHeight = Layout.BottomHeight;
			if (FEditorSplitter::HorizontalInverted("##blend_space_bottom_split", BottomHeight, 120.0f, 120.0f
				, Layout.TotalHeight, Defaults.BottomRatio * Layout.TotalHeight) != FALSE)
			{
				LayoutState.BottomRatio = EMath::Clamp(BottomHeight / Layout.TotalHeight, 0.10f, 0.55f);
				EAnimationEditorLayout::MarkChanged(EAnimationDocumentKind::BLEND_SPACE);
			}
			if (ImGui::BeginChild("##blend_space_bottom", ImVec2(0.0f, BottomHeight), true))
			{
				if (ImGui::BeginTabBar("##blend_space_bottom_tabs"))
				{
					if (ImGui::BeginTabItem("Diagnostics"))
					{
						DrawDiagnostics(InDocument);
						ImGui::EndTabItem();
					}
					ImGui::EndTabBar();
				}
			}
			ImGui::EndChild();
		}
	}

	void FBlendSpaceEditorPanel::DrawMetadata(FBlendSpaceDocument& InDocument)
	{
		const EAnimBlendSpace* Draft = InDocument.GetDraftBlendSpace();
		if (!Draft)
		{
			ImGui::TextDisabled("No blend space draft.");
			return;
		}
		ImGui::TextDisabled("Axes and sync");
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputTextWithHint("##bs_skeleton", "Skeleton", m_SkeletonBuffer.GetData(), m_SkeletonBuffer.GetCapacity());
		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			RunMutation(InDocument, [&InDocument, this](EString& OutError) -> BOOL32
			{
				return InDocument.SetStringField(EString(PE_TEXT("Skeleton")), m_SkeletonBuffer.ToString(), OutError);
			}, EString("Skeleton updated."));
			return;
		}
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputTextWithHint("##bs_animation", "Default animation", m_AnimationBuffer.GetData(), m_AnimationBuffer.GetCapacity());
		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			RunMutation(InDocument, [&InDocument, this](EString& OutError) -> BOOL32
			{
				return InDocument.SetStringField(EString(PE_TEXT("Animation")), m_AnimationBuffer.ToString(), OutError);
			}, EString("Animation updated."));
			return;
		}
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputTextWithHint("##bs_axis_x", "Axis X", m_AxisXBuffer.GetData(), m_AxisXBuffer.GetCapacity());
		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			RunMutation(InDocument, [&InDocument, this](EString& OutError) -> BOOL32
			{
				return InDocument.SetStringField(EString(PE_TEXT("AxisX")), m_AxisXBuffer.ToString(), OutError);
			}, EString("Axis X updated."));
			return;
		}
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputTextWithHint("##bs_axis_y", "Axis Y (empty = 1D)", m_AxisYBuffer.GetData(), m_AxisYBuffer.GetCapacity());
		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			RunMutation(InDocument, [&InDocument, this](EString& OutError) -> BOOL32
			{
				return InDocument.SetStringField(EString(PE_TEXT("AxisY")), m_AxisYBuffer.ToString(), OutError);
			}, EString("Axis Y updated."));
			return;
		}
		FLOAT MinX = Draft->MinX;
		FLOAT MaxX = Draft->MaxX;
		ImGui::SetNextItemWidth(110.0f);
		ImGui::DragFloat("Min X", &MinX, 0.01f, -1000.0f, 1000.0f, "%.3f");
		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			RunMutation(InDocument, [&InDocument, MinX](EString& OutError) -> BOOL32
			{
				return InDocument.SetFloatField(EString(PE_TEXT("MinX")), MinX, OutError);
			}, EString("Min X updated."));
			return;
		}
		ImGui::SameLine();
		ImGui::SetNextItemWidth(110.0f);
		ImGui::DragFloat("Max X", &MaxX, 0.01f, -1000.0f, 1000.0f, "%.3f");
		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			RunMutation(InDocument, [&InDocument, MaxX](EString& OutError) -> BOOL32
			{
				return InDocument.SetFloatField(EString(PE_TEXT("MaxX")), MaxX, OutError);
			}, EString("Max X updated."));
			return;
		}
		if (Draft->Is2D() != FALSE)
		{
			FLOAT MinY = Draft->MinY;
			FLOAT MaxY = Draft->MaxY;
			ImGui::SetNextItemWidth(110.0f);
			ImGui::DragFloat("Min Y", &MinY, 0.01f, -1000.0f, 1000.0f, "%.3f");
			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				RunMutation(InDocument, [&InDocument, MinY](EString& OutError) -> BOOL32
				{
					return InDocument.SetFloatField(EString(PE_TEXT("MinY")), MinY, OutError);
				}, EString("Min Y updated."));
				return;
			}
			ImGui::SameLine();
			ImGui::SetNextItemWidth(110.0f);
			ImGui::DragFloat("Max Y", &MaxY, 0.01f, -1000.0f, 1000.0f, "%.3f");
			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				RunMutation(InDocument, [&InDocument, MaxY](EString& OutError) -> BOOL32
				{
					return InDocument.SetFloatField(EString(PE_TEXT("MaxY")), MaxY, OutError);
				}, EString("Max Y updated."));
				return;
			}
		}
		bool bSync = (Draft->bSyncPhases != FALSE);
		if (ImGui::Checkbox("Sync phases", &bSync))
		{
			RunMutation(InDocument, [&InDocument, bSync](EString& OutError) -> BOOL32
			{
				return InDocument.SetSyncPhases((bSync ? TRUE : FALSE), OutError);
			}, EString("Sync setting updated."));
			return;
		}
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputTextWithHint("##bs_sync_curve", "Sync curve (single)", m_SyncCurveBuffer.GetData(), m_SyncCurveBuffer.GetCapacity());
		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			RunMutation(InDocument, [&InDocument, this](EString& OutError) -> BOOL32
			{
				return InDocument.SetStringField(EString(PE_TEXT("SyncCurve")), m_SyncCurveBuffer.ToString(), OutError);
			}, EString("Sync curve updated."));
			return;
		}
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputTextWithHint("##bs_sync_curves", "Sync curves (comma separated)", m_SyncCurvesBuffer.GetData(), m_SyncCurvesBuffer.GetCapacity());
		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			const TArray<EString> Names = SplitSyncCurves(m_SyncCurvesBuffer.ToString());
			RunMutation(InDocument, [&InDocument, &Names](EString& OutError) -> BOOL32
			{
				return InDocument.SetSyncCurves(Names, OutError);
			}, EString("Sync curve group updated."));
			return;
		}
	}

	void FBlendSpaceEditorPanel::DrawSampleList(FBlendSpaceDocument& InDocument)
	{
		const EAnimBlendSpace* Draft = InDocument.GetDraftBlendSpace();
		if (!Draft)
		{
			return;
		}
		if (ImGui::Button("Add Sample", ImVec2(-FLT_MIN, 0.0f)))
		{
			if (RunMutation(InDocument, [&InDocument](EString& OutError) -> BOOL32
			{
				return InDocument.AddSample(OutError);
			}, EString("Sample added.")))
			{
				m_SelectedSampleIndex = Draft->Samples.Num();
			}
		}
		if (ImGui::BeginChild("##bs_sample_list", ImVec2(0.0f, 0.0f), true))
		{
			const ImGuiTableFlags TableFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV
				| ImGuiTableFlags_SizingStretchProp;
			if (ImGui::BeginTable("##bs_samples", 5, TableFlags))
			{
				ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 24.0f);
				ImGui::TableSetupColumn("Animation", ImGuiTableColumnFlags_WidthStretch);
				ImGui::TableSetupColumn("Clip", ImGuiTableColumnFlags_WidthStretch);
				ImGui::TableSetupColumn("X", ImGuiTableColumnFlags_WidthFixed, 58.0f);
				ImGui::TableSetupColumn("Y", ImGuiTableColumnFlags_WidthFixed, 58.0f);
				ImGui::TableHeadersRow();
				BOOL32 bCommitted = FALSE;
				for (INT32 SampleIndex = 0; SampleIndex < Draft->Samples.Num(); SampleIndex++)
				{
					const EAnimBlendSpaceSample& Sample = Draft->Samples[SampleIndex];
					ImGui::PushID(SampleIndex);
					ImGui::TableNextRow();
					ImGui::TableSetColumnIndex(0);
					CHAR Label[16] = "";
					::sprintf_s(Label, sizeof(Label), "%d", SampleIndex);
					if (ImGui::Selectable(Label, SampleIndex == m_SelectedSampleIndex))
					{
						m_SelectedSampleIndex = SampleIndex;
						m_PreviewX = EMath::Clamp(Sample.X, Draft->MinX, Draft->MaxX);
						m_PreviewY = EMath::Clamp(Sample.Y, Draft->MinY, Draft->MaxY);
					}
					if (SampleIndex == m_SelectedSampleIndex)
					{
						ImGui::SameLine();
						if (ImGui::SmallButton("x"))
						{
							if (RunMutation(InDocument, [&InDocument, SampleIndex](EString& OutError) -> BOOL32
							{
								return InDocument.DeleteSample(SampleIndex, OutError);
							}, EString("Sample removed.")))
							{
								m_SelectedSampleIndex = -1;
								ImGui::PopID();
								break;
							}
						}
					}
					ImGui::TableSetColumnIndex(1);
					ImGui::SetNextItemWidth(-FLT_MIN);
					ImGui::InputText("##sample_asset", m_SampleAssetBuffers[SampleIndex].GetData()
						, m_SampleAssetBuffers[SampleIndex].GetCapacity());
					if (ImGui::IsItemDeactivatedAfterEdit())
					{
						bCommitted = TRUE;
					}
					ImGui::TableSetColumnIndex(2);
					ImGui::SetNextItemWidth(-FLT_MIN);
					ImGui::InputText("##sample_clip", m_SampleClipBuffers[SampleIndex].GetData()
						, m_SampleClipBuffers[SampleIndex].GetCapacity());
					if (ImGui::IsItemDeactivatedAfterEdit())
					{
						bCommitted = TRUE;
					}
					ImGui::TableSetColumnIndex(3);
					FLOAT X = Sample.X;
					ImGui::SetNextItemWidth(-FLT_MIN);
					ImGui::DragFloat("##sample_x", &X, 0.01f, Draft->MinX, Draft->MaxX, "%.2f");
					if (ImGui::IsItemDeactivatedAfterEdit())
					{
						bCommitted = TRUE;
					}
					ImGui::TableSetColumnIndex(4);
					FLOAT Y = Sample.Y;
					ImGui::SetNextItemWidth(-FLT_MIN);
					ImGui::DragFloat("##sample_y", &Y, 0.01f, Draft->MinY, Draft->MaxY, "%.2f");
					if (ImGui::IsItemDeactivatedAfterEdit())
					{
						bCommitted = TRUE;
					}
					if (bCommitted != FALSE)
					{
						const EString AssetName = m_SampleAssetBuffers[SampleIndex].ToString();
						const EString ClipName = m_SampleClipBuffers[SampleIndex].ToString();
						RunMutation(InDocument, [&InDocument, SampleIndex, &AssetName, &ClipName, X, Y](EString& OutError) -> BOOL32
						{
							return InDocument.UpdateSample(SampleIndex, AssetName, ClipName, X, Y, OutError);
						}, EString("Sample updated."));
						ImGui::PopID();
						break;
					}
					ImGui::PopID();
				}
				ImGui::EndTable();
			}
		}
		ImGui::EndChild();
	}

	void FBlendSpaceEditorPanel::DrawPlot(FBlendSpaceDocument& InDocument)
	{
		const EAnimBlendSpace* Draft = InDocument.GetDraftBlendSpace();
		if (!Draft)
		{
			return;
		}
		const BOOL32 b2D = Draft->Is2D();
		const ImVec2 Available = ImGui::GetContentRegionAvail();
		const FLOAT Width = EMath::Max(Available.x, 160.0f);
		const FLOAT Height = EMath::Max(Available.y - 8.0f, 160.0f);
		const ImVec2 Origin = ImGui::GetCursorScreenPos();
		const FLOAT Left = Origin.x + 46.0f;
		const FLOAT Right = Origin.x + Width - 10.0f;
		const FLOAT Top = Origin.y + 10.0f;
		const FLOAT Bottom = Origin.y + Height - 24.0f;
		ImDrawList* DrawList = ImGui::GetWindowDrawList();
		DrawList->AddRectFilled(Origin, ImVec2(Origin.x + Width, Origin.y + Height)
			, IM_COL32(28, 30, 36, 255), 3.0f);
		DrawList->AddRect(Origin, ImVec2(Origin.x + Width, Origin.y + Height)
			, IM_COL32(90, 92, 100, 255), 3.0f);
		const FLOAT RangeX = EMath::Max(Draft->MaxX - Draft->MinX, 1.0e-4f);
		const FLOAT RangeY = EMath::Max(Draft->MaxY - Draft->MinY, 1.0e-4f);
		auto SampleToScreen = [&](FLOAT InX, FLOAT InY) -> ImVec2
		{
			const FLOAT RatioX = EMath::Clamp((InX - Draft->MinX) / RangeX, 0.0f, 1.0f);
			const FLOAT RatioY = ((b2D != FALSE) ? EMath::Clamp((InY - Draft->MinY) / RangeY, 0.0f, 1.0f) : 0.5f);
			return ImVec2(Left + RatioX * (Right - Left), Bottom - RatioY * (Bottom - Top));
		};
		auto ScreenToSample = [&](const ImVec2& InPoint, FLOAT& OutX, FLOAT& OutY) -> void
		{
			OutX = Draft->MinX + EMath::Clamp((InPoint.x - Left) / EMath::Max(Right - Left, 1.0f), 0.0f, 1.0f) * RangeX;
			OutY = ((b2D != FALSE)
				? Draft->MinY + EMath::Clamp((Bottom - InPoint.y) / EMath::Max(Bottom - Top, 1.0f), 0.0f, 1.0f) * RangeY
				: 0.0f);
		};
		// Grid.
		for (INT32 GridIndex = 0; GridIndex <= 4; GridIndex++)
		{
			const FLOAT Ratio = static_cast<FLOAT>(GridIndex) / 4.0f;
			const FLOAT X = Left + Ratio * (Right - Left);
			const FLOAT Y = Bottom - Ratio * (Bottom - Top);
			DrawList->AddLine(ImVec2(X, Top), ImVec2(X, Bottom), IM_COL32(55, 58, 66, 160));
			if (b2D != FALSE)
			{
				DrawList->AddLine(ImVec2(Left, Y), ImVec2(Right, Y), IM_COL32(55, 58, 66, 160));
			}
		}
		DrawList->AddText(ImVec2(Origin.x + 6.0f, Top), IM_COL32(180, 180, 190, 255), *Draft->AxisXName);
		if (b2D != FALSE)
		{
			DrawList->AddText(ImVec2(Origin.x + 6.0f, Bottom - 14.0f), IM_COL32(180, 180, 190, 255), *Draft->AxisYName);
		}
		CHAR RangeText[64] = "";
		::sprintf_s(RangeText, sizeof(RangeText), "%.2f", Draft->MinX);
		DrawList->AddText(ImVec2(Left, Bottom + 4.0f), IM_COL32(150, 150, 160, 255), RangeText);
		::sprintf_s(RangeText, sizeof(RangeText), "%.2f", Draft->MaxX);
		DrawList->AddText(ImVec2(Right - 36.0f, Bottom + 4.0f), IM_COL32(150, 150, 160, 255), RangeText);

		ImGui::SetCursorScreenPos(Origin);
		ImGui::InvisibleButton("##bs_plot", ImVec2(Width, Height));
		const ImGuiIO& IO = ImGui::GetIO();
		if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
		{
			INT32 HitSample = -1;
			FLOAT NearestDistance = 12.0f;
			for (INT32 SampleIndex = 0; SampleIndex < Draft->Samples.Num(); SampleIndex++)
			{
				const ImVec2 Position = SampleToScreen(Draft->Samples[SampleIndex].X, Draft->Samples[SampleIndex].Y);
				const FLOAT Distance = EMath::Sqrt((Position.x - IO.MousePos.x) * (Position.x - IO.MousePos.x)
					+ (Position.y - IO.MousePos.y) * (Position.y - IO.MousePos.y));
				if (Distance < NearestDistance)
				{
					NearestDistance = Distance;
					HitSample = SampleIndex;
				}
			}
			if (HitSample >= 0)
			{
				m_SelectedSampleIndex = HitSample;
				m_DraggingSampleIndex = HitSample;
				m_bDraggingSample = TRUE;
				m_DragSampleAssetName = Draft->Samples[HitSample].AnimationAssetName;
				m_DragSampleClipName = Draft->Samples[HitSample].ClipName;
				m_DragSampleX = Draft->Samples[HitSample].X;
				m_DragSampleY = Draft->Samples[HitSample].Y;
				m_PreviewX = EMath::Clamp(m_DragSampleX, Draft->MinX, Draft->MaxX);
				m_PreviewY = EMath::Clamp(m_DragSampleY, Draft->MinY, Draft->MaxY);
			}
			else
			{
				m_bDraggingPreview = TRUE;
				ScreenToSample(IO.MousePos, m_PreviewX, m_PreviewY);
			}
		}
		if ((m_bDraggingSample != FALSE) && (m_DraggingSampleIndex >= 0)
			&& (m_DraggingSampleIndex < Draft->Samples.Num()) && (ImGui::IsMouseDown(ImGuiMouseButton_Left)))
		{
			ScreenToSample(IO.MousePos, m_DragSampleX, m_DragSampleY);
			m_PreviewX = m_DragSampleX;
			m_PreviewY = m_DragSampleY;
		}
		if ((m_bDraggingSample != FALSE) && (ImGui::IsMouseReleased(ImGuiMouseButton_Left)))
		{
			if ((m_DraggingSampleIndex >= 0) && (m_DraggingSampleIndex < Draft->Samples.Num()))
			{
				RunMutation(InDocument, [&InDocument, this](EString& OutError) -> BOOL32
				{
					return InDocument.UpdateSample(m_DraggingSampleIndex, m_DragSampleAssetName
						, m_DragSampleClipName, m_DragSampleX, m_DragSampleY, OutError);
				}, EString("Sample moved."));
			}
			m_bDraggingSample = FALSE;
			m_DraggingSampleIndex = -1;
		}
		if ((m_bDraggingPreview != FALSE) && (ImGui::IsMouseDown(ImGuiMouseButton_Left)))
		{
			ScreenToSample(IO.MousePos, m_PreviewX, m_PreviewY);
		}
		if ((m_bDraggingPreview != FALSE) && (ImGui::IsMouseReleased(ImGuiMouseButton_Left)))
		{
			m_bDraggingPreview = FALSE;
		}

		for (INT32 SampleIndex = 0; SampleIndex < Draft->Samples.Num(); SampleIndex++)
		{
			const EAnimBlendSpaceSample& Sample = Draft->Samples[SampleIndex];
			const FLOAT X = ((m_bDraggingSample != FALSE) && (SampleIndex == m_DraggingSampleIndex))
				? m_DragSampleX : Sample.X;
			const FLOAT Y = ((m_bDraggingSample != FALSE) && (SampleIndex == m_DraggingSampleIndex))
				? m_DragSampleY : Sample.Y;
			const ImVec2 Position = SampleToScreen(X, Y);
			const ImU32 Color = (SampleIndex == m_SelectedSampleIndex)
				? IM_COL32(255, 205, 90, 255) : IM_COL32(120, 190, 255, 255);
			DrawList->AddCircleFilled(Position, 5.0f, Color);
			CHAR Label[32] = "";
			::sprintf_s(Label, sizeof(Label), "%d", SampleIndex);
			DrawList->AddText(ImVec2(Position.x + 7.0f, Position.y - 7.0f), IM_COL32(220, 220, 230, 255), Label);
		}
		const ImVec2 PreviewPosition = SampleToScreen(m_PreviewX, m_PreviewY);
		DrawList->AddCircle(PreviewPosition, 8.0f, IM_COL32(120, 255, 160, 255), 0, 2.0f);
		DrawList->AddLine(ImVec2(PreviewPosition.x - 12.0f, PreviewPosition.y)
			, ImVec2(PreviewPosition.x + 12.0f, PreviewPosition.y), IM_COL32(120, 255, 160, 160));
		DrawList->AddLine(ImVec2(PreviewPosition.x, PreviewPosition.y - 12.0f)
			, ImVec2(PreviewPosition.x, PreviewPosition.y + 12.0f), IM_COL32(120, 255, 160, 160));
	}

	void FBlendSpaceEditorPanel::DrawPreview(FBlendSpaceDocument& InDocument)
	{
		const EAnimBlendSpace* Draft = InDocument.GetDraftBlendSpace();
		if (!Draft)
		{
			return;
		}
		ImGui::TextDisabled("Preview");
		m_PreviewView.DrawControls("BlendSpace");
		FLOAT X = m_PreviewX;
		FLOAT Y = m_PreviewY;
		ImGui::SetNextItemWidth(120.0f);
		if (ImGui::DragFloat("X", &X, 0.01f, Draft->MinX, Draft->MaxX, "%.3f"))
		{
			m_PreviewX = X;
		}
		if (Draft->Is2D() != FALSE)
		{
			ImGui::SameLine();
			ImGui::SetNextItemWidth(120.0f);
			if (ImGui::DragFloat("Y", &Y, 0.01f, Draft->MinY, Draft->MaxY, "%.3f"))
			{
				m_PreviewY = Y;
			}
		}
		m_PreviewView.DrawViewport("BlendSpace");
	}

	void FBlendSpaceEditorPanel::DrawDiagnostics(FBlendSpaceDocument& InDocument)
	{
		ImGui::TextDisabled("Diagnostics");
		const TArray<FEditorDiagnostic>& Items = InDocument.Diagnostics.GetItems();
		for (INT32 Index = 0; Index < Items.Num(); Index++)
		{
			const ImVec4 Color = (Items[Index].Severity == EEditorDiagnosticSeverity::DIAGNOSTIC_ERROR)
				? ImVec4(1.0f, 0.4f, 0.4f, 1.0f)
				: ((Items[Index].Severity == EEditorDiagnosticSeverity::DIAGNOSTIC_WARNING)
					? ImVec4(1.0f, 0.8f, 0.3f, 1.0f) : ImVec4(0.55f, 0.8f, 0.55f, 1.0f));
			ImGui::TextColored(Color, "%s", *Items[Index].Message);
		}
		if (InDocument.LastError.Length() > 0u)
		{
			ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s", *InDocument.LastError);
		}
	}

	BOOL32 FBlendSpaceEditorPanel::RunMutation(FBlendSpaceDocument& InDocument
		, const TFunction<BOOL32(EString&)>& InMutation, const EString& InSuccessMessage)
	{
		InDocument.Commands.BeginTransaction(InDocument.CaptureSnapshot());
		EString Error;
		if (InMutation(Error))
		{
			InDocument.Commands.CommitTransaction(InDocument.CaptureSnapshot());
			InDocument.LastError = EString();
			m_BufferRevision = 0xFFFFFFFFFFFFFFFFull;
			SetStatus(InSuccessMessage, TRUE);
			return TRUE;
		}
		InDocument.Commands.CancelTransaction();
		InDocument.LastError = Error;
		SetStatus(Error, FALSE);
		return FALSE;
	}

	void FBlendSpaceEditorPanel::SetStatus(const EString& InMessage, BOOL32 bInSucceeded)
	{
		m_StatusMessage = InMessage;
		m_bStatusSucceeded = bInSucceeded;
	}

}

#endif
