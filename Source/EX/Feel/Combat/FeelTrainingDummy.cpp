// Feel Lab — 训练木桩实现
#include "Feel/Combat/FeelTrainingDummy.h"

#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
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
		}
	}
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
	if (Dummy && Dummy->Damageable)
	{
		Dummy->Damageable->OnDamaged.AddUObject(Dummy, &AFeelTrainingDummy::HandleDamaged);
	}

	UE_LOG(LogFeel, Display, TEXT("[Feel] 已生成训练木桩于 %s"), *Location.ToCompactString());
	return Dummy;
}
