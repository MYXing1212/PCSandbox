# samples/seg — 智能分割工作台样例图像

由 `tools/synth/gen_seg_samples.py`（numpy + 标准库手写 PNG，2× 超采样抗锯齿）生成；分辨率/内容固定，供
`--segshots`、`--uitest`、`pcdv_tests`（SegImageIO / SegSampleSmoke）与手工演示复用。

| 文件 | 尺寸 | 说明 | 推荐提示 |
|---|---|---|---|
| `panel_rgb.png` | 960×640 RGB 8bit | 拉丝深灰背景 + 6 个铜垫圈（外径 42 / 内孔 17）+ 2 个蓝色六角螺栓 + 1 块绿色 PCB | 点垫圈环带 (170,131) → 主目标 + 5 相似垫圈；矩形框左螺栓 (40,296)-(142,388) → 主 + 1 相似螺栓；圆形/套索圈 PCB (505,464,r≈88) → 单实例 |
| `panel_gray.png` | 800×600 灰度 8bit | 4 个浅灰圆盘（r=46，带中心小孔）+ 2 个深灰方块 + 1 个亮白椭圆 | 点圆盘 (150,124) → 主目标 + 3 相似圆盘 |
| `parts_rgb.png` | 800×600 RGB 8bit | 灰蓝台面 + 4 个同色橙色方块（3 个近景 ~300mm、1 个远景 ~486mm）+ 1 个蓝色方块 | 点近景橙块 (142,141) → 深度加权后仅匹配近景：主 + 2 相似（远景同色块被排除）；关闭深度权重（滑块拖 0）则 4 个橙色都匹配 |
| `parts_depth.png` | 800×600 16bit | 深度图：`mm = raw*0.02 + 200`；含平面倾斜、噪声、矩形/圆形无效深度斑（raw=0） | 与 `parts_rgb.png` 同目录自动配对（`parts_rgb` 去掉 `_rgb` 后查找 `parts_depth.png`） |
| `parts_depth.json` | — | 标定 sidecar `{"scale":0.02,"offset":200.0,"unit":"mm"}` | 面板图像信息显示「标定：296.0 ~ 630.1 mm」 |

重新生成：`PYTHONPATH=<dlpkgs> python tools/synth/gen_seg_samples.py`。
