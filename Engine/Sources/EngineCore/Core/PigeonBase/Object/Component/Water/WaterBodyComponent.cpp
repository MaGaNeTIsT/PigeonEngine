#include "WaterBodyComponent.h"

#include <Config/EngineConfig.h>
#include <IO/FileHelper.h>
#include <PigeonBase/Object/World/World.h>
#include <Reflection/Property.h>
#include <Renderer/RenderInterface.h>
#include <Renderer/ScenePass.h>
#include <Shader/EngineShaderInstanceCache.h>
#include <Shader/ShaderAssetBinding.h>
#include <ShaderAsset/ShaderAsset.h>
#include <ShaderAsset/ShaderInstance.h>
#include <ShaderAsset/ShaderJobBuilder.h>
#include <ShaderAsset/ShaderParameterSet.h>
#include <ShaderAsset/ShaderProgram.h>
#include <TextureAsset/TextureAsset.h>
#if ENGINE_EDITOR_ONLY
#include <Editor/ShaderParameterEditor.h>
#include <imgui.h>
#endif

namespace PigeonEngine
{

	namespace
	{
		PE_CONSTEXPR_STATIC const CHAR* GWaterProgramName		= PE_TEXT("WaterSurface");
		PE_CONSTEXPR_STATIC const CHAR* GWaterTextureFolder		= PE_TEXT("EngineTextures/Demo/Water/");
		PE_CONSTEXPR_STATIC const CHAR* GWaterNormalTextureName	= PE_TEXT("WaterDetailNormal_01");
		PE_CONSTEXPR_STATIC const CHAR* GWaterFoamTextureName	= PE_TEXT("WaterFoam_01");
		PE_CONSTEXPR_STATIC const CHAR* GWaterNoiseTextureName	= PE_TEXT("WaterBlueNoise_01");

		static EString MakeShaderNameFromMaterialFolder(const EString& InMaterialFolder)
		{
			const INT32 SlashIndex = InMaterialFolder.RightFind(PE_TEXT("/"));
			if (SlashIndex < 0)
			{
				return InMaterialFolder;
			}
			const UINT32 Start = static_cast<UINT32>(SlashIndex + 1);
			return InMaterialFolder.Substring(Start, InMaterialFolder.Length() - Start);
		}

		static void SetWaterSimulationScalar(EShaderParameterSet& InParameters, const CHAR* InFieldName, const FLOAT InValue)
		{
			InParameters.SetScalar(EName(GWaterSimulationParamBlock), EName(InFieldName), InValue);
		}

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

	}

	static void RegisterClassProperties()
		{
			const size_t ClassHash = GetClassHashCode<PWaterBodyComponent>();
			AddClassPropertyAccessors<PWaterBodyComponent, Vector2Int>(ClassHash, PE_TEXT("Resolution"),
				[](const PWaterBodyComponent* Component) -> Vector2Int { return Component->GetResolution(); },
				[](PWaterBodyComponent* Component, const Vector2Int& Value) -> void
				{
					Component->SetResolution(static_cast<UINT32>(EMath::Max(Value.x, 1)), static_cast<UINT32>(EMath::Max(Value.y, 1)));
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, Vector2>(ClassHash, PE_TEXT("AreaSize"),
				[](const PWaterBodyComponent* Component) -> Vector2 { return Component->GetAreaSize(); },
				[](PWaterBodyComponent* Component, const Vector2& Value) -> void { Component->SetAreaSize(Value.x, Value.y); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, UINT32>(ClassHash, PE_TEXT("SurfaceTessellation"),
				[](const PWaterBodyComponent* Component) -> UINT32 { return Component->GetSurfaceTessellation(); },
				[](PWaterBodyComponent* Component, const UINT32& Value) -> void { Component->SetSurfaceTessellation(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("InitialSurfaceOffset"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetInitialSurfaceOffset(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void { Component->SetInitialSurfaceOffset(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("ReferenceYOffset"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetReferenceYOffset(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void { Component->SetReferenceYOffset(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassBoolPropertyAccessors<PWaterBodyComponent>(ClassHash, PE_TEXT("Enabled"),
				[](const PWaterBodyComponent* Component) -> BOOL32 { return Component->GetEnabled(); },
				[](PWaterBodyComponent* Component, const BOOL32& Value) -> void { Component->SetEnabled(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassEnumPropertyAccessors<PWaterBodyComponent, EWaterGroundType>(ClassHash, PE_TEXT("GroundType"),
				[](const PWaterBodyComponent* Component) -> EWaterGroundType { return Component->GetGroundType(); },
				[](PWaterBodyComponent* Component, const EWaterGroundType& Value) -> void { Component->SetGroundType(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("GroundCaptureHeight"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetGroundCaptureHeight(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void { Component->SetGroundCaptureHeight(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("GroundDepthMax"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetGroundDepthMax(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void { Component->SetGroundDepthMax(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, TArray<FLOAT>>(ClassHash, PE_TEXT("GroundRelativeDepths"),
				[](const PWaterBodyComponent* Component) -> TArray<FLOAT> { return Component->GetGroundRelativeDepths(); },
				[](PWaterBodyComponent* Component, const TArray<FLOAT>& Value) -> void { Component->SetGroundRelativeDepths(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassBoolPropertyAccessors<PWaterBodyComponent>(ClassHash, PE_TEXT("WaveEnabled"),
				[](const PWaterBodyComponent* Component) -> BOOL32 { return Component->GetWaveEnabled(); },
				[](PWaterBodyComponent* Component, const BOOL32& Value) -> void { Component->SetWaveEnabled(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("FixedTimeStep"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetFixedTimeStep(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetTimeStep(Value, Component->GetMaxSubsteps(), Component->GetTimeScale());
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, UINT32>(ClassHash, PE_TEXT("MaxSubsteps"),
				[](const PWaterBodyComponent* Component) -> UINT32 { return Component->GetMaxSubsteps(); },
				[](PWaterBodyComponent* Component, const UINT32& Value) -> void
				{
					Component->SetTimeStep(Component->GetFixedTimeStep(), Value, Component->GetTimeScale());
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("TimeScale"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetTimeScale(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetTimeStep(Component->GetFixedTimeStep(), Component->GetMaxSubsteps(), Value);
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("WaterHeightScale"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetWaterHeightScale(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void { Component->SetWaterHeightScale(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("WaterMaxHeight"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetWaterMaxHeight(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void { Component->SetWaterMaxHeight(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassAssetPropertyAccessors<PWaterBodyComponent>(ClassHash, PE_TEXT("SurfaceMaterial"),
				[](const PWaterBodyComponent* Component) -> EString { return Component->GetSurfaceMaterial(); },
				[](PWaterBodyComponent* Component, const EString& Value) -> void { Component->SetSurfaceMaterial(Value); },
				EPropertyAssetType::MATERIAL,
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassBoolPropertyAccessors<PWaterBodyComponent>(ClassHash, PE_TEXT("HeightWetHighPrecision"),
				[](const PWaterBodyComponent* Component) -> BOOL32 { return Component->GetHeightWetHighPrecision(); },
				[](PWaterBodyComponent* Component, const BOOL32& Value) -> void { Component->SetHeightWetHighPrecision(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("Gravity"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetGravity(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetPhysics(Value, Component->GetVelocityClamp(), Component->GetAccelerationClamp()
						, Component->GetFriction(), Component->GetDamping(), Component->GetOvershootingBlend()
						, Component->GetOvershootingEdge(), Component->GetMinWater());
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("VelocityClamp"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetVelocityClamp(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetPhysics(Component->GetGravity(), Value, Component->GetAccelerationClamp()
						, Component->GetFriction(), Component->GetDamping(), Component->GetOvershootingBlend()
						, Component->GetOvershootingEdge(), Component->GetMinWater());
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("AccelerationClamp"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetAccelerationClamp(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetPhysics(Component->GetGravity(), Component->GetVelocityClamp(), Value
						, Component->GetFriction(), Component->GetDamping(), Component->GetOvershootingBlend()
						, Component->GetOvershootingEdge(), Component->GetMinWater());
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("Friction"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetFriction(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetPhysics(Component->GetGravity(), Component->GetVelocityClamp(), Component->GetAccelerationClamp()
						, Value, Component->GetDamping(), Component->GetOvershootingBlend()
						, Component->GetOvershootingEdge(), Component->GetMinWater());
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("Damping"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetDamping(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetPhysics(Component->GetGravity(), Component->GetVelocityClamp(), Component->GetAccelerationClamp()
						, Component->GetFriction(), Value, Component->GetOvershootingBlend()
						, Component->GetOvershootingEdge(), Component->GetMinWater());
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("OvershootingBlend"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetOvershootingBlend(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetPhysics(Component->GetGravity(), Component->GetVelocityClamp(), Component->GetAccelerationClamp()
						, Component->GetFriction(), Component->GetDamping(), Value
						, Component->GetOvershootingEdge(), Component->GetMinWater());
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("OvershootingEdge"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetOvershootingEdge(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetPhysics(Component->GetGravity(), Component->GetVelocityClamp(), Component->GetAccelerationClamp()
						, Component->GetFriction(), Component->GetDamping(), Component->GetOvershootingBlend()
						, Value, Component->GetMinWater());
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("MinWater"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetMinWater(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetPhysics(Component->GetGravity(), Component->GetVelocityClamp(), Component->GetAccelerationClamp()
						, Component->GetFriction(), Component->GetDamping(), Component->GetOvershootingBlend()
						, Component->GetOvershootingEdge(), Value);
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("FoamFadeSpeed"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetFoamFadeSpeed(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetFoamTransport(Value, Component->GetFoamShallowDepth(), Component->GetFoamShallowGenerate()
						, Component->GetFoamWaveGenerate(), Component->GetFoamAdvection(), Component->GetFluidTransportMax()
						, Component->GetEvaporationDepth(), Component->GetFluxEnergy());
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("FoamShallowDepth"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetFoamShallowDepth(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetFoamTransport(Component->GetFoamFadeSpeed(), Value, Component->GetFoamShallowGenerate()
						, Component->GetFoamWaveGenerate(), Component->GetFoamAdvection(), Component->GetFluidTransportMax()
						, Component->GetEvaporationDepth(), Component->GetFluxEnergy());
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("FoamShallowGenerate"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetFoamShallowGenerate(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetFoamTransport(Component->GetFoamFadeSpeed(), Component->GetFoamShallowDepth(), Value
						, Component->GetFoamWaveGenerate(), Component->GetFoamAdvection(), Component->GetFluidTransportMax()
						, Component->GetEvaporationDepth(), Component->GetFluxEnergy());
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("FoamWaveGenerate"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetFoamWaveGenerate(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetFoamTransport(Component->GetFoamFadeSpeed(), Component->GetFoamShallowDepth(), Component->GetFoamShallowGenerate()
						, Value, Component->GetFoamAdvection(), Component->GetFluidTransportMax()
						, Component->GetEvaporationDepth(), Component->GetFluxEnergy());
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("FoamAdvection"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetFoamAdvection(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetFoamTransport(Component->GetFoamFadeSpeed(), Component->GetFoamShallowDepth(), Component->GetFoamShallowGenerate()
						, Component->GetFoamWaveGenerate(), Value, Component->GetFluidTransportMax()
						, Component->GetEvaporationDepth(), Component->GetFluxEnergy());
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("FluidTransportMax"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetFluidTransportMax(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetFoamTransport(Component->GetFoamFadeSpeed(), Component->GetFoamShallowDepth(), Component->GetFoamShallowGenerate()
						, Component->GetFoamWaveGenerate(), Component->GetFoamAdvection(), Value
						, Component->GetEvaporationDepth(), Component->GetFluxEnergy());
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("EvaporationDepth"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetEvaporationDepth(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetFoamTransport(Component->GetFoamFadeSpeed(), Component->GetFoamShallowDepth(), Component->GetFoamShallowGenerate()
						, Component->GetFoamWaveGenerate(), Component->GetFoamAdvection(), Component->GetFluidTransportMax()
						, Value, Component->GetFluxEnergy());
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("FluxEnergy"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetFluxEnergy(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetFoamTransport(Component->GetFoamFadeSpeed(), Component->GetFoamShallowDepth(), Component->GetFoamShallowGenerate()
						, Component->GetFoamWaveGenerate(), Component->GetFoamAdvection(), Component->GetFluidTransportMax()
						, Component->GetEvaporationDepth(), Value);
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("WetDryingDelay"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetWetDryingDelay(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetWet(Value, Component->GetWetDryingSpeed(), Component->GetSurfaceSmoothing());
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("WetDryingSpeed"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetWetDryingSpeed(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetWet(Component->GetWetDryingDelay(), Value, Component->GetSurfaceSmoothing());
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("SurfaceSmoothing"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetSurfaceSmoothing(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					Component->SetWet(Component->GetWetDryingDelay(), Component->GetWetDryingSpeed(), Value);
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassBoolPropertyAccessors<PWaterBodyComponent>(ClassHash, PE_TEXT("SDFEnabled"),
				[](const PWaterBodyComponent* Component) -> BOOL32 { return Component->GetSDFEnabled(); },
				[](PWaterBodyComponent* Component, const BOOL32& Value) -> void { Component->SetSDFEnabled(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassBoolPropertyAccessors<PWaterBodyComponent>(ClassHash, PE_TEXT("SDFBeachWaveEnabled"),
				[](const PWaterBodyComponent* Component) -> BOOL32 { return Component->GetSDFBeachWaveEnabled(); },
				[](PWaterBodyComponent* Component, const BOOL32& Value) -> void { Component->SetSDFBeachWaveEnabled(Value); },
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, Vector2Int>(ClassHash, PE_TEXT("SDFResolution"),
				[](const PWaterBodyComponent* Component) -> Vector2Int { return Component->GetSDFResolution(); },
				[](PWaterBodyComponent* Component, const Vector2Int& Value) -> void
				{
					Component->SetSDFSettings(static_cast<UINT32>(EMath::Max(Value.x, 1)), static_cast<UINT32>(EMath::Max(Value.y, 1))
						, Component->GetSDFThreshold(), Component->GetSDFMaxDistance());
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("SDFThreshold"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetSDFThreshold(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					const Vector2Int Resolution = Component->GetSDFResolution();
					Component->SetSDFSettings(static_cast<UINT32>(EMath::Max(Resolution.x, 1)), static_cast<UINT32>(EMath::Max(Resolution.y, 1))
						, Value, Component->GetSDFMaxDistance());
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("SDFMaxDistance"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetSDFMaxDistance(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void
				{
					const Vector2Int Resolution = Component->GetSDFResolution();
					Component->SetSDFSettings(static_cast<UINT32>(EMath::Max(Resolution.x, 1)), static_cast<UINT32>(EMath::Max(Resolution.y, 1))
						, Component->GetSDFThreshold(), Value);
				},
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
		}

	static void RegisterClassTypes()
	{
		RegisterClassType<PWaterBodyComponent, PPrimitiveComponent>();
		RegisterClassProperties();
	}

	PE_REGISTER_CLASS_TYPE(&RegisterClassTypes);

	// One value of a simulation block that only a single pass reads. Those stay in the shared
	// set, which is also what the shader parameter panel edits.
	static void SetSharedSimulationScalar(EShaderParameterSet& InParameters, const CHAR* InFieldName, const FLOAT InValue)
	{
		InParameters.SetScalar(EName(GWaterSimulationParamBlock), EName(InFieldName), InValue);
	}

	PWaterBodyComponent::PWaterBodyComponent()
	{
		POBJ_DEBUGNAME_SET(this, PE_TEXT("WaterBodyComponent"));
		SharedShaderParameters = EMemory::MakeShared<EShaderParameterSet>();
		SetCastShadow(FALSE);
		ApplyDefaultSimulationParameters();
		// The outline and wave fields are read by one pass each, so they live in the shared
		// parameter set instead of the component. Seeding them here keeps the default out of
		// the JSON and gives the panel a value to show before anything is authored.
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("OutlineNoWaterBlend"), 0.7f);
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("OutlineThickness"), 5.f);
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("OutlineFoamThickness"), 1.f);
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("OutlineFluidThickness"), 0.f);
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("OutlineDryingOffset"), 10.f);
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("OutlineDryingRampSpeed"), 60.f);
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("OutlineBorderBlend"), 2.f);
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("OutlineWetnessLimit"), 100.f);
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("OutlineMinWater"), 0.007f);
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("OutlineFallingSpeed"), 0.7f);
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("OutlineMinOutline"), -1300.f);
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("OutlineAverage"), 0.f);

		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("WaveLength"), 500.f);
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("WaveSpeed"), 200.f);
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("WaveAmplitude"), 20.f);
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("WaveSteepness"), 0.5f);
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("WaveDirectionAngle"), 0.f);
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("WaveVelocityScale"), 0.085f);
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("WaveCalming"), 0.015f);
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("WaveBorderXNegative"), 1.f);
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("WaveBorderZNegative"), 1.f);
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("WaveBorderXPositive"), 1.f);
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("WaveBorderZPositive"), 1.f);
		SetSharedSimulationScalar(*SharedShaderParameters.get(), PE_TEXT("WaveMaxSurfaceY"), 250.f);
#if ENGINE_EDITOR_ONLY
		PassInstances.SetNum(static_cast<UINT32>(EWaterSimulationProgramType::WATER_SIMULATION_PROGRAM_COUNT));
		for (UINT32 PassIndex = 0u; PassIndex < PassInstances.Num<UINT32>(); PassIndex++)
		{
			PassInstances[PassIndex] = nullptr;
		}
#endif
	}

	PWaterBodyComponent::~PWaterBodyComponent()
	{
		// Nothing to release here: the proxy belongs to the render scene and is deleted by the
		// remove command, so the component never holds a pointer to it.
	}

	void PWaterBodyComponent::ApplyDefaultSimulationParameters()
	{
		EShaderParameterSet& Parameters = GetSharedShaderParameters();
		SetWaterSimulationScalar(Parameters, PE_TEXT("Gravity"), 981.f);
		SetWaterSimulationScalar(Parameters, PE_TEXT("VelocityClamp"), 1000.f);
		SetWaterSimulationScalar(Parameters, PE_TEXT("AccelerationClamp"), 1000.f);
		SetWaterSimulationScalar(Parameters, PE_TEXT("ScaleY"), 1.f);
		SetWaterSimulationScalar(Parameters, PE_TEXT("Friction"), 0.2f);
		SetWaterSimulationScalar(Parameters, PE_TEXT("Damping"), 0.05f);
		SetWaterSimulationScalar(Parameters, PE_TEXT("OvershootingBlend"), 0.5f);
		SetWaterSimulationScalar(Parameters, PE_TEXT("OvershootingLimit"), 0.1f);
		SetWaterSimulationScalar(Parameters, PE_TEXT("MinWater"), 0.0001f);
		SetWaterSimulationScalar(Parameters, PE_TEXT("FluxEnergy"), 1.f);
		SetWaterSimulationScalar(Parameters, PE_TEXT("FluidTransportMax"), 1.f);
		SetWaterSimulationScalar(Parameters, PE_TEXT("FoamAdvection"), 1.f);
		SetWaterSimulationScalar(Parameters, PE_TEXT("FoamFadeSpeed"), 0.1f);
		SetWaterSimulationScalar(Parameters, PE_TEXT("FoamShallowDepth"), 0.1f);
		SetWaterSimulationScalar(Parameters, PE_TEXT("FoamShallowGenerate"), 0.f);
		SetWaterSimulationScalar(Parameters, PE_TEXT("FoamWaveGenerate"), 0.f);
		SetWaterSimulationScalar(Parameters, PE_TEXT("WaveLength"), 500.f);
		SetWaterSimulationScalar(Parameters, PE_TEXT("WaveSpeed"), 200.f);
		SetWaterSimulationScalar(Parameters, PE_TEXT("WaveAmplitude"), 20.f);
		SetWaterSimulationScalar(Parameters, PE_TEXT("WaveSteepness"), 0.5f);
		SetWaterSimulationScalar(Parameters, PE_TEXT("WaveSurfaceHeight"), 250.f);
	}

	EShaderParameterSet& PWaterBodyComponent::GetSharedShaderParameters()
	{
		return *(SharedShaderParameters.get());
	}

	const EShaderParameterSet& PWaterBodyComponent::GetSharedShaderParameters() const
	{
		return *(SharedShaderParameters.get());
	}

	void PWaterBodyComponent::RequestGroundRefresh()
	{
		GroundRevision++;
		bGroundCaptureRequested = TRUE;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::SetAreaSize(const FLOAT InAreaSizeX, const FLOAT InAreaSizeZ)
	{
		AreaSizeX = EMath::Max(InAreaSizeX, 0.0001f);
		AreaSizeZ = EMath::Max(InAreaSizeZ, 0.0001f);
		RequestGroundRefresh();
	}

	void PWaterBodyComponent::SetTexelWorldSize(const FLOAT InTexelWorldSizeX, const FLOAT InTexelWorldSizeZ)
	{
		const FLOAT TexelWorldSizeX = EMath::Max(InTexelWorldSizeX, 0.0001f);
		const FLOAT TexelWorldSizeZ = EMath::Max(InTexelWorldSizeZ, 0.0001f);
		AreaSizeX = TexelWorldSizeX * static_cast<FLOAT>(EMath::Max(1u, ResolutionX));
		AreaSizeZ = TexelWorldSizeZ * static_cast<FLOAT>(EMath::Max(1u, ResolutionZ));
		RequestGroundRefresh();
	}

	void PWaterBodyComponent::SetResolution(const UINT32 InResolutionX, const UINT32 InResolutionZ)
	{
		ResolutionX = EMath::Max(InResolutionX, 1u);
		ResolutionZ = EMath::Max(InResolutionZ, 1u);
		RequestGroundRefresh();
	}

	void PWaterBodyComponent::SetSurfaceTessellation(const UINT32 InTessellation)
	{
		SurfaceTessellation = EMath::Max(InTessellation, 1u);
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::SetInitialSurfaceOffset(const FLOAT InOffset)
	{
		// The surface sits at or below the reference plane: a positive offset would put water
		// above the body's own domain.
		InitialSurfaceOffset = EMath::Clamp(InOffset, -GroundDepthMax, 0.f);
		bResetRequested = TRUE;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::ResetInitialSurfaceToDomainBottom()
	{
		SetInitialSurfaceOffset(-GroundDepthMax);
	}

	void PWaterBodyComponent::SetReferenceYOffset(const FLOAT InOffset)
	{
		ReferenceYOffset = InOffset;
		// The wetline storage offset follows the reference plane, so the height texture has to
		// be rewritten from the new plane instead of shifted under the old one.
		bResetRequested = TRUE;
		RequestGroundRefresh();
	}

	void PWaterBodyComponent::SetHeightWetHighPrecision(const BOOL32 InIsHighPrecision)
	{
		if (bHeightWetHighPrecision == InIsHighPrecision)
		{
			return;
		}
		bHeightWetHighPrecision = InIsHighPrecision;
		bResetRequested = TRUE;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::SetPhysics(const FLOAT InGravity, const FLOAT InVelocityClamp
		, const FLOAT InAccelerationClamp, const FLOAT InFriction, const FLOAT InDamping
		, const FLOAT InOvershootingBlend, const FLOAT InOvershootingEdge, const FLOAT InMinWater)
	{
		Gravity				= EMath::Max(InGravity, 0.f);
		VelocityClamp		= EMath::Max(InVelocityClamp, 0.f);
		AccelerationClamp	= EMath::Max(InAccelerationClamp, 0.f);
		Friction			= EMath::Clamp(InFriction, 0.f, 1.f);
		Damping				= EMath::Clamp(InDamping, 0.f, 1.f);
		OvershootingBlend	= EMath::Clamp(InOvershootingBlend, 0.f, 1.f);
		OvershootingEdge	= EMath::Max(InOvershootingEdge, 0.f);
		MinWater			= EMath::Max(InMinWater, 0.f);
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::SetFoamTransport(const FLOAT InFoamFadeSpeed, const FLOAT InFoamShallowDepth
		, const FLOAT InFoamShallowGenerate, const FLOAT InFoamWaveGenerate, const FLOAT InFoamAdvection
		, const FLOAT InFluidTransportMax, const FLOAT InEvaporationDepth, const FLOAT InFluxEnergy)
	{
		FoamFadeSpeed		= EMath::Max(InFoamFadeSpeed, 0.f);
		FoamShallowDepth	= EMath::Max(InFoamShallowDepth, 0.f);
		FoamShallowGenerate	= EMath::Clamp(InFoamShallowGenerate, 0.f, 1.f);
		FoamWaveGenerate	= EMath::Clamp(InFoamWaveGenerate, 0.f, 1.f);
		FoamAdvection		= EMath::Clamp(InFoamAdvection, 0.f, 1.f);
		FluidTransportMax	= EMath::Max(InFluidTransportMax, 0.f);
		EvaporationDepth	= EMath::Max(InEvaporationDepth, 0.f);
		FluxEnergy			= EMath::Max(InFluxEnergy, 0.f);
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::SetWet(const FLOAT InDryingDelay, const FLOAT InDryingSpeed, const FLOAT InSurfaceSmoothing)
	{
		WetDryingDelay	= EMath::Max(InDryingDelay, 0.001f);
		WetDryingSpeed	= EMath::Max(InDryingSpeed, 0.f);
		SurfaceSmoothing = EMath::Clamp(InSurfaceSmoothing, 0.f, 1.f);
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::SetSDFEnabled(const BOOL32 InIsEnabled)
	{
		if (bSDFEnabled == InIsEnabled)
		{
			return;
		}
		bSDFEnabled = InIsEnabled;
		bSDFRefreshRequested = TRUE;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::SetSDFBeachWaveEnabled(const BOOL32 InIsEnabled)
	{
		if (bSDFBeachWaveEnabled == InIsEnabled)
		{
			return;
		}
		bSDFBeachWaveEnabled = InIsEnabled;
		bSDFRefreshRequested = TRUE;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::SetSDFSettings(const UINT32 InResolutionX, const UINT32 InResolutionZ
		, const FLOAT InThreshold, const FLOAT InMaxDistance)
	{
		const UINT32 NewResolutionX = EMath::Clamp(InResolutionX, 64u, 1024u);
		const UINT32 NewResolutionZ = EMath::Clamp(InResolutionZ, 64u, 1024u);
		const FLOAT NewThreshold = EMath::Clamp(InThreshold, 0.f, 100.f);
		const FLOAT NewMaxDistance = EMath::Clamp(InMaxDistance, 1.f, 4096.f);
		if ((NewResolutionX == SDFResolutionX) && (NewResolutionZ == SDFResolutionZ)
			&& (NewThreshold == SDFThreshold) && (NewMaxDistance == SDFMaxDistance))
		{
			return;
		}
		SDFResolutionX = NewResolutionX;
		SDFResolutionZ = NewResolutionZ;
		SDFThreshold = NewThreshold;
		SDFMaxDistance = NewMaxDistance;
		bSDFRefreshRequested = TRUE;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::RefreshSDF()
	{
		bSDFRefreshRequested = TRUE;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::SetEnabled(const BOOL32 InIsEnabled)
	{
		bEnable = InIsEnabled;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::SetGroundFlat()
	{
		SetGroundType(EWaterGroundType::WATER_GROUND_FLAT);
	}

	void PWaterBodyComponent::SetGroundCaptured(const FLOAT InCaptureHeight, const FLOAT InDepthMax)
	{
		const FLOAT OldDepthMax = GroundDepthMax;
		const FLOAT NewDepthMax = EMath::Max(InDepthMax, 1.f);
		if (OldDepthMax != NewDepthMax)
		{
			// The wetline storage offset is derived from this bound, so the stored heights of
			// the old domain cannot be reused. An offset at the old domain bottom is the
			// default and follows the new bottom; an authored one is only clamped into range.
			if (InitialSurfaceOffset <= (-OldDepthMax + 1e-3f))
			{
				InitialSurfaceOffset = -NewDepthMax;
			}
			else
			{
				InitialSurfaceOffset = EMath::Clamp(InitialSurfaceOffset, -NewDepthMax, 0.f);
			}
			bResetRequested = TRUE;
		}
		GroundType = EWaterGroundType::WATER_GROUND_CAPTURED;
		GroundCaptureHeight = EMath::Max(InCaptureHeight, 1.f);
		GroundDepthMax = NewDepthMax;
		RequestGroundRefresh();
	}

	void PWaterBodyComponent::SetGroundHeightMap(const TArray<FLOAT>& InRelativeDepths)
	{
		SetGroundRelativeDepths(InRelativeDepths);
		GroundType = EWaterGroundType::WATER_GROUND_HEIGHT_MAP;
		RequestGroundRefresh();
	}

	void PWaterBodyComponent::SetGroundType(const EWaterGroundType InGroundType)
	{
		GroundType = InGroundType;
		RequestGroundRefresh();
	}

	void PWaterBodyComponent::SetGroundCaptureHeight(const FLOAT InHeight)
	{
		GroundCaptureHeight = EMath::Max(InHeight, 1.f);
		RequestGroundRefresh();
	}

	void PWaterBodyComponent::SetGroundDepthMax(const FLOAT InDepthMax)
	{
		GroundDepthMax = EMath::Max(InDepthMax, 1.f);
		RequestGroundRefresh();
	}

	void PWaterBodyComponent::SetGroundRelativeDepths(const TArray<FLOAT>& InRelativeDepths)
	{
		TSharedPtr<TArray<FLOAT>> NewGround = EMemory::MakeShared<TArray<FLOAT>>();
		if (NewGround)
		{
			*(NewGround.get()) = InRelativeDepths;
		}
		GroundRelativeDepths = NewGround;
		RequestGroundRefresh();
	}

	TArray<FLOAT> PWaterBodyComponent::GetGroundRelativeDepths() const
	{
		return GroundRelativeDepths ? *(GroundRelativeDepths.get()) : TArray<FLOAT>();
	}

	void PWaterBodyComponent::RefreshGroundCapture()
	{
		RequestGroundRefresh();
	}

	void PWaterBodyComponent::SetTimeStep(const FLOAT InFixedTimeStep, const UINT32 InMaxSubsteps, const FLOAT InTimeScale)
	{
		FixedTimeStep = EMath::Max(InFixedTimeStep, 0.001f);
		MaxSubsteps = EMath::Max(InMaxSubsteps, 1u);
		TimeScale = EMath::Max(InTimeScale, 0.f);
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::SetWaveEnabled(const BOOL32 InIsEnabled)
	{
		bEnableWave = InIsEnabled;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::ResetSimulation()
	{
		bResetRequested = TRUE;
		RequestGroundRefresh();
	}

	void PWaterBodyComponent::SetMaterialInstance(const EShaderInstance* InInstance)
	{
		WaterMaterialInstance = InInstance;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_ASSETS | PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::SetSurfaceMaterial(const EString& InMaterialFolder)
	{
		if (SurfaceMaterial == InMaterialFolder)
		{
			return;
		}
		SurfaceMaterial = InMaterialFolder;
		WaterMaterialInstance = nullptr;
		SurfaceMaterialRequestGeneration++;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_ASSETS | PRIMITIVE_UPDATE_VALUES);
		RequestSurfaceMaterial();
	}

	void PWaterBodyComponent::RequestSurfaceMaterial()
	{
		if (SurfaceMaterial.Length() == 0u)
		{
			return;
		}
		const UINT32 RequestGeneration = ++SurfaceMaterialRequestGeneration;
		TFunction<BOOL32()> Step = [this, RequestGeneration]() -> BOOL32
		{
			if (RequestGeneration != SurfaceMaterialRequestGeneration)
			{
				return TRUE;
			}
			return TryResolveSurfaceMaterial();
		};
		if (Step() == FALSE)
		{
			AddDeferredApply(static_cast<TFunction<BOOL32()>&&>(Step));
		}
	}

	BOOL32 PWaterBodyComponent::TryResolveSurfaceMaterial()
	{
		if (WaterMaterialInstance)
		{
			return TRUE;
		}
		if (SurfaceMaterial.Length() == 0u)
		{
			return TRUE;
		}
		REngineShaderInstanceCache* InstanceCache = REngineShaderInstanceCache::GetManagerSingleton();
		if (!InstanceCache)
		{
			return FALSE;
		}

		EShaderAssemblyRequest Request;
		Request.ShaderName		= EName(MakeShaderNameFromMaterialFolder(SurfaceMaterial));
		Request.MaterialName	= SurfaceMaterial;
		Request.ProgramName		= EName(GWaterProgramName);
		Request.VertexFactory	= EShaderVertexFactoryType::ENGINE_MESH;
		Request.Profile.StreamProfile = SHADER_VERTEX_ATTRIBUTE_POSITION
			| SHADER_VERTEX_ATTRIBUTE_NORMAL
			| SHADER_VERTEX_ATTRIBUTE_TANGENT
			| SHADER_VERTEX_ATTRIBUTE_UV0;
		const EShaderInstance* Instance = InstanceCache->RequireMaterialInstance(Request);
		if (!Instance)
		{
			return FALSE;
		}
		if (BindWaterMaterialTextures(Instance) == FALSE)
		{
			return FALSE;
		}
		SetMaterialInstance(Instance);
		return TRUE;
	}

	void PWaterBodyComponent::BeginAddedToScene(PWorld* InWorld)
	{
		PSceneComponent::BeginAddedToScene(InWorld);

		// A level-loaded body is not marked tickable by JSON, but its deferred material
		// resolution runs from the render tick. The body owns simulation state, so it is
		// always tickable regardless of how it was spawned.
		SetIsTickable(TRUE);
		RequestSurfaceMaterial();
	}

	void PWaterBodyComponent::SetWaterHeightScale(const FLOAT InScale)
	{
		WaterHeightScale = EMath::Max(InScale, 0.f);
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::SetWaterMaxHeight(const FLOAT InMaxHeight)
	{
		WaterMaxHeight = EMath::Max(InMaxHeight, 0.f);
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	const EName& PWaterBodyComponent::GetRenderProxyTypeName() const
	{
		static const EName ProxyTypeName(PE_TEXT("WaterBodyPrimitive"));
		return ProxyTypeName;
	}

	void PWaterBodyComponent::CollectRenderAssets(FPrimitiveRenderAssetReport& InOutReport) const
	{
		PPrimitiveComponent::CollectRenderAssets(InOutReport);
		if (!WaterMaterialInstance)
		{
			return;
		}
		// The primary pass keeps the material discoverable for the view list and the pass data;
		// the water surface pass is the only one the category mask lets run.
		const FRenderPassDesc& BasePass = FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_BASE);
		if (BasePass.PassName != nullptr)
		{
			InOutReport.SetMaterialInstance(0u, EName(BasePass.PassName), WaterMaterialInstance);
		}
		const FRenderPassDesc& WaterPass = FRenderPassRegistry::GetDesc(ERenderPassType::RENDER_PASS_TYPE_WATER_SURFACE);
		if (WaterPass.PassName != nullptr)
		{
			InOutReport.SetMaterialInstance(0u, EName(WaterPass.PassName), WaterMaterialInstance);
		}
	}

	BOOL32 PWaterBodyComponent::BuildRenderSnapshot(FPrimitiveRenderSnapshot& OutSnapshot) const
	{
		if (!PPrimitiveComponent::BuildRenderSnapshot(OutSnapshot))
		{
			return FALSE;
		}

		const Vector3 WorldLocation = GetComponentWorldLocation();
		FWaterBodyDescription& Description = OutSnapshot.WaterBody;
		Description.ResolutionX			= ResolutionX;
		Description.ResolutionZ			= ResolutionZ;
		Description.AreaLocationX		= WorldLocation.x - (AreaSizeX * 0.5f);
		Description.AreaLocationZ		= WorldLocation.z - (AreaSizeZ * 0.5f);
		Description.AreaSizeX			= AreaSizeX;
		Description.AreaSizeZ			= AreaSizeZ;
		Description.ReferenceY			= WorldLocation.y + ReferenceYOffset;
		Description.InitialSurfaceOffset = InitialSurfaceOffset;
		Description.GroundType			= GroundType;
		Description.GroundRelativeDepths = GroundRelativeDepths;
		Description.GroundRevision		= GroundRevision;
		Description.GroundCaptureHeight	= GroundCaptureHeight;
		Description.GroundDepthMax		= GroundDepthMax;
		Description.bGroundCaptureRequested = bGroundCaptureRequested;
		Description.SurfaceTessellation	= SurfaceTessellation;
		Description.bHeightWetHighPrecision = bHeightWetHighPrecision;
		Description.bEnable				= bEnable;
		Description.bEnableWave			= bEnableWave;
		Description.bResetSimulation	= bResetRequested;
		Description.FixedTimeStep		= FixedTimeStep;
		Description.MaxSubsteps			= MaxSubsteps;
		Description.TimeScale			= TimeScale;
		Description.WaterHeightScale	= WaterHeightScale;
		Description.WaterMaxHeight		= WaterMaxHeight;
		Description.Gravity				= Gravity;
		Description.VelocityClamp		= VelocityClamp;
		Description.AccelerationClamp	= AccelerationClamp;
		Description.Friction			= Friction;
		Description.Damping				= Damping;
		Description.OvershootingBlend	= OvershootingBlend;
		Description.OvershootingEdge	= OvershootingEdge;
		Description.MinWater			= MinWater;
		Description.FoamFadeSpeed		= FoamFadeSpeed;
		Description.FoamShallowDepth	= FoamShallowDepth;
		Description.FoamShallowGenerate	= FoamShallowGenerate;
		Description.FoamWaveGenerate	= FoamWaveGenerate;
		Description.FoamAdvection		= FoamAdvection;
		Description.FluidTransportMax	= FluidTransportMax;
		Description.EvaporationDepth	= EvaporationDepth;
		Description.FluxEnergy			= FluxEnergy;
		Description.WetDryingDelay		= WetDryingDelay;
		Description.WetDryingSpeed		= WetDryingSpeed;
		Description.SurfaceSmoothing	= SurfaceSmoothing;
		Description.bSDFEnabled			= bSDFEnabled;
		Description.bSDFBeachWaveEnabled = bSDFBeachWaveEnabled;
		Description.SDFResolutionX		= SDFResolutionX;
		Description.SDFResolutionZ		= SDFResolutionZ;
		Description.SDFThreshold		= SDFThreshold;
		Description.SDFMaxDistance		= SDFMaxDistance;
		Description.bSDFRefreshRequested = bSDFRefreshRequested;
		Description.SharedShaderParameters = SharedShaderParameters;
		OutSnapshot.bHasWaterBody		= TRUE;

		// The one shot requests belong to this snapshot; a later update must not replay them.
		bGroundCaptureRequested = FALSE;
		bResetRequested = FALSE;
		bSDFRefreshRequested = FALSE;
		return TRUE;
	}

	void PWaterBodyComponent::CreateRenderState()
	{
		PPrimitiveComponent::CreateRenderState();
		if (ShouldRender())
		{
			PWorld* World = GetWorld();
			if (World && World->GetRenderScene())
			{
				World->GetRenderScene()->AddPrimitive(this);
			}
		}
	}

	void PWaterBodyComponent::DestroyRenderState()
	{
		PWorld* World = GetWorld();
		if (World && World->GetRenderScene())
		{
			World->GetRenderScene()->RemovePrimitive(this);
		}
		PPrimitiveComponent::DestroyRenderState();
	}

	void PWaterBodyComponent::SendUpdateRenderState()
	{
		if (ShouldRender() && IsRenderStateDirty())
		{
			PWorld* World = GetWorld();
			if (World && World->GetRenderScene())
			{
				World->GetRenderScene()->UpdatePrimitive(this);
			}
		}
		PPrimitiveComponent::SendUpdateRenderState();
	}

#if ENGINE_EDITOR_ONLY
	void PWaterBodyComponent::TickRenderImpl()
	{
		RefreshShaderInstances();
		PPrimitiveComponent::TickRenderImpl();
	}

	void PWaterBodyComponent::GenerateComponentDetail()
	{
		PPrimitiveComponent::GenerateComponentDetail();

		if (!ImGui::TreeNodeEx("Water"))
		{
			return;
		}

		if (ImGui::TreeNodeEx("Simulation"))
		{
			bool bBodySimulation = (bEnable != FALSE);
			if (ImGui::Checkbox("Simulate body", &bBodySimulation))
			{
				SetEnabled((bBodySimulation ? TRUE : FALSE));
			}
			ImGui::TextDisabled("Paused keeps the last valid image");

			bool bWaveEnabled = (bEnableWave != FALSE);
			if (ImGui::Checkbox("Wave enabled", &bWaveEnabled))
			{
				SetWaveEnabled((bWaveEnabled ? TRUE : FALSE));
			}

			FLOAT TempTimeStep = FixedTimeStep;
			INT32 TempMaxSubsteps = static_cast<INT32>(MaxSubsteps);
			FLOAT TempTimeScale = TimeScale;
			const BOOL32 bTimeStepEdited = (ImGui::DragFloat("Fixed time step", &TempTimeStep, 0.0005f, 0.001f, 0.1f, "%.4f s") != FALSE) ? TRUE : FALSE;
			const BOOL32 bSubstepsEdited = (ImGui::DragInt("Max substeps", &TempMaxSubsteps, 0.1f, 1, 8) != FALSE) ? TRUE : FALSE;
			const BOOL32 bTimeScaleEdited = (ImGui::DragFloat("Time scale", &TempTimeScale, 0.01f, 0.f, 8.f, "%.2f") != FALSE) ? TRUE : FALSE;
			if ((bTimeStepEdited != FALSE) || (bSubstepsEdited != FALSE) || (bTimeScaleEdited != FALSE))
			{
				SetTimeStep(TempTimeStep, static_cast<UINT32>(EMath::Max(TempMaxSubsteps, 0)), TempTimeScale);
			}

			FLOAT TempInitialOffset = InitialSurfaceOffset;
			if (ImGui::DragFloat("Initial surface offset", &TempInitialOffset, 0.5f, -GroundDepthMax, 0.f, "%.1f cm"))
			{
				SetInitialSurfaceOffset(TempInitialOffset);
			}
			if (ImGui::Button("Reset to domain bottom"))
			{
				ResetInitialSurfaceToDomainBottom();
			}

			FLOAT TempReferenceOffset = ReferenceYOffset;
			if (ImGui::DragFloat("Reference Y offset", &TempReferenceOffset, 0.5f, -500.f, 500.f, "%.1f cm"))
			{
				SetReferenceYOffset(TempReferenceOffset);
			}
			ImGui::TreePop();
		}

		if (ImGui::TreeNodeEx("Domain"))
		{
			FLOAT TempAreaSize[2] = { AreaSizeX, AreaSizeZ };
			if (ImGui::DragFloat2("Area size XZ", TempAreaSize, 1.f, 0.1f, 100000.f, "%.1f cm"))
			{
				SetAreaSize(TempAreaSize[0], TempAreaSize[1]);
			}

			INT32 TempResolution[2] = { static_cast<INT32>(ResolutionX), static_cast<INT32>(ResolutionZ) };
			if (ImGui::DragInt2("Resolution XZ", TempResolution, 1.f, 4, 4096))
			{
				SetResolution(static_cast<UINT32>(EMath::Max(TempResolution[0], 0)), static_cast<UINT32>(EMath::Max(TempResolution[1], 0)));
			}

			INT32 TempTessellation = static_cast<INT32>(SurfaceTessellation);
			if (ImGui::DragInt("Surface tessellation", &TempTessellation, 1.f, 1, 1024))
			{
				SetSurfaceTessellation(static_cast<UINT32>(EMath::Max(TempTessellation, 0)));
			}

			FLOAT TempHeightScale = WaterHeightScale;
			if (ImGui::DragFloat("Water height scale", &TempHeightScale, 0.01f, 0.f, 4.f, "%.2f"))
			{
				SetWaterHeightScale(TempHeightScale);
			}

			FLOAT TempMaxHeight = WaterMaxHeight;
			if (ImGui::DragFloat("Water max height", &TempMaxHeight, 1.f, 0.f, 10000.f, "%.1f cm"))
			{
				SetWaterMaxHeight(TempMaxHeight);
			}

			bool bHighPrecision = (bHeightWetHighPrecision != FALSE);
			if (ImGui::Checkbox("32 bit height/wetline", &bHighPrecision))
			{
				SetHeightWetHighPrecision((bHighPrecision ? TRUE : FALSE));
			}

			const FLOAT CellSizeX = AreaSizeX / static_cast<FLOAT>(EMath::Max(ResolutionX, 1u));
			const FLOAT CellSizeZ = AreaSizeZ / static_cast<FLOAT>(EMath::Max(ResolutionZ, 1u));
			const FLOAT ScaleY = EMath::Min(CellSizeX, CellSizeZ);
			ImGui::TextDisabled("Cell size: %.3f x %.3f cm", CellSizeX, CellSizeZ);
			ImGui::TextDisabled("Scale Y: %.3f cm", ScaleY);
			ImGui::TextDisabled("Overshoot limit: %.3f cm", OvershootingEdge * ScaleY);
			if (EMath::Abs(CellSizeX - CellSizeZ) > 1e-3f)
			{
				ImGui::TextDisabled("Cells are not square; the body adjusts Z resolution.");
			}
			ImGui::TreePop();
		}

		if (ImGui::TreeNodeEx("Ground"))
		{
			INT32 GroundTypeIndex = static_cast<INT32>(GroundType);
			if (ImGui::Combo("Ground type", &GroundTypeIndex, "Flat\0Captured\0Height map\0"))
			{
				if (GroundTypeIndex == static_cast<INT32>(EWaterGroundType::WATER_GROUND_FLAT))
				{
					SetGroundFlat();
				}
				else if (GroundTypeIndex == static_cast<INT32>(EWaterGroundType::WATER_GROUND_CAPTURED))
				{
					SetGroundCaptured(GroundCaptureHeight, GroundDepthMax);
				}
				else if (GroundRelativeDepths)
				{
					SetGroundHeightMap(*(GroundRelativeDepths.get()));
				}
			}

			if (GroundType == EWaterGroundType::WATER_GROUND_CAPTURED)
			{
				FLOAT TempCaptureHeight = GroundCaptureHeight;
				if (ImGui::DragFloat("Capture height", &TempCaptureHeight, 1.f, 1.f, 5000.f, "%.1f cm"))
				{
					SetGroundCaptured(TempCaptureHeight, GroundDepthMax);
				}
				FLOAT TempDepthMax = GroundDepthMax;
				if (ImGui::DragFloat("Depth max", &TempDepthMax, 1.f, 1.f, 10000.f, "%.1f cm"))
				{
					SetGroundCaptured(GroundCaptureHeight, TempDepthMax);
				}
			}
			if (ImGui::Button("Refresh ground"))
			{
				RefreshGroundCapture();
			}
			ImGui::TextDisabled("Ground revision: %u", GroundRevision);
			ImGui::TextDisabled("Wetline offset: %.1f cm", GetComponentWorldLocation().y + ReferenceYOffset - GroundDepthMax);
			ImGui::TreePop();
		}

		if (ImGui::TreeNodeEx("Physics"))
		{
			FLOAT TempGravity = Gravity;
			FLOAT TempVelocityClamp = VelocityClamp;
			FLOAT TempAccelerationClamp = AccelerationClamp;
			FLOAT TempFriction = Friction;
			FLOAT TempDamping = Damping;
			FLOAT TempBlend = OvershootingBlend;
			FLOAT TempEdge = OvershootingEdge;
			FLOAT TempMinWater = MinWater;
			BOOL32 bEdited = FALSE;
			bEdited = ((ImGui::DragFloat("Gravity", &TempGravity, 1.f, 0.f, 2000.f, "%.1f cm/s2") != FALSE) ? TRUE : bEdited);
			bEdited = ((ImGui::DragFloat("Velocity clamp", &TempVelocityClamp, 1.f, 0.f, 2000.f, "%.1f cm/s") != FALSE) ? TRUE : bEdited);
			bEdited = ((ImGui::DragFloat("Acceleration clamp", &TempAccelerationClamp, 1.f, 0.f, 2000.f, "%.1f cm/s2") != FALSE) ? TRUE : bEdited);
			bEdited = ((ImGui::DragFloat("Friction", &TempFriction, 0.0001f, 0.f, 1.f, "%.4f") != FALSE) ? TRUE : bEdited);
			bEdited = ((ImGui::DragFloat("Damping", &TempDamping, 0.001f, 0.f, 1.f, "%.4f") != FALSE) ? TRUE : bEdited);
			bEdited = ((ImGui::SliderFloat("Overshooting blend", &TempBlend, 0.f, 1.f) != FALSE) ? TRUE : bEdited);
			bEdited = ((ImGui::DragFloat("Overshooting edge", &TempEdge, 0.01f, 0.f, 8.f, "%.3f") != FALSE) ? TRUE : bEdited);
			bEdited = ((ImGui::DragFloat("Min water", &TempMinWater, 0.000001f, 0.f, 0.01f, "%.6f cm") != FALSE) ? TRUE : bEdited);
			if (bEdited != FALSE)
			{
				SetPhysics(TempGravity, TempVelocityClamp, TempAccelerationClamp, TempFriction
					, TempDamping, TempBlend, TempEdge, TempMinWater);
			}
			ImGui::TreePop();
		}

		if (ImGui::TreeNodeEx("Foam / Transport"))
		{
			FLOAT TempFadeSpeed = FoamFadeSpeed;
			FLOAT TempShallowDepth = FoamShallowDepth;
			FLOAT TempShallowGenerate = FoamShallowGenerate;
			FLOAT TempWaveGenerate = FoamWaveGenerate;
			FLOAT TempAdvection = FoamAdvection;
			FLOAT TempTransportMax = FluidTransportMax;
			FLOAT TempEvaporation = EvaporationDepth;
			FLOAT TempFluxEnergy = FluxEnergy;
			BOOL32 bEdited = FALSE;
			bEdited = ((ImGui::DragFloat("Foam fade speed", &TempFadeSpeed, 0.0001f, 0.f, 0.1f, "%.4f") != FALSE) ? TRUE : bEdited);
			bEdited = ((ImGui::DragFloat("Foam shallow depth", &TempShallowDepth, 1.f, 0.f, 500.f, "%.1f cm") != FALSE) ? TRUE : bEdited);
			bEdited = ((ImGui::SliderFloat("Foam shallow generate", &TempShallowGenerate, 0.f, 1.f) != FALSE) ? TRUE : bEdited);
			bEdited = ((ImGui::SliderFloat("Foam wave generate", &TempWaveGenerate, 0.f, 1.f) != FALSE) ? TRUE : bEdited);
			bEdited = ((ImGui::SliderFloat("Foam advection", &TempAdvection, 0.f, 1.f) != FALSE) ? TRUE : bEdited);
			bEdited = ((ImGui::DragFloat("Fluid transport max", &TempTransportMax, 1.f, 0.f, 500.f, "%.1f cm") != FALSE) ? TRUE : bEdited);
			bEdited = ((ImGui::DragFloat("Evaporation depth", &TempEvaporation, 0.0001f, 0.f, 1.f, "%.4f cm") != FALSE) ? TRUE : bEdited);
			bEdited = ((ImGui::DragFloat("Flux energy", &TempFluxEnergy, 0.01f, 0.f, 2.f, "%.2f") != FALSE) ? TRUE : bEdited);
			if (bEdited != FALSE)
			{
				SetFoamTransport(TempFadeSpeed, TempShallowDepth, TempShallowGenerate, TempWaveGenerate
					, TempAdvection, TempTransportMax, TempEvaporation, TempFluxEnergy);
			}
			ImGui::TreePop();
		}

		if (ImGui::TreeNodeEx("Wet"))
		{
			FLOAT TempDelay = WetDryingDelay;
			FLOAT TempSpeed = WetDryingSpeed;
			FLOAT TempSmoothing = SurfaceSmoothing;
			BOOL32 bEdited = FALSE;
			bEdited = ((ImGui::DragFloat("Drying delay", &TempDelay, 0.01f, 0.001f, 10.f, "%.3f s") != FALSE) ? TRUE : bEdited);
			bEdited = ((ImGui::DragFloat("Drying speed", &TempSpeed, 0.01f, 0.f, 10.f, "%.3f cm") != FALSE) ? TRUE : bEdited);
			bEdited = ((ImGui::SliderFloat("Surface smoothing", &TempSmoothing, 0.f, 1.f) != FALSE) ? TRUE : bEdited);
			if (bEdited != FALSE)
			{
				SetWet(TempDelay, TempSpeed, TempSmoothing);
			}
			ImGui::TextDisabled("Drying rate: %.3f cm/s", TempSpeed / EMath::Max(TempDelay, 0.001f));
			ImGui::TreePop();
		}

		if (ImGui::TreeNodeEx("SDF"))
		{
			bool bSDFOn = (bSDFEnabled != FALSE);
			if (ImGui::Checkbox("SDF enabled", &bSDFOn))
			{
				SetSDFEnabled((bSDFOn ? TRUE : FALSE));
			}
			bool bBeachWave = (bSDFBeachWaveEnabled != FALSE);
			if (ImGui::Checkbox("Beach wave enabled", &bBeachWave))
			{
				SetSDFBeachWaveEnabled((bBeachWave ? TRUE : FALSE));
			}
			INT32 TempSDFResolution[2] = { static_cast<INT32>(SDFResolutionX), static_cast<INT32>(SDFResolutionZ) };
			FLOAT TempThreshold = SDFThreshold;
			FLOAT TempMaxDistance = SDFMaxDistance;
			BOOL32 bEdited = FALSE;
			bEdited = ((ImGui::DragInt2("SDF resolution XZ", TempSDFResolution, 1.f, 64, 1024) != FALSE) ? TRUE : bEdited);
			bEdited = ((ImGui::DragFloat("SDF threshold", &TempThreshold, 0.01f, 0.f, 100.f, "%.3f cm") != FALSE) ? TRUE : bEdited);
			bEdited = ((ImGui::DragFloat("SDF max distance", &TempMaxDistance, 1.f, 1.f, 4096.f, "%.1f cm") != FALSE) ? TRUE : bEdited);
			if (bEdited != FALSE)
			{
				SetSDFSettings(static_cast<UINT32>(EMath::Max(TempSDFResolution[0], 0))
					, static_cast<UINT32>(EMath::Max(TempSDFResolution[1], 0)), TempThreshold, TempMaxDistance);
			}
			if (ImGui::Button("Refresh SDF"))
			{
				RefreshSDF();
			}
			ImGui::TextDisabled("Rebuilt when the ground, domain or reference plane changes.");
			ImGui::TreePop();
		}

		ImGui::TreePop();
	}

	void PWaterBodyComponent::RefreshShaderInstances()
	{
		REngineShaderInstanceCache* InstanceCache = REngineShaderInstanceCache::GetManagerSingleton();
		if (!InstanceCache)
		{
			return;
		}
		BOOL32 bChanged = FALSE;
		for (UINT32 PassIndex = 0u; PassIndex < PassInstances.Num<UINT32>(); PassIndex++)
		{
			if (PassInstances[PassIndex])
			{
				continue;
			}
			EShaderAssemblyRequest Request;
			Request.ShaderName	= EName(GWaterSimulationProgramNames[PassIndex].ShaderName);
			Request.ProgramName	= EName(GWaterSimulationProgramNames[PassIndex].ProgramName);
			Request.StageMask	= ENGINE_SHADER_STAGE_MASK_COMPUTE;
			const EShaderInstance* Instance = InstanceCache->RequireInstance(Request);
			if (Instance)
			{
				PassInstances[PassIndex] = Instance;
				bChanged = TRUE;
			}
		}
		if (bChanged != FALSE)
		{
			MarkRenderChannelsDirty(PRIMITIVE_UPDATE_ASSETS);
		}
	}

	void PWaterBodyComponent::CollectEditorShaderParameters(TArray<FEditorShaderParameterSource>& OutSources) const
	{
		PPrimitiveComponent::CollectEditorShaderParameters(OutSources);
		if (!SharedShaderParameters)
		{
			return;
		}
		FEditorShaderParameterSource Source;
		Source.DisplayName = EString(PE_TEXT("Water Simulation"));
		Source.Parameters = SharedShaderParameters.get();
		for (UINT32 PassIndex = 0u; PassIndex < PassInstances.Num<UINT32>(); PassIndex++)
		{
			const EShaderInstance* Instance = PassInstances[PassIndex];
			if (!Instance)
			{
				continue;
			}
			const EShaderAsset* Asset = Instance->GetAsset();
			if (!Asset)
			{
				continue;
			}
			const EShaderProgram* Program = Asset->FindProgram(Instance->GetVariantName());
			if ((Program) && (Source.Programs.Contains(Program) == FALSE))
			{
				Source.Programs.Add(Program);
			}
		}
		if (WaterMaterialInstance)
		{
			const EShaderAsset* Asset = WaterMaterialInstance->GetAsset();
			if (Asset)
			{
				const EShaderProgram* Program = Asset->FindProgram(WaterMaterialInstance->GetVariantName());
				if ((Program) && (Source.Programs.Contains(Program) == FALSE))
				{
					Source.Programs.Add(Program);
				}
			}
		}
		if (Source.Programs.Num<UINT32>() > 0u)
		{
			OutSources.Add(Source);
		}
	}
#endif

}	// namespace PigeonEngine
