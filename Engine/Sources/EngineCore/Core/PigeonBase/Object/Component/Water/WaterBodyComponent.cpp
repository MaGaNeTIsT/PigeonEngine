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
			InParameters.SetScalar(EName(WATER_SIMULATION_PARAM_BLOCK), EName(InFieldName), InValue);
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

		struct FWaterShaderParameterRecord
		{
			EString Block;
			EString Field;
			TArray<FLOAT> Values;
		};

		static void SerializeWaterShaderParameters(EArchive& InArchive, const CHAR* InName
			, TArray<FWaterShaderParameterRecord>& InOutValues)
		{
			UINT32 ValueNum = InOutValues.Num<UINT32>();
			InArchive.BeginArray(InName, ValueNum);
			if (!InArchive.IsSaving())
			{
				InOutValues.Empty();
			}
			for (UINT32 ValueIndex = 0u; ValueIndex < ValueNum; ValueIndex++)
			{
				const EString ValueKey = EString::FromInt(ValueIndex);
				FWaterShaderParameterRecord Record = InArchive.IsSaving()
					? InOutValues[ValueIndex] : FWaterShaderParameterRecord();
				InArchive.BeginObject(*ValueKey);
				InArchive.SerializeString(PE_TEXT("Block"), Record.Block);
				InArchive.SerializeString(PE_TEXT("Field"), Record.Field);
				UINT32 FloatNum = Record.Values.Num<UINT32>();
				InArchive.BeginArray(PE_TEXT("Values"), FloatNum);
				if (!InArchive.IsSaving())
				{
					Record.Values.Empty();
				}
				for (UINT32 FloatIndex = 0u; FloatIndex < FloatNum; FloatIndex++)
				{
					const EString FloatKey = EString::FromInt(FloatIndex);
					FLOAT Value = InArchive.IsSaving() ? Record.Values[FloatIndex] : 0.f;
					InArchive.SerializeFloat(*FloatKey, Value);
					if (!InArchive.IsSaving())
					{
						Record.Values.Add(Value);
					}
				}
				InArchive.EndArray();
				InArchive.EndObject();
				if (!InArchive.IsSaving())
				{
					InOutValues.Add(Record);
				}
			}
			InArchive.EndArray();
		}

		static TArray<FWaterShaderParameterRecord> GetWaterShaderParameters(const PWaterBodyComponent* InComponent)
		{
			TArray<FWaterShaderParameterRecord> Result;
			if (!InComponent)
			{
				return Result;
			}
			const EShaderParameterSet& Parameters = InComponent->GetSharedShaderParameters();
			const EName BlockName(WATER_SIMULATION_PARAM_BLOCK);
			for (UINT32 Index = 0u, Num = Parameters.GetOverrideNum(); Index < Num; Index++)
			{
				const EShaderParameterOverride* Override = Parameters.GetOverrideByIndex(Index);
				if ((!Override) || (Override->BlockName != BlockName) || (Override->Value.IsResource()))
				{
					continue;
				}
				const UINT32 ScalarNum = Override->Value.ScalarNum;
				if (ScalarNum == 0u)
				{
					continue;
				}
				FWaterShaderParameterRecord Record;
				Record.Block = Override->BlockName.ToString();
				Record.Field = Override->FieldName.ToString();
				const FLOAT* Values = reinterpret_cast<const FLOAT*>(Override->Value.RawValue);
				for (UINT32 ValueIndex = 0u; ValueIndex < ScalarNum; ValueIndex++)
				{
					Record.Values.Add(Values[ValueIndex]);
				}
				Result.Add(Record);
			}
			return Result;
		}

		static void SetWaterShaderParameters(PWaterBodyComponent* InComponent
			, const TArray<FWaterShaderParameterRecord>& InValues)
		{
			if (!InComponent)
			{
				return;
			}
			EShaderParameterSet& Parameters = InComponent->GetSharedShaderParameters();
			for (UINT32 Index = 0u, Num = InValues.Num<UINT32>(); Index < Num; Index++)
			{
				const FWaterShaderParameterRecord& Record = InValues[Index];
				if ((Record.Block.Length() == 0u) || (Record.Field.Length() == 0u) || (Record.Values.Num<UINT32>() == 0u))
				{
					continue;
				}
				const EName BlockName(Record.Block);
				const EName FieldName(Record.Field);
				if (Record.Values.Num<UINT32>() == 1u)
				{
					Parameters.SetScalar(BlockName, FieldName, Record.Values[0u]);
				}
				else
				{
					Parameters.SetFloatArray(BlockName, FieldName, Record.Values.GetData(), Record.Values.Num<UINT32>());
				}
			}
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
			AddClassPropertyAccessors<PWaterBodyComponent, FLOAT>(ClassHash, PE_TEXT("InitialDepth"),
				[](const PWaterBodyComponent* Component) -> FLOAT { return Component->GetInitialDepth(); },
				[](PWaterBodyComponent* Component, const FLOAT& Value) -> void { Component->SetInitialDepth(Value); },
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
			AddClassPropertyCustom<PWaterBodyComponent, TArray<FWaterShaderParameterRecord>>(ClassHash, PE_TEXT("SimulationParameters"),
				[](const PWaterBodyComponent* Component) -> TArray<FWaterShaderParameterRecord> { return GetWaterShaderParameters(Component); },
				[](PWaterBodyComponent* Component, const TArray<FWaterShaderParameterRecord>& Value) -> void { SetWaterShaderParameters(Component, Value); },
				SerializeWaterShaderParameters,
				static_cast<UINT32>(EPropertyFlagsType::EDIT_ANYWHERE));
		}

	static void RegisterClassTypes()
	{
		RegisterClassType<PWaterBodyComponent, PPrimitiveComponent>();
		RegisterClassProperties();
	}

	PE_REGISTER_CLASS_TYPE(&RegisterClassTypes);

	PWaterBodyComponent::PWaterBodyComponent()
	{
		POBJ_DEBUGNAME_SET(this, PE_TEXT("WaterBodyComponent"));
		SharedShaderParameters = EMemory::MakeShared<EShaderParameterSet>();
		SetCastShadow(FALSE);
		ApplyDefaultSimulationParameters();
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

	void PWaterBodyComponent::SetInitialDepth(const FLOAT InInitialDepth)
	{
		InitialDepth = EMath::Max(InInitialDepth, 0.f);
		bResetRequested = TRUE;
		MarkRenderChannelsDirty(PRIMITIVE_UPDATE_VALUES);
	}

	void PWaterBodyComponent::SetReferenceYOffset(const FLOAT InOffset)
	{
		ReferenceYOffset = InOffset;
		RequestGroundRefresh();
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
		GroundType = EWaterGroundType::WATER_GROUND_CAPTURED;
		GroundCaptureHeight = EMath::Max(InCaptureHeight, 1.f);
		GroundDepthMax = EMath::Max(InDepthMax, 1.f);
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
		Description.InitialDepth		= InitialDepth;
		Description.GroundType			= GroundType;
		Description.GroundRelativeDepths = GroundRelativeDepths;
		Description.GroundRevision		= GroundRevision;
		Description.GroundCaptureHeight	= GroundCaptureHeight;
		Description.GroundDepthMax		= GroundDepthMax;
		Description.bGroundCaptureRequested = bGroundCaptureRequested;
		Description.SurfaceTessellation	= SurfaceTessellation;
		Description.bEnable				= bEnable;
		Description.bEnableWave			= bEnableWave;
		Description.bResetSimulation	= bResetRequested;
		Description.FixedTimeStep		= FixedTimeStep;
		Description.MaxSubsteps			= MaxSubsteps;
		Description.TimeScale			= TimeScale;
		Description.WaterHeightScale	= WaterHeightScale;
		Description.WaterMaxHeight		= WaterMaxHeight;
		Description.SharedShaderParameters = SharedShaderParameters;
		OutSnapshot.bHasWaterBody		= TRUE;

		// The one shot requests belong to this snapshot; a later update must not replay them.
		bGroundCaptureRequested = FALSE;
		bResetRequested = FALSE;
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
