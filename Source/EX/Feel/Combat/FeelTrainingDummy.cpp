// Feel Lab — 训练木桩实现
#include "Feel/Combat/FeelTrainingDummy.h"

#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "UObject/ConstructorHelpers.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "Kismet/GameplayStatics.h"

#include "Feel/Combat/FeelDamageableComponent.h"
#include "Feel/Combat/FeelAttributeSet.h"
#include "AbilitySystemComponent.h"
#include "Feel/FeelTypes.h"

AFeelTrainingDummy::AFeelTrainingDummy()
{
	PrimaryActorTick.bCanEverTick = false;

	Capsule = CreateDefaultSubobject<UCapsuleComponent>(TEXT("Capsule"));
	Capsule->InitCapsuleSize(40.f, 90.f);
	Capsule->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Capsule->SetCollisionObjectType(ECC_Pawn);
	Capsule->SetCollisionResponseToAllChannels(ECR_Ignore);
	Capsule->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
	Capsule->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
	RootComponent = Capsule;

	Mesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Mesh"));
	Mesh->SetupAttachment(Capsule);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);

	// 引擎自带圆柱体，避免额外资产依赖
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderMesh(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	if (CylinderMesh.Succeeded())
	{
		Mesh->SetStaticMesh(CylinderMesh.Object);
		Mesh->SetRelativeScale3D(FVector(0.8f, 0.8f, 1.8f));
		Mesh->SetRelativeLocation(FVector(0.f, 0.f, -90.f));
	}

	Damageable = CreateDefaultSubobject<UFeelDamageableComponent>(TEXT("Damageable"));
	Damageable->Team = EFeelCombatTeam::Enemy;

	StatusText = CreateDefaultSubobject<UTextRenderComponent>(TEXT("StatusText"));
	StatusText->SetupAttachment(Capsule);
	StatusText->SetRelativeLocation(FVector(0.f, 0.f, 115.f));
	StatusText->SetHorizontalAlignment(EHTA_Center);
	StatusText->SetVerticalAlignment(EVRTA_TextCenter);
	StatusText->SetWorldSize(18.f);
	StatusText->SetTextRenderColor(FColor::Cyan);

	AbilitySystem = CreateDefaultSubobject<UAbilitySystemComponent>(TEXT("AbilitySystem"));
	FeelAttributes = CreateDefaultSubobject<UFeelAttributeSet>(TEXT("FeelAttributes"));
}

void AFeelTrainingDummy::BeginPlay()
{
	Super::BeginPlay();

	if (AbilitySystem)
	{
		AbilitySystem->InitAbilityActorInfo(this, this);
		if (FeelAttributes)
		{
			AbilitySystem->SetNumericAttributeBase(UFeelAttributeSet::GetMaxHealthAttribute(), 100.f);
			AbilitySystem->SetNumericAttributeBase(UFeelAttributeSet::GetHealthAttribute(), 100.f);
			AbilitySystem->SetNumericAttributeBase(UFeelAttributeSet::GetMaxQiAttribute(), 100.f);
			AbilitySystem->SetNumericAttributeBase(UFeelAttributeSet::GetQiAttribute(), 100.f);

			FeelAttributes->OnHealthChanged.AddDynamic(this, &AFeelTrainingDummy::HandleVitalChanged);
			FeelAttributes->OnQiChanged.AddDynamic(this, &AFeelTrainingDummy::HandleVitalChanged);
		}
	}

	if (Damageable)
	{
		Damageable->OnDamaged.AddUObject(this, &AFeelTrainingDummy::HandleDamaged);
	}

	UpdateStatusText();
}

void AFeelTrainingDummy::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (FeelAttributes)
	{
		FeelAttributes->OnHealthChanged.RemoveDynamic(this, &AFeelTrainingDummy::HandleVitalChanged);
		FeelAttributes->OnQiChanged.RemoveDynamic(this, &AFeelTrainingDummy::HandleVitalChanged);
	}
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(ResetTimerHandle);
	}
	Super::EndPlay(EndPlayReason);
}

UAbilitySystemComponent* AFeelTrainingDummy::GetAbilitySystemComponent() const
{
	return AbilitySystem;
}

UFeelAttributeSet* AFeelTrainingDummy::GetFeelAttributeSet() const
{
	return FeelAttributes;
}

void AFeelTrainingDummy::HandleDamaged(float Damage, AActor* DamageInstigator)
{
	if (UMaterialInstanceDynamic* Dynamic = Mesh->CreateAndSetMaterialInstanceDynamic(0))
	{
		Dynamic->SetVectorParameterValue(TEXT("Color"), FLinearColor(1.f, 0.2f, 0.2f, 1.f));
	}
	UpdateStatusText();

	if (Damageable && !Damageable->IsAlive())
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().SetTimer(ResetTimerHandle, this, &AFeelTrainingDummy::AutoResetDummy, 2.0f, false);
		}
	}
}

void AFeelTrainingDummy::HandleVitalChanged(float NewValue, float OldValue, AActor* InstigatorActor)
{
	UpdateStatusText();
}

void AFeelTrainingDummy::UpdateStatusText()
{
	if (!StatusText)
	{
		return;
	}
	const float Hp = Damageable ? Damageable->GetHealth() : 0.f;
	const float MaxHp = Damageable ? Damageable->GetMaxHealth() : 100.f;
	const float Qi = AbilitySystem ? AbilitySystem->GetNumericAttribute(UFeelAttributeSet::GetQiAttribute()) : 0.f;
	const float MaxQi = AbilitySystem ? AbilitySystem->GetNumericAttribute(UFeelAttributeSet::GetMaxQiAttribute()) : 100.f;
	StatusText->SetText(FText::FromString(FString::Printf(TEXT("[DUMMY]\nHP %.0f/%.0f | Qi %.0f/%.0f"), Hp, MaxHp, Qi, MaxQi)));
}

void AFeelTrainingDummy::AutoResetDummy()
{
	if (Damageable)
	{
		Damageable->ResetVitalsToMax();
	}
	if (UMaterialInstanceDynamic* Dynamic = Mesh ? Mesh->CreateAndSetMaterialInstanceDynamic(0) : nullptr)
	{
		Dynamic->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.5f, 0.5f, 0.5f, 1.f));
	}
	UpdateStatusText();
}

AFeelTrainingDummy* AFeelTrainingDummy::SpawnInFrontOfPlayer(const UObject* WorldContextObject, float Distance)
{
	UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr;
	if (!World)
	{
		return nullptr;
	}

	APlayerController* PC = World->GetFirstPlayerController();
	APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	if (!Pawn)
	{
		return nullptr;
	}

	const FVector Forward = Pawn->GetActorForwardVector();
	const FVector Location = Pawn->GetActorLocation() + Forward * Distance;

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;

	AFeelTrainingDummy* Dummy = World->SpawnActor<AFeelTrainingDummy>(Location, FRotator::ZeroRotator, Params);
	UE_LOG(LogFeel, Display, TEXT("[Feel] 已生成训练木桩于 %s"), *Location.ToCompactString());
	return Dummy;
}
