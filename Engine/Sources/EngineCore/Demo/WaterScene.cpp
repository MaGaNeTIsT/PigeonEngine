#include "WaterScene.h"

#include <Asset/AssetLoadManager.h>
#include <Asset/TextureAsset/TextureAsset.h>
#include <Config/EngineConfig.h>
#include <Development/EditorLogManager.h>
#include <IO/FileHelper.h>
#include <PigeonBase/Object/Actor.h>
#include <PigeonBase/Object/World/World.h>
#include <PigeonBase/Object/Component/SceneComponent.h>
#include <PigeonBase/Object/Component/Primitive/StaticMeshComponent.h>
#include <PigeonBase/Object/Component/Water/WaterBodyComponent.h>
#include <PigeonBase/Object/Component/Water/WaterModifierComponent.h>
#include <RenderCommon.h>
#include <Shader/EngineShaderInstanceCache.h>
#include <ShaderAsset/ShaderAsset.h>
#include <ShaderAsset/ShaderInstance.h>
#include <ShaderAsset/ShaderJobBuilder.h>
#include <ShaderAsset/ShaderParameterSet.h>
#include <ShaderAsset/ShaderProgram.h>

namespace PigeonEngine
{

	// The sample pond sits beside the Sponza building. The body's world Y is its reference
	// plane; the visible ground is at Y = 0, so a surface offset of -50 puts the initial water
	// line at Y = 50 and the submerged block a visibly shallower column.
	const Vector3 GWaterSceneLocation = Vector3(3000.f, 0.f, 0.f);
	static const FLOAT GWaterReferenceY = 100.f;
	static const FLOAT GWaterInitialSurfaceOffset = -50.f;
	static const FLOAT GWaterAreaSize = 2000.f;
	static const UINT32 GWaterResolution = 256u;
	static const UINT32 GWaterSurfaceTessellation = 256u;

	static const CHAR* const GWaterMaterialName			= PE_TEXT("M_Water");
	static const CHAR* const GWaterMaterialFolder		= PE_TEXT("Projects/Demo/Water/M_Water");
	static const CHAR* const GWaterProgramName			= PE_TEXT("WaterSurface");
	static const CHAR* const GWaterTextureFolder		= PE_TEXT("EngineTextures/Demo/Water/");
	static const CHAR* const GWaterNormalTextureName	= PE_TEXT("WaterDetailNormal_01");
	static const CHAR* const GWaterFoamTextureName		= PE_TEXT("WaterFoam_01");
	static const CHAR* const GWaterNoiseTextureName		= PE_TEXT("WaterBlueNoise_01");

	struct FWaterSceneBuild
	{
	public:
		BOOL32						bStarted			= FALSE;
		BOOL32						bDone				= FALSE;
		BOOL32						bFailed				= FALSE;
		const EShaderInstance*		MaterialInstance	= nullptr;
		BOOL32						bTexturesBound		= FALSE;
	};

	static FWaterSceneBuild GWaterSceneState;

	// Writes one exposed SWE tunable into the body's shared parameter set, the same value layer
	// the editor panel edits.
	static void SetWaterSimulationScalar(PWaterBodyComponent& InComponent, const CHAR* InFieldName, const FLOAT InValue)
	{
		InComponent.GetSharedShaderParameters().SetScalar(EName(GWaterSimulationParamBlock), EName(InFieldName), InValue);
	}

	// Binds one exposed material texture. A generated image is imported with the colour space
	// the data needs; when it is not on disk yet the engine default is imported from its own
	// source PNG, so the material is always complete for the first frame.
	static BOOL32 BindWaterMaterialTexture(const EShaderInstance* InInstance, const CHAR* InFieldName
		, const CHAR* InGeneratedName, const RDefaultTextureType InDefaultType, const BOOL32 InIsSRGB)
	{
		ETextureAssetManager* TextureManager = ETextureAssetManager::GetManagerSingleton();
		if ((InInstance == nullptr) || (TextureManager == nullptr))
		{
			return FALSE;
		}

		const EString GeneratedFolder = EString(EBaseSettings::ENGINE_ASSET_DIRECTORY) + EString(GWaterTextureFolder);
		const EString GeneratedFullPath = GeneratedFolder + EString(InGeneratedName) + EString(PE_TEXT(".png"));
		const EString DefaultName(GetEngineDefaultTextureName(InDefaultType));
		const EString AssetName = (EFileHelper::IsFileExists(GeneratedFullPath) != FALSE)
			? EString(InGeneratedName) : DefaultName;

		// The engine default has no serialized asset until an import created one, so the fallback
		// also goes through an import source: a pure asset load would fail every tick and the
		// build would never place the body.
		FAssetImportSource ImportSource;
		if (EFileHelper::IsFileExists(GeneratedFullPath) != FALSE)
		{
			ImportSource.ImportPath		= GeneratedFolder;
			ImportSource.ImportName		= EString(InGeneratedName);
			ImportSource.bFallbackSRGB	= InIsSRGB;
		}
		else
		{
			ImportSource.ImportPath		= GetEngineDefaultTexturePath(InDefaultType);
			ImportSource.ImportName		= DefaultName;
		}
		ImportSource.ImportFileType	= EString(PE_TEXT("png"));
		const ETexture2DAsset* TextureAsset = nullptr;
		if (TextureManager->RequireLoadTexture2DAsset(EBaseSettings::ENGINE_TEXTURE_PATH, AssetName, TextureAsset, &ImportSource) == FALSE)
		{
			return FALSE;
		}

		const RRHITexture2D* TextureResource = ((TextureAsset != nullptr) ? TextureAsset->GetRenderResource() : nullptr);
		if (TextureResource == nullptr)
		{
			return FALSE;
		}
		// The instance arrives const because the cache hands it out that way; the value layer is
		// the part this call owns.
		EShaderParameterSet& Parameters = const_cast<EShaderParameterSet&>(InInstance->GetParameters());
		return Parameters.SetTexture(EName(), EName(InFieldName), TextureResource->Texture);
	}

	static BOOL32 BindWaterMaterialTextures(const EShaderInstance* InInstance)
	{
		if (!InInstance)
		{
			return FALSE;
		}
		if (BindWaterMaterialTexture(InInstance, PE_TEXT("WaterDetailNormalTex"), GWaterNormalTextureName, RDefaultTextureType::TEXTURE2D_BUMP, FALSE) == FALSE)
		{
			return FALSE;
		}
		if (BindWaterMaterialTexture(InInstance, PE_TEXT("WaterFoamTex"), GWaterFoamTextureName, RDefaultTextureType::TEXTURE2D_WHITE, FALSE) == FALSE)
		{
			return FALSE;
		}
		if (BindWaterMaterialTexture(InInstance, PE_TEXT("WaterNoiseTex"), GWaterNoiseTextureName, RDefaultTextureType::TEXTURE2D_WHITE, FALSE) == FALSE)
		{
			return FALSE;
		}
		return TRUE;
	}

	static const EShaderInstance* RequireWaterMaterialInstance()
	{
		REngineShaderInstanceCache* InstanceCache = REngineShaderInstanceCache::GetManagerSingleton();
		if (!InstanceCache)
		{
			return nullptr;
		}
		// The grid is generated, so the vertex profile is stated here instead of resolved from a
		// mesh asset. It is the engine mesh factory with the four streams the grid supplies.
		EShaderAssemblyRequest Request;
		Request.ShaderName		= EName(GWaterMaterialName);
		Request.MaterialName	= EString(GWaterMaterialFolder);
		Request.ProgramName		= EName(GWaterProgramName);
		Request.VertexFactory	= EShaderVertexFactoryType::ENGINE_MESH;
		Request.Profile.StreamProfile = SHADER_VERTEX_ATTRIBUTE_POSITION
			| SHADER_VERTEX_ATTRIBUTE_NORMAL
			| SHADER_VERTEX_ATTRIBUTE_TANGENT
			| SHADER_VERTEX_ATTRIBUTE_UV0;
		return InstanceCache->RequireMaterialInstance(Request);
	}

	static void AddWaterBody(PWorld& InWorld, const EShaderInstance* InMaterial)
	{
		PActor* BodyActor = new PActor();
		BodyActor->SetIsTickable(TRUE);
		POBJ_DEBUGNAME_SET(BodyActor, PE_TEXT("WaterBodyActor"));
		InWorld.AddActor(BodyActor);

		PWaterBodyComponent* Body = new PWaterBodyComponent();
		Body->SetIsTickable(TRUE);
		BodyActor->SetActorLocation(GWaterSceneLocation + Vector3(0.f, GWaterReferenceY, 0.f));
		Body->SetAreaSize(GWaterAreaSize, GWaterAreaSize);
		Body->SetResolution(GWaterResolution, GWaterResolution);
		Body->SetSurfaceTessellation(GWaterSurfaceTessellation);
		Body->SetInitialSurfaceOffset(GWaterInitialSurfaceOffset);
		Body->SetGroundCaptured(500.f, 2000.f);
		Body->SetTimeStep(1.f / 60.f, 3u, 1.f);
		Body->SetMaterialInstance(InMaterial);
		Body->SetWaterHeightScale(1.f);
		Body->SetWaterMaxHeight(300.f);
		Body->SetEnabled(TRUE);
		Body->SetWaveEnabled(TRUE);

		// The physics values live on the component now, so every pass reads the same copy.
		Body->SetPhysics(981.f, 250.f, 250.f, 0.2f, 0.05f, 0.5f, 2.f, 0.0001f);
		Body->SetFoamTransport(0.001f, 400.f, 0.1f, 0.f, 1.f, 500.f, 0.001f, 1.f);
		Body->SetWet(1.f, 2.f, 0.001f);
		// The pond's island makes the SDF shoreline visible; 256 is the default resolution and
		// the threshold is the water depth that counts as inside.
		Body->SetSDFEnabled(TRUE);
		Body->SetSDFBeachWaveEnabled(TRUE);
		Body->SetSDFSettings(256u, 256u, 0.5f, 500.f);

		// The wave and outline values are read by one pass each, so they stay in the shared
		// parameter set and are edited on the shader parameter panel.
		SetWaterSimulationScalar(*Body, PE_TEXT("WaveLength"), 500.f);
		SetWaterSimulationScalar(*Body, PE_TEXT("WaveSpeed"), 200.f);
		SetWaterSimulationScalar(*Body, PE_TEXT("WaveAmplitude"), 20.f);
		SetWaterSimulationScalar(*Body, PE_TEXT("WaveSteepness"), 0.5f);
		SetWaterSimulationScalar(*Body, PE_TEXT("WaveVelocityScale"), 0.085f);
		SetWaterSimulationScalar(*Body, PE_TEXT("WaveCalming"), 0.015f);
		SetWaterSimulationScalar(*Body, PE_TEXT("WaveMaxSurfaceY"), 250.f);

		BodyActor->AddComponent(Body);
	}

	static void AddWaterModifier(PWorld& InWorld, const EWaterModifierType InType, const Vector3& InLocation
		, const Vector2& InVelocity)
	{
		PActor* ModifierActor = new PActor();
		ModifierActor->SetIsTickable(TRUE);
		POBJ_DEBUGNAME_SET(ModifierActor, (InType == EWaterModifierType::WATER_MODIFIER_INLET) ? PE_TEXT("WaterInletActor") : PE_TEXT("WaterOutletActor"));
		InWorld.AddActor(ModifierActor);

		PWaterModifierComponent* Modifier = new PWaterModifierComponent();
		Modifier->SetIsTickable(TRUE);
		ModifierActor->SetActorLocation(InLocation);
		// Both demo sources are standard modifiers; the mode is what makes one fill and the
		// other drain. The target is a world Y, so it stays a horizontal surface over any
		// ground the modifier covers.
		const BOOL32 bIsInlet = (InType == EWaterModifierType::WATER_MODIFIER_INLET) ? TRUE : FALSE;
		Modifier->SetModifierType(EWaterModifierType::WATER_MODIFIER_STANDARD);
		Modifier->SetMode((bIsInlet != FALSE) ? EWaterModifierModeType::WATER_MODIFIER_MODE_MAX : EWaterModifierModeType::WATER_MODIFIER_MODE_MIN);
		Modifier->SetTargetSurfaceY((bIsInlet != FALSE) ? 90.f : 0.f);
		Modifier->SetSize(300.f, 300.f);
		Modifier->SetBoundHeight(600.f);
		Modifier->SetVelocity(InVelocity.x, InVelocity.y);
		Modifier->SetHardness(0.5f);
		Modifier->SetIntensity(1.f);
		Modifier->SetRadius(1.f);
		Modifier->SetDuration(-1.f);
		Modifier->SetEnabled(TRUE);
		ModifierActor->AddComponent(Modifier);
	}

	static void AddGroundProbe(PWorld& InWorld)
	{
		// A raised patch inside the pond. The capture sees its top at Y = 40, so the ground
		// relative to the reference is 10 instead of 50 and the water column above it is shallower.
		PActor* ProbeActor = new PActor();
		ProbeActor->SetIsTickable(TRUE);
		POBJ_DEBUGNAME_SET(ProbeActor, PE_TEXT("WaterGroundProbe"));
		InWorld.AddActor(ProbeActor);

		FAssetImportSource ImportSource;
		ImportSource.ImportPath		= EString(EBaseSettings::ENGINE_ASSET_DIRECTORY) + EString(PE_TEXT("EngineModels/BaseShapes/"));
		ImportSource.ImportName		= EString(PE_TEXT("Cube"));
		ImportSource.ImportFileType	= EString(PE_TEXT("obj"));
		ImportSource.bIsCombineSubmeshes = TRUE;
		ImportSource.bIsOptimizeMeshes = TRUE;

		PStaticMeshComponent* ProbeMesh = new PStaticMeshComponent();
		ProbeMesh->SetIsTickable(TRUE);
		ProbeMesh->RequestMeshAsset(EString(PE_TEXT("Cube")), &ImportSource);
		// The component captures its owner's transform while it is added, so the probe's
		// placement has to exist first.
		ProbeActor->SetActorScale(Vector3(300.f, 40.f, 300.f));
		ProbeActor->SetActorLocation(GWaterSceneLocation + Vector3(0.f, 20.f, 0.f));
		ProbeActor->AddComponent(ProbeMesh);
	}

	static BOOL32 StepWaterSceneBuild(PWorld& InWorld)
	{
		if ((GWaterSceneState.bDone != FALSE) || (GWaterSceneState.bFailed != FALSE))
		{
			return TRUE;
		}

		if (!GWaterSceneState.MaterialInstance)
		{
			GWaterSceneState.MaterialInstance = RequireWaterMaterialInstance();
			if (!GWaterSceneState.MaterialInstance)
			{
				return FALSE;
			}
		}
		if (GWaterSceneState.bTexturesBound == FALSE)
		{
			if (!BindWaterMaterialTextures(GWaterSceneState.MaterialInstance))
			{
				return FALSE;
			}
			GWaterSceneState.bTexturesBound = TRUE;
		}

		AddWaterBody(InWorld, GWaterSceneState.MaterialInstance);
		AddWaterModifier(InWorld, EWaterModifierType::WATER_MODIFIER_INLET
			, GWaterSceneLocation + Vector3(-500.f, GWaterReferenceY, 0.f), Vector2(150.f, 0.f));
		// The outlet drains with Min and adds no current: a velocity that points back into the
		// pond fights the drain and keeps the rim churning instead of settling.
		AddWaterModifier(InWorld, EWaterModifierType::WATER_MODIFIER_OUTLET
			, GWaterSceneLocation + Vector3(500.f, GWaterReferenceY, 0.f), Vector2(0.f, 0.f));
		AddGroundProbe(InWorld);

		GWaterSceneState.bDone = TRUE;
		PE_LOG_LOG(EString(PE_TEXT("[WaterScene] Built one water body, one inlet and one outlet.")));
		return TRUE;
	}

	void ResetDemoWaterSceneBuild()
	{
		GWaterSceneState.bStarted			= FALSE;
		GWaterSceneState.bDone				= FALSE;
		GWaterSceneState.bFailed			= FALSE;
		GWaterSceneState.MaterialInstance	= nullptr;
		GWaterSceneState.bTexturesBound		= FALSE;
	}

	void BuildDemoWaterScene(PWorld& InWorld)
	{
		if ((GWaterSceneState.bStarted != FALSE) || (GWaterSceneState.bDone != FALSE) || (GWaterSceneState.bFailed != FALSE))
		{
			return;
		}
		GWaterSceneState.bStarted = TRUE;

		PActor* BuilderActor = new PActor();
		BuilderActor->SetIsTickable(TRUE);
		POBJ_DEBUGNAME_SET(BuilderActor, PE_TEXT("WaterSceneBuilder"));
		InWorld.AddActor(BuilderActor);

		PSceneComponent* BuilderComponent = new PSceneComponent();
		BuilderComponent->SetIsTickable(TRUE);
		BuilderActor->AddComponent(BuilderComponent);

		PWorld* WorldPointer = &InWorld;
		BuilderComponent->AddDeferredApply([WorldPointer]() -> BOOL32
		{
			return StepWaterSceneBuild(*WorldPointer);
		});
	}

}	// namespace PigeonEngine
