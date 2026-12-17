<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# Tracy 专题验收

结合[目标契约](../../design/profiling.md)和[构建入口](../../guides/building.md)执行。记录提交、依赖摘要、平台、命令、退出码、日志和捕获文件。区分通过、失败、受阻、未执行和条件未触发。

| 用例 | 范围 | 检查 |
| --- | --- | --- |
| V1 | ET01 | 干净 NONE 无 Client，Native BASIC 和 DETAILED 实采，静态与共享安装消费、冲突拒绝、每进程单 Client，双进程端口与定向采集 |
| V2 | ET02 | 零步和多步共两帧，多 World、双窗口、额外 poll 和关闭均不增帧。零帧对照扣除工具自身计数 |
| V3 | ET03 | A、B 在 0 ms 加入，1 ms 接纳 IO，2 ms 加入 C，3 ms 取消 B，9 ms IO 完成，12 ms 候选就绪，20 ms 发布。单次生产与解码，等待分别 20、3、18 ms。旧 Attempt 和发布失败不能覆盖 Current |
| V4 | ET04、ET05 | 双窗口共用设备，慢视图、相机及目标切换仍归属原执行，共享工作只计一次，关闭 Debug 后 Play 继续 |
| V5 | ET04、ET05 | 停 A 开 B、迟到、重复停 A、空批次和溢出不误停，丢失分层且无阻塞 |
| V6 | ET05 | 独立进程握手、断连、重连、旧回复、慢 Editor，控制隔离且数据有界 |
| V7 | ET06 | Headless 无设备，真实浏览器无 Tracy，WebGPU 有无时间戳均正常运行 |
| V8 | ET02、ET06 | 设备丢失和无帧关闭持续回收。ET-RD 在 Native Vulkan 和 RenderDoc 可用时另验外部抓帧 |
| V9 | ET03、ET07 | 同场景比较原实现、NONE、BASIC 断开与连接、DETAILED 连接，报告中位数、P95、P99、最长同步工作、内存及丢样，GPU 单独对照 |
| V10 | ET04 | 标签变化、共享资源、跨会话迟到及历史覆盖不改变业务身份、渲染结果和曲线归属 |
| V11 | ET07 | 本地独占对照混入并发、替换身份和发布中途读取，只有稳定一致且身份逐项匹配才完整 |

ET07 汇总所有必测结果和条件证据。ET-X 排除同进程部署、完整 Editor 时间线、动态画质、RenderDoc SDK、Web Tracy Client 和自研 GPU 适配器。
