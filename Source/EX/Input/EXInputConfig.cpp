// EX 输入层 — 配置查表
#include "Input/EXInputConfig.h"

#include "InputAction.h"

const UInputAction* UEXInputConfig::FindActionForTag(const FGameplayTag& InputTag) const
{
	if (!InputTag.IsValid())
	{
		return nullptr;
	}

	for (const FEXInputActionEntry& Entry : Actions)
	{
		if (Entry.InputTag == InputTag && Entry.InputAction)
		{
			return Entry.InputAction;
		}
	}

	return nullptr;
}

FGameplayTag UEXInputConfig::FindTagForAction(const UInputAction* Action) const
{
	if (!Action)
	{
		return FGameplayTag();
	}

	for (const FEXInputActionEntry& Entry : Actions)
	{
		if (Entry.InputAction == Action && Entry.InputTag.IsValid())
		{
			return Entry.InputTag;
		}
	}

	return FGameplayTag();
}

void UEXInputConfig::FindAllActionsForTag(const FGameplayTag& InputTag, TArray<const UInputAction*>& OutActions) const
{
	OutActions.Reset();

	if (!InputTag.IsValid())
	{
		return;
	}

	for (const FEXInputActionEntry& Entry : Actions)
	{
		if (Entry.InputTag == InputTag && Entry.InputAction)
		{
			OutActions.Add(Entry.InputAction);
		}
	}
}
