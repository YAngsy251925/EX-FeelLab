// Copyright Epic Games, Inc. All Rights Reserved.

#include "GameModes/EXGameState.h"

#include "GameModes/EXExperienceManagerComponent.h"

AEXGameState::AEXGameState()
{
	ExperienceComponent = CreateDefaultSubobject<UEXExperienceManagerComponent>(TEXT("ExperienceComponent"));
}
