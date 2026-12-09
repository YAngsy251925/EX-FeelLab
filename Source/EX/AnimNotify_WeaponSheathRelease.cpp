#include "AnimNotify_WeaponSheathRelease.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Actor.h"

void UAnimNotify_WeaponSheathRelease::Notify(USkeletalMeshComponent* MeshComp, UAnimSequenceBase* Animation, const FAnimNotifyEventReference& EventReference)
{
	Super::Notify(MeshComp, Animation, EventReference);

	AActor* Owner = MeshComp ? MeshComp->GetOwner() : nullptr;
	UWeaponEquipComponent* Equip = Owner ? Owner->FindComponentByClass<UWeaponEquipComponent>() : nullptr;
	if (!Equip)
	{
		UE_LOG(LogTemp, Warning, TEXT("[Weapon] AnimNotify_WeaponSheathRelease：找不到 WeaponEquipComponent（Owner=%s）"), *GetNameSafe(Owner));
		return;
	}
	Equip->OnWeaponNotify(EWeaponNotify::Release);
}