#include "FeelEditorTools.h"

#if WITH_EDITOR
#include "GameplayEffect.h"
#include "Feel/Combat/FeelAttributeSet.h"
#include "GameplayCueNotify_Static.h"
#include "GameplayCueNotifyTypes.h"
#include "GameplayTagsManager.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "Misc/PackageName.h"

namespace
{
	FGameplayTag ResolveCueTag()
	{
		// 标签在 DefaultGameplayTags.ini 里注册过；没有注册则返回空并让调用方报错
		return FGameplayTag::RequestGameplayTag(FName(TEXT("GameplayCue.Feel.Hit")), /*ErrorIfNotFound=*/false);
	}
}

void FFeelEditorTools::ConfigureHitCue(const FString& GEPackageName, const FString& GCPackageName)
{
	const FGameplayTag CueTag = ResolveCueTag();
	if (!CueTag.IsValid())
	{
		UE_LOG(LogTemp, Error, TEXT("[FeelEditor] 标签 GameplayCue.Feel.Hit 未注册，跳过配置"));
		return;
	}

	// ---- GE：写入 GameplayCues ----
	const FString GEClassPath = GEPackageName + TEXT(".GE_Feel_Damage_C");
	if (UClass* GEClass = LoadClass<UGameplayEffect>(nullptr, *GEClassPath))
	{
		UGameplayEffect* CDO = GEClass->GetDefaultObject<UGameplayEffect>();

		// 修饰器：Python 只能写只读镜像 AttributeName，TFieldPath 仍是空的（FGameplayAttribute::IsValid 认它），
		// 所以这里用 C++ 把真正的 FGameplayAttribute 写进去。
		CDO->DurationPolicy = EGameplayEffectDurationType::Instant;
		CDO->Modifiers.Reset();
		{
			FGameplayModifierInfo Modifier;
			Modifier.Attribute = UFeelAttributeSet::GetHealthAttribute();
			Modifier.ModifierOp = EGameplayModOp::Additive;

			FSetByCallerFloat SetByCaller;
			SetByCaller.DataName = FName(TEXT("Data.Damage"));
			Modifier.ModifierMagnitude = FGameplayEffectModifierMagnitude(SetByCaller);

			CDO->Modifiers.Add(Modifier);
		}

		CDO->GameplayCues.Reset();
		CDO->GameplayCues.Add(FGameplayEffectCue(CueTag, 0.f, 0.f));

		UPackage* Package = GEClass->GetPackage();
		Package->MarkPackageDirty();

		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		if (UPackage::SavePackage(Package, nullptr, *FPackageName::LongPackageNameToFilename(GEPackageName, FPackageName::GetAssetPackageExtension()), SaveArgs))
		{
			UE_LOG(LogTemp, Display, TEXT("[FeelEditor] GE GameplayCues 已写入：%s"), *CueTag.ToString());
		}
	}
	else
	{
		UE_LOG(LogTemp, Error, TEXT("[FeelEditor] 找不到 GE 类 %s"), *GEClassPath);
	}

	// ---- GC 资产：设置 GameplayCueTag ----
	// 注意：GC_Feel_Hit 的父类是 UGameplayCueNotify_Burst（Static，非 Actor），不是 AGameplayCueNotify_Actor
	const FString GCClassPath = GCPackageName + TEXT(".GC_Feel_Hit_C");
	if (UClass* GCClass = LoadClass<UGameplayCueNotify_Static>(nullptr, *GCClassPath))
	{
		UGameplayCueNotify_Static* CDO = GCClass->GetDefaultObject<UGameplayCueNotify_Static>();
		CDO->GameplayCueTag = CueTag;

		UPackage* Package = GCClass->GetPackage();
		Package->MarkPackageDirty();

		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		UPackage::SavePackage(Package, nullptr, *FPackageName::LongPackageNameToFilename(GCPackageName, FPackageName::GetAssetPackageExtension()), SaveArgs);
		UE_LOG(LogTemp, Display, TEXT("[FeelEditor] GC GameplayCueTag 已设为 %s"), *CueTag.ToString());
	}
	else
	{
		UE_LOG(LogTemp, Error, TEXT("[FeelEditor] 找不到 GC 类 %s"), *GCClassPath);
	}
}
namespace
{
	void RunConfigureHitCue(const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
	{
		FFeelEditorTools::ConfigureHitCue(TEXT("/Game/Feel/Combat/GE_Feel_Damage"), TEXT("/Game/Feel/Combat/GC_Feel_Hit"));
		Output.Log(TEXT("[FeelEditor] Feel.ConfigureHitCue 执行完毕，见上方日志"));
	}

	FAutoConsoleCommandWithWorldArgsAndOutputDevice GFeeLConfigureHitCue(
		TEXT("Feel.ConfigureHitCue"),
		TEXT("把 GameplayCue.Feel.Hit 写进 GE_Feel_Damage 与 GC_Feel_Hit（编辑器一次性工具）"),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunConfigureHitCue));
}
#endif
