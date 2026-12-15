#pragma once

#include <Animation/Graph/AnimationGraphSlot.h>
#include <Asset/AnimationMontageAsset/AnimationMontageAsset.h>

namespace PigeonEngine
{

	class EAnimInstance;

	/*
	* Owns the instance's montage layer stack and the playback/commit orchestration that
	* operates on it. The stack address is what the fixed Slot node and the graph external
	* context point at, so this object is a stable value member of EAnimInstance and must
	* never be copied or moved. Game-thread side effects (notifies, delegates, root reset and
	* asset holder refreshes) stay routed through the owning instance.
	*/
	class FAnimMontageController
	{
	public:
		void Advance(FLOAT InDeltaSeconds);
		void CommitSideEffects(EAnimInstance& InInstance, FLOAT InDeltaSeconds);

		BOOL32 PlayMontage(EAnimInstance& InInstance, const EAnimMontage* InMontage
			, const EString& InSectionName, FLOAT InPlayRate);
		void StopMontage(EAnimInstance& InInstance, FLOAT InBlendOutSeconds);
		void StopMontage(EAnimInstance& InInstance, const EString& InSlotName, FLOAT InBlendOutSeconds);
		void PauseMontage(EAnimInstance& InInstance);
		void PauseMontage(EAnimInstance& InInstance, const EString& InSlotName);
		void ResumeMontage(EAnimInstance& InInstance);
		void ResumeMontage(EAnimInstance& InInstance, const EString& InSlotName);
		void SetMontagePositionSeconds(EAnimInstance& InInstance, FLOAT InPositionSeconds);
		void SetMontagePlayRate(EAnimInstance& InInstance, FLOAT InPlayRate);
		void SetMontageLoopMode(EAnimInstance& InInstance, EAnimationLoopMode InLoopMode);
		PE_NODISCARD BOOL32 IsMontagePlaying(const EAnimInstance& InInstance) const;
		PE_NODISCARD BOOL32 IsMontagePlaying(const EAnimInstance& InInstance, const EString& InSlotName) const;
		PE_NODISCARD EAnimMontageInstance* GetMontageInstance(const EAnimInstance& InInstance) const;
		PE_NODISCARD EAnimMontageInstance* GetMontageInstanceBySlot(const EAnimInstance& InInstance
			, const EString& InSlotName) const;
		PE_NODISCARD INT32 GetMontageInstanceCount(const EAnimInstance& InInstance) const;
		PE_NODISCARD EAnimMontageInstance* GetMontageInstanceAt(const EAnimInstance& InInstance
			, INT32 InIndex) const;
		void ClearAllMontages(EAnimInstance& InInstance);
		PE_NODISCARD BOOL32 HasFullBodyMontage(const EAnimInstance& InInstance) const;
		PE_NODISCARD EAnimMontageInstance* FindFullBodyMontage(const EAnimInstance& InInstance) const;
		void RefreshMontageAssetLeases();

		FAnimMontageStack Stack;
		TArray<const EAnimMontage*> LeasedMontageAssets;
		TArray<TUniquePtr<TAssetLease<EAnimMontageAsset, EAnimMontageManager>>> MontageAssetLeases;

	private:
		// Steady-state scratch and montages the manager does not own (transient/preview).
		// Unleased montages are skipped until they leave the stack so a failed acquire is not
		// retried every commit.
		TArray<const EAnimMontage*> ActiveMontageScratch;
		TArray<const EAnimMontage*> UnleasedMontages;
	};

}
