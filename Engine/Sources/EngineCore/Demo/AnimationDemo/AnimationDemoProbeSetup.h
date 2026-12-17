#pragma once

#include <CoreMinimal.h>

namespace PigeonEngine
{
	class PActor;
	class PAnimationDemoComponent;
	class PAnimationDemoDirectorComponent;
	class PSceneComponent;
	class PSkeletalMeshComponent;
	class PWorld;

	struct FAnimationDemoProbeSetupIssue
	{
	public:
		EString Subject;
		EString Message;
		FAnimationDemoProbeSetupIssue() = default;
		FAnimationDemoProbeSetupIssue(const EString& InSubject, const EString& InMessage)
			: Subject(InSubject), Message(InMessage)
		{
		}
	};

	struct FAnimationDemoProbeSetupReport
	{
	public:
		INT32 ProbeCount = 0;
		INT32 UniqueModeCount = 0;
		INT32 UniqueIdCount = 0;
		INT32 RetargetLinkCount = 0;
		INT32 ErrorCount = 0;
		TArray<FAnimationDemoProbeSetupIssue> Issues;

		void Reset();
		void AddIssue(const EString& InSubject, const EString& InMessage);
	};

	namespace EAnimationDemoProbeSetup
	{
		PE_NODISCARD PAnimationDemoDirectorComponent* FindDirector(PWorld* InWorld);
		void CollectProbes(PWorld* InWorld, TArray<PAnimationDemoComponent*>& OutProbes);
		PE_NODISCARD BOOL32 ParseProbeOrder(const EString& InLabel, INT32& OutOrder);
		void ValidateWorldProbes(PWorld* InWorld, const TArray<PAnimationDemoComponent*>& InProbes
			, FAnimationDemoProbeSetupReport& OutReport);
		/*
		* Creates a transient PActor using the demo probe hierarchy contract: the actor root is
		* the logical world transform and one direct child skeletal mesh carries the visual
		* calibration. Stress actor creation reuses this so runtime actors follow the same
		* layout as serialized probes.
		*/
		PActor* CreateStandardSkeletalActor(PWorld* InWorld, const EString& InDebugName
			, const Vector3& InWorldLocation, const Quaternion& InWorldRotation
			, const ETransform& InMeshLocalTransform, PSkeletalMeshComponent*& OutMesh);
	}
}
