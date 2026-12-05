#pragma once

#include <CoreMinimal.h>

#include <Animation/Graph/AnimationStateMachine.h>

namespace PigeonEngine
{

	/*
	* Parses the shared state-machine JSON schema into an in-memory machine. AnimGraph assets
	* use it for inline state machines; the legacy StateMachine asset loader used the same
	* schema before it was unified.
	*/
	BOOL32 ParseStateMachineJson(EAnimStateMachine& OutMachine, const EString& InJsonText, EString& OutError
		, BOOL32 bValidate = TRUE);

}
