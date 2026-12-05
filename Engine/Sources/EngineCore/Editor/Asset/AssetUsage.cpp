#include <Editor/Asset/AssetUsage.h>
#include <Animation/Graph/AnimationStateMachine.h>

#if ENGINE_EDITOR_ONLY

#include <AnimationAsset/AnimationAsset.h>
#include <AnimationMontageAsset/AnimationMontageAsset.h>
#include <AnimGraphAsset/AnimGraphAsset.h>
#include <MotionDatabaseAsset/MotionDatabaseAsset.h>
#include <Base/DataStructure/Text/Path.h>
#include <PigeonBase/Object/Actor.h>
#include <PigeonBase/Object/Actor/NavMeshActor.h>
#include <PigeonBase/Object/World/World.h>
#include <PigeonBase/Object/World/WorldManager.h>

namespace PigeonEngine
{
	namespace EAssetUsage
	{
		namespace
		{
			void AddUniqueUser(TArray<EString>& OutUsers, const EString& InUserName)
			{
				if ((InUserName.Length() > 0u) && (OutUsers.Find(InUserName) == static_cast<UINT32>(-1)))
				{
					OutUsers.Add(InUserName);
				}
			}
		}

		void CollectUsers(const EString& InAssetPath, const EAssetType& InType, TArray<EString>& OutUsers)
		{
			OutUsers.Empty();
			const EString AssetName = EPath::GetFileNameWithoutExtension(InAssetPath);
			if (AssetName.Length() <= 0u)
			{
				return;
			}

			if (InType == ASSET_TYPE_ANIMATION)
			{
				TArray<const EAnimMontageAsset*> MontageAssets;
				EAnimMontageManager::GetManagerSingleton()->GetLoadedAssets(MontageAssets);
				for (INT32 AssetIndex = 0, AssetNum = MontageAssets.Num<INT32>(); AssetIndex < AssetNum; AssetIndex++)
				{
					const EAnimMontage* Montage = (MontageAssets[AssetIndex]
						? MontageAssets[AssetIndex]->GetStoragedResource() : nullptr);
					if (Montage && (Montage->AnimationAssetName == AssetName))
					{
						AddUniqueUser(OutUsers, MontageAssets[AssetIndex]->GetAssetName());
					}
				}
				TArray<const EAnimGraphAsset*> GraphAssets;
				EAnimGraphManager::GetManagerSingleton()->GetLoadedAssets(GraphAssets);
				for (INT32 AssetIndex = 0, AssetNum = GraphAssets.Num<INT32>(); AssetIndex < AssetNum; AssetIndex++)
				{
					const EAnimGraph* Graph = (GraphAssets[AssetIndex]
						? GraphAssets[AssetIndex]->GetStoragedResource() : nullptr);
					if (!Graph)
					{
						continue;
					}
					BOOL32 bUses = ((Graph->AnimationAssetName == AssetName) ? TRUE : FALSE);
					for (INT32 NodeIndex = 0; (NodeIndex < Graph->Nodes.Num()) && (bUses == FALSE); NodeIndex++)
					{
						bUses = ((Graph->Nodes[NodeIndex].AnimationAssetName == AssetName) ? TRUE : FALSE);
					}
					for (INT32 MachineIndex = 0; (MachineIndex < Graph->StateMachines.Num()) && (bUses == FALSE); MachineIndex++)
					{
						const EAnimStateMachine* Machine = Graph->StateMachines[MachineIndex].get();
						if (!Machine)
						{
							continue;
						}
						for (INT32 StateIndex = 0; StateIndex < Machine->States.Num(); StateIndex++)
						{
							if (Machine->States[StateIndex].AnimationAssetName == AssetName)
							{
								bUses = TRUE;
								break;
							}
						}
					}
					if (bUses != FALSE)
					{
						AddUniqueUser(OutUsers, GraphAssets[AssetIndex]->GetAssetName());
					}
				}
				TArray<const EMotionDatabaseAsset*> DatabaseAssets;
				EMotionDatabaseManager::GetManagerSingleton()->GetLoadedAssets(DatabaseAssets);
				for (INT32 AssetIndex = 0, AssetNum = DatabaseAssets.Num<INT32>(); AssetIndex < AssetNum; AssetIndex++)
				{
					const EAnimMotionDatabase* Database = (DatabaseAssets[AssetIndex]
						? DatabaseAssets[AssetIndex]->GetStoragedResource() : nullptr);
					if (!Database)
					{
						continue;
					}
					for (INT32 ClipIndex = 0; ClipIndex < Database->Clips.Num(); ClipIndex++)
					{
						if (Database->Clips[ClipIndex].AnimationAssetName == AssetName)
						{
							AddUniqueUser(OutUsers, DatabaseAssets[AssetIndex]->GetAssetName());
							break;
						}
					}
				}
			}
			else if (InType == ASSET_TYPE_SKELETON)
			{
				TArray<const EAnimMontageAsset*> MontageAssets;
				EAnimMontageManager::GetManagerSingleton()->GetLoadedAssets(MontageAssets);
				for (INT32 AssetIndex = 0, AssetNum = MontageAssets.Num<INT32>(); AssetIndex < AssetNum; AssetIndex++)
				{
					const EAnimMontage* Montage = (MontageAssets[AssetIndex]
						? MontageAssets[AssetIndex]->GetStoragedResource() : nullptr);
					if (Montage && (Montage->SkeletonName == AssetName))
					{
						AddUniqueUser(OutUsers, MontageAssets[AssetIndex]->GetAssetName());
					}
				}
				TArray<const EAnimGraphAsset*> SkeletonGraphAssets;
				EAnimGraphManager::GetManagerSingleton()->GetLoadedAssets(SkeletonGraphAssets);
				for (INT32 AssetIndex = 0, AssetNum = SkeletonGraphAssets.Num<INT32>(); AssetIndex < AssetNum; AssetIndex++)
				{
					const EAnimGraph* Graph = (SkeletonGraphAssets[AssetIndex]
						? SkeletonGraphAssets[AssetIndex]->GetStoragedResource() : nullptr);
					if (Graph && (Graph->SkeletonName == AssetName))
					{
						AddUniqueUser(OutUsers, SkeletonGraphAssets[AssetIndex]->GetAssetName());
					}
				}
				TArray<const ESkeletonAnimationAsset*> AnimationAssets;
				EAnimationManager::GetManagerSingleton()->GetLoadedAssets(AnimationAssets);
				for (INT32 AssetIndex = 0, AssetNum = AnimationAssets.Num<INT32>(); AssetIndex < AssetNum; AssetIndex++)
				{
					const ESkeletonAnimation* Animation = (AnimationAssets[AssetIndex]
						? AnimationAssets[AssetIndex]->GetStoragedResource() : nullptr);
					if (Animation && (Animation->GetSkeletonName() == AssetName))
					{
						AddUniqueUser(OutUsers, AnimationAssets[AssetIndex]->GetAssetName());
					}
				}
				TArray<const EMotionDatabaseAsset*> DatabaseAssets;
				EMotionDatabaseManager::GetManagerSingleton()->GetLoadedAssets(DatabaseAssets);
				for (INT32 AssetIndex = 0, AssetNum = DatabaseAssets.Num<INT32>(); AssetIndex < AssetNum; AssetIndex++)
				{
					const EAnimMotionDatabase* Database = (DatabaseAssets[AssetIndex]
						? DatabaseAssets[AssetIndex]->GetStoragedResource() : nullptr);
					if (Database && (Database->SkeletonName == AssetName))
					{
						AddUniqueUser(OutUsers, DatabaseAssets[AssetIndex]->GetAssetName());
					}
				}
			}
			else if (InType == ASSET_TYPE_ANIM_NOTIFY)
			{
				TArray<const ESkeletonAnimationAsset*> AnimationAssets;
				EAnimationManager::GetManagerSingleton()->GetLoadedAssets(AnimationAssets);
				for (INT32 AssetIndex = 0, AssetNum = AnimationAssets.Num<INT32>(); AssetIndex < AssetNum; AssetIndex++)
				{
					const ESkeletonAnimation* Animation = (AnimationAssets[AssetIndex]
						? AnimationAssets[AssetIndex]->GetStoragedResource() : nullptr);
					if (!Animation)
					{
						continue;
					}
					BOOL32 bUsed = FALSE;
					for (INT32 ClipIndex = 0; (ClipIndex < Animation->GetAnimationClipNum()) && (bUsed == FALSE); ClipIndex++)
					{
						const ESkeletonAnimationClip* Clip = Animation->GetAnimationClip(ClipIndex);
						for (INT32 NotifyIndex = 0; Clip && (NotifyIndex < Clip->Notifies.Num()); NotifyIndex++)
						{
							if (Clip->Notifies[NotifyIndex].NotifyAssetName == AssetName)
							{
								bUsed = TRUE;
								break;
							}
						}
					}
					if (bUsed != FALSE)
					{
						AddUniqueUser(OutUsers, AnimationAssets[AssetIndex]->GetAssetName());
					}
				}

				TArray<const EAnimMontageAsset*> MontageAssets;
				EAnimMontageManager::GetManagerSingleton()->GetLoadedAssets(MontageAssets);
				for (INT32 AssetIndex = 0, AssetNum = MontageAssets.Num<INT32>(); AssetIndex < AssetNum; AssetIndex++)
				{
					const EAnimMontage* Montage = (MontageAssets[AssetIndex]
						? MontageAssets[AssetIndex]->GetStoragedResource() : nullptr);
					if (!Montage)
					{
						continue;
					}
					BOOL32 bUsed = FALSE;
					for (INT32 SectionIndex = 0; (SectionIndex < Montage->Sections.Num()) && (bUsed == FALSE); SectionIndex++)
					{
						const TArray<FAnimNotifyEvent>& Notifies = Montage->Sections[SectionIndex].Notifies;
						for (INT32 NotifyIndex = 0; NotifyIndex < Notifies.Num(); NotifyIndex++)
						{
							if (Notifies[NotifyIndex].NotifyAssetName == AssetName)
							{
								bUsed = TRUE;
								break;
							}
						}
					}
					if (bUsed != FALSE)
					{
						AddUniqueUser(OutUsers, MontageAssets[AssetIndex]->GetAssetName());
					}
				}
			}
			else if (InType == ASSET_TYPE_NAV_MESH)
			{
				// Navmesh assets are referenced by the agent profiles of the open level, so the
				// users are its navmesh actors.
				PWorld* World = EWorldManager::GetManagerSingleton()->GetWorld();
				if (World)
				{
					const TArray<PActor*>& Actors = World->GetAllActors();
					for (INT32 ActorIndex = 0, ActorNum = Actors.Num<INT32>(); ActorIndex < ActorNum; ActorIndex++)
					{
						PActor* Actor = Actors[ActorIndex];
						const PNavMeshActor* NavMeshActor = dynamic_cast<const PNavMeshActor*>(Actor);
						if ((!!NavMeshActor) && (NavMeshActor->GetNavMeshAssetName() == AssetName))
						{
							AddUniqueUser(OutUsers, POBJ_DEBUGNAME_GET(Actor));
						}
					}
				}
			}
			else if (InType == ASSET_TYPE_ANIM_GRAPH)
			{
				TArray<const EAnimGraphAsset*> GraphAssets;
				EAnimGraphManager::GetManagerSingleton()->GetLoadedAssets(GraphAssets);
				for (INT32 AssetIndex = 0, AssetNum = GraphAssets.Num<INT32>(); AssetIndex < AssetNum; AssetIndex++)
				{
					const EAnimGraph* Graph = (GraphAssets[AssetIndex]
						? GraphAssets[AssetIndex]->GetStoragedResource() : nullptr);
					if (!Graph)
					{
						continue;
					}
					BOOL32 bUses = FALSE;
					for (INT32 NodeIndex = 0; (NodeIndex < Graph->Nodes.Num()) && (bUses == FALSE); NodeIndex++)
					{
						bUses = (((Graph->Nodes[NodeIndex].Type == EAnimGraphNodeType::SubGraph)
								&& (Graph->Nodes[NodeIndex].SubGraphAssetName == AssetName))
							|| ((Graph->Nodes[NodeIndex].Type == EAnimGraphNodeType::StateMachine)
								&& (Graph->Nodes[NodeIndex].StateMachineAssetName == AssetName))) ? TRUE : FALSE;
					}
					for (INT32 MachineIndex = 0; (MachineIndex < Graph->StateMachines.Num()) && (bUses == FALSE); MachineIndex++)
					{
						const EAnimStateMachine* Machine = Graph->StateMachines[MachineIndex].get();
						if (!Machine)
						{
							continue;
						}
						for (INT32 StateIndex = 0; StateIndex < Machine->States.Num(); StateIndex++)
						{
							if (Machine->States[StateIndex].AnimGraphName == AssetName)
							{
								bUses = TRUE;
								break;
							}
						}
					}
					if (bUses != FALSE)
					{
						AddUniqueUser(OutUsers, GraphAssets[AssetIndex]->GetAssetName());
					}
				}
			}
			else if (InType == ASSET_TYPE_ANIM_MOTION_DATABASE)
			{
				TArray<const EAnimGraphAsset*> GraphAssets;
				EAnimGraphManager::GetManagerSingleton()->GetLoadedAssets(GraphAssets);
				for (INT32 AssetIndex = 0, AssetNum = GraphAssets.Num<INT32>(); AssetIndex < AssetNum; AssetIndex++)
				{
					const EAnimGraph* Graph = (GraphAssets[AssetIndex]
						? GraphAssets[AssetIndex]->GetStoragedResource() : nullptr);
					if (!Graph)
					{
						continue;
					}
					for (INT32 NodeIndex = 0; NodeIndex < Graph->Nodes.Num(); NodeIndex++)
					{
						if ((Graph->Nodes[NodeIndex].Type == EAnimGraphNodeType::MotionMatching)
							&& (Graph->Nodes[NodeIndex].MotionDatabaseName == AssetName))
						{
							AddUniqueUser(OutUsers, GraphAssets[AssetIndex]->GetAssetName());
							break;
						}
					}
				}
			}
			else if (InType == ASSET_TYPE_ANIM_MONTAGE)
			{
				// No loaded runtime object references these by name today: they are opened
				// as documents, and rename/delete already refuses while the document is open.
				// The branches stay explicit so adding a reference later lands here.
			}
		}
	}
}

#endif
