#include "RHICommandStream.h"

namespace PigeonEngine
{

	void RRHICommandStream::Reset() noexcept
	{
		Packets.Reset();
		Blob.Reset();
		CommandNum = 0u;
	}

	BOOL8 RRHICommandStream::IsEmpty() const noexcept
	{
		return Packets.IsEmpty();
	}

	UINT32 RRHICommandStream::GetSize() const noexcept
	{
		return Packets.Num<UINT32>();
	}

	UINT32 RRHICommandStream::GetCommandNum() const noexcept
	{
		return CommandNum;
	}

	UINT8* RRHICommandStream::PushRaw(const UINT16 InType, const UINT32 InPayloadSize)
	{
		const UINT32 AlignedPayloadSize = (InPayloadSize + (RHI_COMMAND_ALIGNMENT - 1u)) & ~(RHI_COMMAND_ALIGNMENT - 1u);
		const UINT32 PacketSize = static_cast<UINT32>(RHI_COMMAND_HEADER_SIZE) + AlignedPayloadSize;
		PE_CHECK((ENGINE_RENDER_CORE_ERROR),
			(PE_TEXT("A command does not fit the frame's command stream.")),
			(PacketSize <= RHI_COMMAND_MAX_PACKET));
		if (PacketSize > RHI_COMMAND_MAX_PACKET)
		{
			return nullptr;
		}

		const UINT32 PacketOffset = Packets.Num<UINT32>();
		Packets.SetNum(PacketOffset + PacketSize);
		UINT8* PacketData = Packets.GetData() + PacketOffset;

		FRHICommandHeader* Header = reinterpret_cast<FRHICommandHeader*>(PacketData);
		Header->Type     = InType;
		Header->Size     = static_cast<UINT16>(PacketSize);
		Header->Reserved = 0u;
		CommandNum++;

		return (PacketData + RHI_COMMAND_HEADER_SIZE);
	}

	void RRHICommandStream::PushEmpty(const UINT16 InType)
	{
		(void)PushRaw(InType, 0u);
	}

	UINT32 RRHICommandStream::AppendBlob(const void* InData, const UINT32 InSize)
	{
		if ((!InData) || (InSize == 0u))
		{
			return 0u;
		}
		const UINT32 BlobOffset = Blob.Num<UINT32>();
		Blob.SetNum(BlobOffset + InSize);
		EMemory::Memcpy(Blob.GetData() + BlobOffset, InData, InSize);
		return BlobOffset;
	}

}	// namespace PigeonEngine
