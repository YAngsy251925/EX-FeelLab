// Feel Lab — 3C × Combat 统一状态总线原生 GameplayTags 定义
#include "Feel/Combat/FeelGameplayTags.h"

UE_DEFINE_GAMEPLAY_TAG(TAG_FEEL_STATE_COMBAT_ATTACKING,       "State.Combat.Attacking");
UE_DEFINE_GAMEPLAY_TAG(TAG_FEEL_STATE_COMBAT_DODGING,         "State.Combat.Dodging");
UE_DEFINE_GAMEPLAY_TAG(TAG_FEEL_STATE_COMBAT_BLOCKING,        "State.Combat.Blocking");
UE_DEFINE_GAMEPLAY_TAG(TAG_FEEL_STATE_COMBAT_PARRY_WINDOW,    "State.Combat.ParryWindow");
UE_DEFINE_GAMEPLAY_TAG(TAG_FEEL_STATE_COMBAT_GUARD_BROKEN,    "State.Combat.GuardBroken");
UE_DEFINE_GAMEPLAY_TAG(TAG_FEEL_STATE_COMBAT_ROTATION_LOCKED, "State.Combat.RotationLocked");
UE_DEFINE_GAMEPLAY_TAG(TAG_FEEL_STATE_COMBAT_IFRAME,          "State.Combat.IFrame");

UE_DEFINE_GAMEPLAY_TAG(TAG_FEEL_ABILITY_ATTACK,               "Ability.Combat.Attack");
UE_DEFINE_GAMEPLAY_TAG(TAG_FEEL_ABILITY_BLOCK,                "Ability.Combat.Block");
UE_DEFINE_GAMEPLAY_TAG(TAG_FEEL_ABILITY_PARRY,                "Ability.Combat.Parry");
UE_DEFINE_GAMEPLAY_TAG(TAG_FEEL_ABILITY_GUARD_BREAK,          "Ability.Combat.GuardBreak");

UE_DEFINE_GAMEPLAY_TAG(TAG_FEEL_EVENT_GUARD_BREAK,            "Event.Combat.GuardBreak");
UE_DEFINE_GAMEPLAY_TAG(TAG_FEEL_EVENT_PARRY_SUCCESS,          "Event.Combat.ParrySuccess");
