#include "SkeletalMeshComponent.h"
#include "../../../../../../../EngineThirdParty/JoltPhysics/Headers/PhysicsManager.h"
#include <Animation/Runtime/AnimInstance.h>
#include <Animation/Runtime/AnimationEvaluationScheduler.h>
#include <AnimationAsset/AnimationAsset.h>
#include <AnimationBlendSpaceAsset/AnimationBlendSpaceAsset.h>
#include <AnimGraphAsset/AnimGraphAsset.h>
#include <Asset/AssetLoadManager.h>
#include <Asset/AssetSourceRegistry.h>
#include <IO/FileHelper.h>
#include <Base/Timer/Timer.h>
#include <Development/Profiler.h>
#include <MeshAsset/MeshAsset.h>
#include <ShaderAsset/ShaderJobBuilder.h>
#include <MultiThread/Atomic.h>
#include <SkeletonAsset/SkeletonAsset.h>
#include <PigeonBase/Object/Controller/Controller.h>
#include <PigeonBase/Object/World/World.h>
#include <Reflection/Property.h>
#include <Renderer/RenderInterface.h>
#include <Development/EditorLogManager.h>

namespace PigeonEngine
{

	namespace EAnimationBoneLOD
	{
		INT32 ResolveLevel(const TArray<FLOAT>& InDistances, FLOAT InDistanceSquared
			, FLOAT InHysteresis, INT32 InCurrentLevel)
		{
			const INT32 LevelNum = InDistances.Num();
			if ((LevelNum <= 0) || (InDistanceSquared < 0.0f))
			{
				return 0;
			}
			const FLOAT Hysteresis = EMath::Max(InHysteresis, 0.0f);
			INT32 Level = EMath::Clamp(InCurrentLevel, 0, LevelNum);
			while (Level < LevelNum)
			{
				const FLOAT Threshold = EMath::Max(InDistances[Level] + Hysteresis, 0.0f);
				if (InDistanceSquared <= (Threshold * Threshold))
				{
					break;
				}
				Level++;
			}
			while (Level > 0)
			{
				const FLOAT Threshold = EMath::Max(InDistances[Level - 1] - Hysteresis, 0.0f);
				if (InDistanceSquared >= (Threshold * Threshold))
				{
					break;
				}
				Level--;
			}
			return Level;
		}

		INT32 ResolveDepth(const TArray<INT32>& InDepths, INT32 InLevel
			, INT32 InLegacyNearDepth, INT32 InLegacyFarDepth)
		{
			if (InDepths.Num() <= 0)
			{
				return ((InLevel <= 0) ? InLegacyNearDepth : InLegacyFarDepth);
			}
			const INT32 Level = EMath::Clamp(InLevel, 0, InDepths.Num() - 1);
			return EMath::Max(InDepths[Level], 0);
		}

		INT32 ComputeMaxBoneDepth(const ESkeleton& InSkeleton)
		{
			const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
			const INT32 BoneNum = Bones.Num();
			INT32 MaxDepth = 0;
			for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
			{
				INT32 Depth = 0;
				INT32 ParentIndex = Bones[BoneIndex].Parent;
				INT32 Guard = 0;
				while ((ParentIndex >= 0) && (ParentIndex < BoneNum) && (Guard++ < BoneNum))
				{
					Depth++;
					ParentIndex = Bones[ParentIndex].Parent;
				}
				MaxDepth = EMath::Max(MaxDepth, Depth);
			}
			return MaxDepth;
		}

		INT32 ResolveDepthFromLevel(INT32 InLevel, INT32 InMaxBoneDepth)
		{
			const INT32 Level = EMath::Clamp(InLevel, 0, MaxLevel);
			const INT32 MaxDepth = EMath::Max(InMaxBoneDepth, 0);
			if ((Level <= 0) || (MaxDepth <= 0))
			{
				return 0;
			}
			const INT32 CoreDepth = EMath::Min(3, EMath::Max(1, MaxDepth - 1));
			return EMath::Max(CoreDepth, MaxDepth - Level);
		}
	}
	namespace
	{
		struct FSkeletalMeshAssetNames
		{
			EString Mesh;
			EString Skeleton;
		};

		struct FAnimationRequest
		{
			EString Asset;
			EString Clip;
			INT32 LoopMode = static_cast<INT32>(ANIMATION_LOOP_REPEAT);
			FLOAT PlayRate = 1.0f;
		};

		struct FBlendSpacePosition
		{
			FLOAT X = 0.0f;
			FLOAT Y = 0.0f;
		};

		void SerializeSkeletalMeshAssetNames(EArchive& InArchive, const CHAR* InName, FSkeletalMeshAssetNames& InOutValue)
		{
			InArchive.BeginObject(InName);
			InArchive.SerializeString(PE_TEXT("Mesh"), InOutValue.Mesh);
			InArchive.SerializeString(PE_TEXT("Skeleton"), InOutValue.Skeleton);
			InArchive.EndObject();
		}

		void SerializeAnimationRequest(EArchive& InArchive, const CHAR* InName, FAnimationRequest& InOutValue)
		{
			InArchive.BeginObject(InName);
			InArchive.SerializeString(PE_TEXT("Asset"), InOutValue.Asset);
			InArchive.SerializeString(PE_TEXT("Clip"), InOutValue.Clip);
			SerializeEnumValue(InArchive, PE_TEXT("LoopMode"), InOutValue.LoopMode, GetClassHashCode<EAnimationLoopMode>());
			InArchive.SerializeFloat(PE_TEXT("PlayRate"), InOutValue.PlayRate);
			InArchive.EndObject();
		}

		void SerializeBlendSpacePosition(EArchive& InArchive, const CHAR* InName, FBlendSpacePosition& InOutValue)
		{
			InArchive.BeginObject(InName);
			InArchive.SerializeFloat(PE_TEXT("X"), InOutValue.X);
			InArchive.SerializeFloat(PE_TEXT("Y"), InOutValue.Y);
			InArchive.EndObject();
		}

		void RegisterBlendSpacePositionStruct()
		{
			const size_t StructHash = GetClassHashCode<FBlendSpacePosition>();
			const EString StructName(PE_TEXT("FBlendSpacePosition"));
			const UINT32 EditFlags = static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE);
			AddStructProperty(StructHash, StructName, PE_TEXT("X"), &FBlendSpacePosition::X, EditFlags);
			AddStructProperty(StructHash, StructName, PE_TEXT("Y"), &FBlendSpacePosition::Y, EditFlags);
		}

		void RegisterAnimationRequestStruct()
		{
			const size_t StructHash = GetClassHashCode<FAnimationRequest>();
			const EString StructName(PE_TEXT("FAnimationRequest"));
			const UINT32 EditFlags = static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE);
			AddStructAssetProperty(StructHash, StructName, PE_TEXT("Asset"), &FAnimationRequest::Asset, EPropertyAssetType::ANIMATION, EditFlags);
			// Typing a clip name should request once, not once per character.
			AddStructProperty(StructHash, StructName, PE_TEXT("Clip"), &FAnimationRequest::Clip,
				EditFlags | static_cast<UINT32>(EPropertyFlagsType::COMMIT_ONLY));
			AddStructEnumProperty<FAnimationRequest, EAnimationLoopMode>(StructHash, StructName, PE_TEXT("LoopMode"),
				[](const FAnimationRequest* Value) -> EAnimationLoopMode { return static_cast<EAnimationLoopMode>(Value->LoopMode); },
				[](FAnimationRequest* Value, const EAnimationLoopMode& InValue) -> void { Value->LoopMode = static_cast<INT32>(InValue); },
				EditFlags);
			// Changing the play rate calls into the animation instance; apply it on release
			// rather than every frame of a drag.
			AddStructProperty(StructHash, StructName, PE_TEXT("PlayRate"), &FAnimationRequest::PlayRate,
				EditFlags | static_cast<UINT32>(EPropertyFlagsType::COMMIT_ONLY));
		}

		void RegisterClassProperties()
		{
			const size_t ClassHash = GetClassHashCode<PSkeletalMeshComponent>();
			RegisterAnimationRequestStruct();
			RegisterBlendSpacePositionStruct();
			// Mesh and skeleton are one property: RequestSkeletalMeshAssets needs both names
			// and binds them as a pair, so separate properties would race on load order.
			AddClassPropertyCustom<PSkeletalMeshComponent, FSkeletalMeshAssetNames>(ClassHash, PE_TEXT("MeshAssets"),
				[](const PSkeletalMeshComponent* Component) -> FSkeletalMeshAssetNames
				{
					FSkeletalMeshAssetNames Names;
					Names.Mesh = Component->GetMeshAssetName();
					Names.Skeleton = Component->GetSkeletonAssetName();
					return Names;
				},
				[](PSkeletalMeshComponent* Component, const FSkeletalMeshAssetNames& Value) -> void
				{
					if ((Value.Mesh.Length() > 0u) || (Value.Skeleton.Length() > 0u))
					{
						Component->RequestSkeletalMeshAssets(Value.Mesh, Value.Skeleton, nullptr);
					}
				},
				SerializeSkeletalMeshAssetNames,
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyStructCustom<PSkeletalMeshComponent, FAnimationRequest>(ClassHash, PE_TEXT("Animation"),
				[](const PSkeletalMeshComponent* Component) -> FAnimationRequest
				{
					FAnimationRequest Request;
					Request.Asset = Component->GetAnimationAssetName();
					Request.Clip = Component->GetAnimationClipName();
					Request.LoopMode = static_cast<INT32>(Component->GetAnimationRequestedLoopMode());
					Request.PlayRate = Component->GetAnimationPlayRate();
					return Request;
				},
				[](PSkeletalMeshComponent* Component, const FAnimationRequest& Value) -> void
				{
					if (Value.Asset.Length() > 0u)
					{
						Component->RequestAnimation(Value.Asset, Value.Clip, static_cast<EAnimationLoopMode>(Value.LoopMode), Value.PlayRate);
					}
				},
				SerializeAnimationRequest,
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			// The graph itself is an asset; the level stores only its name, like UE's AnimClass
			// or Unity's AnimatorController. Runtime state (current state/time) is not persisted.
			// A blend space is the other data-driven base pose source. The asset picker reads
			// the blend space chain; position/sync are authored per component.
			AddClassAssetPropertyAccessors<PSkeletalMeshComponent>(ClassHash, PE_TEXT("BlendSpaceAsset"),
				[](const PSkeletalMeshComponent* Component) -> EString { return Component->GetBlendSpaceAssetName(); },
				[](PSkeletalMeshComponent* Component, const EString& Value) -> void { Component->RequestBlendSpace(Value); },
				EPropertyAssetType::BLEND_SPACE,
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassAssetPropertyAccessors<PSkeletalMeshComponent>(ClassHash, PE_TEXT("AnimGraphAsset"),
				[](const PSkeletalMeshComponent* Component) -> EString { return Component->GetAnimGraphAssetName(); },
				[](PSkeletalMeshComponent* Component, const EString& Value) -> void { Component->RequestAnimGraph(Value); },
				EPropertyAssetType::ANIM_GRAPH,
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyStructCustom<PSkeletalMeshComponent, FBlendSpacePosition>(ClassHash, PE_TEXT("BlendSpacePosition"),
				[](const PSkeletalMeshComponent* Component) -> FBlendSpacePosition
				{
					FBlendSpacePosition Position;
					Position.X = Component->GetBlendSpacePositionX();
					Position.Y = Component->GetBlendSpacePositionY();
					return Position;
				},
				[](PSkeletalMeshComponent* Component, const FBlendSpacePosition& Value) -> void
				{
					Component->SetBlendSpacePosition(Value.X, Value.Y);
				},
				SerializeBlendSpacePosition,
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassBoolPropertyAccessors<PSkeletalMeshComponent>(ClassHash, PE_TEXT("BlendSpaceSyncPhases"),
				[](const PSkeletalMeshComponent* Component) -> BOOL32 { return Component->IsBlendSpaceSyncPhasesEnabled(); },
				[](PSkeletalMeshComponent* Component, const BOOL32& Value) -> void { Component->SetBlendSpaceSyncPhases(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			// Procedural aim offset: a parent chain around the authored bone, driven by yaw/pitch.
			AddClassBoolPropertyAccessors<PSkeletalMeshComponent>(ClassHash, PE_TEXT("AimOffsetEnabled"),
				[](const PSkeletalMeshComponent* Component) -> BOOL32 { return Component->IsAimOffsetEnabled(); },
				[](PSkeletalMeshComponent* Component, const BOOL32& Value) -> void { Component->SetAimOffsetEnabled(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PSkeletalMeshComponent, FLOAT>(ClassHash, PE_TEXT("AimOffsetWeight"),
				[](const PSkeletalMeshComponent* Component) -> FLOAT { return Component->GetAimOffsetWeight(); },
				[](PSkeletalMeshComponent* Component, const FLOAT& Value) -> void { Component->SetAimOffsetWeight(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PSkeletalMeshComponent, FLOAT>(ClassHash, PE_TEXT("AimOffsetYaw"),
				[](const PSkeletalMeshComponent* Component) -> FLOAT { return Component->GetAimOffsetYaw(); },
				[](PSkeletalMeshComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetAimOffsetAngles(Value, Component->GetAimOffsetPitch());
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PSkeletalMeshComponent, FLOAT>(ClassHash, PE_TEXT("AimOffsetPitch"),
				[](const PSkeletalMeshComponent* Component) -> FLOAT { return Component->GetAimOffsetPitch(); },
				[](PSkeletalMeshComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetAimOffsetAngles(Component->GetAimOffsetYaw(), Value);
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PSkeletalMeshComponent, EString>(ClassHash, PE_TEXT("AimOffsetBone"),
				[](const PSkeletalMeshComponent* Component) -> EString { return Component->GetAimOffsetBone(); },
				[](PSkeletalMeshComponent* Component, const EString& Value) -> void { Component->SetAimOffsetBone(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PSkeletalMeshComponent, INT32>(ClassHash, PE_TEXT("AimOffsetChainLength"),
				[](const PSkeletalMeshComponent* Component) -> INT32 { return Component->GetAimOffsetChainLength(); },
				[](PSkeletalMeshComponent* Component, const INT32& Value) -> void { Component->SetAimOffsetChainLength(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassBoolPropertyAccessors<PSkeletalMeshComponent>(ClassHash, PE_TEXT("RootMotionEnabled"),
				[](const PSkeletalMeshComponent* Component) -> BOOL32 { return Component->IsRootMotionEnabled(); },
				[](PSkeletalMeshComponent* Component, const BOOL32& Value) -> void { Component->SetRootMotionEnabled(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PSkeletalMeshComponent, INT32>(ClassHash, PE_TEXT("RootMotionBoneIndex"),
				[](const PSkeletalMeshComponent* Component) -> INT32 { return Component->GetRootMotionBoneIndex(); },
				[](PSkeletalMeshComponent* Component, const INT32& Value) -> void { Component->SetRootMotionBoneIndex(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassBoolPropertyAccessors<PSkeletalMeshComponent>(ClassHash, PE_TEXT("BaseClipInertialization"),
				[](const PSkeletalMeshComponent* Component) -> BOOL32 { return Component->IsBaseClipInertializationEnabled(); },
				[](PSkeletalMeshComponent* Component, const BOOL32& Value) -> void { Component->SetBaseClipInertializationEnabled(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PSkeletalMeshComponent, FLOAT>(ClassHash, PE_TEXT("AnimationUpdateRate"),
				[](const PSkeletalMeshComponent* Component) -> FLOAT { return Component->GetAnimationUpdateRate(); },
				[](PSkeletalMeshComponent* Component, const FLOAT& Value) -> void { Component->SetAnimationUpdateRate(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PSkeletalMeshComponent, FLOAT>(ClassHash, PE_TEXT("AnimationLODDistance"),
				[](const PSkeletalMeshComponent* Component) -> FLOAT { return Component->GetAnimationLODDistance(); },
				[](PSkeletalMeshComponent* Component, const FLOAT& Value) -> void { Component->SetAnimationLODDistance(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PSkeletalMeshComponent, FLOAT>(ClassHash, PE_TEXT("AnimationLODRate"),
				[](const PSkeletalMeshComponent* Component) -> FLOAT { return Component->GetAnimationLODRate(); },
				[](PSkeletalMeshComponent* Component, const FLOAT& Value) -> void { Component->SetAnimationLODRate(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PSkeletalMeshComponent, INT32>(ClassHash, PE_TEXT("AnimationBoneLODLevel"),
				[](const PSkeletalMeshComponent* Component) -> INT32 { return Component->GetAnimationBoneLODLevel(); },
				[](PSkeletalMeshComponent* Component, const INT32& Value) -> void { Component->SetAnimationBoneLODLevel(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PSkeletalMeshComponent, FLOAT>(ClassHash, PE_TEXT("AnimationBoneLODDistance"),
				[](const PSkeletalMeshComponent* Component) -> FLOAT { return Component->GetAnimationBoneLODDistance(); },
				[](PSkeletalMeshComponent* Component, const FLOAT& Value) -> void { Component->SetAnimationBoneLODDistance(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PSkeletalMeshComponent, INT32>(ClassHash, PE_TEXT("AnimationBoneLODFarLevel"),
				[](const PSkeletalMeshComponent* Component) -> INT32 { return Component->GetAnimationBoneLODFarLevel(); },
				[](PSkeletalMeshComponent* Component, const INT32& Value) -> void { Component->SetAnimationBoneLODFarLevel(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PSkeletalMeshComponent, TArray<FLOAT>>(ClassHash, PE_TEXT("AnimationBoneLODDistances"),
				[](const PSkeletalMeshComponent* Component) -> TArray<FLOAT> { return Component->GetAnimationBoneLODDistances(); },
				[](PSkeletalMeshComponent* Component, const TArray<FLOAT>& Value) -> void { Component->SetAnimationBoneLODDistances(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PSkeletalMeshComponent, TArray<INT32>>(ClassHash, PE_TEXT("AnimationBoneLODLevels"),
				[](const PSkeletalMeshComponent* Component) -> TArray<INT32> { return Component->GetAnimationBoneLODLevels(); },
				[](PSkeletalMeshComponent* Component, const TArray<INT32>& Value) -> void { Component->SetAnimationBoneLODLevels(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PSkeletalMeshComponent, FLOAT>(ClassHash, PE_TEXT("AnimationBoneLODHysteresis"),
				[](const PSkeletalMeshComponent* Component) -> FLOAT { return Component->GetAnimationBoneLODHysteresis(); },
				[](PSkeletalMeshComponent* Component, const FLOAT& Value) -> void { Component->SetAnimationBoneLODHysteresis(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassBoolPropertyAccessors<PSkeletalMeshComponent>(ClassHash, PE_TEXT("InterpolateAnimationUpdates"),
				[](const PSkeletalMeshComponent* Component) -> BOOL32 { return Component->IsInterpolatingAnimationUpdates(); },
				[](PSkeletalMeshComponent* Component, const BOOL32& Value) -> void { Component->SetInterpolateAnimationUpdates(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			// Two-bone IK is component-authored data: bone names are resolved on bind, targets are
			// world-space and converted to component-local by Advance. Disabled by default.
			AddClassBoolPropertyAccessors<PSkeletalMeshComponent>(ClassHash, PE_TEXT("TwoBoneIKEnabled"),
				[](const PSkeletalMeshComponent* Component) -> BOOL32 { return Component->IsTwoBoneIKEnabled(); },
				[](PSkeletalMeshComponent* Component, const BOOL32& Value) -> void { Component->SetTwoBoneIKEnabled(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PSkeletalMeshComponent, FLOAT>(ClassHash, PE_TEXT("TwoBoneIKWeight"),
				[](const PSkeletalMeshComponent* Component) -> FLOAT { return Component->GetTwoBoneIKWeight(); },
				[](PSkeletalMeshComponent* Component, const FLOAT& Value) -> void { Component->SetTwoBoneIKWeight(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PSkeletalMeshComponent, EString>(ClassHash, PE_TEXT("TwoBoneIKUpperBone"),
				[](const PSkeletalMeshComponent* Component) -> EString { return Component->GetTwoBoneIKUpperBone(); },
				[](PSkeletalMeshComponent* Component, const EString& Value) -> void { Component->SetTwoBoneIKUpperBone(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PSkeletalMeshComponent, EString>(ClassHash, PE_TEXT("TwoBoneIKLowerBone"),
				[](const PSkeletalMeshComponent* Component) -> EString { return Component->GetTwoBoneIKLowerBone(); },
				[](PSkeletalMeshComponent* Component, const EString& Value) -> void { Component->SetTwoBoneIKLowerBone(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PSkeletalMeshComponent, EString>(ClassHash, PE_TEXT("TwoBoneIKEndBone"),
				[](const PSkeletalMeshComponent* Component) -> EString { return Component->GetTwoBoneIKEndBone(); },
				[](PSkeletalMeshComponent* Component, const EString& Value) -> void { Component->SetTwoBoneIKEndBone(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PSkeletalMeshComponent, Vector3>(ClassHash, PE_TEXT("TwoBoneIKTarget"),
				[](const PSkeletalMeshComponent* Component) -> Vector3 { return Component->GetTwoBoneIKTarget(); },
				[](PSkeletalMeshComponent* Component, const Vector3& Value) -> void { Component->SetTwoBoneIKTarget(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PSkeletalMeshComponent, Vector3>(ClassHash, PE_TEXT("TwoBoneIKPole"),
				[](const PSkeletalMeshComponent* Component) -> Vector3 { return Component->GetTwoBoneIKPole(); },
				[](PSkeletalMeshComponent* Component, const Vector3& Value) -> void { Component->SetTwoBoneIKPole(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			// Editor views onto the serialized MeshAssets pair. The pair stays the file format,
			// while the picker edits one side at a time; the request keeps the other side until
			// both names are present, then binds them together.
			const UINT32 AssetEditFlags = static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE)
				| static_cast<UINT32>(EPropertyFlagsType::EDITOR_ONLY);
			AddClassAssetPropertyAccessors<PSkeletalMeshComponent>(ClassHash, PE_TEXT("MeshAsset"),
				[](const PSkeletalMeshComponent* Component) -> EString { return Component->GetMeshAssetName(); },
				[](PSkeletalMeshComponent* Component, const EString& Value) -> void
				{
					if (Value.Length() > 0u)
					{
						Component->RequestSkeletalMeshAssets(Value, Component->GetSkeletonAssetName(), nullptr);
					}
					else
					{
						Component->ClearSkeletalMeshAssets();
					}
				},
				EPropertyAssetType::SKELETAL_MESH,
				AssetEditFlags);
			AddClassAssetPropertyAccessors<PSkeletalMeshComponent>(ClassHash, PE_TEXT("SkeletonAsset"),
				[](const PSkeletalMeshComponent* Component) -> EString { return Component->GetSkeletonAssetName(); },
				[](PSkeletalMeshComponent* Component, const EString& Value) -> void
				{
					if (Value.Length() > 0u)
					{
						Component->RequestSkeletalMeshAssets(Component->GetMeshAssetName(), Value, nullptr);
					}
					else
					{
						Component->ClearSkeletalMeshAssets();
					}
				},
				EPropertyAssetType::SKELETON,
				AssetEditFlags);
		}
	}

	// Characters whose animation Update ran since the last consume. Written and read on the
	// game thread today; atomic so a future parallel evaluation can keep the same profiling
	// hook. File-local: only ConsumeAnimatedCharacterNum publishes it.
	static TAtomic<UINT32> AnimatedCharacterNumCounter(0u);

	static void RegisterClassTypes()
	{
		RegisterClassType<PSkeletalMeshComponent, PMeshComponent>();
		RegisterClassProperties();
	}

	PE_REGISTER_CLASS_TYPE(&RegisterClassTypes);

	PSkeletalMeshComponent::PSkeletalMeshComponent()
		: MeshAsset(nullptr), SkeletonAsset(nullptr), AnimInstance(nullptr)
	{
		POBJ_DEBUGNAME_SET(this, "SkeletalMeshComponent");
		// The instance is created with the component so the animation API is always safe to
		// call, even before an asset is assigned. It is a plain runtime object, not a PObject,
		// because it does not need the object graph or a tick of its own: the component drives
		// its Update from TickRenderImpl.
		AnimInstance = new EAnimInstance();
		AnimInstance->SetSkeletalMeshComponent(this);
		AnimInstance->SetWorldQuery(this);
		RebuildBoneLODTables();
	}
	BOOL32 PSkeletalMeshComponent::RaycastGround(const Vector3& InOrigin
		, const Vector3& InDirection, FLOAT InMaxDistance, FAnimWorldRayHit& OutHit) const
	{
		OutHit = FAnimWorldRayHit();
		FPhysicsBroadPhaseLayerFilter BroadPhaseFilter(BroadPhaseLayers::NON_MOVING);
		FPhysicsQueryLayerFilter LayerFilter(Layers::NON_MOVING);
		FRayCastHit Hit;
		if (!FPhysicsManager::RaycastSingle(InOrigin, InDirection, InMaxDistance, Hit
			, BroadPhaseFilter, LayerFilter))
		{
			return FALSE;
		}
		OutHit.bHit = TRUE;
		OutHit.Position = Hit.HitPosition;
		OutHit.Normal = Hit.HitNormal;
		return TRUE;
	}

	PSkeletalMeshComponent::~PSkeletalMeshComponent()
	{
		// Cancel first so a pending worker cannot write into the bone pool or fire a commit
		// callback against this half-destroyed component while AnimInstance is deleted.
		if (AnimInstance)
		{
			FAnimationEvaluationScheduler::Get().Cancel(AnimInstance);
		}
		// The proxy belongs to the render scene and is deleted by the remove command, so the
		// component never holds a pointer to it. The animation instance is owned here.
		if (AnimInstance)
		{
			delete AnimInstance;
			AnimInstance = nullptr;
		}
	}
	const ESkinnedMeshAsset* PSkeletalMeshComponent::GetMeshAsset() const
	{
		return MeshAsset;
	}
	const EString& PSkeletalMeshComponent::GetMeshAssetName() const
	{
		if (MeshAsset)
		{
			return MeshAsset->GetAssetName();
		}
		return RequestedMeshAssetName;
	}
	const EString& PSkeletalMeshComponent::GetSkeletonAssetName() const
	{
		if (SkeletonAsset)
		{
			return SkeletonAsset->GetAssetName();
		}
		return RequestedSkeletonAssetName;
	}
	const EName& PSkeletalMeshComponent::GetRenderProxyTypeName() const
	{
		// Has to match the name RSkeletalMeshSceneProxy registers itself with, because that is
		// what the render side looks the proxy class up by.
		static const EName ProxyTypeName(PE_TEXT("SkeletalMeshPrimitive"));
		return ProxyTypeName;
	}
	void PSkeletalMeshComponent::CollectRenderAssets(FPrimitiveRenderAssetReport& InOutReport) const
	{
		// The mesh base reports the mesh and the material slots; a skinned primitive adds its
		// skeleton, which is what its skin streams are indexed against.
		PMeshComponent::CollectRenderAssets(InOutReport);
		InOutReport.SetSkeletonAsset(SkeletonAsset);
	}
	BOOL32 PSkeletalMeshComponent::BuildRenderSnapshot(FPrimitiveRenderSnapshot& OutSnapshot) const
	{
		// The snapshot reads the bone pool and interpolation history written by the commit
		// callback; wait for that commit before reading a mid-frame pose.
		if (bParallelEvaluationPending != FALSE)
		{
			WaitForAnimationEvaluation();
		}
		PE_PROFILE_SCOPE(PROFILER_SCOPE_ANIM_SNAPSHOT);

		if (!PMeshComponent::BuildRenderSnapshot(OutSnapshot))
		{
			return FALSE;
		}
		// The bone matrices are animation state, so they are re-reported with every snapshot
		// rather than cached. A compact evaluation publishes active-only matrices directly;
		// the dense pool is only read when that cache is unavailable (default pose, LOD change,
		// or a dense container).
		const FBoneContainer* Container = (AnimInstance ? &AnimInstance->GetProxy().BoneContainer : nullptr);
		const BOOL32 bCompact = ((Container) && (Container->IsValid())
			&& (Container->GetBoneNum() < Container->GetSkeletonBoneCount())) ? TRUE : FALSE;
		if (bCompact != FALSE)
		{
			const INT32 CompactNum = Container->GetBoneNum();
			const UINT32 ContainerVersion = Container->GetVersion();
			if (BoneMemoryPool.HasValidCompactPose(ContainerVersion, CompactNum))
			{
				const TArray<Matrix4x4>& CompactMatrices = BoneMemoryPool.GetCompactBoneToRootTransforms();
				const TArray<INT32>& CompactToSkeleton = BoneMemoryPool.GetCompactToSkeletonIndices();
				OutSnapshot.BoneToRootMatrices.SetNum(CompactNum);
				OutSnapshot.BoneToRootSkeletonIndices.SetNum(CompactNum);
				for (INT32 CompactIndex = 0; CompactIndex < CompactNum; CompactIndex++)
				{
					OutSnapshot.BoneToRootMatrices[CompactIndex] = CompactMatrices[CompactIndex];
					const INT32 SkeletonIndex = CompactToSkeleton[CompactIndex];
					OutSnapshot.BoneToRootSkeletonIndices[CompactIndex]
						= static_cast<USHORT>((SkeletonIndex >= 0) ? SkeletonIndex : 0);
				}
				OutSnapshot.AnimationBoneContainerVersion = ContainerVersion;
			}
			else
			{
				const TArray<Matrix4x4>& BoneToRootTransforms = BoneMemoryPool.GetBoneToRootTransforms();
				OutSnapshot.BoneToRootMatrices.SetNum(CompactNum);
				OutSnapshot.BoneToRootSkeletonIndices.SetNum(CompactNum);
				for (INT32 CompactIndex = 0; CompactIndex < CompactNum; CompactIndex++)
				{
					const INT32 SkeletonIndex = Container->GetSkeletonBoneIndex(CompactIndex);
					OutSnapshot.BoneToRootSkeletonIndices[CompactIndex] = static_cast<USHORT>((SkeletonIndex >= 0) ? SkeletonIndex : 0);
					OutSnapshot.BoneToRootMatrices[CompactIndex]
						= ((SkeletonIndex >= 0) && (SkeletonIndex < BoneToRootTransforms.Num()))
							? BoneToRootTransforms[SkeletonIndex] : Matrix4x4::Identity();
				}
				OutSnapshot.AnimationBoneContainerVersion = ContainerVersion;
			}
		}
		else
		{
			const TArray<Matrix4x4>& BoneToRootTransforms = BoneMemoryPool.GetBoneToRootTransforms();
			const UINT32 MatrixNum = BoneToRootTransforms.Num<UINT32>();
			if (MatrixNum > 0u)
			{
				OutSnapshot.BoneToRootMatrices.SetNum(MatrixNum);
				for (UINT32 MatrixIndex = 0u; MatrixIndex < MatrixNum; MatrixIndex++)
				{
					OutSnapshot.BoneToRootMatrices[MatrixIndex] = BoneToRootTransforms[MatrixIndex];
				}
			}
			OutSnapshot.BoneToRootSkeletonIndices.Empty();
			OutSnapshot.AnimationBoneContainerVersion = 0u;
		}
		OutSnapshot.AnimationBoneLODDepth = GetEffectiveAnimationBoneLODDepth();
		return TRUE;
	}
	void PSkeletalMeshComponent::SetMeshAsset(const ESkinnedMeshAsset* InMeshAsset)
	{
	MeshAsset = InMeshAsset;
	if (!!InMeshAsset)
	{
		const ESkinnedMesh* Mesh = InMeshAsset->GetStoragedResource();
#if ENGINE_EDITOR_ONLY
		PE_CHECK((ENGINE_RENDER_CORE_ERROR), ("Skinned mesh asset does not contain mesh resource."), (!!Mesh));
		if (Mesh)
#endif
		{
			SetLocalBound(Mesh->GetBoundAABB());
			SetMaterialSlotsNum(Mesh->GetSubmeshPart().Num<UINT32>());
		}
	}
	// Publish the base only after the slot count is ready, then re-resolve authoring
	// material references against the new vertex axis.
	SetMeshAssetBase(InMeshAsset);
	RefreshMaterialSlotReferences();
	// A different mesh is an asset level change: the render side re-resolves the geometry and
	// the pass slots rather than only rewriting values.
	MarkRenderChannelsDirty(PRIMITIVE_UPDATE_ASSETS);
}

BOOL32 PSkeletalMeshComponent::ResolveMaterialVertexAxis(EShaderVertexFactoryType& OutVertexFactory, EShaderVertexProfile& OutProfile) const
{
	if (!MeshAsset)
	{
		return FALSE;
	}
	const ESkinnedMesh* Mesh = MeshAsset->GetStoragedResource();
	if (!Mesh)
	{
		return FALSE;
	}
	return EShaderJobBuilder::ResolveVertexAxis(Mesh, OutVertexFactory, OutProfile);
}

	const ESkeletonAsset* PSkeletalMeshComponent::GetSkeletonAsset() const
	{
		return SkeletonAsset;
	}
	void PSkeletalMeshComponent::SetSkeletonAsset(const ESkeletonAsset* InSkeletonAsset)
	{
		BOOL32 NeedRegenerate = (SkeletonAsset != InSkeletonAsset);
		SkeletonAsset = InSkeletonAsset;
		if (NeedRegenerate)
		{
			if (!!SkeletonAsset)
			{
				if (!!MeshAsset)
				{
					MeshAsset->SetSkeleton(SkeletonAsset->GetStoragedResource());
				}
				if (SkeletonAsset->IsResourceValid())
				{
					BoneMemoryPool.GenerateFromSkeleton(SkeletonAsset->GetStoragedResource());
				}
			}
			else
			{
				BoneMemoryPool.GenerateFromSkeleton(nullptr);
			}
			// The binding resolves curve names against this skeleton, so it has to be rebuilt
			// whenever the skeleton changes, including when it is cleared. The instance keeps
			// the current clip if the new skeleton can still serve it.
			if (AnimInstance)
			{
				AnimInstance->OnSkeletonChanged();
			}
			// Reset the distance tier before rebuilding: the new skeleton has a different max
			// depth, so a stale far-tier selection would forward a threshold from the old bone
			// hierarchy. RebuildBoneLODTables applies the near level and forwards it.
			ResetBoneLODRuntimeState();
			RebuildBoneLODTables();
		}
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_ASSETS);
	}
	void PSkeletalMeshComponent::RequestSkeletalMeshAssets(const EString& InMeshAssetName, const EString& InSkeletonAssetName
		, const FAssetImportSource* InImportSource)
	{
		RequestedMeshAssetName = InMeshAssetName;
		RequestedSkeletonAssetName = InSkeletonAssetName;
		// The pair is loaded together. While one side is still empty, keep the requested names
		// so the other picker can complete the pair on the next edit instead of issuing a load
		// request for an empty asset name every frame.
		if ((InMeshAssetName.Length() == 0u) || (InSkeletonAssetName.Length() == 0u))
		{
			return;
		}
		// Copied by value: the binding outlives this call.
		FAssetImportSource ImportSource;
		if (InImportSource)
		{
			ImportSource = *InImportSource;
		}
		PSkeletalMeshComponent* Component = this;
		TFunction<BOOL32()> Step = [Component, InMeshAssetName, InSkeletonAssetName, ImportSource]() -> BOOL32
		{
			const ESkinnedMeshAsset* MeshAsset = nullptr;
			const ESkeletonAsset* SkeletonAsset = nullptr;
			// Both are asked for on every attempt, so neither asset waits for the other.
			const BOOL32 bHasMesh = EMeshAssetManager::GetManagerSingleton()->RequireLoadSkinnedMeshAsset(
				EBaseSettings::ENGINE_MESH_PATH, InMeshAssetName, MeshAsset, &ImportSource);
			const BOOL32 bHasSkeleton = ESkeletonAssetManager::GetManagerSingleton()->RequireLoadSkeletonAsset(
				EBaseSettings::ENGINE_SKELETON_PATH, InSkeletonAssetName, SkeletonAsset, &ImportSource);
			if ((!bHasMesh) || (!bHasSkeleton))
			{
				return FALSE;	// not loaded yet: the component retries on its next tick
			}
			// Order matters and the component knows it: SetSkeletonAsset is what points the mesh at its
			// skeleton and rebuilds the bone pool, so the mesh goes in first. The pool's root transform
			// is what the pool is generated against, so it is set before that happens.
			Component->GetBoneMemoryPool().SetRootTransform(Vector3::Zero(), Quaternion::Identity(), Vector3::One());
			Component->SetMeshAsset(MeshAsset);
			Component->SetSkeletonAsset(SkeletonAsset);
			return TRUE;
		};
		// Tried once here as well, so an already loaded pair is applied before this call returns.
		if (Step() == FALSE)
		{
			AddDeferredApply(static_cast<TFunction<BOOL32()>&&>(Step));
		}
	}

	void PSkeletalMeshComponent::ClearSkeletalMeshAssets()
	{
		RequestedMeshAssetName = EString();
		RequestedSkeletonAssetName = EString();
		SetMeshAsset(nullptr);
		SetSkeletonAsset(nullptr);
		SetLocalBound(EBoundAABB(Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 0.0f), FALSE));
		SetMaterialSlotsNum(0u);
	}

	// Animation START
	const ESkeletonAnimationAsset* PSkeletalMeshComponent::GetAnimationAsset() const
	{
		return (AnimInstance ? AnimInstance->GetAnimationAsset() : nullptr);
	}
	EAnimInstance* PSkeletalMeshComponent::GetAnimInstance() const
	{
		return AnimInstance;
	}
	FDelegateHandle PSkeletalMeshComponent::AddAnimNotifyListener(const TFunction<void(const FAnimNotifyEvent&, EAnimNotifyPhase)>& InListener)
	{
		return (AnimInstance ? AnimInstance->OnAnimNotify.Add(InListener) : 0u);
	}
	BOOL32 PSkeletalMeshComponent::RemoveAnimNotifyListener(const FDelegateHandle& InHandle)
	{
		return ((AnimInstance && (InHandle != 0u)) ? AnimInstance->OnAnimNotify.Remove(InHandle) : FALSE);
	}
	BOOL32 PSkeletalMeshComponent::SetAnimationAsset(const ESkeletonAnimationAsset* InAnimationAsset)
	{
		return (AnimInstance ? AnimInstance->SetAnimationAsset(InAnimationAsset) : FALSE);
	}
	void PSkeletalMeshComponent::RequestAnimationAsset(const EString& InAnimationAssetName
		, const FAssetImportSource* InImportSource, BOOL32 bInAutoPlayFirstClip)
	{
		// Copied by value: the request outlives this call.
		FAssetImportSource ImportSource;
		if (InImportSource)
		{
			ImportSource = *InImportSource;
		}

		PSkeletalMeshComponent* Component = this;
		TFunction<BOOL32()> Step = [Component, InAnimationAssetName, ImportSource, bInAutoPlayFirstClip]() -> BOOL32
		{
			const ESkeletonAnimationAsset* LoadedAsset = nullptr;
			const BOOL32 bHasAnimation = EAnimationManager::GetManagerSingleton()->RequireLoadSkeletonAnimationAsset(
				EBaseSettings::ENGINE_ANIMATION_PATH, InAnimationAssetName, LoadedAsset, &ImportSource);
			if (!bHasAnimation)
			{
				return FALSE;
			}
			// A binding needs both sides. The mesh/skeleton request is retried on its own, so
			// waiting here is enough; this step simply runs again next frame.
			if (!Component->GetSkeletonAsset())
			{
				return FALSE;
			}
			// The bind can still fail when the animation and the skeleton share no bone at all.
			// The asset is remembered either way, so a later skeleton swap can retry it, but
			// the deferred step is done: retrying an incompatible pair every frame would not
			// change the answer.
			const BOOL32 bBound = Component->SetAnimationAsset(LoadedAsset);
			// The animation asset may only supply clips to a bound state machine. Auto-playing
			// clip 0 here would race the machine's entry state and, for a graph-state machine,
			// take the base pose back from it.
			if ((bBound) && (bInAutoPlayFirstClip) && (!Component->GetAnimGraph()))
			{
				Component->PlayAnimation(0);
			}
			return TRUE;
		};

		// Tried once here as well, so an already loaded asset and skeleton bind before this
		// call returns.
		if (Step() == FALSE)
		{
			AddDeferredApply(static_cast<TFunction<BOOL32()>&&>(Step));
		}
	}
	void PSkeletalMeshComponent::RequestAnimation(const EString& InAnimationAssetName, const EString& InClipName
		, EAnimationLoopMode InLoopMode, FLOAT InPlayRate)
	{
		RequestedAnimationAssetName = InAnimationAssetName;
		RequestedAnimationClipName = InClipName;
		RequestedAnimationLoopMode = InLoopMode;
		RequestedAnimationPlayRate = InPlayRate;
		// With a named clip the request must not auto-play clip 0: the deferred step below
		// selects the authored clip once the asset is bound.
		RequestAnimationAsset(InAnimationAssetName, nullptr, (InClipName.Length() == 0u) ? TRUE : FALSE);

		PSkeletalMeshComponent* Component = this;
		TFunction<BOOL32()> Step = [Component, InClipName, InLoopMode, InPlayRate]() -> BOOL32
		{
			if (!Component->GetAnimationAsset())
			{
				return FALSE;
			}
			if (Component->GetAnimGraph())
			{
				// The graph owns which clip plays; the level's Animation.Clip only names
				// the asset the graph resolves against.
				return TRUE;
			}
			if (InClipName.Length() == 0u)
			{
				// The asset request auto-played clip 0; only the exact loop mode is left.
				Component->SetAnimationLoopMode(InLoopMode);
				return TRUE;
			}
			if (!Component->PlayAnimation(InClipName, TRUE, InPlayRate, 0.0f))
			{
				PE_LOG_WARN(EString(PE_TEXT("Skeletal mesh: animation clip not found: ")) + InClipName);
				return TRUE;	// the asset is there; retrying would give the same answer
			}
			Component->SetAnimationLoopMode(InLoopMode);
			return TRUE;
		};
		if (Step() == FALSE)
		{
			AddDeferredApply(static_cast<TFunction<BOOL32()>&&>(Step));
		}
	}
	EString PSkeletalMeshComponent::GetAnimationAssetName() const
	{
		const ESkeletonAnimationAsset* AnimationAsset = GetAnimationAsset();
		return AnimationAsset ? AnimationAsset->GetAssetName() : RequestedAnimationAssetName;
	}
	EString PSkeletalMeshComponent::GetAnimationClipName() const
	{
		const ESkeletonAnimationClip* Clip = AnimInstance ? AnimInstance->GetCurrentClip() : nullptr;
		return Clip ? Clip->ClipName : RequestedAnimationClipName;
	}
	EAnimationLoopMode PSkeletalMeshComponent::GetAnimationRequestedLoopMode() const
	{
		return AnimInstance ? AnimInstance->GetLoopMode() : RequestedAnimationLoopMode;
	}
	FLOAT PSkeletalMeshComponent::GetAnimationPlayRate() const
	{
		return AnimInstance ? AnimInstance->GetPlayRate() : RequestedAnimationPlayRate;
	}
	FLOAT PSkeletalMeshComponent::GetAnimationCurveValue(const EString& InName) const
	{
		return (AnimInstance ? AnimInstance->GetCurveValue(InName) : 0.0f);
	}
	BOOL32 PSkeletalMeshComponent::PlayAnimation(const EString& InClipName, BOOL32 InIsLoop, FLOAT InPlayRate, FLOAT InFadeSeconds)
	{
		return (AnimInstance ? AnimInstance->Play(InClipName, InIsLoop, InPlayRate, InFadeSeconds) : FALSE);
	}
	BOOL32 PSkeletalMeshComponent::PlayAnimation(INT32 InClipIndex, BOOL32 InIsLoop, FLOAT InPlayRate, FLOAT InFadeSeconds)
	{
		return (AnimInstance ? AnimInstance->Play(InClipIndex, InIsLoop, InPlayRate, InFadeSeconds) : FALSE);
	}
	void PSkeletalMeshComponent::PauseAnimation()
	{
		if (AnimInstance)
		{
			AnimInstance->Pause();
		}
	}
	void PSkeletalMeshComponent::ResumeAnimation()
	{
		if (AnimInstance)
		{
			AnimInstance->Resume();
		}
	}
	void PSkeletalMeshComponent::StopAnimation()
	{
		if (AnimInstance)
		{
			AnimInstance->Stop();
		}
	}
	void PSkeletalMeshComponent::SetAnimationPlayRate(FLOAT InPlayRate)
	{
		if (AnimInstance)
		{
			AnimInstance->SetPlayRate(InPlayRate);
		}
	}
	void PSkeletalMeshComponent::SetAnimationLoop(BOOL32 InIsLoop)
	{
		if (AnimInstance)
		{
			AnimInstance->SetLoop(InIsLoop);
		}
	}
	void PSkeletalMeshComponent::SetAnimationLoopMode(EAnimationLoopMode InLoopMode)
	{
		if (AnimInstance)
		{
			AnimInstance->SetLoopMode(InLoopMode);
		}
	}
	EAnimationLoopMode PSkeletalMeshComponent::GetAnimationLoopMode() const
	{
		return (AnimInstance ? AnimInstance->GetLoopMode() : ANIMATION_LOOP_ONCE);
	}
	void PSkeletalMeshComponent::SetAnimationPositionSeconds(FLOAT InPositionSeconds)
	{
		if (AnimInstance)
		{
			AnimInstance->SetPositionSeconds(InPositionSeconds);
		}
	}
	// Animation END

	// State machine START



	BOOL32 PSkeletalMeshComponent::SetAnimationFloat(const EString& InName, FLOAT InValue)
	{
		return (AnimInstance ? AnimInstance->SetFloat(InName, InValue) : FALSE);
	}
	BOOL32 PSkeletalMeshComponent::SetAnimationBool(const EString& InName, BOOL32 InValue)
	{
		return (AnimInstance ? AnimInstance->SetBool(InName, InValue) : FALSE);
	}
	BOOL32 PSkeletalMeshComponent::SetAnimationTrigger(const EString& InName)
	{
		return (AnimInstance ? AnimInstance->SetTrigger(InName) : FALSE);
	}
	FLOAT PSkeletalMeshComponent::GetAnimationFloat(const EString& InName) const
	{
		return (AnimInstance ? AnimInstance->GetFloat(InName) : 0.0f);
	}
	BOOL32 PSkeletalMeshComponent::GetAnimationBool(const EString& InName) const
	{
		return (AnimInstance ? AnimInstance->GetBool(InName) : FALSE);
	}
	BOOL32 PSkeletalMeshComponent::SetAnimationVector(const EString& InName, const Vector3& InValue)
	{
		return (AnimInstance ? AnimInstance->SetVector(InName, InValue) : FALSE);
	}
	BOOL32 PSkeletalMeshComponent::SetAnimationEnum(const EString& InName, INT32 InValue)
	{
		return (AnimInstance ? AnimInstance->SetEnum(InName, InValue) : FALSE);
	}
	Vector3 PSkeletalMeshComponent::GetAnimationVector(const EString& InName) const
	{
		return (AnimInstance ? AnimInstance->GetVector(InName) : Vector3::Zero());
	}
	INT32 PSkeletalMeshComponent::GetAnimationEnum(const EString& InName) const
	{
		return (AnimInstance ? AnimInstance->GetEnum(InName) : 0);
	}
	BOOL32 PSkeletalMeshComponent::IsTwoBoneIKEnabled() const
	{
		return (AnimInstance ? AnimInstance->IsTwoBoneIKEnabled() : FALSE);
	}
	void PSkeletalMeshComponent::SetTwoBoneIKEnabled(BOOL32 InIsEnabled)
	{
		if (AnimInstance)
		{
			AnimInstance->SetTwoBoneIKEnabled(InIsEnabled);
		}
	}
	FLOAT PSkeletalMeshComponent::GetTwoBoneIKWeight() const
	{
		return (AnimInstance ? AnimInstance->GetTwoBoneIKWeight() : 1.0f);
	}
	void PSkeletalMeshComponent::SetTwoBoneIKWeight(FLOAT InWeight)
	{
		if (AnimInstance)
		{
			AnimInstance->SetTwoBoneIKWeight(InWeight);
		}
	}
	EString PSkeletalMeshComponent::GetTwoBoneIKUpperBone() const
	{
		return (AnimInstance ? AnimInstance->GetTwoBoneIKUpperBone() : EString());
	}
	EString PSkeletalMeshComponent::GetTwoBoneIKLowerBone() const
	{
		return (AnimInstance ? AnimInstance->GetTwoBoneIKLowerBone() : EString());
	}
	EString PSkeletalMeshComponent::GetTwoBoneIKEndBone() const
	{
		return (AnimInstance ? AnimInstance->GetTwoBoneIKEndBone() : EString());
	}
	void PSkeletalMeshComponent::SetTwoBoneIKUpperBone(const EString& InBoneName)
	{
		if (AnimInstance)
		{
			AnimInstance->SetTwoBoneIKUpperBone(InBoneName);
		}
	}
	void PSkeletalMeshComponent::SetTwoBoneIKLowerBone(const EString& InBoneName)
	{
		if (AnimInstance)
		{
			AnimInstance->SetTwoBoneIKLowerBone(InBoneName);
		}
	}
	void PSkeletalMeshComponent::SetTwoBoneIKEndBone(const EString& InBoneName)
	{
		if (AnimInstance)
		{
			AnimInstance->SetTwoBoneIKEndBone(InBoneName);
		}
	}
	Vector3 PSkeletalMeshComponent::GetTwoBoneIKTarget() const
	{
		return (AnimInstance ? AnimInstance->GetTwoBoneIKTarget() : Vector3::Zero());
	}
	Vector3 PSkeletalMeshComponent::GetTwoBoneIKPole() const
	{
		return (AnimInstance ? AnimInstance->GetTwoBoneIKPole() : Vector3::Zero());
	}
	void PSkeletalMeshComponent::SetTwoBoneIKTarget(const Vector3& InWorldLocation)
	{
		if (AnimInstance)
		{
			AnimInstance->SetTwoBoneIKTarget(InWorldLocation);
		}
	}
	void PSkeletalMeshComponent::SetTwoBoneIKPole(const Vector3& InWorldLocation)
	{
		if (AnimInstance)
		{
			AnimInstance->SetTwoBoneIKPole(InWorldLocation);
		}
	}
	// State machine END

	// Blend space START
	BOOL32 PSkeletalMeshComponent::SetBlendSpace(const EAnimBlendSpace* InBlendSpace)
	{
		return (AnimInstance ? AnimInstance->SetBlendSpace(InBlendSpace) : FALSE);
	}
	void PSkeletalMeshComponent::ClearBlendSpace()
	{
		BoundBlendSpaceAssetName = EString();
		if (AnimInstance)
		{
			AnimInstance->ClearBlendSpace();
		}
	}
	const EAnimBlendSpace* PSkeletalMeshComponent::GetBlendSpace() const
	{
		return (AnimInstance ? AnimInstance->GetBlendSpace() : nullptr);
	}
	void PSkeletalMeshComponent::SetBlendSpacePosition(FLOAT InX, FLOAT InY)
	{
		RequestedBlendSpaceX = InX;
		RequestedBlendSpaceY = InY;
		if (AnimInstance)
		{
			AnimInstance->SetBlendSpacePosition(InX, InY);
		}
	}
	FLOAT PSkeletalMeshComponent::GetBlendSpacePositionX() const
	{
		return (((AnimInstance) && (AnimInstance->HasBlendSpace())) ? AnimInstance->GetBlendSpacePositionX() : RequestedBlendSpaceX);
	}
	FLOAT PSkeletalMeshComponent::GetBlendSpacePositionY() const
	{
		return (((AnimInstance) && (AnimInstance->HasBlendSpace())) ? AnimInstance->GetBlendSpacePositionY() : RequestedBlendSpaceY);
	}
	void PSkeletalMeshComponent::SetBlendSpaceSyncPhases(BOOL32 InIsEnabled)
	{
		bRequestedBlendSpaceSync = ((InIsEnabled != FALSE) ? TRUE : FALSE);
		if (AnimInstance)
		{
			AnimInstance->SetBlendSpaceSyncPhases(bRequestedBlendSpaceSync);
		}
	}
	BOOL32 PSkeletalMeshComponent::IsBlendSpaceSyncPhasesEnabled() const
	{
		return (((AnimInstance) && (AnimInstance->HasBlendSpace()))
			? AnimInstance->IsBlendSpaceSyncPhasesEnabled() : bRequestedBlendSpaceSync);
	}
	EString PSkeletalMeshComponent::GetBlendSpaceAssetName() const
	{
		return (RequestedBlendSpaceAssetName.Length() > 0u) ? RequestedBlendSpaceAssetName : BoundBlendSpaceAssetName;
	}
	void PSkeletalMeshComponent::ApplyBlendSpaceState()
	{
		if (AnimInstance)
		{
			AnimInstance->SetBlendSpacePosition(RequestedBlendSpaceX, RequestedBlendSpaceY);
			AnimInstance->SetBlendSpaceSyncPhases(bRequestedBlendSpaceSync);
		}
	}
	void PSkeletalMeshComponent::RequestBlendSpace(const EString& InBlendSpaceAssetName)
	{
		RequestedBlendSpaceAssetName = InBlendSpaceAssetName;
		BoundBlendSpaceAssetName = EString();
		bBlendSpaceImportAttempted = FALSE;
		bBlendSpaceLoadRequested = FALSE;
		BlendSpaceLoadWaitFrames = 0;
		BlendSpaceSampleImportAttempted.Empty();
		if (InBlendSpaceAssetName.Length() == 0u)
		{
			ClearBlendSpace();
			return;
		}

		PSkeletalMeshComponent* Component = this;
		TFunction<BOOL32()> Step = [Component, InBlendSpaceAssetName]() -> BOOL32
		{
			if (Component->RequestedBlendSpaceAssetName != InBlendSpaceAssetName)
			{
				return TRUE;
			}
			EAnimBlendSpaceManager* Manager = EAnimBlendSpaceManager::GetManagerSingleton();
			const EAnimBlendSpaceAsset* BlendSpaceAsset = Manager->FindBlendSpaceAsset(
				EBaseSettings::ENGINE_BLEND_SPACE_PATH, InBlendSpaceAssetName);
#if ENGINE_EDITOR_ONLY
			if ((!BlendSpaceAsset) && (Component->bBlendSpaceImportAttempted == FALSE))
			{
				const EString AssetPath = EString(EBaseSettings::ENGINE_BLEND_SPACE_PATH)
					+ InBlendSpaceAssetName + EString(PE_TEXT(".PAsset"));
				if (!EFileHelper::IsFileExists(AssetPath))
				{
					Component->bBlendSpaceImportAttempted = TRUE;
					FAssetImportSource ImportSource;
					if (EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::BLEND_SPACE, InBlendSpaceAssetName, ImportSource))
					{
						const EString JsonPath = ImportSource.ImportPath + ImportSource.ImportName
							+ EString(PE_TEXT(".")) + ImportSource.ImportFileType;
						if (Manager->ImportBlendSpace(InBlendSpaceAssetName, JsonPath
							, EBaseSettings::ENGINE_BLEND_SPACE_PATH))
						{
							BlendSpaceAsset = Manager->FindBlendSpaceAsset(
								EBaseSettings::ENGINE_BLEND_SPACE_PATH, InBlendSpaceAssetName);
						}
					}
				}
			}
#endif
			if (!BlendSpaceAsset)
			{
				if (Component->bBlendSpaceLoadRequested == FALSE)
				{
					const EAnimBlendSpaceAsset* LoadedAsset = nullptr;
					Manager->RequireLoadBlendSpaceAsset(EBaseSettings::ENGINE_BLEND_SPACE_PATH
						, InBlendSpaceAssetName, LoadedAsset);
					Component->bBlendSpaceLoadRequested = TRUE;
					Component->BlendSpaceLoadWaitFrames = 0;
					return FALSE;
				}
				Component->BlendSpaceLoadWaitFrames += 1;
				if (Component->BlendSpaceLoadWaitFrames > 600)
				{
					PE_LOG_WARN(EString(PE_TEXT("Skeletal mesh: blend space asset missing: "))
						+ InBlendSpaceAssetName);
					return TRUE;
				}
				return FALSE;
			}
			const EAnimBlendSpace* BlendSpace = BlendSpaceAsset->GetStoragedResource();
			if (!BlendSpace)
			{
				PE_LOG_WARN(EString(PE_TEXT("Skeletal mesh: blend space asset has no resource: "))
					+ InBlendSpaceAssetName);
				return TRUE;
			}

			for (INT32 SampleIndex = 0; SampleIndex < BlendSpace->Samples.Num(); SampleIndex++)
			{
				const EString& SampleAssetName = BlendSpace->GetSampleAnimationAssetName(SampleIndex);
				if (SampleAssetName.Length() <= 0u)
				{
					PE_LOG_WARN(EString(PE_TEXT("Skeletal mesh: blend space sample has no animation asset: "))
						+ InBlendSpaceAssetName);
					return TRUE;
				}
				const EString SampleFullPath = EString(EBaseSettings::ENGINE_ANIMATION_PATH)
					+ SampleAssetName + EString(PE_TEXT(".PAsset"));
				const ESkeletonAnimationAsset* SampleAsset
					= EAnimationManager::GetManagerSingleton()->FindSkeletonAnimationAsset(SampleFullPath);
				if (!SampleAsset)
				{
					if (!EFileHelper::IsFileExists(SampleFullPath))
					{
#if ENGINE_EDITOR_ONLY
						if (Component->BlendSpaceSampleImportAttempted.Contains(SampleAssetName) == FALSE)
						{
							Component->BlendSpaceSampleImportAttempted.Add(SampleAssetName);
							FAssetImportSource ImportSource;
							if (EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::ANIMATION
								, SampleAssetName, ImportSource))
							{
								const EString AnimJsonPath = ImportSource.ImportPath + ImportSource.ImportName
									+ EString(PE_TEXT(".")) + ImportSource.ImportFileType;
								EAnimationManager::GetManagerSingleton()->ImportSkeletonAnimation(
									SampleAssetName, AnimJsonPath, EBaseSettings::ENGINE_ANIMATION_PATH
									, ImportSource.SkeletonName, ImportSource.RootBoneName, ImportSource.ClipName
									, ImportSource.bReduceAnimationKeys, ImportSource.bQuantizeAnimationKeys
									, ImportSource.Tags, ImportSource.QuantizeBits, ImportSource.bStripRootTranslation
									, ImportSource.ImportBoneLODDepth, ImportSource.SyncMarkers);
							}
						}
#endif
						if (!EFileHelper::IsFileExists(SampleFullPath))
						{
							PE_LOG_WARN(EString(PE_TEXT("Skeletal mesh: blend space sample animation missing: "))
								+ SampleAssetName + EString(PE_TEXT(" (blend space '"))
								+ InBlendSpaceAssetName + EString(PE_TEXT("')")));
							return TRUE;
						}
					}
					FAssetImportSource SampleImportSource;
					const FAssetImportSource* SampleImportSourcePtr = nullptr;
#if ENGINE_EDITOR_ONLY
					if (EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::ANIMATION
						, SampleAssetName, SampleImportSource))
					{
						SampleImportSourcePtr = &SampleImportSource;
					}
#endif
					if (!EAnimationManager::GetManagerSingleton()->RequireLoadSkeletonAnimationAsset(
						EBaseSettings::ENGINE_ANIMATION_PATH, SampleAssetName, SampleAsset
						, SampleImportSourcePtr, nullptr) || (!SampleAsset))
					{
						return FALSE;
					}
				}
			}

			// The sample bindings need the component's skeleton.
			if (!Component->GetSkeletonAsset())
			{
				return FALSE;
			}
			if (!Component->SetBlendSpace(BlendSpace))
			{
				PE_LOG_WARN(EString(PE_TEXT("Skeletal mesh: blend space did not bind: ")) + InBlendSpaceAssetName);
				return TRUE;
			}
			Component->BoundBlendSpaceAssetName = InBlendSpaceAssetName;
			Component->ApplyBlendSpaceState();
			PE_LOG_LOG(EString(PE_TEXT("Skeletal mesh: blend space bound: ")) + InBlendSpaceAssetName);
			return TRUE;
		};
		if (Step() == FALSE)
		{
			AddDeferredApply(static_cast<TFunction<BOOL32()>&&>(Step));
		}
	}
	// Blend space END

	// Animation layers START
	BOOL32 PSkeletalMeshComponent::SetAnimationLayer(const EString& InClipName
		, const TArray<EString>& InBoneNames, FLOAT InWeight, EAnimationLoopMode InLoopMode)
	{
		return (AnimInstance ? AnimInstance->SetAnimationLayer(InClipName, InBoneNames, InWeight, InLoopMode) : FALSE);
	}
	void PSkeletalMeshComponent::ClearAnimationLayer()
	{
		if (AnimInstance)
		{
			AnimInstance->ClearAnimationLayer();
		}
	}
	void PSkeletalMeshComponent::SetAnimationLayerWeight(FLOAT InWeight)
	{
		if (AnimInstance)
		{
			AnimInstance->SetAnimationLayerWeight(InWeight);
		}
	}
	BOOL32 PSkeletalMeshComponent::HasAnimationLayer() const
	{
		return (AnimInstance ? AnimInstance->HasAnimationLayer() : FALSE);
	}
	BOOL32 PSkeletalMeshComponent::SetAdditiveAnimationLayer(const EString& InClipName
		, const EString& InReferenceClipName, const TArray<EString>& InBoneNames, FLOAT InWeight)
	{
		return (AnimInstance ? AnimInstance->SetAdditiveAnimationLayer(InClipName, InReferenceClipName
			, InBoneNames, InWeight) : FALSE);
	}
	void PSkeletalMeshComponent::ClearAdditiveAnimationLayer()
	{
		if (AnimInstance)
		{
			AnimInstance->ClearAdditiveAnimationLayer();
		}
	}
	void PSkeletalMeshComponent::SetAdditiveAnimationLayerWeight(FLOAT InWeight)
	{
		if (AnimInstance)
		{
			AnimInstance->SetAdditiveAnimationLayerWeight(InWeight);
		}
	}
	BOOL32 PSkeletalMeshComponent::HasAdditiveAnimationLayer() const
	{
		return (AnimInstance ? AnimInstance->HasAdditiveAnimationLayer() : FALSE);
	}
	void PSkeletalMeshComponent::SetAimOffsetEnabled(BOOL32 InIsEnabled)
	{
		if (AnimInstance)
		{
			AnimInstance->SetAimOffsetEnabled(InIsEnabled);
		}
	}
	BOOL32 PSkeletalMeshComponent::IsAimOffsetEnabled() const
	{
		return (AnimInstance ? AnimInstance->IsAimOffsetEnabled() : FALSE);
	}
	void PSkeletalMeshComponent::SetAimOffsetWeight(FLOAT InWeight)
	{
		if (AnimInstance)
		{
			AnimInstance->SetAimOffsetWeight(InWeight);
		}
	}
	FLOAT PSkeletalMeshComponent::GetAimOffsetWeight() const
	{
		return (AnimInstance ? AnimInstance->GetAimOffsetWeight() : 1.0f);
	}
	void PSkeletalMeshComponent::SetAimOffsetAngles(FLOAT InYawDegrees, FLOAT InPitchDegrees)
	{
		if (AnimInstance)
		{
			AnimInstance->SetAimOffsetAngles(InYawDegrees, InPitchDegrees);
		}
	}
	FLOAT PSkeletalMeshComponent::GetAimOffsetYaw() const
	{
		return (AnimInstance ? AnimInstance->GetAimOffsetYaw() : 0.0f);
	}
	FLOAT PSkeletalMeshComponent::GetAimOffsetPitch() const
	{
		return (AnimInstance ? AnimInstance->GetAimOffsetPitch() : 0.0f);
	}
	void PSkeletalMeshComponent::SetAimOffsetBone(const EString& InBoneName)
	{
		if (AnimInstance)
		{
			AnimInstance->SetAimOffsetBone(InBoneName);
		}
	}
	EString PSkeletalMeshComponent::GetAimOffsetBone() const
	{
		return (AnimInstance ? AnimInstance->GetAimOffsetBone() : EString());
	}
	void PSkeletalMeshComponent::SetAimOffsetChainLength(INT32 InLength)
	{
		if (AnimInstance)
		{
			AnimInstance->SetAimOffsetChainLength(InLength);
		}
	}
	INT32 PSkeletalMeshComponent::GetAimOffsetChainLength() const
	{
		return (AnimInstance ? AnimInstance->GetAimOffsetChainLength() : 2);
	}
	// Animation layers END

	// Anim graph START
	BOOL32 PSkeletalMeshComponent::SetAnimGraph(const EAnimGraph* InAnimGraph)
	{
		return (AnimInstance ? AnimInstance->SetAnimGraph(InAnimGraph) : FALSE);
	}
	void PSkeletalMeshComponent::ClearAnimGraph()
	{
		BoundAnimGraphAssetName = EString();
		if (AnimInstance)
		{
			AnimInstance->ClearAnimGraph();
		}
	}
	const EAnimGraph* PSkeletalMeshComponent::GetAnimGraph() const
	{
		return (AnimInstance ? AnimInstance->GetAnimGraph() : nullptr);
	}
	EString PSkeletalMeshComponent::GetAnimGraphAssetName() const
	{
		return (RequestedAnimGraphAssetName.Length() > 0u) ? RequestedAnimGraphAssetName : BoundAnimGraphAssetName;
	}
	BOOL32 PSkeletalMeshComponent::SetRetargetSourcePose(const ESkeleton* InSkeleton, const FAnimPose& InPose)
	{
		if (!AnimInstance)
		{
			return FALSE;
		}
		AnimInstance->SetRetargetSourcePose(InSkeleton, InPose);
		return TRUE;
	}
	void PSkeletalMeshComponent::ClearRetargetSourcePose()
	{
		if (AnimInstance)
		{
			AnimInstance->ClearRetargetSourcePose();
		}
	}
#if ENGINE_EDITOR_ONLY
	void PSkeletalMeshComponent::SetPreviewSkeletonOverride(const EString& InSkeletonName, const ESkeleton* InSkeleton)
	{
		if (AnimInstance)
		{
			AnimInstance->SetPreviewSkeletonOverride(InSkeletonName, InSkeleton);
		}
	}
	void PSkeletalMeshComponent::SetPreviewRetargetOverride(const EString& InAssetName, const EAnimRetarget* InRetarget)
	{
		if (AnimInstance)
		{
			AnimInstance->SetPreviewRetargetOverride(InAssetName, InRetarget);
		}
	}
	void PSkeletalMeshComponent::SetPreviewAnimationOverride(const EString& InAssetName, const ESkeletonAnimation* InAnimation)
	{
		if (AnimInstance)
		{
			AnimInstance->SetPreviewAnimationOverride(InAssetName, InAnimation);
		}
	}
	void PSkeletalMeshComponent::ClearPreviewGraphOverrides()
	{
		if (AnimInstance)
		{
			AnimInstance->ClearPreviewGraphOverrides();
		}
	}
#endif
	BOOL32 PSkeletalMeshComponent::SetMotionMatchingInput(const Vector3& InDesiredVelocityLocal
		, FLOAT InDesiredYawRate)
	{
		if (!AnimInstance)
		{
			return FALSE;
		}
		AnimInstance->SetMotionMatchingInput(InDesiredVelocityLocal, InDesiredYawRate);
		return TRUE;
	}
	void PSkeletalMeshComponent::ClearMotionMatchingInput()
	{
		if (AnimInstance)
		{
			AnimInstance->ClearMotionMatchingInput();
		}
	}
	BOOL32 PSkeletalMeshComponent::HasMotionMatchingInput() const
	{
		return ((AnimInstance) && (AnimInstance->HasMotionMatchingInput())) ? TRUE : FALSE;
	}
	void PSkeletalMeshComponent::SetMotionMatchingIntent(const FMotionMatchingIntent& InIntent)
	{
		if (AnimInstance)
		{
			AnimInstance->SetMotionMatchingIntent(InIntent);
		}
	}
	void PSkeletalMeshComponent::ClearMotionMatchingIntent()
	{
		if (AnimInstance)
		{
			AnimInstance->ClearMotionMatchingIntent();
		}
	}
	void PSkeletalMeshComponent::RequestAnimGraph(const EString& InAnimGraphAssetName)
	{
		const BOOL32 bHadGraph = (((RequestedAnimGraphAssetName.Length() > 0u)
			|| (BoundAnimGraphAssetName.Length() > 0u) || (GetAnimGraph() != nullptr)) ? TRUE : FALSE);
		RequestedAnimGraphAssetName = InAnimGraphAssetName;
		BoundAnimGraphAssetName = EString();
		bAnimGraphImportAttempted = FALSE;
		bAnimGraphLoadRequested = FALSE;
		AnimGraphLoadWaitFrames = 0;
		bAnimGraphAnimationAssetRequested = FALSE;
		if (InAnimGraphAssetName.Length() == 0u)
		{
			// An empty AnimGraph property on a component that never had a graph must not touch
			// the anim instance: clearing there would also reset a bound state machine's
			// parameter block, because both share the instance's parameter storage.
			if (bHadGraph)
			{
				ClearAnimGraph();
			}
			return;
		}

		PSkeletalMeshComponent* Component = this;
		TFunction<BOOL32()> Step = [Component, InAnimGraphAssetName]() -> BOOL32
		{
			if (Component->RequestedAnimGraphAssetName != InAnimGraphAssetName)
			{
				return TRUE;
			}
			EAnimGraphManager* Manager = EAnimGraphManager::GetManagerSingleton();
			const EAnimGraphAsset* GraphAsset = Manager->FindAnimGraphAsset(
				EBaseSettings::ENGINE_ANIM_GRAPH_PATH, InAnimGraphAssetName);
#if ENGINE_EDITOR_ONLY
			if ((!GraphAsset) && (Component->bAnimGraphImportAttempted == FALSE))
			{
				const EString AssetPath = EString(EBaseSettings::ENGINE_ANIM_GRAPH_PATH)
					+ InAnimGraphAssetName + EString(PE_TEXT(".PAsset"));
				if (!EFileHelper::IsFileExists(AssetPath))
				{
					Component->bAnimGraphImportAttempted = TRUE;
					FAssetImportSource ImportSource;
					if (EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::ANIM_GRAPH, InAnimGraphAssetName, ImportSource))
					{
						const EString JsonPath = ImportSource.ImportPath + ImportSource.ImportName
							+ EString(PE_TEXT(".")) + ImportSource.ImportFileType;
						if (Manager->ImportAnimGraph(InAnimGraphAssetName, JsonPath
							, EBaseSettings::ENGINE_ANIM_GRAPH_PATH))
						{
							GraphAsset = Manager->FindAnimGraphAsset(
								EBaseSettings::ENGINE_ANIM_GRAPH_PATH, InAnimGraphAssetName);
						}
					}
				}
			}
#endif
			if (!GraphAsset)
			{
				if (Component->bAnimGraphLoadRequested == FALSE)
				{
					const EAnimGraphAsset* LoadedAsset = nullptr;
					Manager->RequireLoadAnimGraphAsset(EBaseSettings::ENGINE_ANIM_GRAPH_PATH
						, InAnimGraphAssetName, LoadedAsset);
					Component->bAnimGraphLoadRequested = TRUE;
					Component->AnimGraphLoadWaitFrames = 0;
					return FALSE;
				}
				Component->AnimGraphLoadWaitFrames += 1;
				if (Component->AnimGraphLoadWaitFrames > 600)
				{
					PE_LOG_WARN(EString(PE_TEXT("Skeletal mesh: AnimGraph asset missing: ")) + InAnimGraphAssetName);
					return TRUE;
				}
				return FALSE;
			}
			if (!GraphAsset->GetStoragedResource())
			{
				PE_LOG_WARN(EString(PE_TEXT("Skeletal mesh: AnimGraph asset has no resource: ")) + InAnimGraphAssetName);
				return TRUE;
			}
			if (!Component->GetSkeletonAsset())
			{
				return FALSE;
			}
			const EAnimGraph* Graph = GraphAsset->GetStoragedResource();
			if ((Graph->AnimationAssetName.Length() > 0u) && (!Component->GetAnimationAsset()))
			{
				// Bind the clip source without auto-playing clip 0; the graph decides what runs.
				if (Component->bAnimGraphAnimationAssetRequested == FALSE)
				{
					Component->bAnimGraphAnimationAssetRequested = TRUE;
					const FAssetImportSource* AnimationImportSourcePtr = nullptr;
#if ENGINE_EDITOR_ONLY
					FAssetImportSource AnimationImportSource;
					if (EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::ANIMATION
						, Graph->AnimationAssetName, AnimationImportSource))
					{
						AnimationImportSourcePtr = &AnimationImportSource;
					}
#endif
					Component->RequestAnimationAsset(Graph->AnimationAssetName, AnimationImportSourcePtr, FALSE);
				}
				return FALSE;
			}
			if ((Component->GetAnimGraph() == Graph) && (Component->BoundAnimGraphAssetName == InAnimGraphAssetName))
			{
				return TRUE;
			}
			if (!Component->SetAnimGraph(Graph))
			{
				PE_LOG_WARN(EString(PE_TEXT("Skeletal mesh: AnimGraph did not compile: ")) + InAnimGraphAssetName);
				return TRUE;
			}
			Component->BoundAnimGraphAssetName = InAnimGraphAssetName;
			PE_LOG_LOG(EString(PE_TEXT("Skeletal mesh: AnimGraph bound: ")) + InAnimGraphAssetName);
			return TRUE;
		};
		if (Step() == FALSE)
		{
			AddDeferredApply(static_cast<TFunction<BOOL32()>&&>(Step));
		}
	}
	// Anim graph END

	// Montage START
	BOOL32 PSkeletalMeshComponent::PlayMontage(const EAnimMontage* InMontage, const EString& InSectionName, FLOAT InPlayRate)
	{
		return (AnimInstance ? AnimInstance->PlayMontage(InMontage, InSectionName, InPlayRate) : FALSE);
	}
	void PSkeletalMeshComponent::StopMontage(FLOAT InBlendOutSeconds)
	{
		if (AnimInstance)
		{
			AnimInstance->StopMontage(InBlendOutSeconds);
		}
	}
	void PSkeletalMeshComponent::StopMontage(const EString& InSlotName, FLOAT InBlendOutSeconds)
	{
		if (AnimInstance)
		{
			AnimInstance->StopMontage(InSlotName, InBlendOutSeconds);
		}
	}
	void PSkeletalMeshComponent::PauseMontage()
	{
		if (AnimInstance)
		{
			AnimInstance->PauseMontage();
		}
	}
	void PSkeletalMeshComponent::PauseMontage(const EString& InSlotName)
	{
		if (AnimInstance)
		{
			AnimInstance->PauseMontage(InSlotName);
		}
	}
	void PSkeletalMeshComponent::ResumeMontage()
	{
		if (AnimInstance)
		{
			AnimInstance->ResumeMontage();
		}
	}
	void PSkeletalMeshComponent::ResumeMontage(const EString& InSlotName)
	{
		if (AnimInstance)
		{
			AnimInstance->ResumeMontage(InSlotName);
		}
	}
	void PSkeletalMeshComponent::SetMontagePositionSeconds(FLOAT InPositionSeconds)
	{
		if (AnimInstance)
		{
			AnimInstance->SetMontagePositionSeconds(InPositionSeconds);
		}
	}
	void PSkeletalMeshComponent::SetMontagePlayRate(FLOAT InPlayRate)
	{
		if (AnimInstance)
		{
			AnimInstance->SetMontagePlayRate(InPlayRate);
		}
	}
	void PSkeletalMeshComponent::SetMontageLoopMode(EAnimationLoopMode InLoopMode)
	{
		if (AnimInstance)
		{
			AnimInstance->SetMontageLoopMode(InLoopMode);
		}
	}
	BOOL32 PSkeletalMeshComponent::IsMontagePlaying() const
	{
		return (AnimInstance ? AnimInstance->IsMontagePlaying() : FALSE);
	}
	BOOL32 PSkeletalMeshComponent::IsMontagePlaying(const EString& InSlotName) const
	{
		return (AnimInstance ? AnimInstance->IsMontagePlaying(InSlotName) : FALSE);
	}
	EAnimMontageInstance* PSkeletalMeshComponent::GetMontageInstance() const
	{
		return (AnimInstance ? AnimInstance->GetMontageInstance() : nullptr);
	}
	EAnimMontageInstance* PSkeletalMeshComponent::GetMontageInstanceBySlot(const EString& InSlotName) const
	{
		return (AnimInstance ? AnimInstance->GetMontageInstanceBySlot(InSlotName) : nullptr);
	}
	INT32 PSkeletalMeshComponent::GetMontageInstanceCount() const
	{
		return (AnimInstance ? AnimInstance->GetMontageInstanceCount() : 0);
	}
	EAnimMontageInstance* PSkeletalMeshComponent::GetMontageInstanceAt(INT32 InIndex) const
	{
		return (AnimInstance ? AnimInstance->GetMontageInstanceAt(InIndex) : nullptr);
	}
	// Montage END

	// Root motion START
	void PSkeletalMeshComponent::SetRootMotionEnabled(BOOL32 InIsEnabled)
	{
		if (AnimInstance)
		{
			AnimInstance->SetRootMotionEnabled(InIsEnabled);
		}
	}
	BOOL32 PSkeletalMeshComponent::IsRootMotionEnabled() const
	{
		return (AnimInstance ? AnimInstance->IsRootMotionEnabled() : FALSE);
	}
	void PSkeletalMeshComponent::SetRootMotionBoneIndex(INT32 InBoneIndex)
	{
		if (AnimInstance)
		{
			AnimInstance->SetRootMotionBoneIndex(InBoneIndex);
		}
	}
	INT32 PSkeletalMeshComponent::GetRootMotionBoneIndex() const
	{
		return (AnimInstance ? AnimInstance->GetRootMotionBoneIndex() : 0);
	}
	void PSkeletalMeshComponent::SetRootMotionRootLock(EAnimationRootMotionRootLockType InLockType)
	{
		if (AnimInstance)
		{
			AnimInstance->SetRootMotionRootLock(InLockType);
		}
	}
	EAnimationRootMotionRootLockType PSkeletalMeshComponent::GetRootMotionRootLock() const
	{
		return (AnimInstance ? AnimInstance->GetRootMotionRootLock()
			: EAnimationRootMotionRootLockType::ANIMATION_ROOT_LOCK_FIRST_FRAME);
	}
	void PSkeletalMeshComponent::SetBaseClipInertializationEnabled(BOOL32 InIsEnabled)
	{
		if (AnimInstance)
		{
			AnimInstance->SetBaseClipInertializationEnabled(InIsEnabled);
		}
	}
	BOOL32 PSkeletalMeshComponent::IsBaseClipInertializationEnabled() const
	{
		return (AnimInstance ? AnimInstance->IsBaseClipInertializationEnabled() : FALSE);
	}
	// Root motion END

	const ESkeletonBoneMemoryPool& PSkeletalMeshComponent::GetBoneMemoryPool() const
	{
		return BoneMemoryPool;
	}
	ESkeletonBoneMemoryPool& PSkeletalMeshComponent::GetBoneMemoryPool()
	{
		return BoneMemoryPool;
	}

	void PSkeletalMeshComponent::BuildBoneBindBoundCache() const
	{
		const ESkinnedMesh* SkinnedMesh = ((MeshAsset) ? MeshAsset->GetStoragedResource() : nullptr);
		const ESkeleton* Skeleton = ((SkeletonAsset) ? SkeletonAsset->GetStoragedResource() : nullptr);
		BindBoundCacheMesh = SkinnedMesh;
		BindBoundCacheSkeleton = Skeleton;
		BindBoundCache.Empty();
		if ((!SkinnedMesh) || (!Skeleton) || (Skeleton->GetBoneCount() <= 0))
		{
			return;
		}
		const ESkeleton::EBonePart& Bones = Skeleton->GetBonePart();
		const TMap<EString, USHORT>& SkeletonMapping = Skeleton->GetBoneMapping();
		const ESkinnedMesh::EBindPoseValue& BindPoses = SkinnedMesh->GetBindPoseValue();
		const ESkinnedMesh::EBindPoseIndex& BindPoseIndex = SkinnedMesh->GetBindPoseIndex();
		TMap<USHORT, INT32> SlotToSkeletonBone;
		for (ESkinnedMesh::EBindPoseIndex::TConstIterator It = BindPoseIndex.Begin(); It != BindPoseIndex.End(); It++)
		{
			const USHORT* SkeletonBone = SkeletonMapping.FindValueAsPtr(It->first);
			if (SkeletonBone && (*SkeletonBone < Bones.Num()))
			{
				SlotToSkeletonBone.Add(It->second, static_cast<INT32>(*SkeletonBone));
			}
		}
		BindBoundCache.SetNum(Bones.Num());
		for (ESkinnedMesh::EBindPoseIndex::TConstIterator It = BindPoseIndex.Begin(); It != BindPoseIndex.End(); It++)
		{
			const USHORT* SkeletonBone = SkeletonMapping.FindValueAsPtr(It->first);
			const Matrix4x4* BindPose = BindPoses.FindValueAsPtr(It->first);
			if ((!SkeletonBone) || (!BindPose) || (*SkeletonBone >= Bones.Num()))
			{
				continue;
			}
			// BindPose is stored in the transposed/column layout used by the skinning
			// palette; transposing it gives the row-vector inverse bind matrix.
			BindBoundCache[*SkeletonBone].InverseBind = BindPose->Transpose();
		}
		const EVertexData* VertexData = nullptr;
		const ESkinData* SkinData = nullptr;
		if ((!SkinnedMesh->GetVertexElement(EVertexLayoutType::MESH_VERTEX, 0u, VertexData))
			|| (!VertexData) || (!VertexData->Datas) || (VertexData->ElementNum <= 0u)
			|| (!SkinnedMesh->GetSkinElement(0u, SkinData)) || (!SkinData)
			|| (!SkinData->Indices) || (!SkinData->Weights) || (SkinData->Stride <= 0u))
		{
			return;
		}
		const UINT32 VertexFloatCount = VertexData->Stride / sizeof(FLOAT);
		const UINT32 WeightSlotCount = SkinData->Stride / sizeof(FLOAT);
		if ((VertexFloatCount < 3u) || (WeightSlotCount <= 0u))
		{
			return;
		}
		const UINT32 VertexCount = VertexData->ElementNum;
		for (UINT32 VertexIndex = 0u; VertexIndex < VertexCount; VertexIndex++)
		{
			const FLOAT* Vertex = VertexData->Datas + (VertexIndex * VertexFloatCount);
			const Vector3 BindPosition(Vertex[0], Vertex[1], Vertex[2]);
			const UINT32* Indices = SkinData->Indices + (VertexIndex * WeightSlotCount);
			const FLOAT* Weights = SkinData->Weights + (VertexIndex * WeightSlotCount);
			for (UINT32 SlotIndex = 0u; SlotIndex < WeightSlotCount; SlotIndex++)
			{
				if (Weights[SlotIndex] <= 0.0f)
				{
					continue;
				}
				const INT32* SkeletonBone = SlotToSkeletonBone.FindValueAsPtr(static_cast<USHORT>(Indices[SlotIndex]));
				if ((!SkeletonBone) || (*SkeletonBone < 0) || (*SkeletonBone >= BindBoundCache.Num()))
				{
					continue;
				}
				FBoneBindBoundCacheEntry& Entry = BindBoundCache[*SkeletonBone];
				if (Entry.bHasBindBound == FALSE)
				{
					Entry.BindBound = EBoundAABB(BindPosition, BindPosition, TRUE);
					Entry.bHasBindBound = TRUE;
				}
				else
				{
					Entry.BindBound.AABBMin = MinVector3(Entry.BindBound.AABBMin, BindPosition);
					Entry.BindBound.AABBMax = MaxVector3(Entry.BindBound.AABBMax, BindPosition);
				}
			}
		}
	}

	const EBoundAABB PSkeletalMeshComponent::GetComponentBound() const
	{
		const ESkinnedMesh* SkinnedMesh = ((MeshAsset) ? MeshAsset->GetStoragedResource() : nullptr);
		const ESkeleton* Skeleton = ((SkeletonAsset) ? SkeletonAsset->GetStoragedResource() : nullptr);
		if ((BindBoundCacheMesh != SkinnedMesh) || (BindBoundCacheSkeleton != Skeleton))
		{
			BuildBoneBindBoundCache();
		}
		EBoundAABB ResultBound = GetLocalBound();
		if ((Skeleton) && (BindBoundCacheMesh == SkinnedMesh) && (BindBoundCacheSkeleton == Skeleton))
		{
			const TArray<Matrix4x4>& BoneToRootTransforms = BoneMemoryPool.GetBoneToRootTransforms();
			const INT32 BoneNum = EMath::Min(BoneToRootTransforms.Num(), BindBoundCache.Num());
			BOOL32 bHasAnimatedBound = FALSE;
			Vector3 Min(PE_FLOAT32_MAX, PE_FLOAT32_MAX, PE_FLOAT32_MAX);
			Vector3 Max(-PE_FLOAT32_MAX, -PE_FLOAT32_MAX, -PE_FLOAT32_MAX);
			for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
			{
				const FBoneBindBoundCacheEntry& Entry = BindBoundCache[BoneIndex];
				if (Entry.bHasBindBound == FALSE)
				{
					continue;
				}
				// BoneToRootTransforms stores transposed component matrices; transpose back
				// to the row-vector pose matrix, then apply inverse bind to reach the
				// bind-mesh -> animated-component skinning transform.
				const Matrix4x4 PoseMatrix = BoneToRootTransforms[BoneIndex].Transpose();
				const Matrix4x4 SkinMatrix = Entry.InverseBind * PoseMatrix;
				for (UINT32 CornerIndex = 0u; CornerIndex < 8u; CornerIndex++)
				{
					const Vector3 Corner(
						((CornerIndex & 1u) != 0u) ? Entry.BindBound.AABBMax.x : Entry.BindBound.AABBMin.x,
						((CornerIndex & 2u) != 0u) ? Entry.BindBound.AABBMax.y : Entry.BindBound.AABBMin.y,
						((CornerIndex & 4u) != 0u) ? Entry.BindBound.AABBMax.z : Entry.BindBound.AABBMin.z);
					const Vector3 SkinnedCorner = Matrix4x4TransformPosition(SkinMatrix, Corner);
					if ((!EMath::IsFinite(SkinnedCorner.x)) || (!EMath::IsFinite(SkinnedCorner.y))
						|| (!EMath::IsFinite(SkinnedCorner.z)))
					{
						continue;
					}
					Min = MinVector3(Min, SkinnedCorner);
					Max = MaxVector3(Max, SkinnedCorner);
					bHasAnimatedBound = TRUE;
				}
			}
			if (bHasAnimatedBound != FALSE)
			{
				ResultBound = EBoundAABB(Min, Max, TRUE);
			}
		}
		for (PSceneComponent* ChildComponent : ChildrenComponents)
		{
			if (!ChildComponent)
			{
				continue;
			}
			EBoundAABB ChildBound = ChildComponent->GetComponentBound();
			TArray<Vector3> ChildBoundPoints;
			ChildBound.CalculateBoundWithSpace(ChildComponent->GetComponentLocalLocation()
				, ChildComponent->GetComponentLocalRotation()
				, ChildComponent->GetComponentLocalScale(), ChildBoundPoints);
			for (INT32 PointIndex = 0; PointIndex < ChildBoundPoints.Num(); PointIndex++)
			{
				ResultBound.AABBMin = MinVector3(ChildBoundPoints[PointIndex], ResultBound.AABBMin);
				ResultBound.AABBMax = MaxVector3(ChildBoundPoints[PointIndex], ResultBound.AABBMax);
			}
		}
		return ResultBound;
	}
	void PSkeletalMeshComponent::MarkBoneMemoryPoolDirty()
	{
		// Bone matrices are a value level change: the render side rewrites the bone buffers and
		// leaves the pass slots alone. Whoever writes the pool - the animation update - is the
		// one that has to call this, because nothing else can see that the matrices moved.
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PSkeletalMeshComponent::BeginAddedToScene(PWorld* World)
	{
		// Chain through the scene component, not the actor component: the scene layer creates
		// the render state and walks child components. Skipping it would leave the primitive
		// without a proxy.
		PSceneComponent::BeginAddedToScene(World);
		// Registered independently of the component's normal tickability: a skeletal mesh
		// must advance its pose even when its actor never runs Tick.
		RegisterAnimationTick();
	}

	void PSkeletalMeshComponent::RemovedFromScene()
	{
		WaitForAnimationEvaluation();
		// Do this before the base clears the world pointer the unregister needs.
		UnregisterAnimationTick();
		PSceneComponent::RemovedFromScene();
	}

	void PSkeletalMeshComponent::HandleAnimationTick(FLOAT deltaTime)
	{
		// The animation phase runs after gameplay and before physics. A paused player still
		// returns FALSE here; the phase itself keeps running, which is what lets Resume/Seek
		// wake a component whose render tree already went clean.
		if (!AnimInstance)
		{
			return;
		}
		if (bParallelEvaluationPending != FALSE)
		{
			WaitForAnimationEvaluation();
		}
		FLOAT DistanceSquared = -1.0f;
		if ((AnimationLODDistance > 0.0f) || (RuntimeBoneLODDistances.Num() > 0))
		{
			const PWorld* World = GetWorld();
			const PController* Controller = (World ? World->GetController() : nullptr);
			if (Controller)
			{
				DistanceSquared = (GetComponentWorldLocation() - Controller->GetActorLocation()).LengthSquare();
			}
		}
		FLOAT EffectiveRate = AnimationUpdateRate;
		if ((AnimationLODDistance > 0.0f) && (DistanceSquared > (AnimationLODDistance * AnimationLODDistance)))
		{
			EffectiveRate = ((EffectiveRate <= 0.0f) ? AnimationLODRate
				: EMath::Min(EffectiveRate, AnimationLODRate));
		}
		CurrentAnimationBoneLODDistanceLevel = EAnimationBoneLOD::ResolveLevel(RuntimeBoneLODDistances
			, DistanceSquared, AnimationBoneLODHysteresis, CurrentAnimationBoneLODDistanceLevel);
		// The distance tier is an index into the authored level list; the public LOD level query
		// wants the authored level used at that tier.
		LastCurrentAnimationBoneLODLevel = AnimationBoneLODLevel;
		if (AnimationBoneLODLevels.Num() > 0)
		{
			const INT32 LevelIndex = EMath::Min(CurrentAnimationBoneLODDistanceLevel
				, AnimationBoneLODLevels.Num() - 1);
			LastCurrentAnimationBoneLODLevel = AnimationBoneLODLevels[LevelIndex];
		}
		LastCurrentAnimationBoneLODLevel = EMath::Clamp(LastCurrentAnimationBoneLODLevel
			, 0, EAnimationBoneLOD::MaxLevel);
		const INT32 EffectiveBoneDepth = EAnimationBoneLOD::ResolveDepth(RuntimeBoneLODDepths
			, CurrentAnimationBoneLODDistanceLevel, 0, RuntimeBoneLODDepths.Num() > 0
				? RuntimeBoneLODDepths[RuntimeBoneLODDepths.Num() - 1] : 0);
		if (EffectiveBoneDepth != LastEffectiveAnimationBoneLODDepth)
		{
			LastEffectiveAnimationBoneLODDepth = EffectiveBoneDepth;
			AnimInstance->SetAnimationBoneLODDepth(EffectiveBoneDepth);
			bHasAnimationPoseHistory = FALSE;
			PreviousAnimationPose.Empty();
			CurrentAnimationPose.Empty();
			AnimationUpdateAccumulator = 0.0f;
			bAnimationUpdatePending = TRUE;
		}
		if (EffectiveRate != LastEffectiveAnimationRate)
		{
			LastEffectiveAnimationRate = EffectiveRate;
			AnimationUpdateAccumulator = 0.0f;
			bAnimationUpdatePending = TRUE;
			bHasAnimationPoseHistory = FALSE;
			PreviousAnimationPose.Empty();
			CurrentAnimationPose.Empty();
		}
		if (EffectiveRate <= 0.0f)
		{
			AnimationUpdateAccumulator = 0.0f;
			bAnimationUpdatePending = FALSE;
			bHasAnimationPoseHistory = FALSE;
			PreviousAnimationPose.Empty();
			CurrentAnimationPose.Empty();
			if (AnimInstance->Update(deltaTime))
			{
				AnimatedCharacterNumCounter.FetchAdd(1u);
				MarkBoneMemoryPoolDirty();
			}
			return;
		}

		if ((bAnimationUpdatePending != FALSE) && (deltaTime <= 0.0f))
		{
			return;
		}
		AnimationUpdateAccumulator += deltaTime;
		const FLOAT StepInterval = 1.0f / EffectiveRate;
		if ((bAnimationUpdatePending == FALSE) && (AnimationUpdateAccumulator < StepInterval))
		{
			if ((bInterpolateAnimationUpdates != FALSE) && (bHasAnimationPoseHistory != FALSE))
			{
				ApplyInterpolatedAnimationPose(EMath::Clamp(AnimationUpdateAccumulator / StepInterval, 0.0f, 1.0f));
			}
			return;
		}

		// Feed the accumulated time in one step. With interpolation enabled the rendered pose
		// blends from the previous target to the new one over the following interval.
		const FLOAT StepDelta = ((bAnimationUpdatePending != FALSE) ? deltaTime : AnimationUpdateAccumulator);
		AnimationUpdateAccumulator = 0.0f;
		bAnimationUpdatePending = FALSE;
		const BOOL32 bHadHistory = bHasAnimationPoseHistory;
		if ((bInterpolateAnimationUpdates != FALSE) && (bHadHistory != FALSE))
		{
			PreviousAnimationPose = CurrentAnimationPose;
		}
		if ((FAnimationEvaluationScheduler::Get().IsEnabled() != FALSE)
			&& (bParallelEvaluationPending == FALSE))
		{
			FAnimAdvanceResult ParallelAdvance;
			if (!AnimInstance->Advance(StepDelta, ParallelAdvance))
			{
				return;
			}
			const ESkeleton* Skeleton = nullptr;
			if (AnimInstance->GetProxy().Binding.IsValid())
			{
				Skeleton = AnimInstance->GetProxy().Binding.GetSkeleton();
			}
			else if (SkeletonAsset)
			{
				Skeleton = SkeletonAsset->GetStoragedResource();
			}
			bParallelEvaluationPending = TRUE;
			bParallelInterpolation = bInterpolateAnimationUpdates;
			bParallelHadHistory = bHadHistory;
			if (FAnimationEvaluationScheduler::Get().Submit(AnimInstance, Skeleton, ParallelAdvance
				, &BoneMemoryPool, &PSkeletalMeshComponent::ParallelAnimationCommitCallback, this))
			{
				return;
			}
			bParallelEvaluationPending = FALSE;
			FAnimRootMotionDelta RootMotionDelta;
			if (AnimInstance->EvaluatePose(ParallelAdvance, Skeleton, BoneMemoryPool, RootMotionDelta))
			{
				AnimInstance->CommitSideEffects(ParallelAdvance, RootMotionDelta);
				FinishParallelAnimationEvaluation(AnimInstance, ParallelAdvance, RootMotionDelta, TRUE);
			}
			return;
		}
		if (AnimInstance->Update(StepDelta))
		{
			AnimatedCharacterNumCounter.FetchAdd(1u);
			if (bInterpolateAnimationUpdates != FALSE)
			{
				const BOOL32 bCaptureCompatible = CaptureAnimationPoseSnapshot();
				if ((bHadHistory == FALSE) || (bCaptureCompatible == FALSE))
				{
					PreviousAnimationPose = CurrentAnimationPose;
				}
				bHasAnimationPoseHistory = TRUE;
				ApplyInterpolatedAnimationPose(0.0f);
			}
			else
			{
				MarkBoneMemoryPoolDirty();
			}
		}
	}

	void PSkeletalMeshComponent::ParallelAnimationCommitCallback(void* InContext
		, EAnimInstance* InInstance, const FAnimAdvanceResult& InAdvance
		, const FAnimRootMotionDelta& InRootMotion, BOOL32 bEvaluated)
	{
		PSkeletalMeshComponent* Component = static_cast<PSkeletalMeshComponent*>(InContext);
		if (Component)
		{
			Component->FinishParallelAnimationEvaluation(InInstance, InAdvance, InRootMotion, bEvaluated);
		}
	}

	void PSkeletalMeshComponent::FinishParallelAnimationEvaluation(EAnimInstance* InInstance
		, const FAnimAdvanceResult& InAdvance, const FAnimRootMotionDelta& InRootMotion, BOOL32 bEvaluated)
	{
		if (bEvaluated != FALSE)
		{
			if (InInstance)
			{
				InInstance->CommitSideEffects(InAdvance, InRootMotion);
			}
			AnimatedCharacterNumCounter.FetchAdd(1u);
			if (bParallelInterpolation != FALSE)
			{
				const BOOL32 bCaptureCompatible = CaptureAnimationPoseSnapshot();
				if ((bParallelHadHistory == FALSE) || (bCaptureCompatible == FALSE))
				{
					PreviousAnimationPose = CurrentAnimationPose;
				}
				bHasAnimationPoseHistory = TRUE;
				ApplyInterpolatedAnimationPose(0.0f);
			}
			else
			{
				MarkBoneMemoryPoolDirty();
			}
		}
		bParallelEvaluationPending = FALSE;
	}

	void PSkeletalMeshComponent::WaitForAnimationEvaluation() const
	{
		FAnimationEvaluationScheduler::Get().WaitAll();
	}

	BOOL32 PSkeletalMeshComponent::CaptureAnimationPoseSnapshot()
	{
		const FBoneContainer* Container = (AnimInstance ? &AnimInstance->GetProxy().BoneContainer : nullptr);
		const BOOL32 bCompact = ((Container) && (Container->IsValid())
			&& (Container->GetBoneNum() < Container->GetSkeletonBoneCount())) ? TRUE : FALSE;
		if (bCompact != FALSE)
		{
			const INT32 CompactNum = Container->GetBoneNum();
			const UINT32 ContainerVersion = Container->GetVersion();
			if (BoneMemoryPool.HasValidCompactPose(ContainerVersion, CompactNum))
			{
				const BOOL32 bCompatible = ((bAnimationPoseHistoryCompact != FALSE)
					&& (AnimationPoseContainerVersion == ContainerVersion)
					&& (AnimationPoseBoneNum == CompactNum)
					&& (CurrentAnimationPose.Num() == CompactNum)) ? TRUE : FALSE;
				CurrentAnimationPose = BoneMemoryPool.GetCompactLocalPose();
				bAnimationPoseHistoryCompact = TRUE;
				AnimationPoseContainerVersion = ContainerVersion;
				AnimationPoseBoneNum = CompactNum;
				return bCompatible;
			}
		}
		// Dense fallback also covers default pose / container changes.
		const TArray<EBoneTransform>& PoolPose = BoneMemoryPool.GetBoneRelativeTransforms();
		const BOOL32 bCompatible = ((bAnimationPoseHistoryCompact == FALSE)
			&& (AnimationPoseBoneNum == PoolPose.Num())
			&& (CurrentAnimationPose.Num() == PoolPose.Num())) ? TRUE : FALSE;
		CurrentAnimationPose = PoolPose;
		bAnimationPoseHistoryCompact = FALSE;
		AnimationPoseContainerVersion = 0u;
		AnimationPoseBoneNum = PoolPose.Num();
		return bCompatible;
	}

	void PSkeletalMeshComponent::ApplyInterpolatedAnimationPose(FLOAT InAlpha)
	{
		if ((bHasAnimationPoseHistory == FALSE)
			|| (PreviousAnimationPose.Num() != CurrentAnimationPose.Num()))
		{
			return;
		}
		const FLOAT Alpha = EMath::Clamp(InAlpha, 0.0f, 1.0f);
		if (bAnimationPoseHistoryCompact != FALSE)
		{
			const FBoneContainer* Container = (AnimInstance ? &AnimInstance->GetProxy().BoneContainer : nullptr);
			if ((Container) && (Container->IsValid())
				&& (CurrentAnimationPose.Num() == AnimationPoseBoneNum)
				&& (BoneMemoryPool.HasValidCompactPose(AnimationPoseContainerVersion, AnimationPoseBoneNum)))
			{
				InterpolatedAnimationPose.SetNum(AnimationPoseBoneNum);
				for (INT32 BoneIndex = 0; BoneIndex < AnimationPoseBoneNum; BoneIndex++)
				{
					const EBoneTransform& Previous = PreviousAnimationPose[BoneIndex];
					const EBoneTransform& Current = CurrentAnimationPose[BoneIndex];
					EBoneTransform& Out = InterpolatedAnimationPose[BoneIndex];
					Out.Position = Vector3::Lerp(Previous.Position, Current.Position, Alpha);
					Out.Rotation = Quaternion::SLerp(Previous.Rotation, Current.Rotation, Alpha);
					Out.Scaling = Vector3::Lerp(Previous.Scaling, Current.Scaling, Alpha);
				}
				if (BoneMemoryPool.RebuildCompactPoseFromLocals(InterpolatedAnimationPose))
				{
					MarkBoneMemoryPoolDirty();
					return;
				}
			}
			// The container changed under a compact history; drop it and let the next animation
			// step rebuild a consistent target.
			bHasAnimationPoseHistory = FALSE;
			return;
		}
		TArray<EBoneTransform>& PoolPose = BoneMemoryPool.GetBoneRelativeTransforms();
		if (PoolPose.Num() != CurrentAnimationPose.Num())
		{
			return;
		}
		for (INT32 BoneIndex = 0; BoneIndex < PoolPose.Num(); BoneIndex++)
		{
			const EBoneTransform& Previous = PreviousAnimationPose[BoneIndex];
			const EBoneTransform& Current = CurrentAnimationPose[BoneIndex];
			EBoneTransform& Out = PoolPose[BoneIndex];
			Out.Position = Vector3::Lerp(Previous.Position, Current.Position, Alpha);
			Out.Rotation = Quaternion::SLerp(Previous.Rotation, Current.Rotation, Alpha);
			Out.Scaling = Vector3::Lerp(Previous.Scaling, Current.Scaling, Alpha);
		}
		BoneMemoryPool.RecursionToRootTransforms();
		MarkBoneMemoryPoolDirty();
	}

	void PSkeletalMeshComponent::SetInterpolateAnimationUpdates(BOOL32 InIsEnabled)
	{
		bInterpolateAnimationUpdates = ((InIsEnabled != FALSE) ? TRUE : FALSE);
		bHasAnimationPoseHistory = FALSE;
		PreviousAnimationPose.Empty();
		CurrentAnimationPose.Empty();
		AnimationUpdateAccumulator = 0.0f;
		bAnimationUpdatePending = TRUE;
	}

	BOOL32 PSkeletalMeshComponent::IsInterpolatingAnimationUpdates() const
	{
		return bInterpolateAnimationUpdates;
	}

	void PSkeletalMeshComponent::SetAnimationUpdateRate(FLOAT InRateHz)
	{
		AnimationUpdateRate = EMath::Max(InRateHz, 0.0f);
		AnimationUpdateAccumulator = 0.0f;
		LastEffectiveAnimationRate = -1.0f;
		bHasAnimationPoseHistory = FALSE;
		PreviousAnimationPose.Empty();
		CurrentAnimationPose.Empty();
		// Apply the new rate on the next animation tick instead of waiting for a step.
		bAnimationUpdatePending = TRUE;
	}

	FLOAT PSkeletalMeshComponent::GetAnimationUpdateRate() const
	{
		return AnimationUpdateRate;
	}

	void PSkeletalMeshComponent::SetAnimationLODDistance(FLOAT InDistance)
	{
		AnimationLODDistance = EMath::Max(InDistance, 0.0f);
		LastEffectiveAnimationRate = -1.0f;
		bHasAnimationPoseHistory = FALSE;
		PreviousAnimationPose.Empty();
		CurrentAnimationPose.Empty();
		bAnimationUpdatePending = TRUE;
	}

	FLOAT PSkeletalMeshComponent::GetAnimationLODDistance() const
	{
		return AnimationLODDistance;
	}

	void PSkeletalMeshComponent::SetAnimationLODRate(FLOAT InRateHz)
	{
		AnimationLODRate = EMath::Max(InRateHz, 0.1f);
		LastEffectiveAnimationRate = -1.0f;
		bHasAnimationPoseHistory = FALSE;
		PreviousAnimationPose.Empty();
		CurrentAnimationPose.Empty();
		bAnimationUpdatePending = TRUE;
	}

	FLOAT PSkeletalMeshComponent::GetAnimationLODRate() const
	{
		return AnimationLODRate;
	}

	void PSkeletalMeshComponent::RebuildBoneLODTables()
	{
		RuntimeBoneLODDistances.Empty();
		RuntimeBoneLODDepths.Empty();
		const ESkeleton* Skeleton = (SkeletonAsset ? SkeletonAsset->GetStoragedResource() : nullptr);
		const INT32 MaxBoneDepth = (Skeleton ? EAnimationBoneLOD::ComputeMaxBoneDepth(*Skeleton) : 0);
		auto ToThreshold = [MaxBoneDepth](INT32 InLevel) -> INT32
		{
			return EAnimationBoneLOD::ResolveDepthFromLevel(InLevel, MaxBoneDepth);
		};
		if (AnimationBoneLODDistances.Num() > 0)
		{
			for (INT32 DistanceIndex = 0; DistanceIndex < AnimationBoneLODDistances.Num(); DistanceIndex++)
			{
				RuntimeBoneLODDistances.Add(AnimationBoneLODDistances[DistanceIndex]);
			}
			const INT32 RequiredLevelNum = RuntimeBoneLODDistances.Num() + 1;
			for (INT32 LevelIndex = 0; LevelIndex < RequiredLevelNum; LevelIndex++)
			{
				INT32 Level = AnimationBoneLODLevel;
				if (LevelIndex < AnimationBoneLODLevels.Num())
				{
					Level = AnimationBoneLODLevels[LevelIndex];
				}
				else if (AnimationBoneLODLevels.Num() > 0)
				{
					Level = AnimationBoneLODLevels[AnimationBoneLODLevels.Num() - 1];
				}
				RuntimeBoneLODDepths.Add(ToThreshold(EMath::Clamp(Level, 0, EAnimationBoneLOD::MaxLevel)));
			}
		}
		else if (AnimationBoneLODDistance > 0.0f)
		{
			RuntimeBoneLODDistances.Add(AnimationBoneLODDistance);
			RuntimeBoneLODDepths.Add(ToThreshold(EMath::Clamp(AnimationBoneLODLevel, 0, EAnimationBoneLOD::MaxLevel)));
			RuntimeBoneLODDepths.Add(ToThreshold(EMath::Clamp(AnimationBoneLODFarLevel, 0, EAnimationBoneLOD::MaxLevel)));
		}
		else
		{
			RuntimeBoneLODDepths.Add(ToThreshold(EMath::Clamp(AnimationBoneLODLevel, 0, EAnimationBoneLOD::MaxLevel)));
		}
		if (AnimInstance)
		{
			const INT32 EffectiveDepth = EAnimationBoneLOD::ResolveDepth(RuntimeBoneLODDepths
				, CurrentAnimationBoneLODDistanceLevel, 0, RuntimeBoneLODDepths.Num() > 0
					? RuntimeBoneLODDepths[RuntimeBoneLODDepths.Num() - 1] : 0);
			LastEffectiveAnimationBoneLODDepth = EffectiveDepth;
			LastCurrentAnimationBoneLODLevel = AnimationBoneLODLevel;
			if (AnimationBoneLODLevels.Num() > 0)
			{
				LastCurrentAnimationBoneLODLevel = AnimationBoneLODLevels[EMath::Min(
					CurrentAnimationBoneLODDistanceLevel, AnimationBoneLODLevels.Num() - 1)];
			}
			LastCurrentAnimationBoneLODLevel = EMath::Clamp(LastCurrentAnimationBoneLODLevel
				, 0, EAnimationBoneLOD::MaxLevel);
			AnimInstance->SetAnimationBoneLODDepth(EffectiveDepth);
		}
	}

	void PSkeletalMeshComponent::ResetBoneLODRuntimeState()
	{
		CurrentAnimationBoneLODDistanceLevel = 0;
		LastEffectiveAnimationBoneLODDepth = -1;
		bHasAnimationPoseHistory = FALSE;
		PreviousAnimationPose.Empty();
		CurrentAnimationPose.Empty();
		AnimationUpdateAccumulator = 0.0f;
		bAnimationUpdatePending = TRUE;
	}

	void PSkeletalMeshComponent::SetAnimationBoneLODLevel(INT32 InLevel)
	{
		const INT32 ClampedLevel = EMath::Clamp(InLevel, 0, EAnimationBoneLOD::MaxLevel);
		if (AnimationBoneLODLevel == ClampedLevel)
		{
			return;
		}
		AnimationBoneLODLevel = ClampedLevel;
		// Reset first so RebuildBoneLODTables consumes the fresh distance tier instead of the
		// previous frame's, which would push the LOD depth twice.
		ResetBoneLODRuntimeState();
		RebuildBoneLODTables();
		bAnimationUpdatePending = TRUE;
	}

	INT32 PSkeletalMeshComponent::GetAnimationBoneLODLevel() const
	{
		return AnimationBoneLODLevel;
	}

	void PSkeletalMeshComponent::SetAnimationBoneLODDepth(INT32 InLevel)
	{
		SetAnimationBoneLODLevel(InLevel);
	}

	INT32 PSkeletalMeshComponent::GetAnimationBoneLODDepth() const
	{
		return GetAnimationBoneLODLevel();
	}

	void PSkeletalMeshComponent::SetAnimationBoneLODDistance(FLOAT InDistance)
	{
		AnimationBoneLODDistance = EMath::Max(InDistance, 0.0f);
		RebuildBoneLODTables();
		ResetBoneLODRuntimeState();
	}

	FLOAT PSkeletalMeshComponent::GetAnimationBoneLODDistance() const
	{
		return AnimationBoneLODDistance;
	}

	void PSkeletalMeshComponent::SetAnimationBoneLODFarLevel(INT32 InLevel)
	{
		const INT32 ClampedLevel = EMath::Clamp(InLevel, 0, EAnimationBoneLOD::MaxLevel);
		if (AnimationBoneLODFarLevel == ClampedLevel)
		{
			return;
		}
		AnimationBoneLODFarLevel = ClampedLevel;
		RebuildBoneLODTables();
		ResetBoneLODRuntimeState();
	}

	INT32 PSkeletalMeshComponent::GetAnimationBoneLODFarLevel() const
	{
		return AnimationBoneLODFarLevel;
	}

	void PSkeletalMeshComponent::SetAnimationBoneLODFarDepth(INT32 InLevel)
	{
		SetAnimationBoneLODFarLevel(InLevel);
	}

	INT32 PSkeletalMeshComponent::GetAnimationBoneLODFarDepth() const
	{
		return GetAnimationBoneLODFarLevel();
	}

	void PSkeletalMeshComponent::SetAnimationBoneLODDistances(const TArray<FLOAT>& InDistances)
	{
		const INT32 NewDistanceNum = InDistances.Num();
		TArray<FLOAT> NewDistances;
		NewDistances.SetNum(NewDistanceNum);
		for (INT32 DistanceIndex = 0; DistanceIndex < NewDistanceNum; DistanceIndex++)
		{
			NewDistances[DistanceIndex] = EMath::Max(InDistances[DistanceIndex], 0.0f);
		}
		// Sort distances and levels together; sorting only the boundaries would pair a level with
		// its old neighbour, which made a distance table inconsistent after editing.
		TArray<INT32> Order;
		Order.SetNum(NewDistanceNum);
		for (INT32 OrderIndex = 0; OrderIndex < NewDistanceNum; OrderIndex++)
		{
			Order[OrderIndex] = OrderIndex;
		}
		Order.Sort([&NewDistances](const INT32& A, const INT32& B) -> BOOL32
		{
			return (NewDistances[A] < NewDistances[B]) ? TRUE : FALSE;
		});
		TArray<INT32> SourceLevels;
		SourceLevels.SetNum(NewDistanceNum + 1);
		for (INT32 LevelIndex = 0; LevelIndex < SourceLevels.Num(); LevelIndex++)
		{
			SourceLevels[LevelIndex] = ((LevelIndex < AnimationBoneLODLevels.Num())
				? AnimationBoneLODLevels[LevelIndex] : AnimationBoneLODLevel);
		}
		AnimationBoneLODDistances.Empty();
		AnimationBoneLODLevels.Empty();
		for (INT32 OrderIndex = 0; OrderIndex < NewDistanceNum; OrderIndex++)
		{
			AnimationBoneLODDistances.Add(NewDistances[Order[OrderIndex]]);
			AnimationBoneLODLevels.Add(SourceLevels[Order[OrderIndex]]);
		}
		AnimationBoneLODLevels.Add(SourceLevels[SourceLevels.Num() - 1]);
		RebuildBoneLODTables();
		ResetBoneLODRuntimeState();
	}

	TArray<FLOAT> PSkeletalMeshComponent::GetAnimationBoneLODDistances() const
	{
		return AnimationBoneLODDistances;
	}

	void PSkeletalMeshComponent::SetAnimationBoneLODLevels(const TArray<INT32>& InLevels)
	{
		const INT32 RequiredLevelNum = AnimationBoneLODDistances.Num() + 1;
		TArray<INT32> Levels;
		for (INT32 LevelIndex = 0; LevelIndex < RequiredLevelNum; LevelIndex++)
		{
			INT32 Level = AnimationBoneLODLevel;
			if (LevelIndex < InLevels.Num())
			{
				Level = InLevels[LevelIndex];
			}
			else if (Levels.Num() > 0)
			{
				Level = Levels[Levels.Num() - 1];
			}
			Levels.Add(EMath::Clamp(Level, 0, EAnimationBoneLOD::MaxLevel));
		}
		AnimationBoneLODLevels = Levels;
		RebuildBoneLODTables();
		ResetBoneLODRuntimeState();
	}

	TArray<INT32> PSkeletalMeshComponent::GetAnimationBoneLODLevels() const
	{
		return AnimationBoneLODLevels;
	}

	void PSkeletalMeshComponent::SetAnimationBoneLODDepths(const TArray<INT32>& InLevels)
	{
		SetAnimationBoneLODLevels(InLevels);
	}

	TArray<INT32> PSkeletalMeshComponent::GetAnimationBoneLODDepths() const
	{
		return GetAnimationBoneLODLevels();
	}

	void PSkeletalMeshComponent::SetAnimationBoneLODHysteresis(FLOAT InHysteresis)
	{
		AnimationBoneLODHysteresis = EMath::Max(InHysteresis, 0.0f);
		ResetBoneLODRuntimeState();
	}

	FLOAT PSkeletalMeshComponent::GetAnimationBoneLODHysteresis() const
	{
		return AnimationBoneLODHysteresis;
	}

	INT32 PSkeletalMeshComponent::GetCurrentAnimationBoneLODDistanceLevel() const
	{
		return CurrentAnimationBoneLODDistanceLevel;
	}

	INT32 PSkeletalMeshComponent::GetCurrentAnimationBoneLODLevel() const
	{
		return LastCurrentAnimationBoneLODLevel;
	}

	INT32 PSkeletalMeshComponent::GetEffectiveAnimationBoneLODDepth() const
	{
		if (LastEffectiveAnimationBoneLODDepth >= 0)
		{
			return LastEffectiveAnimationBoneLODDepth;
		}
		return EAnimationBoneLOD::ResolveDepthFromLevel(AnimationBoneLODLevel, GetMaxAnimationBoneDepth());
	}

	INT32 PSkeletalMeshComponent::GetMaxAnimationBoneDepth() const
	{
		const ESkeleton* Skeleton = (SkeletonAsset ? SkeletonAsset->GetStoragedResource() : nullptr);
		return (Skeleton ? EAnimationBoneLOD::ComputeMaxBoneDepth(*Skeleton) : 0);
	}

	INT32 PSkeletalMeshComponent::GetMaxAnimationBoneLODLevel() const
	{
		return EAnimationBoneLOD::MaxLevel;
	}

	INT32 PSkeletalMeshComponent::GetAnimationBoneCount() const
	{
		const ESkeleton* Skeleton = (SkeletonAsset ? SkeletonAsset->GetStoragedResource() : nullptr);
		return (Skeleton ? Skeleton->GetBoneCount() : 0);
	}

	INT32 PSkeletalMeshComponent::GetActiveAnimationBoneCount() const
	{
		const ESkeleton* Skeleton = (SkeletonAsset ? SkeletonAsset->GetStoragedResource() : nullptr);
		if (!Skeleton)
		{
			return 0;
		}
		if (!AnimInstance)
		{
			return Skeleton->GetBoneCount();
		}
		const FBoneContainer& BoneContainer = AnimInstance->GetProxy().BoneContainer;
		if ((BoneContainer.IsValid()) && (BoneContainer.GetBoneNum() > 0))
		{
			// Pure AnimGraph instances have no base binding; the container is the authoritative
			// active set and reflects the current bone LOD.
			return BoneContainer.GetBoneNum();
		}
		if (!AnimInstance->GetProxy().Binding.IsValid())
		{
			return Skeleton->GetBoneCount();
		}
		const TArray<BOOL32>& Mask = AnimInstance->GetProxy().Binding.GetBoneActiveMask();
		if (Mask.Num() <= 0)
		{
			return Skeleton->GetBoneCount();
		}
		INT32 ActiveNum = 0;
		for (INT32 BoneIndex = 0; BoneIndex < Mask.Num(); BoneIndex++)
		{
			ActiveNum += ((Mask[BoneIndex] != FALSE) ? 1 : 0);
		}
		return ActiveNum;
	}

	FLOAT PSkeletalMeshComponent::GetEffectiveAnimationUpdateRate() const
	{
		return LastEffectiveAnimationRate;
	}

	void PSkeletalMeshComponent::TickRenderImpl()
	{
		WaitForAnimationEvaluation();
		if (IsRenderStateDirty())
		{
			SendUpdateRenderState();
		}
		for (PSceneComponent* Component : ChildrenComponents)
		{
			Component->TickRender();
		}
	}

	UINT32 PSkeletalMeshComponent::ConsumeAnimatedCharacterNum()
	{
		return AnimatedCharacterNumCounter.Exchange(0u);
	}

	// Render proxy functions START
	void PSkeletalMeshComponent::CreateRenderState()
	{
		PMeshComponent::CreateRenderState();
		if (ShouldRender())
		{
			if (PWorld* World = this->GetWorld())
			{
				if (RSceneInterface* RenderScene = World->GetRenderScene())
				{
					RenderScene->AddSkeletalMesh(this);
				}
			}
		}
	}
	void PSkeletalMeshComponent::DestroyRenderState()
	{
		// A component that never joined a world - or whose world already released its
		// render scene - has nothing registered; the guard turns that teardown into a
		// no-op instead of a null dereference.
		if (PWorld* World = this->GetWorld())
		{
			if (RSceneInterface* RenderScene = World->GetRenderScene())
			{
				RenderScene->RemoveSkeletalMesh(this);
			}
		}
		PMeshComponent::DestroyRenderState();
	}
	void PSkeletalMeshComponent::SendUpdateRenderState()
	{
		WaitForAnimationEvaluation();
		if (ShouldRender() && IsRenderStateDirty())
		{
			if (PWorld* World = this->GetWorld())
			{
				if (RSceneInterface* RenderScene = World->GetRenderScene())
				{
					RenderScene->UpdateSkeletalMesh(this);
				}
			}
		}
		PMeshComponent::SendUpdateRenderState();
	}
	// Render proxy functions END

}
