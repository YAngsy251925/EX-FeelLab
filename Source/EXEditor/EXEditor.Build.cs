// Feel Lab — 编辑器模块（Slate 面板、资产生成、烘焙工具的宿主）
// 见 TDD §8.4：编辑器代码独立成模块，避免 Slate/UnrealEd 污染 Runtime 与 Shipping 包体。
using UnrealBuildTool;

public class EXEditor : ModuleRules
{
	public EXEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"UnrealEd",
			"Slate",
			"SlateCore",
			"ToolMenus",
			"AssetRegistry",
			"AssetTools",
			"Projects",
			// FGameplayTag / FGameplayTagContainer 的符号来自 GameplayTags 模块
			"GameplayTags",
			// Feel 运行时层（数据资产/校验器）
			"EX",
		});
	}
}
