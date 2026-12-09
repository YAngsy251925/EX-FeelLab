// EX 输入层 — 时间轴
//
// 定长环形缓冲（256 条，2 的幂），下标 = Seq & 255。
// 记录是历史事实：映射重建时不清空；按住状态只认引擎发来的 Canceled / Completed。
#pragma once

#include "CoreMinimal.h"
#include "Input/EXInputTypes.h"

class FEXInputTrace
{
public:
	static constexpr int32 Capacity = 256;

	/** 写入一条记录，分配 Seq 并返回 */
	uint64 Push(const FEXInputRecord& Record);

	const FEXInputRecord* Find(uint64 Seq) const;

	/** 已分配的最大 Seq；空时间轴返回 0 */
	uint64 GetSeqWatermark() const { return NextSeq > 1 ? NextSeq - 1 : 0; }

	const FEXInputRecord* GetLastEdgeSince(const FGameplayTag& Tag, ETriggerEvent Phase, uint64 SinceSeq) const;
	bool HasEdgeSince(const FGameplayTag& Tag, ETriggerEvent Phase, uint64 SinceSeq) const;

	/** 从新到旧找该标签第一条边沿：Started 视为按住 */
	bool IsHeld(const FGameplayTag& Tag) const;

	/** 最近 Seconds 秒内是否有该标签的 Started */
	bool WasPressedWithin(const FGameplayTag& Tag, double WallNow, double Seconds) const;

	bool SetOutcome(uint64 Seq, EEXInputOutcome Outcome);

	/** 从新到旧遍历最多 Count 条存活记录 */
	void ForEachRecent(int32 Count, TFunctionRef<void(const FEXInputRecord&)> Fn) const;

	int32 NumAlive() const;

	void Reset();

private:
	const FEXInputRecord* GetAt(uint64 Seq) const;
	FEXInputRecord* GetMutableAt(uint64 Seq);

	FEXInputRecord Records[Capacity];
	uint64 NextSeq = 1;
};
