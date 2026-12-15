#include <Editor/AnimationEditorCore/BlendSpace/BlendSpaceDocument.h>

#if ENGINE_EDITOR_ONLY

#include <Animation/BlendSpace/AnimationBlendSpace.h>
#include <AnimationBlendSpaceAsset/AnimationBlendSpaceAsset.h>
#include <RapidJson/Headers/JsonObject.h>

namespace PigeonEngine
{

	namespace
	{
		struct FBlendSpaceJsonArrayOwner
		{
			explicit FBlendSpaceJsonArrayOwner(TArray<CJsonObject*>& InObjects) : Objects(InObjects) {}
			~FBlendSpaceJsonArrayOwner()
			{
				for (INT32 Index = 0; Index < Objects.Num(); Index++)
				{
					delete Objects[Index];
				}
			}
			TArray<CJsonObject*>& Objects;
		};
	}

	FBlendSpaceDocument::~FBlendSpaceDocument()
	{
		delete m_DraftBlendSpace;
		m_DraftBlendSpace = nullptr;
		for (INT32 Index = 0; Index < m_RetiredDraftBlendSpaces.Num(); Index++)
		{
			delete m_RetiredDraftBlendSpaces[Index];
		}
		m_RetiredDraftBlendSpaces.Empty();
	}

	BOOL32 FBlendSpaceDocument::Initialize(const EString& InAssetPath, const EString& InAssetName
		, const EAnimBlendSpaceAsset* InAsset, EString& OutError)
	{
		OutError = EString();
		if ((!InAsset) || (!InAsset->GetStoragedResource()))
		{
			OutError = EString("Blend space asset has no resource.");
			return FALSE;
		}
		m_Asset = InAsset;
		Kind = EAnimationDocumentKind::BLEND_SPACE;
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

	void FBlendSpaceDocument::BeginFrame()
	{
		for (INT32 Index = 0; Index < m_RetiredDraftBlendSpaces.Num(); Index++)
		{
			delete m_RetiredDraftBlendSpaces[Index];
		}
		m_RetiredDraftBlendSpaces.Empty();
	}

	EAnimBlendSpace* FBlendSpaceDocument::GetDraftBlendSpace()const
	{
		return m_DraftBlendSpace;
	}

	UINT64 FBlendSpaceDocument::GetDraftRevision()const
	{
		return m_DraftRevision;
	}

	EString FBlendSpaceDocument::BuildSerializedJson()const
	{
		return DraftJson;
	}

	BOOL32 FBlendSpaceDocument::SetStringField(const EString& InField, const EString& InValue, EString& OutError)
	{
		return MutateJson([&InField, &InValue](CJsonObject& InRoot) -> void
		{
			InRoot.SetStringField(InField, InValue);
		}, OutError);
	}

	BOOL32 FBlendSpaceDocument::SetFloatField(const EString& InField, FLOAT InValue, EString& OutError)
	{
		return MutateJson([&InField, InValue](CJsonObject& InRoot) -> void
		{
			InRoot.SetFloatField(InField, InValue);
		}, OutError);
	}

	BOOL32 FBlendSpaceDocument::SetSyncPhases(BOOL8 InIsEnabled, EString& OutError)
	{
		return MutateJson([InIsEnabled](CJsonObject& InRoot) -> void
		{
			InRoot.SetBoolField(PE_TEXT("Sync"), InIsEnabled);
		}, OutError);
	}

	BOOL32 FBlendSpaceDocument::SetSyncCurves(const TArray<EString>& InNames, EString& OutError)
	{
		return MutateJson([&InNames](CJsonObject& InRoot) -> void
		{
			InRoot.SetStringArrayField(PE_TEXT("SyncCurves"), InNames);
		}, OutError);
	}

	BOOL32 FBlendSpaceDocument::AddSample(EString& OutError)
	{
		CJsonObject Root(DraftJson);
		if (!Root.IsValid())
		{
			OutError = EString("Blend space JSON cannot be parsed.");
			return FALSE;
		}
		TArray<CJsonObject*> Objects;
		Root.GetObjectArrayField(PE_TEXT("Samples"), Objects);
		FBlendSpaceJsonArrayOwner Owner(Objects);
		FLOAT MinX = -1.0f;
		FLOAT MaxX = 1.0f;
		FLOAT MinY = -1.0f;
		FLOAT MaxY = 1.0f;
		Root.GetFloatField(PE_TEXT("MinX"), MinX);
		Root.GetFloatField(PE_TEXT("MaxX"), MaxX);
		Root.GetFloatField(PE_TEXT("MinY"), MinY);
		Root.GetFloatField(PE_TEXT("MaxY"), MaxY);
		EString AxisY;
		Root.GetStringField(PE_TEXT("AxisY"), AxisY);
		const BOOL32 bTwoDimensional = (AxisY.Length() > 0u) ? TRUE : FALSE;
		if ((MaxX <= MinX) || ((bTwoDimensional != FALSE) && (MaxY <= MinY)))
		{
			OutError = EString("Blend space axis range is invalid.");
			return FALSE;
		}

		TArray<FLOAT> ExistingX;
		TArray<FLOAT> ExistingY;
		for (INT32 ObjectIndex = 0; ObjectIndex < Objects.Num(); ObjectIndex++)
		{
			FLOAT X = 0.0f;
			FLOAT Y = 0.0f;
			if (Objects[ObjectIndex])
			{
				Objects[ObjectIndex]->GetFloatField(PE_TEXT("X"), X);
				Objects[ObjectIndex]->GetFloatField(PE_TEXT("Y"), Y);
			}
			ExistingX.Add(X);
			ExistingY.Add(Y);
		}
		FLOAT NewX = MinX;
		FLOAT NewY = MinY;
		BOOL32 bFoundPosition = FALSE;
		for (INT32 GridY = 0; (GridY < 9) && (bFoundPosition == FALSE); GridY++)
		{
			for (INT32 GridX = 0; (GridX < 9) && (bFoundPosition == FALSE); GridX++)
			{
				const FLOAT CandidateX = MinX + (MaxX - MinX) * (static_cast<FLOAT>(GridX) / 8.0f);
				const FLOAT CandidateY = ((bTwoDimensional != FALSE)
					? MinY + (MaxY - MinY) * (static_cast<FLOAT>(GridY) / 8.0f) : 0.0f);
				BOOL32 bDuplicate = FALSE;
				for (INT32 ExistingIndex = 0; ExistingIndex < ExistingX.Num(); ExistingIndex++)
				{
					if ((EMath::Abs(ExistingX[ExistingIndex] - CandidateX) <= 1.0e-4f)
						&& ((bTwoDimensional == FALSE) || (EMath::Abs(ExistingY[ExistingIndex] - CandidateY) <= 1.0e-4f)))
					{
						bDuplicate = TRUE;
						break;
					}
				}
				if (bDuplicate == FALSE)
				{
					NewX = CandidateX;
					NewY = CandidateY;
					bFoundPosition = TRUE;
				}
			}
		}
		if (bFoundPosition == FALSE)
		{
			OutError = EString("Blend space has no free sample position.");
			return FALSE;
		}

		CJsonObject* Sample = new CJsonObject();
		Sample->SetStringField(PE_TEXT("Animation"), EString());
		Sample->SetStringField(PE_TEXT("Clip"), EString("NewClip"));
		Sample->SetFloatField(PE_TEXT("X"), NewX);
		Sample->SetFloatField(PE_TEXT("Y"), NewY);
		Objects.Add(Sample);
		Root.SetObjectArrayField(PE_TEXT("Samples"), Objects);
		return CommitDraftJson(Root.ToString(), OutError);
	}

	BOOL32 FBlendSpaceDocument::DeleteSample(INT32 InSampleIndex, EString& OutError)
	{
		CJsonObject Root(DraftJson);
		if (!Root.IsValid())
		{
			OutError = EString("Blend space JSON cannot be parsed.");
			return FALSE;
		}
		TArray<CJsonObject*> Objects;
		Root.GetObjectArrayField(PE_TEXT("Samples"), Objects);
		FBlendSpaceJsonArrayOwner Owner(Objects);
		if ((InSampleIndex < 0) || (InSampleIndex >= Objects.Num()))
		{
			OutError = EString("Blend space sample index is out of range.");
			return FALSE;
		}
		if (Objects.Num() <= 1)
		{
			OutError = EString("Blend space needs at least one sample.");
			return FALSE;
		}
		CJsonObject* Removed = Objects[InSampleIndex];
		Objects.RemoveAt(InSampleIndex);
		Root.SetObjectArrayField(PE_TEXT("Samples"), Objects);
		delete Removed;
		return CommitDraftJson(Root.ToString(), OutError);
	}

	BOOL32 FBlendSpaceDocument::UpdateSample(INT32 InSampleIndex
		, const EString& InAnimationAssetName, const EString& InClipName
		, FLOAT InX, FLOAT InY, EString& OutError)
	{
		return UpdateSampleObject(InSampleIndex, [&](CJsonObject& InSample) -> void
		{
			InSample.SetStringField(PE_TEXT("Animation"), InAnimationAssetName);
			InSample.SetStringField(PE_TEXT("Clip"), InClipName);
			InSample.SetFloatField(PE_TEXT("X"), InX);
			InSample.SetFloatField(PE_TEXT("Y"), InY);
		}, OutError);
	}

	BOOL32 FBlendSpaceDocument::Apply(EString& OutError)
	{
		OutError = EString();
		const EAnimBlendSpaceAsset* NewAsset = nullptr;
		if (!EAnimBlendSpaceManager::GetManagerSingleton()->ApplyBlendSpaceAsset(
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

	BOOL32 FBlendSpaceDocument::Save(EString& OutError)
	{
		OutError = EString();
		const EAnimBlendSpaceAsset* NewAsset = nullptr;
		if (!EAnimBlendSpaceManager::GetManagerSingleton()->SaveBlendSpaceAssetCopyOnWrite(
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

	BOOL32 FBlendSpaceDocument::Reload(EString& OutError)
	{
		DraftJson = BaselineJson;
		return CommitDraftJson(DraftJson, OutError);
	}

	BOOL32 FBlendSpaceDocument::Discard(EString& OutError)
	{
		DraftJson = AppliedJson;
		return CommitDraftJson(DraftJson, OutError);
	}

	void FBlendSpaceDocument::RefreshDerived()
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

	BOOL32 FBlendSpaceDocument::CommitDraftJson(const EString& InJsonText, EString& OutError)
	{
		OutError = EString();
		EAnimBlendSpace* NewBlendSpace = EAnimBlendSpaceManager::GetManagerSingleton()->BuildTransientBlendSpace(
			InJsonText, OutError);
		if (!NewBlendSpace)
		{
			LastError = OutError;
			return FALSE;
		}
		ReleaseDraftBlendSpace();
		m_DraftBlendSpace = NewBlendSpace;
		DraftJson = InJsonText;
		m_DraftRevision += 1u;
		RebuildDiagnostics();
		return TRUE;
	}

	BOOL32 FBlendSpaceDocument::MutateJson(const TFunction<void(CJsonObject&)>& InMutator, EString& OutError)
	{
		CJsonObject Root(DraftJson);
		if (!Root.IsValid())
		{
			OutError = EString("Blend space JSON cannot be parsed.");
			LastError = OutError;
			return FALSE;
		}
		InMutator(Root);
		return CommitDraftJson(Root.ToString(), OutError);
	}

	BOOL32 FBlendSpaceDocument::UpdateSampleObject(INT32 InSampleIndex
		, const TFunction<void(CJsonObject&)>& InMutator, EString& OutError)
	{
		CJsonObject Root(DraftJson);
		if (!Root.IsValid())
		{
			OutError = EString("Blend space JSON cannot be parsed.");
			return FALSE;
		}
		TArray<CJsonObject*> Objects;
		if (!Root.GetObjectArrayField(PE_TEXT("Samples"), Objects))
		{
			OutError = EString("Blend space JSON has no samples array.");
			return FALSE;
		}
		FBlendSpaceJsonArrayOwner Owner(Objects);
		if ((InSampleIndex < 0) || (InSampleIndex >= Objects.Num()) || (!Objects[InSampleIndex]))
		{
			OutError = EString("Blend space sample index is out of range.");
			return FALSE;
		}
		InMutator(*Objects[InSampleIndex]);
		Root.SetObjectArrayField(PE_TEXT("Samples"), Objects);
		return CommitDraftJson(Root.ToString(), OutError);
	}

	void FBlendSpaceDocument::ReleaseDraftBlendSpace()
	{
		if (m_DraftBlendSpace)
		{
			// Preview panels may still hold this frame's pointer; BeginFrame releases it.
			m_RetiredDraftBlendSpaces.Add(m_DraftBlendSpace);
			m_DraftBlendSpace = nullptr;
		}
	}

	void FBlendSpaceDocument::RebuildDiagnostics()
	{
		Diagnostics.Clear();
		if (!m_DraftBlendSpace)
		{
			Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_ERROR
				, ((LastError.Length() > 0u) ? LastError : EString("Blend space draft is not parsed."))
				, EString(), -1, -1, EString(), EEditorSelectionType::MACHINE);
			return;
		}
		if (!m_DraftBlendSpace->IsValid())
		{
			Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_ERROR
				, EString("Blend space samples, clip names or axis ranges are invalid.")
				, EString(), -1, -1, EString(), EEditorSelectionType::MACHINE);
			return;
		}
		Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_INFO
			, EString("BlendSpace validates: ") + ToString(m_DraftBlendSpace->Samples.Num())
				+ ((m_DraftBlendSpace->Is2D() != FALSE) ? EString(" samples (2D).") : EString(" samples (1D)."))
			, EString(), -1, -1, EString(), EEditorSelectionType::MACHINE);
		for (INT32 SampleIndex = 0; SampleIndex < m_DraftBlendSpace->Samples.Num(); SampleIndex++)
		{
			const EAnimBlendSpaceSample& Sample = m_DraftBlendSpace->Samples[SampleIndex];
			for (INT32 OtherIndex = SampleIndex + 1; OtherIndex < m_DraftBlendSpace->Samples.Num(); OtherIndex++)
			{
				const EAnimBlendSpaceSample& Other = m_DraftBlendSpace->Samples[OtherIndex];
				if ((EMath::Abs(Sample.X - Other.X) < 1.0e-4f) && (EMath::Abs(Sample.Y - Other.Y) < 1.0e-4f))
				{
					Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_WARNING
						, EString("Samples ") + ToString(SampleIndex) + EString(" and ") + ToString(OtherIndex)
							+ EString(" share the same axis position.")
						, EString(), OtherIndex, -1, EString(), EEditorSelectionType::MACHINE);
				}
			}
		}
	}

}

#endif
