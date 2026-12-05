#pragma once

#include <CoreMinimal.h>

#if ENGINE_EDITOR_ONLY
namespace PigeonEngine
{
	namespace AnimationDemo
	{
		// Registers the window with the editor registry. Must run with the other panel
		// registrations, before EEditorSettings::Initialize.
		void RegisterPanel();
		// Registers editor-only Details sections for the director and probe components. The
		// AnimationDemo window remains the multi-probe review host.
		void RegisterCustomEditors();
		// Draws the Animation Demo window. The window itself (Begin/End, docking, X) is owned
		// by EEditorWindowRegistry; this only paints the contents.
		void DrawPanel();
	}
}
#endif
