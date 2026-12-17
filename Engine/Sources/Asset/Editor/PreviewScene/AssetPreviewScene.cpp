#include "AssetPreviewScene.h"

#if ENGINE_EDITOR_ONLY

#include <Animation/Runtime/AnimInstance.h>
#include <Animation/Runtime/AnimationClipPlayer.h>
#include <Animation/Runtime/AnimationMontage.h>
#include <Animation/Core/AnimationPose.h>
#include <Animation/Core/SkeletonBinding.h>
#include <Animation/Graph/AnimationStateMachine.h>
#include <Animation/Core/AnimationPoseMath.h>

#include <cmath>
#include <cfloat>

#include <AnimationAsset/AnimationAsset.h>
#include <Development/Profiler.h>
#include <MeshAsset/MeshAsset.h>
#include <SkeletonAsset/SkeletonAsset.h>
#include <Asset/AssetSourceRegistry.h>
#include <PigeonBase/Object/Actor.h>
#include <PigeonBase/Object/Component/CameraAndLight/CameraComponent.h>
#include <PigeonBase/Object/Component/Primitive/StaticMeshComponent.h>
#include <PigeonBase/Object/Component/Primitive/SkeletalMeshComponent.h>
#include <Editor/Asset/PreviewWorld.h>
#include <Main/MainManager.h>
#include <Development/GPUProfiler.h>
#include <RHI/IRRHIDevice.h>
#include <RHI/IRCommandList.h>
#include <RenderCore/Renderer/SceneRenderer.h>
#include <RenderCore/RenderProxy/ViewProxy.h>
#include <ShaderAsset/ShaderAsset.h>
#include <Shader/ShaderAssetBinding.h>
#include <Shader/ShaderParameter.h>
#include <imGUI/Headers/imGUIManager.h>

namespace PigeonEngine
{

	struct EAssetPreviewScene::FPreviewRetargetSourceState
	{
		const ESkeleton*			Skeleton = nullptr;
		const ESkeletonAnimation*	Animation = nullptr;
		ESkeletonBinding		Binding;
		EAnimationClipPlayer	Player;
		FAnimPose				Pose;
		const ESkeleton*		LastInjectedSkeleton = nullptr;
		const ESkeletonAnimationClip*	LastInjectedClip = nullptr;
		FLOAT					LastInjectedTime = -1.0f;
		BOOL32					bInjected = FALSE;
		BOOL32					bPlaying = TRUE;
		FLOAT					Rate = 1.0f;
	};

	namespace
	{
		FLOAT PreviewDistancePointToSegment(const ImVec2& InPoint, const ImVec2& InA, const ImVec2& InB)
		{
			const FLOAT ABX = InB.x - InA.x;
			const FLOAT ABY = InB.y - InA.y;
			const FLOAT LengthSq = ABX * ABX + ABY * ABY;
			if (LengthSq <= 1.0e-6f)
			{
				const FLOAT DX = InPoint.x - InA.x;
				const FLOAT DY = InPoint.y - InA.y;
				return EMath::Sqrt(DX * DX + DY * DY);
			}
			const FLOAT T = EMath::Clamp(((InPoint.x - InA.x) * ABX + (InPoint.y - InA.y) * ABY) / LengthSq
				, 0.0f, 1.0f);
			const FLOAT ClosestX = InA.x + ABX * T;
			const FLOAT ClosestY = InA.y + ABY * T;
			const FLOAT DX = InPoint.x - ClosestX;
			const FLOAT DY = InPoint.y - ClosestY;
			return EMath::Sqrt(DX * DX + DY * DY);
		}
	}
	namespace
	{
		// Framing: the distance is a multiple of the largest world extent, so every asset fills
		// the same portion of the viewport regardless of its authored scale. The camera's clip
		// planes scale with that distance as well: the world default near plane (5) is far
		// outside a metre-scale character and would clip it completely.
		PE_CONSTEXPR_STATIC const FLOAT PreviewCameraDistanceExtentScale = 3.0f;
		PE_CONSTEXPR_STATIC const FLOAT PreviewCameraNearRatio = 0.01f;
		PE_CONSTEXPR_STATIC const FLOAT PreviewCameraFarRatio = 10.0f;
		PE_CONSTEXPR_STATIC const FLOAT PreviewCameraHeightScale = 0.35f;

		class RAssetPreviewSceneRenderer final : public RSceneRenderer
		{
		public:
			// The preview is an offscreen renderer: the base frame records every pass into its
			// own output target, and the editor samples that target. The renderer owns the
			// target's size and lifetime, so the preview only has to state the output kind.
			void RenderPreview_RenderThread()
			{
				IRRHIDevice* RenderDevice = EMainManager::GetManagerSingleton()->GetRenderDevice();
				if (!RenderDevice)
				{
					return;
				}

				FRendererOutputDescription Output;
				Output.Type = RRendererOutputType::RENDERER_OUTPUT_OFFSCREEN;
				SetOutputDescription(Output);

				// Build this preview's views and targets before recording, then run the same
				// frame the window renderer runs. Its window-only stages are gated by the
				// output kind, so an offscreen frame records no swap chain or ImGui work.
				InitNewFrame();
				Render();

				PreviewTextureId = ImTextureID_Invalid;
				if (IRRHITexture* OutputTexture = GetOutputColorTexture())
				{
					PreviewTextureId = EngineTextureToImgui(OutputTexture);
				}
			}

			ImTextureID GetTextureId() const
			{
				return PreviewTextureId;
			}

		private:
			ImTextureID	PreviewTextureId = ImTextureID_Invalid;
		};

	}

	EAssetPreviewScene::~EAssetPreviewScene()
	{
		Shutdown();
	}

	void EAssetPreviewScene::Initialize(const EString& InDebugLabel, const Vector3& InZoneOrigin)
	{
		m_DebugLabel = InDebugLabel;
		m_ZoneOrigin = InZoneOrigin;
		if (!m_PreviewRenderer)
		{
			RAssetPreviewSceneRenderer* PreviewRenderer = new RAssetPreviewSceneRenderer();
			PreviewRenderer->SetManageDebugWireframe(FALSE);
			PreviewRenderer->SetRenderDebugWireframe(FALSE);
			PreviewRenderer->Initialize();
			m_PreviewRenderer = PreviewRenderer;
		}
		if (!m_PreviewWorld)
		{
			m_PreviewWorld = new PPreviewWorld();
			m_PreviewWorld->BindRenderScene(m_PreviewRenderer->GetRenderScene());
			m_PreviewWorld->Init();
		}
		m_Initialized = TRUE;
		EnsureCameraActor();
		// From here on the render thread records this preview's frame. Registration is what
		// puts it in the frame at all: nothing else knows the preview world exists.
		EMainManager::GetManagerSingleton()->RegisterFrameRenderer(this);
	}

	void EAssetPreviewScene::Shutdown()
	{
		// Unregistered first, so the frame callbacks can never reach a renderer that is about
		// to be deleted. The calls run either between frames (editor closing) or after the
		// render thread stopped (engine shutdown), so neither can race this.
		EMainManager::GetManagerSingleton()->UnregisterFrameRenderer(this);
		if (m_RetargetSource)
		{
			delete m_RetargetSource;
			m_RetargetSource = nullptr;
		}
		ClearPreviewRetargetSourcePose();
		DestroyPreviewActor();
		if (m_CameraActor)
		{
			m_CameraActor->Destroy();
			m_CameraActor = nullptr;
			m_CameraComponent = nullptr;
		}
		if (m_PreviewWorld)
		{
			m_PreviewWorld->Destroy();
			m_PreviewWorld = nullptr;
		}
		if (m_PreviewRenderer)
		{
			m_PreviewRenderer->InitNewFrame();
			m_PreviewRenderer->ShutDown();
			delete m_PreviewRenderer;
			m_PreviewRenderer = nullptr;
		}
		m_StaticMeshAsset = nullptr;
		m_SkinnedMeshAsset = nullptr;
		m_SkeletonAsset = nullptr;
		m_AnimationClip = nullptr;
		m_Initialized = FALSE;
	}

	void EAssetPreviewScene::UpdateViewportSize(UINT32 InWidth, UINT32 InHeight)
	{
		m_ViewportWidth = EMath::Max(InWidth, 64u);
		m_ViewportHeight = EMath::Max(InHeight, 64u);
		EnsureCameraActor();
		if (m_CameraComponent)
		{
			m_CameraComponent->SetViewport(0.0f, 0.0f, static_cast<FLOAT>(m_ViewportWidth), static_cast<FLOAT>(m_ViewportHeight));
		}
	}

	void EAssetPreviewScene::Tick(FLOAT InDeltaSeconds)
	{
		if (!m_Initialized)
		{
			return;
		}

		if (m_bCameraFramingPending != FALSE)
		{
			// A mesh resource may become valid after the component bind; retry framing instead
			// of leaving the camera at its default distance.
			UpdatePreviewPlacement();
		}
		EnsureCameraActor();
		if (m_AutoRotate)
		{
			m_OrbitRadians += InDeltaSeconds * 0.6f;
		}
		UpdateCameraTransform();
		if (m_PreviewWorld)
		{
			const FLOAT PreviousPlaybackTime = m_PlaybackTimeSeconds;
			// Advance and sample the optional RetargetPose source clip before the world tick,
			// so the target instance evaluates the graph against this frame's source pose.
			if ((m_RetargetSource) && (m_SkeletalMeshComponent)
				&& (m_RetargetSource->Skeleton) && (m_RetargetSource->Binding.IsValid())
				&& (m_RetargetSource->Player.GetClip()))
			{
				FPreviewRetargetSourceState& Source = *m_RetargetSource;
				if (Source.bPlaying != FALSE)
				{
					Source.Player.Advance(InDeltaSeconds);
				}
				const FLOAT SourceTime = Source.Player.GetPositionSeconds();
				if ((Source.bInjected == FALSE) || (Source.LastInjectedSkeleton != Source.Skeleton)
					|| (Source.LastInjectedClip != Source.Player.GetClip())
					|| (Source.LastInjectedTime != SourceTime))
				{
					Source.Pose.ResetToDefault(*Source.Skeleton);
					Source.Pose.bValid = TRUE;
					if (Source.Player.Evaluate(Source.Binding, Source.Pose, FALSE) != FALSE)
					{
						m_SkeletalMeshComponent->SetRetargetSourcePose(Source.Skeleton, Source.Pose);
						Source.LastInjectedSkeleton = Source.Skeleton;
						Source.LastInjectedClip = Source.Player.GetClip();
						Source.LastInjectedTime = SourceTime;
						Source.bInjected = TRUE;
					}
				}
			}
			// The skeletal component ticks here and runs EAnimInstance::Update. The component
			// marks the bone pool dirty itself, so the preview no longer samples the clip or
			// rebuilds the pool in this function.
			m_PreviewWorld->Tick(InDeltaSeconds);
			if (m_PreviewActor)
			{
				if (m_PreviewRootMotion == FALSE)
				{
					// Root motion is consumed during the world tick; keep the framed actor fixed.
					m_PreviewActor->SetActorLocation(m_PreviewActorRestLocation);
					m_PreviewActor->SetActorRotation(Quaternion::Identity());
					m_RootMotionCameraOffset = Vector3::Zero();
				}
			}
			if (m_SkeletalMeshComponent)
			{
				if (m_bMontageMode != FALSE)
				{
					const EAnimMontageInstance* MontageInstance = m_SkeletalMeshComponent->GetMontageInstance();
					if (MontageInstance)
					{
						m_PlaybackTimeSeconds = MontageInstance->GetClipPlayer().GetPositionSeconds();
					}
				}
				else
				{
					const EAnimInstance* AnimInstance = m_SkeletalMeshComponent->GetAnimInstance();
					if (AnimInstance)
					{
						m_PlaybackTimeSeconds = AnimInstance->GetPositionSeconds();
					}
				}
			}
			if ((m_PreviewRootMotion != FALSE) && (m_PreviewActor))
			{
				if ((PreviousPlaybackTime > 0.0f) && (m_PlaybackTimeSeconds + 1.0e-4f < PreviousPlaybackTime))
				{
					// A loop wrapped: restart the preview root segment from the zone origin.
					ResetPreviewActorMotion();
				}
				else
				{
					m_RootMotionCameraOffset = m_PreviewActor->GetActorLocation() - m_PreviewActorRestLocation;
					UpdateCameraTransform();
				}
			}
		}
		// The recording itself happens on the render thread; this only publishes that this
		// frame has something to record. A panel that stops ticking (closed) costs one more
		// frame, which RenderFrame consumes.
		m_bRenderRequested = ((m_PreviewRenderer != nullptr) && (GetPreviewMeshResource() != nullptr)) ? TRUE : FALSE;
	}

	void EAssetPreviewScene::PublishFrameCommands()
	{
		if ((!m_bRenderRequested) || (!m_PreviewRenderer))
		{
			return;
		}
		// The preview scene is double buffered like the main one, and this is the only reader
		// it has: flipping at the same boundary is what makes what Tick queued visible to the
		// render thread in this frame.
		if (RScene* PreviewScene = m_PreviewRenderer->GetRenderScene())
		{
			PreviewScene->SwapCommandSlots();
		}
	}

	void EAssetPreviewScene::RenderFrame()
	{
		if ((!m_bRenderRequested) || (!m_PreviewRenderer))
		{
			return;
		}
		// Cleared on this side: one published frame is one recorded frame.
		m_bRenderRequested = FALSE;
		static_cast<RAssetPreviewSceneRenderer*>(m_PreviewRenderer)->RenderPreview_RenderThread();
	}

	void EAssetPreviewScene::SetStaticMesh(const EStaticMeshAsset* InStaticMeshAsset)
	{
		if ((m_StaticMeshAsset == InStaticMeshAsset) && (!m_SkinnedMeshAsset))
		{
			return;
		}
		m_StaticMeshAsset = InStaticMeshAsset;
		m_SkinnedMeshAsset = nullptr;
		m_SkeletonAsset = nullptr;
		m_PreviewMeshRotation = Quaternion::Identity();
		m_LastPreviewRotationRevision = 0u;
		m_AnimationAsset = nullptr;
		m_AnimationClipIndex = -1;
		m_AnimationClip = nullptr;
		m_bCameraFramingPending = TRUE;
		ResetPlayback();
		RecreatePreviewActor();
	}

	void EAssetPreviewScene::SetSkinnedMesh(const ESkinnedMeshAsset* InSkinnedMeshAsset, const ESkeletonAsset* InSkeletonAsset)
	{
		if ((m_SkinnedMeshAsset == InSkinnedMeshAsset) && (m_SkeletonAsset == InSkeletonAsset)
			&& (!m_StaticMeshAsset))
		{
			if (InSkeletonAsset)
			{
				const UINT64 Revision = EAssetSourceRegistry::GetPreviewRotationRevision(InSkeletonAsset->GetAssetName());
				if (Revision != m_LastPreviewRotationRevision)
				{
					m_LastPreviewRotationRevision = Revision;
					SetPreviewRotation(EAssetSourceRegistry::GetPreviewRotation(InSkeletonAsset->GetAssetName()));
				}
			}
			return;
		}
		const Quaternion PreviewRotation = (InSkeletonAsset
			? EAssetSourceRegistry::GetPreviewRotation(InSkeletonAsset->GetAssetName())
			: Quaternion::Identity());
		m_StaticMeshAsset = nullptr;
		m_SkinnedMeshAsset = InSkinnedMeshAsset;
		m_SkeletonAsset = InSkeletonAsset;
		m_PreviewMeshRotation = PreviewRotation;
		m_LastPreviewRotationRevision = (InSkeletonAsset
			? EAssetSourceRegistry::GetPreviewRotationRevision(InSkeletonAsset->GetAssetName()) : 0u);
		m_bCameraFramingPending = TRUE;
		ResetPlayback();
		RecreatePreviewActor();
	}

	Quaternion EAssetPreviewScene::GetPreviewRotation() const
	{
		return m_PreviewMeshRotation;
	}

	void EAssetPreviewScene::RefreshPreviewRotationFromRegistry()
	{
		if (!m_SkeletonAsset)
		{
			return;
		}
		const UINT64 Revision = EAssetSourceRegistry::GetPreviewRotationRevision(
			m_SkeletonAsset->GetAssetName());
		if (Revision == m_LastPreviewRotationRevision)
		{
			return;
		}
		m_LastPreviewRotationRevision = Revision;
		SetPreviewRotation(EAssetSourceRegistry::GetPreviewRotation(m_SkeletonAsset->GetAssetName()));
	}

	void EAssetPreviewScene::SetPreviewRotation(const Quaternion& InRotation)
	{
		const FLOAT Length = EMath::Sqrt((InRotation.x * InRotation.x) + (InRotation.y * InRotation.y)
			+ (InRotation.z * InRotation.z) + (InRotation.w * InRotation.w));
		if ((!EMath::IsFinite(Length)) || (Length <= 1.0e-5f))
		{
			return;
		}
		const Quaternion Rotation = Quaternion::Normalize(InRotation);
		const FLOAT Dot = (Rotation.x * m_PreviewMeshRotation.x) + (Rotation.y * m_PreviewMeshRotation.y)
			+ (Rotation.z * m_PreviewMeshRotation.z) + (Rotation.w * m_PreviewMeshRotation.w);
		if (EMath::Abs(Dot) > 0.999999f)
		{
			return;
		}
		m_PreviewMeshRotation = Rotation;
		if (m_SkeletalMeshComponent)
		{
			m_SkeletalMeshComponent->SetComponentRotation(m_PreviewMeshRotation);
			UpdatePreviewPlacement();
		}
	}

	void EAssetPreviewScene::SetAnimationAsset(const ESkeletonAnimationAsset* InAnimationAsset, INT32 InAnimationClipIndex)
	{
		const BOOL32 bWasMontage = m_bMontageMode;
		if (m_bMontageMode != FALSE)
		{
			if (m_SkeletalMeshComponent)
			{
				m_SkeletalMeshComponent->StopMontage(0.0f);
			}
			m_bMontageMode = FALSE;
			m_Montage = nullptr;
			m_MontageSectionName = EString();
		}
		if ((bWasMontage == FALSE) && (m_AnimationAsset == InAnimationAsset)
			&& (m_AnimationClipIndex == InAnimationClipIndex))
		{
			return;
		}
		m_AnimationAsset = InAnimationAsset;
		m_AnimationClipIndex = InAnimationClipIndex;
		m_AnimationClip = nullptr;
		const ESkeletonAnimation* Animation = (InAnimationAsset ? InAnimationAsset->GetStoragedResource() : nullptr);
		if ((Animation) && (InAnimationClipIndex >= 0) && (InAnimationClipIndex < Animation->GetAnimationClipNum()))
		{
			m_AnimationClip = Animation->GetAnimationClip(InAnimationClipIndex);
		}
		ResetPlayback();
		BindPreviewAnimation();
	}

	void EAssetPreviewScene::SetMontage(const EAnimMontage* InMontage
		, const ESkeletonAnimationAsset* InAnimationAsset, const EString& InSectionName)
	{
		if ((!InMontage) || (!InAnimationAsset))
		{
			ClearMontage();
			return;
		}
		const BOOL32 bSameSection = ((m_bMontageMode != FALSE)
			&& (m_AnimationAsset == InAnimationAsset)
			&& (m_MontageSectionName == InSectionName)) ? TRUE : FALSE;
		// The same draft pointer is submitted every frame; only section/asset changes or a
		// rebuilt montage pointer (an edit) should rebind.
		if ((bSameSection != FALSE) && (m_Montage == InMontage))
		{
			return;
		}
		// Editing a notify rebuilds the draft montage. Keep the playhead when the section is
		// unchanged; a real section switch starts at zero.
		if (bSameSection == FALSE)
		{
			m_PlaybackTimeSeconds = 0.0f;
		}
		m_bMontageMode = TRUE;
		m_Montage = InMontage;
		m_MontageSectionName = InSectionName;
		m_AnimationAsset = InAnimationAsset;
		m_AnimationClipIndex = -1;
		m_AnimationClip = nullptr;
		BindPreviewAnimation();
	}

	void EAssetPreviewScene::ClearMontage()
	{
		if (m_SkeletalMeshComponent)
		{
			m_SkeletalMeshComponent->StopMontage(0.0f);
		}
		m_bMontageMode = FALSE;
		m_Montage = nullptr;
		m_MontageSectionName = EString();
		m_PlaybackTimeSeconds = 0.0f;
	}

	BOOL8 EAssetPreviewScene::IsMontageMode()const
	{
		return m_bMontageMode;
	}

	EAnimStateMachineInstance* EAssetPreviewScene::GetGraphStateMachineInstance()const
	{
		if (!m_SkeletalMeshComponent)
		{
			return nullptr;
		}
		EAnimInstance* AnimInstance = m_SkeletalMeshComponent->GetAnimInstance();
		return (AnimInstance ? AnimInstance->GetGraphStateMachineInstance() : nullptr);
	}

	void EAssetPreviewScene::SetAnimGraph(const EAnimGraph* InGraph)
	{
		if ((!m_SkeletalMeshComponent) || (!InGraph))
		{
			return;
		}
		if (m_AnimationAsset)
		{
			m_SkeletalMeshComponent->SetAnimationAsset(m_AnimationAsset);
		}
		m_SkeletalMeshComponent->SetAnimGraph(InGraph);
		ResetPreviewActorMotion();
	}

	void EAssetPreviewScene::ClearAnimGraph()
	{
		if (m_SkeletalMeshComponent)
		{
			m_SkeletalMeshComponent->ClearAnimGraph();
			ResetPreviewActorMotion();
		}
	}

	BOOL32 EAssetPreviewScene::HasAnimGraph() const
	{
		const EAnimInstance* AnimInstance = (m_SkeletalMeshComponent
			? m_SkeletalMeshComponent->GetAnimInstance() : nullptr);
		return ((AnimInstance) && (AnimInstance->HasAnimGraph() != FALSE)) ? TRUE : FALSE;
	}

	void EAssetPreviewScene::SetPreviewSkeletonOverride(const EString& InSkeletonName, const ESkeleton* InSkeleton)
	{
		if (m_SkeletalMeshComponent)
		{
			m_SkeletalMeshComponent->SetPreviewSkeletonOverride(InSkeletonName, InSkeleton);
		}
	}

	void EAssetPreviewScene::SetPreviewRetargetOverride(const EString& InAssetName, const EAnimRetarget* InRetarget)
	{
		if (m_SkeletalMeshComponent)
		{
			m_SkeletalMeshComponent->SetPreviewRetargetOverride(InAssetName, InRetarget);
		}
	}

	void EAssetPreviewScene::SetPreviewAnimationOverride(const EString& InAssetName, const ESkeletonAnimation* InAnimation)
	{
		if (m_SkeletalMeshComponent)
		{
			m_SkeletalMeshComponent->SetPreviewAnimationOverride(InAssetName, InAnimation);
		}
	}

	void EAssetPreviewScene::ClearPreviewGraphOverrides()
	{
		if (m_SkeletalMeshComponent)
		{
			m_SkeletalMeshComponent->ClearPreviewGraphOverrides();
		}
	}

	void EAssetPreviewScene::SetPreviewRetargetSourcePose(const ESkeleton* InSkeleton, const FAnimPose& InPose)
	{
		if (m_SkeletalMeshComponent)
		{
			m_SkeletalMeshComponent->SetRetargetSourcePose(InSkeleton, InPose);
		}
	}

	void EAssetPreviewScene::ClearPreviewRetargetSourcePose()
	{
		if (m_SkeletalMeshComponent)
		{
			m_SkeletalMeshComponent->ClearRetargetSourcePose();
		}
	}

	void EAssetPreviewScene::SetPreviewRetargetSourceAnimation(const ESkeleton* InSourceSkeleton
		, const ESkeletonAnimation* InSourceAnimation, const EString& InClipName, FLOAT InTimeSeconds)
	{
		if ((!InSourceSkeleton) || (!InSourceAnimation))
		{
			ClearPreviewRetargetSourceAnimation();
			return;
		}
		INT32 ClipIndex = -1;
		if (!InSourceAnimation->GetAnimationClipMapping().FindValue(InClipName, ClipIndex))
		{
			ClearPreviewRetargetSourceAnimation();
			return;
		}
		const ESkeletonAnimationClip* Clip = InSourceAnimation->GetAnimationClip(ClipIndex);
		if (!Clip)
		{
			ClearPreviewRetargetSourceAnimation();
			return;
		}
		if (!m_RetargetSource)
		{
			m_RetargetSource = new FPreviewRetargetSourceState();
		}
		FPreviewRetargetSourceState& Source = *m_RetargetSource;
		Source = FPreviewRetargetSourceState();
		Source.Skeleton = InSourceSkeleton;
		Source.Animation = InSourceAnimation;
		if (!Source.Binding.Bind(InSourceSkeleton, InSourceAnimation))
		{
			delete m_RetargetSource;
			m_RetargetSource = nullptr;
			ClearPreviewRetargetSourcePose();
			return;
		}
		Source.Player.SetClip(Clip, ClipIndex);
		Source.Player.SetLoopMode(EAnimationLoopMode::ANIMATION_LOOP_REPEAT);
		Source.Player.SetPlayRate(Source.Rate);
		Source.Player.SetPositionSeconds(EMath::Max(InTimeSeconds, 0.0f));
		Source.bPlaying = TRUE;
		Source.Player.Play();
	}

	void EAssetPreviewScene::SetPreviewRetargetSourceTimeSeconds(FLOAT InTimeSeconds)
	{
		if (m_RetargetSource)
		{
			m_RetargetSource->Player.SetPositionSeconds(EMath::Max(InTimeSeconds, 0.0f));
		}
	}

	void EAssetPreviewScene::SetPreviewRetargetSourcePlaying(BOOL32 bInPlaying)
	{
		if (!m_RetargetSource)
		{
			return;
		}
		m_RetargetSource->bPlaying = (bInPlaying != FALSE) ? TRUE : FALSE;
		if (m_RetargetSource->bPlaying != FALSE)
		{
			m_RetargetSource->Player.Play();
		}
		else
		{
			m_RetargetSource->Player.Pause();
		}
	}

	void EAssetPreviewScene::SetPreviewRetargetSourceRate(FLOAT InRate)
	{
		if (!m_RetargetSource)
		{
			return;
		}
		m_RetargetSource->Rate = EMath::Max(InRate, 0.0f);
		m_RetargetSource->Player.SetPlayRate(m_RetargetSource->Rate);
	}

	void EAssetPreviewScene::ClearPreviewRetargetSourceAnimation()
	{
		const BOOL32 bHadSource = (m_RetargetSource ? TRUE : FALSE);
		delete m_RetargetSource;
		m_RetargetSource = nullptr;
		if (bHadSource != FALSE)
		{
			ClearPreviewRetargetSourcePose();
		}
	}

	BOOL32 EAssetPreviewScene::HasPreviewRetargetSourceAnimation() const
	{
		return ((m_RetargetSource) && (m_RetargetSource->Binding.IsValid())
			&& (m_RetargetSource->Player.GetClip())) ? TRUE : FALSE;
	}

	FLOAT EAssetPreviewScene::GetPreviewRetargetSourceDurationSeconds() const
	{
		return ((m_RetargetSource) && (m_RetargetSource->Player.GetClip()))
			? m_RetargetSource->Player.GetClipDurationSeconds() : 0.0f;
	}

	FLOAT EAssetPreviewScene::GetPreviewRetargetSourceTimeSeconds() const
	{
		return ((m_RetargetSource) && (m_RetargetSource->Player.GetClip()))
			? m_RetargetSource->Player.GetPositionSeconds() : 0.0f;
	}

	void EAssetPreviewScene::SetPreviewTimeSeconds(FLOAT InTimeSeconds)
	{
		m_PlaybackTimeSeconds = EMath::Max(InTimeSeconds, 0.0f);
		if (m_SkeletalMeshComponent)
		{
			m_SkeletalMeshComponent->SetAnimationPositionSeconds(m_PlaybackTimeSeconds);
		}
	}

	void EAssetPreviewScene::SetBlendSpace(const EAnimBlendSpace* InBlendSpace)
	{
		if ((!m_SkeletalMeshComponent) || (!InBlendSpace))
		{
			return;
		}
		if (m_AnimationAsset)
		{
			m_SkeletalMeshComponent->SetAnimationAsset(m_AnimationAsset);
		}
		m_SkeletalMeshComponent->SetBlendSpace(InBlendSpace);
		ResetPreviewActorMotion();
	}

	void EAssetPreviewScene::ClearBlendSpace()
	{
		if (m_SkeletalMeshComponent)
		{
			m_SkeletalMeshComponent->ClearBlendSpace();
			ResetPreviewActorMotion();
		}
	}

	void EAssetPreviewScene::SetBlendSpacePosition(FLOAT InX, FLOAT InY)
	{
		if (m_SkeletalMeshComponent)
		{
			m_SkeletalMeshComponent->SetBlendSpacePosition(InX, InY);
		}
	}

	BOOL32 EAssetPreviewScene::SetFloat(const EString& InName, FLOAT InValue)
	{
		return (m_SkeletalMeshComponent ? m_SkeletalMeshComponent->SetAnimationFloat(InName, InValue) : FALSE);
	}

	BOOL32 EAssetPreviewScene::SetBool(const EString& InName, BOOL32 InValue)
	{
		return (m_SkeletalMeshComponent ? m_SkeletalMeshComponent->SetAnimationBool(InName, InValue) : FALSE);
	}

	BOOL32 EAssetPreviewScene::SetTrigger(const EString& InName)
	{
		return (m_SkeletalMeshComponent ? m_SkeletalMeshComponent->SetAnimationTrigger(InName) : FALSE);
	}

	BOOL32 EAssetPreviewScene::SetVector(const EString& InName, const Vector3& InValue)
	{
		return (m_SkeletalMeshComponent ? m_SkeletalMeshComponent->SetAnimationVector(InName, InValue) : FALSE);
	}

	BOOL32 EAssetPreviewScene::SetEnum(const EString& InName, INT32 InValue)
	{
		return (m_SkeletalMeshComponent ? m_SkeletalMeshComponent->SetAnimationEnum(InName, InValue) : FALSE);
	}

	FLOAT EAssetPreviewScene::GetFloat(const EString& InName)const
	{
		return (m_SkeletalMeshComponent ? m_SkeletalMeshComponent->GetAnimationFloat(InName) : 0.0f);
	}

	Vector3 EAssetPreviewScene::GetVector(const EString& InName)const
	{
		return (m_SkeletalMeshComponent ? m_SkeletalMeshComponent->GetAnimationVector(InName) : Vector3::Zero());
	}

	INT32 EAssetPreviewScene::GetEnum(const EString& InName)const
	{
		return (m_SkeletalMeshComponent ? m_SkeletalMeshComponent->GetAnimationEnum(InName) : 0);
	}

	void EAssetPreviewScene::SetAutoRotate(BOOL8 InAutoRotate)
	{
		m_AutoRotate = InAutoRotate;
	}

	void EAssetPreviewScene::SetPreviewRootMotionEnabled(BOOL32 bInEnabled)
	{
		const BOOL8 bEnabled = ((bInEnabled != FALSE) ? TRUE : FALSE);
		if (m_PreviewRootMotion == bEnabled)
		{
			return;
		}
		m_PreviewRootMotion = bEnabled;
		ResetPreviewActorMotion();
	}

	BOOL32 EAssetPreviewScene::IsPreviewRootMotionEnabled() const
	{
		return ((m_PreviewRootMotion != FALSE) ? TRUE : FALSE);
	}

	void EAssetPreviewScene::ResetPreviewActorMotion()
	{
		if (m_SkeletalMeshComponent)
		{
			// SetRootMotionEnabled also resets the controller reference and last applied delta.
			m_SkeletalMeshComponent->SetRootMotionEnabled((m_PreviewRootMotion != FALSE) ? TRUE : FALSE);
		}
		if (m_PreviewActor)
		{
			m_PreviewActor->SetActorLocation(m_PreviewActorRestLocation);
			m_PreviewActor->SetActorRotation(Quaternion::Identity());
		}
		m_RootMotionCameraOffset = Vector3::Zero();
		UpdateCameraTransform();
	}

	void EAssetPreviewScene::SetPreviewCameraZoom(FLOAT InZoom)
	{
		m_CameraZoom = EMath::Clamp(InZoom, 0.1f, 10.0f);
		UpdateCameraProjection();
		UpdateCameraTransform();
	}

	void EAssetPreviewScene::OrbitPreviewCamera(FLOAT InDeltaRadians)
	{
		if (!EMath::IsFinite(InDeltaRadians))
		{
			return;
		}
		m_OrbitRadians += InDeltaRadians;
		UpdateCameraTransform();
	}

	void EAssetPreviewScene::PanPreviewCamera(FLOAT InDeltaX, FLOAT InDeltaY)
	{
		if ((!EMath::IsFinite(InDeltaX)) || (!EMath::IsFinite(InDeltaY)))
		{
			return;
		}
		m_CameraPanOffset.x += InDeltaX;
		m_CameraPanOffset.y += InDeltaY;
		UpdateCameraTransform();
	}

	void EAssetPreviewScene::ResetPreviewCamera()
	{
		m_CameraZoom = 1.0f;
		m_CameraPanOffset = Vector3::Zero();
		m_OrbitRadians = 0.0f;
		if (m_bCameraFramingPending != FALSE)
		{
			UpdatePreviewPlacement();
		}
		UpdateCameraProjection();
		UpdateCameraTransform();
	}

	FLOAT EAssetPreviewScene::GetPreviewCameraDistance() const
	{
		// Zoom magnifies the framing: larger zoom moves the camera closer instead of farther.
		return m_CameraDistance / EMath::Max(m_CameraZoom, 0.1f);
	}

	void EAssetPreviewScene::SetPlayAnimation(BOOL8 InPlayAnimation)
	{
		if (m_PlayAnimation == InPlayAnimation)
		{
			return;
		}
		m_PlayAnimation = InPlayAnimation;
		if (m_SkeletalMeshComponent)
		{
			if (m_bMontageMode != FALSE)
			{
				if (m_PlayAnimation != FALSE)
				{
					m_SkeletalMeshComponent->ResumeMontage();
				}
				else
				{
					m_SkeletalMeshComponent->PauseMontage();
				}
			}
			else if (m_PlayAnimation != FALSE)
			{
				m_SkeletalMeshComponent->ResumeAnimation();
			}
			else
			{
				m_SkeletalMeshComponent->PauseAnimation();
			}
		}
	}

	void EAssetPreviewScene::SetPlaybackRate(FLOAT InPlaybackRate)
	{
		const FLOAT ClampedRate = EMath::Max(InPlaybackRate, 0.0f);
		if (m_PlaybackRate == ClampedRate)
		{
			return;
		}
		m_PlaybackRate = ClampedRate;
		if (m_SkeletalMeshComponent)
		{
			if (m_bMontageMode != FALSE)
			{
				m_SkeletalMeshComponent->SetMontagePlayRate(m_PlaybackRate);
			}
			else
			{
				m_SkeletalMeshComponent->SetAnimationPlayRate(m_PlaybackRate);
			}
		}
	}

	void EAssetPreviewScene::SetPlaybackLoopMode(EAnimationLoopMode InLoopMode)
	{
		if (m_LoopMode == InLoopMode)
		{
			return;
		}
		m_LoopMode = InLoopMode;
		if (m_SkeletalMeshComponent)
		{
			if (m_bMontageMode != FALSE)
			{
				m_SkeletalMeshComponent->SetMontageLoopMode(m_LoopMode);
			}
			else
			{
				m_SkeletalMeshComponent->SetAnimationLoopMode(m_LoopMode);
			}
		}
	}

	void EAssetPreviewScene::ResetPlayback()
	{
		m_PlaybackTimeSeconds = 0.0f;
		if (m_SkeletalMeshComponent)
		{
			if (m_bMontageMode != FALSE)
			{
				m_SkeletalMeshComponent->SetMontagePositionSeconds(0.0f);
			}
			else
			{
				m_SkeletalMeshComponent->SetAnimationPositionSeconds(0.0f);
			}
			ResetPreviewActorMotion();
		}
	}

	void EAssetPreviewScene::SetPlaybackTimeSeconds(FLOAT InTimeSeconds)
	{
		const FLOAT DurationSeconds = GetClipDurationSeconds();
		if (DurationSeconds <= 0.0f)
		{
			m_PlaybackTimeSeconds = 0.0f;
			return;
		}
		m_PlaybackTimeSeconds = EMath::Clamp(InTimeSeconds, 0.0f, DurationSeconds);
		if (m_SkeletalMeshComponent)
		{
			if (m_bMontageMode != FALSE)
			{
				m_SkeletalMeshComponent->SetMontagePositionSeconds(m_PlaybackTimeSeconds);
			}
			else
			{
				m_SkeletalMeshComponent->SetAnimationPositionSeconds(m_PlaybackTimeSeconds);
			}
			ResetPreviewActorMotion();
		}
	}

	FLOAT EAssetPreviewScene::GetPlaybackTimeSeconds()const
	{
		if (m_SkeletalMeshComponent)
		{
			if (m_bMontageMode != FALSE)
			{
				const EAnimMontageInstance* MontageInstance = m_SkeletalMeshComponent->GetMontageInstance();
				if (MontageInstance)
				{
					return MontageInstance->GetClipPlayer().GetPositionSeconds();
				}
			}
			else
			{
				const EAnimInstance* AnimInstance = m_SkeletalMeshComponent->GetAnimInstance();
				if (AnimInstance)
				{
					return AnimInstance->GetPositionSeconds();
				}
			}
		}
		return m_PlaybackTimeSeconds;
	}

	FLOAT EAssetPreviewScene::GetClipDurationSeconds()const
	{
		const ESkeletonAnimationClip* Clip = m_AnimationClip;
		if (m_bMontageMode != FALSE)
		{
			// Resolve through the authored montage/section rather than the live layer, so the
			// transport keeps its duration even while the layer is paused or blending out.
			const INT32 SectionIndex = (m_Montage ? m_Montage->FindSection(m_MontageSectionName) : -1);
			const EAnimMontageSection* Section = ((SectionIndex >= 0)
				? &m_Montage->Sections[SectionIndex] : nullptr);
			const ESkeletonAnimation* Animation = (m_AnimationAsset
				? m_AnimationAsset->GetStoragedResource() : nullptr);
			Clip = ((Section && Animation) ? Animation->GetAnimationClip(Section->ClipName) : nullptr);
		}
		if ((!Clip) || (Clip->Duration <= 0.0f))
		{
			return 0.0f;
		}
		const FLOAT TicksPerSecond = (Clip->TicksPerSecond > 1e-3f)
			? Clip->TicksPerSecond
			: EEngineSettings::ENGINE_ANIMATION_DEFAULT_TICKS_PER_SECOND;
		return ((TicksPerSecond > 0.0f) ? (Clip->Duration / TicksPerSecond) : 0.0f);
	}

	void EAssetPreviewScene::ClearPreview()
	{
		ClearPreviewRetargetSourceAnimation();
		ClearMontage();
		m_StaticMeshAsset = nullptr;
		m_SkinnedMeshAsset = nullptr;
		m_SkeletonAsset = nullptr;
		m_PreviewMeshRotation = Quaternion::Identity();
		m_LastPreviewRotationRevision = 0u;
		m_AnimationAsset = nullptr;
		m_AnimationClipIndex = -1;
		m_AnimationClip = nullptr;
		DestroyPreviewActor();
	}

	ImTextureID EAssetPreviewScene::GetTextureId() const
	{
		// Nothing published means nothing recorded: no mesh selected, or the first frame after
		// one was, whose image only exists once the render thread has recorded it.
		if ((!m_PreviewRenderer) || (!m_bRenderRequested))
		{
			return ImTextureID_Invalid;
		}
		return static_cast<const RAssetPreviewSceneRenderer*>(m_PreviewRenderer)->GetTextureId();
	}

	BOOL8 EAssetPreviewScene::HasPreviewMesh() const
	{
		return (GetPreviewMeshResource() != nullptr);
	}

	const ESkinnedMeshAsset* EAssetPreviewScene::GetPreviewSkinnedMeshAsset() const
	{
		return m_SkinnedMeshAsset;
	}

	const ESkeletonAsset* EAssetPreviewScene::GetPreviewSkeletonAsset() const
	{
		return m_SkeletonAsset;
	}

	INT32 EAssetPreviewScene::GetPreviewBoneCount() const
	{
		const ESkeleton* Skeleton = (m_SkeletonAsset ? m_SkeletonAsset->GetStoragedResource() : nullptr);
		return (Skeleton ? Skeleton->GetBoneCount() : 0);
	}

	BOOL32 EAssetPreviewScene::GetPreviewBoneName(INT32 InBoneIndex, EString& OutName) const
	{
		OutName = EString();
		const ESkeleton* Skeleton = (m_SkeletonAsset ? m_SkeletonAsset->GetStoragedResource() : nullptr);
		if ((!Skeleton) || (InBoneIndex < 0) || (InBoneIndex >= Skeleton->GetBoneCount()))
		{
			return FALSE;
		}
		OutName = Skeleton->GetBonePart()[InBoneIndex].Name;
		return TRUE;
	}

	INT32 EAssetPreviewScene::GetPreviewBoneParent(INT32 InBoneIndex) const
	{
		const ESkeleton* Skeleton = (m_SkeletonAsset ? m_SkeletonAsset->GetStoragedResource() : nullptr);
		if ((!Skeleton) || (InBoneIndex < 0) || (InBoneIndex >= Skeleton->GetBoneCount()))
		{
			return -1;
		}
		return static_cast<INT32>(Skeleton->GetBonePart()[InBoneIndex].Parent);
	}

	INT32 EAssetPreviewScene::FindPreviewBoneIndex(const EString& InBoneName) const
	{
		const ESkeleton* Skeleton = (m_SkeletonAsset ? m_SkeletonAsset->GetStoragedResource() : nullptr);
		if ((!Skeleton) || (InBoneName.Length() <= 0u))
		{
			return -1;
		}
		const USHORT* BoneIndex = Skeleton->GetBoneMapping().FindValueAsPtr(InBoneName);
		return (BoneIndex ? static_cast<INT32>(*BoneIndex) : -1);
	}

	BOOL32 EAssetPreviewScene::GetPreviewBoneLocalTransform(INT32 InBoneIndex, EBoneTransform& OutTransform) const
	{
		OutTransform = EBoneTransform::Identity();
		if (!m_SkeletalMeshComponent)
		{
			return FALSE;
		}
		const ESkeletonBoneMemoryPool& Pool = m_SkeletalMeshComponent->GetBoneMemoryPool();
		const TArray<EBoneTransform>& LocalTransforms = Pool.GetBoneRelativeTransforms();
		if ((InBoneIndex < 0) || (InBoneIndex >= LocalTransforms.Num()))
		{
			return FALSE;
		}
		OutTransform = LocalTransforms[InBoneIndex];
		return TRUE;
	}

	BOOL32 EAssetPreviewScene::CapturePreviewPose(TArray<EBoneTransform>& OutPose) const
	{
		OutPose.Empty();
		if (!m_SkeletalMeshComponent)
		{
			return FALSE;
		}
		OutPose = m_SkeletalMeshComponent->GetBoneMemoryPool().GetBoneRelativeTransforms();
		return ((OutPose.Num() > 0) ? TRUE : FALSE);
	}

	BOOL32 EAssetPreviewScene::GetPreviewBoneComponentPosition(INT32 InBoneIndex, Vector3& OutPosition) const
	{
		OutPosition = Vector3::Zero();
		if (!m_SkeletalMeshComponent)
		{
			return FALSE;
		}
		const ESkeletonBoneMemoryPool& Pool = m_SkeletalMeshComponent->GetBoneMemoryPool();
		const TArray<Matrix4x4>& BoneToRoot = Pool.GetBoneToRootTransforms();
		if ((InBoneIndex < 0) || (InBoneIndex >= BoneToRoot.Num()))
		{
			return FALSE;
		}
		const Matrix4x4 ComponentMatrix = BoneToRoot[InBoneIndex].Transpose();
		OutPosition = Vector3(ComponentMatrix._41, ComponentMatrix._42, ComponentMatrix._43);
		return TRUE;
	}

	BOOL32 EAssetPreviewScene::GetPreviewBoneWorldPosition(INT32 InBoneIndex, Vector3& OutPosition) const
	{
		OutPosition = Vector3::Zero();
		Vector3 ComponentPosition;
		if ((!m_SkeletalMeshComponent) || (!GetPreviewBoneComponentPosition(InBoneIndex, ComponentPosition)))
		{
			return FALSE;
		}
		OutPosition = Matrix4x4TransformPosition(m_SkeletalMeshComponent->GetCachedLocalToWorldMatrix()
			, ComponentPosition);
		return TRUE;
	}

	BOOL32 EAssetPreviewScene::ProjectPreviewBoneToImage(INT32 InBoneIndex, const ImVec2& InImageSize
		, ImVec2& OutImagePoint, FLOAT& OutDepth, BOOL32& bOutInside) const
	{
		Vector3 WorldPosition;
		if (!GetPreviewBoneWorldPosition(InBoneIndex, WorldPosition))
		{
			OutImagePoint = ImVec2(0.0f, 0.0f);
			OutDepth = 0.0f;
			bOutInside = FALSE;
			return FALSE;
		}
		return ProjectPreviewWorldPointToImage(WorldPosition, InImageSize, OutImagePoint
			, OutDepth, bOutInside);
	}

	BOOL32 EAssetPreviewScene::ProjectPreviewWorldPointToImage(const Vector3& InWorldPosition
		, const ImVec2& InImageSize, ImVec2& OutImagePoint, FLOAT& OutDepth, BOOL32& bOutInside) const
	{
		OutImagePoint = ImVec2(0.0f, 0.0f);
		OutDepth = 0.0f;
		bOutInside = FALSE;
		if ((!m_CameraComponent) || (InImageSize.x <= 0.0f) || (InImageSize.y <= 0.0f))
		{
			return FALSE;
		}
		const Vector3 ViewPosition = m_CameraComponent->TransformWorldToView(InWorldPosition);
		if (ViewPosition.z <= 0.0f)
		{
			return FALSE;
		}
		Vector3 ScreenPosition;
		bOutInside = m_CameraComponent->TransformWorldToScreen(InWorldPosition, ScreenPosition);
		const ECameraViewInfo& ViewInfo = m_CameraComponent->GetCameraViewInfo();
		if ((ViewInfo.Viewport.Width <= 0.0f) || (ViewInfo.Viewport.Height <= 0.0f))
		{
			return FALSE;
		}
		OutImagePoint.x = (ScreenPosition.x - ViewInfo.Viewport.TopLeftX)
			* (InImageSize.x / ViewInfo.Viewport.Width);
		OutImagePoint.y = (ScreenPosition.y - ViewInfo.Viewport.TopLeftY)
			* (InImageSize.y / ViewInfo.Viewport.Height);
		OutDepth = ViewPosition.z;
		return TRUE;
	}

	BOOL32 EAssetPreviewScene::ProjectPreviewComponentPointToImage(const Vector3& InComponentPosition
		, const ImVec2& InImageSize, ImVec2& OutImagePoint, FLOAT& OutDepth, BOOL32& bOutInside) const
	{
		if (!m_SkeletalMeshComponent)
		{
			OutImagePoint = ImVec2(0.0f, 0.0f);
			OutDepth = 0.0f;
			bOutInside = FALSE;
			return FALSE;
		}
		const Vector3 WorldPosition = Matrix4x4TransformPosition(
			m_SkeletalMeshComponent->GetCachedLocalToWorldMatrix(), InComponentPosition);
		return ProjectPreviewWorldPointToImage(WorldPosition, InImageSize, OutImagePoint
			, OutDepth, bOutInside);
	}

	BOOL32 EAssetPreviewScene::PickPreviewBone(FLOAT InImageX, FLOAT InImageY
		, const ImVec2& InImageSize, INT32& OutBoneIndex) const
	{
		OutBoneIndex = -1;
		const INT32 BoneCount = GetPreviewBoneCount();
		if ((BoneCount <= 0) || (InImageSize.x <= 0.0f) || (InImageSize.y <= 0.0f))
		{
			return FALSE;
		}
		const ImVec2 MousePoint(InImageX, InImageY);
		FLOAT BestDistance = 8.0f;
		FLOAT BestDepth = FLT_MAX;
		for (INT32 BoneIndex = 0; BoneIndex < BoneCount; BoneIndex++)
		{
			ImVec2 BonePoint;
			FLOAT BoneDepth = 0.0f;
			BOOL32 bInside = FALSE;
			if (!ProjectPreviewBoneToImage(BoneIndex, InImageSize, BonePoint, BoneDepth, bInside))
			{
				continue;
			}
			FLOAT Distance = PreviewDistancePointToSegment(MousePoint, BonePoint, BonePoint);
			const INT32 ParentIndex = GetPreviewBoneParent(BoneIndex);
			if (ParentIndex >= 0)
			{
				ImVec2 ParentPoint;
				FLOAT ParentDepth = 0.0f;
				BOOL32 bParentInside = FALSE;
				if (ProjectPreviewBoneToImage(ParentIndex, InImageSize, ParentPoint, ParentDepth, bParentInside))
				{
					Distance = PreviewDistancePointToSegment(MousePoint, ParentPoint, BonePoint);
				}
			}
			if ((Distance < BestDistance) || ((Distance <= BestDistance + 0.5f) && (BoneDepth < BestDepth)))
			{
				BestDistance = Distance;
				BestDepth = BoneDepth;
				OutBoneIndex = BoneIndex;
			}
		}
		return ((OutBoneIndex >= 0) ? TRUE : FALSE);
	}

	void EAssetPreviewScene::EnsureCameraActor()
	{
		if ((!m_Initialized) || m_CameraActor)
		{
			return;
		}

		if (!m_PreviewWorld)
		{
			return;
		}

		PActor* NewCameraActor = new PActor();
		NewCameraActor->SetIsTickable(TRUE);
		m_CameraComponent = new PCameraComponent(0.0f, 0.0f, static_cast<FLOAT>(m_ViewportWidth), static_cast<FLOAT>(m_ViewportHeight));
		// BasePass records only the view that is the main one: it exists to skip secondary
		// editor cameras. This camera is the only view of the preview world, so it has to be
		// marked before the actor is added - the flag is read when the proxy is created.
		m_CameraComponent->SetIsMainCamera(TRUE);
		NewCameraActor->SetRootComponent(m_CameraComponent);
		m_PreviewWorld->AddActor(NewCameraActor);
		m_CameraActor = NewCameraActor;
		UpdateCameraTransform();
	}

	void EAssetPreviewScene::RecreatePreviewActor()
	{
		DestroyPreviewActor();

		if ((!m_PreviewWorld) || ((!m_StaticMeshAsset) && ((!m_SkinnedMeshAsset) || (!m_SkeletonAsset))))
		{
			return;
		}

		PActor* NewPreviewActor = new PActor();
		NewPreviewActor->SetIsTickable(TRUE);
		m_PreviewWorld->AddActor(NewPreviewActor);
		m_PreviewActor = NewPreviewActor;

		if (m_StaticMeshAsset)
		{
			m_StaticMeshComponent = new PStaticMeshComponent();
			m_PreviewActor->AddComponent(m_StaticMeshComponent);
			m_StaticMeshComponent->SetMeshAsset(m_StaticMeshAsset);
		}
		else if ((m_SkinnedMeshAsset) && (m_SkeletonAsset))
		{
			m_SkeletalMeshComponent = new PSkeletalMeshComponent();
			m_PreviewActor->AddComponent(m_SkeletalMeshComponent);
			m_SkeletalMeshComponent->SetMeshAsset(m_SkinnedMeshAsset);
			m_SkeletalMeshComponent->SetSkeletonAsset(m_SkeletonAsset);
			m_SkeletalMeshComponent->SetRootMotionEnabled((m_PreviewRootMotion != FALSE) ? TRUE : FALSE);
			m_SkeletalMeshComponent->SetComponentRotation(GetPreviewMeshRotation());
			BindPreviewAnimation();
		}

		if (m_RetargetSource)
		{
			m_RetargetSource->bInjected = FALSE;
			m_RetargetSource->LastInjectedSkeleton = nullptr;
			m_RetargetSource->LastInjectedClip = nullptr;
			m_RetargetSource->LastInjectedTime = -1.0f;
		}
		UpdatePreviewPlacement();
	}

	void EAssetPreviewScene::DestroyPreviewActor()
	{
		if (m_PreviewActor)
		{
			m_PreviewActor->Destroy();
			m_PreviewActor = nullptr;
		}
		m_StaticMeshComponent = nullptr;
		m_SkeletalMeshComponent = nullptr;
	}

	void EAssetPreviewScene::UpdatePreviewPlacement()
	{
		const EMesh* PreviewMesh = GetPreviewMeshResource();
		if ((!m_PreviewActor) || (!PreviewMesh))
		{
			return;
		}

		// Placement works in the same rotated space as the component. Bounds are transformed
		// corner by corner: rotating the centre alone leaves the extent axes unswapped, which
		// is what made 90 degree skeletal previews look offset by mesh.
		const Quaternion PreviewRotation = GetPreviewMeshRotation();
		// CalculateBoundWithSpace writes into the bound, so the asset's bound is copied first.
		// Skinned mesh bounds from the importer are not always in the same space/scale as the
		// bind pose (Goblin's AABB is offset below its actual 0..212 body). Use the skeleton
		// bind-pose joints for skinned preview framing; static meshes keep the mesh AABB.
		EBoundAABB LocalBound = PreviewMesh->GetBoundAABB();
		if ((m_SkinnedMeshAsset) && (m_SkeletonAsset))
		{
			const ESkeleton* SkeletonResource = m_SkeletonAsset->GetStoragedResource();
			EBoundAABB SkeletonBound;
			if ((SkeletonResource) && (BuildSkeletonBindPreviewBound(*SkeletonResource, SkeletonBound) != FALSE))
			{
				LocalBound = SkeletonBound;
			}
		}
		TArray<Vector3> BoundCorners;
		LocalBound.CalculateBoundWithSpace(Vector3::Zero(), PreviewRotation, Vector3::One(), BoundCorners);

		EBoundAABB WorldBound(BoundCorners[0], BoundCorners[0], TRUE);
		for (INT32 CornerIndex = 1; CornerIndex < BoundCorners.Num(); CornerIndex++)
		{
			WorldBound += EBoundAABB(BoundCorners[CornerIndex], BoundCorners[CornerIndex], TRUE);
		}

		const Vector3 LocalBoundsCenter = (LocalBound.AABBMin + LocalBound.AABBMax) * 0.5f;
		const Vector3 WorldBoundsCenter = (WorldBound.AABBMin + WorldBound.AABBMax) * 0.5f;
		const Vector3 WorldExtent = (WorldBound.AABBMax - WorldBound.AABBMin) * 0.5f;
		const FLOAT MaxExtent = EMath::Max(
			EMath::Max(WorldExtent.x, EMath::Max(WorldExtent.y, WorldExtent.z)),
			EEngineSettings::ENGINE_BOUND_MINIMUM_HALF);

		// Pin the pivot (skeleton root for skinned meshes, bounds centre for static ones) to the
		// zone origin. Auto Rotate turns the camera around the vertical line through that pivot:
		// using the bounds centre as the orbit axis lets weapon geometry shift the axis sideways,
		// so the body sweeps around the view and reads as a spin in the wrong direction. Only the
		// vertical centre is kept for framing.
		const Vector3 PreviewPivot = GetPreviewPivot(LocalBoundsCenter);
		const Vector3 RotatedPivot = QuaternionTransformVector(PreviewRotation, PreviewPivot);
		m_CameraFocusOffset = Vector3(0.0f, WorldBoundsCenter.y - RotatedPivot.y, 0.0f);
		m_CameraDistance = MaxExtent * PreviewCameraDistanceExtentScale;
		if (m_bCameraFramingPending != FALSE)
		{
			m_CameraZoom = 1.0f;
			m_CameraPanOffset = Vector3::Zero();
			m_bCameraFramingPending = FALSE;
		}

		m_PreviewActor->SetActorLocation(m_ZoneOrigin - RotatedPivot);
		m_PreviewActorRestLocation = m_ZoneOrigin - RotatedPivot;
		m_PreviewActor->SetActorScale(Vector3::One());
		UpdateCameraProjection();
		UpdateCameraTransform();
	}

	void EAssetPreviewScene::UpdateCameraProjection()
	{
		if (!m_CameraComponent)
		{
			return;
		}

		// The preview world contains only the mesh and this camera, so the clip planes can track
		// the framing distance instead of the world defaults. The 1:1000 near/far ratio keeps
		// depth precision sane for both centimetre characters and tiny props.
		const FLOAT EffectiveDistance = GetPreviewCameraDistance();
		const FLOAT NearDist = EMath::Max(EffectiveDistance * PreviewCameraNearRatio, 1e-4f);
		const FLOAT FarDist = EMath::Max(EffectiveDistance * PreviewCameraFarRatio, NearDist * 100.0f);
		const FLOAT FovAngleY = m_CameraComponent->GetCameraViewInfo().FovAngleY;
		m_CameraComponent->SetCameraViewInfo(0.0f, 0.0f
			, static_cast<FLOAT>(m_ViewportWidth), static_cast<FLOAT>(m_ViewportHeight)
			, FovAngleY, FarDist, NearDist);
	}

	BOOL32 EAssetPreviewScene::BuildSkeletonBindPreviewBound(const ESkeleton& InSkeleton
		, EBoundAABB& OutBound) const
	{
		const ESkeleton::EBonePart& Bones = InSkeleton.GetBonePart();
		const INT32 BoneNum = InSkeleton.GetBoneCount();
		if ((BoneNum <= 0) || (Bones.Num() != BoneNum))
		{
			return FALSE;
		}
		TArray<EBoneTransform> BindPose;
		BindPose.SetNum(BoneNum);
		for (INT32 BoneIndex = 0; BoneIndex < BoneNum; BoneIndex++)
		{
			BindPose[BoneIndex] = EBoneTransform(Bones[BoneIndex].DefaultPosition
				, Bones[BoneIndex].DefaultRotation, Bones[BoneIndex].DefaultScaling);
		}
		Vector3 Min = EAnimPoseMath::GetBoneComponentPosition(InSkeleton, BindPose, 0);
		Vector3 Max = Min;
		for (INT32 BoneIndex = 1; BoneIndex < BoneNum; BoneIndex++)
		{
			const Vector3 Position = EAnimPoseMath::GetBoneComponentPosition(InSkeleton, BindPose, BoneIndex);
			Min.x = EMath::Min(Min.x, Position.x);
			Min.y = EMath::Min(Min.y, Position.y);
			Min.z = EMath::Min(Min.z, Position.z);
			Max.x = EMath::Max(Max.x, Position.x);
			Max.y = EMath::Max(Max.y, Position.y);
			Max.z = EMath::Max(Max.z, Position.z);
		}
		// Bind positions are joints, not surface bounds. A little padding keeps the head/hands
		// off the viewport edge without trusting the imported skinned-mesh AABB (Goblin's is
		// generated in a different space/scale from its bind pose).
		const Vector3 Extent = Max - Min;
		const FLOAT Padding = EMath::Max(EMath::Max(Extent.x, EMath::Max(Extent.y, Extent.z)) * 0.05f, 0.01f);
		OutBound = EBoundAABB(Vector3(Min.x - Padding, Min.y - Padding, Min.z - Padding)
			, Vector3(Max.x + Padding, Max.y + Padding, Max.z + Padding), TRUE);
		return TRUE;
	}

	Quaternion EAssetPreviewScene::GetPreviewMeshRotation() const
	{
		return m_PreviewMeshRotation;
	}

	Vector3 EAssetPreviewScene::GetPreviewPivot(const Vector3& InBoundsCenter) const
	{
		if ((!m_SkeletalMeshComponent) || (!m_SkeletonAsset))
		{
			return InBoundsCenter;
		}

		const ESkeleton* SkeletonResource = m_SkeletonAsset->GetStoragedResource();
		if (!SkeletonResource)
		{
			return InBoundsCenter;
		}

		const ESkeleton::EBonePart& BonePart = SkeletonResource->GetBonePart();
		for (INT32 BoneIndex = 0; BoneIndex < BonePart.Num(); BoneIndex++)
		{
			// The root is the bone without a parent. Its bind position is already in mesh
			// space, so it needs no parent chain composition.
			if (BonePart[BoneIndex].Parent < 0)
			{
				return BonePart[BoneIndex].DefaultPosition;
			}
		}
		return InBoundsCenter;
	}

	void EAssetPreviewScene::UpdateCameraTransform()
	{
		EnsureCameraActor();
		if (!m_CameraActor)
		{
			return;
		}

		const Vector3 FocusPoint = m_ZoneOrigin + m_CameraFocusOffset + m_CameraPanOffset
			+ m_RootMotionCameraOffset;
		const FLOAT EffectiveDistance = GetPreviewCameraDistance();
		const FLOAT CameraHeight = EffectiveDistance * PreviewCameraHeightScale;
		const Vector3 CameraPosition(
			FocusPoint.x + std::cos(m_OrbitRadians) * EffectiveDistance,
			FocusPoint.y + CameraHeight,
			FocusPoint.z + std::sin(m_OrbitRadians) * EffectiveDistance);

		m_CameraActor->SetActorLocation(CameraPosition);
		m_CameraActor->SetActorRotation(LookAtTargetQuaternionRotation(FocusPoint, CameraPosition, Vector3::YVector()));
	}

	void EAssetPreviewScene::BindPreviewAnimation()
	{
		if (!m_SkeletalMeshComponent)
		{
			return;
		}
		ResetPreviewActorMotion();
		if (!m_AnimationAsset)
		{
			// Clearing the component makes the AnimInstance write the skeleton's bind pose on
			// its next tick instead of leaving the previous clip playing.
			m_SkeletalMeshComponent->SetAnimationAsset(nullptr);
			return;
		}
		// Montage layers need the animation asset bound, but no base clip: the layer samples
		// over the bind pose. SetAnimationAsset() also clears old layers/notify windows.
		if (!(m_SkeletalMeshComponent->SetAnimationAsset(m_AnimationAsset)))
		{
			return;
		}
		if (m_bMontageMode != FALSE)
		{
			if (!m_Montage)
			{
				return;
			}
			if (!(m_SkeletalMeshComponent->PlayMontage(m_Montage, m_MontageSectionName, m_PlaybackRate)))
			{
				return;
			}
			// The preview inspects one section: loop its clip by default instead of running the
			// authored Next chain. The transport Loop control can override this.
			m_SkeletalMeshComponent->SetMontageLoopMode(m_LoopMode);
			m_SkeletalMeshComponent->SetMontagePositionSeconds(m_PlaybackTimeSeconds);
			if (m_PlayAnimation == FALSE)
			{
				m_SkeletalMeshComponent->PauseMontage();
			}
			return;
		}
		if ((m_AnimationClipIndex < 0) || (!m_AnimationClip))
		{
			// State-machine previews and bind-pose previews intentionally have no base clip.
			return;
		}
		if (!(m_SkeletalMeshComponent->PlayAnimation(m_AnimationClipIndex, TRUE, m_PlaybackRate)))
		{
			return;
		}
		m_SkeletalMeshComponent->SetAnimationLoopMode(m_LoopMode);
		m_SkeletalMeshComponent->SetAnimationPlayRate(m_PlaybackRate);
		m_SkeletalMeshComponent->SetAnimationPositionSeconds(m_PlaybackTimeSeconds);
		if (m_PlayAnimation == FALSE)
		{
			m_SkeletalMeshComponent->PauseAnimation();
		}
	}

	const EMesh* EAssetPreviewScene::GetPreviewMeshResource() const
	{
		if (m_StaticMeshAsset)
		{
			return m_StaticMeshAsset->GetStoragedResource();
		}
		if (m_SkinnedMeshAsset)
		{
			return m_SkinnedMeshAsset->GetStoragedResource();
		}
		return nullptr;
	}
}

#endif