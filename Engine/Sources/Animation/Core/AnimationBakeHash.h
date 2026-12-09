#pragma once

#include <CoreMinimal.h>
#include <cstring>

namespace PigeonEngine
{

	/*
	* Small FNV-1a helpers shared by the editor/runtime bake fingerprints. The hash only
	* covers stable content (strings, clip ids, options); resource addresses are mixed by
	* callers that use the hash for an in-process cache only.
	*/
	namespace EAnimationBakeHash
	{
		constexpr UINT64 OffsetBasis = 14695981039346656037ull;
		constexpr UINT64 Prime = 1099511628211ull;

		inline void HashBytes(UINT64& InOutHash, const void* InData, SIZE_T InSize)
		{
			const UINT8* Bytes = static_cast<const UINT8*>(InData);
			for (SIZE_T Index = 0u; Index < InSize; Index++)
			{
				InOutHash ^= static_cast<UINT64>(Bytes[Index]);
				InOutHash *= Prime;
			}
		}

		inline void HashString(UINT64& InOutHash, const EString& InText)
		{
			// Length-prefix variable-length strings so "ab"+"c" cannot collide with
			// "a"+"bc" when several fields are hashed back to back.
			const UINT32 Length = static_cast<UINT32>(InText.Length());
			HashBytes(InOutHash, &Length, sizeof(Length));
			HashBytes(InOutHash, *InText, static_cast<SIZE_T>(Length));
		}

		inline void HashU32(UINT64& InOutHash, UINT32 InValue)
		{
			HashBytes(InOutHash, &InValue, sizeof(InValue));
		}

		inline void HashU64(UINT64& InOutHash, UINT64 InValue)
		{
			HashBytes(InOutHash, &InValue, sizeof(InValue));
		}

		inline void HashFloat(UINT64& InOutHash, FLOAT InValue)
		{
			UINT32 Bits = 0u;
			std::memcpy(&Bits, &InValue, sizeof(Bits));
			HashU32(InOutHash, Bits);
		}

		inline void HashVector3(UINT64& InOutHash, const Vector3& InValue)
		{
			HashFloat(InOutHash, InValue.x);
			HashFloat(InOutHash, InValue.y);
			HashFloat(InOutHash, InValue.z);
		}

		inline void HashQuaternion(UINT64& InOutHash, const Quaternion& InValue)
		{
			HashFloat(InOutHash, InValue.x);
			HashFloat(InOutHash, InValue.y);
			HashFloat(InOutHash, InValue.z);
			HashFloat(InOutHash, InValue.w);
		}
	}

}
