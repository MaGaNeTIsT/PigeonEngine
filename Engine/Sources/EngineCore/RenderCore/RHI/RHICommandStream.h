#pragma once

#include <CoreMinimal.h>
#include <new>

namespace PigeonEngine
{

	/*
	* Bytes one recorder hands to the RHI thread.
	*
	* A stream is a flat array of packets. Every packet starts on an eight byte boundary and
	* begins with FRHICommandHeader; its payload follows at RHI_COMMAND_HEADER_SIZE bytes.
	* Header::Size is the whole packet, so a replay walks the stream by adding it.
	*
	* A stream belongs to one (frame slot, recorder) pair. The render thread writes it and the
	* RHI thread reads it later, so it is reset only after that slot's GPU work retired.
	* Payloads are plain data: values, native handles and resource pointers whose lifetime the
	* frame slot already covers. The blob area carries variable length payloads such as debug
	* names; its offsets are resolved against the same stream.
	*/
	PE_CONSTEXPR_STATIC UINT32 RHI_COMMAND_HEADER_SIZE	= 8u;
	PE_CONSTEXPR_STATIC UINT32 RHI_COMMAND_ALIGNMENT	= 8u;
	// Header::Size is sixteen bits, so one packet cannot exceed this. Every command in the
	// back-ends today is far smaller; the check exists to catch a new one that is not.
	PE_CONSTEXPR_STATIC UINT32 RHI_COMMAND_MAX_PACKET	= 65528u;

	struct FRHICommandHeader
	{
		UINT16	Type		= 0u;
		UINT16	Size		= 0u;
		UINT32	Reserved	= 0u;
	};

	class RRHICommandStream final
	{
	public:
		void				Reset() noexcept;
		PE_NODISCARD BOOL8	IsEmpty() const noexcept;
		PE_NODISCARD UINT32	GetSize() const noexcept;
		PE_NODISCARD UINT32	GetCommandNum() const noexcept;

		// Appends one packet and returns its payload slot, value initialized. The caller fills
		// the returned structure; the stream does not interpret it.
		template<typename _TPayloadType>
		PE_NODISCARD _TPayloadType& Push(const UINT16 InType)
		{
			static_assert(sizeof(_TPayloadType) + RHI_COMMAND_HEADER_SIZE <= RHI_COMMAND_MAX_PACKET, "one command does not fit a stream packet");
			_TPayloadType* Payload = reinterpret_cast<_TPayloadType*>(PushRaw(InType, static_cast<UINT32>(sizeof(_TPayloadType))));
			return (*(new (static_cast<void*>(Payload)) _TPayloadType()));
		}

		// Appends a packet with a payload the caller writes itself.
		PE_NODISCARD UINT8*	PushRaw(UINT16 InType, UINT32 InPayloadSize);

		// Appends a packet that carries nothing but its type.
		void				PushEmpty(UINT16 InType);

		// Appends bytes to the variable length area and returns their offset. A packet stores
		// that offset instead of a pointer, because the stream is copied nowhere and the blob
		// may be reallocated while it grows.
		UINT32				AppendBlob(const void* InData, UINT32 InSize);

	public:
		PE_NODISCARD const UINT8*	GetData() const noexcept { return Packets.GetData(); }
		PE_NODISCARD const UINT8*	GetBlobData() const noexcept { return Blob.GetData(); }
		PE_NODISCARD UINT32			GetBlobSize() const noexcept { return Blob.Num<UINT32>(); }

	public:
		RRHICommandStream() noexcept = default;
		RRHICommandStream(const RRHICommandStream&) = delete;
		RRHICommandStream(RRHICommandStream&&) = delete;
		RRHICommandStream& operator=(const RRHICommandStream&) = delete;
		RRHICommandStream& operator=(RRHICommandStream&&) = delete;

	private:
		TArray<UINT8>	Packets;
		TArray<UINT8>	Blob;
		UINT32			CommandNum = 0u;
	};

}	// namespace PigeonEngine
