#include <CoreMinimal.h>
#include "../../../EngineThirdParty/JoltPhysics/Headers/JoltPhysicsLayer.h"
#include "../../../EngineThirdParty/JoltPhysics/Headers/PhysicsUtility.h"
#include <PigeonBase/Object/Component/Physics/TriggerComponent.h>
#include <PigeonBase/Object/Component/Primitive/MeshComponent.h>
#include <PigeonBase/Object/Component/Navigation/NavObstacleComponent.h>
#include <PigeonBase/Object/Component/Water/WaterBodyTypes.h>
#include <Navigation/NavigationTypes.h>
#include <Animation/Core/AnimationTypes.h>
#include "EnumRegistry.h"

namespace PigeonEngine
{
	/*
	* On-disk names for the built-in enums that component properties expose. The names are
	* the enum identifiers, so a file stays readable and inserting a value never shifts an
	* existing entry.
	*/
	static void RegisterBuiltInEnums()
	{
		RegisterEnumType<EMobilityType>(PE_TEXT("EMobilityType"), {
			{ static_cast<INT32>(EMobilityType::EMT_STATIC),  EString(PE_TEXT("EMT_STATIC")) },
			{ static_cast<INT32>(EMobilityType::EMT_DYNAMIC), EString(PE_TEXT("EMT_DYNAMIC")) },
			{ static_cast<INT32>(EMobilityType::EMT_STATION), EString(PE_TEXT("EMT_STATION")) },
		});

		RegisterEnumType<PhysicsUtility::EMotionType>(PE_TEXT("PhysicsUtility::EMotionType"), {
			{ static_cast<INT32>(PhysicsUtility::EMotionType::Static),    EString(PE_TEXT("Static")) },
			{ static_cast<INT32>(PhysicsUtility::EMotionType::Kinematic), EString(PE_TEXT("Kinematic")) },
			{ static_cast<INT32>(PhysicsUtility::EMotionType::Dynamic),   EString(PE_TEXT("Dynamic")) },
		});

		// FPhysicsObjectLayer is a wrapper class, so its values are registered under the
		// class hash and looked up through GetValue()/the constructor.
		RegisterEnumType<FPhysicsObjectLayer>(PE_TEXT("FPhysicsObjectLayer"), {
			{ 0, EString(PE_TEXT("NON_MOVING")) },
			{ 1, EString(PE_TEXT("MOVING")) },
			{ 2, EString(PE_TEXT("SENSOR")) },
			{ 3, EString(PE_TEXT("QUERY_ONLY")) },
		});

		RegisterEnumType<ETriggerBackendType>(PE_TEXT("ETriggerBackendType"), {
			{ static_cast<INT32>(ETriggerBackendType::QUERY),  EString(PE_TEXT("QUERY")) },
			{ static_cast<INT32>(ETriggerBackendType::SENSOR), EString(PE_TEXT("SENSOR")) },
		});

		RegisterEnumType<ENavigationObstacleShapeType>(PE_TEXT("ENavigationObstacleShapeType"), {
			{ static_cast<INT32>(NAVIGATION_OBSTACLE_CYLINDER), EString(PE_TEXT("CYLINDER")) },
			{ static_cast<INT32>(NAVIGATION_OBSTACLE_BOX),      EString(PE_TEXT("BOX")) },
		});

		// The enum is a bit mask in the query filter, but a mesh carries one class, so only the
		// single bits are offerable values.
		RegisterEnumType<ENavigationAreaFlagType>(PE_TEXT("ENavigationAreaFlagType"), {
			{ static_cast<INT32>(NAVIGATION_AREA_GROUND), EString(PE_TEXT("GROUND")) },
			{ static_cast<INT32>(NAVIGATION_AREA_WATER),  EString(PE_TEXT("WATER")) },
			{ static_cast<INT32>(NAVIGATION_AREA_DOOR),   EString(PE_TEXT("DOOR")) },
			{ static_cast<INT32>(NAVIGATION_AREA_JUMP),   EString(PE_TEXT("JUMP")) },
		});

		RegisterEnumType<EWaterGroundType>(PE_TEXT("EWaterGroundType"), {
			{ static_cast<INT32>(EWaterGroundType::WATER_GROUND_FLAT),       EString(PE_TEXT("FLAT")) },
			{ static_cast<INT32>(EWaterGroundType::WATER_GROUND_CAPTURED),   EString(PE_TEXT("CAPTURED")) },
			{ static_cast<INT32>(EWaterGroundType::WATER_GROUND_HEIGHT_MAP), EString(PE_TEXT("HEIGHT_MAP")) },
		});

		RegisterEnumType<EWaterModifierType>(PE_TEXT("EWaterModifierType"), {
			{ static_cast<INT32>(EWaterModifierType::WATER_MODIFIER_INLET),     EString(PE_TEXT("INLET")) },
			{ static_cast<INT32>(EWaterModifierType::WATER_MODIFIER_OUTLET),    EString(PE_TEXT("OUTLET")) },
			{ static_cast<INT32>(EWaterModifierType::WATER_MODIFIER_WHIRLPOOL), EString(PE_TEXT("WHIRLPOOL")) },
			{ static_cast<INT32>(EWaterModifierType::WATER_MODIFIER_IMPULSE),   EString(PE_TEXT("IMPULSE")) },
		});

		RegisterEnumType<EWaterModifierModeType>(PE_TEXT("EWaterModifierModeType"), {
			{ static_cast<INT32>(EWaterModifierModeType::WATER_MODIFIER_MODE_ADD),    EString(PE_TEXT("ADD")) },
			{ static_cast<INT32>(EWaterModifierModeType::WATER_MODIFIER_MODE_SET),    EString(PE_TEXT("SET")) },
			{ static_cast<INT32>(EWaterModifierModeType::WATER_MODIFIER_MODE_ADJUST), EString(PE_TEXT("ADJUST")) },
			{ static_cast<INT32>(EWaterModifierModeType::WATER_MODIFIER_MODE_MIN),    EString(PE_TEXT("MIN")) },
			{ static_cast<INT32>(EWaterModifierModeType::WATER_MODIFIER_MODE_MAX),    EString(PE_TEXT("MAX")) },
		});

		RegisterEnumType<EAnimationLoopMode>(PE_TEXT("EAnimationLoopMode"), {
			{ static_cast<INT32>(ANIMATION_LOOP_ONCE),     EString(PE_TEXT("ONCE")) },
			{ static_cast<INT32>(ANIMATION_LOOP_REPEAT),   EString(PE_TEXT("REPEAT")) },
			{ static_cast<INT32>(ANIMATION_LOOP_PINGPONG), EString(PE_TEXT("PINGPONG")) },
			{ static_cast<INT32>(ANIMATION_LOOP_CLAMP),    EString(PE_TEXT("CLAMP")) },
		});

		RegisterEnumType<EMaterialParameterOverrideKindType>(PE_TEXT("EMaterialParameterOverrideKindType"), {
			{ static_cast<INT32>(EMaterialParameterOverrideKindType::SCALAR),  EString(PE_TEXT("SCALAR")) },
			{ static_cast<INT32>(EMaterialParameterOverrideKindType::VECTOR),  EString(PE_TEXT("VECTOR")) },
			{ static_cast<INT32>(EMaterialParameterOverrideKindType::TEXTURE), EString(PE_TEXT("TEXTURE")) },
		});
	}

	PE_REGISTER_CLASS_TYPE(&RegisterBuiltInEnums);
}
