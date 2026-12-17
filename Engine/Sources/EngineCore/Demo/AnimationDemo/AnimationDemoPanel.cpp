#include "AnimationDemoPanel.h"

#if ENGINE_EDITOR_ONLY

#include "AnimationDemoComponent.h"
#include "AnimationDemoDirectorComponent.h"
#include "AnimationDemoProbeSetup.h"

#include <Animation/Runtime/AnimInstance.h>
#include <Animation/Graph/AnimationGraph.h>
#include <Animation/MotionMatching/MotionDatabase.h>
#include <AnimationAsset/AnimationAsset.h>
#include <SkeletonAsset/SkeletonAsset.h>
#include <Animation/Graph/AnimationStateMachine.h>
#include <PigeonBase/Object/Actor.h>
#include <PigeonBase/Object/Component/Primitive/SkeletalMeshComponent.h>
#include <PigeonBase/Object/World/World.h>
#include <PigeonBase/Object/World/WorldManager.h>

#include <Development/EditorLogManager.h>
#include <Development/Profiler.h>
#include <Editor/Customization/EditorCustomization.h>
#include <Editor/Manager/EditorWindowRegistry.h>
#include <imgui.h>

namespace PigeonEngine
{
	namespace AnimationDemo
	{
		namespace
		{
			PWorld* GetReviewedWorld()
			{
				EWorldManager* Manager = EWorldManager::GetManagerSingleton();
				return (Manager ? Manager->GetWorld() : nullptr);
			}

			FLOAT GetReviewClipLengthSeconds(const PSkeletalMeshComponent* InComponent)
			{
				if (!InComponent)
				{
					return 0.0f;
				}
				const EAnimInstance* Instance = InComponent->GetAnimInstance();
				const ESkeletonAnimationClip* Clip = (Instance ? Instance->GetCurrentClip() : nullptr);
				if ((!Clip) || (Clip->Duration <= 0.0f))
				{
					return 0.0f;
				}
				const FLOAT TicksPerSecond = ((Clip->TicksPerSecond > 1.0e-3f) ? Clip->TicksPerSecond : 30.0f);
				return Clip->Duration / TicksPerSecond;
			}

			void DrawClipRow(PAnimationDemoComponent& InComponent, const CHAR* InLabel, const EString& InClip, INT32 InIndex)
			{
				ImGui::Text("%s: %s", InLabel, (InClip.Length() > 0u) ? *InClip : "(empty)");
				ImGui::SameLine();
				const EString ButtonLabel = EString(PE_TEXT("Play##")) + ToString(InIndex);
				if (ImGui::Button(*ButtonLabel))
				{
					InComponent.SelectClip(InIndex);
				}
			}

			void DrawClipSwitch(PAnimationDemoComponent& InComponent)
			{
				DrawClipRow(InComponent, "A", InComponent.GetClipA(), 0);
				DrawClipRow(InComponent, "B", InComponent.GetClipB(), 1);
				DrawClipRow(InComponent, "C", InComponent.GetClipC(), 2);
				FLOAT Blend = InComponent.GetBlendSeconds();
				if (ImGui::DragFloat("Crossfade seconds", &Blend, 0.01f, 0.0f, 2.0f, "%.2f"))
				{
					InComponent.SetBlendSeconds(Blend);
				}
				if (ImGui::Button("Switch A/B##clip"))
				{
					InComponent.TriggerAction();
				}
				if (PSkeletalMeshComponent* Mesh = InComponent.GetSkeletalMeshComponent())
				{
					bool bInertialize = (Mesh->IsBaseClipInertializationEnabled() != FALSE);
					if (ImGui::Checkbox("Inertialize base transitions", &bInertialize))
					{
						Mesh->SetBaseClipInertializationEnabled(bInertialize ? TRUE : FALSE);
					}
					EAnimInstance* Instance = Mesh->GetAnimInstance();
					if (Instance)
					{
						ImGui::SameLine();
						ImGui::TextDisabled("base: %s  alpha %.2f"
							, Instance->IsBaseClipInertializing() ? "inertial" : "linear"
							, Instance->GetBaseClipInertializationAlpha());
					}
				}
			}

			void DrawLocomotion(PAnimationDemoComponent& InComponent)
			{
				FLOAT Speed = InComponent.GetPrimary() * 3.0f;
				if (ImGui::SliderFloat("Speed", &Speed, 0.0f, 3.0f, "%.2f"))
				{
					InComponent.SetPrimary(Speed / 3.0f);
				}
				ImGui::Text("Clips: %s / %s / %s",
					*InComponent.GetClipA(), *InComponent.GetClipB(), *InComponent.GetClipC());
				ImGui::TextDisabled("Set ClipA/B/C to idle/walk/run once those clips are in the animation asset.");
				if (ImGui::Button("Toggle move##loco"))
				{
					InComponent.TriggerAction();
				}
			}

			void DrawStateMachine(PAnimationDemoComponent& InComponent)
			{
				PSkeletalMeshComponent* Mesh = InComponent.GetSkeletalMeshComponent();
				EAnimInstance* Instance = (Mesh ? Mesh->GetAnimInstance() : nullptr);
				if ((!Instance) || (!Instance->HasAnimationParameter(EString(PE_TEXT("Speed")))))
				{
					ImGui::TextDisabled("State machine is not bound.");
					return;
				}
				FLOAT Speed = Instance->GetFloat(EString(PE_TEXT("Speed")));
				if (ImGui::SliderFloat("Speed", &Speed, 0.0f, 2.0f, "%.2f"))
				{
					InComponent.SetFloatParam(EString(PE_TEXT("Speed")), Speed);
				}
				if (ImGui::Button("Trigger Hit"))
				{
					if (Instance->HasAnimationParameter(EString(PE_TEXT("Hit"))) != FALSE)
					{
						InComponent.TriggerParam(EString(PE_TEXT("Hit")));
					}
				}
				if (Instance->GetGraphStateMachineInstance())
				{
					ImGui::Text("Current state index: %d", Instance->GetGraphStateMachineInstance()->GetCurrentStateIndex());
				}
				else
				{
					ImGui::TextDisabled("State machine is not bound.");
				}
			}

			void DrawBlendSpace(PAnimationDemoComponent& InComponent)
			{
				PSkeletalMeshComponent* Mesh = InComponent.GetSkeletalMeshComponent();
				FLOAT X = (Mesh ? Mesh->GetBlendSpacePositionX() : 0.0f);
				FLOAT Y = (Mesh ? Mesh->GetBlendSpacePositionY() : 0.0f);
				const EAnimBlendSpace* BlendSpace = (Mesh ? Mesh->GetBlendSpace() : nullptr);
				const FLOAT MinX = (BlendSpace ? BlendSpace->MinX : -1.0f);
				const FLOAT MaxX = (BlendSpace ? BlendSpace->MaxX : 1.0f);
				const FLOAT MinY = (BlendSpace ? BlendSpace->MinY : -1.0f);
				const FLOAT MaxY = (BlendSpace ? BlendSpace->MaxY : 1.0f);
				if (ImGui::SliderFloat("Hit X", &X, MinX, MaxX, "%.2f"))
				{
					InComponent.SetBlendPosition(X, Y);
				}
				if (ImGui::SliderFloat("Hit Y", &Y, MinY, MaxY, "%.2f"))
				{
					InComponent.SetBlendPosition(X, Y);
				}
				const FLOAT CenterX = (BlendSpace ? BlendSpace->ClampAxisX(0.0f) : 0.0f);
				const FLOAT CenterY = (BlendSpace ? BlendSpace->ClampAxisY(0.0f) : 0.0f);
				if (ImGui::Button("Center##blend"))
				{
					InComponent.SetBlendPosition(CenterX, CenterY);
				}
				if (Mesh)
				{
					const EAnimInstance* Instance = Mesh->GetAnimInstance();
					const ESkeletonAnimationClip* Dominant = (Instance ? Instance->GetCurrentClip() : nullptr);
					ImGui::Text("Dominant clip: %s", (Dominant ? *Dominant->ClipName : "(none)"));
				}
			}

			void DrawAnimGraph(PAnimationDemoComponent& InComponent)
			{
				PSkeletalMeshComponent* Mesh = InComponent.GetSkeletalMeshComponent();
				EAnimInstance* Instance = (Mesh ? Mesh->GetAnimInstance() : nullptr);
				if ((!Instance) || (!Instance->HasAnimationParameter(EString(PE_TEXT("HitWeight")))))
				{
					ImGui::TextDisabled("Anim graph is not bound.");
					return;
				}
				FLOAT HitWeight = Instance->GetFloat(EString(PE_TEXT("HitWeight")));
				if (ImGui::SliderFloat("HitWeight", &HitWeight, 0.0f, 1.0f, "%.2f"))
				{
					InComponent.SetFloatParam(EString(PE_TEXT("HitWeight")), HitWeight);
				}
				FLOAT HitX = Instance->GetFloat(EString(PE_TEXT("HitX")));
				if (ImGui::SliderFloat("HitX", &HitX, -1.0f, 1.0f, "%.2f"))
				{
					InComponent.SetFloatParam(EString(PE_TEXT("HitX")), HitX);
				}
				FLOAT HitY = Instance->GetFloat(EString(PE_TEXT("HitY")));
				if (ImGui::SliderFloat("HitY", &HitY, -1.0f, 1.0f, "%.2f"))
				{
					InComponent.SetFloatParam(EString(PE_TEXT("HitY")), HitY);
				}
				FLOAT AimYaw = Instance->GetFloat(EString(PE_TEXT("AimYaw")));
				if (ImGui::SliderFloat("AimYaw", &AimYaw, -90.0f, 90.0f, "%.1f"))
				{
					InComponent.SetFloatParam(EString(PE_TEXT("AimYaw")), AimYaw);
				}
				FLOAT AimPitch = Instance->GetFloat(EString(PE_TEXT("AimPitch")));
				if (ImGui::SliderFloat("AimPitch", &AimPitch, -60.0f, 60.0f, "%.1f"))
				{
					InComponent.SetFloatParam(EString(PE_TEXT("AimPitch")), AimPitch);
				}
				ImGui::Text("Curve-driven CurveYaw: %.1f", Instance->GetFloat(EString(PE_TEXT("CurveYaw"))));
				ImGui::TextDisabled("CurveYaw follows the authored Breath curve from the evaluated pose.");
			}

			void DrawMontage(PAnimationDemoComponent& InComponent)
			{
				TArray<EString> Sections;
				InComponent.GetMontageSectionNames(Sections);
				if (Sections.Num() <= 0)
				{
					ImGui::TextDisabled("Montage sections are not loaded yet.");
				}
				else
				{
					for (INT32 SectionIndex = 0; SectionIndex < Sections.Num(); SectionIndex++)
					{
						if (SectionIndex > 0)
						{
							ImGui::SameLine();
						}
						const EString ButtonLabel = Sections[SectionIndex]
							+ EString(PE_TEXT("##montage_section_")) + ToString(SectionIndex);
						if (ImGui::Button(*ButtonLabel))
						{
							InComponent.PlayMontageSection(Sections[SectionIndex]);
						}
					}
				}
				if (ImGui::Button("Stop montage"))
				{
					InComponent.StopMontage();
				}
				if (PSkeletalMeshComponent* Mesh = InComponent.GetSkeletalMeshComponent())
				{
					if (InComponent.GetCurveName().Length() > 0u)
					{
						ImGui::Text("Curve %s: %.2f", *InComponent.GetCurveName()
							, Mesh->GetAnimationCurveValue(InComponent.GetCurveName()));
					}
				}
				if (InComponent.GetLastNotifyName().Length() > 0u)
				{
					static const CHAR* PhaseNames[] = { "Instant", "StateBegin", "StateTick", "StateEnd" };
					const INT32 PhaseIndex = EMath::Clamp(InComponent.GetLastNotifyPhase(), 0, 3);
					ImGui::Text("Last event: %s  [%s] @ %.3fs"
						, *InComponent.GetLastNotifyName(), PhaseNames[PhaseIndex], InComponent.GetLastNotifyTime());
				}
				else
				{
					ImGui::TextDisabled("No animation event received yet.");
				}
				ImGui::TextDisabled("Notify events are also written to the Output Log.");
				ImGui::TextDisabled("The configured curve is sampled from the evaluated pose.");
			}

			void DrawLayers(PAnimationDemoComponent& InComponent)
			{
				PSkeletalMeshComponent* Mesh = InComponent.GetSkeletalMeshComponent();
				FLOAT LayerWeight = InComponent.GetLayerWeight();
				if (ImGui::SliderFloat("Layer weight", &LayerWeight, 0.0f, 1.0f, "%.2f"))
				{
					InComponent.SetLayerWeight(LayerWeight);
				}
				FLOAT AdditiveWeight = InComponent.GetAdditiveWeight();
				if (ImGui::SliderFloat("Additive weight", &AdditiveWeight, 0.0f, 1.0f, "%.2f"))
				{
					InComponent.SetAdditiveWeight(AdditiveWeight);
				}
				if (Mesh)
				{
					BOOL32 bAim = Mesh->IsAimOffsetEnabled();
					if (ImGui::Checkbox("Aim offset", &bAim))
					{
						Mesh->SetAimOffsetEnabled(bAim);
					}
					FLOAT Yaw = Mesh->GetAimOffsetYaw();
					FLOAT Pitch = Mesh->GetAimOffsetPitch();
					if (ImGui::SliderFloat("Aim yaw", &Yaw, -90.0f, 90.0f, "%.1f"))
					{
						InComponent.SetAimAngles(Yaw, Pitch);
					}
					if (ImGui::SliderFloat("Aim pitch", &Pitch, -60.0f, 60.0f, "%.1f"))
					{
						InComponent.SetAimAngles(Yaw, Pitch);
					}
				}
				ImGui::TextDisabled("Layer: %s  Additive: %s - %s",
					*InComponent.GetLayerClip(), *InComponent.GetAdditiveClip(), *InComponent.GetAdditiveReference());
			}

			void DrawIK(PAnimationDemoComponent& InComponent)
			{
				PSkeletalMeshComponent* Mesh = InComponent.GetSkeletalMeshComponent();
				if (!Mesh)
				{
					return;
				}
				BOOL32 bEnabled = Mesh->IsTwoBoneIKEnabled();
				if (ImGui::Checkbox("Enabled", &bEnabled))
				{
					Mesh->SetTwoBoneIKEnabled(bEnabled);
				}
				FLOAT Weight = Mesh->GetTwoBoneIKWeight();
				if (ImGui::SliderFloat("Weight", &Weight, 0.0f, 1.0f, "%.2f"))
				{
					Mesh->SetTwoBoneIKWeight(Weight);
				}
				Vector3 Offset = InComponent.GetIKTargetOffset();
				BOOL32 bChanged = FALSE;
				bChanged = (ImGui::SliderFloat("Target X", &Offset.x, -80.0f, 80.0f, "%.1f") != FALSE) || bChanged;
				bChanged = (ImGui::SliderFloat("Target Y", &Offset.y, -40.0f, 120.0f, "%.1f") != FALSE) || bChanged;
				bChanged = (ImGui::SliderFloat("Target Z", &Offset.z, -80.0f, 120.0f, "%.1f") != FALSE) || bChanged;
				if (bChanged)
				{
					InComponent.SetIKTargetOffset(Offset);
				}
				ImGui::TextDisabled("%s -> %s -> %s", *InComponent.GetIKUpperBone()
					, *InComponent.GetIKLowerBone(), *InComponent.GetIKEndBone());
			}

			void DrawMovingGraph(PAnimationDemoComponent& InComponent)
			{
				ImGui::Text("Speed: %.2f units/s  |  %s", InComponent.GetMovementSpeed()
					, (InComponent.IsInputFocused() != FALSE) ? "arrows active" : "select this probe (0) to drive");
				if (PSkeletalMeshComponent* Mesh = InComponent.GetSkeletalMeshComponent())
				{
					if (EAnimInstance* Instance = Mesh->GetAnimInstance())
					{
						if (Instance->HasAnimationParameter(EString(PE_TEXT("Moving"))) != FALSE)
						{
							ImGui::Text("Graph: Moving %.2f  Right %.2f  Forward %.2f"
								, Instance->GetFloat(EString(PE_TEXT("Moving")))
								, Instance->GetFloat(EString(PE_TEXT("Right")))
								, Instance->GetFloat(EString(PE_TEXT("Forward"))));
						}
						else if (InComponent.IsMotionMatchingEnabled() != FALSE)
						{
							ImGui::TextDisabled("Graph: Motion Matching query input");
						}
					}
				}
				FLOAT Walk = InComponent.GetWalkSpeed();
				if (ImGui::SliderFloat("Walk speed", &Walk, 10.0f, 1200.0f, "%.0f"))
				{
					InComponent.SetWalkSpeed(Walk);
				}
				FLOAT Run = InComponent.GetRunSpeed();
				if (ImGui::SliderFloat("Run speed", &Run, 20.0f, 1200.0f, "%.0f"))
				{
					InComponent.SetRunSpeed(Run);
				}
				FLOAT Sprint = InComponent.GetSprintSpeed();
				if (ImGui::SliderFloat("Sprint speed", &Sprint, 0.0f, 1500.0f, "%.0f"))
				{
					InComponent.SetSprintSpeed(Sprint);
				}
				FLOAT LadderWalk = InComponent.GetLadderWalkSpeed();
				if (ImGui::SliderFloat("Ladder walk speed", &LadderWalk, 0.0f, 1200.0f, "%.0f"))
				{
					InComponent.SetLadderWalkSpeed(LadderWalk);
				}
				FLOAT LadderRun = InComponent.GetLadderRunSpeed();
				if (ImGui::SliderFloat("Ladder run speed", &LadderRun, 0.0f, 1200.0f, "%.0f"))
				{
					InComponent.SetLadderRunSpeed(LadderRun);
				}
				FLOAT Turn = InComponent.GetTurnRateDegrees();
				if (ImGui::SliderFloat("Turn rate", &Turn, 10.0f, 360.0f, "%.0f"))
				{
					InComponent.SetTurnRateDegrees(Turn);
				}
				BOOL32 bRun = InComponent.IsRunToggled();
				if (ImGui::Checkbox("Run", &bRun))
				{
					InComponent.SetRunToggled(bRun);
				}
				BOOL32 bAutoForward = InComponent.IsAutoMoveForward();
				if (ImGui::Checkbox("Auto move forward", &bAutoForward))
				{
					InComponent.SetAutoMoveForward(bAutoForward);
				}
				BOOL32 bTurnStopExercise = InComponent.IsTurnStopExercise();
				if (ImGui::Checkbox("Turn/stop exercise", &bTurnStopExercise))
				{
					InComponent.SetTurnStopExercise(bTurnStopExercise);
				}
				BOOL32 bSpeedLadder = InComponent.IsSpeedLadderExercise();
				if (ImGui::Checkbox("Speed transition exercise", &bSpeedLadder))
				{
					InComponent.SetSpeedLadderExercise(bSpeedLadder);
				}
				BOOL32 bFollow = InComponent.IsFollowCamera();
				if (ImGui::Checkbox("Follow camera", &bFollow))
				{
					InComponent.SetFollowCamera(bFollow);
				}
				BOOL32 bMotionMatching = InComponent.IsMotionMatchingEnabled();
				if (InComponent.HasMotionMatchingGraph() != FALSE)
				{
					if (ImGui::Checkbox("Motion Matching", &bMotionMatching))
					{
						InComponent.SetMotionMatchingEnabled(bMotionMatching);
					}
				}
				if (bMotionMatching != FALSE)
				{
					ImGui::SeparatorText("Motion Matching");
					PSkeletalMeshComponent* Mesh = InComponent.GetSkeletalMeshComponent();
					EAnimInstance* Instance = (Mesh ? Mesh->GetAnimInstance() : nullptr);
					FMotionMatchingDebugSnapshot Snapshot;
					if ((!Instance) || (!(Instance->GetMotionMatchingDebugSnapshot(Snapshot))))
					{
						ImGui::TextDisabled("MotionMatching node not active.");
					}
					else
					{
						if (Snapshot.bValid == FALSE)
						{
							ImGui::TextDisabled("MotionMatching node present, no clip selected yet.");
						}
						else
						{
							ImGui::Text("Clip: %s  selected frame %d  %.2f / %.2fs"
								, *Snapshot.CurrentClipName, Snapshot.CurrentFrameIndex
								, Snapshot.CurrentTimeSeconds, Snapshot.CurrentClipDurationSeconds);
						}
						ImGui::Text("Database: %d clips / %d frames  |  search interval %.2fs  next in %.2fs"
							, Snapshot.DatabaseClipNum, Snapshot.DatabaseFrameNum
							, Snapshot.SearchInterval, Snapshot.TimeToNextSearchSeconds);
						ImGui::Text("Last search #%u: %.3f ms", Snapshot.SearchSerial, Snapshot.SearchMilliseconds);
						ImGui::Text("Trajectory: vel %.1f / %.1f  yaw rate %.2f rad/s", Snapshot.DesiredVelocityX
							, Snapshot.DesiredVelocityY, Snapshot.DesiredYawRate);
						if (Snapshot.bSwitchSuppressed != FALSE)
						{
							ImGui::TextDisabled("Clip switch suppressed by hysteresis: current best %.3f"
								, Snapshot.CurrentClipBestCost);
						}
						if (Snapshot.bFrameSeeked != FALSE)
						{
							ImGui::Text("Same-clip seek: +%.3fs  (total %d)"
								, Snapshot.FrameSeekAheadSeconds, Snapshot.SameClipSeekCount);
						}
						else if (Snapshot.SameClipSeekCount > 0)
						{
							ImGui::TextDisabled("Same-clip seeks: %d", Snapshot.SameClipSeekCount);
						}
						if (Snapshot.bSearchResultValid != FALSE)
						{
							ImGui::Text("Best: %s frame %d @ %.2fs"
								, *Snapshot.ResultClipName, Snapshot.ResultFrameIndex, Snapshot.ResultFrameTime);
							ImGui::TextWrapped("Cost: %.3f  root %.3f  trajectory %.3f  foot %.3f  turn %.3f  entry %.3f  continuity %.3f"
								, Snapshot.Cost, Snapshot.RootCost, Snapshot.TrajectoryCost
								, Snapshot.FootCost, Snapshot.TurnRateCost, Snapshot.EntryCost
								, Snapshot.ContinuityCost);
							ImGui::TextDisabled("  foot position %.3f  velocity %.3f  contact %.3f"
								, Snapshot.FootPositionCost, Snapshot.FootVelocityCost, Snapshot.ContactCost);
							if (Snapshot.bCommittedOneShot != FALSE)
							{
								ImGui::Text("One-shot: %s / %s  (speed %.1f -> %.1f)"
									, GetMotionDatabaseClipRoleName(Snapshot.CommittedRole)
									, *Snapshot.CommittedClipName, Snapshot.CurrentClipSpeed, Snapshot.DesiredSpeed);
							}
							if (Snapshot.bRoleFallback != FALSE)
							{
								ImGui::TextDisabled("Role filter had no candidate; searched all roles.");
							}
						}
						else
						{
							ImGui::TextDisabled("Search has not produced a result yet.");
						}
						{
							const char* LeftState = ((Snapshot.CurrentFootContactMask & 1u) != 0u) ? "contact" : "swing";
							const char* RightState = ((Snapshot.CurrentFootContactMask & 2u) != 0u) ? "contact" : "swing";
							ImGui::TextWrapped("Feet: L %s %.2fs  R %s %.2fs  |  slide L %.1f R %.1f cm/s"
								, LeftState, Snapshot.CurrentFootContactSeconds[0]
								, RightState, Snapshot.CurrentFootContactSeconds[1]
								, Snapshot.LeftFootSlideSpeed, Snapshot.RightFootSlideSpeed);
						}
						if (Snapshot.bFootLockEnabled != FALSE)
						{
							ImGui::TextWrapped("Foot lock: weight %.2f  applied L %.2f (err %.1f) / R %.2f (err %.1f)"
								, Snapshot.FootLockWeightSetting
								, Snapshot.FootLockWeight[0], Snapshot.FootLockTargetError[0]
								, Snapshot.FootLockWeight[1], Snapshot.FootLockTargetError[1]);
							FLOAT LockWeight = Snapshot.FootLockWeightSetting;
							if (ImGui::SliderFloat("Foot lock weight##mmfl", &LockWeight, 0.0f, 1.0f))
							{
								Instance->SetMotionMatchingFootLockWeight(LockWeight);
							}
							if (Snapshot.bFootLockOverridden != FALSE)
							{
								ImGui::SameLine();
								if (ImGui::Button("Reset foot lock"))
								{
									Instance->ClearMotionMatchingFootLockWeight();
								}
							}
						}
						else
						{
							ImGui::TextDisabled("Foot lock disabled by recipe.");
						}
						if (Snapshot.bInertializationEnabled != FALSE)
						{
							ImGui::Text("Inertialization: %s  alpha %.2f"
								, (Snapshot.bInertializationActive != FALSE) ? "active" : "idle"
								, Snapshot.InertializationAlpha);
						}
						if (Snapshot.bFootPlacementEnabled != FALSE)
						{
							const FLOAT LeftGround = ((Snapshot.FootGround[0].bValid != FALSE)
								? Vector3::Dot(Snapshot.FootGround[0].Position, Snapshot.DatabaseFootContactUpAxis) : 0.0f);
							const FLOAT RightGround = ((Snapshot.FootGround[1].bValid != FALSE)
								? Vector3::Dot(Snapshot.FootGround[1].Position, Snapshot.DatabaseFootContactUpAxis) : 0.0f);
							ImGui::Text("Foot placement: ground L %s %.1f  R %s %.1f  |  pelvis %.1f  roll %.2f"
								, (Snapshot.FootGround[0].bValid != FALSE) ? "hit" : "-", LeftGround
								, (Snapshot.FootGround[1].bValid != FALSE) ? "hit" : "-", RightGround
								, Snapshot.FootPlacementPelvisOffset, Snapshot.FootRollWeightSetting);
						}
						if (Snapshot.TopCandidates.Num() > 0)
						{
							ImGui::SeparatorText("Top candidates");
							if (ImGui::BeginTable("##mm_top_candidates", 9
								, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg
									| ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollX
									| ImGuiTableFlags_ScrollY
								, ImVec2(0.0f, 160.0f)))
							{
								ImGui::TableSetupScrollFreeze(0, 1);
								ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 18.0f);
								ImGui::TableSetupColumn("Clip");
								ImGui::TableSetupColumn("Frame", ImGuiTableColumnFlags_WidthFixed, 44.0f);
								ImGui::TableSetupColumn("Time", ImGuiTableColumnFlags_WidthFixed, 46.0f);
								ImGui::TableSetupColumn("Cost", ImGuiTableColumnFlags_WidthFixed, 52.0f);
								ImGui::TableSetupColumn("Root", ImGuiTableColumnFlags_WidthFixed, 44.0f);
								ImGui::TableSetupColumn("Traj", ImGuiTableColumnFlags_WidthFixed, 44.0f);
								ImGui::TableSetupColumn("Foot", ImGuiTableColumnFlags_WidthFixed, 44.0f);
								ImGui::TableSetupColumn("Contact", ImGuiTableColumnFlags_WidthFixed, 90.0f);
								ImGui::TableHeadersRow();
								for (INT32 CandidateIndex = 0; CandidateIndex < Snapshot.TopCandidates.Num(); CandidateIndex++)
								{
									const FMotionMatchingCandidateSnapshot& Candidate =
										Snapshot.TopCandidates[CandidateIndex];
									ImGui::TableNextRow();
									ImGui::TableSetColumnIndex(0);
									ImGui::Text("%d", CandidateIndex + 1);
									ImGui::TableSetColumnIndex(1);
									ImGui::Text("%s", *Candidate.ClipName);
									ImGui::TableSetColumnIndex(2);
									ImGui::Text("%d", Candidate.FrameIndex);
									ImGui::TableSetColumnIndex(3);
									ImGui::Text("%.2f", Candidate.Time);
									ImGui::TableSetColumnIndex(4);
									ImGui::Text("%.3f", Candidate.Cost);
									ImGui::TableSetColumnIndex(5);
									ImGui::Text("%.2f", Candidate.RootCost);
									ImGui::TableSetColumnIndex(6);
									ImGui::Text("%.2f", Candidate.TrajectoryCost);
									ImGui::TableSetColumnIndex(7);
									ImGui::Text("%.2f", Candidate.FootPositionCost + Candidate.FootVelocityCost
										+ Candidate.ContactCost);
									ImGui::TableSetColumnIndex(8);
									const BOOL32 bLeftContact = ((Candidate.FootContactMask & 1u) != 0u) ? TRUE : FALSE;
									const BOOL32 bRightContact = ((Candidate.FootContactMask & 2u) != 0u) ? TRUE : FALSE;
									ImGui::Text("%s%.2f/%s%.2f"
										, (bLeftContact != FALSE) ? "L" : "-"
										, (bLeftContact != FALSE) ? Candidate.FootContactPhase[0] : -1.0f
										, (bRightContact != FALSE) ? "R" : "-"
										, (bRightContact != FALSE) ? Candidate.FootContactPhase[1] : -1.0f);
								}
								ImGui::EndTable();
							}
						}
						if (ImGui::CollapsingHeader("Recipe and search weights"))
						{
							ImGui::Text("Recipe: %s  |  skeleton %s  |  %.1f Hz  |  root %s"
								, *Snapshot.DatabaseName, *Snapshot.DatabaseSkeletonName
								, Snapshot.DatabaseSampleRate, *Snapshot.DatabaseRootBone);
							ImGui::Text("Contact thresholds: height %.1f  speed %.1f  |  clips %d  |  feet %d"
								, Snapshot.DatabaseFootContactHeight, Snapshot.DatabaseFootContactSpeed
								, Snapshot.DatabaseClipNames.Num(), Snapshot.DatabaseFootBones.Num());
							for (INT32 BoneIndex = 0; BoneIndex < Snapshot.DatabaseFootBones.Num(); BoneIndex++)
							{
								ImGui::SameLine();
								ImGui::Text("[%s]", *Snapshot.DatabaseFootBones[BoneIndex]);
							}
							for (INT32 IssueIndex = 0; IssueIndex < Snapshot.ValidationIssues.Num(); IssueIndex++)
							{
								const FMotionDatabaseValidationIssue& Issue = Snapshot.ValidationIssues[IssueIndex];
								ImGui::TextColored((Issue.bFatal != FALSE) ? ImVec4(1.0f, 0.35f, 0.35f, 1.0f)
									: ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "%s: %s"
									, *Issue.Field, *Issue.Message);
							}
							FMotionDatabaseFeatureWeights Weights = Snapshot.ActiveWeights;
							BOOL32 bWeightsChanged = FALSE;
							ImGui::PushItemWidth(150.0f);
							bWeightsChanged |= ImGui::SliderFloat("Root velocity##mmw", &Weights.RootVelocity, 0.0f, 5.0f) ? TRUE : FALSE;
							bWeightsChanged |= ImGui::SliderFloat("Trajectory##mmw", &Weights.Trajectory, 0.0f, 5.0f) ? TRUE : FALSE;
							bWeightsChanged |= ImGui::SliderFloat("Foot position##mmw", &Weights.FootPosition, 0.0f, 5.0f) ? TRUE : FALSE;
							bWeightsChanged |= ImGui::SliderFloat("Foot velocity##mmw", &Weights.FootVelocity, 0.0f, 5.0f) ? TRUE : FALSE;
							bWeightsChanged |= ImGui::SliderFloat("Turn rate##mmw", &Weights.TurnRate, 0.0f, 5.0f) ? TRUE : FALSE;
							bWeightsChanged |= ImGui::SliderFloat("One-shot entry##mmw", &Weights.OneShotEntry, 0.0f, 100.0f) ? TRUE : FALSE;
							bWeightsChanged |= ImGui::SliderFloat("Contact##mmw", &Weights.Contact, 0.0f, 5.0f) ? TRUE : FALSE;
							bWeightsChanged |= ImGui::SliderFloat("Continuity##mmw", &Weights.Continuity, 0.0f, 2.0f) ? TRUE : FALSE;
							ImGui::PopItemWidth();
							if (bWeightsChanged != FALSE)
							{
								Instance->SetMotionMatchingWeightOverride(Weights);
							}
							if (Snapshot.bWeightsOverridden != FALSE)
							{
								ImGui::SameLine();
								if (ImGui::Button("Reset to recipe"))
								{
									Instance->ClearMotionMatchingWeightOverride();
								}
							}
						}
						if (Snapshot.bBlending != FALSE)
						{
							ImGui::ProgressBar(Snapshot.BlendAlpha, ImVec2(-1.0f, 0.0f)
								, (Snapshot.bFrameSeeked != FALSE) ? "frame seek blend" : "clip crossfade");
						}

						// One point per executed search: SearchSerial is deterministic even when
						// two searches happen to return the same milliseconds/cost.
						static FLOAT SearchHistory[120] = {};
						static FLOAT CostHistory[120] = {};
						static INT32 HistoryCount = 0;
						static INT32 HistoryHead = 0;
						static const PAnimationDemoComponent* HistoryComponent = nullptr;
						static UINT32 LastPushedSearchSerial = 0u;
						if ((HistoryComponent != &InComponent) || (Snapshot.SearchSerial < LastPushedSearchSerial))
						{
							HistoryComponent = &InComponent;
							HistoryCount = 0;
							HistoryHead = 0;
							LastPushedSearchSerial = 0u;
						}
						if ((Snapshot.bSearchResultValid != FALSE) && (Snapshot.SearchSerial != LastPushedSearchSerial))
						{
							SearchHistory[HistoryHead] = Snapshot.SearchMilliseconds;
							CostHistory[HistoryHead] = Snapshot.Cost;
							HistoryHead = (HistoryHead + 1) % 120;
							HistoryCount = ((HistoryCount < 120) ? (HistoryCount + 1) : 120);
							LastPushedSearchSerial = Snapshot.SearchSerial;
						}
						if (HistoryCount > 0)
						{
							FLOAT MaxSearchMs = 0.001f;
							FLOAT MaxCost = 0.001f;
							for (INT32 HistoryIndex = 0; HistoryIndex < HistoryCount; HistoryIndex++)
							{
								const INT32 SampleIndex = (HistoryHead + HistoryIndex) % 120;
								MaxSearchMs = EMath::Max(MaxSearchMs, SearchHistory[SampleIndex]);
								MaxCost = EMath::Max(MaxCost, CostHistory[SampleIndex]);
							}
							MaxSearchMs *= 1.2f;
							MaxCost *= 1.2f;
							ImGui::PlotLines("Search ms", SearchHistory, HistoryCount, HistoryHead
								, nullptr, 0.0f, MaxSearchMs, ImVec2(0.0f, 48.0f));
							ImGui::PlotLines("Total cost", CostHistory, HistoryCount, HistoryHead
								, nullptr, 0.0f, MaxCost, ImVec2(0.0f, 48.0f));
						}

						if (Snapshot.bTrajectoryValid != FALSE)
						{
							const FAnimTrajectory& Trajectory = Instance->GetMotionMatchingTrajectory();
							ImGui::Text("Trajectory v%u: velocity (%.1f, %.1f)  yaw rate %.2f  samples %d"
								, Snapshot.TrajectoryVersion, Trajectory.DesiredVelocity.x, Trajectory.DesiredVelocity.y
								, Trajectory.DesiredYawRate, Trajectory.Samples.Num());
							for (INT32 SampleIndex = 0; SampleIndex < Trajectory.Samples.Num(); SampleIndex++)
							{
								const FAnimTrajectorySample& Sample = Trajectory.Samples[SampleIndex];
								ImGui::TextDisabled("  %.1fs  pos (%.1f, %.1f, %.1f)  vel (%.1f, %.1f, %.1f)"
									, Sample.Time, Sample.Position.x, Sample.Position.y, Sample.Position.z
									, Sample.Velocity.x, Sample.Velocity.y, Sample.Velocity.z);
							}
						}
						else
						{
							ImGui::TextDisabled("No trajectory input; search results above are from the last valid input.");
						}
					}
				}
				ImGui::TextDisabled("Up/Down move, Left/Right turn, hold Shift to run.");
				ImGui::TextDisabled("Moving blends Idle with the directional walk/run blend space; Right/Forward select the clip.");
				ImGui::TextDisabled("Turn in place synthesizes pivots from the graph's side-step samples.");
			}

			void DrawRootMotion(PAnimationDemoComponent& InComponent)
			{
				ImGui::Text("Walk asset: %s", *InComponent.GetRootMotionWalkAsset());
				ImGui::Text("Run asset:  %s", *InComponent.GetRootMotionRunAsset());
				if (PSkeletalMeshComponent* Mesh = InComponent.GetSkeletalMeshComponent())
				{
					if (EAnimInstance* Instance = Mesh->GetAnimInstance())
					{
						ImGui::Text("Root motion: %s  |  clip %s"
							, (Instance->IsRootMotionEnabled() != FALSE) ? "enabled" : "disabled"
							, *Mesh->GetAnimationClipName());
						ImGui::Text("Traveled %.1f units", InComponent.GetRootMotionDistance());
					}
				}
				if (ImGui::Button((InComponent.IsRootMotionRun() != FALSE) ? "Play walk clip" : "Play run clip"))
				{
					InComponent.TriggerAction();
				}
				ImGui::Text("Reset distance: %.0f units", InComponent.GetAutoForwardResetDistance());
				ImGui::TextDisabled("The actor is displaced by the clip's root motion profile; there is no manual movement.");
				ImGui::TextDisabled("The probe resets to its start after the configured distance (0 disables).");
			}

			void DrawRootMotionAttack(PAnimationDemoComponent& InComponent)
			{
				ImGui::Text("Attack asset: %s", *InComponent.GetRootMotionAttackAsset());
				if (PSkeletalMeshComponent* Mesh = InComponent.GetSkeletalMeshComponent())
				{
					if (EAnimInstance* Instance = Mesh->GetAnimInstance())
					{
						ImGui::Text("Root motion: %s  |  traveled %.1f units"
							, (Instance->IsRootMotionEnabled() != FALSE) ? "enabled" : "disabled"
							, InComponent.GetRootMotionDistance());
					}
				}
				if (ImGui::Button("Restart attack root motion"))
				{
					InComponent.TriggerAction();
				}
				ImGui::Text("Reset distance: %.0f units", InComponent.GetAutoForwardResetDistance());
				ImGui::TextDisabled("The actor resets to its start after the configured distance (0 disables).");
			}

			void DrawLODSweep(PAnimationDemoComponent& InComponent)
			{
				PSkeletalMeshComponent* Mesh = InComponent.GetSkeletalMeshComponent();
				if (!Mesh)
				{
					ImGui::TextDisabled("No skeletal mesh.");
					return;
				}
				const EString& ClipName = (Mesh->GetAnimInstance() && Mesh->GetAnimInstance()->GetCurrentClip())
					? Mesh->GetAnimInstance()->GetCurrentClip()->ClipName : InComponent.GetClipA();
				ImGui::Text("Clip: %s", *ClipName);
				ImGui::Text("LOD level: %d / %d  |  depth threshold: %d  |  max depth: %d"
					, Mesh->GetAnimationBoneLODLevel(), Mesh->GetMaxAnimationBoneLODLevel()
					, Mesh->GetEffectiveAnimationBoneLODDepth(), Mesh->GetMaxAnimationBoneDepth());
				ImGui::Text("Active bones: %d / %d  |  distance level: %d"
					, Mesh->GetActiveAnimationBoneCount(), Mesh->GetAnimationBoneCount()
					, Mesh->GetCurrentAnimationBoneLODDistanceLevel());
				if (Mesh->GetAnimationBoneLODLevel() == 0)
				{
					ImGui::TextDisabled("LOD 0 = full detail (LOD off).");
				}
				else if (Mesh->GetActiveAnimationBoneCount() < 8)
				{
					ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.25f, 1.0f)
						, "Only the skeleton core is active at this LOD level.");
				}
				FLOAT UpdateRate = Mesh->GetAnimationUpdateRate();
				if (ImGui::SliderFloat("Update Hz", &UpdateRate, 0.0f, 120.0f, "%.0f"))
				{
					Mesh->SetAnimationUpdateRate(UpdateRate);
				}
				ImGui::TextDisabled("Effective update: %.1f Hz (0 = every tick)"
					, Mesh->GetEffectiveAnimationUpdateRate());
				BOOL32 bInterpolate = Mesh->IsInterpolatingAnimationUpdates();
				if (ImGui::Checkbox("Interpolate low-rate updates", &bInterpolate))
				{
					Mesh->SetInterpolateAnimationUpdates(bInterpolate);
				}
				if (ImGui::Button("Next LOD level"))
				{
					InComponent.TriggerAction();
				}
				ImGui::TextDisabled("Auto demo steps LOD 0/3/6/9/12 every 2s; 12 is the highest optimization.");
			}

			void DrawRetarget(PAnimationDemoComponent& InComponent)
			{
				PSkeletalMeshComponent* Mesh = InComponent.GetSkeletalMeshComponent();
				if (!Mesh)
				{
					ImGui::TextDisabled("No skeletal mesh.");
					return;
				}
				ImGui::Text("Graph: %s", *Mesh->GetAnimGraphAssetName());
				if (const ESkeletonAsset* SkeletonAsset = Mesh->GetSkeletonAsset())
				{
					ImGui::Text("Target skeleton: %s", *SkeletonAsset->GetAssetName());
				}
				ImGui::TextDisabled("Male Mannequin walk clip -> RetargetAsset -> Goblin rig; no source clips are baked.");
			}

			void DrawSourceReview(PAnimationDemoComponent& InComponent)
			{
				ImGui::Text("Clip: %s", *InComponent.GetClipA());
				ImGui::TextDisabled("Auto demo cycles the source review set every two seconds.");
				if (ImGui::Button("Next review clip"))
				{
					InComponent.TriggerAction();
				}
			}

			void DrawRetargetPose(PAnimationDemoComponent& InComponent)
			{
				PSkeletalMeshComponent* Mesh = InComponent.GetSkeletalMeshComponent();
				if (!Mesh)
				{
					ImGui::TextDisabled("No skeletal mesh.");
					return;
				}
				ImGui::Text("Source probe id: %s", *InComponent.GetRetargetSourceProbeId());
				ImGui::Text("Graph: %s", *Mesh->GetAnimGraphAssetName());
				if (const ESkeletonAsset* SkeletonAsset = Mesh->GetSkeletonAsset())
				{
					ImGui::Text("Target skeleton: %s", *SkeletonAsset->GetAssetName());
				}
				ImGui::TextDisabled("The director injects the source probe's full local pose; no target clips are baked for review.");
			}

			void DrawCurves(PAnimationDemoComponent& InComponent)
			{
				PSkeletalMeshComponent* Mesh = InComponent.GetSkeletalMeshComponent();
				if (!Mesh)
				{
					return;
				}
				ImGui::Text("Curve: %s", *InComponent.GetCurveName());
				ImGui::Text("Final plug value: %.4f", InComponent.GetDemoCurveValue());
				FLOAT Scale = InComponent.GetCurveAimScale();
				if (ImGui::SliderFloat("Curve -> aim scale", &Scale, 0.0f, 90.0f, "%.1f"))
				{
					InComponent.SetCurveAimScale(Scale);
				}
				if (ImGui::Button("Pause / Resume"))
				{
					InComponent.SetPaused((InComponent.IsPaused() != FALSE) ? FALSE : TRUE);
				}
				ImGui::TextDisabled("The curve value drives the procedural aim offset in this mode.");
			}
		}

		void DrawMotionMatchingStressPanel(PAnimationDemoDirectorComponent& InDirector, PWorld* InWorld)
		{
			FAnimationDemoStressSettings& Settings = InDirector.GetStressSettings();
			const EString Header = EString(PE_TEXT("Motion Matching stress: "))
				+ ToString(Settings.Count) + EString(PE_TEXT(" characters"));
			if (!ImGui::CollapsingHeader(*Header))
			{
				return;
			}
			if (!InWorld)
			{
				ImGui::TextDisabled("Motion Matching stress needs the AnimationDemo level's world.");
				return;
			}
			const BOOL32 bActive = InDirector.IsStressModeActive();
			ImGui::TextDisabled("Spawns graph-driven MM actors with per-actor trajectories.");
			if (InDirector.GetStressMeshName().Length() > 0u)
			{
				ImGui::TextDisabled("Donor: %s / %s", *InDirector.GetStressMeshName(), *InDirector.GetStressSkeletonName());
			}
			ImGui::TextDisabled("Active: %s | actors %d | failures %d"
				, (InDirector.IsMotionMatchingStressActive() != FALSE) ? "yes" : "no"
				, InDirector.GetStressActorCount(), InDirector.GetStressSpawnFailures());
			if (InDirector.GetStressLastError().Length() > 0u)
			{
				ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1.0f), "%s", *InDirector.GetStressLastError());
			}

			ImGui::BeginDisabled(bActive != FALSE);
			ImGui::SliderInt("MM stress count", &Settings.Count, 1, 100);
			ImGui::SliderInt("MM stress columns", &Settings.Columns, 1, 20);
			ImGui::SliderFloat("MM stress speed", &Settings.MotionMatchingSpeed, 20.0f, 400.0f, "%.0f");
			ImGui::SliderFloat("MM reset distance", &Settings.MotionMatchingResetDistance, 100.0f, 1500.0f, "%.0f");
			ImGui::SliderFloat("MM reset seconds", &Settings.MotionMatchingResetSeconds, 1.0f, 30.0f, "%.0f");
			ImGui::EndDisabled();
			if (bActive != FALSE)
			{
				if (ImGui::Button("Disable & clear MM stress", ImVec2(-FLT_MIN, 0.0f)))
				{
					InDirector.DisableStressMode();
				}
			}
			else
			{
				Settings.bMotionMatching = TRUE;
				if (Settings.Count <= 0)
				{
					Settings.Count = 50;
				}
				if (ImGui::Button("Enable 50-character MM stress", ImVec2(-FLT_MIN, 0.0f)))
				{
					Settings.Count = 50;
					Settings.bCastShadows = FALSE;
					InDirector.EnableStressMode(Settings);
				}
				ImGui::TextDisabled("Env: PIGEON_ANIM_MM_STRESS=50. MM stress keeps full update rate.");
			}
		}

		void DrawStressPanel(PAnimationDemoDirectorComponent& InDirector, PWorld* InWorld)
		{
			FAnimationDemoStressSettings& Settings = InDirector.GetStressSettings();
			const EString Header = EString(PE_TEXT("Stress test: "))
				+ ToString(Settings.Count) + EString(PE_TEXT(" characters"));
			if (!ImGui::CollapsingHeader(*Header))
			{
				return;
			}
			if (!InWorld)
			{
				ImGui::TextDisabled("Stress mode needs the AnimationDemo level's world.");
				return;
			}
			const BOOL32 bActive = InDirector.IsStressModeActive();
			ImGui::TextDisabled("Uses the selected probe's mesh/skeleton and animation clip.");
			if (InDirector.GetStressMeshName().Length() > 0u)
			{
				ImGui::TextDisabled("Donor: %s / %s / %s", *InDirector.GetStressMeshName()
					, *InDirector.GetStressSkeletonName(), *InDirector.GetStressAnimationName());
				ImGui::TextDisabled("Clip: %s", *InDirector.GetStressClipName());
			}
			ImGui::TextDisabled("World: %u actors, %u components; stress: %d actors; failures: %d"
				, InWorld->GetActorCount(), InWorld->GetComponentCount()
				, InDirector.GetStressActorCount(), InDirector.GetStressSpawnFailures());
			if (InDirector.GetStressLastError().Length() > 0u)
			{
				ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1.0f), "%s", *InDirector.GetStressLastError());
			}

			ImGui::BeginDisabled(bActive != FALSE);
			ImGui::SliderInt("Stress count", &Settings.Count, 1, 300);
			ImGui::SliderInt("Stress columns", &Settings.Columns, 1, 30);
			ImGui::EndDisabled();

			BOOL32 bLodChanged = FALSE;
			bLodChanged |= ImGui::SliderFloat("Stress update Hz", &Settings.UpdateRateHz, 0.0f, 120.0f, "%.0f") ? TRUE : FALSE;
			bLodChanged |= ImGui::SliderFloat("Stress LOD distance", &Settings.LODDistance, 0.0f, 3000.0f, "%.0f") ? TRUE : FALSE;
			bLodChanged |= ImGui::SliderFloat("Stress LOD Hz", &Settings.LODRateHz, 1.0f, 60.0f, "%.0f") ? TRUE : FALSE;
			bLodChanged |= ImGui::SliderInt("Stress LOD level", &Settings.BoneDepth, 0, 12) ? TRUE : FALSE;
			bLodChanged |= ImGui::SliderFloat("Stress bone distance", &Settings.BoneLODDistance, 0.0f, 3000.0f, "%.0f") ? TRUE : FALSE;
			bLodChanged |= ImGui::SliderInt("Stress far LOD level", &Settings.FarBoneDepth, 0, 12) ? TRUE : FALSE;
			bLodChanged |= ImGui::SliderFloat("Stress hysteresis", &Settings.BoneLODHysteresis, 0.0f, 500.0f, "%.0f") ? TRUE : FALSE;
			bool bStressInterpolate = (Settings.bInterpolate != FALSE);
			if (ImGui::Checkbox("Stress interpolate", &bStressInterpolate))
			{
				Settings.bInterpolate = (bStressInterpolate ? TRUE : FALSE);
				bLodChanged = TRUE;
			}
			bool bStressRowTiers = (Settings.bRowLodTiers != FALSE);
			if (ImGui::Checkbox("Stress row tiers", &bStressRowTiers))
			{
				Settings.bRowLodTiers = (bStressRowTiers ? TRUE : FALSE);
				bLodChanged = TRUE;
			}
			bool bStressShadows = (Settings.bCastShadows != FALSE);
			if (ImGui::Checkbox("Stress shadows", &bStressShadows))
			{
				Settings.bCastShadows = (bStressShadows ? TRUE : FALSE);
				bLodChanged = TRUE;
			}
			if ((bActive != FALSE) && (bLodChanged != FALSE))
			{
				InDirector.ApplyStressLodSettings(Settings);
			}
			if (bActive != FALSE)
			{
				if (ImGui::Button("Disable & clear stress", ImVec2(-FLT_MIN, 0.0f)))
				{
					InDirector.DisableStressMode();
				}
			}
			else if (ImGui::Button("Enable 150-character stress", ImVec2(-FLT_MIN, 0.0f)))
			{
				Settings.bMotionMatching = FALSE;
				InDirector.EnableStressMode(Settings);
			}
			ImGui::TextDisabled("F9 toggles the crowd; closing this panel keeps it running.");
		}

		constexpr FLOAT AnimationDemoDefaultWindowWidth = 680.0f;
		constexpr FLOAT AnimationDemoDefaultWindowHeight = 820.0f;
		constexpr INT32 AnimationDemoProbeGroupNum = 5;
		const CHAR* const AnimationDemoProbeGroupNames[AnimationDemoProbeGroupNum] =
		{
			"Basics", "Graph / Blend", "Montage / Layers / IK / Curves", "Root Motion / LOD", "Retarget"
		};

		struct FAnimationDemoPanelState
		{
			CHAR	SearchBuffer[128] = {};
			EString	SearchText;
			BOOL32	bSummaryOpen = TRUE;
			BOOL32	bControlsOpen = TRUE;
			BOOL32	bStressOpen = TRUE;
			BOOL32	bMotionMatchingStressOpen = TRUE;
			BOOL32	bDiagnosticsOpen = FALSE;
			BOOL32	bGroupOpen[AnimationDemoProbeGroupNum] = { TRUE, TRUE, TRUE, TRUE, TRUE };
		};

		FAnimationDemoPanelState& GetPanelState()
		{
			static FAnimationDemoPanelState State;
			return State;
		}

		INT32 GetProbeGroupIndex(EAnimationDemoMode InMode)
		{
			switch (InMode)
			{
			case EAnimationDemoMode::ClipSwitch:
			case EAnimationDemoMode::Locomotion:
			case EAnimationDemoMode::StateMachine:
				return 0;
			case EAnimationDemoMode::AnimGraph:
			case EAnimationDemoMode::BlendSpace:
			case EAnimationDemoMode::MovingGraph:
			case EAnimationDemoMode::MotionMatching:
				return 1;
			case EAnimationDemoMode::Montage:
			case EAnimationDemoMode::Layers:
			case EAnimationDemoMode::IK:
			case EAnimationDemoMode::Curves:
				return 2;
			case EAnimationDemoMode::RootMotion:
			case EAnimationDemoMode::RootMotionAttack:
			case EAnimationDemoMode::LODSweep:
				return 3;
			case EAnimationDemoMode::Retarget:
			case EAnimationDemoMode::SourceReview:
			case EAnimationDemoMode::RetargetPose:
				return 4;
			default:
				return 0;
			}
		}

		BOOL32 ProbeMatchesSearch(const PAnimationDemoComponent& InComponent
			, const EString& InQueryLower)
		{
			if (InQueryLower.Length() <= 0u)
			{
				return TRUE;
			}
			const EString Label = (InComponent.GetLabel().Length() > 0u)
				? InComponent.GetLabel() : InComponent.GetModeName();
			return ((Label.ToLower().Contains(InQueryLower) != FALSE)
				|| (InComponent.GetProbeId().ToLower().Contains(InQueryLower) != FALSE)
				|| (InComponent.GetModeName().ToLower().Contains(InQueryLower) != FALSE)) ? TRUE : FALSE;
		}

		void ResetDemoWindowLayout()
		{
			FAnimationDemoPanelState& State = GetPanelState();
			State.SearchBuffer[0] = '\0';
			State.SearchText = EString();
			State.bSummaryOpen = TRUE;
			State.bControlsOpen = TRUE;
			State.bGroupOpen[0] = TRUE;
			State.bGroupOpen[1] = TRUE;
			State.bGroupOpen[2] = TRUE;
			State.bGroupOpen[3] = TRUE;
			State.bGroupOpen[4] = TRUE;
			ImGui::SetWindowSize(ImVec2(AnimationDemoDefaultWindowWidth, AnimationDemoDefaultWindowHeight));
			if (ImGui::IsWindowDocked() == false)
			{
				const ImGuiViewport* MainViewport = ImGui::GetMainViewport();
				if (MainViewport)
				{
					const ImVec2 WorkPos = MainViewport->WorkPos;
					const ImVec2 WorkSize = MainViewport->WorkSize;
					const FLOAT PosX = WorkPos.x + EMath::Max((WorkSize.x - AnimationDemoDefaultWindowWidth) * 0.5f, 0.0f);
					const FLOAT PosY = WorkPos.y + EMath::Max((WorkSize.y - AnimationDemoDefaultWindowHeight) * 0.5f, 0.0f);
					ImGui::SetWindowPos(ImVec2(PosX, PosY));
				}
			}
		}

		EString GetProbeDisplayLabel(const PAnimationDemoComponent* InComponent, INT32 InIndex)
		{
			if (InComponent && (InComponent->GetLabel().Length() > 0u))
			{
				return InComponent->GetLabel();
			}
			EString Label = EString::FromInt(InIndex + 1) + EString(PE_TEXT(". "));
			Label += (InComponent ? InComponent->GetModeName() : EString(PE_TEXT("Animation probe")));
			return Label;
		}

		void DrawProbeSelector(const TArray<PAnimationDemoComponent*>& InComponents
			, PAnimationDemoDirectorComponent* InDirector, INT32& InOutSelectedIndex)
		{
			if (InComponents.Num() <= 0)
			{
				return;
			}
			InOutSelectedIndex = EMath::Clamp(InOutSelectedIndex, 0, InComponents.Num() - 1);
			const EString SelectedLabel = GetProbeDisplayLabel(
				InComponents[InOutSelectedIndex], InOutSelectedIndex);
			ImGui::TextDisabled("Probe %d / %d", InOutSelectedIndex + 1, InComponents.Num());
			ImGui::TextWrapped("%s", *SelectedLabel);
			if (ImGui::Button("< Prev"))
			{
				const INT32 NewIndex = (InOutSelectedIndex + InComponents.Num() - 1) % InComponents.Num();
				if (InDirector)
				{
					InDirector->SelectIndex(NewIndex);
				}
				InOutSelectedIndex = NewIndex;
			}
			ImGui::SameLine();
			if (ImGui::Button("Next >"))
			{
				const INT32 NewIndex = (InOutSelectedIndex + 1) % InComponents.Num();
				if (InDirector)
				{
					InDirector->SelectIndex(NewIndex);
				}
				InOutSelectedIndex = NewIndex;
			}
			ImGui::SameLine();
			ImGui::TextDisabled("1-9/0: first ten | Tab/Next: all");
		}

		void DrawProbeBrowser(const TArray<PAnimationDemoComponent*>& InComponents
			, PAnimationDemoDirectorComponent* InDirector, INT32& InOutSelectedIndex)
		{
			FAnimationDemoPanelState& State = GetPanelState();
			ImGui::SetNextItemWidth(-FLT_MIN);
			if (ImGui::InputTextWithHint("##animation_demo_search", "Search probes (label, ProbeId, mode)"
				, State.SearchBuffer, IM_ARRAYSIZE(State.SearchBuffer)))
			{
				State.SearchText = State.SearchBuffer;
			}
			if (State.SearchText.Length() > 0u)
			{
				ImGui::SameLine();
				if (ImGui::Button("Clear##animation_demo_search"))
				{
					State.SearchBuffer[0] = '\0';
					State.SearchText = EString();
				}
			}
			const EString QueryLower = State.SearchText.ToLower();
			for (INT32 GroupIndex = 0; GroupIndex < AnimationDemoProbeGroupNum; GroupIndex++)
			{
				TArray<INT32> MatchingIndices;
				BOOL32 bContainsSelected = FALSE;
				for (INT32 Index = 0; Index < InComponents.Num(); Index++)
				{
					PAnimationDemoComponent* Component = InComponents[Index];
					if ((!Component) || (GetProbeGroupIndex(Component->GetMode()) != GroupIndex))
					{
						continue;
					}
					const BOOL32 bMatches = ProbeMatchesSearch(*Component, QueryLower);
					if ((bMatches != FALSE) || (Index == InOutSelectedIndex))
					{
						MatchingIndices.Add(Index);
						if (Index == InOutSelectedIndex)
						{
							bContainsSelected = TRUE;
						}
					}
				}
				if (MatchingIndices.Num() <= 0)
				{
					continue;
				}
				const EString Header = EString(AnimationDemoProbeGroupNames[GroupIndex])
					+ EString(" (") + ToString(MatchingIndices.Num()) + EString(")");
				ImGui::PushID(GroupIndex);
				bool bOpen = (State.bGroupOpen[GroupIndex] != FALSE);
				const bool bHeaderOpen = ImGui::CollapsingHeader(*Header, &bOpen);
				State.bGroupOpen[GroupIndex] = (bOpen ? TRUE : FALSE);
				if (bHeaderOpen)
				{
					for (INT32 MatchIndex = 0; MatchIndex < MatchingIndices.Num(); MatchIndex++)
					{
						const INT32 Index = MatchingIndices[MatchIndex];
						PAnimationDemoComponent* Component = InComponents[Index];
						if (!Component)
						{
							continue;
						}
						ImGui::PushID(Index);
						const EString Label = GetProbeDisplayLabel(Component, Index);
						if (ImGui::Selectable(*Label, Index == InOutSelectedIndex))
						{
							if (InDirector)
							{
								InDirector->SelectIndex(Index);
							}
							InOutSelectedIndex = Index;
						}
						if (ImGui::IsItemHovered())
						{
							ImGui::BeginTooltip();
							ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.0f);
							ImGui::TextUnformatted(*Label);
							ImGui::TextDisabled("%s | %s", *Component->GetProbeId(), *Component->GetModeName());
							ImGui::PopTextWrapPos();
							ImGui::EndTooltip();
						}
						ImGui::PopID();
					}
				}
				ImGui::PopID();
			}
		}

		void DrawDemoComponentSummary(PAnimationDemoComponent& InComponent)
		{
			const EString Label = GetProbeDisplayLabel(&InComponent, 0);
			ImGui::TextWrapped("%s", *Label);
			ImGui::TextDisabled("%s", *InComponent.GetModeName());
			ImGui::TextWrapped("%s", *InComponent.GetStatusText());
			if (InComponent.GetLastError().Length() > 0u)
			{
				ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.45f, 0.35f, 1.0f));
				ImGui::TextWrapped("%s", *InComponent.GetLastError());
				ImGui::PopStyleColor();
			}
		}

		void DrawDemoComponentControls(PAnimationDemoComponent& InComponent)
		{
			BOOL32 bAuto = InComponent.IsAutoDemo();
			if (ImGui::Checkbox("Auto demo", &bAuto))
			{
				InComponent.SetAutoDemo(bAuto);
			}
			ImGui::SameLine();
			if (ImGui::Button("Reset"))
			{
				InComponent.ResetDemo();
			}
			ImGui::SameLine();
			if (ImGui::Button((InComponent.IsPaused() != FALSE) ? "Resume" : "Pause"))
			{
				InComponent.SetPaused((InComponent.IsPaused() != FALSE) ? FALSE : TRUE);
			}
			if (PSkeletalMeshComponent* Mesh = InComponent.GetSkeletalMeshComponent())
			{
				FLOAT UpdateRate = Mesh->GetAnimationUpdateRate();
				if (ImGui::SliderFloat("Animation update Hz", &UpdateRate, 0.0f, 120.0f, "%.0f"))
				{
					Mesh->SetAnimationUpdateRate(UpdateRate);
				}
				FLOAT LODDistance = Mesh->GetAnimationLODDistance();
				if (ImGui::SliderFloat("LOD distance", &LODDistance, 0.0f, 3000.0f, "%.0f"))
				{
					Mesh->SetAnimationLODDistance(LODDistance);
				}
				FLOAT LODRate = Mesh->GetAnimationLODRate();
				if (ImGui::SliderFloat("LOD Hz", &LODRate, 1.0f, 60.0f, "%.0f"))
				{
					Mesh->SetAnimationLODRate(LODRate);
				}
				BOOL32 bInterpolate = Mesh->IsInterpolatingAnimationUpdates();
				if (ImGui::Checkbox("Interpolate low-rate updates", &bInterpolate))
				{
					Mesh->SetInterpolateAnimationUpdates(bInterpolate);
				}
				INT32 BoneLODLevel = Mesh->GetAnimationBoneLODLevel();
				if (ImGui::SliderInt("Bone LOD level", &BoneLODLevel, 0, Mesh->GetMaxAnimationBoneLODLevel()))
				{
					Mesh->SetAnimationBoneLODLevel(BoneLODLevel);
				}
				FLOAT BoneLODDistance = Mesh->GetAnimationBoneLODDistance();
				if (ImGui::SliderFloat("Bone LOD distance", &BoneLODDistance, 0.0f, 3000.0f, "%.0f"))
				{
					Mesh->SetAnimationBoneLODDistance(BoneLODDistance);
				}
				INT32 BoneLODFarLevel = Mesh->GetAnimationBoneLODFarLevel();
				if (ImGui::SliderInt("Far LOD level", &BoneLODFarLevel, 0, Mesh->GetMaxAnimationBoneLODLevel()))
				{
					Mesh->SetAnimationBoneLODFarLevel(BoneLODFarLevel);
				}
				FLOAT BoneLODHysteresis = Mesh->GetAnimationBoneLODHysteresis();
				if (ImGui::SliderFloat("Bone LOD hysteresis", &BoneLODHysteresis, 0.0f, 500.0f, "%.0f"))
				{
					Mesh->SetAnimationBoneLODHysteresis(BoneLODHysteresis);
				}
				ImGui::TextWrapped("LOD %d: threshold %d | active %d/%d | max depth %d"
					, Mesh->GetAnimationBoneLODLevel(), Mesh->GetEffectiveAnimationBoneLODDepth()
					, Mesh->GetActiveAnimationBoneCount(), Mesh->GetAnimationBoneCount()
					, Mesh->GetMaxAnimationBoneDepth());
				ImGui::TextDisabled("0 = full detail; 12 = highest optimization; distance level %d"
					, Mesh->GetCurrentAnimationBoneLODDistanceLevel());
				ImGui::TextDisabled("0 Hz = every tick; distance 0 disables automatic LOD.");
			}
			ImGui::Separator();

			const FLOAT AvailableWidth = ImGui::GetContentRegionAvail().x;
			ImGui::PushItemWidth(EMath::Max(EMath::Min(220.0f, AvailableWidth * 0.55f), 120.0f));
			// Mode controls share the panel with the generic Auto/Reset/Pause row, so give
			// each mode its own ID scope; otherwise a second "Reset" button is a collision.
			ImGui::PushID(static_cast<INT32>(InComponent.GetMode()));
			switch (InComponent.GetMode())
			{
			case EAnimationDemoMode::ClipSwitch:	DrawClipSwitch(InComponent); break;
			case EAnimationDemoMode::Locomotion:	DrawLocomotion(InComponent); break;
			case EAnimationDemoMode::StateMachine:	DrawStateMachine(InComponent); break;
			case EAnimationDemoMode::BlendSpace:	DrawBlendSpace(InComponent); break;
			case EAnimationDemoMode::AnimGraph:		DrawAnimGraph(InComponent); break;
			case EAnimationDemoMode::Montage:		DrawMontage(InComponent); break;
			case EAnimationDemoMode::Layers:		DrawLayers(InComponent); break;
			case EAnimationDemoMode::IK:			DrawIK(InComponent); break;
			case EAnimationDemoMode::Curves:		DrawCurves(InComponent); break;
			case EAnimationDemoMode::MovingGraph:	DrawMovingGraph(InComponent); break;
			case EAnimationDemoMode::MotionMatching: DrawMovingGraph(InComponent); break;
			case EAnimationDemoMode::RootMotion:	DrawRootMotion(InComponent); break;
			case EAnimationDemoMode::RootMotionAttack: DrawRootMotionAttack(InComponent); break;
			case EAnimationDemoMode::LODSweep:		DrawLODSweep(InComponent); break;
			case EAnimationDemoMode::Retarget:		DrawRetarget(InComponent); break;
			case EAnimationDemoMode::SourceReview:	DrawSourceReview(InComponent); break;
			case EAnimationDemoMode::RetargetPose:	DrawRetargetPose(InComponent); break;
			default:								ImGui::TextDisabled("Unknown demo mode."); break;
			}
			ImGui::PopID();
			ImGui::PopItemWidth();
		}

		void DrawRuntimeDiagnostics(PAnimationDemoDirectorComponent* InDirector)
		{
			if (!ImGui::CollapsingHeader("Runtime diagnostics"))
			{
				return;
			}
			const FAnimationMemoryStats Memory = EAnimationManager::GetManagerSingleton()->GetAnimationMemoryStats();
			const FLOAT RuntimeMB = static_cast<FLOAT>(Memory.RuntimeKeyBytes) / (1024.0f * 1024.0f);
			const FLOAT FloatMB = static_cast<FLOAT>(Memory.FloatEquivalentKeyBytes) / (1024.0f * 1024.0f);
			ImGui::TextWrapped("Animation cache: %u assets / %u clips, %llu authored keys, %llu packed keys, %llu curve keys"
				, Memory.AssetCount, Memory.ClipCount
				, static_cast<unsigned long long>(Memory.AuthoredBoneKeyCount)
				, static_cast<unsigned long long>(Memory.PackedBoneKeyCount)
				, static_cast<unsigned long long>(Memory.FloatCurveKeyCount));
			ImGui::TextWrapped("Key memory: %.2f MB loaded (float equivalent %.2f MB)", RuntimeMB, FloatMB);
			if (Memory.RetiredAssetCount > 0u)
			{
				const FLOAT RetiredMB = static_cast<FLOAT>(Memory.RetiredRuntimeKeyBytes)
					/ (1024.0f * 1024.0f);
				ImGui::TextWrapped("Retired: %u assets / %.2f MB keys (kept for live readers; released at manager shutdown)",
					Memory.RetiredAssetCount, RetiredMB);
			}
			EProfileCounterStat AnimatedStat;
			EProfileCounterStat ActiveStat;
			EProfileCounterStat TotalStat;
			EProfileCounterStat RebuildStat;
			EProfileCounterStat CompactStat;
			EProfileCounterStat DenseStat;
			const auto ReadCounter = [](const CHAR* InName, EProfileCounterStat& OutStat) -> UINT32
			{
				return (EProfiler::GetManagerSingleton()->GetCounterStat(EName(InName), OutStat)
					? static_cast<UINT32>(OutStat.LastValue) : 0u);
			};
			ImGui::TextWrapped("Runtime anim: %u animated, palette %u/%u, rebuilds %u, compact %u, dense %u"
				, ReadCounter(PROFILER_COUNTER_ANIMATED_CHARACTER_NUM, AnimatedStat)
				, ReadCounter(PROFILER_COUNTER_ANIM_PALETTE_ACTIVE, ActiveStat)
				, ReadCounter(PROFILER_COUNTER_ANIM_PALETTE_TOTAL, TotalStat)
				, ReadCounter(PROFILER_COUNTER_ANIM_PALETTE_REBUILDS, RebuildStat)
				, ReadCounter(PROFILER_COUNTER_ANIM_PALETTE_COMPACT_CHARACTERS, CompactStat)
				, ReadCounter(PROFILER_COUNTER_ANIM_PALETTE_DENSE_CHARACTERS, DenseStat));
			if (InDirector && ImGui::Button("Log acceptance stats"))
			{
				InDirector->LogStressStats();
			}
		}

		void ClampDemoWindowToViewport()
		{
			if (ImGui::IsWindowDocked())
			{
				return;
			}
			const ImGuiViewport* MainViewport = ImGui::GetMainViewport();
			const ImGuiViewport* WindowViewport = ImGui::GetWindowViewport();
			// A window dragged out of the main window owns a platform viewport and is allowed
			// to live on any monitor; clamping it to the main work area every frame pulled it
			// back to the primary monitor and shrank detached review panels.
			if ((!MainViewport) || (!WindowViewport) || (WindowViewport != MainViewport))
			{
				return;
			}
			const ImVec2 WorkMin = MainViewport->WorkPos;
			const ImVec2 WorkMax = ImVec2(MainViewport->WorkPos.x + MainViewport->WorkSize.x
				, MainViewport->WorkPos.y + MainViewport->WorkSize.y);
			ImVec2 Size = ImGui::GetWindowSize();
			ImVec2 Pos = ImGui::GetWindowPos();
			const FLOAT MaxWidth = EMath::Max(WorkMax.x - WorkMin.x - 16.0f, 320.0f);
			const FLOAT MaxHeight = EMath::Max(WorkMax.y - WorkMin.y - 16.0f, 240.0f);
			if ((Size.x > MaxWidth) || (Size.y > MaxHeight))
			{
				Size.x = EMath::Min(Size.x, MaxWidth);
				Size.y = EMath::Min(Size.y, MaxHeight);
				ImGui::SetWindowSize(Size);
			}
			Pos.x = EMath::Clamp(Pos.x, WorkMin.x, EMath::Max(WorkMax.x - Size.x, WorkMin.x));
			Pos.y = EMath::Clamp(Pos.y, WorkMin.y, EMath::Max(WorkMax.y - Size.y, WorkMin.y));
			ImGui::SetWindowPos(Pos);
		}

		void DrawPanel()
		{
			ClampDemoWindowToViewport();
			static BOOL32 bLoggedOpen = FALSE;
			if (!bLoggedOpen)
			{
				bLoggedOpen = TRUE;
				PE_LOG_LOG(EString(PE_TEXT("AnimationDemo: review panel opened.")));
			}
			PWorld* World = GetReviewedWorld();
			if (!World)
			{
				ImGui::TextDisabled("No world.");
				return;
			}
			PAnimationDemoDirectorComponent* Director = EAnimationDemoProbeSetup::FindDirector(World);
			TArray<PAnimationDemoComponent*> Components = (Director
				? Director->GetDemoComponents() : TArray<PAnimationDemoComponent*>());
			if (Components.Num() <= 0)
			{
				EAnimationDemoProbeSetup::CollectProbes(World, Components);
			}
			if (Components.Num() <= 0)
			{
				ImGui::TextDisabled("Open Assets/Levels/AnimationDemo.PLevel to review the animation features.");
				return;
			}

			ImGui::TextWrapped("Animation Demo review | arrows adjust | Space action | P pause | R reset");
			if (ImGui::GetWindowWidth() < 560.0f)
			{
				ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.35f, 1.0f)
					, "Window is narrow; probe lists and controls wrap below.");
			}
			if (ImGui::Button("Reset window size"))
			{
				ImGui::SetWindowSize(ImVec2(AnimationDemoDefaultWindowWidth, AnimationDemoDefaultWindowHeight));
			}
			ImGui::SameLine();
			if (ImGui::Button("Reset layout"))
			{
				ResetDemoWindowLayout();
			}
			ImGui::Separator();

			INT32 SelectedIndex = (Director ? Director->GetSelectedIndex() : 0);
			DrawProbeSelector(Components, Director, SelectedIndex);
			ImGui::Separator();
			DrawProbeBrowser(Components, Director, SelectedIndex);
			ImGui::Separator();
			if ((SelectedIndex < 0) || (SelectedIndex >= Components.Num()) || (!Components[SelectedIndex]))
			{
				ImGui::TextDisabled("No feature selected.");
				return;
			}
			PAnimationDemoComponent* Component = Components[SelectedIndex];
			FAnimationDemoPanelState& State = GetPanelState();
			bool bSummaryOpen = (State.bSummaryOpen != FALSE);
			if (ImGui::CollapsingHeader("Selected probe", &bSummaryOpen))
			{
				DrawDemoComponentSummary(*Component);
			}
			State.bSummaryOpen = (bSummaryOpen ? TRUE : FALSE);
			bool bControlsOpen = (State.bControlsOpen != FALSE);
			if (ImGui::CollapsingHeader("Controls", &bControlsOpen))
			{
				DrawDemoComponentControls(*Component);
			}
			State.bControlsOpen = (bControlsOpen ? TRUE : FALSE);

			if (Director)
			{
				ImGui::Separator();
				DrawStressPanel(*Director, World);
				DrawMotionMatchingStressPanel(*Director, World);
			}
			ImGui::Separator();
			DrawRuntimeDiagnostics(Director);
		}

		void RegisterCustomEditors()
		{
			EEditorCustomization::RegisterComponentCustomEditor<PAnimationDemoComponent>(
				[](PActorComponent* InComponent, PWorld* InWorld) -> void
				{
					(void)InWorld;
					PAnimationDemoComponent* Component = static_cast<PAnimationDemoComponent*>(InComponent);
					if (!Component)
					{
						return;
					}
					ImGui::SeparatorText("Animation Demo");
					ImGui::TextWrapped("%s", *GetProbeDisplayLabel(Component, 0));
					ImGui::TextDisabled("%s", *Component->GetModeName());
					if (ImGui::Button("Open Animation Demo"))
					{
						EEditorWindowRegistry::SetWindowVisible(EString(PE_TEXT("AnimationDemo")), TRUE);
					}
				});
			EEditorCustomization::RegisterComponentCustomEditor<PAnimationDemoDirectorComponent>(
				[](PActorComponent* InComponent, PWorld* InWorld) -> void
				{
					(void)InWorld;
					PAnimationDemoDirectorComponent* Director =
						static_cast<PAnimationDemoDirectorComponent*>(InComponent);
					if (!Director)
					{
						return;
					}
					ImGui::SeparatorText("Animation Demo");
					ImGui::TextDisabled("Control actor only: no skeletal mesh component by design.");
					ImGui::TextDisabled("%d probes | setup errors %d | stress %d actors | failures %d"
						, Director->GetDemoComponents().Num(), Director->GetSetupErrorCount()
						, Director->GetStressActorCount(), Director->GetStressSpawnFailures());
					if (ImGui::Button("Open Animation Demo"))
					{
						EEditorWindowRegistry::SetWindowVisible(EString(PE_TEXT("AnimationDemo")), TRUE);
					}
				});
		}

		void RegisterPanel()
		{
			EEditorWindowRegistry::RegisterWindow({
				EString(PE_TEXT("AnimationDemo")),
				EString(PE_TEXT("Animation Demo")),
				EString(PE_TEXT("Window/Debug/Animation Demo")),
				TRUE,
				ImVec2(AnimationDemoDefaultWindowWidth, AnimationDemoDefaultWindowHeight),
				[]() -> void { DrawPanel(); }
			});
			RegisterCustomEditors();
		}
	}
}

#endif
