#include <Editor/AnimationEditorCore/MotionDatabase/MotionDatabaseDocument.h>

#if ENGINE_EDITOR_ONLY

#include <Animation/MotionMatching/MotionDatabase.h>
#include <Animation/MotionMatching/MotionDatabaseBake.h>
#include <MotionDatabaseAsset/MotionDatabaseAsset.h>
#include <Asset/AssetSourceRegistry.h>
#include <IO/FileHelper.h>
#include <Development/EditorLogManager.h>
#include <RapidJson/Headers/JsonObject.h>

namespace PigeonEngine
{

	namespace
	{
		struct FMotionDatabaseJsonArrayOwner
		{
			explicit FMotionDatabaseJsonArrayOwner(TArray<CJsonObject*>& InObjects) : Objects(InObjects) {}
			~FMotionDatabaseJsonArrayOwner()
			{
				for (INT32 Index = 0; Index < Objects.Num(); Index++)
				{
					delete Objects[Index];
				}
			}
			TArray<CJsonObject*>& Objects;
		};
	}

	FMotionDatabaseDocument::~FMotionDatabaseDocument()
	{
		delete m_DraftDatabase;
		m_DraftDatabase = nullptr;
		for (INT32 Index = 0; Index < m_RetiredDraftDatabases.Num(); Index++)
		{
			delete m_RetiredDraftDatabases[Index];
		}
		m_RetiredDraftDatabases.Empty();
	}

	BOOL32 FMotionDatabaseDocument::Initialize(const EString& InAssetPath, const EString& InAssetName
		, const EMotionDatabaseAsset* InAsset, EString& OutError)
	{
		OutError = EString();
		if ((!InAsset) || (!InAsset->GetStoragedResource()))
		{
			OutError = EString("Motion database asset has no resource.");
			return FALSE;
		}
		m_Asset = InAsset;
		Kind = EAnimationDocumentKind::MOTION_DATABASE;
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
		if (InAsset->GetStoragedResource())
		{
			m_DraftBakedPayload = InAsset->GetStoragedResource()->BakedPayloadBytes;
		}
		Selection.Clear();
		return TRUE;
	}

	void FMotionDatabaseDocument::BeginFrame()
	{
		for (INT32 Index = 0; Index < m_RetiredDraftDatabases.Num(); Index++)
		{
			delete m_RetiredDraftDatabases[Index];
		}
		m_RetiredDraftDatabases.Empty();
	}

	EAnimMotionDatabase* FMotionDatabaseDocument::GetDraftDatabase()const
	{
		return m_DraftDatabase;
	}

	UINT64 FMotionDatabaseDocument::GetDraftRevision()const
	{
		return m_DraftRevision;
	}

	EString FMotionDatabaseDocument::BuildSerializedJson()const
	{
		return DraftJson;
	}

	BOOL32 FMotionDatabaseDocument::CommitSourceText(const EString& InJsonText, EString& OutError)
	{
		return CommitDraftJson(InJsonText, OutError);
	}

	BOOL32 FMotionDatabaseDocument::SetStringField(const EString& InField, const EString& InValue
		, EString& OutError)
	{
		return MutateJson([&InField, &InValue](CJsonObject& InRoot) -> void
		{
			InRoot.SetStringField(InField, InValue);
		}, OutError);
	}

	BOOL32 FMotionDatabaseDocument::SetFloatField(const EString& InField, FLOAT InValue
		, EString& OutError)
	{
		return MutateJson([&InField, InValue](CJsonObject& InRoot) -> void
		{
			InRoot.SetFloatField(InField, InValue);
		}, OutError);
	}

	BOOL32 FMotionDatabaseDocument::SetBoolField(const EString& InField, BOOL32 bInValue
		, EString& OutError)
	{
		return MutateJson([&InField, bInValue](CJsonObject& InRoot) -> void
		{
			InRoot.SetBoolField(InField, (bInValue != FALSE));
		}, OutError);
	}

	BOOL32 FMotionDatabaseDocument::SetVector3Field(const EString& InField, const Vector3& InValue
		, EString& OutError)
	{
		TArray<FLOAT> Values;
		Values.Add(InValue.x);
		Values.Add(InValue.y);
		Values.Add(InValue.z);
		return MutateJson([&InField, &Values](CJsonObject& InRoot) -> void
		{
			InRoot.SetFloatArrayField(InField, Values);
		}, OutError);
	}

	BOOL32 FMotionDatabaseDocument::SetStringArrayField(const EString& InField
		, const TArray<EString>& InValues, EString& OutError)
	{
		return MutateJson([&InField, &InValues](CJsonObject& InRoot) -> void
		{
			InRoot.SetStringArrayField(InField, InValues);
		}, OutError);
	}

	BOOL32 FMotionDatabaseDocument::SetFloatArrayField(const EString& InField
		, const TArray<FLOAT>& InValues, EString& OutError)
	{
		return MutateJson([&InField, &InValues](CJsonObject& InRoot) -> void
		{
			InRoot.SetFloatArrayField(InField, InValues);
		}, OutError);
	}

	BOOL32 FMotionDatabaseDocument::SetWeightField(const EString& InField, FLOAT InValue
		, EString& OutError)
	{
		return MutateJson([&InField, InValue](CJsonObject& InRoot) -> void
		{
			CJsonObject Weights;
			InRoot.GetObjectField(PE_TEXT("Weights"), Weights);
			Weights.SetFloatField(InField, InValue);
			InRoot.SetObjectField(PE_TEXT("Weights"), &Weights);
		}, OutError);
	}

	BOOL32 FMotionDatabaseDocument::AddClip(const EString& InAnimationAssetName
		, const EString& InClipName, EString& OutError)
	{
		return MutateClipArray([&InAnimationAssetName, &InClipName](TArray<CJsonObject*>& InClips) -> void
		{
			CJsonObject* NewClip = new CJsonObject();
			NewClip->SetStringField(PE_TEXT("Animation"), InAnimationAssetName);
			NewClip->SetStringField(PE_TEXT("Clip"), InClipName);
			InClips.Add(NewClip);
		}, OutError);
	}

	BOOL32 FMotionDatabaseDocument::UpdateClip(INT32 InClipIndex, const EString& InAnimationAssetName
		, const EString& InClipName, EString& OutError)
	{
		if ((!m_DraftDatabase) || (InClipIndex < 0)
			|| (InClipIndex >= m_DraftDatabase->Clips.Num()))
		{
			OutError = EString("Motion database clip index is out of range.");
			return FALSE;
		}
		return MutateClipArray([InClipIndex, &InAnimationAssetName, &InClipName](TArray<CJsonObject*>& InClips) -> void
		{
			if ((InClipIndex < InClips.Num()) && (InClips[InClipIndex]))
			{
				InClips[InClipIndex]->SetStringField(PE_TEXT("Animation"), InAnimationAssetName);
				InClips[InClipIndex]->SetStringField(PE_TEXT("Clip"), InClipName);
			}
		}, OutError);
	}

	BOOL32 FMotionDatabaseDocument::SetClipLoop(INT32 InClipIndex, BOOL32 InIsLoop, EString& OutError)
	{
		if ((!m_DraftDatabase) || (InClipIndex < 0)
			|| (InClipIndex >= m_DraftDatabase->Clips.Num()))
		{
			OutError = EString("Motion database clip index is out of range.");
			return FALSE;
		}
		return MutateClipArray([InClipIndex, InIsLoop](TArray<CJsonObject*>& InClips) -> void
		{
			if ((InClipIndex < InClips.Num()) && (InClips[InClipIndex]))
			{
				InClips[InClipIndex]->SetBoolField(PE_TEXT("Loop"), InIsLoop);
			}
		}, OutError);
	}

	BOOL32 FMotionDatabaseDocument::SetClipRole(INT32 InClipIndex, EMotionDatabaseClipRole InRole
		, EString& OutError)
	{
		if ((!m_DraftDatabase) || (InClipIndex < 0)
			|| (InClipIndex >= m_DraftDatabase->Clips.Num()))
		{
			OutError = EString("Motion database clip index is out of range.");
			return FALSE;
		}
		return MutateClipArray([InClipIndex, InRole](TArray<CJsonObject*>& InClips) -> void
		{
			if ((InClipIndex < InClips.Num()) && (InClips[InClipIndex]))
			{
				InClips[InClipIndex]->SetStringField(PE_TEXT("Role"), EString(GetMotionDatabaseClipRoleName(InRole)));
			}
		}, OutError);
	}

	BOOL32 FMotionDatabaseDocument::SetClipStance(INT32 InClipIndex, EMotionDatabaseStance InStance
		, EString& OutError)
	{
		if ((!m_DraftDatabase) || (InClipIndex < 0)
			|| (InClipIndex >= m_DraftDatabase->Clips.Num()))
		{
			OutError = EString("Motion database clip index is out of range.");
			return FALSE;
		}
		return MutateClipArray([InClipIndex, InStance](TArray<CJsonObject*>& InClips) -> void
		{
			if ((InClipIndex < InClips.Num()) && (InClips[InClipIndex]))
			{
				if (InStance == EMotionDatabaseStance::Any)
				{
					InClips[InClipIndex]->RemoveField(PE_TEXT("Stance"));
				}
				else
				{
					InClips[InClipIndex]->SetStringField(PE_TEXT("Stance")
						, EString(GetMotionDatabaseStanceName(InStance)));
				}
			}
		}, OutError);
	}

	BOOL32 FMotionDatabaseDocument::DeleteClip(INT32 InClipIndex, EString& OutError)
	{
		if ((!m_DraftDatabase) || (m_DraftDatabase->Clips.Num() <= 1))
		{
			OutError = EString("A motion database must keep at least one clip.");
			return FALSE;
		}
		if ((InClipIndex < 0) || (InClipIndex >= m_DraftDatabase->Clips.Num()))
		{
			OutError = EString("Motion database clip index is out of range.");
			return FALSE;
		}
		return MutateClipArray([InClipIndex](TArray<CJsonObject*>& InClips) -> void
		{
			if ((InClipIndex >= 0) && (InClipIndex < InClips.Num()))
			{
				delete InClips[InClipIndex];
				InClips.RemoveAt(InClipIndex);
			}
		}, OutError);
	}

	BOOL32 FMotionDatabaseDocument::MoveClip(INT32 InClipIndex, INT32 InDelta, EString& OutError)
	{
		if ((!m_DraftDatabase) || (InClipIndex < 0) || (InClipIndex >= m_DraftDatabase->Clips.Num()))
		{
			OutError = EString("Motion database clip index is out of range.");
			return FALSE;
		}
		const INT32 TargetIndex = InClipIndex + InDelta;
		if ((TargetIndex < 0) || (TargetIndex >= m_DraftDatabase->Clips.Num()))
		{
			return TRUE;
		}
		return MutateClipArray([InClipIndex, TargetIndex](TArray<CJsonObject*>& InClips) -> void
		{
			if ((InClipIndex >= 0) && (InClipIndex < InClips.Num())
				&& (TargetIndex >= 0) && (TargetIndex < InClips.Num()))
			{
				CJsonObject* Temp = InClips[InClipIndex];
				InClips[InClipIndex] = InClips[TargetIndex];
				InClips[TargetIndex] = Temp;
			}
		}, OutError);
	}

	BOOL32 FMotionDatabaseDocument::SetBakedPayload(const TArray<UINT8>& InBytes, EString& OutError)
	{
		OutError = EString();
		if (InBytes.Num() <= 0)
		{
			m_DraftBakedPayload.Empty();
			return TRUE;
		}
		m_DraftBakedPayload = InBytes;
		return TRUE;
	}

	void FMotionDatabaseDocument::ClearBakedPayload()
	{
		m_DraftBakedPayload.Empty();
	}

	BOOL32 FMotionDatabaseDocument::HasBakedPayload() const
	{
		return ((m_DraftBakedPayload.Num() > 0) ? TRUE : FALSE);
	}

	const TArray<UINT8>& FMotionDatabaseDocument::GetDraftBakedPayload() const
	{
		return m_DraftBakedPayload;
	}

	BOOL32 FMotionDatabaseDocument::AcquireBakedData(const ESkeleton& InSkeleton
		, const TArray<const ESkeletonAnimation*>& InAnimations
		, TSharedPtr<const FMotionDatabaseBakedData>& OutData
		, BOOL32& bOutBakedNow, FLOAT& OutBakeMilliseconds, EString& OutError)
	{
		OutData.reset();
		bOutBakedNow = FALSE;
		OutBakeMilliseconds = 0.0f;
		OutError = EString();
		m_LastBakeStatusText = EString();
		if (!m_DraftDatabase)
		{
			OutError = EString("Recipe is invalid.");
			return FALSE;
		}
		if ((m_Asset) && (m_Asset->GetStoragedResource()) && (DraftJson == AppliedJson))
		{
			EString SharedError;
			if (m_Asset->AcquireBakedData(InSkeleton, InAnimations, OutData, bOutBakedNow
				, OutBakeMilliseconds, SharedError))
			{
				const CHAR* StatusName = "None";
				switch (m_Asset->GetLastPayloadStatus())
				{
				case EMotionDatabaseBakedPayloadStatus::Valid:
					StatusName = "valid payload";
					break;
				case EMotionDatabaseBakedPayloadStatus::Stale:
					StatusName = "stale payload";
					break;
				case EMotionDatabaseBakedPayloadStatus::Invalid:
					StatusName = "invalid payload";
					break;
				case EMotionDatabaseBakedPayloadStatus::Rebuilt:
					StatusName = "payload rebuilt";
					break;
				default:
					break;
				}
				m_LastBakeStatusText = EString(StatusName);
				if (m_Asset->GetLastPayloadError().Length() > 0u)
				{
					m_LastBakeStatusText += EString(": ") + m_Asset->GetLastPayloadError();
				}
				return TRUE;
			}
			PE_LOG_WARN(EString("Motion database shared bake failed, using draft bake: ") + SharedError);
		}
		TSharedPtr<FMotionDatabaseBakedData> LocalData = EMemory::MakeShared<FMotionDatabaseBakedData>();
		if (!LocalData)
		{
			OutError = EString("Could not allocate Motion database baked data.");
			return FALSE;
		}
		if (!FAnimMotionDatabaseBaker::Bake(*m_DraftDatabase, InSkeleton, InAnimations, *LocalData, OutError))
		{
			return FALSE;
		}
		OutData = LocalData;
		bOutBakedNow = TRUE;
		OutBakeMilliseconds = LocalData->BakeMilliseconds;
		m_LastBakeStatusText = EString((m_Asset) ? "draft bake (asset not updated)"
			: "draft bake (asset not published)");
		return TRUE;
	}

	const EString& FMotionDatabaseDocument::GetLastBakeStatusText() const
	{
		return m_LastBakeStatusText;
	}

	BOOL32 FMotionDatabaseDocument::SaveRecipeSource(EString& OutError)
	{
		OutError = EString();
		FAssetImportSource Source;
		if (!EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::MOTION_DATABASE, AssetName, Source))
		{
			OutError = EString("Motion database is not registered in AssetSources: ") + AssetName;
			return FALSE;
		}
		const EString SourcePath = Source.ImportPath + Source.ImportName
			+ EString(PE_TEXT(".")) + Source.ImportFileType;
		if (!EFileHelper::SaveStringToFile(SourcePath, DraftJson))
		{
			OutError = EString("Failed to write recipe source: ") + SourcePath;
			return FALSE;
		}
		return TRUE;
	}

	BOOL32 FMotionDatabaseDocument::Apply(EString& OutError)
	{
		OutError = EString();
		const EMotionDatabaseAsset* NewAsset = nullptr;
		if (!EMotionDatabaseManager::GetManagerSingleton()->ApplyMotionDatabaseAsset(
			m_Asset, DraftJson, NewAsset, OutError
			, ((m_DraftBakedPayload.Num() > 0) ? &m_DraftBakedPayload : nullptr)))
		{
			LastError = OutError;
			return FALSE;
		}
		m_Asset = NewAsset;
		PublishedAsset = NewAsset;
		AppliedJson = DraftJson;
		return TRUE;
	}

	BOOL32 FMotionDatabaseDocument::Save(EString& OutError)
	{
		OutError = EString();
		const EMotionDatabaseAsset* NewAsset = nullptr;
		if (!EMotionDatabaseManager::GetManagerSingleton()->SaveMotionDatabaseAssetCopyOnWrite(
			m_Asset, DraftJson, NewAsset, OutError
			, ((m_DraftBakedPayload.Num() > 0) ? &m_DraftBakedPayload : nullptr)))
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

	BOOL32 FMotionDatabaseDocument::Reload(EString& OutError)
	{
		DraftJson = BaselineJson;
		if (!CommitDraftJson(DraftJson, OutError))
		{
			return FALSE;
		}
		if ((m_Asset) && (m_Asset->GetStoragedResource()))
		{
			m_DraftBakedPayload = m_Asset->GetStoragedResource()->BakedPayloadBytes;
		}
		return TRUE;
	}

	BOOL32 FMotionDatabaseDocument::Discard(EString& OutError)
	{
		DraftJson = AppliedJson;
		if (!CommitDraftJson(DraftJson, OutError))
		{
			return FALSE;
		}
		if ((m_Asset) && (m_Asset->GetStoragedResource()))
		{
			m_DraftBakedPayload = m_Asset->GetStoragedResource()->BakedPayloadBytes;
		}
		return TRUE;
	}

	void FMotionDatabaseDocument::RefreshDerived()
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

	BOOL32 FMotionDatabaseDocument::CommitDraftJson(const EString& InJsonText, EString& OutError)
	{
		OutError = EString();
		EAnimMotionDatabase* NewDatabase = EMotionDatabaseManager::GetManagerSingleton()
			->BuildTransientMotionDatabaseResource(InJsonText, OutError);
		if (!NewDatabase)
		{
			LastError = OutError;
			return FALSE;
		}
		ReleaseDraftDatabase();
		m_DraftDatabase = NewDatabase;
		DraftJson = InJsonText;
		m_DraftBakedPayload.Empty();
		m_DraftRevision += 1u;
		LastError = EString();
		RebuildDiagnostics();
		return TRUE;
	}

	BOOL32 FMotionDatabaseDocument::MutateJson(const TFunction<void(CJsonObject&)>& InMutator
		, EString& OutError)
	{
		CJsonObject Root(DraftJson);
		if (!Root.IsValid())
		{
			OutError = EString("Motion database JSON cannot be parsed.");
			LastError = OutError;
			return FALSE;
		}
		InMutator(Root);
		return CommitDraftJson(Root.ToString(), OutError);
	}

	BOOL32 FMotionDatabaseDocument::MutateClipArray(
		const TFunction<void(TArray<CJsonObject*>&)>& InMutator, EString& OutError)
	{
		CJsonObject Root(DraftJson);
		if (!Root.IsValid())
		{
			OutError = EString("Motion database JSON cannot be parsed.");
			return FALSE;
		}
		TArray<CJsonObject*> Clips;
		if (!Root.GetObjectArrayField(PE_TEXT("Clips"), Clips))
		{
			OutError = EString("Motion database JSON has no Clips array.");
			return FALSE;
		}
		FMotionDatabaseJsonArrayOwner Owner(Clips);
		InMutator(Clips);
		Root.SetObjectArrayField(PE_TEXT("Clips"), Clips);
		return CommitDraftJson(Root.ToString(), OutError);
	}

	void FMotionDatabaseDocument::ReleaseDraftDatabase()
	{
		if (m_DraftDatabase)
		{
			// Preview/bake panels may still hold this frame's pointer; BeginFrame releases it.
			m_RetiredDraftDatabases.Add(m_DraftDatabase);
			m_DraftDatabase = nullptr;
		}
	}

	void FMotionDatabaseDocument::RebuildDiagnostics()
	{
		Diagnostics.Clear();
		if (!m_DraftDatabase)
		{
			Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_ERROR
				, ((LastError.Length() > 0u) ? LastError : EString("Motion database draft is not parsed."))
				, EString(), -1, -1, EString(), EEditorSelectionType::MACHINE);
			return;
		}
		TArray<FMotionDatabaseValidationIssue> Issues;
		m_DraftDatabase->CollectValidationIssues(Issues);
		for (INT32 IssueIndex = 0; IssueIndex < Issues.Num(); IssueIndex++)
		{
			const FMotionDatabaseValidationIssue& Issue = Issues[IssueIndex];
			Diagnostics.Add((Issue.bFatal != FALSE)
				? EEditorDiagnosticSeverity::DIAGNOSTIC_ERROR
				: EEditorDiagnosticSeverity::DIAGNOSTIC_WARNING
				, Issue.Message, Issue.Field, -1, -1, EString(), EEditorSelectionType::MACHINE);
		}
	}

}

#endif
