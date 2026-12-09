# Feel Lab — 招式数据架构 v1（DataTable 驱动）

> 目标：招式配置从「ini + 单个 DataAsset」迁移到「Excel → CSV → DataTable」，
> 让策划/美术用表格维护，程序只维护结构与校验。
> 本文先讲业界范式与取舍，再给落地设计。

---

## 1. 现状与问题

当前实现：

```
EX/Config/DefaultGame.ini [FeelLab]
  SampleMoveAnim / SampleMoveMontage      ← 给编辑器自动绑定指路
/Game/Feel/DA_Light_Atk_01 (UCombatMoveDataAsset)
  StartupFrames / ActiveFrames / RecoveryFrames / CancelWindows / ...
```

三个问题：

1. **ini 不是招式配置的地方**：它只能表达"一个样例指向"，表达不了 N 个招式
2. **每个招式一个资产**：招式一多，横向对比（谁的 Active 最长、谁的取消窗口最宽）必须逐个打开
3. **数值与资产混杂**：帧数是策划要调的，Montage 是美术产出的，两者变更节奏不同

---

## 2. 业界范式（调研结论）

### 2.1 Epic 官方：DataTable + Excel/CSV

Epic 官方文档明确把 DataTable 定位为「策划在 Excel 维护、导入引擎自动生效」的通道；
行结构必须继承 `FTableRowBase`，列名与 UStruct 字段 1:1 映射，资产引用以路径字符串写入。
（[Data Driven Gameplay Elements](https://dev.epicgames.com/documentation/unreal-engine/data-driven-gameplay-elements-in-unreal-engine?application_version=5.8)）

关键补充能力：UE5 起 `FTableRowBase::IsDataValid(FDataValidationContext&)` 会被
`UDataTable::IsDataValid` 逐行调用，配合 **Data Validation** 插件可在编辑器里直接看到
"第 X 行第 Y 列不合法"，无需自建校验 UI。
（[FTableRowBase::IsDataValid 用法](https://grep.app/search?q=FTableRowBase%3a%3aIsDataValid)、
[UnrealDataTableValidation](https://github.com/Wellwick/UnrealDataTableValidation)）

### 2.2 Lyra：AbilitySet 解决"给谁哪些能力"，不解决"招式数值"

Lyra 用 `ULyraAbilitySet`（DataAsset）把 GA / GE / AttributeSet 打包授予角色
（[Abilities in Lyra](https://dev.epicgames.com/documentation/unreal-engine/abilities-in-lyra-in-unreal-engine?application_version=5.0)）。
它管的是**能力的授予与回收**，招式本身的帧数据、窗口、蒙太奇并不在表里。

对我们的启示：**"谁能放什么"（AbilitySet）与"这招是什么"（MoveRow）应当分两层**，
不要混成一张表。

### 2.3 社区/模板项目：连击树用 DataTable + DataAsset 混合

常见做法是「DataTable 存连击节点（next move / 输入窗口），DataAsset 或 Montage 承载表现」，
并明确写到"后期改为 Excel 导入"——说明**表格是作者层的自然归宿**。
（[UE 5.6 模板：基于数据表格与数据资产的连击树](https://blog.csdn.net/MeltryLL/article/details/155040130)）

### 2.4 格斗/动作游戏的帧数据传统

帧数据（startup/active/recovery、取消窗口、无敌帧）在格斗游戏里本来就是**表格学科**：
以 60fps 为统一参照，整帧计数，逐招一行。日式动作项目普遍用 Excel/内部表格工具做 authoring，
引擎侧只做读取与校验。这也是我们已有的字段划分（见[帧数据与窗口模型](FEEL_LAB_帧数据与窗口模型_v1.md)）的来源。

### 2.5 三种范式对比

| | DataTable（Excel） | 每招一个 DataAsset | GA 自带配置 |
|---|---|---|---|
| 批量编辑 / 横向对比 | ★★★ | ★ | ★ |
| 强类型 / 编辑器预览 | ★★ | ★★★ | ★★ |
| diff / 版本管理 | ★★★（CSV 纯文本） | ★★（二进制） | ★（蓝图二进制） |
| 与资产引用结合 | ★★（软路径） | ★★★ | ★★★ |
| 策划上手成本 | 低 | 中 | 高 |

---

## 3. 结论：选 DataTable 作为**唯一录入真值**

理由：

1. 帧数据天然是表格数据（一行一招、字段全是数字与枚举）
2. 我们的度量工具（A1/A3、录制对比）本来就产出表格，**作者层与度量层同构**，便于闭环
3. 校验可直接挂 `IsDataValid`，导入即报错，不依赖自建工具
4. 招式数量增长时，唯一真值只有一处，不会出现"表改了资产没改"

**不做双真值**：不采用"表 + 每招 DataAsset 并存"——两份数据必然漂移，这是多数项目踩过的坑。
`UCombatMoveDataAsset` 的数值职责**迁移进行结构后即退役**（保留历史资产做迁移来源）。

---

## 4. 设计

### 4.1 数据层

**行结构**（`FCombatMoveRow : public FTableRowBase`）

| 分组 | 列 | 类型 | 说明 |
|---|---|---|---|
| 标识 | `MoveTag` | `FGameplayTag` | 招式唯一标识（`Attack.Light.01`） |
| | `DisplayName` | `FText` | 编辑器显示 |
| 时序 | `FrameRate` | `int32` | 该招式的采样帧率（通常 30/60） |
| | `StartupFrames` / `ActiveFrames` / `RecoveryFrames` | `int32` | 三段；`TotalFrames` 由三者相加**派生**，不单独填（消除 E1 类错误） |
| 窗口 | `ComboOpen` / `ComboClose` | `int32` | 连段输入窗口 |
| | `Cancel1Open` / `Cancel1Close` | `int32` | 取消窗口#0 |
| | `Cancel2Open` / `Cancel2Close` | `int32` | 取消窗口#1 |
| | `IFrameStart` / `IFrameEnd` | `int32` | 无敌帧；`End < Start` 表示无 |
| 命中 | `HitstopMs` | `float` | 命中顿帧（毫秒，60Hz 参照） |
| | `HitstopFrame` | `int32` | 顿帧触发帧；`-1` = 判定帧起点 |
| | `Damage` | `float` | 占位，接伤害系统用 |
| 表现 | `Montage` | `TSoftObjectPtr<UAnimMontage>` | 蒙太奇（美术产出） |
| | `SweepData` | `TSoftObjectPtr<UCombatHitSweepData>` | 离线烘焙的胶囊扫掠 |
| | `WarpCurve` | `TSoftObjectPtr<UCurveFloat>` | MotionWarping 位移曲线 |
| 连段 | `NextMoveTag` | `FGameplayTag` | 取消窗口内默认接的下一招 |
| | `CancelTargets` | `FGameplayTagContainer` | 允许取消到哪些招式 |

要点：

- **派生量不填**：`TotalFrames = Startup+Active+Recovery`，可直接消灭"三段之和 ≠ 总帧"这类错误
- **软引用**：Montage/曲线/扫掠用软引用，表里存路径字符串，运行时按需加载
- **Tag 表达关系**：连段/取消目标用 GameplayTag，便于后续接 GAS

### 4.2 校验（复用现有规则，换触发点）

现有 `CombatMoveValidator` 的 E1–E3 / W1–W6 迁移到 `FCombatMoveRow::IsDataValid`：

- 编辑器 Data Validation 面板能看到行号 + 具体列
- CSV 导入后自动跑一遍，失败则报错定位
- 规则合并：E1（三段和）因派生而消失；保留窗口越界、窗口重叠、IFrame 越界、
  攻击第 0 帧带无敌（W6）、Montage 未绑定（W5）等

### 4.3 运行时访问

```
UFeelMoveTableSubsystem (UGameInstanceSubsystem)
  ├─ 启动时加载 DT_CombatMoves，构建 TMap<FGameplayTag, FCombatMoveRow>
  ├─ GetMove(Tag) → const FCombatMoveRow*
  ├─ 预加载策略：软引用按 Tag 命中时同步加载（或异步 + 缓存）
  └─ 校验失败的行走不到这里（Data Validation 已拦）
```

`WindowEvaluator::Evaluate(const FCombatMoveRow&, int32 Frame)` —— 参数从 DataAsset 换成行结构，
其余逻辑不变（这一段本来就不依赖 UObject）。

### 4.4 工具链

```
策划：Excel 改表
        ↓ 另存 CSV（UTF-8）
程序/TA：Combat.ImportMovesCsv <路径>     → 导入/更新 DT_CombatMoves
        Combat.ExportMovesCsv <路径>     → 反向导出（给策划拉最新基线）
        Combat.ValidateMoves             → 跑一遍 IsDataValid，输出报告 json
美术：把 Montage 产出到 /Game/Feel/Montage/，路径填回表
```

### 4.5 与 3C 框架的关系（为什么这是 3C 的一部分）

```
输入 → 输入仲裁（缓冲/取消窗口） → MoveRow（帧数据+窗口）
                                   ├─ 表现：Montage（Slot）
                                   ├─ 判定：Sweep + 窗口
                                   ├─ 手感：HitstopMs / HitstopFrame
                                   └─ 连段：NextMoveTag + CancelTargets
```

3C 的"控制"层本质是**窗口 + 输入仲裁**，"角色"层本质是**动画状态**，
两者都由这张表串起来。表结构定得好，后续接 GAS、AI、网络同步都只是换驱动方。

未来接 GAS 时的分层（对应 Lyra 范式）：

```
AbilitySet（谁有哪些招）  ← 独立 DataAsset / 表
      ↓ 授予
GA_LightAttack（什么时候放）
      ↓ 读
DT_CombatMoves（这招是什么）  ← 本文的表
```

---

## 5. 迁移步骤

1. 新增 `FCombatMoveRow` + `UFeelMoveTableSubsystem`（含 Tag 索引与软引用加载）
2. 校验规则迁移到 `IsDataValid`；`CombatMoveValidator` 保留为命令行入口
3. `WindowEvaluator` / `FeelCombatComponent` 改吃行结构
4. 写 `Combat.ImportMovesCsv` / `ExportMovesCsv`
5. 把 `DA_Light_Atk_01` 的内容导出为 CSV 首行，作为初始表
6. **删除** `FeelLabAutoBindSampleMove()` 与 ini 里的 `SampleMoveAnim/SampleMoveMontage`，
   ini 只留全局调试参数
7. `UCombatMoveDataAsset` 标记废弃（保留字段注明迁移去向，不立即删除类型，避免资产引用断裂）

---

## 6. 风险与对策

| 风险 | 对策 |
|---|---|
| 软引用路径写错（表里字符串） | 导入时校验：路径存在且类型匹配，否则报行号 |
| CSV 与 Excel 编码问题 | 统一 UTF-8；导入前打印编码与行列数 |
| 大表加载变慢 | Tag 索引常驻内存；重资产只在实际释放该招时同步加载并缓存 |
| 策划误改列顺序 | 按**列名**映射（UE 默认行为），并在导入时打印缺失/多余列 |
| 与 GAS 将来耦合 | 表只存"招式是什么"，能力授予另表，保持单一职责 |

---

## 7. 参考资料

- [Data Driven Gameplay Elements（UE 5.8）](https://dev.epicgames.com/documentation/unreal-engine/data-driven-gameplay-elements-in-unreal-engine?application_version=5.8)
- [Abilities in Lyra](https://dev.epicgames.com/documentation/unreal-engine/abilities-in-lyra-in-unreal-engine?application_version=5.0)
- [FTableRowBase::IsDataValid 使用（FDataValidationContext）](https://grep.app/search?q=FTableRowBase%3a%3aIsDataValid)
- [UnrealDataTableValidation（行级校验示例）](https://github.com/Wellwick/UnrealDataTableValidation)
- [UE 5.6 模板：基于数据表格与数据资产的连击树](https://blog.csdn.net/MeltryLL/article/details/155040130)
