#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>
#include <imgui.h>

#include <Base/DataStructure/BuiltInType.h>
#include <Base/DataStructure/Text/String.h>
#include <Animation/Core/AnimationTypes.h>
#include <Main/FrameRenderer.h>

namespace PigeonEngine
{
	class PActor;
	class PWorld;
	class PCameraComponent;
	class PStaticMeshComponent;
	class PSkeletalMeshComponent;
	class EStaticMeshAsset;
	class ESkinnedMeshAsset;
	class EAnimGraph;
	class EAnimBlendSpace;
	class ESkeletonAsset;
	class ESkeleton;
	struct EBoundAABB;
	class ESkeletonAnimationAsset;
	class ESkeletonAnimation;
	class ESkeletonBinding;
	class EAnimRetarget;
	class EAnimStateMachine;
	class EAnimStateMachineInstance;
	class EAnimMontage;
	class EMesh;
	class RSceneRenderer;
	struct ESkeletonAnimationClip;
	struct EBoneTransform;
	struct FAnimPose;

	class EAssetPreviewScene final : public IEngineFrameRenderer
	{
	public:
		EAssetPreviewScene() = default;
		~EAssetPreviewScene();

		void Initialize(const EString& InDebugLabel, const Vector3& InZoneOrigin);
		void Shutdown();

		void UpdateViewportSize(UINT32 InWidth, UINT32 InHeight);
		// GameThread: camera, preview scene tick, and the AnimInstance update that runs from
		// the skeletal component's TickRender. The image is recorded by RenderFrame, on the
		// render thread, never here.
		void Tick(FLOAT InDeltaSeconds);

		// IEngineFrameRenderer
		virtual void PublishFrameCommands() override;
		virtual void RenderFrame() override;

		void SetStaticMesh(const EStaticMeshAsset* InStaticMeshAsset);
		void SetSkinnedMesh(const ESkinnedMeshAsset* InSkinnedMeshAsset, const ESkeletonAsset* InSkeletonAsset);
		// The preview runs the same EAnimInstance the runtime uses. InAnimationClipIndex is
		// resolved against InAnimationAsset; -1 keeps the bind pose.
		void SetAnimationAsset(const ESkeletonAnimationAsset* InAnimationAsset, INT32 InAnimationClipIndex);
		PE_NODISCARD EAnimStateMachineInstance* GetGraphStateMachineInstance()const;
		// Unified preview path: the component binds the graph and its parameter block.
		void SetAnimGraph(const EAnimGraph* InGraph);
		void ClearAnimGraph();
		PE_NODISCARD BOOL32 HasAnimGraph() const;
		// Preview-only overrides for a transient graph (draft RetargetAsset/skeleton/source
		// animation that is not in an asset manager). Apply before SetAnimGraph.
		void SetPreviewSkeletonOverride(const EString& InSkeletonName, const ESkeleton* InSkeleton);
		void SetPreviewRetargetOverride(const EString& InAssetName, const EAnimRetarget* InRetarget);
		void SetPreviewAnimationOverride(const EString& InAssetName, const ESkeletonAnimation* InAnimation);
		void ClearPreviewGraphOverrides();
		// RetargetPose preview input: forwards a full source-skeleton pose to the preview
		// instance's graph external context. Used by editor preview panels and tests.
		void SetPreviewRetargetSourcePose(const ESkeleton* InSkeleton, const FAnimPose& InPose);
		void ClearPreviewRetargetSourcePose();
		// Optional preview-only source clip player. Tick samples this clip on
		// InSourceSkeleton and injects the pose before the world tick, so RetargetPose nodes
		// solve from live source motion without editing the graph asset.
		void SetPreviewRetargetSourceAnimation(const ESkeleton* InSourceSkeleton
			, const ESkeletonAnimation* InSourceAnimation, const EString& InClipName
			, FLOAT InTimeSeconds = 0.0f);
		void SetPreviewRetargetSourceTimeSeconds(FLOAT InTimeSeconds);
		void SetPreviewRetargetSourcePlaying(BOOL32 bInPlaying);
		void SetPreviewRetargetSourceRate(FLOAT InRate);
		void ClearPreviewRetargetSourceAnimation();
		PE_NODISCARD BOOL32 HasPreviewRetargetSourceAnimation() const;
		PE_NODISCARD FLOAT GetPreviewRetargetSourceDurationSeconds() const;
		PE_NODISCARD FLOAT GetPreviewRetargetSourceTimeSeconds() const;
		// Graph-aware seek for editor transports: bypasses GetClipDurationSeconds (which is 0
		// when the preview is driven by an AnimGraph) and forwards straight to the instance.
		void SetPreviewTimeSeconds(FLOAT InTimeSeconds);
		void SetBlendSpace(const EAnimBlendSpace* InBlendSpace);
		void ClearBlendSpace();
		void SetBlendSpacePosition(FLOAT InX, FLOAT InY);
		PE_NODISCARD BOOL32 SetFloat(const EString& InName, FLOAT InValue);
		PE_NODISCARD BOOL32 SetBool(const EString& InName, BOOL32 InValue);
		PE_NODISCARD BOOL32 SetTrigger(const EString& InName);
		PE_NODISCARD BOOL32 SetVector(const EString& InName, const Vector3& InValue);
		PE_NODISCARD BOOL32 SetEnum(const EString& InName, INT32 InValue);
		PE_NODISCARD FLOAT GetFloat(const EString& InName)const;
		PE_NODISCARD Vector3 GetVector(const EString& InName)const;
		PE_NODISCARD INT32 GetEnum(const EString& InName)const;
		// Editor draft montage. The preview plays one section as a layer over the bind pose so
		// BoneMask/Slot/Notify behavior can be inspected before the asset is applied. The
		// animation asset supplies the section clips; it is bound to the AnimInstance first.
		void SetMontage(const EAnimMontage* InMontage, const ESkeletonAnimationAsset* InAnimationAsset
			, const EString& InSectionName);
		void ClearMontage();
		PE_NODISCARD BOOL8 IsMontageMode()const;
		void SetAutoRotate(BOOL8 InAutoRotate);
		PE_NODISCARD BOOL8 IsAutoRotate() const { return m_AutoRotate; }
		// Preview-only root motion: when enabled, root-motion clips move the preview actor
		// root and the camera follows it; when disabled the actor stays pinned at the zone
		// origin. Toggling resets the actor transform and the instance root-motion state.
		void SetPreviewRootMotionEnabled(BOOL32 bInEnabled);
		PE_NODISCARD BOOL32 IsPreviewRootMotionEnabled() const;
		// Editor viewport controls. Orbit/pan are additive; zoom is a multiplier on the
		// auto-framed distance so changing the mesh does not require re-tuning the view.
		void SetPreviewCameraZoom(FLOAT InZoom);
		PE_NODISCARD FLOAT GetPreviewCameraZoom() const { return m_CameraZoom; }
		void OrbitPreviewCamera(FLOAT InDeltaRadians);
		void PanPreviewCamera(FLOAT InDeltaX, FLOAT InDeltaY);
		void ResetPreviewCamera();
		PE_NODISCARD FLOAT GetPreviewCameraDistance() const;
		PE_NODISCARD Quaternion GetPreviewRotation() const;
		// Applies a new skeletal preview rotation and reframes without recreating the actor.
		void SetPreviewRotation(const Quaternion& InRotation);
		// Re-reads the skeleton's AssetSources value when another panel saved a new rotation.
		void RefreshPreviewRotationFromRegistry();
		void SetPlayAnimation(BOOL8 InPlayAnimation);
		void SetPlaybackRate(FLOAT InPlaybackRate);
		void SetPlaybackLoopMode(EAnimationLoopMode InLoopMode);
		void ResetPlayback();
		// The editor's timeline: the position is in seconds and is clamped to the selected
		// clip. While playback is enabled the value still advances every Tick.
		void SetPlaybackTimeSeconds(FLOAT InTimeSeconds);
		PE_NODISCARD FLOAT GetPlaybackTimeSeconds()const;
		PE_NODISCARD FLOAT GetClipDurationSeconds()const;
		void ClearPreview();

		ImTextureID GetTextureId() const;
		BOOL8 HasPreviewMesh() const;
		const ESkinnedMeshAsset* GetPreviewSkinnedMeshAsset() const;
		const ESkeletonAsset* GetPreviewSkeletonAsset() const;
		// Skeleton inspection: live pose bone count/name/parent and positions in component/world
		// space. Bone indices are skeleton indices; the bone pool is dense and skeleton-indexed.
		PE_NODISCARD INT32 GetPreviewBoneCount() const;
		PE_NODISCARD BOOL32 GetPreviewBoneName(INT32 InBoneIndex, EString& OutName) const;
		PE_NODISCARD INT32 GetPreviewBoneParent(INT32 InBoneIndex) const;
		PE_NODISCARD INT32 FindPreviewBoneIndex(const EString& InBoneName) const;
		PE_NODISCARD BOOL32 GetPreviewBoneLocalTransform(INT32 InBoneIndex, EBoneTransform& OutTransform) const;
		// Copies the current local-space pose (skeleton-indexed) for retarget-pose capture.
		PE_NODISCARD BOOL32 CapturePreviewPose(TArray<EBoneTransform>& OutPose) const;
		PE_NODISCARD BOOL32 GetPreviewBoneComponentPosition(INT32 InBoneIndex, Vector3& OutPosition) const;
		PE_NODISCARD BOOL32 GetPreviewBoneWorldPosition(INT32 InBoneIndex, Vector3& OutPosition) const;
		// Projects a bone into image-local pixels. OutDepth is view-space depth (larger is
		// farther); bOutInside is false when the joint is outside the camera frustum but the
		// projected point is still written for clipped line segments.
		PE_NODISCARD BOOL32 ProjectPreviewBoneToImage(INT32 InBoneIndex, const ImVec2& InImageSize
			, ImVec2& OutImagePoint, FLOAT& OutDepth, BOOL32& bOutInside) const;
		// Projects arbitrary preview-space points. Component space already includes the
		// preview rotation/pivot; world space is useful for actor/ground overlays.
		PE_NODISCARD BOOL32 ProjectPreviewWorldPointToImage(const Vector3& InWorldPosition
			, const ImVec2& InImageSize, ImVec2& OutImagePoint, FLOAT& OutDepth
			, BOOL32& bOutInside) const;
		PE_NODISCARD BOOL32 ProjectPreviewComponentPointToImage(const Vector3& InComponentPosition
			, const ImVec2& InImageSize, ImVec2& OutImagePoint, FLOAT& OutDepth
			, BOOL32& bOutInside) const;
		// Screen-space bone segment picking with a small pixel threshold; returns the closest
		// joint (parent->child segment, roots as points).
		PE_NODISCARD BOOL32 PickPreviewBone(FLOAT InImageX, FLOAT InImageY
			, const ImVec2& InImageSize, INT32& OutBoneIndex) const;

	private:
		void EnsureCameraActor();
		void RecreatePreviewActor();
		void DestroyPreviewActor();
		void ResetPreviewActorMotion();
		void UpdatePreviewPlacement();
		void UpdateCameraTransform();
		// Preview-only clip planes: they follow the framing distance so assets authored at
		// different scales (metres vs centimetres) are neither clipped nor lost in the distance.
		void UpdateCameraProjection();
		// Re-binds the current asset/clip to the preview component after it is created or the
		// mesh/skeleton changed. The component owns playback from then on.
		void BindPreviewAnimation();
		const EMesh* GetPreviewMeshResource() const;
		BOOL32 BuildSkeletonBindPreviewBound(const ESkeleton& InSkeleton, EBoundAABB& OutBound) const;
		// Skeletal assets use their skeleton's authored preview rotation to map the component
		// basis into the preview world. The component rotation and placement maths must use the
		// same value: computing the AABB centre in mesh space while drawing the mesh rotated
		// offsets the preview.
		Quaternion GetPreviewMeshRotation() const;
		// The mesh point that is pinned to the preview zone origin. Static meshes use their
		// geometry centre; skinned meshes use the skeleton root so every character stands on the
		// same spot regardless of weapons or pose bounds.
		Vector3 GetPreviewPivot(const Vector3& InBoundsCenter) const;

	private:
		BOOL8					m_Initialized = FALSE;
		// Set by Tick (GameThread) and cleared by RenderFrame (RenderThread): one published
		// frame is one recorded frame, and a panel that stopped ticking stops rendering.
		BOOL8					m_bRenderRequested = FALSE;
		BOOL8					m_AutoRotate = TRUE;
		BOOL8					m_PlayAnimation = TRUE;
		BOOL8					m_PreviewRootMotion = FALSE;
		Vector3					m_RootMotionCameraOffset = Vector3::Zero();
		UINT32				m_ViewportWidth = 512u;
		UINT32				m_ViewportHeight = 512u;
		FLOAT				m_PlaybackRate = 1.0f;
		FLOAT				m_OrbitRadians = 0.0f;
		FLOAT				m_PlaybackTimeSeconds = 0.0f;
		FLOAT				m_CameraDistance = 200.0f;
		FLOAT				m_CameraZoom = 1.0f;
		Vector3				m_CameraPanOffset = Vector3::Zero();
		// Set when a mesh/skeleton bind cannot frame yet (resource still loading); Tick retries
		// instead of leaving the camera at the default distance.
		BOOL8				m_bCameraFramingPending = TRUE;
		Quaternion			m_PreviewMeshRotation = Quaternion::Identity();
		UINT64				m_LastPreviewRotationRevision = 0u;
		// Offset from the zone origin to the framing centre in preview space. The pivot sits on
		// the zone origin, while the camera still needs to look at the whole mesh.
		Vector3				m_CameraFocusOffset = Vector3::Zero();
		EString				m_DebugLabel;
		Vector3				m_ZoneOrigin = Vector3::Zero();
		PActor* 				m_CameraActor = nullptr;
		PCameraComponent*	m_CameraComponent = nullptr;
		PWorld*				m_PreviewWorld = nullptr;
		RSceneRenderer*		m_PreviewRenderer = nullptr;
		PActor*				m_PreviewActor = nullptr;
		Vector3				m_PreviewActorRestLocation = Vector3::Zero();
		PStaticMeshComponent*	m_StaticMeshComponent = nullptr;
		PSkeletalMeshComponent*	m_SkeletalMeshComponent = nullptr;
		const EStaticMeshAsset*	m_StaticMeshAsset = nullptr;
		const ESkinnedMeshAsset*	m_SkinnedMeshAsset = nullptr;
		const ESkeletonAsset*	m_SkeletonAsset = nullptr;
		const ESkeletonAnimationAsset*	m_AnimationAsset = nullptr;
		struct FPreviewRetargetSourceState;
		FPreviewRetargetSourceState* m_RetargetSource = nullptr;
		INT32					m_AnimationClipIndex = -1;
		const ESkeletonAnimationClip*	m_AnimationClip = nullptr;
		const EAnimMontage*		m_Montage = nullptr;
		EString					m_MontageSectionName;
		BOOL8					m_bMontageMode = FALSE;
		EAnimationLoopMode		m_LoopMode = ANIMATION_LOOP_REPEAT;
	public:
		EAssetPreviewScene(const EAssetPreviewScene&) = delete;
		EAssetPreviewScene& operator=(const EAssetPreviewScene&) = delete;
	};
}

#endif