// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class EX : ModuleRules
{
	public EX(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] {
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"EnhancedInput",
			"AIModule",
			"StateTreeModule",
			"GameplayStateTreeModule",
			"UMG",
			"Slate",
			"CommonUI",
			"CommonGame",
			"GameplayTags",
			// GAS 数值层（A 路线）：属性集 + 伤害；招式仍由 FeelCombatComponent 仲裁
			"GameplayAbilities",
			"GameplayTasks",
			"GameFeatures",
			"UIExtension",
			"ModularGameplay",
			"ModularGameplayActors",
			"DeveloperSettings",
			// Feel Lab：MM 与战斗层依赖（TDD 附录 A）
			"AssetRegistry",
			"PoseSearch",
			"MotionWarping",
			// 注意：AnimationWarping 插件的 Runtime 模块名是 AnimationWarpingRuntime
			// （见 Engine/Plugins/Animation/AnimationWarping/AnimationWarping.uplugin）
			"AnimationWarpingRuntime",
			"AnimationCore",
			"AnimGraphRuntime",
			// Feel Lab：运行时构造攻击输入（IA/IMC）所需的增强输入模块
			"EnhancedInput",
			// Feel Lab：运行时调试面板（Slate）
			"Slate",
			"SlateCore",
			// 剑光拖尾（UNiagaraComponent / UNiagaraSystem）
			"Niagara"
		});

		PrivateDependencyModuleNames.AddRange(new string[] { });

		// Pressure Director（EX/Pressure）依赖说明：
		//   * GameplayTags —— FPressureState/FPressureResponse 里的档位标签、FPressureProfile 的 TMap 键
		//   * AIModule     —— UBTService_PressureSync（BehaviorTree Service）+ UBlackboardComponent 写入
		// 两者已在上面 PublicDependencyModuleNames 中声明，无需重复添加。
		// 其余只用到 Core / CoreUObject / Engine（FTSTicker、UDataAsset、UCurveFloat、FAutoConsoleCommand）。

		PublicIncludePaths.AddRange(new string[] {
			"EX",
			"EX/Pressure",
			"EX/UI",
			"EX/Variant_Platforming",
			"EX/Variant_Platforming/Animation",
			"EX/Variant_Combat",
			"EX/Variant_Combat/AI",
			"EX/Variant_Combat/Animation",
			"EX/Variant_Combat/Gameplay",
			"EX/Variant_Combat/Interfaces",
			"EX/Variant_Combat/UI",
			"EX/Variant_SideScrolling",
			"EX/Variant_SideScrolling/AI",
			"EX/Variant_SideScrolling/Gameplay",
			"EX/Variant_SideScrolling/Interfaces",
			"EX/Variant_SideScrolling/UI"
		});

		// Uncomment if you are using Slate UI
		// PrivateDependencyModuleNames.AddRange(new string[] { "Slate", "SlateCore" });

		// Uncomment if you are using online features
		// PrivateDependencyModuleNames.Add("OnlineSubsystem");

		// To include OnlineSubsystemSteam, add it to the plugins section in your uproject file with the Enabled attribute set to true
	}
}
