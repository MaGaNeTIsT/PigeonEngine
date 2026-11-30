#pragma once

#include <CoreMinimal.h>

#include "Component.h"
#if ENGINE_EDITOR_ONLY
#include <Editor/ShaderParameterEditor.h>
#endif

namespace PigeonEngine
{

	class PActor;
	class PActorComponent : public PComponent
	{
	public:
		virtual void Init() override;
		virtual void Uninit() override;
	public:
		virtual BOOL32 ContainTransform() const;

		CLASS_VIRTUAL_NOCOPY_BODY(PActorComponent)

	public:
		PActor* GetOwnerActor() const;
		void    RemoveFromOwnerActor();
		void	OnAddedToScene(PWorld* World);
		void	OnRemovedFromScene();
	//protected: //Phyiscs Test note : Time 23/11/5
		void    SetOwnerActor(PActor* NewOwner);
	private:
		PActor* Owner = nullptr;

	public:
		virtual void Destroy() override;

		// Render proxy functions START
	public:
		virtual BOOL32	IsVisible() const;
		BOOL32			ShouldRender() const;
		BOOL32			IsRenderStateDirty() const;
		virtual void	CreateRenderState();
		virtual void	DestroyRenderState();
		virtual void	SendUpdateRenderState();
	protected:
		virtual void	MarkRenderStateAsDirty();
		virtual void	CleanMarkRenderStateDirty();
	protected:
		BOOL32	RenderStateDirty = FALSE;
		// Render proxy functions END

#if ENGINE_EDITOR_ONLY
	public:
		virtual void GenerateComponentOutline(const PActorComponent* WorldCurrentSelectedComponent);
		virtual void GenerateComponentDetail();
		// Sources the details panel draws under "Shader Parameters". The default is empty: a
		// component that references no shader has nothing to show.
		virtual void CollectEditorShaderParameters(TArray<FEditorShaderParameterSource>& OutSources) const;
		virtual void OnSelectedByImGui();
#endif

	};
}
