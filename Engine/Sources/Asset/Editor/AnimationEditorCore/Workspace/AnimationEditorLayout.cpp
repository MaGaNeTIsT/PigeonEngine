#include <Editor/AnimationEditorCore/Workspace/AnimationEditorLayout.h>

#if ENGINE_EDITOR_ONLY

#include <IO/JsonConfigFile.h>
#include <Editor/EditorUi.h>

namespace PigeonEngine
{
	namespace
	{
		constexpr INT32 LayoutKindCount = static_cast<INT32>(EAnimationDocumentKind::MOTION_DATABASE) + 1;

		FAnimationLayoutState LayoutStates[LayoutKindCount];
		UINT32 DirtyKindMask = 0u;
		BOOL32 bInitialized = FALSE;

		INT32 ToIndex(EAnimationDocumentKind InKind)
		{
			const INT32 Index = static_cast<INT32>(InKind);
			return ((Index >= 0) && (Index < LayoutKindCount)) ? Index : 0;
		}

		EString KindName(EAnimationDocumentKind InKind)
		{
			switch (InKind)
			{
			case EAnimationDocumentKind::CLIP: return EString("Clip");
			case EAnimationDocumentKind::MONTAGE: return EString("Montage");
			case EAnimationDocumentKind::NOTIFY: return EString("Notify");
			case EAnimationDocumentKind::SLOT_GROUP: return EString("SlotGroup");
			case EAnimationDocumentKind::ANIM_GRAPH: return EString("AnimGraph");
			case EAnimationDocumentKind::BLEND_SPACE: return EString("BlendSpace");
			case EAnimationDocumentKind::RETARGET: return EString("Retarget");
			case EAnimationDocumentKind::MOTION_DATABASE: return EString("MotionDatabase");
			default: return EString("None");
			}
		}

		EString MakeKey(EAnimationDocumentKind InKind, const CHAR* InField)
		{
			return KindName(InKind) + EString(".") + EString(InField);
		}

		EJsonConfigFile& Config()
		{
			static EJsonConfigFile Instance(PE_TEXT("AnimationEditorLayout"));
			return Instance;
		}
	}

	namespace EAnimationEditorLayout
	{
		FAnimationLayoutState GetDefaultState(EAnimationDocumentKind InKind)
		{
			FAnimationLayoutState Defaults;
			switch (InKind)
			{
			case EAnimationDocumentKind::CLIP:
				Defaults.LeftRatio = 0.18f;
				Defaults.RightRatio = 0.27f;
				Defaults.BottomRatio = 0.30f;
				break;
			case EAnimationDocumentKind::MONTAGE:
				Defaults.LeftRatio = 0.18f;
				Defaults.RightRatio = 0.27f;
				Defaults.BottomRatio = 0.28f;
				break;
			case EAnimationDocumentKind::BLEND_SPACE:
				Defaults.LeftRatio = 0.26f;
				Defaults.RightRatio = 0.30f;
				Defaults.BottomRatio = 0.18f;
				Defaults.bBottomOpen = FALSE;
				break;
			case EAnimationDocumentKind::ANIM_GRAPH:
				Defaults.LeftRatio = 0.18f;
				Defaults.RightRatio = 0.34f;
				Defaults.BottomRatio = 0.18f;
				Defaults.bBottomOpen = FALSE;
				break;
			case EAnimationDocumentKind::RETARGET:
				Defaults.LeftRatio = 0.38f;
				Defaults.RightRatio = 0.0f;
				Defaults.BottomRatio = 0.20f;
				Defaults.bBottomOpen = FALSE;
				break;
			case EAnimationDocumentKind::MOTION_DATABASE:
				Defaults.LeftRatio = 0.42f;
				Defaults.RightRatio = 0.0f;
				Defaults.BottomRatio = 0.0f;
				Defaults.bBottomOpen = FALSE;
				break;
			default:
				Defaults.LeftRatio = 0.0f;
				Defaults.RightRatio = 0.0f;
				Defaults.BottomRatio = 0.0f;
				Defaults.bLeftOpen = FALSE;
				Defaults.bRightOpen = FALSE;
				Defaults.bBottomOpen = FALSE;
				break;
			}
			return Defaults;
		}

		void Initialize()
		{
			if (bInitialized != FALSE)
			{
				return;
			}
			for (INT32 KindIndex = 0; KindIndex < LayoutKindCount; KindIndex++)
			{
				const EAnimationDocumentKind Kind = static_cast<EAnimationDocumentKind>(KindIndex);
				const FAnimationLayoutState Defaults = GetDefaultState(Kind);
				Config().AddFloat(MakeKey(Kind, "LeftRatio"), Defaults.LeftRatio);
				Config().AddFloat(MakeKey(Kind, "RightRatio"), Defaults.RightRatio);
				Config().AddFloat(MakeKey(Kind, "BottomRatio"), Defaults.BottomRatio);
				Config().AddFloat(MakeKey(Kind, "EditorPreviewRatio"), Defaults.EditorPreviewRatio);
				Config().AddBool(MakeKey(Kind, "LeftOpen"), Defaults.bLeftOpen);
				Config().AddBool(MakeKey(Kind, "RightOpen"), Defaults.bRightOpen);
				Config().AddBool(MakeKey(Kind, "BottomOpen"), Defaults.bBottomOpen);
			}
			Config().Load();
			for (INT32 KindIndex = 0; KindIndex < LayoutKindCount; KindIndex++)
			{
				const EAnimationDocumentKind Kind = static_cast<EAnimationDocumentKind>(KindIndex);
				FAnimationLayoutState& State = LayoutStates[KindIndex];
				State.LeftRatio = Config().GetFloat(MakeKey(Kind, "LeftRatio"));
				State.RightRatio = Config().GetFloat(MakeKey(Kind, "RightRatio"));
				State.BottomRatio = Config().GetFloat(MakeKey(Kind, "BottomRatio"));
				State.EditorPreviewRatio = Config().GetFloat(MakeKey(Kind, "EditorPreviewRatio"));
				State.bLeftOpen = Config().GetBool(MakeKey(Kind, "LeftOpen"));
				State.bRightOpen = Config().GetBool(MakeKey(Kind, "RightOpen"));
				State.bBottomOpen = Config().GetBool(MakeKey(Kind, "BottomOpen"));
				State.bPreviewFocused = FALSE;
			}
			bInitialized = TRUE;
		}

		FAnimationLayoutState& State(EAnimationDocumentKind InKind)
		{
			return LayoutStates[ToIndex(InKind)];
		}

		const FAnimationLayoutState& GetState(EAnimationDocumentKind InKind)
		{
			return LayoutStates[ToIndex(InKind)];
		}

		BOOL32 HasLayout(EAnimationDocumentKind InKind)
		{
			return (HasPreview(InKind) && (InKind != EAnimationDocumentKind::NOTIFY)
				&& (InKind != EAnimationDocumentKind::SLOT_GROUP)) ? TRUE : FALSE;
		}

		BOOL32 HasPreview(EAnimationDocumentKind InKind)
		{
			switch (InKind)
			{
			case EAnimationDocumentKind::CLIP:
			case EAnimationDocumentKind::MONTAGE:
			case EAnimationDocumentKind::ANIM_GRAPH:
			case EAnimationDocumentKind::BLEND_SPACE:
			case EAnimationDocumentKind::RETARGET:
			case EAnimationDocumentKind::MOTION_DATABASE:
				return TRUE;
			default:
				return FALSE;
			}
		}

		EAnimationLayoutMode GetMode(EAnimationDocumentKind InKind)
		{
			return (InKind == EAnimationDocumentKind::ANIM_GRAPH)
				? EAnimationLayoutMode::EDITOR_PRIMARY : EAnimationLayoutMode::PREVIEW_PRIMARY;
		}

		BOOL32 HasLeftPane(EAnimationDocumentKind InKind)
		{
			return HasLayout(InKind);
		}

		BOOL32 HasRightPane(EAnimationDocumentKind InKind)
		{
			switch (InKind)
			{
			case EAnimationDocumentKind::CLIP:
			case EAnimationDocumentKind::MONTAGE:
			case EAnimationDocumentKind::ANIM_GRAPH:
			case EAnimationDocumentKind::BLEND_SPACE:
				return TRUE;
			default:
				return FALSE;
			}
		}

		BOOL32 HasBottomPane(EAnimationDocumentKind InKind)
		{
			switch (InKind)
			{
			case EAnimationDocumentKind::CLIP:
			case EAnimationDocumentKind::MONTAGE:
			case EAnimationDocumentKind::ANIM_GRAPH:
			case EAnimationDocumentKind::BLEND_SPACE:
			case EAnimationDocumentKind::RETARGET:
				return TRUE;
			default:
				return FALSE;
			}
		}

		FAnimationLayoutMetrics Resolve(EAnimationDocumentKind InKind, FLOAT InWidth, FLOAT InHeight)
		{
			FAnimationLayoutMetrics Metrics;
			Metrics.TotalWidth = EMath::Max(InWidth, 64.0f);
			Metrics.TotalHeight = EMath::Max(InHeight, 64.0f);
			const FAnimationLayoutState& State = GetState(InKind);

			const BOOL32 bFocus = State.bPreviewFocused;
			Metrics.bPreviewFocused = bFocus;
			const BOOL32 bLeft = (bFocus == FALSE) && (HasLeftPane(InKind) != FALSE) && (State.bLeftOpen != FALSE);
			const BOOL32 bRight = (bFocus == FALSE) && (HasRightPane(InKind) != FALSE) && (State.bRightOpen != FALSE);
			const BOOL32 bBottom = (bFocus == FALSE) && (HasBottomPane(InKind) != FALSE) && (State.bBottomOpen != FALSE);
			Metrics.bLeftVisible = bLeft;
			Metrics.bRightVisible = bRight;
			Metrics.bBottomVisible = bBottom;

			const FLOAT VerticalCost = FEditorSplitter::GetVerticalCost();
			const FLOAT HorizontalCost = FEditorSplitter::GetCost();
			FLOAT RemainingWidth = Metrics.TotalWidth;

			if (bLeft != FALSE)
			{
				const FLOAT MaxLeft = EMath::Max(180.0f, Metrics.TotalWidth * 0.40f);
				FLOAT LeftWidth = EMath::Clamp(Metrics.TotalWidth * State.LeftRatio, 180.0f, MaxLeft);
				const FLOAT ReservedRight = ((bRight != FALSE) ? (240.0f + VerticalCost) : 0.0f);
				LeftWidth = EMath::Min(LeftWidth
					, EMath::Max(0.0f, RemainingWidth - 120.0f - VerticalCost - ReservedRight));
				Metrics.LeftWidth = LeftWidth;
				RemainingWidth = EMath::Max(0.0f, RemainingWidth - LeftWidth - VerticalCost);
			}
			if (bRight != FALSE)
			{
				const FLOAT MaxRight = EMath::Max(240.0f, Metrics.TotalWidth * 0.55f);
				FLOAT RightWidth = EMath::Clamp(Metrics.TotalWidth * State.RightRatio, 240.0f, MaxRight);
				RightWidth = EMath::Min(RightWidth
					, EMath::Max(0.0f, RemainingWidth - 120.0f - VerticalCost));
				Metrics.RightWidth = RightWidth;
				RemainingWidth = EMath::Max(0.0f, RemainingWidth - RightWidth - VerticalCost);
			}
			Metrics.CenterWidth = EMath::Max(RemainingWidth, 64.0f);

			if (bBottom != FALSE)
			{
				const FLOAT MaxBottom = EMath::Max(0.0f
					, Metrics.TotalHeight - 120.0f - HorizontalCost);
				const FLOAT MinBottom = EMath::Min(120.0f, MaxBottom);
				Metrics.BottomHeight = EMath::Clamp(Metrics.TotalHeight * State.BottomRatio
					, MinBottom, MaxBottom);
				Metrics.ContentHeight = EMath::Max(0.0f
					, Metrics.TotalHeight - Metrics.BottomHeight - HorizontalCost);
			}
			else
			{
				Metrics.ContentHeight = Metrics.TotalHeight;
			}

			Metrics.RightPreviewHeight = Metrics.ContentHeight;
			Metrics.RightInspectorHeight = 0.0f;
			if ((bRight != FALSE) && (GetMode(InKind) == EAnimationLayoutMode::EDITOR_PRIMARY))
			{
				const FLOAT MaxPreview = EMath::Max(0.0f
					, Metrics.ContentHeight - 100.0f - HorizontalCost);
				const FLOAT MinPreview = EMath::Min(160.0f, MaxPreview);
				Metrics.RightPreviewHeight = EMath::Clamp(Metrics.ContentHeight * State.EditorPreviewRatio
					, MinPreview, MaxPreview);
				Metrics.RightInspectorHeight = EMath::Max(0.0f
					, Metrics.ContentHeight - Metrics.RightPreviewHeight - HorizontalCost);
			}
			return Metrics;
		}

		void MarkChanged(EAnimationDocumentKind InKind)
		{
			DirtyKindMask |= (1u << ToIndex(InKind));
		}

		void Reset(EAnimationDocumentKind InKind)
		{
			LayoutStates[ToIndex(InKind)] = GetDefaultState(InKind);
			MarkChanged(InKind);
		}

		void ResetAll()
		{
			for (INT32 KindIndex = 0; KindIndex < LayoutKindCount; KindIndex++)
			{
				LayoutStates[KindIndex] = GetDefaultState(static_cast<EAnimationDocumentKind>(KindIndex));
			}
			DirtyKindMask = 0xFFFFFFFFu;
		}

		void SaveIfDirty(BOOL32 bCanSave)
		{
			if ((bCanSave == FALSE) || (DirtyKindMask == 0u))
			{
				return;
			}
			for (INT32 KindIndex = 0; KindIndex < LayoutKindCount; KindIndex++)
			{
				if ((DirtyKindMask & (1u << KindIndex)) == 0u)
				{
					continue;
				}
				const EAnimationDocumentKind Kind = static_cast<EAnimationDocumentKind>(KindIndex);
				const FAnimationLayoutState& State = LayoutStates[KindIndex];
				Config().SetFloat(MakeKey(Kind, "LeftRatio"), State.LeftRatio);
				Config().SetFloat(MakeKey(Kind, "RightRatio"), State.RightRatio);
				Config().SetFloat(MakeKey(Kind, "BottomRatio"), State.BottomRatio);
				Config().SetFloat(MakeKey(Kind, "EditorPreviewRatio"), State.EditorPreviewRatio);
				Config().SetBool(MakeKey(Kind, "LeftOpen"), State.bLeftOpen);
				Config().SetBool(MakeKey(Kind, "RightOpen"), State.bRightOpen);
				Config().SetBool(MakeKey(Kind, "BottomOpen"), State.bBottomOpen);
			}
			DirtyKindMask = 0u;
		}

		void TogglePreviewFocus(EAnimationDocumentKind InKind)
		{
			if (HasPreview(InKind) == FALSE)
			{
				return;
			}
			FAnimationLayoutState& State = LayoutStates[ToIndex(InKind)];
			State.bPreviewFocused = (State.bPreviewFocused != FALSE) ? FALSE : TRUE;
		}

		void ClearPreviewFocus(EAnimationDocumentKind InKind)
		{
			LayoutStates[ToIndex(InKind)].bPreviewFocused = FALSE;
		}

		BOOL32 IsFocused(EAnimationDocumentKind InKind)
		{
			return LayoutStates[ToIndex(InKind)].bPreviewFocused;
		}
	}
}

#endif
