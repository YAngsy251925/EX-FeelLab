// EX 3C & Combat Architecture — 自动化单元测试套件（零假桩，直测真实类与不变量）
// 运行命令：Automation RunTests EX.3C
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Camera/EXCameraComponent.h"
#include "Camera/EXCameraMode.h"
#include "Camera/EXCameraMode_CombatBias.h"
#include "Camera/EXCameraMode_ThirdPerson.h"
#include "Camera/EXCameraMode_LockOn.h"
#include "Character/EXCharacterMovementComponent.h"
#include "AbilitySystemComponent.h"
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EXPlayerState.h"
#include "EXSandboxCharacter.h"
#include "Feel/Combat/FeelAttributeSet.h"
#include "Feel/Combat/FeelDamageableComponent.h"
#include "Feel/Combat/FeelEnemyCharacter.h"
#include "Feel/Combat/FeelGameplayTags.h"
#include "Feel/Combat/FeelHitboxComponent.h"
#include "Feel/Combat/FeelQiComponent.h"
#include "Feel/Combat/FeelQiEffects.h"
#include "Feel/Combat/FeelTrainingDummy.h"
#include "Feel/Core/FeelCombatComponent.h"
#include "Feel/Debug/FeelDebugHarnessComponent.h"
#include "Input/EXInputSubsystem.h"
#include "Input/EXInputTags.h"
#include "Input/EXInputTrace.h"

namespace
{
	/** 隔离测试世界 RAII 封装：自动注册与注销 GEngine WorldContext，支持多步 Tick 驱动真实 GAS 定时器 */
	struct FEXScopedTestWorld
	{
		UWorld* World = nullptr;

		FEXScopedTestWorld()
		{
			World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false);
			if (World && GEngine)
			{
				FWorldContext& Ctx = GEngine->CreateNewWorldContext(EWorldType::Game);
				Ctx.SetCurrentWorld(World);
				World->InitializeActorsForPlay(FURL());
			}
		}

		~FEXScopedTestWorld()
		{
			if (World)
			{
				if (GEngine)
				{
					GEngine->DestroyWorldContext(World);
				}
				World->DestroyWorld(false);
				World = nullptr;
			}
		}

		void StepTime(float TotalSeconds, float StepDt = 0.05f) const
		{
			if (!World || TotalSeconds <= 0.f)
			{
				return;
			}
			// FTimerManager::Tick 首帧将 PendingTimerSet 激活进 ActiveTimerHeap，且同帧 GFrameCounter 相同会早退
			++GFrameCounter;
			World->Tick(LEVELTICK_All, 0.001f);

			float Remaining = TotalSeconds;
			while (Remaining > KINDA_SMALL_NUMBER)
			{
				const float Dt = FMath::Min(StepDt, Remaining);
				++GFrameCounter;
				World->Tick(LEVELTICK_All, Dt);
				Remaining -= Dt;
			}
		}
	};
}

// ============================================================================
// 1. Controls: FEXInputTrace 环形覆盖、时间窗查询与结局改写
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEX3CInputTraceTest, "EX.3C.Input.TracePreInputQuery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FEX3CInputTraceTest::RunTest(const FString& Parameters)
{
	FEXInputTrace Trace;

	FEXInputRecord PressRec;
	PressRec.InputTag = TAG_EX_INPUT_LIGHT;
	PressRec.Phase = ETriggerEvent::Started;
	PressRec.WallTime = 10.000;
	PressRec.Frame = 100;
	const uint64 PressSeq = Trace.Push(PressRec);

	TestEqual(TEXT("首条 Seq 应为 1"), PressSeq, static_cast<uint64>(1));
	TestTrue(TEXT("Started 后 IsHeld 应为 true"), Trace.IsHeld(TAG_EX_INPUT_LIGHT));
	TestTrue(TEXT("0.10s 落在 0.15s 预输入窗内"), Trace.WasPressedWithin(TAG_EX_INPUT_LIGHT, 10.100, 0.15));
	TestFalse(TEXT("0.20s 超出 0.15s 预输入窗"), Trace.WasPressedWithin(TAG_EX_INPUT_LIGHT, 10.200, 0.15));

	// 模拟窗口未开时先记 Rejected，窗口开启首帧回查后升级为 Executed
	TestTrue(TEXT("SetOutcome(Rejected) 应成功"), Trace.SetOutcome(PressSeq, EEXInputOutcome::Rejected));
	TestEqual(TEXT("结局应为 Rejected"), Trace.Find(PressSeq)->Outcome, EEXInputOutcome::Rejected);
	TestTrue(TEXT("升级结局为 Executed 应成功"), Trace.SetOutcome(PressSeq, EEXInputOutcome::Executed));
	TestEqual(TEXT("结局应为 Executed"), Trace.Find(PressSeq)->Outcome, EEXInputOutcome::Executed);

	// 补写 Canceled 边沿后 IsHeld 应归 false
	FEXInputRecord CancelRec;
	CancelRec.InputTag = TAG_EX_INPUT_LIGHT;
	CancelRec.Phase = ETriggerEvent::Canceled;
	CancelRec.WallTime = 10.120;
	CancelRec.Frame = 102;
	Trace.Push(CancelRec);
	TestFalse(TEXT("Canceled 后 IsHeld 应为 false"), Trace.IsHeld(TAG_EX_INPUT_LIGHT));

	// 环形溢出测试：连续写入超过 Capacity(256) 条，最早的 Seq=1 应被覆盖失效
	for (int32 i = 0; i < FEXInputTrace::Capacity; ++i)
	{
		FEXInputRecord Filler;
		Filler.InputTag = TAG_EX_INPUT_HEAVY;
		Filler.Phase = ETriggerEvent::Started;
		Filler.WallTime = 20.0 + i * 0.01;
		Filler.Frame = 200 + i;
		Trace.Push(Filler);
	}
	TestNull(TEXT("覆盖后 Seq=1 应查不到"), Trace.Find(PressSeq));
	TestEqual(TEXT("存活数上限应为 Capacity"), Trace.NumAlive(), FEXInputTrace::Capacity);

	return true;
}

// ============================================================================
// 2. Controls: PopInputMode 句柄防重放保护
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEX3CInputModeReplayTest, "EX.3C.Input.PopInputModeReplay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FEX3CInputModeReplayTest::RunTest(const FString& Parameters)
{
	// ULocalPlayer Within=Engine, ULocalPlayerSubsystem Within=LocalPlayer
	ULocalPlayer* LP = NewObject<ULocalPlayer>(GEngine);
	UEXInputSubsystem* Sub = NewObject<UEXInputSubsystem>(LP);
	TestNotNull(TEXT("应成功创建 UEXInputSubsystem"), Sub);

	const FEXInputModeHandle H1 = Sub->PushInputMode(TAG_EX_INPUT_MODE_MENU);
	const FEXInputModeHandle H2 = Sub->PushInputMode(TAG_EX_INPUT_MODE_MENU);
	TestTrue(TEXT("H1 句柄有效"), H1.IsValid());
	TestTrue(TEXT("H2 句柄有效且不同于 H1"), H2.IsValid() && H2.Id != H1.Id);

	// 释放 H1 两次：第二次属于重放，必须被忽略，绝不能扣掉 H2 的持有计数
	Sub->PopInputMode(H1);
	Sub->PopInputMode(H1);

	// 如果 H2 未被误伤，按 H2.Id 释放必须返回 true；再次释放返回 false
	TestTrue(TEXT("H2 仍应存活并可正常弹出"), Sub->PopInputModeById(H2.Id));
	TestFalse(TEXT("H2 重复弹出应返回 false"), Sub->PopInputModeById(H2.Id));

	return true;
}

// ============================================================================
// 3. Controls: BlockAll / BlockMove 句柄并发计数与防重复释放
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEX3CInputBlockRefCountTest, "EX.3C.Input.BlockMoveRefCount",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FEX3CInputBlockRefCountTest::RunTest(const FString& Parameters)
{
	ULocalPlayer* LP = NewObject<ULocalPlayer>(GEngine);
	UEXInputSubsystem* Sub = NewObject<UEXInputSubsystem>(LP);
	TestNotNull(TEXT("应成功创建 UEXInputSubsystem"), Sub);

	const FEXInputBlockHandle A1 = Sub->BlockAll(TEXT("Test1"));
	const FEXInputBlockHandle A2 = Sub->BlockAll(TEXT("Test2"));
	TestTrue(TEXT("压入 2 次 BlockAll 后 IsAllBlocked 应为 true"), Sub->IsAllBlocked());

	// 重复释放 A1 不应影响 A2
	Sub->UnblockAll(A1);
	Sub->UnblockAll(A1);
	TestTrue(TEXT("仅释放 A1 后 A2 仍应保持阻塞"), Sub->IsAllBlocked());

	Sub->UnblockAll(A2);
	TestFalse(TEXT("释放 A2 后应解除阻塞"), Sub->IsAllBlocked());

	// BlockMove 并发压入与配对释放（无 PC 时验证句柄表不崩且防重放）
	const FEXInputBlockHandle M1 = Sub->BlockMove(TEXT("Attack"));
	const FEXInputBlockHandle M2 = Sub->BlockMove(TEXT("Cutscene"));
	TestTrue(TEXT("M1/M2 句柄均应有效且不冲突"), M1.IsValid() && M2.IsValid() && M1.Id != M2.Id);
	Sub->UnblockMove(M1);
	Sub->UnblockMove(M1);
	Sub->UnblockMove(M2);

	return true;
}

// ============================================================================
// 4. GAS Resource: UFeelAttributeSet 双通道钳制 + 降上限压值 + ReserveFloor 边界
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEX3CQiClampBoundaryTest, "EX.3C.Qi.ClampAndFloorBoundary",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FEX3CQiClampBoundaryTest::RunTest(const FString& Parameters)
{
	// 创建隔离测试世界，走完整 SpawnActor -> RegisterAllComponents -> GAS 初始化链路
	UWorld* TestWorld = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false);
	TestNotNull(TEXT("应成功创建测试 UWorld"), TestWorld);
	if (!TestWorld)
	{
		return false;
	}

	TestWorld->InitializeActorsForPlay(FURL());
	AEXPlayerState* PS = TestWorld->SpawnActor<AEXPlayerState>();
	TestNotNull(TEXT("应成功 Spawn AEXPlayerState"), PS);
	if (!PS)
	{
		TestWorld->DestroyWorld(false);
		return false;
	}

	TestTrue(TEXT("AEXPlayerState NetUpdateFrequency 应已提频至 >= 60Hz"), PS->GetNetUpdateFrequency() >= 60.f);

	UAbilitySystemComponent* ASC = PS->GetAbilitySystemComponent();
	UFeelAttributeSet* AttrSet = PS->GetFeelAttributeSet();
	TestNotNull(TEXT("应持有 ASC"), ASC);
	TestNotNull(TEXT("应持有 UFeelAttributeSet"), AttrSet);
	ASC->InitAbilityActorInfo(PS, PS);

	TestEqual(TEXT("默认 Qi=100"), AttrSet->GetQi(), 100.f);
	TestEqual(TEXT("默认 MaxQi=100"), AttrSet->GetMaxQi(), 100.f);

	// 1) 真 GE 管线验证：UGE_QiChange + SetByCaller(Data.Qi) 精确扣 20、超扣钳到 0、超回钳到 100
	auto ApplyQiGe = [&](float Delta)
	{
		FGameplayEffectContextHandle Ctx = ASC->MakeEffectContext();
		FGameplayEffectSpec Spec(UGE_QiChange::StaticClass()->GetDefaultObject<UGameplayEffect>(), Ctx, 1.f);
		Spec.SetSetByCallerMagnitude(UGE_QiChange::QiSetByCallerKey, Delta);
		ASC->ApplyGameplayEffectSpecToSelf(Spec);
	};

	ApplyQiGe(-20.f);
	TestEqual(TEXT("UGE_QiChange(-20) 后 Qi 应为 80"), AttrSet->GetQi(), 80.f);

	ApplyQiGe(-200.f);
	TestEqual(TEXT("超额扣气应钳制到 0"), AttrSet->GetQi(), 0.f);

	ApplyQiGe(250.f);
	TestEqual(TEXT("超额回气应钳制到 MaxQi(100)"), AttrSet->GetQi(), 100.f);

	// 2) PreAttributeChange / PreAttributeBaseChange 边界与降上限压回验证
	struct FAttrProbe : public UFeelAttributeSet
	{
		void TestPreChange(const FGameplayAttribute& Attr, float& Val) { PreAttributeChange(Attr, Val); }
		void TestPreBaseChange(const FGameplayAttribute& Attr, float& Val) const { PreAttributeBaseChange(Attr, Val); }
	};

	FAttrProbe* Probe = static_cast<FAttrProbe*>(AttrSet);
	float NegQi = -25.f;
	Probe->TestPreChange(UFeelAttributeSet::GetQiAttribute(), NegQi);
	TestEqual(TEXT("负 Qi 应钳制到 0"), NegQi, 0.f);

	float OverQi = 180.f;
	Probe->TestPreBaseChange(UFeelAttributeSet::GetQiAttribute(), OverQi);
	TestEqual(TEXT("超上限 Qi 的 BaseValue 应钳制到 100"), OverQi, 100.f);

	// 降低 MaxQi 到 60 时，当前 Qi(100) 应被同步压回 60
	float LowerMax = 60.f;
	Probe->TestPreChange(UFeelAttributeSet::GetMaxQiAttribute(), LowerMax);
	TestEqual(TEXT("降低 MaxQi 到 60 后当前 Qi 应压回 60"), AttrSet->GetQi(), 60.f);

	// 3) ReserveFloor 门禁数学检验
	UFeelQiComponent* QiComp = NewObject<UFeelQiComponent>();
	TestEqual(TEXT("默认 ReserveFloor 应为 20"), QiComp->ReserveFloor, 20.f);
	TestTrue(TEXT("Cost=0 恒允许"), QiComp->CanAfford(0.f));
	TestFalse(TEXT("Qi=0 时 Cost=1 应拒绝"), QiComp->CanAfford(1.f));

	TestWorld->DestroyWorld(false);
	return true;
}

// ============================================================================
// 5. Camera: UEXCameraModeStack 权重混合与栈底自动裁剪
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEX3CCameraModeStackTest, "EX.3C.Camera.ModeStackBlending",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FEX3CCameraModeStackTest::RunTest(const FString& Parameters)
{
	UEXCameraModeStack* Stack = NewObject<UEXCameraModeStack>();
	TestNotNull(TEXT("应成功创建 UEXCameraModeStack"), Stack);

	// 推入基准自由相机（FOV=80, BlendTime=0.25）
	Stack->PushCameraMode(UEXCameraMode_ThirdPerson::StaticClass());
	FEXCameraModeView View;
	TestTrue(TEXT("单模式求值应成功"), Stack->EvaluateStack(0.016f, View));
	TestEqual(TEXT("单模式栈深应为 1"), Stack->GetStackDepth(), 1);
	TestTrue(TEXT("自由相机默认 FOV 应为 80"), FMath::IsNearlyEqual(View.FieldOfView, 80.f, 0.01f));

	// 推入锁定相机（FOV=78, BlendTime=0.20）
	Stack->PushCameraMode(UEXCameraMode_LockOn::StaticClass());
	TestEqual(TEXT("刚推入新模式栈深应为 2"), Stack->GetStackDepth(), 2);

	// 推进半程（0.10s）：两模式正在混合，栈深保持 2，FOV 应落在 (78, 80) 之间
	TestTrue(TEXT("半程混合求值应成功"), Stack->EvaluateStack(0.10f, View));
	TestEqual(TEXT("半程混合栈深仍为 2"), Stack->GetStackDepth(), 2);
	TestTrue(TEXT("半程 FOV 应介于 78 与 80 之间"), View.FieldOfView > 78.01f && View.FieldOfView < 79.99f);

	// 再推进 0.15s（累计 0.25s > BlendTime 0.20s）：栈顶收敛至 1.0，底部旧模式应被自动裁剪
	TestTrue(TEXT("混合完成求值应成功"), Stack->EvaluateStack(0.15f, View));
	TestEqual(TEXT("混合完成后底部旧模式应自动裁剪，栈深回到 1"), Stack->GetStackDepth(), 1);
	TestTrue(TEXT("混合完成后 FOV 应等于锁定模式 78"), FMath::IsNearlyEqual(View.FieldOfView, 78.f, 0.01f));

	return true;
}

// ============================================================================
// 6. Character: UEXCharacterMovementComponent 策略优先级栈与单一写入
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEX3CMovementPolicyStackTest, "EX.3C.Movement.PolicyPriorityStack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FEX3CMovementPolicyStackTest::RunTest(const FString& Parameters)
{
	UEXCharacterMovementComponent* CMC = NewObject<UEXCharacterMovementComponent>();
	TestNotNull(TEXT("应成功创建 UEXCharacterMovementComponent"), CMC);
	// 默认 MOVE_None 下 GetMaxSpeed() 返回 0，切至 MOVE_Walking 以测试真实地面移速倍率
	CMC->MovementMode = MOVE_Walking;

	// 初始应为 BasePolicy：OrientToMovement, Rate=500, SpeedScale=1
	TestEqual(TEXT("默认应为 OrientToMovement"), CMC->GetActiveMovementPolicy().RotationPolicy, EEXRotationPolicy::OrientToMovement);
	TestTrue(TEXT("默认 bOrientRotationToMovement=true"), CMC->bOrientRotationToMovement);
	TestFalse(TEXT("默认 bUseControllerDesiredRotation=false"), CMC->bUseControllerDesiredRotation);
	TestTrue(TEXT("默认地面转向速率 500"), FMath::IsNearlyEqual(CMC->RotationRate.Yaw, 500.f, 0.01f));

	// 压入低优先级 Strafe (Priority=20)
	FEXMovementPolicy StrafePolicy;
	StrafePolicy.RotationPolicy = EEXRotationPolicy::ControllerDesired;
	StrafePolicy.RotationRateYaw = 420.f;
	StrafePolicy.MaxSpeedScale = 0.8f;
	StrafePolicy.bAllowMoveInput = true;
	CMC->PushMovementPolicy(TEXT("Strafe"), StrafePolicy, 20);

	TestTrue(TEXT("Strafe 下 bUseControllerDesiredRotation=true"), CMC->bUseControllerDesiredRotation);
	TestFalse(TEXT("Strafe 下 bOrientRotationToMovement=false"), CMC->bOrientRotationToMovement);
	TestTrue(TEXT("Strafe 移速倍率生效"), FMath::IsNearlyEqual(CMC->GetMaxSpeed(), CMC->MaxWalkSpeed * 0.8f, 0.1f));

	// 压入高优先级 Attack (Priority=60)：完全锁转向、禁水平输入
	FEXMovementPolicy AttackPolicy;
	AttackPolicy.RotationPolicy = EEXRotationPolicy::Locked;
	AttackPolicy.MaxSpeedScale = 0.f;
	AttackPolicy.bAllowMoveInput = false;
	CMC->PushMovementPolicy(TEXT("Attack"), AttackPolicy, 60);

	TestTrue(TEXT("Attack 压过 Strafe 后应处于 Locked"), CMC->IsRotationLockedByPolicy());
	TestFalse(TEXT("Locked 下两个 CMC 转向开关均应关闭"), CMC->bUseControllerDesiredRotation || CMC->bOrientRotationToMovement);
	TestTrue(TEXT("bAllowMoveInput=false 时加速度应归零"), CMC->ScaleInputAcceleration(FVector(100.f, 0.f, 0.f)).IsNearlyZero());

	// 弹出 Attack：自动无缝还原到 Strafe
	TestTrue(TEXT("弹出 Attack 应成功"), CMC->PopMovementPolicy(TEXT("Attack")));
	TestFalse(TEXT("弹出 Attack 后不再 Locked"), CMC->IsRotationLockedByPolicy());
	TestTrue(TEXT("弹出 Attack 后应恢复 Strafe 的 ControllerDesired"), CMC->bUseControllerDesiredRotation);
	TestTrue(TEXT("弹出 Attack 后恢复移动输入"), !CMC->ScaleInputAcceleration(FVector(100.f, 0.f, 0.f)).IsNearlyZero());

	// 弹出 Strafe：还原到 BasePolicy
	TestTrue(TEXT("弹出 Strafe 应成功"), CMC->PopMovementPolicy(TEXT("Strafe")));
	TestEqual(TEXT("清空栈后恢复 BasePolicy"), CMC->GetActiveMovementPolicy().RotationPolicy, EEXRotationPolicy::OrientToMovement);
	TestTrue(TEXT("恢复地面转向速率 500"), FMath::IsNearlyEqual(CMC->RotationRate.Yaw, 500.f, 0.01f));

	return true;
}

// ============================================================================
// 7. 3C End-to-End Integration: AEXSandboxCharacter 默认 CMC + Tag 总线驱动 CameraMode + DebugHarness
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEX3CTagBusIntegrationTest, "EX.3C.Integration.TagBusDrivesCameraAndCMC",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FEX3CTagBusIntegrationTest::RunTest(const FString& Parameters)
{
	UWorld* TestWorld = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false);
	TestNotNull(TEXT("应成功创建测试 UWorld"), TestWorld);
	if (!TestWorld)
	{
		return false;
	}

	TestWorld->InitializeActorsForPlay(FURL());
	AEXPlayerState* PS = TestWorld->SpawnActor<AEXPlayerState>();
	AEXSandboxCharacter* Char = TestWorld->SpawnActor<AEXSandboxCharacter>();
	TestNotNull(TEXT("应成功 Spawn AEXPlayerState"), PS);
	TestNotNull(TEXT("应成功 Spawn AEXSandboxCharacter"), Char);
	if (!PS || !Char)
	{
		TestWorld->DestroyWorld(false);
		return false;
	}

	// 1) 验证 AEXSandboxCharacter 已接入自定义策略栈 CMC、EXCamera 与 DebugHarness
	TestNotNull(TEXT("默认 CMC 应为 UEXCharacterMovementComponent"), Char->GetEXCharacterMovement());
	TestNotNull(TEXT("应挂载 UEXCameraComponent"), Char->GetEXCamera());
	TestNotNull(TEXT("应挂载 UFeelDebugHarnessComponent"), Char->GetDebugHarness());

	// 2) 关联 PlayerState（模拟客户端/服务端绑定）并验证 Tag 总线驱动 CameraMode_CombatBias
	Char->SetPlayerState(PS);
	UAbilitySystemComponent* ASC = Char->GetAbilitySystemComponent();
	TestNotNull(TEXT("经 GetPlayerState() 应可拿到 ASC（无需 Controller，兼容 SimulatedProxy）"), ASC);
	ASC->InitAbilityActorInfo(PS, Char);

	UEXCameraComponent* Cam = Char->GetEXCamera();
	FMinimalViewInfo ViewInfo;

	// 空闲态：应处于 ThirdPerson 模式（FOV=80）
	Cam->GetCameraView(0.3f, ViewInfo);
	TestTrue(TEXT("空闲态 FOV 应为 80"), FMath::IsNearlyEqual(ViewInfo.FOV, 80.f, 0.05f));

	// 施加 State.Combat.Attacking 标签：应自动推入 CombatBias（BlendTime=0.12s, FOV=84）
	ASC->AddLooseGameplayTag(TAG_FEEL_STATE_COMBAT_ATTACKING);
	Cam->GetCameraView(0.06f, ViewInfo);
	TestTrue(TEXT("攻击态半程混合 FOV 应处于 (80, 84) 之间"), ViewInfo.FOV > 80.05f && ViewInfo.FOV < 83.95f);
	Cam->GetCameraView(0.10f, ViewInfo);
	TestTrue(TEXT("攻击态收敛后 FOV 应到达 84"), FMath::IsNearlyEqual(ViewInfo.FOV, 84.f, 0.05f));

	// 移除 State.Combat.Attacking 标签：应自动切回 ThirdPerson 并收敛回 80
	ASC->RemoveLooseGameplayTag(TAG_FEEL_STATE_COMBAT_ATTACKING);
	Cam->GetCameraView(0.30f, ViewInfo);
	TestTrue(TEXT("收招后 FOV 应平滑回到 80"), FMath::IsNearlyEqual(ViewInfo.FOV, 80.f, 0.05f));

	// 3) 验证剥离后的 UFeelDebugHarnessComponent 独立工作
	UFeelDebugHarnessComponent* Harness = Char->GetDebugHarness();
	Harness->ResetCsv();
	Harness->AddCsvRow(0, TEXT("Attack.Light"), TEXT("Startup"), 16.6f);
	Harness->AddCsvRow(1, TEXT("Attack.Light"), TEXT("Active"), 16.6f);
	TestEqual(TEXT("Harness CSV 应记录 2 行"), Harness->GetCsvRowCount(), 2);
	Harness->ResetCsv();
	TestEqual(TEXT("ResetCsv 后应为 0 行"), Harness->GetCsvRowCount(), 0);

	TestWorld->DestroyWorld(false);
	return true;
}

// ============================================================================
// 8. Stage G: 薄壳 GA_FeelBlock 周期耗气 + 同帧格挡受击气空触发 GA_GuardBreak + CMC(100) + 互斥拦截
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEX3CGASBlockAndGuardBreakTest, "EX.3C.GAS.BlockDrainAndGuardBreak",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FEX3CGASBlockAndGuardBreakTest::RunTest(const FString& Parameters)
{
	FEXScopedTestWorld Scoped;
	UWorld* TestWorld = Scoped.World;
	TestNotNull(TEXT("应成功创建测试 UWorld"), TestWorld);
	if (!TestWorld)
	{
		return false;
	}

	AEXPlayerState* PS = TestWorld->SpawnActor<AEXPlayerState>();
	AEXSandboxCharacter* Char = TestWorld->SpawnActor<AEXSandboxCharacter>();
	AFeelTrainingDummy* Dummy = TestWorld->SpawnActor<AFeelTrainingDummy>();
	if (!PS || !Char || !Dummy)
	{
		return false;
	}

	Char->SetPlayerState(PS);
	PS->RefreshAbilityActorInfo(Char);

	UAbilitySystemComponent* ASC = Char->GetAbilitySystemComponent();
	UFeelCombatComponent* Combat = Char->GetFeelCombat();
	UFeelDamageableComponent* Damageable = Char->GetDamageable();
	UEXCharacterMovementComponent* CMC = Char->GetEXCharacterMovement();
	TestNotNull(TEXT("ASC 有效"), ASC);
	TestNotNull(TEXT("Combat 有效"), Combat);
	TestNotNull(TEXT("Damageable 有效"), Damageable);
	TestNotNull(TEXT("CMC 有效"), CMC);

	// 1) 激活薄壳 GA_FeelBlock：授予 State.Combat.Blocking，并向 CMC 压入 FeelBlock(Priority=40)
	TestTrue(TEXT("StartBlock 应成功激活 GA_FeelBlock"), Combat->StartBlock());
	TestTrue(TEXT("应持有 State.Combat.Blocking 标签"), ASC->HasMatchingGameplayTag(TAG_FEEL_STATE_COMBAT_BLOCKING));
	TestTrue(TEXT("CMC 应压入 FeelBlock 策略"), CMC->HasMovementPolicy(TEXT("FeelBlock")));
	TestEqual(TEXT("格挡态转向策略应为 ControllerDesired"),
		CMC->GetActiveMovementPolicy().RotationPolicy, EEXRotationPolicy::ControllerDesired);

	// 2) 推进世界 0.25s（> 0.20s 周期）：UGE_QiDrainBlocking 周期自动扣 4 气（零 Tick 轮询）
	Scoped.StepTime(0.25f, 0.05f);
	const float QiAfterDrain = Char->GetQi()->GetQi();
	TestTrue(TEXT("格挡周期 GE 应已扣气（100 -> 96）"), QiAfterDrain < 99.f && FMath::IsNearlyEqual(QiAfterDrain, 96.f, 0.1f));

	// 3) 格挡中受击（未气空）：扣 25 格挡气，免伤（Health 保持 100）
	const EFeelHitOutcome BlockOutcome = Damageable->ApplyHit(20.f, Dummy, 0, 25.f);
	TestEqual(TEXT("未破防格挡应返回 Blocked"), BlockOutcome, EFeelHitOutcome::Blocked);
	TestEqual(TEXT("格挡未破防时 Health 应保持 100"), Damageable->GetHealth(), 100.f);
	TestTrue(TEXT("格挡受击后 Qi 应降至 71"), FMath::IsNearlyEqual(Char->GetQi()->GetQi(), 71.f, 0.1f));

	// 4) 格挡中受重击致气空（71 - 80 -> 0）：同帧触发 Event.Combat.GuardBreak → GA_GuardBreak
	const EFeelHitOutcome BreakOutcome = Damageable->ApplyHit(15.f, Dummy, 0, 80.f);
	TestEqual(TEXT("气空受击应返回 GuardBroken"), BreakOutcome, EFeelHitOutcome::GuardBroken);
	TestTrue(TEXT("气应归零"), FMath::IsNearlyEqual(Char->GetQi()->GetQi(), 0.f, 0.01f));
	TestFalse(TEXT("破防应自动取消格挡并移除 State.Combat.Blocking"), ASC->HasMatchingGameplayTag(TAG_FEEL_STATE_COMBAT_BLOCKING));
	TestTrue(TEXT("应授予 State.Combat.GuardBroken"), ASC->HasMatchingGameplayTag(TAG_FEEL_STATE_COMBAT_GUARD_BROKEN));
	TestTrue(TEXT("CMC 应压入最高优先级 FeelGuardBreak(100) 策略"), CMC->HasMovementPolicy(TEXT("FeelGuardBreak")));
	TestTrue(TEXT("破防硬直期间 CMC 应锁向且禁水平输入"),
		CMC->IsRotationLockedByPolicy() && !CMC->GetActiveMovementPolicy().bAllowMoveInput);

	// 5) 破防互斥铁律（气架构 §7.3）：GuardBroken 期间禁止起格挡、精防与攻击能力
	TestFalse(TEXT("破防期间禁止重新 StartBlock"), Combat->StartBlock());
	TestFalse(TEXT("破防期间禁止 TryParry"), Combat->TryParry());
	TestFalse(TEXT("破防期间 GAS 拒绝激活 GA_FeelAttack"),
		ASC->TryActivateAbilitiesByTag(FGameplayTagContainer(TAG_FEEL_ABILITY_ATTACK), false));

	// 6) 纯气空破防验证（不写血量铁律 §7.7）：推进 1.6s 自然结束破防，再由纯耗气归零触发破防不得修改 Health
	Scoped.StepTime(1.6f, 0.05f);
	TestFalse(TEXT("1.6s 后破防硬直应自然到期"), ASC->HasMatchingGameplayTag(TAG_FEEL_STATE_COMBAT_GUARD_BROKEN));
	TestFalse(TEXT("破防到期后应自动弹出 FeelGuardBreak 策略"), CMC->HasMovementPolicy(TEXT("FeelGuardBreak")));

	ASC->SetNumericAttributeBase(UFeelAttributeSet::GetHealthAttribute(), 100.f);
	ASC->SetNumericAttributeBase(UFeelAttributeSet::GetQiAttribute(), 4.f);
	TestTrue(TEXT("有气时应可重新 StartBlock"), Combat->StartBlock());
	Scoped.StepTime(0.25f, 0.05f); // 4 -> 0 纯周期耗空触发破防
	TestTrue(TEXT("纯周期耗气归零应触发破防"), ASC->HasMatchingGameplayTag(TAG_FEEL_STATE_COMBAT_GUARD_BROKEN));
	TestEqual(TEXT("纯破防绝不得修改 Health（保持 100）"), Damageable->GetHealth(), 100.f);

	return true;
}

// ============================================================================
// 9. Stage G: 120ms 精防窗口（GA_FeelParry）弹反免伤免扣气 + 削敌气（Dummy ASC 统一通道）+ 自动过期
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEX3CGASParryShredsAttackerQiTest, "EX.3C.GAS.ParryShredsAttackerQi",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FEX3CGASParryShredsAttackerQiTest::RunTest(const FString& Parameters)
{
	FEXScopedTestWorld Scoped;
	UWorld* TestWorld = Scoped.World;
	TestNotNull(TEXT("应成功创建测试 UWorld"), TestWorld);
	if (!TestWorld)
	{
		return false;
	}

	AEXPlayerState* PS = TestWorld->SpawnActor<AEXPlayerState>();
	AEXSandboxCharacter* Char = TestWorld->SpawnActor<AEXSandboxCharacter>();
	AFeelTrainingDummy* Dummy = TestWorld->SpawnActor<AFeelTrainingDummy>();
	if (!PS || !Char || !Dummy)
	{
		return false;
	}

	Char->SetPlayerState(PS);
	PS->RefreshAbilityActorInfo(Char);

	// 确保木桩 ASC 与 Qi=100 就绪
	UAbilitySystemComponent* DummyASC = Dummy->GetAbilitySystemComponent();
	TestNotNull(TEXT("Dummy 应持有 ASC"), DummyASC);
	DummyASC->InitAbilityActorInfo(Dummy, Dummy);
	DummyASC->SetNumericAttributeBase(UFeelAttributeSet::GetMaxQiAttribute(), 100.f);
	DummyASC->SetNumericAttributeBase(UFeelAttributeSet::GetQiAttribute(), 100.f);

	UAbilitySystemComponent* PlayerASC = Char->GetAbilitySystemComponent();
	UFeelCombatComponent* Combat = Char->GetFeelCombat();
	UFeelDamageableComponent* Damageable = Char->GetDamageable();

	// 1) 点按开启 120ms 精防窗口
	TestTrue(TEXT("TryParry 应激活 GA_FeelParry"), Combat->TryParry());
	TestTrue(TEXT("应授予 State.Combat.ParryWindow"), PlayerASC->HasMatchingGameplayTag(TAG_FEEL_STATE_COMBAT_PARRY_WINDOW));

	// 2) 窗口内重复点按应被 ActivationBlockedTags(ParryWindow) 阻止
	TestFalse(TEXT("精防窗口内不得叠放重复精防"), Combat->TryParry());

	// 3) 窗口内受击：精防成功 → 玩家 0 伤 0 耗气，木桩被削 30 气（100 -> 70）
	bool bParryDelegateFired = false;
	float DelegateShred = 0.f;
	Damageable->OnParried.AddLambda([&](AActor* Attacker, float Shredded)
	{
		bParryDelegateFired = (Attacker == Dummy);
		DelegateShred = Shredded;
	});

	const EFeelHitOutcome Outcome = Damageable->ApplyHit(30.f, Dummy, 4, 25.f);
	TestEqual(TEXT("窗口内受击应返回 Parried"), Outcome, EFeelHitOutcome::Parried);
	TestTrue(TEXT("OnParried 广播应携带攻击方与削气量"), bParryDelegateFired && FMath::IsNearlyEqual(DelegateShred, 30.f, 0.1f));
	TestEqual(TEXT("精防后玩家 Health 应保持 100"), Damageable->GetHealth(), 100.f);
	TestEqual(TEXT("精防后玩家 Qi 应保持 100"), Char->GetQi()->GetQi(), 100.f);
	TestTrue(TEXT("木桩 Qi 应被精防削至 70"),
		FMath::IsNearlyEqual(DummyASC->GetNumericAttribute(UFeelAttributeSet::GetQiAttribute()), 70.f, 0.1f));

	// 4) 推进 0.15s（> 120ms）：精防窗口 Duration GE 自动到期卸载标签
	Scoped.StepTime(0.15f, 0.03f);
	TestFalse(TEXT("120ms 后 State.Combat.ParryWindow 应自动消失"),
		PlayerASC->HasMatchingGameplayTag(TAG_FEEL_STATE_COMBAT_PARRY_WINDOW));

	return true;
}

// ============================================================================
// 10. Stage G: ReserveFloor 精确边界（Qi == Cost + Floor）与命中回气（QiGainOnHit）
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEX3CGASQiBoundaryAndGainTest, "EX.3C.GAS.QiReserveFloorAndGainOnHit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FEX3CGASQiBoundaryAndGainTest::RunTest(const FString& Parameters)
{
	FEXScopedTestWorld Scoped;
	UWorld* TestWorld = Scoped.World;
	TestNotNull(TEXT("应成功创建测试 UWorld"), TestWorld);
	if (!TestWorld)
	{
		return false;
	}

	AEXPlayerState* PS = TestWorld->SpawnActor<AEXPlayerState>();
	AEXSandboxCharacter* Char = TestWorld->SpawnActor<AEXSandboxCharacter>();
	if (!PS || !Char)
	{
		return false;
	}

	Char->SetPlayerState(PS);
	PS->RefreshAbilityActorInfo(Char);

	UAbilitySystemComponent* ASC = Char->GetAbilitySystemComponent();
	UFeelQiComponent* QiComp = Char->GetQi();
	TestNotNull(TEXT("QiComp 有效"), QiComp);

	// 精确边界：Qi = 80, ReserveFloor = 20, Heavy Cost = 60 → Qi == Cost + Floor 必须放行
	ASC->SetNumericAttributeBase(UFeelAttributeSet::GetQiAttribute(), 80.f);
	TestTrue(TEXT("精确边界 Qi=80, Cost=60, Floor=20 应允许"), QiComp->CanAfford(60.f));
	TestFalse(TEXT("超界 Cost=60.5 应拒绝"), QiComp->CanAfford(60.5f));

	FString Reason;
	TestTrue(TEXT("边界 Spend(60) 应成功"), QiComp->Spend(60.f, Char, Reason));
	TestTrue(TEXT("扣气后 Qi 应精确停在 ReserveFloor(20)"), FMath::IsNearlyEqual(QiComp->GetQi(), 20.f, 0.01f));

	// 处于 ReserveFloor 时禁止继续主动消费，且失败不得改动 Qi
	TestFalse(TEXT("Qi=20 时 Spend(1) 必须拒绝"), QiComp->Spend(1.f, Char, Reason));
	TestFalse(TEXT("拒绝必须返回可读原因"), Reason.IsEmpty());
	TestTrue(TEXT("被拒后 Qi 仍保持 20"), FMath::IsNearlyEqual(QiComp->GetQi(), 20.f, 0.01f));

	// 命中回气（模拟服务端确认命中后的 QiGainOnHit = 10）
	TestTrue(TEXT("Gain(10) 应成功回气"), QiComp->Gain(10.f, Char));
	TestTrue(TEXT("回气后 Qi 应为 30"), FMath::IsNearlyEqual(QiComp->GetQi(), 30.f, 0.01f));

	return true;
}

// ============================================================================
// 11. Hitbox: 多目标横斩扫掠 + 单招防重复命中 + 阵营友伤过滤 + 无敌帧（IFrame）拦截
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEX3CHitboxSweepDedupTest, "EX.3C.Hitbox.SweepDedupTeamAndIFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FEX3CHitboxSweepDedupTest::RunTest(const FString& Parameters)
{
	FEXScopedTestWorld Scoped;
	UWorld* TestWorld = Scoped.World;
	TestNotNull(TEXT("应成功创建测试 UWorld"), TestWorld);
	if (!TestWorld)
	{
		return false;
	}

	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	AEXPlayerState* PS = TestWorld->SpawnActor<AEXPlayerState>(FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
	AEXSandboxCharacter* Player = TestWorld->SpawnActor<AEXSandboxCharacter>(FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
	AEXSandboxCharacter* Ally = TestWorld->SpawnActor<AEXSandboxCharacter>(FVector(100.f, -95.f, 0.f), FRotator::ZeroRotator, SpawnParams);
	AFeelEnemyCharacter* Enemy1 = TestWorld->SpawnActor<AFeelEnemyCharacter>(FVector(110.f, 0.f, 0.f), FRotator(0.f, 180.f, 0.f), SpawnParams);
	AFeelEnemyCharacter* Enemy2 = TestWorld->SpawnActor<AFeelEnemyCharacter>(FVector(120.f, 95.f, 0.f), FRotator(0.f, 180.f, 0.f), SpawnParams);
	if (!PS || !Player || !Ally || !Enemy1 || !Enemy2)
	{
		return false;
	}

	Player->SetPlayerState(PS);
	PS->RefreshAbilityActorInfo(Player);
	Enemy1->bAutoAttack = false;
	Enemy2->bAutoAttack = false;
	Enemy1->DispatchBeginPlay();
	Enemy2->DispatchBeginPlay();

	// 开启一次横斩判定窗（MaxTargets=0 允许命中多个敌方目标，默认 MaxHitsPerTarget=1）
	FFeelHitboxSweepSpec Spec;
	Spec.Damage = 15.f;
	Spec.GuardQiDamage = 25.f;
	Spec.QiGainOnHit = 10.f;
	Spec.VictimHitstopFrames = 0;
	Spec.MaxTargets = 0;
	Spec.MaxHitsPerTarget = 1;
	Spec.AttackerTeam = EFeelCombatTeam::Player;
	Spec.FallbackLocalOffset = FVector(40.f, 0.f, 0.f);
	Spec.FallbackForwardLength = 150.f;
	Spec.FallbackRadius = 115.f;

	UFeelHitboxComponent* Hitbox = Player->GetHitbox();
	TestNotNull(TEXT("Player 应挂载 UFeelHitboxComponent"), Hitbox);
	Hitbox->BeginHitWindow(Spec);

	// 1) 首帧扫掠：应同时命中 Enemy1 与 Enemy2，且不伤及同阵营 Ally
	const int32 FirstFrameHits = Hitbox->SampleHitWindow(0);
	TestEqual(TEXT("首帧横斩应命中 2 名敌兵"), FirstFrameHits, 2);
	TestTrue(TEXT("Enemy1 应扣 15 血（100 -> 85）"), FMath::IsNearlyEqual(Enemy1->GetDamageable()->GetHealth(), 85.f, 0.1f));
	TestTrue(TEXT("Enemy2 应扣 15 血（100 -> 85）"), FMath::IsNearlyEqual(Enemy2->GetDamageable()->GetHealth(), 85.f, 0.1f));
	TestTrue(TEXT("同阵营友军 Ally 不得受伤害（保持 100）"), FMath::IsNearlyEqual(Ally->GetDamageable()->GetHealth(), 100.f, 0.1f));

	// 2) 同招第 2 帧继续扫掠：单招去重表必须阻止重复伤害
	const int32 SecondFrameHits = Hitbox->SampleHitWindow(1);
	TestEqual(TEXT("同招第 2 帧去重后新命中数应为 0"), SecondFrameHits, 0);
	TestTrue(TEXT("Enemy1 血量保持 85，未被重复结算"), FMath::IsNearlyEqual(Enemy1->GetDamageable()->GetHealth(), 85.f, 0.1f));
	Hitbox->EndHitWindow();

	// 3) 多段斩计数去重测试（MaxHitsPerTarget=2 + MinRehitInterval=0.10s，帧率无关）
	Spec.MaxHitsPerTarget = 2;
	Spec.MinRehitInterval = 0.10f;
	Spec.Damage = 10.f;
	Hitbox->BeginHitWindow(Spec);
	TestEqual(TEXT("多段斩第 1 段命中 2 敌"), Hitbox->SampleHitWindow(0), 2);
	TestEqual(TEXT("同瞬间未满 MinRehitInterval 不得再次命中"), Hitbox->SampleHitWindow(1), 0);
	Scoped.StepTime(0.12f, 0.04f);
	TestEqual(TEXT("超过 0.10s 间隔后应触发第 2 段命中"), Hitbox->SampleHitWindow(2), 2);
	Scoped.StepTime(0.12f, 0.04f);
	TestEqual(TEXT("达到 MaxHitsPerTarget=2 上限后不得再触发第 3 段"), Hitbox->SampleHitWindow(3), 0);
	Hitbox->EndHitWindow();
	TestTrue(TEXT("Enemy1 经过 2 段 × 10 伤后血量应为 65"), FMath::IsNearlyEqual(Enemy1->GetDamageable()->GetHealth(), 65.f, 0.1f));

	// 4) 无敌帧（State.Combat.IFrame）测试：给 Enemy1 挂无敌标签后重开判定窗
	Spec.MaxHitsPerTarget = 1;
	Spec.Damage = 15.f;
	Enemy1->GetAbilitySystemComponent()->AddLooseGameplayTag(TAG_FEEL_STATE_COMBAT_IFRAME);
	Hitbox->BeginHitWindow(Spec);
	const int32 IFrameRunHits = Hitbox->SampleHitWindow(0);
	Hitbox->EndHitWindow();
	TestEqual(TEXT("Enemy1 无敌时仅 Enemy2 应被命中（共 1 名）"), IFrameRunHits, 1);
	TestTrue(TEXT("无敌帧中的 Enemy1 血量保持 65"), FMath::IsNearlyEqual(Enemy1->GetDamageable()->GetHealth(), 65.f, 0.1f));
	TestTrue(TEXT("非无敌 Enemy2 血量降至 50"), FMath::IsNearlyEqual(Enemy2->GetDamageable()->GetHealth(), 50.f, 0.1f));

	return true;
}

// ============================================================================
// 11b. Hurtbox: 身体部位倍率表（BoneName/ComponentName）+ 四向受击方向 + 三段式伤害管道
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEX3CHurtboxBodyPartsPipelineTest, "EX.3C.Hurtbox.BodyPartsAndThreeStagePipeline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FEX3CHurtboxBodyPartsPipelineTest::RunTest(const FString& Parameters)
{
	FEXScopedTestWorld Scoped;
	UWorld* TestWorld = Scoped.World;
	TestNotNull(TEXT("应成功创建测试 UWorld"), TestWorld);
	if (!TestWorld)
	{
		return false;
	}

	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	AFeelEnemyCharacter* Target = TestWorld->SpawnActor<AFeelEnemyCharacter>(FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
	if (!Target)
	{
		return false;
	}
	Target->bAutoAttack = false;
	Target->DispatchBeginPlay();

	UFeelDamageableComponent* Dmg = Target->GetDamageable();
	TestNotNull(TEXT("Target 应持有 UFeelDamageableComponent"), Dmg);

	// 1) 配置身体部位受击盒映射表：头部弱点 1.5x（按 BoneName），护盾组件 0.5x（按 ComponentName）
	FFeelHurtboxPart HeadPart;
	HeadPart.BoneName = TEXT("head");
	HeadPart.DamageMultiplier = 1.5f;
	HeadPart.GuardQiMultiplier = 1.25f;
	Dmg->HurtboxParts.Add(HeadPart);

	FFeelHurtboxPart ArmorPart;
	ArmorPart.ComponentName = TEXT("ArmorPlate");
	ArmorPart.DamageMultiplier = 0.5f;
	Dmg->HurtboxParts.Add(ArmorPart);

	// 验证四向受击方向计算（Target 朝向 +X，右侧为 +Y）
	TestEqual(TEXT("前方受击应判 Front"), Dmg->ComputeHitDirection(FVector(100.f, 0.f, 0.f), true, nullptr), EFeelHitDirection::Front);
	TestEqual(TEXT("后方受击应判 Back"),  Dmg->ComputeHitDirection(FVector(-100.f, 0.f, 0.f), true, nullptr), EFeelHitDirection::Back);
	TestEqual(TEXT("右侧受击应判 Right"), Dmg->ComputeHitDirection(FVector(0.f, 100.f, 0.f), true, nullptr), EFeelHitDirection::Right);
	TestEqual(TEXT("左侧受击应判 Left"),  Dmg->ComputeHitDirection(FVector(0.f, -100.f, 0.f), true, nullptr), EFeelHitDirection::Left);

	// 2) Stage 1 (Precalculation 增伤 +20%) + 头部 1.5x：20 * 1.5 * 1.2 = 36 真实扣血（100 -> 64）
	bool bTakenFired = false;
	float TakenDmg = 0.f;
	EFeelHitDirection TakenDir = EFeelHitDirection::Front;

	const FDelegateHandle PreCalcHandle = Dmg->OnPreCalculateDamage.AddLambda([](FFeelDamageContext& Ctx)
	{
		Ctx.CalculatedDamage *= 1.2f;
	});
	const FDelegateHandle TakenHandle = Dmg->OnDamageTaken.AddLambda([&](const FFeelDamageContext& Ctx)
	{
		bTakenFired = true;
		TakenDmg = Ctx.CalculatedDamage;
		TakenDir = Ctx.HitDirection;
	});

	FFeelDamageContext HeadCtx;
	HeadCtx.BaseDamage = 20.f;
	HeadCtx.HitBoneName = TEXT("head");
	HeadCtx.ImpactPoint = FVector(-80.f, 0.f, 0.f);
	HeadCtx.bHasImpactPoint = true;

	const EFeelHitOutcome HeadOutcome = Dmg->ApplyDamageContext(HeadCtx);
	TestEqual(TEXT("头部命中应返回 Hit"), HeadOutcome, EFeelHitOutcome::Hit);
	TestTrue(TEXT("20 * 1.5(头部) * 1.2(Stage1增益) = 36，血量应降至 64"),
		FMath::IsNearlyEqual(Dmg->GetHealth(), 64.f, 0.1f));
	TestTrue(TEXT("Stage3 OnDamageTaken 应广播准确伤害与背后受击方向"),
		bTakenFired && FMath::IsNearlyEqual(TakenDmg, 36.f, 0.1f) && TakenDir == EFeelHitDirection::Back);

	Dmg->OnPreCalculateDamage.Remove(PreCalcHandle);

	// 3) 护盾组件 0.5x：20 * 0.5 = 10（64 -> 54）
	FFeelDamageContext ArmorCtx;
	ArmorCtx.BaseDamage = 20.f;
	ArmorCtx.HitComponentName = TEXT("ArmorPlate");
	Dmg->ApplyDamageContext(ArmorCtx);
	TestTrue(TEXT("护盾组件 0.5x 后血量应降至 54"), FMath::IsNearlyEqual(Dmg->GetHealth(), 54.f, 0.1f));

	// 4) Stage 2 (Pretake 护盾拦截 bNegated=true)：0 伤害，血量保持 54
	const FDelegateHandle PreTakeHandle = Dmg->OnPreTakeDamage.AddLambda([](FFeelDamageContext& Ctx)
	{
		Ctx.bNegated = true;
	});
	FFeelDamageContext NegatedCtx;
	NegatedCtx.BaseDamage = 50.f;
	const EFeelHitOutcome NegatedOutcome = Dmg->ApplyDamageContext(NegatedCtx);
	TestEqual(TEXT("Stage2 拦截应返回 Ignored"), NegatedOutcome, EFeelHitOutcome::Ignored);
	TestTrue(TEXT("被拦截后血量应保持 54"), FMath::IsNearlyEqual(Dmg->GetHealth(), 54.f, 0.1f));

	Dmg->OnPreTakeDamage.Remove(PreTakeHandle);
	Dmg->OnDamageTaken.Remove(TakenHandle);
	return true;
}

// ============================================================================
// 12. Combatant End-to-End: 敌兵真实刀刃伤害盒扫掠 vs 玩家 120ms 精防弹反 & 格挡破防
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEX3CEnemyRealHitboxVsPlayerTest, "EX.3C.Combatant.EnemyRealHitboxVsPlayerParryAndBlock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FEX3CEnemyRealHitboxVsPlayerTest::RunTest(const FString& Parameters)
{
	FEXScopedTestWorld Scoped;
	UWorld* TestWorld = Scoped.World;
	TestNotNull(TEXT("应成功创建测试 UWorld"), TestWorld);
	if (!TestWorld)
	{
		return false;
	}

	AEXPlayerState* PS = TestWorld->SpawnActor<AEXPlayerState>();
	AEXSandboxCharacter* Player = TestWorld->SpawnActor<AEXSandboxCharacter>(FVector(150.f, 0.f, 0.f), FRotator(0.f, 180.f, 0.f));
	AFeelEnemyCharacter* Enemy = TestWorld->SpawnActor<AFeelEnemyCharacter>(FVector::ZeroVector, FRotator::ZeroRotator);
	if (!PS || !Player || !Enemy)
	{
		return false;
	}

	Player->SetPlayerState(PS);
	PS->RefreshAbilityActorInfo(Player);
	Enemy->ExplicitTarget = Player;
	Enemy->bAutoAttack = false;
	Enemy->bChaseTarget = false;
	Enemy->WindupDuration = 0.20f;
	Enemy->ActiveDuration = 0.20f;
	Enemy->RecoveryDuration = 0.20f;
	Enemy->AttackDamage = 20.f;
	Enemy->AttackGuardQiDamage = 30.f;
	Enemy->DispatchBeginPlay();

	// 验证敌兵复用了与玩家一致的 3C + GAS + Hitbox 核心基础设施
	TestNotNull(TEXT("Enemy 默认 CMC 应为 UEXCharacterMovementComponent"), Enemy->GetEXCharacterMovement());
	TestNotNull(TEXT("Enemy 应挂载 UFeelHitboxComponent"), Enemy->GetHitbox());
	TestEqual(TEXT("Enemy 初始 Qi 应为 100"), Enemy->GetQi()->GetQi(), 100.f);

	// ---- 场景 A：敌兵真实刀刃挥击 vs 玩家 120ms 精防 ----
	TestTrue(TEXT("Enemy 应成功发起攻击循环"), Enemy->TriggerAttackCycle());
	TestEqual(TEXT("起手应处于 Windup 前摇预警态"), Enemy->GetEnemyCombatState(), EFeelEnemyCombatState::Windup);

	// 推进前摇至 Active 判定帧边缘
	Scoped.StepTime(0.21f, 0.03f);
	TestEqual(TEXT("前摇结束应进入 Active 判定态"), Enemy->GetEnemyCombatState(), EFeelEnemyCombatState::Active);

	// 玩家开启 120ms 精防窗口并推进判定帧，让敌兵真实挥动刀刃物理扫中玩家胶囊体
	TestTrue(TEXT("玩家开启 120ms 精防窗口"), Player->GetFeelCombat()->TryParry());
	Scoped.StepTime(0.11f, 0.02f);

	TestEqual(TEXT("精防弹反后玩家 Health 保持 100"), Player->GetDamageable()->GetHealth(), 100.f);
	TestEqual(TEXT("精防弹反后玩家 Qi 保持 100"), Player->GetQi()->GetQi(), 100.f);
	TestTrue(TEXT("敌兵 Qi 应被玩家精防削至 70（100 - 30）"), FMath::IsNearlyEqual(Enemy->GetQi()->GetQi(), 70.f, 0.1f));
	TestEqual(TEXT("敌兵被精防弹反后应立刻进入 Staggered 硬直态"), Enemy->GetEnemyCombatState(), EFeelEnemyCombatState::Staggered);
	TestFalse(TEXT("进入硬直后敌兵伤害盒必须立即关闭"), Enemy->GetHitbox()->IsHitWindowActive());

	// ---- 场景 B：敌兵真实刀刃挥击 vs 玩家残气格挡 → 同帧气空破防 + 伤害结算 ----
	Scoped.StepTime(0.15f, 0.03f); // 等待精防窗口过期
	Enemy->ResetCombatant();
	Player->GetAbilitySystemComponent()->SetNumericAttributeBase(UFeelAttributeSet::GetQiAttribute(), 20.f);
	TestTrue(TEXT("玩家举盾格挡"), Player->GetFeelCombat()->StartBlock());

	TestTrue(TEXT("Enemy 发起第二次真实挥击"), Enemy->TriggerAttackCycle());
	Scoped.StepTime(0.42f, 0.02f); // 完整走完 Windup(0.20) + Active(0.20)

	TestTrue(TEXT("玩家残气格挡应气空（Qi=0）"), FMath::IsNearlyEqual(Player->GetQi()->GetQi(), 0.f, 0.1f));
	TestTrue(TEXT("玩家应进入破防硬直态（State.Combat.GuardBroken）"), Player->GetFeelCombat()->IsGuardBroken());
	TestFalse(TEXT("破防应自动解除格挡态"), Player->GetFeelCombat()->IsBlocking());
	TestTrue(TEXT("同帧破防后应真实结算伤害（Health 从 100 降至 80）"),
		FMath::IsNearlyEqual(Player->GetDamageable()->GetHealth(), 80.f, 0.1f));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
