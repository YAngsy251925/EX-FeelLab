// Feel Lab — 收刀完成：状态切到收鞘
#pragma once

#include "Animation/AnimNotifies/AnimNotify.h"
#include "WeaponEquipComponent.h"
#include "AnimNotify_WeaponSheatheFinished.generated.h"

UCLASS()
class UAnimNotify_WeaponSheatheFinished : public UAnimNotify
{
	GENERATED_BODY()

public:
	virtual void Notify(USkeletalMeshComponent* MeshComp, UAnimSequenceBase* Animation, const FAnimNotifyEventReference& EventReference) override;
};