#include <Editor/Test/AnimationSanityCheck.h>
#include <imGUI/Headers/imGUIManager.h>
#include <Editor/EditorUi.h>

#if ENGINE_EDITOR_ONLY

#include <Animation/Runtime/AnimationClipPlayer.h>
#include <Animation/Core/AnimationBoneContainer.h>
#include <Animation/Runtime/AnimInstance.h>
#include <Animation/Graph/AnimationGraph.h>
#include <Animation/Graph/AnimationGraphAimOffset.h>
#include <Animation/Graph/AnimationGraphBlendSpace.h>
#include <Animation/Graph/AnimationGraphLayers.h>
#include <Animation/Graph/AnimationGraphNodes.h>
#include <Animation/Graph/AnimationGraphNodeTypes.h>
#include <Animation/Graph/AnimationGraphRuntime.h>
#include <Animation/Graph/AnimationGraphSlot.h>
#include <Animation/Core/AnimationPoseMath.h>
#include <Animation/Graph/AnimationGraphStateMachine.h>
#include <Animation/Graph/AnimationGraphRetarget.h>
#include <Animation/Runtime/AnimationMontage.h>
#include <Animation/IK/AnimationFootPlacement.h>
#include <Animation/Runtime/AnimationEvaluationScheduler.h>
#include <Animation/Core/AnimationParameters.h>
#include <Animation/Core/AnimationPose.h>
#include <AnimationMontageAsset/AnimationMontageAsset.h>
#include <Animation/MotionMatching/MotionDatabase.h>
#include <Animation/MotionMatching/MotionDatabaseBake.h>
#include <Animation/MotionMatching/MotionDatabaseContactTimeline.h>
#include <Animation/Core/SkeletalPaletteMapping.h>
#include <Animation/Retarget/AnimRetarget.h>
#include <Animation/Core/SkeletonBinding.h>
#include <Asset/AnimationAsset/AnimationAsset.h>
#include <MeshAsset/MeshAsset.h>
#include <Asset/AnimationBlendSpaceAsset/AnimationBlendSpaceAsset.h>
#include <Asset/AnimGraphAsset/AnimGraphAsset.h>
#include <Asset/AnimRetargetAsset/AnimRetargetAsset.h>
#include <Asset/AssetSourceRegistry.h>
#include <Animation/Graph/AnimationStateMachineJson.h>
#include <Animation/Graph/AnimationGraphCompilePlan.h>
#include <Animation/Graph/AnimationGraphCompileService.h>
#include <Asset/Editor/AnimationEditorCore/AnimGraph/AnimGraphDocument.h>
#include <Asset/Editor/AnimationEditorCore/BlendSpace/BlendSpaceDocument.h>
#include <Asset/Editor/AnimationEditorCore/MotionDatabase/MotionDatabaseDocument.h>
#include <Asset/Editor/AnimationEditorCore/MotionDatabase/MotionDatabasePreviewTrajectory.h>
#include <Asset/Editor/AnimationEditorCore/Workspace/AnimationDocumentManager.h>
#include <MotionDatabaseAsset/MotionDatabaseAsset.h>
#include <Asset/Editor/AnimationEditorCore/Retarget/RetargetDocument.h>
#include <IO/FileHelper.h>
#include <Asset/Editor/AnimationEditorCore/Clip/ClipDocument.h>
#include <Asset/Editor/AnimationEditorCore/AnimGraph/StateMachineDocument.h>
#include <Asset/SkeletonAsset/SkeletonAsset.h>
#include <Development/EditorLogManager.h>
#include <PigeonBase/Object/Actor.h>
#include <PigeonBase/Object/Component/Primitive/SkeletalMeshComponent.h>
#include <PigeonBase/Object/Component/SceneComponent.h>
#include <Demo/AnimationDemo/AnimationDemoComponent.h>
#include <Demo/AnimationDemo/AnimationDemoDirectorComponent.h>
#include <Demo/AnimationDemo/AnimationDemoProbeSetup.h>
#include <PigeonBase/Object/World/World.h>
#include <cstdio>
#include <filesystem>

namespace PigeonEngine
{
	namespace
	{
		void SetTestRootMotionProfile(ESkeletonAnimationClip& InOutClip, const EString& InBoneName
			, EAnimationRootMotionTranslation InTranslation = EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_GROUND_PLANE
			, EAnimationRootMotionRotation InRotation = EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_YAW
			, const Vector3& InGroundAxis = Vector3(0.0f, 1.0f, 0.0f))
		{
			InOutClip.RootMotion.bEnabled = TRUE;
			InOutClip.RootMotion.SourceBoneName = InBoneName;
			InOutClip.RootMotion.TranslationMode = InTranslation;
			InOutClip.RootMotion.RotationMode = InRotation;
			InOutClip.RootMotion.GroundAxis = InGroundAxis;
			InOutClip.RootMotion.Scale = 1.0f;
		}

		void ReportSanityResult(const EString& InCheckName, const BOOL32& InIsPassed)
		{
			if (InIsPassed != FALSE)
			{
				PE_LOG_LOG(EString(PE_TEXT("[FrameworkSanityCheck] PASS: ")) + InCheckName);
			}
			else
			{
				PE_LOG_ERROR(EString(PE_TEXT("[FrameworkSanityCheck] FAIL: ")) + InCheckName);
			}
		}

		class PCountingNotify final : public EAnimNotify
		{
		public:
			static INT32 Count;
			virtual void Notify(EAnimInstance& InAnimInstance, const FAnimNotifyEvent& InEvent) override
			{
				(void)InAnimInstance;
				(void)InEvent;
				Count += 1;
			}
		};
		INT32 PCountingNotify::Count = 0;

		BOOL32 IsVectorNearlyEqual(const Vector3& InA, const Vector3& InB, FLOAT InTolerance)
		{
			return (((EMath::Abs(InA.x - InB.x) <= InTolerance)
				&& (EMath::Abs(InA.y - InB.y) <= InTolerance)
				&& (EMath::Abs(InA.z - InB.z) <= InTolerance)) ? TRUE : FALSE);
		}

		BOOL32 IsQuaternionNearlyEqual(const Quaternion& InA, const Quaternion& InB, FLOAT InTolerance)
		{
			const FLOAT Dot = (InA.x * InB.x) + (InA.y * InB.y) + (InA.z * InB.z) + (InA.w * InB.w);
			return ((EMath::Abs(Dot) >= (1.0f - InTolerance)) ? TRUE : FALSE);
		}

		// Notify weights are a flat pose-slot array; an absent slot reads as zero.
		BOOL32 TryGetNotifyWeight(const TArray<FLOAT>& InWeights, INT32 InPoseIndex, FLOAT& OutWeight)
		{
			if ((InPoseIndex < 0) || (InPoseIndex >= InWeights.Num()))
			{
				return FALSE;
			}
			OutWeight = InWeights[InPoseIndex];
			return TRUE;
		}

		BOOL32 HasNotifyWeight(const TArray<FLOAT>& InWeights, INT32 InPoseIndex)
		{
			return (((InPoseIndex >= 0) && (InPoseIndex < InWeights.Num())
				&& (InWeights[InPoseIndex] > 0.0f)) ? TRUE : FALSE);
		}

		BOOL32 IsMatrixNearlyEqual(const Matrix4x4& InA, const Matrix4x4& InB, FLOAT InTolerance)
		{
			const FLOAT ValuesA[16] = { InA._11, InA._12, InA._13, InA._14, InA._21, InA._22, InA._23, InA._24
				, InA._31, InA._32, InA._33, InA._34, InA._41, InA._42, InA._43, InA._44 };
			const FLOAT ValuesB[16] = { InB._11, InB._12, InB._13, InB._14, InB._21, InB._22, InB._23, InB._24
				, InB._31, InB._32, InB._33, InB._34, InB._41, InB._42, InB._43, InB._44 };
			for (INT32 Index = 0; Index < 16; Index++)
			{
				if (EMath::Abs(ValuesA[Index] - ValuesB[Index]) > InTolerance)
				{
					return FALSE;
				}
			}
			return TRUE;
		}

		BOOL32 AddSkeletonBone(ESkeleton& InOutSkeleton, const EString& InName, const Vector3& InDefaultPosition
			, SHORT InParent, const TArray<SHORT>& InChildren)
		{
			EBoneData Bone;
			Bone.Name = InName;
			Bone.DefaultPosition = InDefaultPosition;
			Bone.DefaultRotation = Quaternion::Identity();
			Bone.DefaultScaling = Vector3::One();
			Bone.Parent = InParent;
			for (INT32 ChildIndex = 0; ChildIndex < InChildren.Num(); ChildIndex++)
			{
				Bone.Children.Add(static_cast<SHORT>(InChildren[ChildIndex]));
			}
			return InOutSkeleton.AddBoneElement(&Bone);
		}

		void FillPoseWithBindPose(const ESkeleton& InSkeleton, TArray<EBoneTransform>& OutPose)
		{
			const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
			OutPose.SetNum(Bones.Num());
			for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
			{
				OutPose[BoneIndex] = EBoneTransform(Bones[BoneIndex].DefaultPosition
					, Bones[BoneIndex].DefaultRotation, Bones[BoneIndex].DefaultScaling);
			}
		}

		Vector3 GetPoolBonePosition(const ESkeletonBoneMemoryPool& InPool, INT32 InBoneIndex)
		{
			const TArray<Matrix4x4>& Matrices = InPool.GetBoneToRootTransforms();
			if ((InBoneIndex < 0) || (InBoneIndex >= Matrices.Num()))
			{
				return Vector3::Zero();
			}
			const Matrix4x4 BoneWorld = Matrices[InBoneIndex].Transpose();
			return Vector3(BoneWorld._41, BoneWorld._42, BoneWorld._43);
		}

		BOOL32 BuildThreeBoneChain(ESkeleton& InOutSkeleton)
		{
			TArray<SHORT> UpperChildren;
			UpperChildren.Add(1);
			TArray<SHORT> LowerChildren;
			LowerChildren.Add(2);
			BOOL32 bOk = AddSkeletonBone(InOutSkeleton, EString(PE_TEXT("Upper")), Vector3(0.0f, 0.0f, 0.0f), -1, UpperChildren);
			bOk = bOk && AddSkeletonBone(InOutSkeleton, EString(PE_TEXT("Lower")), Vector3(0.0f, 0.0f, 10.0f), 0, LowerChildren);
			bOk = bOk && AddSkeletonBone(InOutSkeleton, EString(PE_TEXT("End")), Vector3(0.0f, 0.0f, 10.0f), 1, TArray<SHORT>());
			return bOk;
		}

		BOOL32 BuildFourBoneChain(ESkeleton& InOutSkeleton)
		{
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			TArray<SHORT> FirstChildren;
			FirstChildren.Add(2);
			TArray<SHORT> SecondChildren;
			SecondChildren.Add(3);
			BOOL32 bOk = AddSkeletonBone(InOutSkeleton, EString(PE_TEXT("FabrikRoot")), Vector3(0.0f, 0.0f, 0.0f), -1, RootChildren);
			bOk = bOk && AddSkeletonBone(InOutSkeleton, EString(PE_TEXT("FabrikFirst")), Vector3(0.0f, 0.0f, 10.0f), 0, FirstChildren);
			bOk = bOk && AddSkeletonBone(InOutSkeleton, EString(PE_TEXT("FabrikSecond")), Vector3(0.0f, 0.0f, 10.0f), 1, SecondChildren);
			bOk = bOk && AddSkeletonBone(InOutSkeleton, EString(PE_TEXT("FabrikEnd")), Vector3(0.0f, 0.0f, 10.0f), 2, TArray<SHORT>());
			return bOk;
		}

		/*
		* A component whose only jobs are counting its two tick entry points. It is not tickable,
		* which is exactly the case the animation phase has to cover: a decorative actor that
		* never runs Tick still has to advance its pose.
		*/
		class PAnimationTickProbeComponent final : public PSceneComponent
		{
		public:
			UINT32 AnimationTickCount = 0u;
			UINT32 GameplayTickCount = 0u;

		protected:
			void BeginAddedToScene(PWorld* World) override
			{
				PSceneComponent::BeginAddedToScene(World);
				RegisterAnimationTick();
			}

			void RemovedFromScene() override
			{
				UnregisterAnimationTick();
				PSceneComponent::RemovedFromScene();
			}

			void HandleAnimationTick(FLOAT deltaTime) override
			{
				(void)deltaTime;
				AnimationTickCount += 1u;
			}

			void Tick(FLOAT deltaTime) override
			{
				PSceneComponent::Tick(deltaTime);
				GameplayTickCount += 1u;
			}
		};

		BOOL32 CheckMultiRootBoneRecursion()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityAnimationMultiRoot")));
			TArray<SHORT> RootAChildren;
			RootAChildren.Add(1);
			TArray<SHORT> RootBChildren;
			RootBChildren.Add(3);
			BOOL32 bOk = AddSkeletonBone(Skeleton, EString(PE_TEXT("RootA")), Vector3(0.0f, 0.0f, 0.0f), -1, RootAChildren);
			bOk = bOk && AddSkeletonBone(Skeleton, EString(PE_TEXT("ChildA")), Vector3(0.0f, 0.0f, 10.0f), 0, TArray<SHORT>());
			bOk = bOk && AddSkeletonBone(Skeleton, EString(PE_TEXT("RootB")), Vector3(100.0f, 0.0f, 0.0f), -1, RootBChildren);
			bOk = bOk && AddSkeletonBone(Skeleton, EString(PE_TEXT("ChildB")), Vector3(0.0f, 0.0f, 10.0f), 2, TArray<SHORT>());
			if (!bOk)
			{
				return FALSE;
			}

			ESkeletonBoneMemoryPool Pool(&Skeleton);
			Pool.GenerateFromSkeleton(&Skeleton);
			const TArray<Matrix4x4>& Matrices = Pool.GetBoneToRootTransforms();
			if (Matrices.Num() != 4)
			{
				return FALSE;
			}
			// The pool stores transposed world matrices; transpose back before reading the
			// translation row.
			const Matrix4x4 ChildAWorld = Matrices[1].Transpose();
			const Matrix4x4 ChildBWorld = Matrices[3].Transpose();
			const BOOL32 bChildA = IsVectorNearlyEqual(Vector3(ChildAWorld._41, ChildAWorld._42, ChildAWorld._43)
				, Vector3(0.0f, 0.0f, 10.0f), 1.0e-3f);
			const BOOL32 bChildB = IsVectorNearlyEqual(Vector3(ChildBWorld._41, ChildBWorld._42, ChildBWorld._43)
				, Vector3(100.0f, 0.0f, 10.0f), 1.0e-3f);
			return (bChildA && bChildB);
		}

		BOOL32 BuildTwoBoneRig(ESkeleton& OutSkeleton, ESkeletonAnimation& OutAnimation
			, ESkeletonBinding& OutBinding)
		{
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			BOOL32 bOk = AddSkeletonBone(OutSkeleton, EString(PE_TEXT("Root")), Vector3(0.0f, 0.0f, 0.0f), -1, RootChildren);
			bOk = bOk && AddSkeletonBone(OutSkeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 10.0f), 0, TArray<SHORT>());

			ESkeletonAnimationClip Clip(EString(PE_TEXT("GraphClip")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve Curve(EString(PE_TEXT("Child")));
			Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
			Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(0.0f, 0.0f, 20.0f)));
			Clip.AnimationCurves.Add(Curve);
			bOk = bOk && OutAnimation.AddAnimationClip(Clip);
			bOk = bOk && OutBinding.Bind(&OutSkeleton, &OutAnimation);
			return bOk;
		}

		BOOL32 CheckPoseGraphSequenceSampling()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityAnimationGraphSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityAnimationGraph")));
			ESkeletonBinding Binding;
			if (!BuildTwoBoneRig(Skeleton, Animation, Binding))
			{
				return FALSE;
			}

			EAnimationClipPlayer DirectPlayer;
			DirectPlayer.SetClip(Animation.GetAnimationClip(0), 0);
			DirectPlayer.SetLoopMode(ANIMATION_LOOP_ONCE);
			DirectPlayer.Play();
			DirectPlayer.Advance(0.5f);
			TArray<EBoneTransform> DirectPose;
			FillPoseWithBindPose(Skeleton, DirectPose);
			if (!DirectPlayer.Evaluate(Binding, DirectPose))
			{
				return FALSE;
			}
			if (!IsVectorNearlyEqual(DirectPose[1].Position, Vector3(0.0f, 0.0f, 15.0f), 1.0e-3f))
			{
				return FALSE;
			}

			EAnimationClipPlayer GraphPlayer;
			GraphPlayer.SetClip(Animation.GetAnimationClip(0), 0);
			GraphPlayer.SetLoopMode(ANIMATION_LOOP_ONCE);
			GraphPlayer.Play();
			GraphPlayer.Advance(0.5f);

			FAnimGraphInstance Graph;
			Graph.SetBoneNum(Skeleton.GetBoneCount());
			const INT32 SequencePoseIndex = Graph.AllocatePose();
			const INT32 OutputPoseIndex = Graph.AllocatePose();
			FAnimNode_SequencePlayer SequenceNode;
			SequenceNode.Initialize(GraphPlayer, Binding);
			SequenceNode.SetPoseIndex(SequencePoseIndex);
			FAnimNode_Output OutputNode;
			OutputNode.SetPoseIndex(OutputPoseIndex);
			OutputNode.SetInputPoseIndex(SequencePoseIndex);
			Graph.AddNode(&SequenceNode);
			Graph.AddNode(&OutputNode);
			Graph.SetOutputPoseIndex(OutputPoseIndex);

			FBoneContainer BoneContainer;
			BoneContainer.Initialize(&Skeleton);
			FAnimEvaluateContext Context;
			Context.Skeleton = &Skeleton;
			Context.Binding = &Binding;
			Context.BoneContainer = &BoneContainer;
			const FAnimPose& Pose = Graph.Evaluate(Context);
			if ((!Pose.bValid) || (Pose.GetBoneNum() != Skeleton.GetBoneCount()))
			{
				return FALSE;
			}
			return IsVectorNearlyEqual(Pose.LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 15.0f), 1.0e-3f);
		}

		BOOL32 CheckPoseGraphCrossFade()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityAnimationFadeSkeleton")));
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			BOOL32 bOk = AddSkeletonBone(Skeleton, EString(PE_TEXT("Root")), Vector3(0.0f, 0.0f, 0.0f), -1, RootChildren);
			bOk = bOk && AddSkeletonBone(Skeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 10.0f), 0, TArray<SHORT>());

			ESkeletonAnimationClip ClipA(EString(PE_TEXT("FadeA")));
			ClipA.Duration = 30.0f;
			ClipA.TicksPerSecond = 30.0f;
			EBoneAnimationCurve CurveA(EString(PE_TEXT("Child")));
			CurveA.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
			ClipA.AnimationCurves.Add(CurveA);

			ESkeletonAnimationClip ClipB(EString(PE_TEXT("FadeB")));
			ClipB.Duration = 30.0f;
			ClipB.TicksPerSecond = 30.0f;
			EBoneAnimationCurve CurveB(EString(PE_TEXT("Child")));
			CurveB.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 20.0f)));
			ClipB.AnimationCurves.Add(CurveB);

			ESkeletonAnimation Animation(EString(PE_TEXT("SanityAnimationFade")));
			bOk = bOk && Animation.AddAnimationClip(ClipA);
			bOk = bOk && Animation.AddAnimationClip(ClipB);
			ESkeletonBinding Binding;
			bOk = bOk && Binding.Bind(&Skeleton, &Animation);
			if (!bOk)
			{
				return FALSE;
			}

			EAnimationClipPlayer PlayerA;
			PlayerA.SetClip(Animation.GetAnimationClip(0), 0);
			PlayerA.SetLoopMode(ANIMATION_LOOP_ONCE);
			PlayerA.Play();
			PlayerA.Advance(0.1f);
			EAnimationClipPlayer PlayerB;
			PlayerB.SetClip(Animation.GetAnimationClip(1), 1);
			PlayerB.SetLoopMode(ANIMATION_LOOP_ONCE);
			PlayerB.Play();
			PlayerB.Advance(0.1f);

			FAnimGraphInstance Graph;
			Graph.SetBoneNum(Skeleton.GetBoneCount());
			const INT32 PoseA = Graph.AllocatePose();
			const INT32 PoseB = Graph.AllocatePose();
			const INT32 BlendPose = Graph.AllocatePose();
			const INT32 OutputPose = Graph.AllocatePose();

			FAnimNode_SequencePlayer NodeA;
			NodeA.Initialize(PlayerA, Binding);
			NodeA.SetPoseIndex(PoseA);
			FAnimNode_SequencePlayer NodeB;
			NodeB.Initialize(PlayerB, Binding);
			NodeB.SetPoseIndex(PoseB);
			FAnimNode_BlendList BlendNode;
			BlendNode.SetPoseIndex(BlendPose);
			BlendNode.SetInputPoseIndices(PoseA, PoseB);
			FAnimNode_Output OutputNode;
			OutputNode.SetPoseIndex(OutputPose);
			OutputNode.SetInputPoseIndex(BlendPose);
			Graph.AddNode(&NodeA);
			Graph.AddNode(&NodeB);
			Graph.AddNode(&BlendNode);
			Graph.AddNode(&OutputNode);
			Graph.SetOutputPoseIndex(OutputPose);

			FBoneContainer BoneContainer;
			BoneContainer.Initialize(&Skeleton);
			FAnimEvaluateContext Context;
			Context.Skeleton = &Skeleton;
			Context.Binding = &Binding;
			Context.BoneContainer = &BoneContainer;

			BlendNode.SetWeight(0.0f);
			if (!IsVectorNearlyEqual(Graph.Evaluate(Context).LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 10.0f), 1.0e-3f))
			{
				return FALSE;
			}
			BlendNode.SetWeight(0.5f);
			if (!IsVectorNearlyEqual(Graph.Evaluate(Context).LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 15.0f), 1.0e-3f))
			{
				return FALSE;
			}
			BlendNode.SetWeight(1.0f);
			return IsVectorNearlyEqual(Graph.Evaluate(Context).LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 20.0f), 1.0e-3f);
		}

		BOOL32 CheckAnimationParameterBlock()
		{
			TArray<FAnimParameterInit> Inits;
			FAnimParameterInit FloatParam;
			FloatParam.Name = EString(PE_TEXT("Speed"));
			FloatParam.Type = EAnimParameterValueType::Float;
			FloatParam.DefaultFloat = 1.5f;
			Inits.Add(FloatParam);
			FAnimParameterInit BoolParam;
			BoolParam.Name = EString(PE_TEXT("Grounded"));
			BoolParam.Type = EAnimParameterValueType::Bool;
			BoolParam.DefaultBool = FALSE;
			Inits.Add(BoolParam);
			FAnimParameterInit TriggerParam;
			TriggerParam.Name = EString(PE_TEXT("Hit"));
			TriggerParam.Type = EAnimParameterValueType::Trigger;
			Inits.Add(TriggerParam);

			FAnimParameterBlock Block;
			Block.Initialize(Inits);
			if ((Block.GetNum() != 3) || (Block.IsEmpty())) return FALSE;
			if (EMath::Abs(Block.GetFloat(Block.FindIndex(EString(PE_TEXT("Speed")))) - 1.5f) > 1.0e-4f) return FALSE;

			const INT32 SpeedIndex = Block.FindIndex(EString(PE_TEXT("Speed")));
			const INT32 GroundedIndex = Block.FindIndex(EString(PE_TEXT("Grounded")));
			const INT32 HitIndex = Block.FindIndex(EString(PE_TEXT("Hit")));
			if ((!Block.SetFloat(SpeedIndex, 2.5f)) || (EMath::Abs(Block.GetFloat(SpeedIndex) - 2.5f) > 1.0e-4f)) return FALSE;
			if (!Block.SetBool(GroundedIndex, TRUE) || (!Block.GetBool(GroundedIndex))) return FALSE;
			if (!Block.SetTrigger(HitIndex) || (!Block.GetTrigger(HitIndex))) return FALSE;
			if (!Block.ConsumeTrigger(HitIndex) || (Block.GetTrigger(HitIndex))) return FALSE;
			// Type mismatches are rejected instead of silently writing another slot.
			if (Block.SetFloat(GroundedIndex, 1.0f)) return FALSE;
			if (Block.SetTrigger(SpeedIndex)) return FALSE;
			Block.Reset();
			return (Block.IsEmpty() ? TRUE : FALSE);
		}

		BOOL32 CheckAnimationSlotNode()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanitySlotSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanitySlotAnimation")));
			ESkeletonBinding Binding;
			if (!BuildTwoBoneRig(Skeleton, Animation, Binding))
			{
				return FALSE;
			}
			const ESkeletonAnimationClip* Clip = Animation.GetAnimationClip(0);
			if (!Clip)
			{
				return FALSE;
			}

			EAnimMontage Montage;
			Montage.Name = EString(PE_TEXT("SanitySlotMontage"));
			EAnimMontageSection Section;
			Section.Name = EString(PE_TEXT("Attack"));
			Section.ClipName = Clip->ClipName;
			Section.SlotName = EString(PE_TEXT("UpperBody"));
			Section.LoopMode = ANIMATION_LOOP_ONCE;
			Section.PlayRate = 1.0f;
			Section.BlendInSeconds = 0.01f;
			Section.BlendOutSeconds = 0.01f;
			Section.BoneMask.BoneNames.Add(EString(PE_TEXT("Child")));
			Section.BoneMask.Weight = 1.0f;
			Montage.Sections.Add(Section);
			if (!Montage.RebuildMappings() || (!Montage.IsValid()))
			{
				return FALSE;
			}

			TUniquePtr<EAnimMontageInstance> Instance = EMemory::MakeUnique<EAnimMontageInstance>();
			if ((!Instance) || (!Instance->SetMontage(&Montage, EString(PE_TEXT("Attack")), &Skeleton, &Animation)))
			{
				return FALSE;
			}

			FAnimNode_Slot Slot;
			Slot.SetPoseIndex(1);
			Slot.SetInputPoseIndex(0);
			Slot.AddMontage(static_cast<TUniquePtr<EAnimMontageInstance>&&>(Instance));

			TArray<FAnimPose> Poses;
			Poses.SetNum(2);
			Poses[0].ResetToDefault(Skeleton);
			Poses[1].ResetToDefault(Skeleton);

			FAnimUpdateContext UpdateContext;
			UpdateContext.DeltaSeconds = 0.5f;
			Slot.Update(UpdateContext);

			FAnimEvaluateContext EvaluateContext;
			EvaluateContext.Skeleton = &Skeleton;
			EvaluateContext.Binding = &Binding;
			EvaluateContext.Poses = &Poses;
			FAnimPose Layered;
			Slot.Evaluate(EvaluateContext, Layered);
			if (!IsVectorNearlyEqual(Layered.LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 15.0f), 1.0e-3f))
			{
				return FALSE;
			}
			// The mask only names Child, so the root keeps the base transform.
			if (!IsVectorNearlyEqual(Layered.LocalTransforms[0].Position, Vector3(0.0f, 0.0f, 0.0f), 1.0e-3f))
			{
				return FALSE;
			}

			// A slot with no layers is a pass-through.
			FAnimNode_Slot EmptySlot;
			EmptySlot.SetPoseIndex(1);
			EmptySlot.SetInputPoseIndex(0);
			FAnimPose Passthrough;
			EmptySlot.Evaluate(EvaluateContext, Passthrough);
			return IsVectorNearlyEqual(Passthrough.LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 10.0f), 1.0e-3f);
		}

		BOOL32 CheckMontageCurvePropagation()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityMontageCurveSkeleton")));
			if (!BuildThreeBoneChain(Skeleton))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityMontageCurveAnimation")));
			ESkeletonAnimationClip Clip(EString(PE_TEXT("Curved")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve BoneCurve(EString(PE_TEXT("Lower")));
			BoneCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
			BoneCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(0.0f, 0.0f, 20.0f)));
			Clip.AnimationCurves.Add(BoneCurve);
			EFloatAnimationCurve FloatCurve(EString(PE_TEXT("MontageCurve")));
			FloatCurve.Keys.Add(EFloatAnimationCurve::TKey(0.0f, 0.25f));
			FloatCurve.Keys.Add(EFloatAnimationCurve::TKey(30.0f, 1.0f));
			Clip.FloatCurves.Add(FloatCurve);
			if (!Animation.AddAnimationClip(Clip))
			{
				return FALSE;
			}

			EAnimMontage Montage;
			Montage.Name = EString(PE_TEXT("SanityMontageCurve"));
			EAnimMontageSection Section;
			Section.Name = EString(PE_TEXT("Curve"));
			Section.ClipName = Clip.ClipName;
			Section.SlotName = EString(PE_TEXT("UpperBody"));
			Section.LoopMode = ANIMATION_LOOP_ONCE;
			Section.PlayRate = 1.0f;
			Section.BlendInSeconds = 0.0f;
			Section.BlendOutSeconds = 0.1f;
			Montage.Sections.Add(Section);
			if ((!Montage.RebuildMappings()) || (!Montage.IsValid()))
			{
				return FALSE;
			}

			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}
			EAnimMontageInstance Instance;
			if (!Instance.SetMontage(&Montage, EString(PE_TEXT("Curve")), &Skeleton, &Animation))
			{
				return FALSE;
			}
			FAnimPose Pose;
			Pose.ResetToDefault(Skeleton);
			if (!Instance.Evaluate(Binding, Pose))
			{
				return FALSE;
			}
			const FLOAT CurveValue = EAnimCurveMath::FindValue(Pose.Curves, EString(PE_TEXT("MontageCurve")), -1.0f);
			return (EMath::Abs(CurveValue - 0.25f) <= 1.0e-4f) ? TRUE : FALSE;
		}

		BOOL32 CheckMontageSectionCrossFade()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanitySectionFadeSkeleton")));
			if (!BuildThreeBoneChain(Skeleton))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanitySectionFadeAnimation")));
			auto AddClip = [&Animation](const EString& InName, FLOAT InCurveValue) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve BoneCurve(EString(PE_TEXT("Lower")));
				BoneCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
				Clip.AnimationCurves.Add(BoneCurve);
				EFloatAnimationCurve Curve(EString(PE_TEXT("SectionWeight")));
				Curve.Keys.Add(EFloatAnimationCurve::TKey(0.0f, InCurveValue));
				Clip.FloatCurves.Add(Curve);
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddClip(EString(PE_TEXT("SectionA")), 0.25f))
				|| (!AddClip(EString(PE_TEXT("SectionB")), 0.75f)))
			{
				return FALSE;
			}

			EAnimMontage Montage;
			Montage.Name = EString(PE_TEXT("SanitySectionFade"));
			EAnimMontageSection SectionA;
			SectionA.Name = EString(PE_TEXT("A"));
			SectionA.ClipName = EString(PE_TEXT("SectionA"));
			SectionA.SlotName = EString(PE_TEXT("UpperBody"));
			SectionA.LoopMode = ANIMATION_LOOP_ONCE;
			SectionA.BlendInSeconds = 0.0f;
			SectionA.BlendOutSeconds = 0.1f;
			Montage.Sections.Add(SectionA);
			EAnimMontageSection SectionB = SectionA;
			SectionB.Name = EString(PE_TEXT("B"));
			SectionB.ClipName = EString(PE_TEXT("SectionB"));
			SectionB.BlendInSeconds = 0.1f;
			Montage.Sections.Add(SectionB);
			if ((!Montage.RebuildMappings()) || (!Montage.IsValid()))
			{
				return FALSE;
			}

			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}
			EAnimMontageInstance Instance;
			if (!Instance.SetMontage(&Montage, EString(PE_TEXT("A")), &Skeleton, &Animation))
			{
				return FALSE;
			}
			if (!Instance.TransitionToSection(EString(PE_TEXT("B")), 0.1f) || (!Instance.IsCrossFadingSection()))
			{
				return FALSE;
			}
			Instance.Update(0.05f);
			FAnimPose Pose;
			Pose.ResetToDefault(Skeleton);
			if (!Instance.Evaluate(Binding, Pose))
			{
				return FALSE;
			}
			const FLOAT MidValue = EAnimCurveMath::FindValue(Pose.Curves, EString(PE_TEXT("SectionWeight")), -1.0f);
			Instance.Update(0.06f);
			Pose.ResetToDefault(Skeleton);
			if (!Instance.Evaluate(Binding, Pose))
			{
				return FALSE;
			}
			const FLOAT EndValue = EAnimCurveMath::FindValue(Pose.Curves, EString(PE_TEXT("SectionWeight")), -1.0f);
			return ((EMath::Abs(MidValue - 0.5f) <= 0.02f)
				&& (EMath::Abs(EndValue - 0.75f) <= 1.0e-3f)
				&& (Instance.IsCrossFadingSection() == FALSE)) ? TRUE : FALSE;
		}

		BOOL32 CheckMontageSectionInertialization()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanitySectionInertiaSkeleton")));
			if (!BuildThreeBoneChain(Skeleton))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanitySectionInertiaAnimation")));
			auto AddClip = [&Animation](const EString& InName, FLOAT InZ, FLOAT InCurve) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve BoneCurve(EString(PE_TEXT("Lower")));
				BoneCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, InZ)));
				Clip.AnimationCurves.Add(BoneCurve);
				EFloatAnimationCurve Curve(EString(PE_TEXT("SectionWeight")));
				Curve.Keys.Add(EFloatAnimationCurve::TKey(0.0f, InCurve));
				Clip.FloatCurves.Add(Curve);
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddClip(EString(PE_TEXT("InertiaA")), 10.0f, 0.25f))
				|| (!AddClip(EString(PE_TEXT("InertiaB")), 30.0f, 0.75f)))
			{
				return FALSE;
			}

			EAnimMontage Montage;
			Montage.Name = EString(PE_TEXT("SanitySectionInertia"));
			EAnimMontageSection SectionA;
			SectionA.Name = EString(PE_TEXT("A"));
			SectionA.ClipName = EString(PE_TEXT("InertiaA"));
			SectionA.SlotName = EString(PE_TEXT("UpperBody"));
			SectionA.LoopMode = ANIMATION_LOOP_ONCE;
			SectionA.BlendInSeconds = 0.0f;
			Montage.Sections.Add(SectionA);
			EAnimMontageSection SectionB = SectionA;
			SectionB.Name = EString(PE_TEXT("B"));
			SectionB.ClipName = EString(PE_TEXT("InertiaB"));
			SectionB.BlendInSeconds = 0.1f;
			SectionB.bInertialization = TRUE;
			Montage.Sections.Add(SectionB);
			if ((!Montage.RebuildMappings()) || (!Montage.IsValid()))
			{
				return FALSE;
			}

			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}
			EAnimMontageInstance Instance;
			if (!Instance.SetMontage(&Montage, EString(PE_TEXT("A")), &Skeleton, &Animation)
				|| (!Instance.TransitionToSection(EString(PE_TEXT("B")), 0.1f)))
			{
				return FALSE;
			}
			// First evaluated frame starts the inertial blend: the layer is still the outgoing
			// pose, while curves already follow the target section.
			Instance.Update(0.05f);
			FAnimPose Pose;
			Pose.ResetToDefault(Skeleton);
			if (!Instance.Evaluate(Binding, Pose))
			{
				return FALSE;
			}
			const FLOAT StartZ = Pose.LocalTransforms[1].Position.z;
			const FLOAT StartCurve = EAnimCurveMath::FindValue(Pose.Curves, EString(PE_TEXT("SectionWeight")), -1.0f);
			// Hermite midpoint keeps half the source offset: (10 + 30) / 2 = 20.
			Instance.Update(0.05f);
			Pose.ResetToDefault(Skeleton);
			if (!Instance.Evaluate(Binding, Pose))
			{
				return FALSE;
			}
			const FLOAT MidZ = Pose.LocalTransforms[1].Position.z;
			Instance.Update(0.1f);
			Pose.ResetToDefault(Skeleton);
			if (!Instance.Evaluate(Binding, Pose))
			{
				return FALSE;
			}
			const FLOAT EndZ = Pose.LocalTransforms[1].Position.z;

			return ((EMath::Abs(StartZ - 10.0f) <= 0.05f)
				&& (EMath::Abs(StartCurve - 0.75f) <= 1.0e-4f)
				&& (MidZ > 19.0f) && (MidZ < 21.0f)
				&& (EMath::Abs(EndZ - 30.0f) <= 0.05f)) ? TRUE : FALSE;
		}

		BOOL32 CheckMontageCurveOverrideNoDouble()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityMontageCurveSkeleton")));
			if (!BuildThreeBoneChain(Skeleton))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityMontageCurveAnim")));
			ESkeletonAnimationClip Clip = ESkeletonAnimationClip(EString(PE_TEXT("CurveClip")));
			Clip.Duration = 9.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve BoneCurve(EString(PE_TEXT("Lower")));
			BoneCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
			Clip.AnimationCurves.Add(BoneCurve);
			EFloatAnimationCurve FloatCurve(EString(PE_TEXT("Override")));
			FloatCurve.Keys.Add(EFloatAnimationCurve::TKey(0.0f, 1.0f));
			Clip.FloatCurves.Add(FloatCurve);
			if (!Animation.AddAnimationClip(Clip))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}
			auto EvaluateCurve = [&Skeleton, &Animation, &Binding, &Clip](BOOL32 InIsAdditive
				, FLOAT InBaseValue, FLOAT& OutValue) -> BOOL32
			{
				EAnimMontage Montage;
				Montage.Name = EString(PE_TEXT("SanityMontageCurveMontage"));
				EAnimMontageSection Section;
				Section.Name = EString(PE_TEXT("Curve"));
				Section.ClipName = Clip.ClipName;
				Section.SlotName = EString(PE_TEXT("UpperBody"));
				Section.LoopMode = EAnimationLoopMode::ANIMATION_LOOP_ONCE;
				Section.BlendInSeconds = 0.0f;
				Section.BlendOutSeconds = 0.05f;
				Section.BoneMask.Weight = 1.0f;
				Section.bAdditive = InIsAdditive;
				Montage.Sections.Add(Section);
				if ((!Montage.RebuildMappings()) || (!Montage.IsValid()))
				{
					return FALSE;
				}
				EAnimMontageInstance Instance;
				if ((!Instance.SetMontage(&Montage, Section.Name, &Skeleton, &Animation))
					|| (!Instance.Update(0.05f)))
				{
					return FALSE;
				}
				FAnimPose Pose;
				Pose.ResetToDefault(Skeleton);
				EAnimCurveMath::SetValue(Pose.Curves, EString(PE_TEXT("Override")), InBaseValue);
				if (!Instance.Evaluate(Binding, Pose))
				{
					return FALSE;
				}
				OutValue = EAnimCurveMath::FindValue(Pose.Curves, EString(PE_TEXT("Override")), -1.0f);
				return TRUE;
			};
			FLOAT OverrideValue = -1.0f;
			if ((!EvaluateCurve(FALSE, 1.0f, OverrideValue))
				|| (EMath::Abs(OverrideValue - 1.0f) > 1.0e-4f))
			{
				return FALSE;
			}
			FLOAT AdditiveValue = -1.0f;
			if ((!EvaluateCurve(TRUE, 1.0f, AdditiveValue))
				|| (EMath::Abs(AdditiveValue - 2.0f) > 1.0e-4f))
			{
				return FALSE;
			}
			return TRUE;
		}

		BOOL32 CheckMontageRuntimeLoopMode()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityMontageLoopSkeleton")));
			if (!BuildThreeBoneChain(Skeleton))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityMontageLoopAnim")));
			ESkeletonAnimationClip Clip = ESkeletonAnimationClip(EString(PE_TEXT("LoopClip")));
			Clip.Duration = 9.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve BoneCurve(EString(PE_TEXT("Lower")));
			BoneCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
			Clip.AnimationCurves.Add(BoneCurve);
			if (!Animation.AddAnimationClip(Clip))
			{
				return FALSE;
			}
			EAnimMontage Montage;
			Montage.Name = EString(PE_TEXT("SanityMontageLoopMontage"));
			EAnimMontageSection Section;
			Section.Name = EString(PE_TEXT("Loop"));
			Section.ClipName = Clip.ClipName;
			Section.SlotName = EString(PE_TEXT("UpperBody"));
			Section.LoopMode = EAnimationLoopMode::ANIMATION_LOOP_REPEAT;
			Section.BlendInSeconds = 0.0f;
			Section.BlendOutSeconds = 0.05f;
			Section.BoneMask.Weight = 1.0f;
			Montage.Sections.Add(Section);
			if ((!Montage.RebuildMappings()) || (!Montage.IsValid()))
			{
				return FALSE;
			}
			EAnimMontageInstance Instance;
			if (!Instance.SetMontage(&Montage, Section.Name, &Skeleton, &Animation))
			{
				return FALSE;
			}
			Instance.SetLoopMode(EAnimationLoopMode::ANIMATION_LOOP_ONCE);
			for (INT32 Step = 0; Step < 5; Step++)
			{
				Instance.Update(0.1f);

			}
			// The authored section is REPEAT, but the runtime player was switched to ONCE and
			// the one-shot completion path must stop the montage instead of looping forever.

			return ((Instance.IsStopping() != FALSE) || (Instance.IsPlaying() == FALSE)) ? TRUE : FALSE;
		}

		BOOL32 CheckMontageCrossSlotSection()
		{
			ESkeleton* SkeletonResource = new ESkeleton(EString(PE_TEXT("SanityMontageSlotSkeleton")));
			if (!BuildThreeBoneChain(*SkeletonResource))
			{
				delete SkeletonResource;
				return FALSE;
			}
			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityMontageSlotSkeleton"))
				, EString(PE_TEXT("SanityMontageSlotSkeleton")));
			if (!SkeletonAsset.StorageResourceInternal([SkeletonResource]() -> ESkeleton* { return SkeletonResource; }))
			{
				return FALSE;
			}
			ESkeletonAnimation* AnimationResource = new ESkeletonAnimation(EString(PE_TEXT("SanityMontageSlotAnim")));
			auto AddClip = [AnimationResource](const CHAR* InName) -> BOOL32
			{
				ESkeletonAnimationClip Clip = ESkeletonAnimationClip(EString(InName));
				Clip.Duration = 9.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve Curve(EString(PE_TEXT("Lower")));
				Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
				Clip.AnimationCurves.Add(Curve);
				return AnimationResource->AddAnimationClip(Clip);
			};
			if ((!AddClip(PE_TEXT("AOne"))) || (!AddClip(PE_TEXT("ATwo"))) || (!AddClip(PE_TEXT("BOnly"))))
			{
				delete AnimationResource;
				return FALSE;
			}
			ESkeletonAnimationAsset AnimationAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityMontageSlotAnim"))
				, EString(PE_TEXT("SanityMontageSlotAnim")));
			if (!AnimationAsset.StorageResourceInternal([AnimationResource]() -> ESkeletonAnimation* { return AnimationResource; }))
			{
				return FALSE;
			}
			EAnimMontage MontageA;
			MontageA.Name = EString(PE_TEXT("SanityMontageSlotA"));
			EAnimMontageSection One;
			One.Name = EString(PE_TEXT("One"));
			One.ClipName = EString(PE_TEXT("AOne"));
			One.SlotName = EString(PE_TEXT("SlotA"));
			One.LoopMode = EAnimationLoopMode::ANIMATION_LOOP_ONCE;
			One.BlendInSeconds = 0.0f;
			One.BlendOutSeconds = 0.05f;
			One.NextSectionName = EString(PE_TEXT("Two"));
			One.BoneMask.Weight = 1.0f;
			MontageA.Sections.Add(One);
			EAnimMontageSection Two = One;
			Two.Name = EString(PE_TEXT("Two"));
			Two.ClipName = EString(PE_TEXT("ATwo"));
			Two.SlotName = EString(PE_TEXT("SlotB"));
			Two.NextSectionName = EString();
			MontageA.Sections.Add(Two);
			EAnimMontage MontageB;
			MontageB.Name = EString(PE_TEXT("SanityMontageSlotB"));
			EAnimMontageSection Only = One;
			Only.Name = EString(PE_TEXT("Only"));
			Only.ClipName = EString(PE_TEXT("BOnly"));
			Only.SlotName = EString(PE_TEXT("SlotB"));
			Only.LoopMode = EAnimationLoopMode::ANIMATION_LOOP_REPEAT;
			Only.NextSectionName = EString();
			MontageB.Sections.Add(Only);
			if ((!MontageA.RebuildMappings()) || (!MontageA.IsValid())
				|| (!MontageB.RebuildMappings()) || (!MontageB.IsValid()))
			{
				return FALSE;
			}
			PSkeletalMeshComponent Component;
			Component.SetSkeletonAsset(&SkeletonAsset);
			if (!Component.SetAnimationAsset(&AnimationAsset))
			{
				return FALSE;
			}
			EAnimInstance* Instance = Component.GetAnimInstance();
			if ((!Instance) || (!Component.PlayMontage(&MontageB, Only.Name))
				|| (!Component.PlayMontage(&MontageA, One.Name)))
			{
				return FALSE;
			}
			// One finishes and chains into slot B, which is already occupied by MontageB.
			Instance->Update(0.4f);
			const EAnimMontageInstance* SlotB = Instance->GetMontageInstanceBySlot(EString(PE_TEXT("SlotB")));
			return ((SlotB != nullptr) && (SlotB->GetMontage() == &MontageA)) ? TRUE : FALSE;
		}

		BOOL32 CheckMontageDelegates()
		{
			ESkeleton* SkeletonResource = new ESkeleton(EString(PE_TEXT("SanityMontageEventSkeleton")));
			if (!BuildThreeBoneChain(*SkeletonResource))
			{
				delete SkeletonResource;
				return FALSE;
			}
			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityMontageEventSkeleton"))
				, EString(PE_TEXT("SanityMontageEventSkeleton")));
			if (!SkeletonAsset.StorageResourceInternal([SkeletonResource]() -> ESkeleton* { return SkeletonResource; }))
			{
				return FALSE;
			}
			ESkeletonAnimation* AnimationResource = new ESkeletonAnimation(EString(PE_TEXT("SanityMontageEventAnim")));
			ESkeletonAnimationClip Clip = ESkeletonAnimationClip(EString(PE_TEXT("EventClip")));
			Clip.Duration = 9.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve Curve(EString(PE_TEXT("Lower")));
			Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
			Clip.AnimationCurves.Add(Curve);
			if (!AnimationResource->AddAnimationClip(Clip))
			{
				delete AnimationResource;
				return FALSE;
			}
			ESkeletonAnimationAsset AnimationAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityMontageEventAnim"))
				, EString(PE_TEXT("SanityMontageEventAnim")));
			if (!AnimationAsset.StorageResourceInternal([AnimationResource]() -> ESkeletonAnimation* { return AnimationResource; }))
			{
				return FALSE;
			}
			EAnimMontage Montage;
			Montage.Name = EString(PE_TEXT("SanityMontageEvent"));
			EAnimMontageSection Section;
			Section.Name = EString(PE_TEXT("Event"));
			Section.ClipName = Clip.ClipName;
			Section.SlotName = EString(PE_TEXT("UpperBody"));
			Section.LoopMode = EAnimationLoopMode::ANIMATION_LOOP_ONCE;
			Section.BlendInSeconds = 0.0f;
			Section.BlendOutSeconds = 0.05f;
			Section.BoneMask.Weight = 1.0f;
			Montage.Sections.Add(Section);
			if ((!Montage.RebuildMappings()) || (!Montage.IsValid()))
			{
				return FALSE;
			}
			PSkeletalMeshComponent Component;
			Component.SetSkeletonAsset(&SkeletonAsset);
			if (!Component.SetAnimationAsset(&AnimationAsset))
			{
				return FALSE;
			}
			EAnimInstance* Instance = Component.GetAnimInstance();
			if (!Instance)
			{
				return FALSE;
			}
			INT32 BlendOutCount = 0;
			INT32 EndedCount = 0;
			BOOL32 bLastInterrupted = TRUE;
			Instance->OnMontageBlendingOut.Add([&](const EAnimMontage* InMontage, BOOL32 bInterrupted) -> void
			{
				if (InMontage == &Montage)
				{
					BlendOutCount += 1;
					bLastInterrupted = bInterrupted;
				}
			});
			Instance->OnMontageEnded.Add([&](const EAnimMontage* InMontage, BOOL32 bInterrupted) -> void
			{
				if (InMontage == &Montage)
				{
					EndedCount += 1;
					bLastInterrupted = bInterrupted;
				}
			});
			if (!Component.PlayMontage(&Montage, Section.Name))
			{
				return FALSE;
			}
			Instance->Update(0.4f);
			Instance->Update(0.1f);

			if ((BlendOutCount != 1) || (EndedCount != 1) || (bLastInterrupted != FALSE))
			{
				return FALSE;
			}
			if (!Component.PlayMontage(&Montage, Section.Name))
			{
				return FALSE;
			}
			Instance->Update(0.05f);
			Component.StopMontage(0.05f);
			Instance->Update(0.1f);

			return ((BlendOutCount == 2) && (EndedCount == 2) && (bLastInterrupted != FALSE)) ? TRUE : FALSE;
		}

		BOOL32 CheckMontageSectionAnimationAsset()
		{
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanitySectionAssetMontage\",\"Skeleton\":\"SanitySectionAssetSkeleton\","
				"\"Animation\":\"SanityBaseAnimation\",\"Sections\":["
				"{\"Name\":\"Base\",\"Clip\":\"BaseClip\",\"Slot\":\"Default\",\"Loop\":\"Once\"},"
				"{\"Name\":\"Override\",\"Clip\":\"OverrideClip\",\"Animation\":\"SanityOverrideAnimation\","
				"\"Slot\":\"Default\",\"Loop\":\"Once\",\"Next\":\"\"}]}"));
			EString Error;
			EAnimMontage* Montage = EAnimMontageManager::GetManagerSingleton()->BuildTransientMontage(Json, Error);
			if (!Montage)
			{
				return FALSE;
			}
			const BOOL32 bOk = ((Montage->Sections.Num() == 2)
				&& (Montage->Sections[0].AnimationAssetName.Length() == 0u)
				&& (Montage->Sections[1].AnimationAssetName == EString(PE_TEXT("SanityOverrideAnimation")))) ? TRUE : FALSE;
			delete Montage;
			return bOk;
		}

		BOOL32 CheckMontageSectionChain()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanitySectionChainSkeleton")));
			if (!BuildThreeBoneChain(Skeleton))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanitySectionChainAnimation")));
			auto AddChainClip = [&Animation](const EString& InName, FLOAT InChildZ) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve Curve(EString(PE_TEXT("Lower")));
				Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, InChildZ)));
				Clip.AnimationCurves.Add(Curve);
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddChainClip(EString(PE_TEXT("ChainA")), 10.0f))
				|| (!AddChainClip(EString(PE_TEXT("ChainB")), 20.0f)))
			{
				return FALSE;
			}

			EAnimMontage Montage;
			Montage.Name = EString(PE_TEXT("SanitySectionChain"));
			EAnimMontageSection SectionA;
			SectionA.Name = EString(PE_TEXT("A"));
			SectionA.ClipName = EString(PE_TEXT("ChainA"));
			SectionA.SlotName = EString(PE_TEXT("UpperBody"));
			SectionA.LoopMode = ANIMATION_LOOP_ONCE;
			SectionA.NextSectionName = EString(PE_TEXT("B"));
			SectionA.BlendInSeconds = 0.0f;
			SectionA.BlendOutSeconds = 0.1f;
			Montage.Sections.Add(SectionA);
			EAnimMontageSection SectionB = SectionA;
			SectionB.Name = EString(PE_TEXT("B"));
			SectionB.ClipName = EString(PE_TEXT("ChainB"));
			SectionB.NextSectionName = EString();
			SectionB.BlendInSeconds = 0.1f;
			Montage.Sections.Add(SectionB);
			if ((!Montage.RebuildMappings()) || (!Montage.IsValid()))
			{
				return FALSE;
			}

			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}
			EAnimMontageInstance Instance;
			if (!Instance.SetMontage(&Montage, EString(PE_TEXT("A")), &Skeleton, &Animation))
			{
				return FALSE;
			}
			Instance.Update(1.1f);
			if (!Instance.HasPendingSectionTransition() || (!Instance.ApplyPendingSectionTransition()))
			{
				return FALSE;
			}
			return ((Instance.GetSectionIndex() == 1) && (Instance.IsCrossFadingSection())) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimationInstanceMontagePath()
		{
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			ESkeleton* SkeletonResource = new ESkeleton(EString(PE_TEXT("SanityComponentSkeleton")));
			BOOL32 bOk = AddSkeletonBone(*SkeletonResource, EString(PE_TEXT("Root")), Vector3(0.0f, 0.0f, 0.0f), -1, RootChildren);
			bOk = bOk && AddSkeletonBone(*SkeletonResource, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 10.0f), 0, TArray<SHORT>());
			if (!bOk)
			{
				delete SkeletonResource;
				return FALSE;
			}

			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityComponentSkeleton"))
				, EString(PE_TEXT("SanityComponentSkeleton")));
			if (!SkeletonAsset.StorageResourceInternal([SkeletonResource]() -> ESkeleton* { return SkeletonResource; }))
			{
				return FALSE;
			}

			ESkeletonAnimationClip Clip(EString(PE_TEXT("ComponentClip")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve Curve(EString(PE_TEXT("Child")));
			Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
			Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(0.0f, 0.0f, 20.0f)));
			Clip.AnimationCurves.Add(Curve);

			ESkeletonAnimation* AnimationResource = new ESkeletonAnimation(EString(PE_TEXT("SanityComponentAnimation")));
			bOk = AnimationResource->AddAnimationClip(Clip);
			if (!bOk)
			{
				delete AnimationResource;
				return FALSE;
			}
			ESkeletonAnimationAsset AnimationAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityComponentAnimation"))
				, EString(PE_TEXT("SanityComponentAnimation")));
			if (!AnimationAsset.StorageResourceInternal([AnimationResource]() -> ESkeletonAnimation* { return AnimationResource; }))
			{
				return FALSE;
			}

			EAnimMontage Montage;
			Montage.Name = EString(PE_TEXT("SanityComponentMontage"));
			EAnimMontageSection Section;
			Section.Name = EString(PE_TEXT("Attack"));
			Section.ClipName = Clip.ClipName;
			Section.SlotName = EString(PE_TEXT("UpperBody"));
			Section.LoopMode = ANIMATION_LOOP_ONCE;
			Section.PlayRate = 1.0f;
			Section.BlendInSeconds = 0.01f;
			Section.BlendOutSeconds = 0.01f;
			Section.BoneMask.BoneNames.Add(EString(PE_TEXT("Child")));
			Section.BoneMask.Weight = 1.0f;
			Montage.Sections.Add(Section);
			if (!Montage.RebuildMappings() || (!Montage.IsValid()))
			{
				return FALSE;
			}

			PSkeletalMeshComponent Component;
			Component.SetSkeletonAsset(&SkeletonAsset);
			if (!Component.SetAnimationAsset(&AnimationAsset))
			{
				return FALSE;
			}
			if (!Component.PlayMontage(&Montage, EString(PE_TEXT("Attack"))))
			{
				return FALSE;
			}
			EAnimInstance* AnimInstance = Component.GetAnimInstance();
			if ((!AnimInstance) || (!AnimInstance->Update(0.5f)))
			{
				return FALSE;
			}
			const TArray<EBoneTransform>& Pose = Component.GetBoneMemoryPool().GetBoneRelativeTransforms();
			if (Pose.Num() < 2)
			{
				return FALSE;
			}
			if (!IsVectorNearlyEqual(Pose[1].Position, Vector3(0.0f, 0.0f, 15.0f), 1.0e-3f))
			{
				return FALSE;
			}
			// The stack-local montage is not managed by EAnimMontageManager: repeated commits
			// must not keep an acquire lease or retry the failed lease every frame.
			if (AnimInstance->GetProxy().MontageController.LeasedMontageAssets.Num() != 0)
			{
				return FALSE;
			}
			for (INT32 Iteration = 0; Iteration < 4; Iteration++)
			{
				if ((!AnimInstance->Update(0.1f))
					|| (AnimInstance->GetProxy().MontageController.LeasedMontageAssets.Num() != 0))
				{
					return FALSE;
				}
			}
			Component.StopAnimation();
			return TRUE;
		}

		BOOL32 BuildPelvisRootMotionComponent(PSkeletalMeshComponent& OutComponent
			, EAnimInstance*& OutInstance, ESkeletonAsset& OutSkeletonAsset
			, ESkeletonAnimationAsset& OutAnimationAsset, FLOAT InEndPositionX)
		{
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			ESkeleton* SkeletonResource = new ESkeleton(EString(PE_TEXT("SanityRootMotionSkeleton")));
			if ((!AddSkeletonBone(*SkeletonResource, EString(PE_TEXT("Root"))
					, Vector3::Zero(), -1, RootChildren))
				|| (!AddSkeletonBone(*SkeletonResource, EString(PE_TEXT("Pelvis"))
					, Vector3::Zero(), 0, TArray<SHORT>())))
			{
				delete SkeletonResource;
				return FALSE;
			}
			if (!OutSkeletonAsset.StorageResourceInternal([SkeletonResource]() -> ESkeleton* { return SkeletonResource; }))
			{
				return FALSE;
			}
			ESkeletonAnimationClip Clip(EString(PE_TEXT("Move")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve PelvisCurve(EString(PE_TEXT("Pelvis")));
			PelvisCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
			PelvisCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f
				, Vector3(InEndPositionX, 0.0f, 0.0f)));
			Clip.AnimationCurves.Add(PelvisCurve);
			Clip.RootMotion.bEnabled = TRUE;
			Clip.RootMotion.SourceBoneName = EString(PE_TEXT("Pelvis"));
			Clip.RootMotion.TranslationMode = EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_GROUND_PLANE;
			Clip.RootMotion.RotationMode = EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_NONE;
			Clip.RootMotion.GroundAxis = Vector3(0.0f, 1.0f, 0.0f);
			Clip.RootMotion.Scale = 1.0f;
			ESkeletonAnimation* AnimationResource = new ESkeletonAnimation(EString(PE_TEXT("SanityRootMotionAnim")));
			if (!AnimationResource->AddAnimationClip(Clip))
			{
				delete AnimationResource;
				return FALSE;
			}
			// A second, shorter clip backs the full-body montage transition test.
			ESkeletonAnimationClip MontageClip(EString(PE_TEXT("MontageMove")));
			MontageClip.Duration = 30.0f;
			MontageClip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve MontagePelvisCurve(EString(PE_TEXT("Pelvis")));
			MontagePelvisCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
			MontagePelvisCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(50.0f, 0.0f, 0.0f)));
			MontageClip.AnimationCurves.Add(MontagePelvisCurve);
			MontageClip.RootMotion.bEnabled = TRUE;
			MontageClip.RootMotion.SourceBoneName = EString(PE_TEXT("Pelvis"));
			MontageClip.RootMotion.TranslationMode = EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_GROUND_PLANE;
			MontageClip.RootMotion.RotationMode = EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_NONE;
			MontageClip.RootMotion.GroundAxis = Vector3(0.0f, 1.0f, 0.0f);
			MontageClip.RootMotion.Scale = 1.0f;
			if (!AnimationResource->AddAnimationClip(MontageClip))
			{
				delete AnimationResource;
				return FALSE;
			}
			if (!OutAnimationAsset.StorageResourceInternal([AnimationResource]() -> ESkeletonAnimation* { return AnimationResource; }))
			{
				return FALSE;
			}
			OutComponent.SetSkeletonAsset(&OutSkeletonAsset);
			if (!OutComponent.SetAnimationAsset(&OutAnimationAsset))
			{
				return FALSE;
			}
			OutInstance = OutComponent.GetAnimInstance();
			if (!OutInstance)
			{
				return FALSE;
			}
			OutInstance->SetRootMotionEnabled(TRUE);
			return TRUE;
		}

		BOOL32 CheckAnimationInstanceRootMotionNonRootBone()
		{
			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityRootMotionSkeleton"))
				, EString(PE_TEXT("SanityRootMotionSkeleton")));
			ESkeletonAnimationAsset AnimationAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityRootMotionAnim"))
				, EString(PE_TEXT("SanityRootMotionAnim")));
			PSkeletalMeshComponent Component;
			EAnimInstance* Instance = nullptr;
			if (!BuildPelvisRootMotionComponent(Component, Instance, SkeletonAsset, AnimationAsset, 100.0f))
			{
				return FALSE;
			}
			if (!Instance->Play(INT32(0), FALSE))
			{
				return FALSE;
			}
			for (INT32 Step = 0; Step < 5; Step++)
			{
				Instance->Update(0.1f);
			}
			const Vector3 ActorLocation = Component.GetTransform().GetLocation_Local();
			const TArray<EBoneTransform>& Pose = Component.GetBoneMemoryPool().GetBoneRelativeTransforms();
			if (Pose.Num() < 2)
			{
				return FALSE;
			}
			// Clip time zero is the root-motion reference: the advance moves the component by
			// the authored 50cm and the motion bone stays pinned at its root-relative origin.
			const FLOAT Rendered = ActorLocation.x + Pose[1].Position.x;

			return ((EMath::Abs(ActorLocation.x - 50.0f) < 1.0e-2f)
				&& (EMath::Abs(Pose[1].Position.x) < 1.0e-2f)
				&& (EMath::Abs(Rendered - 50.0f) < 1.0e-2f)) ? TRUE : FALSE;
		}

		BOOL32 CheckRootMotionLoopBoundary()
		{
			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityRootMotionSkeleton"))
				, EString(PE_TEXT("SanityRootMotionSkeleton")));
			ESkeletonAnimationAsset AnimationAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityRootMotionAnim"))
				, EString(PE_TEXT("SanityRootMotionAnim")));
			PSkeletalMeshComponent Component;
			EAnimInstance* Instance = nullptr;
			if (!BuildPelvisRootMotionComponent(Component, Instance, SkeletonAsset, AnimationAsset, 100.0f))
			{
				return FALSE;
			}
			if (!Instance->Play(INT32(0), TRUE))
			{
				return FALSE;
			}
			for (INT32 Step = 0; Step < 10; Step++)
			{
				Instance->Update(0.1f);
			}
			const Vector3 ActorLocation = Component.GetTransform().GetLocation_Local();
			const TArray<EBoneTransform>& Pose = Component.GetBoneMemoryPool().GetBoneRelativeTransforms();
			if (Pose.Num() < 2)
			{
				return FALSE;
			}
			// Ten 0.1s steps cover one full cycle. The wrap delta is (end - previous) +
			// (start - current), so the actor accumulates the full 100cm and the pose returns
			// to its root-relative origin at clip time zero.
			const FLOAT Rendered = ActorLocation.x + Pose[1].Position.x;

			return ((EMath::Abs(ActorLocation.x - 100.0f) < 1.0e-2f)
				&& (EMath::Abs(Pose[1].Position.x) < 1.0e-2f)
				&& (EMath::Abs(Rendered - 100.0f) < 1.0e-2f)) ? TRUE : FALSE;
		}

		BOOL32 CheckMontageRootMotionTransition()
		{
			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityRootMotionSkeleton"))
				, EString(PE_TEXT("SanityRootMotionSkeleton")));
			ESkeletonAnimationAsset AnimationAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityRootMotionAnim"))
				, EString(PE_TEXT("SanityRootMotionAnim")));
			PSkeletalMeshComponent Component;
			EAnimInstance* Instance = nullptr;
			if (!BuildPelvisRootMotionComponent(Component, Instance, SkeletonAsset, AnimationAsset, 100.0f))
			{
				return FALSE;
			}
			EAnimMontage Montage;
			Montage.Name = EString(PE_TEXT("SanityRootMotionMontage"));
			EAnimMontageSection Section;
			Section.Name = EString(PE_TEXT("FullBody"));
			Section.ClipName = EString(PE_TEXT("MontageMove"));
			Section.SlotName = EString(PE_TEXT("FullBody"));
			Section.LoopMode = EAnimationLoopMode::ANIMATION_LOOP_ONCE;
			Section.PlayRate = 1.0f;
			Section.BlendInSeconds = 0.01f;
			Section.BlendOutSeconds = 0.01f;
			Section.BoneMask.Weight = 1.0f;
			Montage.Sections.Add(Section);
			if ((!Montage.RebuildMappings()) || (!Montage.IsValid()))
			{
				return FALSE;
			}

			if (!Instance->Play(INT32(0), TRUE))
			{
				return FALSE;
			}
			for (INT32 Step = 0; Step < 3; Step++)
			{
				Instance->Update(0.1f);
			}
			const FLOAT BeforeMontage = Component.GetTransform().GetLocation_Local().x;
			if (!Component.PlayMontage(&Montage, EString(PE_TEXT("FullBody"))))
			{
				return FALSE;
			}
			Instance->Update(0.1f);
			const FLOAT AfterFirstMontageFrame = Component.GetTransform().GetLocation_Local().x;
			if (EMath::Abs(AfterFirstMontageFrame - (BeforeMontage + 5.0f)) > 1.0e-2f)
			{
				PE_LOG_ERROR(EString(PE_TEXT("Montage root motion first frame: before="))
					+ EString::FromFloat(BeforeMontage) + EString(PE_TEXT(" first="))
					+ EString::FromFloat(AfterFirstMontageFrame));
				return FALSE;
			}
			Instance->Update(0.1f);
			const FLOAT AfterSecondMontageFrame = Component.GetTransform().GetLocation_Local().x;
			if (EMath::Abs(AfterSecondMontageFrame - (BeforeMontage + 10.0f)) > 1.0e-2f)
			{
				PE_LOG_ERROR(EString(PE_TEXT("Montage root motion second frame: before="))
					+ EString::FromFloat(BeforeMontage) + EString(PE_TEXT(" first="))
					+ EString::FromFloat(AfterFirstMontageFrame) + EString(PE_TEXT(" second="))
					+ EString::FromFloat(AfterSecondMontageFrame));
				return FALSE;
			}
			return TRUE;
		}

		BOOL32 InitializePivotRootMotionComponent(PSkeletalMeshComponent& OutComponent
			, EAnimInstance*& OutInstance, ESkeletonAsset& OutSkeletonAsset
			, ESkeletonAnimationAsset& OutAnimationAsset, BOOL32 bInEnableRootMotion)
		{
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			ESkeleton* SkeletonResource = new ESkeleton(EString(PE_TEXT("SanityPivotRootMotionSkeleton")));
			bool bBoneBuilt = (AddSkeletonBone(*SkeletonResource, EString(PE_TEXT("Root"))
				, Vector3::Zero(), -1, RootChildren) != FALSE);
			if (bBoneBuilt)
			{
				EBoneData PelvisBone;
				PelvisBone.Name = EString(PE_TEXT("Pelvis"));
				PelvisBone.DefaultPosition = Vector3(0.15f, 0.85f, -0.10f);
				PelvisBone.DefaultRotation = Quaternion::Normalize(
					MakeQuaternion(Vector3::YVector(), EMath::DegreesToRadians(25.0f)));
				PelvisBone.DefaultScaling = Vector3::One();
				PelvisBone.Parent = 0;
				bBoneBuilt = (SkeletonResource->AddBoneElement(&PelvisBone) != FALSE);
			}
			if (!bBoneBuilt)
			{
				delete SkeletonResource;
				return FALSE;
			}
			if (!OutSkeletonAsset.StorageResourceInternal([SkeletonResource]() -> ESkeleton* { return SkeletonResource; }))
			{
				return FALSE;
			}
			ESkeletonAnimationClip Clip(EString(PE_TEXT("PivotMove")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve PelvisCurve(EString(PE_TEXT("Pelvis")));
			PelvisCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(-10.0f, 20.0f, 5.0f)));
			PelvisCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(10.0f, Vector3(20.0f, -15.0f, 30.0f)));
			PelvisCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(20.0f, Vector3(-25.0f, 10.0f, -20.0f)));
			PelvisCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(40.0f, 30.0f, 10.0f)));
			PelvisCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(0.0f
				, Quaternion::Normalize(MakeQuaternion(Vector3::XVector(), EMath::DegreesToRadians(-50.0f)))));
			PelvisCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(10.0f
				, Quaternion::Normalize(MakeQuaternion(Vector3::YVector(), EMath::DegreesToRadians(35.0f)))));
			PelvisCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(20.0f
				, Quaternion::Normalize(MakeQuaternion(Vector3::ZVector(), EMath::DegreesToRadians(70.0f)))));
			PelvisCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(30.0f
				, Quaternion::Normalize(Quaternion(0.25f, -0.35f, 0.45f, 0.78f))));
			Clip.AnimationCurves.Add(PelvisCurve);
			Clip.RootMotion.bEnabled = TRUE;
			Clip.RootMotion.SourceBoneName = EString(PE_TEXT("Pelvis"));
			Clip.RootMotion.TranslationMode = EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_FULL3D;
			Clip.RootMotion.RotationMode = EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_FULL3D;
			Clip.RootMotion.GroundAxis = Vector3(0.0f, 1.0f, 0.0f);
			Clip.RootMotion.Scale = 1.0f;
			ESkeletonAnimation* AnimationResource = new ESkeletonAnimation(EString(PE_TEXT("SanityPivotRootMotionAnim")));
			if (!AnimationResource->AddAnimationClip(Clip))
			{
				delete AnimationResource;
				return FALSE;
			}
			if (!OutAnimationAsset.StorageResourceInternal([AnimationResource]() -> ESkeletonAnimation* { return AnimationResource; }))
			{
				return FALSE;
			}
			OutComponent.SetSkeletonAsset(&OutSkeletonAsset);
			if (!OutComponent.SetAnimationAsset(&OutAnimationAsset))
			{
				return FALSE;
			}
			OutInstance = OutComponent.GetAnimInstance();
			if (!OutInstance)
			{
				return FALSE;
			}
			OutInstance->SetRootMotionEnabled(bInEnableRootMotion);
			return TRUE;
		}

		Matrix4x4 GetMotionBoneWorldMatrix(const PSkeletalMeshComponent& InComponent)
		{
			const ESkeleton* Skeleton = ((InComponent.GetSkeletonAsset())
				? InComponent.GetSkeletonAsset()->GetStoragedResource() : nullptr);
			if (!Skeleton)
			{
				return Matrix4x4::Identity();
			}
			const TArray<EBoneTransform>& Pose = InComponent.GetBoneMemoryPool().GetBoneRelativeTransforms();
			if (Pose.Num() < 2)
			{
				return Matrix4x4::Identity();
			}
			const Matrix4x4 BoneComponent = EAnimPoseMath::GetBoneComponentMatrix(*Skeleton, Pose, 1);
			return BoneComponent * InComponent.GetCachedLocalToWorldMatrix();
		}

		BOOL32 CheckRootMotionScaledOffsetPivot(PWorld* InWorld)
		{
			if (!InWorld)
			{
				return FALSE;
			}
			const Vector3 StartLocation(120.0f, -80.0f, 40.0f);
			const Quaternion StartRotation = Quaternion::Normalize(Quaternion(0.0f, 0.25f, 0.0f, 0.9682458f));
			const ETransform MeshRelativeTransform(Vector3::Zero(), Quaternion::Identity(), Vector3(100.0f, 100.0f, 100.0f));

			// Owner-actor path: the root transform carries the actor rotation/location and
			// the mesh component is a scaled child, matching the demo probe hierarchy.
			ESkeletonAsset OwnerSkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityPivotRootMotionSkeleton"))
				, EString(PE_TEXT("SanityPivotRootMotionSkeleton")));
			ESkeletonAnimationAsset OwnerAnimationAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityPivotRootMotionAnim"))
				, EString(PE_TEXT("SanityPivotRootMotionAnim")));
			ESkeletonAsset OwnerRefSkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityPivotRootMotionSkeleton"))
				, EString(PE_TEXT("SanityPivotRootMotionSkeleton")));
			ESkeletonAnimationAsset OwnerRefAnimationAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityPivotRootMotionAnim"))
				, EString(PE_TEXT("SanityPivotRootMotionAnim")));

			PActor* Actor = new PActor();
			Actor->SetActorLocation(StartLocation);
			Actor->SetActorRotation(StartRotation);
			InWorld->AddActor(Actor);
			PSkeletalMeshComponent* MeshComponent = new PSkeletalMeshComponent();
			MeshComponent->SetComponentTransform(MeshRelativeTransform);
			Actor->AddComponent(MeshComponent);
			EAnimInstance* OwnerInstance = nullptr;
			EAnimInstance* OwnerRefInstance = nullptr;
			PSkeletalMeshComponent OwnerRefComponent;
			if ((!InitializePivotRootMotionComponent(*MeshComponent, OwnerInstance, OwnerSkeletonAsset, OwnerAnimationAsset, TRUE))
				|| (!InitializePivotRootMotionComponent(OwnerRefComponent, OwnerRefInstance, OwnerRefSkeletonAsset, OwnerRefAnimationAsset, FALSE)))
			{
				InWorld->DestroyActor(Actor);
				InWorld->FlushPendingDestroy();
				return FALSE;
			}
			OwnerRefComponent.SetComponentTransform(ETransform(StartLocation, StartRotation, Vector3(100.0f, 100.0f, 100.0f)));
			if ((!OwnerInstance->Play(INT32(0), FALSE)) || (!OwnerRefInstance->Play(INT32(0), FALSE)))
			{
				InWorld->DestroyActor(Actor);
				InWorld->FlushPendingDestroy();
				return FALSE;
			}
			Matrix4x4 InitialReferenceWorld = Matrix4x4::Identity();
			Matrix4x4 OwnerFirstComponent = Matrix4x4::Identity();
			BOOL32 bOwnerPassed = TRUE;
			const ESkeleton* OwnerSkeleton = OwnerSkeletonAsset.GetStoragedResource();
			for (INT32 Step = 0; Step < 8; Step++)
			{
				OwnerInstance->Update(0.1f);
				OwnerRefInstance->Update(0.1f);
				const TArray<EBoneTransform>& OwnerPose = MeshComponent->GetBoneMemoryPool().GetBoneRelativeTransforms();
				const Matrix4x4 RenderedWorld = GetMotionBoneWorldMatrix(*MeshComponent);
				const Matrix4x4 ReferenceWorld = GetMotionBoneWorldMatrix(OwnerRefComponent);
				if (OwnerPose.Num() < 2)
				{
					bOwnerPassed = FALSE;
					break;
				}
				const Matrix4x4 OwnerComponent = EAnimPoseMath::GetBoneComponentMatrix(*OwnerSkeleton, OwnerPose, 1);
				if (Step == 0)
				{
					InitialReferenceWorld = ReferenceWorld;
					OwnerFirstComponent = OwnerComponent;
				}
				if ((!IsMatrixNearlyEqual(OwnerComponent, OwnerFirstComponent, 0.05f))
					|| (!IsMatrixNearlyEqual(RenderedWorld, ReferenceWorld, 0.1f)))
				{
					bOwnerPassed = FALSE;
					break;
				}
			}
			const Vector3 OwnerLocationDelta = Actor->GetActorWorldLocation() - StartLocation;
			const BOOL32 bOwnerMotion = ((OwnerLocationDelta.Length() > 1.0f)
				&& (!IsMatrixNearlyEqual(InitialReferenceWorld, GetMotionBoneWorldMatrix(OwnerRefComponent), 1.0f))) ? TRUE : FALSE;
			InWorld->DestroyActor(Actor);
			InWorld->FlushPendingDestroy();

			// Standalone component path (no owner actor): apply updates the component world
			// transform directly through the same initial-frame conjugation.
			ESkeletonAsset SoloRefSkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityPivotRootMotionSkeleton"))
				, EString(PE_TEXT("SanityPivotRootMotionSkeleton")));
			ESkeletonAnimationAsset SoloRefAnimationAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityPivotRootMotionAnim"))
				, EString(PE_TEXT("SanityPivotRootMotionAnim")));
			ESkeletonAsset SoloTestSkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityPivotRootMotionSkeleton"))
				, EString(PE_TEXT("SanityPivotRootMotionSkeleton")));
			ESkeletonAnimationAsset SoloTestAnimationAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityPivotRootMotionAnim"))
				, EString(PE_TEXT("SanityPivotRootMotionAnim")));
			PSkeletalMeshComponent SoloComponent;
			PSkeletalMeshComponent SoloRefComponent;
			EAnimInstance* SoloInstance = nullptr;
			EAnimInstance* SoloRefInstance = nullptr;
			if ((!InitializePivotRootMotionComponent(SoloComponent, SoloInstance, SoloTestSkeletonAsset, SoloTestAnimationAsset, TRUE))
				|| (!InitializePivotRootMotionComponent(SoloRefComponent, SoloRefInstance, SoloRefSkeletonAsset, SoloRefAnimationAsset, FALSE)))
			{
				return FALSE;
			}
			SoloComponent.SetComponentTransform(ETransform(StartLocation, StartRotation, Vector3(100.0f, 100.0f, 100.0f)));
			SoloRefComponent.SetComponentTransform(ETransform(StartLocation, StartRotation, Vector3(100.0f, 100.0f, 100.0f)));
			if ((!SoloInstance->Play(INT32(0), FALSE)) || (!SoloRefInstance->Play(INT32(0), FALSE)))
			{
				return FALSE;
			}
			BOOL32 bSoloPassed = TRUE;
			const ESkeleton* SoloSkeleton = SoloTestSkeletonAsset.GetStoragedResource();
			Matrix4x4 SoloFirstComponent = Matrix4x4::Identity();
			for (INT32 Step = 0; Step < 8; Step++)
			{
				SoloInstance->Update(0.1f);
				SoloRefInstance->Update(0.1f);
				const TArray<EBoneTransform>& SoloPose = SoloComponent.GetBoneMemoryPool().GetBoneRelativeTransforms();
				if (SoloPose.Num() < 2)
				{
					bSoloPassed = FALSE;
					break;
				}
				const Matrix4x4 SoloComponentMatrix = EAnimPoseMath::GetBoneComponentMatrix(
					*SoloSkeleton, SoloPose, 1);
				if (Step == 0)
				{
					SoloFirstComponent = SoloComponentMatrix;
				}
				if ((!IsMatrixNearlyEqual(SoloComponentMatrix, SoloFirstComponent, 0.05f))
					|| (!IsMatrixNearlyEqual(GetMotionBoneWorldMatrix(SoloComponent)
						, GetMotionBoneWorldMatrix(SoloRefComponent), 0.1f)))
				{
					bSoloPassed = FALSE;
					break;
				}
			}
			return ((bOwnerPassed != FALSE) && (bOwnerMotion != FALSE) && (bSoloPassed != FALSE)) ? TRUE : FALSE;
		}

		BOOL32 CheckRootMotionContentProfiles()
		{
			const ESkeletonAnimationAsset* MovementAsset = nullptr;
			if ((!EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
					EBaseSettings::ENGINE_ANIMATION_PATH, EString(PE_TEXT("MaleMannequin_Movement"))
					, MovementAsset, TRUE)) || (!MovementAsset) || (!MovementAsset->GetStoragedResource()))
			{
				return FALSE;
			}
			const ESkeletonAnimation* Movement = MovementAsset->GetStoragedResource();
			const ESkeletonAnimationClip* Dodge = Movement->GetAnimationClip(EString(PE_TEXT("Dodge Left Root Motion")));
			const ESkeletonAnimationClip* Roll = Movement->GetAnimationClip(EString(PE_TEXT("Roll Root Motion")));
			const ESkeletonAnimationClip* Walk = Movement->GetAnimationClip(EString(PE_TEXT("Walk")));
			auto IsGroundedProfile = [](const ESkeletonAnimationClip* InClip) -> BOOL32
			{
				return ((InClip) && (InClip->RootMotion.bEnabled != FALSE)
					&& (InClip->RootMotion.SourceBoneName == EString(PE_TEXT("pelvis")))
					&& (InClip->RootMotion.TranslationMode == EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_GROUND_PLANE)
					&& (InClip->RootMotion.RotationMode == EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_YAW)
					&& (Vector3::Dot(InClip->RootMotion.GroundAxis, Vector3(0.0f, 1.0f, 0.0f)) > 0.99f)) ? TRUE : FALSE;
			};
			if ((IsGroundedProfile(Dodge) == FALSE) || (IsGroundedProfile(Roll) == FALSE)
				|| ((Walk) && (Walk->RootMotion.bEnabled != FALSE)))
			{
				return FALSE;
			}
			const ESkeletonAnimationAsset* CombatAsset = nullptr;
			if ((!EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
					EBaseSettings::ENGINE_ANIMATION_PATH, EString(PE_TEXT("MaleMannequin_Combat"))
					, CombatAsset, TRUE)) || (!CombatAsset) || (!CombatAsset->GetStoragedResource()))
			{
				return FALSE;
			}
			const ESkeletonAnimationClip* SwordAttack = CombatAsset->GetStoragedResource()->GetAnimationClip(
				EString(PE_TEXT("Sword Attack Root Motion")));
			return IsGroundedProfile(SwordAttack);
		}

		BOOL32 CheckRealGroundedRootMotionClip()
		{
			const ESkeletonAsset* SkeletonAsset = nullptr;
			if ((!ESkeletonAssetManager::GetManagerSingleton()->LoadSkeletonAsset(
					EBaseSettings::ENGINE_SKELETON_PATH, EString(PE_TEXT("MaleMannequin_Skeleton"))
					, SkeletonAsset, TRUE)) || (!SkeletonAsset) || (!SkeletonAsset->GetStoragedResource()))
			{
				return FALSE;
			}
			const ESkeletonAnimationAsset* MovementAsset = nullptr;
			if ((!EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
					EBaseSettings::ENGINE_ANIMATION_PATH, EString(PE_TEXT("MaleMannequin_Movement"))
					, MovementAsset, TRUE)) || (!MovementAsset) || (!MovementAsset->GetStoragedResource()))
			{
				return FALSE;
			}
			const ESkeleton* Skeleton = SkeletonAsset->GetStoragedResource();
			const ESkeletonAnimation* Movement = MovementAsset->GetStoragedResource();
			const USHORT* PelvisBone = Skeleton->GetBoneMapping().FindValueAsPtr(EString(PE_TEXT("pelvis")));
			INT32 ClipIndex = -1;
			if ((!PelvisBone) || (!Movement->GetAnimationClipMapping().FindValue(
				EString(PE_TEXT("Roll Root Motion")), ClipIndex)))
			{
				return FALSE;
			}
			const INT32 PelvisIndex = static_cast<INT32>(*PelvisBone);
			const Vector3 StartLocation(20.0f, 0.0f, 30.0f);
			PSkeletalMeshComponent Mesh;
			PSkeletalMeshComponent ReferenceMesh;
			ReferenceMesh.SetSkeletonAsset(SkeletonAsset);
			ReferenceMesh.SetAnimationAsset(MovementAsset);
			ReferenceMesh.SetComponentTransform(ETransform(StartLocation, Quaternion::Identity(), Vector3(100.0f, 100.0f, 100.0f)));
			Mesh.SetSkeletonAsset(SkeletonAsset);
			Mesh.SetAnimationAsset(MovementAsset);
			Mesh.SetComponentTransform(ETransform(StartLocation, Quaternion::Identity(), Vector3(100.0f, 100.0f, 100.0f)));
			EAnimInstance* Instance = Mesh.GetAnimInstance();
			EAnimInstance* ReferenceInstance = ReferenceMesh.GetAnimInstance();
			if ((!Instance) || (!ReferenceInstance))
			{
				return FALSE;
			}
			Instance->SetRootMotionEnabled(TRUE);
			ReferenceInstance->SetRootMotionEnabled(FALSE);
			if ((!Instance->Play(ClipIndex, FALSE)) || (!ReferenceInstance->Play(ClipIndex, FALSE)))
			{
				return FALSE;
			}
			auto MotionBoneWorld = [Skeleton, PelvisIndex](const PSkeletalMeshComponent& InMesh) -> Matrix4x4
			{
				const TArray<EBoneTransform>& Pose = InMesh.GetBoneMemoryPool().GetBoneRelativeTransforms();
				if (PelvisIndex >= Pose.Num())
				{
					return Matrix4x4::Identity();
				}
				return EAnimPoseMath::GetBoneComponentMatrix(*Skeleton, Pose, PelvisIndex)
					* InMesh.GetCachedLocalToWorldMatrix();
			};
			for (INT32 Step = 0; Step < 36; Step++)
			{
				Instance->Update(1.0f / 30.0f);
				ReferenceInstance->Update(1.0f / 30.0f);
				const ETransform World = Mesh.GetCachedWorldTransform();
				const Vector3 Up = QuaternionTransformVector(World.GetRotation_Local()
					, Vector3(0.0f, 1.0f, 0.0f));
				if ((EMath::Abs(World.GetLocation_Local().y - StartLocation.y) > 0.1f)
					|| (Vector3::Distance(Up, Vector3(0.0f, 1.0f, 0.0f)) > 1.0e-2f)
					|| (!IsMatrixNearlyEqual(MotionBoneWorld(Mesh), MotionBoneWorld(ReferenceMesh), 0.5f)))
				{
					PE_LOG_ERROR(EString(PE_TEXT("Real root motion clip step: ")) + ToString(Step)
						+ EString(PE_TEXT(" locY=")) + EString::FromFloat(World.GetLocation_Local().y)
						+ EString(PE_TEXT(" upY=")) + EString::FromFloat(Up.y));
					return FALSE;
				}
			}
			return (Vector3::Distance(Mesh.GetCachedWorldTransform().GetLocation_Local(), StartLocation) > 1.0f) ? TRUE : FALSE;
		}

		BOOL32 CheckGroundedRootMotionProfileAndPose(PWorld* InWorld)
		{
			if (!InWorld)
			{
				return FALSE;
			}
			const Vector3 StartLocation(100.0f, 20.0f, 50.0f);
			ESkeleton* SkeletonResource = new ESkeleton(EString(PE_TEXT("SanityGroundedRootMotionSkeleton")));
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			if ((!AddSkeletonBone(*SkeletonResource, EString(PE_TEXT("root")), Vector3::Zero(), -1, RootChildren))
				|| (!AddSkeletonBone(*SkeletonResource, EString(PE_TEXT("pelvis"))
					, Vector3(0.0f, 1.0f, 0.0f), 0, TArray<SHORT>())))
			{
				delete SkeletonResource;
				return FALSE;
			}
			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityGroundedRootMotionSkeleton"))
				, EString(PE_TEXT("SanityGroundedRootMotionSkeleton")));
			if (!SkeletonAsset.StorageResourceInternal([SkeletonResource]() -> ESkeleton* { return SkeletonResource; }))
			{
				delete SkeletonResource;
				return FALSE;
			}
			ESkeletonAnimationClip Clip(EString(PE_TEXT("Lunge")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve PelvisCurve(EString(PE_TEXT("pelvis")));
			PelvisCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 1.0f, 0.0f)));
			PelvisCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(1.0f, 2.2f, 0.4f)));
			const Quaternion FinalRotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
				MakeQuaternion(Vector3::XVector(), 0.4f), MakeQuaternion(Vector3::YVector(), 0.7f)));
			PelvisCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(0.0f, Quaternion::Identity()));
			PelvisCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(30.0f, FinalRotation));
			Clip.AnimationCurves.Add(PelvisCurve);
			SetTestRootMotionProfile(Clip, EString(PE_TEXT("pelvis")));
			ESkeletonAnimation* AnimationResource = new ESkeletonAnimation(EString(PE_TEXT("SanityGroundedRootMotionAnim")));
			if (!AnimationResource->AddAnimationClip(Clip))
			{
				delete AnimationResource;
				return FALSE;
			}
			ESkeletonAnimationAsset AnimationAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityGroundedRootMotionAnim"))
				, EString(PE_TEXT("SanityGroundedRootMotionAnim")));
			if (!AnimationAsset.StorageResourceInternal([AnimationResource]() -> ESkeletonAnimation* { return AnimationResource; }))
			{
				delete AnimationResource;
				return FALSE;
			}
			PSkeletalMeshComponent ReferenceMesh;
			ReferenceMesh.SetSkeletonAsset(&SkeletonAsset);
			ReferenceMesh.SetAnimationAsset(&AnimationAsset);
			ReferenceMesh.SetComponentTransform(ETransform(StartLocation, Quaternion::Identity(), Vector3(100.0f, 100.0f, 100.0f)));
			PActor* Actor = new PActor();
			PSceneComponent* Root = new PSceneComponent();
			Actor->SetRootComponent(Root);
			Root->SetComponentTransform(ETransform(StartLocation, Quaternion::Identity(), Vector3::One()));
			PSkeletalMeshComponent* Mesh = new PSkeletalMeshComponent();
			Mesh->SetComponentTransform(ETransform(Vector3::Zero(), Quaternion::Identity(), Vector3(100.0f, 100.0f, 100.0f)));
			Mesh->SetSkeletonAsset(&SkeletonAsset);
			Mesh->SetAnimationAsset(&AnimationAsset);
			Actor->AddComponent(Mesh);
			EAnimInstance* Instance = Mesh->GetAnimInstance();
			EAnimInstance* ReferenceInstance = ReferenceMesh.GetAnimInstance();
			const ESkeleton* Skeleton = SkeletonAsset.GetStoragedResource();
			if ((!Instance) || (!ReferenceInstance) || (!Skeleton))
			{
				Actor->Destroy();
				return FALSE;
			}
			Instance->SetRootMotionEnabled(TRUE);
			ReferenceInstance->SetRootMotionEnabled(FALSE);
			if ((!Instance->Play(0, FALSE)) || (!ReferenceInstance->Play(0, FALSE)))
			{
				Actor->Destroy();
				return FALSE;
			}
			BOOL32 bPassed = TRUE;
			UINT64 ConsumedVersion = 0u;
			for (INT32 Step = 0; Step < 10; Step++)
			{
				Instance->Update(0.1f);
				ReferenceInstance->Update(0.1f);
				const TArray<EBoneTransform>& Pose = Mesh->GetBoneMemoryPool().GetBoneRelativeTransforms();
				if (Pose.Num() < 2)
				{
					bPassed = FALSE;
					break;
				}
				const Vector3 ActorLocation = Actor->GetActorWorldLocation();
				const Quaternion ActorRotation = Actor->GetActorWorldRotation();
				const Vector3 Up = QuaternionTransformVector(ActorRotation, Vector3(0.0f, 1.0f, 0.0f));
				if ((EMath::Abs(ActorLocation.y - StartLocation.y) > 0.05f)
					|| (Vector3::Distance(Up, Vector3(0.0f, 1.0f, 0.0f)) > 1.0e-3f)
					|| (!IsMatrixNearlyEqual(GetMotionBoneWorldMatrix(*Mesh)
						, GetMotionBoneWorldMatrix(ReferenceMesh), 0.2f)))
				{
					PE_LOG_ERROR(EString(PE_TEXT("Grounded root motion step: ")) + ToString(Step)
						+ EString(PE_TEXT(" loc=")) + ToString(ActorLocation.x) + EString(PE_TEXT(","))
						+ ToString(ActorLocation.y) + EString(PE_TEXT(",")) + ToString(ActorLocation.z)
						+ EString(PE_TEXT(" upY=")) + EString::FromFloat(Up.y));
					bPassed = FALSE;
					break;
				}
				FAnimRootMotionDelta Applied;
				if (Instance->ConsumeAppliedRootMotionWorld(Applied, ConsumedVersion))
				{
					const Vector3 DeltaUp = QuaternionTransformVector(Applied.DeltaRotation
						, Vector3(0.0f, 1.0f, 0.0f));
					if (Vector3::Distance(DeltaUp, Vector3(0.0f, 1.0f, 0.0f)) > 1.0e-3f)
					{
						bPassed = FALSE;
						break;
					}
				}
			}
			const Vector3 FinalLocation = Actor->GetActorWorldLocation();
			const Quaternion FinalActorRotation = Actor->GetActorWorldRotation();
			if ((Vector3::Distance(FinalLocation, StartLocation + Vector3(100.0f, 0.0f, 40.0f)) > 1.0e-1f)
				|| (EMath::Abs(FinalActorRotation.w) >= 0.999999f))
			{
				PE_LOG_ERROR(EString(PE_TEXT("Grounded root motion final: loc=")) + ToString(FinalLocation.x)
					+ EString(PE_TEXT(",")) + ToString(FinalLocation.y) + EString(PE_TEXT(","))
					+ ToString(FinalLocation.z) + EString(PE_TEXT(" rw="))
					+ EString::FromFloat(FinalActorRotation.w));
				bPassed = FALSE;
			}
			Actor->Destroy();
			return bPassed;
		}

		BOOL32 CheckSkeletalMeshAnimatedBounds()
		{
			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityBoundsSkeleton"))
				, EString(PE_TEXT("SanityBoundsSkeleton")));
			ESkeleton* SkeletonResource = new ESkeleton(EString(PE_TEXT("SanityBoundsSkeleton")));
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			if ((!AddSkeletonBone(*SkeletonResource, EString(PE_TEXT("Root"))
					, Vector3::Zero(), -1, RootChildren))
				|| (!AddSkeletonBone(*SkeletonResource, EString(PE_TEXT("Pelvis"))
					, Vector3(0.0f, 1.0f, 0.0f), 0, TArray<SHORT>())))
			{
				delete SkeletonResource;
				return FALSE;
			}
			if (!SkeletonAsset.StorageResourceInternal([SkeletonResource]() -> ESkeleton* { return SkeletonResource; }))
			{
				return FALSE;
			}
			ESkinnedMeshAsset MeshAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityBoundsMesh"))
				, EString(PE_TEXT("SanityBoundsMesh")));
			ESkinnedMesh* MeshResource = new ESkinnedMesh(EString(PE_TEXT("SanityBoundsMesh")));
			// Deliberately oversized static bound so the test proves the animated bound is used.
			MeshResource->SetBoundAABB(Vector3(-100.0f, -100.0f, -100.0f), Vector3(100.0f, 100.0f, 100.0f));
			const Matrix4x4 BindPoseMatrix = MakeMatrix4x4(Vector3(0.0f, 1.0f, 0.0f)
				, Quaternion::Identity(), Vector3::One());
			if (!MeshResource->AddBindPose(EString(PE_TEXT("Pelvis")), BindPoseMatrix.Inverse().Transpose()))
			{
				delete MeshResource;
				return FALSE;
			}
			MeshResource->GenerateBindPoseIndex();
			const USHORT* PelvisSlot = MeshResource->GetBindPoseIndex().FindValueAsPtr(EString(PE_TEXT("Pelvis")));
			if (!PelvisSlot)
			{
				delete MeshResource;
				return FALSE;
			}
			const Vector3 BindVertices[8] =
			{
				Vector3(-0.5f, 0.5f, -0.25f), Vector3(0.5f, 0.5f, -0.25f),
				Vector3(-0.5f, 1.5f, -0.25f), Vector3(0.5f, 1.5f, -0.25f),
				Vector3(-0.5f, 0.5f, 0.25f), Vector3(0.5f, 0.5f, 0.25f),
				Vector3(-0.5f, 1.5f, 0.25f), Vector3(0.5f, 1.5f, 0.25f)
			};
			EVertexData VertexData(EVertexLayoutType::MESH_VERTEX, sizeof(Vector3), 8u);
			VertexData.Datas = new FLOAT[24];
			for (INT32 i = 0; i < 8; i++)
			{
				VertexData.Datas[(i * 3) + 0] = BindVertices[i].x;
				VertexData.Datas[(i * 3) + 1] = BindVertices[i].y;
				VertexData.Datas[(i * 3) + 2] = BindVertices[i].z;
			}
			ESkinData SkinData(sizeof(FLOAT), 8u);
			SkinData.Indices = new UINT32[8];
			SkinData.Weights = new FLOAT[8];
			for (INT32 i = 0; i < 8; i++)
			{
				SkinData.Indices[i] = static_cast<UINT32>(*PelvisSlot);
				SkinData.Weights[i] = 1.0f;
			}
			if ((!MeshResource->AddVertexElement(&VertexData))
				|| (!MeshResource->AddSkinElement(&SkinData)))
			{
				delete MeshResource;
				return FALSE;
			}
			if (!MeshAsset.StorageResourceInternal([MeshResource]() -> ESkinnedMesh* { return MeshResource; }))
			{
				return FALSE;
			}
			PSkeletalMeshComponent Component;
			Component.SetMeshAsset(&MeshAsset);
			Component.SetSkeletonAsset(&SkeletonAsset);
			TArray<EBoneTransform>& Pose = Component.GetBoneMemoryPool().GetBoneRelativeTransforms();
			if (Pose.Num() < 2)
			{
				return FALSE;
			}
			// Bind pose gives the untouched bind-mesh box.
			Component.GetBoneMemoryPool().RecursionToRootTransforms();
			EBoundAABB BindBound = Component.GetComponentBound();
			if ((!BindBound.IsValid)
				|| (!IsVectorNearlyEqual(BindBound.AABBMin, Vector3(-0.5f, 0.5f, -0.25f), 0.01f))
				|| (!IsVectorNearlyEqual(BindBound.AABBMax, Vector3(0.5f, 1.5f, 0.25f), 0.01f)))
			{
				return FALSE;
			}
			// Move and rotate the weighted bone: the component bound must follow the skin
			// transform instead of the oversized static mesh AABB.
			Pose[1].Position = Vector3(0.0f, 2.0f, 0.0f);
			Pose[1].Rotation = Quaternion::Normalize(MakeQuaternion(Vector3::YVector(), EMath::DegreesToRadians(90.0f)));
			Component.GetBoneMemoryPool().RecursionToRootTransforms();
			const Matrix4x4 PoseMatrix = MakeMatrix4x4(Pose[1].Position, Pose[1].Rotation, Pose[1].Scaling);
			const Matrix4x4 SkinMatrix = BindPoseMatrix.Inverse() * PoseMatrix;
			Vector3 ExpectedMin(PE_FLOAT32_MAX, PE_FLOAT32_MAX, PE_FLOAT32_MAX);
			Vector3 ExpectedMax(-PE_FLOAT32_MAX, -PE_FLOAT32_MAX, -PE_FLOAT32_MAX);
			for (INT32 i = 0; i < 8; i++)
			{
				const Vector3 Skinned = Matrix4x4TransformPosition(SkinMatrix, BindVertices[i]);
				ExpectedMin = MinVector3(ExpectedMin, Skinned);
				ExpectedMax = MaxVector3(ExpectedMax, Skinned);
			}
			const EBoundAABB AnimatedBound = Component.GetComponentBound();
			return ((AnimatedBound.IsValid != FALSE)
				&& IsVectorNearlyEqual(AnimatedBound.AABBMin, ExpectedMin, 0.01f)
				&& IsVectorNearlyEqual(AnimatedBound.AABBMax, ExpectedMax, 0.01f)) ? TRUE : FALSE;
		}

		PActor* CreateSanityProbeActor(PWorld* InWorld, TArray<PActor*>& InOutActors
			, const EString& InActorName, const EString& InLabel, const EString& InProbeId
			, EAnimationDemoMode InMode)
		{
			PActor* Actor = new PActor();
			Actor->SetIsTransientForLevel(TRUE);
			POBJ_DEBUGNAME_SET(Actor, *InActorName);
			PSkeletalMeshComponent* Mesh = new PSkeletalMeshComponent();
			Actor->AddComponent(Mesh);
			Mesh->SetComponentTransform(ETransform(Vector3::Zero(), Quaternion::Identity()
				, Vector3(100.0f, 100.0f, 100.0f)));
			PAnimationDemoComponent* Demo = new PAnimationDemoComponent();
			Actor->AddComponent(Demo);
			Demo->SetLabel(InLabel);
			Demo->SetProbeId(InProbeId);
			Demo->SetMode(static_cast<INT32>(InMode));
			InWorld->AddActor(Actor);
			InOutActors.Add(Actor);
			return Actor;
		}

		BOOL32 CheckAnimationDemoProbeSetup(PWorld* InWorld)
		{
			if (!InWorld)
			{
				return FALSE;
			}
			INT32 ParsedOrder = 0;
			if ((EAnimationDemoProbeSetup::ParseProbeOrder(EString(PE_TEXT("10. Move")), ParsedOrder) == FALSE)
				|| (ParsedOrder != 10)
				|| (EAnimationDemoProbeSetup::ParseProbeOrder(EString(PE_TEXT("Missing")), ParsedOrder) != FALSE))
			{
				return FALSE;
			}
			TArray<PActor*> TestActors;
			const auto Cleanup = [InWorld, &TestActors]() -> void
			{
				for (INT32 ActorIndex = 0; ActorIndex < TestActors.Num(); ActorIndex++)
				{
					if (TestActors[ActorIndex])
					{
						InWorld->DestroyActor(TestActors[ActorIndex]);
					}
				}
				TestActors.Empty();
				InWorld->FlushPendingDestroy();
			};
			// Add out of label order to prove collection sorts by the N. prefix, not world order.
			PActor* ProbeB = CreateSanityProbeActor(InWorld, TestActors, EString(PE_TEXT("SanityDemoProbeB"))
				, EString(PE_TEXT("2. Sanity B")), EString(PE_TEXT("SanityB"))
				, EAnimationDemoMode::Locomotion);
			PActor* ProbeA = CreateSanityProbeActor(InWorld, TestActors, EString(PE_TEXT("SanityDemoProbeA"))
				, EString(PE_TEXT("1. Sanity A")), EString(PE_TEXT("SanityA"))
				, EAnimationDemoMode::ClipSwitch);
			PActor* ProbeC = CreateSanityProbeActor(InWorld, TestActors, EString(PE_TEXT("SanityDemoProbeC"))
				, EString(PE_TEXT("3. Sanity C")), EString(PE_TEXT("SanityC"))
				, EAnimationDemoMode::RetargetPose);
			PAnimationDemoComponent* ProbeAComponent = (ProbeA ? ProbeA->FindComponent<PAnimationDemoComponent>() : nullptr);
			PAnimationDemoComponent* ProbeBComponent = (ProbeB ? ProbeB->FindComponent<PAnimationDemoComponent>() : nullptr);
			PAnimationDemoComponent* ProbeCComponent = (ProbeC ? ProbeC->FindComponent<PAnimationDemoComponent>() : nullptr);
			if ((!ProbeAComponent) || (!ProbeBComponent) || (!ProbeCComponent))
			{
				Cleanup();
				return FALSE;
			}
			ProbeCComponent->SetRetargetSourceProbeId(EString(PE_TEXT("SanityA")));
			if (!EAnimationDemoProbeSetup::FindDirector(InWorld))
			{
				PActor* DirectorActor = new PActor();
				DirectorActor->SetIsTransientForLevel(TRUE);
				POBJ_DEBUGNAME_SET(DirectorActor, "SanityDemoDirector");
				PAnimationDemoDirectorComponent* DirectorComponent = new PAnimationDemoDirectorComponent();
				DirectorActor->AddComponent(DirectorComponent);
				InWorld->AddActor(DirectorActor);
				TestActors.Add(DirectorActor);
			}

			TArray<PAnimationDemoComponent*> Probes;
			EAnimationDemoProbeSetup::CollectProbes(InWorld, Probes);
			// The sanity pass may run with AnimationDemo already loaded, so keep only the
			// synthetic probes created here and check their relative ordering.
			for (INT32 ProbeIndex = Probes.Num() - 1; ProbeIndex >= 0; ProbeIndex--)
			{
				PAnimationDemoComponent* Probe = Probes[ProbeIndex];
				if ((!Probe) || (Probe->GetProbeId().StartWith(EString(PE_TEXT("Sanity"))) == FALSE))
				{
					Probes.RemoveAt(ProbeIndex);
				}
			}
			if ((Probes.Num() != 3)
				|| (!Probes[0]) || (Probes[0]->GetLabel() != EString(PE_TEXT("1. Sanity A")))
				|| (!Probes[1]) || (Probes[1]->GetLabel() != EString(PE_TEXT("2. Sanity B")))
				|| (!Probes[2]) || (Probes[2]->GetLabel() != EString(PE_TEXT("3. Sanity C"))))
			{
				Cleanup();
				return FALSE;
			}
			FAnimationDemoProbeSetupReport Report;
			EAnimationDemoProbeSetup::ValidateWorldProbes(InWorld, Probes, Report);
			BOOL32 bPassed = ((Report.ErrorCount == 0) && (Report.UniqueModeCount == 3)
				&& (Report.UniqueIdCount == 3) && (Report.RetargetLinkCount == 1)) ? TRUE : FALSE;

			// Retarget source must resolve by ProbeId, not by the display label.
			ProbeCComponent->SetRetargetSourceProbeId(EString(PE_TEXT("MissingSource")));
			EAnimationDemoProbeSetup::ValidateWorldProbes(InWorld, Probes, Report);
			bPassed = (bPassed && (Report.ErrorCount >= 1)) ? TRUE : FALSE;
			ProbeCComponent->SetRetargetSourceProbeId(EString(PE_TEXT("SanityA")));

			// Duplicate ProbeId and mode must be reported.
			ProbeBComponent->SetProbeId(EString(PE_TEXT("SanityA")));
			ProbeBComponent->SetMode(static_cast<INT32>(EAnimationDemoMode::ClipSwitch));
			EAnimationDemoProbeSetup::ValidateWorldProbes(InWorld, Probes, Report);
			bPassed = (bPassed && (Report.ErrorCount >= 2)) ? TRUE : FALSE;
			ProbeBComponent->SetProbeId(EString(PE_TEXT("SanityB")));
			ProbeBComponent->SetMode(static_cast<INT32>(EAnimationDemoMode::Locomotion));

			// Structural failures on the same probes avoid introducing startup warnings from
			// deliberately invalid actors: nested mesh, multiple meshes, and a missing mesh.
			PSkeletalMeshComponent* ProbeAMesh = ProbeA->FindComponent<PSkeletalMeshComponent>();
			PSceneComponent* Middle = new PSceneComponent();
			ProbeA->AddComponent(Middle);
			if (ProbeAMesh)
			{
				ProbeAMesh->AttachToComponent(Middle);
			}
			PSkeletalMeshComponent* ExtraMesh = new PSkeletalMeshComponent();
			ProbeC->AddComponent(ExtraMesh);
			EAnimationDemoProbeSetup::ValidateWorldProbes(InWorld, Probes, Report);
			bPassed = (bPassed && (Report.ErrorCount >= 2)) ? TRUE : FALSE;

			PActor* MissingMeshActor = new PActor();
			MissingMeshActor->SetIsTransientForLevel(TRUE);
			PAnimationDemoComponent* MissingMeshDemo = new PAnimationDemoComponent();
			MissingMeshActor->AddComponent(MissingMeshDemo);
			MissingMeshDemo->SetLabel(EString(PE_TEXT("4. Sanity Missing Mesh")));
			MissingMeshDemo->SetProbeId(EString(PE_TEXT("SanityMissingMesh")));
			MissingMeshDemo->SetMode(static_cast<INT32>(EAnimationDemoMode::IK));
			Probes.Add(MissingMeshDemo);
			EAnimationDemoProbeSetup::ValidateWorldProbes(InWorld, Probes, Report);
			bPassed = (bPassed && (Report.ErrorCount >= 3)) ? TRUE : FALSE;
			MissingMeshActor->Destroy();

			Cleanup();
			return bPassed;
		}

		BOOL32 CheckAnimationStateMachineNode()
		{
			class FFakePlayback final : public IAnimStateMachinePlayback
			{
			public:
				BOOL32 bReady = TRUE;
				INT32 PlayCount = 0;
				EString LastClip;
				EAnimationLoopMode LastLoopMode = EAnimationLoopMode::ANIMATION_LOOP_REPEAT;
				FLOAT LastPlayRate = 1.0f;
				FLOAT LastBlendSeconds = 0.0f;

				virtual BOOL32 IsPlaybackReady() const override
				{
					return bReady;
				}
				virtual FLOAT GetStateClipDurationSeconds() const override
				{
					return 0.0f;
				}
				virtual BOOL32 PlayState(const EAnimStateMachineState& InState, FLOAT InBlendSeconds) override
				{
					PlayCount += 1;
					LastClip = InState.ClipName;
					LastLoopMode = InState.LoopMode;
					LastPlayRate = InState.PlayRate;
					LastBlendSeconds = InBlendSeconds;
					return TRUE;
				}
			};

			EAnimStateMachine Machine;
			Machine.Name = EString(PE_TEXT("SanityStateMachine"));
			EAnimStateMachineParameter SpeedParameter;
			SpeedParameter.Name = EString(PE_TEXT("Speed"));
			SpeedParameter.Type = EAnimStateMachineParameterType::ANIM_PARAM_FLOAT;
			Machine.Parameters.Add(SpeedParameter);
			EAnimStateMachineParameter HitParameter;
			HitParameter.Name = EString(PE_TEXT("Hit"));
			HitParameter.Type = EAnimStateMachineParameterType::ANIM_PARAM_TRIGGER;
			Machine.Parameters.Add(HitParameter);

			EAnimStateMachineState IdleState;
			IdleState.Name = EString(PE_TEXT("Idle"));
			IdleState.ClipName = EString(PE_TEXT("IdleClip"));
			IdleState.LoopMode = EAnimationLoopMode::ANIMATION_LOOP_REPEAT;
			Machine.States.Add(IdleState);
			EAnimStateMachineState HitState;
			HitState.Name = EString(PE_TEXT("Hit"));
			HitState.ClipName = EString(PE_TEXT("HitClip"));
			HitState.LoopMode = EAnimationLoopMode::ANIMATION_LOOP_ONCE;
			HitState.BlendSeconds = 0.33f;
			Machine.States.Add(HitState);

			EAnimStateMachineTransition ToHit;
			ToHit.FromStateIndex = -1;
			ToHit.ToStateIndex = 1;
			ToHit.Priority = 10;
			ToHit.BlendSeconds = 0.1f;
			ToHit.bHasBlendSeconds = FALSE;
			EAnimStateMachineCondition HitCondition;
			HitCondition.ParameterIndex = 1;
			HitCondition.Compare = EAnimStateMachineCompareType::ANIM_COMPARE_TRIGGER;
			ToHit.Conditions.Add(HitCondition);
			Machine.Transitions.Add(ToHit);
			Machine.EntryStateIndex = 0;
			if ((!Machine.RebuildMappings()) || (!Machine.IsValid()))
			{
				return FALSE;
			}

			FAnimParameterBlock Parameters;
			FAnimNode_StateMachine Node;
			FFakePlayback Playback;
			Node.SetPlayback(&Playback);
			if (!Node.SetMachine(&Machine, Parameters))
			{
				return FALSE;
			}
			if ((!Node.Update(0.1f)) || (Playback.PlayCount != 1) || (Playback.LastClip != EString(PE_TEXT("IdleClip"))))
			{
				return FALSE;
			}
			if (!Parameters.SetTrigger(EString(PE_TEXT("Hit"))))
			{
				return FALSE;
			}
			Node.Pause();
			if ((Node.Update(0.1f) != FALSE) || (Playback.PlayCount != 1))
			{
				return FALSE;
			}
			Node.Resume();
			if ((!Node.Update(0.1f)) || (Playback.PlayCount != 2) || (Playback.LastClip != EString(PE_TEXT("HitClip")))
				|| (EMath::Abs(Playback.LastBlendSeconds - 0.33f) > 1.0e-3f))
			{
				return FALSE;
			}
			if ((!Node.GetInstance()) || (Node.GetInstance()->GetCurrentStateIndex() != 1))
			{
				return FALSE;
			}
			if (Parameters.GetTrigger(1))
			{
				return FALSE;
			}
			if ((!Node.RestartCurrentState()) || (Playback.PlayCount != 3)
				|| (Playback.LastClip != EString(PE_TEXT("HitClip"))) || (Playback.LastBlendSeconds != 0.0f))
			{
				return FALSE;
			}
			Node.Clear();
			return (!Node.HasMachine());
		}

		BOOL32 CheckAnimationStateMachineSourceDuration()
		{
			class FFakeDurationPlayback final : public IAnimStateMachinePlayback
			{
			public:
				FLOAT DurationSeconds = 2.0f;
				INT32 PlayCount = 0;
				EString LastClip;

				virtual BOOL32 IsPlaybackReady() const override { return TRUE; }
				virtual FLOAT GetStateClipDurationSeconds() const override { return DurationSeconds; }
				virtual BOOL32 PlayState(const EAnimStateMachineState& InState, FLOAT) override
				{
					PlayCount += 1;
					LastClip = InState.ClipName;
					return TRUE;
				}
			};

			EAnimStateMachine Machine;
			Machine.Name = EString(PE_TEXT("SanityDurationStateMachine"));
			EAnimStateMachineParameter SpeedParameter;
			SpeedParameter.Name = EString(PE_TEXT("Speed"));
			SpeedParameter.Type = EAnimStateMachineParameterType::ANIM_PARAM_FLOAT;
			Machine.Parameters.Add(SpeedParameter);

			EAnimStateMachineState HitState;
			HitState.Name = EString(PE_TEXT("Hit"));
			HitState.ClipName = EString(PE_TEXT("HitClip"));
			HitState.LoopMode = EAnimationLoopMode::ANIMATION_LOOP_ONCE;
			Machine.States.Add(HitState);
			EAnimStateMachineState IdleState;
			IdleState.Name = EString(PE_TEXT("Idle"));
			IdleState.ClipName = EString(PE_TEXT("IdleClip"));
			Machine.States.Add(IdleState);

			EAnimStateMachineTransition ToIdle;
			ToIdle.FromStateIndex = 0;
			ToIdle.ToStateIndex = 1;
			ToIdle.MinTimeInState = 25.0f;
			ToIdle.bUseSourceClipDuration = TRUE;
			EAnimStateMachineCondition SpeedCondition;
			SpeedCondition.ParameterIndex = 0;
			SpeedCondition.Compare = ANIM_COMPARE_GREATER_EQUAL;
			SpeedCondition.Value = 0.0f;
			ToIdle.Conditions.Add(SpeedCondition);
			Machine.Transitions.Add(ToIdle);
			Machine.EntryStateIndex = 0;
			if ((!Machine.RebuildMappings()) || (!Machine.IsValid()))
			{
				return FALSE;
			}

			FAnimParameterBlock Parameters;
			FAnimNode_StateMachine Node;
			FFakeDurationPlayback Playback;
			Node.SetPlayback(&Playback);
			if (!Node.SetMachine(&Machine, Parameters))
			{
				return FALSE;
			}
			if ((!Node.Update(0.1f)) || (Playback.PlayCount != 1) || (Playback.LastClip != EString(PE_TEXT("HitClip"))))
			{
				return FALSE;
			}
			if (Node.Update(1.9f))
			{
				return FALSE;
			}
			if ((!Node.Update(0.2f)) || (Playback.PlayCount != 2) || (Playback.LastClip != EString(PE_TEXT("IdleClip"))))
			{
				return FALSE;
			}
			Node.Clear();
			return TRUE;
		}

		BOOL32 BuildBlendSpaceRig(ESkeleton& OutSkeleton, ESkeletonAnimation& OutAnimation);
		BOOL32 AddBlendSpaceClip(ESkeletonAnimation& OutAnimation, const EString& InName
			, FLOAT InDurationTicks, FLOAT InChildZ);

		BOOL32 CheckAnimationStateMachineGraphState()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityGraphStateSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityGraphStateAnimation")));
			if (!BuildBlendSpaceRig(Skeleton, Animation))
			{
				return FALSE;
			}

			auto AddConstantClip = [&Animation](const EString& InName, FLOAT InRootX, FLOAT InChildZ) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(InRootX, 0.0f, 0.0f)));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(InRootX, 0.0f, 0.0f)));
				Clip.AnimationCurves.Add(RootCurve);
				EBoneAnimationCurve ChildCurve(EString(PE_TEXT("Child")));
				ChildCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, InChildZ)));
				ChildCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(0.0f, 0.0f, InChildZ)));
				Clip.AnimationCurves.Add(ChildCurve);
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddConstantClip(EString(PE_TEXT("ClipA")), 1.0f, 12.0f))
				|| (!AddConstantClip(EString(PE_TEXT("ClipB")), 5.0f, 20.0f)))
			{
				return FALSE;
			}

			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}

			// The state machine does not declare GraphWeight; the node unions it from the graph
			// when the machine binds, which also proves the graph compiles against that block.
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityGraphState\",\"Parameters\":["
				"{\"Name\":\"GraphWeight\",\"Type\":\"float\",\"Default\":1.0}],\"Nodes\":["
				"{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"ClipA\"},"
				"{\"Name\":\"B\",\"Type\":\"Sequence\",\"Clip\":\"ClipB\"},"
				"{\"Name\":\"Blend\",\"Type\":\"BlendList\",\"Inputs\":[\"A\",\"B\"],"
				"\"WeightParameter\":\"GraphWeight\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Blend\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(Json, Error);
			if (!Graph)
			{
				return FALSE;
			}

			EAnimStateMachine Machine;
			Machine.Name = EString(PE_TEXT("SanityGraphStateMachine"));
			EAnimStateMachineParameter TriggerParameter;
			TriggerParameter.Name = EString(PE_TEXT("ToGraph"));
			TriggerParameter.Type = ANIM_PARAM_TRIGGER;
			Machine.Parameters.Add(TriggerParameter);

			EAnimStateMachineState ClipState;
			ClipState.Name = EString(PE_TEXT("Clip"));
			ClipState.ClipName = EString(PE_TEXT("ClipA"));
			Machine.States.Add(ClipState);
			EAnimStateMachineState GraphState;
			GraphState.Name = EString(PE_TEXT("Graph"));
			GraphState.AnimGraphName = EString(PE_TEXT("SanityGraphState"));
			GraphState.ClipName = EString(PE_TEXT("ClipB"));
			Machine.States.Add(GraphState);

			EAnimStateMachineTransition ToGraph;
			ToGraph.FromStateIndex = -1;
			ToGraph.ToStateIndex = 1;
			ToGraph.Priority = 10;
			ToGraph.BlendSeconds = 0.2f;
			EAnimStateMachineCondition TriggerCondition;
			TriggerCondition.ParameterIndex = 0;
			TriggerCondition.Compare = ANIM_COMPARE_TRIGGER;
			ToGraph.Conditions.Add(TriggerCondition);
			Machine.Transitions.Add(ToGraph);
			Machine.EntryStateIndex = 0;
			if ((!Machine.RebuildMappings()) || (!Machine.IsValid()))
			{
				delete Graph;
				return FALSE;
			}

			FAnimParameterBlock Parameters;
			FAnimNode_StateMachine Node;
			Node.SetContext(&Skeleton, &Binding, &Animation, nullptr);
			Node.SetGraphOverride(EString(PE_TEXT("SanityGraphState")), Graph);
			if ((!Node.SetMachine(&Machine, Parameters)) || (!Node.UsesPerStateSources()))
			{
				delete Graph;
				return FALSE;
			}
			const INT32 GraphWeightIndex = Parameters.FindIndex(EString(PE_TEXT("GraphWeight")));
			if ((GraphWeightIndex < 0)
				|| (Parameters.GetType(GraphWeightIndex) != EAnimParameterValueType::Float))
			{
				delete Graph;
				return FALSE;
			}

			FAnimEvaluateContext EvaluateContext;
			EvaluateContext.Skeleton = &Skeleton;
			EvaluateContext.Binding = &Binding;
			FAnimPose Pose;
			Node.Update(0.1f);
			Node.Evaluate(EvaluateContext, Pose);
			if ((Pose.LocalTransforms.Num() < 2)
				|| (!IsVectorNearlyEqual(Pose.LocalTransforms[0].Position, Vector3(1.0f, 0.0f, 0.0f), 1.0e-3f))
				|| (!IsVectorNearlyEqual(Pose.LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 12.0f), 1.0e-3f)))
			{
				delete Graph;
				return FALSE;
			}

			if (!Parameters.SetTrigger(EString(PE_TEXT("ToGraph"))))
			{
				delete Graph;
				return FALSE;
			}
			Node.Update(0.1f);
			Node.Evaluate(EvaluateContext, Pose);
			if ((!IsVectorNearlyEqual(Pose.LocalTransforms[0].Position, Vector3(3.0f, 0.0f, 0.0f), 1.0e-3f))
				|| (!IsVectorNearlyEqual(Pose.LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 16.0f), 1.0e-3f)))
			{
				delete Graph;
				return FALSE;
			}

			Node.Update(0.2f);
			Node.Evaluate(EvaluateContext, Pose);
			BOOL32 bResult = ((IsVectorNearlyEqual(Pose.LocalTransforms[0].Position
				, Vector3(5.0f, 0.0f, 0.0f), 1.0e-3f))
				&& (IsVectorNearlyEqual(Pose.LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 20.0f), 1.0e-3f))
				&& (Node.GetInstance()->GetCurrentStateIndex() == 1)) ? TRUE : FALSE;
			// A parameter that only the graph declares drives the graph through the unioned block.
			Parameters.SetFloat(GraphWeightIndex, 0.0f);
			Node.Update(0.05f);
			Node.Evaluate(EvaluateContext, Pose);
			bResult = ((bResult)
				&& (IsVectorNearlyEqual(Pose.LocalTransforms[0].Position, Vector3(1.0f, 0.0f, 0.0f), 1.0e-3f))
				&& (IsVectorNearlyEqual(Pose.LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 12.0f), 1.0e-3f)))
				? TRUE : FALSE;
			Node.Clear();
			delete Graph;
			return bResult;
		}

		BOOL32 CheckAnimGraphNodeCrossAssetClip()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityCrossAssetSkeleton")));
			ESkeletonAnimation AnimationA(EString(PE_TEXT("SanityCrossAssetA")));
			ESkeletonAnimation AnimationB(EString(PE_TEXT("SanityCrossAssetB")));
			if (!BuildBlendSpaceRig(Skeleton, AnimationA))
			{
				return FALSE;
			}

			auto AddClip = [](ESkeletonAnimation& InAnimation, const EString& InName
				, FLOAT InRootX, FLOAT InChildZ) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(InRootX, 0.0f, 0.0f)));
				Clip.AnimationCurves.Add(RootCurve);
				EBoneAnimationCurve ChildCurve(EString(PE_TEXT("Child")));
				ChildCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, InChildZ)));
				Clip.AnimationCurves.Add(ChildCurve);
				return InAnimation.AddAnimationClip(Clip);
			};
			if ((!AddClip(AnimationA, EString(PE_TEXT("OnlyInA")), 1.0f, 12.0f))
				|| (!AddClip(AnimationB, EString(PE_TEXT("OnlyInB")), 5.0f, 20.0f)))
			{
				return FALSE;
			}

			ESkeletonBinding BindingA;
			ESkeletonBinding BindingB;
			if ((!BindingA.Bind(&Skeleton, &AnimationA)) || (!BindingB.Bind(&Skeleton, &AnimationB)))
			{
				return FALSE;
			}

			EAnimGraphNode NodeAsset;
			NodeAsset.Name = EString(PE_TEXT("CrossAsset"));
			NodeAsset.Type = EAnimGraphNodeType::Sequence;
			NodeAsset.ClipName = EString(PE_TEXT("OnlyInB"));
			NodeAsset.AnimationAssetName = EString(PE_TEXT("SanityCrossAssetB"));

			FAnimParameterBlock Parameters;
			FAnimNode_Graph Node;
			Node.SetPoseIndex(0);
			if (!Node.Configure(NodeAsset, &Skeleton, &BindingA, &Parameters, &AnimationB))
			{
				return FALSE;
			}
			// Without the node asset the same clip must not resolve against the graph binding.
			FAnimNode_Graph ControlNode;
			ControlNode.SetPoseIndex(0);
			if (ControlNode.Configure(NodeAsset, &Skeleton, &BindingA, &Parameters, nullptr))
			{
				return FALSE;
			}

			FAnimUpdateContext UpdateContext;
			UpdateContext.DeltaSeconds = 0.0f;
			Node.Update(UpdateContext);
			TArray<FAnimPose> Poses;
			FAnimEvaluateContext EvaluateContext;
			EvaluateContext.Skeleton = &Skeleton;
			EvaluateContext.Binding = &BindingA;
			EvaluateContext.Poses = &Poses;
			FAnimPose Pose;
			Node.Evaluate(EvaluateContext, Pose);
			BOOL32 bResult = ((Pose.LocalTransforms.Num() >= 2)
				&& (IsVectorNearlyEqual(Pose.LocalTransforms[0].Position, Vector3(5.0f, 0.0f, 0.0f), 1.0e-3f))
				&& (IsVectorNearlyEqual(Pose.LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 20.0f), 1.0e-3f)))
				? TRUE : FALSE;

			// The runtime's Build path resolves the node asset and compiles the same graph.
			const EString GraphJson(PE_TEXT(
				"{\"Name\":\"SanityCrossAssetGraph\",\"Parameters\":[],\"Nodes\":["
				"{\"Name\":\"Seq\",\"Type\":\"Sequence\",\"Animation\":\"SanityCrossAssetB\","
				"\"Clip\":\"OnlyInB\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Seq\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(GraphJson, Error);
			if (!Graph)
			{
				return FALSE;
			}
			FAnimParameterBlock BuildParameters;
			FAnimGraphRuntime Runtime;
			Runtime.SetAnimationAssetOverride(EString(PE_TEXT("SanityCrossAssetB")), &AnimationB);
			const BOOL32 bBuilt = Runtime.Build(Graph, &Skeleton, BindingA, BuildParameters, Error);
			Runtime.Update(0.0f);
			const FAnimPose* BuiltPose = (bBuilt ? Runtime.Evaluate(nullptr) : nullptr);
			bResult = ((bResult) && (BuiltPose != nullptr) && (BuiltPose->LocalTransforms.Num() >= 2)
				&& (IsVectorNearlyEqual(BuiltPose->LocalTransforms[0].Position
					, Vector3(5.0f, 0.0f, 0.0f), 1.0e-3f))
				&& (IsVectorNearlyEqual(BuiltPose->LocalTransforms[1].Position
					, Vector3(0.0f, 0.0f, 20.0f), 1.0e-3f))) ? TRUE : FALSE;
			Runtime.Clear();
			delete Graph;
			return bResult;
		}

		BOOL32 CheckAnimationFloatCurves()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityFloatCurveSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityFloatCurveAnimation")));
			if (!BuildBlendSpaceRig(Skeleton, Animation))
			{
				return FALSE;
			}

			ESkeletonAnimationClip Clip(EString(PE_TEXT("Curved")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve ChildCurve(EString(PE_TEXT("Child")));
			ChildCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
			Clip.AnimationCurves.Add(ChildCurve);
			EFloatAnimationCurve Curve(EString(PE_TEXT("TestCurve")));
			Curve.Keys.Add(EFloatAnimationCurve::TKey(0.0f, 0.0f));
			Curve.Keys.Add(EFloatAnimationCurve::TKey(30.0f, 1.0f));
			Clip.FloatCurves.Add(Curve);
			if ((!Clip.IsValid()) || (!Animation.AddAnimationClip(Clip)))
			{
				return FALSE;
			}

			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}
			EAnimationClipPlayer Player;
			Player.SetClip(Animation.GetAnimationClip(0), 0);
			Player.SetLoopMode(ANIMATION_LOOP_REPEAT);
			Player.Play();

			FAnimPose Pose;
			Pose.ResetToDefault(Skeleton);
			if ((!Player.Evaluate(Binding, Pose))
				|| (EMath::Abs(EAnimCurveMath::FindValue(Pose.Curves, EString(PE_TEXT("TestCurve"))) - 0.0f) > 1.0e-4f))
			{
				return FALSE;
			}
			Player.Advance(0.5f);
			Pose.ResetToDefault(Skeleton);
			if ((!Player.Evaluate(Binding, Pose))
				|| (EMath::Abs(EAnimCurveMath::FindValue(Pose.Curves, EString(PE_TEXT("TestCurve"))) - 0.5f) > 1.0e-3f))
			{
				return FALSE;
			}

			// Curves blend by name; a curve only one side has is scaled by that side's weight.
			TArray<FAnimCurveValue> CurvesA;
			FAnimCurveValue A;
			A.Name = EString(PE_TEXT("TestCurve"));
			A.Value = 0.2f;
			CurvesA.Add(A);
			A.Name = EString(PE_TEXT("OnlyA"));
			A.Value = 1.0f;
			CurvesA.Add(A);
			TArray<FAnimCurveValue> CurvesB;
			FAnimCurveValue B;
			B.Name = EString(PE_TEXT("TestCurve"));
			B.Value = 0.6f;
			CurvesB.Add(B);
			TArray<FAnimCurveValue> Blended;
			EAnimCurveMath::Blend(CurvesA, CurvesB, 0.5f, Blended);
			return ((EMath::Abs(EAnimCurveMath::FindValue(Blended, EString(PE_TEXT("TestCurve"))) - 0.4f) <= 1.0e-4f)
				&& (EMath::Abs(EAnimCurveMath::FindValue(Blended, EString(PE_TEXT("OnlyA"))) - 0.5f) <= 1.0e-4f))
				? TRUE : FALSE;
		}

		BOOL32 CheckAnimGraphCurveBinding()
		{
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityCurveBinding\",\"Parameters\":["
				"{\"Name\":\"Weight\",\"Type\":\"float\",\"Default\":0.0},"
				"{\"Name\":\"Aim\",\"Type\":\"float\",\"Default\":0.0}],"
				"\"CurveBindings\":[{\"Parameter\":\"Aim\",\"Curve\":\"Breath\",\"Scale\":20.0,\"Offset\":-10.0}],"
				"\"Nodes\":["
				"{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"ClipA\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"A\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(Json, Error);
			if (!Graph)
			{
				return FALSE;
			}
			BOOL32 bResult = ((Graph->CurveBindings.Num() == 1)
				&& (Graph->CurveBindings[0].ParameterName == EString(PE_TEXT("Aim")))
				&& (Graph->CurveBindings[0].CurveName == EString(PE_TEXT("Breath")))
				&& (Graph->CurveBindings[0].ParameterIndex == 1)
				&& (EMath::Abs(Graph->CurveBindings[0].Scale - 20.0f) <= 1.0e-4f)
				&& (EMath::Abs(Graph->CurveBindings[0].Offset + 10.0f) <= 1.0e-4f)) ? TRUE : FALSE;
			delete Graph;

			// A binding to an undeclared parameter must fail compilation instead of silently
			// writing into an arbitrary slot.
			const EString BadJson(PE_TEXT(
				"{\"Name\":\"SanityBadCurveBinding\",\"Parameters\":["
				"{\"Name\":\"Aim\",\"Type\":\"float\",\"Default\":0.0}],"
				"\"CurveBindings\":[{\"Parameter\":\"Missing\",\"Curve\":\"Breath\"}],"
				"\"Nodes\":["
				"{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"ClipA\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"A\"]}],"
				"\"Output\":\"Output\"}"));
			EAnimGraph* BadGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(BadJson, Error);
			if (BadGraph)
			{
				delete BadGraph;
				bResult = FALSE;
			}
			return bResult;
		}

		BOOL32 CheckAnimGraphCurveParameterOffset()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityCurveOffsetSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityCurveOffsetAnimation")));
			if (!BuildBlendSpaceRig(Skeleton, Animation))
			{
				return FALSE;
			}
			ESkeletonAnimationClip Clip(EString(PE_TEXT("ClipA")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve BoneCurve(EString(PE_TEXT("Child")));
			BoneCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
			Clip.AnimationCurves.Add(BoneCurve);
			EFloatAnimationCurve Breath(EString(PE_TEXT("Breath")));
			Breath.Keys.Add(EFloatAnimationCurve::TKey(0.0f, 0.0f));
			Breath.Keys.Add(EFloatAnimationCurve::TKey(30.0f, 1.0f));
			Clip.FloatCurves.Add(Breath);
			if (!Animation.AddAnimationClip(Clip))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}

			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityCurveOffset\",\"Animation\":\"SanityCurveOffsetAnimation\","
				"\"Parameters\":[{\"Name\":\"Aim\",\"Type\":\"float\",\"Default\":0.0}],"
				"\"CurveBindings\":[{\"Parameter\":\"Aim\",\"Curve\":\"Breath\",\"Scale\":20.0,\"Offset\":-10.0}],"
				"\"Nodes\":["
				"{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"ClipA\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"A\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(Json, Error);
			if (!Graph)
			{
				return FALSE;
			}

			// The machine-like prefix simulates a state machine owning Speed before the graph
			// declares Aim. The graph-local Aim index is 0, the block index is 1.
			TArray<FAnimParameterInit> ParametersInit;
			FAnimParameterInit Speed;
			Speed.Name = EString(PE_TEXT("Speed"));
			Speed.Type = EAnimParameterValueType::Float;
			Speed.DefaultFloat = 123.0f;
			ParametersInit.Add(Speed);
			FAnimParameterInit Aim;
			Aim.Name = EString(PE_TEXT("Aim"));
			Aim.Type = EAnimParameterValueType::Float;
			ParametersInit.Add(Aim);
			FAnimParameterBlock Parameters;
			Parameters.Initialize(ParametersInit);

			FBoneContainer Container;
			Container.Initialize(&Skeleton);
			FAnimGraphRuntime Runtime;
			if (!Runtime.Build(Graph, &Skeleton, Binding, Parameters, Error, &Container))
			{
				delete Graph;
				return FALSE;
			}
			Runtime.Update(0.1f);
			(void)Runtime.Evaluate(&Container);
			const BOOL32 bAimWritten = (EMath::Abs(Parameters.GetFloat(1) + 8.0f) <= 0.2f) ? TRUE : FALSE;
			const BOOL32 bPrefixKept = (EMath::Abs(Parameters.GetFloat(0) - 123.0f) <= 1.0e-4f) ? TRUE : FALSE;
			Runtime.Clear();
			delete Graph;
			return (bAimWritten && bPrefixKept) ? TRUE : FALSE;
		}

		BOOL32 CheckClipFloatCurveDocument()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityClipCurveSkeleton")));
			ESkeletonAnimation* Animation = new ESkeletonAnimation(EString(PE_TEXT("SanityClipCurveAnimation")));
			if ((!BuildBlendSpaceRig(Skeleton, *Animation)))
			{
				delete Animation;
				return FALSE;
			}
			ESkeletonAnimationClip Clip(EString(PE_TEXT("Curved")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve BoneCurve(EString(PE_TEXT("Child")));
			BoneCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
			Clip.AnimationCurves.Add(BoneCurve);
			EFloatAnimationCurve Curve(EString(PE_TEXT("Breath")));
			Curve.Keys.Add(EFloatAnimationCurve::TKey(0.0f, 0.0f));
			Curve.Keys.Add(EFloatAnimationCurve::TKey(30.0f, 1.0f));
			Clip.FloatCurves.Add(Curve);
			if (!Animation->AddAnimationClip(Clip))
			{
				delete Animation;
				return FALSE;
			}
			ESkeletonAnimationAsset Asset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityClipCurveAsset"))
				, EString(PE_TEXT("SanityClipCurveAsset")));
			if (!Asset.StorageResourceInternal([Animation]() -> ESkeletonAnimation* { return Animation; }))
			{
				delete Animation;
				return FALSE;
			}

			FClipDocument Document;
			EString Error;
			if (!Document.Initialize(EString(PE_TEXT("Sanity/")), EString(PE_TEXT("SanityClipCurveAsset"))
				, &Asset, Error))
			{
				return FALSE;
			}
			TArray<TArray<EFloatAnimationCurve>> NewCurves = Document.GetDraftFloatCurves();
			if ((NewCurves.Num() != 1) || (NewCurves[0].Num() != 1))
			{
				return FALSE;
			}
			NewCurves[0][0].Keys.Add(EFloatAnimationCurve::TKey(15.0f, 0.5f));
			if (!Document.CommitFloatCurves(NewCurves, Error))
			{
				return FALSE;
			}
			const TArray<TArray<EFloatAnimationCurve>>& Committed = Document.GetDraftFloatCurves();
			return ((Committed.Num() == 1) && (Committed[0].Num() == 1)
				&& (Committed[0][0].Keys.Num() == 3)
				&& (EMath::Abs(Committed[0][0].Keys[1].Value - 0.5f) <= 1.0e-4f)) ? TRUE : FALSE;
		}

		BOOL32 CheckClipTags()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityClipTagSkeleton")));
			ESkeletonAnimation* Animation = new ESkeletonAnimation(EString(PE_TEXT("SanityClipTagAnimation")));
			if (!BuildBlendSpaceRig(Skeleton, *Animation))
			{
				delete Animation;
				return FALSE;
			}
			ESkeletonAnimationClip Clip(EString(PE_TEXT("Tagged")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			Clip.Tags.Add(EString(PE_TEXT("Locomotion")));
			Clip.Tags.Add(EString(PE_TEXT("Loop")));
			EBoneAnimationCurve BoneCurve(EString(PE_TEXT("Child")));
			BoneCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
			Clip.AnimationCurves.Add(BoneCurve);

			ESkeletonAnimationClip Copied(Clip);
			ESkeletonAnimationClip Assigned;
			Assigned = Clip;
			if ((Copied.Tags.Num() != 2) || (Assigned.Tags.Num() != 2)
				|| (Copied.Tags[0] != EString(PE_TEXT("Locomotion")))
				|| (Assigned.Tags[1] != EString(PE_TEXT("Loop")))
				|| (!Animation->AddAnimationClip(Clip)))
			{
				delete Animation;
				return FALSE;
			}
			ESkeletonAnimationAsset Asset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityClipTagAsset"))
				, EString(PE_TEXT("SanityClipTagAsset")));
			if (!Asset.StorageResourceInternal([Animation]() -> ESkeletonAnimation* { return Animation; }))
			{
				delete Animation;
				return FALSE;
			}
			FClipDocument Document;
			EString Error;
			if (!Document.Initialize(EString(PE_TEXT("Sanity/")), EString(PE_TEXT("SanityClipTagAsset"))
				, &Asset, Error))
			{
				return FALSE;
			}
			TArray<TArray<EString>> Tags = Document.GetDraftTags();
			if ((Tags.Num() != 1) || (Tags[0].Num() != 2))
			{
				return FALSE;
			}
			Tags[0].Empty();
			Tags[0].Add(EString(PE_TEXT("Attack")));
			Tags[0].Add(EString(PE_TEXT("Combo")));
			if ((!Document.CommitClipTags(Tags, Error)) || (!Document.Apply(Error)))
			{
				return FALSE;
			}
			const ESkeletonAnimationAsset* LiveAsset = Document.GetAsset();
			const ESkeletonAnimation* LiveAnimation = (LiveAsset ? LiveAsset->GetStoragedResource() : nullptr);
			const ESkeletonAnimationClip* LiveClip = (LiveAnimation ? LiveAnimation->GetAnimationClip(0) : nullptr);
			return ((LiveClip) && (LiveClip->Tags.Num() == 2)
				&& (LiveClip->Tags[0] == EString(PE_TEXT("Attack")))
				&& (LiveClip->Tags[1] == EString(PE_TEXT("Combo")))) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimationAssetStreaming()
		{
			ESkeletonAnimation* Resource = new ESkeletonAnimation(EString(PE_TEXT("SanityStreamingAnimation")));
			ESkeletonAnimationClip Clip(EString(PE_TEXT("Streaming")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve Curve(EString(PE_TEXT("Child")));
			Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
			Clip.AnimationCurves.Add(Curve);
			SetTestRootMotionProfile(Clip, EString(PE_TEXT("Child"))
				, EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_FULL3D
				, EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_FULL3D);
			if (!Resource->AddAnimationClip(Clip))
			{
				delete Resource;
				return FALSE;
			}
			const EString AssetName(PE_TEXT("SanityStreamingAsset"));
			ESkeletonAnimationAsset Asset(EString(EBaseSettings::ENGINE_ANIMATION_PATH), AssetName, AssetName);
			if (!Asset.StorageResourceInternal([Resource]() -> ESkeletonAnimation* { return Resource; }))
			{
				delete Resource;
				return FALSE;
			}
			EString Error;
			if (!EAnimationManager::GetManagerSingleton()->SaveSkeletonAnimationAsset(&Asset, Error))
			{
				return FALSE;
			}
			const ESkeletonAnimationAsset* Loaded = nullptr;
			TUniquePtr<FAnimationAssetLease> FirstLease;
			TUniquePtr<FAnimationAssetLease> SecondLease;
			if ((!EAnimationManager::GetManagerSingleton()->AcquireSkeletonAnimationAsset(
					EBaseSettings::ENGINE_ANIMATION_PATH, AssetName, Loaded, FirstLease)) || (!Loaded)
				|| (!EAnimationManager::GetManagerSingleton()->AcquireSkeletonAnimationAsset(
					EBaseSettings::ENGINE_ANIMATION_PATH, AssetName, Loaded, SecondLease)))
			{
				return FALSE;
			}
			auto ContainsAsset = [&Loaded]() -> BOOL32
			{
				TArray<const ESkeletonAnimationAsset*> LoadedAssets;
				EAnimationManager::GetManagerSingleton()->GetLoadedAssets(LoadedAssets);
				for (INT32 AssetIndex = 0; AssetIndex < LoadedAssets.Num(); AssetIndex++)
				{
					if (LoadedAssets[AssetIndex] == Loaded)
					{
						return TRUE;
					}
				}
				return FALSE;
			};
			if ((ContainsAsset() == FALSE) || (!Loaded) || (!Loaded->GetStoragedResource()))
			{
				return FALSE;
			}
			const ESkeletonAnimationClip* LoadedClip = Loaded->GetStoragedResource()->GetAnimationClip(0);
			if ((!LoadedClip) || (LoadedClip->RootMotion.bEnabled == FALSE)
				|| (LoadedClip->RootMotion.SourceBoneName != EString(PE_TEXT("Child")))
				|| (LoadedClip->RootMotion.TranslationMode != EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_FULL3D)
				|| (LoadedClip->RootMotion.RotationMode != EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_FULL3D))
			{
				return FALSE;
			}
			FirstLease.reset();
			EAnimationManager::GetManagerSingleton()->TrimUnusedAnimationAssets();
			if (ContainsAsset() == FALSE)
			{
				return FALSE;
			}
			SecondLease.reset();
			EAnimationManager::GetManagerSingleton()->TrimUnusedAnimationAssets();
			const BOOL32 bUnloaded = (ContainsAsset() == FALSE) ? TRUE : FALSE;
			EFileHelper::DeleteFile(EString(EBaseSettings::ENGINE_ANIMATION_PATH) + AssetName
				+ EString(EEngineSettings::ENGINE_ASSET_NAME_TYPE));
			return bUnloaded;
		}

		BOOL32 CheckAnimationAssetReloadRebind()
		{
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			ESkeleton* SkeletonResource = new ESkeleton(EString(PE_TEXT("SanityRebindSkeleton")));
			BOOL32 bOk = AddSkeletonBone(*SkeletonResource, EString(PE_TEXT("Root"))
				, Vector3(0.0f, 0.0f, 0.0f), -1, RootChildren);
			bOk = bOk && AddSkeletonBone(*SkeletonResource, EString(PE_TEXT("Child"))
				, Vector3(0.0f, 0.0f, 10.0f), 0, TArray<SHORT>());
			if (!bOk)
			{
				delete SkeletonResource;
				return FALSE;
			}
			const EString SkeletonName(PE_TEXT("SanityRebindSkeleton"));
			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity")), SkeletonName, SkeletonName);
			if (!SkeletonAsset.StorageResourceInternal([SkeletonResource]() -> ESkeleton* { return SkeletonResource; }))
			{
				return FALSE;
			}

			ESkeletonAnimation* AnimationResource = new ESkeletonAnimation(EString(PE_TEXT("SanityRebindAnimation")));
			auto AddRebindClip = [AnimationResource](const EString& InName, FLOAT InZ) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				Clip.ClipId = EAnimationCompression::ComputeClipId(EString(PE_TEXT("Sanity/Rebind")), InName);
				EBoneAnimationCurve Curve(EString(PE_TEXT("Child")));
				Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, InZ)));
				Clip.AnimationCurves.Add(Curve);
				return AnimationResource->AddAnimationClip(Clip);
			};
			if ((!AddRebindClip(EString(PE_TEXT("A")), 10.0f))
				|| (!AddRebindClip(EString(PE_TEXT("B")), 30.0f)))
			{
				delete AnimationResource;
				return FALSE;
			}
			const EString AssetName(PE_TEXT("SanityRebindAnimation"));
			ESkeletonAnimationAsset Asset(EString(EBaseSettings::ENGINE_ANIMATION_PATH), AssetName, AssetName);
			if (!Asset.StorageResourceInternal([AnimationResource]() -> ESkeletonAnimation* { return AnimationResource; }))
			{
				return FALSE;
			}
			EString Error;
			if (!EAnimationManager::GetManagerSingleton()->SaveSkeletonAnimationAsset(&Asset, Error))
			{
				return FALSE;
			}
			const ESkeletonAnimationAsset* Loaded = nullptr;
			if ((!EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
				EString(EBaseSettings::ENGINE_ANIMATION_PATH), AssetName, Loaded)) || (!Loaded))
			{
				return FALSE;
			}

			PSkeletalMeshComponent Component;
			Component.SetSkeletonAsset(&SkeletonAsset);
			if ((!Component.SetAnimationAsset(Loaded))
				|| (!Component.PlayAnimation(EString(PE_TEXT("A")), TRUE, 2.0f, 0.0f)))
			{
				return FALSE;
			}
			EAnimInstance* Instance = Component.GetAnimInstance();
			if ((!Instance) || (!Instance->Update(0.1f)))
			{
				return FALSE;
			}
			Instance->SetLoopMode(ANIMATION_LOOP_PINGPONG);
			Instance->SetPlayRate(2.0f);
			Instance->SetPositionSeconds(0.5f);
			Instance->Pause();

			const ESkeletonAnimationAsset* Fresh = nullptr;
			if ((!EAnimationManager::GetManagerSingleton()->ReloadSkeletonAnimationAsset(
				EString(EBaseSettings::ENGINE_ANIMATION_PATH), AssetName, Fresh, Error)) || (!Fresh))
			{
				return FALSE;
			}
			if (!Instance->Update(0.0f))
			{
				return FALSE;
			}
			const BOOL32 bRebound = ((Instance->GetAnimationAsset() == Fresh)
				&& (Instance->GetCurrentClip() != nullptr)
				&& (Instance->GetCurrentClip()->ClipName == EString(PE_TEXT("A")))
				&& (EMath::Abs(Instance->GetPositionSeconds() - 0.5f) <= 1.0e-3f)
				&& (EMath::Abs(Instance->GetPlayRate() - 2.0f) <= 1.0e-3f)
				&& (Instance->GetLoopMode() == ANIMATION_LOOP_PINGPONG)
				&& (Instance->IsPlaying() == FALSE)
				&& (Loaded->GetStoragedResource() != nullptr)) ? TRUE : FALSE;
			const FAnimationMemoryStats Stats = EAnimationManager::GetManagerSingleton()->GetAnimationMemoryStats();
			if ((bRebound == FALSE) || (Stats.RetiredAssetCount < 1u)
				|| (Stats.RetiredRuntimeKeyBytes <= 0u))
			{
				return FALSE;
			}

			// A montage owns a section timeline over the same asset; the catalog poll must not
			// rebind underneath it. Reload once more and verify the instance still points at
			// Fresh, then stop the montage.
			EAnimMontage Montage;
			Montage.Name = EString(PE_TEXT("SanityRebindMontage"));
			EAnimMontageSection Section;
			Section.Name = EString(PE_TEXT("Attack"));
			Section.ClipName = EString(PE_TEXT("A"));
			Section.SlotName = EString(PE_TEXT("UpperBody"));
			Section.LoopMode = ANIMATION_LOOP_ONCE;
			Section.BlendInSeconds = 0.01f;
			Section.BlendOutSeconds = 0.01f;
			Montage.Sections.Add(Section);
			if ((!Montage.RebuildMappings()) || (!Montage.IsValid())
				|| (!Component.PlayMontage(&Montage, EString(PE_TEXT("Attack")))))
			{
				return FALSE;
			}
			const ESkeletonAnimationAsset* FreshAgain = nullptr;
			if ((!EAnimationManager::GetManagerSingleton()->ReloadSkeletonAnimationAsset(
				EString(EBaseSettings::ENGINE_ANIMATION_PATH), AssetName, FreshAgain, Error)) || (!FreshAgain))
			{
				return FALSE;
			}
			if (!Instance->Update(0.0f))
			{
				return FALSE;
			}
			const BOOL32 bGated = ((Instance->GetAnimationAsset() == Fresh)
				&& (Instance->GetAnimationAsset() != FreshAgain)) ? TRUE : FALSE;
			Component.StopMontage(0.0f);
			Component.StopAnimation();
			EFileHelper::DeleteFile(EString(EBaseSettings::ENGINE_ANIMATION_PATH) + AssetName
				+ EString(EEngineSettings::ENGINE_ASSET_NAME_TYPE));
			return bGated;
		}

		BOOL32 CheckAnimationGraphStreamingLease()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityGraphStreamingSkeleton")));
			ESkeletonAnimation BaseAnimation(EString(PE_TEXT("SanityGraphStreamingBase")));
			if ((!BuildBlendSpaceRig(Skeleton, BaseAnimation))
				|| (!AddBlendSpaceClip(BaseAnimation, EString(PE_TEXT("Base")), 30.0f, 10.0f)))
			{
				return FALSE;
			}
			ESkeletonBinding BaseBinding;
			if (!BaseBinding.Bind(&Skeleton, &BaseAnimation))
			{
				return FALSE;
			}

			ESkeletonAnimation* StreamedResource = new ESkeletonAnimation(EString(PE_TEXT("SanityGraphStreamingAnimation")));
			ESkeletonAnimationClip StreamedClip(EString(PE_TEXT("Streamed")));
			StreamedClip.Duration = 30.0f;
			StreamedClip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve StreamedCurve(EString(PE_TEXT("Child")));
			StreamedCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 20.0f)));
			StreamedClip.AnimationCurves.Add(StreamedCurve);
			if (!StreamedResource->AddAnimationClip(StreamedClip))
			{
				delete StreamedResource;
				return FALSE;
			}
			const EString AssetName(PE_TEXT("SanityGraphStreamingAsset"));
			ESkeletonAnimationAsset Asset(EString(EBaseSettings::ENGINE_ANIMATION_PATH), AssetName, AssetName);
			if (!Asset.StorageResourceInternal([StreamedResource]() -> ESkeletonAnimation* { return StreamedResource; }))
			{
				delete StreamedResource;
				return FALSE;
			}
			EString Error;
			if (!EAnimationManager::GetManagerSingleton()->SaveSkeletonAnimationAsset(&Asset, Error))
			{
				return FALSE;
			}

			const EString GraphJson(PE_TEXT(
				"{\"Name\":\"SanityGraphStreamingGraph\",\"Parameters\":[],\"Nodes\":["
				"{\"Name\":\"Seq\",\"Type\":\"Sequence\",\"Animation\":\"SanityGraphStreamingAsset\","
				"\"Clip\":\"Streamed\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Seq\"]}],"
				"\"Output\":\"Output\"}"));
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(GraphJson, Error);
			if (!Graph)
			{
				EFileHelper::DeleteFile(EString(EBaseSettings::ENGINE_ANIMATION_PATH) + AssetName
					+ EString(EEngineSettings::ENGINE_ASSET_NAME_TYPE));
				return FALSE;
			}

			auto IsLoaded = [&AssetName]() -> BOOL32
			{
				TArray<const ESkeletonAnimationAsset*> LoadedAssets;
				EAnimationManager::GetManagerSingleton()->GetLoadedAssets(LoadedAssets);
				for (INT32 AssetIndex = 0; AssetIndex < LoadedAssets.Num(); AssetIndex++)
				{
					if (LoadedAssets[AssetIndex] && (LoadedAssets[AssetIndex]->GetAssetName() == AssetName))
					{
						return TRUE;
					}
				}
				return FALSE;
			};

			FAnimParameterBlock Parameters;
			FAnimGraphRuntime Runtime;
			const BOOL32 bBuilt = Runtime.Build(Graph, &Skeleton, BaseBinding, Parameters, Error);
			Runtime.Update(0.0f);
			const FAnimPose* BuiltPose = (bBuilt ? Runtime.Evaluate(nullptr) : nullptr);
			BOOL32 bResult = ((bBuilt) && (BuiltPose != nullptr) && (IsLoaded() != FALSE)) ? TRUE : FALSE;
			EAnimationManager::GetManagerSingleton()->TrimUnusedAnimationAssets();
			bResult = ((bResult) && (IsLoaded() != FALSE)) ? TRUE : FALSE;
			Runtime.Clear();
			EAnimationManager::GetManagerSingleton()->TrimUnusedAnimationAssets();
			bResult = ((bResult) && (IsLoaded() == FALSE)) ? TRUE : FALSE;

			delete Graph;
			EFileHelper::DeleteFile(EString(EBaseSettings::ENGINE_ANIMATION_PATH) + AssetName
				+ EString(EEngineSettings::ENGINE_ASSET_NAME_TYPE));
			return bResult;
		}

		void AddRetargetMap(EAnimRetarget& InOutRetarget, const EString& InSource, const EString& InTarget)
		{
			FAnimRetargetBoneMapEntry Entry;
			Entry.SourceBoneName = InSource;
			Entry.TargetBoneName = InTarget;
			InOutRetarget.BoneMap.Add(Entry);
		}

		BOOL32 CheckAnimationRetargetMath()
		{
			ESkeleton SourceSkeleton(EString(PE_TEXT("SanityRetargetSourceSkeleton")));
			TArray<SHORT> SourceRootChildren;
			SourceRootChildren.Add(1);
			TArray<SHORT> SourceChildChildren;
			SourceChildChildren.Add(2);
			if ((!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, SourceRootChildren))
				|| (!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 10.0f), 0, SourceChildChildren))
				|| (!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("Tip")), Vector3(0.0f, 0.0f, 10.0f), 1, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeleton TargetSkeleton(EString(PE_TEXT("SanityRetargetTargetSkeleton")));
			TArray<SHORT> TargetRootChildren;
			TargetRootChildren.Add(1);
			TArray<SHORT> TargetChildChildren;
			TargetChildChildren.Add(2);
			if ((!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, TargetRootChildren))
				|| (!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 20.0f), 0, TargetChildChildren))
				|| (!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("Tip")), Vector3(0.0f, 0.0f, 20.0f), 1, TArray<SHORT>())))
			{
				return FALSE;
			}

			EAnimRetarget Definition;
			Definition.SourceSkeletonName = SourceSkeleton.GetSkeletonName();
			Definition.TargetSkeletonName = TargetSkeleton.GetSkeletonName();
			AddRetargetMap(Definition, EString(PE_TEXT("Root")), EString(PE_TEXT("Root")));
			AddRetargetMap(Definition, EString(PE_TEXT("Child")), EString(PE_TEXT("Child")));
			AddRetargetMap(Definition, EString(PE_TEXT("Tip")), EString(PE_TEXT("Tip")));

			TArray<EBoneTransform> SourcePose;
			FillPoseWithBindPose(SourceSkeleton, SourcePose);
			SourcePose[0].Position = Vector3(0.0f, 0.0f, 5.0f);
			SourcePose[1].Rotation = Quaternion::Normalize(MakeQuaternion(Vector3::YVector(), 1.57079632679f));

			FAnimRetargeter Retargeter;
			EString Error;
			TArray<EBoneTransform> TargetPose;
			if ((!Retargeter.Build(SourceSkeleton, TargetSkeleton, Definition, Error))
				|| (!Retargeter.RetargetPose(SourcePose, TargetPose)))
			{
				return FALSE;
			}
			const Quaternion ExpectedRotation = Quaternion::Normalize(
				MakeQuaternion(Vector3::YVector(), 1.57079632679f));
			const FLOAT RotationDot = EMath::Abs((TargetPose[1].Rotation.x * ExpectedRotation.x)
				+ (TargetPose[1].Rotation.y * ExpectedRotation.y)
				+ (TargetPose[1].Rotation.z * ExpectedRotation.z)
				+ (TargetPose[1].Rotation.w * ExpectedRotation.w));
			if ((IsVectorNearlyEqual(TargetPose[0].Position, Vector3(0.0f, 0.0f, 10.0f), 1.0e-3f) == FALSE)
				|| (IsVectorNearlyEqual(TargetPose[1].Position, Vector3(0.0f, 0.0f, 20.0f), 1.0e-3f) == FALSE)
				|| (IsVectorNearlyEqual(TargetPose[2].Position, Vector3(0.0f, 0.0f, 20.0f), 1.0e-3f) == FALSE)
				|| (RotationDot < 0.9999f)
				|| (EMath::Abs(Retargeter.GetAutoRootMotionScale() - 2.0f) > 1.0e-3f))
			{
				return FALSE;
			}

			Definition.RootMotionScale = 1.5f;
			if ((!Retargeter.Build(SourceSkeleton, TargetSkeleton, Definition, Error))
				|| (!Retargeter.RetargetPose(SourcePose, TargetPose))
				|| (!IsVectorNearlyEqual(TargetPose[0].Position, Vector3(0.0f, 0.0f, 7.5f), 1.0e-3f)))
			{
				return FALSE;
			}
			Definition.RootMotionScale = 1.0f;
			Definition.ComponentBasis = Quaternion::Normalize(MakeQuaternion(Vector3::XVector(), 1.57079632679f));
			if ((!Retargeter.Build(SourceSkeleton, TargetSkeleton, Definition, Error))
				|| (!Retargeter.RetargetPose(SourcePose, TargetPose)))
			{
				return FALSE;
			}
			const Vector3 ExpectedBasisPosition = QuaternionTransformVector(Definition.ComponentBasis
				, Vector3(0.0f, 0.0f, 5.0f));
			return (IsVectorNearlyEqual(TargetPose[0].Position, ExpectedBasisPosition, 1.0e-3f)) ? TRUE : FALSE;
		}

		void AddRetargetPoseBone(FAnimRetargetPose& InOutPose, const EString& InBoneName
			, const EBoneTransform& InTransform)
		{
			FAnimRetargetPoseBone Bone;
			Bone.BoneName = InBoneName;
			Bone.Transform = InTransform;
			InOutPose.Bones.Add(Bone);
		}

		BOOL32 BuildRetargetRotationRig(ESkeleton& OutSourceSkeleton, ESkeleton& OutTargetSkeleton
			, EAnimRetarget& OutDefinition)
		{
			TArray<SHORT> SourceRootChildren;
			SourceRootChildren.Add(1);
			if ((!AddSkeletonBone(OutSourceSkeleton, EString(PE_TEXT("Root"))
					, Vector3::Zero(), -1, SourceRootChildren))
				|| (!AddSkeletonBone(OutSourceSkeleton, EString(PE_TEXT("Child"))
					, Vector3(0.0f, 0.0f, 10.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			TArray<SHORT> TargetRootChildren;
			TargetRootChildren.Add(1);
			if ((!AddSkeletonBone(OutTargetSkeleton, EString(PE_TEXT("Root"))
					, Vector3::Zero(), -1, TargetRootChildren))
				|| (!AddSkeletonBone(OutTargetSkeleton, EString(PE_TEXT("Child"))
					, Vector3(0.0f, 0.0f, 20.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			OutDefinition.SourceSkeletonName = OutSourceSkeleton.GetSkeletonName();
			OutDefinition.TargetSkeletonName = OutTargetSkeleton.GetSkeletonName();
			AddRetargetMap(OutDefinition, EString(PE_TEXT("Root")), EString(PE_TEXT("Root")));
			AddRetargetMap(OutDefinition, EString(PE_TEXT("Child")), EString(PE_TEXT("Child")));
			return TRUE;
		}

		BOOL32 CheckRetargetRowVectorRotation()
		{
			ESkeleton SourceSkeleton(EString(PE_TEXT("SanityRetargetRowSource")));
			ESkeleton TargetSkeleton(EString(PE_TEXT("SanityRetargetRowTarget")));
			EAnimRetarget Definition;
			if (!BuildRetargetRotationRig(SourceSkeleton, TargetSkeleton, Definition))
			{
				return FALSE;
			}
			const FLOAT HalfPi = 1.57079632679f;
			const Quaternion ParentRotation = Quaternion::Normalize(MakeQuaternion(Vector3::XVector(), HalfPi));
			const Quaternion SourceReferenceRotation = Quaternion::Normalize(
				MakeQuaternion(Vector3::XVector(), HalfPi * 0.5f));
			const Quaternion DeltaRotation = Quaternion::Normalize(
				MakeQuaternion(Vector3::YVector(), HalfPi / 3.0f));
			const Quaternion Basis = Quaternion::Normalize(MakeQuaternion(Vector3::ZVector(), HalfPi * 0.5f));
			Definition.ComponentBasis = Basis;
			AddRetargetPoseBone(Definition.TargetRetargetPose, EString(PE_TEXT("Root"))
				, EBoneTransform(Vector3::Zero(), ParentRotation, Vector3::One()));
			AddRetargetPoseBone(Definition.SourceRetargetPose, EString(PE_TEXT("Child"))
				, EBoneTransform(Vector3(0.0f, 0.0f, 10.0f), SourceReferenceRotation, Vector3::One()));
			Definition.ComponentPositionBones.Add(EString(PE_TEXT("Child")));

			TArray<EBoneTransform> SourcePose;
			FillPoseWithBindPose(SourceSkeleton, SourcePose);
			// Row composition: reference followed by the authored delta.
			SourcePose[1].Rotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
				SourceReferenceRotation, DeltaRotation));
			SourcePose[1].Position = Vector3(0.0f, 0.0f, 12.0f);

			FAnimRetargeter Retargeter;
			EString Error;
			TArray<EBoneTransform> TargetPose;
			if ((!Retargeter.Build(SourceSkeleton, TargetSkeleton, Definition, Error))
				|| (!Retargeter.RetargetPose(SourcePose, TargetPose)))
			{
				return FALSE;
			}
			const Quaternion BasisInverse = Quaternion::Inverse(Basis);
			const Quaternion ExpectedComponentRotation = Quaternion::MultiplyQuaternion(ParentRotation
				, Quaternion::MultiplyQuaternion(BasisInverse
					, Quaternion::MultiplyQuaternion(DeltaRotation, Basis)));
			const Quaternion ExpectedLocalRotation = Quaternion::MultiplyQuaternion(
				ExpectedComponentRotation, Quaternion::Inverse(ParentRotation));
			const FLOAT ExpectedScale = 2.0f;
			const Vector3 TargetReferenceComponent = QuaternionTransformVector(ParentRotation
				, Vector3(0.0f, 0.0f, 20.0f));
			const Vector3 TargetComponentPosition = TargetReferenceComponent
				+ (QuaternionTransformVector(Basis, Vector3(0.0f, 0.0f, 2.0f)) * ExpectedScale);
			const Vector3 ExpectedLocalPosition = QuaternionTransformVector(
				Quaternion::Inverse(ParentRotation), TargetComponentPosition);
			return ((IsQuaternionNearlyEqual(TargetPose[1].Rotation, ExpectedLocalRotation, 1.0e-5f) != FALSE)
				&& (IsVectorNearlyEqual(TargetPose[1].Position, ExpectedLocalPosition, 1.0e-3f) != FALSE)) ? TRUE : FALSE;
		}

		BOOL32 CheckRetargetComponentPositionRotation()
		{
			ESkeleton SourceSkeleton(EString(PE_TEXT("SanityRetargetCompSource")));
			ESkeleton TargetSkeleton(EString(PE_TEXT("SanityRetargetCompTarget")));
			EAnimRetarget Definition;
			if (!BuildRetargetRotationRig(SourceSkeleton, TargetSkeleton, Definition))
			{
				return FALSE;
			}
			const FLOAT HalfPi = 1.57079632679f;
			const Quaternion ParentRotation = Quaternion::Normalize(MakeQuaternion(Vector3::XVector(), HalfPi));
			const Quaternion SourceReferenceRotation = Quaternion::Normalize(
				MakeQuaternion(Vector3::YVector(), HalfPi * 0.5f));
			const Quaternion DeltaRotation = Quaternion::Normalize(
				MakeQuaternion(Vector3::ZVector(), HalfPi / 3.0f));
			const Quaternion Basis = Quaternion::Normalize(MakeQuaternion(Vector3::XVector(), -HalfPi * 0.5f));
			Definition.ComponentBasis = Basis;
			Definition.bAdditive = TRUE;
			Definition.bRetargetRootMotion = FALSE;
			// Build rejects an additive definition without complete reference settings; the
			// additive solve below supplies the poses directly.
			Definition.SourceReferenceClipName = EString(PE_TEXT("Ref"));
			Definition.TargetReferenceAnimationAssetName = EString(PE_TEXT("BaseAnim"));
			Definition.TargetReferenceClipName = EString(PE_TEXT("Base"));

			TArray<EBoneTransform> SourceReferencePose;
			TArray<EBoneTransform> SourcePose;
			TArray<EBoneTransform> TargetReferencePose;
			FillPoseWithBindPose(SourceSkeleton, SourceReferencePose);
			FillPoseWithBindPose(SourceSkeleton, SourcePose);
			FillPoseWithBindPose(TargetSkeleton, TargetReferencePose);
			SourceReferencePose[1].Rotation = SourceReferenceRotation;
			SourcePose[1].Rotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
				SourceReferenceRotation, DeltaRotation));
			SourcePose[1].Position = Vector3(0.0f, 0.0f, 13.0f);
			TargetReferencePose[0].Rotation = ParentRotation;

			FAnimRetargeter Retargeter;
			EString Error;
			TArray<EBoneTransform> TargetPose;
			if ((!Retargeter.Build(SourceSkeleton, TargetSkeleton, Definition, Error))
				|| (!Retargeter.RetargetPoseAdditive(SourcePose, SourceReferencePose
					, TargetReferencePose, TargetPose)))
			{
				return FALSE;
			}
			const Quaternion BasisInverse = Quaternion::Inverse(Basis);
			const Quaternion ExpectedComponentRotation = Quaternion::MultiplyQuaternion(ParentRotation
				, Quaternion::MultiplyQuaternion(BasisInverse
					, Quaternion::MultiplyQuaternion(DeltaRotation, Basis)));
			const Quaternion ExpectedLocalRotation = Quaternion::MultiplyQuaternion(
				ExpectedComponentRotation, Quaternion::Inverse(ParentRotation));
			return (IsQuaternionNearlyEqual(TargetPose[1].Rotation, ExpectedLocalRotation, 1.0e-5f)) ? TRUE : FALSE;
		}

		BOOL32 CheckRetargetSemanticNormalization()
		{
			ESkeleton SourceSkeleton(EString(PE_TEXT("SanityRetargetSemSource")));
			TArray<SHORT> SourceRootChildren;
			SourceRootChildren.Add(1);
			if ((!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("Root"))
					, Vector3::Zero(), -1, SourceRootChildren))
				|| (!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("UpperArm_L"))
					, Vector3(10.0f, 0.0f, 0.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeleton TargetSkeleton(EString(PE_TEXT("SanityRetargetSemTarget")));
			TArray<SHORT> TargetRootChildren;
			TargetRootChildren.Add(1);
			if ((!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("Root"))
					, Vector3::Zero(), -1, TargetRootChildren))
				|| (!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("LeftArm"))
					, Vector3(20.0f, 0.0f, 0.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			FAnimRetargetProfile SourceProfile;
			FAnimRetargetProfileBone ProfileBone;
			ProfileBone.BoneName = EString(PE_TEXT("UpperArm_L"));
			ProfileBone.Semantic = EString(PE_TEXT("upperarm_l"));
			SourceProfile.Bones.Add(ProfileBone);
			FAnimRetargetProfile TargetProfile;
			ProfileBone.BoneName = EString(PE_TEXT("LeftArm"));
			ProfileBone.Semantic = EString(PE_TEXT("UpperArm_L"));
			TargetProfile.Bones.Add(ProfileBone);
			TArray<FAnimRetargetBoneMapEntry> BoneMap;
			EString Error;
			if (!FAnimRetargeter::BuildAutoBoneMap(SourceSkeleton, TargetSkeleton
				, SourceProfile, TargetProfile, BoneMap, Error))
			{
				return FALSE;
			}
			for (INT32 MapIndex = 0; MapIndex < BoneMap.Num(); MapIndex++)
			{
				if ((BoneMap[MapIndex].SourceBoneName == EString(PE_TEXT("UpperArm_L")))
					&& (BoneMap[MapIndex].TargetBoneName == EString(PE_TEXT("LeftArm"))))
				{
					return TRUE;
				}
			}
			return FALSE;
		}

		BOOL32 CheckRetargetBakeFingerprintContent()
		{
			ESkeleton SourceSkeleton(EString(PE_TEXT("SanityRetargetPrintSource")));
			ESkeleton TargetSkeleton(EString(PE_TEXT("SanityRetargetPrintTarget")));
			EAnimRetarget Definition;
			if (!BuildRetargetRotationRig(SourceSkeleton, TargetSkeleton, Definition))
			{
				return FALSE;
			}
			ESkeletonAnimation SourceAnimation(EString(PE_TEXT("SanityRetargetPrintAnim")));
			ESkeletonAnimationClip SourceClip(EString(PE_TEXT("Walk")));
			SourceClip.Duration = 30.0f;
			SourceClip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve ChildCurve(EString(PE_TEXT("Child")));
			ChildCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
			SourceClip.AnimationCurves.Add(ChildCurve);
			if (!SourceAnimation.AddAnimationClip(SourceClip))
			{
				return FALSE;
			}
			FAnimRetargetBakeOptions Options;
			Options.OutputAssetName = EString(PE_TEXT("SanityRetargetPrintBake"));
			const UINT64 BaseFingerprint = ComputeRetargetBakeFingerprint(Definition
				, SourceSkeleton, TargetSkeleton, SourceAnimation, Options);
			if (BaseFingerprint == 0u)
			{
				return FALSE;
			}
			AddRetargetPoseBone(Definition.SourceRetargetPose, EString(PE_TEXT("Child"))
				, EBoneTransform(Vector3(0.0f, 0.0f, 10.0f)
					, MakeQuaternion(Vector3::YVector(), 0.5f), Vector3::One()));
			const UINT64 PoseFingerprint = ComputeRetargetBakeFingerprint(Definition
				, SourceSkeleton, TargetSkeleton, SourceAnimation, Options);
			Definition.SourceRetargetPose.Reset();
			FAnimRetargetProfileBone ProfileBone;
			ProfileBone.BoneName = EString(PE_TEXT("Child"));
			ProfileBone.Semantic = EString(PE_TEXT("spine"));
			Definition.SourceProfile.Bones.Add(ProfileBone);
			const UINT64 ProfileFingerprint = ComputeRetargetBakeFingerprint(Definition
				, SourceSkeleton, TargetSkeleton, SourceAnimation, Options);
			Definition.SourceProfile.Reset();

			ESkeletonAnimation TargetReferenceAnimation(EString(PE_TEXT("SanityRetargetPrintRefAnim")));
			ESkeletonAnimationClip TargetReferenceClip(EString(PE_TEXT("Base")));
			TargetReferenceClip.Duration = 30.0f;
			TargetReferenceClip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
			RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
			TargetReferenceClip.AnimationCurves.Add(RootCurve);
			if (!TargetReferenceAnimation.AddAnimationClip(TargetReferenceClip))
			{
				return FALSE;
			}
			Definition.TargetReferenceClipName = EString(PE_TEXT("Base"));
			const UINT64 TargetReferenceFingerprint = ComputeRetargetBakeFingerprint(Definition
				, SourceSkeleton, TargetSkeleton, SourceAnimation, Options, &TargetReferenceAnimation);
			TargetReferenceAnimation.GetAnimationClip(TargetReferenceClip.ClipName)->AnimationCurves[0]
				.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(0.0f, 0.0f, 1.0f)));
			const UINT64 ChangedTargetReferenceFingerprint = ComputeRetargetBakeFingerprint(Definition
				, SourceSkeleton, TargetSkeleton, SourceAnimation, Options, &TargetReferenceAnimation);
			return ((PoseFingerprint != BaseFingerprint)
				&& (ProfileFingerprint != BaseFingerprint)
				&& (TargetReferenceFingerprint != BaseFingerprint)
				&& (ChangedTargetReferenceFingerprint != TargetReferenceFingerprint)) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimationRetargetAdditiveMath()
		{
			ESkeleton SourceSkeleton(EString(PE_TEXT("SanityRetargetAddSource")));
			TArray<SHORT> SourceRootChildren;
			SourceRootChildren.Add(1);
			if ((!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, SourceRootChildren))
				|| (!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 10.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeleton TargetSkeleton(EString(PE_TEXT("SanityRetargetAddTarget")));
			TArray<SHORT> TargetRootChildren;
			TargetRootChildren.Add(1);
			if ((!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, TargetRootChildren))
				|| (!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 20.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}

			EAnimRetarget Definition;
			Definition.SourceSkeletonName = SourceSkeleton.GetSkeletonName();
			Definition.TargetSkeletonName = TargetSkeleton.GetSkeletonName();
			Definition.bAdditive = TRUE;
			Definition.SourceReferenceClipName = EString(PE_TEXT("Ref"));
			Definition.TargetReferenceAnimationAssetName = EString(PE_TEXT("BaseAnim"));
			Definition.TargetReferenceClipName = EString(PE_TEXT("Base"));
			AddRetargetMap(Definition, EString(PE_TEXT("Root")), EString(PE_TEXT("Root")));
			AddRetargetMap(Definition, EString(PE_TEXT("Child")), EString(PE_TEXT("Child")));

			TArray<EBoneTransform> SourceReferencePose;
			TArray<EBoneTransform> SourcePose;
			TArray<EBoneTransform> TargetReferencePose;
			FillPoseWithBindPose(SourceSkeleton, SourceReferencePose);
			FillPoseWithBindPose(SourceSkeleton, SourcePose);
			FillPoseWithBindPose(TargetSkeleton, TargetReferencePose);
			SourcePose[0].Position = Vector3(0.0f, 0.0f, 2.0f);
			SourcePose[1].Position = Vector3(0.0f, 0.0f, 12.0f);
			SourcePose[1].Rotation = Quaternion::Normalize(MakeQuaternion(Vector3::YVector(), 1.57079632679f));
			SourcePose[1].Scaling = Vector3(2.0f, 2.0f, 2.0f);

			FAnimRetargeter Retargeter;
			EString Error;
			TArray<EBoneTransform> TargetPose;
			if ((!Retargeter.Build(SourceSkeleton, TargetSkeleton, Definition, Error))
				|| (!Retargeter.RetargetPoseAdditive(SourcePose
					, SourceReferencePose, TargetReferencePose, TargetPose)))
			{
				return FALSE;
			}
			const Quaternion ExpectedRotation = Quaternion::Normalize(
				MakeQuaternion(Vector3::YVector(), 1.57079632679f));
			const FLOAT RotationDot = EMath::Abs((TargetPose[1].Rotation.x * ExpectedRotation.x)
				+ (TargetPose[1].Rotation.y * ExpectedRotation.y)
				+ (TargetPose[1].Rotation.z * ExpectedRotation.z)
				+ (TargetPose[1].Rotation.w * ExpectedRotation.w));
			return ((IsVectorNearlyEqual(TargetPose[0].Position, Vector3(0.0f, 0.0f, 4.0f), 1.0e-3f))
				&& (IsVectorNearlyEqual(TargetPose[1].Position, Vector3(0.0f, 0.0f, 24.0f), 1.0e-3f))
				&& (IsVectorNearlyEqual(TargetPose[1].Scaling, Vector3(2.0f, 2.0f, 2.0f), 1.0e-3f))
				&& (RotationDot >= 0.9999f)) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimationRetargetAutoMap()
		{
			ESkeleton SourceSkeleton(EString(PE_TEXT("SanityRetargetAutoSource")));
			TArray<SHORT> SourceHipsChildren;
			SourceHipsChildren.Add(1);
			TArray<SHORT> SourceArmChildren;
			SourceArmChildren.Add(2);
			if ((!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("mixamorig:Hips")), Vector3::Zero(), -1, SourceHipsChildren))
				|| (!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("mixamorig:LeftArm")), Vector3(0.0f, 0.0f, 10.0f), 0, SourceArmChildren))
				|| (!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("mixamorig:Head")), Vector3(0.0f, 0.0f, 10.0f), 1, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeleton TargetSkeleton(EString(PE_TEXT("SanityRetargetAutoTarget")));
			TArray<SHORT> TargetPelvisChildren;
			TargetPelvisChildren.Add(1);
			TArray<SHORT> TargetArmChildren;
			TargetArmChildren.Add(2);
			if ((!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("pelvis")), Vector3::Zero(), -1, TargetPelvisChildren))
				|| (!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("upperarm_l")), Vector3(0.0f, 0.0f, 10.0f), 0, TargetArmChildren))
				|| (!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("head")), Vector3(0.0f, 0.0f, 10.0f), 1, TArray<SHORT>())))
			{
				return FALSE;
			}
			TArray<FAnimRetargetBoneMapEntry> BoneMap;
			EString Error;
			auto AddProfileBone = [](FAnimRetargetProfile& InProfile, const EString& InBone
				, const EString& InSemantic) -> void
			{
				FAnimRetargetProfileBone ProfileBone;
				ProfileBone.BoneName = InBone;
				ProfileBone.Semantic = InSemantic;
				InProfile.Bones.Add(ProfileBone);
			};
			FAnimRetargetProfile SourceProfile;
			AddProfileBone(SourceProfile, EString(PE_TEXT("mixamorig:Hips")), EString(PE_TEXT("pelvis")));
			AddProfileBone(SourceProfile, EString(PE_TEXT("mixamorig:LeftArm")), EString(PE_TEXT("upperarm_l")));
			AddProfileBone(SourceProfile, EString(PE_TEXT("mixamorig:Head")), EString(PE_TEXT("head")));
			FAnimRetargetProfile TargetProfile;
			AddProfileBone(TargetProfile, EString(PE_TEXT("pelvis")), EString(PE_TEXT("pelvis")));
			AddProfileBone(TargetProfile, EString(PE_TEXT("upperarm_l")), EString(PE_TEXT("upperarm_l")));
			AddProfileBone(TargetProfile, EString(PE_TEXT("head")), EString(PE_TEXT("head")));
			if (!FAnimRetargeter::BuildAutoBoneMap(SourceSkeleton, TargetSkeleton, SourceProfile
				, TargetProfile, BoneMap, Error))
			{
				return FALSE;
			}
			auto HasMap = [&BoneMap](const EString& InSource, const EString& InTarget) -> BOOL32
			{
				for (INT32 MapIndex = 0; MapIndex < BoneMap.Num(); MapIndex++)
				{
					if ((BoneMap[MapIndex].SourceBoneName == InSource)
						&& (BoneMap[MapIndex].TargetBoneName == InTarget))
					{
						return TRUE;
					}
				}
				return FALSE;
			};
			return ((BoneMap.Num() == 3)
				&& (HasMap(EString(PE_TEXT("mixamorig:Hips")), EString(PE_TEXT("pelvis"))) != FALSE)
				&& (HasMap(EString(PE_TEXT("mixamorig:LeftArm")), EString(PE_TEXT("upperarm_l"))) != FALSE)
				&& (HasMap(EString(PE_TEXT("mixamorig:Head")), EString(PE_TEXT("head"))) != FALSE)) ? TRUE : FALSE;
		}

		BOOL32 AddRetargetSanityBone(ESkeleton& InOutSkeleton, const EString& InName
			, const Vector3& InPosition, const Quaternion& InRotation, SHORT InParent)
		{
			EBoneData Bone;
			Bone.Name = InName;
			Bone.DefaultPosition = InPosition;
			Bone.DefaultRotation = Quaternion::Normalize(InRotation);
			Bone.DefaultScaling = Vector3::One();
			Bone.Parent = InParent;
			return InOutSkeleton.AddBoneElement(&Bone);
		}

		BOOL32 ValidateGoblinRetargetSkeletonPair(const ESkeleton& InSourceSkeleton
			, const ESkeleton& InTargetSkeleton, const EAnimRetarget& InDefinition)
		{
			const auto FindIndex = [](const ESkeleton& InSkeleton, const CHAR* InName) -> INT32
			{
				const USHORT* Index = InSkeleton.GetBoneMapping().FindValueAsPtr(EString(InName));
				return (Index ? static_cast<INT32>(*Index) : -1);
			};
			const INT32 SourceArmLIndex = FindIndex(InSourceSkeleton, PE_TEXT("upperarm_l"));
			const INT32 SourceArmRIndex = FindIndex(InSourceSkeleton, PE_TEXT("upperarm_r"));
			const INT32 TargetShoulderLIndex = FindIndex(InTargetSkeleton, PE_TEXT("Shoulder.L"));
			const INT32 TargetFistLIndex = FindIndex(InTargetSkeleton, PE_TEXT("Fist.L"));
			const INT32 TargetShoulderRIndex = FindIndex(InTargetSkeleton, PE_TEXT("Shoulder.R"));
			const INT32 TargetFistRIndex = FindIndex(InTargetSkeleton, PE_TEXT("Fist.R"));
			if ((SourceArmLIndex < 0) || (SourceArmRIndex < 0) || (TargetShoulderLIndex < 0)
				|| (TargetFistLIndex < 0) || (TargetShoulderRIndex < 0) || (TargetFistRIndex < 0))
			{
				return FALSE;
			}
			FAnimRetargeter Retargeter;
			EString Error;
			if (!Retargeter.Build(InSourceSkeleton, InTargetSkeleton, InDefinition, Error))
			{
				return FALSE;
			}
			TArray<EBoneTransform> SourcePose;
			TArray<EBoneTransform> TargetPose;
			FillPoseWithBindPose(InSourceSkeleton, SourcePose);
			if (!Retargeter.RetargetPose(SourcePose, TargetPose))
			{
				return FALSE;
			}
			const Vector3 ShoulderLPos = EAnimPoseMath::GetBoneComponentPosition(
				InTargetSkeleton, TargetPose, TargetShoulderLIndex);
			const Vector3 FistLPos = EAnimPoseMath::GetBoneComponentPosition(
				InTargetSkeleton, TargetPose, TargetFistLIndex);
			const Vector3 ShoulderRPos = EAnimPoseMath::GetBoneComponentPosition(
				InTargetSkeleton, TargetPose, TargetShoulderRIndex);
			const Vector3 FistRPos = EAnimPoseMath::GetBoneComponentPosition(
				InTargetSkeleton, TargetPose, TargetFistRIndex);
			const Vector3 ArmL = FistLPos - ShoulderLPos;
			const Vector3 ArmR = FistRPos - ShoulderRPos;
			const FLOAT ArmLength = EMath::Max(ArmL.Length(), ArmR.Length());
			if (ArmLength <= 1.0e-4f)
			{
				return FALSE;
			}
			if ((ArmL.x <= 0.0f) || (ArmR.x >= 0.0f)
				|| (EMath::Abs(ArmL.y) > (ArmLength * 0.08f))
				|| (EMath::Abs(ArmR.y) > (ArmLength * 0.08f)))
			{
				return FALSE;
			}
			TArray<EBoneTransform> LeftSourcePose = SourcePose;
			LeftSourcePose[SourceArmLIndex].Rotation = Quaternion::Normalize(
				MakeQuaternion(Vector3::ZVector(), 0.7f));
			TArray<EBoneTransform> LeftTargetPose;
			if ((!Retargeter.RetargetPose(LeftSourcePose, LeftTargetPose))
				|| (Vector3::Distance(EAnimPoseMath::GetBoneComponentPosition(InTargetSkeleton
					, LeftTargetPose, TargetFistLIndex), FistLPos) < (ArmLength * 0.05f))
				|| (Vector3::Distance(EAnimPoseMath::GetBoneComponentPosition(InTargetSkeleton
					, LeftTargetPose, TargetFistRIndex), FistRPos) > (ArmLength * 0.01f))
				|| (EAnimPoseMath::GetBoneComponentPosition(InTargetSkeleton
					, LeftTargetPose, TargetFistLIndex).x <= 0.0f))
			{
				return FALSE;
			}
			TArray<EBoneTransform> RightSourcePose = SourcePose;
			RightSourcePose[SourceArmRIndex].Rotation = Quaternion::Normalize(
				MakeQuaternion(Vector3::ZVector(), 0.7f));
			TArray<EBoneTransform> RightTargetPose;
			if ((!Retargeter.RetargetPose(RightSourcePose, RightTargetPose))
				|| (Vector3::Distance(EAnimPoseMath::GetBoneComponentPosition(InTargetSkeleton
					, RightTargetPose, TargetFistRIndex), FistRPos) < (ArmLength * 0.05f))
				|| (Vector3::Distance(EAnimPoseMath::GetBoneComponentPosition(InTargetSkeleton
					, RightTargetPose, TargetFistLIndex), FistLPos) > (ArmLength * 0.01f))
				|| (EAnimPoseMath::GetBoneComponentPosition(InTargetSkeleton
					, RightTargetPose, TargetFistRIndex).x >= 0.0f))
			{
				return FALSE;
			}
			return TRUE;
		}

		BOOL32 CheckGoblinRetargetReferencePoseAndSides()
		{
			EAssetSourceRegistry::Initialize();
			FAssetImportSource ImportSource;
			if (!EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::RETARGET
				, EString(PE_TEXT("MaleMannequin_To_Goblin")), ImportSource))
			{
				return FALSE;
			}
			const EString JsonPath = ImportSource.ImportPath + ImportSource.ImportName
				+ EString(PE_TEXT(".")) + ImportSource.ImportFileType;
			EString JsonText;
			if (!EFileHelper::ReadFileAsString(JsonPath, JsonText))
			{
				return FALSE;
			}
			const Quaternion GoblinPreview = EAssetSourceRegistry::GetPreviewRotation(
				EString(PE_TEXT("Goblin_Male_Skeleton")));
			if (IsQuaternionNearlyEqual(GoblinPreview, Quaternion::Identity(), 1.0e-4f) == FALSE)
			{
				return FALSE;
			}
			EAnimRetargetManager* Manager = EAnimRetargetManager::GetManagerSingleton();
			const EAnimRetargetAsset* LoadedAsset = nullptr;
			if ((!Manager->LoadRetargetAsset(EString(EBaseSettings::ENGINE_RETARGET_PATH)
				, EString(PE_TEXT("MaleMannequin_To_Goblin")), LoadedAsset))
				|| (!LoadedAsset) || (!LoadedAsset->GetStoragedResource()))
			{
				return FALSE;
			}
			const EAnimRetarget* Definition = LoadedAsset->GetStoragedResource();
			if ((Definition->SourceJson != JsonText)
				|| (IsQuaternionNearlyEqual(Definition->ComponentBasis, Quaternion::Identity(), 1.0e-4f) == FALSE)
				|| (Definition->TargetRetargetPose.Bones.Num() != 8))
			{
				return FALSE;
			}

			// A stale cached PAsset must be refreshed when the source JSON changes.
			const EString TempDir = EString(EBaseSettings::ENGINE_RETARGET_PATH)
				+ EString(PE_TEXT("SanityRetargetCache/"));
			const EString TempSourcePath = TempDir + EString(PE_TEXT("StaleSource.json"));
			EString StaleJson = JsonText.Replace(EString(PE_TEXT("[0.0, 0.0, 0.0, 1.0]"))
				, EString(PE_TEXT("[0.70710678, 0.0, 0.0, 0.70710678]")));
			if (StaleJson == JsonText)
			{
				StaleJson += EString(PE_TEXT(" "));
			}
			BOOL32 bStaleReloaded = FALSE;
			if ((EFileHelper::MakeDirectory(TempDir) != FALSE)
				&& (EFileHelper::SaveStringToFile(TempSourcePath, StaleJson) != FALSE)
				&& (Manager->ImportRetarget(EString(PE_TEXT("MaleMannequin_To_Goblin"))
					, TempSourcePath, TempDir) != FALSE))
			{
				const EAnimRetargetAsset* ReloadedAsset = nullptr;
				const EAnimRetarget* ReloadedResource = nullptr;
				if ((Manager->LoadRetargetAsset(TempDir, EString(PE_TEXT("MaleMannequin_To_Goblin"))
					, ReloadedAsset) != FALSE) && ReloadedAsset)
				{
					ReloadedResource = ReloadedAsset->GetStoragedResource();
				}
				bStaleReloaded = ((ReloadedResource)
					&& (ReloadedResource->SourceJson == JsonText)
					&& (IsQuaternionNearlyEqual(ReloadedResource->ComponentBasis
						, Quaternion::Identity(), 1.0e-4f) != FALSE)
					&& (ReloadedResource->TargetRetargetPose.Bones.Num() == 8)) ? TRUE : FALSE;
			}
			EFileHelper::DeleteFile(TempDir + EString(PE_TEXT("MaleMannequin_To_Goblin"))
				+ EString(EEngineSettings::ENGINE_ASSET_NAME_TYPE));
			EFileHelper::DeleteFile(TempSourcePath);
			EFileHelper::DeleteDirectory(TempDir);
			if (bStaleReloaded == FALSE)
			{
				return FALSE;
			}

			// Minimal source skeleton: Mannequin bone names and a T-pose bind reference.
			ESkeleton SourceSkeleton(EString(PE_TEXT("SanityGoblinRetargetSource")));
			BOOL32 bBuilt = TRUE;
			bBuilt &= AddRetargetSanityBone(SourceSkeleton, EString(PE_TEXT("pelvis"))
				, Vector3(0.0f, 1.0f, 0.0f), Quaternion::Identity(), -1);
			bBuilt &= AddRetargetSanityBone(SourceSkeleton, EString(PE_TEXT("neck_01"))
				, Vector3(0.0f, 0.2f, 0.0f), Quaternion::Identity(), 0);
			bBuilt &= AddRetargetSanityBone(SourceSkeleton, EString(PE_TEXT("Head"))
				, Vector3(0.0f, 0.2f, 0.0f), Quaternion::Identity(), 1);
			bBuilt &= AddRetargetSanityBone(SourceSkeleton, EString(PE_TEXT("clavicle_l"))
				, Vector3(0.1f, 0.14f, 0.0f), Quaternion::Identity(), 0);
			bBuilt &= AddRetargetSanityBone(SourceSkeleton, EString(PE_TEXT("upperarm_l"))
				, Vector3(0.22f, 0.0f, 0.0f), Quaternion::Identity(), 3);
			bBuilt &= AddRetargetSanityBone(SourceSkeleton, EString(PE_TEXT("lowerarm_l"))
				, Vector3(0.27f, 0.0f, 0.0f), Quaternion::Identity(), 4);
			bBuilt &= AddRetargetSanityBone(SourceSkeleton, EString(PE_TEXT("hand_l"))
				, Vector3(0.27f, 0.0f, 0.0f), Quaternion::Identity(), 5);
			bBuilt &= AddRetargetSanityBone(SourceSkeleton, EString(PE_TEXT("clavicle_r"))
				, Vector3(-0.1f, 0.14f, 0.0f), Quaternion::Identity(), 0);
			bBuilt &= AddRetargetSanityBone(SourceSkeleton, EString(PE_TEXT("upperarm_r"))
				, Vector3(-0.22f, 0.0f, 0.0f), Quaternion::Identity(), 7);
			bBuilt &= AddRetargetSanityBone(SourceSkeleton, EString(PE_TEXT("lowerarm_r"))
				, Vector3(-0.27f, 0.0f, 0.0f), Quaternion::Identity(), 8);
			bBuilt &= AddRetargetSanityBone(SourceSkeleton, EString(PE_TEXT("hand_r"))
				, Vector3(-0.27f, 0.0f, 0.0f), Quaternion::Identity(), 9);
			bBuilt &= AddRetargetSanityBone(SourceSkeleton, EString(PE_TEXT("thigh_l"))
				, Vector3(0.1f, 0.0f, 0.0f), Quaternion::Identity(), 0);
			bBuilt &= AddRetargetSanityBone(SourceSkeleton, EString(PE_TEXT("calf_l"))
				, Vector3(0.0f, -0.4f, 0.0f), Quaternion::Identity(), 11);
			bBuilt &= AddRetargetSanityBone(SourceSkeleton, EString(PE_TEXT("foot_l"))
				, Vector3(0.0f, -0.4f, 0.0f), Quaternion::Identity(), 12);
			bBuilt &= AddRetargetSanityBone(SourceSkeleton, EString(PE_TEXT("thigh_r"))
				, Vector3(-0.1f, 0.0f, 0.0f), Quaternion::Identity(), 0);
			bBuilt &= AddRetargetSanityBone(SourceSkeleton, EString(PE_TEXT("calf_r"))
				, Vector3(0.0f, -0.4f, 0.0f), Quaternion::Identity(), 14);
			bBuilt &= AddRetargetSanityBone(SourceSkeleton, EString(PE_TEXT("foot_r"))
				, Vector3(0.0f, -0.4f, 0.0f), Quaternion::Identity(), 15);

			// Minimal target skeleton with the Goblin bind A-pose arm transforms.
			ESkeleton TargetSkeleton(EString(PE_TEXT("SanityGoblinRetargetTarget")));
			bBuilt &= AddRetargetSanityBone(TargetSkeleton, EString(PE_TEXT("Hips"))
				, Vector3(0.0f, 1.0f, 0.0f), Quaternion(0.0508f, 0.0f, 0.0f, 0.9987f), -1);
			bBuilt &= AddRetargetSanityBone(TargetSkeleton, EString(PE_TEXT("Abdomen"))
				, Vector3(0.0f, 0.3143f, 0.0f), Quaternion(-0.0746f, 0.0f, 0.0f, 0.9972f), 0);
			bBuilt &= AddRetargetSanityBone(TargetSkeleton, EString(PE_TEXT("Torso"))
				, Vector3(0.0f, 0.2986f, 0.0f), Quaternion(0.0068f, 0.0f, 0.0f, 1.0f), 1);
			bBuilt &= AddRetargetSanityBone(TargetSkeleton, EString(PE_TEXT("Neck"))
				, Vector3(0.0f, 0.4769f, 0.0f), Quaternion(0.0378f, 0.0f, 0.0f, 0.9993f), 2);
			bBuilt &= AddRetargetSanityBone(TargetSkeleton, EString(PE_TEXT("Head"))
				, Vector3(0.0f, 0.2f, 0.0f), Quaternion::Identity(), 3);
			bBuilt &= AddRetargetSanityBone(TargetSkeleton, EString(PE_TEXT("Shoulder.L"))
				, Vector3(0.1434188f, 0.14012396f, -0.01361322f)
				, Quaternion(0.0304f, 0.0137f, -0.4097f, 0.9116f), 2);
			bBuilt &= AddRetargetSanityBone(TargetSkeleton, EString(PE_TEXT("UpperArm.L"))
				, Vector3(0.0f, 0.25953165f, 0.0f)
				, Quaternion(-0.4273f, -0.2305f, 0.7285f, -0.4834f), 5);
			bBuilt &= AddRetargetSanityBone(TargetSkeleton, EString(PE_TEXT("LowerArm.L"))
				, Vector3(0.0f, 0.52827132f, 0.0f)
				, Quaternion(0.038f, -0.2246f, -0.128f, 0.9653f), 6);
			bBuilt &= AddRetargetSanityBone(TargetSkeleton, EString(PE_TEXT("Fist.L"))
				, Vector3(0.0f, 0.42534742f, 0.0f)
				, Quaternion(-0.0118f, -0.1037f, -0.0084f, 0.9945f), 7);
			bBuilt &= AddRetargetSanityBone(TargetSkeleton, EString(PE_TEXT("Shoulder.R"))
				, Vector3(-0.14684451f, 0.13979052f, -0.01349428f)
				, Quaternion(0.0304f, -0.0137f, 0.4097f, 0.9116f), 2);
			bBuilt &= AddRetargetSanityBone(TargetSkeleton, EString(PE_TEXT("UpperArm.R"))
				, Vector3(0.0f, 0.25953186f, 0.0f)
				, Quaternion(0.4273f, -0.2305f, 0.7285f, 0.4834f), 9);
			bBuilt &= AddRetargetSanityBone(TargetSkeleton, EString(PE_TEXT("LowerArm.R"))
				, Vector3(0.0f, 0.52828096f, 0.0f)
				, Quaternion(0.038f, 0.2246f, 0.128f, 0.9653f), 10);
			bBuilt &= AddRetargetSanityBone(TargetSkeleton, EString(PE_TEXT("Fist.R"))
				, Vector3(0.0f, 0.42534724f, 0.0f)
				, Quaternion(-0.0114f, 0.156f, 0.0096f, 0.9876f), 11);
			bBuilt &= AddRetargetSanityBone(TargetSkeleton, EString(PE_TEXT("UpperLeg.L"))
				, Vector3(0.1f, 0.0f, 0.0f), Quaternion::Identity(), 0);
			bBuilt &= AddRetargetSanityBone(TargetSkeleton, EString(PE_TEXT("LowerLeg.L"))
				, Vector3(0.0f, -0.4f, 0.0f), Quaternion::Identity(), 13);
			bBuilt &= AddRetargetSanityBone(TargetSkeleton, EString(PE_TEXT("Foot.L"))
				, Vector3(0.0f, -0.4f, 0.0f), Quaternion::Identity(), 14);
			bBuilt &= AddRetargetSanityBone(TargetSkeleton, EString(PE_TEXT("UpperLeg.R"))
				, Vector3(-0.1f, 0.0f, 0.0f), Quaternion::Identity(), 0);
			bBuilt &= AddRetargetSanityBone(TargetSkeleton, EString(PE_TEXT("LowerLeg.R"))
				, Vector3(0.0f, -0.4f, 0.0f), Quaternion::Identity(), 16);
			bBuilt &= AddRetargetSanityBone(TargetSkeleton, EString(PE_TEXT("Foot.R"))
				, Vector3(0.0f, -0.4f, 0.0f), Quaternion::Identity(), 17);
			if (bBuilt == FALSE)
			{
				return FALSE;
			}

			if (!ValidateGoblinRetargetSkeletonPair(SourceSkeleton, TargetSkeleton, *Definition))
			{
				return FALSE;
			}
			const EString SkeletonPath(EBaseSettings::ENGINE_SKELETON_PATH);
			const EString SourceSkeletonFile = SkeletonPath + EString(PE_TEXT("MaleMannequin_Skeleton"))
				+ EString(EEngineSettings::ENGINE_ASSET_NAME_TYPE);
			const EString TargetSkeletonFile = SkeletonPath + EString(PE_TEXT("Goblin_Male_Skeleton"))
				+ EString(EEngineSettings::ENGINE_ASSET_NAME_TYPE);
			if ((EFileHelper::IsFileExists(SourceSkeletonFile) != FALSE)
				&& (EFileHelper::IsFileExists(TargetSkeletonFile) != FALSE))
			{
				const ESkeletonAsset* RealSourceAsset = nullptr;
				const ESkeletonAsset* RealTargetAsset = nullptr;
				if ((ESkeletonAssetManager::GetManagerSingleton()->LoadSkeletonAsset(SkeletonPath
						, EString(PE_TEXT("MaleMannequin_Skeleton")), RealSourceAsset)
					!= FALSE)
					&& (ESkeletonAssetManager::GetManagerSingleton()->LoadSkeletonAsset(SkeletonPath
						, EString(PE_TEXT("Goblin_Male_Skeleton")), RealTargetAsset) != FALSE)
					&& RealSourceAsset && RealTargetAsset
					&& RealSourceAsset->GetStoragedResource() && RealTargetAsset->GetStoragedResource())
				{
					if (!ValidateGoblinRetargetSkeletonPair(*RealSourceAsset->GetStoragedResource()
						, *RealTargetAsset->GetStoragedResource(), *Definition))
					{
						return FALSE;
					}
				}
			}
			return TRUE;
		}

		BOOL32 CheckAnimationRetargetAssetJson()
		{
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityRetargetAsset\",\"SourceSkeleton\":\"SourceSkeleton\","
				"\"TargetSkeleton\":\"TargetSkeleton\","
				"\"SourceProfile\":{\"Bones\":[{\"Bone\":\"Hips\",\"Semantic\":\"pelvis\"}]},"
				"\"SourceRetargetPose\":{\"Bones\":[{\"Bone\":\"Hips\","
				"\"Position\":[1,2,3],\"Rotation\":[0,0,0,1],\"Scaling\":[1,1,1]}]},"
				"\"Additive\":true,\"SyncReferenceTime\":true,"
				"\"SourceReferenceClip\":\"Ref\","
				"\"TargetReferenceAnimation\":\"BaseAnim\",\"TargetReferenceClip\":\"Base\","
				"\"BoneMap\":[{\"Source\":\"Hips\",\"Target\":\"Pelvis\"}]}"));
			EString Error;
			EAnimRetarget* Retarget = EAnimRetargetManager::GetManagerSingleton()->BuildTransientRetarget(Json, Error);
			if (!Retarget)
			{
				return FALSE;
			}
			const BOOL32 bValid = ((Retarget->SourceSkeletonName == EString(PE_TEXT("SourceSkeleton")))
				&& (Retarget->SourceProfile.Bones.Num() == 1)
				&& (Retarget->SourceRetargetPose.Bones.Num() == 1)
				&& (IsVectorNearlyEqual(Retarget->SourceRetargetPose.Bones[0].Transform.Position
					, Vector3(1.0f, 2.0f, 3.0f), 1.0e-4f))
				&& (Retarget->BoneMap.Num() == 1)
				&& (Retarget->bAdditive != FALSE)
				&& (Retarget->bSyncReferenceTime != FALSE)
				&& (Retarget->SourceReferenceClipName == EString(PE_TEXT("Ref")))
				&& (Retarget->TargetReferenceAnimationAssetName == EString(PE_TEXT("BaseAnim")))
				&& (Retarget->TargetReferenceClipName == EString(PE_TEXT("Base")))
				&& (Retarget->HasCompleteAdditiveSettings() != FALSE)) ? TRUE : FALSE;
			delete Retarget;

			const EString DuplicateJson(PE_TEXT(
				"{\"SourceSkeleton\":\"S\",\"TargetSkeleton\":\"T\",\"BoneMap\":["
				"{\"Source\":\"A\",\"Target\":\"X\"},{\"Source\":\"B\",\"Target\":\"X\"}]}"));
			EAnimRetarget* Duplicate = EAnimRetargetManager::GetManagerSingleton()->BuildTransientRetarget(
				DuplicateJson, Error);
			const BOOL32 bDuplicateRejected = (Duplicate == nullptr) ? TRUE : FALSE;
			delete Duplicate;
			return ((bValid != FALSE) && (bDuplicateRejected != FALSE)) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimationRetargetBake()
		{
			ESkeleton SourceSkeleton(EString(PE_TEXT("SanityRetargetBakeSource")));
			TArray<SHORT> SourceRootChildren;
			SourceRootChildren.Add(1);
			if ((!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, SourceRootChildren))
				|| (!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 10.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeleton TargetSkeleton(EString(PE_TEXT("SanityRetargetBakeTarget")));
			TArray<SHORT> TargetRootChildren;
			TargetRootChildren.Add(1);
			if ((!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, TargetRootChildren))
				|| (!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 20.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}

			ESkeletonAnimation SourceAnimation(EString(PE_TEXT("SanityRetargetBakeAnimation")));
			ESkeletonAnimationClip SourceClip(EString(PE_TEXT("Walk")));
			SourceClip.Duration = 30.0f;
			SourceClip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
			RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
			RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(0.0f, 0.0f, 10.0f)));
			SourceClip.AnimationCurves.Add(RootCurve);
			EBoneAnimationCurve ChildCurve(EString(PE_TEXT("Child")));
			ChildCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
			SourceClip.AnimationCurves.Add(ChildCurve);
			EFloatAnimationCurve FloatCurve(EString(PE_TEXT("Speed")));
			FloatCurve.Keys.Add(EFloatAnimationCurve::TKey(0.0f, 0.0f));
			FloatCurve.Keys.Add(EFloatAnimationCurve::TKey(30.0f, 1.0f));
			SourceClip.FloatCurves.Add(FloatCurve);
			SourceClip.Tags.Add(EString(PE_TEXT("Locomotion")));
			if (!SourceAnimation.AddAnimationClip(SourceClip))
			{
				return FALSE;
			}

			EAnimRetarget Definition;
			Definition.SourceSkeletonName = SourceSkeleton.GetSkeletonName();
			Definition.TargetSkeletonName = TargetSkeleton.GetSkeletonName();
			AddRetargetMap(Definition, EString(PE_TEXT("Root")), EString(PE_TEXT("Root")));
			AddRetargetMap(Definition, EString(PE_TEXT("Child")), EString(PE_TEXT("Child")));

			FAnimRetargetBakeOptions Options;
			Options.OutputAssetName = EString(PE_TEXT("SanityRetargetBaked"));
			Options.SampleRate = 60.0f;
			Options.bReduceKeys = FALSE;
			Options.bCopyNotifies = TRUE;
			Options.bCopyFloatCurves = TRUE;
			Options.bCopyTags = TRUE;
			Options.bOverwrite = TRUE;
			FAnimRetargetBakeResult Result;
			EString Error;
			FAnimRetargetBaker Baker;
			if (!Baker.BakeAndSave(SourceSkeleton, TargetSkeleton, Definition, SourceAnimation
				, Options, Result, Error))
			{
				return FALSE;
			}
			const UINT64 Fingerprint = ComputeRetargetBakeFingerprint(Definition, SourceSkeleton
				, TargetSkeleton, SourceAnimation, Options);
			const UINT64 FingerprintAgain = ComputeRetargetBakeFingerprint(Definition, SourceSkeleton
				, TargetSkeleton, SourceAnimation, Options);
			FAnimRetargetBakeOptions ChangedOptions = Options;
			ChangedOptions.SampleRate = 15.0f;
			const UINT64 ChangedOptionsFingerprint = ComputeRetargetBakeFingerprint(Definition
				, SourceSkeleton, TargetSkeleton, SourceAnimation, ChangedOptions);
			const Quaternion OriginalBasis = Definition.ComponentBasis;
			Definition.ComponentBasis = MakeQuaternion(Vector3::XVector()
				, EMath::DegreesToRadians(30.0f));
			const UINT64 ChangedBasisFingerprint = ComputeRetargetBakeFingerprint(Definition
				, SourceSkeleton, TargetSkeleton, SourceAnimation, Options);
			Definition.ComponentBasis = OriginalBasis;
			const EString StampPath = EString(EBaseSettings::ENGINE_ANIMATION_PATH)
				+ Options.OutputAssetName + EString(PE_TEXT(".bakehash"));
			CHAR ExpectedStamp[32] = {};
			snprintf(ExpectedStamp, sizeof(ExpectedStamp), "%016llx"
				, static_cast<unsigned long long>(Result.Fingerprint));
			EString StampText;
			const BOOL32 bFingerprintValid = ((Fingerprint != 0u)
				&& (Result.Fingerprint == Fingerprint)
				&& (FingerprintAgain == Fingerprint)
				&& (ChangedOptionsFingerprint != Fingerprint)
				&& (ChangedBasisFingerprint != Fingerprint)
				&& (EFileHelper::ReadFileAsString(StampPath, StampText) != FALSE)
				&& (StampText.Left(16u) == EString(ExpectedStamp))) ? TRUE : FALSE;
			const ESkeletonAnimation* Baked = (Result.Asset ? Result.Asset->GetStoragedResource() : nullptr);
			if ((!Baked) || (Baked->GetAnimationClipNum() != 1))
			{
				return FALSE;
			}
			const ESkeletonAnimationClip* BakedClip = Baked->GetAnimationClip(0);
			if ((!BakedClip) || (BakedClip->AnimationCurves.Num() != 2)
				|| (BakedClip->FloatCurves.Num() != 1)
				|| (BakedClip->Tags.Num() != 1)
				|| (Baked->GetSkeletonName() != TargetSkeleton.GetSkeletonName())
				|| (EMath::Abs(BakedClip->Duration - 60.0f) > 1.0e-3f)
				|| (EMath::Abs(BakedClip->TicksPerSecond - 60.0f) > 1.0e-3f)
				|| (BakedClip->FloatCurves[0].Keys.Num() != 2)
				|| (EMath::Abs(BakedClip->FloatCurves[0].Keys[1].Time - 60.0f) > 1.0e-3f))
			{
				EFileHelper::DeleteFile(EString(EBaseSettings::ENGINE_ANIMATION_PATH)
					+ Options.OutputAssetName + EString(EEngineSettings::ENGINE_ASSET_NAME_TYPE));
				return FALSE;
			}
			const EBoneAnimationCurve* BakedRootCurve = nullptr;
			for (INT32 CurveIndex = 0; CurveIndex < BakedClip->AnimationCurves.Num(); CurveIndex++)
			{
				if (BakedClip->AnimationCurves[CurveIndex].BoneName == EString(PE_TEXT("Root")))
				{
					BakedRootCurve = &BakedClip->AnimationCurves[CurveIndex];
					break;
				}
			}
			const BOOL32 bRootMoved = ((BakedRootCurve)
				&& (BakedRootCurve->PositionKeys.Num() > 0)
				&& (IsVectorNearlyEqual(BakedRootCurve->PositionKeys[BakedRootCurve->PositionKeys.Num() - 1].Value
					, Vector3(0.0f, 0.0f, 20.0f), 1.0e-2f))) ? TRUE : FALSE;
			EFileHelper::DeleteFile(EString(EBaseSettings::ENGINE_ANIMATION_PATH)
				+ Options.OutputAssetName + EString(EEngineSettings::ENGINE_ASSET_NAME_TYPE));
			EFileHelper::DeleteFile(StampPath);
			return ((bRootMoved != FALSE) && (bFingerprintValid != FALSE)
				&& (Result.ClipCount == 1) && (Result.KeyCount > 0)) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimationGraphRetargetNode()
		{
			ESkeleton SourceSkeleton(EString(PE_TEXT("SanityRetargetNodeSource")));
			TArray<SHORT> SourceRootChildren;
			SourceRootChildren.Add(1);
			if ((!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, SourceRootChildren))
				|| (!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 10.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeleton TargetSkeleton(EString(PE_TEXT("SanityRetargetNodeTarget")));
			TArray<SHORT> TargetRootChildren;
			TargetRootChildren.Add(1);
			if ((!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, TargetRootChildren))
				|| (!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 20.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}

			ESkeletonAnimation SourceAnimation(EString(PE_TEXT("SanityRetargetNodeAnimation")));
			ESkeletonAnimationClip SourceClip(EString(PE_TEXT("Walk")));
			SourceClip.Duration = 30.0f;
			SourceClip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
			RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
			RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(0.0f, 0.0f, 10.0f)));
			SourceClip.AnimationCurves.Add(RootCurve);
			EBoneAnimationCurve ChildCurve(EString(PE_TEXT("Child")));
			ChildCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
			SourceClip.AnimationCurves.Add(ChildCurve);
			SetTestRootMotionProfile(SourceClip, EString(PE_TEXT("Root")));
			if (!SourceAnimation.AddAnimationClip(SourceClip))
			{
				return FALSE;
			}

			EAnimRetarget Definition;
			Definition.SourceSkeletonName = SourceSkeleton.GetSkeletonName();
			Definition.TargetSkeletonName = TargetSkeleton.GetSkeletonName();
			AddRetargetMap(Definition, EString(PE_TEXT("Root")), EString(PE_TEXT("Root")));
			AddRetargetMap(Definition, EString(PE_TEXT("Child")), EString(PE_TEXT("Child")));

			EAnimGraphNode AuthoredNode;
			AuthoredNode.Name = EString(PE_TEXT("Retarget"));
			AuthoredNode.Type = EAnimGraphNodeType::Retarget;
			AuthoredNode.ClipName = EString(PE_TEXT("Walk"));
			AuthoredNode.SourceAnimationAssetName = EString(PE_TEXT("SanityRetargetNodeAnimation"));
			AuthoredNode.RetargetAssetName = EString(PE_TEXT("SanityRetargetNodeAsset"));
			AuthoredNode.LoopMode = ANIMATION_LOOP_CLAMP;
			AuthoredNode.PlayRate = 1.0f;

			FAnimNode_GraphRetarget Node;
			EString Error;
			if (!Node.Configure(AuthoredNode, &SourceSkeleton, &TargetSkeleton, &SourceAnimation
				, &Definition, Error))
			{
				return FALSE;
			}
			FAnimUpdateContext UpdateContext;
			UpdateContext.DeltaSeconds = 1.0f;
			Node.Update(UpdateContext);
			FAnimEvaluateContext EvaluateContext;
			EvaluateContext.bRootMotionEnabled = FALSE;
			FAnimPose Pose;
			Node.Evaluate(EvaluateContext, Pose);
			TArray<const EAnimationClipPlayer*> NotifyPlayers;
			Node.GetNotifyPlayers(NotifyPlayers);
			if ((Pose.LocalTransforms.Num() != 2)
				|| (!IsVectorNearlyEqual(Pose.LocalTransforms[0].Position, Vector3(0.0f, 0.0f, 20.0f), 1.0e-2f))
				|| (!IsVectorNearlyEqual(Pose.LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 20.0f), 1.0e-2f))
				|| (Pose.RootMotion.bHasDelta != FALSE)
				|| (NotifyPlayers.Num() != 1))
			{
				return FALSE;
			}
			FAnimEvaluateContext RootMotionContext;
			RootMotionContext.bRootMotionEnabled = TRUE;
			FAnimPose RootMotionPose;
			Node.Evaluate(RootMotionContext, RootMotionPose);
			if ((RootMotionPose.LocalTransforms.Num() != 2)
				|| (!IsVectorNearlyEqual(RootMotionPose.LocalTransforms[0].Position, Vector3::Zero(), 1.0e-2f))
				|| (RootMotionPose.RootMotion.bHasDelta == FALSE)
				|| (!IsVectorNearlyEqual(RootMotionPose.RootMotion.DeltaPosition
					, Vector3(0.0f, 0.0f, 20.0f), 0.5f)))
			{
				PE_LOG_ERROR(EString(PE_TEXT("Retarget node root motion: dx="))
					+ EString::FromFloat(RootMotionPose.RootMotion.DeltaPosition.x)
					+ EString(PE_TEXT(" dy=")) + EString::FromFloat(RootMotionPose.RootMotion.DeltaPosition.y)
					+ EString(PE_TEXT(" dz=")) + EString::FromFloat(RootMotionPose.RootMotion.DeltaPosition.z));
				return FALSE;
			}

			EAnimRetarget AdditiveDefinition;
			AdditiveDefinition.SourceSkeletonName = Definition.SourceSkeletonName;
			AdditiveDefinition.TargetSkeletonName = Definition.TargetSkeletonName;
			AddRetargetMap(AdditiveDefinition, EString(PE_TEXT("Root")), EString(PE_TEXT("Root")));
			AddRetargetMap(AdditiveDefinition, EString(PE_TEXT("Child")), EString(PE_TEXT("Child")));
			AdditiveDefinition.bAdditive = TRUE;
			AdditiveDefinition.SourceReferenceClipName = EString(PE_TEXT("Reference"));
			AdditiveDefinition.TargetReferenceAnimationAssetName = EString(PE_TEXT("Base"));
			AdditiveDefinition.TargetReferenceClipName = EString(PE_TEXT("Base"));
			FAnimNode_GraphRetarget AdditiveNode;
			if (AdditiveNode.Configure(AuthoredNode, &SourceSkeleton, &TargetSkeleton, &SourceAnimation
				, &AdditiveDefinition, Error))
			{
				return FALSE;
			}

			const EString GraphJson(PE_TEXT(
				"{\"Name\":\"SanityRetargetNodeGraph\",\"Parameters\":[],\"Nodes\":["
				"{\"Name\":\"Ret\",\"Type\":\"Retarget\",\"Retarget\":\"SanityRetargetNodeAsset\","
				"\"SourceAnimation\":\"SanityRetargetNodeAnimation\",\"Clip\":\"Walk\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Ret\"]}],"
				"\"Output\":\"Output\"}"));
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(GraphJson, Error);
			if (!Graph)
			{
				return FALSE;
			}
			FAnimGraphCompilePlan Plan;
			const BOOL32 bPlan = FAnimGraphCompilePlanBuilder::Build(Graph, Plan, Error);
			BOOL32 bHasRetargetKind = FALSE;
			for (INT32 PlanIndex = 0; bPlan && (PlanIndex < Plan.Nodes.Num()); PlanIndex++)
			{
				if (Plan.Nodes[PlanIndex].Kind == EAnimGraphCompileNodeKind::Retarget)
				{
					bHasRetargetKind = TRUE;
					break;
				}
			}
			delete Graph;
			return ((bPlan != FALSE) && (bHasRetargetKind != FALSE)) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimationRetargetPreviewOverride()
		{
			// Mirrors the Retarget Editor preview: a transient Retarget graph whose source
			// skeleton, source animation and RetargetAsset are only reachable through the
			// runtime override tables. No asset is registered, so the build would fail without
			// the overrides.
			ESkeleton SourceSkeleton(EString(PE_TEXT("SanityRetargetPreviewSource")));
			TArray<SHORT> SourceRootChildren;
			SourceRootChildren.Add(1);
			if ((!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, SourceRootChildren))
				|| (!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 10.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeleton TargetSkeleton(EString(PE_TEXT("SanityRetargetPreviewTarget")));
			TArray<SHORT> TargetRootChildren;
			TargetRootChildren.Add(1);
			if ((!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, TargetRootChildren))
				|| (!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 20.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}

			ESkeletonAnimation SourceAnimation(EString(PE_TEXT("SanityRetargetPreviewAnimation")));
			ESkeletonAnimationClip SourceClip(EString(PE_TEXT("Walk")));
			SourceClip.Duration = 30.0f;
			SourceClip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
			RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
			RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(0.0f, 0.0f, 10.0f)));
			SourceClip.AnimationCurves.Add(RootCurve);
			EBoneAnimationCurve ChildCurve(EString(PE_TEXT("Child")));
			ChildCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
			SourceClip.AnimationCurves.Add(ChildCurve);
			if (!SourceAnimation.AddAnimationClip(SourceClip))
			{
				return FALSE;
			}

			EAnimRetarget Definition;
			Definition.SourceSkeletonName = SourceSkeleton.GetSkeletonName();
			Definition.TargetSkeletonName = TargetSkeleton.GetSkeletonName();
			AddRetargetMap(Definition, EString(PE_TEXT("Root")), EString(PE_TEXT("Root")));
			AddRetargetMap(Definition, EString(PE_TEXT("Child")), EString(PE_TEXT("Child")));

			EString Error;
			const EString GraphJson(PE_TEXT(
				"{\"Name\":\"SanityRetargetPreviewGraph\",\"Skeleton\":\"SanityRetargetPreviewTarget\","
				"\"Parameters\":[],\"Nodes\":["
				"{\"Name\":\"Ret\",\"Type\":\"Retarget\",\"Retarget\":\"SanityRetargetPreviewAsset\","
				"\"SourceSkeleton\":\"SanityRetargetPreviewSource\","
				"\"SourceAnimation\":\"SanityRetargetPreviewAnimation\",\"Clip\":\"Walk\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Ret\"]}],"
				"\"Output\":\"Output\"}"));
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(GraphJson, Error);
			if (!Graph)
			{
				return FALSE;
			}
			FAnimGraphRuntime Runtime;
			Runtime.SetSkeletonOverride(SourceSkeleton.GetSkeletonName(), &SourceSkeleton);
			Runtime.SetRetargetAssetOverride(EString(PE_TEXT("SanityRetargetPreviewAsset")), &Definition);
			Runtime.SetAnimationAssetOverride(EString(PE_TEXT("SanityRetargetPreviewAnimation")), &SourceAnimation);
			FAnimParameterBlock Parameters;
			Parameters.Initialize(Graph->Parameters);
			FBoneContainer Container;
			Container.Initialize(&TargetSkeleton);
			ESkeletonBinding EmptyBinding;
			BOOL32 bResult = Runtime.Build(Graph, &TargetSkeleton, EmptyBinding, Parameters, Error
				, &Container, nullptr, nullptr, nullptr);
			if (bResult != FALSE)
			{
				Runtime.SetPositionSeconds(0.0f);
				const FAnimPose* StartPose = Runtime.Evaluate(&Container);
				bResult = ((StartPose) && (StartPose->GetBoneNum() == 2)
					&& (IsVectorNearlyEqual(StartPose->LocalTransforms[0].Position
						, Vector3::Zero(), 1.0e-2f))) ? TRUE : FALSE;
				Runtime.SetPositionSeconds(0.5f);
				const FAnimPose* MidPose = Runtime.Evaluate(&Container);
				bResult = ((bResult != FALSE) && (MidPose) && (MidPose->GetBoneNum() == 2)
					&& (IsVectorNearlyEqual(MidPose->LocalTransforms[0].Position
						, Vector3(0.0f, 0.0f, 10.0f), 5.0e-1f))) ? TRUE : FALSE;
				Runtime.ClearOverrides();
				Runtime.Clear();
			}
			delete Graph;
			return bResult;
		}


		BOOL32 CheckAnimationGraphRetargetPoseNode()
		{
			ESkeleton SourceSkeleton(EString(PE_TEXT("SanityRetargetPoseSource")));
			TArray<SHORT> SourceRootChildren;
			SourceRootChildren.Add(1);
			if ((!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, SourceRootChildren))
				|| (!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 10.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeleton TargetSkeleton(EString(PE_TEXT("SanityRetargetPoseTarget")));
			TArray<SHORT> TargetRootChildren;
			TargetRootChildren.Add(1);
			if ((!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, TargetRootChildren))
				|| (!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 20.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}

			EAnimRetarget Definition;
			Definition.SourceSkeletonName = SourceSkeleton.GetSkeletonName();
			Definition.TargetSkeletonName = TargetSkeleton.GetSkeletonName();
			AddRetargetMap(Definition, EString(PE_TEXT("Root")), EString(PE_TEXT("Root")));
			AddRetargetMap(Definition, EString(PE_TEXT("Child")), EString(PE_TEXT("Child")));

			FAnimPose SourcePose;
			SourcePose.ResetToDefault(SourceSkeleton);
			SourcePose.LocalTransforms[0].Position = Vector3(0.0f, 0.0f, 10.0f);
			SourcePose.LocalTransforms[1].Position = Vector3(0.0f, 0.0f, 10.0f);

			FAnimGraphExternalContext Context;
			Context.RetargetSourcePose.Skeleton = &SourceSkeleton;
			Context.RetargetSourcePose.LocalTransforms = &SourcePose.LocalTransforms;
			Context.RetargetSourcePose.Curves = &SourcePose.Curves;
			Context.RetargetSourcePose.Version = 1u;

			EAnimGraphNode AuthoredNode;
			AuthoredNode.Name = EString(PE_TEXT("RetargetPose"));
			AuthoredNode.Type = EAnimGraphNodeType::RetargetPose;
			AuthoredNode.RetargetAssetName = EString(PE_TEXT("SanityRetargetPoseNodeAsset"));
			AuthoredNode.SourceSkeletonName = SourceSkeleton.GetSkeletonName();

			EString Error;
			FAnimNode_GraphRetarget Node;
			if (!Node.ConfigurePoseInput(AuthoredNode, &SourceSkeleton, &TargetSkeleton
				, &Definition, &Context, Error))
			{
				return FALSE;
			}
			FAnimUpdateContext UpdateContext;
			UpdateContext.DeltaSeconds = 0.1f;
			FAnimEvaluateContext EvaluateContext;
			FAnimPose Pose;
			Node.Update(UpdateContext);
			Node.Evaluate(EvaluateContext, Pose);
			BOOL32 bResult = ((Pose.GetBoneNum() == 2)
				&& (IsVectorNearlyEqual(Pose.LocalTransforms[0].Position, Vector3(0.0f, 0.0f, 20.0f), 1.0e-2f))
				&& (IsVectorNearlyEqual(Pose.LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 20.0f), 1.0e-2f))) ? TRUE : FALSE;

			// The version is the cache key: editing the buffer without bumping it must not
			// change the solved pose.
			SourcePose.LocalTransforms[0].Position = Vector3(0.0f, 0.0f, 5.0f);
			Node.Update(UpdateContext);
			Node.Evaluate(EvaluateContext, Pose);
			bResult = ((bResult != FALSE)
				&& (IsVectorNearlyEqual(Pose.LocalTransforms[0].Position, Vector3(0.0f, 0.0f, 20.0f), 1.0e-2f))) ? TRUE : FALSE;
			Context.RetargetSourcePose.Version = 2u;
			Node.Update(UpdateContext);
			Node.Evaluate(EvaluateContext, Pose);
			bResult = ((bResult != FALSE)
				&& (IsVectorNearlyEqual(Pose.LocalTransforms[0].Position, Vector3(0.0f, 0.0f, 10.0f), 1.0e-2f))) ? TRUE : FALSE;

			// A pose from another skeleton is rejected and the node falls back to the target bind.
			Context.RetargetSourcePose.Skeleton = &TargetSkeleton;
			Context.RetargetSourcePose.Version = 3u;
			Node.Update(UpdateContext);
			Node.Evaluate(EvaluateContext, Pose);
			bResult = ((bResult != FALSE)
				&& (IsVectorNearlyEqual(Pose.LocalTransforms[0].Position, Vector3::Zero(), 1.0e-3f))
				&& (IsVectorNearlyEqual(Pose.LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 20.0f), 1.0e-2f))) ? TRUE : FALSE;

			EAnimRetarget AdditiveDefinition;
			AdditiveDefinition.SourceSkeletonName = Definition.SourceSkeletonName;
			AdditiveDefinition.TargetSkeletonName = Definition.TargetSkeletonName;
			AddRetargetMap(AdditiveDefinition, EString(PE_TEXT("Root")), EString(PE_TEXT("Root")));
			AddRetargetMap(AdditiveDefinition, EString(PE_TEXT("Child")), EString(PE_TEXT("Child")));
			AdditiveDefinition.bAdditive = TRUE;
			FAnimNode_GraphRetarget AdditiveNode;
			if ((bResult != FALSE) && (AdditiveNode.ConfigurePoseInput(AuthoredNode, &SourceSkeleton
				, &TargetSkeleton, &AdditiveDefinition, &Context, Error) != FALSE))
			{
				bResult = FALSE;
			}

			const EString GraphJson(PE_TEXT(
				"{\"Name\":\"SanityRetargetPoseGraph\",\"Parameters\":[],\"Nodes\":["
				"{\"Name\":\"Ret\",\"Type\":\"RetargetPose\",\"Retarget\":\"SanityRetargetPoseNodeAsset\","
				"\"SourceSkeleton\":\"SanityRetargetPoseSource\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Ret\"]}],"
				"\"Output\":\"Output\"}"));
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(GraphJson, Error);
			if ((!Graph) || (bResult == FALSE))
			{
				delete Graph;
				return FALSE;
			}
			FAnimGraphCompilePlan Plan;
			const BOOL32 bPlan = FAnimGraphCompilePlanBuilder::Build(Graph, Plan, Error);
			BOOL32 bHasRetargetPoseKind = FALSE;
			for (INT32 PlanIndex = 0; bPlan && (PlanIndex < Plan.Nodes.Num()); PlanIndex++)
			{
				if (Plan.Nodes[PlanIndex].Kind == EAnimGraphCompileNodeKind::RetargetPose)
				{
					bHasRetargetPoseKind = TRUE;
					break;
				}
			}
			bResult = ((bResult != FALSE) && (bPlan != FALSE) && (bHasRetargetPoseKind != FALSE)) ? TRUE : FALSE;

			SourcePose.LocalTransforms[0].Position = Vector3(0.0f, 0.0f, 10.0f);
			Context.RetargetSourcePose.Skeleton = &SourceSkeleton;
			Context.RetargetSourcePose.Version = 4u;
			FAnimGraphRuntime Runtime;
			Runtime.SetSkeletonOverride(SourceSkeleton.GetSkeletonName(), &SourceSkeleton);
			Runtime.SetRetargetAssetOverride(AuthoredNode.RetargetAssetName, &Definition);
			FAnimParameterBlock Parameters;
			Parameters.Initialize(Graph->Parameters);
			FBoneContainer Container;
			Container.Initialize(&TargetSkeleton);
			ESkeletonBinding EmptyBinding;
			BOOL32 bBuilt = Runtime.Build(Graph, &TargetSkeleton, EmptyBinding, Parameters, Error
				, &Container, nullptr, nullptr, &Context);
			if (bBuilt != FALSE)
			{
				Runtime.Update(0.1f);
				const FAnimPose* GraphPose = Runtime.Evaluate(&Container);
				bBuilt = ((GraphPose) && (GraphPose->GetBoneNum() == 2)
					&& (IsVectorNearlyEqual(GraphPose->LocalTransforms[0].Position
						, Vector3(0.0f, 0.0f, 20.0f), 1.0e-2f))) ? TRUE : FALSE;
				Runtime.Clear();
			}
			bResult = ((bResult != FALSE) && (bBuilt != FALSE)) ? TRUE : FALSE;
			delete Graph;

			const EString MissingJson(PE_TEXT(
				"{\"Name\":\"SanityRetargetPoseMissing\",\"Parameters\":[],\"Nodes\":["
				"{\"Name\":\"Ret\",\"Type\":\"RetargetPose\",\"Retarget\":\"MissingRetargetPoseAsset\","
				"\"SourceSkeleton\":\"MissingRetargetPoseSource\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Ret\"]}],"
				"\"Output\":\"Output\"}"));
			EAnimGraph* MissingGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(
				MissingJson, Error);
			if ((!MissingGraph) || (bResult == FALSE))
			{
				delete MissingGraph;
				return FALSE;
			}
			TArray<FAnimGraphDependencyIssue> Issues;
			const BOOL32 bDependenciesValid = EAnimGraphManager::GetManagerSingleton()->ValidateGraphDependencies(
				MissingGraph, Issues);
			BOOL32 bFoundRetargetIssue = FALSE;
			BOOL32 bFoundSkeletonIssue = FALSE;
			for (INT32 IssueIndex = 0; IssueIndex < Issues.Num(); IssueIndex++)
			{
				bFoundRetargetIssue = ((Issues[IssueIndex].AssetName
					== EString(PE_TEXT("MissingRetargetPoseAsset"))) ? TRUE : bFoundRetargetIssue);
				bFoundSkeletonIssue = ((Issues[IssueIndex].AssetName
					== EString(PE_TEXT("MissingRetargetPoseSource"))) ? TRUE : bFoundSkeletonIssue);
			}
			delete MissingGraph;
			return ((bResult != FALSE) && (bDependenciesValid == FALSE)
				&& (bFoundRetargetIssue != FALSE) && (bFoundSkeletonIssue != FALSE)) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimationRetargetAdditiveBake()
		{
			ESkeleton SourceSkeleton(EString(PE_TEXT("SanityRetargetAddBakeSource")));
			TArray<SHORT> SourceRootChildren;
			SourceRootChildren.Add(1);
			if ((!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, SourceRootChildren))
				|| (!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 10.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeleton TargetSkeleton(EString(PE_TEXT("SanityRetargetAddBakeTarget")));
			TArray<SHORT> TargetRootChildren;
			TargetRootChildren.Add(1);
			if ((!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, TargetRootChildren))
				|| (!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 20.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}

			auto AddClip = [](ESkeletonAnimation& InAnimation, const EString& InName
				, FLOAT InRootZ, FLOAT InChildZ) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, InRootZ)));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(0.0f, 0.0f, InRootZ)));
				Clip.AnimationCurves.Add(RootCurve);
				EBoneAnimationCurve ChildCurve(EString(PE_TEXT("Child")));
				ChildCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, InChildZ)));
				ChildCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(0.0f, 0.0f, InChildZ)));
				Clip.AnimationCurves.Add(ChildCurve);
				return InAnimation.AddAnimationClip(Clip);
			};

			ESkeletonAnimation SourceAnimation(EString(PE_TEXT("SanityRetargetAddBakeAnim")));
			if ((!AddClip(SourceAnimation, EString(PE_TEXT("Ref")), 0.0f, 10.0f))
				|| (!AddClip(SourceAnimation, EString(PE_TEXT("Add")), 2.0f, 12.0f)))
			{
				return FALSE;
			}
			ESkeletonAnimation TargetReferenceAnimation(EString(PE_TEXT("SanityRetargetAddBakeBase")));
			if (!AddClip(TargetReferenceAnimation, EString(PE_TEXT("Base")), 0.0f, 20.0f))
			{
				return FALSE;
			}
			ESkeletonAnimation OtherBaseAnimation(EString(PE_TEXT("SanityRetargetAddBakeOther")));
			if (!AddClip(OtherBaseAnimation, EString(PE_TEXT("Other")), 10.0f, 30.0f))
			{
				return FALSE;
			}

			EAnimRetarget Definition;
			Definition.SourceSkeletonName = SourceSkeleton.GetSkeletonName();
			Definition.TargetSkeletonName = TargetSkeleton.GetSkeletonName();
			Definition.bAdditive = TRUE;
			Definition.SourceReferenceClipName = EString(PE_TEXT("Ref"));
			Definition.TargetReferenceAnimationAssetName = EString(PE_TEXT("SanityRetargetAddBakeBase"));
			Definition.TargetReferenceClipName = EString(PE_TEXT("Base"));
			AddRetargetMap(Definition, EString(PE_TEXT("Root")), EString(PE_TEXT("Root")));
			AddRetargetMap(Definition, EString(PE_TEXT("Child")), EString(PE_TEXT("Child")));

			FAnimRetargetBakeOptions Options;
			Options.OutputAssetName = EString(PE_TEXT("SanityRetargetAdditiveBaked"));
			Options.ClipNames.Add(EString(PE_TEXT("Add")));
			Options.SampleRate = 30.0f;
			Options.bReduceKeys = FALSE;
			Options.bCopyNotifies = TRUE;
			Options.bCopyFloatCurves = TRUE;
			Options.bCopyTags = TRUE;
			Options.bOverwrite = TRUE;
			FAnimRetargetBakeResult Result;
			ESkeletonAnimation* BakedResource = nullptr;
			EString Error;
			FAnimRetargetBaker Baker;
			if (!Baker.BakeResource(SourceSkeleton, TargetSkeleton, Definition, SourceAnimation
				, Options, BakedResource, Result, Error, &TargetReferenceAnimation))
			{
				return FALSE;
			}
			if ((!BakedResource) || (BakedResource->GetAnimationClipNum() != 2)
				|| (Result.ReferenceClipCount != 1) || (Result.ReferenceClipName.Length() <= 0u))
			{
				delete BakedResource;
				return FALSE;
			}
			const ESkeletonAnimationClip* BakedMain = BakedResource->GetAnimationClip(EString(PE_TEXT("Add")));
			const ESkeletonAnimationClip* BakedBase = BakedResource->GetAnimationClip(Result.ReferenceClipName);
			if ((!BakedMain) || (!BakedBase) || (BakedMain->AnimationCurves.Num() != 2))
			{
				delete BakedResource;
				return FALSE;
			}
			for (INT32 TagIndex = 0; TagIndex < BakedBase->Tags.Num(); TagIndex++)
			{
				if (BakedBase->Tags[TagIndex] == EString(RetargetSyncReferenceTimeClipTag))
				{
					delete BakedResource;
					return FALSE;
				}
			}
			const EBoneAnimationCurve* MainRoot = nullptr;
			const EBoneAnimationCurve* MainChild = nullptr;
			for (INT32 CurveIndex = 0; CurveIndex < BakedMain->AnimationCurves.Num(); CurveIndex++)
			{
				if (BakedMain->AnimationCurves[CurveIndex].BoneName == EString(PE_TEXT("Root")))
				{
					MainRoot = &BakedMain->AnimationCurves[CurveIndex];
				}
				else if (BakedMain->AnimationCurves[CurveIndex].BoneName == EString(PE_TEXT("Child")))
				{
					MainChild = &BakedMain->AnimationCurves[CurveIndex];
				}
			}
			if ((!MainRoot) || (!MainChild) || (MainRoot->PositionKeys.Num() <= 0)
				|| (!IsVectorNearlyEqual(MainRoot->PositionKeys[0].Value, Vector3(0.0f, 0.0f, 4.0f), 1.0e-3f))
				|| (!IsVectorNearlyEqual(MainChild->PositionKeys[0].Value, Vector3(0.0f, 0.0f, 24.0f), 1.0e-3f)))
			{
				delete BakedResource;
				return FALSE;
			}

			ESkeletonBinding BakedBinding;
			ESkeletonBinding OtherBinding;
			if ((!BakedBinding.Bind(&TargetSkeleton, BakedResource))
				|| (!OtherBinding.Bind(&TargetSkeleton, &OtherBaseAnimation)))
			{
				delete BakedResource;
				return FALSE;
			}
			EAnimationClipPlayer BasePlayer;
			BasePlayer.SetClip(OtherBaseAnimation.GetAnimationClip(0), 0);
			BasePlayer.SetLoopMode(ANIMATION_LOOP_ONCE);
			EAnimationClipPlayer AdditivePlayer;
			INT32 BakedMainIndex = -1;
			if (!BakedResource->GetAnimationClipMapping().FindValue(EString(PE_TEXT("Add")), BakedMainIndex))
			{
				BakedMainIndex = 0;
			}
			AdditivePlayer.SetClip(BakedMain, BakedMainIndex);
			AdditivePlayer.SetLoopMode(ANIMATION_LOOP_ONCE);
			EAnimationClipPlayer ReferencePlayer;
			INT32 BakedBaseIndex = -1;
			if (!BakedResource->GetAnimationClipMapping().FindValue(Result.ReferenceClipName, BakedBaseIndex))
			{
				BakedBaseIndex = 0;
			}
			ReferencePlayer.SetClip(BakedBase, BakedBaseIndex);
			ReferencePlayer.SetLoopMode(ANIMATION_LOOP_ONCE);
			ReferencePlayer.SetPositionSeconds(0.0f);
			ReferencePlayer.Pause();

			FAnimGraphInstance Graph;
			Graph.SetBoneNum(TargetSkeleton.GetBoneCount());
			const INT32 BasePose = Graph.AllocatePose();
			const INT32 AdditivePose = Graph.AllocatePose();
			const INT32 AppliedPose = Graph.AllocatePose();
			const INT32 OutputPose = Graph.AllocatePose();
			FAnimNode_SequencePlayer BaseNode;
			BaseNode.Initialize(BasePlayer, OtherBinding);
			BaseNode.SetPoseIndex(BasePose);
			FAnimNode_AdditiveSequencePlayer AdditiveNode;
			AdditiveNode.Initialize(AdditivePlayer, ReferencePlayer, BakedBinding);
			AdditiveNode.SetPoseIndex(AdditivePose);
			FAnimNode_ApplyAdditive ApplyNode;
			ApplyNode.SetPoseIndex(AppliedPose);
			ApplyNode.SetInputPoseIndices(BasePose, AdditivePose);
			TArray<FLOAT> MaskWeights;
			MaskWeights.Add(1.0f);
			MaskWeights.Add(1.0f);
			ApplyNode.SetBoneWeights(MaskWeights);
			ApplyNode.SetWeight(1.0f);
			FAnimNode_Output OutputNode;
			OutputNode.SetPoseIndex(OutputPose);
			OutputNode.SetInputPoseIndex(AppliedPose);
			Graph.AddNode(&BaseNode);
			Graph.AddNode(&AdditiveNode);
			Graph.AddNode(&ApplyNode);
			Graph.AddNode(&OutputNode);
			Graph.SetOutputPoseIndex(OutputPose);

			FBoneContainer BoneContainer;
			BoneContainer.Initialize(&TargetSkeleton);
			FAnimEvaluateContext Context;
			Context.Skeleton = &TargetSkeleton;
			Context.Binding = &BakedBinding;
			Context.BoneContainer = &BoneContainer;
			const FAnimPose& Applied = Graph.Evaluate(Context);
			const BOOL32 bApplied = ((IsVectorNearlyEqual(Applied.LocalTransforms[0].Position
					, Vector3(0.0f, 0.0f, 14.0f), 1.0e-3f))
				&& (IsVectorNearlyEqual(Applied.LocalTransforms[1].Position
					, Vector3(0.0f, 0.0f, 34.0f), 1.0e-3f))) ? TRUE : FALSE;
			delete BakedResource;
			return bApplied;
		}

		BOOL32 CheckAnimationRetargetAdditiveTimeVaryingBake()
		{
			ESkeleton SourceSkeleton(EString(PE_TEXT("SanityRetargetAddTVSource")));
			TArray<SHORT> SourceRootChildren;
			SourceRootChildren.Add(1);
			if ((!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, SourceRootChildren))
				|| (!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 10.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeleton TargetSkeleton(EString(PE_TEXT("SanityRetargetAddTVTarget")));
			TArray<SHORT> TargetRootChildren;
			TargetRootChildren.Add(1);
			if ((!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, TargetRootChildren))
				|| (!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 20.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			auto AddClip = [](ESkeletonAnimation& InAnimation, const EString& InName
				, FLOAT InStartZ, FLOAT InEndZ) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
				Clip.AnimationCurves.Add(RootCurve);
				EBoneAnimationCurve ChildCurve(EString(PE_TEXT("Child")));
				ChildCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, InStartZ)));
				ChildCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(0.0f, 0.0f, InEndZ)));
				Clip.AnimationCurves.Add(ChildCurve);
				return InAnimation.AddAnimationClip(Clip);
			};
			ESkeletonAnimation SourceAnimation(EString(PE_TEXT("SanityRetargetAddTVAnim")));
			if ((!AddClip(SourceAnimation, EString(PE_TEXT("Ref")), 10.0f, 20.0f))
				|| (!AddClip(SourceAnimation, EString(PE_TEXT("Main")), 15.0f, 15.0f)))
			{
				return FALSE;
			}
			ESkeletonAnimation TargetReferenceAnimation(EString(PE_TEXT("SanityRetargetAddTVBase")));
			if (!AddClip(TargetReferenceAnimation, EString(PE_TEXT("Base")), 20.0f, 30.0f))
			{
				return FALSE;
			}

			EAnimRetarget Definition;
			Definition.SourceSkeletonName = SourceSkeleton.GetSkeletonName();
			Definition.TargetSkeletonName = TargetSkeleton.GetSkeletonName();
			Definition.bAdditive = TRUE;
			Definition.bSyncReferenceTime = TRUE;
			Definition.SourceReferenceClipName = EString(PE_TEXT("Ref"));
			Definition.TargetReferenceAnimationAssetName = EString(PE_TEXT("SanityRetargetAddTVBase"));
			Definition.TargetReferenceClipName = EString(PE_TEXT("Base"));
			AddRetargetMap(Definition, EString(PE_TEXT("Root")), EString(PE_TEXT("Root")));
			AddRetargetMap(Definition, EString(PE_TEXT("Child")), EString(PE_TEXT("Child")));

			FAnimRetargetBakeOptions Options;
			Options.OutputAssetName = EString(PE_TEXT("SanityRetargetAddTVBaked"));
			Options.ClipNames.Add(EString(PE_TEXT("Main")));
			Options.SampleRate = 30.0f;
			Options.bReduceKeys = FALSE;
			FAnimRetargetBakeResult Result;
			ESkeletonAnimation* BakedResource = nullptr;
			EString Error;
			FAnimRetargetBaker Baker;
			if (!Baker.BakeResource(SourceSkeleton, TargetSkeleton, Definition, SourceAnimation
				, Options, BakedResource, Result, Error, &TargetReferenceAnimation))
			{
				return FALSE;
			}
			const ESkeletonAnimationClip* BakedMain = (BakedResource
				? BakedResource->GetAnimationClip(EString(PE_TEXT("Main"))) : nullptr);
			const ESkeletonAnimationClip* BakedBase = ((BakedResource) && (Result.ReferenceClipName.Length() > 0u))
				? BakedResource->GetAnimationClip(Result.ReferenceClipName) : nullptr;
			BOOL32 bSyncTagOnMain = FALSE;
			BOOL32 bSyncTagOnBase = FALSE;
			if (BakedMain)
			{
				for (INT32 TagIndex = 0; TagIndex < BakedMain->Tags.Num(); TagIndex++)
				{
					if (BakedMain->Tags[TagIndex] == EString(RetargetSyncReferenceTimeClipTag))
					{
						bSyncTagOnMain = TRUE;
						break;
					}
				}
			}
			if (BakedBase)
			{
				for (INT32 TagIndex = 0; TagIndex < BakedBase->Tags.Num(); TagIndex++)
				{
					if (BakedBase->Tags[TagIndex] == EString(RetargetSyncReferenceTimeClipTag))
					{
						bSyncTagOnBase = TRUE;
						break;
					}
				}
			}
			const EBoneAnimationCurve* ChildCurve = nullptr;
			if (BakedMain)
			{
				for (INT32 CurveIndex = 0; CurveIndex < BakedMain->AnimationCurves.Num(); CurveIndex++)
				{
					if (BakedMain->AnimationCurves[CurveIndex].BoneName == EString(PE_TEXT("Child")))
					{
						ChildCurve = &BakedMain->AnimationCurves[CurveIndex];
						break;
					}
				}
			}
			BOOL32 bResult = ((ChildCurve) && (ChildCurve->PositionKeys.Num() >= 2)
				&& (bSyncTagOnBase != FALSE) && (bSyncTagOnMain != FALSE)) ? TRUE : FALSE;
			if (bResult)
			{
				const Vector3 First = ChildCurve->PositionKeys[0].Value;
				const Vector3 Last = ChildCurve->PositionKeys[ChildCurve->PositionKeys.Num() - 1].Value;
				bResult = ((IsVectorNearlyEqual(First
						, Vector3(0.0f, 0.0f, 30.0f), 1.0e-2f))
					&& (IsVectorNearlyEqual(Last
						, Vector3(0.0f, 0.0f, 20.0f), 1.0e-2f))) ? TRUE : FALSE;
			}
			delete BakedResource;
			return bResult;
		}

		BOOL32 CheckAnimationRetargetEditorDocument()
		{
			ESkeleton SourceSkeleton(EString(PE_TEXT("SanityRetargetDocSource")));
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			if ((!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, RootChildren))
				|| (!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 10.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeleton TargetSkeleton(EString(PE_TEXT("SanityRetargetDocTarget")));
			TArray<SHORT> TargetRootChildren;
			TargetRootChildren.Add(1);
			if ((!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, TargetRootChildren))
				|| (!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 20.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			const EString AssetName(PE_TEXT("SanityRetargetDocAsset"));
			const EString JsonPath = EString(EBaseSettings::ENGINE_RETARGET_PATH)
				+ AssetName + EString(PE_TEXT(".json"));
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityRetargetDocAsset\","
				"\"SourceSkeleton\":\"SanityRetargetDocSource\","
				"\"TargetSkeleton\":\"SanityRetargetDocTarget\","
				"\"BoneMap\":[]}"));
			if (!EFileHelper::SaveStringToFile(JsonPath, Json))
			{
				return FALSE;
			}
			if (!EAnimRetargetManager::GetManagerSingleton()->ImportRetarget(AssetName, JsonPath
				, EBaseSettings::ENGINE_RETARGET_PATH))
			{
				EFileHelper::DeleteFile(JsonPath);
				return FALSE;
			}
			const EAnimRetargetAsset* Asset = nullptr;
			if (!EAnimRetargetManager::GetManagerSingleton()->LoadRetargetAsset(
				EBaseSettings::ENGINE_RETARGET_PATH, AssetName, Asset) || (!Asset))
			{
				EFileHelper::DeleteFile(JsonPath);
				return FALSE;
			}
			FRetargetDocument Document;
			EString Error;
			BOOL32 bResult = Document.Initialize(EString(EBaseSettings::ENGINE_RETARGET_PATH)
				+ AssetName + EString(EEngineSettings::ENGINE_ASSET_NAME_TYPE), AssetName, Asset, Error);
			if (bResult != FALSE)
			{
				bResult = Document.AutoMapBones(SourceSkeleton, TargetSkeleton, Error);
			}
			if ((bResult != FALSE) && (Document.GetDraftRetarget()))
			{
				bResult = ((Document.GetDraftRetarget()->BoneMap.Num() == 2) ? TRUE : FALSE);
			}
			if (bResult != FALSE)
			{
				bResult = Document.Apply(Error);
			}
			if (bResult != FALSE)
			{
				bResult = Document.Save(Error);
			}
			if (bResult != FALSE)
			{
				bResult = ((Document.PublishedAsset != nullptr) ? TRUE : FALSE);
			}
			EFileHelper::DeleteFile(JsonPath);
			EFileHelper::DeleteFile(EString(EBaseSettings::ENGINE_RETARGET_PATH) + AssetName
				+ EString(EEngineSettings::ENGINE_ASSET_NAME_TYPE));
			return bResult;
		}

		BOOL32 CheckAnimationKeyReduction()
		{
			ESkeletonAnimationClip Clip(EString(PE_TEXT("Reduction")));
			Clip.Duration = 20.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve Curve(EString(PE_TEXT("Bone")));
			Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 0.0f)));
			Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(10.0f, Vector3(0.0f, 0.0f, 5.0f)));
			Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(20.0f, Vector3(0.0f, 0.0f, 10.0f)));
			Curve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(0.0f, Quaternion::Identity()));
			Curve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(10.0f, Quaternion::Identity()));
			Curve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(20.0f, Quaternion::Identity()));
			Curve.ScalingKeys.Add(EBoneAnimationCurve::TScalingKey(0.0f, Vector3::One()));
			Curve.ScalingKeys.Add(EBoneAnimationCurve::TScalingKey(10.0f, Vector3::One()));
			Curve.ScalingKeys.Add(EBoneAnimationCurve::TScalingKey(20.0f, Vector3::One()));
			Clip.AnimationCurves.Add(Curve);
			EFloatAnimationCurve FloatCurve(EString(PE_TEXT("Value")));
			FloatCurve.Keys.Add(EFloatAnimationCurve::TKey(0.0f, 0.0f));
			FloatCurve.Keys.Add(EFloatAnimationCurve::TKey(10.0f, 0.5f));
			FloatCurve.Keys.Add(EFloatAnimationCurve::TKey(20.0f, 1.0f));
			Clip.FloatCurves.Add(FloatCurve);

			EAnimationCompression::FClipStats Stats;
			EAnimationCompression::ReduceClipKeys(Clip, Stats);
			const BOOL32 bLinearReduced = ((Clip.AnimationCurves[0].PositionKeys.Num() == 2)
				&& (Clip.AnimationCurves[0].RotationKeys.Num() == 2)
				&& (Clip.AnimationCurves[0].ScalingKeys.Num() == 2)
				&& (Clip.FloatCurves[0].Keys.Num() == 2)
				&& (Stats.RemovedKeys() > 0)) ? TRUE : FALSE;
			if (bLinearReduced == FALSE)
			{
				return FALSE;
			}
			// Slow, small-amplitude transforms resemble idle breathing and weight shifts. Reduction
			// must keep their shape instead of collapsing every interior key to the endpoints.
			const FLOAT SlowDuration = 2.5f;
			const FLOAT TwoPi = 6.28318530718f;
			ESkeletonAnimationClip SlowClip(EString(PE_TEXT("SlowReduction")));
			SlowClip.Duration = SlowDuration;
			SlowClip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve SlowCurve(EString(PE_TEXT("SlowBone")));
			const INT32 SlowKeyCount = 76;
			for (INT32 KeyIndex = 0; KeyIndex < SlowKeyCount; KeyIndex++)
			{
				const FLOAT Time = SlowDuration * static_cast<FLOAT>(KeyIndex)
					/ static_cast<FLOAT>(SlowKeyCount - 1);
				const FLOAT Phase = (Time / SlowDuration) * TwoPi * 2.0f;
				const FLOAT Angle = EMath::DegreesToRadians(3.0f * EMath::Sin(Phase));
				SlowCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(Time
					, Vector3(0.0f, 0.005f * EMath::Cos(Phase), 0.0f)));
				SlowCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(Time
					, Quaternion::Normalize(MakeQuaternion(Vector3::XVector(), Angle))));
				SlowCurve.ScalingKeys.Add(EBoneAnimationCurve::TScalingKey(Time, Vector3::One()));
			}
			const EBoneAnimationCurve SlowSourceCurve = SlowCurve;
			SlowClip.AnimationCurves.Add(SlowCurve);
			EAnimationCompression::FClipStats SlowStats;
			EAnimationCompression::ReduceClipKeys(SlowClip, SlowStats);
			if ((SlowClip.AnimationCurves[0].RotationKeys.Num() <= 2)
				|| (SlowClip.AnimationCurves[0].PositionKeys.Num() <= 2))
			{
				return FALSE;
			}
			FLOAT MaxSlowRotationErrorDegrees = 0.0f;
			FLOAT MaxSlowPositionError = 0.0f;
			for (INT32 SampleIndex = 0; SampleIndex <= 50; SampleIndex++)
			{
				const FLOAT Time = SlowDuration * static_cast<FLOAT>(SampleIndex) / 50.0f;
				EBoneTransform SourceSampled;
				EBoneTransform ReducedSampled;
				if ((!EAnimationCompression::SampleCurve(SlowSourceCurve, Time, SlowDuration, SourceSampled))
					|| (!EAnimationCompression::SampleCurve(SlowClip.AnimationCurves[0], Time, SlowDuration, ReducedSampled)))
				{
					return FALSE;
				}
				const FLOAT RotationDot = EMath::Abs((SourceSampled.Rotation.x * ReducedSampled.Rotation.x)
					+ (SourceSampled.Rotation.y * ReducedSampled.Rotation.y)
					+ (SourceSampled.Rotation.z * ReducedSampled.Rotation.z)
					+ (SourceSampled.Rotation.w * ReducedSampled.Rotation.w));
				const FLOAT RotationErrorDegrees = EMath::RadiansToDegrees(
					2.0f * EMath::ACos(EMath::Clamp(RotationDot, -1.0f, 1.0f)));
				MaxSlowRotationErrorDegrees = EMath::Max(MaxSlowRotationErrorDegrees, RotationErrorDegrees);
				MaxSlowPositionError = EMath::Max(MaxSlowPositionError
					, Vector3::Distance(SourceSampled.Position, ReducedSampled.Position));
			}
			// 0.5 degrees leaves room for DirectXMath SLerp rounding near unit dot while
			// still rejecting the multi-degree collapse that loose reduction tolerances cause.
			if ((MaxSlowRotationErrorDegrees > 0.5f) || (MaxSlowPositionError > 5.0e-4f))
			{
				return FALSE;
			}
			// A 180-degree turn with mirrored paths shares its endpoint rotations. Reduction
			// must not collapse each path to those endpoints and make both clips identical.
			auto BuildTurnCurve = [](FLOAT InSign) -> EBoneAnimationCurve
			{
				EBoneAnimationCurve TurnCurve(EString(PE_TEXT("Turn")));
				for (INT32 KeyIndex = 0; KeyIndex <= 4; KeyIndex++)
				{
					const FLOAT Degrees = InSign * 45.0f * static_cast<FLOAT>(KeyIndex);
					TurnCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(
						static_cast<FLOAT>(KeyIndex) * 5.0f
						, MakeQuaternion(Vector3::YVector(), EMath::DegreesToRadians(Degrees))));
				}
				return TurnCurve;
			};
			ESkeletonAnimationClip LeftTurn(EString(PE_TEXT("LeftTurn")));
			LeftTurn.Duration = 20.0f;
			LeftTurn.TicksPerSecond = 30.0f;
			LeftTurn.AnimationCurves.Add(BuildTurnCurve(1.0f));
			ESkeletonAnimationClip RightTurn(EString(PE_TEXT("RightTurn")));
			RightTurn.Duration = 20.0f;
			RightTurn.TicksPerSecond = 30.0f;
			RightTurn.AnimationCurves.Add(BuildTurnCurve(-1.0f));
			EAnimationCompression::FClipStats LeftStats;
			EAnimationCompression::FClipStats RightStats;
			EAnimationCompression::ReduceClipKeys(LeftTurn, LeftStats);
			EAnimationCompression::ReduceClipKeys(RightTurn, RightStats);
			EBoneTransform LeftSampled;
			EBoneTransform RightSampled;
			if ((!EAnimationCompression::SampleCurve(LeftTurn.AnimationCurves[0], 10.0f
					, LeftTurn.Duration, LeftSampled))
				|| (!EAnimationCompression::SampleCurve(RightTurn.AnimationCurves[0], 10.0f
					, RightTurn.Duration, RightSampled)))
			{
				return FALSE;
			}
			const Vector3 Forward(0.0f, 0.0f, 1.0f);
			const Vector3 LeftVector = QuaternionTransformVector(LeftSampled.Rotation, Forward);
			const Vector3 RightVector = QuaternionTransformVector(RightSampled.Rotation, Forward);
			const Vector3 ExpectedLeft = QuaternionTransformVector(MakeQuaternion(Vector3::YVector()
				, EMath::DegreesToRadians(90.0f)), Forward);
			const Vector3 ExpectedRight = QuaternionTransformVector(MakeQuaternion(Vector3::YVector()
				, EMath::DegreesToRadians(-90.0f)), Forward);
			return ((LeftTurn.AnimationCurves[0].RotationKeys.Num() > 2)
				&& (RightTurn.AnimationCurves[0].RotationKeys.Num() > 2)
				&& (IsVectorNearlyEqual(LeftVector, ExpectedLeft, 0.05f) != FALSE)
				&& (IsVectorNearlyEqual(RightVector, ExpectedRight, 0.05f) != FALSE)) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimationKeyQuantization()
		{
			ESkeletonAnimationClip Clip(EString(PE_TEXT("Quantized")));
			Clip.Duration = 100.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve Curve(EString(PE_TEXT("Bone")));
			Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 0.0f)));
			Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(50.0f, Vector3(1.0f, 2.0f, 3.5f)));
			Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(100.0f, Vector3(-2.0f, 0.0f, 7.0f)));
			Curve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(0.0f, Quaternion::Identity()));
			Curve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(50.0f, Quaternion::Normalize(Quaternion(0.3f, -0.5f, 0.2f, 0.7f))));
			Curve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(75.0f, Quaternion::Normalize(Quaternion(-0.9f, 0.1f, 0.2f, 0.3f))));
			Curve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(100.0f, Quaternion::Normalize(Quaternion(-0.2f, 0.1f, 0.9f, 0.3f))));
			Curve.ScalingKeys.Add(EBoneAnimationCurve::TScalingKey(0.0f, Vector3::One()));
			Curve.ScalingKeys.Add(EBoneAnimationCurve::TScalingKey(50.0f, Vector3(0.5f, 1.5f, 2.0f)));
			Curve.ScalingKeys.Add(EBoneAnimationCurve::TScalingKey(100.0f, Vector3::One()));
			Clip.AnimationCurves.Add(Curve);

			EBoneAnimationCurve Compressed;
			EAnimationCompression::CompressCurve(Clip.AnimationCurves[0], Clip.Duration, Compressed);
			if ((!Compressed.HasCompressedKeys())
				|| (Compressed.CompressedPositionKeys.Num() != 3)
				|| (Compressed.CompressedRotationKeys.Num() != 4)
				|| (Compressed.CompressedScalingKeys.Num() != 3)
				|| (Compressed.PositionKeys.Num() != 0))
			{
				return FALSE;
			}

			EBoneTransform Sampled;
			if (!EAnimationCompression::SampleCurve(Compressed, 50.0f, Clip.Duration, Sampled))
			{
				return FALSE;
			}
			const Quaternion ExpectedRotation = Quaternion::Normalize(Quaternion(0.3f, -0.5f, 0.2f, 0.7f));
			const FLOAT RotationDot = EMath::Abs((Sampled.Rotation.x * ExpectedRotation.x)
				+ (Sampled.Rotation.y * ExpectedRotation.y)
				+ (Sampled.Rotation.z * ExpectedRotation.z)
				+ (Sampled.Rotation.w * ExpectedRotation.w));
			EBoneTransform NegativeSampled;
			if (!EAnimationCompression::SampleCurve(Compressed, 75.0f, Clip.Duration, NegativeSampled))
			{
				return FALSE;
			}
			const Quaternion NegativeExpected = Quaternion::Normalize(Quaternion(-0.9f, 0.1f, 0.2f, 0.3f));
			const FLOAT NegativeDot = EMath::Abs((NegativeSampled.Rotation.x * NegativeExpected.x)
				+ (NegativeSampled.Rotation.y * NegativeExpected.y)
				+ (NegativeSampled.Rotation.z * NegativeExpected.z)
				+ (NegativeSampled.Rotation.w * NegativeExpected.w));
			if ((Vector3::DistanceSquare(Sampled.Position, Vector3(1.0f, 2.0f, 3.5f)) > 1.0e-6f)
				|| (Vector3::DistanceSquare(Sampled.Scaling, Vector3(0.5f, 1.5f, 2.0f)) > 1.0e-6f)
				|| (RotationDot < 0.99999f)
				|| (NegativeDot < 0.99999f))
			{
				return FALSE;
			}

			EBoneAnimationCurve Decompressed;
			Decompressed = Compressed;
			EAnimationCompression::DecompressCurve(Decompressed, Clip.Duration, TRUE);
			if ((Decompressed.HasCompressedKeys())
				|| (Decompressed.PositionKeys.Num() != 3)
				|| (Decompressed.RotationKeys.Num() != 4)
				|| (Decompressed.ScalingKeys.Num() != 3)
				|| (EMath::Abs(Decompressed.PositionKeys[1].Time - 50.0f) > 0.01f)
				|| (Vector3::DistanceSquare(Decompressed.PositionKeys[1].Value, Vector3(1.0f, 2.0f, 3.5f)) > 1.0e-6f))
			{
				return FALSE;
			}
			EBoneAnimationCurve LowPrecision;
			EAnimationCompression::CompressCurve(Clip.AnimationCurves[0], Clip.Duration, LowPrecision, 8);
			EAnimationCompression::DecompressCurve(LowPrecision, Clip.Duration, TRUE);
			const FLOAT LowPrecisionError = EMath::Sqrt(Vector3::DistanceSquare(
				LowPrecision.PositionKeys[1].Value, Vector3(1.0f, 2.0f, 3.5f)));
			if ((LowPrecisionError <= 1.0e-6f) || (LowPrecisionError > 0.1f))
			{
				return FALSE;
			}
			return TRUE;
		}

		BOOL32 CheckAnimationClipIdentity()
		{
			const UINT64 IdA = EAnimationCompression::ComputeClipId(EString(PE_TEXT("Sanity_Walk_F.FBX")), EString(PE_TEXT("Walk")));
			const UINT64 IdB = EAnimationCompression::ComputeClipId(EString(PE_TEXT("Sanity_Walk_F.FBX")), EString(PE_TEXT("Walk")));
			const UINT64 IdC = EAnimationCompression::ComputeClipId(EString(PE_TEXT("Sanity_Walk_B.FBX")), EString(PE_TEXT("Walk")));
			const UINT64 IdD = EAnimationCompression::ComputeClipId(EString(PE_TEXT("Sanity_Walk_F.FBX")), EString(PE_TEXT("Run")));
			if ((IdA == 0u) || (IdA != IdB) || (IdA == IdC) || (IdA == IdD))
			{
				return FALSE;
			}
			ESkeletonAnimationClip Clip(EString(PE_TEXT("Walk")));
			Clip.ClipId = IdA;
			ESkeletonAnimationClip Copy(Clip);
			ESkeletonAnimationClip Assigned;
			Assigned = Clip;
			return ((Copy.ClipId == IdA) && (Assigned.ClipId == IdA)) ? TRUE : FALSE;
		}

		BOOL32 CheckStateMachineDocumentLifetime()
		{
			const EString Json = EString(PE_TEXT(
				"{\"Name\":\"SanityDraftMachine\",\"Parameters\":[{\"Name\":\"Speed\",\"Type\":\"float\",\"Default\":0.0}],"
				"\"States\":[{\"Name\":\"Idle\",\"Clip\":\"IdleClip\",\"Loop\":\"Repeat\",\"Rate\":1.0,\"Blend\":0.2}],"
				"\"Transitions\":[],\"Entry\":\"Idle\"}"));
			EString Error;
			FStateMachineDocument Document;
			if (!Document.InitializeEmbedded(EString(PE_TEXT("SanityDraftMachine")), Json, []() -> void {}, Error))
			{
				return FALSE;
			}
			EAnimStateMachine* OldMachine = Document.GetDraftMachine();
			const UINT64 OldRevision = Document.GetDraftRevision();
			if ((!OldMachine) || (OldMachine->States.Num() <= 0))
			{
				return FALSE;
			}
			if (!Document.UpdateState(0, EString(PE_TEXT("OtherClip")), EString()
				, ANIMATION_LOOP_ONCE, 1.0f, 0.2f, Error))
			{
				return FALSE;
			}
			EAnimStateMachine* NewMachine = Document.GetDraftMachine();
			if ((!NewMachine) || (NewMachine == OldMachine)
				|| (Document.GetDraftRevision() == OldRevision)
				|| (OldMachine->States.Num() <= 0))
			{
				return FALSE;
			}
			// The retired draft stays valid until the panel begins the next frame. This is the
			// window a preview that already ran this frame relies on.
			Document.BeginFrame();
			return TRUE;
		}

		BOOL32 CheckAnimationMemoryStats()
		{
			const FAnimationMemoryStats Stats = EAnimationManager::GetManagerSingleton()->GetAnimationMemoryStats();
			PE_LOG_LOG(EString(PE_TEXT("Animation memory: assets=")) + ToString(Stats.AssetCount)
				+ EString(PE_TEXT(" clips=")) + ToString(Stats.ClipCount)
				+ EString(PE_TEXT(" authoredKeys=")) + ToString(Stats.AuthoredBoneKeyCount)
				+ EString(PE_TEXT(" packedKeys=")) + ToString(Stats.PackedBoneKeyCount)
				+ EString(PE_TEXT(" runtimeBytes=")) + ToString(Stats.RuntimeKeyBytes)
				+ EString(PE_TEXT(" floatEquivalentBytes=")) + ToString(Stats.FloatEquivalentKeyBytes));
			return ((Stats.AssetCount <= Stats.ClipCount)
				&& (Stats.BoneCurveCount >= Stats.ClipCount)
				&& (Stats.RuntimeKeyBytes <= Stats.FloatEquivalentKeyBytes)) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimationClipReferences()
		{
			TArray<const ESkeletonAnimationAsset*> Assets;
			EAnimationManager::GetManagerSingleton()->GetLoadedAssets(Assets);
			for (INT32 AssetIndex = 0; AssetIndex < Assets.Num(); AssetIndex++)
			{
				const ESkeletonAnimationAsset* Asset = Assets[AssetIndex];
				const ESkeletonAnimation* Resource = (Asset ? Asset->GetStoragedResource() : nullptr);
				if (!Resource)
				{
					continue;
				}
				for (INT32 ClipIndex = 0; ClipIndex < Resource->GetAnimationClipNum(); ClipIndex++)
				{
					const ESkeletonAnimationClip* Clip = Resource->GetAnimationClip(ClipIndex);
					if ((!Clip) || (Clip->ClipId == 0u))
					{
						continue;
					}
					TArray<FAnimationClipReference> References;
					EAnimationManager::GetManagerSingleton()->FindClipReferences(Clip->ClipId, References);
					for (INT32 ReferenceIndex = 0; ReferenceIndex < References.Num(); ReferenceIndex++)
					{
						if ((References[ReferenceIndex].AssetName == Asset->GetAssetName())
							&& (References[ReferenceIndex].ClipIndex == ClipIndex)
							&& (References[ReferenceIndex].ClipName == Clip->ClipName))
						{
							return TRUE;
						}
					}
					return FALSE;
				}
			}
			// No imported clip is loaded yet (a transient/synthetic level): nothing to audit.
			return TRUE;
		}

		BOOL32 CheckAnimationBoneLODLevels()
		{
			TArray<FLOAT> Distances;
			Distances.Add(500.0f);
			Distances.Add(1000.0f);
			TArray<INT32> Depths;
			Depths.Add(8);
			Depths.Add(4);
			Depths.Add(1);
			auto Resolve = [&Distances](FLOAT InDistance, INT32 InCurrentLevel) -> INT32
			{
				return EAnimationBoneLOD::ResolveLevel(Distances, InDistance * InDistance, 50.0f, InCurrentLevel);
			};
			if (Resolve(500.0f, 0) != 0)
			{
				return FALSE;
			}
			if (Resolve(551.0f, 0) != 1)
			{
				return FALSE;
			}
			if (Resolve(960.0f, 1) != 1)
			{
				return FALSE;
			}
			if (Resolve(1051.0f, 1) != 2)
			{
				return FALSE;
			}
			if (Resolve(940.0f, 2) != 1)
			{
				return FALSE;
			}
			if (Resolve(440.0f, 1) != 0)
			{
				return FALSE;
			}
			if (EAnimationBoneLOD::ResolveLevel(Distances, -1.0f, 50.0f, 2) != 0)
			{
				return FALSE;
			}
			if ((EAnimationBoneLOD::ResolveDepth(Depths, 0, 8, 1) != 8)
				|| (EAnimationBoneLOD::ResolveDepth(Depths, 1, 8, 1) != 4)
				|| (EAnimationBoneLOD::ResolveDepth(Depths, 2, 8, 1) != 1)
				|| (EAnimationBoneLOD::ResolveDepth(Depths, 9, 8, 1) != 1))
			{
				return FALSE;
			}
			TArray<INT32> EmptyDepths;
			if ((EAnimationBoneLOD::ResolveDepth(EmptyDepths, 0, 8, 1) != 8)
				|| (EAnimationBoneLOD::ResolveDepth(EmptyDepths, 1, 8, 1) != 1))
			{
				return FALSE;
			}

			PSkeletalMeshComponent Component;
			TArray<FLOAT> UnsortedDistances;
			UnsortedDistances.Add(1000.0f);
			UnsortedDistances.Add(500.0f);
			Component.SetAnimationBoneLODDistances(UnsortedDistances);
			const TArray<FLOAT> SortedDistances = Component.GetAnimationBoneLODDistances();
			if ((SortedDistances.Num() != 2) || (SortedDistances[0] != 500.0f) || (SortedDistances[1] != 1000.0f))
			{
				return FALSE;
			}
			TArray<INT32> OneDepth;
			OneDepth.Add(2);
			Component.SetAnimationBoneLODDepths(OneDepth);
			const TArray<INT32> FilledDepths = Component.GetAnimationBoneLODDepths();
			return ((FilledDepths.Num() == 3) && (FilledDepths[0] == 2) && (FilledDepths[1] == 2)
				&& (FilledDepths[2] == 2)) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimationBoneLODLevelMapping()
		{
			// The public value is an LOD level, not a raw depth: 0 is full, 12 is the highest
			// optimization and must not fall back to the full skeleton.
			if ((EAnimationBoneLOD::ResolveDepthFromLevel(0, 13) != 0)
				|| (EAnimationBoneLOD::ResolveDepthFromLevel(1, 13) != 12)
				|| (EAnimationBoneLOD::ResolveDepthFromLevel(6, 13) != 7)
				|| (EAnimationBoneLOD::ResolveDepthFromLevel(9, 13) != 4)
				|| (EAnimationBoneLOD::ResolveDepthFromLevel(12, 13) != 3)
				|| (EAnimationBoneLOD::ResolveDepthFromLevel(12, 12) != 3))
			{
				return FALSE;
			}
			const INT32 D0 = EAnimationBoneLOD::ResolveDepthFromLevel(0, 13);
			const INT32 D1 = EAnimationBoneLOD::ResolveDepthFromLevel(1, 13);
			const INT32 D6 = EAnimationBoneLOD::ResolveDepthFromLevel(6, 13);
			const INT32 D9 = EAnimationBoneLOD::ResolveDepthFromLevel(9, 13);
			const INT32 D12 = EAnimationBoneLOD::ResolveDepthFromLevel(12, 13);
			return ((D0 == 0) && (D1 > D6) && (D6 > D9) && (D9 >= D12) && (D12 > 0)) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimationBoneLODAnimatedParity()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityBoneLODParitySkeleton")));
			if (!BuildThreeBoneChain(Skeleton))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityBoneLODParityAnimation")));
			ESkeletonAnimationClip Clip(EString(PE_TEXT("Parity")));
			Clip.Duration = 10.0f;
			Clip.TicksPerSecond = 30.0f;
			const EString BoneNames[3] = { EString(PE_TEXT("Upper")), EString(PE_TEXT("Lower")), EString(PE_TEXT("End")) };
			for (INT32 BoneIndex = 0; BoneIndex < 3; BoneIndex++)
			{
				EBoneAnimationCurve Curve(BoneNames[BoneIndex]);
				Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
				Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(10.0f, Vector3(0.0f, 0.0f, 20.0f)));
				Curve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(0.0f, Quaternion::Identity()));
				Curve.ScalingKeys.Add(EBoneAnimationCurve::TScalingKey(0.0f, Vector3::One()));
				Clip.AnimationCurves.Add(Curve);
			}
			if (!Animation.AddAnimationClip(Clip))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}
			EAnimationClipPlayer Player;
			Player.SetClip(Animation.GetAnimationClip(0), 0);
			Player.Play();
			Player.SetPositionSeconds(0.1f);

			Binding.SetBoneLODDepth(1);
			TArray<EBoneTransform> LodPose;
			FillPoseWithBindPose(Skeleton, LodPose);
			if (!Player.Evaluate(Binding, LodPose))
			{
				return FALSE;
			}
			const EBoneData& EndBone = Skeleton.GetBonePart()[2];
			const EBoneData& LowerBone = Skeleton.GetBonePart()[1];
			const BOOL32 bActiveMoved = (EMath::Abs(LodPose[1].Position.z - LowerBone.DefaultPosition.z) > 1.0e-3f)
				? TRUE : FALSE;
			const BOOL32 bInactiveBind = IsVectorNearlyEqual(LodPose[2].Position, EndBone.DefaultPosition, 1.0e-3f);
			return ((bActiveMoved != FALSE) && (bInactiveBind != FALSE)) ? TRUE : FALSE;
		}

		BOOL32 CheckSkeletalPaletteFallback()
		{
			TArray<FSkeletalPaletteMappingEntry> Entries;
			FSkeletalPaletteMappingEntry Root;
			Root.BoneIndex = 0u;
			Root.UploadSlot = 0u;
			Root.BoneDepth = 0;
			Entries.Add(Root);
			FSkeletalPaletteMappingEntry Child;
			Child.BoneIndex = 1u;
			Child.UploadSlot = 1u;
			Child.BoneDepth = 1;
			Entries.Add(Child);
			FSkeletalPaletteMappingEntry GrandChild;
			GrandChild.BoneIndex = 2u;
			GrandChild.UploadSlot = 2u;
			GrandChild.BoneDepth = 2;
			Entries.Add(GrandChild);
			TArray<INT32> Parents;
			Parents.Add(-1);
			Parents.Add(0);
			Parents.Add(1);
			TArray<INT32> EntryByBone;
			EntryByBone.Add(0);
			EntryByBone.Add(1);
			EntryByBone.Add(2);
			TArray<INT32> EmptyLookup;
			FSkeletalPaletteMapping Lod1;
			if ((!BuildSkeletalPaletteMapping(Entries, EmptyLookup, Parents, EntryByBone
					, FALSE, FALSE, 1, 3, 3, Lod1))
				|| (Lod1.ActiveEntryNum != 2u)
				|| (Lod1.FallbackEntryIndices.Num() != 3)
				|| (Lod1.FallbackEntryIndices[2] != 1)
				|| (Lod1.FallbackUploadSlots.Num() != 3)
				|| (Lod1.FallbackUploadSlots[2] != 1u)
				|| (Lod1.FallbackSlotSources.Num() != 3)
				|| (Lod1.FallbackSlotSources[2] != 1u)
				|| (Lod1.ActiveSlots[2] != 1u))
			{
				return FALSE;
			}
			FSkeletalPaletteMapping Lod0;
			if ((!BuildSkeletalPaletteMapping(Entries, EmptyLookup, Parents, EntryByBone
					, FALSE, FALSE, 0, 3, 3, Lod0))
				|| (Lod0.ActiveEntryNum != 3u)
				|| (Lod0.FallbackEntryNum != 0u))
			{
				return FALSE;
			}
			return TRUE;
		}

		BOOL32 CheckAnimationEditorSplitterDirection()
		{
			const FLOAT Cost = FEditorSplitter::GetVerticalCost();
			const FLOAT Total = 1000.0f;
			// First/left pane grows with a rightward drag.
			const FLOAT FirstGrown = FEditorSplitter::ResolveVerticalWidth(300.0f, 50.0f, FALSE
				, 180.0f, 240.0f, Total);
			// Second/right pane must shrink with a rightward drag, growing the preview.
			const FLOAT SecondShrunk = FEditorSplitter::ResolveVerticalWidth(300.0f, 50.0f, TRUE
				, 180.0f, 240.0f, Total);
			const FLOAT SecondClamped = FEditorSplitter::ResolveVerticalWidth(240.0f, 500.0f, TRUE
				, 180.0f, 240.0f, Total);
			const FLOAT FirstClamped = FEditorSplitter::ResolveVerticalWidth(Total - 240.0f - Cost
				, 500.0f, FALSE, 180.0f, 240.0f, Total);
			return ((FirstGrown > 300.0f) && (SecondShrunk < 300.0f)
				&& (EMath::Abs(SecondClamped - 240.0f) <= 1.0e-3f)
				&& (FirstClamped <= Total - 240.0f - Cost + 1.0e-3f)) ? TRUE : FALSE;
		}

		BOOL32 CheckSkinningInverseTranspose()
		{
			const Quaternion Rotation = Quaternion::Normalize(
				MakeQuaternion(Vector3::ZVector(), 1.57079632679f));
			const Matrix4x4 RotationMatrix = MakeMatrix4x4(Vector3::Zero(), Rotation, Vector3::One());
			Matrix4x4 RotationNormal;
			if ((!BuildSkeletalUniformNormalMatrix(RotationMatrix, RotationNormal))
				|| (!IsVectorNearlyEqual(Matrix4x4TransformDirection(RotationNormal
					, Vector3(1.0f, 0.0f, 0.0f)), Vector3(0.0f, 1.0f, 0.0f), 1.0e-3f)))
			{
				return FALSE;
			}

			// Uniform scale keeps the rotation but inverts the scale in the normal matrix.
			const Matrix4x4 UniformScale = MakeMatrix4x4(Vector3::Zero(), Rotation
				, Vector3(2.0f, 2.0f, 2.0f));
			Matrix4x4 UniformNormal;
			if (!BuildSkeletalUniformNormalMatrix(UniformScale, UniformNormal))
			{
				return FALSE;
			}
			const Vector3 ScaledNormal = Matrix4x4TransformDirection(UniformNormal
				, Vector3(1.0f, 0.0f, 0.0f));
			if ((EMath::Abs(ScaledNormal.Length() - 0.5f) > 1.0e-3f)
				|| (!IsVectorNearlyEqual(ScaledNormal * 2.0f, Vector3(0.0f, 1.0f, 0.0f), 1.0e-3f)))
			{
				return FALSE;
			}

			// A zero or non-uniform scale must use the guarded 4x4 path instead.
			const Matrix4x4 Singular = MakeMatrix4x4(Vector3::Zero(), Rotation
				, Vector3(0.0f, 1.0f, 1.0f));
			Matrix4x4 SingularNormal;
			if (BuildSkeletalUniformNormalMatrix(Singular, SingularNormal) != FALSE)
			{
				return FALSE;
			}
			const Matrix4x4 NonUniform = MakeMatrix4x4(Vector3::Zero(), Rotation
				, Vector3(2.0f, 1.0f, 1.0f));
			Matrix4x4 NonUniformNormal;
			return (BuildSkeletalUniformNormalMatrix(NonUniform, NonUniformNormal) == FALSE) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimationBoneLOD()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityBoneLODSkeleton")));
			if (!BuildThreeBoneChain(Skeleton))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityBoneLODAnimation")));
			ESkeletonAnimationClip Clip(EString(PE_TEXT("LOD")));
			Clip.Duration = 10.0f;
			Clip.TicksPerSecond = 30.0f;
			const EString BoneNames[3] = { EString(PE_TEXT("Upper")), EString(PE_TEXT("Lower")), EString(PE_TEXT("End")) };
			for (INT32 BoneIndex = 0; BoneIndex < 3; BoneIndex++)
			{
				EBoneAnimationCurve Curve(BoneNames[BoneIndex]);
				Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
				Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(10.0f, Vector3(0.0f, 0.0f, 20.0f)));
				Curve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(0.0f, Quaternion::Identity()));
				Curve.ScalingKeys.Add(EBoneAnimationCurve::TScalingKey(0.0f, Vector3::One()));
				Clip.AnimationCurves.Add(Curve);
			}
			if (!Animation.AddAnimationClip(Clip))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}
			Binding.SetBoneLODDepth(1);
			if ((!Binding.IsBoneActive(0)) || (!Binding.IsBoneActive(1)) || (Binding.IsBoneActive(2)))
			{
				return FALSE;
			}

			EAnimationClipPlayer Player;
			Player.SetClip(Animation.GetAnimationClip(0), 0);
			Player.Play();
			Player.SetPositionSeconds(0.5f);
			TArray<EBoneTransform> Pose;
			FillPoseWithBindPose(Skeleton, Pose);
			if (!Player.Evaluate(Binding, Pose))
			{
				return FALSE;
			}
			// The depth-2 End bone is inactive: its curve must not have been sampled.
			return (IsVectorNearlyEqual(Pose[2].Position, Skeleton.GetBonePart()[2].DefaultPosition, 1.0e-3f)) ? TRUE : FALSE;
		}

		BOOL32 CheckBoneContainerSubset()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityContainerSubsetSkeleton")));
			if (!BuildThreeBoneChain(Skeleton))
			{
				return FALSE;
			}

			FBoneContainer Identity;
			Identity.Initialize(&Skeleton);
			if ((!Identity.IsValid()) || (Identity.GetBoneNum() != 3)
				|| (Identity.GetSkeletonBoneCount() != 3)
				|| (Identity.GetSkeletonBoneIndex(0) != 0)
				|| (Identity.GetSkeletonBoneIndex(1) != 1)
				|| (Identity.GetSkeletonBoneIndex(2) != 2)
				|| (Identity.GetCompactBoneIndex(2) != 2)
				|| (Identity.GetCompactParentIndex(0) != -1)
				|| (Identity.GetCompactParentIndex(1) != 0)
				|| (Identity.GetCompactParentIndex(2) != 1))
			{
				return FALSE;
			}

			TArray<BOOL32> ActiveMask;
			ActiveMask.SetNum(3);
			ActiveMask[0] = TRUE;
			ActiveMask[1] = TRUE;
			ActiveMask[2] = FALSE;
			FBoneContainer Subset;
			Subset.Initialize(&Skeleton, ActiveMask);
			const UINT32 SubsetVersion = Subset.GetVersion();
			if ((!Subset.IsValid()) || (Subset.GetBoneNum() != 2)
				|| (Subset.GetSkeletonBoneIndex(0) != 0)
				|| (Subset.GetSkeletonBoneIndex(1) != 1)
				|| (Subset.GetCompactBoneIndex(2) != -1)
				|| (Subset.GetCompactParentIndex(0) != -1)
				|| (Subset.GetCompactParentIndex(1) != 0)
				|| (Subset.GetCompactParentIndex(2) != -1))
			{
				return FALSE;
			}
			// Rebuilding the same object must advance its version so pointer+version caches
			// invalidate even though the address did not change.
			Subset.Initialize(&Skeleton, ActiveMask);
			if (Subset.GetVersion() == SubsetVersion)
			{
				return FALSE;
			}

			// A child selected without its parent must pull the ancestor into the subset.
			TArray<BOOL32> ChildOnlyMask;
			ChildOnlyMask.SetNum(3);
			ChildOnlyMask[0] = FALSE;
			ChildOnlyMask[1] = FALSE;
			ChildOnlyMask[2] = TRUE;
			FBoneContainer Closed;
			Closed.Initialize(&Skeleton, ChildOnlyMask);
			return ((Closed.GetBoneNum() == 3)
				&& (Closed.GetCompactBoneIndex(0) == 0)
				&& (Closed.GetCompactBoneIndex(1) == 1)
				&& (Closed.GetCompactBoneIndex(2) == 2)) ? TRUE : FALSE;
		}

		BOOL32 CheckCompactPoseSampling()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityCompactPoseSkeleton")));
			if (!BuildThreeBoneChain(Skeleton))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityCompactPoseAnimation")));
			ESkeletonAnimationClip Clip(EString(PE_TEXT("Compact")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			const EString BoneNames[3] = { EString(PE_TEXT("Upper")), EString(PE_TEXT("Lower")), EString(PE_TEXT("End")) };
			for (INT32 BoneIndex = 0; BoneIndex < 3; BoneIndex++)
			{
				EBoneAnimationCurve Curve(BoneNames[BoneIndex]);
				Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f + (BoneIndex * 10.0f))));
				Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(0.0f, 0.0f, 20.0f + (BoneIndex * 10.0f))));
				Clip.AnimationCurves.Add(Curve);
			}
			if (!Animation.AddAnimationClip(Clip))
			{
				return FALSE;
			}

			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}
			Binding.SetBoneLODDepth(1);

			EAnimationClipPlayer Player;
			Player.SetClip(Animation.GetAnimationClip(0), 0);
			Player.Play();
			Player.SetPositionSeconds(0.5f);

			FAnimPose DensePose;
			DensePose.ResetToDefault(Skeleton);
			if (!Player.Evaluate(Binding, DensePose))
			{
				return FALSE;
			}

			FBoneContainer Container;
			Container.Initialize(&Skeleton, Binding.GetBoneActiveMask());
			FAnimPose CompactPose;
			CompactPose.ResetToDefault(Skeleton, Container);
			if (!Player.Evaluate(Binding, Container, CompactPose))
			{
				return FALSE;
			}
			if ((CompactPose.GetBoneNum() != 2)
				|| (!IsVectorNearlyEqual(CompactPose.LocalTransforms[0].Position, DensePose.LocalTransforms[0].Position, 1.0e-4f))
				|| (!IsVectorNearlyEqual(CompactPose.LocalTransforms[1].Position, DensePose.LocalTransforms[1].Position, 1.0e-4f)))
			{
				return FALSE;
			}
			// The inactive End bone is not in the compact pose; its dense counterpart stayed bind.
			return IsVectorNearlyEqual(DensePose.LocalTransforms[2].Position
				, Skeleton.GetBonePart()[2].DefaultPosition, 1.0e-3f) ? TRUE : FALSE;
		}

		BOOL32 CheckCompactPoseGraphBlend()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityCompactBlendSkeleton")));
			if (!BuildThreeBoneChain(Skeleton))
			{
				return FALSE;
			}
			FBoneContainer Container;
			TArray<BOOL32> Mask;
			Mask.SetNum(3);
			Mask[0] = TRUE;
			Mask[1] = TRUE;
			Mask[2] = FALSE;
			Container.Initialize(&Skeleton, Mask);
			if (Container.GetBoneNum() != 2)
			{
				return FALSE;
			}

			FAnimGraphInstance Graph;
			Graph.SetBoneNum(Container.GetBoneNum());
			const INT32 PoseAIndex = Graph.AllocatePose();
			const INT32 PoseBIndex = Graph.AllocatePose();
			const INT32 OutputIndex = Graph.AllocatePose();
			FAnimPose& PoseA = Graph.GetPose(PoseAIndex);
			FAnimPose& PoseB = Graph.GetPose(PoseBIndex);
			PoseA.Reset(Container.GetBoneNum());
			PoseB.Reset(Container.GetBoneNum());
			PoseA.LocalTransforms[0].Position = Vector3(0.0f, 0.0f, 10.0f);
			PoseA.LocalTransforms[1].Position = Vector3(0.0f, 0.0f, 10.0f);
			PoseB.LocalTransforms[0].Position = Vector3(0.0f, 0.0f, 10.0f);
			PoseB.LocalTransforms[1].Position = Vector3(0.0f, 0.0f, 20.0f);
			PoseA.bValid = TRUE;
			PoseB.bValid = TRUE;

			FAnimNode_BlendList BlendNode;
			BlendNode.SetPoseIndex(OutputIndex);
			BlendNode.SetInputPoseIndices(PoseAIndex, PoseBIndex);
			BlendNode.SetWeight(0.5f);
			Graph.AddNode(&BlendNode);
			Graph.SetOutputPoseIndex(OutputIndex);

			FAnimEvaluateContext Context;
			Context.Skeleton = &Skeleton;
			Context.BoneContainer = &Container;
			const FAnimPose& Result = Graph.Evaluate(Context);
			return ((Result.GetBoneNum() == 2)
				&& (IsVectorNearlyEqual(Result.LocalTransforms[1].Position
					, Vector3(0.0f, 0.0f, 15.0f), 1.0e-3f))) ? TRUE : FALSE;
		}

		BOOL32 CheckSkeletalPaletteMapping()
		{
			TArray<FSkeletalPaletteMappingEntry> Entries;
			auto AddEntry = [&Entries](USHORT InBoneIndex, USHORT InUploadSlot, INT32 InDepth) -> void
			{
				FSkeletalPaletteMappingEntry Entry;
				Entry.BoneIndex = InBoneIndex;
				Entry.UploadSlot = InUploadSlot;
				Entry.BoneDepth = InDepth;
				Entries.Add(Entry);
			};
			AddEntry(0u, 0u, 0);
			AddEntry(1u, 1u, 1);
			AddEntry(2u, 2u, 2);
			AddEntry(3u, 3u, 0);

			TArray<INT32> EmptyLookup;
			FSkeletalPaletteMapping Dense0;
			FSkeletalPaletteMapping Dense1;
			FSkeletalPaletteMapping Dense2;
			if ((!BuildSkeletalPaletteMapping(Entries, EmptyLookup, FALSE, FALSE, 0, 4, 4, Dense0))
				|| (!BuildSkeletalPaletteMapping(Entries, EmptyLookup, FALSE, FALSE, 1, 4, 4, Dense1))
				|| (!BuildSkeletalPaletteMapping(Entries, EmptyLookup, FALSE, FALSE, 2, 4, 4, Dense2))
				|| (Dense0.Mode != ESkeletalPaletteMappingMode::Dense)
				|| (Dense0.ActiveEntryNum != 4u) || (Dense0.ActiveSlots.Num() != 4)
				|| (Dense1.ActiveEntryNum != 3u) || (Dense1.ActiveSlots[2] != 0u)
				|| (Dense2.ActiveEntryNum != 4u))
			{
				return FALSE;
			}

			TArray<INT32> CompactLookup;
			CompactLookup.Add(0);
			CompactLookup.Add(-1);
			CompactLookup.Add(2);
			CompactLookup.Add(1);
			FSkeletalPaletteMapping Compact;
			if ((!BuildSkeletalPaletteMapping(Entries, CompactLookup, TRUE, TRUE, 0, 3, 4, Compact))
				|| (Compact.Mode != ESkeletalPaletteMappingMode::Compact)
				|| (Compact.ActiveEntryNum != 3u)
				|| (Compact.ActiveSlots[0] != 1u) || (Compact.ActiveSlots[1] != 0u)
				|| (Compact.ActiveSlots[2] != 1u) || (Compact.ActiveSlots[3] != 1u)
				|| (Compact.ResolvedSnapshotIndex[1] != -1)
				|| (Compact.ResolvedSnapshotIndex[3] != 1))
			{
				return FALSE;
			}

			FSkeletalPaletteMapping FailClosed;
			if ((BuildSkeletalPaletteMapping(Entries, CompactLookup, FALSE, TRUE, 0, 3, 4, FailClosed) != FALSE)
				|| (FailClosed.Mode != ESkeletalPaletteMappingMode::FailClosed)
				|| (FailClosed.ActiveEntryNum != 0u)
				|| (FailClosed.ActiveEntryIndices.Num() != 0))
			{
				return FALSE;
			}

			TArray<FSkeletalPaletteMappingEntry> InvalidEntries = Entries;
			FSkeletalPaletteMappingEntry Invalid;
			Invalid.BoneIndex = 0u;
			Invalid.UploadSlot = 9u;
			Invalid.BoneDepth = 0;
			InvalidEntries.Add(Invalid);
			FSkeletalPaletteMapping InvalidMapping;
			if ((!BuildSkeletalPaletteMapping(InvalidEntries, EmptyLookup, FALSE, FALSE, 0, 4, 4, InvalidMapping))
				|| (InvalidMapping.ActiveEntryNum != 4u))
			{
				return FALSE;
			}

			FSkeletalPaletteMapping DenseShort;
			if ((!BuildSkeletalPaletteMapping(Entries, EmptyLookup, FALSE, FALSE, 2, 3, 4, DenseShort))
				|| (DenseShort.ActiveEntryNum != 3u)
				|| (DenseShort.ResolvedSnapshotIndex[3] != -1))
			{
				return FALSE;
			}
			return TRUE;
		}

		BOOL32 CheckCompactRenderSnapshot()
		{
			ESkeleton* SkeletonResource = new ESkeleton(EString(PE_TEXT("SanitySnapshotSkeleton")));
			ESkeletonAnimation* AnimationResource = new ESkeletonAnimation(EString(PE_TEXT("SanitySnapshotAnimation")));
			if (!BuildThreeBoneChain(*SkeletonResource))
			{
				delete SkeletonResource;
				delete AnimationResource;
				return FALSE;
			}
			ESkeletonAnimationClip Clip(EString(PE_TEXT("Snapshot")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve LowerCurve(EString(PE_TEXT("Lower")));
			LowerCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 15.0f)));
			Clip.AnimationCurves.Add(LowerCurve);
			if (!AnimationResource->AddAnimationClip(Clip))
			{
				delete SkeletonResource;
				delete AnimationResource;
				return FALSE;
			}

			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanitySnapshotSkeleton"))
				, EString(PE_TEXT("SanitySnapshotSkeleton")));
			if (!SkeletonAsset.StorageResourceInternal([SkeletonResource]() -> ESkeleton* { return SkeletonResource; }))
			{
				delete AnimationResource;
				return FALSE;
			}
			ESkeletonAnimationAsset AnimationAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanitySnapshotAnimation"))
				, EString(PE_TEXT("SanitySnapshotAnimation")));
			if (!AnimationAsset.StorageResourceInternal([AnimationResource]() -> ESkeletonAnimation* { return AnimationResource; }))
			{
				return FALSE;
			}

			PSkeletalMeshComponent Component;
			Component.SetSkeletonAsset(&SkeletonAsset);
			if ((!Component.SetAnimationAsset(&AnimationAsset))
				|| (!Component.PlayAnimation(EString(PE_TEXT("Snapshot"))))
				|| (!Component.GetAnimInstance())
				|| (!Component.GetAnimInstance()->Update(0.1f)))
			{
				return FALSE;
			}

			FPrimitiveRenderSnapshot DenseSnapshot;
			if ((!Component.BuildRenderSnapshot(DenseSnapshot))
				|| (DenseSnapshot.BoneToRootMatrices.Num() != 3)
				|| (DenseSnapshot.BoneToRootSkeletonIndices.Num() != 0)
				|| (DenseSnapshot.AnimationBoneContainerVersion != 0u))
			{
				return FALSE;
			}

			Component.SetAnimationBoneLODDepth(1);
			if (!Component.GetAnimInstance()->Update(0.1f))
			{
				return FALSE;
			}
			FPrimitiveRenderSnapshot CompactSnapshot;
			if ((!Component.BuildRenderSnapshot(CompactSnapshot))
				|| (CompactSnapshot.BoneToRootMatrices.Num() != 2)
				|| (CompactSnapshot.BoneToRootSkeletonIndices.Num() != 2)
				|| (CompactSnapshot.BoneToRootSkeletonIndices[0] != 0)
				|| (CompactSnapshot.BoneToRootSkeletonIndices[1] != 1)
				|| (CompactSnapshot.AnimationBoneContainerVersion == 0u))
			{
				return FALSE;
			}
			const FBoneContainer& SnapshotContainer = Component.GetAnimInstance()->GetProxy().BoneContainer;
			if (!Component.GetBoneMemoryPool().HasValidCompactPose(SnapshotContainer.GetVersion()
				, SnapshotContainer.GetBoneNum()))
			{
				return FALSE;
			}

			const TArray<Matrix4x4>& PoolMatrices = Component.GetBoneMemoryPool().GetBoneToRootTransforms();
			if (PoolMatrices.Num() != 3)
			{
				return FALSE;
			}
			const Matrix4x4 SnapshotUpper = CompactSnapshot.BoneToRootMatrices[0].Transpose();
			const Matrix4x4 PoolUpper = PoolMatrices[0].Transpose();
			const Matrix4x4 SnapshotLower = CompactSnapshot.BoneToRootMatrices[1].Transpose();
			const Matrix4x4 PoolLower = PoolMatrices[1].Transpose();
			const BOOL32 bMatrixParity = ((IsVectorNearlyEqual(Vector3(SnapshotUpper._41, SnapshotUpper._42, SnapshotUpper._43)
					, Vector3(PoolUpper._41, PoolUpper._42, PoolUpper._43), 1.0e-3f))
				&& (IsVectorNearlyEqual(Vector3(SnapshotLower._41, SnapshotLower._42, SnapshotLower._43)
					, Vector3(PoolLower._41, PoolLower._42, PoolLower._43), 1.0e-3f))) ? TRUE : FALSE;
			if (bMatrixParity == FALSE)
			{
				return FALSE;
			}
			// Setting the same LOD level must be a no-op; otherwise sliders churn the container
			// and reset animation/root-motion state every frame.
			const UINT32 VersionBefore = Component.GetAnimInstance()->GetProxy().BoneContainer.GetVersion();
			Component.SetAnimationBoneLODLevel(1);
			if (Component.GetAnimInstance()->GetProxy().BoneContainer.GetVersion() != VersionBefore)
			{
				return FALSE;
			}
			// Returning to LOD0 must rebuild a dense full-skeleton snapshot.
			Component.SetAnimationBoneLODLevel(0);
			if (!Component.GetAnimInstance()->Update(0.1f))
			{
				return FALSE;
			}
			FPrimitiveRenderSnapshot DenseAgain;
			if ((!Component.BuildRenderSnapshot(DenseAgain))
				|| (DenseAgain.BoneToRootMatrices.Num() != 3)
				|| (DenseAgain.BoneToRootSkeletonIndices.Num() != 0)
				|| (DenseAgain.AnimationBoneContainerVersion != 0u))
			{
				return FALSE;
			}
			return TRUE;
		}

		BOOL32 CheckCompactPoseComponentPath()
		{			ESkeleton* SkeletonResource = new ESkeleton(EString(PE_TEXT("SanityCompactComponentSkeleton")));
			ESkeletonAnimation* AnimationResource = new ESkeletonAnimation(EString(PE_TEXT("SanityCompactComponentAnimation")));
			if (!BuildThreeBoneChain(*SkeletonResource))
			{
				delete SkeletonResource;
				delete AnimationResource;
				return FALSE;
			}
			ESkeletonAnimationClip Clip(EString(PE_TEXT("Compact")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve UpperCurve(EString(PE_TEXT("Upper")));
			UpperCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 0.0f)));
			Clip.AnimationCurves.Add(UpperCurve);
			EBoneAnimationCurve LowerCurve(EString(PE_TEXT("Lower")));
			LowerCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 15.0f)));
			Clip.AnimationCurves.Add(LowerCurve);
			EBoneAnimationCurve EndCurve(EString(PE_TEXT("End")));
			EndCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 20.0f)));
			Clip.AnimationCurves.Add(EndCurve);
			if (!AnimationResource->AddAnimationClip(Clip))
			{
				delete SkeletonResource;
				delete AnimationResource;
				return FALSE;
			}

			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityCompactComponentSkeleton"))
				, EString(PE_TEXT("SanityCompactComponentSkeleton")));
			if (!SkeletonAsset.StorageResourceInternal([SkeletonResource]() -> ESkeleton* { return SkeletonResource; }))
			{
				delete AnimationResource;
				return FALSE;
			}
			ESkeletonAnimationAsset AnimationAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityCompactComponentAnimation"))
				, EString(PE_TEXT("SanityCompactComponentAnimation")));
			if (!AnimationAsset.StorageResourceInternal([AnimationResource]() -> ESkeletonAnimation* { return AnimationResource; }))
			{
				return FALSE;
			}

			PSkeletalMeshComponent Component;
			Component.SetSkeletonAsset(&SkeletonAsset);
			if ((!Component.SetAnimationAsset(&AnimationAsset))
				|| (!Component.PlayAnimation(EString(PE_TEXT("Compact")))))
			{
				return FALSE;
			}
			Component.SetAnimationBoneLODDepth(1);
			if ((!Component.GetAnimInstance()) || (!Component.GetAnimInstance()->Update(0.1f)))
			{
				return FALSE;
			}
			// Lower is active and animated to z=15; End is depth 2 and must stay at its bind
			// local z=10, so its to-root position is 15 + 10 = 25.
			return ((IsVectorNearlyEqual(GetPoolBonePosition(Component.GetBoneMemoryPool(), 1)
					, Vector3(0.0f, 0.0f, 15.0f), 1.0e-2f))
				&& (IsVectorNearlyEqual(GetPoolBonePosition(Component.GetBoneMemoryPool(), 2)
					, Vector3(0.0f, 0.0f, 25.0f), 1.0e-2f))) ? TRUE : FALSE;
		}

		BOOL32 CheckCompactBoneToRoot()
		{
			// Reverse storage order: the child is at index 0 and its root at index 2. The
			// compact builder must walk the parent map, not assume parent < child.
			ESkeleton ReverseSkeleton(EString(PE_TEXT("SanityCompactToRootReverse")));
			TArray<SHORT> NoChildren;
			TArray<SHORT> MidChildren;
			MidChildren.Add(0);
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			if ((!AddSkeletonBone(ReverseSkeleton, EString(PE_TEXT("Leaf")), Vector3(0.0f, 0.0f, 5.0f), 1, NoChildren))
				|| (!AddSkeletonBone(ReverseSkeleton, EString(PE_TEXT("Mid")), Vector3(0.0f, 0.0f, 10.0f), 2, MidChildren))
				|| (!AddSkeletonBone(ReverseSkeleton, EString(PE_TEXT("Root")), Vector3(0.0f, 0.0f, 2.0f), -1, RootChildren)))
			{
				return FALSE;
			}
			TArray<BOOL32> ReverseMask;
			ReverseMask.SetNum(3);
			ReverseMask[0] = FALSE;
			ReverseMask[1] = TRUE;
			ReverseMask[2] = TRUE;
			FBoneContainer ReverseContainer;
			ReverseContainer.Initialize(&ReverseSkeleton, ReverseMask);
			if ((ReverseContainer.GetBoneNum() != 2)
				|| (ReverseContainer.GetCompactToSkeletonIndices()[0] != 1)
				|| (ReverseContainer.GetCompactToSkeletonIndices()[1] != 2)
				|| (ReverseContainer.GetCompactParentIndices()[0] != 1)
				|| (ReverseContainer.GetCompactParentIndices()[1] != -1))
			{
				return FALSE;
			}

			TArray<EBoneTransform> CompactPose;
			CompactPose.SetNum(2);
			CompactPose[0].Position = Vector3(3.0f, 0.0f, 4.0f);
			CompactPose[0].Rotation = Quaternion::Normalize(MakeQuaternion(Vector3::YVector(), 0.4f));
			CompactPose[0].Scaling = Vector3(2.0f, 1.5f, 1.0f);
			CompactPose[1].Position = Vector3(0.0f, 0.0f, 2.0f);
			CompactPose[1].Rotation = Quaternion::Normalize(MakeQuaternion(Vector3::ZVector(), 0.3f));
			CompactPose[1].Scaling = Vector3::One();

			const Vector3 RootPosition(10.0f, 20.0f, 0.0f);
			const Quaternion RootRotation = Quaternion::Normalize(MakeQuaternion(Vector3::ZVector(), 0.6f));
			const Vector3 RootScaling(1.1f, 0.9f, 1.2f);
			ESkeletonBoneMemoryPool Pool(&ReverseSkeleton);
			ESkeletonBoneMemoryPool DenseReference(&ReverseSkeleton);
			Pool.SetRootTransform(RootPosition, RootRotation, RootScaling);
			DenseReference.SetRootTransform(RootPosition, RootRotation, RootScaling);
			TArray<EBoneTransform>& DensePose = DenseReference.GetBoneRelativeTransforms();
			FillPoseWithBindPose(ReverseSkeleton, DensePose);
			DensePose[1] = CompactPose[0];
			DensePose[2] = CompactPose[1];
			DenseReference.RecursionToRootTransforms();

			if ((!Pool.BuildCompactPose(CompactPose, ReverseContainer.GetCompactParentIndices()
					, ReverseContainer.GetCompactToSkeletonIndices(), ReverseContainer.GetVersion()))
				|| (!Pool.HasValidCompactPose(ReverseContainer.GetVersion(), 2)))
			{
				return FALSE;
			}
			const TArray<Matrix4x4>& CompactMatrices = Pool.GetCompactBoneToRootTransforms();
			const TArray<Matrix4x4>& DenseMatrices = DenseReference.GetBoneToRootTransforms();
			for (INT32 CompactIndex = 0; CompactIndex < 2; CompactIndex++)
			{
				const INT32 SkeletonIndex = ReverseContainer.GetSkeletonBoneIndex(CompactIndex);
				if ((SkeletonIndex < 0) || (SkeletonIndex >= DenseMatrices.Num())
					|| (!IsMatrixNearlyEqual(CompactMatrices[CompactIndex], DenseMatrices[SkeletonIndex], 1.0e-4f)))
				{
					return FALSE;
				}
			}

			// A compact cache stays readable; asking for dense materializes the fallback.
			const TArray<EBoneTransform>& LazyPose = Pool.GetBoneRelativeTransforms();
			const TArray<Matrix4x4>& LazyMatrices = Pool.GetBoneToRootTransforms();
			if ((LazyPose.Num() != 3) || (LazyMatrices.Num() != 3)
				|| (!IsVectorNearlyEqual(LazyPose[1].Position, CompactPose[0].Position, 1.0e-5f))
				|| (!IsVectorNearlyEqual(LazyPose[2].Position, CompactPose[1].Position, 1.0e-5f))
				|| (!IsMatrixNearlyEqual(LazyMatrices[1], DenseMatrices[1], 1.0e-4f))
				|| (!IsMatrixNearlyEqual(LazyMatrices[2], DenseMatrices[2], 1.0e-4f)))
			{
				return FALSE;
			}

			// Invalid version / mapping must not publish a partial compact cache.
			ESkeletonBoneMemoryPool InvalidPool(&ReverseSkeleton);
			if (InvalidPool.BuildCompactPose(CompactPose, ReverseContainer.GetCompactParentIndices()
				, ReverseContainer.GetCompactToSkeletonIndices(), 0u))
			{
				return FALSE;
			}
			TArray<INT32> BadParents = ReverseContainer.GetCompactParentIndices();
			BadParents[0] = 2;
			if (InvalidPool.BuildCompactPose(CompactPose, BadParents
				, ReverseContainer.GetCompactToSkeletonIndices(), ReverseContainer.GetVersion()))
			{
				return FALSE;
			}

			// Interpolated compact locals rebuild the same matrices as a dense reference.
			TArray<EBoneTransform> BlendPose;
			BlendPose.SetNum(2);
			for (INT32 CompactIndex = 0; CompactIndex < 2; CompactIndex++)
			{
				const EBoneTransform& A = CompactPose[CompactIndex];
				const EBoneTransform& B = CompactPose[(CompactIndex + 1) % 2];
				BlendPose[CompactIndex].Position = Vector3::Lerp(A.Position, B.Position, 0.5f);
				BlendPose[CompactIndex].Rotation = Quaternion::SLerp(A.Rotation, B.Rotation, 0.5f);
				BlendPose[CompactIndex].Scaling = Vector3::Lerp(A.Scaling, B.Scaling, 0.5f);
			}
			ESkeletonBoneMemoryPool BlendReference(&ReverseSkeleton);
			BlendReference.SetRootTransform(RootPosition, RootRotation, RootScaling);
			TArray<EBoneTransform>& BlendDense = BlendReference.GetBoneRelativeTransforms();
			FillPoseWithBindPose(ReverseSkeleton, BlendDense);
			BlendDense[1] = BlendPose[0];
			BlendDense[2] = BlendPose[1];
			BlendReference.RecursionToRootTransforms();
			if (!Pool.RebuildCompactPoseFromLocals(BlendPose))
			{
				return FALSE;
			}
			for (INT32 CompactIndex = 0; CompactIndex < 2; CompactIndex++)
			{
				const INT32 SkeletonIndex = ReverseContainer.GetSkeletonBoneIndex(CompactIndex);
				if (!IsMatrixNearlyEqual(Pool.GetCompactBoneToRootTransforms()[CompactIndex]
					, BlendReference.GetBoneToRootTransforms()[SkeletonIndex], 1.0e-4f))
				{
					return FALSE;
				}
			}

			// Multi-root: both roots are seeded from the same pool root transform.
			ESkeleton MultiRootSkeleton(EString(PE_TEXT("SanityCompactToRootMulti")));
			TArray<SHORT> RootAChildren;
			RootAChildren.Add(1);
			TArray<SHORT> RootBChildren;
			RootBChildren.Add(3);
			if ((!AddSkeletonBone(MultiRootSkeleton, EString(PE_TEXT("RootA")), Vector3(0.0f, 0.0f, 1.0f), -1, RootAChildren))
				|| (!AddSkeletonBone(MultiRootSkeleton, EString(PE_TEXT("ChildA")), Vector3(0.0f, 0.0f, 5.0f), 0, NoChildren))
				|| (!AddSkeletonBone(MultiRootSkeleton, EString(PE_TEXT("RootB")), Vector3(4.0f, 0.0f, 0.0f), -1, RootBChildren))
				|| (!AddSkeletonBone(MultiRootSkeleton, EString(PE_TEXT("ChildB")), Vector3(0.0f, 0.0f, 6.0f), 2, NoChildren)))
			{
				return FALSE;
			}
			TArray<BOOL32> MultiMask;
			MultiMask.SetNum(4);
			MultiMask[0] = TRUE;
			MultiMask[1] = TRUE;
			MultiMask[2] = TRUE;
			MultiMask[3] = FALSE;
			FBoneContainer MultiContainer;
			MultiContainer.Initialize(&MultiRootSkeleton, MultiMask);
			TArray<EBoneTransform> MultiPose;
			MultiPose.SetNum(MultiContainer.GetBoneNum());
			for (INT32 CompactIndex = 0; CompactIndex < MultiPose.Num(); CompactIndex++)
			{
				const INT32 SkeletonIndex = MultiContainer.GetSkeletonBoneIndex(CompactIndex);
				const EBoneData& Bone = MultiRootSkeleton.GetBonePart()[SkeletonIndex];
				MultiPose[CompactIndex] = EBoneTransform(Bone.DefaultPosition, Bone.DefaultRotation, Bone.DefaultScaling);
				MultiPose[CompactIndex].Position.z += 1.0f;
			}
			ESkeletonBoneMemoryPool MultiPool(&MultiRootSkeleton);
			ESkeletonBoneMemoryPool MultiDense(&MultiRootSkeleton);
			MultiPool.SetRootTransform(RootPosition, RootRotation, RootScaling);
			MultiDense.SetRootTransform(RootPosition, RootRotation, RootScaling);
			TArray<EBoneTransform>& MultiDensePose = MultiDense.GetBoneRelativeTransforms();
			FillPoseWithBindPose(MultiRootSkeleton, MultiDensePose);
			for (INT32 CompactIndex = 0; CompactIndex < MultiPose.Num(); CompactIndex++)
			{
				MultiDensePose[MultiContainer.GetSkeletonBoneIndex(CompactIndex)] = MultiPose[CompactIndex];
			}
			MultiDense.RecursionToRootTransforms();
			if (!MultiPool.BuildCompactPose(MultiPose, MultiContainer.GetCompactParentIndices()
				, MultiContainer.GetCompactToSkeletonIndices(), MultiContainer.GetVersion()))
			{
				return FALSE;
			}
			for (INT32 CompactIndex = 0; CompactIndex < MultiPose.Num(); CompactIndex++)
			{
				const INT32 SkeletonIndex = MultiContainer.GetSkeletonBoneIndex(CompactIndex);
				if (!IsMatrixNearlyEqual(MultiPool.GetCompactBoneToRootTransforms()[CompactIndex]
					, MultiDense.GetBoneToRootTransforms()[SkeletonIndex], 1.0e-4f))
				{
					return FALSE;
				}
			}
			return TRUE;
		}

		BOOL32 CheckCompactPoseInterpolation()
		{
			ESkeleton* SkeletonResource = new ESkeleton(EString(PE_TEXT("SanityCompactInterpSkeleton")));
			ESkeletonAnimation* AnimationResource = new ESkeletonAnimation(EString(PE_TEXT("SanityCompactInterpAnimation")));
			if (!BuildThreeBoneChain(*SkeletonResource))
			{
				delete SkeletonResource;
				delete AnimationResource;
				return FALSE;
			}
			ESkeletonAnimationClip Clip(EString(PE_TEXT("Interp")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve LowerCurve(EString(PE_TEXT("Lower")));
			LowerCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
			LowerCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(0.0f, 0.0f, 20.0f)));
			Clip.AnimationCurves.Add(LowerCurve);
			if (!AnimationResource->AddAnimationClip(Clip))
			{
				delete SkeletonResource;
				delete AnimationResource;
				return FALSE;
			}

			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityCompactInterpSkeleton"))
				, EString(PE_TEXT("SanityCompactInterpSkeleton")));
			if (!SkeletonAsset.StorageResourceInternal([SkeletonResource]() -> ESkeleton* { return SkeletonResource; }))
			{
				delete AnimationResource;
				return FALSE;
			}
			ESkeletonAnimationAsset AnimationAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityCompactInterpAnimation"))
				, EString(PE_TEXT("SanityCompactInterpAnimation")));
			if (!AnimationAsset.StorageResourceInternal([AnimationResource]() -> ESkeletonAnimation* { return AnimationResource; }))
			{
				return FALSE;
			}

			struct FInterpComponent final : public PSkeletalMeshComponent
			{
				using PSkeletalMeshComponent::HandleAnimationTick;
			};
			FInterpComponent Component;
			Component.SetSkeletonAsset(&SkeletonAsset);
			if ((!Component.SetAnimationAsset(&AnimationAsset))
				|| (!Component.PlayAnimation(EString(PE_TEXT("Interp"))))
				|| (!Component.GetAnimInstance()))
			{
				return FALSE;
			}
			Component.SetAnimationBoneLODDepth(1);
			Component.SetAnimationUpdateRate(10.0f);
			Component.SetInterpolateAnimationUpdates(TRUE);

			// First tick is a pending step: it evaluates and captures the compact target.
			Component.HandleAnimationTick(0.05f);
			const FBoneContainer& Container = Component.GetAnimInstance()->GetProxy().BoneContainer;
			if (!Component.GetBoneMemoryPool().HasValidCompactPose(Container.GetVersion(), Container.GetBoneNum()))
			{
				return FALSE;
			}
			const TArray<EBoneTransform> FirstPose = Component.GetBoneMemoryPool().GetCompactLocalPose();
			// A full interval advances to the next target; a partial interval afterwards must
			// rebuild the compact matrices from the interpolated locals.
			Component.HandleAnimationTick(0.10f);
			const TArray<EBoneTransform> StepPose = Component.GetBoneMemoryPool().GetCompactLocalPose();
			Component.HandleAnimationTick(0.04f);
			if (!Component.GetBoneMemoryPool().HasValidCompactPose(Container.GetVersion(), Container.GetBoneNum()))
			{
				return FALSE;
			}
			const TArray<EBoneTransform>& InterpolatedPose = Component.GetBoneMemoryPool().GetCompactLocalPose();
			if ((InterpolatedPose.Num() != FirstPose.Num()) || (InterpolatedPose.Num() != StepPose.Num())
				|| (InterpolatedPose.Num() != Container.GetBoneNum()))
			{
				return FALSE;
			}
			BOOL32 bChanged = FALSE;
			for (INT32 CompactIndex = 0; CompactIndex < InterpolatedPose.Num(); CompactIndex++)
			{
				bChanged = ((EMath::Abs(InterpolatedPose[CompactIndex].Position.z
					- StepPose[CompactIndex].Position.z) > 1.0e-4f) ? TRUE : bChanged);
			}
			if (bChanged == FALSE)
			{
				return FALSE;
			}

			// Parity oracle: dense reference built from the same compact locals.
			ESkeletonBoneMemoryPool Reference(SkeletonResource);
			TArray<EBoneTransform>& ReferencePose = Reference.GetBoneRelativeTransforms();
			FillPoseWithBindPose(*SkeletonResource, ReferencePose);
			for (INT32 CompactIndex = 0; CompactIndex < InterpolatedPose.Num(); CompactIndex++)
			{
				ReferencePose[Container.GetSkeletonBoneIndex(CompactIndex)] = InterpolatedPose[CompactIndex];
			}
			Reference.RecursionToRootTransforms();
			const TArray<Matrix4x4>& CompactMatrices = Component.GetBoneMemoryPool().GetCompactBoneToRootTransforms();
			for (INT32 CompactIndex = 0; CompactIndex < InterpolatedPose.Num(); CompactIndex++)
			{
				const INT32 SkeletonIndex = Container.GetSkeletonBoneIndex(CompactIndex);
				if (!IsMatrixNearlyEqual(CompactMatrices[CompactIndex]
					, Reference.GetBoneToRootTransforms()[SkeletonIndex], 1.0e-4f))
				{
					return FALSE;
				}
			}
			return TRUE;
		}

		BOOL32 BuildMotionMatchingTestRig(ESkeleton& InOutSkeleton, ESkeletonAnimation& InOutAnimation
			, EAnimMotionDatabase*& OutDatabase, EString& OutError)
		{
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			RootChildren.Add(2);
			if ((!AddSkeletonBone(InOutSkeleton, EString(PE_TEXT("root")), Vector3::Zero(), -1, RootChildren))
				|| (!AddSkeletonBone(InOutSkeleton, EString(PE_TEXT("foot_l")), Vector3(10.0f, 10.0f, 0.0f), 0, TArray<SHORT>()))
				|| (!AddSkeletonBone(InOutSkeleton, EString(PE_TEXT("foot_r")), Vector3(-10.0f, 10.0f, 0.0f), 0, TArray<SHORT>())))
			{
				OutError = EString("Motion matching test skeleton could not be built.");
				return FALSE;
			}
			auto AddRootMotionClip = [&InOutAnimation](const EString& InName, FLOAT InEndX) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("root")));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(InEndX, 0.0f, 0.0f)));
				Clip.AnimationCurves.Add(RootCurve);
				SetTestRootMotionProfile(Clip, EString(PE_TEXT("root")));
				return InOutAnimation.AddAnimationClip(Clip);
			};
			auto AddTurnClip = [&InOutAnimation](const EString& InName, FLOAT InYawRadians) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("root")));
				RootCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(0.0f, Quaternion::Identity()));
				RootCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(30.0f
					, MakeQuaternion(Vector3::ZVector(), InYawRadians)));
				Clip.AnimationCurves.Add(RootCurve);
				SetTestRootMotionProfile(Clip, EString(PE_TEXT("root"))
					, EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_NONE
					, EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_YAW
					, Vector3(0.0f, 0.0f, 1.0f));
				return InOutAnimation.AddAnimationClip(Clip);
			};
			if ((!AddRootMotionClip(EString(PE_TEXT("WalkF")), 100.0f))
				|| (!AddRootMotionClip(EString(PE_TEXT("WalkB")), -100.0f))
				|| (!AddRootMotionClip(EString(PE_TEXT("Idle")), 0.0f))
				|| (!AddTurnClip(EString(PE_TEXT("TurnL")), EMath::DegreesToRadians(90.0f)))
				|| (!AddTurnClip(EString(PE_TEXT("TurnR")), -EMath::DegreesToRadians(90.0f))))
			{
				OutError = EString("Motion matching test clips could not be built.");
				return FALSE;
			}
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityMMDB\",\"Skeleton\":\"SanityMMSkeleton\",\"SampleRate\":10.0,"
				"\"RootBone\":\"root\",\"FootBones\":[\"foot_l\",\"foot_r\"],"
				"\"FootContactUpAxis\":[0.0,0.0,1.0],\"GroundAxisX\":[1.0,0.0,0.0],"
				"\"GroundAxisY\":[0.0,1.0,0.0],\"PelvisBone\":\"pelvis\",\"TurnBone\":\"root\","
				"\"TrajectoryOffsets\":[0.2,0.4,0.6],"
				"\"Weights\":{\"RootVelocity\":1.0,\"Trajectory\":1.0,\"FootPosition\":0.0,"
				"\"FootVelocity\":0.0,\"TurnRate\":0.5,\"OneShotEntry\":10.0,\"Continuity\":0.0},"
				"\"Clips\":["
				"{\"Animation\":\"SanityMMAnim\",\"Clip\":\"WalkF\"},"
				"{\"Animation\":\"SanityMMAnim\",\"Clip\":\"WalkB\"},"
				"{\"Animation\":\"SanityMMAnim\",\"Clip\":\"Idle\"},"
				"{\"Animation\":\"SanityMMAnim\",\"Clip\":\"TurnL\",\"Loop\":false},"
				"{\"Animation\":\"SanityMMAnim\",\"Clip\":\"TurnR\",\"Loop\":false}]}"));
			OutDatabase = BuildTransientMotionDatabase(Json, OutError);
			return ((OutDatabase != nullptr) ? TRUE : FALSE);
		}

		BOOL32 CheckMotionTrajectoryInput()
		{
			FAnimTrajectory Trajectory;
			BuildDesiredTrajectory(Vector3(100.0f, 20.0f, 0.0f), Trajectory, 1.25f);
			if ((Trajectory.Samples.Num() != 3)
				|| (!IsVectorNearlyEqual(Trajectory.DesiredVelocity, Vector3(100.0f, 20.0f, 0.0f), 1.0e-4f))
				|| (EMath::Abs(Trajectory.DesiredYawRate - 1.25f) > 1.0e-4f))
			{
				return FALSE;
			}
			const FLOAT ExpectedTimes[3] = { 0.2f, 0.4f, 0.6f };
			const FLOAT YawRate = 1.25f;
			for (INT32 SampleIndex = 0; SampleIndex < Trajectory.Samples.Num(); SampleIndex++)
			{
				const FAnimTrajectorySample& Sample = Trajectory.Samples[SampleIndex];
				const FLOAT Angle = YawRate * ExpectedTimes[SampleIndex];
				const FLOAT SinAngle = EMath::Sin(Angle);
				const FLOAT CosAngle = EMath::Cos(Angle);
				const Vector3 ExpectedPosition(
					((100.0f * SinAngle) + (20.0f * (CosAngle - 1.0f))) / YawRate,
					((100.0f * (1.0f - CosAngle)) + (20.0f * SinAngle)) / YawRate,
					0.0f);
				const Vector3 ExpectedVelocity(
					(100.0f * CosAngle) - (20.0f * SinAngle),
					(100.0f * SinAngle) + (20.0f * CosAngle),
					0.0f);
				if ((EMath::Abs(Sample.Time - ExpectedTimes[SampleIndex]) > 1.0e-4f)
					|| (!IsVectorNearlyEqual(Sample.Position, ExpectedPosition, 1.0e-3f))
					|| (!IsVectorNearlyEqual(Sample.Velocity, ExpectedVelocity, 1.0e-3f)))
				{
					return FALSE;
				}
			}
			return TRUE;
		}

		BOOL32 CheckMotionDatabaseJson()
		{
			const EString ValidJson(PE_TEXT(
				"{\"Name\":\"SanityMMJson\",\"Skeleton\":\"Skeleton\",\"SampleRate\":30.0,"
				"\"RootBone\":\"root\",\"FootBones\":[\"foot_l\",\"foot_r\"],"
				"\"TrajectoryOffsets\":[0.2,0.4,0.6],"
				"\"Clips\":[{\"Animation\":\"Anim\",\"Clip\":\"Clip\",\"Loop\":false,\"Role\":\"Start\"},"
				"{\"Animation\":\"Anim\",\"Clip\":\"Clip2\"}]}"));
			EString Error;
			EAnimMotionDatabase* Database = BuildTransientMotionDatabase(ValidJson, Error);
			if ((!Database) || (!Database->IsValid()) || (Database->Clips.Num() != 2)
				|| (Database->Clips[0].AnimationAssetName != EString(PE_TEXT("Anim")))
				|| (Database->Clips[0].bLoop != FALSE)
				|| (Database->Clips[0].Role != EMotionDatabaseClipRole::Start)
				|| (Database->Clips[1].bLoop == FALSE)
				|| (Database->Clips[1].Role != EMotionDatabaseClipRole::Auto)
				|| (Database->FootBones.Num() != 2) || (Database->TrajectoryOffsets.Num() != 3))
			{
				delete Database;
				return FALSE;
			}
			delete Database;

			if (BuildTransientMotionDatabase(PE_TEXT("{\"Name\":\"Bad\",\"Clips\":[]}"), Error))
			{
				return FALSE;
			}
			if (BuildTransientMotionDatabase(PE_TEXT(
				"{\"Name\":\"Bad\",\"Skeleton\":\"Skeleton\",\"Clips\":[]}"), Error))
			{
				return FALSE;
			}
			if (BuildTransientMotionDatabase(PE_TEXT(
				"{\"Name\":\"Bad\",\"Skeleton\":\"Skeleton\",\"TrajectoryOffsets\":[0.2,0.4],"
				"\"Clips\":[{\"Animation\":\"Anim\",\"Clip\":\"Clip\"}]}"), Error))
			{
				return FALSE;
			}
			return TRUE;
		}

		BOOL32 CheckMotionDatabaseValidation()
		{
			const EString ValidJson(PE_TEXT(
				"{\"Name\":\"SanityMMValidate\",\"Skeleton\":\"Skeleton\",\"SampleRate\":30.0,"
				"\"RootBone\":\"root\",\"FootBones\":[\"ball_l\",\"ball_r\"],"
				"\"FootContactHeight\":10.0,\"FootContactSpeed\":80.0,"
				"\"TrajectoryOffsets\":[0.2,0.4,0.6],"
				"\"Weights\":{\"RootVelocity\":1.0,\"Trajectory\":1.0,\"FootPosition\":2.0,"
				"\"FootVelocity\":0.2,\"Contact\":0.5,\"Continuity\":0.1},"
				"\"Clips\":[{\"Animation\":\"Anim\",\"Clip\":\"Clip\"}]}"));
			EString Error;
			EAnimMotionDatabase* Database = BuildTransientMotionDatabase(ValidJson, Error);
			if (!Database)
			{
				return FALSE;
			}
			TArray<FMotionDatabaseValidationIssue> Issues;
			Database->CollectValidationIssues(Issues);
			BOOL32 bValidClean = TRUE;
			for (INT32 IssueIndex = 0; IssueIndex < Issues.Num(); IssueIndex++)
			{
				if (Issues[IssueIndex].bFatal != FALSE)
				{
					bValidClean = FALSE;
				}
			}
			delete Database;
			if (bValidClean == FALSE)
			{
				return FALSE;
			}

			const EString InvalidJson(PE_TEXT(
				"{\"Name\":\"SanityMMValidateBad\",\"Skeleton\":\"Skeleton\",\"SampleRate\":30.0,"
				"\"RootBone\":\"root\",\"FootBones\":[\"ball_l\",\"ball_r\"],"
				"\"TrajectoryOffsets\":[0.2,0.4,0.6],"
				"\"Weights\":{\"Contact\":-1.0},"
				"\"Clips\":[{\"Animation\":\"Anim\",\"Clip\":\"Clip\",\"Role\":\"Start\"},"
				"{\"Animation\":\"Anim\",\"Clip\":\"Clip\"}]}"));
			Database = BuildTransientMotionDatabase(InvalidJson, Error);
			if (!Database)
			{
				return FALSE;
			}
			Database->CollectValidationIssues(Issues);
			BOOL32 bSawBadWeight = FALSE;
			BOOL32 bSawDuplicate = FALSE;
			BOOL32 bSawRoleLoop = FALSE;
			for (INT32 IssueIndex = 0; IssueIndex < Issues.Num(); IssueIndex++)
			{
				if (Issues[IssueIndex].Field == EString(PE_TEXT("Weights.Contact")))
				{
					bSawBadWeight = TRUE;
				}
				if ((Issues[IssueIndex].Field.Left(6u) == EString(PE_TEXT("Clips[")))
					&& (Issues[IssueIndex].Message.Find(EString(PE_TEXT("duplicates"))) >= 0))
				{
					bSawDuplicate = TRUE;
				}
				if ((Issues[IssueIndex].Field == EString(PE_TEXT("Clips[0].Role")))
					&& (Issues[IssueIndex].Message.Find(EString(PE_TEXT("Loop=false"))) >= 0))
				{
					bSawRoleLoop = TRUE;
				}
			}
			delete Database;
			return ((bSawBadWeight != FALSE) && (bSawDuplicate != FALSE)
				&& (bSawRoleLoop != FALSE)) ? TRUE : FALSE;
		}

		BOOL32 CheckMotionDatabaseEditorDocument()
		{
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityDB\",\"Skeleton\":\"SanitySkeleton\",\"SampleRate\":30.0,"
				"\"RootBone\":\"root\",\"FootBones\":[\"foot_l\",\"foot_r\"],"
				"\"FootLockBones\":[\"foot_l\",\"foot_r\"],\"FootLockEnabled\":true,"
				"\"FootPlacementEnabled\":true,\"PelvisBone\":\"pelvis\","
				"\"TrajectoryOffsets\":[0.2,0.4,0.6],"
				"\"Weights\":{\"RootVelocity\":1.0,\"Trajectory\":1.0,\"FootPosition\":0.0,"
				"\"FootVelocity\":0.0,\"Contact\":0.5,\"Continuity\":0.1},"
				"\"Clips\":[{\"Animation\":\"A\",\"Clip\":\"Idle\"},{\"Animation\":\"A\",\"Clip\":\"Walk\"}]}"));
			EString Error;
			EAnimMotionDatabase* Resource = BuildTransientMotionDatabase(Json, Error);
			if (!Resource)
			{
				return FALSE;
			}
			const EString AssetPath(EBaseSettings::ENGINE_MOTION_DATABASE_PATH);
			const EString AssetName(PE_TEXT("SanityMotionDatabaseEditor"));
			EMotionDatabaseAsset Asset(AssetPath, AssetName, AssetName);
			if ((!Asset.StorageResourceInternal([Resource]() -> EAnimMotionDatabase* { return Resource; }))
				|| (!Asset.InitResource()))
			{
				return FALSE;
			}

			FMotionDatabaseDocument Document;
			if ((!Document.Initialize(AssetPath + AssetName + EString(PE_TEXT(".PAsset"))
				, AssetName, &Asset, Error))
				|| (Document.Kind != EAnimationDocumentKind::MOTION_DATABASE)
				|| (!Document.GetDraftDatabase())
				|| (Document.GetDraftDatabase()->Clips.Num() != 2)
				|| (Document.PublishedAsset != &Asset)
				|| (Document.DraftJson != Json))
			{
				return FALSE;
			}

			TArray<FLOAT> NewOffsets;
			NewOffsets.Add(0.1f);
			NewOffsets.Add(0.3f);
			NewOffsets.Add(0.5f);
			TArray<FLOAT> InvalidOffsets;
			InvalidOffsets.Add(0.5f);
			InvalidOffsets.Add(0.4f);
			InvalidOffsets.Add(0.6f);
			const UINT64 Revision0 = Document.GetDraftRevision();
			if ((!Document.SetWeightField(EString(PE_TEXT("Contact")), 0.75f, Error))
				|| (!Document.SetBoolField(EString(PE_TEXT("Inertialization")), TRUE, Error))
				|| (!Document.SetFloatField(EString(PE_TEXT("FootGroundTraceDistance")), 120.0f, Error))
				|| (!Document.SetFloatField(EString(PE_TEXT("FootGroundMaxStep")), 18.0f, Error))
				|| (!Document.SetStringField(EString(PE_TEXT("PelvisBone")), EString(PE_TEXT("hips")), Error))
				|| (!Document.SetFloatField(EString(PE_TEXT("FootPlacementMaxPelvisOffset")), 14.0f, Error))
				|| (!Document.SetFloatField(EString(PE_TEXT("FootRollWeight")), 0.5f, Error))
				|| (!Document.SetVector3Field(EString(PE_TEXT("FootContactUpAxis"))
					, Vector3(0.0f, 1.0f, 0.0f), Error))
				|| (!Document.SetFloatArrayField(EString(PE_TEXT("TrajectoryOffsets"))
					, NewOffsets, Error)))
			{
				return FALSE;
			}
			EAnimMotionDatabase* Draft = Document.GetDraftDatabase();
			if ((!Draft) || (EMath::Abs(Draft->Weights.Contact - 0.75f) > 1.0e-4f)
				|| (Draft->bInertializationEnabled == FALSE)
				|| (EMath::Abs(Draft->FootGroundTraceDistance - 120.0f) > 1.0e-4f)
				|| (EMath::Abs(Draft->FootGroundMaxStep - 18.0f) > 1.0e-4f)
				|| (Draft->PelvisBone != EString(PE_TEXT("hips")))
				|| (EMath::Abs(Draft->FootPlacementMaxPelvisOffset - 14.0f) > 1.0e-4f)
				|| (EMath::Abs(Draft->FootRollWeight - 0.5f) > 1.0e-4f)
				|| (EMath::Abs(Draft->FootContactUpAxis.y - 1.0f) > 1.0e-4f)
				|| (Draft->TrajectoryOffsets.Num() != 3)
				|| (EMath::Abs(Draft->TrajectoryOffsets[0] - 0.1f) > 1.0e-4f)
				|| (Document.GetDraftRevision() == Revision0))
			{
				return FALSE;
			}

			if ((!Document.AddClip(EString(PE_TEXT("B")), EString(PE_TEXT("Run")), Error))
				|| (!Document.UpdateClip(2, EString(PE_TEXT("B")), EString(PE_TEXT("Sprint")), Error))
				|| (!Document.MoveClip(2, -1, Error))
				|| (Document.GetDraftDatabase()->Clips.Num() != 3)
				|| (Document.GetDraftDatabase()->Clips[1].ClipName != EString(PE_TEXT("Sprint")))
				|| (!Document.DeleteClip(1, Error))
				|| (Document.GetDraftDatabase()->Clips.Num() != 2)
				|| (!Document.DeleteClip(0, Error))
				|| (Document.GetDraftDatabase()->Clips.Num() != 1))
			{
				return FALSE;
			}
			const UINT64 RevisionBeforeInvalid = Document.GetDraftRevision();
			const EString JsonBeforeInvalid = Document.DraftJson;
			if ((Document.DeleteClip(0, Error) != FALSE)
				|| (Document.GetDraftDatabase()->Clips.Num() != 1)
				|| (Document.GetDraftRevision() != RevisionBeforeInvalid)
				|| (Document.DraftJson != JsonBeforeInvalid)
				|| (Document.SetFloatArrayField(EString(PE_TEXT("TrajectoryOffsets"))
					, InvalidOffsets, Error) != FALSE)
				|| (Document.DraftJson != JsonBeforeInvalid)
				|| (Document.CommitSourceText(EString(PE_TEXT("{\"Name\":\"Broken\"}")), Error) != FALSE)
				|| (Document.DraftJson != JsonBeforeInvalid))
			{
				return FALSE;
			}

			// Foot placement without foot lock is a tuning warning, not a structural failure.
			if ((!Document.SetBoolField(EString(PE_TEXT("FootLockEnabled")), FALSE, Error))
				|| (Document.Diagnostics.HasWarnings() == FALSE))
			{
				return FALSE;
			}

			const EMotionDatabaseAsset* OldPublished = static_cast<const EMotionDatabaseAsset*>(Document.PublishedAsset);
			const EAnimMotionDatabase* OldResource = (OldPublished ? OldPublished->GetStoragedResource() : nullptr);
			if ((!OldResource) || (!Document.Apply(Error))
				|| (Document.PublishedAsset == OldPublished)
				|| (!OldPublished->GetStoragedResource())
				|| (Document.AppliedJson != Document.DraftJson)
				|| (Document.BaselineJson == Document.DraftJson))
			{
				return FALSE;
			}

			if ((!Document.Save(Error))
				|| (Document.BaselineJson != Document.DraftJson)
				|| (Document.IsDirty() != FALSE)
				|| (!EFileHelper::IsFileExists(AssetPath + AssetName + EString(PE_TEXT(".PAsset")))))
			{
				return FALSE;
			}
			{
				FAnimationDocumentManager OpenedManager;
				FMotionDatabaseDocument* Opened = OpenedManager.OpenMotionDatabase(Document.AssetPath, Error);
				if ((!Opened) || (Opened->Kind != EAnimationDocumentKind::MOTION_DATABASE)
					|| (!Opened->GetDraftDatabase()))
				{
					return FALSE;
				}
			}

			Document.Commands.BeginTransaction(Document.CaptureSnapshot());
			if ((!Document.SetFloatField(EString(PE_TEXT("SampleRate")), 60.0f, Error))
				|| (!Document.SetWeightField(EString(PE_TEXT("Continuity")), 0.25f, Error)))
			{
				Document.Commands.CancelTransaction();
				return FALSE;
			}
			Document.Commands.CommitTransaction(Document.CaptureSnapshot());
			FEditorSnapshot Restored;
			if ((!Document.Commands.Undo(Document.CaptureSnapshot(), Restored)))
			{
				return FALSE;
			}
			Document.RestoreSnapshot(Restored);
			Document.RefreshDerived();
			if ((!Document.GetDraftDatabase())
				|| (EMath::Abs(Document.GetDraftDatabase()->SampleRate - 30.0f) > 1.0e-4f))
			{
				return FALSE;
			}
			if ((!Document.Commands.Redo(Document.CaptureSnapshot(), Restored)))
			{
				return FALSE;
			}
			Document.RestoreSnapshot(Restored);
			Document.RefreshDerived();
			const BOOL32 bRedoOk = ((Document.GetDraftDatabase())
				&& (EMath::Abs(Document.GetDraftDatabase()->SampleRate - 60.0f) <= 1.0e-4f)
				&& (EMath::Abs(Document.GetDraftDatabase()->Weights.Continuity - 0.25f) <= 1.0e-4f)) ? TRUE : FALSE;
			EFileHelper::DeleteFile(AssetPath + AssetName + EString(PE_TEXT(".PAsset")));
			return bRedoOk;
		}

		BOOL32 CheckFootContactClassification()
		{
			constexpr INT32 FrameNum = 24;
			TArray<Vector3> Left;
			TArray<Vector3> Right;
			Left.SetNum(FrameNum);
			Right.SetNum(FrameNum);
			for (INT32 FrameIndex = 0; FrameIndex < FrameNum; FrameIndex++)
			{
				Left[FrameIndex] = Vector3::Zero();
				const FLOAT RightHeight = (((FrameIndex >= 5) && (FrameIndex < 10)) ? 15.0f : 0.0f);
				Right[FrameIndex] = Vector3(0.0f, RightHeight, 0.0f);
			}
			TArray<FMotionDatabaseFootContact> Contacts;
			ClassifyFootContacts(Left, Right, Vector3::YVector(), 30.0f, 1.0f, 30.0f, Contacts);
			if ((Contacts.Num() != FrameNum)
				|| ((Contacts[0].Mask & 1u) == 0u) || ((Contacts[23].Mask & 1u) == 0u)
				|| ((Contacts[0].Mask & 2u) == 0u) || ((Contacts[20].Mask & 2u) == 0u)
				|| ((Contacts[7].Mask & 2u) != 0u)
				|| (EMath::Abs(Contacts[0].Phase[0]) > 1.0e-3f)
				|| (EMath::Abs(Contacts[23].Phase[0] - 1.0f) > 1.0e-3f)
				|| (Contacts[7].Phase[1] >= 0.0f))
			{
				return FALSE;
			}
			// A one-frame low spike is noise, not a contact run.
			TArray<Vector3> SparseRight;
			SparseRight.SetNum(FrameNum);
			for (INT32 FrameIndex = 0; FrameIndex < FrameNum; FrameIndex++)
			{
				SparseRight[FrameIndex] = Vector3(0.0f, (FrameIndex == 12) ? 0.0f : 20.0f, 0.0f);
			}
			TArray<FMotionDatabaseFootContact> SparseContacts;
			ClassifyFootContacts(Left, SparseRight, Vector3::YVector(), 30.0f, 1.0f, 30.0f, SparseContacts);
			return (((SparseContacts.Num() == FrameNum) && ((SparseContacts[12].Mask & 2u) == 0u)) ? TRUE : FALSE);
		}

		BOOL32 CheckMotionMatchingTopCandidates()
		{
			FMotionDatabaseBakedData BakedData;
			BakedData.FeatureNum = MotionDatabaseFeatureNum;
			constexpr INT32 FrameNum = 6;
			BakedData.Frames.SetNum(FrameNum);
			BakedData.Features.SetNum(FrameNum * MotionDatabaseFeatureNum);
			for (INT32 FeatureIndex = 0; FeatureIndex < BakedData.Features.Num(); FeatureIndex++)
			{
				BakedData.Features[FeatureIndex] = 0.0f;
			}
			for (INT32 FrameIndex = 0; FrameIndex < FrameNum; FrameIndex++)
			{
				FMotionDatabaseFrame& Frame = BakedData.Frames[FrameIndex];
				Frame.ClipIndex = 0;
				Frame.Time = static_cast<FLOAT>(FrameIndex) * 0.1f;
				Frame.FeatureOffset = static_cast<UINT32>(FrameIndex * MotionDatabaseFeatureNum);
				Frame.Contact.Mask = ((FrameIndex == 1) ? 1u : 0u);
			}

			EAnimMotionDatabase Database;
			Database.Weights.RootVelocity = 1.0f;
			Database.Weights.Trajectory = 0.0f;
			Database.Weights.FootPosition = 0.0f;
			Database.Weights.FootVelocity = 0.0f;
			Database.Weights.TurnRate = 0.0f;
			Database.Weights.Contact = 0.0f;
			Database.Weights.Continuity = 0.0f;
			FMotionSearchQuery Query;
			Query.Features.SetNum(MotionDatabaseFeatureNum);
			for (INT32 FeatureIndex = 0; FeatureIndex < Query.Features.Num(); FeatureIndex++)
			{
				Query.Features[FeatureIndex] = 0.0f;
			}
			Query.Features[0] = 10.0f;
			Query.CurrentClipIndex = -1;
			Query.FootContactMask = 1u;
			FMotionSearchResult Result = FAnimMotionDatabaseSearch::FindBest(BakedData, Database, Query);
			if ((Result.CandidateNum != FMotionSearchResult::MaxCandidateNum)
				|| (Result.Candidates[0].FrameIndex != 0)
				|| (Result.Candidates[0].Cost <= 0.0f))
			{
				return FALSE;
			}
			for (INT32 CandidateIndex = 0; CandidateIndex < Result.CandidateNum; CandidateIndex++)
			{
				const FMotionSearchCandidate& Candidate = Result.Candidates[CandidateIndex];
				const FLOAT Sum = Candidate.RootCost + Candidate.TrajectoryCost
					+ Candidate.FootPositionCost + Candidate.FootVelocityCost
					+ Candidate.TurnRateCost + Candidate.EntryCost
					+ Candidate.ContactCost + Candidate.ContinuityCost;
				if (EMath::Abs(Sum - Candidate.Cost) > 1.0e-3f)
				{
					return FALSE;
				}
				if ((CandidateIndex > 0)
					&& (Candidate.Cost < Result.Candidates[CandidateIndex - 1].Cost))
				{
					return FALSE;
				}
			}
			// Contact weight is a multiplicative penalty: the frame matching the query's planted
			// foot must beat the otherwise identical frame that reports a swing.
			FMotionDatabaseFeatureWeights Override = Database.Weights;
			Override.Contact = 1.0f;
			Result = FAnimMotionDatabaseSearch::FindBest(BakedData, Database, Query, &Override);
			return ((Result.Candidates[0].FrameIndex == 1)
				&& (Result.Candidates[0].ContactCost <= 1.0e-4f)) ? TRUE : FALSE;
		}

		BOOL32 CheckMotionMatchingFootLock()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityFootLockSkeleton")));
			TArray<SHORT> UpperChildren;
			UpperChildren.Add(1);
			TArray<SHORT> LowerChildren;
			LowerChildren.Add(2);
			TArray<SHORT> FootChildren;
			FootChildren.Add(3);
			if ((!AddSkeletonBone(Skeleton, EString(PE_TEXT("Thigh")), Vector3(0.0f, 0.0f, 0.0f), -1, UpperChildren))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("Calf")), Vector3(0.0f, 0.0f, 10.0f), 0, LowerChildren))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("Foot")), Vector3(0.0f, 0.0f, 10.0f), 1, FootChildren))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("Ball")), Vector3(0.0f, 0.0f, 5.0f), 2, TArray<SHORT>())))
			{
				return FALSE;
			}
			INT32 UpperIndex = -1;
			INT32 LowerIndex = -1;
			INT32 EndIndex = -1;
			if ((!ResolveFootLockChain(Skeleton, 2, UpperIndex, LowerIndex, EndIndex))
				|| (UpperIndex != 0) || (LowerIndex != 1) || (EndIndex != 2))
			{
				PE_LOG_ERROR(EString(PE_TEXT("FootLock detail chain: ")) + ToString(UpperIndex)
					+ EString(PE_TEXT("/")) + ToString(LowerIndex) + EString(PE_TEXT("/")) + ToString(EndIndex));
				return FALSE;
			}

			Vector3 Target(0.0f, 0.0f, 0.0f);
			FAnimRootMotionDelta RootMotion;
			RootMotion.bHasDelta = TRUE;
			RootMotion.DeltaPosition = Vector3(10.0f, 0.0f, 0.0f);
			RootMotion.DeltaRotation = Quaternion::Identity();
			AdvanceFootLockTarget(Target, RootMotion);
			if (!IsVectorNearlyEqual(Target, Vector3(-10.0f, 0.0f, 0.0f), 1.0e-3f))
			{
				PE_LOG_ERROR(EString(PE_TEXT("FootLock detail target: ")) + ToString(Target.x)
					+ EString(PE_TEXT(",")) + ToString(Target.y) + EString(PE_TEXT(",")) + ToString(Target.z));
				return FALSE;
			}

			FAnimPose Pose;
			Pose.ResetToDefault(Skeleton);
			FAnimEvaluateContext Context;
			Context.Skeleton = &Skeleton;
			FTwoBoneIKSettings Settings;
			Settings.UpperBoneIndex = UpperIndex;
			Settings.LowerBoneIndex = LowerIndex;
			Settings.EndBoneIndex = EndIndex;
			Settings.TargetLocation = Vector3(5.0f, 0.0f, 10.0f);
			Settings.PoleLocation = Vector3(0.0f, 0.0f, 10.0f);
			Settings.bUsePole = TRUE;
			if (!ApplyTwoBoneIKToPose(Context, Settings, 1.0f, Pose))
			{
				PE_LOG_ERROR(EString(PE_TEXT("FootLock detail solve returned false.")));
				return FALSE;
			}
			const Vector3 SolvedEnd = EAnimPoseMath::GetBoneComponentPosition(Skeleton
				, Pose.LocalTransforms, EndIndex);
			if (Vector3::Distance(SolvedEnd, Settings.TargetLocation) > 0.5f)
			{
				PE_LOG_ERROR(EString(PE_TEXT("FootLock detail solve distance: ")) + ToString(Vector3::Distance(SolvedEnd, Settings.TargetLocation))
					+ EString(PE_TEXT(" end=")) + ToString(SolvedEnd.x) + EString(PE_TEXT(",")) + ToString(SolvedEnd.y)
					+ EString(PE_TEXT(",")) + ToString(SolvedEnd.z));
				return FALSE;
			}

			FAnimPose Unchanged;
			Unchanged.CopyFrom(Pose);
			const BOOL32 bZeroWeightSolved = ApplyTwoBoneIKToPose(Context, Settings, 0.0f, Unchanged);
			if ((bZeroWeightSolved != FALSE)
				|| (Vector3::Distance(EAnimPoseMath::GetBoneComponentPosition(Skeleton
					, Unchanged.LocalTransforms, EndIndex), SolvedEnd) > 1.0e-4f))
			{
				PE_LOG_ERROR(EString(PE_TEXT("FootLock detail zero weight.")));
				return FALSE;
			}
			return TRUE;
		}

		BOOL32 CheckMotionMatchingFootPlacement()
		{
			FLOAT PlacedHeight = 0.0f;
			if ((ResolveFootGroundHeight(10.0f, 20.0f, 15.0f, PlacedHeight) == FALSE)
				|| (EMath::Abs(PlacedHeight - 20.0f) > 1.0e-4f))
			{
				PE_LOG_ERROR(EString(PE_TEXT("FootPlacement detail ground snap: "))
					+ EString::FromFloat(PlacedHeight));
				return FALSE;
			}
			// A sample exactly on the step budget is still accepted.
			if ((ResolveFootGroundHeight(10.0f, 25.0f, 15.0f, PlacedHeight) == FALSE)
				|| (EMath::Abs(PlacedHeight - 25.0f) > 1.0e-4f))
			{
				PE_LOG_ERROR(EString(PE_TEXT("FootPlacement detail budget edge: "))
					+ EString::FromFloat(PlacedHeight));
				return FALSE;
			}
			// Beyond the budget the reference height is kept so the foot does not snap to a
			// distant floor (or a ceiling above it).
			PlacedHeight = 10.0f;
			if ((ResolveFootGroundHeight(10.0f, 26.0f, 15.0f, PlacedHeight) != FALSE)
				|| (EMath::Abs(PlacedHeight - 10.0f) > 1.0e-4f))
			{
				PE_LOG_ERROR(EString(PE_TEXT("FootPlacement detail over budget: "))
					+ EString::FromFloat(PlacedHeight));
				return FALSE;
			}
			// Downward steps use the same budget.
			if ((ResolveFootGroundHeight(20.0f, 6.0f, 15.0f, PlacedHeight) == FALSE)
				|| (EMath::Abs(PlacedHeight - 6.0f) > 1.0e-4f))
			{
				PE_LOG_ERROR(EString(PE_TEXT("FootPlacement detail down step: "))
					+ EString::FromFloat(PlacedHeight));
				return FALSE;
			}
			if (ResolveFootGroundHeight(10.0f, 12.0f, -1.0f, PlacedHeight) != FALSE)
			{
				PE_LOG_ERROR(EString(PE_TEXT("FootPlacement detail negative budget accepted.")));
				return FALSE;
			}

			if ((EMath::Abs(ResolveFootPlacementPelvisOffset(5.0f, 12.0f) - 5.0f) > 1.0e-4f)
				|| (EMath::Abs(ResolveFootPlacementPelvisOffset(30.0f, 12.0f) - 12.0f) > 1.0e-4f)
				|| (EMath::Abs(ResolveFootPlacementPelvisOffset(-30.0f, 12.0f) + 12.0f) > 1.0e-4f)
				|| (EMath::Abs(ResolveFootPlacementPelvisOffset(5.0f, -1.0f)) > 1.0e-4f))
			{
				PE_LOG_ERROR(EString(PE_TEXT("FootPlacement detail pelvis clamp: "))
					+ EString::FromFloat(ResolveFootPlacementPelvisOffset(30.0f, 12.0f)));
				return FALSE;
			}

			constexpr FLOAT Degree = 0.0174532925f;
			const Vector3 FootUp = Vector3::YVector();
			const Vector3 TiltedNormal = Vector3::Normalize(Vector3(0.0f, 1.0f, 0.5773503f));
			const Quaternion FullRoll = ResolveFootRollDelta(FootUp, TiltedNormal, 30.0f * Degree);
			const Vector3 FullRolledUp = Vector3::Normalize(QuaternionTransformVector(FullRoll, FootUp));
			if (Vector3::Dot(FullRolledUp, TiltedNormal) < 0.9999f)
			{
				PE_LOG_ERROR(EString(PE_TEXT("FootPlacement detail roll align: "))
					+ EString::FromFloat(Vector3::Dot(FullRolledUp, TiltedNormal)));
				return FALSE;
			}
			const Quaternion CappedRoll = ResolveFootRollDelta(FootUp, TiltedNormal, 10.0f * Degree);
			const Vector3 CappedUp = Vector3::Normalize(QuaternionTransformVector(CappedRoll, FootUp));
			const FLOAT CappedAngle = ::acosf(EMath::Clamp(Vector3::Dot(CappedUp, FootUp)
				, -1.0f, 1.0f));
			if (EMath::Abs(CappedAngle - 10.0f * Degree) > 0.01f)
			{
				PE_LOG_ERROR(EString(PE_TEXT("FootPlacement detail roll cap: "))
					+ EString::FromFloat(CappedAngle / Degree));
				return FALSE;
			}
			// Degenerate inputs must stay finite instead of producing NaNs.
			const Quaternion ZeroUpRoll = ResolveFootRollDelta(Vector3::Zero(), TiltedNormal
				, 30.0f * Degree);
			const Quaternion ZeroNormalRoll = ResolveFootRollDelta(FootUp, Vector3::Zero()
				, 30.0f * Degree);
			const Quaternion FlippedRoll = ResolveFootRollDelta(FootUp, Vector3(0.0f, -1.0f, 0.0f)
				, 30.0f * Degree);
			const FLOAT RollValues[16] =
			{
				ZeroUpRoll.x, ZeroUpRoll.y, ZeroUpRoll.z, ZeroUpRoll.w,
				ZeroNormalRoll.x, ZeroNormalRoll.y, ZeroNormalRoll.z, ZeroNormalRoll.w,
				FlippedRoll.x, FlippedRoll.y, FlippedRoll.z, FlippedRoll.w,
				FullRoll.x, FullRoll.y, FullRoll.z, FullRoll.w,
			};
			for (INT32 ValueIndex = 0; ValueIndex < 16; ValueIndex++)
			{
				if (!EMath::IsFinite(RollValues[ValueIndex]))
				{
					PE_LOG_ERROR(EString(PE_TEXT("FootPlacement detail non-finite roll at "))
						+ EString::FromInt(ValueIndex));
					return FALSE;
				}
			}
			const Vector3 FlippedUp = Vector3::Normalize(QuaternionTransformVector(FlippedRoll
				, FootUp));
			const FLOAT FlippedAngle = ::acosf(EMath::Clamp(Vector3::Dot(FlippedUp, FootUp)
				, -1.0f, 1.0f));
			if (EMath::Abs(FlippedAngle - 30.0f * Degree) > 0.01f)
			{
				PE_LOG_ERROR(EString(PE_TEXT("FootPlacement detail flipped cap: "))
					+ EString::FromFloat(FlippedAngle / Degree));
				return FALSE;
			}
			return TRUE;
		}

		BOOL32 CheckInertializationMath()
		{
			FAnimPose Source;
			Source.Reset(1);
			Source.bValid = TRUE;
			Source.LocalTransforms[0].Position = Vector3(10.0f, 0.0f, 0.0f);
			Source.LocalTransforms[0].Rotation = Quaternion::Identity();
			Source.LocalTransforms[0].Scaling = Vector3::One();
			FAnimCurveValue SourceCurve;
			SourceCurve.Name = EString(PE_TEXT("C"));
			SourceCurve.Value = 1.0f;
			Source.Curves.Add(SourceCurve);

			FAnimPose Target;
			Target.Reset(1);
			Target.bValid = TRUE;
			Target.LocalTransforms[0].Position = Vector3(20.0f, 0.0f, 0.0f);
			Target.LocalTransforms[0].Rotation = Quaternion::Identity();
			Target.LocalTransforms[0].Scaling = Vector3::One();
			FAnimCurveValue TargetCurve;
			TargetCurve.Name = EString(PE_TEXT("C"));
			TargetCurve.Value = 0.5f;
			Target.Curves.Add(TargetCurve);
			Target.RootMotion.bHasDelta = TRUE;
			Target.RootMotion.DeltaPosition = Vector3(1.0f, 0.0f, 0.0f);

			TArray<EBoneTransform> Velocity;
			Velocity.SetNum(1);
			Velocity[0].Position = Vector3(20.0f, 0.0f, 0.0f);
			Velocity[0].Rotation = Quaternion::Identity();
			Velocity[0].Scaling = Vector3::Zero();

			FAnimInertializationBlend Blend;
			Blend.Begin(Source, Target, Velocity, 0.2f);
			if (Blend.IsActive() == FALSE)
			{
				return FALSE;
			}
			FAnimPose Out;
			Blend.Apply(Target, Out);
			if ((!IsVectorNearlyEqual(Out.LocalTransforms[0].Position, Source.LocalTransforms[0].Position, 1.0e-3f))
				|| (EMath::Abs(Out.Curves[0].Value - 0.5f) > 1.0e-4f)
				|| (!Out.RootMotion.bHasDelta))
			{
				return FALSE;
			}
			Blend.Advance(0.1f);
			Blend.Apply(Target, Out);
			// Hermite: P(0.5)=0.5, Q(0.5)=0.125; offset = -10*0.5 + 20*0.2*0.125 = -4.5, so 15.5.
			if (!IsVectorNearlyEqual(Out.LocalTransforms[0].Position, Vector3(15.5f, 0.0f, 0.0f), 1.0e-3f))
			{
				return FALSE;
			}
			Blend.Advance(0.1f);
			if (Blend.IsActive() != FALSE)
			{
				return FALSE;
			}
			Blend.Apply(Target, Out);
			if (!IsVectorNearlyEqual(Out.LocalTransforms[0].Position, Target.LocalTransforms[0].Position, 1.0e-3f))
			{
				return FALSE;
			}

			// Pose size mismatch must leave the helper inactive so callers can fall back.
			FAnimPose WideTarget;
			WideTarget.Reset(2);
			WideTarget.bValid = TRUE;
			FAnimInertializationBlend Invalid;
			Invalid.Begin(Source, WideTarget, Velocity, 0.2f);
			if (Invalid.IsActive() != FALSE)
			{
				return FALSE;
			}
			return TRUE;
		}

		BOOL32 CheckInertializationVelocityContinuity()
		{
			FAnimPose Source;
			Source.Reset(2);
			Source.bValid = TRUE;
			Source.LocalTransforms[0].Position = Vector3(10.0f, 0.0f, 0.0f);
			Source.LocalTransforms[1].Position = Vector3(10.0f, 0.0f, 0.0f);
			FAnimPose Target;
			Target.Reset(2);
			Target.bValid = TRUE;
			Target.LocalTransforms[0].Position = Vector3(20.0f, 0.0f, 0.0f);
			Target.LocalTransforms[1].Position = Vector3(20.0f, 0.0f, 0.0f);
			TArray<EBoneTransform> Velocity;
			Velocity.SetNum(2);
			Velocity[0].Position = Vector3(20.0f, 0.0f, 0.0f);
			Velocity[1].Position = Vector3(20.0f, 0.0f, 0.0f);

			FAnimInertializationBlend Blend;
			Blend.Begin(Source, Target, Velocity, 0.2f);
			FAnimPose Out;
			Blend.Apply(Target, Out);
			if (!IsVectorNearlyEqual(Out.LocalTransforms[0].Position, Source.LocalTransforms[0].Position
				, 1.0e-3f))
			{
				return FALSE;
			}
			Blend.Advance(0.001f);
			Blend.Apply(Target, Out);
			// The first sample must continue at the source velocity, not at the old
			// -(3*d0/T) slope: 10 + 20*0.001.
			if (EMath::Abs(Out.LocalTransforms[0].Position.x - 10.02f) > 0.01f)
			{
				return FALSE;
			}

			TArray<INT32> ExcludedBones;
			ExcludedBones.Add(0);
			FAnimInertializationBlend RootBlend;
			RootBlend.Begin(Source, Target, Velocity, 0.2f, &ExcludedBones);
			RootBlend.Apply(Target, Out);
			if ((EMath::Abs(Out.LocalTransforms[0].Position.x - 20.0f) > 1.0e-3f)
				|| (EMath::Abs(Out.LocalTransforms[1].Position.x - 10.0f) > 1.0e-3f))
			{
				return FALSE;
			}
			RootBlend.Advance(0.1f);
			RootBlend.Apply(Target, Out);
			return ((EMath::Abs(Out.LocalTransforms[0].Position.x - 20.0f) > 1.0e-3f) ? FALSE
				: ((EMath::Abs(Out.LocalTransforms[1].Position.x - 15.5f) <= 1.0e-3f) ? TRUE : FALSE));
		}

		BOOL32 CheckInertializationAngularVelocity()
		{
			TArray<EBoneTransform> Previous;
			TArray<EBoneTransform> Current;
			Previous.SetNum(1);
			Current.SetNum(1);
			Previous[0] = EBoneTransform::Identity();
			Current[0] = EBoneTransform::Identity();
			Current[0].Position = Vector3(10.0f, 0.0f, 0.0f);
			Current[0].Rotation = MakeQuaternion(Vector3::YVector()
				, EMath::DegreesToRadians(90.0f));
			TArray<EBoneTransform> Velocity;
			TArray<Vector3> AngularVelocity;
			EAnimPoseMath::ComputePoseVelocity(Previous, Current, 0.5f, Velocity, AngularVelocity);
			if ((Velocity.Num() != 1) || (AngularVelocity.Num() != 1)
				|| (EMath::Abs(Velocity[0].Position.x - 20.0f) > 1.0e-3f)
				|| (EMath::Abs(AngularVelocity[0].y - 3.14159265f) > 1.0e-3f)
				|| (EMath::Abs(AngularVelocity[0].x) > 1.0e-3f)
				|| (EMath::Abs(AngularVelocity[0].z) > 1.0e-3f))
			{
				return FALSE;
			}

			FAnimPose Source;
			Source.Reset(1);
			Source.bValid = TRUE;
			FAnimPose Target;
			Target.Reset(1);
			Target.bValid = TRUE;
			TArray<Vector3> StartAngularVelocity;
			StartAngularVelocity.Add(Vector3(0.0f, 3.14159265f, 0.0f));
			FAnimInertializationBlend Blend;
			Blend.Begin(Source, Target, TArray<EBoneTransform>(), 0.2f, nullptr
				, &StartAngularVelocity);
			FAnimPose Out;
			Blend.Apply(Target, Out);
			Blend.Advance(0.1f);
			Blend.Apply(Target, Out);
			const FLOAT Angle = 2.0f * EMath::ACos(EMath::Clamp(Out.LocalTransforms[0].Rotation.w
				, -1.0f, 1.0f));
			const FLOAT ExpectedAngle = 3.14159265f * 0.2f * 0.125f;
			return ((EMath::Abs(Angle - ExpectedAngle) <= 1.0e-3f) ? TRUE : FALSE);
		}

		BOOL32 CheckAnimationInstanceBaseClipInertialization()
		{
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			ESkeleton* SkeletonResource = new ESkeleton(EString(PE_TEXT("SanityBaseInertiaSkeleton")));
			BOOL32 bOk = AddSkeletonBone(*SkeletonResource, EString(PE_TEXT("Root"))
				, Vector3(0.0f, 0.0f, 0.0f), -1, RootChildren);
			bOk = bOk && AddSkeletonBone(*SkeletonResource, EString(PE_TEXT("Child"))
				, Vector3(0.0f, 0.0f, 10.0f), 0, TArray<SHORT>());
			if (!bOk)
			{
				delete SkeletonResource;
				return FALSE;
			}
			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity"))
				, EString(PE_TEXT("SanityBaseInertiaSkeleton"))
				, EString(PE_TEXT("SanityBaseInertiaSkeleton")));
			if (!SkeletonAsset.StorageResourceInternal([SkeletonResource]() -> ESkeleton* { return SkeletonResource; }))
			{
				return FALSE;
			}

			ESkeletonAnimation* AnimationResource = new ESkeletonAnimation(EString(PE_TEXT("SanityBaseInertiaAnimation")));
			auto AddClip = [AnimationResource](const EString& InName, FLOAT InZ) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve Curve(EString(PE_TEXT("Child")));
				Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, InZ)));
				Clip.AnimationCurves.Add(Curve);
				return AnimationResource->AddAnimationClip(Clip);
			};
			if ((!AddClip(EString(PE_TEXT("InertiaA")), 10.0f))
				|| (!AddClip(EString(PE_TEXT("InertiaB")), 30.0f)))
			{
				delete AnimationResource;
				return FALSE;
			}
			ESkeletonAnimationAsset AnimationAsset(EString(PE_TEXT("Sanity"))
				, EString(PE_TEXT("SanityBaseInertiaAnimation"))
				, EString(PE_TEXT("SanityBaseInertiaAnimation")));
			if (!AnimationAsset.StorageResourceInternal([AnimationResource]() -> ESkeletonAnimation* { return AnimationResource; }))
			{
				return FALSE;
			}

			PSkeletalMeshComponent Component;
			Component.SetSkeletonAsset(&SkeletonAsset);
			if ((!Component.SetAnimationAsset(&AnimationAsset))
				|| (!Component.PlayAnimation(EString(PE_TEXT("InertiaA")), TRUE, 1.0f, 0.0f)))
			{
				return FALSE;
			}
			EAnimInstance* Instance = Component.GetAnimInstance();
			if ((!Instance) || (!Instance->Update(0.1f)))
			{
				return FALSE;
			}
			Component.SetBaseClipInertializationEnabled(TRUE);
			if (!Component.PlayAnimation(EString(PE_TEXT("InertiaB")), TRUE, 1.0f, 0.2f))
			{
				return FALSE;
			}
			if (!Instance->Update(0.1f))
			{
				return FALSE;
			}
			const TArray<EBoneTransform>& InertialPose = Component.GetBoneMemoryPool().GetBoneRelativeTransforms();
			const FLOAT InertialMidZ = ((InertialPose.Num() > 1) ? InertialPose[1].Position.z : -1.0f);
			// Hermite midpoint keeps half the source offset: 10 -> 20 -> 30.
			const BOOL32 bInertialActive = Instance->IsBaseClipInertializing();
			if (!Instance->Update(0.11f))
			{
				return FALSE;
			}
			const TArray<EBoneTransform>& EndPose = Component.GetBoneMemoryPool().GetBoneRelativeTransforms();
			const FLOAT InertialEndZ = ((EndPose.Num() > 1) ? EndPose[1].Position.z : -1.0f);
			// Disabled: the same transition must be the authored linear crossfade.
			Instance->SetBaseClipInertializationEnabled(FALSE);
			if (!Component.PlayAnimation(EString(PE_TEXT("InertiaA")), TRUE, 1.0f, 0.2f)
				|| (!Instance->Update(0.1f)))
			{
				return FALSE;
			}
			const TArray<EBoneTransform>& LinearPose = Component.GetBoneMemoryPool().GetBoneRelativeTransforms();
			const FLOAT LinearMidZ = ((LinearPose.Num() > 1) ? LinearPose[1].Position.z : -1.0f);
			return ((bInertialActive != FALSE)
				&& (InertialMidZ > 19.0f) && (InertialMidZ < 21.0f)
				&& (EMath::Abs(InertialEndZ - 30.0f) <= 0.05f)
				&& (EMath::Abs(LinearMidZ - 20.0f) <= 0.1f)) ? TRUE : FALSE;
		}

		BOOL32 CheckGraphBlendListInertialization()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityGraphInertiaSkeleton")));
			if (!BuildThreeBoneChain(Skeleton))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityGraphInertiaAnimation")));
			auto AddClip = [&Animation](const EString& InName, FLOAT InZ) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve Curve(EString(PE_TEXT("Lower")));
				Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, InZ)));
				Clip.AnimationCurves.Add(Curve);
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddClip(EString(PE_TEXT("BlendA")), 10.0f))
				|| (!AddClip(EString(PE_TEXT("BlendB")), 30.0f)))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}

			auto RunGraph = [&](BOOL32 bInertialize, FLOAT& OutStartZ, FLOAT& OutMidZ, FLOAT& OutEndZ
				, BOOL32& bOutNotifyBoth, BOOL32& bOutNotifyTargetOnly) -> BOOL32
			{
				EAnimationClipPlayer PlayerA;
				EAnimationClipPlayer PlayerB;
				PlayerA.SetClip(Animation.GetAnimationClip(0), 0);
				PlayerB.SetClip(Animation.GetAnimationClip(1), 1);
				PlayerA.Play();
				PlayerB.Play();
				FAnimNode_SequencePlayer NodeA;
				FAnimNode_SequencePlayer NodeB;
				NodeA.Initialize(PlayerA, Binding);
				NodeB.Initialize(PlayerB, Binding);

				EAnimGraphNode Authored;
				Authored.Name = EString(PE_TEXT("Base"));
				Authored.Type = EAnimGraphNodeType::BlendList;
				Authored.Weight = 0.0f;
				Authored.bBlendListInertialization = bInertialize;
				Authored.BlendTime = 0.2f;
				FAnimParameterBlock Parameters;
				FAnimNode_Graph BlendNode;
				if (!BlendNode.Configure(Authored, &Skeleton, &Binding, &Parameters))
				{
					return FALSE;
				}

				FAnimGraphInstance Graph;
				Graph.SetBoneNum(Skeleton.GetBoneCount());
				const INT32 PoseA = Graph.AllocatePose();
				const INT32 PoseB = Graph.AllocatePose();
				const INT32 PoseOut = Graph.AllocatePose();
				NodeA.SetPoseIndex(PoseA);
				NodeB.SetPoseIndex(PoseB);
				TArray<INT32> Inputs;
				Inputs.Add(PoseA);
				Inputs.Add(PoseB);
				BlendNode.SetPoseIndex(PoseOut);
				BlendNode.SetInputPoseIndices(Inputs);
				Graph.AddNode(&NodeA);
				Graph.AddNode(&NodeB);
				Graph.AddNode(&BlendNode);
				Graph.SetOutputPoseIndex(PoseOut);

				FAnimEvaluateContext EvaluateContext;
				EvaluateContext.Skeleton = &Skeleton;
				EvaluateContext.Binding = &Binding;
				FAnimUpdateContext UpdateContext;
				UpdateContext.DeltaSeconds = 0.1f;
				Graph.Update(UpdateContext);
				Graph.Evaluate(EvaluateContext);

				Authored.Weight = 1.0f;
				Graph.Update(UpdateContext);
				const FAnimPose& StartPose = Graph.Evaluate(EvaluateContext);
				OutStartZ = ((StartPose.LocalTransforms.Num() > 1) ? StartPose.LocalTransforms[1].Position.z : -1.0f);
				TArray<FLOAT> NotifyWeights;
				BlendNode.DistributeNotifyWeight(1.0f, NotifyWeights);
				FLOAT AWeight = 0.0f;
				FLOAT BWeight = 0.0f;
				bOutNotifyBoth = ((TryGetNotifyWeight(NotifyWeights, PoseA, AWeight) != FALSE)
					&& (TryGetNotifyWeight(NotifyWeights, PoseB, BWeight) != FALSE)
					&& (AWeight >= 0.999f) && (BWeight >= 0.999f)) ? TRUE : FALSE;
				bOutNotifyTargetOnly = ((TryGetNotifyWeight(NotifyWeights, PoseB, BWeight) != FALSE)
					&& (BWeight >= 0.999f) && (!HasNotifyWeight(NotifyWeights, PoseA))) ? TRUE : FALSE;

				Graph.Update(UpdateContext);
				const FAnimPose& MidPose = Graph.Evaluate(EvaluateContext);
				OutMidZ = ((MidPose.LocalTransforms.Num() > 1) ? MidPose.LocalTransforms[1].Position.z : -1.0f);
				UpdateContext.DeltaSeconds = 0.2f;
				Graph.Update(UpdateContext);
				const FAnimPose& EndPose = Graph.Evaluate(EvaluateContext);
				OutEndZ = ((EndPose.LocalTransforms.Num() > 1) ? EndPose.LocalTransforms[1].Position.z : -1.0f);
				return TRUE;
			};

			FLOAT InertialStart = 0.0f;
			FLOAT InertialMid = 0.0f;
			FLOAT InertialEnd = 0.0f;
			BOOL32 bNotifyBoth = FALSE;
			BOOL32 bNotifyTargetOnly = FALSE;
			if (!RunGraph(TRUE, InertialStart, InertialMid, InertialEnd, bNotifyBoth, bNotifyTargetOnly))
			{
				return FALSE;
			}
			FLOAT LinearStart = 0.0f;
			FLOAT LinearMid = 0.0f;
			FLOAT LinearEnd = 0.0f;
			BOOL32 bLinearNotifyBoth = FALSE;
			BOOL32 bLinearNotify = FALSE;
			if (!RunGraph(FALSE, LinearStart, LinearMid, LinearEnd, bLinearNotifyBoth, bLinearNotify))
			{
				return FALSE;
			}
			return ((EMath::Abs(InertialStart - 10.0f) <= 0.05f)
				&& (InertialMid > 19.0f) && (InertialMid < 21.0f)
				&& (EMath::Abs(InertialEnd - 30.0f) <= 0.05f)
				&& (bNotifyBoth != FALSE)
				&& (bLinearNotify != FALSE)
				&& (EMath::Abs(LinearStart - 30.0f) <= 0.05f)
				&& (EMath::Abs(LinearEnd - 30.0f) <= 0.05f)) ? TRUE : FALSE;
		}

		BOOL32 CheckGraphBlendListNInputInertialization()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityBlendStackInertiaSkeleton")));
			if (!BuildThreeBoneChain(Skeleton))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityBlendStackInertiaAnimation")));
			auto AddClip = [&Animation](const EString& InName, FLOAT InZ) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("Upper")));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, InZ * 10.0f)));
				Clip.AnimationCurves.Add(RootCurve);
				EBoneAnimationCurve Curve(EString(PE_TEXT("Lower")));
				Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, InZ)));
				Clip.AnimationCurves.Add(Curve);
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddClip(EString(PE_TEXT("StackA")), 10.0f))
				|| (!AddClip(EString(PE_TEXT("StackB")), 20.0f))
				|| (!AddClip(EString(PE_TEXT("StackC")), 40.0f)))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}

			EAnimationClipPlayer PlayerA;
			EAnimationClipPlayer PlayerB;
			EAnimationClipPlayer PlayerC;
			PlayerA.SetClip(Animation.GetAnimationClip(0), 0);
			PlayerB.SetClip(Animation.GetAnimationClip(1), 1);
			PlayerC.SetClip(Animation.GetAnimationClip(2), 2);
			PlayerA.Play();
			PlayerB.Play();
			PlayerC.Play();
			FAnimNode_SequencePlayer NodeA;
			FAnimNode_SequencePlayer NodeB;
			FAnimNode_SequencePlayer NodeC;
			NodeA.Initialize(PlayerA, Binding);
			NodeB.Initialize(PlayerB, Binding);
			NodeC.Initialize(PlayerC, Binding);

			TArray<FAnimParameterInit> ParameterInits;
			const CHAR* WeightNames[3] = { "W0", "W1", "W2" };
			for (INT32 WeightIndex = 0; WeightIndex < 3; WeightIndex++)
			{
				FAnimParameterInit Init;
				Init.Name = EString(WeightNames[WeightIndex]);
				Init.Type = EAnimParameterValueType::Float;
				Init.DefaultFloat = 0.0f;
				ParameterInits.Add(Init);
			}
			FAnimParameterBlock Parameters;
			Parameters.Initialize(ParameterInits);

			EAnimGraphNode Authored;
			Authored.Name = EString(PE_TEXT("Stack"));
			Authored.Type = EAnimGraphNodeType::BlendList;
			Authored.InputWeightParameters.Add(EString(PE_TEXT("W0")));
			Authored.InputWeightParameters.Add(EString(PE_TEXT("W1")));
			Authored.InputWeightParameters.Add(EString(PE_TEXT("W2")));
			Authored.bBlendListInertialization = TRUE;
			Authored.BlendTime = 0.2f;
			FAnimNode_Graph BlendNode;
			if (!BlendNode.Configure(Authored, &Skeleton, &Binding, &Parameters))
			{
				return FALSE;
			}

			FAnimGraphInstance Graph;
			Graph.SetBoneNum(Skeleton.GetBoneCount());
			const INT32 PoseA = Graph.AllocatePose();
			const INT32 PoseB = Graph.AllocatePose();
			const INT32 PoseC = Graph.AllocatePose();
			const INT32 PoseOut = Graph.AllocatePose();
			NodeA.SetPoseIndex(PoseA);
			NodeB.SetPoseIndex(PoseB);
			NodeC.SetPoseIndex(PoseC);
			TArray<INT32> Inputs;
			Inputs.Add(PoseA);
			Inputs.Add(PoseB);
			Inputs.Add(PoseC);
			BlendNode.SetPoseIndex(PoseOut);
			BlendNode.SetInputPoseIndices(Inputs);
			Graph.AddNode(&NodeA);
			Graph.AddNode(&NodeB);
			Graph.AddNode(&NodeC);
			Graph.AddNode(&BlendNode);
			Graph.SetOutputPoseIndex(PoseOut);

			FAnimEvaluateContext EvaluateContext;
			EvaluateContext.Skeleton = &Skeleton;
			EvaluateContext.Binding = &Binding;
			FAnimUpdateContext UpdateContext;
			UpdateContext.DeltaSeconds = 0.1f;

			auto GetLowerZ = [](const FAnimPose& InPose) -> FLOAT
			{
				return ((InPose.LocalTransforms.Num() > 1) ? InPose.LocalTransforms[1].Position.z : -1.0f);
			};
			auto GetUpperZ = [](const FAnimPose& InPose) -> FLOAT
			{
				return ((InPose.LocalTransforms.Num() > 0) ? InPose.LocalTransforms[0].Position.z : -1.0f);
			};

			Parameters.SetFloat(EString(PE_TEXT("W0")), 1.0f);
			Parameters.SetFloat(EString(PE_TEXT("W1")), 0.0f);
			Parameters.SetFloat(EString(PE_TEXT("W2")), 0.0f);
			Graph.Update(UpdateContext);
			const FLOAT StartZ = GetLowerZ(Graph.Evaluate(EvaluateContext));
			if (EMath::Abs(StartZ - 10.0f) > 0.05f)
			{
				return FALSE;
			}

			Parameters.SetFloat(EString(PE_TEXT("W0")), 0.0f);
			Parameters.SetFloat(EString(PE_TEXT("W1")), 0.5f);
			Parameters.SetFloat(EString(PE_TEXT("W2")), 0.5f);
			Graph.Update(UpdateContext);
			const FAnimPose& InertiaStartPose = Graph.Evaluate(EvaluateContext);
			const FLOAT InertiaStartZ = GetLowerZ(InertiaStartPose);
			const FLOAT InertiaStartUpperZ = GetUpperZ(InertiaStartPose);
			TArray<FLOAT> NotifyWeights;
			BlendNode.DistributeNotifyWeight(1.0f, NotifyWeights);
			FLOAT NotifyA = 0.0f;
			FLOAT NotifyB = 0.0f;
			FLOAT NotifyC = 0.0f;
			const BOOL32 bNotifyNInput = ((TryGetNotifyWeight(NotifyWeights, PoseA, NotifyA) != FALSE)
				&& (TryGetNotifyWeight(NotifyWeights, PoseB, NotifyB) != FALSE)
				&& (TryGetNotifyWeight(NotifyWeights, PoseC, NotifyC) != FALSE)
				&& (EMath::Abs(NotifyA - 1.0f) < 1.0e-3f)
				&& (EMath::Abs(NotifyB - 0.5f) < 1.0e-3f)
				&& (EMath::Abs(NotifyC - 0.5f) < 1.0e-3f)) ? TRUE : FALSE;

			Graph.Update(UpdateContext);
			const FAnimPose& InertiaMidPose = Graph.Evaluate(EvaluateContext);
			const FLOAT InertiaMidZ = GetLowerZ(InertiaMidPose);
			const FLOAT InertiaMidUpperZ = GetUpperZ(InertiaMidPose);
			UpdateContext.DeltaSeconds = 0.2f;
			Graph.Update(UpdateContext);
			const FAnimPose& InertiaEndPose = Graph.Evaluate(EvaluateContext);
			const FLOAT InertiaEndZ = GetLowerZ(InertiaEndPose);
			const FLOAT InertiaEndUpperZ = GetUpperZ(InertiaEndPose);
			return ((EMath::Abs(InertiaStartZ - 10.0f) <= 0.05f)
				&& (InertiaMidZ > 10.0f) && (InertiaMidZ < 30.0f)
				&& (EMath::Abs(InertiaEndZ - 30.0f) <= 0.05f)
				&& (EMath::Abs(InertiaStartUpperZ - 300.0f) <= 0.05f)
				&& (EMath::Abs(InertiaMidUpperZ - 300.0f) <= 0.05f)
				&& (EMath::Abs(InertiaEndUpperZ - 300.0f) <= 0.05f)
				&& (bNotifyNInput != FALSE)) ? TRUE : FALSE;
		}

		BOOL32 CheckGraphBlendListPhaseSync()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityBlendStackPhaseSkeleton")));
			if (!BuildThreeBoneChain(Skeleton))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityBlendStackPhaseAnimation")));
			auto AddClip = [&Animation](const EString& InName, FLOAT InDurationTicks) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = InDurationTicks;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve Curve(EString(PE_TEXT("Lower")));
				Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
				Clip.AnimationCurves.Add(Curve);
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddClip(EString(PE_TEXT("PhaseA")), 30.0f))
				|| (!AddClip(EString(PE_TEXT("PhaseB")), 60.0f))
				|| (!AddClip(EString(PE_TEXT("PhaseC")), 90.0f)))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}

			auto RunPhaseCase = [&](BOOL32 bSyncPhases, BOOL32& bOutSynced) -> BOOL32
			{
				EAnimationClipPlayer PlayerA;
				EAnimationClipPlayer PlayerB;
				EAnimationClipPlayer PlayerC;
				PlayerA.SetClip(Animation.GetAnimationClip(0), 0);
				PlayerB.SetClip(Animation.GetAnimationClip(1), 1);
				PlayerC.SetClip(Animation.GetAnimationClip(2), 2);
				PlayerA.SetLoopMode(ANIMATION_LOOP_REPEAT);
				PlayerB.SetLoopMode(ANIMATION_LOOP_REPEAT);
				PlayerC.SetLoopMode(ANIMATION_LOOP_REPEAT);
				PlayerA.Play();
				PlayerB.Play();
				PlayerC.Play();
				PlayerA.SetPositionSeconds(0.1f);
				PlayerB.SetPositionSeconds(0.4f);
				PlayerC.SetPositionSeconds(1.8f);
				FAnimNode_SequencePlayer NodeA;
				FAnimNode_SequencePlayer NodeB;
				FAnimNode_SequencePlayer NodeC;
				NodeA.Initialize(PlayerA, Binding);
				NodeB.Initialize(PlayerB, Binding);
				NodeC.Initialize(PlayerC, Binding);

				EAnimGraphNode Authored;
				Authored.Name = EString(PE_TEXT("PhaseStack"));
				Authored.Type = EAnimGraphNodeType::BlendList;
				Authored.InputWeights.Add(0.2f);
				Authored.InputWeights.Add(0.3f);
				Authored.InputWeights.Add(0.5f);
				Authored.bBlendListPhaseSync = bSyncPhases;
				FAnimParameterBlock Parameters;
				FAnimNode_Graph BlendNode;
				if (!BlendNode.Configure(Authored, &Skeleton, &Binding, &Parameters))
				{
					return FALSE;
				}

				FAnimGraphInstance Graph;
				Graph.SetBoneNum(Skeleton.GetBoneCount());
				const INT32 PoseA = Graph.AllocatePose();
				const INT32 PoseB = Graph.AllocatePose();
				const INT32 PoseC = Graph.AllocatePose();
				const INT32 PoseOut = Graph.AllocatePose();
				NodeA.SetPoseIndex(PoseA);
				NodeB.SetPoseIndex(PoseB);
				NodeC.SetPoseIndex(PoseC);
				TArray<INT32> Inputs;
				Inputs.Add(PoseA);
				Inputs.Add(PoseB);
				Inputs.Add(PoseC);
				BlendNode.SetPoseIndex(PoseOut);
				BlendNode.SetInputPoseIndices(Inputs);
				TArray<FAnimNode*> InputNodes;
				InputNodes.Add(&NodeA);
				InputNodes.Add(&NodeB);
				InputNodes.Add(&NodeC);
				BlendNode.SetInputNodes(InputNodes);
				Graph.AddNode(&NodeA);
				Graph.AddNode(&NodeB);
				Graph.AddNode(&NodeC);
				Graph.AddNode(&BlendNode);
				Graph.SetOutputPoseIndex(PoseOut);
				FAnimUpdateContext UpdateContext;
				UpdateContext.DeltaSeconds = 0.0f;
				Graph.Update(UpdateContext);

				const FLOAT PhaseA = NodeA.GetNormalizedPhase();
				const FLOAT PhaseB = NodeB.GetNormalizedPhase();
				const FLOAT PhaseC = NodeC.GetNormalizedPhase();
				bOutSynced = ((EMath::Abs(PhaseA - PhaseC) < 1.0e-3f)
					&& (EMath::Abs(PhaseB - PhaseC) < 1.0e-3f)) ? TRUE : FALSE;
				if (bSyncPhases == FALSE)
				{
					bOutSynced = ((EMath::Abs(PhaseA - 0.1f) < 1.0e-3f)
						&& (EMath::Abs(PhaseB - 0.2f) < 1.0e-3f)
						&& (EMath::Abs(PhaseC - 0.6f) < 1.0e-3f)) ? TRUE : FALSE;
				}
				return TRUE;
			};

			BOOL32 bSynced = FALSE;
			BOOL32 bUnsynced = FALSE;
			return ((RunPhaseCase(TRUE, bSynced) != FALSE)
				&& (RunPhaseCase(FALSE, bUnsynced) != FALSE)
				&& (bSynced != FALSE) && (bUnsynced != FALSE)) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimGraphBlendStack()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityBlendStackSkeleton")));
			if (!BuildThreeBoneChain(Skeleton))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityBlendStackAnimation")));
			auto AddClip = [&Animation](const EString& InName, FLOAT InZ, FLOAT InCurve) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve Curve(EString(PE_TEXT("Lower")));
				Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, InZ)));
				Clip.AnimationCurves.Add(Curve);
				EFloatAnimationCurve FloatCurve(EString(PE_TEXT("BlendCurve")));
				FloatCurve.Keys.Add(EFloatAnimationCurve::TKey(0.0f, InCurve));
				Clip.FloatCurves.Add(FloatCurve);
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddClip(EString(PE_TEXT("StackA")), 10.0f, 1.0f))
				|| (!AddClip(EString(PE_TEXT("StackB")), 20.0f, 2.0f))
				|| (!AddClip(EString(PE_TEXT("StackC")), 30.0f, 3.0f)))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}

			EAnimationClipPlayer PlayerA;
			EAnimationClipPlayer PlayerB;
			EAnimationClipPlayer PlayerC;
			PlayerA.SetClip(Animation.GetAnimationClip(0), 0);
			PlayerB.SetClip(Animation.GetAnimationClip(1), 1);
			PlayerC.SetClip(Animation.GetAnimationClip(2), 2);
			PlayerA.Play();
			PlayerB.Play();
			PlayerC.Play();
			FAnimNode_SequencePlayer NodeA;
			FAnimNode_SequencePlayer NodeB;
			FAnimNode_SequencePlayer NodeC;
			NodeA.Initialize(PlayerA, Binding);
			NodeB.Initialize(PlayerB, Binding);
			NodeC.Initialize(PlayerC, Binding);

			EAnimGraphNode Authored;
			Authored.Name = EString(PE_TEXT("Stack"));
			Authored.Type = EAnimGraphNodeType::BlendList;
			Authored.InputWeights.Add(0.2f);
			Authored.InputWeights.Add(0.3f);
			Authored.InputWeights.Add(0.5f);
			FAnimParameterBlock Parameters;
			FAnimNode_Graph BlendNode;
			if (!BlendNode.Configure(Authored, &Skeleton, &Binding, &Parameters))
			{
				return FALSE;
			}

			FAnimGraphInstance Graph;
			Graph.SetBoneNum(Skeleton.GetBoneCount());
			const INT32 PoseA = Graph.AllocatePose();
			const INT32 PoseB = Graph.AllocatePose();
			const INT32 PoseC = Graph.AllocatePose();
			const INT32 PoseOut = Graph.AllocatePose();
			NodeA.SetPoseIndex(PoseA);
			NodeB.SetPoseIndex(PoseB);
			NodeC.SetPoseIndex(PoseC);
			TArray<INT32> Inputs;
			Inputs.Add(PoseA);
			Inputs.Add(PoseB);
			Inputs.Add(PoseC);
			BlendNode.SetPoseIndex(PoseOut);
			BlendNode.SetInputPoseIndices(Inputs);
			Graph.AddNode(&NodeA);
			Graph.AddNode(&NodeB);
			Graph.AddNode(&NodeC);
			Graph.AddNode(&BlendNode);
			Graph.SetOutputPoseIndex(PoseOut);

			FAnimEvaluateContext EvaluateContext;
			EvaluateContext.Skeleton = &Skeleton;
			EvaluateContext.Binding = &Binding;
			const FAnimPose& Blended = Graph.Evaluate(EvaluateContext);
			const FLOAT BlendedZ = ((Blended.LocalTransforms.Num() > 1)
				? Blended.LocalTransforms[1].Position.z : -1.0f);
			const FLOAT BlendedCurve = EAnimCurveMath::FindValue(Blended.Curves
				, EString(PE_TEXT("BlendCurve")), -1.0f);
			TArray<FLOAT> NotifyWeights;
			BlendNode.DistributeNotifyWeight(1.0f, NotifyWeights);
			FLOAT WeightA = 0.0f;
			FLOAT WeightB = 0.0f;
			FLOAT WeightC = 0.0f;
			if ((EMath::Abs(BlendedZ - 23.0f) > 0.05f)
				|| (EMath::Abs(BlendedCurve - 2.3f) > 1.0e-3f)
				|| (!TryGetNotifyWeight(NotifyWeights, PoseA, WeightA))
				|| (!TryGetNotifyWeight(NotifyWeights, PoseB, WeightB))
				|| (!TryGetNotifyWeight(NotifyWeights, PoseC, WeightC))
				|| (EMath::Abs(WeightA - 0.2f) > 1.0e-3f)
				|| (EMath::Abs(WeightB - 0.3f) > 1.0e-3f)
				|| (EMath::Abs(WeightC - 0.5f) > 1.0e-3f))
			{
				return FALSE;
			}

			// A zero-weight branch contributes neither pose nor notify.
			Authored.InputWeights[0] = 0.0f;
			Authored.InputWeights[1] = 0.4f;
			Authored.InputWeights[2] = 0.6f;
			const FAnimPose& ZeroBranch = Graph.Evaluate(EvaluateContext);
			NotifyWeights.SetNum(0);
			BlendNode.DistributeNotifyWeight(1.0f, NotifyWeights);
			if ((EMath::Abs(ZeroBranch.LocalTransforms[1].Position.z - 26.0f) > 0.05f)
				|| (HasNotifyWeight(NotifyWeights, PoseA)))
			{
				return FALSE;
			}

			// All-zero weights produce no valid pose instead of silently rendering a branch.
			Authored.InputWeights[0] = 0.0f;
			Authored.InputWeights[1] = 0.0f;
			Authored.InputWeights[2] = 0.0f;
			const FAnimPose& InvalidPose = Graph.Evaluate(EvaluateContext);
			return ((InvalidPose.bValid == FALSE) || (InvalidPose.LocalTransforms.Num() <= 0)) ? TRUE : FALSE;
		}

		BOOL32 CheckMotionDatabaseContactTimeline()
		{
			FMotionDatabaseBakedData Data;
			auto AddFrame = [&Data](INT32 InClipIndex, FLOAT InTime, UINT8 InMask) -> void
			{
				FMotionDatabaseFrame Frame;
				Frame.ClipIndex = InClipIndex;
				Frame.Time = InTime;
				Frame.Contact.Mask = InMask;
				Data.Frames.Add(Frame);
			};
			AddFrame(0, 0.0f, 1u);
			AddFrame(0, 0.1f, 1u);
			AddFrame(0, 0.2f, 1u);
			AddFrame(0, 0.3f, 0u);
			AddFrame(0, 0.4f, 2u);
			AddFrame(1, 0.0f, 3u);
			TArray<FMotionDatabaseContactSegment> Segments;
			BuildMotionDatabaseContactTimeline(Data, 10.0f, Segments);
			if (Segments.Num() != 4)
			{
				return FALSE;
			}
			return ((Segments[0].ClipIndex == 0) && (Segments[0].FootMask == 1u)
				&& (EMath::Abs(Segments[0].StartTime - 0.0f) <= 1.0e-4f)
				&& (EMath::Abs(Segments[0].EndTime - 0.3f) <= 1.0e-4f)
				&& (Segments[1].ClipIndex == 0) && (Segments[1].FootMask == 0u)
				&& (EMath::Abs(Segments[1].EndTime - 0.4f) <= 1.0e-4f)
				&& (Segments[2].ClipIndex == 0) && (Segments[2].FootMask == 2u)
				&& (EMath::Abs(Segments[2].EndTime - 0.5f) <= 1.0e-4f)
				&& (Segments[3].ClipIndex == 1) && (Segments[3].FootMask == 3u)) ? TRUE : FALSE;
		}

		BOOL32 CheckMotionDatabaseBakeAndSearch()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityMMSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityMMAnim")));
			EAnimMotionDatabase* Database = nullptr;
			EString Error;
			if ((ShouldSwitchMotionMatchingClip(95.0f, 100.0f, TRUE) != FALSE)
				|| (ShouldSwitchMotionMatchingClip(70.0f, 100.0f, TRUE) == FALSE)
				|| (ShouldSwitchMotionMatchingClip(100.0f, 100.0f, FALSE) == FALSE))
			{
				return FALSE;
			}
			if (!BuildMotionMatchingTestRig(Skeleton, Animation, Database, Error) || (!Database))
			{
				delete Database;
				return FALSE;
			}
			TArray<const ESkeletonAnimation*> Animations;
			Animations.SetNum(Database->Clips.Num());
			for (INT32 ClipIndex = 0; ClipIndex < Animations.Num(); ClipIndex++)
			{
				Animations[ClipIndex] = &Animation;
			}
			FMotionDatabaseBakedData BakedData;
			if (!FAnimMotionDatabaseBaker::Bake(*Database, Skeleton, Animations, BakedData, Error)
				|| (BakedData.Frames.Num() != 50) || (BakedData.FeatureNum != MotionDatabaseFeatureNum)
				|| (BakedData.Features.Num() != 50 * MotionDatabaseFeatureNum))
			{
				PE_LOG_ERROR(EString(PE_TEXT("MM detail bake: ")) + Error
					+ EString(PE_TEXT(" frames=")) + ToString(BakedData.Frames.Num())
					+ EString(PE_TEXT(" featureNum=")) + ToString(BakedData.FeatureNum)
					+ EString(PE_TEXT(" features=")) + ToString(BakedData.Features.Num()));
				delete Database;
				return FALSE;
			}
				auto SearchName = [&Database, &BakedData](FLOAT InVelocityX, FLOAT InYawRate) -> EString
				{
					FAnimTrajectory Trajectory;
					BuildDesiredTrajectory(Vector3(InVelocityX, 0.0f, 0.0f), Trajectory, InYawRate
						, &Database->TrajectoryOffsets, Database->GroundAxisX, Database->GroundAxisY
						, Database->FootContactUpAxis);
				TArray<Vector3> FootPositions;
				TArray<Vector3> FootVelocities;
				FootPositions.SetNum(2);
				FootVelocities.SetNum(2);
				for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
				{
					FootPositions[FootIndex] = Vector3::Zero();
					FootVelocities[FootIndex] = Vector3::Zero();
				}
				FMotionSearchQuery Query;
				FAnimMotionDatabaseSearch::BuildQuery(Trajectory, FootPositions, FootVelocities, Query
					, Vector3::XVector(), Vector3::YVector(), &BakedData);
				FMotionSearchResult Result = FAnimMotionDatabaseSearch::FindBest(BakedData, *Database, Query);
				if ((!Result.bFound) || (Result.FrameIndex < 0) || (Result.FrameIndex >= BakedData.Frames.Num()))
				{
					return EString();
				}
				return GetMotionDatabaseFrameClipName(BakedData, Result.FrameIndex);
			};
			const EString SearchForward = SearchName(100.0f, 0.0f);
			const EString SearchBackward = SearchName(-100.0f, 0.0f);
			const EString SearchIdle = SearchName(0.0f, 0.0f);
			const EString SearchTurnLeft = SearchName(0.0f, EMath::DegreesToRadians(90.0f));
			const EString SearchTurnRight = SearchName(0.0f, -EMath::DegreesToRadians(90.0f));
			if ((SearchForward != EString(PE_TEXT("WalkF")))
				|| (SearchBackward != EString(PE_TEXT("WalkB")))
				|| (SearchIdle != EString(PE_TEXT("Idle")))
				|| (SearchTurnLeft != EString(PE_TEXT("TurnL")))
				|| (SearchTurnRight != EString(PE_TEXT("TurnR"))))
			{
				PE_LOG_ERROR(EString(PE_TEXT("MM detail search: ")) + SearchForward
					+ EString(PE_TEXT("/")) + SearchBackward + EString(PE_TEXT("/")) + SearchIdle
					+ EString(PE_TEXT("/")) + SearchTurnLeft + EString(PE_TEXT("/")) + SearchTurnRight);
				delete Database;
				return FALSE;
			}
			// Features are normalized z-scores, so compare clips/frames rather than raw units.
			// A constant-velocity clip has a constant normalized root channel, and a foot that
			// is rigidly parented to the root must produce the same normalized foot velocity in
			// WalkF and WalkB; differentiating absolute positions would flip its sign.
			struct FFeatureRange
			{
				FLOAT Min[4] = { FLT_MAX, FLT_MAX, FLT_MAX, FLT_MAX };
				FLOAT Max[4] = { -FLT_MAX, -FLT_MAX, -FLT_MAX, -FLT_MAX };
				INT32 Count = 0;
			};
			TMap<EString, FFeatureRange> Ranges;
			for (INT32 FrameIndex = 0; FrameIndex < BakedData.Frames.Num(); FrameIndex++)
			{
				const FMotionDatabaseFrame& Frame = BakedData.Frames[FrameIndex];
				const FLOAT* Feature = BakedData.Features.GetData() + Frame.FeatureOffset;
				FFeatureRange* Range = Ranges.FindValueAsPtr(GetMotionDatabaseFrameClipName(BakedData, FrameIndex));
				if (!Range)
				{
					Ranges.Add(GetMotionDatabaseFrameClipName(BakedData, FrameIndex), FFeatureRange());
					Range = Ranges.FindValueAsPtr(GetMotionDatabaseFrameClipName(BakedData, FrameIndex));
				}
				if (!Range)
				{
					delete Database;
					return FALSE;
				}
				const FLOAT Values[4] = { Feature[0], Feature[14], Feature[20], Feature[8] };
				for (INT32 ValueIndex = 0; ValueIndex < 4; ValueIndex++)
				{
					Range->Min[ValueIndex] = EMath::Min(Range->Min[ValueIndex], Values[ValueIndex]);
					Range->Max[ValueIndex] = EMath::Max(Range->Max[ValueIndex], Values[ValueIndex]);
				}
				Range->Count += 1;
			}
			auto RangeSpan = [&Ranges](const EString& InClip, INT32 InIndex) -> FLOAT
			{
				const FFeatureRange* Range = Ranges.FindValueAsPtr(InClip);
				return (Range ? (Range->Max[InIndex] - Range->Min[InIndex]) : FLT_MAX);
			};
			auto RangeMid = [&Ranges](const EString& InClip, INT32 InIndex) -> FLOAT
			{
				const FFeatureRange* Range = Ranges.FindValueAsPtr(InClip);
				return (Range ? ((Range->Max[InIndex] + Range->Min[InIndex]) * 0.5f) : 0.0f);
			};
			const EString WalkFName(PE_TEXT("WalkF"));
			const EString WalkBName(PE_TEXT("WalkB"));
			const EString TurnLName(PE_TEXT("TurnL"));
			const EString TurnRName(PE_TEXT("TurnR"));
			// Root velocity and foot features stay constant inside each clip.
			if ((RangeSpan(WalkFName, 0) > 1.0e-3f) || (RangeSpan(WalkBName, 0) > 1.0e-3f)
				|| (RangeSpan(TurnLName, 0) > 1.0e-3f) || (RangeSpan(TurnRName, 0) > 1.0e-3f)
				|| (RangeSpan(WalkFName, 1) > 1.0e-3f) || (RangeSpan(WalkBName, 1) > 1.0e-3f))
			{
				PE_LOG_ERROR(EString(PE_TEXT("MM feature range: WalkF root/foot span="))
					+ EString::FromFloat(RangeSpan(WalkFName, 0)) + EString(PE_TEXT("/"))
					+ EString::FromFloat(RangeSpan(WalkFName, 1)));
				delete Database;
				return FALSE;
			}
			// A rigidly parented foot has raw zero velocity in both directions; normalized values
			// must match, while a leaked root velocity would have opposite signs.
			if (EMath::Abs(RangeMid(WalkFName, 1) - RangeMid(WalkBName, 1)) > 1.0e-3f)
			{
				PE_LOG_ERROR(EString(PE_TEXT("MM foot velocity leaked root motion: "))
					+ EString::FromFloat(RangeMid(WalkFName, 1)) + EString(PE_TEXT("/"))
					+ EString::FromFloat(RangeMid(WalkBName, 1)));
				delete Database;
				return FALSE;
			}
			// Turn clips keep the sign of their average yaw rate relative to the walk clips.
			if ((RangeMid(TurnLName, 2) <= RangeMid(WalkFName, 2))
				|| (RangeMid(TurnRName, 2) >= RangeMid(WalkFName, 2))
				|| (EMath::Abs(RangeMid(WalkFName, 2) - RangeMid(WalkBName, 2)) > 1.0e-3f))
			{
				PE_LOG_ERROR(EString(PE_TEXT("MM turn-rate sign: "))
					+ EString::FromFloat(RangeMid(TurnLName, 2)) + EString(PE_TEXT("/"))
					+ EString::FromFloat(RangeMid(WalkFName, 2)) + EString(PE_TEXT("/"))
					+ EString::FromFloat(RangeMid(TurnRName, 2)));
				delete Database;
				return FALSE;
			}

			FAnimGraphExternalContext Context;
			FAnimTrajectory ForwardTrajectory;
			BuildDesiredTrajectory(Vector3(100.0f, 0.0f, 0.0f), ForwardTrajectory);
			Context.MotionMatchingTrajectory = &ForwardTrajectory;
			EAnimGraphNode AuthoredNode;
			AuthoredNode.Name = EString(PE_TEXT("MM"));
			AuthoredNode.Type = EAnimGraphNodeType::MotionMatching;
			AuthoredNode.MotionDatabaseName = Database->Name;
			AuthoredNode.BlendTime = 0.2f;
			AuthoredNode.SearchInterval = 0.1f;
			FAnimNode_GraphMotionMatching Node;
			Database->bInertializationEnabled = TRUE;
			TSharedPtr<const FMotionDatabaseBakedData> SharedBakedData;
			if (!Node.Configure(AuthoredNode, &Skeleton, Database, Animations, nullptr, &Context
				, SharedBakedData, Error))
			{
				PE_LOG_ERROR(EString(PE_TEXT("MM detail node configure: ")) + Error);
				delete Database;
				return FALSE;
			}
			FAnimUpdateContext UpdateContext;
			UpdateContext.DeltaSeconds = 0.1f;
			Node.Update(UpdateContext);
			Node.Update(UpdateContext);
			FAnimEvaluateContext EvaluateContext;
			EvaluateContext.bRootMotionEnabled = TRUE;
			FAnimPose Pose;
			Node.Evaluate(EvaluateContext, Pose);
			if ((Node.GetCurrentClipName() != EString(PE_TEXT("WalkF"))) || (!Pose.bValid)
				|| (!Pose.RootMotion.bHasDelta)
				|| (EMath::Abs(Pose.RootMotion.DeltaPosition.x - 10.0f) > 1.0e-2f))
			{
				PE_LOG_ERROR(EString(PE_TEXT("MM detail node pose: clip=")) + Node.GetCurrentClipName()
					+ EString(PE_TEXT(" valid=")) + ToString(Pose.bValid ? 1 : 0)
					+ EString(PE_TEXT(" rm=")) + ToString(Pose.RootMotion.bHasDelta ? 1 : 0)
					+ EString(PE_TEXT(" dx=")) + EString::FromFloat(Pose.RootMotion.DeltaPosition.x));
				delete Database;
				return FALSE;
			}
			FAnimEvaluateContext ContinuousEvaluateContext;
			ContinuousEvaluateContext.bRootMotionEnabled = TRUE;
			FLOAT ContinuousRootMotionX = 0.0f;
			for (INT32 Step = 0; Step < 60; Step++)
			{
				Node.Update(UpdateContext);
				FAnimPose ContinuousPose;
				Node.Evaluate(ContinuousEvaluateContext, ContinuousPose);
				if (ContinuousPose.RootMotion.bHasDelta != FALSE)
				{
					ContinuousRootMotionX += ContinuousPose.RootMotion.DeltaPosition.x;
				}
			}
			if (ContinuousRootMotionX < 50.0f)
			{
				PE_LOG_ERROR(EString(PE_TEXT("MM continuous root motion: "))
					+ EString::FromFloat(ContinuousRootMotionX));
				delete Database;
				return FALSE;
			}
			FMotionMatchingDebugSnapshot Snapshot;
			if ((!Node.GetDebugSnapshot(Snapshot)) || (!Snapshot.bNodePresent) || (!Snapshot.bValid)
				|| (!Snapshot.bTrajectoryValid) || (Snapshot.SearchSerial == 0u)
				|| (!Snapshot.bSearchResultValid) || (Snapshot.ResultFrameIndex < 0)
				|| (Snapshot.CurrentClipName != EString(PE_TEXT("WalkF")))
				|| (Snapshot.CurrentFrameIndex < 0)
				|| (Snapshot.DatabaseClipNum != 5) || (Snapshot.DatabaseFrameNum != 50)
				|| (Snapshot.SearchMilliseconds < 0.0f)
				|| (Snapshot.Cost < 0.0f) || (Snapshot.RootCost < 0.0f)
				|| (Snapshot.TrajectoryCost < 0.0f) || (Snapshot.FootCost < 0.0f)
				|| (Snapshot.ContinuityCost < 0.0f)
				|| (EMath::Abs(Snapshot.SearchInterval - 0.1f) > 1.0e-5f)
				|| (Snapshot.TrajectorySampleNum != 3))
			{
				PE_LOG_ERROR(EString(PE_TEXT("MM debug snapshot: clip=")) + Snapshot.CurrentClipName
					+ EString(PE_TEXT(" frame=")) + EString::FromInt(Snapshot.CurrentFrameIndex)
					+ EString(PE_TEXT(" db=")) + EString::FromInt(Snapshot.DatabaseClipNum)
					+ EString(PE_TEXT("/")) + EString::FromInt(Snapshot.DatabaseFrameNum)
					+ EString(PE_TEXT(" samples=")) + EString::FromInt(Snapshot.TrajectorySampleNum));
				delete Database;
				return FALSE;
			}
			FAnimTrajectory BackwardTrajectory;
			BuildDesiredTrajectory(Vector3(-100.0f, 0.0f, 0.0f), BackwardTrajectory);
			Context.MotionMatchingTrajectory = &BackwardTrajectory;
			for (INT32 CooldownStep = 0; CooldownStep < 6; CooldownStep++)
			{
				Node.Update(UpdateContext);
				if (Node.GetCurrentClipName() == EString(PE_TEXT("WalkB")))
				{
					break;
				}
			}
			if (Node.GetCurrentClipName() != EString(PE_TEXT("WalkB")))
			{
				PE_LOG_ERROR(EString(PE_TEXT("MM detail node backward: ")) + Node.GetCurrentClipName());
				delete Database;
				return FALSE;
			}
			FMotionMatchingDebugSnapshot InertializationSnapshot;
			if ((!Node.GetDebugSnapshot(InertializationSnapshot))
				|| (!InertializationSnapshot.bInertializationEnabled)
				|| (!InertializationSnapshot.bInertializationActive))
			{
				PE_LOG_ERROR(EString(PE_TEXT("MM detail inertialization: enabled="))
					+ ToString(InertializationSnapshot.bInertializationEnabled ? 1 : 0)
					+ EString(PE_TEXT(" active=")) + ToString(InertializationSnapshot.bInertializationActive ? 1 : 0));
				delete Database;
				return FALSE;
			}

			// A turn clip is one-shot: after its authored rotation the player must hold the final
			// pose instead of wrapping to frame zero and spinning the owner again.
			FAnimTrajectory TurnTrajectory;
			BuildDesiredTrajectory(Vector3::Zero(), TurnTrajectory
				, EMath::DegreesToRadians(90.0f));
			Context.MotionMatchingTrajectory = &TurnTrajectory;
			FLOAT AccumulatedTurnYaw = 0.0f;
			for (INT32 TurnStep = 0; TurnStep < 40; TurnStep++)
			{
				Node.Update(UpdateContext);
				FAnimPose TurnPose;
				Node.Evaluate(EvaluateContext, TurnPose);
				if (TurnPose.RootMotion.bHasDelta != FALSE)
				{
					const Quaternion& DeltaRotation = TurnPose.RootMotion.DeltaRotation;
					AccumulatedTurnYaw += 2.0f * EMath::Atan2(DeltaRotation.z, DeltaRotation.w);
				}
			}
			if ((Node.GetCurrentClipName() != EString(PE_TEXT("TurnL")))
				|| (EMath::Abs(AccumulatedTurnYaw - EMath::DegreesToRadians(90.0f)) > 0.25f))
			{
				PE_LOG_ERROR(EString(PE_TEXT("MM detail turn one-shot: clip=")) + Node.GetCurrentClipName()
					+ EString(PE_TEXT(" yaw=")) + EString::FromFloat(AccumulatedTurnYaw));
				delete Database;
				return FALSE;
			}
			const FLOAT YawAtClipEnd = AccumulatedTurnYaw;
			for (INT32 HoldStep = 0; HoldStep < 10; HoldStep++)
			{
				Node.Update(UpdateContext);
				FAnimPose HoldPose;
				Node.Evaluate(EvaluateContext, HoldPose);
				if (HoldPose.RootMotion.bHasDelta != FALSE)
				{
					const Quaternion& DeltaRotation = HoldPose.RootMotion.DeltaRotation;
					AccumulatedTurnYaw += 2.0f * EMath::Atan2(DeltaRotation.z, DeltaRotation.w);
				}
			}
			if (EMath::Abs(AccumulatedTurnYaw - YawAtClipEnd) > 0.02f)
			{
				PE_LOG_ERROR(EString(PE_TEXT("MM turn one-shot repeated: ")) + EString::FromFloat(AccumulatedTurnYaw));
				delete Database;
				return FALSE;
			}

			const EString GraphJson(PE_TEXT(
				"{\"Name\":\"SanityMMGraph\",\"Parameters\":[],\"Nodes\":["
				"{\"Name\":\"MM\",\"Type\":\"MotionMatching\",\"MotionDatabase\":\"SanityMMDB\","
				"\"BlendTime\":0.2,\"SearchInterval\":0.1},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"MM\"]}],"
				"\"Output\":\"Output\"}"));
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(GraphJson, Error);
			if (!Graph)
			{
				delete Database;
				return FALSE;
			}
			FAnimGraphCompilePlan Plan;
			const BOOL32 bPlan = FAnimGraphCompilePlanBuilder::Build(Graph, Plan, Error);
			BOOL32 bHasPlanKind = FALSE;
			for (INT32 PlanIndex = 0; bPlan && (PlanIndex < Plan.Nodes.Num()); PlanIndex++)
			{
				if (Plan.Nodes[PlanIndex].Kind == EAnimGraphCompileNodeKind::MotionMatching)
				{
					bHasPlanKind = TRUE;
					break;
				}
			}
			FAnimGraphRuntime Runtime;
			Runtime.SetMotionDatabaseOverride(Database->Name, Database);
			Runtime.SetAnimationAssetOverride(EString(PE_TEXT("SanityMMAnim")), &Animation);
			FAnimParameterBlock Parameters;
			Parameters.Initialize(Graph->Parameters);
			ESkeletonBinding EmptyBinding;
			Context.MotionMatchingTrajectory = &ForwardTrajectory;
			const BOOL32 bBuilt = Runtime.Build(Graph, &Skeleton, EmptyBinding, Parameters, Error
				, nullptr, nullptr, nullptr, &Context);
			FAnimNode_GraphMotionMatching* RuntimeNode = Runtime.GetFirstMotionMatchingNode();
			BOOL32 bSelected = FALSE;
			if (bBuilt)
			{
				Runtime.Update(0.1f);
				Runtime.Update(0.1f);
				const FAnimPose* RuntimePose = Runtime.Evaluate(nullptr, TRUE);
				RuntimeNode = Runtime.GetFirstMotionMatchingNode();
				bSelected = ((RuntimeNode) && (RuntimeNode->GetCurrentClipName() == EString(PE_TEXT("WalkF")))
					&& (RuntimePose) && (RuntimePose->RootMotion.bHasDelta != FALSE)) ? TRUE : FALSE;
				Runtime.Clear();
			}
			if ((bPlan == FALSE) || (bHasPlanKind == FALSE) || (bBuilt == FALSE) || (bSelected == FALSE))
			{
				PE_LOG_ERROR(EString(PE_TEXT("MM detail graph: plan=")) + ToString(bPlan ? 1 : 0)
					+ EString(PE_TEXT(" kind=")) + ToString(bHasPlanKind ? 1 : 0)
					+ EString(PE_TEXT(" built=")) + ToString(bBuilt ? 1 : 0)
					+ EString(PE_TEXT(" selected=")) + ToString(bSelected ? 1 : 0)
					+ EString(PE_TEXT(" err=")) + Error);
			}
			delete Graph;
			delete Database;
			return ((bPlan != FALSE) && (bHasPlanKind != FALSE) && (bBuilt != FALSE)
				&& (bSelected != FALSE)) ? TRUE : FALSE;
		}

		BOOL32 AddTurnClip(ESkeletonAnimation& InOutAnimation, const CHAR* InName
			, FLOAT InYawDegrees, BOOL32 InIsStepped)
		{
			ESkeletonAnimationClip Clip = ESkeletonAnimationClip(EString(InName));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve RootCurve(EString(PE_TEXT("root")));
			if (InIsStepped != FALSE)
			{
				for (INT32 KeyIndex = 0; KeyIndex <= 4; KeyIndex++)
				{
					const FLOAT Time = static_cast<FLOAT>(KeyIndex) * 7.5f;
					const FLOAT Yaw = EMath::DegreesToRadians(InYawDegrees * static_cast<FLOAT>(KeyIndex) * 0.25f);
					RootCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(Time
						, MakeQuaternion(Vector3::ZVector(), Yaw)));
				}
			}
			else
			{
				RootCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(0.0f, Quaternion::Identity()));
				RootCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(30.0f
					, MakeQuaternion(Vector3::ZVector(), EMath::DegreesToRadians(InYawDegrees))));
			}
			Clip.AnimationCurves.Add(RootCurve);
			SetTestRootMotionProfile(Clip, EString(PE_TEXT("root"))
				, EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_NONE
				, EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_YAW
				, Vector3(0.0f, 0.0f, 1.0f));
			return InOutAnimation.AddAnimationClip(Clip);
		}

		BOOL32 CheckMotionMatchingYawRate()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityMMYawSkeleton")));
			if (!AddSkeletonBone(Skeleton, EString(PE_TEXT("root")), Vector3::Zero(), -1, TArray<SHORT>()))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityMMYawAnim")));
			ESkeletonAnimationClip Idle = ESkeletonAnimationClip(EString(PE_TEXT("Idle")));
			Idle.Duration = 30.0f;
			Idle.TicksPerSecond = 30.0f;
			EBoneAnimationCurve IdleRootCurve(EString(PE_TEXT("root")));
			IdleRootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
			Idle.AnimationCurves.Add(IdleRootCurve);
			if ((!Animation.AddAnimationClip(Idle))
				|| (!AddTurnClip(Animation, PE_TEXT("Turn90"), 90.0f, FALSE))
				|| (!AddTurnClip(Animation, PE_TEXT("TurnNeg90"), -90.0f, FALSE))
				|| (!AddTurnClip(Animation, PE_TEXT("Turn360"), 360.0f, TRUE)))
			{
				return FALSE;
			}
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityMMYawDB\",\"Skeleton\":\"SanityMMYawSkeleton\",\"SampleRate\":30.0,"
				"\"RootBone\":\"root\",\"FootBones\":[],\"FootContactUpAxis\":[0.0,0.0,1.0],"
				"\"GroundAxisX\":[1.0,0.0,0.0],\"GroundAxisY\":[0.0,1.0,0.0],"
				"\"TurnUpAxis\":[0.0,0.0,1.0],\"TurnBone\":\"root\","
				"\"TrajectoryOffsets\":[0.2,0.4,0.6],"
				"\"Weights\":{\"TurnRate\":1.0},"
				"\"Clips\":["
				"{\"Animation\":\"SanityMMYawAnim\",\"Clip\":\"Idle\"},"
				"{\"Animation\":\"SanityMMYawAnim\",\"Clip\":\"Turn90\"},"
				"{\"Animation\":\"SanityMMYawAnim\",\"Clip\":\"TurnNeg90\"},"
				"{\"Animation\":\"SanityMMYawAnim\",\"Clip\":\"Turn360\"}]}"));
			EString Error;
			EAnimMotionDatabase* Database = BuildTransientMotionDatabase(Json, Error);
			if (!Database)
			{
				return FALSE;
			}
			TArray<const ESkeletonAnimation*> Animations;
			Animations.SetNum(Database->Clips.Num());
			for (INT32 ClipIndex = 0; ClipIndex < Animations.Num(); ClipIndex++)
			{
				Animations[ClipIndex] = &Animation;
			}
			FMotionDatabaseBakedData BakedData;
			if (!FAnimMotionDatabaseBaker::Bake(*Database, Skeleton, Animations, BakedData, Error))
			{
				delete Database;
				return FALSE;
			}
			TMap<EString, FLOAT> TurnByClip;
			for (INT32 FrameIndex = 0; FrameIndex < BakedData.Frames.Num(); FrameIndex++)
			{
				const FMotionDatabaseFrame& Frame = BakedData.Frames[FrameIndex];
				const FLOAT Value = BakedData.Features[static_cast<INT32>(Frame.FeatureOffset) + 20];
				FLOAT* Existing = TurnByClip.FindValueAsPtr(GetMotionDatabaseFrameClipName(BakedData, FrameIndex));
				if (Existing)
				{
					*Existing += Value;
				}
				else
				{
					TurnByClip.Add(GetMotionDatabaseFrameClipName(BakedData, FrameIndex), Value);
				}
			}
			const FLOAT IdleTurn = ((TurnByClip.FindValueAsPtr(EString(PE_TEXT("Idle"))) != nullptr) ? *TurnByClip.FindValueAsPtr(EString(PE_TEXT("Idle"))) : 0.0f);
			const FLOAT Turn90 = ((TurnByClip.FindValueAsPtr(EString(PE_TEXT("Turn90"))) != nullptr) ? *TurnByClip.FindValueAsPtr(EString(PE_TEXT("Turn90"))) : 0.0f);
			const FLOAT TurnNeg90 = ((TurnByClip.FindValueAsPtr(EString(PE_TEXT("TurnNeg90"))) != nullptr) ? *TurnByClip.FindValueAsPtr(EString(PE_TEXT("TurnNeg90"))) : 0.0f);
			const FLOAT Turn360 = ((TurnByClip.FindValueAsPtr(EString(PE_TEXT("Turn360"))) != nullptr) ? *TurnByClip.FindValueAsPtr(EString(PE_TEXT("Turn360"))) : 0.0f);
			delete Database;
			// A full 360-degree turn must not wrap to zero, and the sign of a negative turn
			// must survive per-frame integration and normalization.
			return ((Turn360 > Turn90) && (Turn90 > IdleTurn) && (IdleTurn > TurnNeg90)) ? TRUE : FALSE;
		}

		BOOL32 CheckMotionMatchingLoopTrajectory()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityMMLoopSkeleton")));
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			RootChildren.Add(2);
			if ((!AddSkeletonBone(Skeleton, EString(PE_TEXT("root")), Vector3::Zero(), -1, RootChildren))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("foot_l")), Vector3(10.0f, 10.0f, 0.0f), 0, TArray<SHORT>()))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("foot_r")), Vector3(-10.0f, 10.0f, 0.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityMMLoopAnim")));
			ESkeletonAnimationClip Walk = ESkeletonAnimationClip(EString(PE_TEXT("WalkF")));
			Walk.Duration = 30.0f;
			Walk.TicksPerSecond = 30.0f;
			EBoneAnimationCurve RootCurve(EString(PE_TEXT("root")));
			RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
			RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(100.0f, 0.0f, 0.0f)));
			Walk.AnimationCurves.Add(RootCurve);
			ESkeletonAnimationClip Idle = ESkeletonAnimationClip(EString(PE_TEXT("Idle")));
			Idle.Duration = 30.0f;
			Idle.TicksPerSecond = 30.0f;
			EBoneAnimationCurve IdleRootCurve(EString(PE_TEXT("root")));
			IdleRootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
			Idle.AnimationCurves.Add(IdleRootCurve);
			if ((!Animation.AddAnimationClip(Walk)) || (!Animation.AddAnimationClip(Idle)))
			{
				return FALSE;
			}
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityMMLoopDB\",\"Skeleton\":\"SanityMMLoopSkeleton\",\"SampleRate\":10.0,"
				"\"RootBone\":\"root\",\"FootBones\":[\"foot_l\",\"foot_r\"],"
				"\"FootContactUpAxis\":[0.0,0.0,1.0],\"GroundAxisX\":[1.0,0.0,0.0],"
				"\"GroundAxisY\":[0.0,1.0,0.0],\"TurnBone\":\"root\","
				"\"TrajectoryOffsets\":[0.2,0.4,0.6],"
				"\"Clips\":[{\"Animation\":\"SanityMMLoopAnim\",\"Clip\":\"WalkF\"},"
				"{\"Animation\":\"SanityMMLoopAnim\",\"Clip\":\"Idle\"}]}"));
			EString Error;
			EAnimMotionDatabase* Database = BuildTransientMotionDatabase(Json, Error);
			if (!Database)
			{
				return FALSE;
			}
			TArray<const ESkeletonAnimation*> Animations;
			Animations.SetNum(Database->Clips.Num());
			for (INT32 ClipIndex = 0; ClipIndex < Animations.Num(); ClipIndex++)
			{
				Animations[ClipIndex] = &Animation;
			}
			FMotionDatabaseBakedData BakedData;
			if (!FAnimMotionDatabaseBaker::Bake(*Database, Skeleton, Animations, BakedData, Error))
			{
				delete Database;
				return FALSE;
			}
			FLOAT MinFuture = FLT_MAX;
			FLOAT MaxFuture = -FLT_MAX;
			for (INT32 FrameIndex = 0; FrameIndex < BakedData.Frames.Num(); FrameIndex++)
			{
				const FMotionDatabaseFrame& Frame = BakedData.Frames[FrameIndex];
				if (GetMotionDatabaseFrameClipName(BakedData, FrameIndex) != EString(PE_TEXT("WalkF")))
				{
					continue;
				}
				const FLOAT Value = BakedData.Features[static_cast<INT32>(Frame.FeatureOffset) + 2];
				MinFuture = EMath::Min(MinFuture, Value);
				MaxFuture = EMath::Max(MaxFuture, Value);
			}
			delete Database;
			// Extrapolating past the tail keeps the 0.2s future displacement constant; the old
			// clamp made the last frames look like the character was stopping.
			return ((MaxFuture - MinFuture) < 1.0e-3f) ? TRUE : FALSE;
		}

		BOOL32 CheckMotionMatchingFeatureNormalization()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityMMNormSkeleton")));
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			if ((!AddSkeletonBone(Skeleton, EString(PE_TEXT("root")), Vector3::Zero(), -1, RootChildren))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("foot_l")), Vector3(10.0f, 10.0f, 0.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityMMNormAnim")));
			ESkeletonAnimationClip Walk = ESkeletonAnimationClip(EString(PE_TEXT("WalkF")));
			Walk.Duration = 30.0f;
			Walk.TicksPerSecond = 30.0f;
			EBoneAnimationCurve RootCurve(EString(PE_TEXT("root")));
			RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
			RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(100.0f, 0.0f, 0.0f)));
			Walk.AnimationCurves.Add(RootCurve);
			if (!Animation.AddAnimationClip(Walk))
			{
				return FALSE;
			}
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityMMNormDB\",\"Skeleton\":\"SanityMMNormSkeleton\",\"SampleRate\":10.0,"
				"\"RootBone\":\"root\",\"FootBones\":[\"foot_l\"],\"FootContactUpAxis\":[0.0,0.0,1.0],"
				"\"GroundAxisX\":[1.0,0.0,0.0],\"GroundAxisY\":[0.0,1.0,0.0],\"TurnBone\":\"root\","
				"\"TrajectoryOffsets\":[0.2,0.4,0.6],"
				"\"Clips\":[{\"Animation\":\"SanityMMNormAnim\",\"Clip\":\"WalkF\"}]}"));
			EString Error;
			EAnimMotionDatabase* Database = BuildTransientMotionDatabase(Json, Error);
			if (!Database)
			{
				return FALSE;
			}
			TArray<const ESkeletonAnimation*> Animations;
			Animations.SetNum(Database->Clips.Num());
			for (INT32 ClipIndex = 0; ClipIndex < Animations.Num(); ClipIndex++)
			{
				Animations[ClipIndex] = &Animation;
			}
			FMotionDatabaseBakedData BakedData;
			if ((!FAnimMotionDatabaseBaker::Bake(*Database, Skeleton, Animations, BakedData, Error))
				|| (BakedData.bFeaturesNormalized == FALSE)
				|| (BakedData.FeatureMean.Num() != MotionDatabaseFeatureNum)
				|| (BakedData.FeatureInvStdDev.Num() != MotionDatabaseFeatureNum)
				|| (BakedData.ClipStartSpeeds.Num() != 1))
			{
				delete Database;
				return FALSE;
			}
			const FLOAT RawStartSpeed = BakedData.ClipStartSpeeds[0];
			for (INT32 FeatureIndex = 0; FeatureIndex < MotionDatabaseFeatureNum; FeatureIndex++)
			{
				FLOAT Mean = 0.0f;
				for (INT32 FrameIndex = 0; FrameIndex < BakedData.Frames.Num(); FrameIndex++)
				{
					Mean += BakedData.Features[static_cast<INT32>(BakedData.Frames[FrameIndex].FeatureOffset)
						+ FeatureIndex];
				}
				Mean /= static_cast<FLOAT>(BakedData.Frames.Num());
				if (EMath::Abs(Mean) > 1.0e-2f)
				{
					delete Database;
					return FALSE;
				}
			}
			delete Database;
			// Clip speeds stay in physical cm/s; only Features[] are normalized.
			return (EMath::Abs(RawStartSpeed - 100.0f) < 1.0f) ? TRUE : FALSE;
		}

		BOOL32 CheckMotionMatchingContactAndContinuity()
		{
			EAnimMotionDatabase Database;
			FMotionDatabaseClip Clip;
			Clip.AnimationAssetName = EString(PE_TEXT("A"));
			Clip.ClipName = EString(PE_TEXT("C"));
			Database.Clips.Add(Clip);
			Database.Clips.Add(Clip);
			Database.Weights = FMotionDatabaseFeatureWeights();
			Database.Weights.RootVelocity = 0.0f;
			Database.Weights.Trajectory = 0.0f;
			Database.Weights.TurnRate = 0.0f;
			Database.Weights.OneShotEntry = 0.0f;
			Database.Weights.Contact = 1.0f;
			Database.Weights.Continuity = 1.0f;

			FMotionDatabaseBakedData BakedData;
			BakedData.FeatureNum = MotionDatabaseFeatureNum;
			BakedData.Features.SetNum(3 * MotionDatabaseFeatureNum);
			for (INT32 FeatureIndex = 0; FeatureIndex < BakedData.Features.Num(); FeatureIndex++)
			{
				BakedData.Features[FeatureIndex] = 0.0f;
			}
			auto AddFrame = [&BakedData](INT32 InClip, FLOAT InTime, UINT8 InMask) -> void
			{
				FMotionDatabaseFrame Frame;
				Frame.ClipIndex = InClip;
				Frame.Time = InTime;
				Frame.FeatureOffset = static_cast<UINT32>(BakedData.Frames.Num() * MotionDatabaseFeatureNum);
				Frame.Contact.Mask = InMask;
				BakedData.Frames.Add(Frame);
			};
			AddFrame(0, 0.0f, 3u);
			AddFrame(0, 0.2f, 3u);
			AddFrame(1, 0.0f, 0u);

			FMotionSearchQuery Query;
			Query.Features.SetNum(MotionDatabaseFeatureNum);
			for (INT32 FeatureIndex = 0; FeatureIndex < Query.Features.Num(); FeatureIndex++)
			{
				Query.Features[FeatureIndex] = 0.0f;
			}
			Query.CurrentClipIndex = 0;
			Query.CurrentTime = 0.0f;
			Query.FootContactMask = 3u;
			FMotionSearchResult Result = FAnimMotionDatabaseSearch::FindBest(BakedData, Database, Query);
			if (!Result.bFound)
			{
				return FALSE;
			}
			FLOAT SwitchContinuity = -1.0f;
			FLOAT SwitchContact = -1.0f;
			FLOAT StayContinuity = -1.0f;
			for (INT32 CandidateIndex = 0; CandidateIndex < Result.CandidateNum; CandidateIndex++)
			{
				const FMotionSearchCandidate& Candidate = Result.Candidates[CandidateIndex];
				if (Candidate.FrameIndex == 2)
				{
					SwitchContinuity = Candidate.ContinuityCost;
					SwitchContact = Candidate.ContactCost;
				}
				else if (Candidate.FrameIndex == 1)
				{
					StayContinuity = Candidate.ContinuityCost;
				}
			}
			// Two missing contacts cost 2 * weight; switching clips pays 0.25 * weight, which
			// is now more expensive than a small time step within the current clip.
			return ((SwitchContact == 2.0f) && (SwitchContinuity == 0.25f)
				&& (StayContinuity >= 0.0f) && (SwitchContinuity > StayContinuity)) ? TRUE : FALSE;
		}

		BOOL32 CheckMotionMatchingPrunedSearchParity()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityMMPruneSkeleton")));
			if (!AddSkeletonBone(Skeleton, EString(PE_TEXT("root")), Vector3::Zero(), -1, TArray<SHORT>()))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityMMPruneAnim")));
			auto AddConstantClip = [&Animation](const CHAR* InName, FLOAT InSpeed) -> BOOL32
			{
				ESkeletonAnimationClip Clip = ESkeletonAnimationClip(EString(InName));
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("root")));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(InSpeed, 0.0f, 0.0f)));
				Clip.AnimationCurves.Add(RootCurve);
				SetTestRootMotionProfile(Clip, EString(PE_TEXT("root")));
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddConstantClip(PE_TEXT("Idle"), 0.0f))
				|| (!AddConstantClip(PE_TEXT("WalkF"), 100.0f))
				|| (!AddConstantClip(PE_TEXT("CrouchF"), 50.0f))
				|| (!AddTurnClip(Animation, PE_TEXT("Turn90"), 90.0f, FALSE)))
			{
				return FALSE;
			}
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityMMPruneDB\",\"Skeleton\":\"SanityMMPruneSkeleton\",\"SampleRate\":30.0,"
				"\"RootBone\":\"root\",\"FootBones\":[],\"FootContactUpAxis\":[0.0,0.0,1.0],"
				"\"GroundAxisX\":[1.0,0.0,0.0],\"GroundAxisY\":[0.0,1.0,0.0],"
				"\"TurnUpAxis\":[0.0,0.0,1.0],\"TurnBone\":\"root\","
				"\"TrajectoryOffsets\":[0.2,0.4,0.6],"
				"\"Clips\":["
				"{\"Animation\":\"SanityMMPruneAnim\",\"Clip\":\"Idle\",\"Role\":\"Locomotion\",\"Stance\":\"Standing\"},"
				"{\"Animation\":\"SanityMMPruneAnim\",\"Clip\":\"WalkF\",\"Role\":\"Locomotion\",\"Stance\":\"Standing\"},"
				"{\"Animation\":\"SanityMMPruneAnim\",\"Clip\":\"CrouchF\",\"Role\":\"Crouch\",\"Stance\":\"Crouching\"},"
				"{\"Animation\":\"SanityMMPruneAnim\",\"Clip\":\"Turn90\",\"Role\":\"Turn\",\"Stance\":\"Standing\",\"Loop\":false}]}"));
			EString Error;
			EAnimMotionDatabase* Database = BuildTransientMotionDatabase(Json, Error);
			if (!Database)
			{
				return FALSE;
			}
			TArray<const ESkeletonAnimation*> Animations;
			Animations.SetNum(Database->Clips.Num());
			for (INT32 ClipIndex = 0; ClipIndex < Animations.Num(); ClipIndex++)
			{
				Animations[ClipIndex] = &Animation;
			}
			FMotionDatabaseBakedData BakedData;
			if ((!FAnimMotionDatabaseBaker::Bake(*Database, Skeleton, Animations, BakedData, Error))
				|| (sizeof(FMotionDatabaseFrame) > 32u)
				|| (BakedData.ClipInfos.Num() != Database->Clips.Num())
				|| (BakedData.Buckets.Num() <= 0))
			{
				delete Database;
				return FALSE;
			}
			// Emptying the buckets forces the flat scan; both paths must select the same frame.
			FMotionDatabaseBakedData FlatData = BakedData;
			FlatData.Buckets.SetNum(0);

			FAnimTrajectory Trajectory;
			BuildDesiredTrajectory(Vector3(80.0f, 20.0f, 0.0f), Trajectory);
			FMotionSearchQuery Query;
			FAnimMotionDatabaseSearch::BuildQuery(Trajectory, TArray<Vector3>(), TArray<Vector3>()
				, Query, Database->GroundAxisX, Database->GroundAxisY, &BakedData);
			const UINT32 Masks[4] = { MotionDatabaseAllRoleMask
				, MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Locomotion)
				, MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Turn)
				, MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Crouch) };
			for (INT32 MaskIndex = 0; MaskIndex < 4; MaskIndex++)
			{
				for (INT32 CurrentClip = -1; CurrentClip < Database->Clips.Num(); CurrentClip++)
				{
					for (INT32 StanceIndex = 0; StanceIndex < 2; StanceIndex++)
					{
						Query.CurrentClipIndex = CurrentClip;
						Query.CurrentTime = 0.2f;
						Query.RoleMask = Masks[MaskIndex];
						Query.bFilterStance = (StanceIndex != 0) ? TRUE : FALSE;
						Query.DesiredStance = EMotionDatabaseStance::Crouching;
						const FMotionSearchResult Pruned = FAnimMotionDatabaseSearch::FindBest(BakedData
							, *Database, Query);
						const FMotionSearchResult Flat = FAnimMotionDatabaseSearch::FindBest(FlatData
							, *Database, Query);
						if ((Pruned.bFound != Flat.bFound) || (Pruned.FrameIndex != Flat.FrameIndex)
							|| (EMath::Abs(Pruned.Cost - Flat.Cost) > 1.0e-3f)
							|| (Pruned.bHasCurrentClipCandidate != Flat.bHasCurrentClipCandidate)
							|| (Pruned.CurrentClipFrameIndex != Flat.CurrentClipFrameIndex))
						{
							delete Database;
							return FALSE;
						}
					}
				}
			}
			delete Database;
			return TRUE;
		}

		BOOL32 CheckMotionMatchingHotPathAllocations()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityMMAllocSkeleton")));
			if (!AddSkeletonBone(Skeleton, EString(PE_TEXT("root")), Vector3::Zero(), -1, TArray<SHORT>()))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityMMAllocAnim")));
			ESkeletonAnimationClip Walk = ESkeletonAnimationClip(EString(PE_TEXT("WalkF")));
			Walk.Duration = 30.0f;
			Walk.TicksPerSecond = 30.0f;
			EBoneAnimationCurve RootCurve(EString(PE_TEXT("root")));
			RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
			RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(100.0f, 0.0f, 0.0f)));
			Walk.AnimationCurves.Add(RootCurve);
			if (!Animation.AddAnimationClip(Walk))
			{
				return FALSE;
			}
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityMMAllocDB\",\"Skeleton\":\"SanityMMAllocSkeleton\",\"SampleRate\":10.0,"
				"\"RootBone\":\"root\",\"FootBones\":[],\"FootContactUpAxis\":[0.0,0.0,1.0],"
				"\"GroundAxisX\":[1.0,0.0,0.0],\"GroundAxisY\":[0.0,1.0,0.0],"
				"\"Clips\":[{\"Animation\":\"SanityMMAllocAnim\",\"Clip\":\"WalkF\"}]}"));
			EString Error;
			EAnimMotionDatabase* Database = BuildTransientMotionDatabase(Json, Error);
			if (!Database)
			{
				return FALSE;
			}
			TArray<const ESkeletonAnimation*> Animations;
			Animations.SetNum(1);
			Animations[0] = &Animation;
			FMotionDatabaseBakedData BakedData;
			if (!FAnimMotionDatabaseBaker::Bake(*Database, Skeleton, Animations, BakedData, Error))
			{
				delete Database;
				return FALSE;
			}
			FAnimTrajectory Trajectory;
			FMotionSearchQuery Query;
			BuildDesiredTrajectory(Vector3(100.0f, 0.0f, 0.0f), Trajectory);
			FAnimMotionDatabaseSearch::BuildQuery(Trajectory, TArray<Vector3>(), TArray<Vector3>()
				, Query, Database->GroundAxisX, Database->GroundAxisY, &BakedData);
			Query.CurrentClipIndex = 0;
			FAnimMotionDatabaseSearch::FindBest(BakedData, *Database, Query);
			EMemoryStats::ResetThreadAllocationCount();
			for (INT32 Iteration = 0; Iteration < 16; Iteration++)
			{
				Query.CurrentTime = 0.05f * static_cast<FLOAT>(Iteration);
				Query.Features[0] = static_cast<FLOAT>(Iteration);
				FAnimMotionDatabaseSearch::FindBest(BakedData, *Database, Query);
			}
			const BOOL32 bResult = ((EMemoryStats::GetThreadNonProxyAllocationCount() == 0u) ? TRUE : FALSE);
			delete Database;
			return bResult;
		}

		BOOL32 CheckMotionMatchingMissingFootBones()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityMMFootSkeleton")));
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			if ((!AddSkeletonBone(Skeleton, EString(PE_TEXT("root")), Vector3::Zero(), -1, RootChildren))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("foot_l")), Vector3(10.0f, 10.0f, 0.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityMMFootAnim")));
			ESkeletonAnimationClip Idle = ESkeletonAnimationClip(EString(PE_TEXT("Idle")));
			Idle.Duration = 30.0f;
			Idle.TicksPerSecond = 30.0f;
			EBoneAnimationCurve IdleRootCurve(EString(PE_TEXT("root")));
			IdleRootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
			Idle.AnimationCurves.Add(IdleRootCurve);
			if (!Animation.AddAnimationClip(Idle))
			{
				return FALSE;
			}
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityMMFootDB\",\"Skeleton\":\"SanityMMFootSkeleton\",\"SampleRate\":10.0,"
				"\"RootBone\":\"root\",\"FootBones\":[\"foot_l\",\"missing_foot\"],"
				"\"FootContactUpAxis\":[0.0,0.0,1.0],\"GroundAxisX\":[1.0,0.0,0.0],"
				"\"GroundAxisY\":[0.0,1.0,0.0],\"TrajectoryOffsets\":[0.2,0.4,0.6],"
				"\"Clips\":[{\"Animation\":\"SanityMMFootAnim\",\"Clip\":\"Idle\"}]}"));
			EString Error;
			EAnimMotionDatabase* Database = BuildTransientMotionDatabase(Json, Error);
			if (!Database)
			{
				return FALSE;
			}
			TArray<const ESkeletonAnimation*> Animations;
			Animations.SetNum(1);
			Animations[0] = &Animation;
			FMotionDatabaseBakedData BakedData;
			if (!FAnimMotionDatabaseBaker::Bake(*Database, Skeleton, Animations, BakedData, Error))
			{
				delete Database;
				return FALSE;
			}
			BOOL32 bResult = TRUE;
			for (INT32 FrameIndex = 0; FrameIndex < BakedData.Frames.Num(); FrameIndex++)
			{
				const FMotionDatabaseFrame& Frame = BakedData.Frames[FrameIndex];
				if ((Frame.Contact.Mask & 2u) != 0u)
				{
					bResult = FALSE;
					break;
				}
				const FLOAT* Feature = BakedData.Features.GetData() + Frame.FeatureOffset;
				for (INT32 Index = 11; Index < 14; Index++)
				{
					if (EMath::Abs(Feature[Index]) > 1.0e-3f)
					{
						bResult = FALSE;
						break;
					}
				}
			}
			delete Database;
			return bResult;
		}

		BOOL32 CheckMotionMatchingRootMotionNonRootBone()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityMMRootSkeleton")));
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			if ((!AddSkeletonBone(Skeleton, EString(PE_TEXT("root")), Vector3::Zero(), -1, RootChildren))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("pelvis")), Vector3::Zero(), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityMMRootAnim")));
			ESkeletonAnimationClip Move = ESkeletonAnimationClip(EString(PE_TEXT("Move")));
			Move.Duration = 30.0f;
			Move.TicksPerSecond = 30.0f;
			EBoneAnimationCurve PelvisCurve(EString(PE_TEXT("pelvis")));
			PelvisCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
			PelvisCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(100.0f, 0.0f, 0.0f)));
			Move.AnimationCurves.Add(PelvisCurve);
			Move.RootMotion.bEnabled = TRUE;
			Move.RootMotion.SourceBoneName = EString(PE_TEXT("pelvis"));
			Move.RootMotion.TranslationMode = EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_GROUND_PLANE;
			Move.RootMotion.RotationMode = EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_YAW;
			Move.RootMotion.GroundAxis = Vector3(0.0f, 1.0f, 0.0f);
			Move.RootMotion.Scale = 1.0f;
			if (!Animation.AddAnimationClip(Move))
			{
				return FALSE;
			}
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityMMRootDB\",\"Skeleton\":\"SanityMMRootSkeleton\",\"SampleRate\":10.0,"
				"\"RootBone\":\"pelvis\",\"FootBones\":[],\"FootContactUpAxis\":[0.0,0.0,1.0],"
				"\"GroundAxisX\":[1.0,0.0,0.0],\"GroundAxisY\":[0.0,1.0,0.0],\"TurnBone\":\"root\","
				"\"TrajectoryOffsets\":[0.2,0.4,0.6],"
				"\"Clips\":[{\"Animation\":\"SanityMMRootAnim\",\"Clip\":\"Move\"}]}"));
			EString Error;
			EAnimMotionDatabase* Database = BuildTransientMotionDatabase(Json, Error);
			if (!Database)
			{
				return FALSE;
			}
			TArray<const ESkeletonAnimation*> Animations;
			Animations.SetNum(1);
			Animations[0] = &Animation;
			FAnimTrajectory Trajectory;
			BuildDesiredTrajectory(Vector3::Zero(), Trajectory);
			FAnimGraphExternalContext Context;
			Context.MotionMatchingTrajectory = &Trajectory;
			EAnimGraphNode AuthoredNode;
			AuthoredNode.Name = EString(PE_TEXT("MMRoot"));
			AuthoredNode.Type = EAnimGraphNodeType::MotionMatching;
			AuthoredNode.MotionDatabaseName = Database->Name;
			AuthoredNode.BlendTime = 0.0f;
			AuthoredNode.SearchInterval = 0.1f;
			FAnimNode_GraphMotionMatching Node;
			TSharedPtr<const FMotionDatabaseBakedData> SharedBakedData;
			if (!Node.Configure(AuthoredNode, &Skeleton, Database, Animations, nullptr, &Context
				, SharedBakedData, Error))
			{
				delete Database;
				return FALSE;
			}
			FAnimUpdateContext UpdateContext;
			UpdateContext.DeltaSeconds = 0.1f;
			FLOAT TotalRootX = 0.0f;
			BOOL32 bPoseLocked = TRUE;
			FLOAT FirstPoseRootX = 0.0f;
			for (INT32 Step = 0; Step < 6; Step++)
			{
				Node.Update(UpdateContext);
				FAnimPose Pose;
				FAnimEvaluateContext EvaluateContext;
				EvaluateContext.bRootMotionEnabled = TRUE;
				Node.Evaluate(EvaluateContext, Pose);
				if (Pose.RootMotion.bHasDelta != FALSE)
				{
					TotalRootX += Pose.RootMotion.DeltaPosition.x;
				}
				if (Pose.LocalTransforms.Num() < 2)
				{
					bPoseLocked = FALSE;
					continue;
				}
				if (Step == 0)
				{
					FirstPoseRootX = Pose.LocalTransforms[1].Position.x;
				}
				else if (EMath::Abs(Pose.LocalTransforms[1].Position.x - FirstPoseRootX) > 1.0e-3f)
				{
					// The pose root must stay at the selection reference; only the actor moves.
					bPoseLocked = FALSE;
				}
			}
			FAnimPose DisabledPose;
			Node.Evaluate(FAnimEvaluateContext(), DisabledPose);
			const BOOL32 bDisabledRawPose = ((DisabledPose.RootMotion.bHasDelta == FALSE)
				&& (EMath::Abs(DisabledPose.RootMotion.DeltaPosition.x) <= 1.0e-5f)
				&& (DisabledPose.LocalTransforms.Num() >= 2)
				&& (DisabledPose.LocalTransforms[1].Position.x > 1.0f)) ? TRUE : FALSE;
			delete Database;
			// The pelvis root is a child bone; the old code kept it one frame behind and moved the
			// owner by the same delta, doubling the visible motion. Lock at the clip start and a
			// single accumulated 50cm for five 0.1s steps.

			return ((bPoseLocked != FALSE) && (bDisabledRawPose != FALSE)
				&& (EMath::Abs(TotalRootX - 50.0f) < 1.0e-2f)) ? TRUE : FALSE;
		}

		BOOL32 CheckMotionDatabaseDefaultsAndFinite()
		{
			EAnimMotionDatabase Defaults;
			if (!IsVectorNearlyEqual(Defaults.GroundAxisY, Vector3::ZVector(), 1.0e-4f))
			{
				return FALSE;
			}
			Defaults.SkeletonName = EString(PE_TEXT("S"));
			Defaults.RootBone = EString(PE_TEXT("root"));
			Defaults.FootBones.Empty();
			Defaults.TrajectoryOffsets.Add(0.2f);
			Defaults.TrajectoryOffsets.Add(0.4f);
			Defaults.TrajectoryOffsets.Add(0.6f);
			FMotionDatabaseClip Clip;
			Clip.AnimationAssetName = EString(PE_TEXT("A"));
			Clip.ClipName = EString(PE_TEXT("C"));
			Defaults.Clips.Add(Clip);
			if (Defaults.IsValid() == FALSE)
			{
				return FALSE;
			}
			Defaults.SampleRate = NAN;
			if (Defaults.IsValid() != FALSE)
			{
				return FALSE;
			}
			Defaults.SampleRate = 30.0f;
			Defaults.Weights.Contact = NAN;
			if (Defaults.IsValid() != FALSE)
			{
				return FALSE;
			}
			Defaults.Weights.Contact = 0.0f;

			EString Error;
			const EString EmptyFeetJson(PE_TEXT(
				"{\"Name\":\"SanityMMEmptyFeet\",\"Skeleton\":\"S\",\"RootBone\":\"root\","
				"\"FootBones\":[],\"TrajectoryOffsets\":[0.2,0.4,0.6],"
				"\"Clips\":[{\"Animation\":\"A\",\"Clip\":\"C\"}]}"));
			EAnimMotionDatabase* EmptyFeet = BuildTransientMotionDatabase(EmptyFeetJson, Error);
			if ((!EmptyFeet) || (EmptyFeet->FootBones.Num() != 0))
			{
				delete EmptyFeet;
				return FALSE;
			}
			delete EmptyFeet;
			const EString EmptyOffsetsJson(PE_TEXT(
				"{\"Name\":\"SanityMMEmptyOffsets\",\"Skeleton\":\"S\",\"RootBone\":\"root\","
				"\"TrajectoryOffsets\":[],\"Clips\":[{\"Animation\":\"A\",\"Clip\":\"C\"}]}"));
			EAnimMotionDatabase* EmptyOffsets = BuildTransientMotionDatabase(EmptyOffsetsJson, Error);
			const BOOL32 bOffsetsRejected = ((EmptyOffsets == nullptr) ? TRUE : FALSE);
			delete EmptyOffsets;
			return bOffsetsRejected;
		}

		BOOL32 CheckMotionMatchingRoleSelection()
		{
			EAnimMotionDatabase Database;
			auto AddClip = [&Database](const CHAR* InName, EMotionDatabaseClipRole InRole, BOOL32 InIsLoop) -> void
			{
				FMotionDatabaseClip Clip;
				Clip.AnimationAssetName = EString(InName);
				Clip.ClipName = EString(InName);
				Clip.Role = InRole;
				Clip.bLoop = InIsLoop;
				Database.Clips.Add(Clip);
			};
			AddClip(PE_TEXT("Idle"), EMotionDatabaseClipRole::Locomotion, TRUE);
			AddClip(PE_TEXT("WalkF"), EMotionDatabaseClipRole::Locomotion, TRUE);
			AddClip(PE_TEXT("RunF"), EMotionDatabaseClipRole::Locomotion, TRUE);
			AddClip(PE_TEXT("StartF"), EMotionDatabaseClipRole::Start, FALSE);
			AddClip(PE_TEXT("StopF"), EMotionDatabaseClipRole::Stop, FALSE);
			AddClip(PE_TEXT("TransitionUp"), EMotionDatabaseClipRole::Transition, FALSE);

			FMotionDatabaseBakedData BakedData;
			BakedData.FeatureNum = MotionDatabaseFeatureNum;
			BakedData.Frames.SetNum(6);
			BakedData.Features.SetNum(6 * MotionDatabaseFeatureNum);
			for (INT32 FeatureIndex = 0; FeatureIndex < BakedData.Features.Num(); FeatureIndex++)
			{
				BakedData.Features[FeatureIndex] = 0.0f;
			}
			const FLOAT StartSpeeds[6] = { 0.0f, 100.0f, 200.0f, 0.0f, 100.0f, 100.0f };
			const FLOAT EndSpeeds[6] = { 0.0f, 100.0f, 200.0f, 100.0f, 0.0f, 200.0f };
			for (INT32 FrameIndex = 0; FrameIndex < 6; FrameIndex++)
			{
				FMotionDatabaseFrame& Frame = BakedData.Frames[FrameIndex];
				Frame.ClipIndex = FrameIndex;
				Frame.Time = 0.0f;
				Frame.FeatureOffset = static_cast<UINT32>(FrameIndex * MotionDatabaseFeatureNum);
				BakedData.ClipStartSpeeds.Add(StartSpeeds[FrameIndex]);
				BakedData.ClipEndSpeeds.Add(EndSpeeds[FrameIndex]);
				BakedData.MaxClipSpeed = EMath::Max(BakedData.MaxClipSpeed
					, EMath::Max(StartSpeeds[FrameIndex], EndSpeeds[FrameIndex]));
			}

			FMotionSearchQuery Query;
			Query.Features.SetNum(MotionDatabaseFeatureNum);
			for (INT32 FeatureIndex = 0; FeatureIndex < Query.Features.Num(); FeatureIndex++)
			{
				Query.Features[FeatureIndex] = 0.0f;
			}
			auto ExpectMask = [&BakedData, &Database, &Query](INT32 CurrentClip, FLOAT DesiredSpeed
				, FLOAT YawRate, UINT32 ExpectedMask) -> BOOL32
			{
				Query.Features[0] = DesiredSpeed;
				Query.Features[20] = YawRate;
				// Role thresholds read the raw policy inputs; Features[] are normalized scores.
				Query.DesiredSpeed = DesiredSpeed;
				Query.DesiredYawRateDegrees = YawRate;
				const UINT32 Mask = FAnimMotionDatabaseSearch::ResolveRoleMask(BakedData, Database, Query
					, CurrentClip);
				return (Mask == ExpectedMask) ? TRUE : FALSE;
			};
			const UINT32 StartMask = MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Start);
			const UINT32 StopMask = MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Stop);
			const UINT32 TransitionMask = MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Transition);
			const UINT32 LocomotionMask = MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Locomotion);
			const UINT32 TurnMask = MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Turn);
			if ((ExpectMask(0, 100.0f, 0.0f, StartMask) == FALSE)
				|| (ExpectMask(1, 200.0f, 0.0f, TransitionMask) == FALSE)
				|| (ExpectMask(2, 0.0f, 0.0f, StopMask) == FALSE)
				|| (ExpectMask(1, 100.0f, 0.0f, LocomotionMask) == FALSE)
				|| (ExpectMask(1, 100.0f, 90.0f, LocomotionMask | TurnMask) == FALSE)
				|| (ExpectMask(-1, 100.0f, 0.0f, MotionDatabaseAllRoleMask) == FALSE))
			{
				return FALSE;
			}

			Query.Features[0] = 100.0f;
			Query.Features[20] = 0.0f;
			Query.CurrentClipIndex = -1;
			Query.RoleMask = StartMask;
			FMotionSearchResult Result = FAnimMotionDatabaseSearch::FindBest(BakedData, Database, Query);
			if ((!Result.bFound) || (Result.FrameIndex != 3))
			{
				return FALSE;
			}
			Query.RoleMask = StopMask;
			Result = FAnimMotionDatabaseSearch::FindBest(BakedData, Database, Query);
			if ((!Result.bFound) || (Result.FrameIndex != 4))
			{
				return FALSE;
			}
			Query.RoleMask = TransitionMask;
			Result = FAnimMotionDatabaseSearch::FindBest(BakedData, Database, Query);
			if ((!Result.bFound) || (Result.FrameIndex != 5))
			{
				return FALSE;
			}
			Query.RoleMask = MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Crouch);
			Result = FAnimMotionDatabaseSearch::FindBest(BakedData, Database, Query);
			if (Result.bFound != FALSE)
			{
				return FALSE;
			}
			return TRUE;
		}

		BOOL32 CheckMotionMatchingIntentRoles()
		{
			EAnimMotionDatabase Database;
			auto AddClip = [&Database](const CHAR* InName, EMotionDatabaseClipRole InRole
				, EMotionDatabaseStance InStance, BOOL32 InIsLoop) -> void
			{
				FMotionDatabaseClip Clip;
				Clip.AnimationAssetName = EString(InName);
				Clip.ClipName = EString(InName);
				Clip.Role = InRole;
				Clip.Stance = InStance;
				Clip.bLoop = InIsLoop;
				Database.Clips.Add(Clip);
			};
			AddClip(PE_TEXT("Idle"), EMotionDatabaseClipRole::Locomotion, EMotionDatabaseStance::Standing, TRUE);
			AddClip(PE_TEXT("CrouchLoop"), EMotionDatabaseClipRole::Crouch, EMotionDatabaseStance::Crouching, TRUE);
			AddClip(PE_TEXT("Jump"), EMotionDatabaseClipRole::Jump, EMotionDatabaseStance::Standing, FALSE);
			AddClip(PE_TEXT("Fall"), EMotionDatabaseClipRole::Fall, EMotionDatabaseStance::Any, TRUE);
			AddClip(PE_TEXT("Land"), EMotionDatabaseClipRole::Land, EMotionDatabaseStance::Standing, FALSE);
			AddClip(PE_TEXT("CrouchEnter"), EMotionDatabaseClipRole::CrouchEnter, EMotionDatabaseStance::Any, FALSE);
			AddClip(PE_TEXT("CrouchExit"), EMotionDatabaseClipRole::CrouchExit, EMotionDatabaseStance::Any, FALSE);

			FMotionDatabaseBakedData BakedData;
			BakedData.FeatureNum = MotionDatabaseFeatureNum;
			BakedData.Frames.SetNum(Database.Clips.Num());
			BakedData.Features.SetNum(Database.Clips.Num() * MotionDatabaseFeatureNum);
			for (INT32 FrameIndex = 0; FrameIndex < BakedData.Frames.Num(); FrameIndex++)
			{
				FMotionDatabaseFrame& Frame = BakedData.Frames[FrameIndex];
				Frame.ClipIndex = FrameIndex;
				Frame.FeatureOffset = static_cast<UINT32>(FrameIndex * MotionDatabaseFeatureNum);
				const FLOAT Speed = ((FrameIndex == 1) ? 100.0f : 0.0f);
				BakedData.ClipStartSpeeds.Add(Speed);
				BakedData.ClipEndSpeeds.Add(Speed);
				BakedData.MaxClipSpeed = EMath::Max(BakedData.MaxClipSpeed, Speed);
			}
			FMotionSearchQuery Query;
			Query.Features.SetNum(MotionDatabaseFeatureNum);
			for (INT32 FeatureIndex = 0; FeatureIndex < Query.Features.Num(); FeatureIndex++)
			{
				Query.Features[FeatureIndex] = 0.0f;
			}
			auto ExpectMask = [&BakedData, &Database, &Query](INT32 CurrentClip
				, const FMotionMatchingIntent& Intent, UINT32 ExpectedMask) -> BOOL32
			{
				const UINT32 Mask = FAnimMotionDatabaseSearch::ResolveRoleMask(BakedData, Database, Query
					, CurrentClip, &Intent);
				return (Mask == ExpectedMask) ? TRUE : FALSE;
			};
			const UINT32 JumpMask = MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Jump);
			const UINT32 FallMask = MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Fall);
			const UINT32 LandMask = MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Land);
			const UINT32 CrouchEnterMask = MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::CrouchEnter);
			const UINT32 CrouchExitMask = MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::CrouchExit);
			const UINT32 CrouchMask = MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Crouch);

			FMotionMatchingIntent AirJump;
			AirJump.GroundState = EMotionMatchingGroundState::InAir;
			AirJump.bJumpPressed = TRUE;
			FMotionMatchingIntent AirFall;
			AirFall.GroundState = EMotionMatchingGroundState::InAir;
			FMotionMatchingIntent LandIntent;
			LandIntent.bLanded = TRUE;
			FMotionMatchingIntent CrouchIntent;
			CrouchIntent.bCrouched = TRUE;
			FMotionMatchingIntent StandIntent;
			if ((ExpectMask(0, AirJump, JumpMask) == FALSE)
				|| (ExpectMask(0, AirFall, FallMask) == FALSE)
				|| (ExpectMask(0, LandIntent, LandMask) == FALSE)
				|| (ExpectMask(0, CrouchIntent, CrouchEnterMask) == FALSE)
				|| (ExpectMask(1, StandIntent, CrouchExitMask) == FALSE))
			{
				return FALSE;
			}
			Query.Features[0] = 100.0f;
			Query.DesiredSpeed = 100.0f;
			return ((ExpectMask(1, CrouchIntent, CrouchMask) != FALSE) ? TRUE : FALSE);
		}

		BOOL32 CheckMotionDatabasePreviewTrajectory()
		{
			EAnimMotionDatabase Database;
			Database.TrajectoryOffsets.Add(0.2f);
			Database.TrajectoryOffsets.Add(0.4f);
			Database.TrajectoryOffsets.Add(0.6f);
			Database.GroundAxisX = Vector3::ZVector();
			Database.GroundAxisY = Vector3::XVector();
			TArray<FLOAT> Features;
			Features.SetNum(MotionDatabaseFeatureNum);
			for (INT32 FeatureIndex = 0; FeatureIndex < Features.Num(); FeatureIndex++)
			{
				Features[FeatureIndex] = 0.0f;
			}
			Features[2] = 10.0f;
			Features[3] = 20.0f;
			Features[4] = 0.0f;
			Features[5] = 30.0f;
			Features[6] = -10.0f;
			Features[7] = 0.0f;
			const Vector3 Root(1.0f, 2.0f, 3.0f);
			TArray<Vector3> Points;
			BuildMotionFeatureTrajectoryPoints(Database, Root, Features.GetData()
				, Features.Num(), Points);
			if ((Points.Num() != 3)
				|| (!IsVectorNearlyEqual(Points[0], Vector3(21.0f, 2.0f, 13.0f), 1.0e-4f))
				|| (!IsVectorNearlyEqual(Points[1], Vector3(31.0f, 2.0f, 3.0f), 1.0e-4f))
				|| (!IsVectorNearlyEqual(Points[2], Vector3(1.0f, 2.0f, -7.0f), 1.0e-4f)))
			{
				return FALSE;
			}
			Database.TrajectoryOffsets.SetNum(2);
			BuildMotionFeatureTrajectoryPoints(Database, Root, Features.GetData()
				, Features.Num(), Points);
			return ((Points.Num() == 2) ? TRUE : FALSE);
		}

		BOOL32 CheckMotionDatabaseBakeCache()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityMMBakeCacheSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityMMBakeCacheAnim")));
			EAnimMotionDatabase* Database = nullptr;
			EString Error;
			if ((!BuildMotionMatchingTestRig(Skeleton, Animation, Database, Error)) || (!Database))
			{
				delete Database;
				return FALSE;
			}
			TArray<const ESkeletonAnimation*> Animations;
			Animations.SetNum(Database->Clips.Num());
			for (INT32 ClipIndex = 0; ClipIndex < Animations.Num(); ClipIndex++)
			{
				Animations[ClipIndex] = &Animation;
			}
			const EString AssetPath(EBaseSettings::ENGINE_MOTION_DATABASE_PATH);
			const EString AssetName(PE_TEXT("SanityMotionDatabaseBakeCache"));
			EMotionDatabaseAsset Asset(AssetPath, AssetName, AssetName);
			if ((!Asset.StorageResourceInternal([Database]() -> EAnimMotionDatabase* { return Database; }))
				|| (!Asset.InitResource()))
			{
				return FALSE;
			}
			TSharedPtr<const FMotionDatabaseBakedData> First;
			TSharedPtr<const FMotionDatabaseBakedData> Second;
			BOOL32 bFirstBaked = FALSE;
			BOOL32 bSecondBaked = FALSE;
			FLOAT FirstMilliseconds = 0.0f;
			FLOAT SecondMilliseconds = 0.0f;
			if ((!Asset.AcquireBakedData(Skeleton, Animations, First, bFirstBaked
					, FirstMilliseconds, Error))
				|| (!Asset.AcquireBakedData(Skeleton, Animations, Second, bSecondBaked
					, SecondMilliseconds, Error))
				|| (bFirstBaked == FALSE) || (bSecondBaked != FALSE)
				|| (!First) || (!Second) || (First != Second)
				|| (First->Frames.Num() <= 0) || (First->BakeMilliseconds < 0.0f)
				|| (EMath::Abs(SecondMilliseconds - First->BakeMilliseconds) > 1.0e-6f))
			{
				return FALSE;
			}
			// Changing the recipe JSON must invalidate the cached payload even though the asset
			// resource pointer stays the same.
			Database->SourceJson += EString(PE_TEXT(" "));
			TSharedPtr<const FMotionDatabaseBakedData> Third;
			BOOL32 bThirdBaked = FALSE;
			FLOAT ThirdMilliseconds = 0.0f;
			if ((!Asset.AcquireBakedData(Skeleton, Animations, Third, bThirdBaked
					, ThirdMilliseconds, Error))
				|| (bThirdBaked == FALSE) || (!Third) || (Third == First)
				|| (Third->Frames.Num() != First->Frames.Num())
				|| (ThirdMilliseconds < 0.0f))
			{
				return FALSE;
			}
			return TRUE;
		}

		BOOL32 CheckMotionDatabaseGroundPlane()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityMMGroundSkeleton")));
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			RootChildren.Add(2);
			if ((!AddSkeletonBone(Skeleton, EString(PE_TEXT("root")), Vector3::Zero(), -1, RootChildren))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("foot_l")), Vector3(10.0f, 0.0f, 0.0f), 0, TArray<SHORT>()))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("foot_r")), Vector3(-10.0f, 0.0f, 0.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityMMGroundAnim")));
			auto AddRootZClip = [&Animation](const EString& InName, FLOAT InEndZ) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("root")));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(0.0f, 0.0f, InEndZ)));
				Clip.AnimationCurves.Add(RootCurve);
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddRootZClip(EString(PE_TEXT("Idle")), 0.0f))
				|| (!AddRootZClip(EString(PE_TEXT("WalkF")), 100.0f)))
			{
				return FALSE;
			}
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityMMGroundDB\",\"Skeleton\":\"SanityMMGroundSkeleton\",\"SampleRate\":10.0,"
				"\"RootBone\":\"root\",\"FootBones\":[\"foot_l\",\"foot_r\"],"
				"\"FootContactUpAxis\":[0.0,1.0,0.0],"
				"\"GroundAxisX\":[1.0,0.0,0.0],\"GroundAxisY\":[0.0,0.0,1.0],"
				"\"TrajectoryOffsets\":[0.2,0.4,0.6],"
				"\"Clips\":["
				"{\"Animation\":\"SanityMMGroundAnim\",\"Clip\":\"Idle\",\"Role\":\"Locomotion\"},"
				"{\"Animation\":\"SanityMMGroundAnim\",\"Clip\":\"WalkF\",\"Role\":\"Locomotion\"}]}"));
			EString Error;
			EAnimMotionDatabase* Database = BuildTransientMotionDatabase(Json, Error);
			if ((!Database) || (!Database->IsValid()))
			{
				delete Database;
				return FALSE;
			}
			TArray<const ESkeletonAnimation*> Animations;
			Animations.SetNum(Database->Clips.Num());
			for (INT32 ClipIndex = 0; ClipIndex < Animations.Num(); ClipIndex++)
			{
				Animations[ClipIndex] = &Animation;
			}
			FMotionDatabaseBakedData BakedData;
			if (!FAnimMotionDatabaseBaker::Bake(*Database, Skeleton, Animations, BakedData, Error))
			{
				delete Database;
				return FALSE;
			}
			FAnimTrajectory Trajectory;
			BuildDesiredTrajectory(Vector3(0.0f, 0.0f, 100.0f), Trajectory);
			FMotionSearchQuery Query;
			FAnimMotionDatabaseSearch::BuildQuery(Trajectory, TArray<Vector3>(), TArray<Vector3>()
				, Query, Database->GroundAxisX, Database->GroundAxisY);
			const FMotionSearchResult Result = FAnimMotionDatabaseSearch::FindBest(BakedData
				, *Database, Query);
			const BOOL32 bOk = ((Result.bFound != FALSE) && (Result.FrameIndex >= 0)
				&& (GetMotionDatabaseFrameClipName(BakedData, Result.FrameIndex) == EString(PE_TEXT("WalkF")))) ? TRUE : FALSE;
			delete Database;
			return bOk;
		}

		BOOL32 CheckMotionMatchingOneShotHandoff()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityMMOneShotSkeleton")));
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			RootChildren.Add(2);
			if ((!AddSkeletonBone(Skeleton, EString(PE_TEXT("root")), Vector3::Zero(), -1, RootChildren))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("foot_l")), Vector3(10.0f, 10.0f, 0.0f), 0, TArray<SHORT>()))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("foot_r")), Vector3(-10.0f, 10.0f, 0.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityMMOneShotAnim")));
			auto AddRootMotionClip = [&Animation](const EString& InName
				, FLOAT InStartX, FLOAT InEndX) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("root")));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(InStartX, 0.0f, 0.0f)));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(InEndX, 0.0f, 0.0f)));
				Clip.AnimationCurves.Add(RootCurve);
				SetTestRootMotionProfile(Clip, EString(PE_TEXT("root")));
				return Animation.AddAnimationClip(Clip);
			};
			auto AddSpeedRampClip = [&Animation](const EString& InName
				, FLOAT InStartSpeed, FLOAT InEndSpeed) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("root")));
				for (INT32 KeyIndex = 0; KeyIndex < 4; KeyIndex++)
				{
					const FLOAT TimeSeconds = static_cast<FLOAT>(KeyIndex) / 3.0f;
					const FLOAT Position = (InStartSpeed * TimeSeconds)
						+ (0.5f * (InEndSpeed - InStartSpeed) * TimeSeconds * TimeSeconds);
					RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(
						TimeSeconds * 30.0f, Vector3(Position, 0.0f, 0.0f)));
				}
				Clip.AnimationCurves.Add(RootCurve);
				SetTestRootMotionProfile(Clip, EString(PE_TEXT("root")));
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddRootMotionClip(EString(PE_TEXT("Idle")), 0.0f, 0.0f))
				|| (!AddRootMotionClip(EString(PE_TEXT("WalkF")), 0.0f, 100.0f))
				|| (!AddSpeedRampClip(EString(PE_TEXT("StartF")), 0.0f, 100.0f))
				|| (!AddSpeedRampClip(EString(PE_TEXT("StopF")), 100.0f, 0.0f))
				|| (!AddSpeedRampClip(EString(PE_TEXT("TransitionUp")), 100.0f, 200.0f)))
			{
				return FALSE;
			}
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityMMOneShotDB\",\"Skeleton\":\"SanityMMOneShotSkeleton\",\"SampleRate\":10.0,"
				"\"RootBone\":\"root\",\"FootBones\":[\"foot_l\",\"foot_r\"],"
				"\"FootContactUpAxis\":[0.0,0.0,1.0],\"GroundAxisX\":[1.0,0.0,0.0],"
				"\"GroundAxisY\":[0.0,1.0,0.0],\"TurnBone\":\"root\","
				"\"TrajectoryOffsets\":[0.2,0.4,0.6],"
				"\"Weights\":{\"RootVelocity\":1.0,\"Trajectory\":1.0,\"FootPosition\":0.0,"
				"\"FootVelocity\":0.0,\"TurnRate\":0.0,\"OneShotEntry\":0.0,\"Continuity\":0.0},"
				"\"Clips\":["
				"{\"Animation\":\"SanityMMOneShotAnim\",\"Clip\":\"Idle\",\"Role\":\"Locomotion\"},"
				"{\"Animation\":\"SanityMMOneShotAnim\",\"Clip\":\"WalkF\",\"Role\":\"Locomotion\"},"
				"{\"Animation\":\"SanityMMOneShotAnim\",\"Clip\":\"StartF\",\"Loop\":false,\"Role\":\"Start\"},"
				"{\"Animation\":\"SanityMMOneShotAnim\",\"Clip\":\"StopF\",\"Loop\":false,\"Role\":\"Stop\"},"
				"{\"Animation\":\"SanityMMOneShotAnim\",\"Clip\":\"TransitionUp\",\"Loop\":false,\"Role\":\"Transition\"}]}"));
			EString Error;
			EAnimMotionDatabase* Database = BuildTransientMotionDatabase(Json, Error);
			if ((!Database) || (!Database->IsValid()))
			{
				delete Database;
				return FALSE;
			}
			TArray<const ESkeletonAnimation*> Animations;
			Animations.SetNum(Database->Clips.Num());
			for (INT32 ClipIndex = 0; ClipIndex < Animations.Num(); ClipIndex++)
			{
				Animations[ClipIndex] = &Animation;
			}
			FMotionDatabaseBakedData BakedData;
			if ((!FAnimMotionDatabaseBaker::Bake(*Database, Skeleton, Animations, BakedData, Error))
				|| (BakedData.Frames.Num() != 50)
				|| (BakedData.ClipStartSpeeds.Num() != 5) || (BakedData.ClipEndSpeeds.Num() != 5))
			{
				delete Database;
				return FALSE;
			}

			FAnimTrajectory Trajectory;
			BuildDesiredTrajectory(Vector3::Zero(), Trajectory);
			FAnimGraphExternalContext Context;
			Context.MotionMatchingTrajectory = &Trajectory;
			EAnimGraphNode AuthoredNode;
			AuthoredNode.Name = EString(PE_TEXT("MM"));
			AuthoredNode.Type = EAnimGraphNodeType::MotionMatching;
			AuthoredNode.MotionDatabaseName = Database->Name;
			AuthoredNode.BlendTime = 0.0f;
			AuthoredNode.SearchInterval = 0.1f;
			FAnimNode_GraphMotionMatching Node;
			TSharedPtr<const FMotionDatabaseBakedData> SharedBakedData;
			if (!Node.Configure(AuthoredNode, &Skeleton, Database, Animations, nullptr, &Context
				, SharedBakedData, Error))
			{
				delete Database;
				return FALSE;
			}
			FAnimUpdateContext UpdateContext;
			UpdateContext.DeltaSeconds = 0.1f;
			auto SetDesiredForwardSpeed = [&Trajectory](FLOAT InSpeed) -> void
			{
				BuildDesiredTrajectory(Vector3(InSpeed, 0.0f, 0.0f), Trajectory);
				Trajectory.Version += 1u;
			};
			auto StepUntilClip = [&Node, &UpdateContext](const EString& InClipName
				, INT32 InMaxSteps) -> BOOL32
			{
				for (INT32 Step = 0; Step < InMaxSteps; Step++)
				{
					Node.Update(UpdateContext);
					if (Node.GetCurrentClipName() == InClipName)
					{
						return TRUE;
					}
				}
				return FALSE;
			};
			auto IsCommitted = [&Node](const EString& InClipName) -> BOOL32
			{
				FMotionMatchingDebugSnapshot Snapshot;
				return ((Node.GetDebugSnapshot(Snapshot) != FALSE)
					&& (Snapshot.bCommittedOneShot != FALSE)
					&& (Snapshot.CommittedClipName == InClipName)) ? TRUE : FALSE;
			};
			auto LogFailure = [&Node](const EString& InStage) -> void
			{
				FMotionMatchingDebugSnapshot Snapshot;
				(void)Node.GetDebugSnapshot(Snapshot);
				PE_LOG_ERROR(EString(PE_TEXT("MM one-shot stage: ")) + InStage
					+ EString(PE_TEXT(" current=")) + Node.GetCurrentClipName()
					+ EString(PE_TEXT(" committed=")) + Snapshot.CommittedClipName
					+ EString(PE_TEXT(" commit=")) + ToString(Snapshot.bCommittedOneShot ? 1 : 0));
			};

			Node.Update(UpdateContext);
			if (Node.GetCurrentClipName() != EString(PE_TEXT("Idle")))
			{
				LogFailure(EString(PE_TEXT("initial idle")));
				delete Database;
				return FALSE;
			}

			// Idle -> StartF: the start clip owns the acceleration until it finishes.
			SetDesiredForwardSpeed(100.0f);
			if ((StepUntilClip(EString(PE_TEXT("StartF")), 10) == FALSE)
				|| (IsCommitted(EString(PE_TEXT("StartF"))) == FALSE))
			{
				LogFailure(EString(PE_TEXT("start select")));
				delete Database;
				return FALSE;
			}
			SetDesiredForwardSpeed(200.0f);
			for (INT32 HoldStep = 0; HoldStep < 5; HoldStep++)
			{
				Node.Update(UpdateContext);
				if (Node.GetCurrentClipName() != EString(PE_TEXT("StartF")))
				{
					LogFailure(EString(PE_TEXT("start hold")));
					delete Database;
					return FALSE;
				}
			}
			SetDesiredForwardSpeed(100.0f);
			if ((StepUntilClip(EString(PE_TEXT("WalkF")), 20) == FALSE)
				|| (IsCommitted(EString(PE_TEXT("StartF"))) != FALSE))
			{
				LogFailure(EString(PE_TEXT("start handoff")));
				delete Database;
				return FALSE;
			}

			// WalkF -> StopF: a committed stop must not be replaced mid-clip.
			SetDesiredForwardSpeed(0.0f);
			if ((StepUntilClip(EString(PE_TEXT("StopF")), 10) == FALSE)
				|| (IsCommitted(EString(PE_TEXT("StopF"))) == FALSE))
			{
				LogFailure(EString(PE_TEXT("stop select")));
				delete Database;
				return FALSE;
			}
			for (INT32 HoldStep = 0; HoldStep < 5; HoldStep++)
			{
				Node.Update(UpdateContext);
				if (Node.GetCurrentClipName() != EString(PE_TEXT("StopF")))
				{
					LogFailure(EString(PE_TEXT("stop hold")));
					delete Database;
					return FALSE;
				}
			}
			if (StepUntilClip(EString(PE_TEXT("Idle")), 20) == FALSE)
			{
				LogFailure(EString(PE_TEXT("stop handoff")));
				delete Database;
				return FALSE;
			}

			// Idle -> WalkF -> TransitionUp: transition commit uses the current/desired speed band.
			SetDesiredForwardSpeed(100.0f);
			if ((StepUntilClip(EString(PE_TEXT("StartF")), 10) == FALSE)
				|| (StepUntilClip(EString(PE_TEXT("WalkF")), 20) == FALSE))
			{
				LogFailure(EString(PE_TEXT("transition walk")));
				delete Database;
				return FALSE;
			}
			SetDesiredForwardSpeed(200.0f);
			if ((StepUntilClip(EString(PE_TEXT("TransitionUp")), 10) == FALSE)
				|| (IsCommitted(EString(PE_TEXT("TransitionUp"))) == FALSE))
			{
				LogFailure(EString(PE_TEXT("transition select")));
				delete Database;
				return FALSE;
			}
			for (INT32 HoldStep = 0; HoldStep < 5; HoldStep++)
			{
				Node.Update(UpdateContext);
				if (Node.GetCurrentClipName() != EString(PE_TEXT("TransitionUp")))
				{
					LogFailure(EString(PE_TEXT("transition hold")));
					delete Database;
					return FALSE;
				}
			}
			if ((StepUntilClip(EString(PE_TEXT("WalkF")), 20) == FALSE)
				|| (IsCommitted(EString(PE_TEXT("TransitionUp"))) != FALSE))
			{
				LogFailure(EString(PE_TEXT("transition handoff")));
				delete Database;
				return FALSE;
			}
			delete Database;

			// One-shot clips that carry Locomotion/Turn roles (as the CC0 database does) must
			// still hand off to an actual looping clip after they finish instead of re-picking
			// themselves or chaining another one-shot forever.
			const EString LoopHandoffJson(PE_TEXT(
				"{\"Name\":\"SanityMMLoopHandoffDB\",\"Skeleton\":\"SanityMMOneShotSkeleton\",\"SampleRate\":10.0,"
				"\"RootBone\":\"root\",\"FootBones\":[\"foot_l\",\"foot_r\"],"
				"\"FootContactUpAxis\":[0.0,0.0,1.0],\"GroundAxisX\":[1.0,0.0,0.0],"
				"\"GroundAxisY\":[0.0,1.0,0.0],\"TurnBone\":\"root\","
				"\"TrajectoryOffsets\":[0.2,0.4,0.6],"
				"\"Weights\":{\"RootVelocity\":1.0,\"Trajectory\":1.0,\"FootPosition\":0.0,"
				"\"FootVelocity\":0.0,\"TurnRate\":0.0,\"OneShotEntry\":0.0,\"Continuity\":0.0},"
				"\"Clips\":["
				"{\"Animation\":\"SanityMMOneShotAnim\",\"Clip\":\"Idle\",\"Role\":\"Locomotion\"},"
				"{\"Animation\":\"SanityMMOneShotAnim\",\"Clip\":\"StartF\",\"Loop\":false,\"Role\":\"Locomotion\"},"
				"{\"Animation\":\"SanityMMOneShotAnim\",\"Clip\":\"WalkF\",\"Loop\":false,\"Role\":\"Locomotion\"}]}"));
			EAnimMotionDatabase* LoopDatabase = BuildTransientMotionDatabase(LoopHandoffJson, Error);
			if ((!LoopDatabase) || (!LoopDatabase->IsValid()))
			{
				delete LoopDatabase;
				return FALSE;
			}
			TArray<const ESkeletonAnimation*> LoopAnimations;
			LoopAnimations.SetNum(LoopDatabase->Clips.Num());
			for (INT32 ClipIndex = 0; ClipIndex < LoopAnimations.Num(); ClipIndex++)
			{
				LoopAnimations[ClipIndex] = &Animation;
			}
			FAnimNode_GraphMotionMatching LoopNode;
			TSharedPtr<const FMotionDatabaseBakedData> LoopSharedData;
			if (!LoopNode.Configure(AuthoredNode, &Skeleton, LoopDatabase, LoopAnimations, nullptr
				, &Context, LoopSharedData, Error))
			{
				delete LoopDatabase;
				return FALSE;
			}
			SetDesiredForwardSpeed(0.0f);
			LoopNode.Update(UpdateContext);
			if (LoopNode.GetCurrentClipName() != EString(PE_TEXT("Idle")))
			{
				delete LoopDatabase;
				return FALSE;
			}
			SetDesiredForwardSpeed(100.0f);
			BOOL32 bSelectedOneShot = FALSE;
			for (INT32 SearchStep = 0; SearchStep < 10; SearchStep++)
			{
				LoopNode.Update(UpdateContext);
				if (LoopNode.GetCurrentClipName() == EString(PE_TEXT("WalkF")))
				{
					bSelectedOneShot = TRUE;
					break;
				}
			}
			BOOL32 bLoopedHandoff = FALSE;
			if (bSelectedOneShot != FALSE)
			{
				for (INT32 FinishStep = 0; FinishStep < 15; FinishStep++)
				{
					LoopNode.Update(UpdateContext);
					if (LoopNode.GetCurrentClipName() == EString(PE_TEXT("Idle")))
					{
						bLoopedHandoff = TRUE;
						break;
					}
				}
			}
			delete LoopDatabase;

			// A root-motion clip whose motion source is a child bone (pelvis, as in the CC0 pack)
			// has a reference offset that the top-level skeleton root must absorb at clip switches.
			// OffsetRoll starts 10 units ahead of OffsetIdle, moves 100 units and ends with that
			// same residual; the loop must also start from the pose-matched frame.
			ESkeleton OffsetSkeleton(EString(PE_TEXT("SanityMMOffsetSkeleton")));
			TArray<SHORT> OffsetRootChildren;
			OffsetRootChildren.Add(1);
			OffsetRootChildren.Add(2);
			if ((!AddSkeletonBone(OffsetSkeleton, EString(PE_TEXT("root")), Vector3::Zero(), -1, OffsetRootChildren))
				|| (!AddSkeletonBone(OffsetSkeleton, EString(PE_TEXT("pelvis")), Vector3::Zero(), 0, TArray<SHORT>()))
				|| (!AddSkeletonBone(OffsetSkeleton, EString(PE_TEXT("foot_r")), Vector3::Zero(), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeletonAnimation OffsetAnimation(EString(PE_TEXT("SanityMMOffsetAnim")));
			auto AddOffsetClip = [&OffsetAnimation](const EString& InName, BOOL32 bInRootMotion
				, FLOAT InStartX, FLOAT InEndX) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve PelvisCurve(EString(PE_TEXT("pelvis")));
				PelvisCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f
					, Vector3(InStartX, 0.0f, 0.0f)));
				PelvisCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f
					, Vector3(InEndX, 0.0f, 0.0f)));
				Clip.AnimationCurves.Add(PelvisCurve);
				EBoneAnimationCurve FootCurve(EString(PE_TEXT("foot_r")));
				FootCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(0.0f
					, Quaternion::Identity()));
				FootCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(15.0f
					, Quaternion::Normalize(MakeQuaternion(Vector3::ZVector()
						, EMath::DegreesToRadians(60.0f)))));
				FootCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(30.0f
					, Quaternion::Identity()));
				Clip.AnimationCurves.Add(FootCurve);
				if (bInRootMotion != FALSE)
				{
					SetTestRootMotionProfile(Clip, EString(PE_TEXT("pelvis")));
				}
				return OffsetAnimation.AddAnimationClip(Clip);
			};
			if ((!AddOffsetClip(EString(PE_TEXT("OffsetIdle")), FALSE, 0.0f, 0.0f))
				|| (!AddOffsetClip(EString(PE_TEXT("OffsetRoll")), TRUE, 10.0f, 110.0f)))
			{
				return FALSE;
			}
			const EString OffsetJson(PE_TEXT(
				"{\"Name\":\"SanityMMOffsetHandoffDB\",\"Skeleton\":\"SanityMMOffsetSkeleton\",\"SampleRate\":10.0,"
				"\"RootBone\":\"pelvis\",\"FootBones\":[\"foot_r\"],"
				"\"FootContactUpAxis\":[0.0,0.0,1.0],\"GroundAxisX\":[1.0,0.0,0.0],"
				"\"GroundAxisY\":[0.0,1.0,0.0],\"TurnBone\":\"pelvis\",\"TurnUpAxis\":[0.0,1.0,0.0],"
				"\"TrajectoryOffsets\":[0.2,0.4,0.6],\"Inertialization\":true,"
				"\"Weights\":{\"RootVelocity\":1.0,\"Trajectory\":1.0,\"FootPosition\":0.0,"
				"\"FootVelocity\":0.0,\"TurnRate\":0.0,\"OneShotEntry\":0.0,\"Continuity\":0.0},"
				"\"Clips\":["
				"{\"Animation\":\"SanityMMOffsetAnim\",\"Clip\":\"OffsetIdle\",\"Role\":\"Locomotion\"},"
				"{\"Animation\":\"SanityMMOffsetAnim\",\"Clip\":\"OffsetRoll\",\"Loop\":false,\"Role\":\"Locomotion\"}]}"));
			EAnimMotionDatabase* OffsetDatabase = BuildTransientMotionDatabase(OffsetJson, Error);
			if ((!OffsetDatabase) || (!OffsetDatabase->IsValid()))
			{
				delete OffsetDatabase;
				return FALSE;
			}
			TArray<const ESkeletonAnimation*> OffsetAnimations;
			OffsetAnimations.SetNum(OffsetDatabase->Clips.Num());
			for (INT32 ClipIndex = 0; ClipIndex < OffsetAnimations.Num(); ClipIndex++)
			{
				OffsetAnimations[ClipIndex] = &OffsetAnimation;
			}
			EAnimGraphNode OffsetAuthoredNode = AuthoredNode;
			OffsetAuthoredNode.BlendTime = 0.2f;
			FAnimNode_GraphMotionMatching OffsetNode;
			TSharedPtr<const FMotionDatabaseBakedData> OffsetSharedData;
			if (!OffsetNode.Configure(OffsetAuthoredNode, &OffsetSkeleton, OffsetDatabase, OffsetAnimations
				, nullptr, &Context, OffsetSharedData, Error))
			{
				delete OffsetDatabase;
				return FALSE;
			}
			SetDesiredForwardSpeed(0.0f);
			FLOAT ActorX = 0.0f;
			FLOAT RenderedX = 0.0f;
			FAnimEvaluateContext OffsetEvaluateContext;
			OffsetEvaluateContext.bRootMotionEnabled = TRUE;
			auto StepOffset = [&]() -> void
			{
				OffsetNode.Update(UpdateContext);
				FAnimPose Pose;
				OffsetNode.Evaluate(OffsetEvaluateContext, Pose);
				if ((Pose.bValid != FALSE) && (Pose.RootMotion.bHasDelta != FALSE))
				{
					ActorX += Pose.RootMotion.DeltaPosition.x;
				}
				RenderedX = ((Pose.bValid != FALSE) && (Pose.LocalTransforms.Num() >= 2))
					? (ActorX + Pose.LocalTransforms[0].Position.x + Pose.LocalTransforms[1].Position.x) : 0.0f;
			};
			StepOffset();
			SetDesiredForwardSpeed(100.0f);
			BOOL32 bOffsetSelected = FALSE;
			for (INT32 Step = 0; Step < 20; Step++)
			{
				StepOffset();
				if (OffsetNode.GetCurrentClipName() == EString(PE_TEXT("OffsetRoll")))
				{
					bOffsetSelected = TRUE;
					break;
				}
			}
			BOOL32 bOffsetHandoff = FALSE;
			BOOL32 bOffsetFrameMatched = FALSE;
			FLOAT HandoffDrift = 0.0f;
			FLOAT LastRollRendered = RenderedX;
			if (bOffsetSelected != FALSE)
			{
				for (INT32 Step = 0; Step < 30; Step++)
				{
					const FLOAT BeforeRendered = RenderedX;
					StepOffset();
					if (OffsetNode.GetCurrentClipName() == EString(PE_TEXT("OffsetIdle")))
					{
						bOffsetHandoff = TRUE;
						LastRollRendered = BeforeRendered;
						FMotionMatchingDebugSnapshot HandoffSnapshot;
						if ((OffsetNode.GetDebugSnapshot(HandoffSnapshot) != FALSE)
							&& (HandoffSnapshot.CurrentTimeSeconds <= 0.01f))
						{
							bOffsetFrameMatched = TRUE;
						}
						break;
					}
					LastRollRendered = RenderedX;
				}
			}
			if (bOffsetHandoff != FALSE)
			{
				SetDesiredForwardSpeed(0.0f);
				for (INT32 Step = 0; Step < 6; Step++)
				{
					StepOffset();
					HandoffDrift = EMath::Max(HandoffDrift, EMath::Abs(RenderedX - LastRollRendered));
				}
			}
			const BOOL32 bOffsetContinuity = ((bOffsetSelected != FALSE) && (bOffsetHandoff != FALSE)
				&& (bOffsetFrameMatched != FALSE) && (HandoffDrift <= 0.5f)
				&& (EMath::Abs(ActorX - 100.0f) <= 0.5f)
				&& (EMath::Abs(RenderedX - 100.0f) <= 0.5f)) ? TRUE : FALSE;
			delete OffsetDatabase;
			return ((bSelectedOneShot != FALSE) && (bLoopedHandoff != FALSE)
				&& (bOffsetContinuity != FALSE)) ? TRUE : FALSE;
		}

		BOOL32 BuildRootMotionReferenceSkeletonAndClips(ESkeleton& OutSkeleton
			, ESkeletonAnimation& OutAnimation, FLOAT InDurationTicks, FLOAT InRollEndX)
		{
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			if ((!AddSkeletonBone(OutSkeleton, EString(PE_TEXT("root")), Vector3::Zero(), -1, RootChildren))
				|| (!AddSkeletonBone(OutSkeleton, EString(PE_TEXT("pelvis")), Vector3::Zero(), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeletonAnimationClip IdleClip(EString(PE_TEXT("Idle")));
			IdleClip.Duration = InDurationTicks;
			IdleClip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve IdlePelvis(EString(PE_TEXT("pelvis")));
			IdlePelvis.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
			IdlePelvis.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(InDurationTicks, Vector3::Zero()));
			IdleClip.AnimationCurves.Add(IdlePelvis);
			if (!OutAnimation.AddAnimationClip(IdleClip))
			{
				return FALSE;
			}
			ESkeletonAnimationClip RollClip(EString(PE_TEXT("Roll")));
			RollClip.Duration = InDurationTicks;
			RollClip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve RollPelvis(EString(PE_TEXT("pelvis")));
			RollPelvis.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(10.0f, 0.0f, 0.0f)));
			RollPelvis.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(InDurationTicks
				, Vector3(InRollEndX, 0.0f, 0.0f)));
			RollClip.AnimationCurves.Add(RollPelvis);
			SetTestRootMotionProfile(RollClip, EString(PE_TEXT("pelvis")));
			return OutAnimation.AddAnimationClip(RollClip);
		}

		BOOL32 BuildRootMotionReferenceAssets(ESkeletonAsset& OutSkeletonAsset
			, ESkeletonAnimationAsset& OutAnimationAsset)
		{
			ESkeleton* SkeletonResource = new ESkeleton(EString(PE_TEXT("SanityOffsetRootMotionSkeleton")));
			ESkeletonAnimation* AnimationResource = new ESkeletonAnimation(EString(PE_TEXT("SanityOffsetRootMotionAnimation")));
			if (!BuildRootMotionReferenceSkeletonAndClips(*SkeletonResource, *AnimationResource, 30.0f, 110.0f))
			{
				delete SkeletonResource;
				delete AnimationResource;
				return FALSE;
			}
			if (!OutSkeletonAsset.StorageResourceInternal([SkeletonResource]() -> ESkeleton* { return SkeletonResource; }))
			{
				delete SkeletonResource;
				delete AnimationResource;
				return FALSE;
			}
			if (!OutAnimationAsset.StorageResourceInternal([AnimationResource]() -> ESkeletonAnimation* { return AnimationResource; }))
			{
				delete AnimationResource;
				return FALSE;
			}
			return TRUE;
		}

		FLOAT GetTestComponentBoneX(const ESkeleton& InSkeleton
			, const TArray<EBoneTransform>& InPose, INT32 InBoneIndex)
		{
			if ((InBoneIndex < 0) || (InBoneIndex >= InSkeleton.GetBoneCount())
				|| (InBoneIndex >= InPose.Num()))
			{
				return 0.0f;
			}
			return EAnimPoseMath::GetBoneComponentPosition(InSkeleton, InPose, InBoneIndex).x;
		}

		BOOL32 RunBaseClipOffsetTransfer(BOOL32 bInInertialize, FLOAT& OutActorX
			, FLOAT& OutRenderedX, BOOL32& bOutIdempotent)
		{
			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity"))
				, EString(PE_TEXT("SanityOffsetRootMotionSkeleton"))
				, EString(PE_TEXT("SanityOffsetRootMotionSkeleton")));
			ESkeletonAnimationAsset AnimationAsset(EString(PE_TEXT("Sanity"))
				, EString(PE_TEXT("SanityOffsetRootMotionAnimation"))
				, EString(PE_TEXT("SanityOffsetRootMotionAnimation")));
			if (!BuildRootMotionReferenceAssets(SkeletonAsset, AnimationAsset))
			{
				return FALSE;
			}
			PSkeletalMeshComponent Component;
			Component.SetSkeletonAsset(&SkeletonAsset);
			if (!Component.SetAnimationAsset(&AnimationAsset))
			{
				return FALSE;
			}
			EAnimInstance* Instance = Component.GetAnimInstance();
			if (!Instance)
			{
				return FALSE;
			}
			Instance->SetRootMotionEnabled(TRUE);
			Instance->SetBaseClipInertializationEnabled(bInInertialize);
			if ((!Instance->Play(INT32(0), TRUE)) || (!Instance->Update(0.1f)) || (!Instance->Update(0.1f)))
			{
				return FALSE;
			}
			if (!Instance->Play(INT32(1), FALSE, 1.0f, 0.2f))
			{
				return FALSE;
			}
			FAnimAdvanceResult Advance;
			if (!Instance->Advance(0.1f, Advance))
			{
				return FALSE;
			}
			const ESkeleton* Skeleton = SkeletonAsset.GetStoragedResource();
			FAnimRootMotionDelta DeltaOne;
			FAnimRootMotionDelta DeltaTwo;
			if ((!Instance->EvaluatePose(Advance, Skeleton, Component.GetBoneMemoryPool(), DeltaOne))
				|| (!Instance->EvaluatePose(Advance, Skeleton, Component.GetBoneMemoryPool(), DeltaTwo)))
			{
				return FALSE;
			}
			bOutIdempotent = ((DeltaOne.bHasDelta == DeltaTwo.bHasDelta)
				&& IsVectorNearlyEqual(DeltaOne.DeltaPosition, DeltaTwo.DeltaPosition, 1.0e-3f)
				&& (EMath::Abs(DeltaOne.DeltaRotation.w - DeltaTwo.DeltaRotation.w) <= 1.0e-3f)) ? TRUE : FALSE;
			Instance->CommitSideEffects(Advance, DeltaOne);
			for (INT32 Step = 1; Step < 10; Step++)
			{
				Instance->Update(0.1f);
			}
			OutActorX = Component.GetTransform().GetLocation_Local().x;
			const TArray<EBoneTransform>& Pose = Component.GetBoneMemoryPool().GetBoneRelativeTransforms();
			if (Pose.Num() < 2)
			{
				return FALSE;
			}
			OutRenderedX = OutActorX + GetTestComponentBoneX(*Skeleton, Pose, 1);
			return TRUE;
		}

		BOOL32 CheckBaseClipRootMotionReferenceTransfer()
		{
			FLOAT ActorX = 0.0f;
			FLOAT RenderedX = 0.0f;
			BOOL32 bIdempotent = FALSE;
			if ((!RunBaseClipOffsetTransfer(FALSE, ActorX, RenderedX, bIdempotent))
				|| (EMath::Abs(ActorX - 85.0f) > 0.25f) || (EMath::Abs(RenderedX - 95.0f) > 0.25f)
				|| (bIdempotent == FALSE))
			{
				PE_LOG_ERROR(EString(PE_TEXT("Base clip linear reference transfer: actor="))
					+ EString::FromFloat(ActorX) + EString(PE_TEXT(" rendered="))
					+ EString::FromFloat(RenderedX) + EString(PE_TEXT(" idempotent="))
					+ EString::FromInt((bIdempotent != FALSE) ? 1 : 0));
				return FALSE;
			}
			FLOAT InertialActorX = 0.0f;
			FLOAT InertialRenderedX = 0.0f;
			BOOL32 bInertialIdempotent = FALSE;
			if ((!RunBaseClipOffsetTransfer(TRUE, InertialActorX, InertialRenderedX, bInertialIdempotent))
				|| (EMath::Abs(InertialActorX - 90.0f) > 0.25f)
				|| (EMath::Abs(InertialRenderedX - 100.0f) > 0.25f)
				|| (bInertialIdempotent == FALSE))
			{
				PE_LOG_ERROR(EString(PE_TEXT("Base clip inertial reference transfer: actor="))
					+ EString::FromFloat(InertialActorX) + EString(PE_TEXT(" rendered="))
					+ EString::FromFloat(InertialRenderedX));
				return FALSE;
			}

			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity"))
				, EString(PE_TEXT("SanityOffsetRootMotionSkeleton"))
				, EString(PE_TEXT("SanityOffsetRootMotionSkeleton")));
			ESkeletonAnimationAsset AnimationAsset(EString(PE_TEXT("Sanity"))
				, EString(PE_TEXT("SanityOffsetRootMotionAnimation"))
				, EString(PE_TEXT("SanityOffsetRootMotionAnimation")));
			if (!BuildRootMotionReferenceAssets(SkeletonAsset, AnimationAsset))
			{
				return FALSE;
			}
			PSkeletalMeshComponent Component;
			Component.SetSkeletonAsset(&SkeletonAsset);
			if (!Component.SetAnimationAsset(&AnimationAsset))
			{
				return FALSE;
			}
			EAnimInstance* Instance = Component.GetAnimInstance();
			if ((!Instance) || (!Instance->Play(INT32(0), TRUE)) || (!Instance->Update(0.1f)))
			{
				return FALSE;
			}
			Instance->SetRootMotionEnabled(FALSE);
			if (!Instance->Play(INT32(1), FALSE, 1.0f, 0.2f))
			{
				return FALSE;
			}
			FAnimAdvanceResult Advance;
			if (!Instance->Advance(0.1f, Advance))
			{
				return FALSE;
			}
			FAnimRootMotionDelta DisabledDelta;
			if (!Instance->EvaluatePose(Advance, SkeletonAsset.GetStoragedResource()
				, Component.GetBoneMemoryPool(), DisabledDelta))
			{
				return FALSE;
			}
			if (DisabledDelta.bHasDelta != FALSE)
			{
				return FALSE;
			}
			Instance->CommitSideEffects(Advance, DisabledDelta);
			Instance->Update(0.1f);
			Instance->Update(0.1f);
			return (EMath::Abs(Component.GetTransform().GetLocation_Local().x) <= 1.0e-4f) ? TRUE : FALSE;
		}

		BOOL32 RunMontageOffsetTransfer(BOOL32 bInInertialize, FLOAT& OutActorX, FLOAT& OutRenderedX)
		{
			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity"))
				, EString(PE_TEXT("SanityOffsetRootMotionSkeleton"))
				, EString(PE_TEXT("SanityOffsetRootMotionSkeleton")));
			ESkeletonAnimationAsset AnimationAsset(EString(PE_TEXT("Sanity"))
				, EString(PE_TEXT("SanityOffsetRootMotionAnimation"))
				, EString(PE_TEXT("SanityOffsetRootMotionAnimation")));
			if (!BuildRootMotionReferenceAssets(SkeletonAsset, AnimationAsset))
			{
				return FALSE;
			}
			PSkeletalMeshComponent Component;
			Component.SetSkeletonAsset(&SkeletonAsset);
			if (!Component.SetAnimationAsset(&AnimationAsset))
			{
				return FALSE;
			}
			EAnimInstance* Instance = Component.GetAnimInstance();
			if ((!Instance) || (!Instance->Play(INT32(0), TRUE)))
			{
				return FALSE;
			}
			Instance->SetRootMotionEnabled(TRUE);
			Instance->Update(0.1f);
			EAnimMontage Montage;
			Montage.Name = EString(PE_TEXT("SanityOffsetMontage"));
			EAnimMontageSection IdleSection;
			IdleSection.Name = EString(PE_TEXT("IdleSection"));
			IdleSection.ClipName = EString(PE_TEXT("Idle"));
			IdleSection.SlotName = EString(PE_TEXT("FullBody"));
			IdleSection.LoopMode = EAnimationLoopMode::ANIMATION_LOOP_REPEAT;
			IdleSection.PlayRate = 1.0f;
			IdleSection.BlendInSeconds = 0.01f;
			IdleSection.BlendOutSeconds = 0.01f;
			IdleSection.BoneMask.Weight = 1.0f;
			Montage.Sections.Add(IdleSection);
			EAnimMontageSection RollSection;
			RollSection.Name = EString(PE_TEXT("RollSection"));
			RollSection.ClipName = EString(PE_TEXT("Roll"));
			RollSection.SlotName = EString(PE_TEXT("FullBody"));
			RollSection.LoopMode = EAnimationLoopMode::ANIMATION_LOOP_ONCE;
			RollSection.PlayRate = 1.0f;
			RollSection.BlendInSeconds = 0.01f;
			RollSection.BlendOutSeconds = 0.01f;
			RollSection.BoneMask.Weight = 1.0f;
			RollSection.bInertialization = bInInertialize;
			Montage.Sections.Add(RollSection);
			if ((!Montage.RebuildMappings()) || (!Montage.IsValid()))
			{
				return FALSE;
			}
			if ((!Component.PlayMontage(&Montage, EString(PE_TEXT("IdleSection"))))
				|| (!Instance->Update(0.1f)))
			{
				return FALSE;
			}
			EAnimMontageInstance* MontageInstance = Component.GetMontageInstance();
			if ((!MontageInstance)
				|| (!MontageInstance->TransitionToSection(EString(PE_TEXT("RollSection")), 0.2f)))
			{
				return FALSE;
			}
			for (INT32 Step = 0; Step < 10; Step++)
			{
				Instance->Update(0.1f);
			}
			OutActorX = Component.GetTransform().GetLocation_Local().x;
			const TArray<EBoneTransform>& Pose = Component.GetBoneMemoryPool().GetBoneRelativeTransforms();
			if (Pose.Num() < 2)
			{
				return FALSE;
			}
			OutRenderedX = OutActorX + GetTestComponentBoneX(*SkeletonAsset.GetStoragedResource(), Pose, 1);
			return TRUE;
		}

		BOOL32 CheckMontageRootMotionReferenceTransfer()
		{
			FLOAT ActorX = 0.0f;
			FLOAT RenderedX = 0.0f;
			if ((!RunMontageOffsetTransfer(FALSE, ActorX, RenderedX))
				|| (EMath::Abs(ActorX - 85.0f) > 0.5f) || (EMath::Abs(RenderedX - 95.0f) > 0.5f))
			{
				PE_LOG_ERROR(EString(PE_TEXT("Montage linear reference transfer: actor="))
					+ EString::FromFloat(ActorX) + EString(PE_TEXT(" rendered="))
					+ EString::FromFloat(RenderedX));
				return FALSE;
			}
			FLOAT InertialActorX = 0.0f;
			FLOAT InertialRenderedX = 0.0f;
			if ((!RunMontageOffsetTransfer(TRUE, InertialActorX, InertialRenderedX))
				|| (EMath::Abs(InertialActorX - 90.0f) > 0.5f)
				|| (EMath::Abs(InertialRenderedX - 100.0f) > 0.5f))
			{
				PE_LOG_ERROR(EString(PE_TEXT("Montage inertial reference transfer: actor="))
					+ EString::FromFloat(InertialActorX) + EString(PE_TEXT(" rendered="))
					+ EString::FromFloat(InertialRenderedX));
				return FALSE;
			}
			return TRUE;
		}

		BOOL32 CheckStateMachineRootMotionReferenceTransfer()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityOffsetSMSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityOffsetSMAnimation")));
			if (!BuildRootMotionReferenceSkeletonAndClips(Skeleton, Animation, 30.0f, 110.0f))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}
			EAnimStateMachine Machine;
			Machine.Name = EString(PE_TEXT("SanityOffsetSMMachine"));
			EAnimStateMachineParameter GoParameter;
			GoParameter.Name = EString(PE_TEXT("Go"));
			GoParameter.Type = ANIM_PARAM_TRIGGER;
			Machine.Parameters.Add(GoParameter);
			EAnimStateMachineState IdleState;
			IdleState.Name = EString(PE_TEXT("IdleState"));
			IdleState.ClipName = EString(PE_TEXT("Idle"));
			IdleState.LoopMode = EAnimationLoopMode::ANIMATION_LOOP_REPEAT;
			Machine.States.Add(IdleState);
			EAnimStateMachineState RollState;
			RollState.Name = EString(PE_TEXT("RollState"));
			RollState.ClipName = EString(PE_TEXT("Roll"));
			RollState.LoopMode = EAnimationLoopMode::ANIMATION_LOOP_REPEAT;
			Machine.States.Add(RollState);
			EAnimStateMachineTransition ToRoll;
			ToRoll.FromStateIndex = 0;
			ToRoll.ToStateIndex = 1;
			ToRoll.BlendSeconds = 0.2f;
			EAnimStateMachineCondition GoCondition;
			GoCondition.ParameterIndex = 0;
			GoCondition.Compare = ANIM_COMPARE_TRIGGER;
			ToRoll.Conditions.Add(GoCondition);
			Machine.Transitions.Add(ToRoll);
			Machine.EntryStateIndex = 0;
			if ((!Machine.RebuildMappings()) || (!Machine.IsValid()))
			{
				return FALSE;
			}
			FAnimParameterBlock Parameters;
			FAnimNode_StateMachine Node;
			Node.SetForcePerStateSources(TRUE);
			Node.SetContext(&Skeleton, &Binding, &Animation, nullptr);
			if (!Node.SetMachine(&Machine, Parameters))
			{
				return FALSE;
			}
			FAnimUpdateContext UpdateContext;
			UpdateContext.DeltaSeconds = 0.1f;
			UpdateContext.bRootMotionEnabled = TRUE;
			FAnimEvaluateContext EvaluateContext;
			EvaluateContext.Skeleton = &Skeleton;
			EvaluateContext.Binding = &Binding;
			EvaluateContext.bRootMotionEnabled = TRUE;
			Node.Update(UpdateContext);
			FAnimPose InitialPose;
			Node.Evaluate(EvaluateContext, InitialPose);
			if (InitialPose.bValid == FALSE)
			{
				return FALSE;
			}
			if (!Parameters.SetTrigger(EString(PE_TEXT("Go"))))
			{
				return FALSE;
			}
			FLOAT ActorX = 0.0f;
			FLOAT RenderedX = 0.0f;
			BOOL32 bIdempotent = TRUE;
			for (INT32 Step = 0; Step < 10; Step++)
			{
				Node.Update(UpdateContext);
				FAnimPose Pose;
				Node.Evaluate(EvaluateContext, Pose);
				if ((Step == 0) && (Pose.bValid != FALSE))
				{
					FAnimRootMotionDelta FirstDelta = Pose.RootMotion;
					FAnimPose SecondPose;
					Node.Evaluate(EvaluateContext, SecondPose);
					bIdempotent = ((SecondPose.bValid != FALSE)
						&& IsVectorNearlyEqual(FirstDelta.DeltaPosition
							, SecondPose.RootMotion.DeltaPosition, 1.0e-3f)) ? TRUE : FALSE;
					if (SecondPose.bValid != FALSE)
					{
						Pose = SecondPose;
					}
				}
				if ((Pose.bValid == FALSE) || (Pose.LocalTransforms.Num() < 2))
				{
					return FALSE;
				}
				ActorX += Pose.RootMotion.DeltaPosition.x;
				RenderedX = ActorX + GetTestComponentBoneX(Skeleton, Pose.LocalTransforms, 1);
			}
			if ((bIdempotent == FALSE) || (EMath::Abs(ActorX - 85.0f) > 0.5f)
				|| (EMath::Abs(RenderedX - 95.0f) > 0.5f))
			{
				PE_LOG_ERROR(EString(PE_TEXT("State machine reference transfer: actor="))
					+ EString::FromFloat(ActorX) + EString(PE_TEXT(" rendered="))
					+ EString::FromFloat(RenderedX) + EString(PE_TEXT(" idempotent="))
					+ EString::FromInt((bIdempotent != FALSE) ? 1 : 0));
				return FALSE;
			}
			return TRUE;
		}

		BOOL32 RunBlendListOffsetTest(BOOL32 bInInertialize, FLOAT& OutActorX, FLOAT& OutRenderedX
			, BOOL32& bOutIdempotent)
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityOffsetBlendListSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityOffsetBlendListAnimation")));
			if (!BuildRootMotionReferenceSkeletonAndClips(Skeleton, Animation, 60.0f, 210.0f))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}
			EAnimationClipPlayer PlayerA;
			EAnimationClipPlayer PlayerB;
			PlayerA.SetClip(Animation.GetAnimationClip(0), 0);
			PlayerB.SetClip(Animation.GetAnimationClip(1), 1);
			PlayerA.SetLoopMode(ANIMATION_LOOP_REPEAT);
			PlayerB.SetLoopMode(ANIMATION_LOOP_REPEAT);
			PlayerA.Play();
			PlayerB.Play();
			FAnimNode_SequencePlayer NodeA;
			FAnimNode_SequencePlayer NodeB;
			NodeA.Initialize(PlayerA, Binding);
			NodeB.Initialize(PlayerB, Binding);

			TArray<FAnimParameterInit> ParameterInits;
			FAnimParameterInit WeightZero;
			WeightZero.Name = EString(PE_TEXT("W0"));
			WeightZero.Type = EAnimParameterValueType::Float;
			WeightZero.DefaultFloat = 1.0f;
			ParameterInits.Add(WeightZero);
			FAnimParameterInit WeightOne;
			WeightOne.Name = EString(PE_TEXT("W1"));
			WeightOne.Type = EAnimParameterValueType::Float;
			WeightOne.DefaultFloat = 0.0f;
			ParameterInits.Add(WeightOne);
			FAnimParameterBlock Parameters;
			Parameters.Initialize(ParameterInits);

			EAnimGraphNode Authored;
			Authored.Name = EString(PE_TEXT("Blend"));
			Authored.Type = EAnimGraphNodeType::BlendList;
			Authored.InputWeightParameters.Add(EString(PE_TEXT("W0")));
			Authored.InputWeightParameters.Add(EString(PE_TEXT("W1")));
			Authored.bBlendListInertialization = bInInertialize;
			Authored.BlendTime = 0.2f;
			FAnimNode_Graph BlendNode;
			if (!BlendNode.Configure(Authored, &Skeleton, &Binding, &Parameters))
			{
				return FALSE;
			}
			FAnimGraphInstance Graph;
			Graph.SetBoneNum(Skeleton.GetBoneCount());
			const INT32 PoseA = Graph.AllocatePose();
			const INT32 PoseB = Graph.AllocatePose();
			const INT32 PoseOut = Graph.AllocatePose();
			NodeA.SetPoseIndex(PoseA);
			NodeB.SetPoseIndex(PoseB);
			TArray<INT32> Inputs;
			Inputs.Add(PoseA);
			Inputs.Add(PoseB);
			TArray<FAnimNode*> InputNodes;
			InputNodes.Add(&NodeA);
			InputNodes.Add(&NodeB);
			BlendNode.SetPoseIndex(PoseOut);
			BlendNode.SetInputPoseIndices(Inputs);
			BlendNode.SetInputNodes(InputNodes);
			Graph.AddNode(&NodeA);
			Graph.AddNode(&NodeB);
			Graph.AddNode(&BlendNode);
			Graph.SetOutputPoseIndex(PoseOut);

			FAnimUpdateContext UpdateContext;
			UpdateContext.DeltaSeconds = 0.1f;
			UpdateContext.bRootMotionEnabled = TRUE;
			FAnimEvaluateContext EvaluateContext;
			EvaluateContext.Skeleton = &Skeleton;
			EvaluateContext.Binding = &Binding;
			EvaluateContext.bRootMotionEnabled = TRUE;
			auto AdvancePlayers = [&PlayerA, &PlayerB]() -> void
			{
				PlayerA.Advance(0.1f);
				PlayerB.Advance(0.1f);
			};
			for (INT32 Step = 0; Step < 2; Step++)
			{
				AdvancePlayers();
				Graph.Update(UpdateContext);
				Graph.Evaluate(EvaluateContext);
			}
			Parameters.SetFloat(EString(PE_TEXT("W0")), 0.0f);
			Parameters.SetFloat(EString(PE_TEXT("W1")), 1.0f);
			FLOAT ActorX = 0.0f;
			FLOAT RenderedX = 0.0f;
			bOutIdempotent = TRUE;
			for (INT32 Step = 0; Step < 10; Step++)
			{
				AdvancePlayers();
				Graph.Update(UpdateContext);
				const FAnimPose& Pose = Graph.Evaluate(EvaluateContext);
				if ((Step == 0) && (Pose.bValid != FALSE))
				{
					const FAnimRootMotionDelta FirstDelta = Pose.RootMotion;
					const FAnimPose& SecondPose = Graph.Evaluate(EvaluateContext);
					bOutIdempotent = ((SecondPose.bValid != FALSE)
						&& IsVectorNearlyEqual(FirstDelta.DeltaPosition
							, SecondPose.RootMotion.DeltaPosition, 1.0e-3f)) ? TRUE : FALSE;
				}
				if ((Pose.bValid == FALSE) || (Pose.LocalTransforms.Num() < 2))
				{
					return FALSE;
				}
				ActorX += Pose.RootMotion.DeltaPosition.x;
				RenderedX = ActorX + GetTestComponentBoneX(Skeleton, Pose.LocalTransforms, 1);
			}
			OutActorX = ActorX;
			OutRenderedX = RenderedX;
			return TRUE;
		}

		BOOL32 CheckBlendListRootMotionReferenceTransfer()
		{
			FLOAT ActorX = 0.0f;
			FLOAT RenderedX = 0.0f;
			BOOL32 bIdempotent = FALSE;
			if ((!RunBlendListOffsetTest(FALSE, ActorX, RenderedX, bIdempotent))
				|| (EMath::Abs(ActorX - 90.0f) > 0.5f) || (EMath::Abs(RenderedX - 100.0f) > 0.5f)
				|| (bIdempotent == FALSE))
			{
				PE_LOG_ERROR(EString(PE_TEXT("BlendList linear reference transfer: actor="))
					+ EString::FromFloat(ActorX) + EString(PE_TEXT(" rendered="))
					+ EString::FromFloat(RenderedX) + EString(PE_TEXT(" idempotent="))
					+ EString::FromInt((bIdempotent != FALSE) ? 1 : 0));
				return FALSE;
			}
			FLOAT InertialActorX = 0.0f;
			FLOAT InertialRenderedX = 0.0f;
			BOOL32 bInertialIdempotent = FALSE;
			if ((!RunBlendListOffsetTest(TRUE, InertialActorX, InertialRenderedX, bInertialIdempotent))
				|| (EMath::Abs(InertialActorX - 90.0f) > 0.5f)
				|| (EMath::Abs(InertialRenderedX - 100.0f) > 0.5f)
				|| (bInertialIdempotent == FALSE))
			{
				PE_LOG_ERROR(EString(PE_TEXT("BlendList inertial reference transfer: actor="))
					+ EString::FromFloat(InertialActorX) + EString(PE_TEXT(" rendered="))
					+ EString::FromFloat(InertialRenderedX));
				return FALSE;
			}
			return TRUE;
		}

		BOOL32 CheckBlendSpaceRootMotionReferenceTransfer()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityOffsetBlendSpaceSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityOffsetBlendSpaceAnimation")));
			if (!BuildRootMotionReferenceSkeletonAndClips(Skeleton, Animation, 60.0f, 210.0f))
			{
				return FALSE;
			}
			EAnimBlendSpace BlendSpace;
			BlendSpace.Name = EString(PE_TEXT("SanityOffsetBlendSpace"));
			BlendSpace.AnimationAssetName = EString(PE_TEXT("SanityOffsetBlendSpaceAnimation"));
			BlendSpace.AxisXName = EString(PE_TEXT("Speed"));
			BlendSpace.MinX = 0.0f;
			BlendSpace.MaxX = 10.0f;
			BlendSpace.bSyncPhases = FALSE;
			EAnimBlendSpaceSample IdleSample;
			IdleSample.ClipName = EString(PE_TEXT("Idle"));
			IdleSample.X = 0.0f;
			BlendSpace.Samples.Add(IdleSample);
			EAnimBlendSpaceSample RollSample;
			RollSample.ClipName = EString(PE_TEXT("Roll"));
			RollSample.X = 10.0f;
			BlendSpace.Samples.Add(RollSample);
			if (!BlendSpace.IsValid())
			{
				return FALSE;
			}
			TArray<const ESkeletonAnimation*> Samples;
			Samples.Add(&Animation);
			Samples.Add(&Animation);
			FAnimNode_BlendSpace Node;
			if (!Node.SetBlendSpace(&BlendSpace, &Skeleton, Samples))
			{
				return FALSE;
			}
			FAnimUpdateContext UpdateContext;
			UpdateContext.DeltaSeconds = 0.1f;
			UpdateContext.bRootMotionEnabled = TRUE;
			FAnimEvaluateContext EvaluateContext;
			EvaluateContext.Skeleton = &Skeleton;
			EvaluateContext.bRootMotionEnabled = TRUE;
			Node.SetSamplePosition(0.0f, 0.0f);
			for (INT32 Step = 0; Step < 2; Step++)
			{
				Node.Update(UpdateContext);
				FAnimPose Pose;
				Node.Evaluate(EvaluateContext, Pose);
			}
			Node.SetSamplePosition(10.0f, 0.0f);
			FLOAT ActorX = 0.0f;
			FLOAT RenderedX = 0.0f;
			for (INT32 Step = 0; Step < 10; Step++)
			{
				Node.Update(UpdateContext);
				FAnimPose Pose;
				Node.Evaluate(EvaluateContext, Pose);
				if ((Pose.bValid == FALSE) || (Pose.LocalTransforms.Num() < 2))
				{
					return FALSE;
				}
				ActorX += Pose.RootMotion.DeltaPosition.x;
				RenderedX = ActorX + GetTestComponentBoneX(Skeleton, Pose.LocalTransforms, 1);
			}
			if ((EMath::Abs(ActorX - 90.0f) > 0.5f) || (EMath::Abs(RenderedX - 100.0f) > 0.5f))
			{
				PE_LOG_ERROR(EString(PE_TEXT("BlendSpace reference transfer: actor="))
					+ EString::FromFloat(ActorX) + EString(PE_TEXT(" rendered="))
					+ EString::FromFloat(RenderedX));
				return FALSE;
			}
			return TRUE;
		}

		BOOL32 CheckClipRootMotionEditorAndSidecar()
		{
			const ESkeletonAsset* SkeletonAsset = nullptr;
			if ((!ESkeletonAssetManager::GetManagerSingleton()->LoadSkeletonAsset(
				EBaseSettings::ENGINE_SKELETON_PATH, EString(PE_TEXT("MaleMannequin_Skeleton"))
				, SkeletonAsset, TRUE)) || (!SkeletonAsset))
			{
				return FALSE;
			}
			const ESkeleton* Skeleton = SkeletonAsset->GetStoragedResource();
			if (!Skeleton)
			{
				return FALSE;
			}
			EString ValidBone;
			const ESkeleton::EBonePart& SkeletonBones = Skeleton->GetBonePart();
			for (INT32 BoneIndex = 0; BoneIndex < SkeletonBones.Num(); BoneIndex++)
			{
				if ((SkeletonBones[BoneIndex].Name.Length() > 0u)
					&& (Skeleton->GetBoneMapping().FindValueAsPtr(SkeletonBones[BoneIndex].Name) != nullptr))
				{
					ValidBone = SkeletonBones[BoneIndex].Name;
					break;
				}
			}
			if (ValidBone.Length() <= 0u)
			{
				return FALSE;
			}

			// Draft validation, Undo/Redo and copy-on-write apply on a synthetic resource.
			ESkeletonAnimation* SynthAnimation = new ESkeletonAnimation(EString(PE_TEXT("SanityClipDocAnim")));
			SynthAnimation->SetSkeletonName(SkeletonAsset->GetAssetName());
			ESkeletonAnimationClip MoveClip(EString(PE_TEXT("Move")));
			MoveClip.Duration = 30.0f;
			MoveClip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve MoveCurve(ValidBone);
			MoveCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
			MoveCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3::Zero()));
			MoveClip.AnimationCurves.Add(MoveCurve);
			ESkeletonAnimationClip IdleClip(EString(PE_TEXT("Idle")));
			IdleClip.Duration = 30.0f;
			IdleClip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve IdleCurve(ValidBone);
			IdleCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
			IdleCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3::Zero()));
			IdleClip.AnimationCurves.Add(IdleCurve);
			if ((!SynthAnimation->AddAnimationClip(MoveClip)) || (!SynthAnimation->AddAnimationClip(IdleClip)))
			{
				delete SynthAnimation;
				return FALSE;
			}
			ESkeletonAnimationAsset SynthAsset(EString(PE_TEXT("Sanity"))
				, EString(PE_TEXT("SanityClipRootMotionDoc"))
				, EString(PE_TEXT("SanityClipRootMotionDoc")));
			if (!SynthAsset.StorageResourceInternal([SynthAnimation]() -> ESkeletonAnimation* { return SynthAnimation; }))
			{
				delete SynthAnimation;
				return FALSE;
			}
			FClipDocument Document;
			EString Error;
			if (!Document.Initialize(EString(PE_TEXT("Sanity/")), EString(PE_TEXT("SanityClipRootMotionDoc"))
				, &SynthAsset, Error))
			{
				return FALSE;
			}
			FAnimationRootMotionProfile Profile;
			Profile.bEnabled = TRUE;
			Profile.SourceBoneName = EString(PE_TEXT("DefinitelyMissingRootMotionBone"));
			Profile.TranslationMode = EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_GROUND_PLANE;
			Profile.RotationMode = EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_YAW;
			Profile.GroundAxis = Vector3(0.0f, 1.0f, 0.0f);
			Profile.Scale = 1.0f;
			if (Document.CommitRootMotion(0, Profile, Error))
			{
				return FALSE;
			}
			Profile.SourceBoneName = ValidBone;
			Profile.TranslationMode = EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_NONE;
			Profile.RotationMode = EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_NONE;
			if (Document.CommitRootMotion(0, Profile, Error))
			{
				return FALSE;
			}
			Profile.TranslationMode = EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_GROUND_PLANE;
			Profile.RotationMode = EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_YAW;
			Profile.GroundAxis = Vector3::Zero();
			if (Document.CommitRootMotion(0, Profile, Error))
			{
				return FALSE;
			}
			Profile.GroundAxis = Vector3(0.0f, 1.0f, 0.0f);
			Profile.Scale = 0.0f;
			if (Document.CommitRootMotion(0, Profile, Error))
			{
				return FALSE;
			}
			Profile.Scale = 1.0f;
			Document.Commands.BeginTransaction(Document.CaptureSnapshot());
			if (!Document.CommitRootMotion(0, Profile, Error))
			{
				return FALSE;
			}
			Document.Commands.CommitTransaction(Document.CaptureSnapshot());
			if (!Document.GetDraftRootMotions()[0].IsEnabled())
			{
				return FALSE;
			}
			FEditorSnapshot Snapshot;
			if (!Document.Commands.Undo(Document.CaptureSnapshot(), Snapshot))
			{
				return FALSE;
			}
			Document.RestoreSnapshot(Snapshot);
			if (Document.GetDraftRootMotions()[0].IsEnabled())
			{
				return FALSE;
			}
			if (!Document.Commands.Redo(Document.CaptureSnapshot(), Snapshot))
			{
				return FALSE;
			}
			Document.RestoreSnapshot(Snapshot);
			if (!Document.GetDraftRootMotions()[0].IsEnabled()
				|| (Document.GetDraftRootMotions()[0].SourceBoneName != ValidBone))
			{
				return FALSE;
			}
			if (!Document.Apply(Error) || (!Document.GetAsset()))
			{
				return FALSE;
			}
			const ESkeletonAnimation* AppliedAnimation = Document.GetAsset()->GetStoragedResource();
			if ((!AppliedAnimation) || (!AppliedAnimation->GetAnimationClip(0))
				|| (!AppliedAnimation->GetAnimationClip(0)->RootMotion.IsEnabled())
				|| (AppliedAnimation->GetAnimationClip(0)->RootMotion.SourceBoneName != ValidBone))
			{
				return FALSE;
			}

			// Sidecar write -> import -> PAsset field round trip on a copied raw source.
			const std::filesystem::path TempRoot = std::filesystem::path(
				*EString(EBaseSettings::ENGINE_ANIMATION_PATH)) / "SanityRootMotionCheck";
			const std::filesystem::path SourceDirectory = TempRoot / "Source";
			const std::filesystem::path AssetDirectory = TempRoot / "Anims";
			std::error_code CleanupError;
			std::filesystem::remove_all(TempRoot, CleanupError);
			std::filesystem::create_directories(SourceDirectory, CleanupError);
			std::filesystem::create_directories(AssetDirectory, CleanupError);
			const std::filesystem::path SourceFile = SourceDirectory / "SanityOtherSource.glb";
			const std::filesystem::path OriginalSource = std::filesystem::path(
				*EString(EBaseSettings::ENGINE_ASSET_DIRECTORY))
				/ "EngineModels/SceneModels/MaleMannequin/Male mannequin-Other.glb";
			std::filesystem::copy_file(OriginalSource, SourceFile
				, std::filesystem::copy_options::overwrite_existing, CleanupError);
			if (CleanupError)
			{
				return FALSE;
			}
			const EString SourceFullPath = EString(SourceFile.string().c_str());
			const EString AssetDirText = EString(AssetDirectory.string().c_str()) + EString(PE_TEXT("/"));
			const EString AssetName(PE_TEXT("SanityRootMotionRoundTrip"));
			auto DoImport = [&AssetDirText, &AssetName, &SourceFullPath]() -> BOOL32
			{
				return EAnimationManager::GetManagerSingleton()->ImportSkeletonAnimation(
					AssetName, SourceFullPath, AssetDirText
					, EString(PE_TEXT("MaleMannequin_Skeleton")), EString(), EString()
					, TRUE, TRUE, TArray<EString>(), 16, FALSE, 0, EString());
			};
			if (!DoImport())
			{
				std::filesystem::remove_all(TempRoot, CleanupError);
				return FALSE;
			}
			const ESkeletonAnimationAsset* FirstAsset = nullptr;
			if ((!EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
				AssetDirText, AssetName, FirstAsset, TRUE)) || (!FirstAsset))
			{
				std::filesystem::remove_all(TempRoot, CleanupError);
				return FALSE;
			}
			const ESkeletonAnimation* FirstAnimation = FirstAsset->GetStoragedResource();
			if ((!FirstAnimation) || (FirstAnimation->GetAnimationClipNum() <= 0))
			{
				std::filesystem::remove_all(TempRoot, CleanupError);
				return FALSE;
			}
			const INT32 ClipCount = FirstAnimation->GetAnimationClipNum();
			TArray<FAnimationRootMotionProfile> RootMotions;
			RootMotions.SetNum(ClipCount);
			RootMotions[0].bEnabled = TRUE;
			RootMotions[0].SourceBoneName = ValidBone;
			RootMotions[0].TranslationMode = EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_GROUND_PLANE;
			RootMotions[0].RotationMode = EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_YAW;
			RootMotions[0].GroundAxis = Vector3(0.0f, 1.0f, 0.0f);
			RootMotions[0].Scale = 1.0f;
			if (ClipCount > 1)
			{
				RootMotions[1].bEnabled = TRUE;
				RootMotions[1].SourceBoneName = ValidBone;
				RootMotions[1].TranslationMode = EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_FULL3D;
				RootMotions[1].RotationMode = EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_FULL3D;
				RootMotions[1].GroundAxis = Vector3(0.0f, 1.0f, 0.0f);
				RootMotions[1].Scale = 1.25f;
			}
			const EString SidecarPath = EString(PE_TEXT("SanitySidecarMerge.rootmotion.json"));
			const std::filesystem::path SidecarFile = SourceDirectory / "SanityOtherSource.rootmotion.json";
			const EString ExistingSidecar(PE_TEXT(
				"{\"Clips\":[{\"Name\":\"KeepMe\",\"SourceBone\":\"pelvis\","
				"\"Translation\":\"GroundPlane\",\"Rotation\":\"Yaw\","
				"\"GroundAxis\":[0.0,1.0,0.0],\"Scale\":1.0}]}"));
			(void)SidecarPath;
			if (!EFileHelper::SaveStringToFile(EString(SidecarFile.string().c_str()), ExistingSidecar))
			{
				std::filesystem::remove_all(TempRoot, CleanupError);
				return FALSE;
			}
			if (!FClipDocument::WriteRootMotionSidecarFile(EString(SidecarFile.string().c_str())
				, FirstAnimation, RootMotions, Error))
			{
				std::filesystem::remove_all(TempRoot, CleanupError);
				return FALSE;
			}
			EString SidecarText;
			if ((!EFileHelper::ReadFileAsString(EString(SidecarFile.string().c_str()), SidecarText))
				|| (SidecarText.Find(EString(PE_TEXT("KeepMe"))) < 0))
			{
				std::filesystem::remove_all(TempRoot, CleanupError);
				return FALSE;
			}
			if (!DoImport())
			{
				std::filesystem::remove_all(TempRoot, CleanupError);
				return FALSE;
			}
			const ESkeletonAnimationAsset* ReloadedAsset = nullptr;
			if (!EAnimationManager::GetManagerSingleton()->ReloadSkeletonAnimationAsset(
				AssetDirText, AssetName, ReloadedAsset, Error) || (!ReloadedAsset))
			{
				std::filesystem::remove_all(TempRoot, CleanupError);
				return FALSE;
			}
			const ESkeletonAnimation* ReloadedAnimation = ReloadedAsset->GetStoragedResource();
			const ESkeletonAnimationClip* RoundTripClip0 = ((ReloadedAnimation)
				? ReloadedAnimation->GetAnimationClip(0) : nullptr);
			if ((!RoundTripClip0) || (!RoundTripClip0->RootMotion.IsEnabled())
				|| (RoundTripClip0->RootMotion.SourceBoneName != ValidBone)
				|| (RoundTripClip0->RootMotion.TranslationMode != EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_GROUND_PLANE)
				|| (RoundTripClip0->RootMotion.RotationMode != EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_YAW)
				|| (EMath::Abs(RoundTripClip0->RootMotion.Scale - 1.0f) > 1.0e-4f))
			{
				std::filesystem::remove_all(TempRoot, CleanupError);
				return FALSE;
			}
			if (ClipCount > 1)
			{
				const ESkeletonAnimationClip* RoundTripClip1 =
					((ReloadedAnimation) ? ReloadedAnimation->GetAnimationClip(1) : nullptr);
				if ((!RoundTripClip1) || (!RoundTripClip1->RootMotion.IsEnabled())
					|| (RoundTripClip1->RootMotion.TranslationMode != EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_FULL3D)
					|| (RoundTripClip1->RootMotion.RotationMode != EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_FULL3D)
					|| (EMath::Abs(RoundTripClip1->RootMotion.Scale - 1.25f) > 1.0e-4f))
				{
					std::filesystem::remove_all(TempRoot, CleanupError);
					return FALSE;
				}
			}
			// Disabling a profile removes its entry on the next sidecar write; a reimport must
			// disable the clip again while keeping the other profile and unknown entries.
			RootMotions[0].bEnabled = FALSE;
			if (!FClipDocument::WriteRootMotionSidecarFile(EString(SidecarFile.string().c_str())
				, ReloadedAnimation, RootMotions, Error))
			{
				std::filesystem::remove_all(TempRoot, CleanupError);
				return FALSE;
			}
			if ((!DoImport()) || (!EAnimationManager::GetManagerSingleton()->ReloadSkeletonAnimationAsset(
				AssetDirText, AssetName, ReloadedAsset, Error)) || (!ReloadedAsset))
			{
				std::filesystem::remove_all(TempRoot, CleanupError);
				return FALSE;
			}
			const ESkeletonAnimation* DisabledAnimation = ReloadedAsset->GetStoragedResource();
			const ESkeletonAnimationClip* DisabledClip0 = ((DisabledAnimation)
				? DisabledAnimation->GetAnimationClip(0) : nullptr);
			const ESkeletonAnimationClip* KeptClip1 = ((DisabledAnimation)
				? DisabledAnimation->GetAnimationClip(1) : nullptr);
			BOOL32 bResult = ((DisabledClip0) && (DisabledClip0->RootMotion.IsEnabled() == FALSE)) ? TRUE : FALSE;
			if (ClipCount > 1)
			{
				bResult = ((bResult != FALSE) && (KeptClip1)
					&& (KeptClip1->RootMotion.IsEnabled() != FALSE)) ? TRUE : FALSE;
			}
			std::filesystem::remove_all(TempRoot, CleanupError);
			return bResult;
		}

		BOOL32 CheckPlatformWindowRectFit()
		{
			auto CheckRect = [](const RECT& InInput, const RECT& InWork
				, LONG InLeft, LONG InTop, LONG InRight, LONG InBottom) -> BOOL32
			{
				RECT Fit = InInput;
				CImGUIManager::FitViewportWindowRectToWorkArea(Fit, InWork);
				const BOOL32 bOk = ((Fit.left == InLeft) && (Fit.top == InTop)
					&& (Fit.right == InRight) && (Fit.bottom == InBottom)) ? TRUE : FALSE;
				if (bOk == FALSE)
				{
					PE_LOG_ERROR(EString(PE_TEXT("WindowRectFit mismatch: in=")) + ToString(InInput.left)
						+ EString(PE_TEXT(",")) + ToString(InInput.top) + EString(PE_TEXT(","))
						+ ToString(InInput.right) + EString(PE_TEXT(",")) + ToString(InInput.bottom)
						+ EString(PE_TEXT(" fit=")) + ToString(Fit.left) + EString(PE_TEXT(","))
						+ ToString(Fit.top) + EString(PE_TEXT(",")) + ToString(Fit.right)
						+ EString(PE_TEXT(",")) + ToString(Fit.bottom));
				}
				return bOk;
			};
			// Negative-coordinate secondary monitor on the left of the primary output.
			const RECT LeftWork = { -1920, 0, 0, 1040 };
			if (CheckRect(RECT{ -2100, 40, -200, 840 }, LeftWork, -1920, 40, -20, 840) == FALSE)
			{
				return FALSE;
			}
			// Moving a window fully onto the negative monitor preserves its coordinates.
			if (CheckRect(RECT{ -1500, 100, -1000, 700 }, LeftWork, -1500, 100, -1000, 700) == FALSE)
			{
				return FALSE;
			}
			// Oversized restored window shrinks to the work area instead of extending off-screen.
			const RECT MainWork = { 0, 0, 1920, 1040 };
			if (CheckRect(RECT{ 120, 80, 4520, 2480 }, MainWork, 0, 0, 1920, 1040) == FALSE)
			{
				return FALSE;
			}
			// Completely off the right/bottom side pulls fully reachable.
			if (CheckRect(RECT{ 3000, 2000, 3400, 2400 }, MainWork, 1520, 640, 1920, 1040) == FALSE)
			{
				return FALSE;
			}
			// Partially out the top-left keeps its size and moves inside.
			if (CheckRect(RECT{ -120, -90, 280, 310 }, MainWork, 0, 0, 400, 400) == FALSE)
			{
				return FALSE;
			}
			// An utterly off-screen window on a monitor that is gone is pulled nearest work area.
			if (CheckRect(RECT{ 9000, -4000, 9600, -3200 }, LeftWork, -600, 0, 0, 800) == FALSE)
			{
				return FALSE;
			}
			return TRUE;
		}

		BOOL32 CheckAdditiveSyncReferenceDiagnostics()
		{
			ESkeletonAnimation* AnimResource = new ESkeletonAnimation(EString(PE_TEXT("SanityAdditiveSyncDiagAnim")));
			auto AddClip = [&AnimResource](const EString& InName, BOOL32 bSyncTag) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve Curve(EString(PE_TEXT("Root")));
				Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
				Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3::Zero()));
				Clip.AnimationCurves.Add(Curve);
				if (bSyncTag != FALSE)
				{
					Clip.Tags.Add(EString(RetargetSyncReferenceTimeClipTag));
				}
				return AnimResource->AddAnimationClip(Clip);
			};
			if ((!AddClip(EString(PE_TEXT("Base")), FALSE))
				|| (!AddClip(EString(PE_TEXT("Source")), FALSE))
				|| (!AddClip(EString(PE_TEXT("Reference")), TRUE)))
			{
				delete AnimResource;
				return FALSE;
			}
			const EString AnimAssetName(PE_TEXT("SanityAdditiveSyncDiagAnim"));
			ESkeletonAnimationAsset AnimAsset(EString(EBaseSettings::ENGINE_ANIMATION_PATH)
				, AnimAssetName, AnimAssetName);
			if (!AnimAsset.StorageResourceInternal([AnimResource]() -> ESkeletonAnimation*
				{
					return AnimResource;
				}))
			{
				delete AnimResource;
				return FALSE;
			}
			EString Error;
			if (!EAnimationManager::GetManagerSingleton()->SaveSkeletonAnimationAsset(&AnimAsset, Error))
			{
				return FALSE;
			}
			auto BuildGraphJson = [](const CHAR* InReference) -> EString
			{
				return EString(PE_TEXT("{\"Name\":\"SanityAdditiveSyncGraph\",\"Animation\":\"SanityAdditiveSyncDiagAnim\","
					"\"Parameters\":[],\"Nodes\":["))
					+ EString(PE_TEXT("{\"Name\":\"Base\",\"Type\":\"Sequence\",\"Clip\":\"Base\"},"))
					+ EString(PE_TEXT("{\"Name\":\"Add\",\"Type\":\"Additive\",\"Animation\":\"SanityAdditiveSyncDiagAnim\","))
					+ EString(PE_TEXT("\"Clip\":\"Source\",\"Reference\":\"")) + EString(InReference)
					+ EString(PE_TEXT("\",\"Inputs\":[\"Base\"]},"))
					+ EString(PE_TEXT("{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Add\"]}],\"Output\":\"Output\"}"));
			};
			EAnimGraph* BadGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(
				BuildGraphJson("Reference"), Error);
			if (!BadGraph)
			{
				return FALSE;
			}
			TArray<FAnimGraphDependencyIssue> Issues;
			const BOOL32 bBadValid = EAnimGraphManager::GetManagerSingleton()->ValidateGraphDependencies(
				BadGraph, Issues);
			BOOL32 bFoundSyncIssue = FALSE;
			for (INT32 IssueIndex = 0; IssueIndex < Issues.Num(); IssueIndex++)
			{
				const FAnimGraphDependencyIssue& Issue = Issues[IssueIndex];
				if ((Issue.Kind == EAnimGraphDependencyIssueKind::ADDITIVE_REFERENCE)
					&& (Issue.NodeName == EString(PE_TEXT("Add")))
					&& (Issue.Message.Find(EString(PE_TEXT("Sync Reference"))) >= 0)
					&& (Issue.Message.Find(EString(PE_TEXT("Reference"))) >= 0))
				{
					bFoundSyncIssue = TRUE;
					break;
				}
			}
			if ((bBadValid != FALSE) || (bFoundSyncIssue == FALSE))
			{
				delete BadGraph;
				return FALSE;
			}

			EAnimGraph* MissingGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(
				BuildGraphJson("MissingReference"), Error);
			if (!MissingGraph)
			{
				delete BadGraph;
				return FALSE;
			}
			TArray<FAnimGraphDependencyIssue> MissingIssues;
			const BOOL32 bMissingValid = EAnimGraphManager::GetManagerSingleton()->ValidateGraphDependencies(
				MissingGraph, MissingIssues);
			BOOL32 bFoundMissingReference = FALSE;
			for (INT32 IssueIndex = 0; IssueIndex < MissingIssues.Num(); IssueIndex++)
			{
				if ((MissingIssues[IssueIndex].Kind == EAnimGraphDependencyIssueKind::ADDITIVE_REFERENCE)
					&& (MissingIssues[IssueIndex].Message.Find(EString(PE_TEXT("reference clip missing"))) >= 0))
				{
					bFoundMissingReference = TRUE;
					break;
				}
			}
			delete MissingGraph;
			if ((bMissingValid != FALSE) || (bFoundMissingReference == FALSE))
			{
				delete BadGraph;
				return FALSE;
			}

			// Editor quick fix: one document mutation enables SyncReference and clears the issue.
			EAnimGraphAsset GraphAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityAdditiveSyncGraph"))
				, EString(PE_TEXT("SanityAdditiveSyncGraph")));
			if (!GraphAsset.StorageResourceInternal([BadGraph]() -> EAnimGraph*
				{
					return BadGraph;
				}) || !GraphAsset.InitResource())
			{
				delete BadGraph;
				return FALSE;
			}
			FAnimGraphDocument Document;
			if (!Document.Initialize(EString(PE_TEXT("Sanity/SanityAdditiveSyncGraph.PAsset"))
				, EString(PE_TEXT("SanityAdditiveSyncGraph")), &GraphAsset, Error))
			{
				return FALSE;
			}
			BOOL32 bResult = ((Document.CheckDependencies(Error) == FALSE) ? TRUE : FALSE);
			if ((bResult != FALSE) && (Document.SetNodeFieldBool(EString(PE_TEXT("Add"))
				, EString(PE_TEXT("SyncReference")), TRUE, Error) != FALSE))
			{
				bResult = ((Document.CheckDependencies(Error) != FALSE)
					&& (Document.Diagnostics.HasErrors() == FALSE)) ? TRUE : FALSE;
				const EAnimGraph* DraftGraph = Document.GetDraftGraph();
				BOOL32 bNodeSync = FALSE;
				if (DraftGraph)
				{
					for (INT32 NodeIndex = 0; NodeIndex < DraftGraph->Nodes.Num(); NodeIndex++)
					{
						if ((DraftGraph->Nodes[NodeIndex].Name == EString(PE_TEXT("Add")))
							&& (DraftGraph->Nodes[NodeIndex].bSyncReference != FALSE))
						{
							bNodeSync = TRUE;
							break;
						}
					}
				}
				bResult = ((bResult != FALSE) && (bNodeSync != FALSE)) ? TRUE : FALSE;
			}
			else
			{
				bResult = FALSE;
			}
			return bResult;
		}

		BOOL32 CheckRetargetPosePreviewSourceInjection()
		{
			ESkeleton SourceSkeleton(EString(PE_TEXT("SanityRetargetSourceInjectSource")));
			TArray<SHORT> SourceRootChildren;
			SourceRootChildren.Add(1);
			if ((!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, SourceRootChildren))
				|| (!AddSkeletonBone(SourceSkeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 10.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeleton TargetSkeleton(EString(PE_TEXT("SanityRetargetSourceInjectTarget")));
			TArray<SHORT> TargetRootChildren;
			TargetRootChildren.Add(1);
			if ((!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, TargetRootChildren))
				|| (!AddSkeletonBone(TargetSkeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 20.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeletonAnimation SourceAnimation(EString(PE_TEXT("SanityRetargetSourceInjectAnim")));
			ESkeletonAnimationClip WalkClip(EString(PE_TEXT("Walk")));
			WalkClip.Duration = 30.0f;
			WalkClip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
			RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
			RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(0.0f, 0.0f, 10.0f)));
			WalkClip.AnimationCurves.Add(RootCurve);
			EBoneAnimationCurve ChildCurve(EString(PE_TEXT("Child")));
			ChildCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
			ChildCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(0.0f, 0.0f, 10.0f)));
			WalkClip.AnimationCurves.Add(ChildCurve);
			if (!SourceAnimation.AddAnimationClip(WalkClip))
			{
				return FALSE;
			}
			ESkeletonBinding SourceBinding;
			if (!SourceBinding.Bind(&SourceSkeleton, &SourceAnimation))
			{
				return FALSE;
			}
			EAnimationClipPlayer SourcePlayer;
			SourcePlayer.SetClip(SourceAnimation.GetAnimationClip(0), 0);
			SourcePlayer.SetLoopMode(EAnimationLoopMode::ANIMATION_LOOP_REPEAT);
			SourcePlayer.Play();

			EAnimRetarget Definition;
			Definition.SourceSkeletonName = SourceSkeleton.GetSkeletonName();
			Definition.TargetSkeletonName = TargetSkeleton.GetSkeletonName();
			AddRetargetMap(Definition, EString(PE_TEXT("Root")), EString(PE_TEXT("Root")));
			AddRetargetMap(Definition, EString(PE_TEXT("Child")), EString(PE_TEXT("Child")));

			EString Error;
			const EString GraphJson(PE_TEXT(
				"{\"Name\":\"SanityRetargetPoseInjectionGraph\",\"Skeleton\":\"SanityRetargetSourceInjectTarget\","
				"\"Parameters\":[],\"Nodes\":["
				"{\"Name\":\"Ret\",\"Type\":\"RetargetPose\",\"Retarget\":\"SanityRetargetPoseInjectAsset\","
				"\"SourceSkeleton\":\"SanityRetargetSourceInjectSource\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Ret\"]}],"
				"\"Output\":\"Output\"}"));
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(GraphJson, Error);
			if (!Graph)
			{
				return FALSE;
			}
			FAnimGraphExternalContext Context;
			FAnimGraphRuntime Runtime;
			Runtime.SetSkeletonOverride(SourceSkeleton.GetSkeletonName(), &SourceSkeleton);
			Runtime.SetRetargetAssetOverride(EString(PE_TEXT("SanityRetargetPoseInjectAsset")), &Definition);
			FAnimParameterBlock Parameters;
			Parameters.Initialize(Graph->Parameters);
			FBoneContainer Container;
			Container.Initialize(&TargetSkeleton);
			ESkeletonBinding EmptyBinding;
			BOOL32 bBuilt = Runtime.Build(Graph, &TargetSkeleton, EmptyBinding, Parameters, Error
				, &Container, nullptr, nullptr, &Context);
			FAnimPose SourcePose;
			UINT32 SourcePoseVersion = 0u;
			auto SampleAndInject = [&](FLOAT InTimeSeconds) -> void
			{
				SourcePlayer.SetPositionSeconds(InTimeSeconds);
				SourcePose.ResetToDefault(SourceSkeleton);
				SourcePose.bValid = TRUE;
				SourcePlayer.Evaluate(SourceBinding, SourcePose, FALSE);
				SourcePoseVersion += 1u;
				Context.RetargetSourcePose.Skeleton = &SourceSkeleton;
				Context.RetargetSourcePose.LocalTransforms = &SourcePose.LocalTransforms;
				Context.RetargetSourcePose.Curves = &SourcePose.Curves;
				Context.RetargetSourcePose.Version = SourcePoseVersion;
				Runtime.Update(0.0f);
			};
			auto EvaluateRootZ = [&Runtime, &Container](FLOAT& OutZ) -> BOOL32
			{
				const FAnimPose* Pose = Runtime.Evaluate(&Container);
				if ((!Pose) || (Pose->GetBoneNum() < 2))
				{
					return FALSE;
				}
				OutZ = Pose->LocalTransforms[0].Position.z;
				return TRUE;
			};
			FLOAT StartZ = 0.0f;
			FLOAT MidZ = 0.0f;
			FLOAT EndZ = 0.0f;
			FLOAT ClearedZ = 0.0f;
			if ((bBuilt != FALSE) && (EvaluateRootZ(StartZ) != FALSE))
			{
				SampleAndInject(0.0f);
				bBuilt = ((EvaluateRootZ(StartZ) != FALSE)
					&& (EMath::Abs(StartZ) <= 1.0e-2f)) ? TRUE : FALSE;
				SampleAndInject(0.5f);
				bBuilt = ((bBuilt != FALSE) && (EvaluateRootZ(MidZ) != FALSE)
					&& (EMath::Abs(MidZ - 10.0f) <= 2.0e-2f)) ? TRUE : FALSE;
				SampleAndInject(0.75f);
				bBuilt = ((bBuilt != FALSE) && (EvaluateRootZ(EndZ) != FALSE)
					&& (EMath::Abs(EndZ - 15.0f) <= 2.0e-2f)) ? TRUE : FALSE;
				// Editing the pose without bumping the version must not re-solve; clearing the
				// version (ClearRetargetSourcePose) returns the node to the target bind pose.
				SourcePose.LocalTransforms[0].Position.z = 3.0f;
				Runtime.Update(0.0f);
				FLOAT StaleZ = 0.0f;
				bBuilt = ((bBuilt != FALSE) && (EvaluateRootZ(StaleZ) != FALSE)
					&& (EMath::Abs(StaleZ - 15.0f) <= 2.0e-2f)) ? TRUE : FALSE;
				SourcePoseVersion += 1u;
				Context.RetargetSourcePose.Skeleton = nullptr;
				Context.RetargetSourcePose.LocalTransforms = nullptr;
				Context.RetargetSourcePose.Curves = nullptr;
				Context.RetargetSourcePose.Version = SourcePoseVersion;
				Runtime.Update(0.0f);
				bBuilt = ((bBuilt != FALSE) && (EvaluateRootZ(ClearedZ) != FALSE)
					&& (EMath::Abs(ClearedZ) <= 1.0e-2f)) ? TRUE : FALSE;
				Runtime.Clear();
			}
			if (bBuilt == FALSE)
			{
				PE_LOG_ERROR(EString(PE_TEXT("RetargetPose injection detail: built=")) + ToString(bBuilt ? 1 : 0)
					+ EString(PE_TEXT(" start=")) + EString::FromFloat(StartZ)
					+ EString(PE_TEXT(" mid=")) + EString::FromFloat(MidZ)
					+ EString(PE_TEXT(" end=")) + EString::FromFloat(EndZ)
					+ EString(PE_TEXT(" cleared=")) + EString::FromFloat(ClearedZ)
					+ EString(PE_TEXT(" err=")) + Error);
			}
			delete Graph;
			return bBuilt;
		}

		BOOL32 CheckMotionDatabaseFeatureV2AndOfflinePayload()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityMDV2Skeleton")));
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			RootChildren.Add(2);
			if ((!AddSkeletonBone(Skeleton, EString(PE_TEXT("root")), Vector3::Zero(), -1, RootChildren))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("pelvis")), Vector3(0.0f, 100.0f, 0.0f), 0, TArray<SHORT>()))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("foot_l")), Vector3(0.0f, 0.0f, 10.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityMDV2Anim")));
			auto AddClip = [&Animation](const CHAR* InName, const Vector3& InEndPosition
				, FLOAT InPelvisPitchDegrees) -> BOOL32
			{
				ESkeletonAnimationClip Clip{EString(InName)};
				Clip.Duration = 60.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("root")));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(60.0f, InEndPosition));
				RootCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(0.0f, Quaternion::Identity()));
				RootCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(60.0f, Quaternion::Identity()));
				Clip.AnimationCurves.Add(RootCurve);
				EBoneAnimationCurve PelvisCurve(EString(PE_TEXT("pelvis")));
				PelvisCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 100.0f, 0.0f)));
				PelvisCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(60.0f, Vector3(0.0f, 100.0f, 0.0f)));
				const Quaternion PelvisRotation = Quaternion::Normalize(MakeQuaternion(
					Vector3::XVector(), EMath::DegreesToRadians(InPelvisPitchDegrees)));
				PelvisCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(0.0f, PelvisRotation));
				PelvisCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(60.0f, PelvisRotation));
				Clip.AnimationCurves.Add(PelvisCurve);
				SetTestRootMotionProfile(Clip, EString(PE_TEXT("root"))
					, EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_GROUND_PLANE
					, EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_YAW
					, Vector3(0.0f, 1.0f, 0.0f));
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddClip("LoopA", Vector3(240.0f, 0.0f, 0.0f), 30.0f))
				|| (!AddClip("LoopB", Vector3(0.0f, 0.0f, 160.0f), -20.0f)))
			{
				return FALSE;
			}
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityMDV2DB\",\"Skeleton\":\"SanityMDV2Skeleton\",\"SampleRate\":30.0,"
				"\"RootBone\":\"root\",\"FootBones\":[\"foot_l\"],\"FootContactUpAxis\":[0.0,1.0,0.0],"
				"\"GroundAxisX\":[1.0,0.0,0.0],\"GroundAxisY\":[0.0,0.0,1.0],"
				"\"TurnBone\":\"root\",\"TurnUpAxis\":[0.0,1.0,0.0],"
				"\"TrajectoryOffsets\":[0.2,0.4,0.6],"
				"\"PastOffsets\":[0.1,0.2],"
				"\"PoseBones\":[{\"Bone\":\"pelvis\",\"Weight\":1.0}],"
				"\"SearchMode\":\"Auto\","
				"\"Weights\":{\"RootVelocity\":1.0,\"Trajectory\":1.0,\"FootPosition\":0.5,"
				"\"FootVelocity\":0.25,\"TurnRate\":0.5,\"OneShotEntry\":10.0,\"Contact\":0.5,"
				"\"Continuity\":0.1,\"Facing\":0.7,\"History\":0.4,\"Pose\":0.8},"
				"\"Clips\":["
				"{\"Animation\":\"SanityMDV2Anim\",\"Clip\":\"LoopA\",\"Role\":\"Locomotion\",\"Stance\":\"Standing\"},"
				"{\"Animation\":\"SanityMDV2Anim\",\"Clip\":\"LoopB\",\"Role\":\"Locomotion\",\"Stance\":\"Standing\"}]}"));
			EString Error;
			EAnimMotionDatabase* Database = BuildTransientMotionDatabase(Json, Error);
			if ((!Database) || (!Database->IsValid())
				|| (Database->PastOffsets.Num() != 2)
				|| (Database->PoseBones.Num() != 1)
				|| (Database->PoseBones[0].BoneName != EString(PE_TEXT("pelvis")))
				|| (Database->SearchMode != EMotionDatabaseSearchMode::Auto)
				|| (EMath::Abs(Database->Weights.Facing - 0.7f) > 1.0e-6f)
				|| (EMath::Abs(Database->Weights.History - 0.4f) > 1.0e-6f)
				|| (EMath::Abs(Database->Weights.Pose - 0.8f) > 1.0e-6f))
			{
				delete Database;
				return FALSE;
			}
			const FMotionDatabaseFeatureLayout Layout = BuildMotionDatabaseFeatureLayout(*Database);
			if ((Layout.Version != MotionDatabaseFeatureLayoutVersion)
				|| (Layout.FeatureNum != 29)
				|| (Layout.FacingIndex != 21)
				|| (Layout.HistoryStart != 22)
				|| (Layout.HistorySampleNum != 2)
				|| (Layout.PoseStart != 26)
				|| (Layout.PoseSampleNum != 1))
			{
				delete Database;
				return FALSE;
			}
			TArray<const ESkeletonAnimation*> Animations;
			Animations.SetNum(2);
			Animations[0] = &Animation;
			Animations[1] = &Animation;
			FMotionDatabaseBakedData BakedData;
			if ((!FAnimMotionDatabaseBaker::Bake(*Database, Skeleton, Animations, BakedData, Error))
				|| (BakedData.FeatureLayoutVersion != MotionDatabaseFeatureLayoutVersion)
				|| (BakedData.FeatureNum != 29)
				|| (BakedData.Frames.Num() != 120)
				|| (BakedData.Features.Num() != 120 * 29)
				|| (BakedData.FacingFeatureIndex != 21)
				|| (BakedData.HistoryFeatureStart != 22)
				|| (BakedData.HistoryOffsets.Num() != 2)
				|| (BakedData.PoseFeatureStart != 26)
				|| (BakedData.PoseBoneNames.Num() != 1)
				|| (BakedData.PoseBoneWeights.Num() != 1)
				|| (BakedData.FeatureMean.Num() != 29)
				|| (BakedData.FeatureInvStdDev.Num() != 29))
			{
				delete Database;
				return FALSE;
			}
			// Verify the new channels actually vary between the straight-run and side-run clips.
			FLOAT FacingMin = 1.0e30f;
			FLOAT FacingMax = -1.0e30f;
			FLOAT HistoryMin = 1.0e30f;
			FLOAT HistoryMax = -1.0e30f;
			FLOAT PoseMin = 1.0e30f;
			FLOAT PoseMax = -1.0e30f;
			for (INT32 FrameIndex = 0; FrameIndex < BakedData.Frames.Num(); FrameIndex++)
			{
				const FLOAT* Feature = BakedData.Features.GetData() + BakedData.Frames[FrameIndex].FeatureOffset;
				FacingMin = EMath::Min(FacingMin, Feature[21]);
				FacingMax = EMath::Max(FacingMax, Feature[21]);
				HistoryMin = EMath::Min(HistoryMin, Feature[22]);
				HistoryMax = EMath::Max(HistoryMax, Feature[22]);
				PoseMin = EMath::Min(PoseMin, Feature[26]);
				PoseMax = EMath::Max(PoseMax, Feature[26]);
			}
			if ((FacingMax - FacingMin < 0.1f) || (HistoryMax - HistoryMin < 0.1f)
				|| (PoseMax - PoseMin < 0.1f))
			{
				delete Database;
				return FALSE;
			}
			// Query-side facing/history/pose features are generated from the trajectory, pose history
			// and query pose, then normalized with the baked statistics.
			FAnimTrajectory Trajectory;
			Trajectory.Version = 1u;
			Trajectory.DesiredVelocity = Vector3(100.0f, 0.0f, 0.0f);
			Trajectory.DesiredYawRate = 0.0f;
			Trajectory.bHasDesiredFacingYaw = TRUE;
			Trajectory.DesiredFacingYawDegrees = 15.0f;
			TArray<Vector3> FootPositions;
			TArray<Vector3> FootVelocities;
			FootPositions.SetNum(2);
			FootVelocities.SetNum(2);
			TArray<Vector3> PastRootPositions;
			PastRootPositions.Add(Vector3(-10.0f, 0.0f, 0.0f));
			PastRootPositions.Add(Vector3(-20.0f, 0.0f, 0.0f));
			FAnimPose QueryPose;
			QueryPose.ResetToDefault(Skeleton);
			QueryPose.bValid = TRUE;
			QueryPose.LocalTransforms[1].Rotation = Quaternion::Normalize(MakeQuaternion(
				Vector3::XVector(), EMath::DegreesToRadians(18.0f)));
			FBoneContainer BoneContainer;
			BoneContainer.Initialize(&Skeleton);
			FMotionSearchQuery Query;
			FAnimMotionDatabaseSearch::BuildQuery(Trajectory, FootPositions, FootVelocities, Query
				, Database->GroundAxisX, Database->GroundAxisY, &BakedData, &PastRootPositions
				, &QueryPose, &Skeleton, &BoneContainer);
			if ((Query.Features.Num() != 29) || (!EMath::IsFinite(Query.Features[21]))
				|| (!EMath::IsFinite(Query.Features[22]))
				|| (!EMath::IsFinite(Query.Features[26])))
			{
				delete Database;
				return FALSE;
			}

			// Offline payload round trip preserves frame/feature/metadata tables and rebuilds search tables.
			TArray<UINT8> PayloadBytes;
			if ((!SerializeMotionDatabaseBakedPayload(BakedData, *Database, Skeleton, Animations
				, PayloadBytes, Error)) || (PayloadBytes.Num() <= 64))
			{
				delete Database;
				return FALSE;
			}
			FMotionDatabaseBakedData Deserialized;
			if ((!DeserializeMotionDatabaseBakedPayload(PayloadBytes, *Database, Skeleton
				, Animations, Deserialized, Error))
				|| (Deserialized.FeatureLayoutVersion != BakedData.FeatureLayoutVersion)
				|| (Deserialized.FeatureNum != BakedData.FeatureNum)
				|| (Deserialized.Frames.Num() != BakedData.Frames.Num())
				|| (Deserialized.Features.Num() != BakedData.Features.Num())
				|| (Deserialized.ClipInfos.Num() != BakedData.ClipInfos.Num())
				|| (Deserialized.ClipDurations.Num() != BakedData.ClipDurations.Num())
				|| (Deserialized.ClipStartSpeeds.Num() != BakedData.ClipStartSpeeds.Num())
				|| (Deserialized.ClipEndSpeeds.Num() != BakedData.ClipEndSpeeds.Num())
				|| (Deserialized.FeatureMean.Num() != BakedData.FeatureMean.Num())
				|| (Deserialized.FeatureInvStdDev.Num() != BakedData.FeatureInvStdDev.Num())
				|| (Deserialized.FacingFeatureIndex != BakedData.FacingFeatureIndex)
				|| (Deserialized.HistoryFeatureStart != BakedData.HistoryFeatureStart)
				|| (Deserialized.HistoryOffsets.Num() != BakedData.HistoryOffsets.Num())
				|| (Deserialized.PoseFeatureStart != BakedData.PoseFeatureStart)
				|| (Deserialized.PoseBoneNames.Num() != BakedData.PoseBoneNames.Num())
				|| (Deserialized.PoseBoneWeights.Num() != BakedData.PoseBoneWeights.Num())
				|| (Deserialized.RootBoneName != BakedData.RootBoneName)
				|| (Deserialized.TurnBoneName != BakedData.TurnBoneName)
				|| (Deserialized.Buckets.Num() != BakedData.Buckets.Num())
				|| (Deserialized.bFeaturesNormalized != BakedData.bFeaturesNormalized))
			{
				delete Database;
				return FALSE;
			}
			for (INT32 FrameIndex = 0; FrameIndex < BakedData.Frames.Num(); FrameIndex++)
			{
				const FMotionDatabaseFrame& A = BakedData.Frames[FrameIndex];
				const FMotionDatabaseFrame& B = Deserialized.Frames[FrameIndex];
				if ((A.ClipIndex != B.ClipIndex) || (EMath::Abs(A.Time - B.Time) > 1.0e-6f)
					|| (A.FeatureOffset != B.FeatureOffset) || (A.Contact.Mask != B.Contact.Mask)
					|| (EMath::Abs(A.Contact.Phase[0] - B.Contact.Phase[0]) > 1.0e-6f)
					|| (EMath::Abs(A.Contact.Phase[1] - B.Contact.Phase[1]) > 1.0e-6f))
				{
					delete Database;
					return FALSE;
				}
			}
			for (INT32 FeatureIndex = 0; FeatureIndex < BakedData.Features.Num(); FeatureIndex++)
			{
				if (EMath::Abs(BakedData.Features[FeatureIndex] - Deserialized.Features[FeatureIndex]) > 1.0e-6f)
				{
					delete Database;
					return FALSE;
				}
			}
			BOOL32 bAnyKDTree = FALSE;
			for (INT32 BucketIndex = 0; BucketIndex < Deserialized.Buckets.Num(); BucketIndex++)
			{
				if (Deserialized.Buckets[BucketIndex].bKDTreeValid != FALSE)
				{
					bAnyKDTree = TRUE;
					break;
				}
			}
			if (bAnyKDTree == FALSE)
			{
				delete Database;
				return FALSE;
			}
			// Corrupt checksum and truncated payloads are rejected.
			TArray<UINT8> CorruptPayload = PayloadBytes;
			CorruptPayload[CorruptPayload.Num() - 1] = static_cast<UINT8>(CorruptPayload[CorruptPayload.Num() - 1] ^ 0x5Au);
			FMotionDatabaseBakedData Rejected;
			if ((DeserializeMotionDatabaseBakedPayload(CorruptPayload, *Database, Skeleton
				, Animations, Rejected, Error))
				|| (Error.Find(EString(PE_TEXT("checksum"))) < 0))
			{
				delete Database;
				return FALSE;
			}
			TArray<UINT8> TruncatedPayload = PayloadBytes;
			TruncatedPayload.SetNum(TruncatedPayload.Num() / 2);
			if ((DeserializeMotionDatabaseBakedPayload(TruncatedPayload, *Database, Skeleton
				, Animations, Rejected, Error))
				|| ((Error.Find(EString(PE_TEXT("truncated"))) < 0)
					&& (Error.Find(EString(PE_TEXT("stale"))) < 0)))
			{
				delete Database;
				return FALSE;
			}
			// A changed recipe fingerprint rejects the payload as stale.
			Database->Weights.Continuity += 0.25f;
			if ((DeserializeMotionDatabaseBakedPayload(PayloadBytes, *Database, Skeleton
				, Animations, Rejected, Error))
				|| (Error.Find(EString(PE_TEXT("fingerprint"))) < 0))
			{
				delete Database;
				return FALSE;
			}
			Database->Weights.Continuity -= 0.25f;

			// Shared asset path: no payload bakes once, valid payload is deserialized without baking,
			// corrupt/stale payloads fall back to baking and record diagnostics.
			EMotionDatabaseAsset NoPayloadAsset(EString(EBaseSettings::ENGINE_MOTION_DATABASE_PATH)
				, EString(PE_TEXT("SanityMDV2NoPayloadAsset")), EString(PE_TEXT("SanityMDV2NoPayloadAsset")));
			EAnimMotionDatabase* NoPayloadDatabase = BuildTransientMotionDatabase(Json, Error);
			if ((!NoPayloadDatabase)
				|| (!NoPayloadAsset.StorageResourceInternal([NoPayloadDatabase]() -> EAnimMotionDatabase*
				{
					return NoPayloadDatabase;
				})) || (!NoPayloadAsset.InitResource()))
			{
				delete NoPayloadDatabase;
				delete Database;
				return FALSE;
			}
			TSharedPtr<const FMotionDatabaseBakedData> SharedData;
			BOOL32 bBakedNow = FALSE;
			FLOAT BakeMilliseconds = 0.0f;
			if ((!NoPayloadAsset.AcquireBakedData(Skeleton, Animations, SharedData, bBakedNow
					, BakeMilliseconds, Error))
				|| (bBakedNow == FALSE) || (!SharedData)
				|| (NoPayloadAsset.GetLastPayloadStatus() != EMotionDatabaseBakedPayloadStatus::None))
			{
				delete Database;
				return FALSE;
			}
			EMotionDatabaseAsset ValidPayloadAsset(EString(EBaseSettings::ENGINE_MOTION_DATABASE_PATH)
				, EString(PE_TEXT("SanityMDV2ValidPayloadAsset")), EString(PE_TEXT("SanityMDV2ValidPayloadAsset")));
			EAnimMotionDatabase* ValidPayloadDatabase = BuildTransientMotionDatabase(Json, Error);
			if (!ValidPayloadDatabase)
			{
				delete Database;
				return FALSE;
			}
			ValidPayloadDatabase->BakedPayloadBytes = PayloadBytes;
			if ((!ValidPayloadAsset.StorageResourceInternal([ValidPayloadDatabase]() -> EAnimMotionDatabase*
				{
					return ValidPayloadDatabase;
				})) || (!ValidPayloadAsset.InitResource()))
			{
				delete Database;
				return FALSE;
			}
			TSharedPtr<const FMotionDatabaseBakedData> ValidSharedData;
			bBakedNow = TRUE;
			if ((!ValidPayloadAsset.AcquireBakedData(Skeleton, Animations, ValidSharedData, bBakedNow
					, BakeMilliseconds, Error))
				|| (bBakedNow != FALSE) || (!ValidSharedData)
				|| (ValidSharedData->Frames.Num() != BakedData.Frames.Num())
				|| (ValidSharedData->FeatureNum != BakedData.FeatureNum)
				|| (ValidPayloadAsset.GetLastPayloadStatus() != EMotionDatabaseBakedPayloadStatus::Valid)
				|| (ValidPayloadAsset.GetLastPayloadError().Length() > 0u))
			{
				delete Database;
				return FALSE;
			}
			EMotionDatabaseAsset CorruptPayloadAsset(EString(EBaseSettings::ENGINE_MOTION_DATABASE_PATH)
				, EString(PE_TEXT("SanityMDV2CorruptPayloadAsset")), EString(PE_TEXT("SanityMDV2CorruptPayloadAsset")));
			EAnimMotionDatabase* CorruptPayloadDatabase = BuildTransientMotionDatabase(Json, Error);
			if (!CorruptPayloadDatabase)
			{
				delete Database;
				return FALSE;
			}
			CorruptPayloadDatabase->BakedPayloadBytes = CorruptPayload;
			if ((!CorruptPayloadAsset.StorageResourceInternal([CorruptPayloadDatabase]() -> EAnimMotionDatabase*
				{
					return CorruptPayloadDatabase;
				})) || (!CorruptPayloadAsset.InitResource()))
			{
				delete Database;
				return FALSE;
			}
			TSharedPtr<const FMotionDatabaseBakedData> CorruptSharedData;
			bBakedNow = FALSE;
			if ((!CorruptPayloadAsset.AcquireBakedData(Skeleton, Animations, CorruptSharedData, bBakedNow
					, BakeMilliseconds, Error))
				|| (bBakedNow == FALSE) || (!CorruptSharedData)
				|| (CorruptSharedData->Frames.Num() != BakedData.Frames.Num())
				|| (CorruptPayloadAsset.GetLastPayloadStatus() != EMotionDatabaseBakedPayloadStatus::Rebuilt)
				|| (CorruptPayloadAsset.GetLastPayloadError().Find(EString(PE_TEXT("checksum"))) < 0))
			{
				delete Database;
				return FALSE;
			}
			EMotionDatabaseAsset StalePayloadAsset(EString(EBaseSettings::ENGINE_MOTION_DATABASE_PATH)
				, EString(PE_TEXT("SanityMDV2StalePayloadAsset")), EString(PE_TEXT("SanityMDV2StalePayloadAsset")));
			EAnimMotionDatabase* StalePayloadDatabase = BuildTransientMotionDatabase(Json, Error);
			if (!StalePayloadDatabase)
			{
				delete Database;
				return FALSE;
			}
			StalePayloadDatabase->Weights.Continuity += 0.25f;
			StalePayloadDatabase->BakedPayloadBytes = PayloadBytes;
			if ((!StalePayloadAsset.StorageResourceInternal([StalePayloadDatabase]() -> EAnimMotionDatabase*
				{
					return StalePayloadDatabase;
				})) || (!StalePayloadAsset.InitResource()))
			{
				delete Database;
				return FALSE;
			}
			TSharedPtr<const FMotionDatabaseBakedData> StaleSharedData;
			bBakedNow = FALSE;
			if ((!StalePayloadAsset.AcquireBakedData(Skeleton, Animations, StaleSharedData, bBakedNow
					, BakeMilliseconds, Error))
				|| (bBakedNow == FALSE) || (!StaleSharedData)
				|| (StalePayloadAsset.GetLastPayloadStatus() != EMotionDatabaseBakedPayloadStatus::Rebuilt)
				|| (StalePayloadAsset.GetLastPayloadError().Find(EString(PE_TEXT("fingerprint"))) < 0))
			{
				delete Database;
				return FALSE;
			}
			// A layout mismatch in the recipe also falls back instead of reusing the payload.
			EMotionDatabaseAsset LayoutPayloadAsset(EString(EBaseSettings::ENGINE_MOTION_DATABASE_PATH)
				, EString(PE_TEXT("SanityMDV2LayoutPayloadAsset")), EString(PE_TEXT("SanityMDV2LayoutPayloadAsset")));
			EAnimMotionDatabase* LayoutPayloadDatabase = BuildTransientMotionDatabase(Json, Error);
			if (!LayoutPayloadDatabase)
			{
				delete Database;
				return FALSE;
			}
			LayoutPayloadDatabase->Weights.Facing = 0.0f;
			LayoutPayloadDatabase->PastOffsets.Empty();
			LayoutPayloadDatabase->PoseBones.Empty();
			LayoutPayloadDatabase->BakedPayloadBytes = PayloadBytes;
			if ((!LayoutPayloadAsset.StorageResourceInternal([LayoutPayloadDatabase]() -> EAnimMotionDatabase*
				{
					return LayoutPayloadDatabase;
				})) || (!LayoutPayloadAsset.InitResource()))
			{
				delete Database;
				return FALSE;
			}
			TSharedPtr<const FMotionDatabaseBakedData> LayoutSharedData;
			bBakedNow = FALSE;
			if ((!LayoutPayloadAsset.AcquireBakedData(Skeleton, Animations, LayoutSharedData, bBakedNow
					, BakeMilliseconds, Error))
				|| (bBakedNow == FALSE) || (!LayoutSharedData)
				|| (LayoutSharedData->FeatureNum != MotionDatabaseFeatureNum)
				|| (LayoutPayloadAsset.GetLastPayloadStatus() != EMotionDatabaseBakedPayloadStatus::Rebuilt)
				|| (LayoutPayloadAsset.GetLastPayloadError().Find(EString(PE_TEXT("layout"))) < 0))
			{
				delete Database;
				return FALSE;
			}
			// Legacy recipes without v2 fields keep the 21-channel layout.
			const EString LegacyJson(PE_TEXT(
				"{\"Name\":\"SanityMDLegacyDB\",\"Skeleton\":\"SanityMDV2Skeleton\",\"SampleRate\":30.0,"
				"\"RootBone\":\"root\",\"FootBones\":[\"foot_l\"],\"FootContactUpAxis\":[0.0,1.0,0.0],"
				"\"GroundAxisX\":[1.0,0.0,0.0],\"GroundAxisY\":[0.0,0.0,1.0],"
				"\"TurnBone\":\"root\",\"TurnUpAxis\":[0.0,1.0,0.0],"
				"\"TrajectoryOffsets\":[0.2,0.4,0.6],"
				"\"Clips\":[{\"Animation\":\"SanityMDV2Anim\",\"Clip\":\"LoopA\",\"Role\":\"Locomotion\"}]}"));
			EAnimMotionDatabase* LegacyDatabase = BuildTransientMotionDatabase(LegacyJson, Error);
			FMotionDatabaseBakedData LegacyBaked;
			TArray<const ESkeletonAnimation*> LegacyAnimations;
			LegacyAnimations.Add(&Animation);
			if ((!LegacyDatabase) || (!LegacyDatabase->IsValid())
				|| (LegacyDatabase->PastOffsets.Num() != 0)
				|| (LegacyDatabase->PoseBones.Num() != 0)
				|| (BuildMotionDatabaseFeatureLayout(*LegacyDatabase).FeatureNum != MotionDatabaseFeatureNum)
				|| (!FAnimMotionDatabaseBaker::Bake(*LegacyDatabase, Skeleton, LegacyAnimations
					, LegacyBaked, Error))
				|| (LegacyBaked.FeatureNum != MotionDatabaseFeatureNum)
				|| (LegacyBaked.FacingFeatureIndex >= 0)
				|| (LegacyBaked.HistoryFeatureStart >= 0)
				|| (LegacyBaked.PoseFeatureStart >= 0))
			{
				delete LegacyDatabase;
				delete Database;
				return FALSE;
			}
			delete LegacyDatabase;
			delete Database;
			return TRUE;
		}

		BOOL32 CompareMotionSearchResults(const FMotionSearchResult& InA
			, const FMotionSearchResult& InB)
		{
			if ((InA.bFound != InB.bFound) || (InA.FrameIndex != InB.FrameIndex)
				|| (EMath::Abs(InA.Cost - InB.Cost) > 1.0e-3f)
				|| (InA.bHasCurrentClipCandidate != InB.bHasCurrentClipCandidate)
				|| (InA.CurrentClipFrameIndex != InB.CurrentClipFrameIndex)
				|| (EMath::Abs(InA.CurrentClipCost - InB.CurrentClipCost) > 1.0e-3f)
				|| (InA.CandidateNum != InB.CandidateNum))
			{
				return FALSE;
			}
			for (INT32 CandidateIndex = 0; CandidateIndex < InA.CandidateNum; CandidateIndex++)
			{
				if ((InA.Candidates[CandidateIndex].FrameIndex != InB.Candidates[CandidateIndex].FrameIndex)
					|| (EMath::Abs(InA.Candidates[CandidateIndex].Cost
						- InB.Candidates[CandidateIndex].Cost) > 1.0e-3f))
				{
					return FALSE;
				}
			}
			return TRUE;
		}

		BOOL32 CheckMotionMatchingKDTreeParity()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityMMKDSkeleton")));
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			RootChildren.Add(2);
			if ((!AddSkeletonBone(Skeleton, EString(PE_TEXT("root")), Vector3::Zero(), -1, RootChildren))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("pelvis")), Vector3(0.0f, 100.0f, 0.0f), 0, TArray<SHORT>()))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("foot_l")), Vector3(0.0f, 0.0f, 10.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityMMKDAnim")));
			auto AddClip = [&Animation](const CHAR* InName, const Vector3& InRootEnd
				, FLOAT InPelvisPitchDegrees, BOOL32 bInTurn) -> BOOL32
			{
				ESkeletonAnimationClip Clip{EString(InName)};
				Clip.Duration = 60.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("root")));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(60.0f, InRootEnd));
				RootCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(0.0f, Quaternion::Identity()));
				RootCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(60.0f
					, ((bInTurn != FALSE)
						? Quaternion::Normalize(MakeQuaternion(Vector3::YVector(), EMath::DegreesToRadians(90.0f)))
						: Quaternion::Identity())));
				Clip.AnimationCurves.Add(RootCurve);
				EBoneAnimationCurve PelvisCurve(EString(PE_TEXT("pelvis")));
				PelvisCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 100.0f, 0.0f)));
				PelvisCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(60.0f, Vector3(0.0f, 100.0f, 0.0f)));
				const Quaternion Pitch = Quaternion::Normalize(MakeQuaternion(
					Vector3::XVector(), EMath::DegreesToRadians(InPelvisPitchDegrees)));
				PelvisCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(0.0f, Pitch));
				PelvisCurve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(60.0f, Pitch));
				Clip.AnimationCurves.Add(PelvisCurve);
				SetTestRootMotionProfile(Clip, EString(PE_TEXT("root"))
					, EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_GROUND_PLANE
					, EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_YAW
					, Vector3(0.0f, 1.0f, 0.0f));
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddClip("WalkF", Vector3(240.0f, 0.0f, 0.0f), 22.0f, FALSE))
				|| (!AddClip("WalkB", Vector3(-160.0f, 0.0f, 40.0f), -18.0f, FALSE))
				|| (!AddClip("TurnR", Vector3(20.0f, 0.0f, 60.0f), 10.0f, TRUE)))
			{
				return FALSE;
			}
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityMMKDDB\",\"Skeleton\":\"SanityMMKDSkeleton\",\"SampleRate\":15.0,"
				"\"RootBone\":\"root\",\"FootBones\":[\"foot_l\"],\"FootContactUpAxis\":[0.0,1.0,0.0],"
				"\"GroundAxisX\":[1.0,0.0,0.0],\"GroundAxisY\":[0.0,0.0,1.0],"
				"\"TurnBone\":\"root\",\"TurnUpAxis\":[0.0,1.0,0.0],"
				"\"TrajectoryOffsets\":[0.2,0.4,0.6],\"PastOffsets\":[0.1,0.2],"
				"\"PoseBones\":[{\"Bone\":\"pelvis\",\"Weight\":1.0}],\"SearchMode\":\"Auto\","
				"\"Weights\":{\"RootVelocity\":1.0,\"Trajectory\":1.0,\"FootPosition\":0.5,"
				"\"FootVelocity\":0.25,\"TurnRate\":0.5,\"OneShotEntry\":1.0,\"Contact\":0.5,"
				"\"Continuity\":0.25,\"Facing\":0.5,\"History\":0.4,\"Pose\":0.6},"
				"\"Clips\":["
				"{\"Animation\":\"SanityMMKDAnim\",\"Clip\":\"WalkF\",\"Role\":\"Locomotion\",\"Stance\":\"Standing\"},"
				"{\"Animation\":\"SanityMMKDAnim\",\"Clip\":\"WalkB\",\"Role\":\"Locomotion\",\"Stance\":\"Standing\"},"
				"{\"Animation\":\"SanityMMKDAnim\",\"Clip\":\"TurnR\",\"Role\":\"Turn\",\"Stance\":\"Standing\",\"Loop\":false}]}"));
			EString Error;
			EAnimMotionDatabase* Database = BuildTransientMotionDatabase(Json, Error);
			if (!Database)
			{
				return FALSE;
			}
			TArray<const ESkeletonAnimation*> Animations;
			Animations.SetNum(3);
			for (INT32 ClipIndex = 0; ClipIndex < Animations.Num(); ClipIndex++)
			{
				Animations[ClipIndex] = &Animation;
			}
			FMotionDatabaseBakedData BakedData;
			if ((!FAnimMotionDatabaseBaker::Bake(*Database, Skeleton, Animations, BakedData, Error))
				|| (BakedData.Frames.Num() != 90) || (BakedData.FeatureNum != 29))
			{
				delete Database;
				return FALSE;
			}
			BOOL32 bHasKDTree = FALSE;
			for (INT32 BucketIndex = 0; BucketIndex < BakedData.Buckets.Num(); BucketIndex++)
			{
				if (BakedData.Buckets[BucketIndex].bKDTreeValid != FALSE)
				{
					bHasKDTree = TRUE;
					break;
				}
			}
			if (bHasKDTree == FALSE)
			{
				delete Database;
				return FALSE;
			}
			UINT32 Seed = 0x12345678u;
			auto NextSigned = [&Seed]() -> FLOAT
			{
				Seed = (Seed * 1664525u) + 1013904223u;
				return (static_cast<FLOAT>((Seed >> 8) & 0xFFFFu) / 32768.0f) - 1.0f;
			};
			INT32 FoundCount = 0;
			INT32 AutoKDCount = 0;
			for (INT32 QueryIndex = 0; QueryIndex < 48; QueryIndex++)
			{
				FMotionSearchQuery TestQuery;
				TestQuery.Features.SetNum(BakedData.FeatureNum);
				for (INT32 FeatureIndex = 0; FeatureIndex < TestQuery.Features.Num(); FeatureIndex++)
				{
					TestQuery.Features[FeatureIndex] = NextSigned() * 2.5f;
				}
				TestQuery.CurrentClipIndex = (QueryIndex % 4) - 1;
				TestQuery.CurrentTime = 0.13f + (0.05f * static_cast<FLOAT>(QueryIndex % 5));
				TestQuery.CurrentClipSpeed = ((QueryIndex % 3) == 0) ? 0.0f : 80.0f;
				TestQuery.DesiredSpeed = ((QueryIndex % 2) == 0) ? 90.0f : 0.0f;
				TestQuery.RoleMask = (1u << static_cast<UINT32>(EMotionDatabaseClipRole::Locomotion))
					| (1u << static_cast<UINT32>(EMotionDatabaseClipRole::Turn));
				TestQuery.bFilterStance = ((QueryIndex % 2) == 0) ? TRUE : FALSE;
				TestQuery.DesiredStance = ((QueryIndex % 4) == 0)
					? EMotionDatabaseStance::Standing : EMotionDatabaseStance::Crouching;
				Database->SearchMode = EMotionDatabaseSearchMode::Linear;
				const FMotionSearchResult LinearResult = FAnimMotionDatabaseSearch::FindBest(BakedData
					, *Database, TestQuery);
				Database->SearchMode = EMotionDatabaseSearchMode::Auto;
				const FMotionSearchResult AutoResult = FAnimMotionDatabaseSearch::FindBest(BakedData
					, *Database, TestQuery);
				Database->SearchMode = EMotionDatabaseSearchMode::KDTree;
				const FMotionSearchResult KDResult = FAnimMotionDatabaseSearch::FindBest(BakedData
					, *Database, TestQuery);
				if ((LinearResult.bUsedKDTree != FALSE) || (!CompareMotionSearchResults(LinearResult, AutoResult))
					|| (!CompareMotionSearchResults(LinearResult, KDResult)))
				{
					delete Database;
					return FALSE;
				}
				if (AutoResult.bFound != FALSE)
				{
					FoundCount += 1;
					if (AutoResult.bUsedKDTree != FALSE)
					{
						AutoKDCount += 1;
					}
					if ((KDResult.bUsedKDTree == FALSE) || (AutoResult.bUsedKDTree == FALSE))
					{
						delete Database;
						return FALSE;
					}
				}
				// A non-default weight override must fall back to the flat/linear path and still match.
				FMotionDatabaseFeatureWeights Override = Database->Weights;
				Override.Trajectory += 0.5f;
				Override.Pose += 0.25f;
				Database->SearchMode = EMotionDatabaseSearchMode::KDTree;
				const FMotionSearchResult OverrideKD = FAnimMotionDatabaseSearch::FindBest(BakedData
					, *Database, TestQuery, &Override);
				Database->SearchMode = EMotionDatabaseSearchMode::Linear;
				const FMotionSearchResult OverrideLinear = FAnimMotionDatabaseSearch::FindBest(BakedData
					, *Database, TestQuery, &Override);
				if ((OverrideKD.bUsedKDTree != FALSE)
					|| (!CompareMotionSearchResults(OverrideKD, OverrideLinear)))
				{
					delete Database;
					return FALSE;
				}
			}
			if ((FoundCount < 16) || (AutoKDCount != FoundCount))
			{
				delete Database;
				return FALSE;
			}

			// Equal-cost tie rule: lower frame index wins in both paths and top-N ordering.
			EAnimMotionDatabase* TieDatabase = new EAnimMotionDatabase();
			TieDatabase->Name = EString(PE_TEXT("SanityMMKDTieDB"));
			TieDatabase->SearchMode = EMotionDatabaseSearchMode::KDTree;
			TieDatabase->Weights = FMotionDatabaseFeatureWeights();
			TieDatabase->Weights.RootVelocity = 0.0f;
			TieDatabase->Weights.Trajectory = 0.0f;
			TieDatabase->Weights.Continuity = 0.0f;
			for (INT32 ClipIndex = 0; ClipIndex < 2; ClipIndex++)
			{
				FMotionDatabaseClip Clip;
				Clip.AnimationAssetName = EString(PE_TEXT("TieAnim"));
				Clip.ClipName = ((ClipIndex == 0) ? EString(PE_TEXT("A")) : EString(PE_TEXT("B")));
				Clip.Role = EMotionDatabaseClipRole::Locomotion;
				Clip.Stance = EMotionDatabaseStance::Standing;
				Clip.bLoop = TRUE;
				TieDatabase->Clips.Add(Clip);
			}
			TieDatabase->TrajectoryOffsets.Add(0.2f);
			FMotionDatabaseBakedData TieData;
			TieData.FeatureLayoutVersion = MotionDatabaseFeatureLayoutVersion;
			TieData.FeatureNum = MotionDatabaseFeatureNum;
			TieData.Features.SetNum(2 * MotionDatabaseFeatureNum);
			for (INT32 FeatureIndex = 0; FeatureIndex < TieData.Features.Num(); FeatureIndex++)
			{
				TieData.Features[FeatureIndex] = 0.0f;
			}
			for (INT32 FrameIndex = 0; FrameIndex < 2; FrameIndex++)
			{
				FMotionDatabaseFrame Frame;
				Frame.ClipIndex = FrameIndex;
				Frame.Time = 0.0f;
				Frame.FeatureOffset = static_cast<UINT32>(FrameIndex * MotionDatabaseFeatureNum);
				Frame.Contact.Mask = 0u;
				TieData.Frames.Add(Frame);
				FMotionDatabaseClipInfo ClipInfo;
				ClipInfo.AnimationAssetName = EString(PE_TEXT("TieAnim"));
				ClipInfo.ClipName = ((FrameIndex == 0) ? EString(PE_TEXT("A")) : EString(PE_TEXT("B")));
				TieData.ClipInfos.Add(ClipInfo);
				TieData.ClipDurations.Add(1.0f);
				TieData.ClipStartSpeeds.Add(0.0f);
				TieData.ClipEndSpeeds.Add(0.0f);
			}
			TieData.FeatureMean.SetNum(MotionDatabaseFeatureNum);
			TieData.FeatureInvStdDev.SetNum(MotionDatabaseFeatureNum);
			for (INT32 FeatureIndex = 0; FeatureIndex < MotionDatabaseFeatureNum; FeatureIndex++)
			{
				TieData.FeatureMean[FeatureIndex] = 0.0f;
				TieData.FeatureInvStdDev[FeatureIndex] = 1.0f;
			}
			TieData.bFeaturesNormalized = TRUE;
			FAnimMotionDatabaseSearch::RebuildSearchTables(TieData, *TieDatabase);
			FMotionSearchQuery TieQuery;
			TieQuery.Features.SetNum(MotionDatabaseFeatureNum);
			for (INT32 FeatureIndex = 0; FeatureIndex < TieQuery.Features.Num(); FeatureIndex++)
			{
				TieQuery.Features[FeatureIndex] = 0.0f;
			}
			TieQuery.RoleMask = MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Locomotion);
			TieQuery.bFilterStance = TRUE;
			TieQuery.DesiredStance = EMotionDatabaseStance::Standing;
			TieDatabase->SearchMode = EMotionDatabaseSearchMode::KDTree;
			const FMotionSearchResult TieKD = FAnimMotionDatabaseSearch::FindBest(TieData, *TieDatabase, TieQuery);
			TieDatabase->SearchMode = EMotionDatabaseSearchMode::Linear;
			const FMotionSearchResult TieLinear = FAnimMotionDatabaseSearch::FindBest(TieData, *TieDatabase, TieQuery);
			const BOOL32 bTieOk = ((TieKD.bFound != FALSE) && (TieLinear.bFound != FALSE)
				&& (TieKD.FrameIndex == 0) && (TieLinear.FrameIndex == 0)
				&& (TieKD.bUsedKDTree != FALSE) && (TieLinear.bUsedKDTree == FALSE)
				&& (TieKD.CandidateNum == 2) && (TieLinear.CandidateNum == 2)
				&& (TieKD.Candidates[0].FrameIndex == 0) && (TieKD.Candidates[1].FrameIndex == 1)
				&& (TieLinear.Candidates[0].FrameIndex == 0) && (TieLinear.Candidates[1].FrameIndex == 1)
				&& (EMath::Abs(TieKD.Cost) <= 1.0e-6f)) ? TRUE : FALSE;
			delete TieDatabase;
			delete Database;
			return bTieOk;
		}

		BOOL32 CheckExpandedMotionDatabaseContent()
		{
			EAssetSourceRegistry::Initialize();
			const EMotionDatabaseAsset* DatabaseAsset = nullptr;
			if ((!EMotionDatabaseManager::GetManagerSingleton()->LoadMotionDatabaseAsset(
				EString(EBaseSettings::ENGINE_MOTION_DATABASE_PATH)
				, EString(PE_TEXT("MaleMannequin_ExpandedRootMotionMotionDB")), DatabaseAsset))
				|| (!DatabaseAsset) || (!DatabaseAsset->GetStoragedResource()))
			{
				PE_LOG_ERROR(EString(PE_TEXT("Expanded motion database content could not be loaded.")));
				return FALSE;
			}
			const EAnimMotionDatabase* Database = DatabaseAsset->GetStoragedResource();
			TArray<FMotionDatabaseValidationIssue> Issues;
			Database->CollectValidationIssues(Issues);
			for (INT32 IssueIndex = 0; IssueIndex < Issues.Num(); IssueIndex++)
			{
				if (Issues[IssueIndex].bFatal != FALSE)
				{
					PE_LOG_ERROR(EString(PE_TEXT("Expanded motion database recipe issue: "))
						+ Issues[IssueIndex].Message);
					return FALSE;
				}
			}
			if (Database->Clips.Num() != 22)
			{
				PE_LOG_ERROR(EString(PE_TEXT("Expanded motion database clip count: "))
					+ ToString(Database->Clips.Num()));
				return FALSE;
			}
			const ESkeletonAsset* SkeletonAsset = nullptr;
			if ((!ESkeletonAssetManager::GetManagerSingleton()->LoadSkeletonAsset(
				EString(EBaseSettings::ENGINE_SKELETON_PATH), Database->SkeletonName, SkeletonAsset, TRUE))
				|| (!SkeletonAsset) || (!SkeletonAsset->GetStoragedResource()))
			{
				return FALSE;
			}
			TArray<const ESkeletonAnimation*> Animations;
			TArray<const ESkeletonAnimationAsset*> AnimationAssets;
			Animations.SetNum(Database->Clips.Num());
			AnimationAssets.SetNum(Database->Clips.Num());
			for (INT32 ClipIndex = 0; ClipIndex < Database->Clips.Num(); ClipIndex++)
			{
				const ESkeletonAnimationAsset* AnimationAsset = nullptr;
				if ((!EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
					EString(EBaseSettings::ENGINE_ANIMATION_PATH)
					, Database->Clips[ClipIndex].AnimationAssetName, AnimationAsset, TRUE))
					|| (!AnimationAsset) || (!AnimationAsset->GetStoragedResource()))
				{
					PE_LOG_ERROR(EString(PE_TEXT("Expanded motion database missing animation: "))
						+ Database->Clips[ClipIndex].AnimationAssetName);
					return FALSE;
				}
				AnimationAssets[ClipIndex] = AnimationAsset;
				Animations[ClipIndex] = AnimationAsset->GetStoragedResource();
				if (!Animations[ClipIndex]->GetAnimationClip(Database->Clips[ClipIndex].ClipName))
				{
					PE_LOG_ERROR(EString(PE_TEXT("Expanded motion database missing clip: "))
						+ Database->Clips[ClipIndex].ClipName);
					return FALSE;
				}
			}
			TSharedPtr<const FMotionDatabaseBakedData> SharedBakedData;
			BOOL32 bBakedNow = FALSE;
			FLOAT BakeMilliseconds = 0.0f;
			EString Error;
			if ((!DatabaseAsset->AcquireBakedData(*SkeletonAsset->GetStoragedResource(), Animations
					, SharedBakedData, bBakedNow, BakeMilliseconds, Error))
				|| (!SharedBakedData))
			{
				PE_LOG_ERROR(EString(PE_TEXT("Expanded motion database bake failed: ")) + Error);
				return FALSE;
			}
			const FMotionDatabaseBakedData& Baked = *SharedBakedData.get();
			if ((Baked.FeatureNum != MotionDatabaseFeatureNum)
				|| (Baked.ClipInfos.Num() != 22)
				|| (Baked.Frames.Num() < 22)
				|| (Baked.Buckets.Num() <= 0))
			{
				return FALSE;
			}
			TArray<INT32> FramesPerClip;
			FramesPerClip.SetNum(Database->Clips.Num());
			for (INT32 FrameIndex = 0; FrameIndex < Baked.Frames.Num(); FrameIndex++)
			{
				const INT32 ClipIndex = Baked.Frames[FrameIndex].ClipIndex;
				if ((ClipIndex >= 0) && (ClipIndex < FramesPerClip.Num()))
				{
					FramesPerClip[ClipIndex] += 1;
				}
			}
			INT32 IdleCount = 0;
			INT32 MovementCount = 0;
			INT32 CombatCount = 0;
			INT32 JumpCount = 0;
			for (INT32 ClipIndex = 0; ClipIndex < Database->Clips.Num(); ClipIndex++)
			{
				if ((FramesPerClip[ClipIndex] <= 0)
					|| (Baked.ClipInfos[ClipIndex].ClipName != Database->Clips[ClipIndex].ClipName))
				{
					return FALSE;
				}
				if (Database->Clips[ClipIndex].Role == EMotionDatabaseClipRole::Jump)
				{
					JumpCount += 1;
				}
				else if (Database->Clips[ClipIndex].Role == EMotionDatabaseClipRole::Transition)
				{
					CombatCount += 1;
				}
				else if (Database->Clips[ClipIndex].AnimationAssetName
					== EString(PE_TEXT("MaleMannequin_Movement")))
				{
					MovementCount += 1;
				}
				else if (Database->Clips[ClipIndex].ClipName == EString(PE_TEXT("Idle")))
				{
					IdleCount += 1;
				}
			}
			if ((IdleCount != 1) || (MovementCount != 5) || (CombatCount != 6) || (JumpCount != 10))
			{
				return FALSE;
			}
			// The newly added Combat/Jump clips must be reachable by role-filtered searches.
			auto SearchRole = [&Baked, Database](EMotionDatabaseClipRole InRole
				, FMotionSearchResult& OutResult) -> BOOL32
			{
				FMotionSearchQuery Query;
				Query.Features.SetNum(Baked.FeatureNum);
				for (INT32 FeatureIndex = 0; FeatureIndex < Query.Features.Num(); FeatureIndex++)
				{
					Query.Features[FeatureIndex] = 0.0f;
				}
				Query.CurrentClipIndex = -1;
				Query.CurrentTime = 0.0f;
				Query.CurrentClipSpeed = 0.0f;
				Query.DesiredSpeed = 0.0f;
				Query.RoleMask = MotionDatabaseClipRoleBit(InRole);
				OutResult = FAnimMotionDatabaseSearch::FindBest(Baked, *Database, Query);
				if ((OutResult.bFound != FALSE) && (OutResult.FrameIndex >= 0)
					&& (OutResult.FrameIndex < Baked.Frames.Num()))
				{
					const INT32 ClipIndex = Baked.Frames[OutResult.FrameIndex].ClipIndex;
					return ((ClipIndex >= 0) && (ClipIndex < Database->Clips.Num())
						&& (Database->Clips[ClipIndex].Role == InRole)) ? TRUE : FALSE;
				}
				return FALSE;
			};
			FMotionSearchResult CombatSearch;
			FMotionSearchResult JumpSearch;
			if ((SearchRole(EMotionDatabaseClipRole::Transition, CombatSearch) == FALSE)
				|| (SearchRole(EMotionDatabaseClipRole::Jump, JumpSearch) == FALSE)
				|| (CombatSearch.bUsedKDTree == FALSE) || (JumpSearch.bUsedKDTree == FALSE))
			{
				return FALSE;
			}
			return TRUE;
		}

		BOOL32 CheckMotionDatabaseAssetRefresh()
		{
			const ESkeletonAsset* SkeletonAsset = nullptr;
			if ((!ESkeletonAssetManager::GetManagerSingleton()->LoadSkeletonAsset(
				EString(EBaseSettings::ENGINE_SKELETON_PATH), EString(PE_TEXT("MaleMannequin_Skeleton"))
				, SkeletonAsset, TRUE)) || (!SkeletonAsset) || (!SkeletonAsset->GetStoragedResource()))
			{
				return FALSE;
			}
			const ESkeletonAnimationAsset* IdleAnimationAsset = nullptr;
			const ESkeletonAnimationAsset* MovementAnimationAsset = nullptr;
			if ((!EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
				EString(EBaseSettings::ENGINE_ANIMATION_PATH), EString(PE_TEXT("MaleMannequin_RestPoseAndIdles"))
				, IdleAnimationAsset, TRUE)) || (!IdleAnimationAsset) || (!IdleAnimationAsset->GetStoragedResource())
				|| (!EAnimationManager::GetManagerSingleton()->LoadSkeletonAnimationAsset(
					EString(EBaseSettings::ENGINE_ANIMATION_PATH), EString(PE_TEXT("MaleMannequin_Movement"))
					, MovementAnimationAsset, TRUE)) || (!MovementAnimationAsset)
				|| (!MovementAnimationAsset->GetStoragedResource()))
			{
				return FALSE;
			}
			const EString AssetName(PE_TEXT("SanityMMRefreshDB"));
			const EString EnginePath(EBaseSettings::ENGINE_MOTION_DATABASE_PATH);
			const EString SourcePath = EnginePath + EString(PE_TEXT("SanityMMRefreshSource.json"));
			const std::filesystem::path AssetFile(*(EnginePath + AssetName + EString(PE_TEXT(".PAsset"))));
			std::error_code CleanupError;
			std::filesystem::remove(AssetFile, CleanupError);
			std::filesystem::remove(std::filesystem::path(*SourcePath), CleanupError);
			auto MakeRecipeJson = [](BOOL32 bIncludeIdle, BOOL32 bIncludeRoll, BOOL32 bIncludeDodge) -> EString
			{
				EString Json(PE_TEXT(
					"{\"Name\":\"SanityMMRefreshDB\",\"Skeleton\":\"MaleMannequin_Skeleton\",\"SampleRate\":30.0,"
					"\"RootBone\":\"pelvis\",\"FootBones\":[\"ball_l\",\"ball_r\"],"
					"\"FootContactUpAxis\":[0.0,1.0,0.0],\"GroundAxisX\":[1.0,0.0,0.0],"
					"\"GroundAxisY\":[0.0,0.0,1.0],\"TurnBone\":\"pelvis\",\"TurnUpAxis\":[0.0,1.0,0.0],"
					"\"TrajectoryOffsets\":[0.2,0.4,0.6],\"Weights\":{\"RootVelocity\":1.0,"
					"\"Trajectory\":1.0,\"OneShotEntry\":1.0,\"Continuity\":0.1},\"Clips\":["));
				BOOL32 bFirst = TRUE;
				auto AppendClip = [&Json, &bFirst](const CHAR* InAnimation, const CHAR* InClip
					, const CHAR* InRole, BOOL32 bInLoop) -> void
				{
					if (bFirst == FALSE)
					{
						Json += EString(PE_TEXT(","));
					}
					bFirst = FALSE;
					Json += EString(PE_TEXT("{\"Animation\":\"")) + EString(InAnimation)
						+ EString(PE_TEXT("\",\"Clip\":\"")) + EString(InClip)
						+ EString(PE_TEXT("\",\"Role\":\"")) + EString(InRole)
						+ EString((bInLoop != FALSE) ? PE_TEXT("\",\"Stance\":\"Standing\"}")
							: PE_TEXT("\",\"Loop\":false,\"Stance\":\"Standing\"}"));
				};
				if (bIncludeIdle != FALSE)
				{
					AppendClip("MaleMannequin_RestPoseAndIdles", "Idle", "Locomotion", TRUE);
				}
				if (bIncludeRoll != FALSE)
				{
					AppendClip("MaleMannequin_Movement", "Roll Root Motion", "Locomotion", FALSE);
				}
				if (bIncludeDodge != FALSE)
				{
					AppendClip("MaleMannequin_Movement", "Dodge Left Root Motion", "Locomotion", FALSE);
				}
				Json += EString(PE_TEXT("]}"));
				return Json;
			};
			const EString OldJson = MakeRecipeJson(TRUE, TRUE, FALSE);
			if (!EFileHelper::SaveStringToFile(SourcePath, OldJson))
			{
				return FALSE;
			}
			EMotionDatabaseManager* Manager = EMotionDatabaseManager::GetManagerSingleton();
			if (!Manager->ImportMotionDatabase(AssetName, SourcePath, EnginePath))
			{
				return FALSE;
			}
			const EMotionDatabaseAsset* HeldAsset = nullptr;
			TUniquePtr<TAssetLease<EMotionDatabaseAsset, EMotionDatabaseManager>> OldLease;
			if ((!Manager->AcquireMotionDatabaseAsset(EnginePath, AssetName, HeldAsset, OldLease))
				|| (!HeldAsset) || (!HeldAsset->GetStoragedResource()))
			{
				return FALSE;
			}
			const EAnimMotionDatabase* OldDatabase = HeldAsset->GetStoragedResource();
			TArray<const ESkeletonAnimation*> OldAnimations;
			OldAnimations.Add(IdleAnimationAsset->GetStoragedResource());
			OldAnimations.Add(MovementAnimationAsset->GetStoragedResource());
			TSharedPtr<const FMotionDatabaseBakedData> OldBaked;
			BOOL32 bBakedNow = FALSE;
			FLOAT BakeMilliseconds = 0.0f;
			EString Error;
			if ((!HeldAsset->AcquireBakedData(*SkeletonAsset->GetStoragedResource(), OldAnimations
					, OldBaked, bBakedNow, BakeMilliseconds, Error))
				|| (!OldBaked))
			{
				return FALSE;
			}
			FAnimGraphExternalContext Context;
			FAnimTrajectory Trajectory;
			BuildDesiredTrajectory(Vector3::Zero(), Trajectory);
			Context.MotionMatchingTrajectory = &Trajectory;
			EAnimGraphNode AuthoredNode;
			AuthoredNode.Name = EString(PE_TEXT("MotionMatchingRefresh"));
			AuthoredNode.Type = EAnimGraphNodeType::MotionMatching;
			AuthoredNode.MotionDatabaseName = AssetName;
			AuthoredNode.BlendTime = 0.0f;
			AuthoredNode.SearchInterval = 0.1f;
			FAnimNode_GraphMotionMatching Node;
			if (!Node.Configure(AuthoredNode, SkeletonAsset->GetStoragedResource(), OldDatabase
				, OldAnimations, nullptr, &Context, OldBaked, Error))
			{
				return FALSE;
			}
			FAnimUpdateContext UpdateContext;
			UpdateContext.DeltaSeconds = 0.05f;
			for (INT32 Step = 0; Step < 2; Step++)
			{
				Node.Update(UpdateContext);
			}
			FMotionMatchingDebugSnapshot BeforeRefresh;
			if ((!Node.GetDebugSnapshot(BeforeRefresh)) || (BeforeRefresh.DatabaseClipNum != 2)
				|| (Node.GetCurrentClipName().Length() <= 0u))
			{
				return FALSE;
			}
			const EString PreservedClipName = Node.GetCurrentClipName();
			const FLOAT PreservedTime = BeforeRefresh.CurrentTimeSeconds;
			const INT32 OldFrameNum = BeforeRefresh.DatabaseFrameNum;
			const UINT32 OldCatalogVersion = Manager->GetCatalogVersion();

			// Apply a new recipe with an extra clip through the same manager path as the editor.
			const EString NewJson = MakeRecipeJson(TRUE, TRUE, TRUE);
			const EMotionDatabaseAsset* NewAsset = nullptr;
			if ((!Manager->ApplyMotionDatabaseAsset(HeldAsset, NewJson, NewAsset, Error))
				|| (!NewAsset) || (!NewAsset->GetStoragedResource()))
			{
				return FALSE;
			}
			const UINT32 NewCatalogVersion = Manager->GetCatalogVersion();
			if ((NewCatalogVersion <= OldCatalogVersion)
				|| (NewAsset->GetPublishSerial() <= HeldAsset->GetPublishSerial()))
			{
				return FALSE;
			}
			FAnimGraphRuntime RefreshRuntime;
			if (!Node.RefreshMotionDatabaseAssets(RefreshRuntime, NewCatalogVersion))
			{
				return FALSE;
			}
			FMotionMatchingDebugSnapshot AfterRefresh;
			if ((!Node.GetDebugSnapshot(AfterRefresh)) || (AfterRefresh.DatabaseClipNum != 3)
				|| (AfterRefresh.DatabaseFrameNum <= OldFrameNum)
				|| (Node.GetCurrentClipName() != PreservedClipName)
				|| (EMath::Abs(AfterRefresh.CurrentTimeSeconds - PreservedTime) > 1.0e-3f))
			{
				PE_LOG_ERROR(EString(PE_TEXT("MM refresh preserve failed: before=")) + PreservedClipName
					+ EString(PE_TEXT(" after=")) + Node.GetCurrentClipName()
					+ EString(PE_TEXT(" time=")) + EString::FromFloat(PreservedTime)
					+ EString(PE_TEXT("/")) + EString::FromFloat(AfterRefresh.CurrentTimeSeconds));
				return FALSE;
			}

			// Apply a recipe that removes the currently playing clip: the node must reset to
			// a surviving clip instead of holding a dangling binding index.
			const BOOL32 bRemoveIdle = (PreservedClipName == EString(PE_TEXT("Idle"))) ? TRUE : FALSE;
			const EString ResetJson = MakeRecipeJson((bRemoveIdle != FALSE) ? FALSE : TRUE
				, (bRemoveIdle != FALSE) ? TRUE : FALSE, FALSE);
			const EMotionDatabaseAsset* ResetAsset = nullptr;
			if ((!Manager->ApplyMotionDatabaseAsset(NewAsset, ResetJson, ResetAsset, Error))
				|| (!ResetAsset) || (!ResetAsset->GetStoragedResource()))
			{
				return FALSE;
			}
			if (!Node.RefreshMotionDatabaseAssets(RefreshRuntime, Manager->GetCatalogVersion()))
			{
				return FALSE;
			}
			FMotionMatchingDebugSnapshot AfterReset;
			if ((!Node.GetDebugSnapshot(AfterReset)) || (AfterReset.DatabaseClipNum != 1)
				|| (Node.GetCurrentClipName().Length() <= 0u)
				|| (Node.GetCurrentClipName() == PreservedClipName)
				|| (AfterReset.CurrentTimeSeconds > 1.0e-3f))
			{
				return FALSE;
			}
			std::filesystem::remove(AssetFile, CleanupError);
			std::filesystem::remove(std::filesystem::path(*SourcePath), CleanupError);
			return TRUE;
		}

		BOOL32 CheckMotionMatchingSameClipSeek()
		{
			const FLOAT FrameDuration = 1.0f / 30.0f;
			if ((ResolveMotionMatchingSameClipSeek(1.0f, 1.05f, 3.0f, FrameDuration, 0.1f, FALSE).bSeek == FALSE)
				|| (ResolveMotionMatchingSameClipSeek(0.9f, 1.0f, 3.0f, FrameDuration, 0.1f, FALSE).bSeek == FALSE)
				|| (ResolveMotionMatchingSameClipSeek(1.0f, 1.01f, 3.0f, FrameDuration, 0.1f, FALSE).bSeek != FALSE)
				|| (ResolveMotionMatchingSameClipSeek(1.0f, 0.95f, 3.0f, FrameDuration, 0.1f, FALSE).bSeek != FALSE)
				|| (ResolveMotionMatchingSameClipSeek(1.0f, 1.2f, 3.0f, FrameDuration, 0.1f, FALSE).bSeek != FALSE)
				|| (ResolveMotionMatchingSameClipSeek(1.0f, 1.05f, 3.0f, FrameDuration, 0.1f, TRUE).bSeek != FALSE)
				|| (ResolveMotionMatchingSameClipSeek(2.99f, 0.01f, 3.0f, FrameDuration, 0.1f, FALSE).bSeek != FALSE))
			{
				return FALSE;
			}
			const FMotionMatchingSeekDecision Ahead = ResolveMotionMatchingSameClipSeek(
				0.9f, 1.0f, 3.0f, FrameDuration, 0.1f, FALSE);
			if ((Ahead.bSeek == FALSE) || (EMath::Abs(Ahead.AheadSeconds - 0.1f) > 1.0e-5f))
			{
				return FALSE;
			}

			ESkeleton Skeleton(EString(PE_TEXT("SanityMMSeekSkeleton")));
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			RootChildren.Add(2);
			if ((!AddSkeletonBone(Skeleton, EString(PE_TEXT("root")), Vector3::Zero(), -1, RootChildren))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("foot_l")), Vector3(10.0f, 10.0f, 0.0f), 0, TArray<SHORT>()))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("foot_r")), Vector3(-10.0f, 10.0f, 0.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityMMSeekAnim")));
			ESkeletonAnimationClip Clip(EString(PE_TEXT("Accel")));
			Clip.Duration = 90.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve RootCurve(EString(PE_TEXT("root")));
			for (INT32 FrameIndex = 0; FrameIndex <= 90; FrameIndex++)
			{
				const FLOAT Time = static_cast<FLOAT>(FrameIndex) / 30.0f;
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(
					static_cast<FLOAT>(FrameIndex), Vector3(10.0f * Time * Time, 0.0f, 0.0f)));
			}
			Clip.AnimationCurves.Add(RootCurve);
			SetTestRootMotionProfile(Clip, EString(PE_TEXT("root")));
			if (!Animation.AddAnimationClip(Clip))
			{
				return FALSE;
			}
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityMMSeekDB\",\"Skeleton\":\"SanityMMSeekSkeleton\",\"SampleRate\":30.0,"
				"\"RootBone\":\"root\",\"FootBones\":[\"foot_l\",\"foot_r\"],"
				"\"TrajectoryOffsets\":[0.2,0.4,0.6],"
				"\"Weights\":{\"RootVelocity\":1.0,\"Trajectory\":1.0,\"FootPosition\":0.0,"
				"\"FootVelocity\":0.0,\"Continuity\":0.0},"
				"\"Clips\":[{\"Animation\":\"SanityMMSeekAnim\",\"Clip\":\"Accel\"}]}"));
			EString Error;
			EAnimMotionDatabase* Database = BuildTransientMotionDatabase(Json, Error);
			if (!Database)
			{
				return FALSE;
			}
			TArray<const ESkeletonAnimation*> Animations;
			Animations.Add(&Animation);
			FAnimTrajectory ZeroTrajectory;
			BuildDesiredTrajectory(Vector3::Zero(), ZeroTrajectory);
			FAnimGraphExternalContext Context;
			Context.MotionMatchingTrajectory = &ZeroTrajectory;
			EAnimGraphNode AuthoredNode;
			AuthoredNode.Name = EString(PE_TEXT("SeekMM"));
			AuthoredNode.Type = EAnimGraphNodeType::MotionMatching;
			AuthoredNode.MotionDatabaseName = Database->Name;
			AuthoredNode.BlendTime = 0.2f;
			AuthoredNode.SearchInterval = 0.1f;
			FAnimNode_GraphMotionMatching Node;
			TSharedPtr<const FMotionDatabaseBakedData> SharedBakedData;
			BOOL32 bPassed = Node.Configure(AuthoredNode, &Skeleton, Database, Animations
				, nullptr, &Context, SharedBakedData, Error);
			FAnimUpdateContext UpdateContext;
			UpdateContext.DeltaSeconds = 0.1f;
			if (bPassed)
			{
				Node.Update(UpdateContext);
				FMotionMatchingDebugSnapshot InitialSnapshot;
				bPassed = ((Node.GetDebugSnapshot(InitialSnapshot))
					&& (InitialSnapshot.CurrentClipName == EString(PE_TEXT("Accel")))
					&& (InitialSnapshot.SameClipSeekCount == 0)) ? TRUE : FALSE;
			}
			FAnimTrajectory TargetTrajectory;
			BuildDesiredTrajectory(Vector3(20.0f, 0.0f, 0.0f), TargetTrajectory);
			Context.MotionMatchingTrajectory = &TargetTrajectory;
			INT32 PreviousFrame = -1;
			BOOL32 bRootMotionApplied = FALSE;
			if (bPassed)
			{
				FMotionMatchingDebugSnapshot BeforeSnapshot;
				if ((!Node.GetDebugSnapshot(BeforeSnapshot)) || (BeforeSnapshot.CurrentFrameIndex < 0))
				{
					bPassed = FALSE;
				}
				else
				{
					PreviousFrame = BeforeSnapshot.CurrentFrameIndex;
				}
			}
			BOOL32 bSawSeek = FALSE;
			for (INT32 Step = 0; (Step < 20) && (bPassed != FALSE) && (bSawSeek == FALSE); Step++)
			{
				Node.Update(UpdateContext);
				FAnimPose FramePose;
				FAnimEvaluateContext EvaluateContext;
				EvaluateContext.bRootMotionEnabled = TRUE;
				Node.Evaluate(EvaluateContext, FramePose);
				FMotionMatchingDebugSnapshot Snapshot;
				if (!Node.GetDebugSnapshot(Snapshot))
				{
					bPassed = FALSE;
					break;
				}
				if (Snapshot.SameClipSeekCount > 0)
				{
					bSawSeek = Snapshot.bFrameSeeked;
					bRootMotionApplied = ((FramePose.bValid != FALSE) && (FramePose.RootMotion.bHasDelta != FALSE)
						&& (FramePose.RootMotion.DeltaPosition.x > 0.0f)
						&& (FramePose.RootMotion.DeltaPosition.x < 8.0f)) ? TRUE : FALSE;
					bPassed = ((Snapshot.CurrentFrameIndex > PreviousFrame)
						&& (Snapshot.FrameSeekAheadSeconds > 0.0f)) ? TRUE : FALSE;
				}
				PreviousFrame = Snapshot.CurrentFrameIndex;
			}
			FLOAT PostSeekRootMotionX = 0.0f;
			if (bPassed != FALSE)
			{
				FAnimEvaluateContext PostSeekEvaluateContext;
				PostSeekEvaluateContext.bRootMotionEnabled = TRUE;
				for (INT32 Step = 0; Step < 20; Step++)
				{
					Node.Update(UpdateContext);
					FAnimPose PostSeekPose;
					Node.Evaluate(PostSeekEvaluateContext, PostSeekPose);
					if (PostSeekPose.RootMotion.bHasDelta != FALSE)
					{
						PostSeekRootMotionX += PostSeekPose.RootMotion.DeltaPosition.x;
					}
				}
			}
			if ((bPassed == FALSE) || (bSawSeek == FALSE) || (bRootMotionApplied == FALSE)
				|| (PostSeekRootMotionX < 0.5f))
			{
				PE_LOG_ERROR(EString(PE_TEXT("MM same-clip seek: seek=")) + ToString(bSawSeek ? 1 : 0)
					+ EString(PE_TEXT(" rootMotion=")) + ToString(bRootMotionApplied ? 1 : 0)
					+ EString(PE_TEXT(" postSeekRootMotion=")) + EString::FromFloat(PostSeekRootMotionX));
				delete Database;
				return FALSE;
			}
			delete Database;
			return TRUE;
		}

		BOOL32 CheckFabrikSolver()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityFabrikSkeleton")));
			if (!BuildFourBoneChain(Skeleton))
			{
				return FALSE;
			}
			TArray<EBoneTransform> BindPose;
			FillPoseWithBindPose(Skeleton, BindPose);
			const INT32 ChainIndices[] = { 0, 1, 2, 3 };
			auto ApplyResult = [&Skeleton, &BindPose, &ChainIndices](const FFabrikResult& InResult
				, TArray<EBoneTransform>& OutPose) -> void
			{
				OutPose = BindPose;
				for (INT32 ResultIndex = 0; ResultIndex < InResult.LocalRotations.Num(); ResultIndex++)
				{
					OutPose[ChainIndices[ResultIndex]].Rotation = InResult.LocalRotations[ResultIndex];
				}
			};

			FFabrikSettings Reachable;
			for (INT32 ChainIndex = 0; ChainIndex < 4; ChainIndex++)
			{
				Reachable.ChainBoneIndices.Add(ChainIndices[ChainIndex]);
			}
			Reachable.TargetLocation = Vector3(5.0f, 0.0f, 20.0f);
			Reachable.PoleLocation = Vector3(0.0f, 10.0f, 0.0f);
			Reachable.bUsePole = TRUE;
			Reachable.Iterations = 16;
			Reachable.Tolerance = 0.05f;
			FFabrikResult ReachableResult;
			if ((!FFabrikSolver::Solve(Skeleton, BindPose, Reachable, ReachableResult))
				|| (!ReachableResult.bSolved) || (ReachableResult.LocalRotations.Num() != 3))
			{
				return FALSE;
			}
			TArray<EBoneTransform> ReachablePose;
			ApplyResult(ReachableResult, ReachablePose);
			const Vector3 ReachableEnd = EAnimPoseMath::GetBoneComponentPosition(Skeleton, ReachablePose, 3);
			if ((ReachableEnd - Reachable.TargetLocation).Length() > 0.5f)
			{
				return FALSE;
			}

			FFabrikSettings Unreachable = Reachable;
			Unreachable.TargetLocation = Vector3(0.0f, 0.0f, 100.0f);
			FFabrikResult UnreachableResult;
			if (!FFabrikSolver::Solve(Skeleton, BindPose, Unreachable, UnreachableResult))
			{
				return FALSE;
			}
			TArray<EBoneTransform> UnreachablePose;
			ApplyResult(UnreachableResult, UnreachablePose);
			const Vector3 UnreachableEnd = EAnimPoseMath::GetBoneComponentPosition(
				Skeleton, UnreachablePose, 3);
			const FLOAT UnreachableDistance = UnreachableEnd.Length();
			if ((EMath::Abs(UnreachableDistance - 30.0f) > 0.5f)
				|| (!EMath::IsFinite(UnreachableEnd.x)) || (!EMath::IsFinite(UnreachableEnd.y))
				|| (!EMath::IsFinite(UnreachableEnd.z)))
			{
				return FALSE;
			}

			FFabrikSettings OppositePole = Reachable;
			OppositePole.PoleLocation = Vector3(0.0f, -10.0f, 0.0f);
			OppositePole.bUsePole = TRUE;
			FFabrikResult OppositePoleResult;
			if (!FFabrikSolver::Solve(Skeleton, BindPose, OppositePole, OppositePoleResult))
			{
				return FALSE;
			}
			TArray<EBoneTransform> OppositePolePose;
			ApplyResult(OppositePoleResult, OppositePolePose);
			const Vector3 FirstJoint = EAnimPoseMath::GetBoneComponentPosition(Skeleton, ReachablePose, 1);
			const Vector3 OppositeFirstJoint = EAnimPoseMath::GetBoneComponentPosition(
				Skeleton, OppositePolePose, 1);
			const Vector3 OppositeEnd = EAnimPoseMath::GetBoneComponentPosition(
				Skeleton, OppositePolePose, 3);
			return ((FirstJoint - OppositeFirstJoint).Length() > 1.0f)
				&& ((OppositeEnd - ReachableEnd).Length() < 0.5f) ? TRUE : FALSE;
		}

		BOOL32 CheckTwoBoneIKSolver()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityIKSkeleton")));
			if (!BuildThreeBoneChain(Skeleton))
			{
				return FALSE;
			}
			TArray<EBoneTransform> Pose;
			FillPoseWithBindPose(Skeleton, Pose);

			FTwoBoneIKSettings Settings;
			Settings.UpperBoneIndex = 0;
			Settings.LowerBoneIndex = 1;
			Settings.EndBoneIndex = 2;
			Settings.TargetLocation = Vector3(5.0f, 0.0f, 15.0f);
			Settings.PoleLocation = Vector3(0.0f, 1.0f, 0.0f);
			Settings.bUsePole = TRUE;
			FTwoBoneIKResult Result;
			if (!FTwoBoneIKSolver::Solve(Skeleton, Pose, Settings, Result) || (!Result.bSolved))
			{
				return FALSE;
			}
			Pose[0].Rotation = Result.UpperRotation;
			Pose[1].Rotation = Result.LowerRotation;
			ESkeletonBoneMemoryPool Pool(&Skeleton);
			Pool.GenerateFromSkeleton(&Skeleton);
			TArray<EBoneTransform>& PoolPose = Pool.GetBoneRelativeTransforms();
			for (INT32 BoneIndex = 0; BoneIndex < Pose.Num(); BoneIndex++)
			{
				PoolPose[BoneIndex] = Pose[BoneIndex];
			}
			Pool.RecursionToRootTransforms();
			const Vector3 EndPosition = GetPoolBonePosition(Pool, 2);
			if (!IsVectorNearlyEqual(EndPosition, Settings.TargetLocation, 1.0e-2f))
			{
				return FALSE;
			}
			// Pole at +Y: the mid joint must bend toward it.
			if (GetPoolBonePosition(Pool, 1).y <= 0.0f)
			{
				return FALSE;
			}

			// Parent rotation: the solver must work in component space even when the upper
			// bone sits under a rotated parent.
			ESkeleton ParentSkeleton(EString(PE_TEXT("SanityIKParentSkeleton")));
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			TArray<SHORT> UpperChildren;
			UpperChildren.Add(2);
			TArray<SHORT> LowerChildren;
			LowerChildren.Add(3);
			BOOL32 bOk = AddSkeletonBone(ParentSkeleton, EString(PE_TEXT("Root")), Vector3(0.0f, 0.0f, 0.0f), -1, RootChildren);
			bOk = bOk && AddSkeletonBone(ParentSkeleton, EString(PE_TEXT("Upper")), Vector3(0.0f, 0.0f, 0.0f), 0, UpperChildren);
			bOk = bOk && AddSkeletonBone(ParentSkeleton, EString(PE_TEXT("Lower")), Vector3(0.0f, 0.0f, 10.0f), 1, LowerChildren);
			bOk = bOk && AddSkeletonBone(ParentSkeleton, EString(PE_TEXT("End")), Vector3(0.0f, 0.0f, 10.0f), 2, TArray<SHORT>());
			if (!bOk)
			{
				return FALSE;
			}
			ParentSkeleton.GetBonePart()[0].DefaultRotation = MakeQuaternion(Vector3::XVector(), 1.57079632679f);

			TArray<EBoneTransform> ParentPose;
			FillPoseWithBindPose(ParentSkeleton, ParentPose);
			ESkeletonBoneMemoryPool RestPool(&ParentSkeleton);
			RestPool.GenerateFromSkeleton(&ParentSkeleton);
			const Vector3 RestEnd = GetPoolBonePosition(RestPool, 3);
			const Vector3 RestLower = GetPoolBonePosition(RestPool, 2);
			FTwoBoneIKSettings ParentSettings;
			ParentSettings.UpperBoneIndex = 1;
			ParentSettings.LowerBoneIndex = 2;
			ParentSettings.EndBoneIndex = 3;
			ParentSettings.TargetLocation = (RestEnd * 0.85f) + Vector3(2.0f, 0.0f, 0.0f);
			ParentSettings.PoleLocation = RestLower + Vector3(0.0f, 0.0f, 5.0f);
			ParentSettings.bUsePole = TRUE;
			FTwoBoneIKResult ParentResult;
			if (!FTwoBoneIKSolver::Solve(ParentSkeleton, ParentPose, ParentSettings, ParentResult) || (!ParentResult.bSolved))
			{
				return FALSE;
			}
			ParentPose[1].Rotation = ParentResult.UpperRotation;
			ParentPose[2].Rotation = ParentResult.LowerRotation;
			ESkeletonBoneMemoryPool ParentPool(&ParentSkeleton);
			ParentPool.GenerateFromSkeleton(&ParentSkeleton);
			TArray<EBoneTransform>& ParentPoolPose = ParentPool.GetBoneRelativeTransforms();
			for (INT32 BoneIndex = 0; BoneIndex < ParentPose.Num(); BoneIndex++)
			{
				ParentPoolPose[BoneIndex] = ParentPose[BoneIndex];
			}
			ParentPool.RecursionToRootTransforms();
			return IsVectorNearlyEqual(GetPoolBonePosition(ParentPool, 3), ParentSettings.TargetLocation, 1.0e-2f);
		}

		BOOL32 CheckAnimGraphFabrikNode()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityGraphFabrikSkeleton")));
			if (!BuildFourBoneChain(Skeleton))
			{
				return FALSE;
			}
			FAnimPose InputPose;
			InputPose.ResetToDefault(Skeleton);
			TArray<FAnimParameterInit> ParameterInits;
			FAnimParameterInit TargetParameter;
			TargetParameter.Name = EString(PE_TEXT("FabrikTarget"));
			TargetParameter.Type = EAnimParameterValueType::Vector;
			TargetParameter.DefaultVector = Vector3(5.0f, 0.0f, 20.0f);
			ParameterInits.Add(TargetParameter);
			FAnimParameterInit PoleParameter;
			PoleParameter.Name = EString(PE_TEXT("FabrikPole"));
			PoleParameter.Type = EAnimParameterValueType::Vector;
			PoleParameter.DefaultVector = Vector3(0.0f, 10.0f, 0.0f);
			ParameterInits.Add(PoleParameter);
			FAnimParameterInit WeightParameter;
			WeightParameter.Name = EString(PE_TEXT("FabrikWeight"));
			WeightParameter.Type = EAnimParameterValueType::Float;
			WeightParameter.DefaultFloat = 1.0f;
			ParameterInits.Add(WeightParameter);
			FAnimParameterBlock Parameters;
			Parameters.Initialize(ParameterInits);
			const INT32 WeightIndex = Parameters.FindIndex(EString(PE_TEXT("FabrikWeight")));
			if (WeightIndex < 0)
			{
				return FALSE;
			}

			EAnimGraphNode Authored;
			Authored.Name = EString(PE_TEXT("Fabrik"));
			Authored.Type = EAnimGraphNodeType::FABRIK;
			Authored.BoneName = EString(PE_TEXT("FabrikEnd"));
			Authored.ChainLength = 4;
			Authored.TargetParameter = EString(PE_TEXT("FabrikTarget"));
			Authored.PoleParameter = EString(PE_TEXT("FabrikPole"));
			Authored.WeightParameter = EString(PE_TEXT("FabrikWeight"));
			Authored.FabrikIterations = 16;
			Authored.FabrikTolerance = 0.05f;
			FAnimNode_GraphFabrik Node;
			Node.Configure(Authored, &Skeleton, &Parameters);
			FAnimNode_ExternalPose InputNode;
			InputNode.SetExternalPose(&InputPose);

			FAnimGraphInstance Graph;
			Graph.SetBoneNum(Skeleton.GetBoneCount());
			const INT32 InputPoseIndex = Graph.AllocatePose();
			const INT32 OutputPoseIndex = Graph.AllocatePose();
			InputNode.SetPoseIndex(InputPoseIndex);
			Node.SetPoseIndex(OutputPoseIndex);
			Node.SetInputPoseIndex(InputPoseIndex);
			Graph.AddNode(&InputNode);
			Graph.AddNode(&Node);
			Graph.SetOutputPoseIndex(OutputPoseIndex);
			FAnimUpdateContext UpdateContext;
			Graph.Update(UpdateContext);
			FAnimEvaluateContext EvaluateContext;
			EvaluateContext.Skeleton = &Skeleton;
			const FAnimPose& SolvedPose = Graph.Evaluate(EvaluateContext);
			const Vector3 SolvedEnd = EAnimPoseMath::GetBoneComponentPosition(
				Skeleton, SolvedPose.LocalTransforms, 3);
			if (((SolvedEnd - Vector3(5.0f, 0.0f, 20.0f)).Length() > 0.5f)
				|| (Node.UsesIKNode() == FALSE))
			{
				return FALSE;
			}

			Parameters.SetFloat(WeightIndex, 0.0f);
			Graph.Update(UpdateContext);
			const FAnimPose& WeightZeroPose = Graph.Evaluate(EvaluateContext);
			const Vector3 WeightZeroEnd = EAnimPoseMath::GetBoneComponentPosition(
				Skeleton, WeightZeroPose.LocalTransforms, 3);
			return ((WeightZeroEnd - Vector3(0.0f, 0.0f, 30.0f)).Length() <= 0.5f) ? TRUE : FALSE;
		}

		BOOL32 CheckTwoBoneIKInstancePath()
		{
			ESkeleton* SkeletonResource = new ESkeleton(EString(PE_TEXT("SanityIKComponentSkeleton")));
			if (!BuildThreeBoneChain(*SkeletonResource))
			{
				delete SkeletonResource;
				return FALSE;
			}
			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityIKComponentSkeleton"))
				, EString(PE_TEXT("SanityIKComponentSkeleton")));
			if (!SkeletonAsset.StorageResourceInternal([SkeletonResource]() -> ESkeleton* { return SkeletonResource; }))
			{
				return FALSE;
			}

			ESkeletonAnimationClip Clip(EString(PE_TEXT("IKClip")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve Curve(EString(PE_TEXT("Upper")));
			Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 0.0f)));
			Clip.AnimationCurves.Add(Curve);
			ESkeletonAnimation* AnimationResource = new ESkeletonAnimation(EString(PE_TEXT("SanityIKComponentAnimation")));
			if (!AnimationResource->AddAnimationClip(Clip))
			{
				delete AnimationResource;
				return FALSE;
			}
			ESkeletonAnimationAsset AnimationAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityIKComponentAnimation"))
				, EString(PE_TEXT("SanityIKComponentAnimation")));
			if (!AnimationAsset.StorageResourceInternal([AnimationResource]() -> ESkeletonAnimation* { return AnimationResource; }))
			{
				return FALSE;
			}

			PSkeletalMeshComponent Component;
			Component.SetSkeletonAsset(&SkeletonAsset);
			if (!Component.SetAnimationAsset(&AnimationAsset))
			{
				return FALSE;
			}
			Component.SetTwoBoneIKEnabled(TRUE);
			Component.SetTwoBoneIKWeight(1.0f);
			Component.SetTwoBoneIKUpperBone(EString(PE_TEXT("Upper")));
			Component.SetTwoBoneIKLowerBone(EString(PE_TEXT("Lower")));
			Component.SetTwoBoneIKEndBone(EString(PE_TEXT("End")));
			Component.SetTwoBoneIKTarget(Vector3(5.0f, 0.0f, 15.0f));
			Component.SetTwoBoneIKPole(Vector3(0.0f, 1.0f, 0.0f));
			if ((!Component.GetAnimInstance()) || (!Component.GetAnimInstance()->Update(0.1f)))
			{
				return FALSE;
			}
			return IsVectorNearlyEqual(GetPoolBonePosition(Component.GetBoneMemoryPool(), 2)
				, Vector3(5.0f, 0.0f, 15.0f), 1.0e-2f);
		}

		BOOL32 BuildBlendSpaceRig(ESkeleton& OutSkeleton, ESkeletonAnimation& OutAnimation)
		{
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			BOOL32 bOk = AddSkeletonBone(OutSkeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, RootChildren);
			bOk = bOk && AddSkeletonBone(OutSkeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 10.0f), 0, TArray<SHORT>());
			return bOk;
		}

		BOOL32 AddBlendSpaceClip(ESkeletonAnimation& OutAnimation, const EString& InName
			, FLOAT InDurationTicks, FLOAT InChildZ)
		{
			ESkeletonAnimationClip Clip(InName);
			Clip.Duration = InDurationTicks;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve Curve(EString(PE_TEXT("Child")));
			Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, InChildZ)));
			Clip.AnimationCurves.Add(Curve);
			return OutAnimation.AddAnimationClip(Clip);
		}

		BOOL32 CheckTwoBoneIKPoleSwitch()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityIKPoleSkeleton")));
			if (!BuildThreeBoneChain(Skeleton))
			{
				return FALSE;
			}
			TArray<EBoneTransform> Pose;
			FillPoseWithBindPose(Skeleton, Pose);
			FTwoBoneIKSettings Settings;
			Settings.UpperBoneIndex = 0;
			Settings.LowerBoneIndex = 1;
			Settings.EndBoneIndex = 2;
			Settings.TargetLocation = Vector3(5.0f, 0.0f, 15.0f);
			Settings.PoleLocation = Vector3(0.0f, 10.0f, 0.0f);
			Settings.bUsePole = FALSE;
			FTwoBoneIKResult DisabledResult;
			if ((!FTwoBoneIKSolver::Solve(Skeleton, Pose, Settings, DisabledResult))
				|| (!DisabledResult.bSolved))
			{
				return FALSE;
			}
			TArray<EBoneTransform> DisabledPose = Pose;
			DisabledPose[0].Rotation = DisabledResult.UpperRotation;
			DisabledPose[1].Rotation = DisabledResult.LowerRotation;
			ESkeletonBoneMemoryPool DisabledPool(&Skeleton);
			DisabledPool.GenerateFromSkeleton(&Skeleton);
			TArray<EBoneTransform>& DisabledPoolPose = DisabledPool.GetBoneRelativeTransforms();
			for (INT32 BoneIndex = 0; BoneIndex < DisabledPose.Num(); BoneIndex++)
			{
				DisabledPoolPose[BoneIndex] = DisabledPose[BoneIndex];
			}
			DisabledPool.RecursionToRootTransforms();
			const FLOAT DisabledBend = GetPoolBonePosition(DisabledPool, 1).y;

			Settings.bUsePole = TRUE;
			FTwoBoneIKResult EnabledResult;
			if ((!FTwoBoneIKSolver::Solve(Skeleton, Pose, Settings, EnabledResult))
				|| (!EnabledResult.bSolved))
			{
				return FALSE;
			}
			TArray<EBoneTransform> EnabledPose = Pose;
			EnabledPose[0].Rotation = EnabledResult.UpperRotation;
			EnabledPose[1].Rotation = EnabledResult.LowerRotation;
			ESkeletonBoneMemoryPool EnabledPool(&Skeleton);
			EnabledPool.GenerateFromSkeleton(&Skeleton);
			TArray<EBoneTransform>& EnabledPoolPose = EnabledPool.GetBoneRelativeTransforms();
			for (INT32 BoneIndex = 0; BoneIndex < EnabledPose.Num(); BoneIndex++)
			{
				EnabledPoolPose[BoneIndex] = EnabledPose[BoneIndex];
			}
			EnabledPool.RecursionToRootTransforms();
			const FLOAT EnabledBend = GetPoolBonePosition(EnabledPool, 1).y;
			// With the switch off the authored pole is ignored and the chain keeps its natural
			// bend plane; with it on the midpoint follows the +Y pole.
			return ((EMath::Abs(DisabledBend) < 1.0f) && (EnabledBend > 1.0f)) ? TRUE : FALSE;
		}

		BOOL32 CheckFabrikDegenerateCases()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityFabrikDegenerateSkeleton")));
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			TArray<SHORT> ChildChildren;
			ChildChildren.Add(2);
			if ((!AddSkeletonBone(Skeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, RootChildren))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 10.0f), 0, ChildChildren))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("End")), Vector3(0.0f, 0.0f, 10.0f), 1, TArray<SHORT>())))
			{
				return FALSE;
			}
			TArray<EBoneTransform> Pose;
			FillPoseWithBindPose(Skeleton, Pose);
			FFabrikSettings Settings;
			Settings.ChainBoneIndices.Add(0);
			Settings.ChainBoneIndices.Add(1);
			Settings.ChainBoneIndices.Add(2);
			// Straight chain with a collinear but reachable target: the seeded bend must let
			// the solver make progress instead of stalling.
			Settings.TargetLocation = Vector3(0.0f, 0.0f, 15.0f);
			FFabrikResult StraightResult;
			if ((!FFabrikSolver::Solve(Skeleton, Pose, Settings, StraightResult))
				|| (!StraightResult.bSolved))
			{
				return FALSE;
			}
			// Unreachable target: the chain extends straight toward it and stops at max reach.
			Settings.TargetLocation = Vector3(1000.0f, 0.0f, 0.0f);
			FFabrikResult UnreachableResult;
			if ((!FFabrikSolver::Solve(Skeleton, Pose, Settings, UnreachableResult))
				|| (!UnreachableResult.bSolved))
			{
				return FALSE;
			}
			TArray<EBoneTransform> SolvedPose = Pose;
			for (INT32 RotationIndex = 0; RotationIndex < UnreachableResult.LocalRotations.Num(); RotationIndex++)
			{
				SolvedPose[Settings.ChainBoneIndices[RotationIndex]].Rotation
					= UnreachableResult.LocalRotations[RotationIndex];
			}
			ESkeletonBoneMemoryPool Pool(&Skeleton);
			Pool.GenerateFromSkeleton(&Skeleton);
			TArray<EBoneTransform>& PoolPose = Pool.GetBoneRelativeTransforms();
			for (INT32 BoneIndex = 0; BoneIndex < SolvedPose.Num(); BoneIndex++)
			{
				PoolPose[BoneIndex] = SolvedPose[BoneIndex];
			}
			Pool.RecursionToRootTransforms();
			const Vector3 EndPosition = GetPoolBonePosition(Pool, 2);
			return ((EMath::Abs(EndPosition.x - 20.0f) < 1.0e-2f)
				&& (EMath::Abs(EndPosition.y) < 1.0e-2f)) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimationComponentLODQueries()
		{
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			ESkeleton* SkeletonResource = new ESkeleton(EString(PE_TEXT("SanityComponentLODSkeleton")));
			if ((!AddSkeletonBone(*SkeletonResource, EString(PE_TEXT("Root")), Vector3::Zero(), -1, RootChildren))
				|| (!AddSkeletonBone(*SkeletonResource, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 10.0f), 0, TArray<SHORT>())))
			{
				delete SkeletonResource;
				return FALSE;
			}
			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityComponentLODSkeleton"))
				, EString(PE_TEXT("SanityComponentLODSkeleton")));
			if (!SkeletonAsset.StorageResourceInternal([SkeletonResource]() -> ESkeleton* { return SkeletonResource; }))
			{
				return FALSE;
			}
			PSkeletalMeshComponent Component;
			Component.SetSkeletonAsset(&SkeletonAsset);
			Component.SetAnimationBoneLODLevel(3);
			return ((Component.GetAnimationBoneLODLevel() == 3)
				&& (Component.GetCurrentAnimationBoneLODLevel() == 3)
				&& (Component.GetActiveAnimationBoneCount() == 2)) ? TRUE : FALSE;
		}

		BOOL32 CheckNotifyRegistryUsage()
		{
			BOOL32 bState = FALSE;
			if ((!EAnimNotifyRegistry::IsStateClass(EString(PE_TEXT("LogState")), bState))
				|| (bState == FALSE))
			{
				return FALSE;
			}
			BOOL32 bInstant = TRUE;
			if ((!EAnimNotifyRegistry::IsStateClass(EString(PE_TEXT("Log")), bInstant))
				|| (bInstant != FALSE))
			{
				return FALSE;
			}
			BOOL32 bUnknown = FALSE;
			return (EAnimNotifyRegistry::IsStateClass(EString(PE_TEXT("MissingNotify")), bUnknown) == FALSE) ? TRUE : FALSE;
		}

		BOOL32 CheckBlendSpace1D()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityBlendSpace1DSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityBlendSpace1DAnimation")));
			if ((!BuildBlendSpaceRig(Skeleton, Animation))
				|| (!AddBlendSpaceClip(Animation, EString(PE_TEXT("Walk")), 30.0f, 10.0f))
				|| (!AddBlendSpaceClip(Animation, EString(PE_TEXT("Run")), 30.0f, 20.0f)))
			{
				return FALSE;
			}

			EAnimBlendSpace BlendSpace;
			BlendSpace.Name = EString(PE_TEXT("SanityBlendSpace1D"));
			BlendSpace.AnimationAssetName = EString(PE_TEXT("SanityBlendSpace1DAnimation"));
			BlendSpace.AxisXName = EString(PE_TEXT("Speed"));
			BlendSpace.MinX = 0.0f;
			BlendSpace.MaxX = 10.0f;
			BlendSpace.bSyncPhases = FALSE;
			EAnimBlendSpaceSample WalkSample;
			WalkSample.ClipName = EString(PE_TEXT("Walk"));
			WalkSample.X = 0.0f;
			BlendSpace.Samples.Add(WalkSample);
			EAnimBlendSpaceSample RunSample;
			RunSample.ClipName = EString(PE_TEXT("Run"));
			RunSample.X = 10.0f;
			BlendSpace.Samples.Add(RunSample);
			if (!BlendSpace.IsValid())
			{
				return FALSE;
			}

			TArray<const ESkeletonAnimation*> SampleAnimations;
			SampleAnimations.Add(&Animation);
			SampleAnimations.Add(&Animation);
			FAnimNode_BlendSpace Node;
			if (!Node.SetBlendSpace(&BlendSpace, &Skeleton, SampleAnimations))
			{
				return FALSE;
			}

			FAnimUpdateContext UpdateContext;
			UpdateContext.DeltaSeconds = 0.0f;
			FAnimEvaluateContext EvaluateContext;
			EvaluateContext.Skeleton = &Skeleton;
			FAnimPose Pose;

			Node.SetSamplePosition(2.5f, 0.0f);
			Node.Update(UpdateContext);
			Node.Evaluate(EvaluateContext, Pose);
			if ((EMath::Abs(Node.GetSampleWeight(0) - 0.75f) > 1.0e-4f)
				|| (EMath::Abs(Node.GetSampleWeight(1) - 0.25f) > 1.0e-4f))
			{
				return FALSE;
			}
			if (!IsVectorNearlyEqual(Pose.LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 12.5f), 1.0e-3f))
			{
				return FALSE;
			}

			// A position beyond the authored range clamps to the end sample instead of
			// extrapolating weights.
			Node.SetSamplePosition(100.0f, 0.0f);
			Node.Update(UpdateContext);
			Node.Evaluate(EvaluateContext, Pose);
			return ((Node.GetSampleWeight(1) >= 0.999f)
				&& (IsVectorNearlyEqual(Pose.LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 20.0f), 1.0e-3f)));
		}

		BOOL32 CheckBlendSpaceSyncCurve()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityBlendSpaceSyncSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityBlendSpaceSyncAnimation")));
			if (!BuildBlendSpaceRig(Skeleton, Animation))
			{
				return FALSE;
			}
			auto AddSyncClip = [&Animation](const EString& InName, FLOAT InDuration, FLOAT InSyncTime) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = InDuration;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve BoneCurve(EString(PE_TEXT("Child")));
				BoneCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
				Clip.AnimationCurves.Add(BoneCurve);
				EFloatAnimationCurve SyncCurve(EString(PE_TEXT("Sync")));
				SyncCurve.Keys.Add(EFloatAnimationCurve::TKey(0.0f, 0.0f));
				SyncCurve.Keys.Add(EFloatAnimationCurve::TKey(InSyncTime, 0.0f));
				Clip.FloatCurves.Add(SyncCurve);
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddSyncClip(EString(PE_TEXT("Walk")), 60.0f, 30.0f))
				|| (!AddSyncClip(EString(PE_TEXT("Run")), 120.0f, 60.0f)))
			{
				return FALSE;
			}

			EAnimBlendSpace BlendSpace;
			BlendSpace.Name = EString(PE_TEXT("SanityBlendSpaceSync"));
			BlendSpace.AnimationAssetName = EString(PE_TEXT("SanityBlendSpaceSyncAnimation"));
			BlendSpace.AxisXName = EString(PE_TEXT("Speed"));
			BlendSpace.MinX = 0.0f;
			BlendSpace.MaxX = 10.0f;
			BlendSpace.bSyncPhases = TRUE;
			BlendSpace.SyncCurveName = EString(PE_TEXT("Sync"));
			EAnimBlendSpaceSample WalkSample;
			WalkSample.ClipName = EString(PE_TEXT("Walk"));
			WalkSample.X = 0.0f;
			BlendSpace.Samples.Add(WalkSample);
			EAnimBlendSpaceSample RunSample;
			RunSample.ClipName = EString(PE_TEXT("Run"));
			RunSample.X = 10.0f;
			BlendSpace.Samples.Add(RunSample);
			if (!BlendSpace.IsValid())
			{
				return FALSE;
			}

			TArray<const ESkeletonAnimation*> Samples;
			Samples.Add(&Animation);
			Samples.Add(&Animation);
			FAnimNode_BlendSpace Node;
			if (!Node.SetBlendSpace(&BlendSpace, &Skeleton, Samples))
			{
				return FALSE;
			}
			Node.SetSamplePosition(5.0f, 0.0f);
			FAnimUpdateContext UpdateContext;
			UpdateContext.DeltaSeconds = 0.5f;
			Node.Update(UpdateContext);
			const EAnimationClipPlayer* WalkPlayer = Node.GetSamplePlayer(0);
			const EAnimationClipPlayer* RunPlayer = Node.GetSamplePlayer(1);
			return ((WalkPlayer) && (RunPlayer)
				&& (EMath::Abs(WalkPlayer->GetPositionSeconds() - 0.5f) <= 1.0e-3f)
				&& (EMath::Abs(RunPlayer->GetPositionSeconds() - 1.0f) <= 1.0e-3f)) ? TRUE : FALSE;
		}

		BOOL32 CheckBlendSpace2D()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityBlendSpace2DSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityBlendSpace2DAnimation")));
			if ((!BuildBlendSpaceRig(Skeleton, Animation))
				|| (!AddBlendSpaceClip(Animation, EString(PE_TEXT("HitA")), 30.0f, 10.0f))
				|| (!AddBlendSpaceClip(Animation, EString(PE_TEXT("HitB")), 30.0f, 20.0f))
				|| (!AddBlendSpaceClip(Animation, EString(PE_TEXT("HitC")), 30.0f, 30.0f))
				|| (!AddBlendSpaceClip(Animation, EString(PE_TEXT("HitD")), 30.0f, 40.0f)))
			{
				return FALSE;
			}

			EAnimBlendSpace BlendSpace;
			BlendSpace.Name = EString(PE_TEXT("SanityBlendSpace2D"));
			BlendSpace.AnimationAssetName = EString(PE_TEXT("SanityBlendSpace2DAnimation"));
			BlendSpace.AxisXName = EString(PE_TEXT("Right"));
			BlendSpace.AxisYName = EString(PE_TEXT("Forward"));
			BlendSpace.MinX = 0.0f;
			BlendSpace.MaxX = 10.0f;
			BlendSpace.MinY = 0.0f;
			BlendSpace.MaxY = 10.0f;
			BlendSpace.bSyncPhases = FALSE;
			EAnimBlendSpaceSample Sample;
			Sample.ClipName = EString(PE_TEXT("HitA"));
			Sample.X = 0.0f;
			Sample.Y = 0.0f;
			BlendSpace.Samples.Add(Sample);
			Sample.ClipName = EString(PE_TEXT("HitB"));
			Sample.X = 10.0f;
			Sample.Y = 0.0f;
			BlendSpace.Samples.Add(Sample);
			Sample.ClipName = EString(PE_TEXT("HitC"));
			Sample.X = 0.0f;
			Sample.Y = 10.0f;
			BlendSpace.Samples.Add(Sample);
			Sample.ClipName = EString(PE_TEXT("HitD"));
			Sample.X = 10.0f;
			Sample.Y = 10.0f;
			BlendSpace.Samples.Add(Sample);
			if (!BlendSpace.IsValid())
			{
				return FALSE;
			}

			TArray<const ESkeletonAnimation*> SampleAnimations;
			for (INT32 SampleIndex = 0; SampleIndex < BlendSpace.Samples.Num(); SampleIndex++)
			{
				SampleAnimations.Add(&Animation);
			}
			FAnimNode_BlendSpace Node;
			if (!Node.SetBlendSpace(&BlendSpace, &Skeleton, SampleAnimations))
			{
				return FALSE;
			}

			FAnimUpdateContext UpdateContext;
			UpdateContext.DeltaSeconds = 0.0f;
			FAnimEvaluateContext EvaluateContext;
			EvaluateContext.Skeleton = &Skeleton;
			FAnimPose Pose;

			Node.SetSamplePosition(5.0f, 5.0f);
			Node.Update(UpdateContext);
			Node.Evaluate(EvaluateContext, Pose);
			FLOAT CenterWeightSum = 0.0f;
			for (INT32 SampleIndex = 0; SampleIndex < 4; SampleIndex++)
			{
				const FLOAT Weight = Node.GetSampleWeight(SampleIndex);
				if ((!EMath::IsFinite(Weight)) || (Weight < 0.0f))
				{
					return FALSE;
				}
				CenterWeightSum += Weight;
			}
			if ((EMath::Abs(CenterWeightSum - 1.0f) > 1.0e-3f)
				|| (!IsVectorNearlyEqual(Pose.LocalTransforms[1].Position
					, Vector3(0.0f, 0.0f, 25.0f), 1.0e-3f)))
			{
				return FALSE;
			}

			// A point inside one triangle must follow its barycentric Z. Both legal square
			// diagonals produce the same Z here.
			Node.SetSamplePosition(7.5f, 2.5f);
			Node.Update(UpdateContext);
			Node.Evaluate(EvaluateContext, Pose);
			if (!IsVectorNearlyEqual(Pose.LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 22.5f), 1.0e-3f))
			{
				return FALSE;
			}

			// Landing exactly on a sample takes that sample alone.
			Node.SetSamplePosition(10.0f, 0.0f);
			Node.Update(UpdateContext);
			Node.Evaluate(EvaluateContext, Pose);
			return ((Node.GetSampleWeight(1) >= 0.999f)
				&& (IsVectorNearlyEqual(Pose.LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 20.0f), 1.0e-3f)));
		}

		BOOL32 CheckBlendSpace2DTriangulation()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityBlendSpaceTriangulationSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityBlendSpaceTriangulationAnimation")));
			if ((!BuildBlendSpaceRig(Skeleton, Animation))
				|| (!AddBlendSpaceClip(Animation, EString(PE_TEXT("CornerA")), 30.0f, 10.0f))
				|| (!AddBlendSpaceClip(Animation, EString(PE_TEXT("CornerB")), 30.0f, 20.0f))
				|| (!AddBlendSpaceClip(Animation, EString(PE_TEXT("CornerC")), 30.0f, 30.0f)))
			{
				return FALSE;
			}

			EAnimBlendSpace TriangleSpace;
			TriangleSpace.Name = EString(PE_TEXT("SanityBlendSpaceTriangle"));
			TriangleSpace.AnimationAssetName = EString(PE_TEXT("SanityBlendSpaceTriangulationAnimation"));
			TriangleSpace.AxisXName = EString(PE_TEXT("Right"));
			TriangleSpace.AxisYName = EString(PE_TEXT("Forward"));
			TriangleSpace.MinX = 0.0f;
			TriangleSpace.MaxX = 10.0f;
			TriangleSpace.MinY = 0.0f;
			TriangleSpace.MaxY = 10.0f;
			TriangleSpace.bSyncPhases = FALSE;
			EAnimBlendSpaceSample Sample;
			Sample.ClipName = EString(PE_TEXT("CornerA"));
			Sample.X = 0.0f;
			Sample.Y = 0.0f;
			TriangleSpace.Samples.Add(Sample);
			Sample.ClipName = EString(PE_TEXT("CornerB"));
			Sample.X = 10.0f;
			Sample.Y = 0.0f;
			TriangleSpace.Samples.Add(Sample);
			Sample.ClipName = EString(PE_TEXT("CornerC"));
			Sample.X = 0.0f;
			Sample.Y = 10.0f;
			TriangleSpace.Samples.Add(Sample);
			if (!TriangleSpace.IsValid())
			{
				return FALSE;
			}
			TArray<const ESkeletonAnimation*> SampleAnimations;
			for (INT32 SampleIndex = 0; SampleIndex < TriangleSpace.Samples.Num(); SampleIndex++)
			{
				SampleAnimations.Add(&Animation);
			}
			FAnimNode_BlendSpace TriangleNode;
			if (!TriangleNode.SetBlendSpace(&TriangleSpace, &Skeleton, SampleAnimations))
			{
				return FALSE;
			}
			FAnimUpdateContext UpdateContext;
			FAnimEvaluateContext EvaluateContext;
			EvaluateContext.Skeleton = &Skeleton;
			FAnimPose Pose;
			TriangleNode.SetSamplePosition(2.5f, 2.5f);
			TriangleNode.Update(UpdateContext);
			TriangleNode.Evaluate(EvaluateContext, Pose);
			if ((EMath::Abs(TriangleNode.GetSampleWeight(0) - 0.5f) > 1.0e-3f)
				|| (EMath::Abs(TriangleNode.GetSampleWeight(1) - 0.25f) > 1.0e-3f)
				|| (EMath::Abs(TriangleNode.GetSampleWeight(2) - 0.25f) > 1.0e-3f)
				|| (!IsVectorNearlyEqual(Pose.LocalTransforms[1].Position
					, Vector3(0.0f, 0.0f, 17.5f), 1.0e-3f)))
			{
				return FALSE;
			}

			// Axis-range point outside the sample triangle uses the inverse-distance fallback.
			TriangleNode.SetSamplePosition(9.0f, 9.0f);
			TriangleNode.Update(UpdateContext);
			TriangleNode.Evaluate(EvaluateContext, Pose);
			FLOAT OutsideSum = 0.0f;
			for (INT32 SampleIndex = 0; SampleIndex < 3; SampleIndex++)
			{
				const FLOAT Weight = TriangleNode.GetSampleWeight(SampleIndex);
				if ((!EMath::IsFinite(Weight)) || (Weight < 0.0f))
				{
					return FALSE;
				}
				OutsideSum += Weight;
			}
			if ((EMath::Abs(OutsideSum - 1.0f) > 1.0e-3f)
				|| (!EMath::IsFinite(Pose.LocalTransforms[1].Position.z)))
			{
				return FALSE;
			}

			// Collinear samples cannot form a triangle and must stay on the fallback path.
			EAnimBlendSpace LineSpace;
			LineSpace.Name = EString(PE_TEXT("SanityBlendSpaceLine"));
			LineSpace.AnimationAssetName = EString(PE_TEXT("SanityBlendSpaceTriangulationAnimation"));
			LineSpace.AxisXName = EString(PE_TEXT("Right"));
			LineSpace.AxisYName = EString(PE_TEXT("Forward"));
			LineSpace.MinX = 0.0f;
			LineSpace.MaxX = 10.0f;
			LineSpace.MinY = 0.0f;
			LineSpace.MaxY = 10.0f;
			LineSpace.bSyncPhases = FALSE;
			Sample.ClipName = EString(PE_TEXT("CornerA"));
			Sample.X = 0.0f;
			Sample.Y = 0.0f;
			LineSpace.Samples.Add(Sample);
			Sample.ClipName = EString(PE_TEXT("CornerB"));
			Sample.X = 5.0f;
			Sample.Y = 0.0f;
			LineSpace.Samples.Add(Sample);
			Sample.ClipName = EString(PE_TEXT("CornerC"));
			Sample.X = 10.0f;
			Sample.Y = 0.0f;
			LineSpace.Samples.Add(Sample);
			if (!LineSpace.IsValid())
			{
				return FALSE;
			}
			FAnimNode_BlendSpace LineNode;
			if (!LineNode.SetBlendSpace(&LineSpace, &Skeleton, SampleAnimations))
			{
				return FALSE;
			}
			LineNode.SetSamplePosition(2.0f, 2.0f);
			LineNode.Update(UpdateContext);
			LineNode.Evaluate(EvaluateContext, Pose);
			FLOAT LineSum = 0.0f;
			for (INT32 SampleIndex = 0; SampleIndex < 3; SampleIndex++)
			{
				const FLOAT Weight = LineNode.GetSampleWeight(SampleIndex);
				if ((!EMath::IsFinite(Weight)) || (Weight < 0.0f))
				{
					return FALSE;
				}
				LineSum += Weight;
			}
			return ((EMath::Abs(LineSum - 1.0f) <= 1.0e-3f)
				&& (EMath::IsFinite(Pose.LocalTransforms[1].Position.z))) ? TRUE : FALSE;
		}

		BOOL32 CheckBlendSpacePhaseSync()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityBlendSpaceSyncSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityBlendSpaceSyncAnimation")));
			if ((!BuildBlendSpaceRig(Skeleton, Animation))
				|| (!AddBlendSpaceClip(Animation, EString(PE_TEXT("Short")), 30.0f, 10.0f))
				|| (!AddBlendSpaceClip(Animation, EString(PE_TEXT("Long")), 60.0f, 20.0f)))
			{
				return FALSE;
			}

			EAnimBlendSpace BlendSpace;
			BlendSpace.Name = EString(PE_TEXT("SanityBlendSpaceSync"));
			BlendSpace.AnimationAssetName = EString(PE_TEXT("SanityBlendSpaceSyncAnimation"));
			BlendSpace.AxisXName = EString(PE_TEXT("Speed"));
			BlendSpace.MinX = 0.0f;
			BlendSpace.MaxX = 1.0f;
			BlendSpace.bSyncPhases = TRUE;
			EAnimBlendSpaceSample ShortSample;
			ShortSample.ClipName = EString(PE_TEXT("Short"));
			BlendSpace.Samples.Add(ShortSample);
			EAnimBlendSpaceSample LongSample;
			LongSample.ClipName = EString(PE_TEXT("Long"));
			LongSample.X = 1.0f;
			BlendSpace.Samples.Add(LongSample);
			if (!BlendSpace.IsValid())
			{
				return FALSE;
			}

			TArray<const ESkeletonAnimation*> SampleAnimations;
			SampleAnimations.Add(&Animation);
			SampleAnimations.Add(&Animation);
			FAnimNode_BlendSpace Node;
			if (!Node.SetBlendSpace(&BlendSpace, &Skeleton, SampleAnimations))
			{
				return FALSE;
			}

			// The first sample is the leader on a weight tie. Its 0.25 s normalised time
			// becomes 0.5 s on the two-second clip.
			Node.SetSamplePosition(0.5f, 0.0f);
			FAnimUpdateContext UpdateContext;
			UpdateContext.DeltaSeconds = 0.25f;
			Node.Update(UpdateContext);
			const EAnimationClipPlayer* ShortPlayer = Node.GetSamplePlayer(0);
			const EAnimationClipPlayer* LongPlayer = Node.GetSamplePlayer(1);
			if ((!ShortPlayer) || (!LongPlayer))
			{
				return FALSE;
			}
			if ((EMath::Abs(ShortPlayer->GetPositionSeconds() - 0.25f) > 1.0e-3f)
				|| (EMath::Abs(LongPlayer->GetPositionSeconds() - 0.5f) > 1.0e-3f))
			{
				return FALSE;
			}

			// Without synchronization each clip keeps its own clock, which is the behaviour
			// a caller asks for when phase alignment is not wanted.
			Node.SetSyncPhasesEnabled(FALSE);
			Node.Update(UpdateContext);
			return ((EMath::Abs(ShortPlayer->GetPositionSeconds() - 0.5f) > 1.0e-3f)
				? FALSE
				: (EMath::Abs(LongPlayer->GetPositionSeconds() - 0.75f) <= 1.0e-3f));
		}

		BOOL32 CheckRootMotionGraphExclusionHooks()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityRootExcludeSkeleton")));
			if (!BuildThreeBoneChain(Skeleton))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityRootExcludeAnimation")));
			auto AddClip = [&Animation](const EString& InName, FLOAT InZ) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve LowerCurve(EString(PE_TEXT("Lower")));
				LowerCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, InZ)));
				Clip.AnimationCurves.Add(LowerCurve);
				SetTestRootMotionProfile(Clip, EString(PE_TEXT("Lower"))
					, EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_FULL3D
					, EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_NONE);
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddClip(EString(PE_TEXT("A")), 10.0f)) || (!AddClip(EString(PE_TEXT("B")), 20.0f)))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}
			FAnimParameterBlock Parameters;
			EAnimGraphNode SequenceAuthored;
			SequenceAuthored.Name = EString(PE_TEXT("Seq"));
			SequenceAuthored.Type = EAnimGraphNodeType::Sequence;
			SequenceAuthored.ClipName = EString(PE_TEXT("A"));
			FAnimNode_GraphSequence SequenceNode;
			if (!SequenceNode.Configure(SequenceAuthored, &Skeleton, &Binding, &Parameters, &Animation, nullptr))
			{
				return FALSE;
			}
			TArray<INT32> Excluded;
			SequenceNode.AppendRootMotionExcludedBones(&Skeleton, nullptr, Excluded);
			BOOL32 bSequenceExcludesRoot = FALSE;
			BOOL32 bSequenceExcludesMotionBone = FALSE;
			const USHORT* LowerIndex = Skeleton.GetBoneMapping().FindValueAsPtr(EString(PE_TEXT("Lower")));
			for (INT32 BoneIndex = 0; BoneIndex < Skeleton.GetBoneCount(); BoneIndex++)
			{
				if (Skeleton.GetBonePart()[BoneIndex].Parent >= 0)
				{
					continue;
				}
				for (INT32 Index = 0; Index < Excluded.Num(); Index++)
				{
					if (Excluded[Index] == BoneIndex)
					{
						bSequenceExcludesRoot = TRUE;
					}
				}
			}
			for (INT32 Index = 0; (LowerIndex) && (Index < Excluded.Num()); Index++)
			{
				if (Excluded[Index] == static_cast<INT32>(*LowerIndex))
				{
					bSequenceExcludesMotionBone = TRUE;
				}
			}

			EAnimBlendSpace BlendSpace;
			BlendSpace.Name = EString(PE_TEXT("SanityRootExcludeBS"));
			BlendSpace.AnimationAssetName = EString(PE_TEXT("SanityRootExcludeAnimation"));
			BlendSpace.AxisXName = EString(PE_TEXT("Speed"));
			BlendSpace.bSyncPhases = FALSE;
			EAnimBlendSpaceSample SampleA;
			SampleA.ClipName = EString(PE_TEXT("A"));
			SampleA.X = 0.0f;
			BlendSpace.Samples.Add(SampleA);
			EAnimBlendSpaceSample SampleB;
			SampleB.ClipName = EString(PE_TEXT("B"));
			SampleB.X = 1.0f;
			BlendSpace.Samples.Add(SampleB);
			TArray<const ESkeletonAnimation*> Samples;
			Samples.Add(&Animation);
			Samples.Add(&Animation);
			FAnimNode_BlendSpace BlendSpaceNode;
			if ((!BlendSpace.IsValid()) || (!BlendSpaceNode.SetBlendSpace(&BlendSpace, &Skeleton, Samples)))
			{
				return FALSE;
			}
			Excluded.SetNum(0);
			BlendSpaceNode.AppendRootMotionExcludedBones(&Skeleton, nullptr, Excluded);
			BOOL32 bBlendSpaceExcludesRoot = FALSE;
			BOOL32 bBlendSpaceExcludesMotionBone = FALSE;
			for (INT32 BoneIndex = 0; BoneIndex < Skeleton.GetBoneCount(); BoneIndex++)
			{
				if (Skeleton.GetBonePart()[BoneIndex].Parent >= 0)
				{
					continue;
				}
				for (INT32 Index = 0; Index < Excluded.Num(); Index++)
				{
					if (Excluded[Index] == BoneIndex)
					{
						bBlendSpaceExcludesRoot = TRUE;
					}
				}
			}
			for (INT32 Index = 0; (LowerIndex) && (Index < Excluded.Num()); Index++)
			{
				if (Excluded[Index] == static_cast<INT32>(*LowerIndex))
				{
					bBlendSpaceExcludesMotionBone = TRUE;
				}
			}
			// The extracted root motion is a separate delta; a non-root motion source bone keeps
			// its pose offsets and must participate in inertialized blends instead of snapping.
			return ((bSequenceExcludesRoot != FALSE) && (bSequenceExcludesMotionBone == FALSE)
				&& (bBlendSpaceExcludesRoot != FALSE) && (bBlendSpaceExcludesMotionBone == FALSE))
				? TRUE : FALSE;
		}

		BOOL32 CheckBlendSpacePhaseSyncRootMotion()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityBSSyncRootSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityBSSyncRootAnimation")));
			auto AddClip = [&Animation](const EString& InName) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(30.0f, 0.0f, 0.0f)));
				Clip.AnimationCurves.Add(RootCurve);
				SetTestRootMotionProfile(Clip, EString(PE_TEXT("Root"))
					, EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_FULL3D
					, EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_NONE);
				return Animation.AddAnimationClip(Clip);
			};
			if ((!BuildBlendSpaceRig(Skeleton, Animation))
				|| (!AddClip(EString(PE_TEXT("SyncA")))) || (!AddClip(EString(PE_TEXT("SyncB")))))
			{
				return FALSE;
			}
			EAnimBlendSpace BlendSpace;
			BlendSpace.Name = EString(PE_TEXT("SanityBSSyncRoot"));
			BlendSpace.AnimationAssetName = EString(PE_TEXT("SanityBSSyncRootAnimation"));
			BlendSpace.AxisXName = EString(PE_TEXT("Speed"));
			BlendSpace.bSyncPhases = TRUE;
			EAnimBlendSpaceSample SampleA;
			SampleA.ClipName = EString(PE_TEXT("SyncA"));
			SampleA.X = 0.0f;
			BlendSpace.Samples.Add(SampleA);
			EAnimBlendSpaceSample SampleB;
			SampleB.ClipName = EString(PE_TEXT("SyncB"));
			SampleB.X = 1.0f;
			BlendSpace.Samples.Add(SampleB);
			TArray<const ESkeletonAnimation*> Samples;
			Samples.Add(&Animation);
			Samples.Add(&Animation);
			FAnimNode_BlendSpace Node;
			if ((!BlendSpace.IsValid()) || (!Node.SetBlendSpace(&BlendSpace, &Skeleton, Samples)))
			{
				return FALSE;
			}
			Node.SetSamplePosition(0.5f, 0.0f);
			FAnimUpdateContext UpdateContext;
			UpdateContext.DeltaSeconds = 0.1f;
			Node.Update(UpdateContext);
			FAnimEvaluateContext EvaluateContext;
			EvaluateContext.Skeleton = &Skeleton;
			EvaluateContext.bRootMotionEnabled = TRUE;
			FAnimPose Pose;
			Node.Evaluate(EvaluateContext, Pose);
			return ((Pose.RootMotion.bHasDelta != FALSE)
				&& (EMath::Abs(Pose.RootMotion.DeltaPosition.x - 3.0f) <= 0.25f)) ? TRUE : FALSE;
		}

		BOOL32 CheckBlendSpaceNotifyWeights()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityBlendSpaceNotifySkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityBlendSpaceNotifyAnimation")));
			if ((!BuildBlendSpaceRig(Skeleton, Animation))
				|| (!AddBlendSpaceClip(Animation, EString(PE_TEXT("Walk")), 30.0f, 10.0f))
				|| (!AddBlendSpaceClip(Animation, EString(PE_TEXT("Run")), 30.0f, 20.0f)))
			{
				return FALSE;
			}
			EAnimBlendSpace BlendSpace;
			BlendSpace.Name = EString(PE_TEXT("SanityBlendSpaceNotify"));
			BlendSpace.AnimationAssetName = EString(PE_TEXT("SanityBlendSpaceNotifyAnimation"));
			BlendSpace.AxisXName = EString(PE_TEXT("Speed"));
			BlendSpace.MinX = 0.0f;
			BlendSpace.MaxX = 10.0f;
			BlendSpace.bSyncPhases = FALSE;
			EAnimBlendSpaceSample WalkSample;
			WalkSample.ClipName = EString(PE_TEXT("Walk"));
			WalkSample.X = 0.0f;
			BlendSpace.Samples.Add(WalkSample);
			EAnimBlendSpaceSample RunSample;
			RunSample.ClipName = EString(PE_TEXT("Run"));
			RunSample.X = 10.0f;
			BlendSpace.Samples.Add(RunSample);
			if (!BlendSpace.IsValid())
			{
				return FALSE;
			}

			TArray<const ESkeletonAnimation*> SampleAnimations;
			SampleAnimations.Add(&Animation);
			SampleAnimations.Add(&Animation);
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}
			EAnimGraphNode Authored;
			Authored.Name = EString(PE_TEXT("BlendSpace"));
			Authored.Type = EAnimGraphNodeType::BlendSpace;
			Authored.BlendSpaceName = BlendSpace.Name;
			Authored.SampleX = 5.0f;
			Authored.SampleY = 0.0f;
			FAnimParameterBlock Parameters;
			FAnimNode_Graph GraphNode;
			if ((!GraphNode.Configure(Authored, &Skeleton, &Binding, &Parameters))
				|| (!GraphNode.BindBlendSpace(&BlendSpace, SampleAnimations)))
			{
				return FALSE;
			}
			FAnimUpdateContext UpdateContext;
			UpdateContext.DeltaSeconds = 0.0f;
			GraphNode.Update(UpdateContext);
			TArray<FAnimNotifyPlayerRef> Refs;
			GraphNode.CollectNotifyPlayers(1.0f, Refs);
			return ((Refs.Num() == 2)
				&& (Refs[0].Player != nullptr) && (Refs[1].Player != nullptr)
				&& (EMath::Abs(Refs[0].Weight - 0.5f) < 1.0e-3f)
				&& (EMath::Abs(Refs[1].Weight - 0.5f) < 1.0e-3f)) ? TRUE : FALSE;
		}

		BOOL32 CheckBlendSpaceInertialization()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityBlendSpaceInertiaSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityBlendSpaceInertiaAnimation")));
			if ((!BuildBlendSpaceRig(Skeleton, Animation))
				|| (!AddBlendSpaceClip(Animation, EString(PE_TEXT("Walk")), 30.0f, 10.0f))
				|| (!AddBlendSpaceClip(Animation, EString(PE_TEXT("Run")), 30.0f, 20.0f)))
			{
				return FALSE;
			}
			EAnimBlendSpace BlendSpace;
			BlendSpace.Name = EString(PE_TEXT("SanityBlendSpaceInertia"));
			BlendSpace.AnimationAssetName = EString(PE_TEXT("SanityBlendSpaceInertiaAnimation"));
			BlendSpace.AxisXName = EString(PE_TEXT("Speed"));
			BlendSpace.MinX = 0.0f;
			BlendSpace.MaxX = 10.0f;
			BlendSpace.bSyncPhases = FALSE;
			EAnimBlendSpaceSample WalkSample;
			WalkSample.ClipName = EString(PE_TEXT("Walk"));
			WalkSample.X = 0.0f;
			BlendSpace.Samples.Add(WalkSample);
			EAnimBlendSpaceSample RunSample;
			RunSample.ClipName = EString(PE_TEXT("Run"));
			RunSample.X = 10.0f;
			BlendSpace.Samples.Add(RunSample);
			if (!BlendSpace.IsValid())
			{
				return FALSE;
			}

			TArray<const ESkeletonAnimation*> SampleAnimations;
			SampleAnimations.Add(&Animation);
			SampleAnimations.Add(&Animation);
			FAnimNode_BlendSpace Node;
			if (!Node.SetBlendSpace(&BlendSpace, &Skeleton, SampleAnimations))
			{
				return FALSE;
			}
			Node.SetInertialization(TRUE, 0.2f);
			FAnimUpdateContext UpdateContext;
			FAnimEvaluateContext EvaluateContext;
			EvaluateContext.Skeleton = &Skeleton;
			FAnimPose PreviousPose;

			Node.SetSamplePosition(0.0f, 0.0f);
			Node.Update(UpdateContext);
			Node.Evaluate(EvaluateContext, PreviousPose);
			if (EMath::Abs(PreviousPose.LocalTransforms[1].Position.z - 10.0f) > 0.05f)
			{
				return FALSE;
			}

			Node.SetPreviousOutputPose(&PreviousPose);
			Node.SetSamplePosition(10.0f, 0.0f);
			UpdateContext.DeltaSeconds = 0.1f;
			Node.Update(UpdateContext);
			FAnimPose StartPose;
			Node.Evaluate(EvaluateContext, StartPose);
			Node.Update(UpdateContext);
			FAnimPose MidPose;
			Node.Evaluate(EvaluateContext, MidPose);
			UpdateContext.DeltaSeconds = 0.2f;
			Node.Update(UpdateContext);
			FAnimPose EndPose;
			Node.Evaluate(EvaluateContext, EndPose);
			if ((EMath::Abs(StartPose.LocalTransforms[1].Position.z - 10.0f) > 0.05f)
				|| (MidPose.LocalTransforms[1].Position.z <= 10.0f)
				|| (MidPose.LocalTransforms[1].Position.z >= 20.0f)
				|| (EMath::Abs(EndPose.LocalTransforms[1].Position.z - 20.0f) > 0.05f))
			{
				return FALSE;
			}

			FAnimNode_BlendSpace LinearNode;
			if (!LinearNode.SetBlendSpace(&BlendSpace, &Skeleton, SampleAnimations))
			{
				return FALSE;
			}
			FAnimUpdateContext LinearUpdate;
			LinearNode.SetSamplePosition(0.0f, 0.0f);
			LinearNode.Update(LinearUpdate);
			LinearNode.SetSamplePosition(10.0f, 0.0f);
			LinearNode.Update(LinearUpdate);
			FAnimPose LinearPose;
			LinearNode.Evaluate(EvaluateContext, LinearPose);
			return (EMath::Abs(LinearPose.LocalTransforms[1].Position.z - 20.0f) <= 0.05f) ? TRUE : FALSE;
		}

		BOOL32 CheckBlendSpaceAssetJson()
		{
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityBlendSpace\",\"Skeleton\":\"SanitySkeleton\",\"Animation\":\"BlendDefault\","
				"\"AxisX\":\"Speed\",\"Samples\":["
				"{\"Clip\":\"A\",\"X\":0},{\"Animation\":\"BlendOther\",\"Clip\":\"B\",\"X\":10}]}"));
			EString Error;
			EAnimBlendSpace* BlendSpace = EAnimBlendSpaceManager::GetManagerSingleton()->BuildTransientBlendSpace(Json, Error);
			if (!BlendSpace)
			{
				return FALSE;
			}
			const BOOL32 bParsed = (((BlendSpace->Name == EString(PE_TEXT("SanityBlendSpace")))
				&& (BlendSpace->Samples.Num() == 2)
				&& (BlendSpace->Is2D() == FALSE)
				&& (EMath::Abs(BlendSpace->MinX - 0.0f) <= 1.0e-4f)
				&& (EMath::Abs(BlendSpace->MaxX - 10.0f) <= 1.0e-4f)
				&& (BlendSpace->GetSampleAnimationAssetName(0) == EString(PE_TEXT("BlendDefault")))
				&& (BlendSpace->GetSampleAnimationAssetName(1) == EString(PE_TEXT("BlendOther")))) ? TRUE : FALSE);
			delete BlendSpace;
			if (!bParsed)
			{
				return FALSE;
			}

			// Two samples at the same point are ambiguous; the parser must reject them.
			const EString DuplicateJson(PE_TEXT(
				"{\"Animation\":\"BlendDefault\",\"Samples\":["
				"{\"Clip\":\"A\",\"X\":0},{\"Clip\":\"B\",\"X\":0}]}"));
			EAnimBlendSpace* Duplicate = EAnimBlendSpaceManager::GetManagerSingleton()->BuildTransientBlendSpace(
				DuplicateJson, Error);
			if (Duplicate)
			{
				delete Duplicate;
				return FALSE;
			}
			return (Error.Length() > 0u) ? TRUE : FALSE;
		}

		BOOL32 CheckBlendSpaceEditorDocument()
		{
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityBlendSpaceEditor\",\"Skeleton\":\"SanitySkeleton\","
				"\"Animation\":\"BlendDefault\",\"AxisX\":\"Speed\",\"MinX\":0,\"MaxX\":1,"
				"\"Samples\":[{\"Clip\":\"A\",\"X\":0},{\"Clip\":\"B\",\"X\":1}]}"));
			EString Error;
			EAnimBlendSpace* Resource = EAnimBlendSpaceManager::GetManagerSingleton()->BuildTransientBlendSpace(Json, Error);
			if (!Resource)
			{
				return FALSE;
			}
			EAnimBlendSpaceAsset Asset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityBlendSpaceEditor"))
				, EString(PE_TEXT("SanityBlendSpaceEditor")));
			if ((!Asset.StorageResourceInternal([Resource]() -> EAnimBlendSpace* { return Resource; }))
				|| (!Asset.InitResource()))
			{
				return FALSE;
			}
			FBlendSpaceDocument Document;
			if (!Document.Initialize(EString(PE_TEXT("Sanity/SanityBlendSpaceEditor.PAsset"))
				, EString(PE_TEXT("SanityBlendSpaceEditor")), &Asset, Error))
			{
				return FALSE;
			}
			if ((!Document.GetDraftBlendSpace()) || (Document.GetDraftBlendSpace()->Samples.Num() != 2))
			{
				return FALSE;
			}
			if ((!Document.SetStringField(EString(PE_TEXT("AxisY")), EString(PE_TEXT("Direction")), Error))
				|| (!Document.SetFloatField(EString(PE_TEXT("MinY")), -1.0f, Error))
				|| (!Document.SetFloatField(EString(PE_TEXT("MaxY")), 1.0f, Error))
				|| (!Document.AddSample(Error)))
			{
				return FALSE;
			}
			if ((!Document.GetDraftBlendSpace()) || (Document.GetDraftBlendSpace()->Samples.Num() != 3)
				|| (!Document.UpdateSample(2, EString(), EString(PE_TEXT("C")), 0.5f, 0.5f, Error))
				|| (!Document.Apply(Error)) || (!Document.PublishedAsset)
				|| (!Document.Discard(Error)))
			{
				return FALSE;
			}
			return ((Document.GetDraftBlendSpace()) && (Document.GetDraftBlendSpace()->Samples.Num() == 3)) ? TRUE : FALSE;
		}

		BOOL32 AddTwoBoneClip(ESkeletonAnimation& OutAnimation, const EString& InName
			, FLOAT InRootX, FLOAT InChildZ)
		{
			ESkeletonAnimationClip Clip(InName);
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
			RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(InRootX, 0.0f, 0.0f)));
			Clip.AnimationCurves.Add(RootCurve);
			EBoneAnimationCurve ChildCurve(EString(PE_TEXT("Child")));
			ChildCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, InChildZ)));
			Clip.AnimationCurves.Add(ChildCurve);
			return OutAnimation.AddAnimationClip(Clip);
		}

		BOOL32 CheckLayeredBlendNode()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityLayerSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityLayerAnimation")));
			if ((!BuildBlendSpaceRig(Skeleton, Animation))
				|| (!AddTwoBoneClip(Animation, EString(PE_TEXT("Base")), 1.0f, 10.0f))
				|| (!AddTwoBoneClip(Animation, EString(PE_TEXT("Upper")), 5.0f, 20.0f)))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}

			EAnimationClipPlayer BasePlayer;
			BasePlayer.SetClip(Animation.GetAnimationClip(0), 0);
			BasePlayer.SetLoopMode(EAnimationLoopMode::ANIMATION_LOOP_ONCE);
			EAnimationClipPlayer LayerPlayer;
			LayerPlayer.SetClip(Animation.GetAnimationClip(1), 1);
			LayerPlayer.SetLoopMode(EAnimationLoopMode::ANIMATION_LOOP_ONCE);

			FAnimGraphInstance Graph;
			Graph.SetBoneNum(Skeleton.GetBoneCount());
			const INT32 BasePose = Graph.AllocatePose();
			const INT32 LayerPose = Graph.AllocatePose();
			const INT32 BlendPose = Graph.AllocatePose();
			const INT32 OutputPose = Graph.AllocatePose();
			FAnimNode_SequencePlayer BaseNode;
			BaseNode.Initialize(BasePlayer, Binding);
			BaseNode.SetPoseIndex(BasePose);
			FAnimNode_SequencePlayer LayerNode;
			LayerNode.Initialize(LayerPlayer, Binding);
			LayerNode.SetPoseIndex(LayerPose);
			FAnimNode_LayeredBlendPerBone BlendNode;
			BlendNode.SetPoseIndex(BlendPose);
			BlendNode.SetInputPoseIndices(BasePose, LayerPose);
			TArray<FLOAT> MaskWeights;
			MaskWeights.Add(0.0f);	// Root stays base.
			MaskWeights.Add(1.0f);	// Child comes from the layer.
			BlendNode.SetBoneWeights(MaskWeights);
			BlendNode.SetLayerWeight(0.5f);
			FAnimNode_Output OutputNode;
			OutputNode.SetPoseIndex(OutputPose);
			OutputNode.SetInputPoseIndex(BlendPose);
			Graph.AddNode(&BaseNode);
			Graph.AddNode(&LayerNode);
			Graph.AddNode(&BlendNode);
			Graph.AddNode(&OutputNode);
			Graph.SetOutputPoseIndex(OutputPose);

			FBoneContainer BoneContainer;
			BoneContainer.Initialize(&Skeleton);
			FAnimEvaluateContext Context;
			Context.Skeleton = &Skeleton;
			Context.Binding = &Binding;
			Context.BoneContainer = &BoneContainer;
			const FAnimPose& Pose = Graph.Evaluate(Context);
			if ((!IsVectorNearlyEqual(Pose.LocalTransforms[0].Position, Vector3(1.0f, 0.0f, 0.0f), 1.0e-3f))
				|| (!IsVectorNearlyEqual(Pose.LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 15.0f), 1.0e-3f)))
			{
				return FALSE;
			}

			// Full layer weight: only the masked child changes; the root still comes from the base.
			BlendNode.SetLayerWeight(1.0f);
			const FAnimPose& FullPose = Graph.Evaluate(Context);
			return ((IsVectorNearlyEqual(FullPose.LocalTransforms[0].Position, Vector3(1.0f, 0.0f, 0.0f), 1.0e-3f))
				&& (IsVectorNearlyEqual(FullPose.LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 20.0f), 1.0e-3f))) ? TRUE : FALSE;
		}

		BOOL32 CheckAdditiveApplyNode()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityAdditiveSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityAdditiveAnimation")));
			if ((!BuildBlendSpaceRig(Skeleton, Animation))
				|| (!AddTwoBoneClip(Animation, EString(PE_TEXT("Base")), 1.0f, 10.0f))
				|| (!AddTwoBoneClip(Animation, EString(PE_TEXT("Reference")), 1.0f, 10.0f))
				|| (!AddTwoBoneClip(Animation, EString(PE_TEXT("Source")), 5.0f, 20.0f)))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}

			EAnimationClipPlayer BasePlayer;
			BasePlayer.SetClip(Animation.GetAnimationClip(0), 0);
			BasePlayer.SetLoopMode(EAnimationLoopMode::ANIMATION_LOOP_ONCE);
			EAnimationClipPlayer SourcePlayer;
			SourcePlayer.SetClip(Animation.GetAnimationClip(2), 2);
			SourcePlayer.SetLoopMode(EAnimationLoopMode::ANIMATION_LOOP_ONCE);
			EAnimationClipPlayer ReferencePlayer;
			ReferencePlayer.SetClip(Animation.GetAnimationClip(1), 1);
			ReferencePlayer.SetLoopMode(EAnimationLoopMode::ANIMATION_LOOP_ONCE);
			ReferencePlayer.SetPositionSeconds(0.0f);
			ReferencePlayer.Pause();

			FAnimGraphInstance Graph;
			Graph.SetBoneNum(Skeleton.GetBoneCount());
			const INT32 BasePose = Graph.AllocatePose();
			const INT32 AdditivePose = Graph.AllocatePose();
			const INT32 AppliedPose = Graph.AllocatePose();
			const INT32 OutputPose = Graph.AllocatePose();
			FAnimNode_SequencePlayer BaseNode;
			BaseNode.Initialize(BasePlayer, Binding);
			BaseNode.SetPoseIndex(BasePose);
			FAnimNode_AdditiveSequencePlayer AdditiveNode;
			AdditiveNode.Initialize(SourcePlayer, ReferencePlayer, Binding);
			AdditiveNode.SetPoseIndex(AdditivePose);
			FAnimNode_ApplyAdditive ApplyNode;
			ApplyNode.SetPoseIndex(AppliedPose);
			ApplyNode.SetInputPoseIndices(BasePose, AdditivePose);
			TArray<FLOAT> MaskWeights;
			MaskWeights.Add(0.0f);
			MaskWeights.Add(1.0f);
			ApplyNode.SetBoneWeights(MaskWeights);
			ApplyNode.SetWeight(0.5f);
			FAnimNode_Output OutputNode;
			OutputNode.SetPoseIndex(OutputPose);
			OutputNode.SetInputPoseIndex(AppliedPose);
			Graph.AddNode(&BaseNode);
			Graph.AddNode(&AdditiveNode);
			Graph.AddNode(&ApplyNode);
			Graph.AddNode(&OutputNode);
			Graph.SetOutputPoseIndex(OutputPose);

			FBoneContainer BoneContainer;
			BoneContainer.Initialize(&Skeleton);
			FAnimEvaluateContext Context;
			Context.Skeleton = &Skeleton;
			Context.Binding = &Binding;
			Context.BoneContainer = &BoneContainer;
			const FAnimPose& HalfPose = Graph.Evaluate(Context);
			if ((!IsVectorNearlyEqual(HalfPose.LocalTransforms[0].Position, Vector3(1.0f, 0.0f, 0.0f), 1.0e-3f))
				|| (!IsVectorNearlyEqual(HalfPose.LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 15.0f), 1.0e-3f)))
			{
				return FALSE;
			}

			ApplyNode.SetWeight(1.0f);
			const FAnimPose& FullPose = Graph.Evaluate(Context);
			return ((IsVectorNearlyEqual(FullPose.LocalTransforms[0].Position, Vector3(1.0f, 0.0f, 0.0f), 1.0e-3f))
				&& (IsVectorNearlyEqual(FullPose.LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 20.0f), 1.0e-3f))) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimationGraphAdditiveReferenceSync()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityAdditiveSyncSkeleton")));
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			if ((!AddSkeletonBone(Skeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, RootChildren))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 10.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityAdditiveSyncAnimation")));
			auto AddClip = [&Animation](const EString& InName, FLOAT InStartZ, FLOAT InEndZ) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
				Clip.AnimationCurves.Add(RootCurve);
				EBoneAnimationCurve ChildCurve(EString(PE_TEXT("Child")));
				ChildCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, InStartZ)));
				ChildCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(0.0f, 0.0f, InEndZ)));
				Clip.AnimationCurves.Add(ChildCurve);
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddClip(EString(PE_TEXT("Base")), 10.0f, 10.0f))
				|| (!AddClip(EString(PE_TEXT("Reference")), 10.0f, 20.0f))
				|| (!AddClip(EString(PE_TEXT("Source")), 15.0f, 15.0f)))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}
			FBoneContainer BoneContainer;
			BoneContainer.Initialize(&Skeleton);

			auto EvaluateSync = [&](BOOL32 bSync, FLOAT& OutChildZ) -> BOOL32
			{
				EAnimationClipPlayer BasePlayer;
				BasePlayer.SetClip(Animation.GetAnimationClip(EString(PE_TEXT("Base"))), 0);
				BasePlayer.SetLoopMode(EAnimationLoopMode::ANIMATION_LOOP_ONCE);
				FAnimParameterBlock Parameters;
				FAnimGraphInstance Graph;
				Graph.SetBoneNum(Skeleton.GetBoneCount());
				const INT32 BasePose = Graph.AllocatePose();
				const INT32 AdditivePose = Graph.AllocatePose();
				const INT32 OutputPose = Graph.AllocatePose();
				FAnimNode_SequencePlayer BaseNode;
				BaseNode.Initialize(BasePlayer, Binding);
				BaseNode.SetPoseIndex(BasePose);

				EAnimGraphNode Definition;
				Definition.Name = EString(PE_TEXT("SyncAdditive"));
				Definition.Type = EAnimGraphNodeType::Additive;
				Definition.ClipName = EString(PE_TEXT("Source"));
				Definition.ReferenceClipName = EString(PE_TEXT("Reference"));
				Definition.bSyncReference = bSync;
				Definition.Weight = 1.0f;
				FAnimNode_Graph AdditiveNode;
				AdditiveNode.SetPoseIndex(AdditivePose);
				if (!AdditiveNode.Configure(Definition, &Skeleton, &Binding, &Parameters, &Animation, &BoneContainer))
				{
					return FALSE;
				}
				TArray<INT32> Inputs;
				Inputs.Add(BasePose);
				AdditiveNode.SetInputPoseIndices(Inputs);
				FAnimNode_Output OutputNode;
				OutputNode.SetPoseIndex(OutputPose);
				OutputNode.SetInputPoseIndex(AdditivePose);
				Graph.AddNode(&BaseNode);
				Graph.AddNode(&AdditiveNode);
				Graph.AddNode(&OutputNode);
				Graph.SetOutputPoseIndex(OutputPose);

				AdditiveNode.SetPositionSeconds(0.75f);
				FAnimUpdateContext UpdateContext;
				UpdateContext.DeltaSeconds = 0.0f;
				AdditiveNode.Update(UpdateContext);
				FAnimEvaluateContext Context;
				Context.Skeleton = &Skeleton;
				Context.Binding = &Binding;
				Context.BoneContainer = &BoneContainer;
				const FAnimPose& Pose = Graph.Evaluate(Context);
				if (Pose.LocalTransforms.Num() < 2)
				{
					return FALSE;
				}
				OutChildZ = Pose.LocalTransforms[1].Position.z;
				return TRUE;
			};

			FLOAT StaticChildZ = 0.0f;
			FLOAT SyncChildZ = 0.0f;
			if ((!EvaluateSync(FALSE, StaticChildZ)) || (!EvaluateSync(TRUE, SyncChildZ)))
			{
				return FALSE;
			}
			return ((EMath::Abs(StaticChildZ - 15.0f) <= 1.0e-3f)
				&& (EMath::Abs(SyncChildZ - 7.5f) <= 1.0e-3f)) ? TRUE : FALSE;
		}

		BOOL32 CheckAimOffsetNode()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityAimSkeleton")));
			if (!BuildThreeBoneChain(Skeleton))
			{
				return FALSE;
			}

			FAnimPose InputPose;
			InputPose.ResetToDefault(Skeleton);
			TArray<FAnimPose> Poses;
			Poses.Add(InputPose);
			FAnimEvaluateContext Context;
			Context.Skeleton = &Skeleton;
			Context.Poses = &Poses;

			FAimOffsetSettings Settings;
			Settings.BoneIndices.Add(0);
			Settings.BoneIndices.Add(1);
			Settings.BoneIndices.Add(2);
			Settings.BoneWeights.Add(1.0f / 3.0f);
			Settings.BoneWeights.Add(1.0f / 3.0f);
			Settings.BoneWeights.Add(1.0f / 3.0f);
			Settings.YawDegrees = 90.0f;
			FAnimNode_AimOffset Node;
			Node.SetInputPoseIndex(0);
			Node.SetSettings(Settings, 1.0f);

			FAnimPose AimedPose;
			Node.Evaluate(Context, AimedPose);
			const Vector3 RestMid = EAnimPoseMath::GetBoneComponentPosition(
				Skeleton, InputPose.LocalTransforms, 1);
			const Vector3 AimedMid = EAnimPoseMath::GetBoneComponentPosition(
				Skeleton, AimedPose.LocalTransforms, 1);
			const Vector3 RestTip = EAnimPoseMath::GetBoneComponentPosition(
				Skeleton, InputPose.LocalTransforms, 2);
			const Vector3 AimedTip = EAnimPoseMath::GetBoneComponentPosition(
				Skeleton, AimedPose.LocalTransforms, 2);
			const BOOL32 bRotated = ((EMath::Abs(AimedTip.x - RestTip.x) > 1.0f)
				&& (EMath::Abs((AimedTip - AimedMid).Length() - (RestTip - RestMid).Length()) < 1.0e-2f)) ? TRUE : FALSE;
			if (!bRotated)
			{
				return FALSE;
			}

			Node.SetWeight(0.0f);
			FAnimPose WeightlessPose;
			Node.Evaluate(Context, WeightlessPose);
			const Vector3 WeightlessTip = EAnimPoseMath::GetBoneComponentPosition(
				Skeleton, WeightlessPose.LocalTransforms, 2);
			return (IsVectorNearlyEqual(WeightlessTip, RestTip, 1.0e-4f) ? TRUE : FALSE);
		}

		BOOL32 CheckAnimationLayerInstancePath()
		{
			ESkeleton* SkeletonResource = new ESkeleton(EString(PE_TEXT("SanityLayerComponentSkeleton")));
			ESkeletonAnimation* AnimationResource = new ESkeletonAnimation(EString(PE_TEXT("SanityLayerComponentAnimation")));
			if ((!BuildBlendSpaceRig(*SkeletonResource, *AnimationResource))
				|| (!AddTwoBoneClip(*AnimationResource, EString(PE_TEXT("BaseClip")), 0.0f, 10.0f))
				|| (!AddTwoBoneClip(*AnimationResource, EString(PE_TEXT("LayerClip")), 0.0f, 20.0f))
				|| (!AddTwoBoneClip(*AnimationResource, EString(PE_TEXT("ReferenceClip")), 0.0f, 10.0f))
				|| (!AddTwoBoneClip(*AnimationResource, EString(PE_TEXT("SourceClip")), 0.0f, 20.0f)))
			{
				delete SkeletonResource;
				delete AnimationResource;
				return FALSE;
			}

			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityLayerComponentSkeleton"))
				, EString(PE_TEXT("SanityLayerComponentSkeleton")));
			if (!SkeletonAsset.StorageResourceInternal([SkeletonResource]() -> ESkeleton* { return SkeletonResource; }))
			{
				delete AnimationResource;
				return FALSE;
			}
			ESkeletonAnimationAsset AnimationAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityLayerComponentAnimation"))
				, EString(PE_TEXT("SanityLayerComponentAnimation")));
			if (!AnimationAsset.StorageResourceInternal([AnimationResource]() -> ESkeletonAnimation* { return AnimationResource; }))
			{
				return FALSE;
			}

			PSkeletalMeshComponent Component;
			Component.SetSkeletonAsset(&SkeletonAsset);
			if ((!Component.SetAnimationAsset(&AnimationAsset)) || (!Component.PlayAnimation(EString(PE_TEXT("BaseClip")))))
			{
				return FALSE;
			}
			if ((!Component.GetAnimInstance()) || (!Component.GetAnimInstance()->Update(0.1f)))
			{
				return FALSE;
			}
			if (!IsVectorNearlyEqual(GetPoolBonePosition(Component.GetBoneMemoryPool(), 1)
				, Vector3(0.0f, 0.0f, 10.0f), 1.0e-2f))
			{
				return FALSE;
			}

			TArray<EString> ChildMask;
			ChildMask.Add(EString(PE_TEXT("Child")));
			if ((!Component.SetAnimationLayer(EString(PE_TEXT("LayerClip")), ChildMask, 1.0f))
				|| (!Component.GetAnimInstance()->Update(0.1f))
				|| (!IsVectorNearlyEqual(GetPoolBonePosition(Component.GetBoneMemoryPool(), 1)
					, Vector3(0.0f, 0.0f, 20.0f), 1.0e-2f)))
			{
				return FALSE;
			}

			Component.ClearAnimationLayer();
			if ((!Component.SetAdditiveAnimationLayer(EString(PE_TEXT("SourceClip"))
					, EString(PE_TEXT("ReferenceClip")), ChildMask, 0.5f))
				|| (!Component.GetAnimInstance()->Update(0.1f))
				|| (!IsVectorNearlyEqual(GetPoolBonePosition(Component.GetBoneMemoryPool(), 1)
					, Vector3(0.0f, 0.0f, 15.0f), 1.0e-2f)))
			{
				return FALSE;
			}

			Component.ClearAdditiveAnimationLayer();
			Component.SetAimOffsetBone(EString(PE_TEXT("Child")));
			Component.SetAimOffsetChainLength(2);
			Component.SetAimOffsetEnabled(TRUE);
			Component.SetAimOffsetAngles(90.0f, 0.0f);
			if (!Component.GetAnimInstance()->Update(0.1f))
			{
				return FALSE;
			}
			const Vector3 AimedChild = GetPoolBonePosition(Component.GetBoneMemoryPool(), 1);
			return ((AimedChild.x > 5.0f) && (EMath::Abs(AimedChild.Length() - 10.0f) < 0.5f)) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimGraphAssetJson()
		{
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityGraphAsset\",\"Animation\":\"SanityGraphAnimation\","
				"\"Parameters\":[{\"Name\":\"Weight\",\"Type\":\"float\",\"Default\":0.5}],"
				"\"Nodes\":["
				"{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"ClipA\"},"
				"{\"Name\":\"B\",\"Type\":\"Sequence\",\"Clip\":\"ClipB\"},"
				"{\"Name\":\"Blend\",\"Type\":\"BlendList\",\"Inputs\":[\"A\",\"B\"],\"WeightParameter\":\"Weight\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Blend\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(Json, Error);
			if (!Graph)
			{
				return FALSE;
			}
			const BOOL32 bValid = (((Graph->Nodes.Num() == 4)
				&& (Graph->NodeOrder.Num() == 4)
				&& (Graph->OutputNodeIndex == 3)
				&& (Graph->FindNode(EString(PE_TEXT("Blend"))) == 2)
				&& (Graph->FindParameter(EString(PE_TEXT("Weight"))) == 0)) ? TRUE : FALSE);
			delete Graph;
			if (!bValid)
			{
				return FALSE;
			}

			const EString BlendSpaceJson(PE_TEXT(
				"{\"Name\":\"SanityBlendSpaceGraph\",\"Animation\":\"SanityGraphAnimation\","
				"\"Nodes\":["
				"{\"Name\":\"Space\",\"Type\":\"BlendSpace\",\"BlendSpace\":\"SanityGraphBlendSpace\","
				"\"X\":0.0,\"Y\":0.0,\"Inertialization\":true,\"BlendTime\":0.15},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Space\"]}],"
				"\"Output\":\"Output\"}"));
			Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(BlendSpaceJson, Error);
			BOOL32 bBlendSpaceNodeValid = FALSE;
			if (Graph)
			{
				const INT32 SpaceIndex = Graph->FindNode(EString(PE_TEXT("Space")));
				if ((SpaceIndex >= 0) && (SpaceIndex < Graph->Nodes.Num()))
				{
					const EAnimGraphNode& SpaceNode = Graph->Nodes[SpaceIndex];
					bBlendSpaceNodeValid = ((SpaceNode.bBlendSpaceInertialization != FALSE)
						&& (EMath::Abs(SpaceNode.BlendTime - 0.15f) < 1.0e-5f)) ? TRUE : FALSE;
				}
				delete Graph;
			}
			if (bBlendSpaceNodeValid == FALSE)
			{
				return FALSE;
			}

			const EString FabrikJson(PE_TEXT(
				"{\"Name\":\"SanityFabrikGraph\",\"Animation\":\"SanityGraphAnimation\","
				"\"Parameters\":["
				"{\"Name\":\"FabrikTarget\",\"Type\":\"vector\",\"Default\":[1.0,2.0,3.0]},"
				"{\"Name\":\"FabrikPole\",\"Type\":\"vector\",\"Default\":[0.0,1.0,0.0]},"
				"{\"Name\":\"FabrikWeight\",\"Type\":\"float\",\"Default\":1.0}],"
				"\"Nodes\":["
				"{\"Name\":\"Base\",\"Type\":\"Sequence\",\"Clip\":\"ClipA\"},"
				"{\"Name\":\"Fabrik\",\"Type\":\"FABRIK\",\"Inputs\":[\"Base\"],"
				"\"Bone\":\"End\",\"ChainLength\":3,"
				"\"TargetParameter\":\"FabrikTarget\",\"PoleParameter\":\"FabrikPole\","
				"\"WeightParameter\":\"FabrikWeight\",\"Iterations\":10,\"Tolerance\":0.5},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Fabrik\"]}],"
				"\"Output\":\"Output\"}"));
			Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(FabrikJson, Error);
			BOOL32 bFabrikNodeValid = FALSE;
			if (Graph)
			{
				const INT32 FabrikIndex = Graph->FindNode(EString(PE_TEXT("Fabrik")));
				if ((FabrikIndex >= 0) && (FabrikIndex < Graph->Nodes.Num()))
				{
					const EAnimGraphNode& FabrikNode = Graph->Nodes[FabrikIndex];
					bFabrikNodeValid = ((FabrikNode.Type == EAnimGraphNodeType::FABRIK)
						&& (FabrikNode.ChainLength == 3) && (FabrikNode.FabrikIterations == 10)
						&& (EMath::Abs(FabrikNode.FabrikTolerance - 0.5f) < 1.0e-5f)
						&& (FabrikNode.TargetParameter == EString(PE_TEXT("FabrikTarget")))
						&& (FabrikNode.PoleParameter == EString(PE_TEXT("FabrikPole")))
						&& (FabrikNode.WeightParameter == EString(PE_TEXT("FabrikWeight")))) ? TRUE : FALSE;
				}
				delete Graph;
			}
			if (bFabrikNodeValid == FALSE)
			{
				return FALSE;
			}

			const EString StackJson(PE_TEXT(
				"{\"Name\":\"SanityBlendStackAsset\",\"Animation\":\"SanityGraphAnimation\","
				"\"Parameters\":["
				"{\"Name\":\"W0\",\"Type\":\"float\",\"Default\":0.2},"
				"{\"Name\":\"W1\",\"Type\":\"float\",\"Default\":0.3},"
				"{\"Name\":\"W2\",\"Type\":\"float\",\"Default\":0.5}],"
				"\"Nodes\":["
				"{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"ClipA\"},"
				"{\"Name\":\"B\",\"Type\":\"Sequence\",\"Clip\":\"ClipB\"},"
				"{\"Name\":\"C\",\"Type\":\"Sequence\",\"Clip\":\"ClipC\"},"
				"{\"Name\":\"Stack\",\"Type\":\"BlendList\",\"Inputs\":[\"A\",\"B\",\"C\"],"
				"\"InputWeights\":[0.2,0.3,0.5],"
				"\"InputWeightParameters\":[\"W0\",\"W1\",\"W2\"],"
				"\"Inertialization\":true,\"SyncPhases\":true},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Stack\"]}],"
				"\"Output\":\"Output\"}"));
			EAnimGraph* StackGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(StackJson, Error);
			if ((!StackGraph) || (StackGraph->Nodes.Num() != 5))
			{
				delete StackGraph;
				return FALSE;
			}
			const EAnimGraphNode& StackNode = StackGraph->Nodes[3];
			const BOOL32 bStackParsed = ((StackNode.InputNames.Num() == 3)
				&& (StackNode.InputWeights.Num() == 3)
				&& (StackNode.InputWeightParameters.Num() == 3)
				&& (StackNode.bBlendListInertialization != FALSE)
				&& (StackNode.bBlendListPhaseSync != FALSE)) ? TRUE : FALSE;
			delete StackGraph;
			if (bStackParsed == FALSE)
			{
				return FALSE;
			}

			const EString BadStackJson(PE_TEXT(
				"{\"Animation\":\"SanityGraphAnimation\",\"Nodes\":["
				"{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"ClipA\"},"
				"{\"Name\":\"B\",\"Type\":\"Sequence\",\"Clip\":\"ClipB\"},"
				"{\"Name\":\"C\",\"Type\":\"Sequence\",\"Clip\":\"ClipC\"},"
				"{\"Name\":\"Stack\",\"Type\":\"BlendList\",\"Inputs\":[\"A\",\"B\",\"C\"],"
				"\"InputWeights\":[0.5,0.5]},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Stack\"]}],"
				"\"Output\":\"Output\"}"));
			EAnimGraph* BadStackGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(BadStackJson, Error);
			if (BadStackGraph)
			{
				delete BadStackGraph;
				return FALSE;
			}

			const EString CycleJson(PE_TEXT(
				"{\"Animation\":\"SanityGraphAnimation\",\"Nodes\":["
				"{\"Name\":\"A\",\"Type\":\"Layer\",\"Inputs\":[\"B\"],\"Clip\":\"ClipA\"},"
				"{\"Name\":\"B\",\"Type\":\"Layer\",\"Inputs\":[\"A\"],\"Clip\":\"ClipB\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"A\"]}],"
				"\"Output\":\"Output\"}"));
			EAnimGraph* CycleGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(CycleJson, Error);
			if (CycleGraph)
			{
				delete CycleGraph;
				return FALSE;
			}
			return (Error.Length() > 0u) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimGraphRuntime()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityGraphRuntimeSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityGraphRuntimeAnimation")));
			if ((!BuildBlendSpaceRig(Skeleton, Animation))
				|| (!AddTwoBoneClip(Animation, EString(PE_TEXT("ClipA")), 1.0f, 10.0f))
				|| (!AddTwoBoneClip(Animation, EString(PE_TEXT("ClipB")), 5.0f, 20.0f))
				|| (!AddTwoBoneClip(Animation, EString(PE_TEXT("ClipC")), 9.0f, 30.0f))
				|| (!AddTwoBoneClip(Animation, EString(PE_TEXT("ClipSource")), 5.0f, 20.0f))
				|| (!AddTwoBoneClip(Animation, EString(PE_TEXT("ClipReference")), 1.0f, 10.0f)))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}

			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityGraphRuntime\",\"Animation\":\"SanityGraphRuntimeAnimation\","
				"\"Parameters\":["
				"{\"Name\":\"BlendWeight\",\"Type\":\"float\",\"Default\":1.0},"
				"{\"Name\":\"LayerWeight\",\"Type\":\"float\",\"Default\":1.0},"
				"{\"Name\":\"AddWeight\",\"Type\":\"float\",\"Default\":0.5}],"
				"\"Nodes\":["
				"{\"Name\":\"SeqA\",\"Type\":\"Sequence\",\"Clip\":\"ClipA\",\"Loop\":\"Once\"},"
				"{\"Name\":\"SeqB\",\"Type\":\"Sequence\",\"Clip\":\"ClipB\",\"Loop\":\"Once\"},"
				"{\"Name\":\"Blend\",\"Type\":\"BlendList\",\"Inputs\":[\"SeqA\",\"SeqB\"],\"WeightParameter\":\"BlendWeight\"},"
				"{\"Name\":\"Layer\",\"Type\":\"Layer\",\"Inputs\":[\"Blend\"],\"Clip\":\"ClipC\",\"Mask\":[\"Child\"],\"WeightParameter\":\"LayerWeight\"},"
				"{\"Name\":\"Add\",\"Type\":\"Additive\",\"Inputs\":[\"Layer\"],\"Clip\":\"ClipSource\",\"Reference\":\"ClipReference\",\"Mask\":[\"Child\"],\"WeightParameter\":\"AddWeight\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Add\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(Json, Error);
			if (!Graph)
			{
				return FALSE;
			}

			FAnimParameterBlock Parameters;
			Parameters.Initialize(Graph->Parameters);
			FBoneContainer BoneContainer;
			BoneContainer.Initialize(&Skeleton);
			FAnimGraphRuntime Runtime;
			if (!Runtime.Build(Graph, &Skeleton, Binding, Parameters, Error, &BoneContainer))
			{
				delete Graph;
				return FALSE;
			}
			Runtime.Update(0.1f);
			const FAnimPose* Pose = Runtime.Evaluate(&BoneContainer);
			const BOOL32 bPose = (((Pose) && (Pose->bValid)
				&& (IsVectorNearlyEqual(Pose->LocalTransforms[0].Position, Vector3(5.0f, 0.0f, 0.0f), 1.0e-3f))
				&& (IsVectorNearlyEqual(Pose->LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 35.0f), 1.0e-3f))) ? TRUE : FALSE);
			Runtime.Clear();
			delete Graph;
			return bPose;
		}

		BOOL32 CheckAnimGraphStateMachineNode()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityGraphSMSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityGraphSMAnimation")));
			if (!BuildBlendSpaceRig(Skeleton, Animation))
			{
				return FALSE;
			}
			auto AddClip = [&Animation](const EString& InName, FLOAT InRootX) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(InRootX, 0.0f, 0.0f)));
				Clip.AnimationCurves.Add(RootCurve);
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddClip(EString(PE_TEXT("Idle")), 0.0f))
				|| (!AddClip(EString(PE_TEXT("Hit")), 10.0f)))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}

			const EString MachineJson(PE_TEXT(
				"{\"Name\":\"SanityGraphSM\",\"Skeleton\":\"SanityGraphSMSkeleton\","
				"\"Animation\":\"SanityGraphSMAnimation\","
				"\"Parameters\":[{\"Name\":\"Hit\",\"Type\":\"trigger\"}],"
				"\"States\":[{\"Name\":\"Idle\",\"Clip\":\"Idle\"},{\"Name\":\"Hit\",\"Clip\":\"Hit\"}],"
				"\"Transitions\":[{\"From\":\"Any\",\"To\":\"Hit\",\"Blend\":0.0,"
				"\"Conditions\":[{\"Param\":\"Hit\",\"Op\":\"trigger\"}]}],"
				"\"Entry\":\"Idle\"}"));
			EString Error;
			EAnimStateMachine* Machine = new EAnimStateMachine();
			if (!ParseStateMachineJson(*Machine, MachineJson, Error))
			{
				delete Machine;
				return FALSE;
			}

			const EString GraphJson(PE_TEXT(
				"{\"Name\":\"SanityGraphSMGraph\",\"Animation\":\"SanityGraphSMAnimation\","
				"\"Parameters\":[],\"Nodes\":["
				"{\"Name\":\"SM\",\"Type\":\"StateMachine\",\"StateMachine\":\"SanityGraphSM\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"SM\"]}],"
				"\"Output\":\"Output\"}"));
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(GraphJson, Error);
			if (!Graph)
			{
				delete Machine;
				return FALSE;
			}

			FAnimParameterBlock Parameters;
			FBoneContainer Container;
			Container.Initialize(&Skeleton);
			FAnimGraphRuntime Runtime;
			Runtime.SetStateMachineOverride(EString(PE_TEXT("SanityGraphSM")), Machine);
			if (!Runtime.Build(Graph, &Skeleton, Binding, Parameters, Error, &Container))
			{
				Runtime.Clear();
				delete Graph;
				delete Machine;
				return FALSE;
			}
			Runtime.Update(0.1f);
			const FAnimPose* IdlePose = Runtime.Evaluate(&Container);
			const BOOL32 bIdle = ((IdlePose) && (IdlePose->GetBoneNum() > 0)
				&& (IsVectorNearlyEqual(IdlePose->LocalTransforms[0].Position, Vector3(0.0f, 0.0f, 0.0f), 1.0e-3f))) ? TRUE : FALSE;
			Parameters.SetTrigger(EString(PE_TEXT("Hit")));
			Runtime.Update(0.1f);
			const FAnimPose* HitPose = Runtime.Evaluate(&Container);
			const BOOL32 bHit = ((HitPose) && (HitPose->GetBoneNum() > 0)
				&& (IsVectorNearlyEqual(HitPose->LocalTransforms[0].Position, Vector3(10.0f, 0.0f, 0.0f), 1.0e-3f))) ? TRUE : FALSE;
			TArray<const EAnimationClipPlayer*> NotifyPlayers;
			Runtime.GetNotifyPlayers(NotifyPlayers);
			const BOOL32 bNotifyPlayers = ((NotifyPlayers.Num() > 0) ? TRUE : FALSE);
			Runtime.Clear();
			delete Graph;
			delete Machine;
			return (bIdle && bHit && bNotifyPlayers) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimGraphSubGraphNode()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanitySubGraphSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanitySubGraphAnimation")));
			if (!BuildBlendSpaceRig(Skeleton, Animation))
			{
				return FALSE;
			}
			auto AddClip = [&Animation](const EString& InName, FLOAT InRootX) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(InRootX, 0.0f, 0.0f)));
				Clip.AnimationCurves.Add(RootCurve);
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddClip(EString(PE_TEXT("A")), 0.0f)) || (!AddClip(EString(PE_TEXT("B")), 10.0f)))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}

			const EString ChildJson(PE_TEXT(
				"{\"Name\":\"SanitySubGraphChild\",\"Animation\":\"SanitySubGraphAnimation\","
				"\"Parameters\":[{\"Name\":\"Weight\",\"Type\":\"float\",\"Default\":0.0}],"
				"\"Nodes\":["
				"{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"A\"},"
				"{\"Name\":\"B\",\"Type\":\"Sequence\",\"Clip\":\"B\"},"
				"{\"Name\":\"Blend\",\"Type\":\"BlendList\",\"Inputs\":[\"A\",\"B\"],\"WeightParameter\":\"Weight\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Blend\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* ChildGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(ChildJson, Error);
			if (!ChildGraph)
			{
				return FALSE;
			}

			const EString ParentJson(PE_TEXT(
				"{\"Name\":\"SanitySubGraphParent\",\"Animation\":\"SanitySubGraphAnimation\","
				"\"Parameters\":[{\"Name\":\"Speed\",\"Type\":\"float\",\"Default\":1.0}],"
				"\"Nodes\":["
				"{\"Name\":\"Sub\",\"Type\":\"SubGraph\",\"SubGraph\":\"SanitySubGraphChild\","
				"\"ParameterMap\":[{\"Child\":\"Weight\",\"Parent\":\"Speed\"}]},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Sub\"]}],"
				"\"Output\":\"Output\"}"));
			EAnimGraph* ParentGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(ParentJson, Error);
			if (!ParentGraph)
			{
				delete ChildGraph;
				return FALSE;
			}

			FAnimParameterBlock Parameters;
			TArray<FAnimParameterInit> ParameterInits;
			FAnimParameterInit Speed;
			Speed.Name = EString(PE_TEXT("Speed"));
			Speed.Type = EAnimParameterValueType::Float;
			Speed.DefaultFloat = 1.0f;
			ParameterInits.Add(Speed);
			Parameters.Initialize(ParameterInits);
			FBoneContainer Container;
			Container.Initialize(&Skeleton);
			FAnimGraphRuntime Runtime;
			Runtime.SetSubGraphOverride(EString(PE_TEXT("SanitySubGraphChild")), ChildGraph);
			if (!Runtime.Build(ParentGraph, &Skeleton, Binding, Parameters, Error, &Container))
			{
				Runtime.Clear();
				delete ParentGraph;
				delete ChildGraph;
				return FALSE;
			}
			Runtime.Update(0.1f);
			const FAnimPose* Pose = Runtime.Evaluate(&Container);
			const BOOL32 bPose = ((Pose) && (Pose->GetBoneNum() > 0)
				&& (IsVectorNearlyEqual(Pose->LocalTransforms[0].Position, Vector3(10.0f, 0.0f, 0.0f), 1.0e-3f))) ? TRUE : FALSE;
			Runtime.Clear();
			delete ParentGraph;
			delete ChildGraph;
			return bPose;
		}

		BOOL32 CheckAnimGraphSubGraphNested()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanitySubGraphNestedSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanitySubGraphNestedAnimation")));
			if (!BuildBlendSpaceRig(Skeleton, Animation))
			{
				return FALSE;
			}
			auto AddClip = [&Animation](const EString& InName, FLOAT InRootX) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(InRootX, 0.0f, 0.0f)));
				Clip.AnimationCurves.Add(RootCurve);
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddClip(EString(PE_TEXT("A")), 0.0f)) || (!AddClip(EString(PE_TEXT("B")), 10.0f)))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}

			const EString LeafJson(PE_TEXT(
				"{\"Name\":\"SanitySubGraphNestedLeaf\",\"Animation\":\"SanitySubGraphNestedAnimation\","
				"\"Parameters\":[{\"Name\":\"Weight\",\"Type\":\"float\",\"Default\":0.0}],"
				"\"Nodes\":["
				"{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"A\"},"
				"{\"Name\":\"B\",\"Type\":\"Sequence\",\"Clip\":\"B\"},"
				"{\"Name\":\"Blend\",\"Type\":\"BlendList\",\"Inputs\":[\"A\",\"B\"],\"WeightParameter\":\"Weight\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Blend\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* LeafGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(LeafJson, Error);
			if (!LeafGraph)
			{
				return FALSE;
			}
			const EString MidJson(PE_TEXT(
				"{\"Name\":\"SanitySubGraphNestedMid\",\"Animation\":\"SanitySubGraphNestedAnimation\","
				"\"Parameters\":[{\"Name\":\"Blend\",\"Type\":\"float\",\"Default\":0.0}],"
				"\"Nodes\":["
				"{\"Name\":\"Leaf\",\"Type\":\"SubGraph\",\"SubGraph\":\"SanitySubGraphNestedLeaf\","
				"\"ParameterMap\":[{\"Child\":\"Weight\",\"Parent\":\"Blend\"}]},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Leaf\"]}],"
				"\"Output\":\"Output\"}"));
			EAnimGraph* MidGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(MidJson, Error);
			if (!MidGraph)
			{
				delete LeafGraph;
				return FALSE;
			}
			const EString RootJson(PE_TEXT(
				"{\"Name\":\"SanitySubGraphNestedRoot\",\"Animation\":\"SanitySubGraphNestedAnimation\","
				"\"Parameters\":[{\"Name\":\"Speed\",\"Type\":\"float\",\"Default\":1.0}],"
				"\"Nodes\":["
				"{\"Name\":\"Mid\",\"Type\":\"SubGraph\",\"SubGraph\":\"SanitySubGraphNestedMid\","
				"\"ParameterMap\":[{\"Child\":\"Blend\",\"Parent\":\"Speed\"}]},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Mid\"]}],"
				"\"Output\":\"Output\"}"));
			EAnimGraph* RootGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(RootJson, Error);
			if (!RootGraph)
			{
				delete MidGraph;
				delete LeafGraph;
				return FALSE;
			}

			FAnimParameterBlock Parameters;
			TArray<FAnimParameterInit> ParameterInits;
			FAnimParameterInit Speed;
			Speed.Name = EString(PE_TEXT("Speed"));
			Speed.Type = EAnimParameterValueType::Float;
			Speed.DefaultFloat = 1.0f;
			ParameterInits.Add(Speed);
			Parameters.Initialize(ParameterInits);
			FBoneContainer Container;
			Container.Initialize(&Skeleton);
			FAnimGraphRuntime Runtime;
			Runtime.SetSubGraphOverride(EString(PE_TEXT("SanitySubGraphNestedMid")), MidGraph);
			Runtime.SetSubGraphOverride(EString(PE_TEXT("SanitySubGraphNestedLeaf")), LeafGraph);
			const BOOL32 bBuilt = Runtime.Build(RootGraph, &Skeleton, Binding, Parameters, Error, &Container);
			BOOL32 bFar = FALSE;
			BOOL32 bNear = FALSE;
			if (bBuilt)
			{
				Runtime.Update(0.1f);
				const FAnimPose* FarPose = Runtime.Evaluate(&Container);
				bFar = ((FarPose) && (FarPose->GetBoneNum() > 0)
					&& (IsVectorNearlyEqual(FarPose->LocalTransforms[0].Position, Vector3(10.0f, 0.0f, 0.0f), 1.0e-3f))) ? TRUE : FALSE;
				Parameters.SetFloat(EString(PE_TEXT("Speed")), 0.0f);
				Runtime.Update(0.1f);
				const FAnimPose* NearPose = Runtime.Evaluate(&Container);
				bNear = ((NearPose) && (NearPose->GetBoneNum() > 0)
					&& (IsVectorNearlyEqual(NearPose->LocalTransforms[0].Position, Vector3(0.0f, 0.0f, 0.0f), 1.0e-3f))) ? TRUE : FALSE;
				Runtime.Clear();
			}
			delete RootGraph;
			delete MidGraph;
			delete LeafGraph;
			return (bBuilt && bFar && bNear) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimGraphSubGraphCycle()
		{
			const EString AJson(PE_TEXT(
				"{\"Name\":\"SanitySubGraphCycleA\",\"Animation\":\"SanitySubGraphCycleAnimation\","
				"\"Parameters\":[],\"Nodes\":["
				"{\"Name\":\"Sub\",\"Type\":\"SubGraph\",\"SubGraph\":\"SanitySubGraphCycleB\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Sub\"]}],"
				"\"Output\":\"Output\"}"));
			const EString BJson(PE_TEXT(
				"{\"Name\":\"SanitySubGraphCycleB\",\"Animation\":\"SanitySubGraphCycleAnimation\","
				"\"Parameters\":[],\"Nodes\":["
				"{\"Name\":\"Sub\",\"Type\":\"SubGraph\",\"SubGraph\":\"SanitySubGraphCycleA\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Sub\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* GraphA = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(AJson, Error);
			EAnimGraph* GraphB = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(BJson, Error);
			if ((!GraphA) || (!GraphB))
			{
				delete GraphA;
				delete GraphB;
				return FALSE;
			}

			ESkeleton Skeleton(EString(PE_TEXT("SanitySubGraphCycleSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanitySubGraphCycleAnimation")));
			if (!BuildBlendSpaceRig(Skeleton, Animation))
			{
				delete GraphA;
				delete GraphB;
				return FALSE;
			}
			ESkeletonAnimationClip Clip(EString(PE_TEXT("A")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
			RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 0.0f)));
			Clip.AnimationCurves.Add(RootCurve);
			if (!Animation.AddAnimationClip(Clip))
			{
				delete GraphA;
				delete GraphB;
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				delete GraphA;
				delete GraphB;
				return FALSE;
			}

			FAnimParameterBlock Parameters;
			FBoneContainer Container;
			Container.Initialize(&Skeleton);
			FAnimGraphRuntime Runtime;
			Runtime.SetSubGraphOverride(EString(PE_TEXT("SanitySubGraphCycleA")), GraphA);
			Runtime.SetSubGraphOverride(EString(PE_TEXT("SanitySubGraphCycleB")), GraphB);
			EString BuildError;
			const BOOL32 bRejected = ((!Runtime.Build(GraphA, &Skeleton, Binding, Parameters, BuildError, &Container))
				&& (BuildError.Length() > 0u)) ? TRUE : FALSE;
			Runtime.Clear();
			delete GraphA;
			delete GraphB;
			return bRejected;
		}

		BOOL32 CheckAnimGraphSubGraphMissingParameter()
		{
			const EString ChildJson(PE_TEXT(
				"{\"Name\":\"SanitySubGraphMissingChild\",\"Animation\":\"SanitySubGraphMissingAnimation\","
				"\"Parameters\":[{\"Name\":\"Weight\",\"Type\":\"float\",\"Default\":0.0}],"
				"\"Nodes\":[{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"A\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"A\"]}],"
				"\"Output\":\"Output\"}"));
			const EString ParentJson(PE_TEXT(
				"{\"Name\":\"SanitySubGraphMissingParent\",\"Animation\":\"SanitySubGraphMissingAnimation\","
				"\"Parameters\":[],\"Nodes\":["
				"{\"Name\":\"Sub\",\"Type\":\"SubGraph\",\"SubGraph\":\"SanitySubGraphMissingChild\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Sub\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* ChildGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(ChildJson, Error);
			EAnimGraph* ParentGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(ParentJson, Error);
			if ((!ChildGraph) || (!ParentGraph))
			{
				delete ChildGraph;
				delete ParentGraph;
				return FALSE;
			}

			ESkeleton Skeleton(EString(PE_TEXT("SanitySubGraphMissingSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanitySubGraphMissingAnimation")));
			if (!BuildBlendSpaceRig(Skeleton, Animation))
			{
				delete ChildGraph;
				delete ParentGraph;
				return FALSE;
			}
			ESkeletonAnimationClip Clip(EString(PE_TEXT("A")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
			RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 0.0f)));
			Clip.AnimationCurves.Add(RootCurve);
			if (!Animation.AddAnimationClip(Clip))
			{
				delete ChildGraph;
				delete ParentGraph;
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				delete ChildGraph;
				delete ParentGraph;
				return FALSE;
			}

			FAnimParameterBlock Parameters;
			FBoneContainer Container;
			Container.Initialize(&Skeleton);
			FAnimGraphRuntime Runtime;
			Runtime.SetSubGraphOverride(EString(PE_TEXT("SanitySubGraphMissingChild")), ChildGraph);
			EString BuildError;
			const BOOL32 bRejected = ((!Runtime.Build(ParentGraph, &Skeleton, Binding, Parameters, BuildError, &Container))
				&& (BuildError.Length() > 0u)) ? TRUE : FALSE;
			Runtime.Clear();
			delete ChildGraph;
			delete ParentGraph;
			return bRejected;
		}

		BOOL32 CheckAnimGraphSubGraphCurve()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanitySubGraphCurveSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanitySubGraphCurveAnimation")));
			if (!BuildBlendSpaceRig(Skeleton, Animation))
			{
				return FALSE;
			}
			ESkeletonAnimationClip Clip(EString(PE_TEXT("CurveClip")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
			RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(5.0f, 0.0f, 0.0f)));
			Clip.AnimationCurves.Add(RootCurve);
			EFloatAnimationCurve WeightCurve(EString(PE_TEXT("RootX")));
			WeightCurve.Keys.Add(EFloatAnimationCurve::TKey(0.0f, 0.75f));
			WeightCurve.Keys.Add(EFloatAnimationCurve::TKey(30.0f, 0.75f));
			Clip.FloatCurves.Add(WeightCurve);
			if (!Animation.AddAnimationClip(Clip))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}

			const EString ChildJson(PE_TEXT(
				"{\"Name\":\"SanitySubGraphCurveChild\",\"Animation\":\"SanitySubGraphCurveAnimation\","
				"\"Parameters\":[{\"Name\":\"Weight\",\"Type\":\"float\",\"Default\":0.0}],"
				"\"CurveBindings\":[{\"Parameter\":\"Weight\",\"Curve\":\"RootX\"}],"
				"\"Nodes\":[{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"CurveClip\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"A\"]}],"
				"\"Output\":\"Output\"}"));
			const EString ParentJson(PE_TEXT(
				"{\"Name\":\"SanitySubGraphCurveParent\",\"Animation\":\"SanitySubGraphCurveAnimation\","
				"\"Parameters\":[{\"Name\":\"Speed\",\"Type\":\"float\",\"Default\":0.0}],"
				"\"Nodes\":["
				"{\"Name\":\"Sub\",\"Type\":\"SubGraph\",\"SubGraph\":\"SanitySubGraphCurveChild\","
				"\"ParameterMap\":[{\"Child\":\"Weight\",\"Parent\":\"Speed\"}]},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Sub\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* ChildGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(ChildJson, Error);
			EAnimGraph* ParentGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(ParentJson, Error);
			if ((!ChildGraph) || (!ParentGraph))
			{
				delete ChildGraph;
				delete ParentGraph;
				return FALSE;
			}

			FAnimParameterBlock Parameters;
			TArray<FAnimParameterInit> ParameterInits;
			FAnimParameterInit Speed;
			Speed.Name = EString(PE_TEXT("Speed"));
			Speed.Type = EAnimParameterValueType::Float;
			ParameterInits.Add(Speed);
			Parameters.Initialize(ParameterInits);
			FBoneContainer Container;
			Container.Initialize(&Skeleton);
			FAnimGraphRuntime Runtime;
			Runtime.SetSubGraphOverride(EString(PE_TEXT("SanitySubGraphCurveChild")), ChildGraph);
			const BOOL32 bBuilt = Runtime.Build(ParentGraph, &Skeleton, Binding, Parameters, Error, &Container);
			BOOL32 bCurve = FALSE;
			if (bBuilt)
			{
				Runtime.Update(0.1f);
				(void)Runtime.Evaluate(&Container);
				const INT32 SpeedIndex = Parameters.FindIndex(EString(PE_TEXT("Speed")));
				bCurve = ((SpeedIndex >= 0)
					&& (EMath::Abs(Parameters.GetFloat(SpeedIndex) - 0.75f) < 1.0e-3f)) ? TRUE : FALSE;
				Runtime.Clear();
			}
			delete ChildGraph;
			delete ParentGraph;
			return bCurve;
		}

		BOOL32 CheckAnimGraphSubGraphStateMachine()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanitySubGraphSMSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanitySubGraphSMAnimation")));
			if (!BuildBlendSpaceRig(Skeleton, Animation))
			{
				return FALSE;
			}
			auto AddClip = [&Animation](const EString& InName, FLOAT InRootX) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(InRootX, 0.0f, 0.0f)));
				Clip.AnimationCurves.Add(RootCurve);
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddClip(EString(PE_TEXT("Idle")), 0.0f)) || (!AddClip(EString(PE_TEXT("Hit")), 10.0f)))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}

			const EString MachineJson(PE_TEXT(
				"{\"Name\":\"SanitySubGraphSM\",\"Skeleton\":\"SanitySubGraphSMSkeleton\","
				"\"Animation\":\"SanitySubGraphSMAnimation\","
				"\"Parameters\":[{\"Name\":\"Hit\",\"Type\":\"trigger\"}],"
				"\"States\":[{\"Name\":\"Idle\",\"Clip\":\"Idle\"},{\"Name\":\"Hit\",\"Clip\":\"Hit\"}],"
				"\"Transitions\":[{\"From\":\"Any\",\"To\":\"Hit\",\"Blend\":0.0,"
				"\"Conditions\":[{\"Param\":\"Hit\",\"Op\":\"trigger\"}]}],"
				"\"Entry\":\"Idle\"}"));
			EString Error;
			EAnimStateMachine* Machine = new EAnimStateMachine();
			if (!ParseStateMachineJson(*Machine, MachineJson, Error))
			{
				delete Machine;
				return FALSE;
			}

			const EString ChildJson(PE_TEXT(
				"{\"Name\":\"SanitySubGraphSMChild\",\"Animation\":\"SanitySubGraphSMAnimation\","
				"\"Parameters\":[{\"Name\":\"Hit\",\"Type\":\"trigger\"}],"
				"\"Nodes\":[{\"Name\":\"SM\",\"Type\":\"StateMachine\",\"StateMachine\":\"SanitySubGraphSM\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"SM\"]}],"
				"\"Output\":\"Output\"}"));
			const EString ParentJson(PE_TEXT(
				"{\"Name\":\"SanitySubGraphSMParent\",\"Animation\":\"SanitySubGraphSMAnimation\","
				"\"Parameters\":[{\"Name\":\"Trigger\",\"Type\":\"trigger\"}],"
				"\"Nodes\":["
				"{\"Name\":\"Sub\",\"Type\":\"SubGraph\",\"SubGraph\":\"SanitySubGraphSMChild\","
				"\"ParameterMap\":[{\"Child\":\"Hit\",\"Parent\":\"Trigger\"}]},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Sub\"]}],"
				"\"Output\":\"Output\"}"));
			EAnimGraph* ChildGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(ChildJson, Error);
			EAnimGraph* ParentGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(ParentJson, Error);
			if ((!ChildGraph) || (!ParentGraph))
			{
				delete ChildGraph;
				delete ParentGraph;
				delete Machine;
				return FALSE;
			}

			FAnimParameterBlock Parameters;
			TArray<FAnimParameterInit> ParameterInits;
			FAnimParameterInit Trigger;
			Trigger.Name = EString(PE_TEXT("Trigger"));
			Trigger.Type = EAnimParameterValueType::Trigger;
			ParameterInits.Add(Trigger);
			Parameters.Initialize(ParameterInits);
			FBoneContainer Container;
			Container.Initialize(&Skeleton);
			FAnimGraphRuntime Runtime;
			Runtime.SetStateMachineOverride(EString(PE_TEXT("SanitySubGraphSM")), Machine);
			Runtime.SetSubGraphOverride(EString(PE_TEXT("SanitySubGraphSMChild")), ChildGraph);
			const BOOL32 bBuilt = Runtime.Build(ParentGraph, &Skeleton, Binding, Parameters, Error, &Container);
			BOOL32 bIdle = FALSE;
			BOOL32 bHit = FALSE;
			if (bBuilt)
			{
				Runtime.Update(0.1f);
				const FAnimPose* IdlePose = Runtime.Evaluate(&Container);
				bIdle = ((IdlePose) && (IdlePose->GetBoneNum() > 0)
					&& (IsVectorNearlyEqual(IdlePose->LocalTransforms[0].Position, Vector3(0.0f, 0.0f, 0.0f), 1.0e-3f))) ? TRUE : FALSE;
				Parameters.SetTrigger(EString(PE_TEXT("Trigger")));
				Runtime.Update(0.1f);
				const FAnimPose* HitPose = Runtime.Evaluate(&Container);
				bHit = ((HitPose) && (HitPose->GetBoneNum() > 0)
					&& (IsVectorNearlyEqual(HitPose->LocalTransforms[0].Position, Vector3(10.0f, 0.0f, 0.0f), 1.0e-3f))) ? TRUE : FALSE;
				Runtime.Clear();
			}
			delete ChildGraph;
			delete ParentGraph;
			delete Machine;
			return (bBuilt && bIdle && bHit) ? TRUE : FALSE;
		}

		BOOL32 CheckStateMachineGraphStateParameterMap()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanitySGParamSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanitySGParamAnimation")));
			if (!BuildBlendSpaceRig(Skeleton, Animation))
			{
				return FALSE;
			}
			auto AddClip = [&Animation](const EString& InName, FLOAT InRootX) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(InRootX, 0.0f, 0.0f)));
				Clip.AnimationCurves.Add(RootCurve);
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddClip(EString(PE_TEXT("Idle")), 0.0f))
				|| (!AddClip(EString(PE_TEXT("A")), 0.0f))
				|| (!AddClip(EString(PE_TEXT("B")), 10.0f)))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}

			const EString GraphJson(PE_TEXT(
				"{\"Name\":\"SanitySGStateGraph\",\"Animation\":\"SanitySGParamAnimation\","
				"\"Parameters\":[{\"Name\":\"Speed\",\"Type\":\"float\",\"Default\":1.0}],"
				"\"Nodes\":["
				"{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"A\"},"
				"{\"Name\":\"B\",\"Type\":\"Sequence\",\"Clip\":\"B\"},"
				"{\"Name\":\"Blend\",\"Type\":\"BlendList\",\"Inputs\":[\"A\",\"B\"],\"WeightParameter\":\"Speed\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Blend\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(GraphJson, Error);
			if (!Graph)
			{
				return FALSE;
			}

			EAnimStateMachine Machine;
			Machine.Name = EString(PE_TEXT("SanitySGParamMachine"));
			EAnimStateMachineParameter TriggerParameter;
			TriggerParameter.Name = EString(PE_TEXT("Enter"));
			TriggerParameter.Type = EAnimStateMachineParameterType::ANIM_PARAM_TRIGGER;
			Machine.Parameters.Add(TriggerParameter);
			EAnimStateMachineState IdleState;
			IdleState.Name = EString(PE_TEXT("Idle"));
			IdleState.ClipName = EString(PE_TEXT("Idle"));
			Machine.States.Add(IdleState);
			EAnimStateMachineState GraphState;
			GraphState.Name = EString(PE_TEXT("Graph"));
			GraphState.AnimGraphName = EString(PE_TEXT("SanitySGStateGraph"));
			GraphState.ClipName = EString(PE_TEXT("Idle"));
			Machine.States.Add(GraphState);
			EAnimStateMachineTransition ToGraph;
			ToGraph.FromStateIndex = -1;
			ToGraph.ToStateIndex = 1;
			ToGraph.Priority = 10;
			ToGraph.BlendSeconds = 0.0f;
			EAnimStateMachineCondition TriggerCondition;
			TriggerCondition.ParameterIndex = 0;
			TriggerCondition.Compare = EAnimStateMachineCompareType::ANIM_COMPARE_TRIGGER;
			ToGraph.Conditions.Add(TriggerCondition);
			Machine.Transitions.Add(ToGraph);
			Machine.EntryStateIndex = 0;
			if ((!Machine.RebuildMappings()) || (!Machine.IsValid()))
			{
				delete Graph;
				return FALSE;
			}

			FAnimParameterBlock Parameters;
			TArray<FAnimParameterInit> ParameterInits;
			FAnimParameterInit MoveSpeed;
			MoveSpeed.Name = EString(PE_TEXT("MoveSpeed"));
			MoveSpeed.Type = EAnimParameterValueType::Float;
			MoveSpeed.DefaultFloat = 1.0f;
			ParameterInits.Add(MoveSpeed);
			FAnimParameterInit Go;
			Go.Name = EString(PE_TEXT("Go"));
			Go.Type = EAnimParameterValueType::Trigger;
			ParameterInits.Add(Go);
			Parameters.Initialize(ParameterInits);

			TMap<EString, EString> NameMap;
			NameMap.Add(EString(PE_TEXT("Enter")), EString(PE_TEXT("Go")));
			NameMap.Add(EString(PE_TEXT("Speed")), EString(PE_TEXT("MoveSpeed")));

			FAnimNode_StateMachine Node;
			Node.SetContext(&Skeleton, &Binding, &Animation, nullptr);
			Node.SetGraphOverride(EString(PE_TEXT("SanitySGStateGraph")), Graph);
			const BOOL32 bBound = Node.SetMachine(&Machine, Parameters, FALSE, &NameMap);
			FAnimEvaluateContext EvaluateContext;
			EvaluateContext.Skeleton = &Skeleton;
			EvaluateContext.Binding = &Binding;
			FAnimPose IdlePose;
			FAnimPose GraphPose;
			BOOL32 bIdle = FALSE;
			BOOL32 bGraph = FALSE;
			if (bBound)
			{
				Node.Update(0.1f);
				Node.Evaluate(EvaluateContext, IdlePose);
				bIdle = ((IdlePose.LocalTransforms.Num() > 0)
					&& (IsVectorNearlyEqual(IdlePose.LocalTransforms[0].Position, Vector3(0.0f, 0.0f, 0.0f), 1.0e-3f))) ? TRUE : FALSE;
				Parameters.SetTrigger(EString(PE_TEXT("Go")));
				Node.Update(0.1f);
				Node.Evaluate(EvaluateContext, GraphPose);
				bGraph = ((GraphPose.LocalTransforms.Num() > 0)
					&& (IsVectorNearlyEqual(GraphPose.LocalTransforms[0].Position, Vector3(10.0f, 0.0f, 0.0f), 1.0e-3f))) ? TRUE : FALSE;
			}
			delete Graph;
			return (bBound && bIdle && bGraph) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimGraphInlineStateMachine()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityInlineSMSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityInlineSMAnimation")));
			if (!BuildBlendSpaceRig(Skeleton, Animation))
			{
				return FALSE;
			}
			auto AddClip = [&Animation](const EString& InName, FLOAT InRootX) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(InRootX, 0.0f, 0.0f)));
				Clip.AnimationCurves.Add(RootCurve);
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddClip(EString(PE_TEXT("Idle")), 0.0f)) || (!AddClip(EString(PE_TEXT("Hit")), 10.0f)))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}

			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityInlineSMGraph\",\"Animation\":\"SanityInlineSMAnimation\","
				"\"Parameters\":[],"
				"\"StateMachines\":[{\"Name\":\"InlineSM\","
				"\"Parameters\":[{\"Name\":\"Hit\",\"Type\":\"trigger\"}],"
				"\"States\":[{\"Name\":\"Idle\",\"Clip\":\"Idle\"},{\"Name\":\"Hit\",\"Clip\":\"Hit\"}],"
				"\"Transitions\":[{\"From\":\"Any\",\"To\":\"Hit\",\"Blend\":0.0,"
				"\"Conditions\":[{\"Param\":\"Hit\",\"Op\":\"trigger\"}]}],\"Entry\":\"Idle\"}],"
				"\"Nodes\":[{\"Name\":\"SM\",\"Type\":\"StateMachine\",\"StateMachine\":\"InlineSM\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"SM\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(Json, Error);
			if (!Graph)
			{
				return FALSE;
			}

			FAnimParameterBlock Parameters;
			Parameters.Initialize(Graph->Parameters);
			FBoneContainer Container;
			Container.Initialize(&Skeleton);
			FAnimGraphRuntime Runtime;
			const BOOL32 bBuilt = Runtime.Build(Graph, &Skeleton, Binding, Parameters, Error, &Container);
			BOOL32 bIdle = FALSE;
			BOOL32 bHit = FALSE;
			if (bBuilt)
			{
				Runtime.Update(0.1f);
				const FAnimPose* IdlePose = Runtime.Evaluate(&Container);
				bIdle = ((IdlePose) && (IdlePose->GetBoneNum() > 0)
					&& (IsVectorNearlyEqual(IdlePose->LocalTransforms[0].Position, Vector3(0.0f, 0.0f, 0.0f), 1.0e-3f))) ? TRUE : FALSE;
				Parameters.SetTrigger(EString(PE_TEXT("Hit")));
				Runtime.Update(0.1f);
				const FAnimPose* HitPose = Runtime.Evaluate(&Container);
				bHit = ((HitPose) && (HitPose->GetBoneNum() > 0)
					&& (IsVectorNearlyEqual(HitPose->LocalTransforms[0].Position, Vector3(10.0f, 0.0f, 0.0f), 1.0e-3f))) ? TRUE : FALSE;
				Runtime.Clear();
			}
			delete Graph;
			return (bBuilt && bIdle && bHit) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimGraphInlineStateGraph()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityInlineStateGraphSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityInlineStateGraphAnimation")));
			if (!BuildBlendSpaceRig(Skeleton, Animation))
			{
				return FALSE;
			}
			auto AddClip = [&Animation](const EString& InName, FLOAT InRootX) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(InRootX, 0.0f, 0.0f)));
				Clip.AnimationCurves.Add(RootCurve);
				return Animation.AddAnimationClip(Clip);
			};
			if ((!AddClip(EString(PE_TEXT("Idle")), 0.0f)) || (!AddClip(EString(PE_TEXT("A")), 0.0f))
				|| (!AddClip(EString(PE_TEXT("B")), 10.0f)))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}

			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityInlineStateGraphRoot\",\"Animation\":\"SanityInlineStateGraphAnimation\","
				"\"Parameters\":[{\"Name\":\"Speed\",\"Type\":\"float\",\"Default\":1.0},"
				"{\"Name\":\"Go\",\"Type\":\"trigger\"}],"
				"\"SubGraphs\":[{\"Name\":\"Locomotion\",\"Parameters\":[{\"Name\":\"Speed\",\"Type\":\"float\",\"Default\":1.0}],"
				"\"Nodes\":[{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"A\"},"
				"{\"Name\":\"B\",\"Type\":\"Sequence\",\"Clip\":\"B\"},"
				"{\"Name\":\"Blend\",\"Type\":\"BlendList\",\"Inputs\":[\"A\",\"B\"],\"WeightParameter\":\"Speed\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Blend\"]}],\"Output\":\"Output\"}],"
				"\"StateMachines\":[{\"Name\":\"InlineSM\",\"Parameters\":[{\"Name\":\"Go\",\"Type\":\"trigger\"}],"
				"\"States\":[{\"Name\":\"Idle\",\"Clip\":\"Idle\"},{\"Name\":\"Move\",\"Graph\":\"Locomotion\",\"Clip\":\"Idle\"}],"
				"\"Transitions\":[{\"From\":\"Any\",\"To\":\"Move\",\"Blend\":0.0,"
				"\"Conditions\":[{\"Param\":\"Go\",\"Op\":\"trigger\"}]}],\"Entry\":\"Idle\"}],"
				"\"Nodes\":[{\"Name\":\"SM\",\"Type\":\"StateMachine\",\"StateMachine\":\"InlineSM\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"SM\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(Json, Error);
			if (!Graph)
			{
				return FALSE;
			}

			FAnimParameterBlock Parameters;
			Parameters.Initialize(Graph->Parameters);
			FBoneContainer Container;
			Container.Initialize(&Skeleton);
			FAnimGraphRuntime Runtime;
			const BOOL32 bBuilt = Runtime.Build(Graph, &Skeleton, Binding, Parameters, Error, &Container);
			BOOL32 bIdle = FALSE;
			BOOL32 bGraph = FALSE;
			if (bBuilt)
			{
				Runtime.Update(0.1f);
				const FAnimPose* IdlePose = Runtime.Evaluate(&Container);
				bIdle = ((IdlePose) && (IdlePose->GetBoneNum() > 0)
					&& (IsVectorNearlyEqual(IdlePose->LocalTransforms[0].Position, Vector3(0.0f, 0.0f, 0.0f), 1.0e-3f))) ? TRUE : FALSE;
				Parameters.SetTrigger(EString(PE_TEXT("Go")));
				Runtime.Update(0.1f);
				const FAnimPose* GraphPose = Runtime.Evaluate(&Container);
				bGraph = ((GraphPose) && (GraphPose->GetBoneNum() > 0)
					&& (IsVectorNearlyEqual(GraphPose->LocalTransforms[0].Position, Vector3(10.0f, 0.0f, 0.0f), 1.0e-3f))) ? TRUE : FALSE;
				Runtime.Clear();
			}
			delete Graph;
			return (bBuilt && bIdle && bGraph) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimGraphVectorEnumParameters()
		{
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityVectorEnum\",\"Parameters\":["
				"{\"Name\":\"Target\",\"Type\":\"vector\",\"Default\":[1.0,2.0,3.0]},"
				"{\"Name\":\"Mode\",\"Type\":\"enum\",\"Default\":2}],"
				"\"Nodes\":[{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"A\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"A\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(Json, Error);
			if (!Graph)
			{
				return FALSE;
			}
			const INT32 TargetIndex = Graph->FindParameter(EString(PE_TEXT("Target")));
			const INT32 ModeIndex = Graph->FindParameter(EString(PE_TEXT("Mode")));
			const BOOL32 bTypes = ((TargetIndex >= 0) && (ModeIndex >= 0)
				&& (Graph->Parameters[TargetIndex].Type == EAnimParameterValueType::Vector)
				&& (Graph->Parameters[ModeIndex].Type == EAnimParameterValueType::Enum)) ? TRUE : FALSE;
			FAnimParameterBlock Parameters;
			Parameters.Initialize(Graph->Parameters);
			const BOOL32 bDefaults = ((IsVectorNearlyEqual(Parameters.GetVector(TargetIndex)
					, Vector3(1.0f, 2.0f, 3.0f), 1.0e-4f)) && (Parameters.GetEnum(ModeIndex) == 2)) ? TRUE : FALSE;
			const BOOL32 bSet = ((Parameters.SetVector(TargetIndex, Vector3(4.0f, 5.0f, 6.0f)))
				&& (Parameters.SetEnum(ModeIndex, 7))
				&& (IsVectorNearlyEqual(Parameters.GetVector(TargetIndex), Vector3(4.0f, 5.0f, 6.0f), 1.0e-4f))
				&& (Parameters.GetEnum(ModeIndex) == 7)) ? TRUE : FALSE;
			delete Graph;
			return (bTypes && bDefaults && bSet) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimGraphMultiTwoBoneIK()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityMultiIKSkeleton")));
			if (!BuildThreeBoneChain(Skeleton))
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityMultiIKAnimation")));
			ESkeletonAnimationClip Clip(EString(PE_TEXT("IKClip")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve UpperCurve(EString(PE_TEXT("Upper")));
			UpperCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
			Clip.AnimationCurves.Add(UpperCurve);
			if (!Animation.AddAnimationClip(Clip))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityMultiIK\",\"Animation\":\"SanityMultiIKAnimation\","
				"\"Parameters\":["
				"{\"Name\":\"TargetA\",\"Type\":\"vector\",\"Default\":[2.0,0.0,14.0]},"
				"{\"Name\":\"PoleA\",\"Type\":\"vector\",\"Default\":[0.0,1.0,0.0]},"
				"{\"Name\":\"TargetB\",\"Type\":\"vector\",\"Default\":[5.0,0.0,15.0]},"
				"{\"Name\":\"PoleB\",\"Type\":\"vector\",\"Default\":[0.0,1.0,0.0]}],"
				"\"Nodes\":[{\"Name\":\"Base\",\"Type\":\"Sequence\",\"Clip\":\"IKClip\"},"
				"{\"Name\":\"IKA\",\"Type\":\"TwoBoneIK\",\"Bone\":\"End\","
				"\"TargetParameter\":\"TargetA\",\"PoleParameter\":\"PoleA\",\"Inputs\":[\"Base\"]},"
				"{\"Name\":\"IKB\",\"Type\":\"TwoBoneIK\",\"Bone\":\"End\","
				"\"TargetParameter\":\"TargetB\",\"PoleParameter\":\"PoleB\",\"Inputs\":[\"IKA\"]},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"IKB\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(Json, Error);
			if (!Graph)
			{
				return FALSE;
			}
			FAnimParameterBlock Parameters;
			Parameters.Initialize(Graph->Parameters);
			FBoneContainer Container;
			Container.Initialize(&Skeleton);
			FAnimGraphRuntime Runtime;
			const BOOL32 bBuilt = Runtime.Build(Graph, &Skeleton, Binding, Parameters, Error, &Container);
			BOOL32 bPose = FALSE;
			if (bBuilt)
			{
				Runtime.Update(0.1f);
				const FAnimPose* Pose = Runtime.Evaluate(&Container);
				if ((Pose) && (Pose->GetBoneNum() >= 3))
				{
					ESkeletonBoneMemoryPool Pool(&Skeleton);
					Pool.GenerateFromSkeleton(&Skeleton);
					TArray<EBoneTransform>& PoolPose = Pool.GetBoneRelativeTransforms();
					for (INT32 BoneIndex = 0; (BoneIndex < Pose->LocalTransforms.Num()) && (BoneIndex < PoolPose.Num()); BoneIndex++)
					{
						PoolPose[BoneIndex] = Pose->LocalTransforms[BoneIndex];
					}
					Pool.RecursionToRootTransforms();
					bPose = IsVectorNearlyEqual(GetPoolBonePosition(Pool, 2), Vector3(5.0f, 0.0f, 15.0f), 1.0e-2f);
				}
				Runtime.Clear();
			}
			delete Graph;
			return (bBuilt && bPose) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimGraphAsyncCompile()
		{
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityAsyncCompile\",\"Parameters\":[{\"Name\":\"Weight\",\"Type\":\"float\",\"Default\":0.0}],"
				"\"CurveBindings\":[{\"Parameter\":\"Weight\",\"Curve\":\"Curve\",\"Scale\":1.0,\"Offset\":0.0}],"
				"\"SubGraphs\":[{\"Name\":\"Inline\",\"Parameters\":[],\"Nodes\":["
				"{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"A\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"A\"]}],\"Output\":\"Output\"}],"
				"\"StateMachines\":[{\"Name\":\"Machine\",\"Parameters\":[],\"States\":["
				"{\"Name\":\"Idle\",\"Clip\":\"A\"}],\"Transitions\":[],\"Entry\":\"Idle\"}],"
				"\"Nodes\":[{\"Name\":\"Sub\",\"Type\":\"SubGraph\",\"SubGraph\":\"Inline\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Sub\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(Json, Error, TRUE);
			if (!Graph)
			{
				return FALSE;
			}
			EAnimGraphCompileService::Get().Initialize();
			EAnimGraphCompileService::Get().Request(Graph);
			EAnimGraphCompileService::Get().Flush();
			TSharedPtr<const FAnimGraphCompilePlan> Plan;
			const BOOL32 bReady = ((EAnimGraphCompileService::Get().TryGetPlan(Graph, Plan)) && (Plan))
				? TRUE : FALSE;
			const BOOL32 bValid = ((bReady) && (Plan->bValid != FALSE) && (Plan->Nodes.Num() == 3)
				&& (Plan->Scopes.Num() == 2) && (Plan->CurveBindings.Num() == 1)
				&& (Plan->ExternalSubGraphs.Num() == 0)) ? TRUE : FALSE;
			EAnimGraphCompileService::Get().Forget(Graph);
			delete Graph;
			return bValid;
		}

		BOOL32 CheckAnimGraphDependencyDiagnostics()
		{
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityDependencyIssues\",\"Animation\":\"MissingAnimAsset\",\"Parameters\":[],"
				"\"StateMachines\":[{\"Name\":\"Machine\",\"Parameters\":[],\"States\":["
				"{\"Name\":\"Idle\",\"Clip\":\"A\",\"Graph\":\"MissingStateGraph\"}],"
				"\"Transitions\":[],\"Entry\":\"Idle\"}],"
				"\"Nodes\":["
				"{\"Name\":\"Seq\",\"Type\":\"Sequence\",\"Clip\":\"A\",\"Animation\":\"MissingAnimAsset\"},"
				"{\"Name\":\"Sub\",\"Type\":\"SubGraph\",\"SubGraph\":\"MissingSubGraph\"},"
				"{\"Name\":\"SM\",\"Type\":\"StateMachine\",\"StateMachine\":\"Machine\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Sub\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(Json, Error, TRUE);
			if (!Graph)
			{
				return FALSE;
			}
			TArray<FAnimGraphDependencyIssue> Issues;
			const BOOL32 bValid = EAnimGraphManager::GetManagerSingleton()->ValidateGraphDependencies(Graph, Issues);
			BOOL32 bFoundAnimation = FALSE;
			BOOL32 bFoundSubGraph = FALSE;
			BOOL32 bFoundStateGraph = FALSE;
			for (INT32 IssueIndex = 0; IssueIndex < Issues.Num(); IssueIndex++)
			{
				bFoundAnimation = ((Issues[IssueIndex].AssetName == EString(PE_TEXT("MissingAnimAsset")))
					? TRUE : bFoundAnimation);
				bFoundSubGraph = ((Issues[IssueIndex].AssetName == EString(PE_TEXT("MissingSubGraph")))
					? TRUE : bFoundSubGraph);
				bFoundStateGraph = ((Issues[IssueIndex].AssetName == EString(PE_TEXT("MissingStateGraph")))
					? TRUE : bFoundStateGraph);
			}
			delete Graph;
			return ((bValid == FALSE) && (Issues.Num() >= 3)
				&& (bFoundAnimation != FALSE) && (bFoundSubGraph != FALSE) && (bFoundStateGraph != FALSE)) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimGraphSlotNode()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityGraphSlotSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityGraphSlotAnimation")));
			ESkeletonBinding Binding;
			if (!BuildTwoBoneRig(Skeleton, Animation, Binding))
			{
				return FALSE;
			}
			const ESkeletonAnimationClip* Clip = Animation.GetAnimationClip(0);
			if (!Clip)
			{
				return FALSE;
			}

			EAnimMontage Montage;
			Montage.Name = EString(PE_TEXT("SanityGraphSlotMontage"));
			EAnimMontageSection Section;
			Section.Name = EString(PE_TEXT("Attack"));
			Section.ClipName = Clip->ClipName;
			Section.SlotName = EString(PE_TEXT("UpperBody"));
			Section.LoopMode = EAnimationLoopMode::ANIMATION_LOOP_ONCE;
			Section.PlayRate = 1.0f;
			Section.BlendInSeconds = 0.01f;
			Section.BlendOutSeconds = 0.01f;
			Section.BoneMask.BoneNames.Add(EString(PE_TEXT("Child")));
			Section.BoneMask.Weight = 1.0f;
			Montage.Sections.Add(Section);
			if ((!Montage.RebuildMappings()) || (!Montage.IsValid()))
			{
				return FALSE;
			}
			TUniquePtr<EAnimMontageInstance> Instance = EMemory::MakeUnique<EAnimMontageInstance>();
			if ((!Instance) || (!Instance->SetMontage(&Montage, EString(PE_TEXT("Attack")), &Skeleton, &Animation)))
			{
				return FALSE;
			}

			FAnimMontageStack Stack;
			Stack.AddMontage(static_cast<TUniquePtr<EAnimMontageInstance>&&>(Instance));
			FAnimGraphExternalContext Context;
			Context.MontageStack = &Stack;

			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityGraphSlotGraph\",\"Animation\":\"SanityGraphSlotAnimation\","
				"\"Parameters\":[],\"Nodes\":["
				"{\"Name\":\"Base\",\"Type\":\"Sequence\",\"Clip\":\"GraphClip\"},"
				"{\"Name\":\"Slot\",\"Type\":\"Slot\",\"Slot\":\"UpperBody\",\"Inputs\":[\"Base\"]},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Slot\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(Json, Error);
			if (!Graph)
			{
				return FALSE;
			}
			FAnimParameterBlock Parameters;
			Parameters.Initialize(Graph->Parameters);
			FBoneContainer Container;
			Container.Initialize(&Skeleton);
			FAnimGraphRuntime Runtime;
			const BOOL32 bBuilt = Runtime.Build(Graph, &Skeleton, Binding, Parameters, Error, &Container
				, nullptr, nullptr, &Context);
			BOOL32 bPose = FALSE;
			BOOL32 bUsesSlot = FALSE;
			if (bBuilt)
			{
				Stack.Update(0.5f);
				Runtime.Update(0.5f);
				const FAnimPose* Pose = Runtime.Evaluate(&Container);
				bUsesSlot = Runtime.UsesSlotNode();
				bPose = ((Pose) && (Pose->GetBoneNum() > 1)
					&& (IsVectorNearlyEqual(Pose->LocalTransforms[1].Position, Vector3(0.0f, 0.0f, 15.0f), 1.0e-2f))
					&& (IsVectorNearlyEqual(Pose->LocalTransforms[0].Position, Vector3(0.0f, 0.0f, 0.0f), 1.0e-3f))) ? TRUE : FALSE;
				Runtime.Clear();
			}
			delete Graph;
			return (bBuilt && bUsesSlot && bPose) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimGraphTwoBoneIKNode()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityGraphIKSkeleton")));
			TArray<SHORT> UpperChildren;
			UpperChildren.Add(1);
			TArray<SHORT> LowerChildren;
			LowerChildren.Add(2);
			BOOL32 bOk = AddSkeletonBone(Skeleton, EString(PE_TEXT("Upper")), Vector3(0.0f, 0.0f, 0.0f), -1, UpperChildren);
			bOk = bOk && AddSkeletonBone(Skeleton, EString(PE_TEXT("Lower")), Vector3(0.0f, 0.0f, 10.0f), 0, LowerChildren);
			bOk = bOk && AddSkeletonBone(Skeleton, EString(PE_TEXT("End")), Vector3(0.0f, 0.0f, 10.0f), 1, TArray<SHORT>());
			if (!bOk)
			{
				return FALSE;
			}
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityGraphIKAnimation")));
			ESkeletonAnimationClip Clip(EString(PE_TEXT("IKClip")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve Curve(EString(PE_TEXT("Upper")));
			Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
			Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3::Zero()));
			Clip.AnimationCurves.Add(Curve);
			if (!Animation.AddAnimationClip(Clip))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}

			FAnimGraphExternalContext Context;
			Context.bTwoBoneIKValid = TRUE;
			Context.TwoBoneIKWeight = 1.0f;
			Context.TwoBoneIKSettings.UpperBoneIndex = 0;
			Context.TwoBoneIKSettings.LowerBoneIndex = 1;
			Context.TwoBoneIKSettings.EndBoneIndex = 2;
			Context.TwoBoneIKSettings.TargetLocation = Vector3(5.0f, 0.0f, 15.0f);
			Context.TwoBoneIKSettings.PoleLocation = Vector3(0.0f, 1.0f, 0.0f);
			Context.TwoBoneIKSettings.bUsePole = TRUE;

			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityGraphIKGraph\",\"Animation\":\"SanityGraphIKAnimation\","
				"\"Parameters\":[],\"Nodes\":["
				"{\"Name\":\"Base\",\"Type\":\"Sequence\",\"Clip\":\"IKClip\"},"
				"{\"Name\":\"IK\",\"Type\":\"TwoBoneIK\",\"Inputs\":[\"Base\"]},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"IK\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(Json, Error);
			if (!Graph)
			{
				return FALSE;
			}
			FAnimParameterBlock Parameters;
			Parameters.Initialize(Graph->Parameters);
			FBoneContainer Container;
			Container.Initialize(&Skeleton);
			FAnimGraphRuntime Runtime;
			const BOOL32 bBuilt = Runtime.Build(Graph, &Skeleton, Binding, Parameters, Error, &Container
				, nullptr, nullptr, &Context);
			BOOL32 bPose = FALSE;
			BOOL32 bUsesIK = FALSE;
			if (bBuilt)
			{
				Runtime.Update(0.1f);
				const FAnimPose* Pose = Runtime.Evaluate(&Container);
				bUsesIK = Runtime.UsesIKNode();
				if ((Pose) && (Pose->GetBoneNum() >= 3))
				{
					ESkeletonBoneMemoryPool Pool(&Skeleton);
					Pool.GenerateFromSkeleton(&Skeleton);
					TArray<EBoneTransform>& PoolPose = Pool.GetBoneRelativeTransforms();
					for (INT32 BoneIndex = 0; (BoneIndex < Pose->LocalTransforms.Num()) && (BoneIndex < PoolPose.Num()); BoneIndex++)
					{
						PoolPose[BoneIndex] = Pose->LocalTransforms[BoneIndex];
					}
					Pool.RecursionToRootTransforms();
					bPose = ((IsVectorNearlyEqual(GetPoolBonePosition(Pool, 2)
						, Context.TwoBoneIKSettings.TargetLocation, 1.0e-2f))
						&& (GetPoolBonePosition(Pool, 1).y > 0.0f)) ? TRUE : FALSE;
				}
				Runtime.Clear();
			}
			delete Graph;
			return (bBuilt && bUsesIK && bPose) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimGraphCurveNode()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityGraphCurveSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityGraphCurveAnimation")));
			if (!BuildBlendSpaceRig(Skeleton, Animation))
			{
				return FALSE;
			}
			ESkeletonAnimationClip CurveClip(EString(PE_TEXT("CurveClip")));
			CurveClip.Duration = 30.0f;
			CurveClip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
			RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
			CurveClip.AnimationCurves.Add(RootCurve);
			EFloatAnimationCurve FloatCurve(EString(PE_TEXT("TestCurve")));
			FloatCurve.Keys.Add(EFloatAnimationCurve::TKey(0.0f, 0.5f));
			FloatCurve.Keys.Add(EFloatAnimationCurve::TKey(30.0f, 0.5f));
			CurveClip.FloatCurves.Add(FloatCurve);
			if (!Animation.AddAnimationClip(CurveClip))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}

			const EString SampleJson(PE_TEXT(
				"{\"Name\":\"SanityGraphCurveSample\",\"Animation\":\"SanityGraphCurveAnimation\","
				"\"Parameters\":[{\"Name\":\"Weight\",\"Type\":\"float\",\"Default\":0.0}],"
				"\"Nodes\":["
				"{\"Name\":\"Base\",\"Type\":\"Sequence\",\"Clip\":\"CurveClip\"},"
				"{\"Name\":\"Sample\",\"Type\":\"Curve\",\"Inputs\":[\"Base\"],"
				"\"Curve\":\"TestCurve\",\"Parameter\":\"Weight\",\"Mode\":\"Sample\",\"Scale\":2.0},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Sample\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* SampleGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(SampleJson, Error);
			if (!SampleGraph)
			{
				return FALSE;
			}
			FAnimParameterBlock SampleParameters;
			SampleParameters.Initialize(SampleGraph->Parameters);
			FBoneContainer Container;
			Container.Initialize(&Skeleton);
			FAnimGraphRuntime SampleRuntime;
			const BOOL32 bSampleBuilt = SampleRuntime.Build(SampleGraph, &Skeleton, Binding, SampleParameters, Error, &Container);
			BOOL32 bSample = FALSE;
			if (bSampleBuilt)
			{
				SampleRuntime.Update(0.1f);
				(void)SampleRuntime.Evaluate(&Container);
				const INT32 WeightIndex = SampleParameters.FindIndex(EString(PE_TEXT("Weight")));
				bSample = ((WeightIndex >= 0)
					&& (EMath::Abs(SampleParameters.GetFloat(WeightIndex) - 1.0f) < 1.0e-3f)) ? TRUE : FALSE;
				SampleRuntime.Clear();
			}
			delete SampleGraph;

			const EString SetJson(PE_TEXT(
				"{\"Name\":\"SanityGraphCurveSet\",\"Animation\":\"SanityGraphCurveAnimation\","
				"\"Parameters\":[{\"Name\":\"Weight\",\"Type\":\"float\",\"Default\":0.75}],"
				"\"Nodes\":["
				"{\"Name\":\"Base\",\"Type\":\"Sequence\",\"Clip\":\"CurveClip\"},"
				"{\"Name\":\"Set\",\"Type\":\"Curve\",\"Inputs\":[\"Base\"],"
				"\"Curve\":\"OutCurve\",\"Parameter\":\"Weight\",\"Mode\":\"Set\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Set\"]}],"
				"\"Output\":\"Output\"}"));
			EAnimGraph* SetGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(SetJson, Error);
			if (!SetGraph)
			{
				return FALSE;
			}
			FAnimParameterBlock SetParameters;
			SetParameters.Initialize(SetGraph->Parameters);
			FAnimGraphRuntime SetRuntime;
			const BOOL32 bSetBuilt = SetRuntime.Build(SetGraph, &Skeleton, Binding, SetParameters, Error, &Container);
			BOOL32 bSet = FALSE;
			if (bSetBuilt)
			{
				SetRuntime.Update(0.1f);
				const FAnimPose* Pose = SetRuntime.Evaluate(&Container);
				bSet = ((Pose) && (EMath::Abs(EAnimCurveMath::FindValue(Pose->Curves
					, EString(PE_TEXT("OutCurve")), -1.0f) - 0.75f) < 1.0e-3f)) ? TRUE : FALSE;
				SetRuntime.Clear();
			}
			delete SetGraph;
			return (bSampleBuilt && bSample && bSetBuilt && bSet) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimGraphInstancePath()
		{
			ESkeleton* SkeletonResource = new ESkeleton(EString(PE_TEXT("SanityGraphComponentSkeleton")));
			ESkeletonAnimation* AnimationResource = new ESkeletonAnimation(EString(PE_TEXT("SanityGraphComponentAnimation")));
			if ((!BuildBlendSpaceRig(*SkeletonResource, *AnimationResource))
				|| (!AddTwoBoneClip(*AnimationResource, EString(PE_TEXT("ClipA")), 0.0f, 10.0f))
				|| (!AddTwoBoneClip(*AnimationResource, EString(PE_TEXT("ClipB")), 0.0f, 20.0f)))
			{
				delete SkeletonResource;
				delete AnimationResource;
				return FALSE;
			}
			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityGraphComponentSkeleton"))
				, EString(PE_TEXT("SanityGraphComponentSkeleton")));
			if (!SkeletonAsset.StorageResourceInternal([SkeletonResource]() -> ESkeleton* { return SkeletonResource; }))
			{
				delete AnimationResource;
				return FALSE;
			}
			ESkeletonAnimationAsset AnimationAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityGraphComponentAnimation"))
				, EString(PE_TEXT("SanityGraphComponentAnimation")));
			if (!AnimationAsset.StorageResourceInternal([AnimationResource]() -> ESkeletonAnimation* { return AnimationResource; }))
			{
				return FALSE;
			}

			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityGraphComponent\",\"Animation\":\"SanityGraphComponentAnimation\","
				"\"Parameters\":[{\"Name\":\"Weight\",\"Type\":\"float\",\"Default\":0.0}],"
				"\"Nodes\":["
				"{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"ClipA\"},"
				"{\"Name\":\"B\",\"Type\":\"Sequence\",\"Clip\":\"ClipB\"},"
				"{\"Name\":\"Blend\",\"Type\":\"BlendList\",\"Inputs\":[\"A\",\"B\"],\"WeightParameter\":\"Weight\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Blend\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(Json, Error);
			if (!Graph)
			{
				return FALSE;
			}

			PSkeletalMeshComponent Component;
			Component.SetSkeletonAsset(&SkeletonAsset);
			if (!Component.SetAnimationAsset(&AnimationAsset))
			{
				delete Graph;
				return FALSE;
			}
			if (!Component.SetAnimGraph(Graph))
			{
				delete Graph;
				return FALSE;
			}
			Component.SetAnimationFloat(EString(PE_TEXT("Weight")), 1.0f);
			if ((!Component.GetAnimInstance()) || (!Component.GetAnimInstance()->Update(0.1f)))
			{
				delete Graph;
				return FALSE;
			}
			const BOOL32 bPose = IsVectorNearlyEqual(GetPoolBonePosition(Component.GetBoneMemoryPool(), 1)
				, Vector3(0.0f, 0.0f, 20.0f), 1.0e-2f);
			Component.ClearAnimGraph();
			delete Graph;
			return bPose;
		}

		BOOL32 CheckAnimGraphEditorDocument()
		{
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityEditorGraph\",\"Animation\":\"SanityEditorAnimation\","
				"\"Parameters\":[],\"Nodes\":["
				"{\"Name\":\"Base\",\"Type\":\"Sequence\",\"Clip\":\"ClipA\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Base\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* Resource = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(Json, Error);
			if (!Resource)
			{
				return FALSE;
			}
			EAnimGraphAsset Asset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityEditorGraph"))
				, EString(PE_TEXT("SanityEditorGraph")));
			if ((!Asset.StorageResourceInternal([Resource]() -> EAnimGraph* { return Resource; }))
				|| (!Asset.InitResource()))
			{
				return FALSE;
			}

			FAnimGraphDocument Document;
			if (!Document.Initialize(EString(PE_TEXT("Sanity/SanityEditorGraph.PAsset"))
				, EString(PE_TEXT("SanityEditorGraph")), &Asset, Error))
			{
				return FALSE;
			}
			if ((!Document.IsDraftValid()) || (!Document.GetDraftGraph()))
			{
				return FALSE;
			}

			EString ExtraName;
			if (!Document.AddNode(EAnimGraphNodeType::Sequence, ImVec2(120.0f, 80.0f), ExtraName, Error))
			{
				return FALSE;
			}
			if ((ExtraName.Length() <= 0u)
				|| (!Document.SetNodeFieldString(ExtraName, EString(PE_TEXT("Clip"))
					, EString(PE_TEXT("ClipA")), Error))
				|| (!Document.SetNodeFieldFloat(ExtraName, EString(PE_TEXT("Rate")), 2.0f, Error))
				|| (!Document.IsDraftValid()))
			{
				return FALSE;
			}

			EString BlendSpaceNodeName;
			if ((!Document.AddNode(EAnimGraphNodeType::BlendSpace, ImVec2(150.0f, 90.0f)
					, BlendSpaceNodeName, Error))
				|| (!Document.SetNodeFieldString(BlendSpaceNodeName, EString(PE_TEXT("BlendSpace"))
					, EString(PE_TEXT("SanityEditorBlendSpace")), Error))
				|| (!Document.SetNodeFieldBool(BlendSpaceNodeName, EString(PE_TEXT("Inertialization"))
					, TRUE, Error))
				|| (!Document.SetNodeFieldFloat(BlendSpaceNodeName, EString(PE_TEXT("BlendTime"))
					, 0.15f, Error))
				|| (!Document.IsDraftValid()))
			{
				return FALSE;
			}
			const EAnimGraph* BlendSpaceDraft = Document.GetDraftGraph();
			BOOL32 bBlendSpaceDocument = FALSE;
			if (BlendSpaceDraft)
			{
				for (INT32 NodeIndex = 0; NodeIndex < BlendSpaceDraft->Nodes.Num(); NodeIndex++)
				{
					const EAnimGraphNode& Node = BlendSpaceDraft->Nodes[NodeIndex];
					if ((Node.Name == BlendSpaceNodeName) && (Node.bBlendSpaceInertialization != FALSE)
						&& (EMath::Abs(Node.BlendTime - 0.15f) < 1.0e-5f))
					{
						bBlendSpaceDocument = TRUE;
						break;
					}
				}
			}
			if (bBlendSpaceDocument == FALSE)
			{
				return FALSE;
			}

			EString RetargetPoseNodeName;
			if ((!Document.AddNode(EAnimGraphNodeType::RetargetPose, ImVec2(160.0f, 100.0f)
					, RetargetPoseNodeName, Error))
				|| (!Document.SetNodeFieldString(RetargetPoseNodeName, EString(PE_TEXT("Retarget"))
					, EString(PE_TEXT("SanityRetargetPoseEditorAsset")), Error))
				|| (!Document.SetNodeFieldString(RetargetPoseNodeName, EString(PE_TEXT("SourceSkeleton"))
					, EString(PE_TEXT("SanityRetargetPoseEditorSource")), Error))
				|| (!Document.IsDraftValid())
				|| (!Document.DeleteNode(RetargetPoseNodeName, Error)))
			{
				return FALSE;
			}

			EString ThirdName;
			if ((!Document.AddNode(EAnimGraphNodeType::Sequence, ImVec2(180.0f, 90.0f)
					, ThirdName, Error))
				|| (!Document.SetNodeFieldString(ThirdName, EString(PE_TEXT("Clip"))
					, EString(PE_TEXT("ClipA")), Error)))
			{
				return FALSE;
			}
			EString StackName;
			if (!Document.AddNode(EAnimGraphNodeType::BlendList, ImVec2(220.0f, 110.0f)
				, StackName, Error))
			{
				return FALSE;
			}
			TArray<EString> StackInputs;
			StackInputs.Add(EString(PE_TEXT("Base")));
			StackInputs.Add(ExtraName);
			StackInputs.Add(ThirdName);
			TArray<FLOAT> StackWeights;
			StackWeights.Add(0.2f);
			StackWeights.Add(0.3f);
			StackWeights.Add(0.5f);
			TArray<EString> StackParameters;
			StackParameters.SetNum(3);
			if ((!Document.SetNodeBlendInputs(StackName, StackInputs, StackWeights, StackParameters, Error))
				|| (!Document.SetNodeFieldBool(StackName, EString(PE_TEXT("Inertialization")), TRUE, Error))
				|| (!Document.SetNodeFieldBool(StackName, EString(PE_TEXT("SyncPhases")), TRUE, Error))
				|| (!Document.IsDraftValid()))
			{
				return FALSE;
			}
			const EAnimGraph* StackDraft = Document.GetDraftGraph();
			BOOL32 bStackDocument = FALSE;
			if (StackDraft)
			{
				for (INT32 NodeIndex = 0; NodeIndex < StackDraft->Nodes.Num(); NodeIndex++)
				{
					const EAnimGraphNode& Node = StackDraft->Nodes[NodeIndex];
					if ((Node.Name == StackName) && (Node.InputNames.Num() == 3)
						&& (Node.InputWeights.Num() == 3)
						&& (Node.InputWeightParameters.Num() == 3)
						&& (Node.bBlendListInertialization != FALSE)
						&& (Node.bBlendListPhaseSync != FALSE))
					{
						bStackDocument = TRUE;
						break;
					}
				}
			}
			if ((bStackDocument == FALSE) || (!Document.DeleteNode(ThirdName, Error))
				|| (!Document.IsDraftValid()))
			{
				return FALSE;
			}
			StackDraft = Document.GetDraftGraph();
			BOOL32 bStackAligned = FALSE;
			if (StackDraft)
			{
				for (INT32 NodeIndex = 0; NodeIndex < StackDraft->Nodes.Num(); NodeIndex++)
				{
					const EAnimGraphNode& Node = StackDraft->Nodes[NodeIndex];
					if ((Node.Name == StackName) && (Node.InputNames.Num() == 2)
						&& (Node.InputWeights.Num() == 2)
						&& (Node.InputWeightParameters.Num() == 2))
					{
						bStackAligned = TRUE;
						break;
					}
				}
			}
			if (bStackAligned == FALSE)
			{
				return FALSE;
			}

			EString ParameterName;
			if ((!Document.AddParameter(ParameterName, Error))
				|| (!Document.UpdateParameter(ParameterName, EString(PE_TEXT("Speed"))
					, static_cast<UINT8>(EAnimParameterValueType::Float), 1.0f, FALSE, Error)))
			{
				return FALSE;
			}
			EString FabrikTargetName;
			const Vector3 FabrikTargetDefault(1.0f, 2.0f, 3.0f);
			if ((!Document.AddParameter(FabrikTargetName, Error))
				|| (!Document.UpdateParameter(FabrikTargetName, EString(PE_TEXT("FabrikTarget"))
					, static_cast<UINT8>(EAnimParameterValueType::Vector), 0.0f, FALSE, Error
					, &FabrikTargetDefault)))
			{
				return FALSE;
			}
			EString FabrikNodeName;
			TArray<EString> FabrikInputs;
			FabrikInputs.Add(EString(PE_TEXT("Base")));
			if ((!Document.AddNode(EAnimGraphNodeType::FABRIK, ImVec2(160.0f, 180.0f)
					, FabrikNodeName, Error))
				|| (!Document.SetNodeInputs(FabrikNodeName, FabrikInputs, Error))
				|| (!Document.SetNodeFieldString(FabrikNodeName, EString(PE_TEXT("Bone"))
					, EString(PE_TEXT("End")), Error))
				|| (!Document.SetNodeFieldInt(FabrikNodeName, EString(PE_TEXT("ChainLength")), 3, Error))
				|| (!Document.SetNodeFieldString(FabrikNodeName, EString(PE_TEXT("TargetParameter"))
					, EString(PE_TEXT("FabrikTarget")), Error))
				|| (!Document.SetNodeFieldInt(FabrikNodeName, EString(PE_TEXT("Iterations")), 10, Error))
				|| (!Document.SetNodeFieldFloat(FabrikNodeName, EString(PE_TEXT("Tolerance")), 0.5f, Error))
				|| (!Document.IsDraftValid()))
			{
				return FALSE;
			}
			const EAnimGraph* FabrikDraft = Document.GetDraftGraph();
			BOOL32 bFabrikDocument = FALSE;
			if (FabrikDraft)
			{
				for (INT32 NodeIndex = 0; NodeIndex < FabrikDraft->Nodes.Num(); NodeIndex++)
				{
					const EAnimGraphNode& Node = FabrikDraft->Nodes[NodeIndex];
					if ((Node.Name == FabrikNodeName) && (Node.Type == EAnimGraphNodeType::FABRIK)
						&& (Node.ChainLength == 3) && (Node.FabrikIterations == 10)
						&& (Node.TargetParameter == EString(PE_TEXT("FabrikTarget"))))
					{
						bFabrikDocument = TRUE;
						break;
					}
				}
			}
			if (bFabrikDocument == FALSE)
			{
				return FALSE;
			}
			EString SubGraphName;
			if (!Document.AddNode(EAnimGraphNodeType::SubGraph, ImVec2(220.0f, 120.0f), SubGraphName, Error)
				|| (!Document.SetNodeFieldString(SubGraphName, EString(PE_TEXT("SubGraph"))
					, EString(PE_TEXT("SanityEditorChild")), Error)))
			{
				return FALSE;
			}
			TArray<FAnimGraphSubGraphParameter> SubGraphMappings;
			FAnimGraphSubGraphParameter SubGraphMapping;
			SubGraphMapping.ChildName = EString(PE_TEXT("Weight"));
			SubGraphMapping.ParentName = EString(PE_TEXT("Speed"));
			SubGraphMappings.Add(SubGraphMapping);
			if ((!Document.SetNodeSubGraphParameterMap(SubGraphName, SubGraphMappings, Error))
				|| (!Document.IsDraftValid()))
			{
				return FALSE;
			}
			const EAnimGraph* SubGraphDraft = Document.GetDraftGraph();
			BOOL32 bSubGraphDocument = FALSE;
			if (SubGraphDraft)
			{
				for (INT32 NodeIndex = 0; NodeIndex < SubGraphDraft->Nodes.Num(); NodeIndex++)
				{
					const EAnimGraphNode& Node = SubGraphDraft->Nodes[NodeIndex];
					if ((Node.Name == SubGraphName) && (Node.SubGraphAssetName == EString(PE_TEXT("SanityEditorChild")))
						&& (Node.SubGraphParameterMap.Num() == 1)
						&& (Node.SubGraphParameterMap[0].ChildName == EString(PE_TEXT("Weight")))
						&& (Node.SubGraphParameterMap[0].ParentName == EString(PE_TEXT("Speed"))))
					{
						bSubGraphDocument = TRUE;
						break;
					}
				}
			}
			if ((!bSubGraphDocument) || (!Document.DeleteNode(SubGraphName, Error)))
			{
				return FALSE;
			}

			EString InlineSubGraphName;
			if (!Document.AddSubGraph(InlineSubGraphName, Error))
			{
				return FALSE;
			}
			FAnimGraphDocument* InlineSubGraph = Document.GetSubGraphDocument(InlineSubGraphName);
			if ((!InlineSubGraph)
				|| (!InlineSubGraph->SetNodeFieldString(EString(PE_TEXT("Sequence"))
					, EString(PE_TEXT("Clip")), EString(PE_TEXT("ClipA")), Error))
				|| (!Document.IsDraftValid()))
			{
				return FALSE;
			}
			EString InlineMachineName;
			if (!Document.AddStateMachine(InlineMachineName, Error))
			{
				return FALSE;
			}
			FStateMachineDocument* InlineMachine = Document.GetStateMachineDocument(InlineMachineName);
			if ((!InlineMachine)
				|| (!InlineMachine->UpdateState(0, EString(PE_TEXT("ClipA")), EString()
					, EAnimationLoopMode::ANIMATION_LOOP_ONCE, 1.0f, 0.2f, Error))
				|| (!Document.IsDraftValid()))
			{
				return FALSE;
			}
			// A machine created by the editor must immediately resolve the owner graph, otherwise
			// its preview cannot fall back to the graph's animation asset.
			if ((!InlineMachine->GetPreviewOwnerGraph())
				|| (InlineMachine->GetPreviewOwnerGraph() != Document.GetDraftGraph()))
			{
				return FALSE;
			}
			// The StateMachine block's create path: adding the node and asking the document to
			// create an inline machine must bind the node to the new document.
			EString StateMachineNodeName;
			EString CreatedMachineName;
			if ((!Document.AddNode(EAnimGraphNodeType::StateMachine, ImVec2(300.0f, 200.0f)
					, StateMachineNodeName, Error))
				|| (!Document.CreateInlineStateMachineForNode(StateMachineNodeName, CreatedMachineName, Error))
				|| (!Document.GetStateMachineDocument(CreatedMachineName))
				|| (!Document.DeleteNode(StateMachineNodeName, Error))
				|| (!Document.DeleteStateMachine(CreatedMachineName, Error)))
			{
				return FALSE;
			}
			EString InlineParameterName;
			if ((!InlineSubGraph->AddParameter(InlineParameterName, Error))
				|| (!InlineSubGraph->UpdateParameter(InlineParameterName, EString(PE_TEXT("Weight"))
					, static_cast<UINT8>(EAnimParameterValueType::Float), 0.0f, FALSE, Error)))
			{
				return FALSE;
			}
			EString InlineSubGraphNodeName;
			if ((!Document.AddNode(EAnimGraphNodeType::SubGraph, ImVec2(260.0f, 160.0f)
					, InlineSubGraphNodeName, Error))
				|| (!Document.SetNodeFieldString(InlineSubGraphNodeName, EString(PE_TEXT("SubGraph"))
					, InlineSubGraphName, Error)))
			{
				return FALSE;
			}
			TArray<FAnimGraphSubGraphParameter> AutoMappings;
			FAnimGraphSubGraphParameter AutoMapping;
			AutoMapping.ChildName = EString(PE_TEXT("Weight"));
			AutoMapping.ParentName = EString(PE_TEXT("AutoParent"));
			AutoMappings.Add(AutoMapping);
			if ((!Document.SetNodeSubGraphParameterMap(InlineSubGraphNodeName, AutoMappings, Error))
				|| (Document.GetDraftGraph()->FindParameter(EString(PE_TEXT("AutoParent"))) < 0))
			{
				return FALSE;
			}
			if ((!Document.UpdateParameter(EString(PE_TEXT("AutoParent")), EString(PE_TEXT("RenamedParent"))
					, static_cast<UINT8>(EAnimParameterValueType::Float), 0.0f, FALSE, Error))
				|| (Document.GetDraftGraph()->FindParameter(EString(PE_TEXT("RenamedParent"))) < 0))
			{
				return FALSE;
			}
			const EAnimGraphNode* AutoNode = nullptr;
			const EAnimGraph* AutoDraft = Document.GetDraftGraph();
			if (AutoDraft)
			{
				const INT32 AutoNodeIndex = AutoDraft->FindNode(InlineSubGraphNodeName);
				if ((AutoNodeIndex >= 0) && (AutoNodeIndex < AutoDraft->Nodes.Num()))
				{
					AutoNode = &AutoDraft->Nodes[AutoNodeIndex];
				}
			}
			if ((!AutoNode) || (AutoNode->SubGraphParameterMap.Num() != 1)
				|| (AutoNode->SubGraphParameterMap[0].ParentName != EString(PE_TEXT("RenamedParent")))
				|| (!Document.DeleteParameter(EString(PE_TEXT("RenamedParent")), Error)))
			{
				return FALSE;
			}
			AutoDraft = Document.GetDraftGraph();
			AutoNode = nullptr;
			if (AutoDraft)
			{
				const INT32 AutoNodeIndex = AutoDraft->FindNode(InlineSubGraphNodeName);
				if ((AutoNodeIndex >= 0) && (AutoNodeIndex < AutoDraft->Nodes.Num()))
				{
					AutoNode = &AutoDraft->Nodes[AutoNodeIndex];
				}
			}
			if ((!AutoNode) || (AutoNode->SubGraphParameterMap.Num() != 0))
			{
				return FALSE;
			}
			const EString InlineSerialized = Document.BuildSerializedJson();
			if ((!InlineSerialized.Contains(EString(PE_TEXT("SubGraphs"))))
				|| (!InlineSerialized.Contains(EString(PE_TEXT("StateMachines"))))
				|| (!Document.DeleteNode(InlineSubGraphNodeName, Error))
				|| (!Document.DeleteSubGraph(InlineSubGraphName, Error))
				|| (!Document.DeleteStateMachine(InlineMachineName, Error)))
			{
				return FALSE;
			}
			if (!Document.RenameNode(ExtraName, EString(PE_TEXT("ExtraNode")), Error))
			{
				return FALSE;
			}
			const EString Serialized = Document.BuildSerializedJson();
			if (Serialized.Contains(EString(PE_TEXT("NodeX"))) == FALSE)
			{
				return FALSE;
			}
			if (!Document.DeleteNode(EString(PE_TEXT("ExtraNode")), Error))
			{
				return FALSE;
			}
			const EAnimGraph* Draft = Document.GetDraftGraph();
			if (!Draft)
			{
				return FALSE;
			}
			for (INT32 NodeIndex = 0; NodeIndex < Draft->Nodes.Num(); NodeIndex++)
			{
				if (Draft->Nodes[NodeIndex].Name == EString(PE_TEXT("ExtraNode")))
				{
					return FALSE;
				}
			}
			EString CurveParameterName;
			if (!Document.AddParameter(CurveParameterName, Error)
				|| (!Document.UpdateParameter(CurveParameterName, EString(PE_TEXT("CurveParam"))
					, static_cast<UINT8>(EAnimParameterValueType::Float), 0.0f, FALSE, Error))
				|| (!Document.AddCurveBinding(EString(PE_TEXT("SanityCurve"))
					, EString(PE_TEXT("CurveParam")), 2.0f, 3.0f, Error)))
			{
				return FALSE;
			}
			const EAnimGraph* CurveDraft = Document.GetDraftGraph();
			if ((!CurveDraft) || (CurveDraft->CurveBindings.Num() != 1)
				|| (CurveDraft->CurveBindings[0].CurveName != EString(PE_TEXT("SanityCurve")))
				|| (CurveDraft->CurveBindings[0].ParameterName != EString(PE_TEXT("CurveParam"))))
			{
				return FALSE;
			}
			if (Document.AddCurveBinding(EString(PE_TEXT("Duplicate"))
				, EString(PE_TEXT("CurveParam")), 1.0f, 0.0f, Error) != FALSE)
			{
				return FALSE;
			}
			if ((!Document.UpdateCurveBinding(0, EString(PE_TEXT("SanityCurve2"))
					, EString(PE_TEXT("CurveParam")), 1.5f, -0.5f, Error))
				|| (!Document.DeleteCurveBinding(0, Error)))
			{
				return FALSE;
			}
			CurveDraft = Document.GetDraftGraph();
			if ((!CurveDraft) || (CurveDraft->CurveBindings.Num() != 0))
			{
				return FALSE;
			}
			EString MissingSubGraphNode;
			if ((!Document.AddNode(EAnimGraphNodeType::SubGraph, ImVec2(320.0f, 220.0f)
					, MissingSubGraphNode, Error))
				|| (!Document.SetNodeFieldString(MissingSubGraphNode, EString(PE_TEXT("SubGraph"))
					, EString(PE_TEXT("SanityMissingEditorSubGraph")), Error)))
			{
				return FALSE;
			}
			EString DependencyError;
			if ((Document.CheckDependencies(DependencyError) != FALSE)
				|| (Document.GetDependencyIssues().Num() <= 0)
				|| (Document.Diagnostics.HasErrors() == FALSE))
			{
				return FALSE;
			}
			if (!Document.DeleteNode(MissingSubGraphNode, Error))
			{
				return FALSE;
			}
			return TRUE;
		}

		BOOL32 CheckAnimGraphCachedPose()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityGraphCacheSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityGraphCacheAnimation")));
			if ((!BuildBlendSpaceRig(Skeleton, Animation))
				|| (!AddTwoBoneClip(Animation, EString(PE_TEXT("ClipA")), 0.0f, 20.0f)))
			{
				return FALSE;
			}
			if (ESkeletonAnimationClip* CacheClip = Animation.GetAnimationClip(0))
			{
				EFloatAnimationCurve CacheCurve(EString(PE_TEXT("CacheCurve")));
				CacheCurve.Keys.Add(EFloatAnimationCurve::TKey(0.0f, 0.75f));
				CacheClip->FloatCurves.Add(CacheCurve);
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}

			// Restore is listed before Save so the first evaluation reads an empty cache; Save
			// then fills it for the next frame.
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityGraphCache\",\"Animation\":\"SanityGraphCacheAnimation\","
				"\"Parameters\":[],\"Nodes\":["
				"{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"ClipA\"},"
				"{\"Name\":\"Restore\",\"Type\":\"CachedPoseRestore\",\"Cache\":\"Saved\"},"
				"{\"Name\":\"Save\",\"Type\":\"CachedPoseSave\",\"Inputs\":[\"A\"],\"Cache\":\"Saved\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Restore\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(Json, Error);
			if (!Graph)
			{
				return FALSE;
			}

			FAnimParameterBlock Parameters;
			Parameters.Initialize(Graph->Parameters);
			FAnimGraphRuntime Runtime;
			if (!Runtime.Build(Graph, &Skeleton, Binding, Parameters, Error))
			{
				delete Graph;
				return FALSE;
			}
			FBoneContainer BoneContainer;
			BoneContainer.Initialize(&Skeleton);
			const FAnimPose* FirstPose = Runtime.Evaluate(&BoneContainer);
			const BOOL32 bFirstDefault = (((FirstPose) && (FirstPose->bValid)
				&& (IsVectorNearlyEqual(FirstPose->LocalTransforms[1].Position
					, Vector3(0.0f, 0.0f, 10.0f), 1.0e-3f))) ? TRUE : FALSE);
			const FAnimPose* SecondPose = Runtime.Evaluate(&BoneContainer);
			BOOL32 bSecondCached = FALSE;
			if ((SecondPose) && (SecondPose->bValid)
				&& (IsVectorNearlyEqual(SecondPose->LocalTransforms[1].Position
					, Vector3(0.0f, 0.0f, 20.0f), 1.0e-3f)))
			{
				const FLOAT CachedCurveValue = EAnimCurveMath::FindValue(SecondPose->Curves
					, EString(PE_TEXT("CacheCurve")), 0.0f);
				bSecondCached = ((EMath::Abs(CachedCurveValue - 0.75f) <= 1.0e-4f)
					&& (SecondPose->RootMotion.DeltaPosition.LengthSquare() <= 1.0e-8f)) ? TRUE : FALSE;
			}
			// LOD/container switch: the dense cache must survive and scatter into the new
			// container instead of falling back to the bind pose for one frame.
			TArray<BOOL32> ActiveMask;
			ActiveMask.SetNum(Skeleton.GetBoneCount());
			for (INT32 BoneIndex = 0; BoneIndex < ActiveMask.Num(); BoneIndex++)
			{
				ActiveMask[BoneIndex] = TRUE;
			}
			if (ActiveMask.Num() > 2)
			{
				ActiveMask[ActiveMask.Num() - 1] = FALSE;
			}
			FBoneContainer LodContainer;
			LodContainer.Initialize(&Skeleton, ActiveMask);
			const FAnimPose* LodPose = Runtime.Evaluate(&LodContainer);
			BOOL32 bLodCached = FALSE;
			if ((LodPose) && (LodPose->bValid))
			{
				const INT32 CompactLower = LodContainer.GetCompactBoneIndex(1);
				if ((CompactLower >= 0) && (CompactLower < LodPose->LocalTransforms.Num()))
				{
					bLodCached = (IsVectorNearlyEqual(LodPose->LocalTransforms[CompactLower].Position
						, Vector3(0.0f, 0.0f, 20.0f), 1.0e-3f)) ? TRUE : FALSE;
				}
			}
			Runtime.Clear();
			delete Graph;
			return ((bFirstDefault) && (bSecondCached) && (bLodCached)) ? TRUE : FALSE;
		}

		BOOL32 CheckCompilePlanCurveParameter()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityCompileCurveSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityCompileCurveAnimation")));
			if (!BuildBlendSpaceRig(Skeleton, Animation))
			{
				return FALSE;
			}
			ESkeletonAnimationClip Clip(EString(PE_TEXT("CurveClip")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
			RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(5.0f, 0.0f, 0.0f)));
			Clip.AnimationCurves.Add(RootCurve);
			EFloatAnimationCurve WeightCurve(EString(PE_TEXT("RootX")));
			WeightCurve.Keys.Add(EFloatAnimationCurve::TKey(0.0f, 0.75f));
			WeightCurve.Keys.Add(EFloatAnimationCurve::TKey(30.0f, 0.75f));
			Clip.FloatCurves.Add(WeightCurve);
			if (!Animation.AddAnimationClip(Clip))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}
			const EString ChildJson(PE_TEXT(
				"{\"Name\":\"SanityCompileCurveChild\",\"Animation\":\"SanityCompileCurveAnimation\","
				"\"Parameters\":[{\"Name\":\"Weight\",\"Type\":\"float\",\"Default\":0.0}],"
				"\"Nodes\":[{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"CurveClip\"},"
				"{\"Name\":\"C\",\"Type\":\"Curve\",\"Inputs\":[\"A\"],\"Curve\":\"RootX\","
				"\"Parameter\":\"Weight\",\"Mode\":\"Sample\",\"Scale\":1.0,\"Offset\":0.0},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"C\"]}],"
				"\"Output\":\"Output\"}"));
			const EString ParentJson(PE_TEXT(
				"{\"Name\":\"SanityCompileCurveParent\",\"Animation\":\"SanityCompileCurveAnimation\","
				"\"Parameters\":[{\"Name\":\"Speed\",\"Type\":\"float\",\"Default\":0.0}],"
				"\"Nodes\":["
				"{\"Name\":\"Sub\",\"Type\":\"SubGraph\",\"SubGraph\":\"SanityCompileCurveChild\","
				"\"ParameterMap\":[{\"Child\":\"Weight\",\"Parent\":\"Speed\"}]},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Sub\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* ChildGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(ChildJson, Error);
			EAnimGraph* ParentGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(ParentJson, Error);
			if ((!ChildGraph) || (!ParentGraph))
			{
				delete ChildGraph;
				delete ParentGraph;
				return FALSE;
			}
			FAnimParameterBlock Parameters;
			TArray<FAnimParameterInit> ParameterInits;
			FAnimParameterInit Speed;
			Speed.Name = EString(PE_TEXT("Speed"));
			Speed.Type = EAnimParameterValueType::Float;
			ParameterInits.Add(Speed);
			Parameters.Initialize(ParameterInits);
			FBoneContainer Container;
			Container.Initialize(&Skeleton);
			FAnimGraphRuntime Runtime;
			Runtime.SetSubGraphOverride(EString(PE_TEXT("SanityCompileCurveChild")), ChildGraph);
			const BOOL32 bBuilt = Runtime.Build(ParentGraph, &Skeleton, Binding, Parameters, Error, &Container);
			BOOL32 bCurveApplied = FALSE;
			if (bBuilt != FALSE)
			{
				Runtime.Update(0.1f);
				(void)Runtime.Evaluate(&Container);
				const INT32 SpeedIndex = Parameters.FindIndex(EString(PE_TEXT("Speed")));
				bCurveApplied = ((SpeedIndex >= 0)
					&& (EMath::Abs(Parameters.GetFloat(SpeedIndex) - 0.75f) <= 1.0e-4f)) ? TRUE : FALSE;
			}
			Runtime.Clear();
			delete ChildGraph;
			delete ParentGraph;
			return bCurveApplied;
		}

		BOOL32 CheckAnimGraphMultiSlot()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityMultiSlotSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityMultiSlotAnimation")));
			if ((!BuildBlendSpaceRig(Skeleton, Animation))
				|| (!AddTwoBoneClip(Animation, EString(PE_TEXT("ClipA")), 0.0f, 10.0f)))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}
			EString Error;
			const EString ValidJson(PE_TEXT(
				"{\"Name\":\"SanityMultiSlotDistinct\",\"Animation\":\"SanityMultiSlotAnimation\","
				"\"Parameters\":[],\"Nodes\":["
				"{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"ClipA\"},"
				"{\"Name\":\"S1\",\"Type\":\"Slot\",\"Inputs\":[\"A\"],\"Slot\":\"UpperBody\"},"
				"{\"Name\":\"S2\",\"Type\":\"Slot\",\"Inputs\":[\"S1\"],\"Slot\":\"LowerBody\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"S2\"]}],"
				"\"Output\":\"Output\"}"));
			const EString DuplicateJson(PE_TEXT(
				"{\"Name\":\"SanityMultiSlotDuplicate\",\"Animation\":\"SanityMultiSlotAnimation\","
				"\"Parameters\":[],\"Nodes\":["
				"{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"ClipA\"},"
				"{\"Name\":\"S1\",\"Type\":\"Slot\",\"Inputs\":[\"A\"],\"Slot\":\"UpperBody\"},"
				"{\"Name\":\"S2\",\"Type\":\"Slot\",\"Inputs\":[\"S1\"],\"Slot\":\"UpperBody\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"S2\"]}],"
				"\"Output\":\"Output\"}"));
			EAnimGraph* ValidGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(ValidJson, Error);
			EAnimGraph* DuplicateGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(DuplicateJson, Error);
			if ((!ValidGraph) || (!DuplicateGraph))
			{
				delete ValidGraph;
				delete DuplicateGraph;
				return FALSE;
			}
			FAnimParameterBlock Parameters;
			Parameters.Initialize(ValidGraph->Parameters);
			FAnimGraphRuntime Runtime;
			const BOOL32 bValidBuilt = Runtime.Build(ValidGraph, &Skeleton, Binding, Parameters, Error);
			Runtime.Clear();
			FAnimParameterBlock DuplicateParameters;
			DuplicateParameters.Initialize(DuplicateGraph->Parameters);
			FAnimGraphRuntime DuplicateRuntime;
			const BOOL32 bDuplicateBuilt = DuplicateRuntime.Build(DuplicateGraph, &Skeleton, Binding
				, DuplicateParameters, Error);
			DuplicateRuntime.Clear();
			delete ValidGraph;
			delete DuplicateGraph;
			return ((bValidBuilt != FALSE) && (bDuplicateBuilt == FALSE)) ? TRUE : FALSE;
		}

		BOOL32 CheckCompileServiceGeneration()
		{
			EString Error;
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityCompileService\",\"Parameters\":[],\"Nodes\":["
				"{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"ClipA\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"A\"]}],"
				"\"Output\":\"Output\"}"));
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(Json, Error);
			if (!Graph)
			{
				return FALSE;
			}
			EAnimGraphCompileService& Service = EAnimGraphCompileService::Get();
			Service.Initialize();
			Service.Request(Graph);
			Service.Flush();
			TSharedPtr<const FAnimGraphCompilePlan> Plan;
			const BOOL32 bPlanServed = Service.TryGetPlan(Graph, Plan);
			Service.Forget(Graph);
			const BOOL32 bForgotten = (Service.TryGetPlan(Graph, Plan) == FALSE) ? TRUE : FALSE;

			// Request followed by Forget before the worker publishes: the generation check must
			// drop the result even if the job already started.
			Service.Request(Graph);
			Service.Forget(Graph);
			Service.Flush();
			TSharedPtr<const FAnimGraphCompilePlan> StalePlan;
			const BOOL32 bStaleDropped = (Service.TryGetPlan(Graph, StalePlan) == FALSE) ? TRUE : FALSE;
			delete Graph;

			// Repeated Request/Forget/delete cycles stress the worker handoff: Forget and the
			// graph destructor must never return while the worker can still read the graph.
			BOOL32 bStress = TRUE;
			for (INT32 Iteration = 0; (Iteration < 8) && (bStress != FALSE); Iteration++)
			{
				EString IterationError;
				EAnimGraph* TempGraph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(Json
					, IterationError);
				if (!TempGraph)
				{
					bStress = FALSE;
					break;
				}
				Service.Request(TempGraph);
				if ((Iteration % 2) == 0)
				{
					Service.Forget(TempGraph);
				}
				delete TempGraph;
			}
			return ((bPlanServed != FALSE) && (bForgotten != FALSE) && (bStaleDropped != FALSE)
				&& (bStress != FALSE)) ? TRUE : FALSE;
		}

		BOOL32 CheckBlendSpaceHullContinuity()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityHullSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityHullAnimation")));
			if ((!BuildBlendSpaceRig(Skeleton, Animation))
				|| (!AddBlendSpaceClip(Animation, EString(PE_TEXT("HitA")), 30.0f, 10.0f))
				|| (!AddBlendSpaceClip(Animation, EString(PE_TEXT("HitB")), 30.0f, 20.0f))
				|| (!AddBlendSpaceClip(Animation, EString(PE_TEXT("HitC")), 30.0f, 30.0f))
				|| (!AddBlendSpaceClip(Animation, EString(PE_TEXT("HitD")), 30.0f, 40.0f)))
			{
				return FALSE;
			}
			EAnimBlendSpace BlendSpace;
			BlendSpace.Name = EString(PE_TEXT("SanityHullBlendSpace"));
			BlendSpace.AnimationAssetName = EString(PE_TEXT("SanityHullAnimation"));
			BlendSpace.AxisXName = EString(PE_TEXT("Right"));
			BlendSpace.AxisYName = EString(PE_TEXT("Forward"));
			BlendSpace.MinX = 0.0f;
			BlendSpace.MaxX = 10.0f;
			BlendSpace.MinY = 0.0f;
			BlendSpace.MaxY = 10.0f;
			BlendSpace.bSyncPhases = FALSE;
			EAnimBlendSpaceSample Sample;
			Sample.ClipName = EString(PE_TEXT("HitA"));
			Sample.X = 0.0f;
			Sample.Y = 0.0f;
			BlendSpace.Samples.Add(Sample);
			Sample.ClipName = EString(PE_TEXT("HitB"));
			Sample.X = 10.0f;
			Sample.Y = 0.0f;
			BlendSpace.Samples.Add(Sample);
			Sample.ClipName = EString(PE_TEXT("HitC"));
			Sample.X = 0.0f;
			Sample.Y = 10.0f;
			BlendSpace.Samples.Add(Sample);
			Sample.ClipName = EString(PE_TEXT("HitD"));
			Sample.X = 10.0f;
			Sample.Y = 10.0f;
			BlendSpace.Samples.Add(Sample);
			if (!BlendSpace.IsValid())
			{
				return FALSE;
			}
			TArray<const ESkeletonAnimation*> SampleAnimations;
			for (INT32 SampleIndex = 0; SampleIndex < BlendSpace.Samples.Num(); SampleIndex++)
			{
				SampleAnimations.Add(&Animation);
			}
			FAnimNode_BlendSpace Node;
			if (!Node.SetBlendSpace(&BlendSpace, &Skeleton, SampleAnimations))
			{
				return FALSE;
			}
			FAnimUpdateContext UpdateContext;
			UpdateContext.DeltaSeconds = 0.0f;
			FAnimEvaluateContext EvaluateContext;
			EvaluateContext.Skeleton = &Skeleton;
			auto EvaluateZ = [&Node, &UpdateContext, &EvaluateContext](FLOAT InX, FLOAT InY) -> FLOAT
			{
				Node.SetSamplePosition(InX, InY);
				Node.Update(UpdateContext);
				FAnimPose Pose;
				Node.Evaluate(EvaluateContext, Pose);
				return ((Pose.LocalTransforms.Num() > 1) ? Pose.LocalTransforms[1].Position.z : -1.0f);
			};
			const FLOAT OutsideNear = EvaluateZ(11.0f, 5.0f);
			const FLOAT OutsideStep1 = EvaluateZ(10.1f, 5.0f);
			const FLOAT OutsideStep2 = EvaluateZ(10.2f, 5.0f);
			// Projection onto the right hull edge interpolates HitB(20) and HitD(40) at 0.5.
			// The old IDW fallback returned ~38 here and jumped as the query moved.
			return ((EMath::Abs(OutsideNear - 30.0f) < 5.0e-2f)
				&& (EMath::Abs(OutsideStep1 - OutsideStep2) < 1.0e-3f)) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimGraphNotifyWeightFilter()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityNotifyWeightSkeleton")));
			ESkeletonAnimation Animation(EString(PE_TEXT("SanityNotifyWeightAnimation")));
			if ((!BuildBlendSpaceRig(Skeleton, Animation))
				|| (!AddBlendSpaceClip(Animation, EString(PE_TEXT("Walk")), 30.0f, 10.0f))
				|| (!AddBlendSpaceClip(Animation, EString(PE_TEXT("Run")), 30.0f, 20.0f)))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}
			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityNotifyWeight\",\"Animation\":\"SanityNotifyWeightAnimation\","
				"\"Parameters\":[{\"Name\":\"Weight\",\"Type\":\"float\",\"Default\":0.0}],"
				"\"Nodes\":["
				"{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"Walk\"},"
				"{\"Name\":\"B\",\"Type\":\"Sequence\",\"Clip\":\"Run\"},"
				"{\"Name\":\"Blend\",\"Type\":\"BlendList\",\"Inputs\":[\"A\",\"B\"],\"WeightParameter\":\"Weight\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"Blend\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(Json, Error);
			if (!Graph)
			{
				return FALSE;
			}
			FAnimParameterBlock Parameters;
			Parameters.Initialize(Graph->Parameters);
			FBoneContainer Container;
			Container.Initialize(&Skeleton);
			FAnimGraphRuntime Runtime;
			const BOOL32 bBuilt = Runtime.Build(Graph, &Skeleton, Binding, Parameters, Error, &Container);
			BOOL32 bFiltered = FALSE;
			if (bBuilt)
			{
				const INT32 WeightIndex = Parameters.FindIndex(EString(PE_TEXT("Weight")));
				Runtime.Update(0.1f);
				TArray<FAnimNotifyPlayerRef> Refs;
				Runtime.GetNotifyPlayerRefs(Refs, 1.0f);
				const BOOL32 bWeightZero = ((Refs.Num() == 1) ? TRUE : FALSE);
				Parameters.SetFloat(WeightIndex, 0.5f);
				Runtime.Update(0.1f);
				Refs.Empty();
				Runtime.GetNotifyPlayerRefs(Refs, 1.0f);
				const BOOL32 bWeightHalf = ((Refs.Num() == 2) ? TRUE : FALSE);
				Parameters.SetFloat(WeightIndex, 1.0f);
				Runtime.Update(0.1f);
				Refs.Empty();
				Runtime.GetNotifyPlayerRefs(Refs, 1.0f);
				const BOOL32 bWeightOne = ((Refs.Num() == 1) ? TRUE : FALSE);
				bFiltered = ((bWeightZero && bWeightHalf && bWeightOne) ? TRUE : FALSE);
				Runtime.Clear();
			}
			delete Graph;
			return (bBuilt && bFiltered) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimGraphNotify()
		{
			ESkeleton* SkeletonResource = new ESkeleton(EString(PE_TEXT("SanityGraphNotifySkeleton")));
			ESkeletonAnimation* AnimationResource = new ESkeletonAnimation(EString(PE_TEXT("SanityGraphNotifyAnimation")));
			if ((!BuildBlendSpaceRig(*SkeletonResource, *AnimationResource))
				|| (!AddTwoBoneClip(*AnimationResource, EString(PE_TEXT("ClipA")), 0.0f, 20.0f)))
			{
				delete SkeletonResource;
				delete AnimationResource;
				return FALSE;
			}
			if (ESkeletonAnimationClip* Clip = AnimationResource->GetAnimationClip(EString(PE_TEXT("ClipA"))))
			{
				FAnimNotifyEvent Event;
				Event.NotifyName = EString(PE_TEXT("GraphNotify"));
				Event.Time = 0.0f;
				Event.CachedNotify = EMemory::MakeShared<PCountingNotify>();
				Clip->Notifies.Add(Event);
			}
			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityGraphNotifySkeleton"))
				, EString(PE_TEXT("SanityGraphNotifySkeleton")));
			if (!SkeletonAsset.StorageResourceInternal([SkeletonResource]() -> ESkeleton* { return SkeletonResource; }))
			{
				delete AnimationResource;
				return FALSE;
			}
			ESkeletonAnimationAsset AnimationAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityGraphNotifyAnimation"))
				, EString(PE_TEXT("SanityGraphNotifyAnimation")));
			if (!AnimationAsset.StorageResourceInternal([AnimationResource]() -> ESkeletonAnimation* { return AnimationResource; }))
			{
				return FALSE;
			}

			const EString Json(PE_TEXT(
				"{\"Name\":\"SanityGraphNotify\",\"Animation\":\"SanityGraphNotifyAnimation\","
				"\"Parameters\":[],\"Nodes\":["
				"{\"Name\":\"A\",\"Type\":\"Sequence\",\"Clip\":\"ClipA\"},"
				"{\"Name\":\"Output\",\"Type\":\"Output\",\"Inputs\":[\"A\"]}],"
				"\"Output\":\"Output\"}"));
			EString Error;
			EAnimGraph* Graph = EAnimGraphManager::GetManagerSingleton()->BuildTransientAnimGraph(Json, Error);
			if (!Graph)
			{
				return FALSE;
			}
			PSkeletalMeshComponent Component;
			Component.SetSkeletonAsset(&SkeletonAsset);
			if ((!Component.SetAnimationAsset(&AnimationAsset)) || (!Component.SetAnimGraph(Graph)))
			{
				delete Graph;
				return FALSE;
			}
			PCountingNotify::Count = 0;
			const BOOL32 bUpdated = Component.GetAnimInstance()->Update(0.1f);
			const BOOL32 bNotified = (PCountingNotify::Count > 0) ? TRUE : FALSE;
			Component.ClearAnimGraph();
			delete Graph;
			return ((bUpdated) && (bNotified)) ? TRUE : FALSE;
		}

		BOOL32 CheckAnimationTickDomain(PWorld* InWorld)
		{
			if (!InWorld)
			{
				return FALSE;
			}
			PActor* Actor = new PActor();
			POBJ_DEBUGNAME_SET(Actor, PE_TEXT("AnimationTickProbeActor"));
			PAnimationTickProbeComponent* Probe = new PAnimationTickProbeComponent();
			Actor->SetRootComponent(Probe);
			// Deliberately not tickable: the animation phase must not depend on the actor gate.
			Actor->SetIsTickable(FALSE);
			InWorld->AddActor(Actor);

			InWorld->Tick(0.016f);
			const BOOL32 bFirstTick = (((Probe->AnimationTickCount == 1u) && (Probe->GameplayTickCount == 0u)) ? TRUE : FALSE);
			InWorld->Tick(0.016f);
			const BOOL32 bSecondTick = ((Probe->AnimationTickCount == 2u) ? TRUE : FALSE);

			InWorld->DestroyActor(Actor);
			InWorld->FlushPendingDestroy();
			return (bFirstTick && bSecondTick);
		}

		BOOL32 CheckBoneComponentRotationOrder()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityCompRotSkeleton")));
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			if ((!AddSkeletonBone(Skeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, RootChildren))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 10.0f, 0.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			TArray<EBoneTransform> Pose;
			FillPoseWithBindPose(Skeleton, Pose);
			Pose[0].Rotation = MakeQuaternion(Vector3::XVector(), EMath::DegreesToRadians(90.0f));
			Pose[1].Rotation = MakeQuaternion(Vector3::ZVector(), EMath::DegreesToRadians(90.0f));

			const Matrix4x4 Matrix = EAnimPoseMath::GetBoneComponentMatrix(Skeleton, Pose, 1);
			const Quaternion Expected = Quaternion::Normalize(ETransform::FromMatrix(Matrix).GetRotation_Local());
			const Quaternion Actual = EAnimPoseMath::GetBoneComponentRotation(Skeleton, Pose, 1);

			FBoneContainer Container;
			Container.Initialize(&Skeleton);
			const Quaternion ActualCompact = EAnimPoseMath::GetBoneComponentRotation(Container, Pose, 1);

			const Vector3 Probe(1.0f, 2.0f, 3.0f);
			const Vector3 ExpectedVec = QuaternionTransformVector(Expected, Probe);
			const Vector3 ActualVec = QuaternionTransformVector(Actual, Probe);
			const Vector3 CompactVec = QuaternionTransformVector(ActualCompact, Probe);
			return (IsVectorNearlyEqual(ExpectedVec, ActualVec, 1.0e-3f)
				&& IsVectorNearlyEqual(ExpectedVec, CompactVec, 1.0e-3f)) ? TRUE : FALSE;
		}

		BOOL32 CheckAdditiveRotationAndMontageAlpha()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityAddRotSkeleton")));
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			if ((!AddSkeletonBone(Skeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, RootChildren))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("Child")), Vector3(0.0f, 10.0f, 0.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			const Quaternion RefRot = MakeQuaternion(Vector3::XVector(), EMath::DegreesToRadians(90.0f));
			const Quaternion StepRot = MakeQuaternion(Vector3::ZVector(), EMath::DegreesToRadians(45.0f));
			const Quaternion SourceRot = Quaternion::Normalize(Quaternion::MultiplyQuaternion(RefRot, StepRot));
			Skeleton.GetBonePart()[1].DefaultRotation = RefRot;

			ESkeletonAnimation Animation(EString(PE_TEXT("SanityAddRotAnim")));
			auto MakeRotClip = [&Animation](const CHAR* InName, const Quaternion& InRot) -> BOOL32
			{
				const EString ClipName(InName);
				ESkeletonAnimationClip Clip(ClipName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve Curve(EString(PE_TEXT("Child")));
				Curve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(0.0f, InRot));
				Curve.RotationKeys.Add(EBoneAnimationCurve::TRotationKey(30.0f, InRot));
				Clip.AnimationCurves.Add(Curve);
				return Animation.AddAnimationClip(Clip);
			};
			if ((!MakeRotClip(PE_TEXT("Base"), RefRot)) || (!MakeRotClip(PE_TEXT("Ref"), RefRot)) || (!MakeRotClip(PE_TEXT("Source"), SourceRot)))
			{
				return FALSE;
			}
			ESkeletonBinding Binding;
			if (!Binding.Bind(&Skeleton, &Animation))
			{
				return FALSE;
			}

			// Verify non-commuting additive delta recovers Source when Base == Reference.
			EAnimationClipPlayer BasePlayer;
			BasePlayer.SetClip(Animation.GetAnimationClip(0), 0);
			EAnimationClipPlayer RefPlayer;
			RefPlayer.SetClip(Animation.GetAnimationClip(1), 1);
			EAnimationClipPlayer SourcePlayer;
			SourcePlayer.SetClip(Animation.GetAnimationClip(2), 2);
			FAnimGraphInstance Graph;
			Graph.SetBoneNum(Skeleton.GetBoneCount());
			const INT32 BasePoseIdx = Graph.AllocatePose();
			const INT32 AddPoseIdx = Graph.AllocatePose();
			const INT32 OutPoseIdx = Graph.AllocatePose();
			FAnimNode_SequencePlayer BaseNode;
			BaseNode.Initialize(BasePlayer, Binding);
			BaseNode.SetPoseIndex(BasePoseIdx);
			FAnimNode_AdditiveSequencePlayer AddNode;
			AddNode.Initialize(SourcePlayer, RefPlayer, Binding);
			AddNode.SetPoseIndex(AddPoseIdx);
			FAnimNode_ApplyAdditive ApplyNode;
			ApplyNode.SetPoseIndex(OutPoseIdx);
			ApplyNode.SetInputPoseIndices(BasePoseIdx, AddPoseIdx);
			TArray<FLOAT> Mask;
			Mask.Add(0.0f);
			Mask.Add(1.0f);
			ApplyNode.SetBoneWeights(Mask);
			ApplyNode.SetWeight(1.0f);
			Graph.AddNode(&BaseNode);
			Graph.AddNode(&AddNode);
			Graph.AddNode(&ApplyNode);
			Graph.SetOutputPoseIndex(OutPoseIdx);

			FAnimEvaluateContext Context;
			Context.Skeleton = &Skeleton;
			Context.Binding = &Binding;
			const FAnimPose& AddOut = Graph.Evaluate(Context);
			const Vector3 Probe(1.0f, 2.0f, 3.0f);
			if (!IsVectorNearlyEqual(QuaternionTransformVector(AddOut.LocalTransforms[1].Rotation, Probe)
				, QuaternionTransformVector(SourceRot, Probe), 1.0e-3f))
			{
				return FALSE;
			}

			// Verify additive montage scales rotation by Alpha (LayerWeight * BoneMaskWeight = 0.5).
			EAnimMontage Montage;
			Montage.Name = EString(PE_TEXT("SanityAddMontage"));
			EAnimMontageSection Section;
			Section.Name = EString(PE_TEXT("AddSec"));
			Section.ClipName = EString(PE_TEXT("Source"));
			Section.SlotName = EString(PE_TEXT("Default"));
			Section.LoopMode = EAnimationLoopMode::ANIMATION_LOOP_REPEAT;
			Section.BlendInSeconds = 0.001f;
			Section.BlendOutSeconds = 0.1f;
			Section.bAdditive = TRUE;
			Section.BoneMask.BoneNames.Add(EString(PE_TEXT("Child")));
			Section.BoneMask.Weight = 0.5f;
			Montage.Sections.Add(Section);
			if ((!Montage.RebuildMappings()) || (!Montage.IsValid()))
			{
				return FALSE;
			}
			EAnimMontageInstance MontageInst;
			if (!MontageInst.SetMontage(&Montage, Section.Name, &Skeleton, &Animation, 1.0f))
			{
				return FALSE;
			}
			MontageInst.Update(0.05f);
			FAnimPose MontagePose;
			MontagePose.ResetToDefault(Skeleton);
			if (!MontageInst.Evaluate(Binding, MontagePose))
			{
				return FALSE;
			}
			const Quaternion ExpectedHalf = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
				RefRot, MakeQuaternion(Vector3::ZVector(), EMath::DegreesToRadians(22.5f))));
			return IsVectorNearlyEqual(QuaternionTransformVector(MontagePose.LocalTransforms[1].Rotation, Probe)
				, QuaternionTransformVector(ExpectedHalf, Probe), 1.0e-3f);
		}

		BOOL32 CheckFabrikAntiparallelPole()
		{
			ESkeleton Skeleton(EString(PE_TEXT("SanityFabrikAntiPoleSkeleton")));
			TArray<SHORT> C0; C0.Add(1);
			TArray<SHORT> C1; C1.Add(2);
			if ((!AddSkeletonBone(Skeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, C0))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("Mid")), Vector3(0.0f, 10.0f, 0.0f), 0, C1))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("End")), Vector3(0.0f, 10.0f, 0.0f), 1, TArray<SHORT>())))
			{
				return FALSE;
			}
			TArray<EBoneTransform> Pose;
			FillPoseWithBindPose(Skeleton, Pose);
			// Pre-bend strictly toward +Y with root->target along +Z so CurrentDirection is +Y
			// while PoleLocation is -Y (exact antiparallel, Dot == -1).
			Pose[0].Rotation = MakeQuaternion(Vector3::XVector(), EMath::DegreesToRadians(45.0f));
			Pose[1].Rotation = MakeQuaternion(Vector3::XVector(), EMath::DegreesToRadians(90.0f));

			FFabrikSettings Settings;
			Settings.ChainBoneIndices.Add(0);
			Settings.ChainBoneIndices.Add(1);
			Settings.ChainBoneIndices.Add(2);
			Settings.TargetLocation = Vector3(0.0f, 0.0f, 14.0f);
			Settings.PoleLocation = Vector3(0.0f, -10.0f, 7.0f);
			Settings.bUsePole = TRUE;
			Settings.Iterations = 16;
			Settings.Tolerance = 0.05f;
			FFabrikResult Result;
			if ((!FFabrikSolver::Solve(Skeleton, Pose, Settings, Result)) || (!Result.bSolved))
			{
				return FALSE;
			}
			TArray<EBoneTransform> SolvedPose = Pose;
			SolvedPose[0].Rotation = Result.LocalRotations[0];
			SolvedPose[1].Rotation = Result.LocalRotations[1];
			const Vector3 MidPos = EAnimPoseMath::GetBoneComponentPosition(Skeleton, SolvedPose, 1);
			const Vector3 EndPos = EAnimPoseMath::GetBoneComponentPosition(Skeleton, SolvedPose, 2);
			return (((EndPos - Settings.TargetLocation).Length() <= 0.5f) && (MidPos.y < -1.0f)) ? TRUE : FALSE;
		}

		BOOL32 CheckPhase1SafetyGuards()
		{
			// 1. One-shot ClipPlayer must not finish on a zero-delta advance at t=0.
			ESkeletonAnimationClip Clip(EString(PE_TEXT("OneShotClip")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve Curve(EString(PE_TEXT("Root")));
			Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
			Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(0.0f, 0.0f, 10.0f)));
			Clip.AnimationCurves.Add(Curve);
			EAnimationClipPlayer Player;
			Player.SetClip(&Clip, 0);
			Player.SetLoopMode(EAnimationLoopMode::ANIMATION_LOOP_ONCE);
			Player.Play();
			Player.Advance(0.0f);
			if ((!Player.IsPlaying()) || (Player.HasFinished()))
			{
				return FALSE;
			}

			// 2. Self-assignment must not wipe curve/clip data.
			EBoneAnimationCurve& CurveRef = Curve;
			Curve = CurveRef;
			ESkeletonAnimationClip& ClipRef = Clip;
			Clip = ClipRef;
			if ((Curve.PositionKeys.Num() != 2) || (Clip.AnimationCurves.Num() != 1))
			{
				return FALSE;
			}

			// 3. EAnimBlendSpace rejects NaN sample/bounds.
			const FLOAT NaNValue = std::numeric_limits<FLOAT>::quiet_NaN();
			EAnimBlendSpace NaNSpace;
			NaNSpace.Name = EString(PE_TEXT("NaNSpace"));
			NaNSpace.AnimationAssetName = EString(PE_TEXT("Anim"));
			NaNSpace.MinX = 0.0f;
			NaNSpace.MaxX = 1.0f;
			EAnimBlendSpaceSample Sample;
			Sample.ClipName = EString(PE_TEXT("C"));
			Sample.X = NaNValue;
			NaNSpace.Samples.Add(Sample);
			if (NaNSpace.IsValid())
			{
				return FALSE;
			}

			// 4. ESkeleton::RemoveBoneElement removes subtree and keeps BoneMapping consistent.
			ESkeleton Skeleton(EString(PE_TEXT("SanityRemoveBoneSkeleton")));
			TArray<SHORT> RootC; RootC.Add(1); RootC.Add(3);
			TArray<SHORT> AC; AC.Add(2);
			if ((!AddSkeletonBone(Skeleton, EString(PE_TEXT("Root")), Vector3::Zero(), -1, RootC))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("A")), Vector3(1.0f, 0.0f, 0.0f), 0, AC))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("B")), Vector3(2.0f, 0.0f, 0.0f), 1, TArray<SHORT>()))
				|| (!AddSkeletonBone(Skeleton, EString(PE_TEXT("C")), Vector3(3.0f, 0.0f, 0.0f), 0, TArray<SHORT>())))
			{
				return FALSE;
			}
			if (!Skeleton.RemoveBoneElement(EString(PE_TEXT("A"))))
			{
				return FALSE;
			}
			if ((!Skeleton.IsResourceValid()) || (Skeleton.GetBoneCount() != 2)
				|| (Skeleton.GetBoneIndex(EString(PE_TEXT("Root"))) != 0u)
				|| (Skeleton.GetBoneIndex(EString(PE_TEXT("C"))) != 1u)
				|| (Skeleton.GetBonePart()[1].Parent != 0))
			{
				return FALSE;
			}
			return TRUE;
		}

		BOOL32 CheckNotifyFilteringReentrancyAndMontageBlendOut()
		{
			ESkeleton* SkeletonResource = new ESkeleton(EString(PE_TEXT("SanityNotifyPhase1Skeleton")));
			if (!AddSkeletonBone(*SkeletonResource, EString(PE_TEXT("Root")), Vector3::Zero(), -1, TArray<SHORT>()))
			{
				delete SkeletonResource;
				return FALSE;
			}
			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityNotifyPhase1Skeleton"))
				, EString(PE_TEXT("SanityNotifyPhase1Skeleton")));
			if (!SkeletonAsset.StorageResourceInternal([SkeletonResource]() -> ESkeleton* { return SkeletonResource; }))
			{
				return FALSE;
			}

			ESkeletonAnimationClip Clip(EString(PE_TEXT("NotifyClip")));
			Clip.Duration = 30.0f;
			Clip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve Curve(EString(PE_TEXT("Root")));
			Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
			Curve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(0.0f, 0.0f, 10.0f)));
			Clip.AnimationCurves.Add(Curve);

			// Listener-only state notify (no CachedNotify) + instant notify near end + mid-clip instant notify.
			FAnimNotifyEvent StateEvent;
			StateEvent.NotifyName = EString(PE_TEXT("HitWindow"));
			StateEvent.Time = 0.2f;
			StateEvent.StateDuration = 0.3f;
			StateEvent.bIsState = TRUE;
			Clip.Notifies.Add(StateEvent);

			FAnimNotifyEvent MidInstant;
			MidInstant.NotifyName = EString(PE_TEXT("MidHit"));
			MidInstant.Time = 0.5f;
			MidInstant.bIsState = FALSE;
			Clip.Notifies.Add(MidInstant);

			FAnimNotifyEvent EndInstant;
			EndInstant.NotifyName = EString(PE_TEXT("EndHit"));
			EndInstant.Time = 0.95f;
			EndInstant.bIsState = FALSE;
			Clip.Notifies.Add(EndInstant);

			ESkeletonAnimation* AnimationResource = new ESkeletonAnimation(EString(PE_TEXT("SanityNotifyPhase1Anim")));
			if (!AnimationResource->AddAnimationClip(Clip))
			{
				delete AnimationResource;
				return FALSE;
			}
			ESkeletonAnimationAsset AnimationAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityNotifyPhase1Anim"))
				, EString(PE_TEXT("SanityNotifyPhase1Anim")));
			if (!AnimationAsset.StorageResourceInternal([AnimationResource]() -> ESkeletonAnimation* { return AnimationResource; }))
			{
				return FALSE;
			}

			PSkeletalMeshComponent Component;
			Component.SetSkeletonAsset(&SkeletonAsset);
			if (!Component.SetAnimationAsset(&AnimationAsset))
			{
				return FALSE;
			}
			EAnimInstance* Instance = Component.GetAnimInstance();
			if (!Instance)
			{
				return FALSE;
			}

			INT32 StateInstantCount = 0;
			INT32 StateBeginCount = 0;
			INT32 StateEndCount = 0;
			INT32 MidInstantCount = 0;
			INT32 EndInstantCount = 0;
			BOOL32 bTriggerReentrantStop = FALSE;
			Instance->OnAnimNotify.Add([&](const FAnimNotifyEvent& InEvent, EAnimNotifyPhase InPhase) -> void
			{
				if (InEvent.NotifyName == EString(PE_TEXT("HitWindow")))
				{
					if (InPhase == EAnimNotifyPhase::Instant)
					{
						StateInstantCount += 1;
					}
					if (InPhase == EAnimNotifyPhase::StateBegin)
					{
						StateBeginCount += 1;
					}
					if (InPhase == EAnimNotifyPhase::StateEnd)
					{
						StateEndCount += 1;
						if (bTriggerReentrantStop)
						{
							bTriggerReentrantStop = FALSE;
							Instance->Stop();
						}
					}
				}
				else if ((InEvent.NotifyName == EString(PE_TEXT("MidHit"))) && (InPhase == EAnimNotifyPhase::Instant))
				{
					MidInstantCount += 1;
				}
				else if ((InEvent.NotifyName == EString(PE_TEXT("EndHit"))) && (InPhase == EAnimNotifyPhase::Instant))
				{
					EndInstantCount += 1;
				}
			});

			// A: State notify must NOT fire Instant, must fire Begin/End even without CachedNotify,
			// and re-entrant Stop() inside StateEnd must not recurse.
			Instance->Play(0, FALSE, 1.0f, 0.0f);
			Instance->Update(0.25f);
			bTriggerReentrantStop = TRUE;
			Instance->Update(0.35f);
			if ((StateInstantCount != 0) || (StateBeginCount != 1) || (StateEndCount != 1))
			{
				return FALSE;
			}

			// B: Reverse REPEAT wrap across 0 (0.05 -> 0.90) must fire EndHit (0.95) and NOT MidHit (0.5).
			MidInstantCount = 0;
			EndInstantCount = 0;
			Instance->Play(0, TRUE, -1.0f, 0.0f);
			Instance->SetPositionSeconds(0.05f);
			Instance->Update(0.15f);
			if ((EndInstantCount != 1) || (MidInstantCount != 0))
			{
				return FALSE;
			}
			Instance->Stop();

			// C: One-shot montage instant notify near end must fire ONCE, not every frame during blend-out.
			EAnimMontage Montage;
			Montage.Name = EString(PE_TEXT("SanityBlendOutNotifyMontage"));
			EAnimMontageSection Section;
			Section.Name = EString(PE_TEXT("Swing"));
			Section.ClipName = Clip.ClipName;
			Section.SlotName = EString(PE_TEXT("Default"));
			Section.LoopMode = EAnimationLoopMode::ANIMATION_LOOP_ONCE;
			Section.PlayRate = 1.0f;
			Section.BlendInSeconds = 0.01f;
			Section.BlendOutSeconds = 0.5f;
			Montage.Sections.Add(Section);
			if ((!Montage.RebuildMappings()) || (!Montage.IsValid()))
			{
				return FALSE;
			}
			EndInstantCount = 0;
			if (!Instance->PlayMontage(&Montage, Section.Name, 1.0f))
			{
				return FALSE;
			}
			Instance->Update(0.8f);
			Instance->Update(0.25f); // completes at 1.0s -> enters blend-out, fires EndHit once
			Instance->Update(0.1f);  // blending out -> must NOT re-fire EndHit
			Instance->Update(0.1f);  // blending out -> must NOT re-fire EndHit
			if (EndInstantCount != 1)
			{
				return FALSE;
			}
			Instance->Stop();
			return TRUE;
		}

		/*
		* Steady-state hot paths must not allocate. Every helper below is warmed up once so its
		* buffers are sized, then the thread allocation counter is reset and the same call is
		* repeated. MSVC debug-iterator container proxies are excluded (see EMemoryStats).
		*/
		BOOL32 CheckAnimationHotPathAllocations()
		{
			const INT32 Iterations = 8;

			// Retarget: source/target component matrices, bindings and output buffer are cached.
			ESkeleton RetargetSource(EString(PE_TEXT("SanityHotPathRetargetSource")));
			ESkeleton RetargetTarget(EString(PE_TEXT("SanityHotPathRetargetTarget")));
			TArray<SHORT> ChainChildren;
			ChainChildren.Add(1);
			TArray<SHORT> TipChildren;
			TipChildren.Add(2);
			if ((!AddSkeletonBone(RetargetSource, EString(PE_TEXT("Root")), Vector3::Zero(), -1, ChainChildren))
				|| (!AddSkeletonBone(RetargetSource, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 10.0f), 0, TipChildren))
				|| (!AddSkeletonBone(RetargetSource, EString(PE_TEXT("Tip")), Vector3(0.0f, 0.0f, 10.0f), 1, TArray<SHORT>()))
				|| (!AddSkeletonBone(RetargetTarget, EString(PE_TEXT("Root")), Vector3::Zero(), -1, ChainChildren))
				|| (!AddSkeletonBone(RetargetTarget, EString(PE_TEXT("Child")), Vector3(0.0f, 0.0f, 20.0f), 0, TipChildren))
				|| (!AddSkeletonBone(RetargetTarget, EString(PE_TEXT("Tip")), Vector3(0.0f, 0.0f, 20.0f), 1, TArray<SHORT>())))
			{
				return FALSE;
			}
			EAnimRetarget RetargetDefinition;
			AddRetargetMap(RetargetDefinition, EString(PE_TEXT("Root")), EString(PE_TEXT("Root")));
			AddRetargetMap(RetargetDefinition, EString(PE_TEXT("Child")), EString(PE_TEXT("Child")));
			AddRetargetMap(RetargetDefinition, EString(PE_TEXT("Tip")), EString(PE_TEXT("Tip")));
			FAnimRetargeter Retargeter;
			EString RetargetError;
			if (!Retargeter.Build(RetargetSource, RetargetTarget, RetargetDefinition, RetargetError))
			{
				return FALSE;
			}
			TArray<EBoneTransform> RetargetSourcePose;
			TArray<EBoneTransform> RetargetTargetPose;
			FillPoseWithBindPose(RetargetSource, RetargetSourcePose);
			if ((!Retargeter.RetargetPose(RetargetSourcePose, RetargetTargetPose))
				|| (!Retargeter.RetargetPose(RetargetSourcePose, RetargetTargetPose)))
			{
				return FALSE;
			}
			EMemoryStats::ResetThreadAllocationCount();
			for (INT32 Iteration = 0; Iteration < Iterations; Iteration++)
			{
				RetargetSourcePose[1].Rotation = Quaternion::Normalize(
					MakeQuaternion(Vector3::YVector(), 0.1f * static_cast<FLOAT>(Iteration)));
				if (!Retargeter.RetargetPose(RetargetSourcePose, RetargetTargetPose))
				{
					return FALSE;
				}
			}
			if (EMemoryStats::GetThreadNonProxyAllocationCount() != 0u)
			{
				PE_LOG_ERROR(EString(PE_TEXT("HotPath retarget allocations: "))
					+ ToString(EMemoryStats::GetThreadNonProxyAllocationCount()));
				return FALSE;
			}

			// IK: compact TwoBone and FABRIK reuse their stack/scratch state.
			ESkeleton IKSkeleton(EString(PE_TEXT("SanityHotPathIKSkeleton")));
			if (!BuildFourBoneChain(IKSkeleton))
			{
				return FALSE;
			}
			TArray<EBoneTransform> IKPose;
			FillPoseWithBindPose(IKSkeleton, IKPose);
			FBoneContainer IKContainer;
			IKContainer.Initialize(&IKSkeleton);
			FTwoBoneIKSettings TwoBoneSettings;
			TwoBoneSettings.UpperBoneIndex = 0;
			TwoBoneSettings.LowerBoneIndex = 1;
			TwoBoneSettings.EndBoneIndex = 2;
			TwoBoneSettings.TargetLocation = Vector3(2.0f, 0.0f, 12.0f);
			TwoBoneSettings.PoleLocation = Vector3(0.0f, 10.0f, 0.0f);
			FTwoBoneIKResult TwoBoneResult;
			if (!FTwoBoneIKSolver::Solve(IKContainer, IKSkeleton, IKPose, TwoBoneSettings, TwoBoneResult))
			{
				return FALSE;
			}
			FFabrikSettings FabrikSettings;
			FabrikSettings.ChainBoneIndices.Add(0);
			FabrikSettings.ChainBoneIndices.Add(1);
			FabrikSettings.ChainBoneIndices.Add(2);
			FabrikSettings.ChainBoneIndices.Add(3);
			FabrikSettings.TargetLocation = Vector3(5.0f, 0.0f, 20.0f);
			FabrikSettings.Iterations = 8;
			FFabrikResult FabrikResult;
			if (!FFabrikSolver::Solve(IKContainer, IKSkeleton, IKPose, FabrikSettings, FabrikResult))
			{
				return FALSE;
			}
			EMemoryStats::ResetThreadAllocationCount();
			for (INT32 Iteration = 0; Iteration < Iterations; Iteration++)
			{
				TwoBoneSettings.TargetLocation = Vector3(1.0f + Iteration, 0.0f, 12.0f);
				FabrikSettings.TargetLocation = Vector3(4.0f + Iteration, 0.0f, 20.0f);
				if ((!FTwoBoneIKSolver::Solve(IKContainer, IKSkeleton, IKPose, TwoBoneSettings, TwoBoneResult))
					|| (!FFabrikSolver::Solve(IKContainer, IKSkeleton, IKPose, FabrikSettings, FabrikResult)))
				{
					return FALSE;
				}
			}
			if (EMemoryStats::GetThreadNonProxyAllocationCount() != 0u)
			{
				PE_LOG_ERROR(EString(PE_TEXT("HotPath IK allocations: "))
					+ ToString(EMemoryStats::GetThreadNonProxyAllocationCount()));
				return FALSE;
			}

			// Inertialization: Begin precomputes the offsets; Apply only evaluates the basis.
			FAnimPose InertiaSource;
			FAnimPose InertiaTarget;
			InertiaSource.Reset(3);
			InertiaTarget.Reset(3);
			InertiaSource.bValid = TRUE;
			InertiaTarget.bValid = TRUE;
			for (INT32 BoneIndex = 0; BoneIndex < 3; BoneIndex++)
			{
				InertiaSource.LocalTransforms[BoneIndex].Position = Vector3(0.0f, 0.0f, 5.0f);
				InertiaSource.LocalTransforms[BoneIndex].Rotation = Quaternion::Normalize(
					MakeQuaternion(Vector3::XVector(), 0.1f));
				InertiaTarget.LocalTransforms[BoneIndex].Position = Vector3(0.0f, 0.0f, 10.0f);
			}
			TArray<EBoneTransform> InertiaVelocity;
			InertiaVelocity.SetNum(3);
			FAnimInertializationBlend InertiaBlend;
			InertiaBlend.Begin(InertiaSource, InertiaTarget, InertiaVelocity, 0.2f);
			FAnimPose InertiaOut;
			InertiaBlend.Apply(InertiaTarget, InertiaOut);
			EMemoryStats::ResetThreadAllocationCount();
			for (INT32 Iteration = 0; Iteration < Iterations; Iteration++)
			{
				InertiaBlend.Advance(0.01f);
				InertiaBlend.Apply(InertiaTarget, InertiaOut);
			}
			if (EMemoryStats::GetThreadNonProxyAllocationCount() != 0u)
			{
				PE_LOG_ERROR(EString(PE_TEXT("HotPath inertialization allocations: "))
					+ ToString(EMemoryStats::GetThreadNonProxyAllocationCount()));
				return FALSE;
			}

			// Montage: compact evaluation reuses the layer/curve/scratch buffers.
			ESkeleton MontageSkeleton(EString(PE_TEXT("SanityHotPathMontageSkeleton")));
			ESkeletonAnimation MontageAnimation(EString(PE_TEXT("SanityHotPathMontageAnimation")));
			if (!BuildThreeBoneChain(MontageSkeleton))
			{
				return FALSE;
			}
			ESkeletonSlotGroup DefaultSlotGroup;
			DefaultSlotGroup.Name = EString(PE_TEXT("Default"));
			DefaultSlotGroup.SlotNames.Add(EString(PE_TEXT("Default")));
			MontageSkeleton.GetSlotGroups().Add(DefaultSlotGroup);
			ESkeletonAnimationClip MontageClip(EString(PE_TEXT("Move")));
			MontageClip.Duration = 30.0f;
			MontageClip.TicksPerSecond = 30.0f;
			EBoneAnimationCurve MontageBoneCurve(EString(PE_TEXT("Lower")));
			MontageBoneCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
			MontageBoneCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(0.0f, 0.0f, 10.0f)));
			MontageClip.AnimationCurves.Add(MontageBoneCurve);
			EFloatAnimationCurve MontageFloatCurve(EString(PE_TEXT("Weight")));
			MontageFloatCurve.Keys.Add(EFloatAnimationCurve::TKey(0.0f, 0.5f));
			MontageFloatCurve.Keys.Add(EFloatAnimationCurve::TKey(30.0f, 0.5f));
			MontageClip.FloatCurves.Add(MontageFloatCurve);
			if (!MontageAnimation.AddAnimationClip(MontageClip))
			{
				return FALSE;
			}
			ESkeletonBinding MontageBinding;
			if (!MontageBinding.Bind(&MontageSkeleton, &MontageAnimation))
			{
				return FALSE;
			}
			EAnimMontage Montage;
			Montage.Name = EString(PE_TEXT("SanityHotPathMontage"));
			Montage.SkeletonName = MontageSkeleton.GetSkeletonName();
			EAnimMontageSection MontageSection;
			MontageSection.Name = EString(PE_TEXT("Default"));
			MontageSection.ClipName = MontageClip.ClipName;
			MontageSection.SlotName = EString(PE_TEXT("Default"));
			MontageSection.LoopMode = EAnimationLoopMode::ANIMATION_LOOP_REPEAT;
			MontageSection.BlendInSeconds = 0.001f;
			MontageSection.BlendOutSeconds = 0.2f;
			Montage.Sections.Add(MontageSection);
			if ((!Montage.RebuildMappings()) || (!Montage.IsValid()))
			{
				return FALSE;
			}
			EAnimMontageInstance MontageInstance;
			if (!MontageInstance.SetMontage(&Montage, MontageSection.Name, &MontageSkeleton, &MontageAnimation))
			{
				return FALSE;
			}
			FBoneContainer MontageContainer;
			MontageContainer.Initialize(&MontageSkeleton);
			FAnimPose MontagePose;
			MontagePose.ResetToDefault(MontageSkeleton, MontageContainer);
			MontageInstance.Update(0.1f);
			if (!MontageInstance.Evaluate(MontageBinding, MontageContainer, MontagePose))
			{
				return FALSE;
			}
			EMemoryStats::ResetThreadAllocationCount();
			for (INT32 Iteration = 0; Iteration < Iterations; Iteration++)
			{
				MontagePose.ResetToDefault(MontageSkeleton, MontageContainer);
				MontageInstance.Update(0.1f);
				if (!MontageInstance.Evaluate(MontageBinding, MontageContainer, MontagePose))
				{
					return FALSE;
				}
			}
			if (EMemoryStats::GetThreadNonProxyAllocationCount() != 0u)
			{
				PE_LOG_ERROR(EString(PE_TEXT("HotPath montage allocations: "))
					+ ToString(EMemoryStats::GetThreadNonProxyAllocationCount()));
				return FALSE;
			}
			return TRUE;
		}

		BOOL32 CheckAnimationBuiltinGraphParity()
		{
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			TArray<SHORT> SpineChildren;
			SpineChildren.Add(2);
			ESkeleton* SkeletonResource = new ESkeleton(EString(PE_TEXT("SanityBuiltinGraphSkeleton")));
			if ((!AddSkeletonBone(*SkeletonResource, EString(PE_TEXT("Root")), Vector3::Zero(), -1, RootChildren))
				|| (!AddSkeletonBone(*SkeletonResource, EString(PE_TEXT("Spine")), Vector3(0.0f, 0.0f, 10.0f)
					, 0, SpineChildren))
				|| (!AddSkeletonBone(*SkeletonResource, EString(PE_TEXT("Head")), Vector3(0.0f, 0.0f, 10.0f)
					, 1, TArray<SHORT>())))
			{
				delete SkeletonResource;
				return FALSE;
			}
			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityBuiltinGraphSkeleton"))
				, EString(PE_TEXT("SanityBuiltinGraphSkeleton")));
			if (!SkeletonAsset.StorageResourceInternal([SkeletonResource]() -> ESkeleton* { return SkeletonResource; }))
			{
				return FALSE;
			}

			ESkeletonAnimation* AnimationResource = new ESkeletonAnimation(EString(PE_TEXT("SanityBuiltinGraphAnimation")));
			auto AddPositionClip = [&AnimationResource](const EString& InName, const Vector3& InRootStart
				, const Vector3& InRootEnd, const Vector3& InSpineStart, const Vector3& InSpineEnd
				, const Vector3& InHeadStart, const Vector3& InHeadEnd) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, InRootStart));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, InRootEnd));
				Clip.AnimationCurves.Add(RootCurve);
				EBoneAnimationCurve SpineCurve(EString(PE_TEXT("Spine")));
				SpineCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, InSpineStart));
				SpineCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, InSpineEnd));
				Clip.AnimationCurves.Add(SpineCurve);
				EBoneAnimationCurve HeadCurve(EString(PE_TEXT("Head")));
				HeadCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, InHeadStart));
				HeadCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, InHeadEnd));
				Clip.AnimationCurves.Add(HeadCurve);
				return AnimationResource->AddAnimationClip(Clip);
			};
			if ((!AddPositionClip(EString(PE_TEXT("BaseClip")), Vector3(0.0f, 0.0f, 0.0f)
					, Vector3(30.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 10.0f)
					, Vector3(0.0f, 0.0f, 20.0f), Vector3(0.0f, 0.0f, 10.0f)
					, Vector3(0.0f, 0.0f, 16.0f)))
				|| (!AddPositionClip(EString(PE_TEXT("LayerClip")), Vector3::Zero(), Vector3::Zero()
					, Vector3(0.0f, 0.0f, 20.0f), Vector3(0.0f, 0.0f, 40.0f)
					, Vector3(5.0f, 0.0f, 10.0f), Vector3(15.0f, 0.0f, 10.0f)))
				|| (!AddPositionClip(EString(PE_TEXT("AdditiveClip")), Vector3::Zero(), Vector3::Zero()
					, Vector3(0.0f, 0.0f, 30.0f), Vector3(0.0f, 0.0f, 30.0f)
					, Vector3(0.0f, 0.0f, 4.0f), Vector3(0.0f, 0.0f, 8.0f))))
			{
				delete AnimationResource;
				return FALSE;
			}
			ESkeletonAnimationAsset AnimationAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityBuiltinGraphAnimation"))
				, EString(PE_TEXT("SanityBuiltinGraphAnimation")));
			if (!AnimationAsset.StorageResourceInternal([AnimationResource]() -> ESkeletonAnimation* { return AnimationResource; }))
			{
				return FALSE;
			}

			EAnimMontage Montage;
			Montage.Name = EString(PE_TEXT("SanityBuiltinGraphMontage"));
			EAnimMontageSection Section;
			Section.Name = EString(PE_TEXT("Attack"));
			Section.ClipName = EString(PE_TEXT("LayerClip"));
			Section.SlotName = EString(PE_TEXT("UpperBody"));
			Section.LoopMode = EAnimationLoopMode::ANIMATION_LOOP_ONCE;
			Section.PlayRate = 1.0f;
			Section.BlendInSeconds = 0.01f;
			Section.BlendOutSeconds = 0.01f;
			Section.BoneMask.BoneNames.Add(EString(PE_TEXT("Head")));
			Section.BoneMask.Weight = 1.0f;
			Montage.Sections.Add(Section);
			if ((!Montage.RebuildMappings()) || (!Montage.IsValid()))
			{
				return FALSE;
			}

			PSkeletalMeshComponent FixedComponent;
			PSkeletalMeshComponent BuiltinComponent;
			FixedComponent.SetSkeletonAsset(&SkeletonAsset);
			BuiltinComponent.SetSkeletonAsset(&SkeletonAsset);
			if ((!FixedComponent.SetAnimationAsset(&AnimationAsset))
				|| (!BuiltinComponent.SetAnimationAsset(&AnimationAsset)))
			{
				return FALSE;
			}
			EAnimInstance* FixedInstance = FixedComponent.GetAnimInstance();
			EAnimInstance* BuiltinInstance = BuiltinComponent.GetAnimInstance();
			if ((!FixedInstance) || (!BuiltinInstance))
			{
				return FALSE;
			}
			FixedInstance->SetBuiltinGraphEnabled(FALSE);
			BuiltinInstance->SetBuiltinGraphEnabled(TRUE);

			const TArray<EString> LayerBones = { EString(PE_TEXT("Spine")), EString(PE_TEXT("Head")) };
			const TArray<EString> AdditiveBones = { EString(PE_TEXT("Head")) };
			auto SetupInstance = [&](EAnimInstance& InInstance) -> BOOL32
			{
				if (!InInstance.Play(EString(PE_TEXT("BaseClip"))))
				{
					return FALSE;
				}
				if (!InInstance.SetAnimationLayer(EString(PE_TEXT("LayerClip")), LayerBones, 0.6f))
				{
					return FALSE;
				}
				if (!InInstance.SetAdditiveAnimationLayer(EString(PE_TEXT("AdditiveClip"))
					, EString(PE_TEXT("BaseClip")), AdditiveBones, 0.4f))
				{
					return FALSE;
				}
				InInstance.SetAimOffsetBone(EString(PE_TEXT("Spine")));
				InInstance.SetAimOffsetChainLength(2);
				InInstance.SetAimOffsetEnabled(TRUE);
				InInstance.SetAimOffsetAngles(25.0f, 15.0f);
				InInstance.SetAimOffsetWeight(0.8f);
				return InInstance.PlayMontage(&Montage, EString(PE_TEXT("Attack")));
			};
			if ((!SetupInstance(*FixedInstance)) || (!SetupInstance(*BuiltinInstance)))
			{
				return FALSE;
			}

			for (INT32 Step = 0; Step < 12; Step++)
			{
				if ((!FixedInstance->Update(0.05f)) || (!BuiltinInstance->Update(0.05f)))
				{
					return FALSE;
				}
				const TArray<EBoneTransform>& FixedPose
					= FixedComponent.GetBoneMemoryPool().GetBoneRelativeTransforms();
				const TArray<EBoneTransform>& BuiltinPose
					= BuiltinComponent.GetBoneMemoryPool().GetBoneRelativeTransforms();
				if ((FixedPose.Num() != BuiltinPose.Num()) || (FixedPose.Num() <= 0))
				{
					return FALSE;
				}
				for (INT32 BoneIndex = 0; BoneIndex < FixedPose.Num(); BoneIndex++)
				{
					const EBoneTransform& A = FixedPose[BoneIndex];
					const EBoneTransform& B = BuiltinPose[BoneIndex];
					const FLOAT RotationDot = EMath::Abs((A.Rotation.x * B.Rotation.x)
						+ (A.Rotation.y * B.Rotation.y) + (A.Rotation.z * B.Rotation.z)
						+ (A.Rotation.w * B.Rotation.w));
					if ((IsVectorNearlyEqual(A.Position, B.Position, 1.0e-3f) == FALSE)
						|| (IsVectorNearlyEqual(A.Scaling, B.Scaling, 1.0e-3f) == FALSE)
						|| (RotationDot < 0.9999f))
					{
						PE_LOG_ERROR(EString(PE_TEXT("Builtin graph parity mismatch at step "))
							+ EString::FromInt(Step) + EString(PE_TEXT(" bone "))
							+ EString::FromInt(BoneIndex) + EString(PE_TEXT(" fixedPos="))
							+ EString::FromFloat(A.Position.x) + EString(PE_TEXT(","))
							+ EString::FromFloat(A.Position.y) + EString(PE_TEXT(","))
							+ EString::FromFloat(A.Position.z) + EString(PE_TEXT(" builtinPos="))
							+ EString::FromFloat(B.Position.x) + EString(PE_TEXT(","))
							+ EString::FromFloat(B.Position.y) + EString(PE_TEXT(","))
							+ EString::FromFloat(B.Position.z));
						return FALSE;
					}
				}
			}
			FixedComponent.StopAnimation();
			BuiltinComponent.StopAnimation();
			return TRUE;
		}

		BOOL32 CheckAnimationBuiltinGraphReconfigure()
		{
			TArray<SHORT> RootChildren;
			RootChildren.Add(1);
			TArray<SHORT> SpineChildren;
			SpineChildren.Add(2);
			ESkeleton* SkeletonResource = new ESkeleton(EString(PE_TEXT("SanityBuiltinReconfigureSkeleton")));
			if ((!AddSkeletonBone(*SkeletonResource, EString(PE_TEXT("Root")), Vector3::Zero(), -1, RootChildren))
				|| (!AddSkeletonBone(*SkeletonResource, EString(PE_TEXT("Spine")), Vector3(0.0f, 0.0f, 10.0f)
					, 0, SpineChildren))
				|| (!AddSkeletonBone(*SkeletonResource, EString(PE_TEXT("Head")), Vector3(0.0f, 0.0f, 10.0f)
					, 1, TArray<SHORT>())))
			{
				delete SkeletonResource;
				return FALSE;
			}
			ESkeletonAsset SkeletonAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityBuiltinReconfigureSkeleton"))
				, EString(PE_TEXT("SanityBuiltinReconfigureSkeleton")));
			if (!SkeletonAsset.StorageResourceInternal([SkeletonResource]() -> ESkeleton* { return SkeletonResource; }))
			{
				return FALSE;
			}

			auto AddClip = [](ESkeletonAnimation& InAnimation, const EString& InClipName
				, FLOAT InSpineEnd, FLOAT InHeadStart, FLOAT InHeadEnd) -> BOOL32
			{
				ESkeletonAnimationClip Clip(InClipName);
				Clip.Duration = 30.0f;
				Clip.TicksPerSecond = 30.0f;
				EBoneAnimationCurve RootCurve(EString(PE_TEXT("Root")));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3::Zero()));
				RootCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3::Zero()));
				Clip.AnimationCurves.Add(RootCurve);
				EBoneAnimationCurve SpineCurve(EString(PE_TEXT("Spine")));
				SpineCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, 10.0f)));
				SpineCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(0.0f, 0.0f, InSpineEnd)));
				Clip.AnimationCurves.Add(SpineCurve);
				EBoneAnimationCurve HeadCurve(EString(PE_TEXT("Head")));
				HeadCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(0.0f, Vector3(0.0f, 0.0f, InHeadStart)));
				HeadCurve.PositionKeys.Add(EBoneAnimationCurve::TPositionKey(30.0f, Vector3(0.0f, 0.0f, InHeadEnd)));
				Clip.AnimationCurves.Add(HeadCurve);
				return InAnimation.AddAnimationClip(Clip);
			};
			auto BuildAnimationAsset = [&AddClip](ESkeletonAnimationAsset& OutAsset
				, const EString& InName, FLOAT InHeadBaseEnd, FLOAT InHeadLayerEnd
				, FLOAT InHeadAdditiveEnd) -> BOOL32
			{
				ESkeletonAnimation* Resource = new ESkeletonAnimation(InName);
				if ((!AddClip(*Resource, EString(PE_TEXT("BaseClip")), 20.0f, 10.0f, InHeadBaseEnd))
					|| (!AddClip(*Resource, EString(PE_TEXT("LayerClip")), 40.0f, 5.0f, InHeadLayerEnd))
					|| (!AddClip(*Resource, EString(PE_TEXT("AdditiveClip")), 30.0f, 4.0f, InHeadAdditiveEnd)))
				{
					delete Resource;
					return FALSE;
				}
				if (!OutAsset.StorageResourceInternal([Resource]() -> ESkeletonAnimation* { return Resource; }))
				{
					return FALSE;
				}
				return TRUE;
			};

			ESkeletonAnimationAsset AnimationAssetA(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityBuiltinReconfigureA"))
				, EString(PE_TEXT("SanityBuiltinReconfigureA")));
			ESkeletonAnimationAsset AnimationAssetB(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityBuiltinReconfigureB"))
				, EString(PE_TEXT("SanityBuiltinReconfigureB")));
			if ((!BuildAnimationAsset(AnimationAssetA, EString(PE_TEXT("SanityBuiltinReconfigureAnimA")), 16.0f, 15.0f, 8.0f))
				|| (!BuildAnimationAsset(AnimationAssetB, EString(PE_TEXT("SanityBuiltinReconfigureAnimB")), 26.0f, 55.0f, 38.0f)))
			{
				return FALSE;
			}

			PSkeletalMeshComponent FixedComponent;
			PSkeletalMeshComponent BuiltinComponent;
			FixedComponent.SetSkeletonAsset(&SkeletonAsset);
			BuiltinComponent.SetSkeletonAsset(&SkeletonAsset);
			if ((!FixedComponent.SetAnimationAsset(&AnimationAssetA))
				|| (!BuiltinComponent.SetAnimationAsset(&AnimationAssetA)))
			{
				return FALSE;
			}
			EAnimInstance* FixedInstance = FixedComponent.GetAnimInstance();
			EAnimInstance* BuiltinInstance = BuiltinComponent.GetAnimInstance();
			if ((!FixedInstance) || (!BuiltinInstance))
			{
				return FALSE;
			}
			FixedInstance->SetBuiltinGraphEnabled(FALSE);
			BuiltinInstance->SetBuiltinGraphEnabled(TRUE);
			const TArray<EString> LayerBones = { EString(PE_TEXT("Spine")), EString(PE_TEXT("Head")) };
			const TArray<EString> AdditiveBones = { EString(PE_TEXT("Head")) };
			auto SetupInstance = [&](EAnimInstance& InInstance) -> BOOL32
			{
				if (!InInstance.Play(EString(PE_TEXT("BaseClip"))))
				{
					return FALSE;
				}
				if (!InInstance.SetAnimationLayer(EString(PE_TEXT("LayerClip")), LayerBones, 1.0f))
				{
					return FALSE;
				}
				return InInstance.SetAdditiveAnimationLayer(EString(PE_TEXT("AdditiveClip"))
					, EString(PE_TEXT("BaseClip")), AdditiveBones, 0.5f);
			};
			if ((!SetupInstance(*FixedInstance)) || (!SetupInstance(*BuiltinInstance)))
			{
				return FALSE;
			}
			auto ComparePoses = [](const TArray<EBoneTransform>& InA, const TArray<EBoneTransform>& InB) -> BOOL32
			{
				if ((InA.Num() != InB.Num()) || (InA.Num() <= 0))
				{
					return FALSE;
				}
				for (INT32 BoneIndex = 0; BoneIndex < InA.Num(); BoneIndex++)
				{
					const EBoneTransform& A = InA[BoneIndex];
					const EBoneTransform& B = InB[BoneIndex];
					const FLOAT RotationDot = EMath::Abs((A.Rotation.x * B.Rotation.x)
						+ (A.Rotation.y * B.Rotation.y) + (A.Rotation.z * B.Rotation.z)
						+ (A.Rotation.w * B.Rotation.w));
					if ((IsVectorNearlyEqual(A.Position, B.Position, 1.0e-3f) == FALSE)
						|| (IsVectorNearlyEqual(A.Scaling, B.Scaling, 1.0e-3f) == FALSE)
						|| (RotationDot < 0.9999f))
					{
						return FALSE;
					}
				}
				return TRUE;
			};
			for (INT32 Step = 0; Step < 4; Step++)
			{
				if ((!FixedInstance->Update(0.05f)) || (!BuiltinInstance->Update(0.05f)))
				{
					return FALSE;
				}
			}
			const TArray<EBoneTransform>& PoseBeforeSwitch
				= FixedComponent.GetBoneMemoryPool().GetBoneRelativeTransforms();
			if ((PoseBeforeSwitch.Num() < 3)
				|| (ComparePoses(PoseBeforeSwitch, BuiltinComponent.GetBoneMemoryPool().GetBoneRelativeTransforms()) == FALSE))
			{
				return FALSE;
			}
			const Vector3 HeadBeforeSwitch = PoseBeforeSwitch[2].Position;

			if ((!FixedComponent.SetAnimationAsset(&AnimationAssetB))
				|| (!BuiltinComponent.SetAnimationAsset(&AnimationAssetB)))
			{
				return FALSE;
			}
			for (INT32 Step = 0; Step < 4; Step++)
			{
				if ((!FixedInstance->Update(0.05f)) || (!BuiltinInstance->Update(0.05f)))
				{
					return FALSE;
				}
			}
			const TArray<EBoneTransform>& FixedPoseAfterSwitch
				= FixedComponent.GetBoneMemoryPool().GetBoneRelativeTransforms();
			const TArray<EBoneTransform>& BuiltinPoseAfterSwitch
				= BuiltinComponent.GetBoneMemoryPool().GetBoneRelativeTransforms();
			if ((FixedPoseAfterSwitch.Num() < 3)
				|| (ComparePoses(FixedPoseAfterSwitch, BuiltinPoseAfterSwitch) == FALSE)
				|| (IsVectorNearlyEqual(FixedPoseAfterSwitch[2].Position, HeadBeforeSwitch, 1.0f) != FALSE))
			{
				return FALSE;
			}

			FixedInstance->SetAnimationBoneLODDepth(1);
			BuiltinInstance->SetAnimationBoneLODDepth(1);
			for (INT32 Step = 0; Step < 4; Step++)
			{
				if ((!FixedInstance->Update(0.05f)) || (!BuiltinInstance->Update(0.05f)))
				{
					return FALSE;
				}
			}
			if (ComparePoses(FixedComponent.GetBoneMemoryPool().GetBoneRelativeTransforms()
				, BuiltinComponent.GetBoneMemoryPool().GetBoneRelativeTransforms()) == FALSE)
			{
				return FALSE;
			}
			FixedComponent.StopAnimation();
			BuiltinComponent.StopAnimation();
			return TRUE;
		}

		BOOL32 CheckAnimationAssetLeaseLifetime()
		{
			EAnimGraphManager::EAnimGraphAssetManager Manager;
			EAnimGraphAsset* AssetA = new EAnimGraphAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("LeaseA"))
#if ENGINE_EDITOR_ONLY
				, EString(PE_TEXT("LeaseA"))
#endif
			);
			EAnimGraphAsset* AssetB = new EAnimGraphAsset(EString(PE_TEXT("Sanity")), EString(PE_TEXT("LeaseB"))
#if ENGINE_EDITOR_ONLY
				, EString(PE_TEXT("LeaseB"))
#endif
			);
			const EString KeyA(PE_TEXT("SanityLeaseKeyA"));
			if (Manager.Add(KeyA, AssetA, FALSE) == 0u)
			{
				delete AssetA;
				delete AssetB;
				return FALSE;
			}
			if (Manager.GetAssetRetainCount(AssetA) != 0)
			{
				Manager.Clear();
				return FALSE;
			}
			EAnimGraphAsset* Retained = Manager.FindAndRetain(KeyA);
			if ((Retained != AssetA) || (Manager.GetAssetRetainCount(AssetA) != 1))
			{
				Manager.Clear();
				return FALSE;
			}
			typedef TAssetLease<EAnimGraphAsset, EAnimGraphManager::EAnimGraphAssetManager> FLease;
			TUniquePtr<FLease> Lease(new FLease(&Manager, Retained));
			if (Manager.Add(KeyA, AssetB, TRUE) == 0u)
			{
				delete AssetA;
				delete AssetB;
				return FALSE;
			}
			if ((Manager.GetRetiredNum() != 1u) || (Manager.ReleaseRetiredAsset(AssetA) != FALSE))
			{
				Manager.Clear();
				return FALSE;
			}
			Lease.reset();
			if ((Manager.GetAssetRetainCount(AssetA) != 0) || (Manager.ReleaseRetiredAsset(AssetA) != TRUE)
				|| (Manager.GetRetiredNum() != 0u))
			{
				Manager.Clear();
				return FALSE;
			}
			Manager.Clear();
			return TRUE;
		}

		BOOL32 CheckAnimProxyWorkerParity()
		{
			struct FCommitContext
			{
				EAnimInstance* Instance = nullptr;
				BOOL32 bCommitted = FALSE;
			};
			struct FCommitCallback
			{
				static void Run(void* InContext, EAnimInstance* InInstance
					, const FAnimAdvanceResult& InAdvance, const FAnimRootMotionDelta& InRootMotion, BOOL32 bEvaluated)
				{
					FCommitContext* Context = static_cast<FCommitContext*>(InContext);
					if ((Context) && (bEvaluated != FALSE) && (InInstance))
					{
						InInstance->CommitSideEffects(InAdvance, InRootMotion);
						Context->bCommitted = TRUE;
					}
				}
			};
			struct FSchedulerGuard
			{
				~FSchedulerGuard()
				{
					FAnimationEvaluationScheduler::Get().SetEnabled(FALSE);
				}
			};

			ESkeletonAsset SkeletonAssetA(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityRootMotionSkeleton"))
				, EString(PE_TEXT("SanityRootMotionSkeleton")));
			ESkeletonAsset SkeletonAssetB(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityRootMotionSkeleton"))
				, EString(PE_TEXT("SanityRootMotionSkeleton")));
			ESkeletonAnimationAsset AnimationAssetA(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityRootMotionAnim"))
				, EString(PE_TEXT("SanityRootMotionAnim")));
			ESkeletonAnimationAsset AnimationAssetB(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityRootMotionAnim"))
				, EString(PE_TEXT("SanityRootMotionAnim")));
			PSkeletalMeshComponent SyncComponent;
			PSkeletalMeshComponent WorkerComponent;
			EAnimInstance* SyncInstance = nullptr;
			EAnimInstance* WorkerInstance = nullptr;
			if ((!BuildPelvisRootMotionComponent(SyncComponent, SyncInstance, SkeletonAssetA, AnimationAssetA, 100.0f))
				|| (!BuildPelvisRootMotionComponent(WorkerComponent, WorkerInstance, SkeletonAssetB, AnimationAssetB, 100.0f)))
			{
				return FALSE;
			}
			if ((!SyncInstance->Play(INT32(0), TRUE)) || (!WorkerInstance->Play(INT32(0), TRUE)))
			{
				return FALSE;
			}
			FSchedulerGuard Guard;
			FAnimationEvaluationScheduler::Get().SetEnabled(TRUE);
			const ESkeleton* Skeleton = WorkerInstance->GetProxy().Binding.GetSkeleton();
			if (!Skeleton)
			{
				return FALSE;
			}
			for (INT32 Step = 0; Step < 60; Step++)
			{
				const BOOL32 bSync = SyncInstance->Update(0.05f);
				FAnimAdvanceResult Advance;
				const BOOL32 bAdvance = WorkerInstance->Advance(0.05f, Advance);
				if (bSync != bAdvance)
				{
					return FALSE;
				}
				if (bAdvance != FALSE)
				{
					FCommitContext Context;
					Context.Instance = WorkerInstance;
					if (!FAnimationEvaluationScheduler::Get().Submit(WorkerInstance, Skeleton, Advance
						, &WorkerComponent.GetBoneMemoryPool(), &FCommitCallback::Run, &Context))
					{
						return FALSE;
					}
					FAnimationEvaluationScheduler::Get().WaitAll();
					if (Context.bCommitted == FALSE)
					{
						return FALSE;
					}
				}
				const TArray<EBoneTransform>& SyncPose
					= SyncComponent.GetBoneMemoryPool().GetBoneRelativeTransforms();
				const TArray<EBoneTransform>& WorkerPose
					= WorkerComponent.GetBoneMemoryPool().GetBoneRelativeTransforms();
				if ((SyncPose.Num() != WorkerPose.Num()) || (SyncPose.Num() <= 0))
				{
					return FALSE;
				}
				for (INT32 BoneIndex = 0; BoneIndex < SyncPose.Num(); BoneIndex++)
				{
					const EBoneTransform& A = SyncPose[BoneIndex];
					const EBoneTransform& B = WorkerPose[BoneIndex];
					const FLOAT RotationDot = EMath::Abs((A.Rotation.x * B.Rotation.x)
						+ (A.Rotation.y * B.Rotation.y) + (A.Rotation.z * B.Rotation.z)
						+ (A.Rotation.w * B.Rotation.w));
					if ((IsVectorNearlyEqual(A.Position, B.Position, 1.0e-3f) == FALSE)
						|| (IsVectorNearlyEqual(A.Scaling, B.Scaling, 1.0e-3f) == FALSE)
						|| (RotationDot < 0.9999f))
					{
						return FALSE;
					}
				}
				if (IsVectorNearlyEqual(SyncComponent.GetTransform().GetLocation_Local()
					, WorkerComponent.GetTransform().GetLocation_Local(), 1.0e-3f) == FALSE)
				{
					return FALSE;
				}
			}
			SyncComponent.StopAnimation();
			WorkerComponent.StopAnimation();
			return TRUE;
		}

		BOOL32 CheckAnimationEvaluationSchedulerReentrancy()
		{
			struct FJobContext
			{
				EAnimInstance* Instance = nullptr;
				ESkeletonBoneMemoryPool* BonePool = nullptr;
				const ESkeleton* Skeleton = nullptr;
				FAnimAdvanceResult Advance;
				EAnimInstance* CancelInstance = nullptr;
				FJobContext* SubmitContext = nullptr;
				INT32 CommitCount = 0;
				INT32 NestedWaitCount = 0;
				INT32 SubmitCount = 0;
			};
			struct FJobCallbacks
			{
				static void Commit(void* InContext, EAnimInstance* InInstance
					, const FAnimAdvanceResult& InAdvance, const FAnimRootMotionDelta& InRootMotion, BOOL32 bEvaluated)
				{
					(void)InInstance;
					(void)InAdvance;
					(void)InRootMotion;
					FJobContext* Context = static_cast<FJobContext*>(InContext);
					if ((Context) && (bEvaluated != FALSE))
					{
						Context->CommitCount += 1;
					}
				}
				static void Reentrant(void* InContext, EAnimInstance* InInstance
					, const FAnimAdvanceResult& InAdvance, const FAnimRootMotionDelta& InRootMotion, BOOL32 bEvaluated)
				{
					(void)InInstance;
					(void)InAdvance;
					(void)InRootMotion;
					FJobContext* Context = static_cast<FJobContext*>(InContext);
					if ((!Context) || (bEvaluated == FALSE))
					{
						return;
					}
					Context->CommitCount += 1;
					FAnimationEvaluationScheduler::Get().WaitAll();
					Context->NestedWaitCount += 1;
					if (Context->CancelInstance)
					{
						FAnimationEvaluationScheduler::Get().Cancel(Context->CancelInstance);
					}
					if (Context->SubmitContext)
					{
						FJobContext* Submitted = Context->SubmitContext;
						Context->SubmitContext = nullptr;
						if (FAnimationEvaluationScheduler::Get().Submit(Submitted->Instance
							, Submitted->Skeleton, Submitted->Advance, Submitted->BonePool
							, &FJobCallbacks::Commit, Submitted))
						{
							Context->SubmitCount += 1;
						}
					}
				}
			};
			struct FSchedulerGuard
			{
				~FSchedulerGuard()
				{
					FAnimationEvaluationScheduler::Get().SetEnabled(FALSE);
				}
			};

			ESkeletonAsset SkeletonAssetA(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityRootMotionSkeleton"))
				, EString(PE_TEXT("SanityRootMotionSkeleton")));
			ESkeletonAsset SkeletonAssetB(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityRootMotionSkeleton"))
				, EString(PE_TEXT("SanityRootMotionSkeleton")));
			ESkeletonAnimationAsset AnimationAssetA(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityRootMotionAnim"))
				, EString(PE_TEXT("SanityRootMotionAnim")));
			ESkeletonAnimationAsset AnimationAssetB(EString(PE_TEXT("Sanity")), EString(PE_TEXT("SanityRootMotionAnim"))
				, EString(PE_TEXT("SanityRootMotionAnim")));
			PSkeletalMeshComponent ComponentA;
			PSkeletalMeshComponent ComponentB;
			EAnimInstance* InstanceA = nullptr;
			EAnimInstance* InstanceB = nullptr;
			if ((!BuildPelvisRootMotionComponent(ComponentA, InstanceA, SkeletonAssetA, AnimationAssetA, 100.0f))
				|| (!BuildPelvisRootMotionComponent(ComponentB, InstanceB, SkeletonAssetB, AnimationAssetB, 100.0f)))
			{
				return FALSE;
			}
			if ((!InstanceA->Play(INT32(0), TRUE)) || (!InstanceB->Play(INT32(0), TRUE)))
			{
				return FALSE;
			}
			const ESkeleton* SkeletonA = InstanceA->GetProxy().Binding.GetSkeleton();
			const ESkeleton* SkeletonB = InstanceB->GetProxy().Binding.GetSkeleton();
			if ((!SkeletonA) || (!SkeletonB))
			{
				return FALSE;
			}
			FSchedulerGuard Guard;
			FAnimationEvaluationScheduler::Get().SetEnabled(TRUE);

			FJobContext ContextA;
			ContextA.Instance = InstanceA;
			ContextA.BonePool = &ComponentA.GetBoneMemoryPool();
			ContextA.Skeleton = SkeletonA;
			FJobContext ContextB;
			ContextB.Instance = InstanceB;
			ContextB.BonePool = &ComponentB.GetBoneMemoryPool();
			ContextB.Skeleton = SkeletonB;
			FJobContext ContextBNew;
			ContextBNew.Instance = InstanceB;
			ContextBNew.BonePool = &ComponentB.GetBoneMemoryPool();
			ContextBNew.Skeleton = SkeletonB;
			if ((!InstanceA->Advance(0.05f, ContextA.Advance))
				|| (!InstanceB->Advance(0.05f, ContextB.Advance)))
			{
				return FALSE;
			}
			ContextBNew.Advance = ContextB.Advance;
			ContextA.CancelInstance = InstanceB;
			ContextA.SubmitContext = &ContextBNew;
			if (!FAnimationEvaluationScheduler::Get().Submit(InstanceA, SkeletonA, ContextA.Advance
				, ContextA.BonePool, &FJobCallbacks::Reentrant, &ContextA))
			{
				return FALSE;
			}
			if (!FAnimationEvaluationScheduler::Get().Submit(InstanceB, SkeletonB, ContextB.Advance
				, ContextB.BonePool, &FJobCallbacks::Commit, &ContextB))
			{
				return FALSE;
			}
			FAnimationEvaluationScheduler::Get().WaitAll();
			if ((ContextA.CommitCount != 1) || (ContextA.NestedWaitCount != 1)
				|| (ContextA.SubmitCount != 1) || (ContextB.CommitCount != 0))
			{
				return FALSE;
			}
			FAnimationEvaluationScheduler::Get().WaitAll();
			if (ContextBNew.CommitCount != 1)
			{
				return FALSE;
			}

			// Submit a second batch after the first was drained but before commit; the event
			// reuse path must not hang or drop the completed job.
			FJobContext SecondA;
			SecondA.Instance = InstanceA;
			SecondA.BonePool = &ComponentA.GetBoneMemoryPool();
			SecondA.Skeleton = SkeletonA;
			FJobContext SecondB;
			SecondB.Instance = InstanceB;
			SecondB.BonePool = &ComponentB.GetBoneMemoryPool();
			SecondB.Skeleton = SkeletonB;
			if ((!InstanceA->Advance(0.05f, SecondA.Advance))
				|| (!InstanceB->Advance(0.05f, SecondB.Advance)))
			{
				return FALSE;
			}
			if (!FAnimationEvaluationScheduler::Get().Submit(InstanceA, SkeletonA, SecondA.Advance
				, SecondA.BonePool, &FJobCallbacks::Commit, &SecondA))
			{
				return FALSE;
			}
			FAnimationEvaluationScheduler::Get().WaitForWorkers();
			if (!FAnimationEvaluationScheduler::Get().Submit(InstanceB, SkeletonB, SecondB.Advance
				, SecondB.BonePool, &FJobCallbacks::Commit, &SecondB))
			{
				return FALSE;
			}
			FAnimationEvaluationScheduler::Get().WaitAll();
			if ((SecondA.CommitCount != 1) || (SecondB.CommitCount != 1))
			{
				return FALSE;
			}
			ComponentA.StopAnimation();
			ComponentB.StopAnimation();
			return TRUE;
		}
	}

	void EAnimationSanityCheck::RunAllChecks(PWorld* InWorld, UINT32& InOutFailedCount)
	{
		const BOOL32 bMultiRoot = CheckMultiRootBoneRecursion();
		ReportSanityResult(EString(PE_TEXT("animation multi-root bone recursion")), bMultiRoot);
		if (!bMultiRoot)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bSequenceSampling = CheckPoseGraphSequenceSampling();
		ReportSanityResult(EString(PE_TEXT("animation pose graph sequence sampling")), bSequenceSampling);
		if (!bSequenceSampling)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bCrossFade = CheckPoseGraphCrossFade();
		ReportSanityResult(EString(PE_TEXT("animation pose graph crossfade")), bCrossFade);
		if (!bCrossFade)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bParameters = CheckAnimationParameterBlock();
		ReportSanityResult(EString(PE_TEXT("animation parameter block")), bParameters);
		if (!bParameters)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bSlot = CheckAnimationSlotNode();
		ReportSanityResult(EString(PE_TEXT("animation slot node bone mask")), bSlot);
		if (!bSlot)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMontagePath = CheckAnimationInstanceMontagePath();
		ReportSanityResult(EString(PE_TEXT("animation instance montage path")), bMontagePath);
		if (!bMontagePath)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bRootMotionNonRoot = CheckAnimationInstanceRootMotionNonRootBone();
		ReportSanityResult(EString(PE_TEXT("animation instance root motion non-root bone")), bRootMotionNonRoot);
		if (!bRootMotionNonRoot)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bRootMotionLoop = CheckRootMotionLoopBoundary();
		ReportSanityResult(EString(PE_TEXT("animation root motion loop boundary")), bRootMotionLoop);
		if (!bRootMotionLoop)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMontageRootMotion = CheckMontageRootMotionTransition();
		ReportSanityResult(EString(PE_TEXT("animation montage root motion transition")), bMontageRootMotion);
		if (!bMontageRootMotion)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bRootMotionPivot = CheckRootMotionScaledOffsetPivot(InWorld);
		ReportSanityResult(EString(PE_TEXT("animation root motion scaled offset pivot")), bRootMotionPivot);
		if (!bRootMotionPivot)
		{
			InOutFailedCount += 1u;
		}
		const BOOL32 bGroundedRootMotion = CheckGroundedRootMotionProfileAndPose(InWorld);
		ReportSanityResult(EString(PE_TEXT("animation root motion grounded profile and pose")), bGroundedRootMotion);
		if (!bGroundedRootMotion)
		{
			InOutFailedCount += 1u;
		}
		const BOOL32 bRootMotionContent = CheckRootMotionContentProfiles();
		ReportSanityResult(EString(PE_TEXT("animation root motion content profiles")), bRootMotionContent);
		if (!bRootMotionContent)
		{
			InOutFailedCount += 1u;
		}
		const BOOL32 bRealGroundedRootMotion = CheckRealGroundedRootMotionClip();
		ReportSanityResult(EString(PE_TEXT("animation root motion real grounded clip")), bRealGroundedRootMotion);
		if (!bRealGroundedRootMotion)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bSkeletalBounds = CheckSkeletalMeshAnimatedBounds();
		ReportSanityResult(EString(PE_TEXT("animation skeletal mesh animated bounds")), bSkeletalBounds);
		if (!bSkeletalBounds)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bDemoProbeSetup = CheckAnimationDemoProbeSetup(InWorld);
		ReportSanityResult(EString(PE_TEXT("animation demo probe setup validation")), bDemoProbeSetup);
		if (!bDemoProbeSetup)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMotionRootMotion = CheckMotionMatchingRootMotionNonRootBone();
		ReportSanityResult(EString(PE_TEXT("animation motion matching root motion non-root bone")), bMotionRootMotion);
		if (!bMotionRootMotion)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bStateMachineNode = CheckAnimationStateMachineNode();
		ReportSanityResult(EString(PE_TEXT("animation state machine node")), bStateMachineNode);
		if (!bStateMachineNode)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bStateMachineSourceDuration = CheckAnimationStateMachineSourceDuration();
		ReportSanityResult(EString(PE_TEXT("animation state machine source duration")), bStateMachineSourceDuration);
		if (!bStateMachineSourceDuration)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bStateMachineLifetime = CheckStateMachineDocumentLifetime();
		ReportSanityResult(EString(PE_TEXT("animation state machine document lifetime")), bStateMachineLifetime);
		if (!bStateMachineLifetime)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMemoryStats = CheckAnimationMemoryStats();
		ReportSanityResult(EString(PE_TEXT("animation memory stats")), bMemoryStats);
		if (!bMemoryStats)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bClipReferences = CheckAnimationClipReferences();
		ReportSanityResult(EString(PE_TEXT("animation clip references")), bClipReferences);
		if (!bClipReferences)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bBoneLOD = CheckAnimationBoneLOD();
		ReportSanityResult(EString(PE_TEXT("animation bone lod")), bBoneLOD);
		if (!bBoneLOD)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bBoneLODLevels = CheckAnimationBoneLODLevels();
		ReportSanityResult(EString(PE_TEXT("animation bone lod levels")), bBoneLODLevels);
		if (!bBoneLODLevels)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bBoneLODLevelMapping = CheckAnimationBoneLODLevelMapping();
		ReportSanityResult(EString(PE_TEXT("animation bone lod level mapping")), bBoneLODLevelMapping);
		if (!bBoneLODLevelMapping)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bBoneLODAnimatedParity = CheckAnimationBoneLODAnimatedParity();
		ReportSanityResult(EString(PE_TEXT("animation bone lod animated parity")), bBoneLODAnimatedParity);
		if (!bBoneLODAnimatedParity)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bSkeletalPaletteFallback = CheckSkeletalPaletteFallback();
		ReportSanityResult(EString(PE_TEXT("animation skeletal palette fallback")), bSkeletalPaletteFallback);
		if (!bSkeletalPaletteFallback)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bEditorSplitter = CheckAnimationEditorSplitterDirection();
		ReportSanityResult(EString(PE_TEXT("animation editor splitter direction")), bEditorSplitter);
		if (!bEditorSplitter)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bBuiltinGraphParity = CheckAnimationBuiltinGraphParity();
		ReportSanityResult(EString(PE_TEXT("animation builtin graph parity")), bBuiltinGraphParity);
		if (!bBuiltinGraphParity)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bBuiltinGraphReconfigure = CheckAnimationBuiltinGraphReconfigure();
		ReportSanityResult(EString(PE_TEXT("animation builtin graph reconfigure")), bBuiltinGraphReconfigure);
		if (!bBuiltinGraphReconfigure)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bAssetLeaseLifetime = CheckAnimationAssetLeaseLifetime();
		ReportSanityResult(EString(PE_TEXT("animation asset lease lifetime")), bAssetLeaseLifetime);
		if (!bAssetLeaseLifetime)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bWorkerParity = CheckAnimProxyWorkerParity();
		ReportSanityResult(EString(PE_TEXT("animation proxy worker parity")), bWorkerParity);
		if (!bWorkerParity)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bSchedulerReentrancy = CheckAnimationEvaluationSchedulerReentrancy();
		ReportSanityResult(EString(PE_TEXT("animation evaluation scheduler reentrancy")), bSchedulerReentrancy);
		if (!bSchedulerReentrancy)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bSkinningInverseTranspose = CheckSkinningInverseTranspose();
		ReportSanityResult(EString(PE_TEXT("animation skinning inverse transpose")), bSkinningInverseTranspose);
		if (!bSkinningInverseTranspose)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bBoneContainer = CheckBoneContainerSubset();
		ReportSanityResult(EString(PE_TEXT("animation bone container subset")), bBoneContainer);
		if (!bBoneContainer)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bCompactPose = CheckCompactPoseSampling();
		ReportSanityResult(EString(PE_TEXT("animation compact pose sampling")), bCompactPose);
		if (!bCompactPose)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bCompactPoseGraph = CheckCompactPoseGraphBlend();
		ReportSanityResult(EString(PE_TEXT("animation compact pose graph blend")), bCompactPoseGraph);
		if (!bCompactPoseGraph)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bCompactPoseComponent = CheckCompactPoseComponentPath();
		ReportSanityResult(EString(PE_TEXT("animation compact pose component path")), bCompactPoseComponent);
		if (!bCompactPoseComponent)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bCompactSnapshot = CheckCompactRenderSnapshot();
		ReportSanityResult(EString(PE_TEXT("animation compact render snapshot")), bCompactSnapshot);
		if (!bCompactSnapshot)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bCompactBoneToRoot = CheckCompactBoneToRoot();
		ReportSanityResult(EString(PE_TEXT("animation compact bone to root")), bCompactBoneToRoot);
		if (!bCompactBoneToRoot)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bCompactInterpolation = CheckCompactPoseInterpolation();
		ReportSanityResult(EString(PE_TEXT("animation compact pose interpolation")), bCompactInterpolation);
		if (!bCompactInterpolation)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bPaletteMapping = CheckSkeletalPaletteMapping();
		ReportSanityResult(EString(PE_TEXT("animation skeletal palette mapping")), bPaletteMapping);
		if (!bPaletteMapping)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bStateMachineGraphState = CheckAnimationStateMachineGraphState();
		ReportSanityResult(EString(PE_TEXT("animation state machine graph state")), bStateMachineGraphState);
		if (!bStateMachineGraphState)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bGraphCrossAssetClip = CheckAnimGraphNodeCrossAssetClip();
		ReportSanityResult(EString(PE_TEXT("animation graph node cross-asset clip")), bGraphCrossAssetClip);
		if (!bGraphCrossAssetClip)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bFloatCurves = CheckAnimationFloatCurves();
		ReportSanityResult(EString(PE_TEXT("animation float curves")), bFloatCurves);
		if (!bFloatCurves)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bKeyReduction = CheckAnimationKeyReduction();
		ReportSanityResult(EString(PE_TEXT("animation key reduction")), bKeyReduction);
		if (!bKeyReduction)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bKeyQuantization = CheckAnimationKeyQuantization();
		ReportSanityResult(EString(PE_TEXT("animation key quantisation")), bKeyQuantization);
		if (!bKeyQuantization)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bClipIdentity = CheckAnimationClipIdentity();
		ReportSanityResult(EString(PE_TEXT("animation clip identity")), bClipIdentity);
		if (!bClipIdentity)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bCurveBinding = CheckAnimGraphCurveBinding();
		ReportSanityResult(EString(PE_TEXT("animation graph curve binding")), bCurveBinding);
		if (!bCurveBinding)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bCurveOffset = CheckAnimGraphCurveParameterOffset();
		ReportSanityResult(EString(PE_TEXT("animation graph curve parameter offset")), bCurveOffset);
		if (!bCurveOffset)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bClipCurveDocument = CheckClipFloatCurveDocument();
		ReportSanityResult(EString(PE_TEXT("animation clip float curve document")), bClipCurveDocument);
		if (!bClipCurveDocument)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bClipTags = CheckClipTags();
		ReportSanityResult(EString(PE_TEXT("animation clip tags")), bClipTags);
		if (!bClipTags)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bAssetStreaming = CheckAnimationAssetStreaming();
		ReportSanityResult(EString(PE_TEXT("animation asset streaming")), bAssetStreaming);
		if (!bAssetStreaming)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bAssetReloadRebind = CheckAnimationAssetReloadRebind();
		ReportSanityResult(EString(PE_TEXT("animation asset reload rebind")), bAssetReloadRebind);
		if (!bAssetReloadRebind)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bGraphStreamingLease = CheckAnimationGraphStreamingLease();
		ReportSanityResult(EString(PE_TEXT("animation streaming graph lease")), bGraphStreamingLease);
		if (!bGraphStreamingLease)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bRetargetMath = CheckAnimationRetargetMath();
		ReportSanityResult(EString(PE_TEXT("animation retarget math")), bRetargetMath);
		if (!bRetargetMath)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bRetargetAdditiveMath = CheckAnimationRetargetAdditiveMath();
		ReportSanityResult(EString(PE_TEXT("animation retarget additive math")), bRetargetAdditiveMath);
		if (!bRetargetAdditiveMath)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bRetargetRowVector = CheckRetargetRowVectorRotation();
		ReportSanityResult(EString(PE_TEXT("animation retarget row vector rotation")), bRetargetRowVector);
		if (!bRetargetRowVector)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bRetargetComponentPosition = CheckRetargetComponentPositionRotation();
		ReportSanityResult(EString(PE_TEXT("animation retarget component position rotation")), bRetargetComponentPosition);
		if (!bRetargetComponentPosition)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bRetargetSemantics = CheckRetargetSemanticNormalization();
		ReportSanityResult(EString(PE_TEXT("animation retarget semantic normalization")), bRetargetSemantics);
		if (!bRetargetSemantics)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bRetargetFingerprint = CheckRetargetBakeFingerprintContent();
		ReportSanityResult(EString(PE_TEXT("animation retarget bake fingerprint content")), bRetargetFingerprint);
		if (!bRetargetFingerprint)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bRetargetAutoMap = CheckAnimationRetargetAutoMap();
		ReportSanityResult(EString(PE_TEXT("animation retarget auto map")), bRetargetAutoMap);
		if (!bRetargetAutoMap)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bRetargetAssetJson = CheckAnimationRetargetAssetJson();
		ReportSanityResult(EString(PE_TEXT("animation retarget asset json")), bRetargetAssetJson);
		if (!bRetargetAssetJson)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bGoblinRetarget = CheckGoblinRetargetReferencePoseAndSides();
		ReportSanityResult(EString(PE_TEXT("animation retarget Goblin reference pose and sides")), bGoblinRetarget);
		if (!bGoblinRetarget)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bRetargetBake = CheckAnimationRetargetBake();
		ReportSanityResult(EString(PE_TEXT("animation retarget bake")), bRetargetBake);
		if (!bRetargetBake)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bRetargetAdditiveBake = CheckAnimationRetargetAdditiveBake();
		ReportSanityResult(EString(PE_TEXT("animation retarget additive bake")), bRetargetAdditiveBake);
		if (!bRetargetAdditiveBake)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bRetargetAdditiveTimeBake = CheckAnimationRetargetAdditiveTimeVaryingBake();
		ReportSanityResult(EString(PE_TEXT("animation retarget additive time-varying bake")), bRetargetAdditiveTimeBake);
		if (!bRetargetAdditiveTimeBake)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bRetargetNode = CheckAnimationGraphRetargetNode();
		ReportSanityResult(EString(PE_TEXT("animation graph retarget node")), bRetargetNode);
		if (!bRetargetNode)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bRetargetPreviewOverride = CheckAnimationRetargetPreviewOverride();
		ReportSanityResult(EString(PE_TEXT("animation retarget preview override")), bRetargetPreviewOverride);
		if (!bRetargetPreviewOverride)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bRetargetPoseNode = CheckAnimationGraphRetargetPoseNode();
		ReportSanityResult(EString(PE_TEXT("animation graph retarget pose node")), bRetargetPoseNode);
		if (!bRetargetPoseNode)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bRetargetEditor = CheckAnimationRetargetEditorDocument();
		ReportSanityResult(EString(PE_TEXT("animation retarget editor document")), bRetargetEditor);
		if (!bRetargetEditor)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMotionTrajectory = CheckMotionTrajectoryInput();
		ReportSanityResult(EString(PE_TEXT("animation motion trajectory")), bMotionTrajectory);
		if (!bMotionTrajectory)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMotionDatabaseJson = CheckMotionDatabaseJson();
		ReportSanityResult(EString(PE_TEXT("animation motion database json")), bMotionDatabaseJson);
		if (!bMotionDatabaseJson)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMotionDatabaseValidation = CheckMotionDatabaseValidation();
		ReportSanityResult(EString(PE_TEXT("animation motion database validation")), bMotionDatabaseValidation);
		if (!bMotionDatabaseValidation)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMotionDatabaseEditor = CheckMotionDatabaseEditorDocument();
		ReportSanityResult(EString(PE_TEXT("animation motion database editor document")), bMotionDatabaseEditor);
		if (!bMotionDatabaseEditor)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bFootContactClassification = CheckFootContactClassification();
		ReportSanityResult(EString(PE_TEXT("animation foot contact classification")), bFootContactClassification);
		if (!bFootContactClassification)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMotionTopCandidates = CheckMotionMatchingTopCandidates();
		ReportSanityResult(EString(PE_TEXT("animation motion matching top candidates")), bMotionTopCandidates);
		if (!bMotionTopCandidates)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMotionFootLock = CheckMotionMatchingFootLock();
		ReportSanityResult(EString(PE_TEXT("animation motion matching foot lock")), bMotionFootLock);
		if (!bMotionFootLock)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMotionFootPlacement = CheckMotionMatchingFootPlacement();
		ReportSanityResult(EString(PE_TEXT("animation motion matching foot placement")), bMotionFootPlacement);
		if (!bMotionFootPlacement)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bInertializationMath = CheckInertializationMath();
		ReportSanityResult(EString(PE_TEXT("animation inertialization blend")), bInertializationMath);
		if (!bInertializationMath)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bInertializationVelocity = CheckInertializationVelocityContinuity();
		ReportSanityResult(EString(PE_TEXT("animation inertialization velocity continuity"))
			, bInertializationVelocity);
		if (!bInertializationVelocity)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bInertializationAngular = CheckInertializationAngularVelocity();
		ReportSanityResult(EString(PE_TEXT("animation inertialization angular velocity"))
			, bInertializationAngular);
		if (!bInertializationAngular)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bBaseClipInertia = CheckAnimationInstanceBaseClipInertialization();
		ReportSanityResult(EString(PE_TEXT("animation instance base clip inertialization")), bBaseClipInertia);
		if (!bBaseClipInertia)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bGraphBlendInertia = CheckGraphBlendListInertialization();
		ReportSanityResult(EString(PE_TEXT("animation graph blend list inertialization")), bGraphBlendInertia);
		if (!bGraphBlendInertia)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bGraphBlendInertiaN = CheckGraphBlendListNInputInertialization();
		ReportSanityResult(EString(PE_TEXT("animation graph blend list N-input inertialization")), bGraphBlendInertiaN);
		if (!bGraphBlendInertiaN)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bGraphBlendPhaseSync = CheckGraphBlendListPhaseSync();
		ReportSanityResult(EString(PE_TEXT("animation graph blend list phase sync")), bGraphBlendPhaseSync);
		if (!bGraphBlendPhaseSync)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bGraphBlendStack = CheckAnimGraphBlendStack();
		ReportSanityResult(EString(PE_TEXT("animation graph blend stack")), bGraphBlendStack);
		if (!bGraphBlendStack)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMotionDatabaseSearch = CheckMotionDatabaseBakeAndSearch();
		ReportSanityResult(EString(PE_TEXT("animation motion database bake search")), bMotionDatabaseSearch);
		if (!bMotionDatabaseSearch)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMotionYawRate = CheckMotionMatchingYawRate();
		ReportSanityResult(EString(PE_TEXT("animation motion matching yaw rate")), bMotionYawRate);
		if (!bMotionYawRate)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMotionLoopTrajectory = CheckMotionMatchingLoopTrajectory();
		ReportSanityResult(EString(PE_TEXT("animation motion matching loop trajectory")), bMotionLoopTrajectory);
		if (!bMotionLoopTrajectory)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMotionNormalization = CheckMotionMatchingFeatureNormalization();
		ReportSanityResult(EString(PE_TEXT("animation motion matching feature normalization")), bMotionNormalization);
		if (!bMotionNormalization)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMotionContactContinuity = CheckMotionMatchingContactAndContinuity();
		ReportSanityResult(EString(PE_TEXT("animation motion matching contact and continuity")), bMotionContactContinuity);
		if (!bMotionContactContinuity)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMotionMissingFeet = CheckMotionMatchingMissingFootBones();
		ReportSanityResult(EString(PE_TEXT("animation motion matching missing foot bones")), bMotionMissingFeet);
		if (!bMotionMissingFeet)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMotionDefaults = CheckMotionDatabaseDefaultsAndFinite();
		ReportSanityResult(EString(PE_TEXT("animation motion database defaults and finite")), bMotionDefaults);
		if (!bMotionDefaults)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMotionDatabaseCache = CheckMotionDatabaseBakeCache();
		ReportSanityResult(EString(PE_TEXT("animation motion database bake cache")), bMotionDatabaseCache);
		if (!bMotionDatabaseCache)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMotionDatabasePreviewTrajectory = CheckMotionDatabasePreviewTrajectory();
		ReportSanityResult(EString(PE_TEXT("animation motion database preview trajectory"))
			, bMotionDatabasePreviewTrajectory);
		if (!bMotionDatabasePreviewTrajectory)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMotionDatabaseContactTimeline = CheckMotionDatabaseContactTimeline();
		ReportSanityResult(EString(PE_TEXT("animation motion database contact timeline"))
			, bMotionDatabaseContactTimeline);
		if (!bMotionDatabaseContactTimeline)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMotionRoleSelection = CheckMotionMatchingRoleSelection();
		ReportSanityResult(EString(PE_TEXT("animation motion matching role selection")), bMotionRoleSelection);
		if (!bMotionRoleSelection)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMotionIntentRoles = CheckMotionMatchingIntentRoles();
		ReportSanityResult(EString(PE_TEXT("animation motion matching intent roles")), bMotionIntentRoles);
		if (!bMotionIntentRoles)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMotionGroundPlane = CheckMotionDatabaseGroundPlane();
		ReportSanityResult(EString(PE_TEXT("animation motion database ground plane")), bMotionGroundPlane);
		if (!bMotionGroundPlane)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMotionOneShotHandoff = CheckMotionMatchingOneShotHandoff();
		ReportSanityResult(EString(PE_TEXT("animation motion matching one-shot handoff")), bMotionOneShotHandoff);
		if (!bMotionOneShotHandoff)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bWindowRectFit = CheckPlatformWindowRectFit();
		ReportSanityResult(EString(PE_TEXT("platform window rect work-area fit")), bWindowRectFit);
		if (!bWindowRectFit)
		{
			InOutFailedCount += 1u;
		}
		const BOOL32 bAdditiveSyncDiagnostics = CheckAdditiveSyncReferenceDiagnostics();
		ReportSanityResult(EString(PE_TEXT("animation additive sync reference diagnostics")), bAdditiveSyncDiagnostics);
		if (!bAdditiveSyncDiagnostics)
		{
			InOutFailedCount += 1u;
		}
		const BOOL32 bRetargetPoseInjection = CheckRetargetPosePreviewSourceInjection();
		ReportSanityResult(EString(PE_TEXT("animation retarget pose preview source injection"))
			, bRetargetPoseInjection);
		if (!bRetargetPoseInjection)
		{
			InOutFailedCount += 1u;
		}
		const BOOL32 bMotionFeatureV2Payload = CheckMotionDatabaseFeatureV2AndOfflinePayload();
		ReportSanityResult(EString(PE_TEXT("animation motion database feature v2 and offline payload"))
			, bMotionFeatureV2Payload);
		if (!bMotionFeatureV2Payload)
		{
			InOutFailedCount += 1u;
		}
		const BOOL32 bMotionKDTreeParity = CheckMotionMatchingKDTreeParity();
		ReportSanityResult(EString(PE_TEXT("animation motion matching kd-tree parity")), bMotionKDTreeParity);
		if (!bMotionKDTreeParity)
		{
			InOutFailedCount += 1u;
		}
		const BOOL32 bExpandedMotionContent = CheckExpandedMotionDatabaseContent();
		ReportSanityResult(EString(PE_TEXT("animation expanded motion database content")), bExpandedMotionContent);
		if (!bExpandedMotionContent)
		{
			InOutFailedCount += 1u;
		}
		const BOOL32 bMotionAssetRefresh = CheckMotionDatabaseAssetRefresh();
		ReportSanityResult(EString(PE_TEXT("animation motion database asset refresh")), bMotionAssetRefresh);
		if (!bMotionAssetRefresh)
		{
			InOutFailedCount += 1u;
		}
		const BOOL32 bClipRootMotionEditor = CheckClipRootMotionEditorAndSidecar();
		ReportSanityResult(EString(PE_TEXT("animation clip root motion editor and sidecar"))
			, bClipRootMotionEditor);
		if (!bClipRootMotionEditor)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bBaseClipRootTransfer = CheckBaseClipRootMotionReferenceTransfer();
		ReportSanityResult(EString(PE_TEXT("animation base clip root motion reference transfer"))
			, bBaseClipRootTransfer);
		if (!bBaseClipRootTransfer)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMontageRootTransfer = CheckMontageRootMotionReferenceTransfer();
		ReportSanityResult(EString(PE_TEXT("animation montage root motion reference transfer"))
			, bMontageRootTransfer);
		if (!bMontageRootTransfer)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bStateMachineRootTransfer = CheckStateMachineRootMotionReferenceTransfer();
		ReportSanityResult(EString(PE_TEXT("animation state machine root motion reference transfer"))
			, bStateMachineRootTransfer);
		if (!bStateMachineRootTransfer)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bBlendListRootTransfer = CheckBlendListRootMotionReferenceTransfer();
		ReportSanityResult(EString(PE_TEXT("animation blend list root motion reference transfer"))
			, bBlendListRootTransfer);
		if (!bBlendListRootTransfer)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bBlendSpaceRootTransfer = CheckBlendSpaceRootMotionReferenceTransfer();
		ReportSanityResult(EString(PE_TEXT("animation blend space root motion reference transfer"))
			, bBlendSpaceRootTransfer);
		if (!bBlendSpaceRootTransfer)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bSameClipSeek = CheckMotionMatchingSameClipSeek();
		ReportSanityResult(EString(PE_TEXT("animation motion matching same clip seek")), bSameClipSeek);
		if (!bSameClipSeek)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMontageCurves = CheckMontageCurvePropagation();
		ReportSanityResult(EString(PE_TEXT("animation montage curves")), bMontageCurves);
		if (!bMontageCurves)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bSectionCrossFade = CheckMontageSectionCrossFade();
		ReportSanityResult(EString(PE_TEXT("animation montage section crossfade")), bSectionCrossFade);
		if (!bSectionCrossFade)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bSectionInertia = CheckMontageSectionInertialization();
		ReportSanityResult(EString(PE_TEXT("animation montage section inertialization")), bSectionInertia);
		if (!bSectionInertia)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bSectionChain = CheckMontageSectionChain();
		ReportSanityResult(EString(PE_TEXT("animation montage section chain")), bSectionChain);
		if (!bSectionChain)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMontageCurveOverride = CheckMontageCurveOverrideNoDouble();
		ReportSanityResult(EString(PE_TEXT("animation montage curve override")), bMontageCurveOverride);
		if (!bMontageCurveOverride)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMontageRuntimeLoop = CheckMontageRuntimeLoopMode();
		ReportSanityResult(EString(PE_TEXT("animation montage runtime loop mode")), bMontageRuntimeLoop);
		if (!bMontageRuntimeLoop)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMontageCrossSlot = CheckMontageCrossSlotSection();
		ReportSanityResult(EString(PE_TEXT("animation montage cross slot section")), bMontageCrossSlot);
		if (!bMontageCrossSlot)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMontageDelegates = CheckMontageDelegates();
		ReportSanityResult(EString(PE_TEXT("animation montage delegates")), bMontageDelegates);
		if (!bMontageDelegates)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bSectionAnimationAsset = CheckMontageSectionAnimationAsset();
		ReportSanityResult(EString(PE_TEXT("animation montage section animation asset")), bSectionAnimationAsset);
		if (!bSectionAnimationAsset)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bIKPoleSwitch = CheckTwoBoneIKPoleSwitch();
		ReportSanityResult(EString(PE_TEXT("animation two bone ik pole switch")), bIKPoleSwitch);
		if (!bIKPoleSwitch)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bFabrikDegenerate = CheckFabrikDegenerateCases();
		ReportSanityResult(EString(PE_TEXT("animation fabrik degenerate cases")), bFabrikDegenerate);
		if (!bFabrikDegenerate)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bComponentLOD = CheckAnimationComponentLODQueries();
		ReportSanityResult(EString(PE_TEXT("animation component lod queries")), bComponentLOD);
		if (!bComponentLOD)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bNotifyRegistry = CheckNotifyRegistryUsage();
		ReportSanityResult(EString(PE_TEXT("animation notify registry usage")), bNotifyRegistry);
		if (!bNotifyRegistry)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bIKSolver = CheckTwoBoneIKSolver();
		ReportSanityResult(EString(PE_TEXT("animation two-bone ik solver")), bIKSolver);
		if (!bIKSolver)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bIKPath = CheckTwoBoneIKInstancePath();
		ReportSanityResult(EString(PE_TEXT("animation two-bone ik instance path")), bIKPath);
		if (!bIKPath)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bFabrikSolver = CheckFabrikSolver();
		ReportSanityResult(EString(PE_TEXT("animation fabrik solver")), bFabrikSolver);
		if (!bFabrikSolver)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bFabrikNode = CheckAnimGraphFabrikNode();
		ReportSanityResult(EString(PE_TEXT("animation graph fabrik node")), bFabrikNode);
		if (!bFabrikNode)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bBlendSpace1D = CheckBlendSpace1D();
		ReportSanityResult(EString(PE_TEXT("animation blend space 1d sampling")), bBlendSpace1D);
		if (!bBlendSpace1D)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bBlendSpaceSyncCurve = CheckBlendSpaceSyncCurve();
		ReportSanityResult(EString(PE_TEXT("animation blend space sync curve")), bBlendSpaceSyncCurve);
		if (!bBlendSpaceSyncCurve)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bBlendSpace2D = CheckBlendSpace2D();
		ReportSanityResult(EString(PE_TEXT("animation blend space 2d weighting")), bBlendSpace2D);
		if (!bBlendSpace2D)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bBlendSpaceTriangulation = CheckBlendSpace2DTriangulation();
		ReportSanityResult(EString(PE_TEXT("animation blend space 2d triangulation")), bBlendSpaceTriangulation);
		if (!bBlendSpaceTriangulation)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bBlendSpaceSync = CheckBlendSpacePhaseSync();
		ReportSanityResult(EString(PE_TEXT("animation blend space phase sync")), bBlendSpaceSync);
		if (!bBlendSpaceSync)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bBlendSpaceSyncRootMotion = CheckBlendSpacePhaseSyncRootMotion();
		ReportSanityResult(EString(PE_TEXT("animation blend space phase sync root motion")), bBlendSpaceSyncRootMotion);
		if (!bBlendSpaceSyncRootMotion)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bRootMotionGraphExclusion = CheckRootMotionGraphExclusionHooks();
		ReportSanityResult(EString(PE_TEXT("animation root motion graph exclusion")), bRootMotionGraphExclusion);
		if (!bRootMotionGraphExclusion)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bBlendSpaceNotify = CheckBlendSpaceNotifyWeights();
		ReportSanityResult(EString(PE_TEXT("animation blend space notify weights")), bBlendSpaceNotify);
		if (!bBlendSpaceNotify)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bBlendSpaceInertia = CheckBlendSpaceInertialization();
		ReportSanityResult(EString(PE_TEXT("animation blend space inertialization")), bBlendSpaceInertia);
		if (!bBlendSpaceInertia)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bBlendSpaceJson = CheckBlendSpaceAssetJson();
		ReportSanityResult(EString(PE_TEXT("animation blend space asset json")), bBlendSpaceJson);
		if (!bBlendSpaceJson)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bBlendSpaceEditor = CheckBlendSpaceEditorDocument();
		ReportSanityResult(EString(PE_TEXT("animation blend space editor document")), bBlendSpaceEditor);
		if (!bBlendSpaceEditor)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bLayeredBlend = CheckLayeredBlendNode();
		ReportSanityResult(EString(PE_TEXT("animation layered blend per bone")), bLayeredBlend);
		if (!bLayeredBlend)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bAdditiveApply = CheckAdditiveApplyNode();
		ReportSanityResult(EString(PE_TEXT("animation additive sequence and apply")), bAdditiveApply);
		if (!bAdditiveApply)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bAdditiveReferenceSync = CheckAnimationGraphAdditiveReferenceSync();
		ReportSanityResult(EString(PE_TEXT("animation graph additive reference sync")), bAdditiveReferenceSync);
		if (!bAdditiveReferenceSync)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bAimOffset = CheckAimOffsetNode();
		ReportSanityResult(EString(PE_TEXT("animation aim offset chain")), bAimOffset);
		if (!bAimOffset)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bLayerInstance = CheckAnimationLayerInstancePath();
		ReportSanityResult(EString(PE_TEXT("animation layer instance path")), bLayerInstance);
		if (!bLayerInstance)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bAnimGraphJson = CheckAnimGraphAssetJson();
		ReportSanityResult(EString(PE_TEXT("animation graph asset json")), bAnimGraphJson);
		if (!bAnimGraphJson)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bAnimGraphRuntime = CheckAnimGraphRuntime();
		ReportSanityResult(EString(PE_TEXT("animation graph runtime nodes")), bAnimGraphRuntime);
		if (!bAnimGraphRuntime)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bGraphStateMachine = CheckAnimGraphStateMachineNode();
		ReportSanityResult(EString(PE_TEXT("animation graph state machine node")), bGraphStateMachine);
		if (!bGraphStateMachine)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bSubGraph = CheckAnimGraphSubGraphNode();
		ReportSanityResult(EString(PE_TEXT("animation graph subgraph node")), bSubGraph);
		if (!bSubGraph)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bSubGraphNested = CheckAnimGraphSubGraphNested();
		ReportSanityResult(EString(PE_TEXT("animation graph subgraph nested")), bSubGraphNested);
		if (!bSubGraphNested)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bSubGraphCycle = CheckAnimGraphSubGraphCycle();
		ReportSanityResult(EString(PE_TEXT("animation graph subgraph cycle")), bSubGraphCycle);
		if (!bSubGraphCycle)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bSubGraphMissingParameter = CheckAnimGraphSubGraphMissingParameter();
		ReportSanityResult(EString(PE_TEXT("animation graph subgraph missing parameter")), bSubGraphMissingParameter);
		if (!bSubGraphMissingParameter)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bSubGraphCurve = CheckAnimGraphSubGraphCurve();
		ReportSanityResult(EString(PE_TEXT("animation graph subgraph curve")), bSubGraphCurve);
		if (!bSubGraphCurve)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bSubGraphStateMachine = CheckAnimGraphSubGraphStateMachine();
		ReportSanityResult(EString(PE_TEXT("animation graph subgraph state machine")), bSubGraphStateMachine);
		if (!bSubGraphStateMachine)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bGraphStateParameterMap = CheckStateMachineGraphStateParameterMap();
		ReportSanityResult(EString(PE_TEXT("animation state machine graph state parameter map")), bGraphStateParameterMap);
		if (!bGraphStateParameterMap)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bInlineStateMachine = CheckAnimGraphInlineStateMachine();
		ReportSanityResult(EString(PE_TEXT("animation graph inline state machine")), bInlineStateMachine);
		if (!bInlineStateMachine)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bInlineStateGraph = CheckAnimGraphInlineStateGraph();
		ReportSanityResult(EString(PE_TEXT("animation graph inline state graph")), bInlineStateGraph);
		if (!bInlineStateGraph)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bVectorEnum = CheckAnimGraphVectorEnumParameters();
		ReportSanityResult(EString(PE_TEXT("animation graph vector enum parameters")), bVectorEnum);
		if (!bVectorEnum)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMultiIK = CheckAnimGraphMultiTwoBoneIK();
		ReportSanityResult(EString(PE_TEXT("animation graph multi two bone ik")), bMultiIK);
		if (!bMultiIK)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bAsyncCompile = CheckAnimGraphAsyncCompile();
		ReportSanityResult(EString(PE_TEXT("animation graph async compile")), bAsyncCompile);
		if (!bAsyncCompile)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bDependencyDiagnostics = CheckAnimGraphDependencyDiagnostics();
		ReportSanityResult(EString(PE_TEXT("animation graph dependency diagnostics")), bDependencyDiagnostics);
		if (!bDependencyDiagnostics)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bGraphSlot = CheckAnimGraphSlotNode();
		ReportSanityResult(EString(PE_TEXT("animation graph slot node")), bGraphSlot);
		if (!bGraphSlot)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bGraphIK = CheckAnimGraphTwoBoneIKNode();
		ReportSanityResult(EString(PE_TEXT("animation graph two bone ik node")), bGraphIK);
		if (!bGraphIK)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bGraphCurve = CheckAnimGraphCurveNode();
		ReportSanityResult(EString(PE_TEXT("animation graph curve node")), bGraphCurve);
		if (!bGraphCurve)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bAnimGraphInstance = CheckAnimGraphInstancePath();
		ReportSanityResult(EString(PE_TEXT("animation graph instance path")), bAnimGraphInstance);
		if (!bAnimGraphInstance)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bAnimGraphEditor = CheckAnimGraphEditorDocument();
		ReportSanityResult(EString(PE_TEXT("animation graph editor document")), bAnimGraphEditor);
		if (!bAnimGraphEditor)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bAnimGraphCache = CheckAnimGraphCachedPose();
		ReportSanityResult(EString(PE_TEXT("animation graph cached pose")), bAnimGraphCache);
		if (!bAnimGraphCache)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bAnimGraphNotify = CheckAnimGraphNotify();
		ReportSanityResult(EString(PE_TEXT("animation graph notify dispatch")), bAnimGraphNotify);
		if (!bAnimGraphNotify)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bCompileCurve = CheckCompilePlanCurveParameter();
		ReportSanityResult(EString(PE_TEXT("animation compile plan curve parameter")), bCompileCurve);
		if (!bCompileCurve)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMultiSlot = CheckAnimGraphMultiSlot();
		ReportSanityResult(EString(PE_TEXT("animation graph multi slot")), bMultiSlot);
		if (!bMultiSlot)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bCompileService = CheckCompileServiceGeneration();
		ReportSanityResult(EString(PE_TEXT("animation graph compile service generation")), bCompileService);
		if (!bCompileService)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bHullContinuity = CheckBlendSpaceHullContinuity();
		ReportSanityResult(EString(PE_TEXT("animation blend space hull continuity")), bHullContinuity);
		if (!bHullContinuity)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bNotifyWeight = CheckAnimGraphNotifyWeightFilter();
		ReportSanityResult(EString(PE_TEXT("animation graph notify weight filter")), bNotifyWeight);
		if (!bNotifyWeight)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bTickDomain = CheckAnimationTickDomain(InWorld);
		ReportSanityResult(EString(PE_TEXT("animation tick domain independent of actor tickability")), bTickDomain);
		if (!bTickDomain)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bCompRotOrder = CheckBoneComponentRotationOrder();
		ReportSanityResult(EString(PE_TEXT("animation bone component rotation order")), bCompRotOrder);
		if (!bCompRotOrder)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bAddRotMontage = CheckAdditiveRotationAndMontageAlpha();
		ReportSanityResult(EString(PE_TEXT("animation additive rotation and montage alpha")), bAddRotMontage);
		if (!bAddRotMontage)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bFabrikAntiPole = CheckFabrikAntiparallelPole();
		ReportSanityResult(EString(PE_TEXT("animation fabrik antiparallel pole")), bFabrikAntiPole);
		if (!bFabrikAntiPole)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bPhase1Guards = CheckPhase1SafetyGuards();
		ReportSanityResult(EString(PE_TEXT("animation phase1 safety guards")), bPhase1Guards);
		if (!bPhase1Guards)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bPhase1Notify = CheckNotifyFilteringReentrancyAndMontageBlendOut();
		ReportSanityResult(EString(PE_TEXT("animation notify filtering reentrancy and montage blendout")), bPhase1Notify);
		if (!bPhase1Notify)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bHotPathAllocations = CheckAnimationHotPathAllocations();
		ReportSanityResult(EString(PE_TEXT("animation hot path allocations")), bHotPathAllocations);
		if (!bHotPathAllocations)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMmPrunedParity = CheckMotionMatchingPrunedSearchParity();
		ReportSanityResult(EString(PE_TEXT("motion matching pruned search parity")), bMmPrunedParity);
		if (!bMmPrunedParity)
		{
			InOutFailedCount += 1u;
		}

		const BOOL32 bMmHotPath = CheckMotionMatchingHotPathAllocations();
		ReportSanityResult(EString(PE_TEXT("motion matching hot path allocations")), bMmHotPath);
		if (!bMmHotPath)
		{
			InOutFailedCount += 1u;
		}
	}
}

#endif
