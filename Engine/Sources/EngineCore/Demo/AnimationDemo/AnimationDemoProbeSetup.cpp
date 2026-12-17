#include "AnimationDemoProbeSetup.h"

#include "AnimationDemoComponent.h"
#include "AnimationDemoDirectorComponent.h"

#include <PigeonBase/Object/Actor.h>
#include <PigeonBase/Object/Component/SceneComponent.h>
#include <PigeonBase/Object/Component/Primitive/SkeletalMeshComponent.h>
#include <PigeonBase/Object/World/World.h>
#include <Animation/Core/AnimationPoseMath.h>
#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{
	namespace
	{
		BOOL32 AreRotationsEquivalent(const Quaternion& InA, const Quaternion& InB)
		{
			const Quaternion Delta = Quaternion::MultiplyQuaternion(Quaternion::Inverse(InA), InB);
			return ((EMath::Abs(Delta.x) <= 1.0e-3f) && (EMath::Abs(Delta.y) <= 1.0e-3f)
				&& (EMath::Abs(Delta.z) <= 1.0e-3f)
				&& (EMath::Abs(EMath::Abs(Delta.w) - 1.0f) <= 1.0e-3f)) ? TRUE : FALSE;
		}

		BOOL32 AreScalesEquivalent(const Vector3& InA, const Vector3& InB)
		{
			return ((EMath::Abs(InA.x - InB.x) <= 1.0e-3f) && (EMath::Abs(InA.y - InB.y) <= 1.0e-3f)
				&& (EMath::Abs(InA.z - InB.z) <= 1.0e-3f)) ? TRUE : FALSE;
		}

		FLOAT ComputeSkeletonBindExtent(const ESkeleton* InSkeleton)
		{
			if ((!InSkeleton) || (InSkeleton->GetBoneCount() <= 0))
			{
				return 0.0f;
			}
			const ESkeleton::EBonePart& Bones = InSkeleton->GetBonePart();
			TArray<EBoneTransform> Pose;
			Pose.SetNum(Bones.Num());
			for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
			{
				Pose[BoneIndex] = EBoneTransform(Bones[BoneIndex].DefaultPosition
					, Bones[BoneIndex].DefaultRotation, Bones[BoneIndex].DefaultScaling);
			}
			Vector3 Min = EAnimPoseMath::GetBoneComponentPosition(*InSkeleton, Pose, 0);
			Vector3 Max = Min;
			for (INT32 BoneIndex = 1; BoneIndex < Bones.Num(); BoneIndex++)
			{
				const Vector3 Position = EAnimPoseMath::GetBoneComponentPosition(*InSkeleton, Pose, BoneIndex);
				Min = Vector3(EMath::Min(Min.x, Position.x), EMath::Min(Min.y, Position.y)
					, EMath::Min(Min.z, Position.z));
				Max = Vector3(EMath::Max(Max.x, Position.x), EMath::Max(Max.y, Position.y)
					, EMath::Max(Max.z, Position.z));
			}
			const Vector3 Span = Max - Min;
			return EMath::Max(Span.x, EMath::Max(Span.y, Span.z));
		}

		BOOL32 IsPointZero(const Vector3& InValue)
		{
			return ((EMath::Abs(InValue.x) <= 1.0e-3f) && (EMath::Abs(InValue.y) <= 1.0e-3f)
				&& (EMath::Abs(InValue.z) <= 1.0e-3f)) ? TRUE : FALSE;
		}
	}

	void FAnimationDemoProbeSetupReport::Reset()
	{
		ProbeCount = 0;
		UniqueModeCount = 0;
		UniqueIdCount = 0;
		RetargetLinkCount = 0;
		ErrorCount = 0;
		Issues.Empty();
	}

	void FAnimationDemoProbeSetupReport::AddIssue(const EString& InSubject, const EString& InMessage)
	{
		ErrorCount += 1;
		Issues.Add(FAnimationDemoProbeSetupIssue(InSubject, InMessage));
	}

	namespace EAnimationDemoProbeSetup
	{
		PAnimationDemoDirectorComponent* FindDirector(PWorld* InWorld)
		{
			if (!InWorld)
			{
				return nullptr;
			}
			const TArray<PActor*> Actors = InWorld->GetAllActors();
			for (INT32 ActorIndex = 0; ActorIndex < Actors.Num(); ActorIndex++)
			{
				PActor* Actor = Actors[ActorIndex];
				if (!Actor)
				{
					continue;
				}
				if (PAnimationDemoDirectorComponent* Director =
					Actor->FindComponent<PAnimationDemoDirectorComponent>())
				{
					return Director;
				}
			}
			return nullptr;
		}

		BOOL32 ParseProbeOrder(const EString& InLabel, INT32& OutOrder)
		{
			OutOrder = 0;
			const UINT32 LabelLength = InLabel.Length();
			if (LabelLength <= 0u)
			{
				return FALSE;
			}
			const CHAR* Text = *InLabel;
			INT32 Value = 0;
			UINT32 Index = 0u;
			for (; Index < LabelLength; Index++)
			{
				const CHAR Character = Text[Index];
				if ((Character >= '0') && (Character <= '9'))
				{
					Value = (Value * 10) + static_cast<INT32>(Character - '0');
					continue;
				}
				break;
			}
			if ((Index == 0u) || (Index >= LabelLength) || (Text[Index] != '.'))
			{
				return FALSE;
			}
			if ((Index + 1u < LabelLength) && (Text[Index + 1u] != ' '))
			{
				return FALSE;
			}
			OutOrder = Value;
			return (Value > 0) ? TRUE : FALSE;
		}

		void CollectProbes(PWorld* InWorld, TArray<PAnimationDemoComponent*>& OutProbes)
		{
			OutProbes.Empty();
			if (!InWorld)
			{
				return;
			}
			const TArray<PActor*> Actors = InWorld->GetAllActors();
			for (INT32 ActorIndex = 0; ActorIndex < Actors.Num(); ActorIndex++)
			{
				PActor* Actor = Actors[ActorIndex];
				if (!Actor)
				{
					continue;
				}
				const TArray<PAnimationDemoComponent*> Components = Actor->GetComponents<PAnimationDemoComponent>();
				for (INT32 ComponentIndex = 0; ComponentIndex < Components.Num(); ComponentIndex++)
				{
					if (Components[ComponentIndex])
					{
						OutProbes.Add(Components[ComponentIndex]);
					}
				}
			}
			// Keep label order deterministic instead of depending on world actor order.
			OutProbes.StableSort([](PAnimationDemoComponent* InA, PAnimationDemoComponent* InB) -> BOOL32
			{
				if ((!InA) || (!InB))
				{
					return (InA != nullptr) ? TRUE : FALSE;
				}
				INT32 OrderA = 0;
				INT32 OrderB = 0;
				const BOOL32 bHasOrderA = ParseProbeOrder(InA->GetLabel(), OrderA);
				const BOOL32 bHasOrderB = ParseProbeOrder(InB->GetLabel(), OrderB);
				if ((bHasOrderA != FALSE) && (bHasOrderB != FALSE))
				{
					if (OrderA != OrderB)
					{
						return (OrderA < OrderB) ? TRUE : FALSE;
					}
				}
				else if (bHasOrderA != bHasOrderB)
				{
					return (bHasOrderA != FALSE) ? TRUE : FALSE;
				}
				return (InA->GetLabel() < InB->GetLabel()) ? TRUE : FALSE;
			});
		}

		void ValidateWorldProbes(PWorld* InWorld, const TArray<PAnimationDemoComponent*>& InProbes
			, FAnimationDemoProbeSetupReport& OutReport)
		{
			OutReport.Reset();
			OutReport.ProbeCount = InProbes.Num();
			if ((!InWorld) || (InProbes.Num() <= 0))
			{
				OutReport.AddIssue(EString(PE_TEXT("AnimationDemo")), EString(PE_TEXT("No demo probes found.")));
				return;
			}
			if (!FindDirector(InWorld))
			{
				OutReport.AddIssue(EString(PE_TEXT("AnimationDemo")), EString(PE_TEXT("No director component found.")));
			}

			TArray<INT32> UniqueModes;
			TArray<EString> UniqueIds;
			TArray<EString> CalibrationKeys;
			TArray<Quaternion> CalibrationRotations;
			TArray<Vector3> CalibrationScales;
			TArray<EString> CalibrationOwners;
			TArray<INT32> SeenOrders;

			for (INT32 ProbeIndex = 0; ProbeIndex < InProbes.Num(); ProbeIndex++)
			{
				PAnimationDemoComponent* Component = InProbes[ProbeIndex];
				if (!Component)
				{
					OutReport.AddIssue(EString(PE_TEXT("Probe")), EString(PE_TEXT("Null probe component.")));
					continue;
				}
				const EString Subject = (Component->GetLabel().Length() > 0u)
					? Component->GetLabel() : Component->GetProbeId();
				PActor* OwnerActor = Component->GetOwnerActor();
				if (!OwnerActor)
				{
					OutReport.AddIssue(Subject, EString(PE_TEXT("Probe component has no owner actor.")));
					continue;
				}
				const TArray<PAnimationDemoComponent*> ActorProbeComponents =
					OwnerActor->GetComponents<PAnimationDemoComponent>();
				if (ActorProbeComponents.Num() != 1)
				{
					OutReport.AddIssue(Subject, EString(PE_TEXT("Actor must own exactly one PAnimationDemoComponent.")));
				}

				// Probe identity and display label.
				const EString& ProbeId = Component->GetProbeId();
				if (ProbeId.Length() <= 0u)
				{
					OutReport.AddIssue(Subject, EString(PE_TEXT("ProbeId is empty.")));
				}
				else
				{
					BOOL32 bDuplicateId = FALSE;
					for (INT32 IdIndex = 0; IdIndex < UniqueIds.Num(); IdIndex++)
					{
						if (UniqueIds[IdIndex] == ProbeId)
						{
							bDuplicateId = TRUE;
							break;
						}
					}
					if (bDuplicateId != FALSE)
					{
						OutReport.AddIssue(Subject, EString(PE_TEXT("Duplicate ProbeId: ")) + ProbeId);
					}
					else
					{
						UniqueIds.Add(ProbeId);
					}
				}

				const EString& Label = Component->GetLabel();
				if (Label.Length() <= 0u)
				{
					OutReport.AddIssue(Subject, EString(PE_TEXT("Display label is empty.")));
				}
				INT32 ProbeOrder = 0;
				if (ParseProbeOrder(Label, ProbeOrder) == FALSE)
				{
					OutReport.AddIssue(Subject, EString(PE_TEXT("Label must start with 'N. '.")));
				}
				else
				{
					if ((ProbeOrder < 1) || (ProbeOrder > InProbes.Num()))
					{
						OutReport.AddIssue(Subject, EString(PE_TEXT("Label order is outside 1.."))
							+ ToString(InProbes.Num()) + EString(PE_TEXT(".")));
					}
					for (INT32 OrderIndex = 0; OrderIndex < SeenOrders.Num(); OrderIndex++)
					{
						if (SeenOrders[OrderIndex] == ProbeOrder)
						{
							OutReport.AddIssue(Subject, EString(PE_TEXT("Duplicate label order: "))
								+ ToString(ProbeOrder));
							break;
						}
					}
					SeenOrders.Add(ProbeOrder);
				}

				const INT32 ModeValue = static_cast<INT32>(Component->GetMode());
				if ((ModeValue < 0) || (ModeValue >= static_cast<INT32>(EAnimationDemoMode::Count)))
				{
					OutReport.AddIssue(Subject, EString(PE_TEXT("Demo mode is outside the supported range.")));
				}
				if ((Component->GetMode() == EAnimationDemoMode::MotionMatching)
					&& (Component->GetMotionMatchingGraphName().Length() <= 0u))
				{
					OutReport.AddIssue(Subject, EString(PE_TEXT("MotionMatching probe has no MotionMatchingGraph.")));
				}
				if ((Component->GetMode() == EAnimationDemoMode::MotionMatching)
					&& (Component->IsDirectTurnWhileMoving() != FALSE))
				{
					OutReport.AddIssue(Subject, EString(PE_TEXT("MotionMatching probe must not use DirectTurnWhileMoving.")));
				}
				BOOL32 bDuplicateMode = FALSE;
				for (INT32 ModeIndex = 0; ModeIndex < UniqueModes.Num(); ModeIndex++)
				{
					if (UniqueModes[ModeIndex] == ModeValue)
					{
						bDuplicateMode = TRUE;
						break;
					}
				}
				if (bDuplicateMode != FALSE)
				{
					OutReport.AddIssue(Subject, EString(PE_TEXT("Duplicate demo mode: "))
						+ Component->GetModeName());
				}
				else
				{
					UniqueModes.Add(ModeValue);
				}

				// Probe hierarchy and transforms.
				PSceneComponent* Root = OwnerActor->GetRootComponent();
				if (!Root)
				{
					OutReport.AddIssue(Subject, EString(PE_TEXT("Probe actor has no root scene component.")));
				}
				else
				{
					const PActor* AttachedParent = OwnerActor->GetAttachedParentActor();
					if ((AttachedParent) && (AttachedParent->GetAttachedParentActor() != nullptr))
					{
						OutReport.AddIssue(Subject
							, EString(PE_TEXT("Probe actor must not be parented to another gameplay actor.")));
					}
					if (!AreScalesEquivalent(Root->GetComponentLocalScale(), Vector3::One()))
					{
						OutReport.AddIssue(Subject, EString(PE_TEXT("Probe actor root scale must be (1,1,1).")));
					}
				}

				const TArray<PSkeletalMeshComponent*> MeshComponents =
					OwnerActor->GetComponents<PSkeletalMeshComponent>();
				if (MeshComponents.Num() != 1)
				{
					OutReport.AddIssue(Subject, EString(PE_TEXT("Probe actor must own exactly one PSkeletalMeshComponent.")));
				}
				else
				{
					PSkeletalMeshComponent* Mesh = MeshComponents[0];
					if ((!Mesh) || (!Root) || (Mesh->GetParentComponent() != Root))
					{
						OutReport.AddIssue(Subject, EString(PE_TEXT("Skeletal mesh must be a direct child of the probe root.")));
					}
					if (Mesh)
					{
						if (!IsPointZero(Mesh->GetComponentLocalLocation()))
						{
							OutReport.AddIssue(Subject, EString(PE_TEXT("Skeletal mesh local location must be zero.")));
						}
						const Quaternion CalibrationRotation = Mesh->GetComponentLocalRotation();
						const Vector3 CalibrationScale = Mesh->GetComponentLocalScale();
						const FLOAT RotationLength = EMath::Sqrt((CalibrationRotation.x * CalibrationRotation.x)
							+ (CalibrationRotation.y * CalibrationRotation.y)
							+ (CalibrationRotation.z * CalibrationRotation.z)
							+ (CalibrationRotation.w * CalibrationRotation.w));
						if ((!EMath::IsFinite(RotationLength)) || (EMath::Abs(RotationLength - 1.0f) > 1.0e-2f))
						{
							OutReport.AddIssue(Subject, EString(PE_TEXT("Skeletal mesh calibration rotation is not normalized.")));
						}
						if ((!EMath::IsFinite(CalibrationScale.x)) || (!EMath::IsFinite(CalibrationScale.y))
							|| (!EMath::IsFinite(CalibrationScale.z)) || (CalibrationScale.x <= 0.0f)
							|| (CalibrationScale.y <= 0.0f) || (CalibrationScale.z <= 0.0f)
							|| (EMath::Abs(CalibrationScale.x - CalibrationScale.y) > 1.0e-3f)
							|| (EMath::Abs(CalibrationScale.x - CalibrationScale.z) > 1.0e-3f))
						{
							OutReport.AddIssue(Subject, EString(PE_TEXT("Skeletal mesh calibration scale must be uniform and positive.")));
						}
						const ESkeletonAsset* SkeletonAsset = Mesh->GetSkeletonAsset();
						const ESkeleton* Skeleton = (SkeletonAsset ? SkeletonAsset->GetStoragedResource() : nullptr);
						const FLOAT BindExtent = ComputeSkeletonBindExtent(Skeleton);
						const FLOAT MeanScale = (EMath::Abs(CalibrationScale.x) + EMath::Abs(CalibrationScale.y)
							+ EMath::Abs(CalibrationScale.z)) / 3.0f;
						const FLOAT WorldExtent = BindExtent * MeanScale;
						if ((BindExtent > 1.0e-3f) && ((WorldExtent < 10.0f) || (WorldExtent > 1000.0f)))
						{
							OutReport.AddIssue(Subject, EString(PE_TEXT("Skeletal mesh calibration scale produces an implausible world height ("))
								+ EString::FromFloat(WorldExtent) + EString(PE_TEXT(" cm).")));
						}
						const EString CalibrationKey = Mesh->GetMeshAssetName() + EString(PE_TEXT("|"))
							+ Mesh->GetSkeletonAssetName();
						INT32 CalibrationIndex = -1;
						for (INT32 KeyIndex = 0; KeyIndex < CalibrationKeys.Num(); KeyIndex++)
						{
							if (CalibrationKeys[KeyIndex] == CalibrationKey)
							{
								CalibrationIndex = KeyIndex;
								break;
							}
						}
						if (CalibrationIndex < 0)
						{
							CalibrationKeys.Add(CalibrationKey);
							CalibrationRotations.Add(Mesh->GetComponentLocalRotation());
							CalibrationScales.Add(Mesh->GetComponentLocalScale());
							CalibrationOwners.Add(Subject);
						}
						else if ((AreRotationsEquivalent(CalibrationRotations[CalibrationIndex]
								, Mesh->GetComponentLocalRotation()) == FALSE)
							|| (AreScalesEquivalent(CalibrationScales[CalibrationIndex]
								, Mesh->GetComponentLocalScale()) == FALSE))
						{
							OutReport.AddIssue(Subject, EString(PE_TEXT("Mesh transform calibration differs from probe '"))
								+ CalibrationOwners[CalibrationIndex] + EString(PE_TEXT("' for ")) + CalibrationKey);
						}
					}
				}

				// RetargetPose probes must resolve their source probe by stable id.
				if (Component->GetMode() == EAnimationDemoMode::RetargetPose)
				{
					const EString& SourceId = Component->GetRetargetSourceProbeId();
					if (SourceId.Length() <= 0u)
					{
						OutReport.AddIssue(Subject, EString(PE_TEXT("RetargetSourceProbeId is empty.")));
					}
					else
					{
						BOOL32 bResolved = FALSE;
						for (INT32 SourceIndex = 0; SourceIndex < InProbes.Num(); SourceIndex++)
						{
							PAnimationDemoComponent* Candidate = InProbes[SourceIndex];
							if ((Candidate) && (Candidate != Component)
								&& (Candidate->GetProbeId() == SourceId))
							{
								bResolved = TRUE;
								break;
							}
						}
						if (bResolved != FALSE)
						{
							OutReport.RetargetLinkCount += 1;
						}
						else
						{
							OutReport.AddIssue(Subject, EString(PE_TEXT("Retarget source probe id not found: "))
								+ SourceId);
						}
					}
				}
			}

			OutReport.UniqueModeCount = UniqueModes.Num();
			OutReport.UniqueIdCount = UniqueIds.Num();
		}

		PActor* CreateStandardSkeletalActor(PWorld* InWorld, const EString& InDebugName
			, const Vector3& InWorldLocation, const Quaternion& InWorldRotation
			, const ETransform& InMeshLocalTransform, PSkeletalMeshComponent*& OutMesh)
		{
			OutMesh = nullptr;
			if ((!InWorld) || (InDebugName.Length() <= 0u))
			{
				return nullptr;
			}
			PActor* Actor = new PActor();
			Actor->SetIsTickable(FALSE);
			Actor->SetIsTransientForLevel(TRUE);
			POBJ_DEBUGNAME_SET(Actor, *InDebugName);
			InWorld->AddActor(Actor);
			Actor->SetActorLocation(InWorldLocation);
			Actor->SetActorRotation(InWorldRotation);
			Actor->SetActorScale(Vector3::One());
			PSkeletalMeshComponent* Mesh = new PSkeletalMeshComponent();
			Actor->AddComponent(Mesh);
			Mesh->SetComponentTransform(InMeshLocalTransform);
			OutMesh = Mesh;
			return Actor;
		}
	}
}
