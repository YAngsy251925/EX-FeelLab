// Feel Lab — 世界空间重定向修正
//
// 问题：Mixamo 是 T-pose，UE Mannequin 是 A-pose。IK Retargeter 若未对齐两侧 retarget pose，
// 直接搬局部旋转会让整条上肢偏 40–50°（U11 实测：均值 48°，手/小臂 ~96°）。
//
// 做法（世界空间重定向 / 标准 retargeting 公式）：
//   1. 两侧各自算出 rest 的「组件空间朝向」Qrest
//   2. 逐骨求常量校正 C(b) = QrestTgt(b) * QrestSrc(b)^-1
//   3. 逐帧：desiredWorld(b) = C(b) * animWorldSrc(b)
//            localTgt(b)    = worldTgt(parent)^-1 * desiredWorld(b)
//   这样目标骨骼的世界朝向与源一致，T/A pose 差异被 C(b) 吸收掉。
//
// 只改写旋转；根骨（pelvis）的平移按身高比缩放后搬运，其余骨骼保留目标 rest 平移。
#pragma once

namespace FeelRetargetFix
{
	/** 用世界空间重定向把 Source 的动作写进 Target（就地改写，Montage 引用不变）。返回是否成功。 */
	bool Apply(class UAnimSequence* Source, class UAnimSequence* Target);
}
