#include "ShaderParameterEditor.h"

#if ENGINE_EDITOR_ONLY

#include <imgui.h>
#include <PigeonBase/Object/Component/ActorComponent.h>
#include <Config/EngineConfig.h>
#include <IO/FileHelper.h>
#include <TextureAsset/TextureAsset.h>
#include <ShaderAsset/ShaderAsset.h>
#include <ShaderAsset/ShaderInstance.h>
#include <ShaderAsset/ShaderParameterSet.h>
#include <ShaderAsset/ShaderProgram.h>
#include <Shader/ShaderAssetBinding.h>

namespace PigeonEngine
{

	// ---------------------------------------------------------------------------
	// Views
	// ---------------------------------------------------------------------------

	struct FEditorShaderParameterFieldView
	{
	public:
		EName							Name;
		const EShaderReflectionField*	Field			= nullptr;
		UINT32							StageMask		= 0u;
		TArray<UINT32>					ProgramIndices;
		BOOL32							bFormatConflict	= FALSE;
		BOOL32							bDefaultConflict = FALSE;
	};

	struct FEditorShaderParameterBlockView
	{
	public:
		EName										BlockName;
		BOOL32										bRootConstant	= FALSE;
		TArray<FEditorShaderParameterFieldView>		Fields;
	};

	enum EEditorShaderResourceViewKindType : UINT8
	{
		EDITOR_SHADER_RESOURCE_VIEW_TEXTURE = 0,
		EDITOR_SHADER_RESOURCE_VIEW_SAMPLER,
		EDITOR_SHADER_RESOURCE_VIEW_BUFFER,
	};

	struct FEditorShaderResourceView
	{
	public:
		EName							Name;
		UINT32							Slot			= 0u;
		EEditorShaderResourceViewKindType	Kind		= EEditorShaderResourceViewKindType::EDITOR_SHADER_RESOURCE_VIEW_TEXTURE;
		EShaderFieldFormat				Format;
		EShaderTextureType				TextureType		= EShaderTextureType::SHADER_TEXTURE_TYPE_2D;
		EShaderResourceKindType			ResourceKind	= EShaderResourceKindType::SHADER_RESOURCE_KIND_BUFFER;
		EShaderSamplerDesc				SamplerDesc;
		EName							SamplerName;
		BOOL32							bIsRW			= FALSE;
		BOOL32							bBindless		= FALSE;
		BOOL32							bIsStruct		= FALSE;
		UINT32							StageMask		= 0u;
		TArray<UINT32>					ProgramIndices;
	};

	struct FEditorShaderSourceView
	{
	public:
		TArray<FEditorShaderParameterBlockView>	Blocks;
		TArray<FEditorShaderResourceView>		Textures;
		TArray<FEditorShaderResourceView>		Samplers;
		TArray<FEditorShaderResourceView>		Buffers;
	};

	// ---------------------------------------------------------------------------
	// View building
	// ---------------------------------------------------------------------------

	static void AddUniqueProgramIndex(TArray<UINT32>& InOutIndices, const UINT32 InProgramIndex)
	{
		for (UINT32 Index = 0u, Num = InOutIndices.Num<UINT32>(); Index < Num; Index++)
		{
			if (InOutIndices[Index] == InProgramIndex)
			{
				return;
			}
		}
		InOutIndices.Add(InProgramIndex);
	}

	static BOOL32 AreFormatsSame(const EShaderFieldFormat& InLeft, const EShaderFieldFormat& InRight)
	{
		return (((InLeft.Prefix == InRight.Prefix) && (InLeft.Suffix == InRight.Suffix)) ? TRUE : FALSE);
	}

	static BOOL32 AreDefaultsSame(const TArray<UINT32>& InLeft, const TArray<UINT32>& InRight)
	{
		if (InLeft.Num<UINT32>() != InRight.Num<UINT32>())
		{
			return FALSE;
		}
		for (UINT32 Index = 0u, Num = InLeft.Num<UINT32>(); Index < Num; Index++)
		{
			if (InLeft[Index] != InRight[Index])
			{
				return FALSE;
			}
		}
		return TRUE;
	}

	static FEditorShaderParameterBlockView& FindOrAddBlock(FEditorShaderSourceView& InOutView, const EName& InBlockName)
	{
		for (UINT32 Index = 0u, Num = InOutView.Blocks.Num<UINT32>(); Index < Num; Index++)
		{
			if (InOutView.Blocks[Index].BlockName == InBlockName)
			{
				return InOutView.Blocks[Index];
			}
		}
		FEditorShaderParameterBlockView NewBlock;
		NewBlock.BlockName = InBlockName;
		InOutView.Blocks.Add(NewBlock);
		return InOutView.Blocks[InOutView.Blocks.Num<UINT32>() - 1u];
	}

	static FEditorShaderParameterFieldView& FindOrAddField(FEditorShaderParameterBlockView& InOutBlock, const EName& InFieldName)
	{
		for (UINT32 Index = 0u, Num = InOutBlock.Fields.Num<UINT32>(); Index < Num; Index++)
		{
			if (InOutBlock.Fields[Index].Name == InFieldName)
			{
				return InOutBlock.Fields[Index];
			}
		}
		FEditorShaderParameterFieldView NewField;
		NewField.Name = InFieldName;
		InOutBlock.Fields.Add(NewField);
		return InOutBlock.Fields[InOutBlock.Fields.Num<UINT32>() - 1u];
	}

	static FEditorShaderResourceView& FindOrAddTexture(FEditorShaderSourceView& InOutView, const EName& InName, const BOOL32 InIsRW)
	{
		for (UINT32 Index = 0u, Num = InOutView.Textures.Num<UINT32>(); Index < Num; Index++)
		{
			if ((InOutView.Textures[Index].Name == InName) && (InOutView.Textures[Index].bIsRW == InIsRW))
			{
				return InOutView.Textures[Index];
			}
		}
		FEditorShaderResourceView NewView;
		NewView.Name = InName;
		NewView.Kind = EEditorShaderResourceViewKindType::EDITOR_SHADER_RESOURCE_VIEW_TEXTURE;
		NewView.bIsRW = InIsRW;
		InOutView.Textures.Add(NewView);
		return InOutView.Textures[InOutView.Textures.Num<UINT32>() - 1u];
	}

	static FEditorShaderResourceView& FindOrAddBuffer(FEditorShaderSourceView& InOutView, const EName& InName, const BOOL32 InIsRW)
	{
		for (UINT32 Index = 0u, Num = InOutView.Buffers.Num<UINT32>(); Index < Num; Index++)
		{
			if ((InOutView.Buffers[Index].Name == InName) && (InOutView.Buffers[Index].bIsRW == InIsRW))
			{
				return InOutView.Buffers[Index];
			}
		}
		FEditorShaderResourceView NewView;
		NewView.Name = InName;
		NewView.Kind = EEditorShaderResourceViewKindType::EDITOR_SHADER_RESOURCE_VIEW_BUFFER;
		NewView.bIsRW = InIsRW;
		InOutView.Buffers.Add(NewView);
		return InOutView.Buffers[InOutView.Buffers.Num<UINT32>() - 1u];
	}

	static FEditorShaderResourceView& FindOrAddSampler(FEditorShaderSourceView& InOutView, const EName& InName)
	{
		for (UINT32 Index = 0u, Num = InOutView.Samplers.Num<UINT32>(); Index < Num; Index++)
		{
			if (InOutView.Samplers[Index].Name == InName)
			{
				return InOutView.Samplers[Index];
			}
		}
		FEditorShaderResourceView NewView;
		NewView.Name = InName;
		NewView.Kind = EEditorShaderResourceViewKindType::EDITOR_SHADER_RESOURCE_VIEW_SAMPLER;
		InOutView.Samplers.Add(NewView);
		return InOutView.Samplers[InOutView.Samplers.Num<UINT32>() - 1u];
	}

	static void MergeProgramFields(const EShaderProgram& InProgram, const UINT32 InProgramIndex, FEditorShaderSourceView& InOutView)
	{
		for (UINT32 StageIndex = 0u, StageNum = InProgram.GetStageEntryNum(); StageIndex < StageNum; StageIndex++)
		{
			const EShaderStageEntry* StageEntry = InProgram.GetStageEntryByIndex(StageIndex);
			if ((!StageEntry) || (!StageEntry->bValid))
			{
				continue;
			}
			const UINT32 StageBit = (1u << static_cast<UINT32>(StageEntry->Stage));
			const EShaderReflection& Reflection = StageEntry->Reflection;
			for (UINT32 BlockIndex = 0u, BlockNum = Reflection.ConstantBuffers.Num<UINT32>(); BlockIndex < BlockNum; BlockIndex++)
			{
				const EShaderReflectionConstantBuffer& ConstantBuffer = Reflection.ConstantBuffers[BlockIndex];
				if (ConstantBuffer.bCompilerCulled)
				{
					continue;
				}
				FEditorShaderParameterBlockView& BlockView = FindOrAddBlock(InOutView, ConstantBuffer.Name);
				BlockView.bRootConstant = ((BlockView.bRootConstant != FALSE) || (ConstantBuffer.RootConstant != FALSE)) ? TRUE : FALSE;
				for (UINT32 FieldIndex = 0u, FieldNum = ConstantBuffer.Fields.Num<UINT32>(); FieldIndex < FieldNum; FieldIndex++)
				{
					const EShaderReflectionField& Field = ConstantBuffer.Fields[FieldIndex];
					if ((!Field.Exposure) || (Field.bCompilerCulled))
					{
						continue;
					}
					FEditorShaderParameterFieldView& FieldView = FindOrAddField(BlockView, Field.Name);
					if (!FieldView.Field)
					{
						FieldView.Field = &Field;
					}
					else
					{
						if ((AreFormatsSame(FieldView.Field->Format, Field.Format) == FALSE)
							|| (FieldView.Field->IsArray != Field.IsArray)
							|| (FieldView.Field->NumElements != Field.NumElements)
							|| (FieldView.Field->IsColor != Field.IsColor))
						{
							FieldView.bFormatConflict = TRUE;
						}
						if (AreDefaultsSame(FieldView.Field->Default, Field.Default) == FALSE)
						{
							FieldView.bDefaultConflict = TRUE;
						}
					}
					FieldView.StageMask |= StageBit;
					AddUniqueProgramIndex(FieldView.ProgramIndices, InProgramIndex);
				}
			}
		}
	}

	static void MergeProgramResources(const EShaderProgram& InProgram, const UINT32 InProgramIndex, FEditorShaderSourceView& InOutView)
	{
		for (UINT32 StageIndex = 0u, StageNum = InProgram.GetStageEntryNum(); StageIndex < StageNum; StageIndex++)
		{
			const EShaderStageEntry* StageEntry = InProgram.GetStageEntryByIndex(StageIndex);
			if ((!StageEntry) || (!StageEntry->bValid))
			{
				continue;
			}
			const UINT32 StageBit = (1u << static_cast<UINT32>(StageEntry->Stage));
			const EShaderReflection& Reflection = StageEntry->Reflection;

			for (UINT32 TextureIndex = 0u, TextureNum = Reflection.Textures.Num<UINT32>(); TextureIndex < TextureNum; TextureIndex++)
			{
				const EShaderReflectionTexture& Texture = Reflection.Textures[TextureIndex];
				if ((!Texture.Exposure) || ((Texture.bCompilerCulled != FALSE) && (Texture.Bindless == FALSE)))
				{
					continue;
				}
				FEditorShaderResourceView& View = FindOrAddTexture(InOutView, Texture.Name, FALSE);
				if (View.StageMask == 0u)
				{
					View.Format = Texture.Format;
					View.TextureType = Texture.Type;
					View.Slot = Texture.Slot;
					View.SamplerName = Texture.SamplerName;
					View.bBindless = Texture.Bindless;
				}
				View.StageMask |= StageBit;
				AddUniqueProgramIndex(View.ProgramIndices, InProgramIndex);
			}

			for (UINT32 TextureIndex = 0u, TextureNum = Reflection.RWTextures.Num<UINT32>(); TextureIndex < TextureNum; TextureIndex++)
			{
				const EShaderReflectionTexture& Texture = Reflection.RWTextures[TextureIndex];
				if ((!Texture.Exposure) || ((Texture.bCompilerCulled != FALSE) && (Texture.Bindless == FALSE)))
				{
					continue;
				}
				FEditorShaderResourceView& View = FindOrAddTexture(InOutView, Texture.Name, TRUE);
				if (View.StageMask == 0u)
				{
					View.Format = Texture.Format;
					View.TextureType = Texture.Type;
					View.Slot = Texture.Slot;
					View.SamplerName = Texture.SamplerName;
					View.bBindless = Texture.Bindless;
				}
				View.StageMask |= StageBit;
				AddUniqueProgramIndex(View.ProgramIndices, InProgramIndex);
			}

			for (UINT32 ResourceIndex = 0u, ResourceNum = Reflection.Resources.Num<UINT32>(); ResourceIndex < ResourceNum; ResourceIndex++)
			{
				const EShaderReflectionResource& Resource = Reflection.Resources[ResourceIndex];
				if ((!Resource.Exposure) || ((Resource.bCompilerCulled != FALSE) && (Resource.Bindless == FALSE)))
				{
					continue;
				}
				FEditorShaderResourceView& View = FindOrAddBuffer(InOutView, Resource.Name, FALSE);
				if (View.StageMask == 0u)
				{
					View.Format = Resource.Format;
					View.ResourceKind = Resource.Kind;
					View.Slot = Resource.Slot;
					View.bBindless = Resource.Bindless;
					View.bIsStruct = Resource.bIsStruct;
				}
				View.StageMask |= StageBit;
				AddUniqueProgramIndex(View.ProgramIndices, InProgramIndex);
			}

			for (UINT32 ResourceIndex = 0u, ResourceNum = Reflection.RWResources.Num<UINT32>(); ResourceIndex < ResourceNum; ResourceIndex++)
			{
				const EShaderReflectionResource& Resource = Reflection.RWResources[ResourceIndex];
				if ((!Resource.Exposure) || ((Resource.bCompilerCulled != FALSE) && (Resource.Bindless == FALSE)))
				{
					continue;
				}
				FEditorShaderResourceView& View = FindOrAddBuffer(InOutView, Resource.Name, TRUE);
				if (View.StageMask == 0u)
				{
					View.Format = Resource.Format;
					View.ResourceKind = Resource.Kind;
					View.Slot = Resource.Slot;
					View.bBindless = Resource.Bindless;
					View.bIsStruct = Resource.bIsStruct;
				}
				View.StageMask |= StageBit;
				AddUniqueProgramIndex(View.ProgramIndices, InProgramIndex);
			}

			for (UINT32 SamplerIndex = 0u, SamplerNum = Reflection.Samplers.Num<UINT32>(); SamplerIndex < SamplerNum; SamplerIndex++)
			{
				const EShaderReflectionSampler& Sampler = Reflection.Samplers[SamplerIndex];
				if ((!Sampler.Exposure) || ((Sampler.bCompilerCulled != FALSE) && (Sampler.Bindless == FALSE)))
				{
					continue;
				}
				FEditorShaderResourceView& View = FindOrAddSampler(InOutView, Sampler.Name);
				if (View.StageMask == 0u)
				{
					View.Slot = Sampler.Slot;
					View.SamplerDesc = Sampler.Desc;
					View.bBindless = Sampler.Bindless;
				}
				View.StageMask |= StageBit;
				AddUniqueProgramIndex(View.ProgramIndices, InProgramIndex);
			}
		}
	}

	static void BuildSourceView(const FEditorShaderParameterSource& InSource, FEditorShaderSourceView& OutView)
	{
		for (UINT32 ProgramIndex = 0u, ProgramNum = InSource.Programs.Num<UINT32>(); ProgramIndex < ProgramNum; ProgramIndex++)
		{
			const EShaderProgram* Program = InSource.Programs[ProgramIndex];
			if (!Program)
			{
				continue;
			}
			MergeProgramFields(*Program, ProgramIndex, OutView);
			MergeProgramResources(*Program, ProgramIndex, OutView);
		}
	}

	static BOOL32 SourceHasExposedParameters(const FEditorShaderSourceView& InView)
	{
		for (UINT32 BlockIndex = 0u, BlockNum = InView.Blocks.Num<UINT32>(); BlockIndex < BlockNum; BlockIndex++)
		{
			if (InView.Blocks[BlockIndex].Fields.Num<UINT32>() > 0u)
			{
				return TRUE;
			}
		}
		return (((InView.Textures.Num<UINT32>() > 0u) || (InView.Samplers.Num<UINT32>() > 0u)
			|| (InView.Buffers.Num<UINT32>() > 0u)) ? TRUE : FALSE);
	}

	static BOOL32 FieldMatchesSection(const FEditorShaderParameterFieldView& InField, const BOOL32 InIsShared, const UINT32 InProgramIndex)
	{
		if (InIsShared != FALSE)
		{
			return ((InField.ProgramIndices.Num<UINT32>() > 1u) ? TRUE : FALSE);
		}
		if (InField.ProgramIndices.Num<UINT32>() != 1u)
		{
			return FALSE;
		}
		return ((InField.ProgramIndices[0] == InProgramIndex) ? TRUE : FALSE);
	}

	static BOOL32 ResourceMatchesSection(const FEditorShaderResourceView& InResource, const BOOL32 InIsShared, const UINT32 InProgramIndex)
	{
		if (InIsShared != FALSE)
		{
			return ((InResource.ProgramIndices.Num<UINT32>() > 1u) ? TRUE : FALSE);
		}
		if (InResource.ProgramIndices.Num<UINT32>() != 1u)
		{
			return FALSE;
		}
		return ((InResource.ProgramIndices[0] == InProgramIndex) ? TRUE : FALSE);
	}

	static BOOL32 SourceHasSharedParameters(const FEditorShaderSourceView& InView)
	{
		for (UINT32 BlockIndex = 0u, BlockNum = InView.Blocks.Num<UINT32>(); BlockIndex < BlockNum; BlockIndex++)
		{
			const FEditorShaderParameterBlockView& Block = InView.Blocks[BlockIndex];
			for (UINT32 FieldIndex = 0u, FieldNum = Block.Fields.Num<UINT32>(); FieldIndex < FieldNum; FieldIndex++)
			{
				if (FieldMatchesSection(Block.Fields[FieldIndex], TRUE, 0u) != FALSE)
				{
					return TRUE;
				}
			}
		}
		for (UINT32 Index = 0u, Num = InView.Textures.Num<UINT32>(); Index < Num; Index++)
		{
			if (ResourceMatchesSection(InView.Textures[Index], TRUE, 0u) != FALSE)
			{
				return TRUE;
			}
		}
		for (UINT32 Index = 0u, Num = InView.Samplers.Num<UINT32>(); Index < Num; Index++)
		{
			if (ResourceMatchesSection(InView.Samplers[Index], TRUE, 0u) != FALSE)
			{
				return TRUE;
			}
		}
		for (UINT32 Index = 0u, Num = InView.Buffers.Num<UINT32>(); Index < Num; Index++)
		{
			if (ResourceMatchesSection(InView.Buffers[Index], TRUE, 0u) != FALSE)
			{
				return TRUE;
			}
		}
		return FALSE;
	}

	static BOOL32 SourceHasExclusiveParameters(const FEditorShaderSourceView& InView, const UINT32 InProgramIndex)
	{
		for (UINT32 BlockIndex = 0u, BlockNum = InView.Blocks.Num<UINT32>(); BlockIndex < BlockNum; BlockIndex++)
		{
			const FEditorShaderParameterBlockView& Block = InView.Blocks[BlockIndex];
			for (UINT32 FieldIndex = 0u, FieldNum = Block.Fields.Num<UINT32>(); FieldIndex < FieldNum; FieldIndex++)
			{
				if (FieldMatchesSection(Block.Fields[FieldIndex], FALSE, InProgramIndex) != FALSE)
				{
					return TRUE;
				}
			}
		}
		for (UINT32 Index = 0u, Num = InView.Textures.Num<UINT32>(); Index < Num; Index++)
		{
			if (ResourceMatchesSection(InView.Textures[Index], FALSE, InProgramIndex) != FALSE)
			{
				return TRUE;
			}
		}
		for (UINT32 Index = 0u, Num = InView.Samplers.Num<UINT32>(); Index < Num; Index++)
		{
			if (ResourceMatchesSection(InView.Samplers[Index], FALSE, InProgramIndex) != FALSE)
			{
				return TRUE;
			}
		}
		for (UINT32 Index = 0u, Num = InView.Buffers.Num<UINT32>(); Index < Num; Index++)
		{
			if (ResourceMatchesSection(InView.Buffers[Index], FALSE, InProgramIndex) != FALSE)
			{
				return TRUE;
			}
		}
		return FALSE;
	}

	// ---------------------------------------------------------------------------
	// Text helpers
	// ---------------------------------------------------------------------------

	static void BuildStageMaskString(const UINT32 InStageMask, EString& OutStr)
	{
		OutStr = EString();
		for (UINT32 StageIndex = 0u; StageIndex < static_cast<UINT32>(EShaderStageType::SHADER_STAGE_COUNT); StageIndex++)
		{
			if ((InStageMask & (1u << StageIndex)) == 0u)
			{
				continue;
			}
			EString StageName;
			if (!TranslateShaderStageToString(static_cast<EShaderStageType>(StageIndex), StageName))
			{
				continue;
			}
			if (OutStr.Length() > 0u)
			{
				OutStr += EString(PE_TEXT(", "));
			}
			OutStr += StageName;
		}
	}

	static void BuildProgramNamesString(const TArray<UINT32>& InProgramIndices
		, const TArray<const EShaderProgram*>& InPrograms, EString& OutStr)
	{
		OutStr = EString();
		for (UINT32 Index = 0u, Num = InProgramIndices.Num<UINT32>(); Index < Num; Index++)
		{
			const UINT32 ProgramIndex = InProgramIndices[Index];
			if (ProgramIndex >= InPrograms.Num<UINT32>())
			{
				continue;
			}
			const EShaderProgram* Program = InPrograms[ProgramIndex];
			if (!Program)
			{
				continue;
			}
			if (OutStr.Length() > 0u)
			{
				OutStr += EString(PE_TEXT(", "));
			}
			OutStr += Program->GetShaderName().ToString();
		}
	}

	static void DrawProgramUsageTag(const TArray<UINT32>& InProgramIndices, const TArray<const EShaderProgram*>& InPrograms)
	{
		if (InProgramIndices.Num<UINT32>() <= 1u)
		{
			return;
		}
		EString UsageLabel = EString(PE_TEXT("[")) + ToString(InProgramIndices.Num<UINT32>()) + EString(PE_TEXT(" programs]"));
		ImGui::TextDisabled("%s", *UsageLabel);
		if (ImGui::IsItemHovered())
		{
			EString ProgramNames;
			BuildProgramNamesString(InProgramIndices, InPrograms, ProgramNames);
			ImGui::SetTooltip("Used by: %s", *ProgramNames);
		}
	}

	static void DrawFieldTooltip(const EShaderReflectionField& InField)
	{
		if (!ImGui::IsItemHovered())
		{
			return;
		}
		EString FormatStr;
		if (!MakeShaderFieldFormatString(InField.Format, FormatStr))
		{
			FormatStr = EString(PE_TEXT("unknown"));
		}
		ImGui::SetTooltip("Block: %s\nFormat: %s\nOffset: %u\nArray stride: %u", *InField.BlockName.ToString()
			, *FormatStr, InField.ByteOffset, InField.ArrayStride);
	}

	// ---------------------------------------------------------------------------
	// Value widgets
	// ---------------------------------------------------------------------------

	static BOOL32 DrawScalarWidget(const EShaderFieldFormat& InFormat, const UINT32 InScalarNum
		, const char* InLabel, UINT32* InOutWords)
	{
		if ((InScalarNum == 0u) || (InScalarNum > SHADER_PARAMETER_VALUE_SCALAR_MAX))
		{
			return FALSE;
		}
		switch (InFormat.Prefix)
		{
		case EShaderFieldFormatPrefixType::SHADER_FIELD_FORMAT_PREFIX_FLOAT:
		{
			FLOAT Values[SHADER_PARAMETER_VALUE_SCALAR_MAX] = {};
			for (UINT32 ScalarIndex = 0u; ScalarIndex < InScalarNum; ScalarIndex++)
			{
				EMemory::Memcpy(&(Values[ScalarIndex]), &(InOutWords[ScalarIndex]), sizeof(FLOAT));
			}
			const BOOL32 bChanged = ((InScalarNum == 1u)
				? ((ImGui::DragScalar(InLabel, ImGuiDataType_Float, &(Values[0]), 0.01f, NULL, NULL, "%.6f") != FALSE) ? TRUE : FALSE)
				: ((ImGui::DragScalarN(InLabel, ImGuiDataType_Float, Values, static_cast<int>(InScalarNum), 0.01f, NULL, NULL, "%.6f") != FALSE) ? TRUE : FALSE));
			if (bChanged != FALSE)
			{
				for (UINT32 ScalarIndex = 0u; ScalarIndex < InScalarNum; ScalarIndex++)
				{
					EMemory::Memcpy(&(InOutWords[ScalarIndex]), &(Values[ScalarIndex]), sizeof(FLOAT));
				}
			}
			return bChanged;
		}
		case EShaderFieldFormatPrefixType::SHADER_FIELD_FORMAT_PREFIX_INT:
		{
			INT32 Values[SHADER_PARAMETER_VALUE_SCALAR_MAX] = {};
			for (UINT32 ScalarIndex = 0u; ScalarIndex < InScalarNum; ScalarIndex++)
			{
				EMemory::Memcpy(&(Values[ScalarIndex]), &(InOutWords[ScalarIndex]), sizeof(INT32));
			}
			const BOOL32 bChanged = ((InScalarNum == 1u)
				? ((ImGui::DragScalar(InLabel, ImGuiDataType_S32, &(Values[0]), 1.0f, NULL, NULL, "%d") != FALSE) ? TRUE : FALSE)
				: ((ImGui::DragScalarN(InLabel, ImGuiDataType_S32, Values, static_cast<int>(InScalarNum), 1.0f, NULL, NULL, "%d") != FALSE) ? TRUE : FALSE));
			if (bChanged != FALSE)
			{
				for (UINT32 ScalarIndex = 0u; ScalarIndex < InScalarNum; ScalarIndex++)
				{
					EMemory::Memcpy(&(InOutWords[ScalarIndex]), &(Values[ScalarIndex]), sizeof(INT32));
				}
			}
			return bChanged;
		}
		case EShaderFieldFormatPrefixType::SHADER_FIELD_FORMAT_PREFIX_UINT:
		{
			UINT32 Values[SHADER_PARAMETER_VALUE_SCALAR_MAX] = {};
			for (UINT32 ScalarIndex = 0u; ScalarIndex < InScalarNum; ScalarIndex++)
			{
				Values[ScalarIndex] = InOutWords[ScalarIndex];
			}
			const BOOL32 bChanged = ((InScalarNum == 1u)
				? ((ImGui::DragScalar(InLabel, ImGuiDataType_U32, &(Values[0]), 1.0f, NULL, NULL, "%u") != FALSE) ? TRUE : FALSE)
				: ((ImGui::DragScalarN(InLabel, ImGuiDataType_U32, Values, static_cast<int>(InScalarNum), 1.0f, NULL, NULL, "%u") != FALSE) ? TRUE : FALSE));
			if (bChanged != FALSE)
			{
				for (UINT32 ScalarIndex = 0u; ScalarIndex < InScalarNum; ScalarIndex++)
				{
					InOutWords[ScalarIndex] = Values[ScalarIndex];
				}
			}
			return bChanged;
		}
		default:
		{
			break;
		}
		}
		return FALSE;
	}

	static BOOL32 DrawColorWidget(const UINT32 InScalarNum, const char* InLabel, UINT32* InOutWords)
	{
		if ((InScalarNum != 3u) && (InScalarNum != 4u))
		{
			return FALSE;
		}
		FLOAT Values[4] = {};
		for (UINT32 ScalarIndex = 0u; ScalarIndex < InScalarNum; ScalarIndex++)
		{
			EMemory::Memcpy(&(Values[ScalarIndex]), &(InOutWords[ScalarIndex]), sizeof(FLOAT));
		}
		const ImGuiColorEditFlags Flags = static_cast<ImGuiColorEditFlags>(ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float);
		const BOOL32 bChanged = ((InScalarNum == 3u)
			? ((ImGui::ColorEdit3(InLabel, Values, Flags) != FALSE) ? TRUE : FALSE)
			: ((ImGui::ColorEdit4(InLabel, Values, Flags) != FALSE) ? TRUE : FALSE));
		if (bChanged != FALSE)
		{
			for (UINT32 ScalarIndex = 0u; ScalarIndex < InScalarNum; ScalarIndex++)
			{
				EMemory::Memcpy(&(InOutWords[ScalarIndex]), &(Values[ScalarIndex]), sizeof(FLOAT));
			}
		}
		return bChanged;
	}

	static BOOL32 WriteFieldWords(EShaderParameterSet& InOutParameters, const EShaderReflectionField& InField
		, const UINT32 InElementIndex, const UINT32* InWords)
	{
		const UINT32 ScalarNum = InField.Format.GetScalarNum();
		if ((ScalarNum == 0u) || (ScalarNum > SHADER_PARAMETER_VALUE_SCALAR_MAX))
		{
			return FALSE;
		}
		switch (InField.Format.Prefix)
		{
		case EShaderFieldFormatPrefixType::SHADER_FIELD_FORMAT_PREFIX_FLOAT:
		{
			FLOAT Values[SHADER_PARAMETER_VALUE_SCALAR_MAX] = {};
			for (UINT32 ScalarIndex = 0u; ScalarIndex < ScalarNum; ScalarIndex++)
			{
				EMemory::Memcpy(&(Values[ScalarIndex]), &(InWords[ScalarIndex]), sizeof(FLOAT));
			}
			if (InElementIndex == SHADER_PARAMETER_ELEMENT_ALL)
			{
				return InOutParameters.SetFloatArray(InField.BlockName, InField.Name, Values, ScalarNum);
			}
			return InOutParameters.SetFloatArrayElement(InField.BlockName, InField.Name, InElementIndex, Values, ScalarNum);
		}
		case EShaderFieldFormatPrefixType::SHADER_FIELD_FORMAT_PREFIX_INT:
		{
			INT32 Values[SHADER_PARAMETER_VALUE_SCALAR_MAX] = {};
			for (UINT32 ScalarIndex = 0u; ScalarIndex < ScalarNum; ScalarIndex++)
			{
				EMemory::Memcpy(&(Values[ScalarIndex]), &(InWords[ScalarIndex]), sizeof(INT32));
			}
			if (InElementIndex == SHADER_PARAMETER_ELEMENT_ALL)
			{
				return InOutParameters.SetIntArray(InField.BlockName, InField.Name, Values, ScalarNum);
			}
			return InOutParameters.SetIntArrayElement(InField.BlockName, InField.Name, InElementIndex, Values, ScalarNum);
		}
		case EShaderFieldFormatPrefixType::SHADER_FIELD_FORMAT_PREFIX_UINT:
		{
			if (InElementIndex == SHADER_PARAMETER_ELEMENT_ALL)
			{
				return InOutParameters.SetUIntArray(InField.BlockName, InField.Name, InWords, ScalarNum);
			}
			return InOutParameters.SetUIntArrayElement(InField.BlockName, InField.Name, InElementIndex, InWords, ScalarNum);
		}
		default:
		{
			break;
		}
		}
		return FALSE;
	}

	static BOOL32 DrawFieldElement(EShaderParameterSet& InOutParameters, const EShaderReflectionField& InField
		, const UINT32 InElementIndex, const char* InLabel)
	{
		TArray<UINT32> Words;
		if (!InOutParameters.EvaluateField(InField, InElementIndex, Words))
		{
			ImGui::TextDisabled("Unsupported layout");
			return FALSE;
		}
		const UINT32 RowNum = InField.Format.GetRowNum();
		const UINT32 ColumnNum = InField.Format.GetColumnNum();
		if ((RowNum == 1u) && (InField.IsColor != FALSE) && ((ColumnNum == 3u) || (ColumnNum == 4u)))
		{
			const BOOL32 bChanged = DrawColorWidget(ColumnNum, InLabel, Words.GetData());
			DrawFieldTooltip(InField);
			if (bChanged != FALSE)
			{
				return WriteFieldWords(InOutParameters, InField, InElementIndex, Words.GetData());
			}
			return FALSE;
		}
		if (RowNum == 1u)
		{
			const BOOL32 bChanged = DrawScalarWidget(InField.Format, ColumnNum, InLabel, Words.GetData());
			DrawFieldTooltip(InField);
			if (bChanged != FALSE)
			{
				return WriteFieldWords(InOutParameters, InField, InElementIndex, Words.GetData());
			}
			return FALSE;
		}
		const BOOL32 bOpen = ImGui::TreeNodeEx(InLabel, ImGuiTreeNodeFlags_DefaultOpen);
		DrawFieldTooltip(InField);
		if (!bOpen)
		{
			return FALSE;
		}
		BOOL32 bChanged = FALSE;
		for (UINT32 RowIndex = 0u; RowIndex < RowNum; RowIndex++)
		{
			UINT32 RowWords[SHADER_PARAMETER_VALUE_SCALAR_MAX] = {};
			for (UINT32 ColumnIndex = 0u; ColumnIndex < ColumnNum; ColumnIndex++)
			{
				RowWords[ColumnIndex] = Words[(RowIndex * ColumnNum) + ColumnIndex];
			}
			EString RowLabel = EString(PE_TEXT("Row ")) + ToString(RowIndex);
			if (DrawScalarWidget(InField.Format, ColumnNum, *RowLabel, RowWords) != FALSE)
			{
				for (UINT32 ColumnIndex = 0u; ColumnIndex < ColumnNum; ColumnIndex++)
				{
					Words[(RowIndex * ColumnNum) + ColumnIndex] = RowWords[ColumnIndex];
				}
				bChanged = TRUE;
			}
		}
		ImGui::TreePop();
		if (bChanged != FALSE)
		{
			return WriteFieldWords(InOutParameters, InField, InElementIndex, Words.GetData());
		}
		return FALSE;
	}

	static BOOL32 HasOverrideInParents(const EShaderParameterSet& InParameters, const EName& InBlockName, const EName& InFieldName)
	{
		const EShaderParameterSet* IterSet = InParameters.GetParent();
		UINT32 Depth = 0u;
		while ((IterSet) && (Depth < 16u))
		{
			if (IterSet->HasAnyOverride(InBlockName, InFieldName) != FALSE)
			{
				return TRUE;
			}
			IterSet = IterSet->GetParent();
			Depth++;
		}
		return FALSE;
	}

	static BOOL32 DrawArrayField(EShaderParameterSet& InOutParameters, const FEditorShaderParameterFieldView& InFieldView)
	{
		const EShaderReflectionField& Field = *(InFieldView.Field);
		const UINT32 ElementNum = Field.GetElementNum();
		if (ElementNum == 0u)
		{
			ImGui::TextDisabled("Empty array");
			return FALSE;
		}
		EString Label = Field.Name.ToString() + EString(PE_TEXT(" [")) + ToString(ElementNum) + EString(PE_TEXT("]"));
		if (!ImGui::TreeNodeEx(*Label))
		{
			return FALSE;
		}
		BOOL32 bChanged = FALSE;
		ImGui::PushID("AllElements");
		if (DrawFieldElement(InOutParameters, Field, SHADER_PARAMETER_ELEMENT_ALL, *Field.Name.ToString()) != FALSE)
		{
			bChanged = TRUE;
		}
		ImGui::PopID();
		if (InOutParameters.HasAnyOverride(Field.BlockName, Field.Name) != FALSE)
		{
			if (Field.Format.GetRowNum() <= 1u)
			{
				ImGui::SameLine();
			}
			if (ImGui::SmallButton("Reset All"))
			{
				InOutParameters.RemoveAllOverrides(Field.BlockName, Field.Name);
				bChanged = TRUE;
			}
		}
		for (UINT32 ElementIndex = 0u; ElementIndex < ElementNum; ElementIndex++)
		{
			ImGui::PushID(static_cast<int>(ElementIndex));
			EString ElementLabel = EString(PE_TEXT("Element ")) + ToString(ElementIndex);
			if (DrawFieldElement(InOutParameters, Field, ElementIndex, *ElementLabel) != FALSE)
			{
				bChanged = TRUE;
			}
			if (InOutParameters.FindElementOverride(Field.BlockName, Field.Name, ElementIndex))
			{
				if (Field.Format.GetRowNum() <= 1u)
				{
					ImGui::SameLine();
				}
				if (ImGui::SmallButton("Reset"))
				{
					InOutParameters.RemoveElementOverride(Field.BlockName, Field.Name, ElementIndex);
					bChanged = TRUE;
				}
			}
			ImGui::PopID();
		}
		ImGui::TreePop();
		return bChanged;
	}

	static BOOL32 DrawFieldView(EShaderParameterSet& InOutParameters, const FEditorShaderParameterFieldView& InFieldView
		, const TArray<const EShaderProgram*>& InPrograms)
	{
		if (!InFieldView.Field)
		{
			return FALSE;
		}
		const EShaderReflectionField& Field = *(InFieldView.Field);
		ImGui::PushID(*Field.Name.ToString());
		BOOL32 bChanged = FALSE;
		if (Field.IsArray != FALSE)
		{
			bChanged = DrawArrayField(InOutParameters, InFieldView);
		}
		else
		{
			bChanged = DrawFieldElement(InOutParameters, Field, 0u, *Field.Name.ToString());
		}
		if (Field.IsArray == FALSE)
		{
			if ((Field.Format.GetRowNum() > 1u) == FALSE)
			{
				ImGui::SameLine();
			}
			if (InOutParameters.HasAnyOverride(Field.BlockName, Field.Name) != FALSE)
			{
				if (ImGui::SmallButton("Reset"))
				{
					InOutParameters.RemoveAllOverrides(Field.BlockName, Field.Name);
					bChanged = TRUE;
				}
			}
			else if (HasOverrideInParents(InOutParameters, Field.BlockName, Field.Name) != FALSE)
			{
				ImGui::TextDisabled("(inherited)");
			}
			else
			{
				ImGui::TextDisabled("(default)");
			}
		}
		if (InFieldView.bFormatConflict != FALSE)
		{
			ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.15f, 1.0f), "Format differs between programs");
		}
		if (InFieldView.bDefaultConflict != FALSE)
		{
			ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.15f, 1.0f), "Defaults differ between programs");
		}
		DrawProgramUsageTag(InFieldView.ProgramIndices, InPrograms);
		ImGui::PopID();
		return bChanged;
	}

	// ---------------------------------------------------------------------------
	// Texture picker
	// ---------------------------------------------------------------------------

	struct FEditorTextureAssetEntry
	{
	public:
		EString			AssetName;
		EString			FullPath;
		ETextureType	TextureType		= ETextureType::TEXTURE_TYPE_UNKNOWN;
	};

	struct FEditorTextureSelection
	{
	public:
		EShaderParameterSet*	Parameters	= nullptr;
		EName					ResourceName;
		EString					AssetName;
	};

	struct FEditorPendingTextureBind
	{
	public:
		EShaderParameterSet*	Parameters	= nullptr;
		EName					ResourceName;
		EString					AssetName;
		ETextureType			TextureType	= ETextureType::TEXTURE_TYPE_UNKNOWN;
	};

	static TArray<FEditorTextureAssetEntry>		GEditorTextureAssets;
	static BOOL32								GEditorTextureAssetsScanned = FALSE;
	static char									GEditorTextureSearchBuffer[128] = {};
	static TArray<FEditorTextureSelection>		GEditorTextureSelections;
	static TArray<FEditorPendingTextureBind>	GEditorPendingTextureBinds;

	static EString NormalizeEditorDirectory(const EString& InDirectory)
	{
		EString Result = InDirectory.Replace(EString(PE_TEXT("\\")), EString(PE_TEXT("/")));
		if ((Result.Length() > 0u) && (Result[Result.LastIndex()] != '/'))
		{
			Result += "/";
		}
		return Result;
	}

	static BOOL32 ReadEditorTextureAssetHeader(const EString& InFullPath, ETextureType& OutTextureType)
	{
		void* HeaderData = nullptr;
		if ((!(EFileHelper::ReadFirstNumberOfBytesInFile(InFullPath, HeaderData, static_cast<ULONG>(sizeof(UINT32) * 2u)))) || (!HeaderData))
		{
			return FALSE;
		}
		const UINT32* HeaderWords = static_cast<const UINT32*>(HeaderData);
		const EAssetType AssetType = static_cast<EAssetType>(HeaderWords[0]);
		OutTextureType = static_cast<ETextureType>(HeaderWords[1]);
		delete[] static_cast<CHAR*>(HeaderData);
		HeaderData = nullptr;
		return (((AssetType == EAssetType::ASSET_TYPE_TEXTURE)
			&& (OutTextureType < ETextureType::TEXTURE_TYPE_COUNT)) ? TRUE : FALSE);
	}

	static void SortEditorTextureAssets(TArray<FEditorTextureAssetEntry>& InOutAssets)
	{
		// The engine array's Sort is not implemented yet; the list is small, so an insertion
		// sort keeps the picker deterministic without depending on it.
		for (UINT32 Index = 1u, Num = InOutAssets.Num<UINT32>(); Index < Num; Index++)
		{
			const FEditorTextureAssetEntry Key = InOutAssets[Index];
			UINT32 InsertIndex = Index;
			while ((InsertIndex > 0u) && (InOutAssets[InsertIndex - 1u].AssetName > Key.AssetName))
			{
				InOutAssets[InsertIndex] = InOutAssets[InsertIndex - 1u];
				InsertIndex--;
			}
			InOutAssets[InsertIndex] = Key;
		}
	}

	static void ScanEditorTextureDirectory(const EString& InDirectory, const EString& InRootDirectory
		, TArray<FEditorTextureAssetEntry>& InOutAssets)
	{
		TArray<EString> ChildFolders;
		TArray<EString> ChildFiles;
		if (!EFileHelper::ScanDirectory(InDirectory, ChildFolders, ChildFiles, TRUE))
		{
			return;
		}
		for (UINT32 FileIndex = 0u, FileNum = ChildFiles.Num<UINT32>(); FileIndex < FileNum; FileIndex++)
		{
			const EString FullPath = ChildFiles[FileIndex].Replace(EString(PE_TEXT("\\")), EString(PE_TEXT("/")));
			if (!FullPath.Contains(EString(EEngineSettings::ENGINE_ASSET_NAME_TYPE)))
			{
				continue;
			}
			ETextureType TextureType = ETextureType::TEXTURE_TYPE_UNKNOWN;
			if (!ReadEditorTextureAssetHeader(FullPath, TextureType))
			{
				continue;
			}
			EString AssetName = FullPath;
			if ((InRootDirectory.Length() > 0u) && (AssetName.Find(InRootDirectory) == 0))
			{
				AssetName = AssetName.Substring(InRootDirectory.Length(), AssetName.Length() - InRootDirectory.Length());
			}
			AssetName = AssetName.Replace(EString(EEngineSettings::ENGINE_ASSET_NAME_TYPE), EString());
			FEditorTextureAssetEntry Entry;
			Entry.AssetName = AssetName;
			Entry.FullPath = FullPath;
			Entry.TextureType = TextureType;
			InOutAssets.Add(Entry);
		}
		for (UINT32 FolderIndex = 0u, FolderNum = ChildFolders.Num<UINT32>(); FolderIndex < FolderNum; FolderIndex++)
		{
			ScanEditorTextureDirectory(ChildFolders[FolderIndex], InRootDirectory, InOutAssets);
		}
	}

	static void RefreshEditorTextureAssets()
	{
		GEditorTextureAssets.Empty();
		const EString RootDirectory = NormalizeEditorDirectory(EString(EBaseSettings::ENGINE_TEXTURE_PATH));
		ScanEditorTextureDirectory(RootDirectory, RootDirectory, GEditorTextureAssets);
		SortEditorTextureAssets(GEditorTextureAssets);
		GEditorTextureAssetsScanned = TRUE;
	}

	static const FEditorTextureSelection* FindEditorTextureSelection(const EShaderParameterSet& InParameters
		, const EName& InResourceName)
	{
		for (UINT32 Index = 0u, Num = GEditorTextureSelections.Num<UINT32>(); Index < Num; Index++)
		{
			const FEditorTextureSelection& Selection = GEditorTextureSelections[Index];
			if ((Selection.Parameters == &InParameters) && (Selection.ResourceName == InResourceName))
			{
				return &Selection;
			}
		}
		return nullptr;
	}

	static void SetEditorTextureSelection(EShaderParameterSet& InOutParameters, const EName& InResourceName
		, const EString& InAssetName)
	{
		for (UINT32 Index = 0u, Num = GEditorTextureSelections.Num<UINT32>(); Index < Num; Index++)
		{
			FEditorTextureSelection& Selection = GEditorTextureSelections[Index];
			if ((Selection.Parameters == &InOutParameters) && (Selection.ResourceName == InResourceName))
			{
				Selection.AssetName = InAssetName;
				return;
			}
		}
		FEditorTextureSelection NewSelection;
		NewSelection.Parameters = &InOutParameters;
		NewSelection.ResourceName = InResourceName;
		NewSelection.AssetName = InAssetName;
		GEditorTextureSelections.Add(NewSelection);
	}

	static void RemoveEditorTextureSelection(EShaderParameterSet& InOutParameters, const EName& InResourceName)
	{
		for (UINT32 Index = GEditorTextureSelections.Num<UINT32>(); Index > 0u; Index--)
		{
			const FEditorTextureSelection& Selection = GEditorTextureSelections[Index - 1u];
			if ((Selection.Parameters == &InOutParameters) && (Selection.ResourceName == InResourceName))
			{
				GEditorTextureSelections.RemoveAt(Index - 1u);
			}
		}
	}

	static const FEditorPendingTextureBind* FindEditorPendingTextureBind(const EShaderParameterSet& InParameters
		, const EName& InResourceName)
	{
		for (UINT32 Index = 0u, Num = GEditorPendingTextureBinds.Num<UINT32>(); Index < Num; Index++)
		{
			const FEditorPendingTextureBind& Bind = GEditorPendingTextureBinds[Index];
			if ((Bind.Parameters == &InParameters) && (Bind.ResourceName == InResourceName))
			{
				return &Bind;
			}
		}
		return nullptr;
	}

	static void QueueEditorTextureBind(EShaderParameterSet& InOutParameters, const EName& InResourceName
		, const EString& InAssetName, const ETextureType InTextureType)
	{
		for (UINT32 Index = 0u, Num = GEditorPendingTextureBinds.Num<UINT32>(); Index < Num; Index++)
		{
			FEditorPendingTextureBind& Bind = GEditorPendingTextureBinds[Index];
			if ((Bind.Parameters == &InOutParameters) && (Bind.ResourceName == InResourceName))
			{
				Bind.AssetName = InAssetName;
				Bind.TextureType = InTextureType;
				return;
			}
		}
		FEditorPendingTextureBind NewBind;
		NewBind.Parameters = &InOutParameters;
		NewBind.ResourceName = InResourceName;
		NewBind.AssetName = InAssetName;
		NewBind.TextureType = InTextureType;
		GEditorPendingTextureBinds.Add(NewBind);
	}

	static void RemoveEditorPendingTexture(EShaderParameterSet& InOutParameters, const EName& InResourceName)
	{
		for (UINT32 Index = GEditorPendingTextureBinds.Num<UINT32>(); Index > 0u; Index--)
		{
			const FEditorPendingTextureBind& Bind = GEditorPendingTextureBinds[Index - 1u];
			if ((Bind.Parameters == &InOutParameters) && (Bind.ResourceName == InResourceName))
			{
				GEditorPendingTextureBinds.RemoveAt(Index - 1u);
			}
		}
	}

	static void ProcessEditorTextureBinds()
	{
		ETextureAssetManager* TextureManager = ETextureAssetManager::GetManagerSingleton();
		if (!TextureManager)
		{
			return;
		}
		const EString TextureDirectory = NormalizeEditorDirectory(EString(EBaseSettings::ENGINE_TEXTURE_PATH));
		for (UINT32 Index = GEditorPendingTextureBinds.Num<UINT32>(); Index > 0u; Index--)
		{
			FEditorPendingTextureBind& Bind = GEditorPendingTextureBinds[Index - 1u];
			const IRRHITexture* Texture = nullptr;
			if (Bind.TextureType == ETextureType::TEXTURE_TYPE_TEXTURECUBE)
			{
				const ETextureCubeAsset* Asset = nullptr;
				if (!TextureManager->RequireLoadTextureCubeAsset(TextureDirectory, Bind.AssetName, Asset))
				{
					continue;
				}
				const RRHITextureCube* Resource = ((Asset) ? Asset->GetRenderResource() : nullptr);
				if (!Resource)
				{
					continue;
				}
				Texture = Resource->Texture;
			}
			else
			{
				const ETexture2DAsset* Asset = nullptr;
				if (!TextureManager->RequireLoadTexture2DAsset(TextureDirectory, Bind.AssetName, Asset))
				{
					continue;
				}
				const RRHITexture2D* Resource = ((Asset) ? Asset->GetRenderResource() : nullptr);
				if (!Resource)
				{
					continue;
				}
				Texture = Resource->Texture;
			}
			if (!Texture)
			{
				continue;
			}
			Bind.Parameters->SetTexture(EName(), Bind.ResourceName, Texture);
			SetEditorTextureSelection(*(Bind.Parameters), Bind.ResourceName, Bind.AssetName);
			GEditorPendingTextureBinds.RemoveAt(Index - 1u);
		}
	}

	static BOOL32 IsEditorTexturePickable(const EShaderTextureType InTextureType)
	{
		return (((InTextureType == EShaderTextureType::SHADER_TEXTURE_TYPE_2D)
			|| (InTextureType == EShaderTextureType::SHADER_TEXTURE_TYPE_CUBE)) ? TRUE : FALSE);
	}

	static ETextureType GetEditorAssetTextureType(const EShaderTextureType InTextureType)
	{
		return ((InTextureType == EShaderTextureType::SHADER_TEXTURE_TYPE_CUBE)
			? ETextureType::TEXTURE_TYPE_TEXTURECUBE
			: ETextureType::TEXTURE_TYPE_TEXTURE2D);
	}

	static void OpenEditorTexturePicker()
	{
		GEditorTextureSearchBuffer[0] = '\0';
		ImGui::OpenPopup("TexturePicker");
	}

	static void DrawEditorTexturePicker(EShaderParameterSet& InOutParameters, const FEditorShaderResourceView& InResource)
	{
		if (ImGui::Button("Refresh"))
		{
			RefreshEditorTextureAssets();
		}
		ImGui::SameLine();
		if (ImGui::Button("Close"))
		{
			ImGui::CloseCurrentPopup();
		}
		ImGui::InputTextWithHint("##Search", "Search...", GEditorTextureSearchBuffer, sizeof(GEditorTextureSearchBuffer));
		const EString SearchText = EString(GEditorTextureSearchBuffer).ToLower();
		const ETextureType WantedType = GetEditorAssetTextureType(InResource.TextureType);
		const FEditorTextureSelection* Selection = FindEditorTextureSelection(InOutParameters, InResource.Name);
		if (Selection)
		{
			ImGui::TextDisabled("Current: %s", *Selection->AssetName);
		}
		ImGui::BeginChild("##TextureList", ImVec2(360.0f, 220.0f), ImGuiChildFlags_Borders);
		UINT32 VisibleNum = 0u;
		for (UINT32 Index = 0u, Num = GEditorTextureAssets.Num<UINT32>(); Index < Num; Index++)
		{
			const FEditorTextureAssetEntry& Asset = GEditorTextureAssets[Index];
			if (Asset.TextureType != WantedType)
			{
				continue;
			}
			if ((SearchText.Length() > 0u) && (Asset.AssetName.ToLower().Contains(SearchText) == FALSE))
			{
				continue;
			}
			VisibleNum++;
			const BOOL32 bSelected = ((Selection) && (Selection->AssetName == Asset.AssetName)) ? TRUE : FALSE;
			if (ImGui::Selectable(*Asset.AssetName, bSelected != FALSE))
			{
				QueueEditorTextureBind(InOutParameters, InResource.Name, Asset.AssetName, Asset.TextureType);
				ImGui::CloseCurrentPopup();
			}
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("%s", *Asset.FullPath);
			}
		}
		if (VisibleNum == 0u)
		{
			if (GEditorTextureAssetsScanned == FALSE)
			{
				ImGui::TextDisabled("Click Refresh to list imported texture PAssets.");
			}
			else
			{
				ImGui::TextDisabled("No imported textures match.");
			}
		}
		ImGui::EndChild();
	}

	static BOOL32 ResourceValueMatches(const EShaderParameterValue& InValue, const FEditorShaderResourceView& InResource)
	{
		const EShaderParameterValueKindType Kind = InValue.Kind;
		switch (InResource.Kind)
		{
		case EEditorShaderResourceViewKindType::EDITOR_SHADER_RESOURCE_VIEW_TEXTURE:
		{
			if (InResource.bIsRW != FALSE)
			{
				return ((Kind == EShaderParameterValueKindType::SHADER_PARAMETER_VALUE_KIND_UAV) ? TRUE : FALSE);
			}
			return ((Kind == EShaderParameterValueKindType::SHADER_PARAMETER_VALUE_KIND_TEXTURE) ? TRUE : FALSE);
		}
		case EEditorShaderResourceViewKindType::EDITOR_SHADER_RESOURCE_VIEW_SAMPLER:
		{
			return ((Kind == EShaderParameterValueKindType::SHADER_PARAMETER_VALUE_KIND_SAMPLER) ? TRUE : FALSE);
		}
		case EEditorShaderResourceViewKindType::EDITOR_SHADER_RESOURCE_VIEW_BUFFER:
		{
			if (InResource.bIsRW != FALSE)
			{
				return ((Kind == EShaderParameterValueKindType::SHADER_PARAMETER_VALUE_KIND_UAV) ? TRUE : FALSE);
			}
			return ((Kind == EShaderParameterValueKindType::SHADER_PARAMETER_VALUE_KIND_BUFFER) ? TRUE : FALSE);
		}
		default:
		{
			break;
		}
		}
		return FALSE;
	}

	static BOOL32 ResourceValueIsBound(const EShaderParameterValue& InValue, const FEditorShaderResourceView& InResource)
	{
		switch (InResource.Kind)
		{
		case EEditorShaderResourceViewKindType::EDITOR_SHADER_RESOURCE_VIEW_TEXTURE:
		{
			if (InResource.bIsRW != FALSE)
			{
				return (((InValue.TextureUAV != nullptr) || (InValue.Texture != nullptr)) ? TRUE : FALSE);
			}
			return ((InValue.Texture != nullptr) ? TRUE : FALSE);
		}
		case EEditorShaderResourceViewKindType::EDITOR_SHADER_RESOURCE_VIEW_SAMPLER:
		{
			return TRUE;
		}
		case EEditorShaderResourceViewKindType::EDITOR_SHADER_RESOURCE_VIEW_BUFFER:
		{
			return ((InValue.StructuredBuffer != nullptr) ? TRUE : FALSE);
		}
		default:
		{
			break;
		}
		}
		return FALSE;
	}

	static const EShaderParameterValue* FindResourceValue(const EShaderParameterSet& InParameters
		, const FEditorShaderResourceView& InResource)
	{
		for (UINT32 OverrideIndex = 0u, OverrideNum = InParameters.GetOverrideNum(); OverrideIndex < OverrideNum; OverrideIndex++)
		{
			const EShaderParameterOverride* Override = InParameters.GetOverrideByIndex(OverrideIndex);
			if ((!Override) || (Override->FieldName != InResource.Name) || (Override->Value.IsResource() == FALSE))
			{
				continue;
			}
			if (ResourceValueMatches(Override->Value, InResource) != FALSE)
			{
				return &(Override->Value);
			}
		}
		return nullptr;
	}

	static BOOL32 RemoveResourceValue(EShaderParameterSet& InOutParameters, const FEditorShaderResourceView& InResource)
	{
		for (UINT32 OverrideIndex = 0u, OverrideNum = InOutParameters.GetOverrideNum(); OverrideIndex < OverrideNum; OverrideIndex++)
		{
			const EShaderParameterOverride* Override = InOutParameters.GetOverrideByIndex(OverrideIndex);
			if ((!Override) || (Override->FieldName != InResource.Name) || (Override->Value.IsResource() == FALSE))
			{
				continue;
			}
			if (ResourceValueMatches(Override->Value, InResource) != FALSE)
			{
				return InOutParameters.RemoveOverride(Override->BlockName, Override->FieldName);
			}
		}
		return FALSE;
	}

	static const CHAR* GetEditorSamplerFilterName(const EShaderSamplerFilterType InFilter)
	{
		switch (InFilter)
		{
		case EShaderSamplerFilterType::SHADER_SAMPLER_FILTER_POINT:
		{
			return PE_TEXT("Point");
		}
		case EShaderSamplerFilterType::SHADER_SAMPLER_FILTER_MIN_MAG_LINEAR:
		{
			return PE_TEXT("MinMagLinear");
		}
		case EShaderSamplerFilterType::SHADER_SAMPLER_FILTER_MIN_MAG_MIP_LINEAR:
		{
			return PE_TEXT("MinMagMipLinear");
		}
		case EShaderSamplerFilterType::SHADER_SAMPLER_FILTER_ANISOTROPIC:
		{
			return PE_TEXT("Anisotropic");
		}
		default:
		{
			break;
		}
		}
		return PE_TEXT("Unknown");
	}

	static const CHAR* GetEditorSamplerAddressName(const EShaderSamplerAddressModeType InMode)
	{
		switch (InMode)
		{
		case EShaderSamplerAddressModeType::SHADER_SAMPLER_ADDRESS_WRAP:
		{
			return PE_TEXT("Wrap");
		}
		case EShaderSamplerAddressModeType::SHADER_SAMPLER_ADDRESS_MIRROR:
		{
			return PE_TEXT("Mirror");
		}
		case EShaderSamplerAddressModeType::SHADER_SAMPLER_ADDRESS_CLAMP:
		{
			return PE_TEXT("Clamp");
		}
		case EShaderSamplerAddressModeType::SHADER_SAMPLER_ADDRESS_BORDER:
		{
			return PE_TEXT("Border");
		}
		case EShaderSamplerAddressModeType::SHADER_SAMPLER_ADDRESS_MIRROR_ONCE:
		{
			return PE_TEXT("MirrorOnce");
		}
		default:
		{
			break;
		}
		}
		return PE_TEXT("Unknown");
	}

	static void DrawResourceView(EShaderParameterSet& InOutParameters, const FEditorShaderResourceView& InResource
		, const TArray<const EShaderProgram*>& InPrograms)
	{
		ImGui::PushID(*InResource.Name.ToString());
		const EShaderParameterValue* Value = FindResourceValue(InOutParameters, InResource);
		const FEditorTextureSelection* Selection = FindEditorTextureSelection(InOutParameters, InResource.Name);
		const FEditorPendingTextureBind* Pending = FindEditorPendingTextureBind(InOutParameters, InResource.Name);
		EString KindText;
		switch (InResource.Kind)
		{
		case EEditorShaderResourceViewKindType::EDITOR_SHADER_RESOURCE_VIEW_TEXTURE:
		{
			KindText = ((InResource.bIsRW != FALSE) ? EString(PE_TEXT("RWTexture")) : EString(PE_TEXT("Texture")));
			break;
		}
		case EEditorShaderResourceViewKindType::EDITOR_SHADER_RESOURCE_VIEW_SAMPLER:
		{
			KindText = EString(PE_TEXT("Sampler"));
			break;
		}
		case EEditorShaderResourceViewKindType::EDITOR_SHADER_RESOURCE_VIEW_BUFFER:
		{
			KindText = ((InResource.bIsRW != FALSE) ? EString(PE_TEXT("RWBuffer")) : EString(PE_TEXT("Buffer")));
			break;
		}
		default:
		{
			KindText = EString(PE_TEXT("Resource"));
			break;
		}
		}
		const BOOL32 bBound = (((Value != nullptr) && (ResourceValueIsBound(*Value, InResource) != FALSE)) ? TRUE : FALSE);
		EString StatusText;
		if (InResource.Kind == EEditorShaderResourceViewKindType::EDITOR_SHADER_RESOURCE_VIEW_TEXTURE)
		{
			if (Pending)
			{
				StatusText = EString(PE_TEXT("loading: ")) + Pending->AssetName;
			}
			else if (Selection)
			{
				StatusText = Selection->AssetName;
			}
			else if (bBound != FALSE)
			{
				StatusText = EString(PE_TEXT("bound (external)"));
			}
			else
			{
				StatusText = EString(PE_TEXT("not set"));
			}
		}
		else if (InResource.Kind == EEditorShaderResourceViewKindType::EDITOR_SHADER_RESOURCE_VIEW_SAMPLER)
		{
			StatusText = EString(PE_TEXT("engine/pass managed"));
		}
		else if (Value)
		{
			StatusText = ((bBound != FALSE) ? EString(PE_TEXT("bound")) : EString(PE_TEXT("not set")));
		}
		else
		{
			StatusText = EString(PE_TEXT("not set"));
		}
		ImGui::BulletText("%s  %s  slot %u  %s", *InResource.Name.ToString(), *KindText
			, InResource.Slot, *StatusText);
		if (ImGui::IsItemHovered())
		{
			if (InResource.Kind == EEditorShaderResourceViewKindType::EDITOR_SHADER_RESOURCE_VIEW_SAMPLER)
			{
				ImGui::SetTooltip("Filter: %s\nAddress U/V/W: %s / %s / %s\nLOD: %.3f..%.3f (bias %.3f)\nAnisotropy: %u\nBindless: %s\nThe render layer binds engine/pass samplers; this is informational.",
					GetEditorSamplerFilterName(InResource.SamplerDesc.Filter)
					, GetEditorSamplerAddressName(InResource.SamplerDesc.AddressU)
					, GetEditorSamplerAddressName(InResource.SamplerDesc.AddressV)
					, GetEditorSamplerAddressName(InResource.SamplerDesc.AddressW)
					, InResource.SamplerDesc.MinLOD, InResource.SamplerDesc.MaxLOD, InResource.SamplerDesc.LODBias
					, InResource.SamplerDesc.Anisotropy, (InResource.bBindless != FALSE) ? "yes" : "no");
			}
			else
			{
				EString FormatStr;
				if (!MakeShaderFieldFormatString(InResource.Format, FormatStr))
				{
					FormatStr = EString(PE_TEXT("unknown"));
				}
				ImGui::SetTooltip("Format: %s\nBindless: %s\nSampler: %s", *FormatStr
					, (InResource.bBindless != FALSE) ? "yes" : "no"
					, (InResource.SamplerName.IsValid() != FALSE) ? *InResource.SamplerName.ToString() : "none");
			}
		}
		if (InResource.Kind == EEditorShaderResourceViewKindType::EDITOR_SHADER_RESOURCE_VIEW_TEXTURE)
		{
			if (IsEditorTexturePickable(InResource.TextureType) != FALSE)
			{
				ImGui::SameLine();
				if (ImGui::SmallButton("Select"))
				{
					OpenEditorTexturePicker();
				}
				if (ImGui::BeginPopup("TexturePicker"))
				{
					DrawEditorTexturePicker(InOutParameters, InResource);
					ImGui::EndPopup();
				}
			}
			else
			{
				ImGui::SameLine();
				ImGui::TextDisabled("(unsupported texture type)");
			}
			if ((Value) || (Selection) || (Pending))
			{
				ImGui::SameLine();
				if (ImGui::SmallButton("Reset"))
				{
					RemoveResourceValue(InOutParameters, InResource);
					RemoveEditorTextureSelection(InOutParameters, InResource.Name);
					RemoveEditorPendingTexture(InOutParameters, InResource.Name);
				}
			}
		}
		// Samplers are engine or pass managed, and buffers belong to their pass: both are
		// informational here. Only textures are edited by this panel.
		DrawProgramUsageTag(InResource.ProgramIndices, InPrograms);
		ImGui::PopID();
	}

	// ---------------------------------------------------------------------------
	// Sections
	// ---------------------------------------------------------------------------

	static void DrawBlockSection(EShaderParameterSet& InOutParameters, const FEditorShaderSourceView& InView
		, const TArray<const EShaderProgram*>& InPrograms
		, const BOOL32 InUseSection, const BOOL32 InShared, const UINT32 InProgramIndex)
	{
		for (UINT32 BlockIndex = 0u, BlockNum = InView.Blocks.Num<UINT32>(); BlockIndex < BlockNum; BlockIndex++)
		{
			const FEditorShaderParameterBlockView& Block = InView.Blocks[BlockIndex];
			UINT32 VisibleStageMask = 0u;
			BOOL32 bHasVisibleField = FALSE;
			for (UINT32 FieldIndex = 0u, FieldNum = Block.Fields.Num<UINT32>(); FieldIndex < FieldNum; FieldIndex++)
			{
				const FEditorShaderParameterFieldView& FieldView = Block.Fields[FieldIndex];
				if ((InUseSection != FALSE) && (FieldMatchesSection(FieldView, InShared, InProgramIndex) == FALSE))
				{
					continue;
				}
				VisibleStageMask |= FieldView.StageMask;
				bHasVisibleField = TRUE;
			}
			if (bHasVisibleField == FALSE)
			{
				continue;
			}
			EString BlockLabel = Block.BlockName.ToString();
			EString StageNames;
			BuildStageMaskString(VisibleStageMask, StageNames);
			if (StageNames.Length() > 0u)
			{
				BlockLabel += EString(PE_TEXT(" (")) + StageNames + EString(PE_TEXT(")"));
			}
			if (Block.bRootConstant != FALSE)
			{
				BlockLabel += EString(PE_TEXT(" [RootConstant]"));
			}
			const BOOL32 bOpen = ImGui::TreeNodeEx(*BlockLabel, ImGuiTreeNodeFlags_DefaultOpen);
			if (!bOpen)
			{
				continue;
			}
			for (UINT32 FieldIndex = 0u, FieldNum = Block.Fields.Num<UINT32>(); FieldIndex < FieldNum; FieldIndex++)
			{
				const FEditorShaderParameterFieldView& FieldView = Block.Fields[FieldIndex];
				if ((InUseSection != FALSE) && (FieldMatchesSection(FieldView, InShared, InProgramIndex) == FALSE))
				{
					continue;
				}
				DrawFieldView(InOutParameters, FieldView, InPrograms);
			}
			ImGui::TreePop();
		}
	}

	static void DrawResourceGroup(EShaderParameterSet& InOutParameters, const TArray<FEditorShaderResourceView>& InResources
		, const TArray<const EShaderProgram*>& InPrograms
		, const CHAR* InGroupName, const BOOL32 InUseSection, const BOOL32 InShared, const UINT32 InProgramIndex)
	{
		UINT32 VisibleNum = 0u;
		for (UINT32 Index = 0u, Num = InResources.Num<UINT32>(); Index < Num; Index++)
		{
			if ((InUseSection == FALSE) || (ResourceMatchesSection(InResources[Index], InShared, InProgramIndex) != FALSE))
			{
				VisibleNum++;
			}
		}
		if (VisibleNum == 0u)
		{
			return;
		}
		EString GroupLabel = EString(InGroupName) + EString(PE_TEXT(" (")) + ToString(VisibleNum) + EString(PE_TEXT(")"));
		if (!ImGui::TreeNodeEx(*GroupLabel))
		{
			return;
		}
		for (UINT32 Index = 0u, Num = InResources.Num<UINT32>(); Index < Num; Index++)
		{
			if ((InUseSection != FALSE) && (ResourceMatchesSection(InResources[Index], InShared, InProgramIndex) == FALSE))
			{
				continue;
			}
			DrawResourceView(InOutParameters, InResources[Index], InPrograms);
		}
		ImGui::TreePop();
	}

	static void DrawResourceSections(EShaderParameterSet& InOutParameters, const FEditorShaderSourceView& InView
		, const TArray<const EShaderProgram*>& InPrograms
		, const BOOL32 InUseSection, const BOOL32 InShared, const UINT32 InProgramIndex)
	{
		DrawResourceGroup(InOutParameters, InView.Textures, InPrograms, PE_TEXT("Textures"), InUseSection, InShared, InProgramIndex);
		DrawResourceGroup(InOutParameters, InView.Samplers, InPrograms, PE_TEXT("Samplers"), InUseSection, InShared, InProgramIndex);
		DrawResourceGroup(InOutParameters, InView.Buffers, InPrograms, PE_TEXT("Buffers"), InUseSection, InShared, InProgramIndex);
	}

	static void DrawSource(const FEditorShaderParameterSource& InSource, const FEditorShaderSourceView& InView)
	{
		ImGui::PushID(InSource.Parameters);
		EString SourceLabel = InSource.DisplayName;
		if (InSource.Instance)
		{
			SourceLabel += EString(PE_TEXT(" - ")) + GetShaderInstanceDisplayName(InSource.Instance);
			if (InSource.Instance->GetVariantName().IsValid() != FALSE)
			{
				SourceLabel += EString(PE_TEXT(" / ")) + InSource.Instance->GetVariantName().ToString();
			}
		}
		else if (InSource.Programs.Num<UINT32>() > 1u)
		{
			SourceLabel += EString(PE_TEXT(" - ")) + ToString(InSource.Programs.Num<UINT32>()) + EString(PE_TEXT(" programs"));
		}
		const BOOL32 bOpen = ImGui::TreeNodeEx(*SourceLabel, ImGuiTreeNodeFlags_DefaultOpen);
		if (!bOpen)
		{
			ImGui::PopID();
			return;
		}
		if (InSource.Programs.Num<UINT32>() <= 1u)
		{
			if ((InSource.Programs.Num<UINT32>() == 1u) && (InSource.Programs[0]))
			{
				const EShaderProgram* Program = InSource.Programs[0];
				EString ProgramLabel = Program->GetShaderName().ToString();
				if (Program->GetVariantName().IsValid() != FALSE)
				{
					ProgramLabel += EString(PE_TEXT(" / ")) + Program->GetVariantName().ToString();
				}
				ImGui::TextDisabled("Program: %s", *ProgramLabel);
			}
			DrawBlockSection(*InSource.Parameters, InView, InSource.Programs, FALSE, FALSE, 0u);
			DrawResourceSections(*InSource.Parameters, InView, InSource.Programs, FALSE, FALSE, 0u);
		}
		else
		{
			if (SourceHasSharedParameters(InView) != FALSE)
			{
				ImGui::PushID("Shared");
				if (ImGui::TreeNodeEx("Shared Parameters", ImGuiTreeNodeFlags_DefaultOpen))
				{
					DrawBlockSection(*InSource.Parameters, InView, InSource.Programs, TRUE, TRUE, 0u);
					DrawResourceSections(*InSource.Parameters, InView, InSource.Programs, TRUE, TRUE, 0u);
					ImGui::TreePop();
				}
				ImGui::PopID();
			}
			for (UINT32 ProgramIndex = 0u, ProgramNum = InSource.Programs.Num<UINT32>(); ProgramIndex < ProgramNum; ProgramIndex++)
			{
				if (SourceHasExclusiveParameters(InView, ProgramIndex) == FALSE)
				{
					continue;
				}
				const EShaderProgram* Program = InSource.Programs[ProgramIndex];
				EString ProgramLabel = ((Program) ? Program->GetShaderName().ToString() : EString(PE_TEXT("<missing>")));
				ProgramLabel += EString(PE_TEXT(" (program only)"));
				ImGui::PushID(static_cast<int>(ProgramIndex));
				if (ImGui::TreeNodeEx(*ProgramLabel, ImGuiTreeNodeFlags_DefaultOpen))
				{
					DrawBlockSection(*InSource.Parameters, InView, InSource.Programs, TRUE, FALSE, ProgramIndex);
					DrawResourceSections(*InSource.Parameters, InView, InSource.Programs, TRUE, FALSE, ProgramIndex);
					ImGui::TreePop();
				}
				ImGui::PopID();
			}
		}
		ImGui::TreePop();
		ImGui::PopID();
	}

	// ---------------------------------------------------------------------------
	// Public entry points
	// ---------------------------------------------------------------------------

	FEditorShaderParameterSource MakeEditorShaderParameterSource(const EShaderInstance& InInstance, const EString& InDisplayName)
	{
		FEditorShaderParameterSource Source;
		Source.DisplayName = InDisplayName;
		Source.Parameters = const_cast<EShaderParameterSet*>(&(InInstance.GetParameters()));
		Source.Instance = &InInstance;
		// The asset owns the program. Looking it up avoids resolving the instance's program on
		// the game thread while the render thread may be using it.
		const EShaderAsset* Asset = InInstance.GetAsset();
		if (Asset)
		{
			const EShaderProgram* Program = Asset->FindProgram(InInstance.GetVariantName());
			if (Program)
			{
				Source.Programs.Add(Program);
			}
		}
		return Source;
	}

	void AddEditorShaderInstanceSource(TArray<FEditorShaderParameterSource>& InOutSources
		, const EShaderInstance& InInstance, const EString& InDisplayName)
	{
		for (UINT32 Index = 0u, Num = InOutSources.Num<UINT32>(); Index < Num; Index++)
		{
			if (InOutSources[Index].Instance == &InInstance)
			{
				return;
			}
		}
		InOutSources.Add(MakeEditorShaderParameterSource(InInstance, InDisplayName));
	}

	void DrawEditorShaderParameterSection(const PActorComponent& InComponent)
	{
		// Finish texture selections made in an earlier frame. The load is asked for once per
		// frame until the asset and its render resource exist.
		ProcessEditorTextureBinds();
		TArray<FEditorShaderParameterSource> Sources;
		InComponent.CollectEditorShaderParameters(Sources);
		if (Sources.Num<UINT32>() == 0u)
		{
			return;
		}

		TArray<FEditorShaderParameterSource> VisibleSources;
		TArray<FEditorShaderSourceView> VisibleViews;
		for (UINT32 SourceIndex = 0u, SourceNum = Sources.Num<UINT32>(); SourceIndex < SourceNum; SourceIndex++)
		{
			const FEditorShaderParameterSource& Source = Sources[SourceIndex];
			if ((!Source.Parameters) || (Source.Programs.Num<UINT32>() == 0u))
			{
				continue;
			}
			BOOL32 bDuplicate = FALSE;
			for (UINT32 ExistingIndex = 0u, ExistingNum = VisibleSources.Num<UINT32>(); ExistingIndex < ExistingNum; ExistingIndex++)
			{
				if (VisibleSources[ExistingIndex].Parameters == Source.Parameters)
				{
					bDuplicate = TRUE;
					break;
				}
			}
			if (bDuplicate != FALSE)
			{
				continue;
			}
			FEditorShaderSourceView View;
			BuildSourceView(Source, View);
			if (SourceHasExposedParameters(View) == FALSE)
			{
				continue;
			}
			VisibleSources.Add(Source);
			VisibleViews.Add(View);
		}
		if (VisibleSources.Num<UINT32>() == 0u)
		{
			return;
		}

		if (ImGui::TreeNodeEx("Shader Parameters", ImGuiTreeNodeFlags_DefaultOpen))
		{
			for (UINT32 SourceIndex = 0u, SourceNum = VisibleSources.Num<UINT32>(); SourceIndex < SourceNum; SourceIndex++)
			{
				DrawSource(VisibleSources[SourceIndex], VisibleViews[SourceIndex]);
			}
			ImGui::TreePop();
		}
	}

}	// namespace PigeonEngine

#endif	// ENGINE_EDITOR_ONLY
