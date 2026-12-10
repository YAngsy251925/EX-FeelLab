// Feel Lab — 3C × Combat 统一状态总线原生 GameplayTags
//
// 所有跨 3C 子系统（Controls / Character CMC / Camera ModeStack / GAS Abilities / AnimBP）
// 通过本文件定义的原生标签解耦联动，模块加载期自动注册，不依赖 INI 手工录入。
#pragma once

#include "NativeGameplayTags.h"

/** 正在执行攻击招式（驱动 CombatBias 相机、武器状态、输入仲裁） */
EX_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_FEEL_STATE_COMBAT_ATTACKING);

/** 正在执行闪避 */
EX_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_FEEL_STATE_COMBAT_DODGING);

/** 格挡按住态（阶段 G 格挡 Drain GE 授予） */
EX_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_FEEL_STATE_COMBAT_BLOCKING);

/** 精防 120ms 窗口态（阶段 G Duration GE 授予） */
EX_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_FEEL_STATE_COMBAT_PARRY_WINDOW);

/** 破防硬直态（阶段 G 禁止格挡/重击，只允许受击/闪避） */
EX_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_FEEL_STATE_COMBAT_GUARD_BROKEN);

/** 战斗层锁转向语义标签（Character CMC 与蓝图守卫共用） */
EX_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_FEEL_STATE_COMBAT_ROTATION_LOCKED);
