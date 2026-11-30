#pragma once

#if ENGINE_EDITOR_ONLY

#include <CoreMinimal.h>

namespace PigeonEngine
{

	class PActorComponent;
	class EShaderInstance;
	class EShaderParameterSet;
	class EShaderProgram;

	/*
	* One shader parameter source the details panel can draw. Parameters is the value layer the
	* panel reads and writes; Programs supplies the reflections used to enumerate the exposed
	* fields. A normal instance contributes one program; a multi pass consumer contributes one
	* program per pass and one shared set.
	*/
	struct FEditorShaderParameterSource
	{
	public:
		EString							DisplayName;
		EShaderParameterSet*			Parameters	= nullptr;
		TArray<const EShaderProgram*>	Programs;
		const EShaderInstance*			Instance	= nullptr;
	};

	// Builds the source of one instance: its own parameter set and its resolved program.
	extern FEditorShaderParameterSource	MakeEditorShaderParameterSource(const EShaderInstance& InInstance, const EString& InDisplayName);

	// Adds a source for one instance, skipping a source the list already carries for the same
	// instance. Components use it from their collector.
	extern void	AddEditorShaderInstanceSource(TArray<FEditorShaderParameterSource>& InOutSources
		, const EShaderInstance& InInstance, const EString& InDisplayName);

	// Draws the trailing "Shader Parameters" section of the details panel. Does nothing when the
	// component references no shader.
	extern void	DrawEditorShaderParameterSection(const PActorComponent& InComponent);

};

#endif
