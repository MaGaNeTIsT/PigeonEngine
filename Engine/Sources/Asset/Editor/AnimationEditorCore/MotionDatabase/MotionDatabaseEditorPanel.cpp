#include <Editor/AnimationEditorCore/MotionDatabase/MotionDatabaseEditorPanel.h>
#include <cfloat>

#if ENGINE_EDITOR_ONLY

#include <Animation/MotionMatching/MotionDatabase.h>
#include <Editor/AnimationEditorCore/MotionDatabase/MotionDatabasePreviewTrajectory.h>
#include <Animation/MotionMatching/MotionDatabaseContactTimeline.h>
#include <AnimationAsset/AnimationAsset.h>
#include <SkeletonAsset/SkeletonAsset.h>
#include <Asset/AssetSourceRegistry.h>
#include <Config/EngineConfig.h>

namespace PigeonEngine
{

	namespace
	{
		const CHAR* const FeatureWeightNames[] =
		{
			"RootVelocity", "Trajectory", "FootPosition", "FootVelocity", "TurnRate"
			, "OneShotEntry", "Contact", "Continuity", "Facing", "History", "Pose"
		};

		ImVec4 DiagnosticColor(const EEditorDiagnosticSeverity InSeverity)
		{
			return (InSeverity == EEditorDiagnosticSeverity::DIAGNOSTIC_ERROR)
				? ImVec4(1.0f, 0.35f, 0.35f, 1.0f)
				: ((InSeverity == EEditorDiagnosticSeverity::DIAGNOSTIC_WARNING)
					? ImVec4(1.0f, 0.75f, 0.35f, 1.0f) : ImVec4(0.75f, 0.75f, 0.75f, 1.0f));
		}

		EString DescribeRoleMask(UINT32 InMask)
		{
			EString Result;
			for (INT32 RoleIndex = 0; RoleIndex < static_cast<INT32>(EMotionDatabaseClipRole::Count); RoleIndex++)
			{
				const EMotionDatabaseClipRole Role = static_cast<EMotionDatabaseClipRole>(RoleIndex);
				if ((InMask & MotionDatabaseClipRoleBit(Role)) == 0u)
				{
					continue;
				}
				if (Result.Length() > 0u)
				{
					Result += EString("|");
				}
				Result += EString(GetMotionDatabaseClipRoleName(Role));
			}
			return ((Result.Length() > 0u) ? Result : EString("None"));
		}

		INT32 FindNearestBakedFrame(const FMotionDatabaseBakedData& InBakedData
			, INT32 InDatabaseClipIndex, FLOAT InTimeSeconds)
		{
			INT32 BestFrame = -1;
			FLOAT BestDelta = 1.0e30f;
			for (INT32 FrameIndex = 0; FrameIndex < InBakedData.Frames.Num(); FrameIndex++)
			{
				const FMotionDatabaseFrame& Frame = InBakedData.Frames[FrameIndex];
				if (Frame.ClipIndex != InDatabaseClipIndex)
				{
					continue;
				}
				const FLOAT Delta = EMath::Abs(Frame.Time - InTimeSeconds);
				if (Delta < BestDelta)
				{
					BestDelta = Delta;
					BestFrame = FrameIndex;
				}
			}
			return BestFrame;
		}
	}

	FMotionDatabaseEditorPanel::FMotionDatabaseEditorPanel()
	{
		m_PreviewView.Initialize("MotionDatabasePreview");
		m_PreviewView.SetLayoutKind(EAnimationDocumentKind::MOTION_DATABASE);
		m_PreviewTransport.bPlaying = FALSE;
	}

	FMotionDatabaseEditorPanel::~FMotionDatabaseEditorPanel()
	{
		m_PreviewView.Shutdown();
	}

	void FMotionDatabaseEditorPanel::Draw(FMotionDatabaseDocument& InDocument)
	{
		InDocument.BeginFrame();
		if ((m_BufferSource != InDocument.AssetPath)
			|| (m_BufferRevision != InDocument.GetDraftRevision()))
		{
			RefreshBuffers(InDocument);
			ClearAnalysis();
		}
		m_bDraftChangedThisFrame = FALSE;

		DrawToolbar(InDocument);
		const ImVec2 Available = ImGui::GetContentRegionAvail();
		const FAnimationLayoutMetrics Layout = EAnimationEditorLayout::Resolve(
			EAnimationDocumentKind::MOTION_DATABASE, Available.x, Available.y);
		if (Layout.bPreviewFocused != FALSE)
		{
			DrawPreview(InDocument);
			return;
		}
		FAnimationLayoutState& LayoutState = EAnimationEditorLayout::State(
			EAnimationDocumentKind::MOTION_DATABASE);
		const FAnimationLayoutState Defaults = EAnimationEditorLayout::GetDefaultState(
			EAnimationDocumentKind::MOTION_DATABASE);

		FLOAT LeftWidth = Layout.LeftWidth;
		if (Layout.bLeftVisible != FALSE)
		{
			if (ImGui::BeginChild("##motion_database_editor", ImVec2(LeftWidth, 0.0f), false
				, ImGuiWindowFlags_AlwaysVerticalScrollbar))
			{
				if (ImGui::BeginTabBar("##motion_database_tabs"))
				{
					if (ImGui::BeginTabItem("Recipe"))
					{
						DrawRecipe(InDocument);
						ImGui::EndTabItem();
					}
					if (ImGui::BeginTabItem("Analysis"))
					{
						DrawAnalysis(InDocument);
						ImGui::EndTabItem();
					}
					if (ImGui::BeginTabItem("Diagnostics"))
					{
						DrawDiagnostics(InDocument);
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
			ImGui::EndChild();
			ImGui::SameLine();
			if (FEditorSplitter::Vertical("##motion_database_left_split", LeftWidth, 300.0f, 300.0f
				, Layout.TotalWidth, Layout.TotalHeight
				, Defaults.LeftRatio * Layout.TotalWidth) != FALSE)
			{
				LayoutState.LeftRatio = EMath::Clamp(LeftWidth / Layout.TotalWidth, 0.22f, 0.70f);
				EAnimationEditorLayout::MarkChanged(EAnimationDocumentKind::MOTION_DATABASE);
			}
			ImGui::SameLine();
		}
		if (ImGui::BeginChild("##motion_database_preview", ImVec2(0.0f, 0.0f), false))
		{
			DrawPreview(InDocument);
		}
		ImGui::EndChild();
	}

	void FMotionDatabaseEditorPanel::DrawToolbar(FMotionDatabaseDocument& InDocument)
	{
		FImGuiIdScope ToolbarScope("MotionDatabaseToolbar");
		ImGui::Text("%s", *InDocument.DisplayName);
		ImGui::SameLine();
		ImGui::TextDisabled("Motion Database");
		if (InDocument.IsDirty() != FALSE)
		{
			ImGui::SameLine();
			ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.35f, 1.0f), "unsaved");
		}
		ImGui::SameLine();
		ImGui::TextDisabled("%s", (InDocument.IsApplied() != FALSE) ? "applied" : "not applied");

		auto DoUndo = [this, &InDocument]()
		{
			FEditorSnapshot Snapshot;
			if (InDocument.Commands.Undo(InDocument.CaptureSnapshot(), Snapshot))
			{
				RestoreSnapshot(InDocument, Snapshot);
				m_StatusMessage = EString("Undo.");
				m_bStatusSucceeded = TRUE;
			}
		};
		auto DoRedo = [this, &InDocument]()
		{
			FEditorSnapshot Snapshot;
			if (InDocument.Commands.Redo(InDocument.CaptureSnapshot(), Snapshot))
			{
				RestoreSnapshot(InDocument, Snapshot);
				m_StatusMessage = EString("Redo.");
				m_bStatusSucceeded = TRUE;
			}
		};

		ImGui::SameLine();
		if (ImGui::Button("Apply"))
		{
			EString Error;
			if (InDocument.Apply(Error))
			{
				m_StatusMessage = EString("Motion database applied.");
				m_bStatusSucceeded = TRUE;
				m_BufferSource = EString();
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
				m_StatusMessage = EString("Motion database saved.");
				m_bStatusSucceeded = TRUE;
				m_BufferSource = EString();
			}
			else
			{
				m_StatusMessage = Error;
				m_bStatusSucceeded = FALSE;
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("Bake & Save"))
		{
			RunBake(InDocument);
			if (m_BakeError.Length() <= 0u)
			{
				EString Error;
				if (InDocument.Save(Error))
				{
					m_StatusMessage = EString("Motion database baked and saved.");
					m_bStatusSucceeded = TRUE;
					m_BufferSource = EString();
				}
				else
				{
					m_StatusMessage = Error;
					m_bStatusSucceeded = FALSE;
				}
			}
			else
			{
				m_StatusMessage = m_BakeError;
				m_bStatusSucceeded = FALSE;
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("Save Recipe Source"))
		{
			EString Error;
			if (InDocument.SaveRecipeSource(Error))
			{
				m_StatusMessage = EString("Recipe source JSON saved.");
				m_bStatusSucceeded = TRUE;
			}
			else
			{
				m_StatusMessage = Error;
				m_bStatusSucceeded = FALSE;
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("Undo") && (InDocument.Commands.CanUndo() != FALSE))
		{
			DoUndo();
		}
		ImGui::SameLine();
		if (ImGui::Button("Redo") && (InDocument.Commands.CanRedo() != FALSE))
		{
			DoRedo();
		}
		ImGui::SameLine();
		if (ImGui::Button("Reload"))
		{
			EString Error;
			if (InDocument.Reload(Error))
			{
				m_StatusMessage = EString("Recipe reloaded from the saved baseline.");
				m_bStatusSucceeded = TRUE;
				m_BufferSource = EString();
				ClearAnalysis();
			}
			else
			{
				m_StatusMessage = Error;
				m_bStatusSucceeded = FALSE;
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("Discard"))
		{
			EString Error;
			if (InDocument.Discard(Error))
			{
				m_StatusMessage = EString("Draft discarded.");
				m_bStatusSucceeded = TRUE;
				m_BufferSource = EString();
				ClearAnalysis();
			}
			else
			{
				m_StatusMessage = Error;
				m_bStatusSucceeded = FALSE;
			}
		}

		const ImGuiIO& IO = ImGui::GetIO();
		if ((IO.WantTextInput == false) && (IO.KeyCtrl != false)
			&& (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) != false))
		{
			if ((ImGui::IsKeyPressed(ImGuiKey_Z, false) != false)
				&& (InDocument.Commands.CanUndo() != FALSE))
			{
				DoUndo();
			}
			else if ((ImGui::IsKeyPressed(ImGuiKey_Y, false) != false)
				&& (InDocument.Commands.CanRedo() != FALSE))
			{
				DoRedo();
			}
		}

		if (m_StatusMessage.Length() > 0u)
		{
			ImGui::TextColored((m_bStatusSucceeded != FALSE)
				? ImVec4(0.45f, 0.85f, 0.45f, 1.0f) : ImVec4(1.0f, 0.35f, 0.35f, 1.0f)
				, "%s", *m_StatusMessage);
		}
	}

	void FMotionDatabaseEditorPanel::DrawRecipe(FMotionDatabaseDocument& InDocument)
	{
		EAnimMotionDatabase* Database = InDocument.GetDraftDatabase();
		if (!Database)
		{
			ImGui::TextDisabled("Recipe is invalid. Fix it in the Source tab.");
			return;
		}
		if (!ImGui::BeginChild("##motion_database_recipe", ImVec2(0.0f, 0.0f), false))
		{
			ImGui::EndChild();
			return;
		}

		auto CommitStringBuffer = [this, &InDocument](FGrowableTextBuffer& InBuffer
			, const CHAR* InField, const CHAR* InMessage)
		{
			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				const EString Value = InBuffer.ToString();
				RunMutation(InDocument, [this, &InDocument, InField, Value](EString& OutError) -> BOOL32
				{
					return InDocument.SetStringField(EString(InField), Value, OutError);
				}, EString(InMessage));
			}
		};

		if (ImGui::CollapsingHeader("Identity", ImGuiTreeNodeFlags_DefaultOpen))
		{
			m_NameBuffer.InputText("Name");
			CommitStringBuffer(m_NameBuffer, "Name", "Name updated.");
			m_SkeletonBuffer.InputText("Skeleton");
			CommitStringBuffer(m_SkeletonBuffer, "Skeleton", "Skeleton updated.");
			m_RootBoneBuffer.InputText("Root Bone");
			CommitStringBuffer(m_RootBoneBuffer, "RootBone", "Root bone updated.");
			FLOAT SampleRate = Database->SampleRate;
			if (ImGui::DragFloat("Sample Rate", &SampleRate, 0.5f, 1.0f, 240.0f, "%.1f"))
			{
			}
			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				RunMutation(InDocument, [this, &InDocument, SampleRate](EString& OutError) -> BOOL32
				{
					return InDocument.SetFloatField(EString("SampleRate"), SampleRate, OutError);
				}, EString("Sample rate updated."));
			}
			bool bInertialization = (Database->bInertializationEnabled != FALSE);
			if (ImGui::Checkbox("Inertialization", &bInertialization))
			{
				RunMutation(InDocument, [this, &InDocument, bInertialization](EString& OutError) -> BOOL32
				{
					return InDocument.SetBoolField(EString("Inertialization")
						, (bInertialization ? TRUE : FALSE), OutError);
				}, EString("Inertialization updated."));
			}
			ImGui::SameLine();
			ImGui::TextDisabled("pose-velocity blend for MM switches/seeks");
		}

		if (ImGui::CollapsingHeader("Feature Weights", ImGuiTreeNodeFlags_DefaultOpen))
		{
			FLOAT Values[11] =
			{
				Database->Weights.RootVelocity, Database->Weights.Trajectory
				, Database->Weights.FootPosition, Database->Weights.FootVelocity
				, Database->Weights.TurnRate, Database->Weights.OneShotEntry
				, Database->Weights.Contact, Database->Weights.Continuity
				, Database->Weights.Facing, Database->Weights.History, Database->Weights.Pose
			};
			for (INT32 WeightIndex = 0; WeightIndex < 11; WeightIndex++)
			{
				ImGui::PushID(WeightIndex);
				ImGui::DragFloat(FeatureWeightNames[WeightIndex], &Values[WeightIndex]
					, 0.01f, 0.0f, 10.0f, "%.2f");
				if (ImGui::IsItemDeactivatedAfterEdit())
				{
					const FLOAT WeightValue = Values[WeightIndex];
					const EString WeightName(FeatureWeightNames[WeightIndex]);
					RunMutation(InDocument, [this, &InDocument, WeightName, WeightValue](EString& OutError) -> BOOL32
					{
						return InDocument.SetWeightField(WeightName, WeightValue, OutError);
					}, EString("Feature weight updated."));
				}
				ImGui::PopID();
			}
		}

		if (ImGui::CollapsingHeader("Search", ImGuiTreeNodeFlags_DefaultOpen))
		{
			const CHAR* ModeNames[] = { "Auto", "Linear", "KDTree" };
			INT32 ModeIndex = EMath::Clamp(static_cast<INT32>(Database->SearchMode), 0, 2);
			if (ImGui::Combo("Search Mode", &ModeIndex, ModeNames, 3))
			{
				const EString ModeName(ModeNames[ModeIndex]);
				RunMutation(InDocument, [this, &InDocument, ModeName](EString& OutError) -> BOOL32
				{
					return InDocument.SetStringField(EString("SearchMode"), ModeName, OutError);
				}, EString("Search mode updated."));
			}
		}

		if (ImGui::CollapsingHeader("Foot Contact", ImGuiTreeNodeFlags_DefaultOpen))
		{
			for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
			{
				ImGui::PushID(FootIndex);
				ImGui::SetNextItemWidth(180.0f);
				m_FootBoneBuffers[FootIndex].InputText((FootIndex == 0) ? "Foot Bone L" : "Foot Bone R");
				if (ImGui::IsItemDeactivatedAfterEdit())
				{
					TArray<EString> Bones;
					for (INT32 Index = 0; Index < 2; Index++)
					{
						const EString Value = m_FootBoneBuffers[Index].ToString();
						if (Value.Length() > 0u)
						{
							Bones.Add(Value);
						}
					}
					RunMutation(InDocument, [this, &InDocument, Bones](EString& OutError) -> BOOL32
					{
						return InDocument.SetStringArrayField(EString("FootBones"), Bones, OutError);
					}, EString("Foot bones updated."));
				}
				ImGui::PopID();
			}
			FLOAT Height = Database->FootContactHeight;
			ImGui::DragFloat("Contact Height", &Height, 0.1f, 0.0f, 200.0f, "%.1f");
			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				RunMutation(InDocument, [this, &InDocument, Height](EString& OutError) -> BOOL32
				{
					return InDocument.SetFloatField(EString("FootContactHeight"), Height, OutError);
				}, EString("Contact height updated."));
			}
			FLOAT Speed = Database->FootContactSpeed;
			ImGui::DragFloat("Contact Speed", &Speed, 0.5f, 0.0f, 500.0f, "%.1f");
			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				RunMutation(InDocument, [this, &InDocument, Speed](EString& OutError) -> BOOL32
				{
					return InDocument.SetFloatField(EString("FootContactSpeed"), Speed, OutError);
				}, EString("Contact speed updated."));
			}
			FLOAT Axis[3] =
			{
				Database->FootContactUpAxis.x, Database->FootContactUpAxis.y, Database->FootContactUpAxis.z
			};
			ImGui::DragFloat3("Up Axis", Axis, 0.01f, -1.0f, 1.0f, "%.3f");
			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				const Vector3 AxisValue(Axis[0], Axis[1], Axis[2]);
				RunMutation(InDocument, [this, &InDocument, AxisValue](EString& OutError) -> BOOL32
				{
					return InDocument.SetVector3Field(EString("FootContactUpAxis"), AxisValue, OutError);
				}, EString("Foot contact up axis updated."));
			}
		}

		if (ImGui::CollapsingHeader("Root Query", ImGuiTreeNodeFlags_DefaultOpen))
		{
			FLOAT AxisX[3] =
			{
				Database->GroundAxisX.x, Database->GroundAxisX.y, Database->GroundAxisX.z
			};
			ImGui::DragFloat3("Ground Axis X", AxisX, 0.01f, -1.0f, 1.0f, "%.3f");
			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				const Vector3 AxisValue(AxisX[0], AxisX[1], AxisX[2]);
				RunMutation(InDocument, [this, &InDocument, AxisValue](EString& OutError) -> BOOL32
				{
					return InDocument.SetVector3Field(EString("GroundAxisX"), AxisValue, OutError);
				}, EString("Ground X axis updated."));
			}
			FLOAT AxisY[3] =
			{
				Database->GroundAxisY.x, Database->GroundAxisY.y, Database->GroundAxisY.z
			};
			ImGui::DragFloat3("Ground Axis Y", AxisY, 0.01f, -1.0f, 1.0f, "%.3f");
			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				const Vector3 AxisValue(AxisY[0], AxisY[1], AxisY[2]);
				RunMutation(InDocument, [this, &InDocument, AxisValue](EString& OutError) -> BOOL32
				{
					return InDocument.SetVector3Field(EString("GroundAxisY"), AxisValue, OutError);
				}, EString("Ground Y axis updated."));
			}
			// Turn axes are authored independently from the ground axes because some target
			// rigs rotate yaw about the opposite axis.
			FLOAT TurnAxis[3] =
			{
				Database->TurnUpAxis.x, Database->TurnUpAxis.y, Database->TurnUpAxis.z
			};
			ImGui::DragFloat3("Turn Up Axis", TurnAxis, 0.01f, -1.0f, 1.0f, "%.3f");
			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				const Vector3 AxisValue(TurnAxis[0], TurnAxis[1], TurnAxis[2]);
				RunMutation(InDocument, [this, &InDocument, AxisValue](EString& OutError) -> BOOL32
				{
					return InDocument.SetVector3Field(EString("TurnUpAxis"), AxisValue, OutError);
				}, EString("Turn up axis updated."));
			}
		}

		if (ImGui::CollapsingHeader("Foot Lock", ImGuiTreeNodeFlags_DefaultOpen))
		{
			for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
			{
				ImGui::PushID(FootIndex);
				ImGui::SetNextItemWidth(180.0f);
				m_FootLockBoneBuffers[FootIndex].InputText((FootIndex == 0) ? "Lock Bone L" : "Lock Bone R");
				if (ImGui::IsItemDeactivatedAfterEdit())
				{
					TArray<EString> Bones;
					for (INT32 Index = 0; Index < 2; Index++)
					{
						const EString Value = m_FootLockBoneBuffers[Index].ToString();
						if (Value.Length() > 0u)
						{
							Bones.Add(Value);
						}
					}
					RunMutation(InDocument, [this, &InDocument, Bones](EString& OutError) -> BOOL32
					{
						return InDocument.SetStringArrayField(EString("FootLockBones"), Bones, OutError);
					}, EString("Foot lock bones updated."));
				}
				ImGui::PopID();
			}
			bool bEnabled = (Database->bFootLockEnabled != FALSE);
			if (ImGui::Checkbox("Foot Lock Enabled", &bEnabled))
			{
				RunMutation(InDocument, [this, &InDocument, bEnabled](EString& OutError) -> BOOL32
				{
					return InDocument.SetBoolField(EString("FootLockEnabled")
						, (bEnabled ? TRUE : FALSE), OutError);
				}, EString("Foot lock toggle updated."));
			}
			FLOAT Weight = Database->FootLockWeight;
			ImGui::SliderFloat("Lock Weight", &Weight, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				RunMutation(InDocument, [this, &InDocument, Weight](EString& OutError) -> BOOL32
				{
					return InDocument.SetFloatField(EString("FootLockWeight"), Weight, OutError);
				}, EString("Foot lock weight updated."));
			}
			FLOAT Blend = Database->FootLockBlendSeconds;
			ImGui::DragFloat("Lock Blend", &Blend, 0.005f, 0.0f, 2.0f, "%.3f");
			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				RunMutation(InDocument, [this, &InDocument, Blend](EString& OutError) -> BOOL32
				{
					return InDocument.SetFloatField(EString("FootLockBlendSeconds"), Blend, OutError);
				}, EString("Foot lock blend updated."));
			}
		}

		if (ImGui::CollapsingHeader("Foot Placement", ImGuiTreeNodeFlags_DefaultOpen))
		{
			bool bEnabled = (Database->bFootPlacementEnabled != FALSE);
			if (ImGui::Checkbox("Foot Placement Enabled", &bEnabled))
			{
				RunMutation(InDocument, [this, &InDocument, bEnabled](EString& OutError) -> BOOL32
				{
					return InDocument.SetBoolField(EString("FootPlacementEnabled")
						, (bEnabled ? TRUE : FALSE), OutError);
				}, EString("Foot placement toggle updated."));
			}
			ImGui::SameLine();
			ImGui::TextDisabled("requires foot lock + foot bones");
			FLOAT Trace = Database->FootGroundTraceDistance;
			ImGui::DragFloat("Ground Trace", &Trace, 0.5f, 1.0f, 1000.0f, "%.1f");
			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				RunMutation(InDocument, [this, &InDocument, Trace](EString& OutError) -> BOOL32
				{
					return InDocument.SetFloatField(EString("FootGroundTraceDistance"), Trace, OutError);
				}, EString("Ground trace distance updated."));
			}
			FLOAT MaxStep = Database->FootGroundMaxStep;
			ImGui::DragFloat("Max Step", &MaxStep, 0.1f, 0.0f, 200.0f, "%.1f");
			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				RunMutation(InDocument, [this, &InDocument, MaxStep](EString& OutError) -> BOOL32
				{
					return InDocument.SetFloatField(EString("FootGroundMaxStep"), MaxStep, OutError);
				}, EString("Ground max step updated."));
			}
			m_PelvisBoneBuffer.InputText("Pelvis Bone");
			CommitStringBuffer(m_PelvisBoneBuffer, "PelvisBone", "Pelvis bone updated.");
			m_TurnBoneBuffer.InputText("Turn Bone");
			CommitStringBuffer(m_TurnBoneBuffer, "TurnBone", "Turn bone updated.");
			FLOAT MaxPelvis = Database->FootPlacementMaxPelvisOffset;
			ImGui::DragFloat("Max Pelvis Offset", &MaxPelvis, 0.1f, 0.0f, 200.0f, "%.1f");
			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				RunMutation(InDocument, [this, &InDocument, MaxPelvis](EString& OutError) -> BOOL32
				{
					return InDocument.SetFloatField(EString("FootPlacementMaxPelvisOffset"), MaxPelvis, OutError);
				}, EString("Max pelvis offset updated."));
			}
			FLOAT Roll = Database->FootRollWeight;
			ImGui::SliderFloat("Roll Weight", &Roll, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				RunMutation(InDocument, [this, &InDocument, Roll](EString& OutError) -> BOOL32
				{
					return InDocument.SetFloatField(EString("FootRollWeight"), Roll, OutError);
				}, EString("Foot roll weight updated."));
			}
		}

		if (ImGui::CollapsingHeader("Trajectory", ImGuiTreeNodeFlags_DefaultOpen))
		{
			FLOAT Offsets[3] = { 0.2f, 0.4f, 0.6f };
			for (INT32 OffsetIndex = 0; OffsetIndex < 3; OffsetIndex++)
			{
				if (OffsetIndex < Database->TrajectoryOffsets.Num())
				{
					Offsets[OffsetIndex] = Database->TrajectoryOffsets[OffsetIndex];
				}
			}
			ImGui::DragFloat3("Offsets", Offsets, 0.01f, 0.0f, 5.0f, "%.2f");
			const BOOL32 bValid = ((Offsets[0] > 0.0f) && (Offsets[0] < Offsets[1])
				&& (Offsets[1] < Offsets[2])) ? TRUE : FALSE;
			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				if (bValid != FALSE)
				{
					TArray<FLOAT> Values;
					Values.Add(Offsets[0]);
					Values.Add(Offsets[1]);
					Values.Add(Offsets[2]);
					RunMutation(InDocument, [this, &InDocument, Values](EString& OutError) -> BOOL32
					{
						return InDocument.SetFloatArrayField(EString("TrajectoryOffsets"), Values, OutError);
					}, EString("Trajectory offsets updated."));
				}
				else
				{
					m_StatusMessage = EString("Trajectory offsets must satisfy 0 < a < b < c.");
					m_bStatusSucceeded = FALSE;
				}
			}
			if (bValid == FALSE)
			{
				ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f)
					, "Offsets must satisfy 0 < a < b < c.");
			}
		}

		if (ImGui::CollapsingHeader("Clips", ImGuiTreeNodeFlags_DefaultOpen))
		{
			if (Database->Clips.Num() <= 0)
			{
				ImGui::TextDisabled("No clips.");
			}
				else if (ImGui::BeginTable("##motion_db_clips", 7
					, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp))
				{
					ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 24.0f);
					ImGui::TableSetupColumn("Animation");
					ImGui::TableSetupColumn("Clip");
					ImGui::TableSetupColumn("Role", ImGuiTableColumnFlags_WidthFixed, 92.0f);
					ImGui::TableSetupColumn("Stance", ImGuiTableColumnFlags_WidthFixed, 76.0f);
					ImGui::TableSetupColumn("Loop", ImGuiTableColumnFlags_WidthFixed, 36.0f);
					ImGui::TableSetupColumn("##select", ImGuiTableColumnFlags_WidthFixed, 20.0f);
				ImGui::TableHeadersRow();

				const TArray<FAssetSourceEntry>& Entries = EAssetSourceRegistry::GetEntries();
				for (INT32 ClipIndex = 0; ClipIndex < Database->Clips.Num(); ClipIndex++)
				{
					const FMotionDatabaseClip& Clip = Database->Clips[ClipIndex];
					ImGui::PushID(ClipIndex);
					ImGui::TableNextRow();
					ImGui::TableSetColumnIndex(0);
					ImGui::Text("%d", ClipIndex);
					ImGui::TableSetColumnIndex(1);
					const EString CurrentAnimation = Clip.AnimationAssetName;
					if (ImGui::BeginCombo("##animation", *((CurrentAnimation.Length() > 0u)
						? CurrentAnimation : EString("(none)"))))
					{
						for (INT32 EntryIndex = 0; EntryIndex < Entries.Num(); EntryIndex++)
						{
							const FAssetSourceEntry& Entry = Entries[EntryIndex];
							if ((Entry.Family != EAssetSourceFamilyType::ANIMATION)
								|| (Entry.AssetName.Length() <= 0u))
							{
								continue;
							}
							const bool bSelected = (Entry.AssetName == CurrentAnimation);
							if (ImGui::Selectable(*Entry.AssetName, bSelected))
							{
								EString FirstClip;
								const ESkeletonAnimationAsset* AnimationAsset = nullptr;
								if (EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
									EString(EBaseSettings::ENGINE_ANIMATION_PATH), Entry.AssetName
									, AnimationAsset, TRUE) && AnimationAsset
									&& AnimationAsset->GetStoragedResource()
									&& (AnimationAsset->GetStoragedResource()->GetAnimationClipNum() > 0))
								{
									const ESkeletonAnimationClip* First = AnimationAsset->GetStoragedResource()->GetAnimationClip(0);
									if (First)
									{
										FirstClip = First->ClipName;
									}
								}
								RunMutation(InDocument, [this, &InDocument, ClipIndex, Entry, FirstClip](EString& OutError) -> BOOL32
								{
									return InDocument.UpdateClip(ClipIndex, Entry.AssetName, FirstClip, OutError);
								}, EString("Clip animation updated."));
							}
						}
						ImGui::EndCombo();
					}
					ImGui::TableSetColumnIndex(2);
					const EString CurrentClip = Clip.ClipName;
					if (ImGui::BeginCombo("##clip", *((CurrentClip.Length() > 0u)
						? CurrentClip : EString("(none)"))))
					{
						const ESkeletonAnimationAsset* AnimationAsset = nullptr;
						if ((CurrentAnimation.Length() > 0u)
							&& EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
								EString(EBaseSettings::ENGINE_ANIMATION_PATH), CurrentAnimation
								, AnimationAsset, TRUE) && AnimationAsset
							&& AnimationAsset->GetStoragedResource())
						{
							const ESkeletonAnimation* Animation = AnimationAsset->GetStoragedResource();
							for (INT32 AnimationClipIndex = 0; AnimationClipIndex < Animation->GetAnimationClipNum(); AnimationClipIndex++)
							{
								const ESkeletonAnimationClip* AnimationClip = Animation->GetAnimationClip(AnimationClipIndex);
								if (!AnimationClip)
								{
									continue;
								}
								const bool bSelected = (AnimationClip->ClipName == CurrentClip);
								if (ImGui::Selectable(*AnimationClip->ClipName, bSelected))
								{
									RunMutation(InDocument, [this, &InDocument, ClipIndex, CurrentAnimation
										, AnimationClip](EString& OutError) -> BOOL32
									{
										return InDocument.UpdateClip(ClipIndex, CurrentAnimation
											, AnimationClip->ClipName, OutError);
									}, EString("Clip updated."));
								}
							}
						}
						else
						{
							ImGui::TextDisabled("Animation asset is not loaded.");
						}
						ImGui::EndCombo();
					}
					ImGui::TableSetColumnIndex(3);
					if (ImGui::BeginCombo("##role", GetMotionDatabaseClipRoleName(Clip.Role)))
					{
						for (INT32 RoleIndex = 0; RoleIndex < static_cast<INT32>(EMotionDatabaseClipRole::Count); RoleIndex++)
						{
							const EMotionDatabaseClipRole Role = static_cast<EMotionDatabaseClipRole>(RoleIndex);
							const bool bRoleSelected = (Role == Clip.Role);
							if (ImGui::Selectable(GetMotionDatabaseClipRoleName(Role), bRoleSelected))
							{
								RunMutation(InDocument, [this, &InDocument, ClipIndex, Role](EString& OutError) -> BOOL32
								{
									return InDocument.SetClipRole(ClipIndex, Role, OutError);
								}, EString("Clip role updated."));
							}
						}
						ImGui::EndCombo();
					}
					ImGui::TableSetColumnIndex(4);
					if (ImGui::BeginCombo("##stance", GetMotionDatabaseStanceName(Clip.Stance)))
					{
						for (INT32 StanceIndex = 0; StanceIndex < static_cast<INT32>(EMotionDatabaseStance::Count); StanceIndex++)
						{
							const EMotionDatabaseStance Stance = static_cast<EMotionDatabaseStance>(StanceIndex);
							const bool bStanceSelected = (Stance == Clip.Stance);
							if (ImGui::Selectable(GetMotionDatabaseStanceName(Stance), bStanceSelected))
							{
								RunMutation(InDocument, [this, &InDocument, ClipIndex, Stance](EString& OutError) -> BOOL32
								{
									return InDocument.SetClipStance(ClipIndex, Stance, OutError);
								}, EString("Clip stance updated."));
							}
						}
						ImGui::EndCombo();
					}
					ImGui::TableSetColumnIndex(5);
					bool bLoop = (Clip.bLoop != FALSE);
					if (ImGui::Checkbox("##loop", &bLoop))
					{
						const BOOL32 bNewLoop = ((bLoop != false) ? TRUE : FALSE);
						RunMutation(InDocument, [this, &InDocument, ClipIndex, bNewLoop](EString& OutError) -> BOOL32
						{
							return InDocument.SetClipLoop(ClipIndex, bNewLoop, OutError);
						}, EString("Clip loop mode updated."));
					}
					ImGui::TableSetColumnIndex(6);
					if (ImGui::Selectable(">", m_SelectedClipIndex == ClipIndex))
					{
						m_SelectedClipIndex = ClipIndex;
					}
					ImGui::PopID();
				}
				ImGui::EndTable();
			}

			ImGui::BeginDisabled(Database->Clips.Num() <= 0);
			if (ImGui::Button("Add (copy last)"))
			{
				const FMotionDatabaseClip& Last = Database->Clips[Database->Clips.Num() - 1];
				const EString LastAnimation = Last.AnimationAssetName;
				const EString LastClip = Last.ClipName;
				const INT32 NewIndex = Database->Clips.Num();
				RunMutation(InDocument, [this, &InDocument, LastAnimation, LastClip](EString& OutError) -> BOOL32
				{
					return InDocument.AddClip(LastAnimation, LastClip, OutError);
				}, EString("Clip added."));
				m_SelectedClipIndex = NewIndex;
			}
			ImGui::EndDisabled();
			ImGui::SameLine();
			const BOOL32 bHasSelection = ((m_SelectedClipIndex >= 0)
				&& (m_SelectedClipIndex < Database->Clips.Num())) ? TRUE : FALSE;
			ImGui::BeginDisabled(bHasSelection == FALSE);
			if (ImGui::Button("Delete"))
			{
				const INT32 DeleteIndex = m_SelectedClipIndex;
				RunMutation(InDocument, [this, &InDocument, DeleteIndex](EString& OutError) -> BOOL32
				{
					return InDocument.DeleteClip(DeleteIndex, OutError);
				}, EString("Clip deleted."));
				if (m_SelectedClipIndex >= Database->Clips.Num())
				{
					m_SelectedClipIndex = Database->Clips.Num() - 1;
				}
			}
			ImGui::SameLine();
			if (ImGui::Button("Up") && (m_SelectedClipIndex > 0))
			{
				const INT32 MoveIndex = m_SelectedClipIndex;
				RunMutation(InDocument, [this, &InDocument, MoveIndex](EString& OutError) -> BOOL32
				{
					return InDocument.MoveClip(MoveIndex, -1, OutError);
				}, EString("Clip moved up."));
				m_SelectedClipIndex = MoveIndex - 1;
			}
			ImGui::SameLine();
			if (ImGui::Button("Down") && (m_SelectedClipIndex >= 0)
				&& (m_SelectedClipIndex + 1 < Database->Clips.Num()))
			{
				const INT32 MoveIndex = m_SelectedClipIndex;
				RunMutation(InDocument, [this, &InDocument, MoveIndex](EString& OutError) -> BOOL32
				{
					return InDocument.MoveClip(MoveIndex, 1, OutError);
				}, EString("Clip moved down."));
				m_SelectedClipIndex = MoveIndex + 1;
			}
			ImGui::EndDisabled();
		}

		if (InDocument.LastError.Length() > 0u)
		{
			ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s", *InDocument.LastError);
		}
		ImGui::EndChild();
	}

	void FMotionDatabaseEditorPanel::DrawAnalysis(FMotionDatabaseDocument& InDocument)
	{
		EAnimMotionDatabase* Database = InDocument.GetDraftDatabase();
		if (!Database)
		{
			ImGui::TextDisabled("Recipe is invalid.");
			return;
		}
		if (ImGui::Button("Bake / Analyze"))
		{
			RunBake(InDocument);
		}
		if (m_BakeError.Length() > 0u)
		{
			ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s", *m_BakeError);
		}
		if (m_bBaked == FALSE)
		{
			ImGui::TextDisabled("Bake the recipe to inspect frames, features and contact coverage.");
			return;
		}

		const INT32 FrameCount = m_BakedData.Frames.Num();
		ImGui::SeparatorText("Bake");
		ImGui::Text("Frames: %d  |  FeatureNum: %d  |  features: %d  |  memory: %.2f MB  |  bake: %.2f ms"
			, FrameCount, m_BakedData.FeatureNum, m_BakedData.Features.Num()
			, ((m_BakedData.Features.Num() * static_cast<INT32>(sizeof(FLOAT)))
				+ (FrameCount * static_cast<INT32>(sizeof(FMotionDatabaseFrame))))
				/ (1024.0f * 1024.0f)
			, m_BakedData.BakeMilliseconds);
		ImGui::TextDisabled("Runtime nodes share one baked payload per MotionDatabase asset.");
		ImGui::Text("Baked payload: %s", (InDocument.HasBakedPayload() != FALSE)
			? "present in document (Bake & Save writes it)" : "not generated");
		if (InDocument.GetLastBakeStatusText().Length() > 0u)
		{
			ImGui::Text("Shared cache: %s", *InDocument.GetLastBakeStatusText());
		}
		if (m_PayloadStatusMessage.Length() > 0u)
		{
			ImGui::TextDisabled("%s", *m_PayloadStatusMessage);
		}
		if (FrameCount <= 0)
		{
			ImGui::TextDisabled("No baked frames.");
			return;
		}

		TArray<INT32> ClipFrames;
		ClipFrames.SetNum(Database->Clips.Num());
		for (INT32 Index = 0; Index < ClipFrames.Num(); Index++)
		{
			ClipFrames[Index] = 0;
		}
		INT32 LeftContact = 0;
		INT32 RightContact = 0;
		INT32 LeftRuns = 0;
		INT32 RightRuns = 0;
		UINT8 PreviousMask = 0u;
		for (INT32 FrameIndex = 0; FrameIndex < FrameCount; FrameIndex++)
		{
			const FMotionDatabaseFrame& Frame = m_BakedData.Frames[FrameIndex];
			if ((Frame.ClipIndex >= 0) && (Frame.ClipIndex < ClipFrames.Num()))
			{
				ClipFrames[Frame.ClipIndex] += 1;
			}
			const UINT8 Mask = Frame.Contact.Mask;
			if ((Mask & 1u) != 0u)
			{
				LeftContact += 1;
				if ((PreviousMask & 1u) == 0u)
				{
					LeftRuns += 1;
				}
			}
			if ((Mask & 2u) != 0u)
			{
				RightContact += 1;
				if ((PreviousMask & 2u) == 0u)
				{
					RightRuns += 1;
				}
			}
			PreviousMask = Mask;
		}
		ImGui::Text("Contact: L %.1f%% (%d runs)  |  R %.1f%% (%d runs)"
			, (100.0f * LeftContact) / FrameCount, LeftRuns
			, (100.0f * RightContact) / FrameCount, RightRuns);

		if (ImGui::BeginTable("##motion_db_bake_clips", 5
			, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp))
		{
			ImGui::TableSetupColumn("Clip");
			ImGui::TableSetupColumn("Frames", ImGuiTableColumnFlags_WidthFixed, 60.0f);
			ImGui::TableSetupColumn("Duration", ImGuiTableColumnFlags_WidthFixed, 70.0f);
			ImGui::TableSetupColumn("Animation");
			ImGui::TableSetupColumn("##view", ImGuiTableColumnFlags_WidthFixed, 42.0f);
			ImGui::TableHeadersRow();
			for (INT32 ClipIndex = 0; ClipIndex < Database->Clips.Num(); ClipIndex++)
			{
				ImGui::TableNextRow();
				ImGui::TableSetColumnIndex(0);
				ImGui::Text("%s", *Database->Clips[ClipIndex].ClipName);
				ImGui::TableSetColumnIndex(1);
				ImGui::Text("%d", (ClipIndex < ClipFrames.Num()) ? ClipFrames[ClipIndex] : 0);
				ImGui::TableSetColumnIndex(2);
				ImGui::Text("%.2fs", (ClipIndex < m_BakedData.ClipDurations.Num())
					? m_BakedData.ClipDurations[ClipIndex] : 0.0f);
				ImGui::TableSetColumnIndex(3);
				ImGui::Text("%s", *Database->Clips[ClipIndex].AnimationAssetName);
				ImGui::TableSetColumnIndex(4);
				ImGui::PushID(ClipIndex);
				if (ImGui::SmallButton("View"))
				{
					for (INT32 FrameIndex = 0; FrameIndex < m_BakedData.Frames.Num(); FrameIndex++)
					{
						if (m_BakedData.Frames[FrameIndex].ClipIndex == ClipIndex)
						{
							SelectFrame(FrameIndex);
							break;
						}
					}
				}
				ImGui::PopID();
			}
			ImGui::EndTable();
		}

		ImGui::SeparatorText("Contact Timeline");
		TArray<FMotionDatabaseContactSegment> ContactSegments;
		BuildMotionDatabaseContactTimeline(m_BakedData, Database->SampleRate, ContactSegments);
		ImDrawList* TimelineDrawList = ImGui::GetWindowDrawList();
		for (INT32 ClipIndex = 0; ClipIndex < Database->Clips.Num(); ClipIndex++)
		{
			const FLOAT ClipDuration = ((ClipIndex < m_BakedData.ClipDurations.Num())
				? m_BakedData.ClipDurations[ClipIndex] : 0.0f);
			if (ClipDuration <= 1.0e-4f)
			{
				continue;
			}
			ImGui::PushID(ClipIndex);
			ImGui::TextUnformatted(*Database->Clips[ClipIndex].ClipName);
			const ImVec2 TimelineOrigin = ImGui::GetCursorScreenPos();
			const FLOAT TimelineWidth = EMath::Max(ImGui::GetContentRegionAvail().x, 80.0f);
			constexpr FLOAT FootRowHeight = 7.0f;
			ImGui::InvisibleButton("##contact_timeline", ImVec2(TimelineWidth, FootRowHeight * 2.0f + 2.0f));
			const BOOL32 bTimelineHovered = ImGui::IsItemHovered();
			if ((bTimelineHovered != FALSE) && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) != false))
			{
				const FLOAT MouseX = ImGui::GetIO().MousePos.x;
				const FLOAT Time = EMath::Clamp((MouseX - TimelineOrigin.x) / TimelineWidth, 0.0f, 1.0f)
					* ClipDuration;
				INT32 BestFrame = -1;
				FLOAT BestDelta = FLT_MAX;
				for (INT32 FrameIndex = 0; FrameIndex < m_BakedData.Frames.Num(); FrameIndex++)
				{
					const FMotionDatabaseFrame& Frame = m_BakedData.Frames[FrameIndex];
					if (Frame.ClipIndex != ClipIndex)
					{
						continue;
					}
					const FLOAT Delta = EMath::Abs(Frame.Time - Time);
					if (Delta < BestDelta)
					{
						BestDelta = Delta;
						BestFrame = FrameIndex;
					}
				}
				if (BestFrame >= 0)
				{
					SelectFrame(BestFrame);
				}
			}
			TimelineDrawList->AddRectFilled(TimelineOrigin
				, ImVec2(TimelineOrigin.x + TimelineWidth, TimelineOrigin.y + FootRowHeight * 2.0f + 2.0f)
				, IM_COL32(36, 38, 42, 255), 2.0f);
			for (INT32 SegmentIndex = 0; SegmentIndex < ContactSegments.Num(); SegmentIndex++)
			{
				const FMotionDatabaseContactSegment& Segment = ContactSegments[SegmentIndex];
				if (Segment.ClipIndex != ClipIndex)
				{
					continue;
				}
				const FLOAT StartX = TimelineOrigin.x + (Segment.StartTime / ClipDuration) * TimelineWidth;
				const FLOAT EndX = TimelineOrigin.x + (Segment.EndTime / ClipDuration) * TimelineWidth;
				const ImU32 LeftColor = ((Segment.FootMask & 1u) != 0u)
					? IM_COL32(80, 150, 255, 255) : IM_COL32(70, 72, 78, 255);
				const ImU32 RightColor = ((Segment.FootMask & 2u) != 0u)
					? IM_COL32(90, 210, 130, 255) : IM_COL32(70, 72, 78, 255);
				TimelineDrawList->AddRectFilled(ImVec2(StartX, TimelineOrigin.y)
					, ImVec2(EndX, TimelineOrigin.y + FootRowHeight), LeftColor);
				TimelineDrawList->AddRectFilled(ImVec2(StartX, TimelineOrigin.y + FootRowHeight + 2.0f)
					, ImVec2(EndX, TimelineOrigin.y + FootRowHeight * 2.0f + 2.0f), RightColor);
			}
			if ((m_SelectedFrameIndex >= 0) && (m_SelectedFrameIndex < m_BakedData.Frames.Num())
				&& (m_BakedData.Frames[m_SelectedFrameIndex].ClipIndex == ClipIndex))
			{
				const FLOAT MarkerX = TimelineOrigin.x
					+ (m_BakedData.Frames[m_SelectedFrameIndex].Time / ClipDuration) * TimelineWidth;
				TimelineDrawList->AddLine(ImVec2(MarkerX, TimelineOrigin.y)
					, ImVec2(MarkerX, TimelineOrigin.y + FootRowHeight * 2.0f + 2.0f)
					, IM_COL32(255, 210, 80, 255), 1.5f);
			}
			ImGui::TextDisabled("L blue / R green / gray swing");
			ImGui::PopID();
		}

		ImGui::SeparatorText("Search Preview");
		if (ImGui::DragFloat("Velocity X", &m_SearchVelocityX, 1.0f, -1000.0f, 1000.0f, "%.1f"))
		{
			m_bPreviewQueryDirty = TRUE;
		}
		if (ImGui::DragFloat("Velocity Z", &m_SearchVelocityZ, 1.0f, -1000.0f, 1000.0f, "%.1f"))
		{
			m_bPreviewQueryDirty = TRUE;
		}
		if (ImGui::DragFloat("Yaw Rate", &m_SearchYawRate, 0.05f, -10.0f, 10.0f, "%.2f rad/s"))
		{
			m_bPreviewQueryDirty = TRUE;
		}
		ImGui::TextDisabled("Velocity X/Z is projected onto the database GroundAxisX/Y.");
		if (ImGui::Checkbox("Crouched", &m_bSearchCrouched))
		{
			m_bPreviewQueryDirty = TRUE;
		}
		ImGui::SameLine();
		if (ImGui::Checkbox("Grounded", &m_bSearchGrounded))
		{
			m_bPreviewQueryDirty = TRUE;
		}
		ImGui::SameLine();
		if (ImGui::Checkbox("Jump Pressed", &m_bSearchJumpPressed))
		{
			m_bPreviewQueryDirty = TRUE;
		}
		ImGui::SameLine();
		if (ImGui::Checkbox("Landed", &m_bSearchLanded))
		{
			m_bPreviewQueryDirty = TRUE;
		}
		ImGui::SeparatorText("Runtime Query");
		const EAnimMotionDatabase* SearchDatabase = InDocument.GetDraftDatabase();
		const INT32 ClipNum = (SearchDatabase ? SearchDatabase->Clips.Num() : 0);
		if ((m_SearchCurrentClipIndex < -1) || (m_SearchCurrentClipIndex >= ClipNum))
		{
			m_SearchCurrentClipIndex = -1;
		}
		const CHAR* CurrentClipLabel = ((m_SearchCurrentClipIndex >= 0)
			? *SearchDatabase->Clips[m_SearchCurrentClipIndex].ClipName : "(none)");
		if (ImGui::BeginCombo("Current Clip", CurrentClipLabel))
		{
			if (ImGui::Selectable("(none)", m_SearchCurrentClipIndex == -1))
			{
				m_SearchCurrentClipIndex = -1;
				m_SearchCurrentClipSpeed = 0.0f;
				m_bPreviewQueryDirty = TRUE;
			}
			for (INT32 ClipIndex = 0; ClipIndex < ClipNum; ClipIndex++)
			{
				ImGui::PushID(ClipIndex);
				const FMotionDatabaseClip& Clip = SearchDatabase->Clips[ClipIndex];
				const EString Label = Clip.ClipName + EString(" [")
					+ EString(GetMotionDatabaseClipRoleName(Clip.Role)) + EString("]");
				if (ImGui::Selectable(*Label, m_SearchCurrentClipIndex == ClipIndex))
				{
					m_SearchCurrentClipIndex = ClipIndex;
					m_bPreviewQueryDirty = TRUE;
					if ((m_SearchCurrentClipIndex < m_BakedData.ClipStartSpeeds.Num())
						&& (m_SearchCurrentClipIndex < m_BakedData.ClipEndSpeeds.Num()))
					{
						const BOOL32 bOneShot = ((Clip.Role == EMotionDatabaseClipRole::Start)
							|| (Clip.Role == EMotionDatabaseClipRole::Stop)
							|| (Clip.Role == EMotionDatabaseClipRole::Transition)) ? TRUE : FALSE;
						m_SearchCurrentClipSpeed = ((bOneShot != FALSE)
							? m_BakedData.ClipEndSpeeds[m_SearchCurrentClipIndex]
							: ((m_BakedData.ClipStartSpeeds[m_SearchCurrentClipIndex]
								+ m_BakedData.ClipEndSpeeds[m_SearchCurrentClipIndex]) * 0.5f));
					}
				}
				ImGui::PopID();
			}
			ImGui::EndCombo();
		}
		if (ImGui::DragFloat("Current Clip Speed", &m_SearchCurrentClipSpeed, 1.0f, 0.0f, 2000.0f, "%.1f"))
		{
			m_bPreviewQueryDirty = TRUE;
		}
		if (ImGui::DragFloat("Current Time", &m_SearchCurrentTime, 0.01f, 0.0f, 60.0f, "%.2fs"))
		{
			m_bPreviewQueryDirty = TRUE;
		}
		if (ImGui::Checkbox("Auto Role", &m_bSearchAutoRole))
		{
			m_bPreviewQueryDirty = TRUE;
		}
		if (m_bSearchAutoRole == FALSE)
		{
			for (INT32 RoleIndex = 0; RoleIndex < static_cast<INT32>(EMotionDatabaseClipRole::Count); RoleIndex++)
			{
				const EMotionDatabaseClipRole Role = static_cast<EMotionDatabaseClipRole>(RoleIndex);
				bool bRoleEnabled = ((m_SearchRoleMask & MotionDatabaseClipRoleBit(Role)) != 0u);
				ImGui::PushID(RoleIndex);
				if (ImGui::Checkbox(GetMotionDatabaseClipRoleName(Role), &bRoleEnabled))
				{
					m_bPreviewQueryDirty = TRUE;
					if (bRoleEnabled)
					{
						m_SearchRoleMask |= MotionDatabaseClipRoleBit(Role);
					}
					else
					{
						m_SearchRoleMask &= ~MotionDatabaseClipRoleBit(Role);
					}
				}
				if ((RoleIndex % 3) != 2)
				{
					ImGui::SameLine();
				}
				ImGui::PopID();
			}
		}
		if (ImGui::TreeNodeEx("Foot Query", ImGuiTreeNodeFlags_DefaultOpen))
		{
			if (ImGui::DragFloat3("Foot L Pos", &m_SearchFootPosition[0].x, 1.0f, -500.0f, 500.0f, "%.1f"))
			{
				m_bPreviewQueryDirty = TRUE;
			}
			if (ImGui::DragFloat3("Foot R Pos", &m_SearchFootPosition[1].x, 1.0f, -500.0f, 500.0f, "%.1f"))
			{
				m_bPreviewQueryDirty = TRUE;
			}
			if (ImGui::DragFloat3("Foot L Vel", &m_SearchFootVelocity[0].x, 1.0f, -1000.0f, 1000.0f, "%.1f"))
			{
				m_bPreviewQueryDirty = TRUE;
			}
			if (ImGui::DragFloat3("Foot R Vel", &m_SearchFootVelocity[1].x, 1.0f, -1000.0f, 1000.0f, "%.1f"))
			{
				m_bPreviewQueryDirty = TRUE;
			}
			ImGui::TreePop();
		}
		if (ImGui::Button("Run Search"))
		{
			RunSearch(InDocument);
		}
		if (m_bPreviewQueryDirty != FALSE)
		{
			ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.25f, 1.0f)
				, "Search inputs changed; run search again.");
		}
		if (m_SearchError.Length() > 0u)
		{
			ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s", *m_SearchError);
		}
		if (m_bSearchValid != FALSE)
		{
			ImGui::Text("Roles: %s  |  desired speed %.1f"
				, *DescribeRoleMask(m_SearchResolvedRoleMask)
				, EMath::Sqrt((m_SearchVelocityX * m_SearchVelocityX)
					+ (m_SearchVelocityZ * m_SearchVelocityZ)));
			ImGui::Text("Best: frame %d cost %.3f  root %.3f  trajectory %.3f  turn %.3f  foot %.3f  search %.3f ms"
				, m_SearchResult.FrameIndex, m_SearchResult.Cost, m_SearchResult.RootCost
				, m_SearchResult.TrajectoryCost, m_SearchResult.TurnRateCost
				, m_SearchResult.FootCost, m_SearchResult.SearchMilliseconds);
			ImGui::SameLine();
			if (ImGui::SmallButton("View##best"))
			{
				SelectFrame(m_SearchResult.FrameIndex);
			}
			if (ImGui::BeginTable("##motion_db_search", 7
				, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp))
			{
				ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 18.0f);
				ImGui::TableSetupColumn("Clip");
				ImGui::TableSetupColumn("Frame", ImGuiTableColumnFlags_WidthFixed, 46.0f);
				ImGui::TableSetupColumn("Time", ImGuiTableColumnFlags_WidthFixed, 48.0f);
				ImGui::TableSetupColumn("Cost", ImGuiTableColumnFlags_WidthFixed, 56.0f);
				ImGui::TableSetupColumn("Contact", ImGuiTableColumnFlags_WidthFixed, 48.0f);
				ImGui::TableSetupColumn("##view", ImGuiTableColumnFlags_WidthFixed, 42.0f);
				ImGui::TableHeadersRow();
				for (INT32 CandidateIndex = 0; CandidateIndex < m_SearchResult.CandidateNum; CandidateIndex++)
				{
					const FMotionSearchCandidate& Candidate = m_SearchResult.Candidates[CandidateIndex];
					const FMotionDatabaseFrame* Frame = ((Candidate.FrameIndex >= 0)
						&& (Candidate.FrameIndex < m_BakedData.Frames.Num()))
						? &m_BakedData.Frames[Candidate.FrameIndex] : nullptr;
					ImGui::TableNextRow();
					ImGui::TableSetColumnIndex(0);
					ImGui::Text("%d", CandidateIndex + 1);
					ImGui::TableSetColumnIndex(1);
					ImGui::Text("%s", Frame ? *GetMotionDatabaseFrameClipName(m_BakedData, Candidate.FrameIndex) : "-");
					ImGui::TableSetColumnIndex(2);
					ImGui::Text("%d", Candidate.FrameIndex);
					ImGui::TableSetColumnIndex(3);
					ImGui::Text("%.2f", Frame ? Frame->Time : 0.0f);
					ImGui::TableSetColumnIndex(4);
					ImGui::Text("%.2f", Candidate.Cost);
					ImGui::TableSetColumnIndex(5);
					ImGui::Text("%u/%u", static_cast<UINT32>(Frame ? (Frame->Contact.Mask & 1u) : 0u)
						, static_cast<UINT32>(Frame ? ((Frame->Contact.Mask >> 1) & 1u) : 0u));
					ImGui::TableSetColumnIndex(6);
					ImGui::PushID(CandidateIndex);
					ImGui::BeginDisabled(Frame == nullptr);
					if (ImGui::SmallButton("View"))
					{
						SelectFrame(Candidate.FrameIndex);
					}
					ImGui::EndDisabled();
					ImGui::PopID();
				}
				ImGui::EndTable();
			}
		}
	}

	void FMotionDatabaseEditorPanel::SelectFrame(INT32 InFrameIndex)
	{
		const INT32 FrameCount = m_BakedData.Frames.Num();
		m_SelectedFrameIndex = ((FrameCount > 0)
			? EMath::Clamp(InFrameIndex, 0, FrameCount - 1) : -1);
		m_bPreviewSeekPending = TRUE;
	}

	void FMotionDatabaseEditorPanel::EnsurePreviewMeshBound(FMotionDatabaseDocument& InDocument)
	{
		(void)InDocument;
		if ((m_bBaked == FALSE) || (!m_BakedSkeletonAsset) || (m_BakedData.Frames.Num() <= 0))
		{
			return;
		}
		const ESkeleton* Skeleton = m_BakedSkeletonAsset->GetStoragedResource();
		if (!Skeleton)
		{
			m_PreviewError = EString("Baked skeleton resource is not available.");
			return;
		}
		// The view resolves a compatible mesh from the catalog, but the baked skeleton asset is
		// kept explicit so the preview always evaluates against the skeleton that was baked.
		m_PreviewView.RefreshForSkeleton(Skeleton->GetSkeletonName(), TRUE);
		const ESkeletonAsset* ViewSkeletonAsset = m_PreviewView.GetSkeletonAsset();
		if ((!ViewSkeletonAsset) || (ViewSkeletonAsset->GetStoragedResource() != Skeleton))
		{
			m_PreviewView.SetExplicitAssets(m_PreviewView.GetMeshAsset(), m_BakedSkeletonAsset);
		}
		if (m_PreviewView.ConsumeAssetsChanged() != FALSE)
		{
			// One panel serves every document. Drop the old animation before rebuilding the
			// actor so a different recipe skeleton cannot inherit an incompatible clip.
			m_PreviewView.GetScene().SetAnimationAsset(nullptr, -1);
			m_BoundAnimationAsset = nullptr;
			m_BoundClipIndex = -1;
			m_PreviewBoundDatabaseClipIndex = -1;
			m_PreviewRootBoneIndex = -1;
			m_PreviewTransport = FTransportState();
			m_PreviewTransport.bPlaying = FALSE;
			m_bPreviewSeekPending = TRUE;
			m_PreviewError = EString();
		}
		if (!m_PreviewView.GetMeshAsset())
		{
			m_PreviewError = EString("No skinned mesh is available for the preview skeleton.");
			return;
		}
		m_PreviewRootBoneIndex = -1;
		EAnimMotionDatabase* Database = InDocument.GetDraftDatabase();
		if (Database)
		{
			m_PreviewRootBoneIndex = m_PreviewView.GetScene().FindPreviewBoneIndex(Database->RootBone);
		}
	}

	void FMotionDatabaseEditorPanel::EnsurePreviewClipBound(FMotionDatabaseDocument& InDocument)
	{
		(void)InDocument;
		if ((m_bBaked == FALSE) || (!m_BakedSkeletonAsset) || (m_BakedData.Frames.Num() <= 0))
		{
			return;
		}
		if ((m_SelectedFrameIndex < 0) || (m_SelectedFrameIndex >= m_BakedData.Frames.Num()))
		{
			m_PreviewError = EString("No baked frame is selected.");
			return;
		}
		const FMotionDatabaseFrame& Frame = m_BakedData.Frames[m_SelectedFrameIndex];
		if ((Frame.ClipIndex < 0) || (Frame.ClipIndex >= m_BakedAnimationAssets.Num())
			|| (Frame.ClipIndex >= m_BakedAnimations.Num()))
		{
			m_PreviewError = EString("The selected frame references a missing database clip.");
			return;
		}
		const ESkeletonAnimationAsset* AnimationAsset = m_BakedAnimationAssets[Frame.ClipIndex];
		const ESkeletonAnimation* Animation = m_BakedAnimations[Frame.ClipIndex];
		INT32 AssetClipIndex = -1;
		const EString& FrameClipName = GetMotionDatabaseFrameClipName(m_BakedData, m_SelectedFrameIndex);
		if ((!AnimationAsset) || (!Animation)
			|| (!Animation->GetAnimationClipMapping().FindValue(FrameClipName, AssetClipIndex)))
		{
			m_PreviewError = EString(PE_TEXT("The selected frame clip could not be resolved: ")) + FrameClipName;
			return;
		}
		if ((m_BoundAnimationAsset != AnimationAsset) || (m_BoundClipIndex != AssetClipIndex))
		{
			m_BoundAnimationAsset = AnimationAsset;
			m_BoundClipIndex = AssetClipIndex;
			m_PreviewView.GetScene().SetAnimationAsset(AnimationAsset, AssetClipIndex);
			// SetAnimationAsset resets the component clock/rate/loop. Restore them before the
			// caller decides whether to play or stay paused on the selected baked frame.
			m_PreviewView.GetScene().SetPlaybackLoopMode(m_PreviewTransport.LoopMode);
			m_PreviewView.GetScene().SetPlaybackRate(m_PreviewTransport.PlayRate);
			m_PreviewView.GetScene().SetPlaybackTimeSeconds(Frame.Time);
			m_PreviewTransport.Time = Frame.Time;
		}
		m_PreviewBoundDatabaseClipIndex = Frame.ClipIndex;
		m_PreviewTransport.Duration = m_PreviewView.GetScene().GetClipDurationSeconds();
		m_PreviewError = EString();
	}

	void FMotionDatabaseEditorPanel::BindPreview(FMotionDatabaseDocument& InDocument)
	{
		EnsurePreviewMeshBound(InDocument);
		EnsurePreviewClipBound(InDocument);
	}

	void FMotionDatabaseEditorPanel::ApplyPreviewTransport(const FTransportInteraction& InInteraction)
	{
		m_PreviewTransport.Duration = m_PreviewView.GetScene().GetClipDurationSeconds();
		m_PreviewView.GetScene().SetPlaybackLoopMode(m_PreviewTransport.LoopMode);
		m_PreviewView.GetScene().SetPlaybackRate(m_PreviewTransport.PlayRate);
		if ((m_bPreviewSeekPending != FALSE) || (InInteraction.bSeekRequested != FALSE))
		{
			m_PreviewTransport.bPlaying = FALSE;
			m_PreviewView.GetScene().SetPlayAnimation(FALSE);
			FLOAT SeekTime = m_PreviewTransport.Time;
			if (InInteraction.bSeekRequested != FALSE)
			{
				SeekTime = EMath::Clamp(InInteraction.SeekTime, 0.0f, m_PreviewTransport.Duration);
			}
			else if ((m_SelectedFrameIndex >= 0) && (m_SelectedFrameIndex < m_BakedData.Frames.Num()))
			{
				SeekTime = m_BakedData.Frames[m_SelectedFrameIndex].Time;
			}
			m_PreviewView.GetScene().SetPlaybackTimeSeconds(SeekTime);
			m_PreviewTransport.Time = SeekTime;
			if (m_PreviewBoundDatabaseClipIndex >= 0)
			{
				const INT32 NearestFrame = FindNearestBakedFrame(m_BakedData
					, m_PreviewBoundDatabaseClipIndex, SeekTime);
				if (NearestFrame >= 0)
				{
					m_SelectedFrameIndex = NearestFrame;
				}
			}
			m_bPreviewSeekPending = FALSE;
			return;
		}
		m_PreviewView.GetScene().SetPlayAnimation(m_PreviewTransport.bPlaying);
	}

	void FMotionDatabaseEditorPanel::SyncPreviewTransport(FMotionDatabaseDocument& InDocument)
	{
		(void)InDocument;
		m_PreviewTransport.Duration = m_PreviewView.GetScene().GetClipDurationSeconds();
		if (!ImGui::IsAnyItemActive())
		{
			m_PreviewTransport.Time = m_PreviewView.GetScene().GetPlaybackTimeSeconds();
			if ((m_PreviewTransport.bPlaying != FALSE) && (m_PreviewBoundDatabaseClipIndex >= 0))
			{
				const INT32 NearestFrame = FindNearestBakedFrame(m_BakedData
					, m_PreviewBoundDatabaseClipIndex, m_PreviewTransport.Time);
				if (NearestFrame >= 0)
				{
					m_SelectedFrameIndex = NearestFrame;
				}
			}
			if ((m_PreviewTransport.bPlaying != FALSE)
				&& ((m_PreviewTransport.LoopMode == ANIMATION_LOOP_ONCE)
					|| (m_PreviewTransport.LoopMode == ANIMATION_LOOP_CLAMP))
				&& (m_PreviewTransport.Duration > 0.0f)
				&& (m_PreviewTransport.Time >= (m_PreviewTransport.Duration - 1.0e-4f)))
			{
				m_PreviewTransport.bPlaying = FALSE;
			}
		}
		m_PreviewTransport.Time = EMath::Clamp(m_PreviewTransport.Time, 0.0f
			, EMath::Max(m_PreviewTransport.Duration, 0.0f));
	}

	void FMotionDatabaseEditorPanel::DrawTrajectoryOverlay(FMotionDatabaseDocument& InDocument
		, const FPreviewViewportRect& InViewport)
	{
		EAnimMotionDatabase* Database = InDocument.GetDraftDatabase();
		if ((!Database) || (m_PreviewRootBoneIndex < 0) || (InViewport.bValid == FALSE)
			|| (InViewport.Width <= 0.0f) || (InViewport.Height <= 0.0f))
		{
			return;
		}
		const ImVec2 InImageMin(InViewport.MinX, InViewport.MinY);
		const ImVec2 InImageSize(InViewport.Width, InViewport.Height);
		Vector3 RootComponentPosition;
		if (m_PreviewView.GetScene().GetPreviewBoneComponentPosition(m_PreviewRootBoneIndex
			, RootComponentPosition) == FALSE)
		{
			return;
		}
		ImDrawList* DrawList = ImGui::GetWindowDrawList();
		DrawList->PushClipRect(InImageMin
			, ImVec2(InImageMin.x + InImageSize.x, InImageMin.y + InImageSize.y), true);
		const BOOL32 bStale = m_bPreviewQueryDirty;
		const ImU32 DesiredColor = ((bStale != FALSE) ? IM_COL32(80, 220, 255, 100)
			: IM_COL32(80, 220, 255, 255));
		const ImU32 BestColor = ((bStale != FALSE) ? IM_COL32(255, 205, 90, 100)
			: IM_COL32(255, 205, 90, 255));
		const ImU32 OtherColor = ((bStale != FALSE) ? IM_COL32(130, 150, 180, 80)
			: IM_COL32(130, 150, 180, 170));

		ImVec2 RootPoint(0.0f, 0.0f);
		FLOAT RootDepth = 0.0f;
		BOOL32 bRootInside = FALSE;
		const BOOL32 bRootVisible = m_PreviewView.GetScene().ProjectPreviewComponentPointToImage(
			RootComponentPosition, InImageSize, RootPoint, RootDepth, bRootInside);
		(void)RootDepth;
		(void)bRootInside;
		const ImVec2 RootScreen(InImageMin.x + RootPoint.x, InImageMin.y + RootPoint.y);
		if (bRootVisible != FALSE)
		{
			DrawList->AddCircle(RootScreen, 6.0f, IM_COL32(255, 255, 255, 190), 0, 2.0f);
		}

		auto DrawPath = [&](const TArray<Vector3>& InPoints, ImU32 InColor, FLOAT InThickness
			, const CHAR* InLabel)
		{
			BOOL32 bHasPrevious = bRootVisible;
			ImVec2 Previous = RootScreen;
			BOOL32 bHasLast = FALSE;
			ImVec2 Last = ImVec2(0.0f, 0.0f);
			for (INT32 PointIndex = 0; PointIndex < InPoints.Num(); PointIndex++)
			{
				ImVec2 Point(0.0f, 0.0f);
				FLOAT Depth = 0.0f;
				BOOL32 bInside = FALSE;
				if (m_PreviewView.GetScene().ProjectPreviewComponentPointToImage(InPoints[PointIndex]
					, InImageSize, Point, Depth, bInside) == FALSE)
				{
					bHasPrevious = FALSE;
					continue;
				}
				if ((EMath::Abs(Point.x) > (InImageSize.x * 16.0f))
					|| (EMath::Abs(Point.y) > (InImageSize.y * 16.0f)))
				{
					bHasPrevious = FALSE;
					continue;
				}
				const ImVec2 ScreenPoint(InImageMin.x + Point.x, InImageMin.y + Point.y);
				if (bHasPrevious != FALSE)
				{
					DrawList->AddLine(Previous, ScreenPoint, InColor, InThickness);
				}
				DrawList->AddCircleFilled(ScreenPoint, 3.0f, InColor);
				Previous = ScreenPoint;
				bHasPrevious = TRUE;
				bHasLast = TRUE;
				Last = ScreenPoint;
			}
			if ((bHasLast != FALSE) && (InLabel))
			{
				DrawList->AddText(ImVec2(Last.x + 5.0f, Last.y - 14.0f), InColor, InLabel);
			}
		};

		if ((m_bShowDesiredTrajectory != FALSE) && (m_PreviewRawFeatures.Num() >= 8))
		{
			TArray<Vector3> DesiredPoints;
			BuildMotionFeatureTrajectoryPoints(*Database, RootComponentPosition
				, m_PreviewRawFeatures.GetData(), m_PreviewRawFeatures.Num(), DesiredPoints);
			DrawPath(DesiredPoints, DesiredColor, 2.0f, "desired");
		}

		if (m_bSearchValid != FALSE)
		{
			const INT32 DrawCandidateNum = EMath::Min(m_SearchResult.CandidateNum
				, EMath::Max(m_PreviewCandidateDrawNum, 0));
			for (INT32 CandidateIndex = 0; CandidateIndex < DrawCandidateNum; CandidateIndex++)
			{
				const FMotionSearchCandidate& Candidate = m_SearchResult.Candidates[CandidateIndex];
				if ((Candidate.FrameIndex < 0) || (Candidate.FrameIndex >= m_BakedData.Frames.Num()))
				{
					continue;
				}
				const FMotionDatabaseFrame& CandidateFrame = m_BakedData.Frames[Candidate.FrameIndex];
				if ((CandidateFrame.FeatureOffset + 8u) > static_cast<UINT32>(m_BakedData.Features.Num()))
				{
					continue;
				}
				TArray<Vector3> CandidatePoints;
				TArray<FLOAT> RawCandidateFeatures;
				const FLOAT* CandidateFeatures = m_BakedData.Features.GetData() + CandidateFrame.FeatureOffset;
				INT32 CandidateFeatureNum = m_BakedData.FeatureNum;
				if ((m_BakedData.bFeaturesNormalized != FALSE)
					&& (m_BakedData.FeatureMean.Num() == m_BakedData.FeatureNum)
					&& (m_BakedData.FeatureInvStdDev.Num() == m_BakedData.FeatureNum))
				{
					RawCandidateFeatures.SetNum(m_BakedData.FeatureNum);
					for (INT32 FeatureIndex = 0; FeatureIndex < m_BakedData.FeatureNum; FeatureIndex++)
					{
						const FLOAT InvStdDev = m_BakedData.FeatureInvStdDev[FeatureIndex];
						RawCandidateFeatures[FeatureIndex] = ((EMath::Abs(InvStdDev) > 1.0e-9f)
							? (CandidateFeatures[FeatureIndex] / InvStdDev) : 0.0f)
							+ m_BakedData.FeatureMean[FeatureIndex];
					}
					CandidateFeatures = RawCandidateFeatures.GetData();
				}
				BuildMotionFeatureTrajectoryPoints(*Database, RootComponentPosition
					, CandidateFeatures, CandidateFeatureNum, CandidatePoints);
				EString Label = EString("#") + EString::FromInt(CandidateIndex + 1) + EString(" ")
					+ EString::FromFloat(Candidate.Cost);
				if (Candidate.FrameIndex == m_SelectedFrameIndex)
				{
					Label += EString(" selected");
				}
				DrawPath(CandidatePoints, ((CandidateIndex == 0) ? BestColor : OtherColor)
					, ((CandidateIndex == 0) ? 3.0f : 1.5f), *Label);
			}
		}

		// Compact legend, kept inside the image so it survives panel resizing.
		const ImVec2 LegendMin(InImageMin.x + 8.0f, InImageMin.y + InImageSize.y - 46.0f);
		DrawList->AddRectFilled(LegendMin, ImVec2(LegendMin.x + 210.0f, LegendMin.y + 38.0f)
			, IM_COL32(20, 20, 20, 170), 4.0f);
		DrawList->AddText(ImVec2(LegendMin.x + 6.0f, LegendMin.y + 4.0f), DesiredColor, "desired");
		DrawList->AddText(ImVec2(LegendMin.x + 6.0f, LegendMin.y + 20.0f), BestColor, "#1 best");
		DrawList->AddText(ImVec2(LegendMin.x + 90.0f, LegendMin.y + 20.0f), OtherColor, "other top-N");
		DrawList->PopClipRect();
	}

	void FMotionDatabaseEditorPanel::DrawPreview(FMotionDatabaseDocument& InDocument)
	{
		EAnimMotionDatabase* Database = InDocument.GetDraftDatabase();
		if ((!Database) || (m_bBaked == FALSE) || (m_BakedData.Frames.Num() <= 0))
		{
			ImGui::TextDisabled("Bake the recipe to preview a pose.");
			return;
		}
		if ((m_SelectedFrameIndex < 0) || (m_SelectedFrameIndex >= m_BakedData.Frames.Num()))
		{
			m_SelectedFrameIndex = EMath::Clamp(m_SelectedFrameIndex, 0, m_BakedData.Frames.Num() - 1);
		}
		BindPreview(InDocument);
		if (m_PreviewView.DrawControls("MotionDatabase") != FALSE)
		{
			m_BoundAnimationAsset = nullptr;
			m_BoundClipIndex = -1;
			m_PreviewBoundDatabaseClipIndex = -1;
			m_PreviewRootBoneIndex = -1;
			BindPreview(InDocument);
		}

		FTransportInteraction TransportInteraction;
		m_PreviewTransport.Duration = m_PreviewView.GetScene().GetClipDurationSeconds();
		FTransportBar::Draw("##motion_db_transport", m_PreviewTransport, TransportInteraction);
		ImGui::Checkbox("Show Trajectory", &m_bShowTrajectory);
		ImGui::SameLine();
		ImGui::Checkbox("Desired", &m_bShowDesiredTrajectory);
		ImGui::SameLine();
		ImGui::SetNextItemWidth(90.0f);
		ImGui::SliderInt("Top N", &m_PreviewCandidateDrawNum, 1
			, FMotionSearchResult::MaxCandidateNum);
		if (m_bPreviewQueryDirty != FALSE)
		{
			ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.25f, 1.0f)
				, "Search inputs changed; desired/candidate trajectories are stale.");
		}
		ImGui::Checkbox("Show Foot Contacts", &m_bShowFootContacts);
		if (m_PreviewError.Length() > 0u)
		{
			ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s", *m_PreviewError);
		}

		INT32 FrameIndex = m_SelectedFrameIndex;
		const BOOL32 bFrameChanged = ImGui::SliderInt("Frame", &FrameIndex, 0
			, m_BakedData.Frames.Num() - 1);
		if (ImGui::IsItemActivated())
		{
			m_PreviewTransport.bPlaying = FALSE;
		}
		if (bFrameChanged != FALSE)
		{
			m_PreviewTransport.bPlaying = FALSE;
			SelectFrame(FrameIndex);
		}
		if (m_bPreviewSeekPending != FALSE)
		{
			// The slider can cross into another recipe clip; rebind before applying the seek.
			EnsurePreviewClipBound(InDocument);
		}
		ApplyPreviewTransport(TransportInteraction);

		m_PreviewView.Tick(ImGui::GetIO().DeltaTime);
		SyncPreviewTransport(InDocument);
		const FMotionDatabaseFrame& Frame = m_BakedData.Frames[m_SelectedFrameIndex];
		ImGui::Text("Clip: %s  |  time %.3fs  |  contact %u/%u"
			, *GetMotionDatabaseFrameClipName(m_BakedData, m_SelectedFrameIndex), Frame.Time
			, static_cast<UINT32>(Frame.Contact.Mask & 1u)
			, static_cast<UINT32>((Frame.Contact.Mask >> 1) & 1u));
		ImGui::TextDisabled("Preview: %s, %d bones"
			, (m_PreviewView.GetScene().HasPreviewMesh() != FALSE) ? "bound" : "missing"
			, m_PreviewView.GetScene().GetPreviewBoneCount());

		const FPreviewViewportRect Viewport = m_PreviewView.DrawViewport("MotionDatabase"
			, 0.0f, FALSE);
		if (Viewport.bValid == FALSE)
		{
			return;
		}
		const ImVec2 ImageMin(Viewport.MinX, Viewport.MinY);
		const ImVec2 ImageSize(Viewport.Width, Viewport.Height);
		if (m_bShowTrajectory != FALSE)
		{
			DrawTrajectoryOverlay(InDocument, Viewport);
		}
		m_PreviewView.DrawOverlay(Viewport.MinX, Viewport.MinY, Viewport.Width, Viewport.Height);

		if (m_bShowFootContacts != FALSE)
		{
			ImDrawList* DrawList = ImGui::GetWindowDrawList();
			DrawList->PushClipRect(ImageMin
				, ImVec2(ImageMin.x + ImageSize.x, ImageMin.y + ImageSize.y), true);
			const INT32 FootNum = EMath::Min(2, Database->FootBones.Num());
			for (INT32 FootIndex = 0; FootIndex < FootNum; FootIndex++)
			{
				const INT32 BoneIndex = m_PreviewView.GetScene().FindPreviewBoneIndex(Database->FootBones[FootIndex]);
				if (BoneIndex < 0)
				{
					continue;
				}
				ImVec2 Point;
				FLOAT Depth = 0.0f;
				BOOL32 bInside = FALSE;
				if (m_PreviewView.GetScene().ProjectPreviewBoneToImage(BoneIndex, ImageSize, Point, Depth, bInside) == FALSE)
				{
					continue;
				}
				const BOOL32 bContact = ((Frame.Contact.Mask & (1u << FootIndex)) != 0u) ? TRUE : FALSE;
				const ImU32 Color = (bContact != FALSE) ? IM_COL32(80, 230, 120, 255)
					: IM_COL32(220, 90, 90, 255);
				const ImVec2 ScreenPoint(ImageMin.x + Point.x, ImageMin.y + Point.y);
				DrawList->AddCircleFilled(ScreenPoint, 7.0f, Color);
				DrawList->AddCircle(ScreenPoint, 10.0f, IM_COL32(20, 20, 20, 220), 0, 2.0f);
				DrawList->AddText(ImVec2(ScreenPoint.x + 10.0f, ScreenPoint.y - 8.0f), Color
					, ((FootIndex == 0) ? "L" : "R"));
			}
			DrawList->PopClipRect();
		}
	}

	void FMotionDatabaseEditorPanel::DrawDiagnostics(FMotionDatabaseDocument& InDocument)
	{
		if (InDocument.LastError.Length() > 0u)
		{
			ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s", *InDocument.LastError);
		}
		const TArray<FEditorDiagnostic>& Items = InDocument.Diagnostics.GetItems();
		if (Items.Num() <= 0)
		{
			ImGui::TextDisabled("No problems detected.");
			return;
		}
		for (INT32 DiagnosticIndex = 0; DiagnosticIndex < Items.Num(); DiagnosticIndex++)
		{
			const FEditorDiagnostic& Diagnostic = Items[DiagnosticIndex];
			ImGui::PushStyleColor(ImGuiCol_Text, DiagnosticColor(Diagnostic.Severity));
			ImGui::TextWrapped("%s", *Diagnostic.Message);
			ImGui::PopStyleColor();
			if (Diagnostic.ObjectId.Length() > 0u)
			{
				ImGui::SameLine();
				ImGui::TextDisabled("(%s)", *Diagnostic.ObjectId);
			}
		}
	}

	void FMotionDatabaseEditorPanel::DrawSource(FMotionDatabaseDocument& InDocument)
	{
		if ((m_SourceDocument != &InDocument)
			|| (m_SourceRevision != InDocument.GetDraftRevision()))
		{
			m_SourceBuffer.SetText(InDocument.DraftJson);
			m_SourceDocument = &InDocument;
			m_SourceRevision = InDocument.GetDraftRevision();
		}
		if (ImGui::Button("Apply Text"))
		{
			const EString Text = m_SourceBuffer.ToString();
			RunMutation(InDocument, [this, &InDocument, Text](EString& OutError) -> BOOL32
			{
				return InDocument.CommitSourceText(Text, OutError);
			}, EString("Motion database source applied."));
			if (InDocument.LastError.Length() <= 0u)
			{
				m_SourceBuffer.SetText(InDocument.DraftJson);
				m_SourceRevision = InDocument.GetDraftRevision();
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("Revert Text"))
		{
			m_SourceBuffer.SetText(InDocument.DraftJson);
		}
		ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.75f, 0.75f, 0.75f, 1.0f));
		m_SourceBuffer.InputTextMultiline("##motion_database_source", ImVec2(-FLT_MIN, -FLT_MIN)
			, ImGuiInputTextFlags_AllowTabInput);
		ImGui::PopStyleColor();
	}

	void FMotionDatabaseEditorPanel::RefreshBuffers(FMotionDatabaseDocument& InDocument)
	{
		const EAnimMotionDatabase* Database = InDocument.GetDraftDatabase();
		m_NameBuffer.SetText(Database ? Database->Name : EString());
		m_SkeletonBuffer.SetText(Database ? Database->SkeletonName : EString());
		m_RootBoneBuffer.SetText(Database ? Database->RootBone : EString());
		m_PelvisBoneBuffer.SetText(Database ? Database->PelvisBone : EString());
		m_TurnBoneBuffer.SetText(Database ? Database->TurnBone : EString());
		for (INT32 Index = 0; Index < 2; Index++)
		{
			const EString FootBone = ((Database) && (Index < Database->FootBones.Num()))
				? Database->FootBones[Index] : EString();
			const EString LockBone = ((Database) && (Index < Database->FootLockBones.Num()))
				? Database->FootLockBones[Index] : EString();
			m_FootBoneBuffers[Index].SetText(FootBone);
			m_FootLockBoneBuffers[Index].SetText(LockBone);
		}
		m_BufferSource = InDocument.AssetPath;
		m_BufferRevision = InDocument.GetDraftRevision();
	}

	void FMotionDatabaseEditorPanel::RunMutation(FMotionDatabaseDocument& InDocument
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
			m_bDraftChangedThisFrame = TRUE;
			m_SourceDocument = nullptr;
			ClearAnalysis();
		}
		else
		{
			InDocument.Commands.CancelTransaction();
			InDocument.LastError = Error;
			m_StatusMessage = Error;
			m_bStatusSucceeded = FALSE;
		}
	}

	void FMotionDatabaseEditorPanel::RestoreSnapshot(FMotionDatabaseDocument& InDocument
		, const FEditorSnapshot& InSnapshot)
	{
		InDocument.RestoreSnapshot(InSnapshot);
		InDocument.RefreshDerived();
		m_BufferSource = EString();
		m_SourceDocument = nullptr;
		ClearAnalysis();
	}

	void FMotionDatabaseEditorPanel::RunBake(FMotionDatabaseDocument& InDocument)
	{
		ClearAnalysis();
		EAnimMotionDatabase* Database = InDocument.GetDraftDatabase();
		if (!Database)
		{
			m_BakeError = EString("Recipe is invalid.");
			return;
		}
		const ESkeletonAsset* SkeletonAsset = nullptr;
		if ((!ESkeletonAssetManager::GetManagerSingleton()->LoadSkeletonAsset(
			EString(EBaseSettings::ENGINE_SKELETON_PATH), Database->SkeletonName, SkeletonAsset, TRUE))
			|| (!SkeletonAsset) || (!SkeletonAsset->GetStoragedResource()))
		{
			m_BakeError = EString("Could not load skeleton: ") + Database->SkeletonName;
			return;
		}
		TArray<const ESkeletonAnimation*> Animations;
		TArray<const ESkeletonAnimationAsset*> AnimationAssets;
		for (INT32 ClipIndex = 0; ClipIndex < Database->Clips.Num(); ClipIndex++)
		{
			const FMotionDatabaseClip& Clip = Database->Clips[ClipIndex];
			const ESkeletonAnimationAsset* AnimationAsset = nullptr;
			if ((!EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
				EString(EBaseSettings::ENGINE_ANIMATION_PATH), Clip.AnimationAssetName
				, AnimationAsset, TRUE)) || (!AnimationAsset) || (!AnimationAsset->GetStoragedResource()))
			{
				m_BakeError = EString("Could not load animation asset: ") + Clip.AnimationAssetName;
				return;
			}
			Animations.Add(AnimationAsset->GetStoragedResource());
			AnimationAssets.Add(AnimationAsset);
		}
		TSharedPtr<const FMotionDatabaseBakedData> SharedBakedData;
		BOOL32 bBakedNow = FALSE;
		FLOAT BakeMilliseconds = 0.0f;
		if ((!InDocument.AcquireBakedData(*SkeletonAsset->GetStoragedResource(), Animations
				, SharedBakedData, bBakedNow, BakeMilliseconds, m_BakeError)) || (!SharedBakedData))
		{
			return;
		}
		m_BakedData = *SharedBakedData;
		m_BakedSkeletonAsset = SkeletonAsset;
		m_BakedAnimationAssets = AnimationAssets;
		m_BakedAnimations = Animations;
		m_bBaked = TRUE;
		m_SelectedFrameIndex = ((m_BakedData.Frames.Num() > 0) ? 0 : -1);
		TArray<UINT8> PayloadBytes;
		EString PayloadError;
		if (SerializeMotionDatabaseBakedPayload(m_BakedData, *Database
			, *SkeletonAsset->GetStoragedResource(), Animations, PayloadBytes, PayloadError)
			&& InDocument.SetBakedPayload(PayloadBytes, PayloadError))
		{
			m_PayloadStatusMessage = EString((bBakedNow != FALSE) ? "Baked draft" : "Shared cache")
				+ EString(": ") + ToString(PayloadBytes.Num()) + EString(" bytes | ")
				+ InDocument.GetLastBakeStatusText();
		}
		else
		{
			m_PayloadStatusMessage = EString("Draft payload not generated: ") + PayloadError;
			m_BakeError = m_PayloadStatusMessage;
		}
	}

	void FMotionDatabaseEditorPanel::RunSearch(FMotionDatabaseDocument& InDocument)
	{
		m_SearchError = EString();
		m_bSearchValid = FALSE;
		EAnimMotionDatabase* Database = InDocument.GetDraftDatabase();
		if ((m_bBaked == FALSE) || (!Database) || (m_BakedData.Frames.Num() <= 0))
		{
			m_SearchError = EString("Bake the recipe before running a search.");
			return;
		}
		if ((m_SearchCurrentClipIndex < -1) || (m_SearchCurrentClipIndex >= Database->Clips.Num()))
		{
			m_SearchCurrentClipIndex = -1;
		}
		FAnimTrajectory Trajectory;
		Trajectory.Version = 1u;
		Trajectory.DesiredVelocity = Vector3(m_SearchVelocityX, 0.0f, m_SearchVelocityZ);
		Trajectory.DesiredYawRate = m_SearchYawRate;
		for (INT32 OffsetIndex = 0; OffsetIndex < Database->TrajectoryOffsets.Num(); OffsetIndex++)
		{
			const FLOAT Offset = Database->TrajectoryOffsets[OffsetIndex];
			FAnimTrajectorySample Sample;
			Sample.Time = Offset;
			Sample.Position = Vector3(m_SearchVelocityX * Offset, 0.0f, m_SearchVelocityZ * Offset);
			Sample.Velocity = Trajectory.DesiredVelocity;
			Trajectory.Samples.Add(Sample);
		}
		TArray<Vector3> FootPositions;
		TArray<Vector3> FootVelocities;
		FootPositions.SetNum(2);
		FootVelocities.SetNum(2);
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			FootPositions[FootIndex] = m_SearchFootPosition[FootIndex];
			FootVelocities[FootIndex] = m_SearchFootVelocity[FootIndex];
		}
		FMotionSearchQuery Query;
		FAnimMotionDatabaseSearch::BuildQuery(Trajectory, FootPositions, FootVelocities, Query
			, Database->GroundAxisX, Database->GroundAxisY, &m_BakedData);
		Query.CurrentClipIndex = m_SearchCurrentClipIndex;
		Query.CurrentTime = m_SearchCurrentTime;
		Query.CurrentClipSpeed = m_SearchCurrentClipSpeed;
		Query.DesiredSpeed = EMath::Sqrt(Trajectory.DesiredVelocity.x * Trajectory.DesiredVelocity.x
			+ Trajectory.DesiredVelocity.y * Trajectory.DesiredVelocity.y
			+ Trajectory.DesiredVelocity.z * Trajectory.DesiredVelocity.z);
		m_PreviewRawFeatures = Query.Features;
		if ((m_BakedData.bFeaturesNormalized != FALSE)
			&& (m_BakedData.FeatureMean.Num() == m_BakedData.FeatureNum)
			&& (m_BakedData.FeatureInvStdDev.Num() == m_BakedData.FeatureNum)
			&& (m_PreviewRawFeatures.Num() == m_BakedData.FeatureNum))
		{
			for (INT32 FeatureIndex = 0; FeatureIndex < m_BakedData.FeatureNum; FeatureIndex++)
			{
				const FLOAT InvStdDev = m_BakedData.FeatureInvStdDev[FeatureIndex];
				m_PreviewRawFeatures[FeatureIndex] = ((EMath::Abs(InvStdDev) > 1.0e-9f)
					? (m_PreviewRawFeatures[FeatureIndex] / InvStdDev) : 0.0f)
					+ m_BakedData.FeatureMean[FeatureIndex];
			}
		}
		FMotionMatchingIntent Intent;
		Intent.bCrouched = m_bSearchCrouched;
		Intent.GroundState = ((m_bSearchGrounded != FALSE)
			? EMotionMatchingGroundState::Grounded : EMotionMatchingGroundState::InAir);
		Intent.bJumpPressed = m_bSearchJumpPressed;
		Intent.bLanded = m_bSearchLanded;
		Query.bFilterStance = ((Intent.GroundState == EMotionMatchingGroundState::Grounded)
			&& (Intent.bLanded == FALSE)) ? TRUE : FALSE;
		Query.DesiredStance = ((Intent.bCrouched != FALSE)
			? EMotionDatabaseStance::Crouching : EMotionDatabaseStance::Standing);
		m_SearchResolvedRoleMask = ((m_bSearchAutoRole != FALSE)
			? FAnimMotionDatabaseSearch::ResolveRoleMask(m_BakedData, *Database, Query
				, m_SearchCurrentClipIndex, &Intent)
			: m_SearchRoleMask);
		Query.RoleMask = m_SearchResolvedRoleMask;
		m_PreviewQuery = Query;
		m_bPreviewQueryDirty = FALSE;
		m_SearchResult = FAnimMotionDatabaseSearch::FindBest(m_BakedData, *Database, Query);
		m_bSearchValid = m_SearchResult.bFound;
		if (m_bSearchValid == FALSE)
		{
			m_SearchError = EString("Search returned no candidate.");
		}
		else
		{
			SelectFrame(m_SearchResult.FrameIndex);
		}
	}

	void FMotionDatabaseEditorPanel::ClearAnalysis()
	{
		m_BakedData = FMotionDatabaseBakedData();
		m_bBaked = FALSE;
		m_BakeError = EString();
		m_BakedSkeletonAsset = nullptr;
		m_BakedAnimationAssets.Empty();
		m_BakedAnimations.Empty();
		m_SearchResult = FMotionSearchResult();
		m_bSearchValid = FALSE;
		m_SearchError = EString();
		m_PreviewView.GetScene().SetAnimationAsset(nullptr, -1);
		m_PreviewView.GetScene().ClearPreview();
		m_PreviewView.SetExplicitAssets(nullptr, nullptr);
		m_PreviewView.Invalidate();
		m_BoundAnimationAsset = nullptr;
		m_BoundClipIndex = -1;
		m_SelectedFrameIndex = -1;
		m_PreviewError = EString();
		m_PreviewTransport = FTransportState();
		m_PreviewTransport.bPlaying = FALSE;
		m_bPreviewSeekPending = FALSE;
		m_PreviewBoundDatabaseClipIndex = -1;
		m_PreviewRootBoneIndex = -1;
		m_PreviewQuery = FMotionSearchQuery();
		m_bPreviewQueryDirty = FALSE;
	}

}

#endif
