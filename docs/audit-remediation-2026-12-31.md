# CodeChecker 静态审计整改记录（2026-12-31）

- **审计报告来源**：`E:\CodeChecker\ni_ai_CodeChecker_审计报告.md`（CodeChecker 6.29.3 / clangsa 18.1.8 + clang-tidy 18.1.8，150 个编译单元）
- **整改范围**：报告 §6 路线图 P0 / P1 / P2 全部完成；P3 中「空 catch、void\* 函数指针、整数除法、易混淆标识符、未使用参数、switch 缺 default、枚举底层类型、reserve、int-to-ptr、多余拷贝/值参数、循环隐式转换、84 处窄化转换、8 处静态初始化」同步完成；`include-cleaner` / `const-correctness` / `easily-swappable-parameters` / `non-private-member` 四类批量风格项按报告 P3「下迭代批量 --fix」保留为后续项。
- **整改后静态审计复跑**：150/150 编译单元分析成功；**项目自研源码 HIGH = 0、MEDIUM = 0、UNSPECIFIED = 0**（剩余 HIGH/MEDIUM 均为 Qt6 / OCCT / OpenCV / MSVC STL 第三方头告警，及 gtest `gtest-all.cc` 的 suspicious-include）。

---

## 1. P0 —— 真实高危崩溃路径（已修复 + 回归测试）

| 项 | 位置 | 修复 |
|---|---|---|
| 空指针解引用（审计 §3.1，唯一真实高危） | `algorithms/pcdv_register/RegistrationMetrics.cpp:20/88` | `Tgt && T` 双非空才计算 RRE/RTE；`toMat(nullptr)` 防御性返回单位阵（供 RMSE/overlap 占位）；`if (Tgt && T)` 语义：无估计位姿时不再把占位单位阵当真实估计输出误差 |
| 回归测试 | `tests/test_metrics.cpp` 新增 `Metrics.RegisterNullEstimateWithGtDoesNotCrash` | 覆盖 `T=nullptr && Tgt!=nullptr`：不崩溃、RMSE=0、overlap=1、不输出 RRE/RTE |

## 2. P1 —— 异常安全、数值边界与 err33-c（全部完成）

| 审计项 | 位置 | 修复 |
|---|---|---|
| `bugprone-exception-escape`（cli） | `cli/main.cpp` | 原 `main` 逻辑移入 `runCli`，`main` 外层 `try { ... } catch (const std::exception&) / catch (...)`，统一输出错误并返回 1 |
| `bugprone-exception-escape`（GUI 线程） | `app/FilePageController.cpp` | 点云/深度图两个 `std::thread` 入口整体 `try/catch`（含 `catch(...)`），异常经 `QMetaObject::invokeMethod` 回 UI 线程收尾；补齐失败路径的状态复位。catch 内 Qt 回调构造的不可捕获分配按 checker 口径标注 NOLINT（理由已注释） |
| `bugprone-misplaced-widening-cast` + 越界风险 | `algorithms/pcdv_measure/AlgoFeatureDl.cpp` | 批内下标改为 `static_cast<size_t>(b0) + static_cast<size_t>(bi)` 并做 `dstIdx < sClass.size()/sProb.size()` 守卫；`&out[k * kDin]` 先转 `size_t` 再乘 |
| `bugprone-incorrect-roundings` | `inference/SegOnnxRunner.cpp:1272/1273` | `+0.5` 截断改为 `std::lround((ox+1)*gx)`，PicoSAM3 点提示二遍 ROI 边界不再受负值/大数舍入影响 |
| `cert-err33-c`（14 处） | `common/Log.cpp`、`common/Telemetry.cpp`、`AlgoFeatureExtract/AlgoGeoTransformer/AlgoReverseModel/DenoiseProvider/MeasureProvider/BackendBase/ModelRegistry/RegisterPreprocess` | `localtime_s` / `gmtime_s` 失败返回占位时间串（不再读未初始化 `tm`）；所有 `snprintf` 检查返回值；`fclose` 检查返回；日志 stderr 输出改为 `(void)fprintf` 显式忽略 |
| 乘法隐式拓宽 19 处（HIGH 报告 §4.1） | `AlgoFeatureDl/AlgoFeatureExtract/AsciiReader/CudaContext/ImageIO/ImageSegmentation/InferenceManager/MeshReader/PointBufferPool/SegCanvasWidget/SelectionRenderer/test_image_segmentation` | 全部索引乘法左侧先 `static_cast<size_t>`/`3ULL`/`ptrdiff_t`，或改用 `o = x * 3` 单次拓宽（大图/大点云不再有 int 溢出再拓宽风险） |
| 额外同族修复 | `renderer/Palette.cpp`（2 处 misplaced-widening）、`tests/test_provider_execute.cpp`（3 处） | `static_cast<size_t>(i) * 2`；`static_cast<size_t>(side) * side * 3`、`uint64_t` 乘法先转、深度图下标先转 |

## 3. P2 —— 递归深度、死存储、重复分支、固定种子（全部完成）

| 审计项 | 位置 | 修复 |
|---|---|---|
| `misc-no-recursion`（KdTree 4 处） | `common/KdTree.h/.cpp` | 建树与 kNN / 半径搜索 / 最近点查询全部改为**显式栈**：建树任务栈 `{lo,hi,parent,isRight}`、查询栈 `{node, bound}`，用子树下界 `max(祖先界, diff²)` 剪枝，遍历顺序与剪枝语义与递归版一致 |
| `misc-no-recursion`（Dinic DFS） | `common/ImageSegmentation.cpp` | `dfs` 改为显式路径栈 `Frame{u, edge, f}`，保持 `m_cur` 当前弧优化与单条增广路返回语义 |
| `misc-no-recursion`（JSON / Token 递归） | `pipeline/RunStore.cpp`、`app/ThemeTokens.cpp`（+ `ThemeTokens.h`） | `stripObject/stripValue` 加 `kMaxStripDepth=64`、`flatten` 加 `kMaxFlattenDepth=32` 硬上限并注释 NOLINT |
| `misc-no-recursion`（OctreeLod） | `renderer/OctreeLod.cpp` | 已受 `node.depth >= kMaxDepth(12)` 约束，补充注释与 NOLINT 说明 |
| `deadcode.DeadStores` 7 处 | `AlgoIcp`（`prevErr` 冗余赋值）、`AlgoSurfaceResidual`（球面块 `bestAbs` 尾部写入）、`RunHistoryPanel`（`n`）、`SegCanvasWidget`（`availW`）、`SegmentationPanel`（`minArea`）、`ShortcutsPanel`（`s`）、`UiSelfCheck`（`info` lambda） | 删除未读写入/未用变量；`AlgoIcp` 收敛判据改为 `if (abs(prevErr-err) < tol) break;` 保持逻辑等价 |
| `bugprone-branch-clone` 2 处 | `app/MainWindow.cpp`（`case 5` 与 `default` 同体）、`pipeline/EvalVerdict.cpp`（兜底 `missing_metric` 与首分支同体） | MainWindow 合并 `case 5: default:`；EvalVerdict 改为预置兜底值 + 优先级条件（`no_gt > missing_metric > no_threshold > non_finite`），语义逐分支等价 |
| `cert-msc32-c` / `cert-msc51-cpp` | `AlgoReverseModel.cpp:220`、`DenoisePageController.cpp:46` | 保留确定性固定种子（可复现演示/采样），补齐用途注释与 NOLINT 说明非安全用途 |

## 4. P3 —— 定点修复（除批量风格类外全部完成）

- **`bugprone-empty-catch`（3）**：`common/Log.cpp` 三个 `catch(...)` 改为 `(void)fprintf(stderr, ...)` 留痕。
- **`bugprone-casting-through-void`（2）**：`tests/test_provider_execute.cpp` 直接 `reinterpret_cast<ExecuteFn/FreeOutputFn>(GetProcAddress(...))`。
- **`bugprone-integer-division`（3）**：`tests/test_image_segmentation.cpp` `W / 2.0f`、`H / 2.0f`、`(i / 4.0) * 300.0`。
- **`misc-confusable-identifiers`（2）**：`PrimitiveFit.cpp` `rn` → `refNormals`。
- **`misc-unused-parameters`（2）**：`OctreeLod.cpp` `cloud`、`PointBufferPool.cpp` `lod` 显式 `(void)` 并注释。
- **`bugprone-switch-missing-default-case`**：`PlyReader.cpp` 增加 `default: break;`。
- **`performance-enum-size`**：`EvalVerdict.cpp` `KeyState : std::uint8_t`。
- **`performance-inefficient-vector-operation`**：`SegmentationIO.cpp` `names.reserve(files.size() + 1)`。
- **`performance-no-int-to-ptr`**：`GridAxisRenderer.cpp` 提取 `colorOffset` 并注释 OpenGL 字节偏移约定 + NOLINT。
- **`performance-no-automatic-move`**：`FeatureListPanel.cpp` 去掉返回局部 `QString` 的 `const`。
- **`performance-unnecessary-copy-initialization`**：`AlgorithmPageController.cpp` 保留防别名拷贝并 NOLINT 说明。
- **`performance-unnecessary-value-param`（11）**：`AlgoJobRunner::runJob`（含 `.h`）、`FilePageController::importWorker`（含 `.h`）、`cli/main.cpp` `parseJsonArg` 全部改 `const&`。
- **`performance-implicit-conversion-in-loop`（29）**：13 个文件 `for (const QJsonValue& ...)` → `for (const auto& ...)`，避免每轮 `QJsonValueRef → QJsonValue` 转换。
- **`bugprone-narrowing-conversions`（84）**：全部显式转换（`qsizetype → int` 边界、`int → float` 坐标/颜色归一、`size_t → double/ptrdiff_t`、`qint64 → double`）；`ImageSegmentation.cpp` 16 处、`SegOnnxRunner.cpp` 25 处（含 PicoSAM3/DINOv3/PromptASPP 提示与张量填充下标）逐一处理。
- **`cert-err58-cpp`（8）**：`RunHistoryPanel` 静态 `QStringList`、`Telemetry` 全局 `std::string`、`test_eval_verdict` 5 个静态 `QJsonObject` 全部改为函数局部静态（首次使用时构造）。

## 5. 未整改项与口径说明

| 类别 | 数量（复跑） | 处置 |
|---|---:|---|
| `misc-include-cleaner` | 1978 | 报告 P3 明确「按模块批量 `clang-tidy --fix`，CI 渐进开启」，属下迭代批量治理；本次不动 Qt 间接包含以避免大规模无行为收益改动 |
| `misc-const-correctness` | 272 | 同上，自动化批量修复项，下迭代按模块处理 |
| `bugprone-easily-swappable-parameters` | 117 | 报告 P3 风格项，涉及公共接口结构调整，留待专门 API 整理迭代 |
| `misc-non-private-member-variables-in-classes` | 79 | 内部聚合 struct 语义明确，下迭代统一加 NOLINT/改为 struct |
| `bugprone-suspicious-include` | 9 | 全部来自第三方 googletest `gtest-all.cc`，不处理 |
| 第三方头 HIGH/MEDIUM/UNSPECIFIED | 12 | Qt6 `qobjectdefs.h` / `qsharedpointer_impl.h`（NewDelete/Leaks）、OCCT `Standard_Transient.hxx`（NewDelete）、MSVC STL `xfilesystem_abi.h`（EnumCastOutOfRange）、OpenCV `warpers_inl.hpp`（FloatLoopCounter） |
| OCCT UAF 人工复核（审计 §3.4） | — | `AlgoReverseModel.cpp` 的 `Handle(Poly_Triangulation) tri = BRep_Tool::Triangulation(...)` 已有 `tri.IsNull()` 判空，句柄为局部栈对象、离开作用域才减引用，生命周期覆盖循环内全部 `tri->` 访问；判定为分析器对 OCCT `Handle` 引用计数宏建模不完整的**误报**，保留代码 |

## 6. 验证结果（整改后）

| 关卡 | 结果 |
|---|---|
| `sh scripts/build.sh --clean` | 167 目标，**0 error**（随后增量构建 6 目标 0 error） |
| `pcdv_tests.exe --gtest_brief=1` | **95 / 95 PASS**（新增 P0 回归 `Metrics.RegisterNullEstimateWithGtDoesNotCrash`；DSNet/分割/配准/去噪/指标全量回归通过） |
| `pcdv.exe --uitest` | **44 PASS / 0 FAIL**（空场景） |
| `pcdv.exe --uitest --open=samples/cube_rgb.asc` | **45 PASS / 0 FAIL** |
| `pcdv.exe --selftest` | exit 0 |
| `pcdv.exe --segshots` | **18 / 18** |
| `pcdv.exe --docshots` | **22 / 22** |
| Python 自检 | MCP **48** / Agent **73** / AI **74** 全部 PASS |
| CodeChecker 复跑（CLANGSA + clang-tidy，150/150） | 项目内 **HIGH 0 / MEDIUM 0 / UNSPECIFIED 0**；剩余仅上述 P3 批量风格类与第三方头告警；最后 4 个文件（`FilePageController`/`Log`/`SelectionRenderer`/`GridAxisRenderer`）子集复跑确认非批量告警清零 |

> 复跑命令与原始数据：分析输出 `E:/tmp/ni_ai_cc_audit_v110`，JSON 导出 `D:/pcdv-build/logs/v110-results.json`；整改后报告总数由 2690 降至 2475（主要为 84 处窄化、19 处乘法拓宽、7 处死存储、9 处递归、29 处循环转换等清零，以及 include-cleaner/const 数量随头文件引用微降）。
