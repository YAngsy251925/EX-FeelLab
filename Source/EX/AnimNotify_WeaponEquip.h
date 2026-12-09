// Feel Lab — 拔刀/收刀的挂点切换与状态切换通知
//
// 同一个类承担三件事，由 Action 区分：
//   Grip            —— 剑到手（换挂点 + 进入持刀态）
//   Release         —— 剑回鞘（只换挂点，不改状态）
//   SheatheFinished —— 收刀完成，状态切到"收鞘"
// 一条蒙太奇里可以放多条，例如开头 Grip（拔刀）、末尾 SheatheFinished（收刀）。
// 组件自己不找 Owner 的类型，只按名字找 UWeaponEquipComponent。
#pragma once

#include "Animation/AnimNotifies/AnimNotify.h"
#include "WeaponEquipComponent.h"
#include "AnimNotify_WeaponEquip.generated.h"

UCLASS()
class UAnimNotify_WeaponEquip : public UAnimNotify
{
	GENERATED_BODY()

public:
	virtual void Notify(USkeletalMeshComponent* MeshComp, UAnimSequenceBase* Animation, const FAnimNotifyEventReference& EventReference) override;

	/**
	 * 这一帧的动作。
	 * - 保留 UPROPERTY(VisibleAnywhere)：属性仍在反射里，已存在资产（如 AM_Weapon_Draw 的 Grip、
	 *   AM_Katana_Sheathe_01 的 Release）里的值继续序列化保存；删掉 UPROPERTY 会让它们退回默认值。
	 * - 不给 EditAnywhere：Details 面板打不开时也不影响使用；新用法一律走按类名区分的
	 *   AnimNotify_WeaponSheathRelease / AnimNotify_WeaponSheatheFinished。
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Weapon")
	EWeaponNotify Action = EWeaponNotify::Grip;
};
