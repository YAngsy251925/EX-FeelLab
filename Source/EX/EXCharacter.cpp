// Copyright Epic Games, Inc. All Rights Reserved.

#include "EXCharacter.h"
#include "Input/EXPawnInputComponent.h"
#include "Input/EXInputConfig.h"
#include "Input/EXInputTags.h"
#include "Engine/LocalPlayer.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "GameFramework/Controller.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "InputActionValue.h"
#include "EX.h"

AEXCharacter::AEXCharacter()
{
	InputAgent = CreateDefaultSubobject<UEXPawnInputComponent>(TEXT("InputAgent"));
	InputAgent->DefaultInputConfig = TSoftObjectPtr<UEXInputConfig>(
		FSoftObjectPath(TEXT("/Game/Input/IC_Character.IC_Character")));

	// Set size for collision capsule
	GetCapsuleComponent()->InitCapsuleSize(42.f, 96.0f);
		
	// Don't rotate when the controller rotates. Let that just affect the camera.
	bUseControllerRotationPitch = false;
	bUseControllerRotationYaw = false;
	bUseControllerRotationRoll = false;

	// Configure character movement
	GetCharacterMovement()->bOrientRotationToMovement = true;
	GetCharacterMovement()->RotationRate = FRotator(0.0f, 500.0f, 0.0f);

	// Note: For faster iteration times these variables, and many more, can be tweaked in the Character Blueprint
	// instead of recompiling to adjust them
	GetCharacterMovement()->JumpZVelocity = 500.f;
	GetCharacterMovement()->AirControl = 0.35f;
	GetCharacterMovement()->MaxWalkSpeed = 500.f;
	GetCharacterMovement()->MinAnalogWalkSpeed = 20.f;
	GetCharacterMovement()->BrakingDecelerationWalking = 2000.f;
	GetCharacterMovement()->BrakingDecelerationFalling = 1500.0f;

	// Create a camera boom (pulls in towards the player if there is a collision)
	CameraBoom = CreateDefaultSubobject<USpringArmComponent>(TEXT("CameraBoom"));
	CameraBoom->SetupAttachment(RootComponent);
	CameraBoom->TargetArmLength = 400.0f;
	CameraBoom->bUsePawnControlRotation = true;

	// Create a follow camera
	FollowCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("FollowCamera"));
	FollowCamera->SetupAttachment(CameraBoom, USpringArmComponent::SocketName);
	FollowCamera->bUsePawnControlRotation = false;

	// Note: The skeletal mesh and anim blueprint references on the Mesh component (inherited from Character) 
	// are set in the derived blueprint asset named ThirdPersonCharacter (to avoid direct content references in C++)
}

void AEXCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	UEnhancedInputComponent* IC = Cast<UEnhancedInputComponent>(PlayerInputComponent);
	if (!IC || !InputAgent)
	{
		UE_LOG(LogEXInput, Warning, TEXT("[EXInput] %s 缺少 EnhancedInputComponent 或 InputAgent"), *GetName());
		return;
	}

	InputAgent->TryRegisterNow();

	if (const UInputAction* Action = InputAgent->FindActionForTag(TAG_EX_INPUT_JUMP))
	{
		IC->BindAction(Action, ETriggerEvent::Started, this, &ACharacter::Jump);
	}
	if (const UInputAction* Action = InputAgent->FindActionForTag(TAG_EX_INPUT_JUMP))
	{
		IC->BindAction(Action, ETriggerEvent::Completed, this, &ACharacter::StopJumping);
	}
	if (const UInputAction* Action = InputAgent->FindActionForTag(TAG_EX_INPUT_MOVE))
	{
		IC->BindAction(Action, ETriggerEvent::Triggered, this, &AEXCharacter::Move);
	}

	// Look 可有鼠标/手柄多个 IA：同标签全部绑定
	TArray<const UInputAction*> LookActions;
	InputAgent->FindAllActionsForTag(TAG_EX_INPUT_LOOK, LookActions);
	for (const UInputAction* Look : LookActions)
	{
		IC->BindAction(Look, ETriggerEvent::Triggered, this, &AEXCharacter::Look);
	}
}


void AEXCharacter::Move(const FInputActionValue& Value)
{
	// input is a Vector2D
	FVector2D MovementVector = Value.Get<FVector2D>();

	// route the input
	DoMove(MovementVector.X, MovementVector.Y);
}

void AEXCharacter::Look(const FInputActionValue& Value)
{
	// input is a Vector2D
	FVector2D LookAxisVector = Value.Get<FVector2D>();

	// route the input
	DoLook(LookAxisVector.X, LookAxisVector.Y);
}

void AEXCharacter::DoMove(float Right, float Forward)
{
	if (GetController() != nullptr)
	{
		// find out which way is forward
		const FRotator Rotation = GetController()->GetControlRotation();
		const FRotator YawRotation(0, Rotation.Yaw, 0);

		// get forward vector
		const FVector ForwardDirection = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::X);

		// get right vector 
		const FVector RightDirection = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::Y);

		// add movement 
		AddMovementInput(ForwardDirection, Forward);
		AddMovementInput(RightDirection, Right);
	}
}

void AEXCharacter::DoLook(float Yaw, float Pitch)
{
	if (GetController() != nullptr)
	{
		// add yaw and pitch input to controller
		AddControllerYawInput(Yaw);
		AddControllerPitchInput(Pitch);
	}
}

void AEXCharacter::DoJumpStart()
{
	// signal the character to jump
	Jump();
}

void AEXCharacter::DoJumpEnd()
{
	// signal the character to stop jumping
	StopJumping();
}
