#include <Editor/AnimationEditorCore/Retarget/RetargetDocument.h>

#if ENGINE_EDITOR_ONLY

#include <Animation/Retarget/AnimRetarget.h>
#include <AnimRetargetAsset/AnimRetargetAsset.h>
#include <SkeletonAsset/SkeletonAsset.h>
#include <RapidJson/Headers/JsonObject.h>

namespace PigeonEngine
{

	namespace
	{
		struct FRetargetJsonArrayOwner
		{
			explicit FRetargetJsonArrayOwner(TArray<CJsonObject*>& InObjects) : Objects(InObjects) {}
			~FRetargetJsonArrayOwner()
			{
				for (INT32 Index = 0; Index < Objects.Num(); Index++)
				{
					delete Objects[Index];
				}
			}
			TArray<CJsonObject*>& Objects;
		};

		void WritePose(CJsonObject& InRoot, const CHAR* InField, const FAnimRetargetPose& InPose)
		{
			CJsonObject PoseObject;
			PoseObject.SetStringField(PE_TEXT("Skeleton"), InPose.SkeletonName);
			TArray<CJsonObject*> BoneObjects;
			FRetargetJsonArrayOwner Owner(BoneObjects);
			for (INT32 BoneIndex = 0; BoneIndex < InPose.Bones.Num(); BoneIndex++)
			{
				const FAnimRetargetPoseBone& Bone = InPose.Bones[BoneIndex];
				CJsonObject* BoneObject = new CJsonObject();
				BoneObject->SetStringField(PE_TEXT("Bone"), Bone.BoneName);
				TArray<FLOAT> Position;
				Position.Add(Bone.Transform.Position.x);
				Position.Add(Bone.Transform.Position.y);
				Position.Add(Bone.Transform.Position.z);
				BoneObject->SetFloatArrayField(PE_TEXT("Position"), Position);
				TArray<FLOAT> Rotation;
				Rotation.Add(Bone.Transform.Rotation.x);
				Rotation.Add(Bone.Transform.Rotation.y);
				Rotation.Add(Bone.Transform.Rotation.z);
				Rotation.Add(Bone.Transform.Rotation.w);
				BoneObject->SetFloatArrayField(PE_TEXT("Rotation"), Rotation);
				TArray<FLOAT> Scaling;
				Scaling.Add(Bone.Transform.Scaling.x);
				Scaling.Add(Bone.Transform.Scaling.y);
				Scaling.Add(Bone.Transform.Scaling.z);
				BoneObject->SetFloatArrayField(PE_TEXT("Scaling"), Scaling);
				BoneObjects.Add(BoneObject);
			}
			PoseObject.SetObjectArrayField(PE_TEXT("Bones"), BoneObjects);
			InRoot.SetObjectField(InField, &PoseObject);
		}
	}

	FRetargetDocument::~FRetargetDocument()
	{
		delete m_DraftRetarget;
		m_DraftRetarget = nullptr;
		for (INT32 Index = 0; Index < m_RetiredDraftRetargets.Num(); Index++)
		{
			delete m_RetiredDraftRetargets[Index];
		}
		m_RetiredDraftRetargets.Empty();
	}

	BOOL32 FRetargetDocument::Initialize(const EString& InAssetPath, const EString& InAssetName
		, const EAnimRetargetAsset* InAsset, EString& OutError)
	{
		OutError = EString();
		if ((!InAsset) || (!InAsset->GetStoragedResource()))
		{
			OutError = EString("Retarget asset has no resource.");
			return FALSE;
		}
		m_Asset = InAsset;
		Kind = EAnimationDocumentKind::RETARGET;
		AssetPath = InAssetPath;
		AssetDirectory = InAsset->GetAssetPath();
		AssetName = InAssetName;
		DisplayName = InAssetName;
		PublishedAsset = InAsset;
		DraftJson = InAsset->GetStoragedResource()->SourceJson;
		BaselineJson = DraftJson;
		AppliedJson = DraftJson;
		if (!CommitDraftJson(DraftJson, OutError))
		{
			return FALSE;
		}
		Selection.Clear();
		return TRUE;
	}

	void FRetargetDocument::BeginFrame()
	{
		for (INT32 Index = 0; Index < m_RetiredDraftRetargets.Num(); Index++)
		{
			delete m_RetiredDraftRetargets[Index];
		}
		m_RetiredDraftRetargets.Empty();
	}

	EAnimRetarget* FRetargetDocument::GetDraftRetarget()const
	{
		return m_DraftRetarget;
	}

	UINT64 FRetargetDocument::GetDraftRevision()const
	{
		return m_DraftRevision;
	}

	EString FRetargetDocument::BuildSerializedJson()const
	{
		return DraftJson;
	}

	BOOL32 FRetargetDocument::SetSourceSkeleton(const EString& InSkeletonName, EString& OutError)
	{
		return MutateJson([&InSkeletonName](CJsonObject& InRoot) -> void
		{
			InRoot.SetStringField(PE_TEXT("SourceSkeleton"), InSkeletonName);
		}, OutError);
	}

	BOOL32 FRetargetDocument::SetTargetSkeleton(const EString& InSkeletonName, EString& OutError)
	{
		return MutateJson([&InSkeletonName](CJsonObject& InRoot) -> void
		{
			InRoot.SetStringField(PE_TEXT("TargetSkeleton"), InSkeletonName);
		}, OutError);
	}

	BOOL32 FRetargetDocument::SetRootMotion(BOOL32 InIsEnabled, FLOAT InScale, EString& OutError)
	{
		return MutateJson([InIsEnabled, InScale](CJsonObject& InRoot) -> void
		{
			InRoot.SetBoolField(PE_TEXT("RetargetRootMotion"), (InIsEnabled != FALSE));
			InRoot.SetFloatField(PE_TEXT("RootMotionScale"), InScale);
		}, OutError);
	}

	BOOL32 FRetargetDocument::SetAdditiveSettings(BOOL32 InIsEnabled, BOOL32 InIsSyncReferenceTime
		, const EString& InSourceReferenceClip, const EString& InTargetReferenceAnimation
		, const EString& InTargetReferenceClip, EString& OutError)
	{
		return MutateJson([InIsEnabled, InIsSyncReferenceTime, &InSourceReferenceClip
			, &InTargetReferenceAnimation, &InTargetReferenceClip](CJsonObject& InRoot) -> void
		{
			InRoot.SetBoolField(PE_TEXT("Additive"), (InIsEnabled != FALSE));
			InRoot.SetBoolField(PE_TEXT("SyncReferenceTime"), (InIsSyncReferenceTime != FALSE));
			InRoot.SetStringField(PE_TEXT("SourceReferenceClip"), InSourceReferenceClip);
			InRoot.SetStringField(PE_TEXT("TargetReferenceAnimation"), InTargetReferenceAnimation);
			InRoot.SetStringField(PE_TEXT("TargetReferenceClip"), InTargetReferenceClip);
		}, OutError);
	}

	BOOL32 FRetargetDocument::SetBoneMap(const TArray<FAnimRetargetBoneMapEntry>& InBoneMap
		, EString& OutError)
	{
		return MutateJson([&InBoneMap](CJsonObject& InRoot) -> void
		{
			TArray<CJsonObject*> MapObjects;
			FRetargetJsonArrayOwner Owner(MapObjects);
			for (INT32 MapIndex = 0; MapIndex < InBoneMap.Num(); MapIndex++)
			{
				CJsonObject* MapObject = new CJsonObject();
				MapObject->SetStringField(PE_TEXT("Source"), InBoneMap[MapIndex].SourceBoneName);
				MapObject->SetStringField(PE_TEXT("Target"), InBoneMap[MapIndex].TargetBoneName);
				MapObjects.Add(MapObject);
			}
			InRoot.SetObjectArrayField(PE_TEXT("BoneMap"), MapObjects);
		}, OutError);
	}

	BOOL32 FRetargetDocument::AutoMapBones(const ESkeleton& InSourceSkeleton
		, const ESkeleton& InTargetSkeleton, EString& OutError)
	{
		if (!m_DraftRetarget)
		{
			OutError = EString("Retarget draft is not parsed.");
			return FALSE;
		}
		TArray<FAnimRetargetBoneMapEntry> BoneMap;
		if (!FAnimRetargeter::BuildAutoBoneMap(InSourceSkeleton, InTargetSkeleton
			, m_DraftRetarget->SourceProfile, m_DraftRetarget->TargetProfile, BoneMap, OutError))
		{
			return FALSE;
		}
		return SetBoneMap(BoneMap, OutError);
	}

	BOOL32 FRetargetDocument::SetSourceRetargetPose(const FAnimRetargetPose& InPose, EString& OutError)
	{
		return MutateJson([&InPose](CJsonObject& InRoot) -> void
		{
			WritePose(InRoot, PE_TEXT("SourceRetargetPose"), InPose);
		}, OutError);
	}

	BOOL32 FRetargetDocument::SetTargetRetargetPose(const FAnimRetargetPose& InPose, EString& OutError)
	{
		return MutateJson([&InPose](CJsonObject& InRoot) -> void
		{
			WritePose(InRoot, PE_TEXT("TargetRetargetPose"), InPose);
		}, OutError);
	}

	BOOL32 FRetargetDocument::CommitJson(const EString& InJsonText, EString& OutError)
	{
		return CommitDraftJson(InJsonText, OutError);
	}

	BOOL32 FRetargetDocument::Apply(EString& OutError)
	{
		OutError = EString();
		const EAnimRetargetAsset* NewAsset = nullptr;
		if (!EAnimRetargetManager::GetManagerSingleton()->ApplyRetargetAsset(
			m_Asset, DraftJson, NewAsset, OutError))
		{
			LastError = OutError;
			return FALSE;
		}
		m_Asset = NewAsset;
		PublishedAsset = NewAsset;
		AppliedJson = DraftJson;
		return TRUE;
	}

	BOOL32 FRetargetDocument::Save(EString& OutError)
	{
		OutError = EString();
		const EAnimRetargetAsset* NewAsset = nullptr;
		if (!EAnimRetargetManager::GetManagerSingleton()->SaveRetargetAssetCopyOnWrite(
			m_Asset, DraftJson, NewAsset, OutError))
		{
			LastError = OutError;
			return FALSE;
		}
		m_Asset = NewAsset;
		PublishedAsset = NewAsset;
		AppliedJson = DraftJson;
		BaselineJson = DraftJson;
		return TRUE;
	}

	BOOL32 FRetargetDocument::Reload(EString& OutError)
	{
		DraftJson = BaselineJson;
		return CommitDraftJson(DraftJson, OutError);
	}

	BOOL32 FRetargetDocument::Discard(EString& OutError)
	{
		DraftJson = AppliedJson;
		return CommitDraftJson(DraftJson, OutError);
	}

	void FRetargetDocument::RefreshDerived()
	{
		EString Error;
		if (!CommitDraftJson(DraftJson, Error))
		{
			LastError = Error;
			Diagnostics.Clear();
			Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_ERROR, Error
				, EString(), -1, -1, EString(), EEditorSelectionType::MACHINE);
		}
	}

	BOOL32 FRetargetDocument::CommitDraftJson(const EString& InJsonText, EString& OutError)
	{
		OutError = EString();
		EAnimRetarget* NewRetarget = EAnimRetargetManager::GetManagerSingleton()->BuildTransientRetarget(
			InJsonText, OutError);
		if (!NewRetarget)
		{
			LastError = OutError;
			return FALSE;
		}
		ReleaseDraftRetarget();
		m_DraftRetarget = NewRetarget;
		DraftJson = InJsonText;
		m_DraftRevision += 1u;
		RebuildDiagnostics();
		return TRUE;
	}

	BOOL32 FRetargetDocument::MutateJson(const TFunction<void(CJsonObject&)>& InMutator, EString& OutError)
	{
		CJsonObject Root(DraftJson);
		if (!Root.IsValid())
		{
			OutError = EString("Retarget JSON cannot be parsed.");
			LastError = OutError;
			return FALSE;
		}
		InMutator(Root);
		return CommitDraftJson(Root.ToString(), OutError);
	}

	void FRetargetDocument::ReleaseDraftRetarget()
	{
		if (m_DraftRetarget)
		{
			m_RetiredDraftRetargets.Add(m_DraftRetarget);
			m_DraftRetarget = nullptr;
		}
	}

	void FRetargetDocument::RebuildDiagnostics()
	{
		Diagnostics.Clear();
		if (!m_DraftRetarget)
		{
			Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_ERROR
				, ((LastError.Length() > 0u) ? LastError : EString("Retarget draft is not parsed."))
				, EString(), -1, -1, EString(), EEditorSelectionType::MACHINE);
			return;
		}
		if (!m_DraftRetarget->IsValid())
		{
			Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_ERROR
				, EString("Retarget skeleton names, bone map or root motion scale are invalid.")
				, EString(), -1, -1, EString(), EEditorSelectionType::MACHINE);
			return;
		}
		if (m_DraftRetarget->BoneMap.Num() <= 0)
		{
			Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_WARNING
				, EString("Bone map is empty; load both skeletons and use Auto Map.")
				, EString(), -1, -1, EString(), EEditorSelectionType::MACHINE);
		}
		else
		{
			Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_INFO
				, EString("Retarget validates: ") + ToString(m_DraftRetarget->BoneMap.Num())
					+ EString(" mapped bones, ") + ToString(m_DraftRetarget->SourceRetargetPose.Bones.Num())
					+ EString(" source pose overrides, ") + ToString(m_DraftRetarget->TargetRetargetPose.Bones.Num())
					+ EString(" target pose overrides.")
				, EString(), -1, -1, EString(), EEditorSelectionType::MACHINE);
		}
		if (m_DraftRetarget->RootMotionScale < 0.0f)
		{
			Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_ERROR
				, EString("Root motion scale must be zero (auto) or positive.")
				, EString(), -1, -1, EString(), EEditorSelectionType::MACHINE);
		}
		if (m_DraftRetarget->bAdditive != FALSE)
		{
			if (m_DraftRetarget->HasCompleteAdditiveSettings() == FALSE)
			{
				Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_WARNING
					, EString("Additive mode needs a source reference clip, target reference animation and target reference clip.")
					, EString(), -1, -1, EString(), EEditorSelectionType::MACHINE);
			}
			else if (m_DraftRetarget->bSyncReferenceTime != FALSE)
			{
				Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_INFO
					, EString("Additive reference clip is time-varying (Sync Reference Time); enable Sync Reference on the consuming Additive node.")
					, EString(), -1, -1, EString(), EEditorSelectionType::MACHINE);
			}
			else
			{
				Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_INFO
					, EString("Additive reference pose is sampled at time 0; bake the asset and use an Additive node with the copied base clip.")
					, EString(), -1, -1, EString(), EEditorSelectionType::MACHINE);
			}
		}
	}

}

#endif
