#include <Animation/Runtime/AnimationNotify.h>

#include <Development/EditorLogManager.h>
#include <MultiThread/Mutex.h>

namespace PigeonEngine
{

	namespace
	{
		struct FNotifyRegistryEntry
		{
			EAnimNotifyRegistry::EAnimNotifyFactory	Factory;
			BOOL32									bIsState = FALSE;
		};

		TMap<EString, FNotifyRegistryEntry>& GetNotifyRegistry()
		{
			// Function-local so registration order between translation units is not a problem.
			static TMap<EString, FNotifyRegistryEntry> Registry;
			return Registry;
		}

		EMutex& GetNotifyRegistryMutex()
		{
			// Registration happens during static initialization; queries can come from a
			// background asset load, so the table is guarded.
			static EMutex RegistryMutex;
			return RegistryMutex;
		}

		/*
		* The default notify is a log line. It exists so the editor has something selectable
		* and the runtime path can be exercised before game-specific notify classes are added.
		*/
		class EAnimNotify_Log final : public EAnimNotify
		{
		public:
			virtual void Notify(EAnimInstance& InAnimInstance, const FAnimNotifyEvent& InEvent) override
			{
				(void)InAnimInstance;
				PE_LOG_LOG(EString("AnimNotify '") + InEvent.NotifyName
					+ EString("' at ") + ToString(InEvent.Time) + EString("s."));
			}
		};

		/*
		* Default state notify used for authoring and for exercising Begin/End before
		* game-specific windows exist. Tick is intentionally silent: logging every frame
		* would drown the log, and Begin/End already prove the active range.
		*/
		class EAnimNotifyState_Log final : public EAnimNotifyState
		{
		public:
			virtual void NotifyBegin(EAnimInstance& InAnimInstance, const FAnimNotifyEvent& InEvent) override
			{
				(void)InAnimInstance;
				PE_LOG_LOG(EString("AnimNotifyState '") + InEvent.NotifyName
					+ EString("' begin at ") + ToString(InEvent.Time) + EString("s."));
			}
			virtual void NotifyEnd(EAnimInstance& InAnimInstance, const FAnimNotifyEvent& InEvent) override
			{
				(void)InAnimInstance;
				PE_LOG_LOG(EString("AnimNotifyState '") + InEvent.NotifyName + EString("' end."));
			}
		};

		BOOL32 RegisterDefaultNotifies()
		{
			EAnimNotifyRegistry::Register(EString("Log"), []() -> EAnimNotify*
				{
					return new EAnimNotify_Log();
				}, FALSE);
			EAnimNotifyRegistry::Register(EString("LogState"), []() -> EAnimNotify*
				{
					return new EAnimNotifyState_Log();
				}, TRUE);
			return TRUE;
		}

		[[maybe_unused]] const BOOL32 GDefaultNotifiesRegistered = RegisterDefaultNotifies();
	}

	void FAnimNotifyEvent::Compile()
	{
		if (CachedNotify)
		{
			return;
		}
		if (NotifyClassName.Length() <= 0u)
		{
			return;
		}
		CachedNotify = EAnimNotifyRegistry::Create(NotifyClassName);
		if (!CachedNotify)
		{
			PE_LOG_WARN(EString("AnimNotify '") + NotifyName + EString("' uses unregistered class '")
				+ NotifyClassName + EString("'."));
			return;
		}
		if (bIsState != CachedNotify->IsStateNotify())
		{
			// Mixing the two kinds would make the event silently do nothing (a state event
			// with an instant class never gets Begin, or an instant event with a state class
			// has no Notify implementation). Reject it at compile time instead.
			PE_LOG_WARN(EString("AnimNotify '") + NotifyName + EString("' class '")
				+ NotifyClassName + EString("' is ") + (bIsState ? EString("not a state notify.") : EString("a state notify but the event is instant.")));
			CachedNotify.reset();
		}
	}

	void FAnimNotifyEvent::ResetCompiledNotify()
	{
		CachedNotify.reset();
	}

	BOOL32 EAnimNotifyRegistry::Register(const EString& InClassName, EAnimNotifyFactory InFactory
		, BOOL32 bInIsState)
	{
		if ((InClassName.Length() <= 0u) || (!InFactory))
		{
			return FALSE;
		}
		EScopedLock Lock(GetNotifyRegistryMutex());
		TMap<EString, FNotifyRegistryEntry>& Registry = GetNotifyRegistry();
		if (Registry.ContainsKey(InClassName))
		{
			return FALSE;
		}
		FNotifyRegistryEntry Entry;
		Entry.Factory = InFactory;
		Entry.bIsState = bInIsState;
		Registry.Add(InClassName, Entry);
		return TRUE;
	}

	TSharedPtr<EAnimNotify> EAnimNotifyRegistry::Create(const EString& InClassName)
	{
		EAnimNotifyFactory Factory;
		{
			EScopedLock Lock(GetNotifyRegistryMutex());
			TMap<EString, FNotifyRegistryEntry>& Registry = GetNotifyRegistry();
			FNotifyRegistryEntry* Entry = Registry.FindValueAsPtr(InClassName);
			if ((!Entry) || (!Entry->Factory))
			{
				return nullptr;
			}
			Factory = Entry->Factory;
		}
		// Construct outside the lock: a factory may register another class.
		return TSharedPtr<EAnimNotify>(Factory());
	}

	BOOL32 EAnimNotifyRegistry::IsStateClass(const EString& InClassName, BOOL32& bOutIsState)
	{
		EScopedLock Lock(GetNotifyRegistryMutex());
		TMap<EString, FNotifyRegistryEntry>& Registry = GetNotifyRegistry();
		const FNotifyRegistryEntry* Entry = Registry.FindValueAsPtr(InClassName);
		if ((!Entry) || (!Entry->Factory))
		{
			return FALSE;
		}
		// The class flag is stored at registration, so a state-kind query no longer allocates
		// and destroys a notify object.
		bOutIsState = Entry->bIsState;
		return TRUE;
	}

	TArray<EString> EAnimNotifyRegistry::GetRegisteredClassNames()
	{
		EScopedLock Lock(GetNotifyRegistryMutex());
		TArray<EString> Result;
		TMap<EString, FNotifyRegistryEntry>& Registry = GetNotifyRegistry();
		for (TMap<EString, FNotifyRegistryEntry>::TIterator It = Registry.Begin(); It != Registry.End(); It++)
		{
			Result.Add(It->first);
		}
		return Result;
	}

}
