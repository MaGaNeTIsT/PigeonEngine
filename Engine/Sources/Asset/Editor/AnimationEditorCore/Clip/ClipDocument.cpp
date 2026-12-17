#include <Editor/AnimationEditorCore/Clip/ClipDocument.h>

#if ENGINE_EDITOR_ONLY

#include <AnimationAsset/AnimationAsset.h>
#include <Asset/AssetSourceRegistry.h>
#include <Base/DataStructure/Text/Path.h>
#include <Config/EngineConfig.h>
#include <SkeletonAsset/SkeletonAsset.h>
#include <Development/EditorLogManager.h>
#include <IO/FileHelper.h>
#include <RapidJson/Headers/JsonObject.h>

namespace PigeonEngine
{

	namespace
	{
		struct FJsonObjectArrayOwner
		{
			explicit FJsonObjectArrayOwner(TArray<CJsonObject*>& InObjects) : Objects(InObjects) {}
			~FJsonObjectArrayOwner()
			{
				for (INT32 Index = 0; Index < Objects.Num(); Index++)
				{
					delete Objects[Index];
				}
				Objects.Empty();
			}
			TArray<CJsonObject*>& Objects;
		};

		FLOAT GetClipDurationSeconds(const ESkeletonAnimationClip& InClip)
		{
			if (InClip.Duration <= 0.0f)
			{
				return 0.0f;
			}
			const FLOAT TicksPerSecond = (InClip.TicksPerSecond > 1e-3f)
				? InClip.TicksPerSecond
				: EEngineSettings::ENGINE_ANIMATION_DEFAULT_TICKS_PER_SECOND;
			return ((TicksPerSecond > 0.0f) ? (InClip.Duration / TicksPerSecond) : 0.0f);
		}

		EString RootMotionTranslationText(EAnimationRootMotionTranslation InMode)
		{
			switch (InMode)
			{
			case EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_FULL3D:
				return EString(PE_TEXT("Full3D"));
			case EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_GROUND_PLANE:
				return EString(PE_TEXT("GroundPlane"));
			default:
				return EString(PE_TEXT("None"));
			}
		}

		EString RootMotionRotationText(EAnimationRootMotionRotation InMode)
		{
			switch (InMode)
			{
			case EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_FULL3D:
				return EString(PE_TEXT("Full3D"));
			case EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_YAW:
				return EString(PE_TEXT("Yaw"));
			default:
				return EString(PE_TEXT("None"));
			}
		}

		EAnimationRootMotionTranslation ParseRootMotionTranslationText(const EString& InText)
		{
			if (InText == EString(PE_TEXT("Full3D")))
			{
				return EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_FULL3D;
			}
			if (InText == EString(PE_TEXT("GroundPlane")))
			{
				return EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_GROUND_PLANE;
			}
			return EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_NONE;
		}

		EAnimationRootMotionRotation ParseRootMotionRotationText(const EString& InText)
		{
			if (InText == EString(PE_TEXT("Full3D")))
			{
				return EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_FULL3D;
			}
			if (InText == EString(PE_TEXT("Yaw")))
			{
				return EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_YAW;
			}
			return EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_NONE;
		}

		void ParseRootMotionFields(CJsonObject& InObject, FAnimationRootMotionProfile& OutProfile)
		{
			OutProfile = FAnimationRootMotionProfile();
			InObject.GetStringField(PE_TEXT("SourceBone"), OutProfile.SourceBoneName);
			EString TranslationText;
			EString RotationText;
			InObject.GetStringField(PE_TEXT("Translation"), TranslationText);
			InObject.GetStringField(PE_TEXT("Rotation"), RotationText);
			OutProfile.TranslationMode = ParseRootMotionTranslationText(TranslationText);
			OutProfile.RotationMode = ParseRootMotionRotationText(RotationText);
			TArray<FLOAT> AxisValues;
			if (InObject.GetFloatArrayField(PE_TEXT("GroundAxis"), AxisValues) && (AxisValues.Num() >= 3))
			{
				OutProfile.GroundAxis = Vector3(AxisValues[0], AxisValues[1], AxisValues[2]);
			}
			InObject.GetFloatField(PE_TEXT("Scale"), OutProfile.Scale);
			if (OutProfile.Scale <= 0.0f)
			{
				OutProfile.Scale = 1.0f;
			}
			BOOL8 bEnabled = FALSE;
			if (InObject.GetBoolField(PE_TEXT("Enabled"), bEnabled) != FALSE)
			{
				OutProfile.bEnabled = (bEnabled != FALSE) ? TRUE : FALSE;
			}
			else
			{
				OutProfile.bEnabled = OutProfile.IsEnabled();
			}
		}

		void WriteRootMotionFields(CJsonObject& InOutObject, const FAnimationRootMotionProfile& InProfile)
		{
			InOutObject.SetBoolField(PE_TEXT("Enabled"), (InProfile.bEnabled != FALSE) ? TRUE : FALSE);
			InOutObject.SetStringField(PE_TEXT("SourceBone"), InProfile.SourceBoneName);
			InOutObject.SetStringField(PE_TEXT("Translation"), RootMotionTranslationText(InProfile.TranslationMode));
			InOutObject.SetStringField(PE_TEXT("Rotation"), RootMotionRotationText(InProfile.RotationMode));
			TArray<FLOAT> AxisValues;
			AxisValues.Add(InProfile.GroundAxis.x);
			AxisValues.Add(InProfile.GroundAxis.y);
			AxisValues.Add(InProfile.GroundAxis.z);
			InOutObject.SetFloatArrayField(PE_TEXT("GroundAxis"), AxisValues);
			InOutObject.SetFloatField(PE_TEXT("Scale"), InProfile.Scale);
		}
	}

	BOOL32 FClipDocument::Initialize(const EString& InAssetPath, const EString& InAssetName
		, const ESkeletonAnimationAsset* InAsset, EString& OutError)
	{
		OutError = EString();
		if (!InAsset)
		{
			OutError = EString("No animation asset was supplied.");
			return FALSE;
		}
		const ESkeletonAnimation* Animation = InAsset->GetStoragedResource();
		if (!Animation)
		{
			OutError = EString("Animation asset has no parsed resource.");
			return FALSE;
		}

		Kind = EAnimationDocumentKind::CLIP;
		AssetPath = InAssetPath.Replace("\\", "/");
		AssetDirectory = EPath::GetFileFolderPath(AssetPath);
		if ((AssetDirectory.Length() > 0u) && (AssetDirectory[AssetDirectory.LastIndex()] != '/'))
		{
			AssetDirectory += "/";
		}
		AssetName = InAssetName;
		DisplayName = InAssetName;
		PublishedAsset = InAsset;
		m_Asset = InAsset;
		m_DraftNotifies.SetNum(Animation->GetAnimationClipNum());
		m_DraftFloatCurves.SetNum(Animation->GetAnimationClipNum());
		m_DraftTags.SetNum(Animation->GetAnimationClipNum());
		m_DraftRootMotions.SetNum(Animation->GetAnimationClipNum());
		for (INT32 ClipIndex = 0; ClipIndex < Animation->GetAnimationClipNum(); ClipIndex++)
		{
			const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(ClipIndex);
			if (Clip)
			{
				m_DraftNotifies[ClipIndex] = Clip->Notifies;
				m_DraftFloatCurves[ClipIndex] = Clip->FloatCurves;
				m_DraftTags[ClipIndex] = Clip->Tags;
				m_DraftRootMotions[ClipIndex] = Clip->RootMotion;
			}
		}
		DraftJson = SerializeNotifies();
		BaselineJson = DraftJson;
		AppliedJson = DraftJson;
		Commands.Clear();
		Selection.Clear();
		Selection.Type = EEditorSelectionType::CLIP;
		Selection.ObjectIndex = ((Animation->GetAnimationClipNum() > 0) ? 0 : -1);
		RebuildDiagnostics();
		return TRUE;
	}

	const ESkeletonAnimationAsset* FClipDocument::GetAsset()const
	{
		return m_Asset;
	}

	const TArray<TArray<FAnimNotifyEvent>>& FClipDocument::GetDraftNotifies()const
	{
		return m_DraftNotifies;
	}

	const TArray<TArray<EFloatAnimationCurve>>& FClipDocument::GetDraftFloatCurves()const
	{
		return m_DraftFloatCurves;
	}

	const TArray<TArray<EString>>& FClipDocument::GetDraftTags()const
	{
		return m_DraftTags;
	}

	const TArray<FAnimationRootMotionProfile>& FClipDocument::GetDraftRootMotions()const
	{
		return m_DraftRootMotions;
	}

	EString FClipDocument::SerializeNotifies()const
	{
		const ESkeletonAnimation* Animation = (m_Asset ? m_Asset->GetStoragedResource() : nullptr);
		if (!Animation)
		{
			return EString();
		}
		CJsonObject Root;
		TArray<CJsonObject*> ClipObjects;
		for (INT32 ClipIndex = 0; ClipIndex < m_DraftNotifies.Num(); ClipIndex++)
		{
			const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(ClipIndex);
			CJsonObject* ClipObject = new CJsonObject();
			ClipObject->SetStringField(PE_TEXT("Name"), (Clip ? Clip->ClipName : EString()));
			ClipObject->SetStringArrayField(PE_TEXT("Tags"), m_DraftTags[ClipIndex]);
			TArray<CJsonObject*> NotifyObjects;
			const TArray<FAnimNotifyEvent>& Notifies = m_DraftNotifies[ClipIndex];
			for (INT32 NotifyIndex = 0; NotifyIndex < Notifies.Num(); NotifyIndex++)
			{
				const FAnimNotifyEvent& Notify = Notifies[NotifyIndex];
				CJsonObject* NotifyObject = new CJsonObject();
				NotifyObject->SetStringField(PE_TEXT("Name"), Notify.NotifyName);
				NotifyObject->SetStringField(PE_TEXT("Class"), Notify.NotifyClassName);
				NotifyObject->SetStringField(PE_TEXT("Asset"), Notify.NotifyAssetName);
				NotifyObject->SetFloatField(PE_TEXT("Time"), Notify.Time);
				NotifyObject->SetStringField(PE_TEXT("Payload"), Notify.PayloadJson);
				NotifyObject->SetBoolField(PE_TEXT("State"), Notify.bIsState);
				NotifyObject->SetFloatField(PE_TEXT("Duration"), Notify.StateDuration);
				NotifyObject->SetBoolField(PE_TEXT("DurationOverride"), Notify.bStateDurationOverride);
				NotifyObject->SetBoolField(PE_TEXT("PayloadOverride"), Notify.bPayloadOverride);
				NotifyObjects.Add(NotifyObject);
			}
			ClipObject->SetObjectArrayField(PE_TEXT("Notifies"), NotifyObjects);
			for (INT32 NotifyIndex = 0; NotifyIndex < NotifyObjects.Num(); NotifyIndex++)
			{
				delete NotifyObjects[NotifyIndex];
			}

			const FLOAT TicksPerSecond = ((Clip) && (Clip->TicksPerSecond > 1.0e-3f))
				? Clip->TicksPerSecond : EEngineSettings::ENGINE_ANIMATION_DEFAULT_TICKS_PER_SECOND;
			TArray<CJsonObject*> CurveObjects;
			for (INT32 CurveIndex = 0; CurveIndex < m_DraftFloatCurves[ClipIndex].Num(); CurveIndex++)
			{
				const EFloatAnimationCurve& Curve = m_DraftFloatCurves[ClipIndex][CurveIndex];
				CJsonObject* CurveObject = new CJsonObject();
				CurveObject->SetStringField(PE_TEXT("Name"), Curve.Name.ToString());
				TArray<CJsonObject*> KeyObjects;
				for (INT32 KeyIndex = 0; KeyIndex < Curve.Keys.Num(); KeyIndex++)
				{
					CJsonObject* KeyObject = new CJsonObject();
					KeyObject->SetFloatField(PE_TEXT("Time")
						, ((TicksPerSecond > 0.0f) ? (Curve.Keys[KeyIndex].Time / TicksPerSecond) : 0.0f));
					KeyObject->SetFloatField(PE_TEXT("Value"), Curve.Keys[KeyIndex].Value);
					KeyObjects.Add(KeyObject);
				}
				CurveObject->SetObjectArrayField(PE_TEXT("Keys"), KeyObjects);
				for (INT32 KeyIndex = 0; KeyIndex < KeyObjects.Num(); KeyIndex++)
				{
					delete KeyObjects[KeyIndex];
				}
				CurveObjects.Add(CurveObject);
			}
			ClipObject->SetObjectArrayField(PE_TEXT("FloatCurves"), CurveObjects);
			for (INT32 CurveIndex = 0; CurveIndex < CurveObjects.Num(); CurveIndex++)
			{
				delete CurveObjects[CurveIndex];
			}
			CJsonObject RootMotionObject;
			WriteRootMotionFields(RootMotionObject, m_DraftRootMotions[ClipIndex]);
			ClipObject->SetObjectField(PE_TEXT("RootMotion"), &RootMotionObject);
			ClipObjects.Add(ClipObject);
		}
		Root.SetObjectArrayField(PE_TEXT("Clips"), ClipObjects);
		for (INT32 ClipIndex = 0; ClipIndex < ClipObjects.Num(); ClipIndex++)
		{
			delete ClipObjects[ClipIndex];
		}
		return Root.ToString();
	}

	BOOL32 FClipDocument::SaveFloatCurveSidecar(EString& OutError) const
	{
		OutError = EString();
		const ESkeletonAnimation* Animation = (m_Asset ? m_Asset->GetStoragedResource() : nullptr);
		if (!Animation)
		{
			OutError = EString("Animation asset has no parsed resource.");
			return FALSE;
		}
		FAssetImportSource Source;
		if (!EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::ANIMATION, AssetName, Source))
		{
			OutError = EString("Animation asset is not registered in AssetSources: ") + AssetName;
			return FALSE;
		}
		CJsonObject Root;
		TArray<CJsonObject*> ClipObjects;
		for (INT32 ClipIndex = 0; ClipIndex < m_DraftFloatCurves.Num(); ClipIndex++)
		{
			const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(ClipIndex);
			CJsonObject* ClipObject = new CJsonObject();
			ClipObject->SetStringField(PE_TEXT("Name"), (Clip ? Clip->ClipName : EString()));
			ClipObject->SetStringArrayField(PE_TEXT("Tags"), m_DraftTags[ClipIndex]);
			const FLOAT TicksPerSecond = ((Clip) && (Clip->TicksPerSecond > 1.0e-3f))
				? Clip->TicksPerSecond : EEngineSettings::ENGINE_ANIMATION_DEFAULT_TICKS_PER_SECOND;
			TArray<CJsonObject*> CurveObjects;
			for (INT32 CurveIndex = 0; CurveIndex < m_DraftFloatCurves[ClipIndex].Num(); CurveIndex++)
			{
				const EFloatAnimationCurve& Curve = m_DraftFloatCurves[ClipIndex][CurveIndex];
				CJsonObject* CurveObject = new CJsonObject();
				CurveObject->SetStringField(PE_TEXT("Name"), Curve.Name.ToString());
				TArray<CJsonObject*> KeyObjects;
				for (INT32 KeyIndex = 0; KeyIndex < Curve.Keys.Num(); KeyIndex++)
				{
					CJsonObject* KeyObject = new CJsonObject();
					KeyObject->SetFloatField(PE_TEXT("Time")
						, ((TicksPerSecond > 0.0f) ? (Curve.Keys[KeyIndex].Time / TicksPerSecond) : 0.0f));
					KeyObject->SetFloatField(PE_TEXT("Value"), Curve.Keys[KeyIndex].Value);
					KeyObjects.Add(KeyObject);
				}
				CurveObject->SetObjectArrayField(PE_TEXT("Keys"), KeyObjects);
				for (INT32 KeyIndex = 0; KeyIndex < KeyObjects.Num(); KeyIndex++)
				{
					delete KeyObjects[KeyIndex];
				}
				CurveObjects.Add(CurveObject);
			}
			ClipObject->SetObjectArrayField(PE_TEXT("Curves"), CurveObjects);
			for (INT32 CurveIndex = 0; CurveIndex < CurveObjects.Num(); CurveIndex++)
			{
				delete CurveObjects[CurveIndex];
			}
			ClipObjects.Add(ClipObject);
		}
		Root.SetObjectArrayField(PE_TEXT("Clips"), ClipObjects);
		for (INT32 ClipIndex = 0; ClipIndex < ClipObjects.Num(); ClipIndex++)
		{
			delete ClipObjects[ClipIndex];
		}
		const EString SidecarPath = Source.ImportPath + Source.ImportName + EString(PE_TEXT(".curves.json"));
		if (!EFileHelper::SaveStringToFile(SidecarPath, Root.ToString()))
		{
			OutError = EString("Failed to write ") + SidecarPath;
			return FALSE;
		}
		return TRUE;
	}

	BOOL32 FClipDocument::WriteRootMotionSidecarFile(const EString& InSidecarPath
		, const ESkeletonAnimation* InAnimation
		, const TArray<FAnimationRootMotionProfile>& InRootMotions, EString& OutError)
	{
		OutError = EString();
		const ESkeletonAnimation* Animation = InAnimation;
		if (!Animation)
		{
			OutError = EString("Animation asset has no parsed resource.");
			return FALSE;
		}
		const EString& SidecarPath = InSidecarPath;
		struct FRootMotionSidecarEntry
		{
			EString						Name;
			FAnimationRootMotionProfile	Profile;
		};
		TArray<FRootMotionSidecarEntry> Entries;
		if (EFileHelper::IsFileExists(SidecarPath))
		{
			EString ExistingText;
			if (EFileHelper::ReadFileAsString(SidecarPath, ExistingText))
			{
				CJsonObject ExistingRoot(*ExistingText);
				if (ExistingRoot.IsValid())
				{
					TArray<CJsonObject*> ExistingClipObjects;
					if (ExistingRoot.GetObjectArrayField(PE_TEXT("Clips"), ExistingClipObjects))
					{
						FJsonObjectArrayOwner ExistingOwner(ExistingClipObjects);
						for (INT32 ExistingIndex = 0; ExistingIndex < ExistingClipObjects.Num(); ExistingIndex++)
						{
							CJsonObject* ExistingClipObject = ExistingClipObjects[ExistingIndex];
							if (!ExistingClipObject)
							{
								continue;
							}
							FRootMotionSidecarEntry Entry;
							ExistingClipObject->GetStringField(PE_TEXT("Name"), Entry.Name);
							if (Entry.Name.Length() <= 0u)
							{
								continue;
							}
							ParseRootMotionFields(*ExistingClipObject, Entry.Profile);
							Entries.Add(Entry);
						}
					}
				}
			}
		}
		for (INT32 ClipIndex = 0; ClipIndex < InRootMotions.Num(); ClipIndex++)
		{
			const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(ClipIndex);
			if (!Clip)
			{
				continue;
			}
			INT32 ExistingEntryIndex = -1;
			for (INT32 EntryIndex = 0; EntryIndex < Entries.Num(); EntryIndex++)
			{
				if (Entries[EntryIndex].Name == Clip->ClipName)
				{
					ExistingEntryIndex = EntryIndex;
					break;
				}
			}
			if (InRootMotions[ClipIndex].IsEnabled() == FALSE)
			{
				if (ExistingEntryIndex >= 0)
				{
					Entries.RemoveAt(ExistingEntryIndex);
				}
				continue;
			}
			FRootMotionSidecarEntry NewEntry;
			NewEntry.Name = Clip->ClipName;
			NewEntry.Profile = InRootMotions[ClipIndex];
			if (ExistingEntryIndex >= 0)
			{
				Entries[ExistingEntryIndex] = NewEntry;
			}
			else
			{
				Entries.Add(NewEntry);
			}
		}
		CJsonObject Root;
		TArray<CJsonObject*> ClipObjects;
		for (INT32 EntryIndex = 0; EntryIndex < Entries.Num(); EntryIndex++)
		{
			const FRootMotionSidecarEntry& Entry = Entries[EntryIndex];
			CJsonObject* ClipObject = new CJsonObject();
			ClipObject->SetStringField(PE_TEXT("Name"), Entry.Name);
			ClipObject->SetStringField(PE_TEXT("SourceBone"), Entry.Profile.SourceBoneName);
			ClipObject->SetStringField(PE_TEXT("Translation"), RootMotionTranslationText(Entry.Profile.TranslationMode));
			ClipObject->SetStringField(PE_TEXT("Rotation"), RootMotionRotationText(Entry.Profile.RotationMode));
			TArray<FLOAT> AxisValues;
			AxisValues.Add(Entry.Profile.GroundAxis.x);
			AxisValues.Add(Entry.Profile.GroundAxis.y);
			AxisValues.Add(Entry.Profile.GroundAxis.z);
			ClipObject->SetFloatArrayField(PE_TEXT("GroundAxis"), AxisValues);
			ClipObject->SetFloatField(PE_TEXT("Scale"), Entry.Profile.Scale);
			ClipObjects.Add(ClipObject);
		}
		Root.SetObjectArrayField(PE_TEXT("Clips"), ClipObjects);
		for (INT32 ClipIndex = 0; ClipIndex < ClipObjects.Num(); ClipIndex++)
		{
			delete ClipObjects[ClipIndex];
		}
		const EString Text = Root.ToString();
		if (!EFileHelper::SaveBytesToFileAtomic(SidecarPath, *Text
			, static_cast<ULONG>(Text.Length())))
		{
			OutError = EString("Failed to write ") + SidecarPath;
			return FALSE;
		}
		return TRUE;
	}


	BOOL32 FClipDocument::SaveRootMotionSidecar(EString& OutError) const
	{
		OutError = EString();
		const ESkeletonAnimation* Animation = (m_Asset ? m_Asset->GetStoragedResource() : nullptr);
		if (!Animation)
		{
			OutError = EString("Animation asset has no parsed resource.");
			return FALSE;
		}
		FAssetImportSource Source;
		if (!EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::ANIMATION, AssetName, Source))
		{
			OutError = EString("Animation asset is not registered in AssetSources: ") + AssetName;
			return FALSE;
		}
		const EString SidecarPath = Source.ImportPath + Source.ImportName + EString(PE_TEXT(".rootmotion.json"));
		return WriteRootMotionSidecarFile(SidecarPath, Animation, m_DraftRootMotions, OutError);
	}

	BOOL32 FClipDocument::ParseNotifies(const EString& InJsonText
		, TArray<TArray<FAnimNotifyEvent>>& OutNotifies
		, TArray<TArray<EFloatAnimationCurve>>& OutFloatCurves
		, TArray<TArray<EString>>& OutTags
		, TArray<FAnimationRootMotionProfile>& OutRootMotions, EString& OutError)const
	{
		OutError = EString();
		OutNotifies.Empty();
		OutFloatCurves.Empty();
		OutTags.Empty();
		OutRootMotions.Empty();
		const ESkeletonAnimation* Animation = (m_Asset ? m_Asset->GetStoragedResource() : nullptr);
		if (!Animation)
		{
			OutError = EString("Animation asset has no parsed resource.");
			return FALSE;
		}
		CJsonObject Root(*InJsonText);
		if (!Root.IsValid())
		{
			OutError = EString("Notify JSON is not a valid object.");
			return FALSE;
		}
		TArray<CJsonObject*> ClipObjects;
		if (!(Root.GetObjectArrayField(PE_TEXT("Clips"), ClipObjects)))
		{
			OutError = EString("Notify JSON has no Clips array.");
			return FALSE;
		}
		FJsonObjectArrayOwner ClipOwner(ClipObjects);
		if (ClipObjects.Num() != Animation->GetAnimationClipNum())
		{
			OutError = EString("Notify JSON clip count does not match the animation asset.");
			return FALSE;
		}
		OutNotifies.SetNum(ClipObjects.Num());
		OutFloatCurves.SetNum(ClipObjects.Num());
		OutTags.SetNum(ClipObjects.Num());
		OutRootMotions.SetNum(ClipObjects.Num());
		for (INT32 ClipIndex = 0; ClipIndex < ClipObjects.Num(); ClipIndex++)
		{
			const ESkeletonAnimationClip* LiveClip = Animation->GetAnimationClip(ClipIndex);
			if (LiveClip)
			{
				OutRootMotions[ClipIndex] = LiveClip->RootMotion;
			}
		}
		for (INT32 ClipIndex = 0; ClipIndex < ClipObjects.Num(); ClipIndex++)
		{
			CJsonObject* ClipObject = ClipObjects[ClipIndex];
			if (!ClipObject)
			{
				continue;
			}
			ClipObject->GetStringArrayField(PE_TEXT("Tags"), OutTags[ClipIndex]);
			CJsonObject RootMotionObject;
			if (ClipObject->GetObjectField(PE_TEXT("RootMotion"), RootMotionObject) != FALSE)
			{
				ParseRootMotionFields(RootMotionObject, OutRootMotions[ClipIndex]);
			}
			const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(ClipIndex);
			const FLOAT TicksPerSecond = ((Clip) && (Clip->TicksPerSecond > 1.0e-3f))
				? Clip->TicksPerSecond : EEngineSettings::ENGINE_ANIMATION_DEFAULT_TICKS_PER_SECOND;
			TArray<CJsonObject*> CurveObjects;
			if (ClipObject->GetObjectArrayField(PE_TEXT("FloatCurves"), CurveObjects))
			{
				FJsonObjectArrayOwner CurveOwner(CurveObjects);
				for (INT32 CurveIndex = 0; CurveIndex < CurveObjects.Num(); CurveIndex++)
				{
					CJsonObject* CurveObject = CurveObjects[CurveIndex];
					if (!CurveObject)
					{
						continue;
					}
					EFloatAnimationCurve Curve;
					EString CurveNameText;
					CurveObject->GetStringField(PE_TEXT("Name"), CurveNameText);
					Curve.Name = EName(CurveNameText);
					TArray<CJsonObject*> KeyObjects;
					if (CurveObject->GetObjectArrayField(PE_TEXT("Keys"), KeyObjects))
					{
						FJsonObjectArrayOwner KeyOwner(KeyObjects);
						for (INT32 KeyIndex = 0; KeyIndex < KeyObjects.Num(); KeyIndex++)
						{
							CJsonObject* KeyObject = KeyObjects[KeyIndex];
							if (!KeyObject)
							{
								continue;
							}
							FLOAT TimeSeconds = 0.0f;
							FLOAT Value = 0.0f;
							KeyObject->GetFloatField(PE_TEXT("Time"), TimeSeconds);
							KeyObject->GetFloatField(PE_TEXT("Value"), Value);
							Curve.Keys.Add(EFloatAnimationCurve::TKey(TimeSeconds * TicksPerSecond, Value));
						}
					}
					if (!Curve.IsValid())
					{
						continue;
					}
					Curve.Keys.Sort([](const EFloatAnimationCurve::TKey& InA
						, const EFloatAnimationCurve::TKey& InB) -> BOOL32
						{
							return ((InA.Time < InB.Time) ? TRUE : FALSE);
						});
					OutFloatCurves[ClipIndex].Add(Curve);
				}
			}

			TArray<CJsonObject*> NotifyObjects;
			if (ClipObject->GetObjectArrayField(PE_TEXT("Notifies"), NotifyObjects))
			{
				FJsonObjectArrayOwner NotifyOwner(NotifyObjects);
				for (INT32 NotifyIndex = 0; NotifyIndex < NotifyObjects.Num(); NotifyIndex++)
				{
					CJsonObject* NotifyObject = NotifyObjects[NotifyIndex];
					if (!NotifyObject)
					{
						continue;
					}
					FAnimNotifyEvent Notify;
					NotifyObject->GetStringField(PE_TEXT("Name"), Notify.NotifyName);
					NotifyObject->GetStringField(PE_TEXT("Class"), Notify.NotifyClassName);
					NotifyObject->GetStringField(PE_TEXT("Asset"), Notify.NotifyAssetName);
					NotifyObject->GetFloatField(PE_TEXT("Time"), Notify.Time);
					NotifyObject->GetStringField(PE_TEXT("Payload"), Notify.PayloadJson);
					NotifyObject->GetBoolField(PE_TEXT("State"), Notify.bIsState);
					NotifyObject->GetFloatField(PE_TEXT("Duration"), Notify.StateDuration);
					NotifyObject->GetBoolField(PE_TEXT("DurationOverride"), Notify.bStateDurationOverride);
					NotifyObject->GetBoolField(PE_TEXT("PayloadOverride"), Notify.bPayloadOverride);
					Notify.ResetCompiledNotify();
					Notify.Compile();
					OutNotifies[ClipIndex].Add(Notify);
				}
			}
		}
		return TRUE;
	}

	BOOL32 FClipDocument::CommitNotifies(const TArray<TArray<FAnimNotifyEvent>>& InNotifies, EString& OutError)
	{
		OutError = EString();
		const ESkeletonAnimation* Animation = (m_Asset ? m_Asset->GetStoragedResource() : nullptr);
		if ((!Animation) || (InNotifies.Num() != Animation->GetAnimationClipNum()))
		{
			OutError = EString("Notify draft clip count does not match the animation asset.");
			LastError = OutError;
			return FALSE;
		}
		// Draft-only edit: the live clip arrays are untouched until Apply/Save publishes a
		// fresh asset. This keeps running instances on the previous object.
		m_DraftNotifies = InNotifies;
		DraftJson = SerializeNotifies();
		LastError = EString();
		RebuildDiagnostics();
		return TRUE;
	}

	BOOL32 FClipDocument::CommitFloatCurves(const TArray<TArray<EFloatAnimationCurve>>& InFloatCurves
		, EString& OutError)
	{
		OutError = EString();
		const ESkeletonAnimation* Animation = (m_Asset ? m_Asset->GetStoragedResource() : nullptr);
		if ((!Animation) || (InFloatCurves.Num() != Animation->GetAnimationClipNum()))
		{
			OutError = EString("Float-curve draft clip count does not match the animation asset.");
			LastError = OutError;
			return FALSE;
		}
		for (INT32 ClipIndex = 0; ClipIndex < InFloatCurves.Num(); ClipIndex++)
		{
			for (INT32 CurveIndex = 0; CurveIndex < InFloatCurves[ClipIndex].Num(); CurveIndex++)
			{
				if (!InFloatCurves[ClipIndex][CurveIndex].IsValid())
				{
					OutError = EString("A float curve needs a name and at least one key.");
					LastError = OutError;
					return FALSE;
				}
			}
		}
		// The caller may have moved keys; the runtime interpolation assumes time order.
		TArray<TArray<EFloatAnimationCurve>> SortedCurves = InFloatCurves;
		for (INT32 ClipIndex = 0; ClipIndex < SortedCurves.Num(); ClipIndex++)
		{
			for (INT32 CurveIndex = 0; CurveIndex < SortedCurves[ClipIndex].Num(); CurveIndex++)
			{
				SortedCurves[ClipIndex][CurveIndex].Keys.Sort([](const EFloatAnimationCurve::TKey& InA
					, const EFloatAnimationCurve::TKey& InB) -> BOOL32
					{
						return ((InA.Time < InB.Time) ? TRUE : FALSE);
					});
			}
		}
		m_DraftFloatCurves = SortedCurves;
		DraftJson = SerializeNotifies();
		LastError = EString();
		RebuildDiagnostics();
		return TRUE;
	}

	BOOL32 FClipDocument::CommitClipTags(const TArray<TArray<EString>>& InTags, EString& OutError)
	{
		OutError = EString();
		const ESkeletonAnimation* Animation = (m_Asset ? m_Asset->GetStoragedResource() : nullptr);
		if ((!Animation) || (InTags.Num() != Animation->GetAnimationClipNum()))
		{
			OutError = EString("Tag draft clip count does not match the animation asset.");
			LastError = OutError;
			return FALSE;
		}
		m_DraftTags = InTags;
		DraftJson = SerializeNotifies();
		LastError = EString();
		RebuildDiagnostics();
		return TRUE;
	}

	BOOL32 FClipDocument::CommitRootMotion(INT32 InClipIndex, const FAnimationRootMotionProfile& InProfile
		, EString& OutError)
	{
		OutError = EString();
		if ((InClipIndex < 0) || (InClipIndex >= m_DraftRootMotions.Num()))
		{
			OutError = EString("Root motion clip index is out of range.");
			LastError = OutError;
			return FALSE;
		}
		if (!ValidateRootMotion(InClipIndex, InProfile, OutError))
		{
			LastError = OutError;
			return FALSE;
		}
		m_DraftRootMotions[InClipIndex] = InProfile;
		DraftJson = SerializeNotifies();
		LastError = EString();
		RebuildDiagnostics();
		return TRUE;
	}

	BOOL32 FClipDocument::CommitRootMotions(const TArray<FAnimationRootMotionProfile>& InRootMotions
		, EString& OutError)
	{
		OutError = EString();
		const ESkeletonAnimation* Animation = (m_Asset ? m_Asset->GetStoragedResource() : nullptr);
		if ((!Animation) || (InRootMotions.Num() != Animation->GetAnimationClipNum()))
		{
			OutError = EString("Root motion draft clip count does not match the animation asset.");
			LastError = OutError;
			return FALSE;
		}
		for (INT32 ClipIndex = 0; ClipIndex < InRootMotions.Num(); ClipIndex++)
		{
			if (!ValidateRootMotion(ClipIndex, InRootMotions[ClipIndex], OutError))
			{
				LastError = OutError;
				return FALSE;
			}
		}
		m_DraftRootMotions = InRootMotions;
		DraftJson = SerializeNotifies();
		LastError = EString();
		RebuildDiagnostics();
		return TRUE;
	}

	BOOL32 FClipDocument::ValidateRootMotion(INT32 InClipIndex
		, const FAnimationRootMotionProfile& InProfile, EString& OutError)const
	{
		OutError = EString();
		const ESkeletonAnimation* Animation = (m_Asset ? m_Asset->GetStoragedResource() : nullptr);
		const ESkeletonAnimationClip* Clip = ((Animation)
			? Animation->GetAnimationClip(InClipIndex) : nullptr);
		const EString ClipLabel = ((Clip) ? Clip->ClipName : EString("?"));
		if (InProfile.bEnabled == FALSE)
		{
			return TRUE;
		}
		if (InProfile.SourceBoneName.Length() <= 0u)
		{
			OutError = EString("Clip '") + ClipLabel + EString("' root motion needs a source bone.");
			return FALSE;
		}
		if ((InProfile.TranslationMode == EAnimationRootMotionTranslation::ANIMATION_ROOT_TRANSLATION_NONE)
			&& (InProfile.RotationMode == EAnimationRootMotionRotation::ANIMATION_ROOT_ROTATION_NONE))
		{
			OutError = EString("Clip '") + ClipLabel
				+ EString("' root motion needs at least one non-None channel.");
			return FALSE;
		}
		if (!(InProfile.Scale > 0.0f))
		{
			OutError = EString("Clip '") + ClipLabel + EString("' root motion scale must be positive.");
			return FALSE;
		}
		if (InProfile.GroundAxis.Length() <= 1.0e-5f)
		{
			OutError = EString("Clip '") + ClipLabel + EString("' root motion ground axis must be non-zero.");
			return FALSE;
		}
		const EString SkeletonName = ((Animation) ? Animation->GetSkeletonName() : EString());
		if (SkeletonName.Length() > 0u)
		{
			const ESkeletonAsset* SkeletonAsset = nullptr;
			if ((ESkeletonAssetManager::GetManagerSingleton()->LoadSkeletonAsset(
				EBaseSettings::ENGINE_SKELETON_PATH, SkeletonName, SkeletonAsset, TRUE) != FALSE)
				&& (SkeletonAsset))
			{
				const ESkeleton* Skeleton = SkeletonAsset->GetStoragedResource();
				if ((Skeleton) && (Skeleton->GetBoneCount() > 0)
					&& (Skeleton->GetBoneMapping().FindValueAsPtr(InProfile.SourceBoneName) == nullptr))
				{
					OutError = EString("Clip '") + ClipLabel + EString("' root motion source bone '")
						+ InProfile.SourceBoneName + EString("' does not exist in skeleton '")
						+ SkeletonName + EString("'.");
					return FALSE;
				}
			}
		}
		return TRUE;
	}

	BOOL32 FClipDocument::CommitSourceText(const EString& InJsonText, EString& OutError)
	{
		TArray<TArray<FAnimNotifyEvent>> NewNotifies;
		TArray<TArray<EFloatAnimationCurve>> NewFloatCurves;
		TArray<TArray<EString>> NewTags;
		TArray<FAnimationRootMotionProfile> NewRootMotions;
		if (!ParseNotifies(InJsonText, NewNotifies, NewFloatCurves, NewTags, NewRootMotions, OutError))
		{
			LastError = OutError;
			return FALSE;
		}
		for (INT32 ClipIndex = 0; ClipIndex < NewRootMotions.Num(); ClipIndex++)
		{
			if (!ValidateRootMotion(ClipIndex, NewRootMotions[ClipIndex], OutError))
			{
				LastError = OutError;
				return FALSE;
			}
		}
		m_DraftNotifies = NewNotifies;
		m_DraftFloatCurves = NewFloatCurves;
		m_DraftTags = NewTags;
		m_DraftRootMotions = NewRootMotions;
		DraftJson = InJsonText;
		LastError = EString();
		RebuildDiagnostics();
		return TRUE;
	}

	BOOL32 FClipDocument::Apply(EString& OutError)
	{
		const ESkeletonAnimationAsset* NewAsset = nullptr;
		if (!EAnimationManager::GetManagerSingleton()->ApplySkeletonAnimationAsset(
			m_Asset, m_DraftNotifies, &m_DraftTags, &m_DraftFloatCurves, &m_DraftRootMotions, NewAsset, OutError))
		{
			LastError = OutError;
			return FALSE;
		}
		m_Asset = NewAsset;
		PublishedAsset = NewAsset;
		AppliedJson = DraftJson;
		LastError = EString();
		RebuildDiagnostics();
		return TRUE;
	}

	BOOL32 FClipDocument::Save(EString& OutError)
	{
		const ESkeletonAnimationAsset* NewAsset = nullptr;
		if (!EAnimationManager::GetManagerSingleton()->SaveSkeletonAnimationAssetCopyOnWrite(
			m_Asset, m_DraftNotifies, &m_DraftTags, &m_DraftFloatCurves, &m_DraftRootMotions, NewAsset, OutError))
		{
			LastError = OutError;
			return FALSE;
		}
		// The sidecar is the authoring source the FBX import reads. A failed sidecar write
		// leaves the PAsset valid, so report it as a warning instead of pretending the save
		// did not happen.
		EString SidecarError;
		if (!SaveFloatCurveSidecar(SidecarError))
		{
			PE_LOG_WARN(EString("Animation curves sidecar was not written: ") + SidecarError);
		}
		if (!SaveRootMotionSidecar(SidecarError))
		{
			PE_LOG_WARN(EString("Animation root motion sidecar was not written: ") + SidecarError);
		}
		m_Asset = NewAsset;
		PublishedAsset = NewAsset;
		BaselineJson = DraftJson;
		AppliedJson = DraftJson;
		LastError = EString();
		RebuildDiagnostics();
		return TRUE;
	}

	BOOL32 FClipDocument::Reimport(EString& OutError)
	{
		OutError = EString();
		FAssetImportSource Source;
		if (!EAssetSourceRegistry::Resolve(EAssetSourceFamilyType::ANIMATION, AssetName, Source))
		{
			OutError = EString("Animation asset is not registered in AssetSources: ") + AssetName;
			LastError = OutError;
			return FALSE;
		}
		const EString ImportFullPath = Source.ImportPath + Source.ImportName
			+ EString(PE_TEXT(".")) + Source.ImportFileType;
		if (!EAnimationManager::GetManagerSingleton()->ImportSkeletonAnimation(
			AssetName, ImportFullPath, EBaseSettings::ENGINE_ANIMATION_PATH
			, Source.SkeletonName, Source.RootBoneName, Source.ClipName
			, Source.bReduceAnimationKeys, Source.bQuantizeAnimationKeys
			, Source.Tags, Source.QuantizeBits, Source.bStripRootTranslation
			, Source.ImportBoneLODDepth, Source.SyncMarkers))
		{
			OutError = EString("Failed to re-import animation source: ") + ImportFullPath;
			LastError = OutError;
			return FALSE;
		}
		return Reload(OutError);
	}

	BOOL32 FClipDocument::Reload(EString& OutError)
	{
		const ESkeletonAnimationAsset* NewAsset = nullptr;
		if (!EAnimationManager::GetManagerSingleton()->ReloadSkeletonAnimationAsset(
			AssetDirectory, AssetName, NewAsset, OutError))
		{
			LastError = OutError;
			return FALSE;
		}
		const ESkeletonAnimation* Animation = (NewAsset ? NewAsset->GetStoragedResource() : nullptr);
		if (!Animation)
		{
			OutError = EString("Reloaded animation has no resource.");
			LastError = OutError;
			return FALSE;
		}
		m_Asset = NewAsset;
		PublishedAsset = NewAsset;
		m_DraftNotifies.SetNum(Animation->GetAnimationClipNum());
		m_DraftFloatCurves.SetNum(Animation->GetAnimationClipNum());
		m_DraftTags.SetNum(Animation->GetAnimationClipNum());
		m_DraftRootMotions.SetNum(Animation->GetAnimationClipNum());
		for (INT32 ClipIndex = 0; ClipIndex < Animation->GetAnimationClipNum(); ClipIndex++)
		{
			const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(ClipIndex);
			if (Clip)
			{
				m_DraftNotifies[ClipIndex] = Clip->Notifies;
				m_DraftFloatCurves[ClipIndex] = Clip->FloatCurves;
				m_DraftTags[ClipIndex] = Clip->Tags;
				m_DraftRootMotions[ClipIndex] = Clip->RootMotion;
			}
		}
		DraftJson = SerializeNotifies();
		BaselineJson = DraftJson;
		AppliedJson = DraftJson;
		Commands.Clear();
		Selection.Clear();
		RebuildDiagnostics();
		return TRUE;
	}

	BOOL32 FClipDocument::Discard(EString& OutError)
	{
		return Reload(OutError);
	}

	void FClipDocument::RefreshDerived()
	{
		TArray<TArray<FAnimNotifyEvent>> NewNotifies;
		TArray<TArray<EFloatAnimationCurve>> NewFloatCurves;
		TArray<TArray<EString>> NewTags;
		TArray<FAnimationRootMotionProfile> NewRootMotions;
		EString Error;
		if (!ParseNotifies(DraftJson, NewNotifies, NewFloatCurves, NewTags, NewRootMotions, Error))
		{
			LastError = Error;
			Diagnostics.Clear();
			Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_ERROR, Error, EString(), -1, -1
				, EString(), EEditorSelectionType::CLIP);
			return;
		}
		m_DraftNotifies = NewNotifies;
		m_DraftFloatCurves = NewFloatCurves;
		m_DraftTags = NewTags;
		m_DraftRootMotions = NewRootMotions;
		LastError = EString();
		RebuildDiagnostics();
	}

	void FClipDocument::RebuildDiagnostics()
	{
		Diagnostics.Clear();
		const ESkeletonAnimation* Animation = (m_Asset ? m_Asset->GetStoragedResource() : nullptr);
		if (!Animation)
		{
			Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_ERROR
				, EString("Animation asset has no parsed resource."), EString(), -1, -1
				, EString(), EEditorSelectionType::CLIP);
			return;
		}
		for (INT32 ClipIndex = 0; ClipIndex < Animation->GetAnimationClipNum(); ClipIndex++)
		{
			const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(ClipIndex);
			if (!Clip)
			{
				continue;
			}
			const FLOAT Duration = GetClipDurationSeconds(*Clip);
			if (ClipIndex < m_DraftRootMotions.Num())
			{
				EString RootMotionError;
				if (!ValidateRootMotion(ClipIndex, m_DraftRootMotions[ClipIndex], RootMotionError))
				{
					Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_ERROR, RootMotionError
						, Clip->ClipName, ClipIndex, -1, EString(), EEditorSelectionType::CLIP);
				}
			}
			TMap<EString, INT32> NotifyNames;
			const TArray<FAnimNotifyEvent>& Notifies = m_DraftNotifies[ClipIndex];
			for (INT32 NotifyIndex = 0; NotifyIndex < Notifies.Num(); NotifyIndex++)
			{
				const FAnimNotifyEvent& Notify = Notifies[NotifyIndex];
				if ((Notify.Time < 0.0f) || (Notify.Time > Duration))
				{
					Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_ERROR
						, EString("Notify is outside the clip range: ") + Notify.NotifyName
						, Notify.NotifyName, ClipIndex, NotifyIndex, EString()
						, EEditorSelectionType::NOTIFY);
				}
				if (Notify.NotifyClassName.Length() <= 0u)
				{
					Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_WARNING
						, EString("Notify has no class: ") + Notify.NotifyName
						, Notify.NotifyName, ClipIndex, NotifyIndex, EString()
						, EEditorSelectionType::NOTIFY);
				}
				else
				{
					BOOL32 bClassIsState = FALSE;
					if (EAnimNotifyRegistry::IsStateClass(Notify.NotifyClassName, bClassIsState) == FALSE)
					{
						Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_WARNING
							, EString("Notify class is not registered: ") + Notify.NotifyClassName
							, Notify.NotifyName, ClipIndex, NotifyIndex, EString()
							, EEditorSelectionType::NOTIFY);
					}
					else if ((Notify.bIsState != FALSE) != (bClassIsState != FALSE))
					{
						Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_WARNING
							, EString("Notify class kind does not match its State flag: ") + Notify.NotifyClassName
							, Notify.NotifyName, ClipIndex, NotifyIndex, EString()
							, EEditorSelectionType::NOTIFY);
					}
				}
				if (NotifyNames.ContainsKey(Notify.NotifyName))
				{
					Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_WARNING
						, EString("Duplicate notify name in clip: ") + Notify.NotifyName
						, Notify.NotifyName, ClipIndex, NotifyIndex, EString()
						, EEditorSelectionType::NOTIFY);
				}
				else
				{
					NotifyNames.Add(Notify.NotifyName, NotifyIndex);
				}
			}

			TMap<EName, INT32> FloatCurveNames;
			const TArray<EFloatAnimationCurve>& FloatCurves = m_DraftFloatCurves[ClipIndex];
			for (INT32 CurveIndex = 0; CurveIndex < FloatCurves.Num(); CurveIndex++)
			{
				const EFloatAnimationCurve& Curve = FloatCurves[CurveIndex];
				if (!Curve.IsValid())
				{
					Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_ERROR
						, EString("Float curve needs a name and at least one key.")
						, Curve.Name.ToString(), ClipIndex, CurveIndex, EString()
						, EEditorSelectionType::FLOAT_CURVE);
				}
				if (FloatCurveNames.ContainsKey(Curve.Name))
				{
					Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_WARNING
						, EString(PE_TEXT("Duplicate float curve name in clip: ")) + Curve.Name.ToString()
						, Curve.Name.ToString(), ClipIndex, CurveIndex, EString()
						, EEditorSelectionType::FLOAT_CURVE);
				}
				else
				{
					FloatCurveNames.Add(Curve.Name, CurveIndex);
				}
				for (INT32 KeyIndex = 0; KeyIndex < Curve.Keys.Num(); KeyIndex++)
				{
					const FLOAT KeySeconds = ((Clip) && (Clip->TicksPerSecond > 1.0e-3f))
						? (Curve.Keys[KeyIndex].Time / Clip->TicksPerSecond) : 0.0f;
					if ((KeySeconds < 0.0f) || (KeySeconds > Duration))
					{
						Diagnostics.Add(EEditorDiagnosticSeverity::DIAGNOSTIC_WARNING
							, EString(PE_TEXT("Float curve key is outside the clip range: ")) + Curve.Name.ToString()
							, Curve.Name.ToString(), ClipIndex, CurveIndex, EString()
							, EEditorSelectionType::FLOAT_CURVE);
					}
				}
			}
		}
	}

}

#endif
