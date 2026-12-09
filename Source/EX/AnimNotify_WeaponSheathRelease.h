// Feel Lab — 收刀：剑回鞘（只换挂点）
#pragma once

#include "Animation/AnimNotifies/AnimNotify.h"
#include "WeaponEquipComponent.h"
#include "AnimNotify_WeaponSheathRelease.generated.h"

UCLASS()
class UAnimNotify_WeaponSheathRelease : public UAnimNotify
{
	GENERATED_BODY()

public:
	virtual void Notify(USkeletalMeshComponent* MeshComp, UAnimSequenceBase* Animation, const FAnimNotifyEventReference& EventReference) override;
};