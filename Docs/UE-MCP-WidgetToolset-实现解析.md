# UE 5.8 内置 MCP 工具链实现解析 —— "切图 → 控件蓝图" 能力链

> 依据引擎源码逐函数核实（UE 5.8 / Engine Plugins）。
> 涉及源码位置：
> - `Engine/Plugins/Experimental/Toolsets/UMGToolSet/Source/UMGToolSet/Private/UMGToolSet.cpp`（下称 **UMGToolSet.cpp**，C++ 工具集）
> - `Engine/Source/Editor/UMGEditor/Private/WidgetBlueprintOperationUtils.cpp`（下称 **WBOperationUtils.cpp**）
> - `Engine/Plugins/Experimental/Toolsets/EditorToolset/Content/Python/editor_toolset/toolsets/object.py`（下称 **object.py**，Python 工具集）
> - `Engine/Plugins/Experimental/ToolsetRegistry/Content/Python/toolset_registry/tool_call_impl.py`（下称 **tool_call_impl.py**）
> - `Engine/Plugins/Experimental/ToolsetRegistry/Source/ToolsetRegistry/Private/ToolsetRegistry/ToolsetLibrary.cpp`（下称 **ToolsetLibrary.cpp**）
> - `Engine/Plugins/Experimental/Toolsets/EditorToolset/Source/EditorToolset/Private/EditorAppToolset.cpp`（下称 **EditorAppToolset.cpp**）

## 0. 能力链总览与分层

```
切图(多模态) → 控件树规格 → ① 类发现 → ② 读现有树 → ③ 建树(AddWidget)
                          → ④ 改属性(ObjectTools) → ⑤ 结构调整(Move/Remove/Rename/Wrap)
                          → ⑥ 编译(Compile) → ⑦ 视觉校验(OpenEditor+Capture) → 迭代
```

每个 MCP 工具在代码里分四层，从上到下：

| 层 | 位置 | 语言 | 职责 |
|---|---|---|---|
| MCP 协议层 | ModelContextProtocol 插件 | C++ | JSON-RPC ↔ 工具调用，参数 schema 由反射自动生成 |
| 工具集层 | UMGToolSet（C++）/ editor_toolset（Python） | 双语言 | 参数校验、组织调用顺序、失败回滚、错误上报 |
| Python↔C++ 桥 | `unreal` 模块 / `@unreal.uclass` | 桥接 | 见第 5 节：Python 函数如何变成 UFunction、Python 对象如何包住 UObject |
| 引擎操作层 | WBOperationUtils.cpp（UMGEditor）/ ToolsetLibrary.cpp（ToolsetRegistry） | C++ | 真正修改控件树 / 反射读写属性 |
| 编译与序列化层 | Kismet 编译器 / SavePackage | C++ | 图与树 → 生成类 + 字节码 → .uasset |

同一套能力链里两种语言并存：**UMGToolSet 全部是 C++ 工具集；editor_toolset（object.py、blueprint.py 等 16 个工具集）全部是 Python**。两者的注册终点相同（`UToolsetRegistry::RegisterToolsetClass`），对 MCP 协议层完全等价。

---

## 1. 类发现：`ListWidgetClasses` / `search_subclasses`

**签名**：`static TArray<FUMGWidgetClassEntry> ListWidgetClasses(const FString& Filter)`（UMGToolSet.cpp L1107）

实现要点：遍历 `UWidget` 的派生类（底层是 UClass 类对象链表遍历，即反射查询），每个类再经 `FWidgetTemplateClass` 取出在 UMG 控件面板（Palette）里显示的分类与提示文字：

```cpp
FUMGWidgetClassEntry MakeWidgetClassEntry(UClass* Class)
{
    Entry.WidgetClass = Class;
    Entry.bIsPanel = Class->IsChildOf(UPanelWidget::StaticClass());
    FWidgetTemplateClass Template(Class);
    Entry.Category    = Template.GetCategory();       // 与编辑器 Palette 一致
    Entry.Description = Template.GetToolTipText();
    return Entry;
}
```

Python 侧的 `ObjectTools.search_subclasses`（object.py L51）做同一件事：
`unreal.ToolsetLibrary.get_derived_classes(base_class)` + 大小写不敏感的路径子串过滤。

**设计目的**：让模型先枚举"真实存在的控件类"再动手，防止编造类名。返回值是 `FSoftObjectPath`（如 `/Script/UMG.Overlay`），后续调用把它作为 `refPath` 传回。

---

## 2. 读树：`GetWidgets` / `GetWidgetDescription` / `MakeWidgetInfo`

**数据来源**：`WidgetBlueprint->WidgetTree`（`UWidgetTree`，控件蓝图的设计时控件树）。`GetWidgets`（UMGToolSet.cpp L769）从 `RootWidget` 起递归收集：

```cpp
UWidgetTree* WidgetTree = WidgetBlueprint->WidgetTree;
Result.Info.ParentClass    = WidgetBlueprint->ParentClass;
Result.Info.RootWidgetClass= WidgetTree->RootWidget->GetClass();
Private::CollectWidgets(WidgetTree->RootWidget, nullptr, nullptr, WidgetBlueprint, Result.Widgets);
```

**每个节点的返回结构** `FUMGWidgetInfo` 由 `MakeWidgetInfo`（UMGToolSet.cpp L132）组装：

```cpp
Info.Widget = Widget;              // UObject 引用 → MCP 序列化为 {"refPath": "..."}
Info.Parent = Parent;              // 父面板引用
Info.Slot   = Widget->Slot;        // 槽位对象（布局属性在这里）
Info.WidgetClassPath = GetResolvableClassPath(Widget->GetClass());
Info.WidgetName = Widget->GetFName();
Info.bIsVariable = Widget->bIsVariable;
```

关键点：`Slot` 是独立 UObject（`UPanelSlot`），**布局属性（Anchors/Alignment/Padding/画布坐标）不在控件上、在槽位上**——这就是为什么后续设置布局要对 `Slot` 引用调 `ObjectTools.set_properties`。

`GetWidgetDescription`（L1369）在树之上再加文本描述：按 `ShouldEmitProperty`（有 `CPF_Edit`、无 `CPF_Transient`）过滤属性，产出人/模型可读的整树说明。

---

## 3. 建树：`AddWidget`（核心链路，C++ 工具集）

工具集层 `UUMGToolSet::AddWidget`（UMGToolSet.cpp L607）按固定顺序执行四步，**每步失败都清理已创建的临时控件再报错**：

```cpp
// ① 创建控件实例
UWidget* NewWidget = FWidgetBlueprintOperationUtils::CreateWidgetFromAsset(
    WidgetBlueprint, Asset, WidgetBlueprint->WidgetTree, OutErrorMessage);
// ② 校验命名
if (!FWidgetBlueprintOperationUtils::VerifyWidgetRename(...)) {
    FWidgetBlueprintOperationUtils::RemoveTransientWidgetFromTree(WidgetBlueprint, NewWidget); // 回滚
    UKismetSystemLibrary::RaiseScriptError(...);   // → MCP isError
}
// ③ 挂入父面板（或作为根）
if (!FWidgetBlueprintOperationUtils::AddWidget(WidgetBlueprint, NewWidget, ParentWidget, ChildIndex, ...))
    { /* 同样回滚 + 报错 */ }
// ④ 重命名成功后返回信息；改名失败则删除控件
if (!FWidgetBlueprintOperationUtils::RenameWidget(...)) { RemoveWidget(...); }
```

### 3.1 创建实例：`CreateWidgetFromAsset`（WBOperationUtils.cpp L311）

按传入"资产"的类型走三个模板分支——与 UMG 设计器从内容浏览器拖拽的行为一致：

```cpp
if (FWidgetTemplateBlueprintClass::Supports(AssetClass))
    Widget = FWidgetTemplateBlueprintClass(AssetData).Create(RootWidgetTree); // 控件蓝图嵌套
else if (CodeClass && AssetClass->IsChildOf(UWidget::StaticClass()))
    Widget = FWidgetTemplateClass(AssetClass).Create(RootWidgetTree);         // C++ 控件类
else if (FWidgetTemplateImageClass::Supports(AssetClass))
    Widget = FWidgetTemplateImageClass(AssetData).Create(RootWidgetTree);     // 图片 → Image 控件
```

创建后立即做**循环依赖检查**（把另一个控件蓝图嵌进来时）：
`WidgetBlueprint->IsWidgetFreeFromCircularReferences(...)`，成环则拒绝。

### 3.2 挂树：`FWidgetBlueprintOperationUtils::AddWidget`（L373）

两个分支，对应控件树的两种挂接点：

```cpp
// 分支 A：树还没有根 → 直接当根
if (!ParentWidget && WidgetBlueprint->WidgetTree->RootWidget == nullptr) {
    FScopedTransaction Transaction(LOCTEXT("AddWidgetFromTemplate", "Add Widget"));
    WidgetBlueprint->WidgetTree->Modify();
    WidgetBlueprint->WidgetTree->RootWidget = NewWidget;
    WidgetBlueprint->OnVariableAdded(NewWidget->GetFName());      // 注册为蓝图变量
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(WidgetBlueprint);
    return true;
}
// 分支 B：挂到某个面板 → AddChild/InsertChildAt，槽位由面板内部生成
else if (UPanelWidget* Parent = Cast<UPanelWidget>(ParentWidget)) {
    FScopedTransaction Transaction(...);
    WidgetBlueprint->WidgetTree->Modify();
    Parent->SetFlags(RF_Transactional);  Parent->Modify();
    UPanelSlot* NewSlot = (ChildIndex > -1)
        ? Parent->InsertChildAt(ChildIndex, NewWidget)
        : Parent->AddChild(NewWidget);
    check(NewSlot);
    WidgetBlueprint->OnVariableAdded(NewWidget->GetFName());
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(WidgetBlueprint);
    return true;
}
```

三个必须理解的机制：

1. **槽位不是显式创建的**：`UPanelWidget::AddChild/InsertChildAt` 内部调用 `CreateSlotForWidget` 生成该面板类型的 `UPanelSlot` 子类实例（Overlay 生成 `OverlaySlot`、Canvas 生成 `CanvasPanelSlot`）并双向赋值（`Child->Slot = NewSlot`）。槽位的**布局属性类型由父面板决定**——这就是同一控件放进不同面板后 Slot 属性不同的原因。
2. **`FScopedTransaction` + `Modify()`**：工具操作进入 Undo 系统。AI 在编辑器里加的控件，用户可以 Ctrl+Z 撤销——工具与手工编辑共用同一条事务链。
3. **`MarkBlueprintAsStructurallyModified`**：标记蓝图结构级变更（不同于普通 `Modify()` 的属性级变更），触发依赖它的资源重新编译等编辑器联动。

---

## 4. 改属性：`ObjectTools`（Python 工具集全文）

object.py 全文 122 行，是能力链里 Python 工具集的完整样本。逐函数贴出：

```python
@unreal.uclass()
class ObjectTools(unreal.ToolsetDefinition):
    """Provides tools for inspecting and modifying the properties of
    Unreal Objects and Unreal Classes, including those in Blueprints.
    Also use this toolset to discover available classes and subclasses."""

    @toolset_registry.tool_call
    @staticmethod
    def list_properties(instance: unreal.Object) -> str:
        struct: unreal.Struct = (instance if isinstance(instance, unreal.Struct)
                                 else ObjectTools.get_class(instance))
        return unreal.ToolsetLibrary.list_struct_properties(struct)
```

- `list_properties` 的输入可以是 UObject 实例、Blueprint 资产或 UStruct。若是 Blueprint，`get_class` 返回它的**生成类**（`instance.generated_class()`），所以列出来的是该控件蓝图编译后类上的全部反射属性。

```python
    @toolset_registry.tool_call
    @staticmethod
    def get_properties(instance: unreal.Object, properties: list[str]) -> str:
        return unreal.ToolsetLibrary.get_object_properties(
            ObjectTools._get_instance_object(instance), properties)

    @toolset_registry.tool_call
    @staticmethod
    def set_properties(instance: unreal.Object, values: str) -> bool:
        obj = ObjectTools._get_instance_object(instance)
        require_editable(obj)                              # 源码控制只读检查
        return unreal.ToolsetLibrary.set_object_properties(obj, values)
```

- 关键辅助 `_get_instance_object`：

```python
    @staticmethod
    def _get_instance_object(instance: unreal.Object) -> unreal.Object:
        """Returns the CDO when instance is a Blueprint, otherwise returns the instance."""
        return (unreal.get_default_object(instance.generated_class())
                if isinstance(instance, unreal.Blueprint) else instance)
```

  **Blueprint → CDO 映射**：对控件蓝图资产设置属性，实际改的是它生成类的类默认对象（CDO）。这与"设计器里改默认值"是同一个目标对象——实例在运行时由 CDO 拷贝产生。

```python
    @toolset_registry.tool_call
    @staticmethod
    def reset_properties(instance: unreal.Object, properties: list[str]) -> bool:
        obj = ObjectTools._get_instance_object(instance)
        require_editable(obj)
        if isinstance(instance, unreal.Blueprint):
            archetype = unreal.get_default_object(instance.generated_class().get_super_class())
        else:
            archetype = unreal.get_default_object(obj.get_class())
        default_values = unreal.ToolsetLibrary.get_object_properties(archetype, properties)
        return unreal.ToolsetLibrary.set_object_properties(obj, default_values)
```

- `reset_properties` 的实现策略：从**父类 CDO（或自身类 CDO）读出默认值**，再用 `set_properties` 写回——"清除实例覆盖"没有专用引擎调用，就是读默认写当前。

C++ 核心 `UToolsetLibrary::SetObjectProperties`（ToolsetLibrary.cpp L93 起）流程：

1. `JsonStringToJsonObject` 解析 `{属性名: 值}`；
2. **黑名单检查**：沿继承链比类名，`UToolsetRegistrySettings.SetObjectPropertiesBlockedClasses / ...BlockedProperties` 两个正则列表，命中即 `RaiseScriptError`（这是唯一会抛错的情形）；
3. 逐属性：`PropertyAccessUtil::FindPropertyByName(FName(Key), ObjectClass)`——**就是反射查 UClass 属性链表**；
4. `PropertyAccessUtil::CanSetPropertyValue(Property, EditorReadOnlyFlags, bObjectIsTemplate)` 做权限检查（编辑器只读属性、模板对象限制）；
5. 检查不过的键**收集进 `InaccessibleProperties` 数组然后 continue**，最后统一报告"以下属性未能设置"并返回 `false`。

**"必须先 list_properties" 的源码级原因**：第 3 步按名字查不到（拼写错、大小写不符、该控件类没有此属性）不抛异常，只计入失败清单返回 false——这就是工具集文档警告的"set_properties 静默失败"。先 `list_properties` 拿到准确属性名可避免整批调用作废。

---

## 5. Python 侧如何"挂进"C++ 引擎并修改字段

引擎是 C++，而 editor_toolset 的 16 个工具集全是 Python。它们能被 MCP 调用、能改 C++ 对象的字段，靠的是四个机制。按一次调用的时间顺序讲。

### 5.1 `unreal` 模块：反射数据生成的 Python 绑定（正向：C++ → Python）

编辑器进程内嵌了 CPython 解释器，`import unreal` 时由引擎的 Python 绑定层（`PythonScriptPlugin`）根据 **UHT 反射数据**生成整个 `unreal` 模块：

- 每个**标记了 UCLASS/USTRUCT/UENUM 的类型**在 `unreal` 模块里有一个对应类型；
- 每个 `UPROPERTY` 可以通过 `obj.get_editor_property('名称')` / `obj.set_editor_property('名称', 值)` 按**名字**读写——运行时走 FProperty 查找 + Python↔C++ 值编排（marshalling）；
- 每个 `UFUNCTION(BlueprintCallable)` 是类型上的方法，Python 调用它等于穿过生成的 thunk 进入 C++ 函数体。

**对象同一性**：Python 的 `unreal.Object` 实例不是拷贝，是一个持有 **UObject 原始指针**的包装对象。`instance.get_class()`、`Widget->Slot` 这类操作直接命中同一块 C++ 内存。这就是"Python 能改字段"的第一前提：**同一个进程、同一块堆内存，只是入口语言不同**。

### 5.2 `@unreal.uclass()`：反向注册（Python → C++ 的 UClass）

绑定不只是"暴露既有 C++ 类型"，还允许 Python **定义新的 UClass**：

```python
@unreal.uclass()
class ObjectTools(unreal.ToolsetDefinition):
    ...
    name = unreal.uproperty(str)          # ← UPROPERTY
    @unreal.ufunction(staticmethod=True)  # ← UFUNCTION（裸用）
    def some_method(...): ...
```

类定义语句执行时（模块被 import 的那一刻），`unreal.uclass()` 会创建一个**真实的 UClass**：包名带 `_PY` 后缀（如 `/Script/EditorToolset_PY`），类的方法被注册为 UFunction，函数体不是 C++ 编译产物，而是一个**回调进 Python 解释器的 thunk**——UFunction 被调用时（无论从 C++、蓝图还是 MCP 层），引擎把参数编排成 Python 值、调用对应的 Python 函数、再把返回值编排回 C++。

这与前文 `FFunctionLibraryToolset::GetToolsetClassName` 里的 `_PY` 特殊处理是同一件事的两面：

```cpp
// FunctionLibraryToolset.cpp L221
if (QualifierName.EndsWith(FString("_PY")))
{
    // Python 包 "/ToolsetRegistry/Python/toolset_registry/tests/demo_toolset_PY"
    // → "toolset_registry.tests.demo_toolset"
}
```

注册表专门识别 `_PY` 包并还原成点分模块名——**Python 定义的类在引擎的类型系统里是一等公民**。

### 5.3 `@toolset_registry.tool_call`：把 Python 函数声明成 AI 可调用的 UFunction

这是 Python 工具集的"挂载点"，tool_call_impl.py 全文核心：

```python
def tool_call(func: Callable[..., Any]):
    unreal = get_unreal_module()
    params, return_type = _get_signature(func)      # ① 读类型注解

    @wraps(func)
    def _wrapped_func(*args, **kwargs):
        try:
            return func(*args, **kwargs)
        except Exception as e:                      # ② 异常 → 引擎脚本错误
            if _tool_raise_exceptions.get():
                raise
            unreal.SystemLibrary.raise_script_error(f'{str(e)}')
            return _get_default_value_for_type(return_type)   # ③ 失败返回类型默认值

    _wrapped_func.__signature__ = inspect.signature(func)

    # ④ 生成真正的 UFunction：静态 + AICallable 元数据
    ufunction = unreal.ufunction(
        static=True, params=params, ret=return_type, meta={'AICallable': ''})
    return ufunction(_wrapped_func)
```

四个要点：

1. **类型注解即 schema**：`_get_signature` 用 `inspect.signature(func, eval_str=True)` 读取参数/返回值注解，`_python_to_unreal_type` 把 Python 类型翻译成 Unreal 容器类型——`list[str]` → `unreal.Array(str)`、`dict[str, X]` → `unreal.Map(str, X)`、`Optional[X]` → 可空。**注解缺失直接抛 `ToolCallMissingAnnotation`，整个工具集注册失败**——这是"参数 schema 从哪来"的 Python 版答案（C++ 版来自 UHT）。
2. **`meta={'AICallable': ''}`**：生成的 UFunction 带 AICallable 元数据。这正是 C++ 侧 `UToolsetDefinition::IsFunctionAICallable` 检查的两个条件（`FUNC_Static` + `HasMetaData("AICallable")`）——**两条语言路径在元数据层会合**。
3. **异常包装**：Python 异常不会裸传到 C++ 调用方，而是 `raise_script_error` 转成引擎脚本错误（→ ToolsetRegistry 视为工具失败 → MCP isError），函数本身返回该类型的默认值。`tool_raising_exceptions()` 上下文管理器（blueprint.py 的 DSL 转译器在用）可以临时关闭包装、让异常正常抛出供测试断言。
4. **线程约束**（装饰器 docstring 明文）：脚本错误事件只在游戏线程广播，**工具必须被游戏线程调用**——MCP 层执行工具调用时就在游戏线程，这条约束由框架保证。

### 5.4 注册路径：import 即挂载

Python 工具集的注册发生在 **Python 模块导入时**，而非 C++ 的 `StartupModule`：

```python
# editor_toolset/toolsets/__init__.py（节选）
from toolset_registry.registration import Registration
from editor_toolset.toolsets import actor, asset, blueprint, ... object, scene, ...

_registration = Registration([
    actor.ActorTools,
    asset.AssetTools,
    blueprint.BlueprintTools,
    ...
    object.ObjectTools,          # ← §4 的属性工具集
    scene.SceneTools,
    programmatic.ProgrammaticToolset,
    ...
])
```

`Registration.register()`（registration.py L33）逐类调用 `self._registry.register_toolset_class(toolset_class)`，在引擎内就是 `unreal.ToolsetRegistry.register_toolset_class`——**与 C++ 工具集调用的是同一个静态函数**（见前文 GameplayTagsToolset 的 `StartupModule`）。注册终点相同之后，MCP 层对两种语言无感知。

### 5.5 Python 修改字段的完整路径（端到端示例）

以"把按钮文本设为'确认'"为例，`set_properties(按钮引用, '{"Text": "确认"}')` 的全链路：

```
MCP call_tool（游戏线程）
  → ToolsetRegistry 在 UClass 上 FindFunction("set_properties")     ← §5.2 注册的 UFunction
  → UFunction thunk：把 MCP JSON 参数编排成 Python 值（refPath → unreal.Object 包装）
  → 执行 Python 函数体（object.py set_properties）
      ├─ _get_instance_object：Blueprint → CDO 映射
      ├─ require_editable(obj)：源码控制只读检查
      └─ unreal.ToolsetLibrary.set_object_properties(obj, json)
            → UFunction thunk（反向：Python 调 C++）
            → C++：JsonStringToJsonObject → 黑名单正则
            → FindPropertyByName("Text")     ← UClass 反射链表
            → CanSetPropertyValue 权限检查
            → 写入 C++ 对象内存（ImportText 编排）
  → 返回值/异常：异常经 raise_script_error 包装 → MCP isError
```

概括两条改字段的路径：

| 路径 | 形式 | 底层 | object.py 的选择 |
|---|---|---|---|
| A. 反射直改 | `obj.set_editor_property('Text', '确认')` | 绑定层按名查 FProperty + 值编排 | 未用（对蓝图/批量场景不便） |
| B. 调 C++ UFUNCTION | `unreal.ToolsetLibrary.set_object_properties(obj, json)` | 生成的 thunk 进 C++，反射 + ImportText + 黑名单 | **采用**——黑名单、权限检查、失败清单都复用 C++ 实现 |

Python 工具集的通用形态由此定型：**Python 只做编排（校验、组织调用、拼装输出），字段级修改尽量交回给带完整防护的 C++ UFUNCTION**。blueprint.py 同样如此——它的 `create_node/connect_pins` 都是调 `unreal.BlueprintGraphEditor`（C++ 编辑器子系统）的 UFunction，Python 侧不直接 poke 任何 C++ 内存。

---

## 6. 结构调整：`MoveWidget` / `RemoveWidget` / `RenameWidget` / `WrapWidgets`

工具集层全部是一层校验 + 委托（UMGToolSet.cpp L1149/L1170/L1182）。引擎层 `FWidgetBlueprintOperationUtils::MoveWidget`（WBOperationUtils.cpp L455）值得逐段看，它处理了四个手工拖拽才会遇到的边界：

```cpp
// ① 环检测：不能把控件挂到它自己的子孙下面
if (!IsParentChildCycleFree(WidgetBlueprint, Widget, NewParent)) { 报错; }

// ② 同父移动的索引修正：先移除后插入会让后续元素整体前移
const bool bInsertInSameParent = Widget->GetParent() == NewParent;
const bool bNeedToDropIndex    = NewParent->GetChildIndex(Widget) < ChildIndex;
if (bInsertInSameParent && bNeedToDropIndex) ChildIndex -= 1;

// ③ 命名槽内容解绑：RemoveFromParent 不处理 NamedSlot，需要单独摘
UWidget* NamedSlotHost = FWidgetBlueprintEditorUtils::FindNamedSlotHostWidgetForContent(...);
if (NamedSlotHost) FWidgetBlueprintEditorUtils::RemoveNamedSlotHostContent(Widget, NamedSlotHost);

// ④ 跨树移动：从其他蓝图/预览树搬进来时换 Outer
UWidgetTree* OriginalWidgetTree = Cast<UWidgetTree>(Widget->GetOuter());
if (OriginalWidgetTree) UWidgetTree::TryMoveWidgetToNewTree(Widget, WidgetBlueprint->WidgetTree);
// 之后才执行 NewParent->RemoveChild / InsertChildAt
```

`RenameWidget`（L608）：`FKismetNameValidator` 查重名 → `Private::SanitizeWidgetName` 清洗非法字符 → `WidgetBlueprint->OnVariableRenamed(旧名, 新名)` 同步蓝图变量与所有图内引用 → 若设计器开着，通过 `GetWidgetBlueprintEditorIfOpen` 同步改名预览实例。

`WrapWidgets`（UMGToolSet.cpp L586）：对传入的多个控件，复用上面两个原语——先 `AddWidget` 建包装面板，再逐个 `MoveWidget` 移入，最后返回包装面板的 `FUMGWidgetInfo`。没有引入新的树操作。

---

## 7. 编译：`CompileWidgetBlueprint`

UMGToolSet.cpp L1298。三段式：

```cpp
// ① 关闭"新蓝图"标记：UMG 编译器对新蓝图把缺失 BindWidget 降级为警告，
//    不关的话真实错误会被隐藏，AI 看不到失败原因
WidgetBlueprint->bIsNewlyCreated = false;

// ② 编译（与 BlueprintEditorLibrary::CompileBlueprint 同一调用）
FKismetEditorUtilities::CompileBlueprint(WidgetBlueprint, EBlueprintCompileOptions::SkipSave);
if (WidgetBlueprint->Status != BS_Error) return true;

// ③ 错误收集走两条路：
//    a. 图节点错误：遍历 UbergraphPages/FunctionGraphs 的节点，收 bHasCompilerMessage 且 ErrorType<=Error 的 Node->ErrorMsg
//    b. BindWidget 类错误不落在图节点上，从 FCompilerResultsLog::GetBlueprintMessageLog(WidgetBlueprint)
//       取过滤后 Severity<=Error 的消息
// 最后拼成一条字符串 RaiseScriptError → MCP isError 返回给模型
```

设计意图：**编译失败必须把具体错误文本带回给模型**，模型才能自我修正——这是"迭代闭环"能成立的前提。`SkipSave` 表示编译不落盘，保存由显式调用控制。

Python 侧的对照（blueprint.py 的 `compile_blueprint`）最终调 `unreal.BlueprintEditorLibrary.compile_blueprint`，同一个引擎入口，只是错误收集在 Python 里做。

---

## 8. 视觉校验：`OpenEditorForAsset` + `CaptureEditorImage`

`OpenEditorForAsset`（EditorAppToolset.cpp L601）：

```cpp
UObject* Asset = StaticLoadObject(UObject::StaticClass(), nullptr, *AssetPath); // 同步加载
UAssetEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
Subsystem->OpenEditorForAsset(Asset);   // 打开对应类型的资产编辑器（控件蓝图 → UMG 设计器）
```

`CaptureEditorImage`（L644）在 **Slate 层**截图（不是 GPU readback）：

```cpp
TArray<TSharedRef<SWindow>> Windows;
FSlateApplication::Get().GetAllVisibleWindowsOrdered(Windows);
for (const TSharedRef<SWindow>& Window : Windows)
    FSlateApplication::Get().TakeScreenshot(Window, Entry.Colors, Entry.Size);
// 收集所有可见窗口的像素 → 按屏幕矩形拼接成一张大图 → FToolsetImage
// 经 MCP 以 image content（base64 PNG）返回
```

多窗口拼接意味着返回图包含全部可见编辑器窗口——校验前最好把无关窗口最小化。对照前文结论：`CaptureAssetImage` 的类型白名单不含控件蓝图（EditorAppToolset.cpp L296 显式拒绝），所以控件蓝图走"打开编辑器 + 截窗口"这条路。

---

## 9. 一次 `AddWidget` 的完整时序

```
MCP client (ZCode)
  │ tools/call: call_tool{toolset:"UMGToolSet", tool:"AddWidget", args:{...}}
  ▼
ModelContextProtocol 插件（游戏线程执行）
  │ 反序列化 refPath → UObject*（UWidgetBlueprint*, UClass*）
  ▼
UUMGToolSet::AddWidget                    ← 工具集层：校验/组织/回滚（C++）
  ├─ FWidgetBlueprintOperationUtils::CreateWidgetFromAsset
  │    └─ FWidgetTemplateClass::Create(RootWidgetTree)   → NewObject<UWidget>(Outer=WidgetTree)
  ├─ VerifyWidgetRename → AddWidget(挂树)
  │    ├─ FScopedTransaction（进 Undo 栈）
  │    ├─ Parent->AddChild(NewWidget)     → 内部生成 UPanelSlot 并双向赋值
  │    ├─ WidgetBlueprint->OnVariableAdded(名字)
  │    └─ MarkBlueprintAsStructurallyModified
  └─ MakeWidgetInfo → {Widget, Parent, Slot, ...}        ← 引用序列化为 refPath 回传
  ▼
MCP response（JSON，含 refPath 三件套）
```

Python 工具的时序差异只在中间两跳：`FindFunction` 命中的是 `@unreal.uclass()` 注册的 UFunction，其 thunk 先进入 **Python 解释器**执行编排逻辑，需要动 C++ 时再经 UFunction thunk 调回引擎——一次调用可能穿 Python↔C++ 边界两次（§5.5 示例），但对象指针全程同一进程内传递。

---

## 10. 写自有工具集时值得照抄的八个做法

1. **失败即回滚**：`AddWidget` 每步失败都 `RemoveTransientWidgetFromTree`，不留半成品对象挂在树上。
2. **错误文本必须回到模型**：所有失败走 `UKismetSystemLibrary::RaiseScriptError`（→ MCP isError），并把**可行动的细节**（哪个属性、哪个类、什么原因）拼进消息——`CompileWidgetBlueprint` 收集具体编译错误文本就是范例。
3. **进 Undo 系统**：`FScopedTransaction` + `Modify()`，工具操作与人工操作可互相撤销。
4. **结构级/属性级变更分开标记**：改树用 `MarkBlueprintAsStructurallyModified`，改值用 `Modify()`。
5. **批量属性设置失败要收集清单**（`InaccessibleProperties` 模式），不要第一个失败就中断。
6. **危险面用正则黑名单**（`SetObjectPropertiesBlockedClasses/Properties`），配置可调，不用改代码。
7. **查询与执行分离**：`ListWidgetClasses/GetWidgets/GetWidgetDescription`（只读）与 `AddWidget/MoveWidget`（写）严格分组，写操作前模型总有对应的只读工具可先确认。
8. **Python 工具集：类型注解即契约**（`tool_call` 对缺注解零容忍，否则注册失败）；异常一律包装成脚本错误并返回类型默认值；字段级修改尽量委托给带防护的 C++ UFUNCTION，Python 只做编排。

---
*生成于 2026-10-04，源码版本 UE 5.8。文中行号为撰写时参考值，以函数名为准。*
