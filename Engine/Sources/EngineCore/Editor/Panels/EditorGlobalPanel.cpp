#include <Editor/Panels/EditorGlobalPanel.h>

#if ENGINE_EDITOR_ONLY

#include <Base/RTTI/RTTIManager.h>
#include <imgui.h>
#include <PhysicsConfig/PhysicsConfig.h>
#include <RenderProxy/RenderSingletonObject.h>
#include <Navigation/NavigationManager.h>
#include <Editor/Manager/EditorSettings.h>
#include <Renderer/SceneRenderer.h>
#include "EditorProfilerPanel.h"
#include <Development/EditorLogManager.h>
#include "../Main/MainManager.h"

namespace PigeonEngine
{
	static void RegisterEditorGlobalPanelClassTypes()
	{
		RegisterClassType<EEditorGlobalPanel, EManagerBase>();
	}

	PE_REGISTER_CLASS_TYPE(&RegisterEditorGlobalPanelClassTypes);

	EEditorGlobalPanel::EEditorGlobalPanel()
	{
	}

	EEditorGlobalPanel::~EEditorGlobalPanel()
	{
	}

	void EEditorGlobalPanel::Initialize()
	{
		bWaterEnabled = TRUE;
	}

	void EEditorGlobalPanel::ShutDown()
	{
	}

	void EEditorGlobalPanel::ApplySettings()
	{
		FPhysicsCommonSettings::GetSingleton()->bDrawCollision = EEditorSettings::GetShowCollision();
		RDebugWireframePrimitiveManager::GetManagerSingleton()->SetDebugWireframeVisible(EEditorSettings::GetShowDebugWireframe());
		ENavigationManager* NavigationManager = ENavigationManager::GetManagerSingleton();
		NavigationManager->SetDebugDrawEnabled(EEditorSettings::GetShowNavigation());
		NavigationManager->SetDebugDrawMode(EEditorSettings::GetFullNavMeshPolygons()
			? ENavigationDebugModeType::NAVIGATION_DEBUG_FULL
			: ENavigationDebugModeType::NAVIGATION_DEBUG_BOUNDARY);
		NavigationManager->SetDebugTrianglesEnabled(EEditorSettings::GetShowNavMeshTriangulation());
	}

	void EEditorGlobalPanel::DrawDisplaySettingsContents()
	{
		EMainManager* MainManager = EMainManager::GetManagerSingleton();
		if (!MainManager)
		{
			return;
		}

		const TArray<RResolutionItem>& Resolutions = MainManager->GetSupportedResolutions();
		const INT32 ResolutionCount = static_cast<INT32>(Resolutions.Num());

		if (ResolutionCount > 0)
		{
			// Clamp index in case resolution list changed
			if (SelectedResolutionIndex >= ResolutionCount)
			{
				SelectedResolutionIndex = ResolutionCount - 1;
			}

			const RResolutionItem& CurrentItem = Resolutions[SelectedResolutionIndex];
			char PreviewBuffer[32];
			::sprintf_s(PreviewBuffer, sizeof(PreviewBuffer), "%ux%u", CurrentItem.Width, CurrentItem.Height);

			if (ImGui::BeginCombo("Resolution", PreviewBuffer))
			{
				for (INT32 Index = 0; Index < ResolutionCount; ++Index)
				{
					const RResolutionItem& Item = Resolutions[Index];
					char ItemBuffer[32];
					::sprintf_s(ItemBuffer, sizeof(ItemBuffer), "%ux%u", Item.Width, Item.Height);

					const BOOL32 bSelected = (Index == SelectedResolutionIndex);
					if (ImGui::Selectable(ItemBuffer, bSelected != FALSE))
					{
						SelectedResolutionIndex = Index;
					}
					if (bSelected)
					{
						ImGui::SetItemDefaultFocus();
					}
				}
				ImGui::EndCombo();
			}
		}
		else
		{
			ImGui::TextDisabled("No resolutions available");
		}

		bool bFullscreen = (bIsFullscreen != FALSE);
		ImGui::Checkbox("Fullscreen (Borderless)", &bFullscreen);
		bIsFullscreen = bFullscreen ? TRUE : FALSE;

		ImGui::Separator();

		// The collision shapes a physics body draws are queued as debug wireframe primitives of
		// their own, so this decides whether they are queued at all. The wireframe overlay has
		// its own master switch below; with that off, nothing reaches the render pass even when
		// this is on.
		FPhysicsCommonSettings* PhysicsSettings = FPhysicsCommonSettings::GetSingleton();
		bool bShowCollision = (PhysicsSettings->bDrawCollision != FALSE);
		if (ImGui::Checkbox("Show Collision", &bShowCollision))
		{
			PhysicsSettings->bDrawCollision = bShowCollision ? TRUE : FALSE;
			EEditorSettings::SetShowCollision(PhysicsSettings->bDrawCollision);
		}

		// Everything the debug wireframe manager owns - the built in primitive preview, the
		// selection gizmo, object bounds and the collision shapes when enabled - is one overlay,
		// so one checkbox hides all of it.
		RDebugWireframePrimitiveManager* DebugWireframeManager = RDebugWireframePrimitiveManager::GetManagerSingleton();
		bool bShowDebugWireframe = (DebugWireframeManager->IsDebugWireframeVisible() != FALSE);
		if (ImGui::Checkbox("Show Debug Wireframe", &bShowDebugWireframe))
		{
			DebugWireframeManager->SetDebugWireframeVisible(bShowDebugWireframe ? TRUE : FALSE);
			EEditorSettings::SetShowDebugWireframe(bShowDebugWireframe ? TRUE : FALSE);
		}
		if ((PhysicsSettings->bDrawCollision != FALSE) && (DebugWireframeManager->IsDebugWireframeVisible() == FALSE))
		{
			ImGui::TextDisabled("Collision shapes are hidden while Show Debug Wireframe is off.");
		}

		// The navigation overlay is drawn from the manager's cached segment list, so it keeps a
		// switch of its own: the mesh is usually inspected without the bounds and collision
		// overlays the checkbox above controls.
		ENavigationManager* NavigationManager = ENavigationManager::GetManagerSingleton();
		bool bShowNavigation = (NavigationManager->IsDebugDrawEnabled() != FALSE);
		if (ImGui::Checkbox("Show Navigation", &bShowNavigation))
		{
			NavigationManager->SetDebugDrawEnabled(bShowNavigation ? TRUE : FALSE);
			EEditorSettings::SetShowNavigation(bShowNavigation ? TRUE : FALSE);
		}
		if (bShowNavigation)
		{
			bool bFullNavigation = (NavigationManager->GetDebugDrawMode() == ENavigationDebugModeType::NAVIGATION_DEBUG_FULL);
			if (ImGui::Checkbox("  Full NavMesh Polygons", &bFullNavigation))
			{
				NavigationManager->SetDebugDrawMode(bFullNavigation
					? ENavigationDebugModeType::NAVIGATION_DEBUG_FULL
					: ENavigationDebugModeType::NAVIGATION_DEBUG_BOUNDARY);
				EEditorSettings::SetFullNavMeshPolygons(bFullNavigation ? TRUE : FALSE);
			}

			bool bShowTriangles = (NavigationManager->IsDebugTrianglesEnabled() != FALSE);
			if (ImGui::Checkbox("  NavMesh Triangulation", &bShowTriangles))
			{
				NavigationManager->SetDebugTrianglesEnabled(bShowTriangles ? TRUE : FALSE);
				EEditorSettings::SetShowNavMeshTriangulation(bShowTriangles ? TRUE : FALSE);
			}
		}

		ImGui::Separator();

		RSceneRenderer* SceneRenderer = MainManager->GetSceneRenderer();
		RScene* RenderScene = ((SceneRenderer != nullptr) ? SceneRenderer->GetRenderScene() : nullptr);

		// The world level water switch: off stops the simulation, the ground capture and the
		// surface draw. Each water body's own pause stays in its component detail.
		bool bWaterEnabledForPanel = (bWaterEnabled != FALSE);
		if (ImGui::Checkbox("Water Enabled", &bWaterEnabledForPanel))
		{
			bWaterEnabled = (bWaterEnabledForPanel ? TRUE : FALSE);
			if (RenderScene != nullptr)
			{
				RenderScene->SetWaterEnabled(bWaterEnabled);
			}
		}

		// A paused body keeps its last valid image drawable while this is on. Off closes the
		// water output, so a paused body draws nothing; consumers read one status either way.
		bool bWaterDrawPausedOutputForPanel = (bWaterDrawPausedOutput != FALSE);
		if (ImGui::Checkbox("Draw Paused Water", &bWaterDrawPausedOutputForPanel))
		{
			bWaterDrawPausedOutput = (bWaterDrawPausedOutputForPanel ? TRUE : FALSE);
			if (RenderScene != nullptr)
			{
				RenderScene->SetWaterDrawPausedOutput(bWaterDrawPausedOutput);
			}
		}

		ImGui::Separator();

		if (ImGui::Button("Apply") && ResolutionCount > 0)
		{
			EMainManager* Manager = EMainManager::GetManagerSingleton();
			if (Manager)
			{
				const RResolutionItem& Selected = Resolutions[SelectedResolutionIndex];
				Manager->ApplyResolution(Selected.Width, Selected.Height, bIsFullscreen);
			}
		}
		ImGui::Separator();

		// Profiler dump: one timestamped CSV per group under Build/Temp/Profilers, next to the
		// run's logs. That directory is git ignored, so a dump never becomes part of the change set.
		if (ImGui::Button("Dump Profiler CSVs"))
		{
			TArray<EString> DumpPaths;
			if (EEditorProfilerPanel::GetManagerSingleton()->DumpToCsv(DumpPaths) != FALSE)
			{
				for (UINT32 PathIndex = 0u, PathNum = DumpPaths.Num<UINT32>(); PathIndex < PathNum; PathIndex++)
				{
					PE_LOG_LOG(EString(PE_TEXT("[Profiler] Dumped CSV: ")) + DumpPaths[PathIndex]);
				}
			}
			else
			{
				PE_LOG_ERROR(PE_TEXT("[Profiler] CSV dump failed; the profiler is disabled or a file could not be written."));
			}
		}
		ImGui::SameLine();
		ImGui::TextDisabled("Build/Temp/Profilers");

		ImGui::Separator();

		// The controlled restart: the main loop tears the engine down and brings it back in
		// this window at its next frame boundary. The device and every GPU resource are
		// recreated; the scene is reloaded by the normal Init path.
		if (ImGui::Button("Restart Engine"))
		{
			MainManager->RequestRestart(EEngineRestartScopeType::ENGINE_RESTART_SCOPE_ENGINE);
		}

		if (ImGui::Button("Simulate Device Lost (Debug)"))
		{
			// The engine forwards this to whichever back-end is live and reports the loss
			// through the normal detection path; the editor layer knows only the engine.
			MainManager->SimulateDeviceLost();
		}
	}
}

#endif
