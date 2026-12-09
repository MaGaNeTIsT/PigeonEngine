#include <Animation/Graph/AnimationGraphRuntime.h>

#include <Animation/Core/AnimationBoneMask.h>
#include <Animation/Graph/AnimationGraphSlot.h>
#include <Animation/Graph/AnimationGraphStateMachine.h>
#include <Animation/Graph/AnimationGraphTwoBoneIK.h>
#include <Animation/Graph/AnimationGraphCompilePlan.h>
#include <Animation/Graph/AnimationGraphCompileService.h>
#include <Animation/Core/AnimationPoseMath.h>
#include <Animation/MotionMatching/MotionDatabase.h>

#include <cmath>

#include <AnimationAsset/AnimationAsset.h>
#include <AnimationBlendSpaceAsset/AnimationBlendSpaceAsset.h>
#include <AnimGraphAsset/AnimGraphAsset.h>
#include <AnimRetargetAsset/AnimRetargetAsset.h>
#include <MotionDatabaseAsset/MotionDatabaseAsset.h>
#include <Asset/AssetSourceRegistry.h>
#include <Config/EngineConfig.h>
#include <cfloat>
#include <Development/EditorLogManager.h>
#include <IO/FileHelper.h>
#include <SkeletonAsset/SkeletonAsset.h>

namespace PigeonEngine
{
	namespace
	{
		// Recursive graph builds (Graph -> StateMachine -> Graph) run on the animation thread.
		// The stack catches direct/indirect asset cycles before they recurse without bound.
		// Fixed storage avoids thread_local TArray destructors running after the allocator or
		// graph object it references has already been torn down.
		constexpr INT32 GGraphBuildMaxDepth = 16;
		struct FFixedGraphStack
		{
		public:
			PE_NODISCARD INT32 Num() const { return Count; }
			PE_NODISCARD const EAnimGraph* operator[](INT32 InIndex) const
			{
				return ((InIndex >= 0) && (InIndex < Count)) ? Items[InIndex] : nullptr;
			}
			void Push(const EAnimGraph* InGraph)
			{
				if (Count < GGraphBuildMaxDepth)
				{
					Items[Count++] = InGraph;
				}
			}
			void Pop()
			{
				if (Count > 0)
				{
					Items[--Count] = nullptr;
				}
			}
		private:
			const EAnimGraph*	Items[GGraphBuildMaxDepth] = {};
			INT32				Count = 0;
		};
		thread_local FFixedGraphStack GGraphBuildStack;
		thread_local FFixedGraphStack GGraphUpdateStack;
		// Half the L1 distance between normalized BlendList weight vectors needed to start a
		// transient. 0.5 is a full binary switch; smaller edits stay on the linear blend path.
		constexpr FLOAT GBlendListInertiaWeightDelta = 0.5f;
		constexpr FLOAT GBlendListActiveWeight = 1.0e-5f;

		struct FGraphBuildStackScope final
		{
		public:
			explicit FGraphBuildStackScope(const EAnimGraph* InGraph) : Graph(InGraph)
			{
				GGraphBuildStack.Push(InGraph);
			}
			~FGraphBuildStackScope()
			{
				GGraphBuildStack.Pop();
			}
			const EAnimGraph* Graph = nullptr;
		};

		struct FGraphUpdateStackScope final
		{
		public:
			explicit FGraphUpdateStackScope(const EAnimGraph* InGraph) : Graph(InGraph)
			{
				GGraphUpdateStack.Push(InGraph);
			}
			~FGraphUpdateStackScope()
			{
				GGraphUpdateStack.Pop();
			}
			const EAnimGraph* Graph = nullptr;
		};

		BOOL32 AreSkeletonsCompatible(const ESkeleton* InA, const ESkeleton* InB)
		{
			if ((!InA) || (!InB))
			{
				return FALSE;
			}
			if (InA == InB)
			{
				return TRUE;
			}
			const EString NameA = InA->GetSkeletonName();
			const EString NameB = InB->GetSkeletonName();
			return (((NameA.Length() > 0u) && (NameA == NameB)) ? TRUE : FALSE);
		}

		void AddPoseWeight(TArray<FLOAT>& InOutPoseWeights, INT32 InPoseIndex, FLOAT InWeight)
		{
			if ((InPoseIndex < 0) || (InWeight <= 0.0f))
			{
				return;
			}
			// The array is indexed by pose slot; the notify walk pre-sizes it to the pool.
			if (InPoseIndex >= InOutPoseWeights.Num())
			{
				const INT32 OldNum = InOutPoseWeights.Num();
				InOutPoseWeights.SetNum(InPoseIndex + 1);
				for (INT32 Index = OldNum; Index < InOutPoseWeights.Num(); Index++)
				{
					InOutPoseWeights[Index] = 0.0f;
				}
			}
			InOutPoseWeights[InPoseIndex] = EMath::Max(InOutPoseWeights[InPoseIndex], InWeight);
		}

	BOOL32 GetInputPose(const TArray<FAnimPose>* InPoses, const TArray<INT32>& InInputIndices
			, INT32 InInputIndex, const FAnimPose*& OutPose)
		{
			OutPose = nullptr;
			if ((!InPoses) || (InInputIndex < 0) || (InInputIndex >= InInputIndices.Num()))
			{
				return FALSE;
			}
			const INT32 PoseIndex = InInputIndices[InInputIndex];
			if ((PoseIndex < 0) || (PoseIndex >= InPoses->Num()))
			{
				return FALSE;
			}
			OutPose = &(*InPoses)[PoseIndex];
			return TRUE;
		}

		// Loads a node's source animation asset. Editor builds also import it from
		// AssetSources when the PAsset is not on disk yet, the same contract as the graph's
		// own animation and blend-space assets.
		BOOL32 LoadNodeAnimationAsset(const EString& InAssetName, const ESkeletonAnimationAsset*& OutAsset
			, TUniquePtr<FAnimationAssetLease>& OutLease)
		{
			OutAsset = nullptr;
			OutLease.reset();
			if (InAssetName.Length() <= 0u)
			{
				return FALSE;
			}
			BOOL32 bLoaded = EAnimationManager::GetManagerSingleton()->AcquireSkeletonAnimationAsset(
				EBaseSettings::ENGINE_ANIMATION_PATH, InAssetName, OutAsset, OutLease);
#if ENGINE_EDITOR_ONLY
			if (!bLoaded)
			{
				const EString AssetPath = EString(EBaseSettings::ENGINE_ANIMATION_PATH)
					+ InAssetName + EString(PE_TEXT(".PAsset"));
				if (!EFileHelper::IsFileExists(AssetPath))
				{
					FAssetImportSource ImportSource;
					if (EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::ANIMATION, InAssetName, ImportSource))
					{
						const EString JsonPath = ImportSource.ImportPath + ImportSource.ImportName
							+ EString(PE_TEXT(".")) + ImportSource.ImportFileType;
						if (EAnimationManager::GetManagerSingleton()->ImportSkeletonAnimation(
							InAssetName, JsonPath, EBaseSettings::ENGINE_ANIMATION_PATH
							, ImportSource.SkeletonName, ImportSource.RootBoneName, ImportSource.ClipName
							, ImportSource.bReduceAnimationKeys, ImportSource.bQuantizeAnimationKeys
							, ImportSource.Tags, ImportSource.QuantizeBits, ImportSource.bStripRootTranslation
							, ImportSource.ImportBoneLODDepth, ImportSource.SyncMarkers))
						{
							bLoaded = EAnimationManager::GetManagerSingleton()->AcquireSkeletonAnimationAsset(
								EBaseSettings::ENGINE_ANIMATION_PATH, InAssetName, OutAsset, OutLease);
						}
					}
				}
			}
#endif
			return ((bLoaded) && (OutAsset) && (OutAsset->GetStoragedResource())) ? TRUE : FALSE;
		}
	}

	FMotionMatchingSeekDecision ResolveMotionMatchingSameClipSeek(FLOAT InCurrentTimeSeconds
		, FLOAT InFrameTimeSeconds, FLOAT InClipDurationSeconds, FLOAT InFrameDurationSeconds
		, FLOAT InSearchIntervalSeconds, BOOL32 bInBlending)
	{
		FMotionMatchingSeekDecision Decision;
		if (bInBlending != FALSE)
		{
			return Decision;
		}
		if ((InClipDurationSeconds <= 1.0e-5f) || (InFrameDurationSeconds <= 1.0e-5f)
			|| (InSearchIntervalSeconds <= 1.0e-5f) || (InCurrentTimeSeconds < 0.0f))
		{
			return Decision;
		}

		// Only forward seeks. A candidate behind the playhead is either already passed or belongs
		// to the next loop; letting playback reach it is smoother than rewinding.
		const FLOAT Delta = InFrameTimeSeconds - InCurrentTimeSeconds;
		if (Delta <= 0.0f)
		{
			return Decision;
		}

		// Ignore the frame the clip is already standing on (or half a sample around it). The upper
		// bound keeps a mismatched query from teleporting across the clip; the search interval sets
		// the normal correction budget and the cap covers unusually long intervals.
		const FLOAT Deadband = InFrameDurationSeconds * 0.5f;
		const FLOAT MaxAhead = EMath::Min(
			EMath::Max(InSearchIntervalSeconds * 1.5f, InFrameDurationSeconds * 2.0f), 0.25f);
		if ((Delta <= Deadband) || (Delta > MaxAhead))
		{
			return Decision;
		}

		Decision.bSeek = TRUE;
		Decision.AheadSeconds = Delta;
		return Decision;
	}

	BOOL32 ShouldSwitchMotionMatchingClip(FLOAT InBestCost
		, FLOAT InCurrentClipBestCost, BOOL32 bHasCurrentClipCandidate
		, BOOL32 bCurrentClipFinished)
	{
		if (bCurrentClipFinished != FALSE)
		{
			return TRUE;
		}
		if (bHasCurrentClipCandidate == FALSE)
		{
			return TRUE;
		}
		if (InCurrentClipBestCost <= 0.0f)
		{
			return (InBestCost < InCurrentClipBestCost) ? TRUE : FALSE;
		}
		// The threshold is deliberately conservative: on steady input the demo's WalkF/Idle
		// costs differ by only a few percent, while a genuinely wrong clip differs by much more.
		// A cooldown on top prevents search-cost noise from restarting the gait every interval.
		return (InBestCost < (InCurrentClipBestCost * 0.8f)) ? TRUE : FALSE;
	}

	BOOL32 ResolveFootLockChain(const ESkeleton& InSkeleton, INT32 InEndBoneIndex
		, INT32& OutUpperBoneIndex, INT32& OutLowerBoneIndex, INT32& OutEndBoneIndex)
	{
		OutUpperBoneIndex = -1;
		OutLowerBoneIndex = -1;
		OutEndBoneIndex = -1;
		const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
		if ((InEndBoneIndex < 0) || (InEndBoneIndex >= Bones.Num()))
		{
			return FALSE;
		}
		const INT32 LowerIndex = static_cast<INT32>(Bones[InEndBoneIndex].Parent);
		if ((LowerIndex < 0) || (LowerIndex >= Bones.Num()))
		{
			return FALSE;
		}
		const INT32 UpperIndex = static_cast<INT32>(Bones[LowerIndex].Parent);
		if ((UpperIndex < 0) || (UpperIndex >= Bones.Num()))
		{
			return FALSE;
		}
		OutUpperBoneIndex = UpperIndex;
		OutLowerBoneIndex = LowerIndex;
		OutEndBoneIndex = InEndBoneIndex;
		return TRUE;
	}

	void AdvanceFootLockTarget(Vector3& InOutTarget, const FAnimRootMotionDelta& InRootMotion)
	{
		if (InRootMotion.bHasDelta == FALSE)
		{
			return;
		}
		// The actor applies this delta after evaluation; move the component-local target the
		// opposite way so the foot stays planted in world space.
		const Vector3 Unrotated = InOutTarget - InRootMotion.DeltaPosition;
		InOutTarget = QuaternionTransformVector(Quaternion::Inverse(InRootMotion.DeltaRotation), Unrotated);
	}

	BOOL32 ResolveFootGroundHeight(FLOAT InReferenceHeight, FLOAT InGroundHeight
		, FLOAT InMaxStep, FLOAT& OutHeight)
	{
		OutHeight = InReferenceHeight;
		if ((!EMath::IsFinite(InReferenceHeight)) || (!EMath::IsFinite(InGroundHeight))
			|| (!EMath::IsFinite(InMaxStep)) || (InMaxStep < 0.0f))
		{
			return FALSE;
		}
		if (EMath::Abs(InGroundHeight - InReferenceHeight) > InMaxStep)
		{
			return FALSE;
		}
		OutHeight = InGroundHeight;
		return TRUE;
	}

	FLOAT ResolveFootPlacementPelvisOffset(FLOAT InDesiredOffset, FLOAT InMaxOffset)
	{
		if ((!EMath::IsFinite(InDesiredOffset)) || (!EMath::IsFinite(InMaxOffset))
			|| (InMaxOffset < 0.0f))
		{
			return 0.0f;
		}
		return EMath::Clamp(InDesiredOffset, -InMaxOffset, InMaxOffset);
	}

	Quaternion ResolveFootRollDelta(const Vector3& InFootUpAxis, const Vector3& InGroundNormal
		, FLOAT InMaxRollRadians)
	{
		const FLOAT UpLength = InFootUpAxis.Length();
		const FLOAT NormalLength = InGroundNormal.Length();
		if ((UpLength <= 1.0e-4f) || (NormalLength <= 1.0e-4f)
			|| (!EMath::IsFinite(UpLength)) || (!EMath::IsFinite(NormalLength))
			|| (!EMath::IsFinite(InMaxRollRadians)) || (InMaxRollRadians <= 0.0f))
		{
			return Quaternion::Identity();
		}
		const Vector3 FootUp = InFootUpAxis / UpLength;
		const Vector3 GroundNormal = InGroundNormal / NormalLength;
		Quaternion Delta = EAnimPoseMath::MakeShortestFromTo(FootUp, GroundNormal);
		const FLOAT RollAngle = ::acosf(EMath::Clamp(Vector3::Dot(FootUp, GroundNormal)
			, -1.0f, 1.0f));
		if (RollAngle > InMaxRollRadians)
		{
			Delta = Quaternion::SLerp(Quaternion::Identity(), Delta
				, InMaxRollRadians / RollAngle);
		}
		return Quaternion::Normalize(Delta);
	}


	void FAnimNode_GraphSlot::Configure(FAnimMontageStack* InStack, const EString& InSlotName)
	{
		Stack = InStack;
		SlotName = InSlotName;
	}

	void FAnimNode_GraphSlot::SetInputPoseIndex(INT32 InPoseIndex)
	{
		InputPoseIndex = InPoseIndex;
	}

	void FAnimNode_GraphSlot::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		if (Stack)
		{
			Stack->Evaluate(InContext, InputPoseIndex, SlotName, OutPose);
			return;
		}
		if ((InContext.Poses) && (InputPoseIndex >= 0) && (InputPoseIndex < InContext.Poses->Num()))
		{
			OutPose.CopyFrom((*InContext.Poses)[InputPoseIndex]);
		}
		else
		{
			OutPose.Reset(0);
		}
	}

	BOOL32 FAnimNode_GraphSlot::UsesSlotNode() const
	{
		return TRUE;
	}

	void FAnimNode_GraphSlot::DistributeNotifyWeight(FLOAT InWeight, TArray<FLOAT>& InOutPoseWeights) const
	{
		AddPoseWeight(InOutPoseWeights, InputPoseIndex, InWeight);
	}

	void FAnimNode_GraphTwoBoneIK::Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
		, const FAnimParameterBlock* InParameters, const FAnimGraphExternalContext* InContext)
	{
		ExternalContext = InContext;
		Parameters = InParameters;
		NodeWeight = InNode.Weight;
		WeightParameterIndex = -1;
		TargetParameterIndex = -1;
		PoleParameterIndex = -1;
		bHasAuthoredSettings = FALSE;
		if (Parameters)
		{
			if (InNode.WeightParameter.Length() > 0u)
			{
				WeightParameterIndex = Parameters->FindIndex(InNode.WeightParameter);
			}
			if (InNode.TargetParameter.Length() > 0u)
			{
				TargetParameterIndex = Parameters->FindIndex(InNode.TargetParameter);
			}
			if (InNode.PoleParameter.Length() > 0u)
			{
				PoleParameterIndex = Parameters->FindIndex(InNode.PoleParameter);
			}
		}
		if ((InSkeleton) && (InNode.BoneName.Length() > 0u))
		{
			USHORT EndIndex = 0u;
			if (InSkeleton->GetBoneMapping().FindValue(InNode.BoneName, EndIndex))
			{
				const TArray<EBoneData>& Bones = InSkeleton->GetBonePart();
				const SHORT LowerIndex = ((EndIndex < Bones.Num()) ? Bones[EndIndex].Parent : -2);
				const SHORT UpperIndex = ((LowerIndex >= 0) && (LowerIndex < Bones.Num()))
					? Bones[LowerIndex].Parent : -2;
				if ((UpperIndex >= 0) && (LowerIndex >= 0))
				{
					AuthoredSettings.UpperBoneIndex = UpperIndex;
					AuthoredSettings.LowerBoneIndex = LowerIndex;
					AuthoredSettings.EndBoneIndex = EndIndex;
					bHasAuthoredSettings = TRUE;
				}
			}
		}
	}

	void FAnimNode_GraphTwoBoneIK::SetInputPoseIndex(INT32 InPoseIndex)
	{
		InputPoseIndex = InPoseIndex;
		IKNode.SetInputPoseIndex(InPoseIndex);
	}

	void FAnimNode_GraphTwoBoneIK::Update(const FAnimUpdateContext& InContext)
	{
		(void)InContext;
		IKNode.SetInputPoseIndex(InputPoseIndex);
		FLOAT NodeWeightValue = NodeWeight;
		if ((WeightParameterIndex >= 0) && (Parameters)
			&& (Parameters->GetType(WeightParameterIndex) == EAnimParameterValueType::Float))
		{
			NodeWeightValue = Parameters->GetFloat(WeightParameterIndex);
		}
		if (bHasAuthoredSettings != FALSE)
		{
			Settings = AuthoredSettings;
			if ((TargetParameterIndex >= 0) && (Parameters)
				&& (Parameters->GetType(TargetParameterIndex) == EAnimParameterValueType::Vector))
			{
				Settings.TargetLocation = Parameters->GetVector(TargetParameterIndex);
			}
			if ((PoleParameterIndex >= 0) && (Parameters)
				&& (Parameters->GetType(PoleParameterIndex) == EAnimParameterValueType::Vector))
			{
				Settings.PoleLocation = Parameters->GetVector(PoleParameterIndex);
				Settings.bUsePole = TRUE;
			}
			Weight = EMath::Clamp(NodeWeightValue, 0.0f, 1.0f);
			bSettingsValid = TRUE;
			IKNode.SetSettings(Settings, Weight);
			IKNode.SetEnabled(TRUE);
			return;
		}
		if ((ExternalContext) && (ExternalContext->bTwoBoneIKValid))
		{
			Settings = ExternalContext->TwoBoneIKSettings;
			Weight = ExternalContext->TwoBoneIKWeight * EMath::Clamp(NodeWeightValue, 0.0f, 1.0f);
			bSettingsValid = TRUE;
			IKNode.SetSettings(Settings, Weight);
			IKNode.SetEnabled(TRUE);
			return;
		}
		bSettingsValid = FALSE;
		IKNode.SetEnabled(FALSE);
	}

	void FAnimNode_GraphTwoBoneIK::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		IKNode.Evaluate(InContext, OutPose);
	}

	BOOL32 FAnimNode_GraphTwoBoneIK::UsesIKNode() const
	{
		return TRUE;
	}

	void FAnimNode_GraphTwoBoneIK::DistributeNotifyWeight(FLOAT InWeight, TArray<FLOAT>& InOutPoseWeights) const
	{
		AddPoseWeight(InOutPoseWeights, InputPoseIndex, InWeight);
	}

	void FAnimNode_GraphFabrik::Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
		, const FAnimParameterBlock* InParameters)
	{
		Parameters = InParameters;
		NodeWeight = InNode.Weight;
		WeightParameterIndex = -1;
		TargetParameterIndex = -1;
		PoleParameterIndex = -1;
		bHasAuthoredSettings = FALSE;
		FabrikNode.SetSettings(FFabrikSettings(), 0.0f);
		FFabrikSettings Settings;
		Settings.Iterations = EMath::Clamp(InNode.FabrikIterations, 1, 32);
		Settings.Tolerance = EMath::Max(InNode.FabrikTolerance, 0.0f);
		if (Parameters)
		{
			if (InNode.WeightParameter.Length() > 0u)
			{
				WeightParameterIndex = Parameters->FindIndex(InNode.WeightParameter);
			}
			if (InNode.TargetParameter.Length() > 0u)
			{
				TargetParameterIndex = Parameters->FindIndex(InNode.TargetParameter);
			}
			if (InNode.PoleParameter.Length() > 0u)
			{
				PoleParameterIndex = Parameters->FindIndex(InNode.PoleParameter);
			}
		}
		if ((!InSkeleton) || (InNode.BoneName.Length() <= 0u)
			|| (InNode.ChainLength < 2) || (InNode.ChainLength > 16))
		{
			return;
		}
		USHORT EndIndex = 0u;
		if (!InSkeleton->GetBoneMapping().FindValue(InNode.BoneName, EndIndex))
		{
			return;
		}
		const TArray<EBoneData>& Bones = InSkeleton->GetBonePart();
		if (EndIndex >= Bones.Num())
		{
			return;
		}
		TArray<INT32> Chain;
		Chain.SetNum(InNode.ChainLength);
		INT32 CurrentIndex = static_cast<INT32>(EndIndex);
		for (INT32 JointIndex = InNode.ChainLength - 1; JointIndex >= 0; JointIndex--)
		{
			if ((CurrentIndex < 0) || (CurrentIndex >= Bones.Num()))
			{
				return;
			}
			Chain[JointIndex] = CurrentIndex;
			if (JointIndex > 0)
			{
				CurrentIndex = Bones[CurrentIndex].Parent;
				if (CurrentIndex < 0)
				{
					return;
				}
			}
		}
		bHasAuthoredSettings = TRUE;
		Settings.ChainBoneIndices = Chain;
		FabrikNode.SetSettings(Settings, 0.0f);
	}

	void FAnimNode_GraphFabrik::SetInputPoseIndex(INT32 InPoseIndex)
	{
		InputPoseIndex = InPoseIndex;
		FabrikNode.SetInputPoseIndex(InPoseIndex);
	}

	void FAnimNode_GraphFabrik::Update(const FAnimUpdateContext& InContext)
	{
		(void)InContext;
		FabrikNode.SetInputPoseIndex(InputPoseIndex);
		if (bHasAuthoredSettings == FALSE)
		{
			FabrikNode.SetRuntimeTarget(Vector3::Zero(), Vector3::Zero(), FALSE, 0.0f);
			return;
		}
		FLOAT NodeWeightValue = NodeWeight;
		if ((WeightParameterIndex >= 0) && (Parameters)
			&& (Parameters->GetType(WeightParameterIndex) == EAnimParameterValueType::Float))
		{
			NodeWeightValue = Parameters->GetFloat(WeightParameterIndex);
		}
		Vector3 TargetLocation = Vector3::Zero();
		if ((TargetParameterIndex >= 0) && (Parameters)
			&& (Parameters->GetType(TargetParameterIndex) == EAnimParameterValueType::Vector))
		{
			TargetLocation = Parameters->GetVector(TargetParameterIndex);
		}
		else
		{
			NodeWeightValue = 0.0f;
		}
		Vector3 PoleLocation = Vector3::Zero();
		BOOL32 bUsePole = FALSE;
		if ((PoleParameterIndex >= 0) && (Parameters)
			&& (Parameters->GetType(PoleParameterIndex) == EAnimParameterValueType::Vector))
		{
			PoleLocation = Parameters->GetVector(PoleParameterIndex);
			bUsePole = TRUE;
		}
		Weight = EMath::Clamp(NodeWeightValue, 0.0f, 1.0f);
		FabrikNode.SetRuntimeTarget(TargetLocation, PoleLocation, bUsePole, Weight);
		FabrikNode.SetEnabled(TRUE);
	}

	void FAnimNode_GraphFabrik::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		FabrikNode.Evaluate(InContext, OutPose);
	}

	BOOL32 FAnimNode_GraphFabrik::UsesIKNode() const
	{
		return bHasAuthoredSettings;
	}

	void FAnimNode_GraphFabrik::DistributeNotifyWeight(FLOAT InWeight, TArray<FLOAT>& InOutPoseWeights) const
	{
		AddPoseWeight(InOutPoseWeights, InputPoseIndex, InWeight);
	}

	void FAnimNode_GraphCurve::Configure(const EAnimGraphNode& InNode, const FAnimParameterBlock* InParameters)
	{
		Parameters = InParameters;
		CurveName = InNode.CurveName;
		CurveMode = InNode.CurveMode;
		Value = InNode.CurveValue;
		Scale = InNode.CurveScale;
		Offset = InNode.CurveOffset;
		ParameterIndex = -1;
		if ((Parameters) && (InNode.CurveParameter.Length() > 0u))
		{
			ParameterIndex = Parameters->FindIndex(InNode.CurveParameter);
		}
	}

	void FAnimNode_GraphCurve::SetInputPoseIndex(INT32 InPoseIndex)
	{
		InputPoseIndex = InPoseIndex;
	}

	void FAnimNode_GraphCurve::DistributeNotifyWeight(FLOAT InWeight, TArray<FLOAT>& InOutPoseWeights) const
	{
		AddPoseWeight(InOutPoseWeights, InputPoseIndex, InWeight);
	}

	void FAnimNode_GraphCurve::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		if ((InContext.Poses) && (InputPoseIndex >= 0) && (InputPoseIndex < InContext.Poses->Num()))
		{
			OutPose.CopyFrom((*InContext.Poses)[InputPoseIndex]);
		}
		else
		{
			OutPose.Reset(0);
		}
		if (CurveName.Length() <= 0u)
		{
			return;
		}
		if (CurveMode == EString("Set"))
		{
			FLOAT CurveValue = Value;
			if ((ParameterIndex >= 0) && (Parameters))
			{
				CurveValue = Parameters->GetFloat(ParameterIndex);
			}
			EAnimCurveMath::SetValue(OutPose.Curves, CurveName, (CurveValue * Scale) + Offset);
			return;
		}
		if ((ParameterIndex < 0) || (!InContext.ParameterWrites))
		{
			return;
		}
		FAnimCurveParameterWrite Write;
		Write.ParameterIndex = ParameterIndex;
		Write.Value = (EAnimCurveMath::FindValue(OutPose.Curves, CurveName, Value) * Scale) + Offset;
		InContext.ParameterWrites->Add(Write);
	}

	BOOL32 FAnimNode_GraphRetarget::Configure(const EAnimGraphNode& InNode
		, const ESkeleton* InSourceSkeleton, const ESkeleton* InTargetSkeleton
		, const ESkeletonAnimation* InSourceAnimation, const EAnimRetarget* InRetarget
		, EString& OutError)
	{
		SourceSkeleton = InSourceSkeleton;
		TargetSkeleton = InTargetSkeleton;
		Clip = nullptr;
		ClipIndex = -1;
		ExternalContext = nullptr;
		bPoseInput = FALSE;
		bWarnedSourcePoseMismatch = FALSE;
		ConsumedSourcePoseVersion = 0xFFFFFFFFu;
		SourcePlayer.Reset();
		Retargeter.Reset();
		OutError = EString();
		if ((!SourceSkeleton) || (!TargetSkeleton) || (!InSourceAnimation) || (!InRetarget))
		{
			OutError = EString("Retarget node is missing its source skeleton, target skeleton, animation or asset.");
			return FALSE;
		}
		if (InRetarget->bAdditive != FALSE)
		{
			OutError = EString("Additive RetargetAsset must be baked and consumed by an Additive node; the Retarget source node does not apply additive deltas.");
			return FALSE;
		}
		if ((InRetarget->TargetSkeletonName.Length() > 0u)
			&& (TargetSkeleton->GetSkeletonName().Length() > 0u)
			&& (InRetarget->TargetSkeletonName != TargetSkeleton->GetSkeletonName()))
		{
			OutError = EString("Retarget asset target skeleton '") + InRetarget->TargetSkeletonName
				+ EString("' does not match the graph skeleton '") + TargetSkeleton->GetSkeletonName()
				+ EString("'.");
			return FALSE;
		}
		if (!SourceBinding.Bind(SourceSkeleton, InSourceAnimation))
		{
			OutError = EString("Retarget source animation could not bind to the source skeleton.");
			return FALSE;
		}
		if (!InSourceAnimation->GetAnimationClipMapping().FindValue(InNode.ClipName, ClipIndex))
		{
			OutError = EString("Retarget source clip is missing: ") + InNode.ClipName;
			return FALSE;
		}
		Clip = InSourceAnimation->GetAnimationClip(ClipIndex);
		if (!Clip)
		{
			OutError = EString("Retarget source clip is invalid: ") + InNode.ClipName;
			return FALSE;
		}
		if (!Retargeter.Build(*SourceSkeleton, *TargetSkeleton, *InRetarget, OutError))
		{
			return FALSE;
		}
		SourcePlayer.SetClip(Clip, ClipIndex);
		SourcePlayer.SetLoopMode(InNode.LoopMode);
		SourcePlayer.SetPlayRate(InNode.PlayRate);
		SourcePlayer.SetPositionSeconds(0.0f);
		SourcePlayer.Play();
		SampleAndRetarget();
		return RetargetedPose.bValid;
	}

	BOOL32 FAnimNode_GraphRetarget::ConfigurePoseInput(const EAnimGraphNode& InNode
		, const ESkeleton* InSourceSkeleton, const ESkeleton* InTargetSkeleton
		, const EAnimRetarget* InRetarget, const FAnimGraphExternalContext* InContext
		, EString& OutError)
	{
		SourceSkeleton = InSourceSkeleton;
		TargetSkeleton = InTargetSkeleton;
		Clip = nullptr;
		ClipIndex = -1;
		ExternalContext = InContext;
		bPoseInput = TRUE;
		bWarnedSourcePoseMismatch = FALSE;
		ConsumedSourcePoseVersion = 0xFFFFFFFFu;
		SourceBinding.Unbind();
		SourcePlayer.Reset();
		Retargeter.Reset();
		SourceScratch = FAnimPose();
		RetargetedPose = FAnimPose();
		OutError = EString();
		if ((!SourceSkeleton) || (!TargetSkeleton) || (!InRetarget))
		{
			OutError = EString("RetargetPose node is missing its source skeleton, target skeleton or asset.");
			return FALSE;
		}
		if (InRetarget->bAdditive != FALSE)
		{
			OutError = EString("Additive RetargetAsset cannot be used by a RetargetPose node; bake it and use an Additive node.");
			return FALSE;
		}
		if ((InRetarget->TargetSkeletonName.Length() > 0u)
			&& (TargetSkeleton->GetSkeletonName().Length() > 0u)
			&& (InRetarget->TargetSkeletonName != TargetSkeleton->GetSkeletonName()))
		{
			OutError = EString("Retarget asset target skeleton '") + InRetarget->TargetSkeletonName
				+ EString("' does not match the graph skeleton '") + TargetSkeleton->GetSkeletonName()
				+ EString("'.");
			return FALSE;
		}
		(void)InNode;
		return Retargeter.Build(*SourceSkeleton, *TargetSkeleton, *InRetarget, OutError);
	}

	void FAnimNode_GraphRetarget::SampleAndRetarget()
	{
		if ((!SourceSkeleton) || (!TargetSkeleton) || (!Clip))
		{
			RetargetedPose.bValid = FALSE;
			return;
		}
		SourceScratch.ResetToDefault(*SourceSkeleton);
		if (!SourcePlayer.Evaluate(SourceBinding, SourceScratch))
		{
			RetargetedPose.bValid = FALSE;
			return;
		}
		RetargetScratchPose();
	}

	void FAnimNode_GraphRetarget::RetargetScratchPose()
	{
		if ((!SourceSkeleton) || (!TargetSkeleton) || (!SourceScratch.bValid)
			|| (!Retargeter.IsValid()))
		{
			RetargetedPose.bValid = FALSE;
			return;
		}
		// Write the retarget output straight into the cached pose; RetargetPose preserves the
		// destination capacity instead of returning a fresh array.
		if (!Retargeter.RetargetPose(SourceScratch.LocalTransforms, RetargetedPose.LocalTransforms))
		{
			RetargetedPose.bValid = FALSE;
			return;
		}
		RetargetedPose.Curves.SetNum(SourceScratch.Curves.Num());
		for (INT32 CurveIndex = 0; CurveIndex < SourceScratch.Curves.Num(); CurveIndex++)
		{
			RetargetedPose.Curves[CurveIndex] = SourceScratch.Curves[CurveIndex];
		}
		RetargetedPose.RootMotion = FAnimRootMotionDelta();
		RetargetedPose.bValid = TRUE;
	}

	void FAnimNode_GraphRetarget::UpdateSourcePoseInput()
	{
		if (!ExternalContext)
		{
			RetargetedPose.bValid = FALSE;
			return;
		}
		const FAnimGraphExternalPose& SourceInput = ExternalContext->RetargetSourcePose;
		if (SourceInput.Version == ConsumedSourcePoseVersion)
		{
			return;
		}
		ConsumedSourcePoseVersion = SourceInput.Version;
		if ((SourceInput.Version == 0u) || (!SourceInput.Skeleton)
			|| (!SourceInput.LocalTransforms) || (SourceInput.LocalTransforms->Num() == 0))
		{
			// No pose injected (or it was cleared); stay on the bind pose without warning.
			RetargetedPose.bValid = FALSE;
			return;
		}
		const INT32 SourceBoneNum = (SourceSkeleton ? SourceSkeleton->GetBoneCount() : 0);
		const BOOL32 bSkeletonMatches = AreSkeletonsCompatible(SourceInput.Skeleton, SourceSkeleton);
		const BOOL32 bPoseMatches = ((SourceInput.LocalTransforms)
			&& (SourceInput.LocalTransforms->Num() == SourceBoneNum) && (SourceBoneNum > 0)) ? TRUE : FALSE;
		if ((bSkeletonMatches == FALSE) || (bPoseMatches == FALSE))
		{
			RetargetedPose.bValid = FALSE;
			if (bWarnedSourcePoseMismatch == FALSE)
			{
				bWarnedSourcePoseMismatch = TRUE;
				const EString SourceName = (SourceInput.Skeleton ? SourceInput.Skeleton->GetSkeletonName() : EString("null"));
				const EString ExpectedName = (SourceSkeleton ? SourceSkeleton->GetSkeletonName() : EString("null"));
				PE_LOG_WARN(EString("AnimGraph RetargetPose: external pose skeleton '") + SourceName
					+ EString("' does not match '") + ExpectedName + EString("' or has the wrong bone count."));
			}
			return;
		}
		bWarnedSourcePoseMismatch = FALSE;
		SourceScratch.LocalTransforms.SetNum(SourceInput.LocalTransforms->Num());
		for (INT32 BoneIndex = 0; BoneIndex < SourceInput.LocalTransforms->Num(); BoneIndex++)
		{
			SourceScratch.LocalTransforms[BoneIndex] = (*SourceInput.LocalTransforms)[BoneIndex];
		}
		SourceScratch.Curves.SetNum(SourceInput.Curves ? SourceInput.Curves->Num() : 0);
		if (SourceInput.Curves)
		{
			for (INT32 CurveIndex = 0; CurveIndex < SourceInput.Curves->Num(); CurveIndex++)
			{
				SourceScratch.Curves[CurveIndex] = (*SourceInput.Curves)[CurveIndex];
			}
		}
		SourceScratch.RootMotion = FAnimRootMotionDelta();
		SourceScratch.bValid = TRUE;
		RetargetScratchPose();
	}

	void FAnimNode_GraphRetarget::Update(const FAnimUpdateContext& InContext)
	{
		if (bPoseInput != FALSE)
		{
			UpdateSourcePoseInput();
			return;
		}
		if ((!Clip) || (!SourcePlayer.IsPlaying()))
		{
			return;
		}
		SourcePlayer.Advance(InContext.DeltaSeconds);
		SampleAndRetarget();
	}

	void FAnimNode_GraphRetarget::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		if (RetargetedPose.bValid != FALSE)
		{
			const FBoneContainer* Container = InContext.BoneContainer;
			if ((Container) && (Container->IsValid()) && (TargetSkeleton)
				&& (Container->GetBoneNum() < TargetSkeleton->GetBoneCount()))
			{
				OutPose.ResetToDefault(*TargetSkeleton, *Container);
				for (INT32 CompactIndex = 0; CompactIndex < Container->GetBoneNum(); CompactIndex++)
				{
					const INT32 SkeletonIndex = Container->GetSkeletonBoneIndex(CompactIndex);
					if ((SkeletonIndex >= 0) && (SkeletonIndex < RetargetedPose.LocalTransforms.Num()))
					{
						OutPose.LocalTransforms[CompactIndex] = RetargetedPose.LocalTransforms[SkeletonIndex];
					}
				}
				OutPose.Curves.SetNum(RetargetedPose.Curves.Num());
				for (INT32 CurveIndex = 0; CurveIndex < RetargetedPose.Curves.Num(); CurveIndex++)
				{
					OutPose.Curves[CurveIndex] = RetargetedPose.Curves[CurveIndex];
				}
				OutPose.bValid = TRUE;
				return;
			}
			OutPose.CopyFrom(RetargetedPose);
			return;
		}
		if (TargetSkeleton)
		{
			OutPose.ResetToDefault(*TargetSkeleton);
			OutPose.bValid = TRUE;
			return;
		}
		OutPose.Reset(0);
	}

	void FAnimNode_GraphRetarget::Pause()
	{
		if (bPoseInput == FALSE)
		{
			SourcePlayer.Pause();
		}
	}

	void FAnimNode_GraphRetarget::Resume()
	{
		if (bPoseInput == FALSE)
		{
			SourcePlayer.Play();
		}
	}

	void FAnimNode_GraphRetarget::Stop()
	{
		if (bPoseInput != FALSE)
		{
			// Re-consume the next injected pose even if its version did not change.
			RetargetedPose.bValid = FALSE;
			ConsumedSourcePoseVersion = 0xFFFFFFFFu;
			return;
		}
		SourcePlayer.Reset();
		RetargetedPose.bValid = FALSE;
	}

	void FAnimNode_GraphRetarget::SetPlayRate(FLOAT InPlayRate)
	{
		if (bPoseInput == FALSE)
		{
			SourcePlayer.SetPlayRate(InPlayRate);
		}
	}

	void FAnimNode_GraphRetarget::SetPositionSeconds(FLOAT InPositionSeconds)
	{
		if (bPoseInput != FALSE)
		{
			return;
		}
		SourcePlayer.SetPositionSeconds(InPositionSeconds);
		SampleAndRetarget();
	}

	BOOL32 FAnimNode_GraphRetarget::IsPlaying() const
	{
		return ((bPoseInput != FALSE) ? RetargetedPose.bValid : SourcePlayer.IsPlaying());
	}

	void FAnimNode_GraphRetarget::GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const
	{
		if ((bPoseInput == FALSE) && (SourcePlayer.GetClip()) && (SourcePlayer.IsPlaying()))
		{
			OutPlayers.Add(&SourcePlayer);
		}
	}

	BOOL32 FAnimNode_GraphMotionMatching::Configure(const EAnimGraphNode& InNode
		, const ESkeleton* InSkeleton, const EAnimMotionDatabase* InDatabase
		, const TArray<const ESkeletonAnimation*>& InAnimations
		, const FBoneContainer* InBoneContainer
		, const FAnimGraphExternalContext* InContext
		, const TSharedPtr<const FMotionDatabaseBakedData>& InSharedBakedData, EString& OutError)
	{
		Skeleton = InSkeleton;
		Database = InDatabase;
		BoneContainer = InBoneContainer;
		BoneContainerVersion = ((InBoneContainer) && (InBoneContainer->IsValid())
			? InBoneContainer->GetVersion() : 0u);
		ExternalContext = InContext;
		Animations = InAnimations;
		BlendTime = EMath::Max(InNode.BlendTime, 0.0f);
		SearchInterval = EMath::Max(InNode.SearchInterval, 0.01f);
		bDebugLog = InNode.bMotionMatchingDebugLog;
		CurrentBindingIndex = -1;
		PreviousBindingIndex = -1;
		CurrentFrameIndex = -1;
		bBlending = FALSE;
		BlendRemaining = 0.0f;
		ActiveBlendTime = 0.0f;
		SearchRemaining = 0.0f;
		bHasPreviousRoot = FALSE;
		RootMotionExtractor.Reset();
		bHasLastFootPositions = FALSE;
		bHasLastPoseFootPositions = FALSE;
		bHasMinPoseFootHeights = FALSE;
		LastPoseFootPositions.Empty();
		LastFootContactMask = 0u;
		FootContactSeconds[0] = 0.0f;
		FootContactSeconds[1] = 0.0f;
		FootSlideSpeeds[0] = 0.0f;
		FootSlideSpeeds[1] = 0.0f;
		ValidationIssues.Empty();
		Inertialization.Reset();
		bInertializationEnabled = FALSE;
		bFootPlacementEnabled = FALSE;
		PelvisBoneIndex = -1;
		PelvisOffsetSmoothed = 0.0f;
		bHasLastSampledPose = FALSE;
		LastSampledPose.SetNum(0);
		SampledPoseVelocity.SetNum(0);
		SampledPoseAngularVelocity.SetNum(0);
		InertializationExcludedBones.Empty();
		bLastSearchSeeked = FALSE;
		LastSeekAheadSeconds = 0.0f;
		SameClipSeekCount = 0;
		bLastSwitchSuppressed = FALSE;
		LastCurrentClipBestCost = 0.0f;
		ClipSwitchCooldownRemaining = 0.0f;
		bCommittedOneShot = FALSE;
		bPendingLandHandoff = FALSE;
		CommittedClipIndex = -1;
		CommittedRole = EMotionDatabaseClipRole::Auto;
		bForceSwitchAfterOneShot = FALSE;
		bLastRoleFallback = FALSE;
		bLastIntentJumpPressed = FALSE;
		bLastIntentLanded = FALSE;
		bLastIntentCrouched = FALSE;
		LastIntentGroundState = EMotionMatchingGroundState::Grounded;
		bHasPendingSeekRootMotion = FALSE;
		PendingSeekRootMotion = FAnimRootMotionDelta();
		CurrentPose = FAnimPose();
		PreviousPose = FAnimPose();
		BakedData.reset();
		OutError = EString();
		if ((!Skeleton) || (!Database) || (!Database->IsValid()))
		{
			OutError = EString("MotionMatching node is missing its skeleton or database.");
			return FALSE;
		}
		if (Animations.Num() != Database->Clips.Num())
		{
			OutError = EString("MotionMatching node animation list does not match the database clips.");
			return FALSE;
		}
		const USHORT* RootBone = Skeleton->GetBoneMapping().FindValueAsPtr(Database->RootBone);
		RootBoneIndex = (RootBone ? static_cast<INT32>(*RootBone) : -1);
		if (RootBoneIndex < 0)
		{
			OutError = EString("MotionMatching root bone is missing: ") + Database->RootBone;
			return FALSE;
		}
		FootBoneIndices[0] = -1;
		FootBoneIndices[1] = -1;
		for (INT32 FootIndex = 0; (FootIndex < 2) && (FootIndex < Database->FootBones.Num()); FootIndex++)
		{
			const USHORT* FootBone = Skeleton->GetBoneMapping().FindValueAsPtr(Database->FootBones[FootIndex]);
			FootBoneIndices[FootIndex] = (FootBone ? static_cast<INT32>(*FootBone) : -1);
		}
		Database->CollectValidationIssues(ValidationIssues);
		for (INT32 IssueIndex = 0; IssueIndex < ValidationIssues.Num(); IssueIndex++)
		{
			const FMotionDatabaseValidationIssue& Issue = ValidationIssues[IssueIndex];
			PE_LOG_WARN(EString("[MotionMatching] database '") + Database->Name
				+ EString("' ") + Issue.Field + EString(": ") + Issue.Message);
		}
		bFootLockEnabled = Database->bFootLockEnabled;
		FootLockWeightSetting = Database->FootLockWeight;
		FootLockBlendSeconds = Database->FootLockBlendSeconds;
		bInertializationEnabled = Database->bInertializationEnabled;
		bFootPlacementEnabled = Database->bFootPlacementEnabled;
		FootGroundTraceDistance = Database->FootGroundTraceDistance;
		FootGroundMaxStep = Database->FootGroundMaxStep;
		FootPlacementMaxPelvisOffset = Database->FootPlacementMaxPelvisOffset;
		FootRollWeight = Database->FootRollWeight;
		PelvisOffsetSmoothed = 0.0f;
		PelvisBoneIndex = -1;
		if (bFootPlacementEnabled != FALSE)
		{
			const USHORT* PelvisBone = Skeleton->GetBoneMapping().FindValueAsPtr(Database->PelvisBone);
			PelvisBoneIndex = (PelvisBone ? static_cast<INT32>(*PelvisBone) : -1);
			if (PelvisBoneIndex < 0)
			{
				PE_LOG_WARN(EString("[MotionMatching] foot placement pelvis bone is missing: ")
					+ Database->PelvisBone);
			}
		}
		const INT32 RootCompactIndex = ResolveCompactBoneIndex(RootBoneIndex);
		if (RootCompactIndex >= 0)
		{
			InertializationExcludedBones.Add(RootCompactIndex);
		}
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			FootLockUpperBone[FootIndex] = -1;
			FootLockLowerBone[FootIndex] = -1;
			FootLockEndBone[FootIndex] = -1;
			INT32 EndBoneIndex = -1;
			if (FootIndex < Database->FootLockBones.Num())
			{
				const USHORT* LockBone = Skeleton->GetBoneMapping().FindValueAsPtr(
					Database->FootLockBones[FootIndex]);
				EndBoneIndex = (LockBone ? static_cast<INT32>(*LockBone) : -1);
			}
			if (EndBoneIndex < 0)
			{
				EndBoneIndex = FootBoneIndices[FootIndex];
			}
			if (!ResolveFootLockChain(*Skeleton, EndBoneIndex, FootLockUpperBone[FootIndex]
				, FootLockLowerBone[FootIndex], FootLockEndBone[FootIndex]))
			{
				FootLockUpperBone[FootIndex] = -1;
				FootLockLowerBone[FootIndex] = -1;
				FootLockEndBone[FootIndex] = -1;
				if (bFootLockEnabled != FALSE)
				{
					PE_LOG_WARN(EString("[MotionMatching] foot lock chain is invalid for foot ")
						+ EString::FromInt(static_cast<UINT32>(FootIndex)));
				}
			}
		}
		ResetFootLockState();
		TArray<EBoneTransform> BindPose;
		BindPose.SetNum(Skeleton->GetBoneCount());
		for (INT32 BoneIndex = 0; BoneIndex < Skeleton->GetBoneCount(); BoneIndex++)
		{
			const EBoneData& Bone = Skeleton->GetBonePart()[BoneIndex];
			BindPose[BoneIndex] = EBoneTransform(Bone.DefaultPosition, Bone.DefaultRotation, Bone.DefaultScaling);
		}
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			FootRollBoneUpAxis[FootIndex] = Vector3::YVector();
			if (FootLockEndBone[FootIndex] >= 0)
			{
				const Quaternion BindRotation = EAnimPoseMath::GetBoneComponentRotation(*Skeleton, BindPose
					, FootLockEndBone[FootIndex]);
				FootRollBoneUpAxis[FootIndex] = Vector3::Normalize(QuaternionTransformVector(
					Quaternion::Inverse(BindRotation), Database->FootContactUpAxis));
			}
		}
		Bindings.SetNum(Database->Clips.Num());
		AnimationClipIndices.SetNum(Database->Clips.Num());
		for (INT32 ClipIndex = 0; ClipIndex < Database->Clips.Num(); ClipIndex++)
		{
			const ESkeletonAnimation* Animation = Animations[ClipIndex];
			if (!Animation)
			{
				OutError = EString("MotionMatching animation is missing: ")
					+ Database->Clips[ClipIndex].AnimationAssetName;
				return FALSE;
			}
			if (!Bindings[ClipIndex].Bind(Skeleton, Animation))
			{
				OutError = EString("MotionMatching animation could not bind: ")
					+ Database->Clips[ClipIndex].AnimationAssetName;
				return FALSE;
			}
			if (!Animation->GetAnimationClipMapping().FindValue(Database->Clips[ClipIndex].ClipName
				, AnimationClipIndices[ClipIndex]))
			{
				OutError = EString("MotionMatching clip is missing: ") + Database->Clips[ClipIndex].ClipName;
				return FALSE;
			}
		}
		if ((InSharedBakedData) && (InSharedBakedData->Frames.Num() > 0))
		{
			BakedData = InSharedBakedData;
			return TRUE;
		}
		TSharedPtr<FMotionDatabaseBakedData> LocalBakedData
			= EMemory::MakeShared<FMotionDatabaseBakedData>();
		if ((!LocalBakedData)
			|| (!FAnimMotionDatabaseBaker::Bake(*Database, *Skeleton, Animations, *LocalBakedData, OutError)))
		{
			return FALSE;
		}
		BakedData = LocalBakedData;
		return TRUE;
	}

	void FAnimNode_GraphMotionMatching::SetBoneContainer(const FBoneContainer* InBoneContainer)
	{
		const UINT32 NewVersion = ((InBoneContainer) && (InBoneContainer->IsValid())
			? InBoneContainer->GetVersion() : 0u);
		if ((BoneContainer == InBoneContainer) && (BoneContainerVersion == NewVersion))
		{
			return;
		}
		BoneContainer = InBoneContainer;
		BoneContainerVersion = NewVersion;
		bBlending = FALSE;
		BlendRemaining = 0.0f;
		ActiveBlendTime = 0.0f;
		bHasPreviousRoot = FALSE;
		RootMotionExtractor.Reset();
		bHasLastFootPositions = FALSE;
		bHasLastPoseFootPositions = FALSE;
		bHasMinPoseFootHeights = FALSE;
		LastPoseFootPositions.Empty();
		LastFootContactMask = 0u;
		FootContactSeconds[0] = 0.0f;
		FootContactSeconds[1] = 0.0f;
		FootSlideSpeeds[0] = 0.0f;
		FootSlideSpeeds[1] = 0.0f;
		ResetFootLockState();
		Inertialization.Reset();
		bHasLastSampledPose = FALSE;
		LastSampledPose.SetNum(0);
		SampledPoseVelocity.SetNum(0);
		SampledPoseAngularVelocity.SetNum(0);
		InertializationExcludedBones.Empty();
		const INT32 RootCompactIndex = ResolveCompactBoneIndex(RootBoneIndex);
		if (RootCompactIndex >= 0)
		{
			InertializationExcludedBones.Add(RootCompactIndex);
		}
		bLastSearchSeeked = FALSE;
		LastSeekAheadSeconds = 0.0f;
		bLastSwitchSuppressed = FALSE;
		LastCurrentClipBestCost = 0.0f;
		ClipSwitchCooldownRemaining = 0.0f;
		bCommittedOneShot = FALSE;
		bPendingLandHandoff = FALSE;
		CommittedClipIndex = -1;
		CommittedRole = EMotionDatabaseClipRole::Auto;
		bForceSwitchAfterOneShot = FALSE;
		bLastIntentJumpPressed = FALSE;
		bLastIntentLanded = FALSE;
		bLastIntentCrouched = FALSE;
		LastIntentGroundState = EMotionMatchingGroundState::Grounded;
		bHasPendingSeekRootMotion = FALSE;
		PendingSeekRootMotion = FAnimRootMotionDelta();
		CurrentPose = FAnimPose();
		PreviousPose = FAnimPose();
	}

	void FAnimNode_GraphMotionMatching::RunSearch()
	{
		if ((!BakedData) || (BakedData->Frames.Num() <= 0) || (bCommittedOneShot != FALSE))
		{
			return;
		}
		bLastSearchSeeked = FALSE;
		LastSeekAheadSeconds = 0.0f;
		bLastSwitchSuppressed = FALSE;
		LastCurrentClipBestCost = 0.0f;
		if ((!ExternalContext) || (!ExternalContext->MotionMatchingTrajectory) || (!Database))
		{
			return;
		}
		SearchSerial++;
		TArray<Vector3>& FootPositions = SearchFootPositions;
		TArray<Vector3>& FootVelocities = SearchFootVelocities;
		FootPositions.SetNum(2);
		FootVelocities.SetNum(2);
		// The baked foot features are expressed in the frame's facing space. Rotate the current
		// root-relative feet by the inverse pelvis/root heading so the query uses the same space.
		Quaternion HeadingInverse = Quaternion::Identity();
		const INT32 HeadingBoneIndex = ((PelvisBoneIndex >= 0) ? PelvisBoneIndex : RootBoneIndex);
		if ((CurrentPose.bValid != FALSE) && (HeadingBoneIndex >= 0) && (Skeleton))
		{
			if ((BoneContainer) && (BoneContainer->IsValid()))
			{
				const INT32 CompactHeading = ResolveCompactBoneIndex(HeadingBoneIndex);
				if ((CompactHeading >= 0) && (CompactHeading < CurrentPose.LocalTransforms.Num()))
				{
					HeadingInverse = Quaternion::Inverse(EAnimPoseMath::GetBoneComponentRotation(
						*BoneContainer, CurrentPose.LocalTransforms, CompactHeading));
				}
			}
			else if (HeadingBoneIndex < CurrentPose.LocalTransforms.Num())
			{
				HeadingInverse = Quaternion::Inverse(EAnimPoseMath::GetBoneComponentRotation(
					*Skeleton, CurrentPose.LocalTransforms, HeadingBoneIndex));
			}
		}
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			FootPositions[FootIndex] = Vector3::Zero();
			FootVelocities[FootIndex] = Vector3::Zero();
			if ((CurrentPose.bValid != FALSE) && (FootBoneIndices[FootIndex] >= 0)
				&& (bHasPreviousRoot != FALSE))
			{
				// UpdateRootMotion resets the pose root to bind after every update; the actual root
				// at the current playhead lives in PreviousRootTransform.
				const Vector3 Root = PreviousRootTransform.Position;
				const Vector3 Foot = GetPoseBonePosition(CurrentPose, FootBoneIndices[FootIndex]);
				FootPositions[FootIndex] = QuaternionTransformVector(HeadingInverse
					, Vector3(Foot.x - Root.x, Foot.y - Root.y, Foot.z - Root.z));
			}
			if ((bHasLastFootPositions != FALSE) && (FootIndex < LastFootVelocities.Num()))
			{
				FootVelocities[FootIndex] = QuaternionTransformVector(HeadingInverse
					, LastFootVelocities[FootIndex]);
			}
		}
		// Rebuild the trajectory with the database's authored offsets and an arc that matches
		// the requested yaw rate. The instance-level trajectory only carries the desired
		// velocity/yaw and default offsets because it has no database.
		Vector3 TrajectoryUpAxis = Database->TurnUpAxis;
		if (TrajectoryUpAxis.Length() <= 1.0e-4f)
		{
			TrajectoryUpAxis = Database->FootContactUpAxis;
		}
		if (TrajectoryUpAxis.Length() <= 1.0e-4f)
		{
			TrajectoryUpAxis = Vector3::YVector();
		}
		const FAnimTrajectory& InputTrajectory = *ExternalContext->MotionMatchingTrajectory;
		FAnimTrajectory& TrajectoryScratch = this->SearchTrajectory;
		BuildDesiredTrajectory(InputTrajectory.DesiredVelocity, TrajectoryScratch
			, InputTrajectory.DesiredYawRate, &Database->TrajectoryOffsets
			, Database->GroundAxisX, Database->GroundAxisY, TrajectoryUpAxis);
		FMotionSearchQuery& Query = SearchQuery;
		FAnimMotionDatabaseSearch::BuildQuery(TrajectoryScratch
			, FootPositions, FootVelocities, Query, Database->GroundAxisX, Database->GroundAxisY
			, BakedData.get());
		const FMotionMatchingIntent* Intent = ((ExternalContext->bMotionMatchingIntentValid != FALSE)
			? &ExternalContext->MotionMatchingIntent : nullptr);
		if (Intent)
		{
			Query.bFilterStance = ((Intent->GroundState == EMotionMatchingGroundState::Grounded)
				&& (Intent->bLanded == FALSE)) ? TRUE : FALSE;
			Query.DesiredStance = ((Intent->bCrouched != FALSE)
				? EMotionDatabaseStance::Crouching : EMotionDatabaseStance::Standing);
		}
		Query.CurrentClipIndex = CurrentBindingIndex;
		Query.CurrentTime = ((CurrentBindingIndex >= 0) ? CurrentPlayer.GetPositionSeconds() : 0.0f);
		Query.FootContactMask = LastFootContactMask;
		// BuildQuery already filled the raw desired speed; Features[0/1] are normalized.
		if ((CurrentBindingIndex >= 0) && (CurrentBindingIndex < BakedData->ClipStartSpeeds.Num())
			&& (CurrentBindingIndex < BakedData->ClipEndSpeeds.Num())
			&& (CurrentBindingIndex < Database->Clips.Num()))
		{
			const EMotionDatabaseClipRole CurrentRole = Database->Clips[CurrentBindingIndex].Role;
			const BOOL32 bOneShotRole = IsMotionDatabaseOneShotRole(CurrentRole);
			Query.CurrentClipSpeed = ((bOneShotRole != FALSE)
				? BakedData->ClipEndSpeeds[CurrentBindingIndex]
				: ((BakedData->ClipStartSpeeds[CurrentBindingIndex]
					+ BakedData->ClipEndSpeeds[CurrentBindingIndex]) * 0.5f));
		}
		Query.RoleMask = FAnimMotionDatabaseSearch::ResolveRoleMask(*BakedData, *Database, Query
			, CurrentBindingIndex, Intent);
		auto ResolveHandoffMask = [&]() -> UINT32
		{
			const FLOAT DesiredYawRate = ((Query.Features.Num() > 20) ? Query.Features[20] : 0.0f);
			if (bPendingLandHandoff != FALSE)
			{
				return MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Land);
			}
			if (Intent)
			{
				if (Intent->GroundState == EMotionMatchingGroundState::InAir)
				{
					return MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Fall);
				}
				if (Intent->bLanded != FALSE)
				{
					return MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Land);
				}
				// A stance toggle can arrive while a committed one-shot is still playing. The
				// handoff must route through the matching stance transition instead of jumping
				// straight to the loop, which would pop between stances.
				const EMotionDatabaseStance DesiredStance = ((Intent->bCrouched != FALSE)
					? EMotionDatabaseStance::Crouching : EMotionDatabaseStance::Standing);
				if ((CurrentBindingIndex >= 0) && (CurrentBindingIndex < Database->Clips.Num()))
				{
					const EMotionDatabaseStance CurrentStance = Database->Clips[CurrentBindingIndex].Stance;
					if ((CurrentStance != EMotionDatabaseStance::Any) && (CurrentStance != DesiredStance))
					{
						return MotionDatabaseClipRoleBit((DesiredStance == EMotionDatabaseStance::Crouching)
							? EMotionDatabaseClipRole::CrouchEnter : EMotionDatabaseClipRole::CrouchExit);
					}
				}
				return ((Intent->bCrouched != FALSE)
					? (MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Crouch)
						| MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Turn))
					: (MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Locomotion)
						| ((EMath::Abs(DesiredYawRate) > 1.0f)
							? MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Turn) : 0u)));
			}
			return MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Locomotion)
				| ((EMath::Abs(DesiredYawRate) > 1.0f)
					? MotionDatabaseClipRoleBit(EMotionDatabaseClipRole::Turn) : 0u);
		};
		if (bForceSwitchAfterOneShot != FALSE)
		{
			// A finished one-shot must hand off to a loop, not chain into another one-shot.
			Query.RoleMask = ResolveHandoffMask();
		}
		bLastRoleFallback = FALSE;
		FMotionSearchResult Result = FAnimMotionDatabaseSearch::FindBest(*BakedData, *Database, Query
			, ExternalContext->MotionMatchingWeightOverride);
		if ((Result.bFound == FALSE) && (Query.RoleMask != MotionDatabaseAllRoleMask))
		{
			// A preferred role family may have no clip for this speed/direction. Fall back to
			// the intent's locomotion family instead of all roles.
			Query.RoleMask = ResolveHandoffMask();
			bLastRoleFallback = TRUE;
			Result = FAnimMotionDatabaseSearch::FindBest(*BakedData, *Database, Query
				, ExternalContext->MotionMatchingWeightOverride);
		}
		LastSearchResult = Result;
		LastSearchMilliseconds = Result.SearchMilliseconds;
		if ((bDebugLog != FALSE) && (Result.bFound != FALSE) && ((SearchSerial % 10u) == 0u))
		{
			const FMotionDatabaseFrame& BestFrame = BakedData->Frames[Result.FrameIndex];
			const FLOAT LeftFootHeight = ((LastPoseFootPositions.Num() > 0)
				? Vector3::Dot(LastPoseFootPositions[0], Database->FootContactUpAxis) : 0.0f);
			const FLOAT RightFootHeight = ((LastPoseFootPositions.Num() > 1)
				? Vector3::Dot(LastPoseFootPositions[1], Database->FootContactUpAxis) : 0.0f);
			EString TopText;
			for (INT32 CandidateIndex = 0; CandidateIndex < Result.CandidateNum
				&& CandidateIndex < 3; CandidateIndex++)
			{
				const FMotionSearchCandidate& Candidate = Result.Candidates[CandidateIndex];
				if ((Candidate.FrameIndex >= 0) && (Candidate.FrameIndex < BakedData->Frames.Num()))
				{
					TopText += EString(" | ") + GetMotionDatabaseFrameClipName(*BakedData, Candidate.FrameIndex)
						+ EString(":") + EString::FromFloat(Candidate.Cost);
				}
			}
			const FLOAT GroundLeft = ((ExternalContext) && (ExternalContext->FootGround[0].bValid != FALSE))
				? Vector3::Dot(ExternalContext->FootGround[0].Position, Database->FootContactUpAxis) : -999.0f;
			const FLOAT GroundRight = ((ExternalContext) && (ExternalContext->FootGround[1].bValid != FALSE))
				? Vector3::Dot(ExternalContext->FootGround[1].Position, Database->FootContactUpAxis) : -999.0f;
			PE_LOG_LOG(EString("[MotionMatching] diag clip=") + GetMotionDatabaseFrameClipName(*BakedData, Result.FrameIndex)
				+ EString(" contact=") + EString::FromInt(static_cast<UINT32>(BestFrame.Contact.Mask))
				+ EString("/") + EString::FromInt(static_cast<UINT32>(LastFootContactMask))
				+ EString(" h=") + EString::FromFloat(LeftFootHeight)
				+ EString("/") + EString::FromFloat(RightFootHeight)
				+ EString(" min=") + EString::FromFloat(MinPoseFootHeights[0])
				+ EString("/") + EString::FromFloat(MinPoseFootHeights[1])
				+ EString(" slide=") + EString::FromFloat(FootSlideSpeeds[0])
				+ EString("/") + EString::FromFloat(FootSlideSpeeds[1])
				+ EString(" contactCost=") + EString::FromFloat(Result.ContactCost)
				+ EString(" footPos=") + EString::FromFloat(Result.FootPositionCost)
				+ EString(" footVel=") + EString::FromFloat(Result.FootVelocityCost)
				+ EString(" lock=") + EString::FromFloat(FootLocks[0].Weight)
				+ EString("/") + EString::FromFloat(FootLocks[1].Weight)
				+ EString(" lockErr=") + EString::FromFloat(FootLockTargetErrors[0])
				+ EString("/") + EString::FromFloat(FootLockTargetErrors[1])
				+ EString(" ground=") + EString::FromFloat(GroundLeft)
				+ EString("/") + EString::FromFloat(GroundRight)
				+ EString(" pelvis=") + EString::FromFloat(PelvisOffsetSmoothed)
				+ EString(" top") + TopText);
		}
		if (Result.bFound == FALSE)
		{
			return;
		}
		INT32 CandidateFrameIndex = Result.FrameIndex;
		const BOOL32 bForceSwitch = bForceSwitchAfterOneShot;
		if (bForceSwitch != FALSE)
		{
			ClipSwitchCooldownRemaining = 0.0f;
		}
		if ((CurrentBindingIndex >= 0) && (Result.bHasCurrentClipCandidate != FALSE))
		{
			LastCurrentClipBestCost = Result.CurrentClipCost;
			const FMotionDatabaseFrame& ResultFrame = BakedData->Frames[Result.FrameIndex];
			if ((ResultFrame.ClipIndex != CurrentBindingIndex) && (bForceSwitch == FALSE)
				&& ((ClipSwitchCooldownRemaining > 0.0f)
					|| (ShouldSwitchMotionMatchingClip(Result.Cost, Result.CurrentClipCost, TRUE) == FALSE)))
			{
				// The other clip is only marginally better, or the last switch is still cooling
				// down: keep the current gait and let the same-clip seek policy correct its phase.
				// Restarting the crossfade on noise was the source of the WalkF/Idle oscillation.
				CandidateFrameIndex = Result.CurrentClipFrameIndex;
				bLastSwitchSuppressed = TRUE;
			}
		}
		const FMotionDatabaseFrame& Frame = BakedData->Frames[CandidateFrameIndex];
		if ((CurrentBindingIndex >= 0) && (Frame.ClipIndex == CurrentBindingIndex))
		{
			if (bForceSwitch != FALSE)
			{
				return;
			}
			// Same clip: use the best frame to correct phase, but only forward and only inside a
			// bounded window. This keeps the current clip's footfall timing aligned with the
			// trajectory instead of waiting for another clip to win the search.
			FLOAT ClipDuration = CurrentPlayer.GetClipDurationSeconds();
			if ((ClipDuration <= 0.0f) && (CurrentBindingIndex < BakedData->ClipDurations.Num()))
			{
				ClipDuration = BakedData->ClipDurations[CurrentBindingIndex];
			}
			const FLOAT FrameDuration = 1.0f / EMath::Max(Database->SampleRate, 1.0f);
			const FMotionMatchingSeekDecision Decision = ResolveMotionMatchingSameClipSeek(
				CurrentPlayer.GetPositionSeconds(), Frame.Time, ClipDuration, FrameDuration
				, SearchInterval, bBlending);
			if (Decision.bSeek == FALSE)
			{
				return;
			}
			if (bHasPreviousRoot == FALSE)
			{
				// A bone-LOD container may omit the root. Without the previous sampled root
				// there is no honest delta to apply, so keep the old hold-in-clip behavior
				// rather than jumping without root motion.
				return;
			}
			const EBoneTransform SeekFromRoot = PreviousRootTransform;
			// Complete the correction before the next search; the author's BlendTime is intended for
			// clip switches and would otherwise restart on every interval.
			const FLOAT SeekBlendTime = EMath::Min(BlendTime
				, EMath::Max(SearchInterval * 0.75f, FrameDuration));
			SelectFrame(CandidateFrameIndex, Result, SeekBlendTime, &SeekFromRoot);
			bLastSearchSeeked = TRUE;
			LastSeekAheadSeconds = Decision.AheadSeconds;
			SameClipSeekCount++;
			if (bDebugLog != FALSE)
			{
				PE_LOG_LOG(EString("[MotionMatching] same-clip seek clip=") + GetMotionDatabaseFrameClipName(*BakedData, CandidateFrameIndex)
					+ EString(" ahead=") + EString::FromFloat(Decision.AheadSeconds)
					+ EString(" time=") + EString::FromFloat(Frame.Time)
					+ EString(" cost=") + EString::FromFloat(Result.Cost)
					+ EString(" searchMs=") + EString::FromFloat(Result.SearchMilliseconds));
			}
			return;
		}
		SelectFrame(Result.FrameIndex, Result);
		ClipSwitchCooldownRemaining = 0.35f;
		if (bDebugLog != FALSE)
		{
			PE_LOG_LOG(EString("[MotionMatching] clip=") + GetMotionDatabaseFrameClipName(*BakedData, CandidateFrameIndex)
				+ EString(" time=") + EString::FromFloat(Frame.Time)
				+ EString(" duration=") + EString::FromFloat(
					((Frame.ClipIndex < BakedData->ClipDurations.Num())
						? BakedData->ClipDurations[Frame.ClipIndex] : 0.0f))
				+ EString(" role=") + EString(GetMotionDatabaseClipRoleName(
					((Frame.ClipIndex < Database->Clips.Num()) ? Database->Clips[Frame.ClipIndex].Role
						: EMotionDatabaseClipRole::Auto)))
				+ EString(" crouch=") + EString::FromInt(
					((ExternalContext) && (ExternalContext->bMotionMatchingIntentValid != FALSE)
						&& (ExternalContext->MotionMatchingIntent.bCrouched != FALSE)) ? 1u : 0u)
				+ EString(" ground=") + EString::FromInt(
					((ExternalContext) && (ExternalContext->bMotionMatchingIntentValid != FALSE))
						? static_cast<INT32>(ExternalContext->MotionMatchingIntent.GroundState) : -1)
				+ EString(" fallback=") + EString::FromInt((bLastRoleFallback != FALSE) ? 1u : 0u)
				+ EString(" cost=") + EString::FromFloat(Result.Cost)
				+ EString(" root=") + EString::FromFloat(Result.RootCost)
				+ EString(" traj=") + EString::FromFloat(Result.TrajectoryCost)
				+ EString(" turn=") + EString::FromFloat(Result.TurnRateCost)
				+ EString(" entry=") + EString::FromFloat(Result.EntryCost)
				+ EString(" foot=") + EString::FromFloat(Result.FootCost)
				+ EString(" inert=") + EString::FromInt((Inertialization.IsActive() != FALSE) ? 1u : 0u)
				+ EString("/") + EString::FromFloat(Inertialization.GetAlpha())
				+ EString(" searchMs=") + EString::FromFloat(Result.SearchMilliseconds));
		}
	}

	void FAnimNode_GraphMotionMatching::SelectFrame(INT32 InFrameIndex, const FMotionSearchResult& InResult
		, FLOAT InBlendTime, const EBoneTransform* InSeekFromRoot)
	{
		(void)InResult;
		if ((InFrameIndex < 0) || (InFrameIndex >= BakedData->Frames.Num()))
		{
			return;
		}
		const FMotionDatabaseFrame& Frame = BakedData->Frames[InFrameIndex];
		if ((Frame.ClipIndex < 0) || (Frame.ClipIndex >= Animations.Num())
			|| (Frame.ClipIndex >= AnimationClipIndices.Num()) || (!Animations[Frame.ClipIndex]))
		{
			return;
		}
		const FLOAT EffectiveBlendTime = ((InBlendTime >= 0.0f) ? InBlendTime : BlendTime);
		if (EffectiveBlendTime <= 0.0f)
		{
			bBlending = FALSE;
			BlendRemaining = 0.0f;
			ActiveBlendTime = 0.0f;
		}
		if ((CurrentBindingIndex >= 0) && (CurrentPose.bValid != FALSE) && (EffectiveBlendTime > 0.0f))
		{
			PreviousPlayer = CurrentPlayer;
			PreviousBindingIndex = CurrentBindingIndex;
			PreviousPose = CurrentPose;
			bBlending = TRUE;
			ActiveBlendTime = EffectiveBlendTime;
			BlendRemaining = EffectiveBlendTime;
		}
		CurrentBindingIndex = Frame.ClipIndex;
		CurrentFrameIndex = InFrameIndex;
		const EMotionDatabaseClipRole SelectedRole = ((Frame.ClipIndex < Database->Clips.Num())
			? Database->Clips[Frame.ClipIndex].Role : EMotionDatabaseClipRole::Auto);
		if ((bPendingLandHandoff != FALSE) && (SelectedRole == EMotionDatabaseClipRole::Land))
		{
			bPendingLandHandoff = FALSE;
		}
		bCommittedOneShot = IsMotionDatabaseOneShotRole(SelectedRole);
		CommittedClipIndex = (bCommittedOneShot != FALSE) ? Frame.ClipIndex : -1;
		CommittedRole = (bCommittedOneShot != FALSE) ? SelectedRole : EMotionDatabaseClipRole::Auto;
		bForceSwitchAfterOneShot = FALSE;
		bHasPreviousRoot = FALSE;
		RootMotionExtractor.Reset();
		bHasLastFootPositions = FALSE;
		bHasLastPoseFootPositions = FALSE;
		bHasMinPoseFootHeights = FALSE;
		LastPoseFootPositions.Empty();
		LastFootContactMask = 0u;
		FootContactSeconds[0] = 0.0f;
		FootContactSeconds[1] = 0.0f;
		FootSlideSpeeds[0] = 0.0f;
		FootSlideSpeeds[1] = 0.0f;
		ResetFootLockState();
		Inertialization.Reset();
		bHasLastSampledPose = FALSE;
		const ESkeletonAnimationClip* Clip = Animations[Frame.ClipIndex]->GetAnimationClip(
			AnimationClipIndices[Frame.ClipIndex]);
		CurrentPlayer.SetClip(Clip, AnimationClipIndices[Frame.ClipIndex]);
		const BOOL32 bLoopClip = ((Frame.ClipIndex < Database->Clips.Num())
			&& (Database->Clips[Frame.ClipIndex].bLoop != FALSE)) ? TRUE : FALSE;
		CurrentPlayer.SetLoopMode((bLoopClip != FALSE) ? ANIMATION_LOOP_REPEAT : ANIMATION_LOOP_ONCE);
		CurrentPlayer.SetPlayRate(1.0f);
		CurrentPlayer.SetPositionSeconds(Frame.Time);
		CurrentPlayer.Play();
		SamplePose(CurrentPlayer, CurrentBindingIndex, CurrentPose);
		if ((bInertializationEnabled != FALSE) && (bBlending != FALSE) && (PreviousPose.bValid != FALSE))
		{
			Inertialization.Begin(PreviousPose, CurrentPose, SampledPoseVelocity, EffectiveBlendTime
				, &InertializationExcludedBones, &SampledPoseAngularVelocity);
			if (Inertialization.IsActive() != FALSE)
			{
				// The snapshot now owns the outgoing pose; stop the live previous player and its
				// notify weights instead of blending two timelines.
				bBlending = FALSE;
				BlendRemaining = 0.0f;
				ActiveBlendTime = 0.0f;
			}
		}
		EBoneTransform NewRoot;
		const BOOL32 bHasNewRoot = ((InSeekFromRoot != nullptr) ? TRUE : FALSE);
		if (bHasNewRoot != FALSE)
		{
			NewRoot = EBoneTransform(GetPoseBonePosition(CurrentPose, RootBoneIndex)
				, GetPoseBoneRotation(CurrentPose, RootBoneIndex), Vector3::One());
		}
		UpdateRootMotion();
		if ((InSeekFromRoot != nullptr) && (bHasNewRoot != FALSE))
		{
			// The seek skips the frames between the old and new playheads. Carry their root delta
			// into this frame so a root-motion-driven owner still travels the skipped distance.
			// Update advances the new player again after the search, so this stays pending until
			// that frame delta has been computed and the two can be combined.
			PendingSeekRootMotion.bHasDelta = TRUE;
			PendingSeekRootMotion.DeltaPosition = Vector3(NewRoot.Position.x - InSeekFromRoot->Position.x
				, NewRoot.Position.y - InSeekFromRoot->Position.y
				, NewRoot.Position.z - InSeekFromRoot->Position.z);
			PendingSeekRootMotion.DeltaRotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
				Quaternion::Inverse(InSeekFromRoot->Rotation), NewRoot.Rotation));
			bHasPendingSeekRootMotion = TRUE;
		}
	}

	void FAnimNode_GraphMotionMatching::SamplePose(EAnimationClipPlayer& InPlayer, INT32 InBindingIndex
		, FAnimPose& OutPose) const
	{
		if ((!Skeleton) || (InBindingIndex < 0) || (InBindingIndex >= Bindings.Num()))
		{
			OutPose.bValid = FALSE;
			return;
		}
		if ((BoneContainer) && (BoneContainer->IsValid()))
		{
			OutPose.ResetToDefault(*Skeleton, *BoneContainer);
			if (!InPlayer.Evaluate(Bindings[InBindingIndex], *BoneContainer, OutPose))
			{
				OutPose.bValid = FALSE;
			}
			return;
		}
		OutPose.ResetToDefault(*Skeleton);
		if (!InPlayer.Evaluate(Bindings[InBindingIndex], OutPose))
		{
			OutPose.bValid = FALSE;
		}
	}

	void FAnimNode_GraphMotionMatching::UpdateRootMotion()
	{
		if ((!Skeleton) || (!CurrentPose.bValid) || (RootBoneIndex < 0))
		{
			bHasPreviousRoot = FALSE;
			RootMotionExtractor.Reset();
			return;
		}
		const INT32 RootIndex = ResolveCompactBoneIndex(RootBoneIndex);
		if ((RootIndex < 0) || (RootIndex >= CurrentPose.LocalTransforms.Num()))
		{
			bHasPreviousRoot = FALSE;
			RootMotionExtractor.Reset();
			return;
		}
		auto ReadRootComponent = [this](const FAnimPose& InPose, Vector3& OutPosition
			, Quaternion& OutRotation) -> BOOL32
		{
			if ((BoneContainer) && (BoneContainer->IsValid()))
			{
				const INT32 CompactIndex = ResolveCompactBoneIndex(RootBoneIndex);
				if ((CompactIndex < 0) || (CompactIndex >= InPose.LocalTransforms.Num()))
				{
					return FALSE;
				}
				OutPosition = EAnimPoseMath::GetBoneComponentPosition(
					*BoneContainer, InPose.LocalTransforms, CompactIndex);
				OutRotation = EAnimPoseMath::GetBoneComponentRotation(
					*BoneContainer, InPose.LocalTransforms, CompactIndex);
				return TRUE;
			}
			if ((RootBoneIndex < 0) || (RootBoneIndex >= InPose.LocalTransforms.Num()))
			{
				return FALSE;
			}
			OutPosition = EAnimPoseMath::GetBoneComponentPosition(
				*Skeleton, InPose.LocalTransforms, RootBoneIndex);
			OutRotation = EAnimPoseMath::GetBoneComponentRotation(
				*Skeleton, InPose.LocalTransforms, RootBoneIndex);
			return TRUE;
		};

		const EBoneTransform CurrentLocal = CurrentPose.LocalTransforms[RootIndex];
		Vector3 CurrentComponentPosition = Vector3::Zero();
		Quaternion CurrentComponentRotation = Quaternion::Identity();
		if (ReadRootComponent(CurrentPose, CurrentComponentPosition, CurrentComponentRotation) == FALSE)
		{
			bHasPreviousRoot = FALSE;
			RootMotionExtractor.Reset();
			return;
		}

		// The pose root is locked below, so keep the actual sampled root separately for foot
		// history/search. It is component-space; the old local value was wrong for pelvis roots.
		PreviousRootTransform = EBoneTransform(CurrentComponentPosition, CurrentComponentRotation, Vector3::One());
		bHasPreviousRoot = TRUE;

		Vector3 LoopEndComponentPosition = CurrentComponentPosition;
		Quaternion LoopEndComponentRotation = CurrentComponentRotation;
		Vector3 LoopStartComponentPosition = CurrentComponentPosition;
		Quaternion LoopStartComponentRotation = CurrentComponentRotation;
		const BOOL32 bLooped = CurrentPlayer.HasLoopedLastAdvance();
		if (bLooped != FALSE)
		{
			auto SampleMotionBone = [&](EAnimationClipPlayer& InPlayer, Vector3& OutPosition
				, Quaternion& OutRotation) -> void
			{
				FAnimPose LoopPose;
				SamplePose(InPlayer, CurrentBindingIndex, LoopPose);
				if (LoopPose.bValid != FALSE)
				{
					ReadRootComponent(LoopPose, OutPosition, OutRotation);
				}
			};
			EAnimationClipPlayer EndPlayer = CurrentPlayer;
			EndPlayer.SetPositionSeconds(EMath::Max(EndPlayer.GetClipDurationSeconds() - 1.0e-4f, 0.0f));
			SampleMotionBone(EndPlayer, LoopEndComponentPosition, LoopEndComponentRotation);
			EAnimationClipPlayer StartPlayer = CurrentPlayer;
			StartPlayer.SetPositionSeconds(0.0f);
			SampleMotionBone(StartPlayer, LoopStartComponentPosition, LoopStartComponentRotation);
		}

		EBoneTransform LockedLocal;
		FAnimRootMotionDelta Delta;
		RootMotionExtractor.Advance(CurrentLocal, CurrentComponentPosition, CurrentComponentRotation
			, bLooped, LoopEndComponentPosition, LoopEndComponentRotation
			, LoopStartComponentPosition, LoopStartComponentRotation, LockedLocal, Delta);
		CurrentPose.LocalTransforms[RootIndex] = LockedLocal;
		CurrentPose.RootMotion = Delta;
	}

	void FAnimNode_GraphMotionMatching::ConsumePendingSeekRootMotion()
	{
		if (bHasPendingSeekRootMotion == FALSE)
		{
			return;
		}
		FAnimRootMotionDelta Combined;
		Combined.bHasDelta = TRUE;
		Combined.DeltaPosition = PendingSeekRootMotion.DeltaPosition;
		Combined.DeltaRotation = PendingSeekRootMotion.DeltaRotation;
		if (CurrentPose.RootMotion.bHasDelta != FALSE)
		{
			Combined.DeltaPosition = Vector3(Combined.DeltaPosition.x + CurrentPose.RootMotion.DeltaPosition.x
				, Combined.DeltaPosition.y + CurrentPose.RootMotion.DeltaPosition.y
				, Combined.DeltaPosition.z + CurrentPose.RootMotion.DeltaPosition.z);
			// Advance (new -> advanced) first, then the skipped interval (old -> new).
			Combined.DeltaRotation = Quaternion::MultiplyQuaternion(CurrentPose.RootMotion.DeltaRotation
				, Combined.DeltaRotation);
		}
		CurrentPose.RootMotion = Combined;
		bHasPendingSeekRootMotion = FALSE;
		PendingSeekRootMotion = FAnimRootMotionDelta();
	}

	Quaternion FAnimNode_GraphMotionMatching::GetPoseBoneRotation(const FAnimPose& InPose
		, INT32 InSkeletonIndex) const
	{
		if ((!Skeleton) || (InSkeletonIndex < 0))
		{
			return Quaternion::Identity();
		}
		if ((BoneContainer) && (BoneContainer->IsValid()))
		{
			const INT32 CompactIndex = BoneContainer->GetCompactBoneIndex(InSkeletonIndex);
			if ((CompactIndex < 0) || (CompactIndex >= InPose.LocalTransforms.Num()))
			{
				return Quaternion::Identity();
			}
			return EAnimPoseMath::GetBoneComponentRotation(
				*BoneContainer, InPose.LocalTransforms, CompactIndex);
		}
		if (InSkeletonIndex >= InPose.LocalTransforms.Num())
		{
			return Quaternion::Identity();
		}
		return EAnimPoseMath::GetBoneComponentRotation(*Skeleton, InPose.LocalTransforms, InSkeletonIndex);
	}

	void FAnimNode_GraphMotionMatching::UpdateFootHistory(FLOAT InDeltaSeconds)
	{
		if ((!CurrentPose.bValid) || (RootBoneIndex < 0) || (bHasPreviousRoot == FALSE))
		{
			bHasLastFootPositions = FALSE;
			bHasLastPoseFootPositions = FALSE;
			bHasMinPoseFootHeights = FALSE;
			LastFootContactMask = 0u;
			return;
		}
		const Vector3 Root = PreviousRootTransform.Position;
		LastFootPositions.SetNum(2);
		LastFootVelocities.SetNum(2);
		TArray<Vector3> PoseFootPositions;
		PoseFootPositions.SetNum(2);
		UINT8 ContactMask = 0u;
		const Vector3 RootDelta = ((CurrentPose.RootMotion.bHasDelta != FALSE)
			? CurrentPose.RootMotion.DeltaPosition : Vector3::Zero());
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			Vector3 Relative = Vector3::Zero();
			Vector3 PoseFoot = Vector3::Zero();
			if (FootBoneIndices[FootIndex] >= 0)
			{
				PoseFoot = GetPoseBonePosition(CurrentPose, FootBoneIndices[FootIndex]);
				// The pose root is reset to bind before this runs, so PoseFoot is already
				// root-relative. The search feature path keeps its existing convention.
				Relative = Vector3(PoseFoot.x - Root.x, PoseFoot.y - Root.y, PoseFoot.z - Root.z);
			}
			PoseFootPositions[FootIndex] = PoseFoot;
			LastFootVelocities[FootIndex] = Vector3::Zero();
			if ((bHasLastFootPositions != FALSE) && (FootIndex < LastFootPositions.Num())
				&& (InDeltaSeconds > 1.0e-5f))
			{
				const Vector3& Previous = LastFootPositions[FootIndex];
				LastFootVelocities[FootIndex] = Vector3((Relative.x - Previous.x) / InDeltaSeconds
					, (Relative.y - Previous.y) / InDeltaSeconds
					, (Relative.z - Previous.z) / InDeltaSeconds);
			}
			LastFootPositions[FootIndex] = Relative;

			BOOL32 bContact = FALSE;
			FLOAT InstantMotion = 0.0f;
			BOOL32 bHasFootMotion = FALSE;
			if ((FootBoneIndices[FootIndex] >= 0) && (Database != nullptr)
				&& (InDeltaSeconds > 1.0e-5f))
			{
				const Vector3 UpAxis = Database->FootContactUpAxis;
				const FLOAT FootHeight = Vector3::Dot(PoseFoot, UpAxis);
				if ((bHasLastPoseFootPositions != FALSE) && (FootIndex < LastPoseFootPositions.Num()))
				{
					const Vector3& Previous = LastPoseFootPositions[FootIndex];
					Vector3 FootDelta = PoseFoot - Previous;
					FootDelta = FootDelta - UpAxis * Vector3::Dot(FootDelta, UpAxis);
					// A planted foot should not move horizontally in world space. Root motion
					// moves the component, so add it back before measuring the residual motion.
					Vector3 RootHorizontal = RootDelta - UpAxis * Vector3::Dot(RootDelta, UpAxis);
					InstantMotion = (FootDelta + RootHorizontal).Length() / InDeltaSeconds;
					bHasFootMotion = TRUE;
				}
				// Track each foot's own low point instead of comparing with the bind pose: the
				// retargeted rig and root bob put left/right at different absolute heights.
				if (bHasMinPoseFootHeights == FALSE)
				{
					MinPoseFootHeights[FootIndex] = FootHeight;
				}
				else if (FootHeight < MinPoseFootHeights[FootIndex])
				{
					MinPoseFootHeights[FootIndex] = FootHeight;
				}
				else
				{
					MinPoseFootHeights[FootIndex] += (FootHeight - MinPoseFootHeights[FootIndex])
						* EMath::Clamp(InDeltaSeconds * 0.5f, 0.0f, 1.0f);
				}
				const BOOL32 bSlow = ((bHasFootMotion == FALSE)
					|| (InstantMotion <= Database->FootContactSpeed)) ? TRUE : FALSE;
				bContact = ((FootHeight <= MinPoseFootHeights[FootIndex] + Database->FootContactHeight)
					&& (bSlow != FALSE)) ? TRUE : FALSE;
			}
			if (bContact != FALSE)
			{
				ContactMask |= static_cast<UINT8>((FootIndex == 0) ? 1u : 2u);
				FootContactSeconds[FootIndex] += InDeltaSeconds;
			}
			else
			{
				FootContactSeconds[FootIndex] = 0.0f;
				FootSlideSpeeds[FootIndex] = 0.0f;
			}
		}
		LastPoseFootPositions = PoseFootPositions;
		bHasLastPoseFootPositions = TRUE;
		bHasMinPoseFootHeights = TRUE;
		LastFootContactMask = ContactMask;
		bHasLastFootPositions = TRUE;
	}

	FLOAT FAnimNode_GraphMotionMatching::ResolveFootLockWeightSetting() const
	{
		if ((ExternalContext != nullptr) && (ExternalContext->MotionMatchingFootLockWeightOverride >= 0.0f))
		{
			return EMath::Clamp(ExternalContext->MotionMatchingFootLockWeightOverride, 0.0f, 1.0f);
		}
		return EMath::Clamp(FootLockWeightSetting, 0.0f, 1.0f);
	}

	void FAnimNode_GraphMotionMatching::ResetFootLockState()
	{
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			FootLocks[FootIndex] = FMotionMatchingFootLockState();
			FootLockTargetErrors[FootIndex] = 0.0f;
		}
		LastLockedFootPositions.Empty();
		bHasLastLockedFootPositions = FALSE;
		PelvisOffsetSmoothed = 0.0f;
	}

	void FAnimNode_GraphMotionMatching::ResetFootTracking()
	{
		LastFootContactMask = 0u;
		FootContactSeconds[0] = 0.0f;
		FootContactSeconds[1] = 0.0f;
		FootSlideSpeeds[0] = 0.0f;
		FootSlideSpeeds[1] = 0.0f;
		bHasLastFootPositions = FALSE;
		LastFootPositions.Empty();
		LastFootVelocities.Empty();
		bHasLastPoseFootPositions = FALSE;
		LastPoseFootPositions.Empty();
		bHasMinPoseFootHeights = FALSE;
		ResetFootLockState();
	}

	void FAnimNode_GraphMotionMatching::UpdateFootLocks(FLOAT InDeltaSeconds, BOOL32 bInHistoryValid)
	{
		const FLOAT RequestedWeight = ResolveFootLockWeightSetting();
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			FMotionMatchingFootLockState& Lock = FootLocks[FootIndex];
			if (bInHistoryValid == FALSE)
			{
				// Contact is reported for both feet on the first frame after any history reset
				// (there is no previous pose to measure motion against). Do not latch a target
				// from that synthetic contact; wait for a real contact edge next frame.
				Lock = FMotionMatchingFootLockState();
				FootLockTargetErrors[FootIndex] = 0.0f;
				continue;
			}
			const BOOL32 bContact = ((LastFootContactMask & static_cast<UINT8>(1u << FootIndex)) != 0u)
				? TRUE : FALSE;
			BOOL32 bChainValid = ((FootLockUpperBone[FootIndex] >= 0)
				&& (FootLockLowerBone[FootIndex] >= 0) && (FootLockEndBone[FootIndex] >= 0)) ? TRUE : FALSE;
			if ((bChainValid != FALSE) && (BoneContainer) && (BoneContainer->IsValid()))
			{
				bChainValid = (((BoneContainer->GetCompactBoneIndex(FootLockUpperBone[FootIndex]) >= 0)
					&& (BoneContainer->GetCompactBoneIndex(FootLockLowerBone[FootIndex]) >= 0)
					&& (BoneContainer->GetCompactBoneIndex(FootLockEndBone[FootIndex]) >= 0)
					&& ((FootBoneIndices[FootIndex] < 0)
						|| (BoneContainer->GetCompactBoneIndex(FootBoneIndices[FootIndex]) >= 0)))
					? TRUE : FALSE);
			}
			if ((bFootLockEnabled == FALSE) || (bChainValid == FALSE))
			{
				Lock = FMotionMatchingFootLockState();
				FootLockTargetErrors[FootIndex] = 0.0f;
				continue;
			}
			const BOOL32 bRisingEdge = ((bContact != FALSE) && (Lock.bWasContact == FALSE)) ? TRUE : FALSE;
			if (bRisingEdge != FALSE)
			{
				// Rising contact edge: latch the contact bone (ball) and blend the lock in.
				Lock.bActive = TRUE;
				if (FootBoneIndices[FootIndex] >= 0)
				{
					Lock.TargetBall = GetPoseBonePosition(CurrentPose, FootBoneIndices[FootIndex]);
				}
				else
				{
					Lock.TargetBall = GetPoseBonePosition(CurrentPose, FootLockEndBone[FootIndex]);
				}
				Lock.TargetEnd = GetPoseBonePosition(CurrentPose, FootLockEndBone[FootIndex]);
				Lock.bGroundValid = FALSE;
				if ((ExternalContext != nullptr) && (ExternalContext->FootGround[FootIndex].bValid != FALSE))
				{
					const Vector3 UpAxis = Database->FootContactUpAxis;
					const FLOAT BallHeight = Vector3::Dot(Lock.TargetBall, UpAxis);
					const FLOAT GroundHeight = Vector3::Dot(ExternalContext->FootGround[FootIndex].Position, UpAxis);
					FLOAT PlacedHeight = BallHeight;
					if (ResolveFootGroundHeight(BallHeight, GroundHeight, FootGroundMaxStep, PlacedHeight))
					{
						const FLOAT HeightDelta = PlacedHeight - BallHeight;
						Lock.TargetBall += UpAxis * HeightDelta;
						Lock.TargetEnd += UpAxis * HeightDelta;
						Lock.bGroundValid = TRUE;
						Lock.GroundNormal = ExternalContext->FootGround[FootIndex].Normal;
					}
				}
			}
				else if ((bContact == FALSE) && (Lock.bActive != FALSE))
				{
					// The authored foot is lifting, but the lock target must keep following root
					// motion while its weight fades; freezing it in component space would drag
					// the foot backward through the world during the blend-out.
					AdvanceFootLockTarget(Lock.TargetBall, CurrentPose.RootMotion);
					if (FootBoneIndices[FootIndex] >= 0)
					{
						const Vector3 Ball = GetPoseBonePosition(CurrentPose, FootBoneIndices[FootIndex]);
						const Vector3 Foot = GetPoseBonePosition(CurrentPose, FootLockEndBone[FootIndex]);
						Lock.TargetEnd = Lock.TargetBall - (Ball - Foot);
					}
					else
					{
						Lock.TargetEnd = Lock.TargetBall;
					}
				}
				else if ((bContact != FALSE) && (Lock.bActive != FALSE))
				{
					AdvanceFootLockTarget(Lock.TargetBall, CurrentPose.RootMotion);
					Lock.bGroundValid = FALSE;
				if ((ExternalContext != nullptr) && (ExternalContext->FootGround[FootIndex].bValid != FALSE))
				{
					const Vector3 UpAxis = Database->FootContactUpAxis;
					const FLOAT TargetHeight = Vector3::Dot(Lock.TargetBall, UpAxis);
					const FLOAT GroundHeight = Vector3::Dot(ExternalContext->FootGround[FootIndex].Position, UpAxis);
					FLOAT PlacedHeight = TargetHeight;
					if (ResolveFootGroundHeight(TargetHeight, GroundHeight, FootGroundMaxStep, PlacedHeight))
					{
						Lock.TargetBall += UpAxis * (PlacedHeight - TargetHeight);
						Lock.bGroundValid = TRUE;
						Lock.GroundNormal = ExternalContext->FootGround[FootIndex].Normal;
					}
				}
				// The ball rotates slightly around the ankle with the authored foot pose. Subtract
				// the current offset so the IK target keeps the contact point planted, not the ankle.
				if (FootBoneIndices[FootIndex] >= 0)
				{
					const Vector3 Ball = GetPoseBonePosition(CurrentPose, FootBoneIndices[FootIndex]);
					const Vector3 Foot = GetPoseBonePosition(CurrentPose, FootLockEndBone[FootIndex]);
					Lock.TargetEnd = Lock.TargetBall - (Ball - Foot);
				}
				else
				{
					Lock.TargetEnd = Lock.TargetBall;
				}
			}
			Lock.bWasContact = bContact;
			if (Lock.bActive == FALSE)
			{
				Lock.Weight = 0.0f;
				continue;
			}
			const FLOAT TargetWeight = ((bContact != FALSE) ? RequestedWeight : 0.0f);
			if (FootLockBlendSeconds <= 1.0e-4f)
			{
				Lock.Weight = TargetWeight;
			}
			else
			{
				const FLOAT Step = InDeltaSeconds / FootLockBlendSeconds;
				Lock.Weight += EMath::Clamp(TargetWeight - Lock.Weight, -Step, Step);
			}
			if ((bContact == FALSE) && (Lock.Weight <= 1.0e-4f))
			{
				Lock = FMotionMatchingFootLockState();
				FootLockTargetErrors[FootIndex] = 0.0f;
			}
		}
		if ((bFootPlacementEnabled != FALSE) && (Database != nullptr))
		{
			const Vector3 UpAxis = Database->FootContactUpAxis;
			FLOAT DesiredOffset = 0.0f;
			INT32 ContactCount = 0;
			for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
			{
				const FMotionMatchingFootLockState& Lock = FootLocks[FootIndex];
				if ((Lock.bActive != FALSE) && (Lock.bGroundValid != FALSE) && (Lock.Weight > 1.0e-4f)
					&& (FootBoneIndices[FootIndex] >= 0))
				{
					const Vector3 Ball = GetPoseBonePosition(CurrentPose, FootBoneIndices[FootIndex]);
					DesiredOffset += Vector3::Dot(Lock.TargetBall - Ball, UpAxis);
					ContactCount += 1;
				}
			}
			if (ContactCount > 0)
			{
				DesiredOffset /= static_cast<FLOAT>(ContactCount);
				DesiredOffset = ResolveFootPlacementPelvisOffset(DesiredOffset
					, FootPlacementMaxPelvisOffset);
			}
			else
			{
				DesiredOffset = 0.0f;
			}
			PelvisOffsetSmoothed += (DesiredOffset - PelvisOffsetSmoothed)
				* EMath::Clamp(InDeltaSeconds * 10.0f, 0.0f, 1.0f);
		}
		else
		{
			PelvisOffsetSmoothed = 0.0f;
		}
	}

	void FAnimNode_GraphMotionMatching::ApplyFootLocksToPose()
	{
		if ((Skeleton == nullptr) || (CurrentPose.bValid == FALSE))
		{
			return;
		}
		FAnimEvaluateContext Context;
		Context.Skeleton = Skeleton;
		Context.BoneContainer = BoneContainer;
		if ((bFootPlacementEnabled != FALSE) && (Database != nullptr) && (PelvisBoneIndex >= 0)
			&& (EMath::Abs(PelvisOffsetSmoothed) > 1.0e-4f))
		{
			const INT32 PelvisLocal = ResolveCompactBoneIndex(PelvisBoneIndex);
			if ((PelvisLocal >= 0) && (PelvisLocal < CurrentPose.LocalTransforms.Num()))
			{
				const Vector3 ComponentDelta = Database->FootContactUpAxis * PelvisOffsetSmoothed;
				Matrix4x4 ParentMatrix = Matrix4x4::Identity();
				if ((BoneContainer) && (BoneContainer->IsValid()))
				{
					const INT32 ParentLocal = BoneContainer->GetCompactParentIndex(PelvisLocal);
					if (ParentLocal >= 0)
					{
						ParentMatrix = EAnimPoseMath::GetBoneComponentMatrix(*BoneContainer
							, CurrentPose.LocalTransforms, ParentLocal);
					}
				}
				else
				{
					const SHORT Parent = Skeleton->GetBonePart()[PelvisBoneIndex].Parent;
					if (Parent >= 0)
					{
						ParentMatrix = EAnimPoseMath::GetBoneComponentMatrix(*Skeleton
							, CurrentPose.LocalTransforms, static_cast<INT32>(Parent));
					}
				}
				// A zero-scale or otherwise singular parent would make XMMatrixInverse produce
				// NaN and poison the whole pose; fall back to an identity mapping.
				Vector4 Determinant = Vector4::Zero();
				const Matrix4x4 ParentInverse = InverseMatrix4x4(ParentMatrix, &Determinant);
				const BOOL32 bParentInvertible = ((EMath::IsFinite(Determinant.x))
					&& (EMath::Abs(Determinant.x) > 1.0e-8f)) ? TRUE : FALSE;
				const Vector4 LocalDelta = Matrix4x4TransformVector(
					(bParentInvertible != FALSE) ? ParentInverse : Matrix4x4::Identity()
					, Vector4(ComponentDelta.x, ComponentDelta.y, ComponentDelta.z, 0.0f));
				CurrentPose.LocalTransforms[PelvisLocal].Position += Vector3(LocalDelta.x
					, LocalDelta.y, LocalDelta.z);
			}
		}
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			const FMotionMatchingFootLockState& Lock = FootLocks[FootIndex];
			if ((Lock.Weight <= 1.0e-4f) || (FootLockUpperBone[FootIndex] < 0)
				|| (FootLockLowerBone[FootIndex] < 0) || (FootLockEndBone[FootIndex] < 0))
			{
				continue;
			}
			FTwoBoneIKSettings Settings;
			Settings.UpperBoneIndex = FootLockUpperBone[FootIndex];
			Settings.LowerBoneIndex = FootLockLowerBone[FootIndex];
			Settings.EndBoneIndex = FootLockEndBone[FootIndex];
			Settings.TargetLocation = Lock.TargetEnd;
			// The current knee is a stable bend-plane hint for a foot that is already near its
			// animated position; the solver projects it perpendicular to the target direction.
			Settings.PoleLocation = GetPoseBonePosition(CurrentPose, FootLockLowerBone[FootIndex]);
			Settings.bUsePole = TRUE;
			BOOL32 bSolved = ApplyTwoBoneIKToPose(Context, Settings, Lock.Weight, CurrentPose);
			// Align the ankle before the ball-offset solve: the second pass then sees the rolled
			// foot and can keep the contact point planted.
			if ((bSolved != FALSE) && (FootRollWeight > 1.0e-4f) && (Lock.bGroundValid != FALSE))
			{
				const INT32 EndLocal = ResolveCompactBoneIndex(FootLockEndBone[FootIndex]);
				if ((EndLocal >= 0) && (EndLocal < CurrentPose.LocalTransforms.Num()))
				{
					Quaternion ComponentRotation = Quaternion::Identity();
					if ((BoneContainer) && (BoneContainer->IsValid()))
					{
						ComponentRotation = EAnimPoseMath::GetBoneComponentRotation(*BoneContainer
							, CurrentPose.LocalTransforms, EndLocal);
					}
					else
					{
						ComponentRotation = EAnimPoseMath::GetBoneComponentRotation(*Skeleton
							, CurrentPose.LocalTransforms, FootLockEndBone[FootIndex]);
					}
					const Vector3 CurrentUp = QuaternionTransformVector(ComponentRotation
						, FootRollBoneUpAxis[FootIndex]);
					constexpr FLOAT MaxRollRadians = 0.5235988f; // 30 degrees
					const Quaternion Delta = ResolveFootRollDelta(CurrentUp, Lock.GroundNormal
						, MaxRollRadians);
					const Vector3 Pivot = GetPoseBonePosition(CurrentPose, FootLockEndBone[FootIndex]);
					Quaternion RolledLocal = Quaternion::Identity();
					if ((BoneContainer) && (BoneContainer->IsValid()))
					{
						RolledLocal = EAnimPoseMath::ApplyComponentDeltaToLocal(*BoneContainer
							, CurrentPose.LocalTransforms, EndLocal, Pivot, Delta);
					}
					else
					{
						RolledLocal = EAnimPoseMath::ApplyComponentDeltaToLocal(*Skeleton
							, CurrentPose.LocalTransforms, FootLockEndBone[FootIndex], Pivot, Delta);
					}
					const FLOAT RollWeight = FootRollWeight * Lock.Weight;
					const Quaternion Original = CurrentPose.LocalTransforms[EndLocal].Rotation;
					CurrentPose.LocalTransforms[EndLocal].Rotation = Quaternion::Normalize(
						Quaternion::SLerp(Original, RolledLocal, RollWeight));
				}
			}
			// Rotating the ankle changes the ball offset; one more solve keeps the contact point
			// (ball) closer to the latched target instead of only the ankle.
			if ((bSolved != FALSE) && (FootBoneIndices[FootIndex] >= 0))
			{
				const Vector3 Ball = GetPoseBonePosition(CurrentPose, FootBoneIndices[FootIndex]);
				const Vector3 Foot = GetPoseBonePosition(CurrentPose, FootLockEndBone[FootIndex]);
				Settings.TargetLocation = Lock.TargetBall - (Ball - Foot);
				Settings.PoleLocation = GetPoseBonePosition(CurrentPose, FootLockLowerBone[FootIndex]);
				Settings.bUsePole = TRUE;
			Settings.bUsePole = TRUE;
				bSolved = ApplyTwoBoneIKToPose(Context, Settings, Lock.Weight, CurrentPose);
			}
			if (bSolved != FALSE)
			{
				const INT32 ContactBone = ((FootBoneIndices[FootIndex] >= 0)
					? FootBoneIndices[FootIndex] : FootLockEndBone[FootIndex]);
				FootLockTargetErrors[FootIndex] = Vector3::Distance(
					GetPoseBonePosition(CurrentPose, ContactBone), Lock.TargetBall);
			}
		}
	}

	void FAnimNode_GraphMotionMatching::UpdateFootSlideMetric(FLOAT InDeltaSeconds)
	{
		if ((Database == nullptr) || (InDeltaSeconds <= 1.0e-5f))
		{
			return;
		}
		TArray<Vector3> LockedPositions;
		LockedPositions.SetNum(2);
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			Vector3 FootPosition = Vector3::Zero();
			if (FootBoneIndices[FootIndex] >= 0)
			{
				FootPosition = GetPoseBonePosition(CurrentPose, FootBoneIndices[FootIndex]);
			}
			LockedPositions[FootIndex] = FootPosition;
			const BOOL32 bContact = ((LastFootContactMask & static_cast<UINT8>(1u << FootIndex)) != 0u)
				? TRUE : FALSE;
			if ((bContact == FALSE) || (bHasLastLockedFootPositions == FALSE)
				|| (FootIndex >= LastLockedFootPositions.Num()))
			{
				FootSlideSpeeds[FootIndex] = 0.0f;
				continue;
			}
			// The foot is world-stationary when it follows the same inverse-root-motion transform
			// used for its lock target; rotation is part of that transform, not just translation.
			Vector3 ExpectedPosition = LastLockedFootPositions[FootIndex];
			AdvanceFootLockTarget(ExpectedPosition, CurrentPose.RootMotion);
			const FLOAT InstantSlide = Vector3::Distance(FootPosition, ExpectedPosition) / InDeltaSeconds;
			FootSlideSpeeds[FootIndex] += (InstantSlide - FootSlideSpeeds[FootIndex])
				* EMath::Clamp(InDeltaSeconds * 10.0f, 0.0f, 1.0f);
		}
		LastLockedFootPositions = LockedPositions;
		bHasLastLockedFootPositions = TRUE;
	}

	FLOAT FAnimNode_GraphMotionMatching::GetBlendAlpha() const
	{
		if ((bBlending == FALSE) || (ActiveBlendTime <= 0.0f))
		{
			return 1.0f;
		}
		return EMath::Clamp(1.0f - (BlendRemaining / ActiveBlendTime), 0.0f, 1.0f);
	}

	INT32 FAnimNode_GraphMotionMatching::ResolveCompactBoneIndex(INT32 InSkeletonIndex) const
	{
		if ((BoneContainer) && (BoneContainer->IsValid()))
		{
			return BoneContainer->GetCompactBoneIndex(InSkeletonIndex);
		}
		return InSkeletonIndex;
	}

	BOOL32 FAnimNode_GraphMotionMatching::GetPoseBoneLocalTransform(const FAnimPose& InPose
		, INT32 InSkeletonIndex, EBoneTransform& OutTransform) const
	{
		if ((!Skeleton) || (InSkeletonIndex < 0))
		{
			return FALSE;
		}
		const INT32 ResolvedIndex = ResolveCompactBoneIndex(InSkeletonIndex);
		if ((ResolvedIndex < 0) || (ResolvedIndex >= InPose.LocalTransforms.Num()))
		{
			return FALSE;
		}
		OutTransform = InPose.LocalTransforms[ResolvedIndex];
		return TRUE;
	}

	Vector3 FAnimNode_GraphMotionMatching::GetPoseBonePosition(const FAnimPose& InPose
		, INT32 InSkeletonIndex) const
	{
		if ((!Skeleton) || (InSkeletonIndex < 0))
		{
			return Vector3::Zero();
		}
		if ((BoneContainer) && (BoneContainer->IsValid()))
		{
			const INT32 CompactIndex = BoneContainer->GetCompactBoneIndex(InSkeletonIndex);
			if ((CompactIndex < 0) || (CompactIndex >= InPose.LocalTransforms.Num()))
			{
				return Vector3::Zero();
			}
			return EAnimPoseMath::GetBoneComponentPosition(*BoneContainer, InPose.LocalTransforms, CompactIndex);
		}
		if (InSkeletonIndex >= InPose.LocalTransforms.Num())
		{
			return Vector3::Zero();
		}
		return EAnimPoseMath::GetBoneComponentPosition(*Skeleton, InPose.LocalTransforms, InSkeletonIndex);
	}

	void FAnimNode_GraphMotionMatching::Update(const FAnimUpdateContext& InContext)
	{
		LastUpdateDelta = InContext.DeltaSeconds;
		if ((bCommittedOneShot != FALSE) && (CurrentPlayer.HasFinished() != FALSE))
		{
			if (bDebugLog != FALSE)
			{
				PE_LOG_LOG(EString("[MotionMatching] one-shot finished clip=")
					+ ((CommittedClipIndex >= 0) && (CommittedClipIndex < Database->Clips.Num())
						? Database->Clips[CommittedClipIndex].ClipName : EString())
					+ EString(" role=") + EString(GetMotionDatabaseClipRoleName(CommittedRole))
					+ EString(" time=") + EString::FromFloat(CurrentPlayer.GetPositionSeconds()));
			}
			// The authored start/stop/transition finished. Force the next search to hand off to
			// a loop clip even if hysteresis would otherwise keep the final held frame.
			bCommittedOneShot = FALSE;
			CommittedClipIndex = -1;
			CommittedRole = EMotionDatabaseClipRole::Auto;
			bForceSwitchAfterOneShot = TRUE;
			SearchRemaining = 0.0f;
		}
		ClipSwitchCooldownRemaining = EMath::Max(ClipSwitchCooldownRemaining - InContext.DeltaSeconds, 0.0f);
		if ((ExternalContext) && (ExternalContext->bMotionMatchingIntentValid != FALSE))
		{
			const FMotionMatchingIntent& Intent = ExternalContext->MotionMatchingIntent;
			const BOOL32 bIntentEdge = ((Intent.bJumpPressed != FALSE) && (bLastIntentJumpPressed == FALSE))
				|| ((Intent.bLanded != FALSE) && (bLastIntentLanded == FALSE))
				|| (Intent.bCrouched != bLastIntentCrouched)
				|| (Intent.GroundState != LastIntentGroundState);
			if (bIntentEdge != FALSE)
			{
				// Stance/air/landing changes are gameplay edges; do not wait for SearchInterval.
				SearchRemaining = 0.0f;
				ClipSwitchCooldownRemaining = 0.0f;
				bLastSwitchSuppressed = FALSE;
			}
			if ((bCommittedOneShot != FALSE) && (Intent.bLanded != FALSE))
			{
				// Landing can happen while the Jump one-shot is still playing; remember it so
				// the commit handoff goes to Land instead of straight back to locomotion.
				bPendingLandHandoff = TRUE;
			}
			bLastIntentJumpPressed = Intent.bJumpPressed;
			bLastIntentLanded = Intent.bLanded;
			bLastIntentCrouched = Intent.bCrouched;
			LastIntentGroundState = Intent.GroundState;
		}
		SearchRemaining -= InContext.DeltaSeconds;
		if (SearchRemaining <= 0.0f)
		{
			if (bCommittedOneShot != FALSE)
			{
				SearchRemaining = SearchInterval;
			}
			else
			{
				RunSearch();
				SearchRemaining = SearchInterval;
			}
		}
		if (CurrentBindingIndex >= 0)
		{
			CurrentPlayer.Advance(InContext.DeltaSeconds);
			SamplePose(CurrentPlayer, CurrentBindingIndex, CurrentPose);
		}
		if (bBlending != FALSE)
		{
			PreviousPlayer.Advance(InContext.DeltaSeconds);
			SamplePose(PreviousPlayer, PreviousBindingIndex, PreviousPose);
			BlendRemaining -= InContext.DeltaSeconds;
			if (BlendRemaining <= 0.0f)
			{
				bBlending = FALSE;
				BlendRemaining = 0.0f;
				ActiveBlendTime = 0.0f;
			}
		}
		if (Inertialization.IsActive() != FALSE)
		{
			// Bake before foot lock so IK sees the final transition pose; the root bone is
			// excluded, so root motion stays authoritative.
			Inertialization.Apply(CurrentPose, InertializedPoseScratch);
			CurrentPose.CopyFrom(InertializedPoseScratch);
		}
		UpdateRootMotion();
		ConsumePendingSeekRootMotion();
		if (CurrentPlayer.HasLoopedLastAdvance() != FALSE)
		{
			// Root motion is intentionally suppressed across the loop seam; a lock target from
			// the previous pass would pull the foot in the wrong direction.
			ResetFootTracking();
			Inertialization.Reset();
			bHasLastSampledPose = FALSE;
		}
		const BOOL32 bHadFootHistory = bHasLastPoseFootPositions;
		const BOOL32 bAirborneIntent = ((ExternalContext)
			&& (ExternalContext->bMotionMatchingIntentValid != FALSE)
			&& (ExternalContext->MotionMatchingIntent.GroundState == EMotionMatchingGroundState::InAir))
			? TRUE : FALSE;
		if (bAirborneIntent != FALSE)
		{
			// Foot lock/placement are ground constraints; holding them through a jump pulls
			// the feet to the last contact and corrupts the airborne pose.
			ResetFootLockState();
			ResetFootTracking();
		}
		else
		{
			UpdateFootHistory(InContext.DeltaSeconds);
			UpdateFootLocks(InContext.DeltaSeconds, bHadFootHistory);
			ApplyFootLocksToPose();
			UpdateFootSlideMetric(InContext.DeltaSeconds);
		}
		if (bInertializationEnabled != FALSE)
		{
			if ((bHasLastSampledPose != FALSE) && (InContext.DeltaSeconds > 1.0e-5f)
				&& (LastSampledPose.Num() == CurrentPose.LocalTransforms.Num()))
			{
				EAnimPoseMath::ComputePoseVelocity(LastSampledPose, CurrentPose.LocalTransforms
					, InContext.DeltaSeconds, SampledPoseVelocity, SampledPoseAngularVelocity);
			}
			else
			{
				SampledPoseVelocity.SetNum(0);
				SampledPoseAngularVelocity.SetNum(0);
			}
			LastSampledPose.SetNum(CurrentPose.LocalTransforms.Num());
			for (INT32 BoneIndex = 0; BoneIndex < CurrentPose.LocalTransforms.Num(); BoneIndex++)
			{
				LastSampledPose[BoneIndex] = CurrentPose.LocalTransforms[BoneIndex];
			}
			bHasLastSampledPose = TRUE;
			Inertialization.Advance(InContext.DeltaSeconds);
		}
	}

	void FAnimNode_GraphMotionMatching::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		if (CurrentPose.bValid == FALSE)
		{
			if (Skeleton)
			{
				if ((InContext.BoneContainer) && (InContext.BoneContainer->IsValid()))
				{
					OutPose.ResetToDefault(*Skeleton, *InContext.BoneContainer);
				}
				else
				{
					OutPose.ResetToDefault(*Skeleton);
				}
			}
			else
			{
				OutPose.Reset(0);
			}
			return;
		}
		if ((bBlending != FALSE) && (PreviousPose.bValid != FALSE)
			&& (PreviousPose.LocalTransforms.Num() == CurrentPose.LocalTransforms.Num()))
		{
			const FLOAT Alpha = GetBlendAlpha();
			OutPose.LocalTransforms.SetNum(CurrentPose.LocalTransforms.Num());
			for (INT32 BoneIndex = 0; BoneIndex < CurrentPose.LocalTransforms.Num(); BoneIndex++)
			{
				const EBoneTransform& Previous = PreviousPose.LocalTransforms[BoneIndex];
				const EBoneTransform& Current = CurrentPose.LocalTransforms[BoneIndex];
				EBoneTransform& Out = OutPose.LocalTransforms[BoneIndex];
				Out.Position = Vector3::Lerp(Previous.Position, Current.Position, Alpha);
				Out.Rotation = Quaternion::SLerp(Previous.Rotation, Current.Rotation, Alpha);
				Out.Scaling = Vector3::Lerp(Previous.Scaling, Current.Scaling, Alpha);
			}
			EAnimCurveMath::Blend(PreviousPose.Curves, CurrentPose.Curves, Alpha, OutPose.Curves);
			OutPose.RootMotion = CurrentPose.RootMotion;
			OutPose.bValid = TRUE;
			return;
		}
		OutPose.CopyFrom(CurrentPose);
	}

	void FAnimNode_GraphMotionMatching::Pause()
	{
		CurrentPlayer.Pause();
		PreviousPlayer.Pause();
	}

	void FAnimNode_GraphMotionMatching::Resume()
	{
		CurrentPlayer.Play();
		PreviousPlayer.Play();
	}

	void FAnimNode_GraphMotionMatching::Stop()
	{
		CurrentPlayer.Reset();
		PreviousPlayer.Reset();
		CurrentPose.bValid = FALSE;
		PreviousPose.bValid = FALSE;
		bBlending = FALSE;
		BlendRemaining = 0.0f;
		ActiveBlendTime = 0.0f;
		CurrentFrameIndex = -1;
		bHasPreviousRoot = FALSE;
		RootMotionExtractor.Reset();
		bHasLastFootPositions = FALSE;
		ResetFootTracking();
		Inertialization.Reset();
		bHasLastSampledPose = FALSE;
		LastSampledPose.SetNum(0);
		SampledPoseVelocity.SetNum(0);
		SampledPoseAngularVelocity.SetNum(0);
		bLastSearchSeeked = FALSE;
		LastSeekAheadSeconds = 0.0f;
		bLastSwitchSuppressed = FALSE;
		LastCurrentClipBestCost = 0.0f;
		ClipSwitchCooldownRemaining = 0.0f;
		bCommittedOneShot = FALSE;
		CommittedClipIndex = -1;
		CommittedRole = EMotionDatabaseClipRole::Auto;
		bForceSwitchAfterOneShot = FALSE;
		bHasPendingSeekRootMotion = FALSE;
		PendingSeekRootMotion = FAnimRootMotionDelta();
	}

	void FAnimNode_GraphMotionMatching::SetPlayRate(FLOAT InPlayRate)
	{
		CurrentPlayer.SetPlayRate(InPlayRate);
	}

	void FAnimNode_GraphMotionMatching::SetPositionSeconds(FLOAT InPositionSeconds)
	{
		CurrentPlayer.SetPositionSeconds(InPositionSeconds);
		bCommittedOneShot = FALSE;
		CommittedClipIndex = -1;
		CommittedRole = EMotionDatabaseClipRole::Auto;
		bForceSwitchAfterOneShot = FALSE;
		bHasPreviousRoot = FALSE;
		RootMotionExtractor.Reset();
		ResetFootTracking();
		Inertialization.Reset();
		bHasLastSampledPose = FALSE;
		LastSampledPose.SetNum(0);
		SampledPoseVelocity.SetNum(0);
		SampledPoseAngularVelocity.SetNum(0);
		bHasPendingSeekRootMotion = FALSE;
		PendingSeekRootMotion = FAnimRootMotionDelta();
	}

	BOOL32 FAnimNode_GraphMotionMatching::IsPlaying() const
	{
		return CurrentPlayer.IsPlaying();
	}

	void FAnimNode_GraphMotionMatching::GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const
	{
		if ((CurrentPlayer.GetClip()) && (CurrentPlayer.IsPlaying()))
		{
			OutPlayers.Add(&CurrentPlayer);
		}
		if (((bBlending != FALSE) || (Inertialization.IsActive() != FALSE))
			&& (PreviousPlayer.GetClip()) && (PreviousPlayer.IsPlaying()))
		{
			OutPlayers.Add(&PreviousPlayer);
		}
	}

	void FAnimNode_GraphMotionMatching::CollectNotifyPlayers(FLOAT InWeight
		, TArray<FAnimNotifyPlayerRef>& OutPlayers) const
	{
		const FLOAT Alpha = GetBlendAlpha();
		const FLOAT CurrentWeight = ((bBlending != FALSE) ? Alpha : 1.0f);
		if ((CurrentPlayer.GetClip()) && (CurrentPlayer.IsPlaying()) && (CurrentWeight > 1.0e-4f))
		{
			FAnimNotifyPlayerRef Ref;
			Ref.Player = &CurrentPlayer;
			Ref.Weight = InWeight * CurrentWeight;
			Ref.bDominant = TRUE;
			OutPlayers.Add(Ref);
		}
		FLOAT PreviousWeight = 0.0f;
		if (bBlending != FALSE)
		{
			PreviousWeight = 1.0f - Alpha;
		}
		else if (Inertialization.IsActive() != FALSE)
		{
			// The snapshot owns the outgoing pose, but the frozen player keeps its state
			// windows alive with a decaying weight until the transition ends.
			PreviousWeight = 1.0f - Inertialization.GetAlpha();
		}
		if ((PreviousWeight > 1.0e-4f) && (PreviousPlayer.GetClip()) && (PreviousPlayer.IsPlaying()))
		{
			FAnimNotifyPlayerRef Ref;
			Ref.Player = &PreviousPlayer;
			Ref.Weight = InWeight * PreviousWeight;
			Ref.bDominant = FALSE;
			OutPlayers.Add(Ref);
		}
	}

	void FAnimNode_GraphMotionMatching::DistributeNotifyWeight(FLOAT InWeight
		, TArray<FLOAT>& InOutPoseWeights) const
	{
		(void)InWeight;
		(void)InOutPoseWeights;
	}

	const EString& FAnimNode_GraphMotionMatching::GetCurrentClipName() const
	{
		static const EString Empty;
		return ((Database) && (CurrentBindingIndex >= 0) && (CurrentBindingIndex < Database->Clips.Num()))
			? Database->Clips[CurrentBindingIndex].ClipName : Empty;
	}

	FLOAT FAnimNode_GraphMotionMatching::GetLastSearchMilliseconds() const
	{
		return LastSearchMilliseconds;
	}

	INT32 FAnimNode_GraphMotionMatching::GetCurrentFrameIndex() const
	{
		return CurrentFrameIndex;
	}

	BOOL32 FAnimNode_GraphMotionMatching::WantsFootGroundSamples() const
	{
		return ((bFootPlacementEnabled != FALSE)
			&& ((FootBoneIndices[0] >= 0) || (FootBoneIndices[1] >= 0))) ? TRUE : FALSE;
	}

	INT32 FAnimNode_GraphMotionMatching::GetFootBoneIndex(INT32 InFootIndex) const
	{
		if ((InFootIndex < 0) || (InFootIndex >= 2))
		{
			return -1;
		}
		return FootBoneIndices[InFootIndex];
	}

	FLOAT FAnimNode_GraphMotionMatching::GetFootGroundTraceDistance() const
	{
		return FootGroundTraceDistance;
	}

	BOOL32 FAnimNode_GraphMotionMatching::GetDebugSnapshot(FMotionMatchingDebugSnapshot& OutSnapshot) const
	{
		OutSnapshot = FMotionMatchingDebugSnapshot();
		if ((Database == nullptr) || (!BakedData))
		{
			return FALSE;
		}

		OutSnapshot.bNodePresent = TRUE;
		OutSnapshot.SearchSerial = SearchSerial;
		OutSnapshot.TimeToNextSearchSeconds = EMath::Max(SearchRemaining, 0.0f);
		OutSnapshot.DatabaseClipNum = Database->Clips.Num();
		OutSnapshot.DatabaseFrameNum = BakedData->Frames.Num();
		OutSnapshot.bSearchResultValid = LastSearchResult.bFound;
		OutSnapshot.Cost = LastSearchResult.Cost;
		OutSnapshot.RootCost = LastSearchResult.RootCost;
		OutSnapshot.TrajectoryCost = LastSearchResult.TrajectoryCost;
		OutSnapshot.FootCost = LastSearchResult.FootCost;
		OutSnapshot.FootPositionCost = LastSearchResult.FootPositionCost;
		OutSnapshot.FootVelocityCost = LastSearchResult.FootVelocityCost;
		OutSnapshot.TurnRateCost = LastSearchResult.TurnRateCost;
		OutSnapshot.EntryCost = LastSearchResult.EntryCost;
		OutSnapshot.ContactCost = LastSearchResult.ContactCost;
		OutSnapshot.ContinuityCost = EMath::Max(LastSearchResult.Cost
			- (LastSearchResult.RootCost + LastSearchResult.TrajectoryCost + LastSearchResult.FootCost
				+ LastSearchResult.TurnRateCost + LastSearchResult.EntryCost), 0.0f);
		OutSnapshot.CurrentFootContactMask = LastFootContactMask;
		OutSnapshot.CurrentFootContactSeconds[0] = FootContactSeconds[0];
		OutSnapshot.CurrentFootContactSeconds[1] = FootContactSeconds[1];
		OutSnapshot.LeftFootSlideSpeed = FootSlideSpeeds[0];
		OutSnapshot.RightFootSlideSpeed = FootSlideSpeeds[1];
		OutSnapshot.bFootLockEnabled = bFootLockEnabled;
		OutSnapshot.bFootLockOverridden = ((ExternalContext != nullptr)
			&& (ExternalContext->MotionMatchingFootLockWeightOverride >= 0.0f)) ? TRUE : FALSE;
		OutSnapshot.FootLockWeightSetting = ResolveFootLockWeightSetting();
		OutSnapshot.FootLockWeight[0] = FootLocks[0].Weight;
		OutSnapshot.FootLockWeight[1] = FootLocks[1].Weight;
		OutSnapshot.FootLockTargetError[0] = FootLockTargetErrors[0];
		OutSnapshot.FootLockTargetError[1] = FootLockTargetErrors[1];
		OutSnapshot.bInertializationEnabled = bInertializationEnabled;
		OutSnapshot.bInertializationActive = Inertialization.IsActive();
		OutSnapshot.InertializationAlpha = Inertialization.GetAlpha();
		OutSnapshot.bFootPlacementEnabled = bFootPlacementEnabled;
		OutSnapshot.FootPlacementPelvisOffset = PelvisOffsetSmoothed;
		OutSnapshot.FootRollWeightSetting = FootRollWeight;
		for (INT32 FootIndex = 0; FootIndex < 2; FootIndex++)
		{
			if (ExternalContext != nullptr)
			{
				OutSnapshot.FootGround[FootIndex] = ExternalContext->FootGround[FootIndex];
			}
		}
		if ((ExternalContext != nullptr) && (ExternalContext->MotionMatchingWeightOverride != nullptr))
		{
			OutSnapshot.ActiveWeights = *(ExternalContext->MotionMatchingWeightOverride);
			OutSnapshot.bWeightsOverridden = TRUE;
		}
		else
		{
			OutSnapshot.ActiveWeights = Database->Weights;
		}
		OutSnapshot.DatabaseName = Database->Name;
		OutSnapshot.DatabaseSkeletonName = Database->SkeletonName;
		OutSnapshot.DatabaseRootBone = Database->RootBone;
		OutSnapshot.DatabaseSampleRate = Database->SampleRate;
		OutSnapshot.DatabaseFootContactHeight = Database->FootContactHeight;
		OutSnapshot.DatabaseFootContactSpeed = Database->FootContactSpeed;
		OutSnapshot.DatabaseFootContactUpAxis = Database->FootContactUpAxis;
		OutSnapshot.DatabaseFootBones = Database->FootBones;
		OutSnapshot.ValidationIssues = ValidationIssues;
		OutSnapshot.DatabaseClipNames.Empty();
		for (INT32 ClipIndex = 0; ClipIndex < Database->Clips.Num(); ClipIndex++)
		{
			OutSnapshot.DatabaseClipNames.Add(Database->Clips[ClipIndex].ClipName);
		}
		OutSnapshot.TopCandidates.Empty();
		for (INT32 CandidateIndex = 0; CandidateIndex < LastSearchResult.CandidateNum
			&& CandidateIndex < FMotionSearchResult::MaxCandidateNum; CandidateIndex++)
		{
			const FMotionSearchCandidate& Candidate = LastSearchResult.Candidates[CandidateIndex];
			if ((Candidate.FrameIndex < 0) || (Candidate.FrameIndex >= BakedData->Frames.Num()))
			{
				continue;
			}
			const FMotionDatabaseFrame& CandidateFrame = BakedData->Frames[Candidate.FrameIndex];
			FMotionMatchingCandidateSnapshot CandidateSnapshot;
			CandidateSnapshot.FrameIndex = Candidate.FrameIndex;
			CandidateSnapshot.ClipName = GetMotionDatabaseFrameClipName(*BakedData, Candidate.FrameIndex);
			CandidateSnapshot.Time = CandidateFrame.Time;
			CandidateSnapshot.Cost = Candidate.Cost;
			CandidateSnapshot.RootCost = Candidate.RootCost;
			CandidateSnapshot.TrajectoryCost = Candidate.TrajectoryCost;
			CandidateSnapshot.FootPositionCost = Candidate.FootPositionCost;
			CandidateSnapshot.FootVelocityCost = Candidate.FootVelocityCost;
			CandidateSnapshot.TurnRateCost = Candidate.TurnRateCost;
			CandidateSnapshot.ContactCost = Candidate.ContactCost;
			CandidateSnapshot.ContinuityCost = Candidate.ContinuityCost;
			CandidateSnapshot.FootContactMask = CandidateFrame.Contact.Mask;
			CandidateSnapshot.FootContactPhase[0] = CandidateFrame.Contact.Phase[0];
			CandidateSnapshot.FootContactPhase[1] = CandidateFrame.Contact.Phase[1];
			OutSnapshot.TopCandidates.Add(CandidateSnapshot);
		}
		OutSnapshot.SearchMilliseconds = LastSearchMilliseconds;
		OutSnapshot.SearchInterval = SearchInterval;
		OutSnapshot.bFrameSeeked = bLastSearchSeeked;
		OutSnapshot.FrameSeekAheadSeconds = LastSeekAheadSeconds;
		OutSnapshot.SameClipSeekCount = SameClipSeekCount;
		OutSnapshot.bSwitchSuppressed = bLastSwitchSuppressed;
		OutSnapshot.CurrentClipBestCost = LastCurrentClipBestCost;
		OutSnapshot.bCommittedOneShot = bCommittedOneShot;
		OutSnapshot.CommittedClipIndex = CommittedClipIndex;
		OutSnapshot.CommittedRole = CommittedRole;
		if ((CommittedClipIndex >= 0) && (CommittedClipIndex < Database->Clips.Num()))
		{
			OutSnapshot.CommittedClipName = Database->Clips[CommittedClipIndex].ClipName;
		}
		OutSnapshot.bRoleFallback = bLastRoleFallback;
		if ((CurrentBindingIndex >= 0) && (CurrentBindingIndex < BakedData->ClipStartSpeeds.Num())
			&& (CurrentBindingIndex < BakedData->ClipEndSpeeds.Num()))
		{
			OutSnapshot.CurrentClipSpeed = (BakedData->ClipStartSpeeds[CurrentBindingIndex]
				+ BakedData->ClipEndSpeeds[CurrentBindingIndex]) * 0.5f;
		}
		if ((LastSearchResult.bFound != FALSE)
			&& (LastSearchResult.FrameIndex >= 0) && (LastSearchResult.FrameIndex < BakedData->Frames.Num()))
		{
			const FMotionDatabaseFrame& ResultFrame = BakedData->Frames[LastSearchResult.FrameIndex];
			OutSnapshot.ResultFrameIndex = LastSearchResult.FrameIndex;
			OutSnapshot.ResultClipName = GetMotionDatabaseFrameClipName(*BakedData, LastSearchResult.FrameIndex);
			OutSnapshot.ResultFrameTime = ResultFrame.Time;
		}

		if ((ExternalContext != nullptr) && (ExternalContext->MotionMatchingTrajectory != nullptr))
		{
			const FAnimTrajectory& Trajectory = *(ExternalContext->MotionMatchingTrajectory);
			OutSnapshot.bTrajectoryValid = (Trajectory.Samples.Num() > 0) ? TRUE : FALSE;
			OutSnapshot.TrajectoryVersion = Trajectory.Version;
			OutSnapshot.DesiredVelocityX = Trajectory.DesiredVelocity.x;
			OutSnapshot.DesiredVelocityY = Trajectory.DesiredVelocity.y;
			OutSnapshot.DesiredYawRate = Trajectory.DesiredYawRate;
			OutSnapshot.DesiredSpeed = EMath::Sqrt(Trajectory.DesiredVelocity.x * Trajectory.DesiredVelocity.x
				+ Trajectory.DesiredVelocity.y * Trajectory.DesiredVelocity.y);
			OutSnapshot.TrajectorySampleNum = Trajectory.Samples.Num();
		}

		if (CurrentBindingIndex < 0)
		{
			// The node exists and has baked data, but no search has selected a clip yet.
			return TRUE;
		}

		OutSnapshot.bValid = TRUE;
		OutSnapshot.CurrentClipName = GetCurrentClipName();
		OutSnapshot.CurrentClipIndex = CurrentBindingIndex;
		OutSnapshot.CurrentFrameIndex = CurrentFrameIndex;
		OutSnapshot.CurrentTimeSeconds = CurrentPlayer.GetPositionSeconds();
		OutSnapshot.CurrentClipDurationSeconds = CurrentPlayer.GetClipDurationSeconds();
		OutSnapshot.bBlending = bBlending;
		OutSnapshot.BlendAlpha = (bBlending != FALSE) ? GetBlendAlpha() : 0.0f;
		return TRUE;
	}

	BOOL32 FAnimNode_Graph::Configure(const EAnimGraphNode& InNode, const ESkeleton* InSkeleton
		, const ESkeletonBinding* InBinding, FAnimParameterBlock* InParameters
		, const ESkeletonAnimation* InNodeAnimation, const FBoneContainer* InBoneContainer)
	{
		Node = &InNode;
		Skeleton = InSkeleton;
		Binding = InBinding;
		Parameters = InParameters;
		BoneContainer = ((InBoneContainer) && (InBoneContainer->IsValid()) ? InBoneContainer : nullptr);
		BoneContainerVersion = (BoneContainer ? BoneContainer->GetVersion() : 0u);
		BoneLODDepth = (InBinding ? InBinding->GetBoneLODDepth() : 0);
		InputPoseIndices.Empty();
		SourcePlayer.Reset();
		ReferencePlayer.Reset();
		BoneWeights.Empty();
		WeightParameterIndex = -1;
		InputWeightParameterIndices.Empty();
		SampleXParameterIndex = -1;
		SampleYParameterIndex = -1;
		YawParameterIndex = -1;
		PitchParameterIndex = -1;
		OwnedBinding.reset();

		if ((!Node) || (!Skeleton) || (!Parameters))
		{
			return FALSE;
		}
		if ((InNodeAnimation) && (InBinding) && (InBinding->GetAnimation() != InNodeAnimation))
		{
			// The node's clip lives in another animation asset (another FBX). Its bone-name
			// curves still resolve against the same skeleton, so it only needs its own
			// skeleton/animation binding.
			OwnedBinding = EMemory::MakeUnique<ESkeletonBinding>();
			if ((!OwnedBinding) || (!OwnedBinding->Bind(Skeleton, InNodeAnimation)))
			{
				OwnedBinding.reset();
				return FALSE;
			}
			OwnedBinding->SetBoneLODDepth(Binding->GetBoneLODDepth());
			Binding = OwnedBinding.get();
		}

		auto ResolveFloatParameter = [this](const EString& InName, INT32& OutIndex) -> BOOL32
		{
			OutIndex = -1;
			if (InName.Length() <= 0u)
			{
				return TRUE;
			}
			OutIndex = Parameters->FindIndex(InName);
			if ((OutIndex < 0) || (Parameters->GetType(OutIndex) != EAnimParameterValueType::Float))
			{
				PE_LOG_WARN(EString("AnimGraph node '") + Node->Name
					+ EString("' needs a float parameter named '") + InName + EString("' (block has ")
					+ ToString(Parameters->GetNum()) + EString(" parameters)."));
				return FALSE;
			}
			return TRUE;
		};
		if (!ResolveFloatParameter(Node->WeightParameter, WeightParameterIndex)
			|| !ResolveFloatParameter(Node->SampleXParameter, SampleXParameterIndex)
			|| !ResolveFloatParameter(Node->SampleYParameter, SampleYParameterIndex)
			|| !ResolveFloatParameter(Node->YawParameter, YawParameterIndex)
			|| !ResolveFloatParameter(Node->PitchParameter, PitchParameterIndex))
		{
			return FALSE;
		}
		if (Node->Type == EAnimGraphNodeType::BlendList)
		{
			InputWeightParameterIndices.SetNum(Node->InputWeightParameters.Num());
			for (INT32 WeightIndex = 0; WeightIndex < Node->InputWeightParameters.Num(); WeightIndex++)
			{
				if (!ResolveFloatParameter(Node->InputWeightParameters[WeightIndex]
					, InputWeightParameterIndices[WeightIndex]))
				{
					return FALSE;
				}
			}
		}

		const ESkeletonAnimationClip* Clip = nullptr;
		INT32 ClipIndex = -1;
		switch (Node->Type)
		{
		case EAnimGraphNodeType::Sequence:
			if (!ResolveClip(Node->ClipName, Clip, ClipIndex))
			{
				return FALSE;
			}
			SourcePlayer.SetClip(Clip, ClipIndex);
			SourcePlayer.SetLoopMode(Node->LoopMode);
			SourcePlayer.SetPlayRate(Node->PlayRate);
			SourcePlayer.Play();
			break;
		case EAnimGraphNodeType::BlendList:
		case EAnimGraphNodeType::Output:
			break;
		case EAnimGraphNodeType::CachedPoseSave:
		case EAnimGraphNodeType::CachedPoseRestore:
			CacheName = (Node->CacheName.Length() > 0u) ? Node->CacheName : Node->Name;
			break;
		case EAnimGraphNodeType::BlendSpace:
			break;
		case EAnimGraphNodeType::Layer:
		{
			if (!ResolveClip(Node->ClipName, Clip, ClipIndex))
			{
				return FALSE;
			}
			SourcePlayer.SetClip(Clip, ClipIndex);
			SourcePlayer.SetLoopMode(Node->LoopMode);
			SourcePlayer.SetPlayRate(Node->PlayRate);
			SourcePlayer.Play();

			FAnimBoneMask Mask;
			Mask.Name = Node->ClipName;
			Mask.BoneNames = Node->BoneMask;
			Mask.Weight = 1.0f;
			const BOOL32 bMaskCompiled = (BoneContainer
				? Mask.Compile(*Skeleton, *BoneContainer, BoneWeights)
				: Mask.Compile(*Skeleton, BoneWeights));
			if (!bMaskCompiled)
			{
				return FALSE;
			}
			if (BoneContainer)
			{
				ScratchPose.ResetToDefault(*Skeleton, *BoneContainer);
			}
			else
			{
				ScratchPose.ResetToDefault(*Skeleton);
			}
			break;
		}
		case EAnimGraphNodeType::Additive:
		{
			if (!ResolveClip(Node->ClipName, Clip, ClipIndex))
			{
				return FALSE;
			}
			SourcePlayer.SetClip(Clip, ClipIndex);
			SourcePlayer.SetLoopMode(Node->LoopMode);
			SourcePlayer.SetPlayRate(Node->PlayRate);
			SourcePlayer.Play();
			if (Node->ReferenceClipName.Length() > 0u)
			{
				const ESkeletonAnimationClip* ReferenceClip = nullptr;
				INT32 ReferenceClipIndex = -1;
				if (!ResolveClip(Node->ReferenceClipName, ReferenceClip, ReferenceClipIndex))
				{
					return FALSE;
				}
				ReferencePlayer.SetClip(ReferenceClip, ReferenceClipIndex);
				if (Node->bSyncReference != FALSE)
				{
					ReferencePlayer.SetLoopMode(ANIMATION_LOOP_REPEAT);
					ReferencePlayer.SetPlayRate(Node->PlayRate);
					ReferencePlayer.SetPositionSeconds(0.0f);
					ReferencePlayer.Play();
				}
				else
				{
					ReferencePlayer.SetLoopMode(ANIMATION_LOOP_ONCE);
					ReferencePlayer.SetPositionSeconds(0.0f);
					ReferencePlayer.Pause();
				}
			}

			FAnimBoneMask Mask;
			Mask.Name = Node->ClipName;
			Mask.BoneNames = Node->BoneMask;
			Mask.Weight = 1.0f;
			const BOOL32 bMaskCompiled = (BoneContainer
				? Mask.Compile(*Skeleton, *BoneContainer, BoneWeights)
				: Mask.Compile(*Skeleton, BoneWeights));
			if (!bMaskCompiled)
			{
				return FALSE;
			}
			if (BoneContainer)
			{
				ScratchPose.ResetToDefault(*Skeleton, *BoneContainer);
			}
			else
			{
				ScratchPose.ResetToDefault(*Skeleton);
			}
			break;
		}
		case EAnimGraphNodeType::AimOffset:
		{
			const ESkeleton::EBonePart& BoneParts = Skeleton->GetBonePart();
			USHORT TargetBoneIndex = 0u;
			if ((Node->BoneName.Length() <= 0u)
				|| (!Skeleton->GetBoneMapping().FindValue(Node->BoneName, TargetBoneIndex))
				|| (static_cast<INT32>(TargetBoneIndex) >= BoneParts.Num()))
			{
				return FALSE;
			}
			TArray<INT32> ReverseChain;
			INT32 CurrentBoneIndex = static_cast<INT32>(TargetBoneIndex);
			while ((CurrentBoneIndex >= 0) && (CurrentBoneIndex < BoneParts.Num())
				&& (ReverseChain.Num() < Node->ChainLength))
			{
				ReverseChain.Add(CurrentBoneIndex);
				CurrentBoneIndex = static_cast<INT32>(BoneParts[CurrentBoneIndex].Parent);
			}
			if (ReverseChain.Num() <= 0)
			{
				return FALSE;
			}

			FAimOffsetSettings Settings;
			Settings.YawDegrees = Node->Yaw;
			Settings.PitchDegrees = Node->Pitch;
			const FLOAT ChainWeight = 1.0f / static_cast<FLOAT>(ReverseChain.Num());
			for (INT32 ReverseIndex = ReverseChain.Num() - 1; ReverseIndex >= 0; ReverseIndex--)
			{
				Settings.BoneIndices.Add(ReverseChain[ReverseIndex]);
				Settings.BoneWeights.Add(ChainWeight);
			}
			AimNode.SetSettings(Settings, Node->Weight);
			break;
		}
		default:
			return FALSE;
		}
		return TRUE;
	}

	void FAnimNode_Graph::SetBoneLODDepth(INT32 InDepth)
	{
		BoneLODDepth = EMath::Max(InDepth, 0);
		if (OwnedBinding)
		{
			OwnedBinding->SetBoneLODDepth(BoneLODDepth);
		}
		BlendSpaceNode.SetBoneLODDepth(BoneLODDepth);
	}

	void FAnimNode_Graph::SetBoneContainer(const FBoneContainer* InBoneContainer)
	{
		const FBoneContainer* NewContainer = ((InBoneContainer) && (InBoneContainer->IsValid()))
			? InBoneContainer : nullptr;
		const UINT32 NewVersion = (NewContainer ? NewContainer->GetVersion() : 0u);
		if ((BoneContainer == NewContainer) && (BoneContainerVersion == NewVersion))
		{
			return;
		}
		BoneContainer = NewContainer;
		BoneContainerVersion = NewVersion;
		BlendSpaceNode.SetBoneContainer(BoneContainer);
		ResetBlendListTransition();
		BoneWeights.Empty();
		if ((Node) && (Skeleton) && ((Node->Type == EAnimGraphNodeType::Layer)
			|| (Node->Type == EAnimGraphNodeType::Additive)))
		{
			FAnimBoneMask Mask;
			Mask.Name = Node->ClipName;
			Mask.BoneNames = Node->BoneMask;
			Mask.Weight = 1.0f;
			const BOOL32 bCompiled = (BoneContainer
				? Mask.Compile(*Skeleton, *BoneContainer, BoneWeights)
				: Mask.Compile(*Skeleton, BoneWeights));
			if (!bCompiled)
			{
				BoneWeights.Empty();
			}
			if (BoneContainer)
			{
				ScratchPose.ResetToDefault(*Skeleton, *BoneContainer);
				ReferencePose.ResetToDefault(*Skeleton, *BoneContainer);
			}
			else
			{
				ScratchPose.ResetToDefault(*Skeleton);
				ReferencePose.ResetToDefault(*Skeleton);
			}
		}
		else
		{
			ScratchPose.Reset(0);
			ReferencePose.Reset(0);
		}
	}

	BOOL32 FAnimNode_Graph::BindBlendSpace(const EAnimBlendSpace* InBlendSpace
		, const TArray<const ESkeletonAnimation*>& InSampleAnimations)
	{
		if ((!Node) || (!Skeleton) || (Node->Type != EAnimGraphNodeType::BlendSpace))
		{
			return FALSE;
		}
		BlendSpaceNode.SetBoneContainer(BoneContainer);
		const BOOL32 bBound = BlendSpaceNode.SetBlendSpace(InBlendSpace, Skeleton, InSampleAnimations);
		if (bBound != FALSE)
		{
			BlendSpaceNode.SetBoneLODDepth(BoneLODDepth);
			BlendSpaceNode.SetInertialization((Node->bBlendSpaceInertialization != FALSE) ? TRUE : FALSE
				, Node->BlendTime);
		}
		return bBound;
	}

	void FAnimNode_Graph::SetInputPoseIndices(const TArray<INT32>& InInputPoseIndices)
	{
		InputPoseIndices = InInputPoseIndices;
		if ((Node) && (Node->Type == EAnimGraphNodeType::AimOffset) && (InputPoseIndices.Num() > 0))
		{
			AimNode.SetInputPoseIndex(InputPoseIndices[0]);
		}
	}

	void FAnimNode_Graph::SetInputNodes(const TArray<FAnimNode*>& InInputNodes)
	{
		InputNodes = InInputNodes;
	}

	void FAnimNode_Graph::ResolveInputNodes(const TMap<INT32, FAnimNode*>& InPoseToNode)
	{
		InputNodes.SetNum(InputPoseIndices.Num());
		for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
		{
			FAnimNode* const* FoundNode = InPoseToNode.FindValueAsPtr(InputPoseIndices[InputIndex]);
			InputNodes[InputIndex] = (FoundNode ? *FoundNode : nullptr);
		}
	}

	void FAnimNode_Graph::ResetBlendListTransition()
	{
		BlendListMultiInertia.Reset();
		PendingBlendListSources.Empty();
		LastBlendListInputTransforms.SetNum(0);
		LastBlendListUpdateDelta = 0.0f;
		LastBlendListWeights.Empty();
	}

	BOOL32 FAnimNode_Graph::SupportsPhaseSync() const
	{
		return ((Node) && (Node->Type == EAnimGraphNodeType::Sequence)
			&& (SourcePlayer.GetClip()) && (SourcePlayer.GetClipDurationSeconds() > 0.0f)
			&& (SourcePlayer.GetLoopMode() == ANIMATION_LOOP_REPEAT)) ? TRUE : FALSE;
	}

	FLOAT FAnimNode_Graph::GetPhaseDurationSeconds() const
	{
		return SourcePlayer.GetClipDurationSeconds();
	}

	FLOAT FAnimNode_Graph::GetNormalizedPhase() const
	{
		if (SupportsPhaseSync() == FALSE)
		{
			return 0.0f;
		}
		const FLOAT Duration = SourcePlayer.GetClipDurationSeconds();
		FLOAT Position = SourcePlayer.GetPositionSeconds();
		if (SourcePlayer.GetLoopMode() == ANIMATION_LOOP_REPEAT)
		{
			Position = EMath::FMod(Position, Duration);
			if (Position < 0.0f)
			{
				Position += Duration;
			}
		}
		else
		{
			Position = EMath::Clamp(Position, 0.0f, Duration);
		}
		return Position / Duration;
	}

	void FAnimNode_Graph::SetNormalizedPhase(FLOAT InPhase)
	{
		if (SupportsPhaseSync() == FALSE)
		{
			return;
		}
		const FLOAT Duration = SourcePlayer.GetClipDurationSeconds();
		FLOAT Phase = InPhase;
		if (SourcePlayer.GetLoopMode() == ANIMATION_LOOP_REPEAT)
		{
			Phase = EMath::FMod(Phase, 1.0f);
			if (Phase < 0.0f)
			{
				Phase += 1.0f;
			}
		}
		else
		{
			Phase = EMath::Clamp(Phase, 0.0f, 1.0f);
		}
		SourcePlayer.SetPositionSeconds(Phase * Duration);
	}

	void FAnimNode_Graph::GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const
	{
		if (!Node)
		{
			return;
		}
		if ((Node->Type == EAnimGraphNodeType::Sequence) || (Node->Type == EAnimGraphNodeType::Layer)
			|| (Node->Type == EAnimGraphNodeType::Additive))
		{
			if ((SourcePlayer.GetClip()) && (SourcePlayer.IsPlaying()))
			{
				OutPlayers.Add(&SourcePlayer);
			}
		}
		else if (Node->Type == EAnimGraphNodeType::BlendSpace)
		{
			for (INT32 SampleIndex = 0; SampleIndex < BlendSpaceNode.GetSampleNum(); SampleIndex++)
			{
				const EAnimationClipPlayer* SamplePlayer = BlendSpaceNode.GetSamplePlayer(SampleIndex);
				if ((SamplePlayer) && (SamplePlayer->IsPlaying())
					&& (BlendSpaceNode.GetSampleWeight(SampleIndex) > 1.0e-5f))
				{
					OutPlayers.Add(SamplePlayer);
				}
			}
		}
	}

	void FAnimNode_Graph::CollectNotifyPlayers(FLOAT InWeight, TArray<FAnimNotifyPlayerRef>& OutPlayers) const
	{
		if ((!Node) || (InWeight <= 0.0f))
		{
			return;
		}
		if ((Node->Type == EAnimGraphNodeType::Sequence) || (Node->Type == EAnimGraphNodeType::Layer)
			|| (Node->Type == EAnimGraphNodeType::Additive))
		{
			if ((SourcePlayer.GetClip()) && (SourcePlayer.IsPlaying()))
			{
				FAnimNotifyPlayerRef Ref;
				Ref.Player = &SourcePlayer;
				Ref.Weight = ((Node->Type == EAnimGraphNodeType::Sequence)
					? InWeight : EMath::Clamp(InWeight * GetWeight(), 0.0f, 1.0f));
				OutPlayers.Add(Ref);
			}
		}
		else if (Node->Type == EAnimGraphNodeType::BlendSpace)
		{
			const INT32 SampleNum = BlendSpaceNode.GetSampleNum();
			FLOAT MaxWeight = 0.0f;
			for (INT32 SampleIndex = 0; SampleIndex < SampleNum; SampleIndex++)
			{
				MaxWeight = EMath::Max(MaxWeight, BlendSpaceNode.GetSampleWeight(SampleIndex));
			}
			for (INT32 SampleIndex = 0; SampleIndex < SampleNum; SampleIndex++)
			{
				const FLOAT SampleWeight = BlendSpaceNode.GetSampleWeight(SampleIndex);
				const EAnimationClipPlayer* SamplePlayer = BlendSpaceNode.GetSamplePlayer(SampleIndex);
				if ((SampleWeight <= 1.0e-5f) || (!SamplePlayer) || (SamplePlayer->IsPlaying() == FALSE))
				{
					continue;
				}
				FAnimNotifyPlayerRef Ref;
				Ref.Player = SamplePlayer;
				Ref.Weight = InWeight * SampleWeight;
				Ref.bDominant = (SampleWeight >= MaxWeight - 1.0e-5f);
				OutPlayers.Add(Ref);
			}
		}
	}

	void FAnimNode_Graph::DistributeNotifyWeight(FLOAT InWeight, TArray<FLOAT>& InOutPoseWeights) const
	{
		if ((!Node) || (InWeight <= 0.0f))
		{
			return;
		}
		if (Node->Type == EAnimGraphNodeType::BlendList)
		{
			TArray<FLOAT> Weights;
			if (IsLegacyBlendList() != FALSE)
			{
				const FLOAT Weight = EMath::Clamp(GetWeight(), 0.0f, 1.0f);
				Weights.Add(1.0f - Weight);
				Weights.Add(Weight);
			}
			else
			{
				ResolveBlendListWeights(Weights);
			}
			for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
			{
				if ((InputIndex < Weights.Num()) && (Weights[InputIndex] > 1.0e-5f))
				{
					AddPoseWeight(InOutPoseWeights, InputPoseIndices[InputIndex]
						, InWeight * Weights[InputIndex]);
				}
			}
			if ((BlendListMultiInertia.IsActive()) && (BlendListMultiInertia.GetSourceNotifyWeight() > 1.0e-5f))
			{
				// The source branch keeps its notify weight while its pose offset decays. The
				// frozen outgoing player contributes state ticks/ends only; instant events
				// crossed during the transition are not replayed.
				const FLOAT SourceScale = InWeight * BlendListMultiInertia.GetSourceNotifyWeight();
				for (INT32 SourceIndex = 0; SourceIndex < BlendListMultiInertia.Sources.Num(); SourceIndex++)
				{
					const FAnimInertializationSource& Source = BlendListMultiInertia.Sources[SourceIndex];
					if ((Source.InputIndex >= 0) && (Source.InputIndex < InputPoseIndices.Num()))
					{
						AddPoseWeight(InOutPoseWeights, InputPoseIndices[Source.InputIndex]
							, SourceScale * Source.Weight);
					}
				}
			}
			return;
		}
		for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
		{
			AddPoseWeight(InOutPoseWeights, InputPoseIndices[InputIndex], InWeight);
		}
	}

	void FAnimNode_Graph::Pause()
	{
		SourcePlayer.Pause();
		if ((Node) && (Node->Type == EAnimGraphNodeType::Additive) && (Node->bSyncReference != FALSE))
		{
			ReferencePlayer.Pause();
		}
		BlendSpaceNode.Pause();
	}

	void FAnimNode_Graph::Resume()
	{
		if (SourcePlayer.GetClip())
		{
			SourcePlayer.Play();
		}
		if ((Node) && (Node->Type == EAnimGraphNodeType::Additive) && (Node->bSyncReference != FALSE)
			&& (ReferencePlayer.GetClip()))
		{
			ReferencePlayer.Play();
		}
		BlendSpaceNode.Resume();
	}

	void FAnimNode_Graph::Stop()
	{
		SourcePlayer.Pause();
		SourcePlayer.SetPositionSeconds(0.0f);
		if ((Node) && (Node->Type == EAnimGraphNodeType::Additive) && (Node->bSyncReference != FALSE))
		{
			ReferencePlayer.Pause();
			ReferencePlayer.SetPositionSeconds(0.0f);
		}
		BlendSpaceNode.Stop();
		ResetBlendListTransition();
	}

	void FAnimNode_Graph::SetPlayRate(FLOAT InPlayRate)
	{
		SourcePlayer.SetPlayRate(InPlayRate);
		if ((Node) && (Node->Type == EAnimGraphNodeType::Additive) && (Node->bSyncReference != FALSE))
		{
			ReferencePlayer.SetPlayRate(InPlayRate);
		}
		BlendSpaceNode.SetPlayRate(InPlayRate);
	}

	void FAnimNode_Graph::SetPositionSeconds(FLOAT InPositionSeconds)
	{
		SourcePlayer.SetPositionSeconds(InPositionSeconds);
		if ((Node) && (Node->Type == EAnimGraphNodeType::Additive) && (Node->bSyncReference != FALSE))
		{
			ReferencePlayer.SetPositionSeconds(InPositionSeconds);
		}
		BlendSpaceNode.SetPositionSeconds(InPositionSeconds);
		ResetBlendListTransition();
	}

	BOOL32 FAnimNode_Graph::IsPlaying() const
	{
		return (((SourcePlayer.IsPlaying()) || (BlendSpaceNode.IsPlaying())) ? TRUE : FALSE);
	}

	BOOL32 FAnimNode_Graph::BlendBlendListInputs(const TArray<FAnimPose>& InPoses
		, const TArray<FLOAT>& InWeights, FAnimPose& OutPose, BOOL32 bPreserveSingleRootMotion) const
	{
		if (InWeights.Num() != InputPoseIndices.Num())
		{
			return FALSE;
		}
		const FAnimPose* FirstPose = nullptr;
		const FAnimPose* DominantPose = nullptr;
		FLOAT DominantWeight = 0.0f;
		for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
		{
			const FAnimPose* Pose = nullptr;
			if (!GetInputPose(&InPoses, InputPoseIndices, InputIndex, Pose))
			{
				continue;
			}
			if ((!Pose->bValid) || (Pose->LocalTransforms.Num() <= 0))
			{
				continue;
			}
			if (!FirstPose)
			{
				FirstPose = Pose;
			}
			if ((InputIndex < InWeights.Num()) && (InWeights[InputIndex] > DominantWeight))
			{
				DominantWeight = InWeights[InputIndex];
				DominantPose = Pose;
			}
		}
		if (!FirstPose)
		{
			OutPose.Reset(0);
			return FALSE;
		}
		if ((bPreserveSingleRootMotion != FALSE) && (DominantPose)
			&& (DominantWeight >= (1.0f - 1.0e-4f)))
		{
			// A single live branch keeps its root motion, matching the legacy endpoints.
			OutPose.CopyFrom(*DominantPose);
			return TRUE;
		}

		OutPose.CopyFrom(*FirstPose);
		OutPose.Curves.Empty();
		OutPose.RootMotion = FAnimRootMotionDelta();
		FLOAT AccumulatedWeight = 0.0f;
		for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
		{
			if ((InputIndex >= InWeights.Num()) || (InWeights[InputIndex] <= 1.0e-5f))
			{
				continue;
			}
			const FAnimPose* Pose = nullptr;
			if (!GetInputPose(&InPoses, InputPoseIndices, InputIndex, Pose))
			{
				continue;
			}
			if ((!Pose->bValid) || (Pose->LocalTransforms.Num() <= 0))
			{
				continue;
			}
			if (AccumulatedWeight <= 0.0f)
			{
				// The first weighted branch defines the base pose; a zero-weight first input
				// must not leave its transforms in the output.
				OutPose.LocalTransforms.SetNum(Pose->LocalTransforms.Num());
				for (INT32 BoneIndex = 0; BoneIndex < Pose->LocalTransforms.Num(); BoneIndex++)
				{
					OutPose.LocalTransforms[BoneIndex] = Pose->LocalTransforms[BoneIndex];
				}
				AccumulatedWeight = InWeights[InputIndex];
				continue;
			}
			const FLOAT NewTotalWeight = AccumulatedWeight + InWeights[InputIndex];
			const FLOAT Alpha = (NewTotalWeight > 0.0f)
				? (InWeights[InputIndex] / NewTotalWeight) : 0.0f;
			const INT32 BoneNum = EMath::Min(OutPose.LocalTransforms.Num(), Pose->LocalTransforms.Num());
			for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
			{
				const EBoneTransform& InputTransform = Pose->LocalTransforms[BoneIndex];
				EBoneTransform& OutTransform = OutPose.LocalTransforms[BoneIndex];
				OutTransform.Position = Vector3::Lerp(OutTransform.Position, InputTransform.Position, Alpha);
				OutTransform.Rotation = Quaternion::SLerp(OutTransform.Rotation, InputTransform.Rotation, Alpha);
				OutTransform.Scaling = Vector3::Lerp(OutTransform.Scaling, InputTransform.Scaling, Alpha);
			}
			AccumulatedWeight = NewTotalWeight;
		}
		// Curves are renormalized by the weight that actually contributed. A skipped invalid
		// branch must not leave the remaining curve sum short of its authored blend.
		if (AccumulatedWeight > 1.0e-5f)
		{
			for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
			{
				if ((InputIndex >= InWeights.Num()) || (InWeights[InputIndex] <= 1.0e-5f))
				{
					continue;
				}
				const FAnimPose* Pose = nullptr;
				if ((!GetInputPose(&InPoses, InputPoseIndices, InputIndex, Pose))
					|| (!Pose) || (Pose->bValid == FALSE) || (Pose->LocalTransforms.Num() <= 0))
				{
					continue;
				}
				EAnimCurveMath::Accumulate(OutPose.Curves, Pose->Curves
					, InWeights[InputIndex] / AccumulatedWeight);
			}
		}
		OutPose.bValid = TRUE;
		return TRUE;
	}

	void FAnimNode_Graph::Update(const FAnimUpdateContext& InContext)
	{
		if (!Node)
		{
			return;
		}
		switch (Node->Type)
		{
		case EAnimGraphNodeType::Sequence:
		case EAnimGraphNodeType::Layer:
			if ((SourcePlayer.IsPlaying()) && (SourcePlayer.GetClip()))
			{
				SourcePlayer.Advance(InContext.DeltaSeconds);
			}
			if (Node->Type == EAnimGraphNodeType::Layer)
			{
				UpdateLayerScratch();
			}
			break;
			case EAnimGraphNodeType::BlendList:
			{
				BlendListMultiInertia.Advance(InContext.DeltaSeconds);
				const BOOL32 bLegacy = IsLegacyBlendList();
				TArray<FLOAT> Weights;
				if (bLegacy != FALSE)
				{
					const FLOAT ScalarWeight = EMath::Clamp(GetWeight(), 0.0f, 1.0f);
					Weights.Add(1.0f - ScalarWeight);
					Weights.Add(ScalarWeight);
				}
				else if (!ResolveBlendListWeights(Weights))
				{
					LastBlendListWeights.Empty();
					break;
				}
			if ((Node->bBlendListPhaseSync != FALSE) && (InputNodes.Num() == InputPoseIndices.Num()))
			{
				INT32 LeaderIndex = -1;
				FLOAT LeaderWeight = 0.0f;
				for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
				{
					if ((InputIndex < Weights.Num()) && (Weights[InputIndex] > LeaderWeight)
						&& (Weights[InputIndex] > GBlendListActiveWeight)
						&& (InputIndex < InputNodes.Num()) && (InputNodes[InputIndex])
						&& (InputNodes[InputIndex]->SupportsPhaseSync() != FALSE))
					{
						LeaderIndex = InputIndex;
						LeaderWeight = Weights[InputIndex];
					}
				}
				if (LeaderIndex >= 0)
				{
					const FLOAT LeaderPhase = InputNodes[LeaderIndex]->GetNormalizedPhase();
					for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
					{
						if ((InputIndex == LeaderIndex) || (InputIndex >= Weights.Num())
							|| (Weights[InputIndex] <= GBlendListActiveWeight)
							|| (InputIndex >= InputNodes.Num()) || (!InputNodes[InputIndex])
							|| (InputNodes[InputIndex]->SupportsPhaseSync() == FALSE))
						{
							continue;
						}
						InputNodes[InputIndex]->SetNormalizedPhase(LeaderPhase);
					}
				}
			}

			const BOOL32 bCanStartInertia = ((Node->bBlendListInertialization != FALSE)
				&& (InContext.PreviousPoses) && (Node->BlendTime > 0.0f)
				&& (LastBlendListWeights.Num() == Weights.Num())) ? TRUE : FALSE;
			if (bCanStartInertia != FALSE)
			{
				FLOAT WeightDelta = 0.0f;
				for (INT32 WeightIndex = 0; WeightIndex < Weights.Num(); WeightIndex++)
				{
					WeightDelta += EMath::Abs(Weights[WeightIndex] - LastBlendListWeights[WeightIndex]);
				}
				WeightDelta *= 0.5f;
				if (WeightDelta > GBlendListInertiaWeightDelta)
				{
					// Snapshot every branch that was contributing before the change. The
					// per-branch offset preserves two branches moving in opposite directions;
					// a single whole-node offset cannot. Begin is deferred to Evaluate so the
					// target uses the current input poses instead of the previous frame's.
					const TArray<FAnimPose>& PreviousPoses = *InContext.PreviousPoses;
					PendingBlendListSources.Empty();
					for (INT32 InputIndex = 0; InputIndex < Weights.Num(); InputIndex++)
					{
						const FLOAT SourceWeight = LastBlendListWeights[InputIndex];
						if (SourceWeight <= GBlendListActiveWeight)
						{
							continue;
						}
						const FAnimPose* InputPose = nullptr;
						if ((!GetInputPose(&PreviousPoses, InputPoseIndices, InputIndex, InputPose))
							|| (!InputPose) || (InputPose->bValid == FALSE)
							|| (InputPose->LocalTransforms.Num() <= 0))
						{
							continue;
						}
						FAnimInertializationSource Source;
						Source.InputIndex = InputIndex;
						Source.Weight = SourceWeight;
						Source.Pose = InputPose->LocalTransforms;
						if ((InputIndex < LastBlendListInputTransforms.Num())
							&& (LastBlendListInputTransforms[InputIndex].Num() == Source.Pose.Num())
							&& (LastBlendListUpdateDelta > 1.0e-5f))
						{
							EAnimPoseMath::ComputePoseVelocity(LastBlendListInputTransforms[InputIndex]
								, Source.Pose, LastBlendListUpdateDelta, Source.Velocity
								, Source.AngularVelocity);
						}
						PendingBlendListSources.Add(Source);
					}
					BlendListExcludedBonesScratch.SetNum(0);
					if (Skeleton)
					{
						const ESkeleton::EBonePart& Bones = Skeleton->GetBonePart();
						for (INT32 BoneIndex = 0; BoneIndex < Bones.Num(); BoneIndex++)
						{
							if (Bones[BoneIndex].Parent >= 0)
							{
								continue;
							}
							// Skeleton roots are pure motion; keep them out of the inertial offsets
							// exactly like the state machine and blend-space paths do.
							const INT32 CompactIndex = ((BoneContainer) && (BoneContainer->IsValid()))
								? BoneContainer->GetCompactBoneIndex(BoneIndex) : BoneIndex;
							if (CompactIndex >= 0)
							{
								BlendListExcludedBonesScratch.Add(CompactIndex);
							}
						}
					}
					BlendListMultiInertia.Begin(PendingBlendListSources, Node->BlendTime
						, ((BlendListExcludedBonesScratch.Num() > 0) ? &BlendListExcludedBonesScratch : nullptr));
					PendingBlendListSources.Empty();
				}
			}
			LastBlendListWeights = Weights;
			if (Node->bBlendListInertialization != FALSE)
			{
				// Keep one frame of input transforms so the next weight change can derive each
				// branch's own velocity instead of using an empty velocity vector.
				LastBlendListInputTransforms.SetNum(InputPoseIndices.Num());
				if (InContext.PreviousPoses)
				{
					const TArray<FAnimPose>& PreviousPoses = *InContext.PreviousPoses;
					for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
					{
						TArray<EBoneTransform>& StoredTransforms = LastBlendListInputTransforms[InputIndex];
						StoredTransforms.SetNum(0);
						const FAnimPose* InputPose = nullptr;
						if (GetInputPose(&PreviousPoses, InputPoseIndices, InputIndex, InputPose)
							&& InputPose && (InputPose->bValid != FALSE))
						{
							StoredTransforms.SetNum(InputPose->LocalTransforms.Num());
							for (INT32 BoneIndex = 0; BoneIndex < InputPose->LocalTransforms.Num(); BoneIndex++)
							{
								StoredTransforms[BoneIndex] = InputPose->LocalTransforms[BoneIndex];
							}
						}
					}
				}
				LastBlendListUpdateDelta = InContext.DeltaSeconds;
			}
			break;
		}
		case EAnimGraphNodeType::BlendSpace:
		{
			BlendSpaceNode.SetSamplePosition(GetParameterFloat(SampleXParameterIndex, Node->SampleX)
				, GetParameterFloat(SampleYParameterIndex, Node->SampleY));
			const FAnimPose* PreviousOutput = nullptr;
			if (InContext.PreviousPoses)
			{
				const INT32 OutputPoseIndex = GetPoseIndex();
				const TArray<FAnimPose>& PreviousPoses = *InContext.PreviousPoses;
				if ((OutputPoseIndex >= 0) && (OutputPoseIndex < PreviousPoses.Num()))
				{
					PreviousOutput = &PreviousPoses[OutputPoseIndex];
				}
			}
			BlendSpaceNode.SetPreviousOutputPose(PreviousOutput);
			BlendSpaceNode.Update(InContext);
			break;
		}
		case EAnimGraphNodeType::Additive:
			if ((SourcePlayer.IsPlaying()) && (SourcePlayer.GetClip()))
			{
				SourcePlayer.Advance(InContext.DeltaSeconds);
			}
			if ((Node->bSyncReference != FALSE) && (ReferencePlayer.GetClip()))
			{
				ReferencePlayer.SetPositionSeconds(SourcePlayer.GetPositionSeconds());
			}
			UpdateAdditiveScratch();
			break;
		case EAnimGraphNodeType::AimOffset:
			AimNode.SetAngles(GetParameterFloat(YawParameterIndex, Node->Yaw)
				, GetParameterFloat(PitchParameterIndex, Node->Pitch));
			AimNode.SetWeight(GetWeight());
			break;
		default:
			break;
		}
	}

	void FAnimNode_Graph::Evaluate(const FAnimEvaluateContext& InContext, FAnimPose& OutPose) const
	{
		if ((!Node) || (!InContext.Poses))
		{
			OutPose.Reset(0);
			return;
		}
		const TArray<FAnimPose>& Poses = *InContext.Poses;
		switch (Node->Type)
		{
		case EAnimGraphNodeType::Sequence:
			if (!InContext.Skeleton)
			{
				OutPose.Reset(0);
				return;
			}
			if (InContext.BoneContainer)
			{
				OutPose.ResetToDefault(*InContext.Skeleton, *InContext.BoneContainer);
				if ((SourcePlayer.GetClip()) && (Binding) && (Binding->IsValid()))
				{
					SourcePlayer.Evaluate(*Binding, *InContext.BoneContainer, OutPose);
				}
			}
			else
			{
				OutPose.ResetToDefault(*InContext.Skeleton);
				if ((SourcePlayer.GetClip()) && (Binding) && (Binding->IsValid()))
				{
					SourcePlayer.Evaluate(*Binding, OutPose);
				}
			}
			OutPose.bValid = TRUE;
			break;
		case EAnimGraphNodeType::BlendList:
		{
			if (BlendListMultiInertia.IsActive())
			{
				TArray<FLOAT> Weights;
				if (IsLegacyBlendList() != FALSE)
				{
					const FLOAT ScalarWeight = EMath::Clamp(GetWeight(), 0.0f, 1.0f);
					Weights.Add(1.0f - ScalarWeight);
					Weights.Add(ScalarWeight);
				}
				else
				{
					ResolveBlendListWeights(Weights);
				}
				FAnimPose TargetPose;
				if ((Weights.Num() > 0) && (BlendBlendListInputs(Poses, Weights, TargetPose, TRUE) != FALSE))
				{
					TArray<const FAnimPose*> CurrentPoses;
					CurrentPoses.SetNum(InputPoseIndices.Num());
					for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
					{
						const FAnimPose* InputPose = nullptr;
						GetInputPose(&Poses, InputPoseIndices, InputIndex, InputPose);
						CurrentPoses[InputIndex] = InputPose;
					}
					BlendListMultiInertia.Apply(CurrentPoses, Weights, TargetPose, OutPose);
					// Preserve the node's existing root-motion policy.
					OutPose.RootMotion = FAnimRootMotionDelta();
					return;
				}
			}
			if (IsLegacyBlendList() != FALSE)
			{
				const FAnimPose* PoseA = nullptr;
				const FAnimPose* PoseB = nullptr;
				if ((!GetInputPose(&Poses, InputPoseIndices, 0, PoseA))
					|| (!GetInputPose(&Poses, InputPoseIndices, 1, PoseB)))
				{
					OutPose.Reset(0);
					return;
				}
				const FLOAT Weight = GetWeight();
				if (Weight <= 0.0f)
				{
					OutPose.CopyFrom(*PoseA);
					return;
				}
				if (Weight >= 1.0f)
				{
					OutPose.CopyFrom(*PoseB);
					return;
				}
				const INT32 BoneNum = EMath::Min(PoseA->LocalTransforms.Num(), PoseB->LocalTransforms.Num());
				OutPose.LocalTransforms.SetNum(BoneNum);
				for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
				{
					const EBoneTransform& TransformA = PoseA->LocalTransforms[BoneIndex];
					const EBoneTransform& TransformB = PoseB->LocalTransforms[BoneIndex];
					EBoneTransform& OutTransform = OutPose.LocalTransforms[BoneIndex];
					OutTransform.Position = Vector3::Lerp(TransformA.Position, TransformB.Position, Weight);
					OutTransform.Rotation = Quaternion::SLerp(TransformA.Rotation, TransformB.Rotation, Weight);
					OutTransform.Scaling = Vector3::Lerp(TransformA.Scaling, TransformB.Scaling, Weight);
				}
				EAnimCurveMath::Blend(PoseA->Curves, PoseB->Curves, Weight, OutPose.Curves);
				OutPose.RootMotion = FAnimRootMotionDelta();
				OutPose.bValid = TRUE;
				break;
			}

			// N-input weighted blend. Weights are normalized, so the accumulated curves already
			// carry target-scale values; the shared helper mirrors FAnimNode_BlendSpace's
			// incremental alpha blend.
			TArray<FLOAT> Weights;
			if (!ResolveBlendListWeights(Weights))
			{
				OutPose.Reset(0);
				return;
			}
			BlendBlendListInputs(Poses, Weights, OutPose, TRUE);
			break;
		}
		case EAnimGraphNodeType::BlendSpace:
			BlendSpaceNode.Evaluate(InContext, OutPose);
			break;
		case EAnimGraphNodeType::Layer:
		{
			const FAnimPose* BasePose = nullptr;
			if (!GetInputPose(&Poses, InputPoseIndices, 0, BasePose))
			{
				OutPose.Reset(0);
				return;
			}
			OutPose.CopyFrom(*BasePose);
			const FLOAT Weight = GetWeight();
			if ((Weight <= 1.0e-5f) || (!ScratchPose.bValid) || (BoneWeights.Num() <= 0))
			{
				return;
			}
			const INT32 BoneNum = EMath::Min(OutPose.LocalTransforms.Num()
				, EMath::Min(ScratchPose.LocalTransforms.Num(), BoneWeights.Num()));
			for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
			{
				const FLOAT Alpha = EMath::Clamp(BoneWeights[BoneIndex] * Weight, 0.0f, 1.0f);
				if (Alpha <= 0.0f)
				{
					continue;
				}
				EBoneTransform& BaseTransform = OutPose.LocalTransforms[BoneIndex];
				const EBoneTransform& LayerTransform = ScratchPose.LocalTransforms[BoneIndex];
				BaseTransform.Position = Vector3::Lerp(BaseTransform.Position, LayerTransform.Position, Alpha);
				BaseTransform.Rotation = Quaternion::SLerp(BaseTransform.Rotation, LayerTransform.Rotation, Alpha);
				BaseTransform.Scaling = Vector3::Lerp(BaseTransform.Scaling, LayerTransform.Scaling, Alpha);
			}
			break;
		}
		case EAnimGraphNodeType::Additive:
		{
			const FAnimPose* BasePose = nullptr;
			if (!GetInputPose(&Poses, InputPoseIndices, 0, BasePose))
			{
				OutPose.Reset(0);
				return;
			}
			OutPose.CopyFrom(*BasePose);
			const FLOAT Weight = GetWeight();
			if ((Weight <= 1.0e-5f) || (!ScratchPose.bValid) || (BoneWeights.Num() <= 0))
			{
				return;
			}
			const INT32 BoneNum = EMath::Min(OutPose.LocalTransforms.Num()
				, EMath::Min(ScratchPose.LocalTransforms.Num(), BoneWeights.Num()));
			for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
			{
				const FLOAT Alpha = EMath::Clamp(BoneWeights[BoneIndex] * Weight, 0.0f, 1.0f);
				if (Alpha <= 0.0f)
				{
					continue;
				}
				EBoneTransform& BaseTransform = OutPose.LocalTransforms[BoneIndex];
				const EBoneTransform& Delta = ScratchPose.LocalTransforms[BoneIndex];
				BaseTransform.Position = BaseTransform.Position + (Delta.Position * Alpha);
				BaseTransform.Rotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
					BaseTransform.Rotation, Quaternion::SLerp(Quaternion::Identity(), Delta.Rotation, Alpha)));
				const Vector3 ScalingDelta = Vector3::Lerp(Vector3::One(), Delta.Scaling, Alpha);
				BaseTransform.Scaling = Vector3(BaseTransform.Scaling.x * ScalingDelta.x
					, BaseTransform.Scaling.y * ScalingDelta.y, BaseTransform.Scaling.z * ScalingDelta.z);
			}
			break;
		}
		case EAnimGraphNodeType::AimOffset:
			AimNode.Evaluate(InContext, OutPose);
			break;
		case EAnimGraphNodeType::Output:
		{
			const FAnimPose* InputPose = nullptr;
			if (!GetInputPose(&Poses, InputPoseIndices, 0, InputPose))
			{
				OutPose.Reset(0);
				return;
			}
			OutPose.CopyFrom(*InputPose);
			break;
		}
		case EAnimGraphNodeType::CachedPoseSave:
		{
			const FAnimPose* InputPose = nullptr;
			if (!GetInputPose(&Poses, InputPoseIndices, 0, InputPose))
			{
				OutPose.Reset(0);
				return;
			}
			OutPose.CopyFrom(*InputPose);
			if ((InContext.PoseCache) && (OutPose.bValid) && (InContext.Skeleton))
			{
				// Store a dense skeleton-space snapshot. A compact cache is tied to the bone
				// container that produced it and would be dropped on every LOD switch.
				FAnimPose DensePose;
				DensePose.ResetToDefault(*InContext.Skeleton);
				const INT32 SkeletonBoneNum = InContext.Skeleton->GetBoneCount();
				if ((InContext.BoneContainer) && (InContext.BoneContainer->IsValid())
					&& (OutPose.LocalTransforms.Num() == InContext.BoneContainer->GetBoneNum()))
				{
					for (INT32 CompactIndex = 0; CompactIndex < OutPose.LocalTransforms.Num(); CompactIndex++)
					{
						const INT32 SkeletonIndex = InContext.BoneContainer->GetSkeletonBoneIndex(CompactIndex);
						if ((SkeletonIndex >= 0) && (SkeletonIndex < SkeletonBoneNum))
						{
							DensePose.LocalTransforms[SkeletonIndex] = OutPose.LocalTransforms[CompactIndex];
						}
					}
				}
				else if (OutPose.LocalTransforms.Num() == SkeletonBoneNum)
				{
					DensePose.LocalTransforms = OutPose.LocalTransforms;
				}
				else
				{
					break;
				}
				DensePose.Curves = OutPose.Curves;
				DensePose.bValid = TRUE;
				InContext.PoseCache->Add(CacheName, DensePose);
			}
			break;
		}
		case EAnimGraphNodeType::CachedPoseRestore:
		{
			const FAnimPose* CachedPose = (InContext.PoseCache
				? InContext.PoseCache->FindValueAsPtr(CacheName) : nullptr);
			if ((CachedPose) && (CachedPose->bValid) && (InContext.Skeleton)
				&& (CachedPose->LocalTransforms.Num() == InContext.Skeleton->GetBoneCount()))
			{
				if ((InContext.BoneContainer) && (InContext.BoneContainer->IsValid()))
				{
					OutPose.ResetToDefault(*InContext.Skeleton, *InContext.BoneContainer);
					for (INT32 CompactIndex = 0; CompactIndex < OutPose.LocalTransforms.Num(); CompactIndex++)
					{
						const INT32 SkeletonIndex = InContext.BoneContainer->GetSkeletonBoneIndex(CompactIndex);
						if ((SkeletonIndex >= 0) && (SkeletonIndex < CachedPose->LocalTransforms.Num()))
						{
							OutPose.LocalTransforms[CompactIndex] = CachedPose->LocalTransforms[SkeletonIndex];
						}
					}
				}
				else
				{
					OutPose.CopyFrom(*CachedPose);
				}
				OutPose.Curves = CachedPose->Curves;
				OutPose.bValid = CachedPose->bValid;
				// A cached pose is a branch snapshot, not a playback timeline. Replaying its
				// root delta would move the actor twice; root motion stays owned by the active
				// output path. Curves and local transforms still come from the cache.
				OutPose.RootMotion = FAnimRootMotionDelta();
				break;
			}
			if (InContext.Skeleton)
			{
				if (InContext.BoneContainer)
				{
					OutPose.ResetToDefault(*InContext.Skeleton, *InContext.BoneContainer);
				}
				else
				{
					OutPose.ResetToDefault(*InContext.Skeleton);
				}
			}
			else
			{
				OutPose.Reset(0);
			}
			break;
		}
		default:
			OutPose.Reset(0);
			break;
		}
	}

	FLOAT FAnimNode_Graph::GetParameterFloat(INT32 InParameterIndex, FLOAT InFallback) const
	{
		if ((InParameterIndex >= 0) && (Parameters)
			&& (Parameters->GetType(InParameterIndex) == EAnimParameterValueType::Float))
		{
			return Parameters->GetFloat(InParameterIndex);
		}
		return InFallback;
	}

	FLOAT FAnimNode_Graph::GetWeight() const
	{
		return ((Node) ? (GetParameterFloat(WeightParameterIndex, Node->Weight)) : 0.0f);
	}

	BOOL32 FAnimNode_Graph::IsLegacyBlendList() const
	{
		return ((Node) && (Node->Type == EAnimGraphNodeType::BlendList)
			&& (InputPoseIndices.Num() == 2) && (Node->InputWeights.Num() <= 0)
			&& (Node->InputWeightParameters.Num() <= 0)) ? TRUE : FALSE;
	}

	BOOL32 FAnimNode_Graph::ResolveBlendListWeights(TArray<FLOAT>& OutWeights) const
	{
		OutWeights.Empty();
		if ((!Node) || (InputPoseIndices.Num() <= 0))
		{
			return FALSE;
		}
		const FLOAT DefaultWeight = 1.0f / static_cast<FLOAT>(InputPoseIndices.Num());
		FLOAT TotalWeight = 0.0f;
		OutWeights.SetNum(InputPoseIndices.Num());
		for (INT32 InputIndex = 0; InputIndex < InputPoseIndices.Num(); InputIndex++)
		{
			FLOAT Weight = DefaultWeight;
			if (InputIndex < Node->InputWeights.Num())
			{
				Weight = Node->InputWeights[InputIndex];
			}
			if ((InputIndex < InputWeightParameterIndices.Num())
				&& (InputWeightParameterIndices[InputIndex] >= 0))
			{
				Weight = GetParameterFloat(InputWeightParameterIndices[InputIndex], Weight);
			}
			if ((!EMath::IsFinite(Weight)) || (Weight < 0.0f))
			{
				Weight = 0.0f;
			}
			OutWeights[InputIndex] = Weight;
			TotalWeight += Weight;
		}
		if (TotalWeight <= 1.0e-5f)
		{
			OutWeights.Empty();
			return FALSE;
		}
		const FLOAT InverseTotal = 1.0f / TotalWeight;
		for (INT32 InputIndex = 0; InputIndex < OutWeights.Num(); InputIndex++)
		{
			OutWeights[InputIndex] *= InverseTotal;
		}
		return TRUE;
	}

	BOOL32 FAnimNode_Graph::ResolveClip(const EString& InClipName, const ESkeletonAnimationClip*& OutClip
		, INT32& OutClipIndex) const
	{
		OutClip = nullptr;
		OutClipIndex = -1;
		if ((!Binding) || (!Binding->IsValid()) || (!Binding->GetAnimation()) || (InClipName.Length() <= 0u))
		{
			return FALSE;
		}
		if (!Binding->GetAnimation()->GetAnimationClipMapping().FindValue(InClipName, OutClipIndex))
		{
			return FALSE;
		}
		OutClip = Binding->GetAnimation()->GetAnimationClip(OutClipIndex);
		return ((OutClip != nullptr) ? TRUE : FALSE);
	}

	void FAnimNode_Graph::UpdateLayerScratch()
	{
		if ((GetWeight() <= 1.0e-5f) || (!SourcePlayer.GetClip()) || (!Skeleton) || (!Binding)
			|| (!Binding->IsValid()))
		{
			return;
		}
		if (BoneContainer)
		{
			ScratchPose.ResetToDefault(*Skeleton, *BoneContainer);
			if (SourcePlayer.Evaluate(*Binding, *BoneContainer, ScratchPose))
			{
				ScratchPose.bValid = TRUE;
			}
		}
		else
		{
			ScratchPose.ResetToDefault(*Skeleton);
			if (SourcePlayer.Evaluate(*Binding, ScratchPose))
			{
				ScratchPose.bValid = TRUE;
			}
		}
	}

	void FAnimNode_Graph::UpdateAdditiveScratch()
	{
		if ((GetWeight() <= 1.0e-5f) || (!SourcePlayer.GetClip()) || (!Skeleton) || (!Binding)
			|| (!Binding->IsValid()))
		{
			return;
		}

		const ESkeleton::EBonePart& Bones = Skeleton->GetBonePart();
		const BOOL32 bCompact = ((BoneContainer) && (BoneContainer->IsValid())) ? TRUE : FALSE;
		const INT32 BoneNum = (bCompact ? BoneContainer->GetBoneNum() : Bones.Num());
		if (BoneNum <= 0)
		{
			return;
		}

		FAnimPose SourcePose;
		if (bCompact)
		{
			SourcePose.ResetToDefault(*Skeleton, *BoneContainer);
			SourcePlayer.Evaluate(*Binding, *BoneContainer, SourcePose);
		}
		else
		{
			SourcePose.ResetToDefault(*Skeleton);
			SourcePlayer.Evaluate(*Binding, SourcePose);
		}

		const ESkeletonAnimationClip* ReferenceClip = ReferencePlayer.GetClip();
		if (ReferenceClip)
		{
			if (bCompact)
			{
				ReferencePose.ResetToDefault(*Skeleton, *BoneContainer);
				ReferencePlayer.Evaluate(*Binding, *BoneContainer, ReferencePose);
			}
			else
			{
				ReferencePose.ResetToDefault(*Skeleton);
				ReferencePlayer.Evaluate(*Binding, ReferencePose);
			}
		}

		ScratchPose.Reset(BoneNum);
		for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
		{
			const EBoneTransform& SourceTransform = SourcePose.LocalTransforms[BoneIndex];
			EBoneTransform ReferenceTransform;
			if (ReferenceClip)
			{
				ReferenceTransform = ReferencePose.LocalTransforms[BoneIndex];
			}
			else if (bCompact)
			{
				const INT32 SkeletonIndex = BoneContainer->GetSkeletonBoneIndex(BoneIndex);
				if ((SkeletonIndex >= 0) && (SkeletonIndex < Bones.Num()))
				{
					const EBoneData& Bone = Bones[SkeletonIndex];
					ReferenceTransform = EBoneTransform(Bone.DefaultPosition, Bone.DefaultRotation, Bone.DefaultScaling);
				}
				else
				{
					ReferenceTransform = EBoneTransform::Identity();
				}
			}
			else
			{
				const EBoneData& Bone = Bones[BoneIndex];
				ReferenceTransform = EBoneTransform(Bone.DefaultPosition, Bone.DefaultRotation, Bone.DefaultScaling);
			}
			EBoneTransform& Delta = ScratchPose.LocalTransforms[BoneIndex];
			Delta.Position = SourceTransform.Position - ReferenceTransform.Position;
			// Row-vector convention: Base * Delta yields Source when Base == Reference
			// iff Delta = Inverse(Reference) * Source.
			Delta.Rotation = Quaternion::Normalize(Quaternion::MultiplyQuaternion(
				Quaternion::Inverse(ReferenceTransform.Rotation), SourceTransform.Rotation));
			Delta.Scaling = Vector3(
				(EMath::Abs(ReferenceTransform.Scaling.x) > 1.0e-5f)
					? (SourceTransform.Scaling.x / ReferenceTransform.Scaling.x) : 1.0f,
				(EMath::Abs(ReferenceTransform.Scaling.y) > 1.0e-5f)
					? (SourceTransform.Scaling.y / ReferenceTransform.Scaling.y) : 1.0f,
				(EMath::Abs(ReferenceTransform.Scaling.z) > 1.0e-5f)
					? (SourceTransform.Scaling.z / ReferenceTransform.Scaling.z) : 1.0f);
		}
		ScratchPose.bValid = TRUE;
	}

	BOOL32 FAnimGraphRuntime::Build(const EAnimGraph* InGraph, const ESkeleton* InSkeleton
		, const ESkeletonBinding& InBinding, FAnimParameterBlock& InParameters, EString& OutError
		, const FBoneContainer* InBoneContainer, const TMap<EString, EString>* InParameterNameMap
		, const EAnimGraph* InOwnerGraph, const FAnimGraphExternalContext* InExternalContext)
	{
		OutError = EString();
		if ((!InGraph) || (!InSkeleton))
		{
			OutError = EString("AnimGraph resource or skeleton is invalid.");
			return FALSE;
		}

		TSharedPtr<const FAnimGraphCompilePlan> Plan;
		if ((!EAnimGraphCompileService::Get().TryGetPlan(InGraph, Plan)) || (!Plan) || (Plan->bValid == FALSE))
		{
			// The worker may not have finished yet; build the same plan synchronously so the
			// result never depends on worker timing.
			TSharedPtr<FAnimGraphCompilePlan> LocalPlan = EMemory::MakeShared<FAnimGraphCompilePlan>();
			EString PlanError;
			if ((!LocalPlan) || (!FAnimGraphCompilePlanBuilder::Build(InGraph, *LocalPlan, PlanError)))
			{
				OutError = ((PlanError.Length() > 0u) ? PlanError
					: EString("AnimGraph compile plan could not be built."));
				return FALSE;
			}
			Plan = LocalPlan;
		}
		if ((!Plan) || (Plan->bValid == FALSE))
		{
			OutError = ((Plan && Plan->Error.Length() > 0u) ? Plan->Error
				: EString("AnimGraph compile plan is invalid."));
			return FALSE;
		}

		Clear();
		if ((InGraph->OutputNodeIndex < 0) || (InGraph->OutputNodeIndex >= InGraph->Nodes.Num()))
		{
			OutError = EString("AnimGraph has no output node.");
			return FALSE;
		}

		if ((InParameters.GetNum() <= 0) && (InGraph->Parameters.Num() > 0))
		{
			PE_LOG_WARN(EString("AnimGraph '") + InGraph->Name + EString("' declares ")
				+ ToString(InGraph->Parameters.Num())
				+ EString(" parameter(s) but the shared block is empty."));
		}
		GraphAsset = InGraph;
		OwnerGraph = (InOwnerGraph ? InOwnerGraph : InGraph);
		ExternalContext = InExternalContext;
		bHasSlotNode = FALSE;
		bHasIKNode = FALSE;
		Skeleton = InSkeleton;
		Binding = &InBinding;
		BoneContainer = ((InBoneContainer) && (InBoneContainer->IsValid()) ? InBoneContainer : nullptr);
		BoneContainerVersion = (BoneContainer ? BoneContainer->GetVersion() : 0u);
		Parameters = &InParameters;
		PoseCache.Empty();
		Graph.SetBoneNum(BoneContainer ? BoneContainer->GetBoneNum() : InSkeleton->GetBoneCount());

		TArray<INT32> NodePoseIndices;
		INT32 OutputPoseIndex = -1;
		if (!CompilePlan(*Plan, EString(), InParameterNameMap, NodePoseIndices, OutputPoseIndex, OutError))
		{
			Clear();
			return FALSE;
		}
		if (OutputPoseIndex < 0)
		{
			OutError = EString("AnimGraph output node was not compiled.");
			Clear();
			return FALSE;
		}
		Graph.SetOutputPoseIndex(OutputPoseIndex);
		return TRUE;
	}

	BOOL32 FAnimGraphRuntime::CompilePlan(const FAnimGraphCompilePlan& InPlan, const EString& InPrefix
		, const TMap<EString, EString>* InParameterNameMap
		, TArray<INT32>& OutNodePoseIndices, INT32& OutOutputPoseIndex, EString& OutError)
	{
		OutOutputPoseIndex = -1;
		if (!InPlan.RootGraph)
		{
			OutError = EString("AnimGraph compile plan has no root graph.");
			return FALSE;
		}
		for (INT32 StackIndex = 0; StackIndex < GGraphBuildStack.Num(); StackIndex++)
		{
			if (GGraphBuildStack[StackIndex] == InPlan.RootGraph)
			{
				OutError = EString("AnimGraph recursive asset cycle: ") + InPlan.RootGraph->Name;
				return FALSE;
			}
		}
		if (GGraphBuildStack.Num() >= GGraphBuildMaxDepth)
		{
			OutError = EString("AnimGraph nesting depth exceeded: ") + InPlan.RootGraph->Name;
			return FALSE;
		}
		FGraphBuildStackScope BuildScope(InPlan.RootGraph);

		// Flattened inline subgraphs share this runtime, so two Slot nodes may exist as long
		// as they address different stacks.
		TArray<EString> CompiledSlotNames;
		OutNodePoseIndices.SetNum(InPlan.Nodes.Num());
		for (INT32 NodeIndex = 0; NodeIndex < OutNodePoseIndices.Num(); NodeIndex++)
		{
			OutNodePoseIndices[NodeIndex] = -1;
		}

		// Curve bindings are resolved against the same root parameter block as the nodes.
		for (INT32 BindingIndex = 0; BindingIndex < InPlan.CurveBindings.Num(); BindingIndex++)
		{
			const FAnimGraphCompileCurveBinding& PlanBinding = InPlan.CurveBindings[BindingIndex];
			if ((PlanBinding.ScopeIndex < 0) || (PlanBinding.ScopeIndex >= InPlan.Scopes.Num()))
			{
				continue;
			}
			EAnimGraphCurveBinding CompiledBinding = PlanBinding.Binding;
			CompiledBinding.ParameterIndex = -1;
			const FAnimGraphCompileScope& Scope = InPlan.Scopes[PlanBinding.ScopeIndex];
			EString RootName = CompiledBinding.ParameterName;
			if (const EString* PlanName = Scope.ParameterToPlanRoot.FindValueAsPtr(RootName))
			{
				RootName = *PlanName;
			}
			if (InParameterNameMap)
			{
				if (const EString* OuterName = InParameterNameMap->FindValueAsPtr(RootName))
				{
					RootName = *OuterName;
				}
			}
			CompiledBinding.ParameterName = RootName;
			if ((!Parameters) || (CompiledBinding.CurveName.Length() <= 0u))
			{
				continue;
			}
			const INT32 ParameterIndex = Parameters->FindIndex(RootName);
			if ((ParameterIndex < 0) || (Parameters->GetType(ParameterIndex) != EAnimParameterValueType::Float))
			{
				continue;
			}
			CompiledBinding.ParameterIndex = ParameterIndex;
			CompiledCurveBindings.Add(CompiledBinding);
		}

		for (INT32 PlanIndex = 0; PlanIndex < InPlan.Nodes.Num(); PlanIndex++)
		{
			const FAnimGraphCompilePlanNode& PlanNode = InPlan.Nodes[PlanIndex];
			if ((PlanNode.ScopeIndex < 0) || (PlanNode.ScopeIndex >= InPlan.Scopes.Num()))
			{
				OutError = EString("AnimGraph compile plan node has an invalid scope.");
				return FALSE;
			}
			const FAnimGraphCompileScope& Scope = InPlan.Scopes[PlanNode.ScopeIndex];
			const EString NodePrefix = InPrefix + Scope.Prefix;

			auto MapParameterName = [&Scope, InParameterNameMap](EString& InName) -> void
			{
				if (InName.Length() <= 0u)
				{
					return;
				}
				EString RootName = InName;
				if (const EString* PlanName = Scope.ParameterToPlanRoot.FindValueAsPtr(RootName))
				{
					RootName = *PlanName;
				}
				if (InParameterNameMap)
				{
					if (const EString* OuterName = InParameterNameMap->FindValueAsPtr(RootName))
					{
						RootName = *OuterName;
					}
				}
				InName = RootName;
			};

			if (PlanNode.Kind == EAnimGraphCompileNodeKind::ExternalSubGraph)
			{
				if (!PlanNode.SourceGraph)
				{
					OutError = EString("AnimGraph external SubGraph has no source graph.");
					return FALSE;
				}
				const EAnimGraph* ChildGraph = nullptr;
				if (!ResolveSubGraph(*PlanNode.SourceGraph, PlanNode.Node.SubGraphAssetName, ChildGraph, OutError))
				{
					return FALSE;
				}
				TMap<EString, EString> ChildParameterToRoot;
				if (!BuildChildParameterMapFromScope(*PlanNode.SourceGraph, PlanNode.Node, *ChildGraph
					, Scope.ParameterToPlanRoot, InParameterNameMap, ChildParameterToRoot, OutError))
				{
					return FALSE;
				}
				TSharedPtr<const FAnimGraphCompilePlan> ChildPlan;
				if ((!EAnimGraphCompileService::Get().TryGetPlan(ChildGraph, ChildPlan))
					|| (!ChildPlan) || (ChildPlan->bValid == FALSE))
				{
					TSharedPtr<FAnimGraphCompilePlan> LocalChildPlan = EMemory::MakeShared<FAnimGraphCompilePlan>();
					EString ChildPlanError;
					if ((!LocalChildPlan) || (!FAnimGraphCompilePlanBuilder::Build(ChildGraph, *LocalChildPlan, ChildPlanError)))
					{
						OutError = ((ChildPlanError.Length() > 0u) ? ChildPlanError
							: EString("AnimGraph external SubGraph plan could not be built."));
						return FALSE;
					}
					ChildPlan = LocalChildPlan;
				}
				TArray<INT32> ChildNodePoseIndices;
				INT32 ChildOutputPoseIndex = -1;
				const EString ChildPrefix = NodePrefix + PlanNode.Node.Name + EString("/");
				if (!CompilePlan(*ChildPlan, ChildPrefix, &ChildParameterToRoot
					, ChildNodePoseIndices, ChildOutputPoseIndex, OutError))
				{
					return FALSE;
				}
				OutNodePoseIndices[PlanIndex] = ChildOutputPoseIndex;
				continue;
			}

			EAnimGraphNode RuntimeNode = PlanNode.Node;
			if (NodePrefix.Length() > 0u)
			{
				RuntimeNode.Name = NodePrefix + RuntimeNode.Name;
				if (RuntimeNode.CacheName.Length() > 0u)
				{
					RuntimeNode.CacheName = NodePrefix + RuntimeNode.CacheName;
				}
			}
			MapParameterName(RuntimeNode.WeightParameter);
			MapParameterName(RuntimeNode.TargetParameter);
			MapParameterName(RuntimeNode.PoleParameter);
			MapParameterName(RuntimeNode.CurveParameter);
			MapParameterName(RuntimeNode.SampleXParameter);
			MapParameterName(RuntimeNode.SampleYParameter);
			MapParameterName(RuntimeNode.YawParameter);
			MapParameterName(RuntimeNode.PitchParameter);
			for (INT32 WeightIndex = 0; WeightIndex < RuntimeNode.InputWeightParameters.Num(); WeightIndex++)
			{
				MapParameterName(RuntimeNode.InputWeightParameters[WeightIndex]);
			}

			TArray<INT32> InputPoseIndices;
			InputPoseIndices.SetNum(PlanNode.InputPlanIndices.Num());
			for (INT32 InputIndex = 0; InputIndex < PlanNode.InputPlanIndices.Num(); InputIndex++)
			{
				const INT32 InputPlanIndex = PlanNode.InputPlanIndices[InputIndex];
				if ((InputPlanIndex < 0) || (InputPlanIndex >= OutNodePoseIndices.Num())
					|| (OutNodePoseIndices[InputPlanIndex] < 0))
				{
					OutError = EString("AnimGraph input is not compiled before its consumer: ") + RuntimeNode.Name;
					return FALSE;
				}
				InputPoseIndices[InputIndex] = OutNodePoseIndices[InputPlanIndex];
			}

			if (PlanNode.Kind == EAnimGraphCompileNodeKind::Slot)
			{
				// Multiple slots are valid as long as they name different stacks; the same slot
				// twice would apply the shared montage stack twice.
				for (INT32 SlotIndex = 0; SlotIndex < CompiledSlotNames.Num(); SlotIndex++)
				{
					if (CompiledSlotNames[SlotIndex] == RuntimeNode.SlotName)
					{
						OutError = EString("AnimGraph has duplicate Slot node name: ") + RuntimeNode.SlotName;
						return FALSE;
					}
				}
				CompiledSlotNames.Add(RuntimeNode.SlotName);
				TUniquePtr<FAnimNode_GraphSlot> NewNode = EMemory::MakeUnique<FAnimNode_GraphSlot>();
				if ((!NewNode) || (InputPoseIndices.Num() < 1))
				{
					OutError = EString("Could not allocate an AnimGraph Slot node.");
					return FALSE;
				}
				const INT32 PoseIndex = Graph.AllocatePose();
				NewNode->SetPoseIndex(PoseIndex);
				NewNode->Configure((ExternalContext ? ExternalContext->MontageStack : nullptr), RuntimeNode.SlotName);
				NewNode->SetInputPoseIndex(InputPoseIndices[0]);
				bHasSlotNode = TRUE;
				OutNodePoseIndices[PlanIndex] = PoseIndex;
				Graph.AddNode(NewNode.get());
				Nodes.Add(static_cast<TUniquePtr<FAnimNode_GraphSlot>&&>(NewNode));
				continue;
			}

			if (PlanNode.Kind == EAnimGraphCompileNodeKind::TwoBoneIK)
			{
				TUniquePtr<FAnimNode_GraphTwoBoneIK> NewNode = EMemory::MakeUnique<FAnimNode_GraphTwoBoneIK>();
				if ((!NewNode) || (InputPoseIndices.Num() < 1))
				{
					OutError = EString("Could not allocate an AnimGraph TwoBoneIK node.");
					return FALSE;
				}
				const INT32 PoseIndex = Graph.AllocatePose();
				NewNode->SetPoseIndex(PoseIndex);
				NewNode->Configure(RuntimeNode, Skeleton, Parameters, ExternalContext);
				NewNode->SetInputPoseIndex(InputPoseIndices[0]);
				OutNodePoseIndices[PlanIndex] = PoseIndex;
				Graph.AddNode(NewNode.get());
				Nodes.Add(static_cast<TUniquePtr<FAnimNode_GraphTwoBoneIK>&&>(NewNode));
				continue;
			}

			if (PlanNode.Kind == EAnimGraphCompileNodeKind::Fabrik)
			{
				TUniquePtr<FAnimNode_GraphFabrik> NewNode = EMemory::MakeUnique<FAnimNode_GraphFabrik>();
				if ((!NewNode) || (InputPoseIndices.Num() < 1))
				{
					OutError = EString("Could not allocate an AnimGraph FABRIK node.");
					return FALSE;
				}
				const INT32 PoseIndex = Graph.AllocatePose();
				NewNode->SetPoseIndex(PoseIndex);
				NewNode->Configure(RuntimeNode, Skeleton, Parameters);
				NewNode->SetInputPoseIndex(InputPoseIndices[0]);
				OutNodePoseIndices[PlanIndex] = PoseIndex;
				Graph.AddNode(NewNode.get());
				Nodes.Add(static_cast<TUniquePtr<FAnimNode_GraphFabrik>&&>(NewNode));
				continue;
			}

			if (PlanNode.Kind == EAnimGraphCompileNodeKind::Curve)
			{
				TUniquePtr<FAnimNode_GraphCurve> NewNode = EMemory::MakeUnique<FAnimNode_GraphCurve>();
				if ((!NewNode) || (InputPoseIndices.Num() < 1))
				{
					OutError = EString("Could not allocate an AnimGraph Curve node.");
					return FALSE;
				}
				const INT32 PoseIndex = Graph.AllocatePose();
				NewNode->SetPoseIndex(PoseIndex);
				NewNode->Configure(RuntimeNode, Parameters);
				NewNode->SetInputPoseIndex(InputPoseIndices[0]);
				OutNodePoseIndices[PlanIndex] = PoseIndex;
				Graph.AddNode(NewNode.get());
				Nodes.Add(static_cast<TUniquePtr<FAnimNode_GraphCurve>&&>(NewNode));
				continue;
			}

			if (PlanNode.Kind == EAnimGraphCompileNodeKind::Retarget)
			{
				if (!Skeleton)
				{
					OutError = EString("AnimGraph retarget node has no target skeleton: ") + RuntimeNode.Name;
					return FALSE;
				}
				const ESkeletonAnimation* SourceAnimation = nullptr;
				if (const ESkeletonAnimation* const* Override = AnimationOverrides.FindValueAsPtr(
					RuntimeNode.SourceAnimationAssetName))
				{
					SourceAnimation = *Override;
				}
				else
				{
					const ESkeletonAnimationAsset* SourceAnimationAsset = nullptr;
					TUniquePtr<FAnimationAssetLease> SourceAnimationLease;
					if (!LoadNodeAnimationAsset(RuntimeNode.SourceAnimationAssetName, SourceAnimationAsset
						, SourceAnimationLease) || (!SourceAnimationAsset))
					{
						OutError = EString("AnimGraph retarget source animation missing: ")
							+ RuntimeNode.SourceAnimationAssetName + EString(" (") + RuntimeNode.Name + EString(")");
						return FALSE;
					}
					AnimationAssets.Add(SourceAnimationAsset);
					if (SourceAnimationLease)
					{
						AnimationAssetLeases.Add(static_cast<TUniquePtr<FAnimationAssetLease>&&>(SourceAnimationLease));
					}
					SourceAnimation = SourceAnimationAsset->GetStoragedResource();
				}
				if (!SourceAnimation)
				{
					OutError = EString("AnimGraph retarget source animation is invalid: ")
						+ RuntimeNode.SourceAnimationAssetName + EString(" (") + RuntimeNode.Name + EString(")");
					return FALSE;
				}
				EString SourceSkeletonName = RuntimeNode.SourceSkeletonName;
				if (SourceSkeletonName.Length() <= 0u)
				{
					SourceSkeletonName = SourceAnimation->GetSkeletonName();
				}
				const ESkeleton* SourceSkeleton = nullptr;
				if (!ResolveSkeletonResource(SourceSkeletonName, SourceSkeleton, OutError))
				{
					OutError = OutError + EString(" (") + RuntimeNode.Name + EString(")");
					return FALSE;
				}
				const EAnimRetarget* Retarget = nullptr;
				if (!ResolveRetargetResource(RuntimeNode.RetargetAssetName, Retarget, OutError))
				{
					OutError = OutError + EString(" (") + RuntimeNode.Name + EString(")");
					return FALSE;
				}
				TUniquePtr<FAnimNode_GraphRetarget> NewNode = EMemory::MakeUnique<FAnimNode_GraphRetarget>();
				if (!NewNode)
				{
					OutError = EString("Could not allocate an AnimGraph Retarget node.");
					return FALSE;
				}
				const INT32 PoseIndex = Graph.AllocatePose();
				NewNode->SetPoseIndex(PoseIndex);
				if (!NewNode->Configure(RuntimeNode, SourceSkeleton, Skeleton, SourceAnimation, Retarget, OutError))
				{
					return FALSE;
				}
				OutNodePoseIndices[PlanIndex] = PoseIndex;
				Graph.AddNode(NewNode.get());
				Nodes.Add(static_cast<TUniquePtr<FAnimNode_GraphRetarget>&&>(NewNode));
				continue;
			}

			if (PlanNode.Kind == EAnimGraphCompileNodeKind::RetargetPose)
			{
				if (!Skeleton)
				{
					OutError = EString("AnimGraph retarget pose node has no target skeleton: ") + RuntimeNode.Name;
					return FALSE;
				}
				const EAnimRetarget* Retarget = nullptr;
				if (!ResolveRetargetResource(RuntimeNode.RetargetAssetName, Retarget, OutError))
				{
					OutError = OutError + EString(" (") + RuntimeNode.Name + EString(")");
					return FALSE;
				}
				EString SourceSkeletonName = RuntimeNode.SourceSkeletonName;
				if (SourceSkeletonName.Length() <= 0u)
				{
					SourceSkeletonName = Retarget->SourceSkeletonName;
				}
				if (SourceSkeletonName.Length() <= 0u)
				{
					OutError = EString("AnimGraph retarget pose source skeleton is not named: ")
						+ RuntimeNode.Name;
					return FALSE;
				}
				const ESkeleton* SourceSkeleton = nullptr;
				if (!ResolveSkeletonResource(SourceSkeletonName, SourceSkeleton, OutError))
				{
					OutError = OutError + EString(" (") + RuntimeNode.Name + EString(")");
					return FALSE;
				}
				TUniquePtr<FAnimNode_GraphRetarget> NewNode = EMemory::MakeUnique<FAnimNode_GraphRetarget>();
				if (!NewNode)
				{
					OutError = EString("Could not allocate an AnimGraph RetargetPose node.");
					return FALSE;
				}
				const INT32 PoseIndex = Graph.AllocatePose();
				NewNode->SetPoseIndex(PoseIndex);
				if (!NewNode->ConfigurePoseInput(RuntimeNode, SourceSkeleton, Skeleton, Retarget
					, ExternalContext, OutError))
				{
					return FALSE;
				}
				OutNodePoseIndices[PlanIndex] = PoseIndex;
				Graph.AddNode(NewNode.get());
				Nodes.Add(static_cast<TUniquePtr<FAnimNode_GraphRetarget>&&>(NewNode));
				continue;
			}

			if (PlanNode.Kind == EAnimGraphCompileNodeKind::MotionMatching)
			{
				if (!Skeleton)
				{
					OutError = EString("AnimGraph motion matching node has no target skeleton: ")
						+ RuntimeNode.Name;
					return FALSE;
				}
				const EAnimMotionDatabase* Database = nullptr;
				const EMotionDatabaseAsset* DatabaseAsset = nullptr;
				if (const EAnimMotionDatabase* const* Override
					= MotionDatabaseOverrides.FindValueAsPtr(RuntimeNode.MotionDatabaseName))
				{
					Database = *Override;
				}
				else
				{
					if (!EMotionDatabaseManager::GetManagerSingleton()->LoadMotionDatabaseAsset(
						EBaseSettings::ENGINE_MOTION_DATABASE_PATH, RuntimeNode.MotionDatabaseName, DatabaseAsset)
						|| (!DatabaseAsset) || (!DatabaseAsset->GetStoragedResource()))
					{
						OutError = EString("AnimGraph motion database missing: ")
							+ RuntimeNode.MotionDatabaseName + EString(" (") + RuntimeNode.Name + EString(")");
						return FALSE;
					}
					MotionDatabaseAssets.Add(DatabaseAsset);
					Database = DatabaseAsset->GetStoragedResource();
				}
				if (!Database)
				{
					OutError = EString("AnimGraph motion database is invalid: ")
						+ RuntimeNode.MotionDatabaseName + EString(" (") + RuntimeNode.Name + EString(")");
					return FALSE;
				}
				TArray<const ESkeletonAnimation*> Animations;
				Animations.SetNum(Database->Clips.Num());
				for (INT32 ClipIndex = 0; ClipIndex < Database->Clips.Num(); ClipIndex++)
				{
					const EString& AnimationName = Database->Clips[ClipIndex].AnimationAssetName;
					const ESkeletonAnimation* Animation = nullptr;
					if (const ESkeletonAnimation* const* Override = AnimationOverrides.FindValueAsPtr(AnimationName))
					{
						Animation = *Override;
					}
					else
					{
						const ESkeletonAnimationAsset* AnimationAsset = nullptr;
						TUniquePtr<FAnimationAssetLease> AnimationLease;
						if (!LoadNodeAnimationAsset(AnimationName, AnimationAsset, AnimationLease)
							|| (!AnimationAsset) || (!AnimationAsset->GetStoragedResource()))
						{
							OutError = EString("AnimGraph motion database animation missing: ")
								+ AnimationName + EString(" (") + RuntimeNode.Name + EString(")");
							return FALSE;
						}
						AnimationAssets.Add(AnimationAsset);
						if (AnimationLease)
						{
							AnimationAssetLeases.Add(static_cast<TUniquePtr<FAnimationAssetLease>&&>(AnimationLease));
						}
						Animation = AnimationAsset->GetStoragedResource();
					}
					Animations[ClipIndex] = Animation;
				}
				TSharedPtr<const FMotionDatabaseBakedData> SharedBakedData;
				if (DatabaseAsset)
				{
					BOOL32 bBakedNow = FALSE;
					FLOAT BakedMilliseconds = 0.0f;
					if (!DatabaseAsset->AcquireBakedData(*Skeleton, Animations, SharedBakedData
						, bBakedNow, BakedMilliseconds, OutError))
					{
						return FALSE;
					}
					if (bBakedNow != FALSE)
					{
						PE_LOG_LOG(EString("[MotionMatching] baked database '")
							+ RuntimeNode.MotionDatabaseName + EString("' frames=")
							+ EString::FromInt(SharedBakedData->Frames.Num()) + EString(" ms=")
							+ EString::FromFloat(BakedMilliseconds)
							+ EString(" (shared by every node using this asset)."));
					}
				}
				TUniquePtr<FAnimNode_GraphMotionMatching> NewNode
					= EMemory::MakeUnique<FAnimNode_GraphMotionMatching>();
				if (!NewNode)
				{
					OutError = EString("Could not allocate an AnimGraph MotionMatching node.");
					return FALSE;
				}
				const INT32 PoseIndex = Graph.AllocatePose();
				NewNode->SetPoseIndex(PoseIndex);
				if (!NewNode->Configure(RuntimeNode, Skeleton, Database, Animations, BoneContainer
					, ExternalContext, SharedBakedData, OutError))
				{
					return FALSE;
				}
				OutNodePoseIndices[PlanIndex] = PoseIndex;
				Graph.AddNode(NewNode.get());
				if (!FirstMotionMatchingNode)
				{
					FirstMotionMatchingNode = NewNode.get();
				}
				TUniquePtr<FAnimNode> BaseNode = static_cast<TUniquePtr<FAnimNode_GraphMotionMatching>&&>(NewNode);
				Nodes.Add(static_cast<TUniquePtr<FAnimNode>&&>(BaseNode));
				continue;
			}

			if (PlanNode.Kind == EAnimGraphCompileNodeKind::StateMachine)
			{
				const EAnimStateMachine* Machine = (PlanNode.SourceGraph
					? PlanNode.SourceGraph->FindStateMachine(RuntimeNode.StateMachineAssetName) : nullptr);
				if ((!Machine) && (OwnerGraph) && (OwnerGraph != PlanNode.SourceGraph))
				{
					Machine = OwnerGraph->FindStateMachine(RuntimeNode.StateMachineAssetName);
				}
				if (const EAnimStateMachine* const* Override = StateMachineOverrides.FindValueAsPtr(RuntimeNode.StateMachineAssetName))
				{
					Machine = *Override;
				}
				if (!Machine)
				{
					OutError = EString("AnimGraph state machine asset missing: ") + RuntimeNode.StateMachineAssetName;
					return FALSE;
				}

				TUniquePtr<FAnimNode_GraphStateMachine> NewNode = EMemory::MakeUnique<FAnimNode_GraphStateMachine>();
				if (!NewNode)
				{
					OutError = EString("Could not allocate an AnimGraph state machine node.");
					return FALSE;
				}
				const INT32 PoseIndex = Graph.AllocatePose();
				NewNode->SetPoseIndex(PoseIndex);
				TMap<EString, EString> MachineParameterMap;
				for (TMap<EString, EString>::TConstIterator It = Scope.ParameterToPlanRoot.Begin()
					; It != Scope.ParameterToPlanRoot.End(); ++It)
				{
					EString RootName = It->second;
					if (InParameterNameMap)
					{
						if (const EString* OuterName = InParameterNameMap->FindValueAsPtr(RootName))
						{
							RootName = *OuterName;
						}
					}
					MachineParameterMap.Add(It->first, RootName);
				}
				if (!NewNode->Configure(Machine, Skeleton, Binding, Binding->GetAnimation()
					, *Parameters, BoneContainer
					, ((MachineParameterMap.Num() > 0) ? &MachineParameterMap : nullptr)
					, OwnerGraph, ExternalContext))
				{
					OutError = EString("AnimGraph state machine node did not configure: ") + RuntimeNode.Name;
					return FALSE;
				}
				OutNodePoseIndices[PlanIndex] = PoseIndex;
				Graph.AddNode(NewNode.get());
				TUniquePtr<FAnimNode> BaseNode = static_cast<TUniquePtr<FAnimNode_GraphStateMachine>&&>(NewNode);
				Nodes.Add(static_cast<TUniquePtr<FAnimNode>&&>(BaseNode));
				continue;
			}

			// Generic graph node. Keep the runtime copy because a SubGraph may have prefixed
			// names and parameter fields.
			TUniquePtr<EAnimGraphNode> OwnedNode = EMemory::MakeUnique<EAnimGraphNode>(RuntimeNode);
			if (!OwnedNode)
			{
				OutError = EString("Could not allocate an AnimGraph runtime node.");
				return FALSE;
			}
			OwnedAssetNodes.Add(static_cast<TUniquePtr<EAnimGraphNode>&&>(OwnedNode));
			const EAnimGraphNode* Node = OwnedAssetNodes[OwnedAssetNodes.Num() - 1].get();

			TUniquePtr<FAnimNode_Graph> NewNode = EMemory::MakeUnique<FAnimNode_Graph>();
			if (!NewNode)
			{
				OutError = EString("Could not allocate an AnimGraph node.");
				return FALSE;
			}
			const INT32 PoseIndex = Graph.AllocatePose();
			NewNode->SetPoseIndex(PoseIndex);

			const ESkeletonAnimation* NodeAnimation = Binding->GetAnimation();
			if (Node->AnimationAssetName.Length() > 0u)
			{
				if (const ESkeletonAnimation* const* Override = AnimationOverrides.FindValueAsPtr(Node->AnimationAssetName))
				{
					NodeAnimation = *Override;
				}
				else
				{
					const ESkeletonAnimationAsset* NodeAsset = nullptr;
					TUniquePtr<FAnimationAssetLease> NodeAssetLease;
					if (!LoadNodeAnimationAsset(Node->AnimationAssetName, NodeAsset, NodeAssetLease))
					{
						OutError = EString("AnimGraph node animation asset missing: ")
							+ Node->AnimationAssetName + EString(" (") + Node->Name + EString(")");
						return FALSE;
					}
					BOOL32 bAssetKept = FALSE;
					for (INT32 LoadedIndex = 0; LoadedIndex < AnimationAssets.Num(); LoadedIndex++)
					{
						if (AnimationAssets[LoadedIndex] == NodeAsset)
						{
							bAssetKept = TRUE;
							break;
						}
					}
					if (!bAssetKept)
					{
						AnimationAssets.Add(NodeAsset);
						if (NodeAssetLease)
						{
							AnimationAssetLeases.Add(static_cast<TUniquePtr<FAnimationAssetLease>&&>(NodeAssetLease));
						}
					}
					// A duplicate keeps the lease that first loaded the asset. The acquire above
					// bumped the refcount only for this scope, so the local lease releases it now.
					NodeAnimation = NodeAsset->GetStoragedResource();
				}
			}

			if (!NewNode->Configure(*Node, Skeleton, Binding, Parameters, NodeAnimation, BoneContainer))
			{
				OutError = EString("AnimGraph node did not configure: ") + Node->Name;
				return FALSE;
			}
			NewNode->SetInputPoseIndices(InputPoseIndices);

			if (Node->Type == EAnimGraphNodeType::BlendSpace)
			{
				const EAnimBlendSpaceAsset* BlendSpaceAsset = nullptr;
				BOOL32 bBlendSpaceLoaded = EAnimBlendSpaceManager::GetManagerSingleton()->LoadBlendSpaceAsset(
					EBaseSettings::ENGINE_BLEND_SPACE_PATH, Node->BlendSpaceName, BlendSpaceAsset);
#if ENGINE_EDITOR_ONLY
				if (!bBlendSpaceLoaded)
				{
					const EString BlendSpacePAssetPath = EString(EBaseSettings::ENGINE_BLEND_SPACE_PATH)
						+ Node->BlendSpaceName + EString(PE_TEXT(".PAsset"));
					if (!EFileHelper::IsFileExists(BlendSpacePAssetPath))
					{
						FAssetImportSource ImportSource;
						if (EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::BLEND_SPACE
							, Node->BlendSpaceName, ImportSource))
						{
							const EString JsonPath = ImportSource.ImportPath + ImportSource.ImportName
								+ EString(PE_TEXT(".")) + ImportSource.ImportFileType;
							if (EAnimBlendSpaceManager::GetManagerSingleton()->ImportBlendSpace(
								Node->BlendSpaceName, JsonPath, EBaseSettings::ENGINE_BLEND_SPACE_PATH))
							{
								bBlendSpaceLoaded = EAnimBlendSpaceManager::GetManagerSingleton()->LoadBlendSpaceAsset(
									EBaseSettings::ENGINE_BLEND_SPACE_PATH, Node->BlendSpaceName, BlendSpaceAsset);
							}
						}
					}
				}
#endif
				if ((!bBlendSpaceLoaded) || (!BlendSpaceAsset) || (!BlendSpaceAsset->GetStoragedResource()))
				{
					OutError = EString("AnimGraph blend space asset missing: ") + Node->BlendSpaceName;
					return FALSE;
				}
				const EAnimBlendSpace* BlendSpace = BlendSpaceAsset->GetStoragedResource();
				TArray<const ESkeletonAnimation*> SampleAnimations;
				SampleAnimations.SetNum(BlendSpace->Samples.Num());
				for (INT32 SampleIndex = 0; SampleIndex < BlendSpace->Samples.Num(); SampleIndex++)
				{
					const EString& SampleAssetName = BlendSpace->GetSampleAnimationAssetName(SampleIndex);
					if (const ESkeletonAnimation* const* Override = AnimationOverrides.FindValueAsPtr(SampleAssetName))
					{
						SampleAnimations[SampleIndex] = *Override;
						continue;
					}
					const ESkeletonAnimationAsset* SampleAsset = nullptr;
					for (INT32 LoadedIndex = 0; LoadedIndex < AnimationAssets.Num(); LoadedIndex++)
					{
						if (AnimationAssets[LoadedIndex]
							&& (AnimationAssets[LoadedIndex]->GetAssetName() == SampleAssetName))
						{
							SampleAsset = AnimationAssets[LoadedIndex];
							break;
						}
					}
					if (!SampleAsset)
					{
						TUniquePtr<FAnimationAssetLease> SampleAssetLease;
						BOOL32 bSampleLoaded = EAnimationManager::GetManagerSingleton()->AcquireSkeletonAnimationAsset(
							EBaseSettings::ENGINE_ANIMATION_PATH, SampleAssetName, SampleAsset, SampleAssetLease);
#if ENGINE_EDITOR_ONLY
						if (!bSampleLoaded)
						{
							const EString SamplePAssetPath = EString(EBaseSettings::ENGINE_ANIMATION_PATH)
								+ SampleAssetName + EString(PE_TEXT(".PAsset"));
							if (!EFileHelper::IsFileExists(SamplePAssetPath))
							{
								FAssetImportSource ImportSource;
								if (EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::ANIMATION
									, SampleAssetName, ImportSource))
								{
									const EString AnimJsonPath = ImportSource.ImportPath + ImportSource.ImportName
										+ EString(PE_TEXT(".")) + ImportSource.ImportFileType;
									if (EAnimationManager::GetManagerSingleton()->ImportSkeletonAnimation(
										SampleAssetName, AnimJsonPath, EBaseSettings::ENGINE_ANIMATION_PATH
										, ImportSource.SkeletonName, ImportSource.RootBoneName, ImportSource.ClipName
										, ImportSource.bReduceAnimationKeys, ImportSource.bQuantizeAnimationKeys
										, ImportSource.Tags, ImportSource.QuantizeBits, ImportSource.bStripRootTranslation
										, ImportSource.ImportBoneLODDepth, ImportSource.SyncMarkers))
									{
										bSampleLoaded = EAnimationManager::GetManagerSingleton()->AcquireSkeletonAnimationAsset(
											EBaseSettings::ENGINE_ANIMATION_PATH, SampleAssetName, SampleAsset, SampleAssetLease);
									}
								}
							}
						}
#endif
						if ((!bSampleLoaded) || (!SampleAsset))
						{
							OutError = EString("AnimGraph blend space sample asset missing: ") + SampleAssetName;
							return FALSE;
						}
						AnimationAssets.Add(SampleAsset);
						if (SampleAssetLease)
						{
							AnimationAssetLeases.Add(static_cast<TUniquePtr<FAnimationAssetLease>&&>(SampleAssetLease));
						}
					}
					SampleAnimations[SampleIndex] = SampleAsset->GetStoragedResource();
				}
				if (!NewNode->BindBlendSpace(BlendSpace, SampleAnimations))
				{
					OutError = EString("AnimGraph blend space did not bind: ") + Node->BlendSpaceName;
					return FALSE;
				}
				BlendSpaceAssets.Add(BlendSpaceAsset);
			}

			OutNodePoseIndices[PlanIndex] = PoseIndex;
			Graph.AddNode(NewNode.get());
			TUniquePtr<FAnimNode> BaseNode = static_cast<TUniquePtr<FAnimNode_Graph>&&>(NewNode);
			Nodes.Add(static_cast<TUniquePtr<FAnimNode>&&>(BaseNode));
		}

		// BlendList phase sync needs child-node pointers. Resolve them from the pose slots after
		// every node exists; children outside this runtime (external subgraphs) stay null.
		TMap<INT32, FAnimNode*> PoseToNode;
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			if ((Nodes[NodeIndex]) && (Nodes[NodeIndex]->GetPoseIndex() >= 0))
			{
				PoseToNode.Add(Nodes[NodeIndex]->GetPoseIndex(), Nodes[NodeIndex].get());
			}
		}
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			if (Nodes[NodeIndex])
			{
				Nodes[NodeIndex]->ResolveInputNodes(PoseToNode);
			}
		}

		if ((InPlan.OutputNodePlanIndex < 0) || (InPlan.OutputNodePlanIndex >= OutNodePoseIndices.Num())
			|| (OutNodePoseIndices[InPlan.OutputNodePlanIndex] < 0))
		{
			OutError = EString("AnimGraph output node was not compiled: ") + InPlan.RootGraph->Name;
			return FALSE;
		}
		OutOutputPoseIndex = OutNodePoseIndices[InPlan.OutputNodePlanIndex];
		return TRUE;
	}

	BOOL32 FAnimGraphRuntime::ResolveSubGraph(const EAnimGraph& InCurrentGraph
		, const EString& InAssetName, const EAnimGraph*& OutGraph, EString& OutError)
	{
		OutGraph = nullptr;
		if (const EAnimGraph* LocalGraph = InCurrentGraph.FindSubGraph(InAssetName))
		{
			OutGraph = LocalGraph;
			return TRUE;
		}
		if ((OwnerGraph) && (OwnerGraph != &InCurrentGraph))
		{
			if (const EAnimGraph* LocalGraph = OwnerGraph->FindSubGraph(InAssetName))
			{
				OutGraph = LocalGraph;
				return TRUE;
			}
		}
		if (const EAnimGraph* const* Override = SubGraphOverrides.FindValueAsPtr(InAssetName))
		{
			OutGraph = *Override;
			return TRUE;
		}
		if (InAssetName.Length() > 0u)
		{
			const EAnimGraphAsset* ChildAsset = nullptr;
			if (EAnimGraphManager::GetManagerSingleton()->LoadAnimGraphAsset(
				EBaseSettings::ENGINE_ANIM_GRAPH_PATH, InAssetName, ChildAsset)
				&& ChildAsset && ChildAsset->GetStoragedResource())
			{
				OutGraph = ChildAsset->GetStoragedResource();
				GraphAssets.Add(ChildAsset);
			}
		}
		if (!OutGraph)
		{
			OutError = EString("AnimGraph subgraph asset missing: ") + InAssetName;
			return FALSE;
		}
		return TRUE;
	}

	BOOL32 FAnimGraphRuntime::BuildChildParameterMapFromScope(const EAnimGraph& InParentGraph
		, const EAnimGraphNode& InSubGraphNode, const EAnimGraph& InChildGraph
		, const TMap<EString, EString>& InParentToPlanRoot
		, const TMap<EString, EString>* InParameterNameMap
		, TMap<EString, EString>& OutChildToRoot, EString& OutError) const
	{
		OutChildToRoot.Empty();
		for (INT32 MappingIndex = 0; MappingIndex < InSubGraphNode.SubGraphParameterMap.Num(); MappingIndex++)
		{
			const FAnimGraphSubGraphParameter& Mapping = InSubGraphNode.SubGraphParameterMap[MappingIndex];
			if (InChildGraph.FindParameter(Mapping.ChildName) < 0)
			{
				OutError = EString("SubGraph parameter map names a missing child parameter: ")
					+ InSubGraphNode.Name + EString(".") + Mapping.ChildName;
				return FALSE;
			}
		}

		for (INT32 ParameterIndex = 0; ParameterIndex < InChildGraph.Parameters.Num(); ParameterIndex++)
		{
			const FAnimParameterInit& ChildParameter = InChildGraph.Parameters[ParameterIndex];
			if (ChildParameter.Name.Length() <= 0u)
			{
				continue;
			}
			EString ParentName = ChildParameter.Name;
			for (INT32 MappingIndex = 0; MappingIndex < InSubGraphNode.SubGraphParameterMap.Num(); MappingIndex++)
			{
				const FAnimGraphSubGraphParameter& Mapping = InSubGraphNode.SubGraphParameterMap[MappingIndex];
				if (Mapping.ChildName == ChildParameter.Name)
				{
					ParentName = Mapping.ParentName;
					break;
				}
			}
			const INT32 ParentParameterIndex = InParentGraph.FindParameter(ParentName);
			if (ParentParameterIndex < 0)
			{
				OutError = EString("SubGraph parameter is missing in parent: ")
					+ ChildParameter.Name + EString(" -> ") + ParentName
					+ EString(" (") + InSubGraphNode.Name + EString(")");
				return FALSE;
			}
			if (InParentGraph.Parameters[ParentParameterIndex].Type != ChildParameter.Type)
			{
				OutError = EString("SubGraph parameter type mismatch: ")
					+ ChildParameter.Name + EString(" -> ") + ParentName
					+ EString(" (") + InSubGraphNode.Name + EString(")");
				return FALSE;
			}
			const EString* PlanRootName = InParentToPlanRoot.FindValueAsPtr(ParentName);
			if (!PlanRootName)
			{
				OutError = EString("SubGraph parameter is missing in the plan root: ")
					+ ParentName + EString(" (") + InSubGraphNode.Name + EString(")");
				return FALSE;
			}
			EString RootName = *PlanRootName;
			if (InParameterNameMap)
			{
				if (const EString* OuterName = InParameterNameMap->FindValueAsPtr(RootName))
				{
					RootName = *OuterName;
				}
			}
			OutChildToRoot.Add(ChildParameter.Name, RootName);
		}
		return TRUE;
	}

	BOOL32 FAnimGraphRuntime::ResolveSkeletonResource(const EString& InSkeletonName
		, const ESkeleton*& OutSkeleton, EString& OutError)
	{
		OutSkeleton = nullptr;
		if (InSkeletonName.Length() <= 0u)
		{
			OutError = EString("AnimGraph source skeleton is not named.");
			return FALSE;
		}
		if (const ESkeleton* const* Override = SkeletonOverrides.FindValueAsPtr(InSkeletonName))
		{
			OutSkeleton = *Override;
			return ((OutSkeleton) ? TRUE : FALSE);
		}
		const ESkeletonAsset* SkeletonAsset = nullptr;
		if (!ESkeletonAssetManager::GetManagerSingleton()->LoadSkeletonAsset(
			EBaseSettings::ENGINE_SKELETON_PATH, InSkeletonName, SkeletonAsset, TRUE)
			|| (!SkeletonAsset) || (!SkeletonAsset->GetStoragedResource()))
		{
			OutError = EString("AnimGraph source skeleton missing: ") + InSkeletonName;
			return FALSE;
		}
		SkeletonAssets.Add(SkeletonAsset);
		OutSkeleton = SkeletonAsset->GetStoragedResource();
		return TRUE;
	}

	BOOL32 FAnimGraphRuntime::ResolveRetargetResource(const EString& InAssetName
		, const EAnimRetarget*& OutRetarget, EString& OutError)
	{
		OutRetarget = nullptr;
		if (InAssetName.Length() <= 0u)
		{
			OutError = EString("AnimGraph retarget asset is not named.");
			return FALSE;
		}
		if (const EAnimRetarget* const* Override = RetargetOverrides.FindValueAsPtr(InAssetName))
		{
			OutRetarget = *Override;
			return ((OutRetarget) ? TRUE : FALSE);
		}
		const EAnimRetargetAsset* RetargetAsset = nullptr;
		if (!EAnimRetargetManager::GetManagerSingleton()->LoadRetargetAsset(
			EBaseSettings::ENGINE_RETARGET_PATH, InAssetName, RetargetAsset)
			|| (!RetargetAsset) || (!RetargetAsset->GetStoragedResource()))
		{
			OutError = EString("AnimGraph retarget asset missing: ") + InAssetName;
			return FALSE;
		}
		RetargetAssets.Add(RetargetAsset);
		OutRetarget = RetargetAsset->GetStoragedResource();
		return TRUE;
	}

	void FAnimGraphRuntime::SetAnimationAssetOverride(const EString& InAssetName
		, const ESkeletonAnimation* InAnimation)
	{
		if ((InAssetName.Length() <= 0u) || (!InAnimation))
		{
			return;
		}
		AnimationOverrides.Add(InAssetName, InAnimation);
	}

	void FAnimGraphRuntime::SetStateMachineOverride(const EString& InAssetName, const EAnimStateMachine* InMachine)
	{
		if ((InAssetName.Length() > 0u) && (InMachine))
		{
			StateMachineOverrides.Add(InAssetName, InMachine);
		}
	}

	void FAnimGraphRuntime::SetSubGraphOverride(const EString& InAssetName, const EAnimGraph* InGraph)
	{
		if ((InAssetName.Length() > 0u) && (InGraph))
		{
			SubGraphOverrides.Add(InAssetName, InGraph);
		}
	}

	void FAnimGraphRuntime::SetSkeletonOverride(const EString& InSkeletonName, const ESkeleton* InSkeleton)
	{
		if ((InSkeletonName.Length() > 0u) && (InSkeleton))
		{
			SkeletonOverrides.Add(InSkeletonName, InSkeleton);
		}
	}

	void FAnimGraphRuntime::SetRetargetAssetOverride(const EString& InAssetName
		, const EAnimRetarget* InRetarget)
	{
		if ((InAssetName.Length() > 0u) && (InRetarget))
		{
			RetargetOverrides.Add(InAssetName, InRetarget);
		}
	}

	void FAnimGraphRuntime::SetMotionDatabaseOverride(const EString& InAssetName
		, const EAnimMotionDatabase* InDatabase)
	{
		if ((InAssetName.Length() > 0u) && (InDatabase))
		{
			MotionDatabaseOverrides.Add(InAssetName, InDatabase);
		}
	}

	void FAnimGraphRuntime::ClearOverrides()
	{
		AnimationOverrides.Empty();
		StateMachineOverrides.Empty();
		SubGraphOverrides.Empty();
		SkeletonOverrides.Empty();
		RetargetOverrides.Empty();
		MotionDatabaseOverrides.Empty();
	}

	void FAnimGraphRuntime::Clear()
	{
		Graph.Reset();
		Nodes.Empty();
		OwnedAssetNodes.Empty();
		AnimationAssets.Empty();
		BlendSpaceAssets.Empty();
		GraphAssets.Empty();
		SkeletonAssets.Empty();
		RetargetAssets.Empty();
		MotionDatabaseAssets.Empty();
		FirstMotionMatchingNode = nullptr;
		AnimationAssetLeases.Empty();
		CompiledCurveBindings.Empty();
		PoseCache.Empty();
		GraphAsset = nullptr;
		OwnerGraph = nullptr;
		ExternalContext = nullptr;
		bHasSlotNode = FALSE;
		bHasIKNode = FALSE;
		Skeleton = nullptr;
		Binding = nullptr;
		BoneContainer = nullptr;
		BoneContainerVersion = 0u;
		Parameters = nullptr;
	}

	void FAnimGraphRuntime::SetBoneContainer(const FBoneContainer* InBoneContainer)
	{
		const FBoneContainer* NewContainer = ((InBoneContainer) && (InBoneContainer->IsValid()))
			? InBoneContainer : nullptr;
		const UINT32 NewVersion = (NewContainer ? NewContainer->GetVersion() : 0u);
		if ((BoneContainer == NewContainer) && (BoneContainerVersion == NewVersion))
		{
			return;
		}
		BoneContainer = NewContainer;
		BoneContainerVersion = NewVersion;
		// The cache is dense skeleton-space now, so a container swap does not invalidate it.
		// Clearing here produced a one-frame bind pose whenever the animation LOD changed.
		Graph.SetBoneNum(NewContainer ? NewContainer->GetBoneNum()
			: (Skeleton ? Skeleton->GetBoneCount() : 0));
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			if (Nodes[NodeIndex])
			{
				Nodes[NodeIndex]->SetBoneContainer(NewContainer);
			}
		}
	}

	void FAnimGraphRuntime::SetBoneLODDepth(INT32 InDepth)
	{
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			if (Nodes[NodeIndex])
			{
				Nodes[NodeIndex]->SetBoneLODDepth(InDepth);
			}
		}
	}

	void FAnimGraphRuntime::Update(FLOAT InDeltaSeconds)
	{
		if (!IsBuilt())
		{
			return;
		}
		// A state graph that reaches the same graph again is a runtime reference cycle. The
		// Build stack handles compile recursion; this stack handles the recursive Update that
		// happens after a nested runtime is built.
		for (INT32 StackIndex = 0; StackIndex < GGraphUpdateStack.Num(); StackIndex++)
		{
			if (GGraphUpdateStack[StackIndex] == GraphAsset)
			{
				return;
			}
		}
		if (GGraphUpdateStack.Num() >= GGraphBuildMaxDepth)
		{
			return;
		}
		FGraphUpdateStackScope UpdateScope(GraphAsset);
		FAnimUpdateContext UpdateContext;
		UpdateContext.DeltaSeconds = InDeltaSeconds;
		Graph.Update(UpdateContext);
	}

	const FAnimPose* FAnimGraphRuntime::Evaluate(const FBoneContainer* InBoneContainer)
	{
		if (!IsBuilt())
		{
			return nullptr;
		}
		// Layer/Additive masks and scratch poses are compiled for the container that built the
		// runtime. A caller switching containers must update those before evaluation; this is
		// a no-op when the pointer and version already match.
		SetBoneContainer(InBoneContainer);
		FAnimEvaluateContext EvaluateContext;
		EvaluateContext.Skeleton = Skeleton;
		EvaluateContext.Binding = Binding;
		EvaluateContext.BoneContainer = ((InBoneContainer) && (InBoneContainer->IsValid()))
			? InBoneContainer : nullptr;
		EvaluateContext.PoseCache = &PoseCache;
		TArray<FAnimCurveParameterWrite> ParameterWrites;
		EvaluateContext.ParameterWrites = &ParameterWrites;
		const FAnimPose& Pose = Graph.Evaluate(EvaluateContext);
		if (Parameters)
		{
			for (INT32 WriteIndex = 0; WriteIndex < ParameterWrites.Num(); WriteIndex++)
			{
				const FAnimCurveParameterWrite& Write = ParameterWrites[WriteIndex];
				if ((Write.ParameterIndex >= 0)
					&& (Parameters->GetType(Write.ParameterIndex) == EAnimParameterValueType::Float))
				{
					Parameters->SetFloat(Write.ParameterIndex, Write.Value);
				}
			}
		}
		ApplyCurveParameters(Pose);
		return &Pose;
	}

	void FAnimGraphRuntime::ApplyCurveParameters(const FAnimPose& InPose)
	{
		if (!Parameters)
		{
			return;
		}
		for (INT32 BindingIndex = 0; BindingIndex < CompiledCurveBindings.Num(); BindingIndex++)
		{
			const EAnimGraphCurveBinding& CurveBinding = CompiledCurveBindings[BindingIndex];
			const INT32 BlockParameterIndex = CurveBinding.ParameterIndex;
			if ((BlockParameterIndex < 0) || (CurveBinding.CurveName.Length() <= 0u))
			{
				continue;
			}
			// FLT_MAX marks a missing curve; a graph that names one keeps the previous value
			// until a pose actually carries it (for example before the clip has started).
			const FLOAT CurveValue = EAnimCurveMath::FindValue(InPose.Curves, CurveBinding.CurveName
				, FLT_MAX);
			if (CurveValue != FLT_MAX)
			{
				Parameters->SetFloat(BlockParameterIndex
					, CurveBinding.Offset + (CurveValue * CurveBinding.Scale));
			}
		}
	}

	BOOL32 FAnimGraphRuntime::IsBuilt() const
	{
		return (((GraphAsset != nullptr) && (Skeleton != nullptr) && (Nodes.Num() > 0)) ? TRUE : FALSE);
	}

	BOOL32 FAnimGraphRuntime::UsesSlotNode() const
	{
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			if ((Nodes[NodeIndex]) && (Nodes[NodeIndex]->UsesSlotNode()))
			{
				return TRUE;
			}
		}
		return FALSE;
	}

	BOOL32 FAnimGraphRuntime::UsesIKNode() const
	{
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			if ((Nodes[NodeIndex]) && (Nodes[NodeIndex]->UsesIKNode()))
			{
				return TRUE;
			}
		}
		return FALSE;
	}

	FAnimNode_GraphMotionMatching* FAnimGraphRuntime::GetFirstMotionMatchingNode() const
	{
		return FirstMotionMatchingNode;
	}

	EAnimStateMachineInstance* FAnimGraphRuntime::GetFirstStateMachineInstance() const
	{
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			if (Nodes[NodeIndex])
			{
				if (EAnimStateMachineInstance* Instance = Nodes[NodeIndex]->GetStateMachineInstance())
				{
					return Instance;
				}
			}
		}
		return nullptr;
	}

	BOOL32 FAnimGraphRuntime::IsPlaying() const
	{
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			if ((Nodes[NodeIndex]) && (Nodes[NodeIndex]->IsPlaying()))
			{
				return TRUE;
			}
		}
		return FALSE;
	}

	void FAnimGraphRuntime::GetNotifyPlayerRefs(TArray<FAnimNotifyPlayerRef>& OutPlayers, FLOAT InBaseWeight) const
	{
		// Flat pose-slot weights: no per-query map allocation or hashing.
		const INT32 PoseNum = Graph.GetPoses().Num();
		TArray<FLOAT>& PoseWeights = NotifyPoseWeightsScratch;
		PoseWeights.SetNum(PoseNum);
		for (INT32 PoseIndex = 0; PoseIndex < PoseNum; PoseIndex++)
		{
			PoseWeights[PoseIndex] = 0.0f;
		}
		AddPoseWeight(PoseWeights, Graph.GetOutputPoseIndex(), InBaseWeight);
		for (INT32 NodeIndex = Nodes.Num() - 1; NodeIndex >= 0; NodeIndex--)
		{
			FAnimNode* Node = Nodes[NodeIndex].get();
			if (!Node)
			{
				continue;
			}
			const INT32 NodePoseIndex = Node->GetPoseIndex();
			if ((NodePoseIndex < 0) || (NodePoseIndex >= PoseWeights.Num()))
			{
				continue;
			}
			const FLOAT Weight = PoseWeights[NodePoseIndex];
			if (Weight <= 1.0e-4f)
			{
				continue;
			}
			Node->CollectNotifyPlayers(Weight, OutPlayers);
			Node->DistributeNotifyWeight(Weight, PoseWeights);
			const EAnimGraphNode* Authored = Node->GetAuthoredNode();
			if ((Authored) && (Authored->Type == EAnimGraphNodeType::CachedPoseRestore)
				&& (Authored->CacheName.Length() > 0u))
			{
				// A Restore has no data input, so the Save branch would never receive notify
				// weight. Asset order must evaluate Save before Restore (otherwise the cache
				// misses), and the reverse walk reaches Restore before Save, so seeding the
				// Save inputs here propagates to the cached branch this same pass.
				for (INT32 SaveIndex = 0; SaveIndex < Nodes.Num(); SaveIndex++)
				{
					FAnimNode* SaveNode = Nodes[SaveIndex].get();
					if ((!SaveNode) || (SaveNode == Node))
					{
						continue;
					}
					const EAnimGraphNode* SaveAuthored = SaveNode->GetAuthoredNode();
					if ((!SaveAuthored) || (SaveAuthored->Type != EAnimGraphNodeType::CachedPoseSave)
						|| (SaveAuthored->CacheName != Authored->CacheName))
					{
						continue;
					}
					const TArray<INT32>* SaveInputs = SaveNode->GetInputPoseIndicesPtr();
					if (SaveInputs)
					{
						for (INT32 InputIndex = 0; InputIndex < SaveInputs->Num(); InputIndex++)
						{
							AddPoseWeight(PoseWeights, (*SaveInputs)[InputIndex], Weight);
						}
					}
				}
			}
		}
	}

	void FAnimGraphRuntime::GetNotifyPlayers(TArray<const EAnimationClipPlayer*>& OutPlayers) const
	{
		// Appends: a state machine collects several runtimes (current and outgoing) into one list.
		TArray<FAnimNotifyPlayerRef>& Refs = NotifyPlayerRefsScratch;
		Refs.SetNum(0);
		GetNotifyPlayerRefs(Refs, 1.0f);
		for (INT32 RefIndex = 0; RefIndex < Refs.Num(); RefIndex++)
		{
			if ((Refs[RefIndex].Player) && (Refs[RefIndex].Weight > 1.0e-4f))
			{
				OutPlayers.Add(Refs[RefIndex].Player);
			}
		}
	}

	void FAnimGraphRuntime::Pause()
	{
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			Nodes[NodeIndex]->Pause();
		}
	}

	void FAnimGraphRuntime::Resume()
	{
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			Nodes[NodeIndex]->Resume();
		}
	}

	void FAnimGraphRuntime::Stop()
	{
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			Nodes[NodeIndex]->Stop();
		}
	}

	void FAnimGraphRuntime::SetPlayRate(FLOAT InPlayRate)
	{
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			Nodes[NodeIndex]->SetPlayRate(InPlayRate);
		}
	}

	void FAnimGraphRuntime::SetPositionSeconds(FLOAT InPositionSeconds)
	{
		for (INT32 NodeIndex = 0; NodeIndex < Nodes.Num(); NodeIndex++)
		{
			Nodes[NodeIndex]->SetPositionSeconds(InPositionSeconds);
		}
	}

}
