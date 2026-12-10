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
#include "Feel/Combat/FeelGameplayTags.h"
#include "Feel/Combat/FeelQiComponent.h"
#include "Feel/Combat/FeelQiEffects.h"
#include "Feel/Debug/FeelDebugHarnessComponent.h"
#include "Input/EXInputSubsystem.h"
#include "Input/EXInputTags.h"
#include "Input/EXInputTrace.h"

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

#endif // WITH_DEV_AUTOMATION_TESTS
