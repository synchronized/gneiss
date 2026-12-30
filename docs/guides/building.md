<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 构建与测试 Gneiss

从仓库根目录运行。准备 CMake 3.23 以上、C 和 C++20 编译器。首次联网配置会引入
[CaorsBuild v0.3.0](../../cmake/dependencies/bootstrap.cmake) 和
[caors-core v0.24.0](../../cmake/dependencies/caors_pin.cmake)。两者独立版本化。
[构建入口](../../cmake/dependencies/caors.cmake)通过 CaorsBuild 探测目标系统和 C++ 编译器。
下例使用 PowerShell。Windows 安装 LLVM、Ninja、Visual Studio C++ 构建工具和 Windows SDK 后，
可用[根工程预设](../../CMakePresets.json)构建 Debug 版本。确保 `clang`、`clang++` 和 `ninja` 在 PATH 中。

```powershell
git submodule update --init 3rd/entt 3rd/miniaudio
cmake --preset windows-clang-debug
cmake --build --preset windows-clang-debug
ctest --preset windows-clang-debug
```

用 `cmake --list-presets=all` 查看当前系统可选项。配置、构建和测试使用同一个名称，
生成目录为 `build/<预设名>`。若目录仍有旧引擎缓存，先将其移走。

| 名称前缀 | 工具链 | 示例 |
| --- | --- | --- |
| `windows-clang` | LLVM 和 Ninja | `windows-clang-debug` |
| `windows-vs2022` | Visual Studio 2022 x64，构建和测试预设选择配置 | `windows-vs2022-static-release` |
| `linux-clang` | Clang 和 Ninja | `linux-clang-release` |
| `linux-gcc` | GCC 和 Ninja | `linux-gcc-static-debug` |

每个前缀均支持 `-debug`、`-release`、`-static-debug`、`-static-release`。
前两种使用动态 Caors，带 `-static-` 的使用静态 Caors。Gneiss 各领域库保持静态链接。
额外的 `windows-clang-profiling` 使用动态 Caors 和 `RelWithDebInfo`，可供外部采样分析，
显式选择 NONE。原生 CPU 插桩由 Caors 提供。使用匹配的 Tracy 0.15.0 工具，在两个终端先启动样例，再在四秒内连接本机。

```powershell
cmake --preset windows-clang-tracy-basic
cmake --build --preset windows-clang-tracy-basic --target gneiss_profile_test
build/windows-clang-tracy-basic/tests/integration/caors/gneiss_profile_test.exe --capture
# 另一个终端
tracy-capture -a 127.0.0.1 -o build/two-frames.tracy > build/two-frames.log
# 用 --poll 替换 --capture，另存为 build/poll.tracy 和 build/poll.log，再核对两次采集
python tests/engine/scene/check_profile.py build/poll.tracy build/two-frames.tracy
```

将预设和路径换成 `windows-clang-tracy-detailed` 可查看逐次 `ecs.update`，核对时增加 `--detailed`。
两种预设使用共享 Caors 和同一份动态 Client。静态构建配合 `CAORS_LIBRARY_TYPE=STATIC` 和 `TRACY_STATIC=ON`。
安装树消费者需要部署对应运行库，见[独立消费者](../../tests/engine/headers/CMakeLists.txt)。
预编译 Caors 的后端与级别必须匹配。退出采集工具即断开，彻底去掉插桩可在新目录执行
`cmake --preset windows-clang-profiling -B build/clean-none`，再执行 `cmake --build build/clean-none` 与 `ctest --test-dir build/clean-none`。

样例默认运行双 World 场景，`--poll` 仅轮询和关闭，`--capture` 跑两个有效帧，`--bench` 再测 4096 次同步 tick（微秒）。
对照同一工具的零帧捕获，检查主帧增量及一次解码。每次采集使用新文件。
`asset.started_attempt`、`asset.published_attempt` 和 `asset.completed_attempt` 分别表示管理器内的启动、成功发布与交付入口编号。
曲线只辅助定位，不能唯一标识跨管理器请求。启用原生 IO 时，`io.native.active_slots` 表示工作线程占用槽数，含打开操作，不含排队请求。
需要按生产和等待者区分跨帧加载时，运行同一样例的 [`--trace` 模式](../reference/assets.md#追踪跨帧加载)，NONE 构建同样可用。
完整范围见[专题验收](../engineering/checklists/profiling.md)。

也可手动配置 Release 构建。

```powershell
git submodule update --init 3rd/entt 3rd/miniaudio
cmake -S . -B build/foundation -DCMAKE_BUILD_TYPE=Release -DGNEISS_BUILD_TESTS=ON
cmake --build build/foundation --config Release
ctest --test-dir build/foundation -C Release --output-on-failure --no-tests=error
```

首次验证请使用空构建目录。旧缓存可能引用已隔离的源码和 Granit。顶层默认启用测试，父工程嵌入时默认关闭。
[引擎目标](../../engine/CMakeLists.txt)可通过源码或安装包消费。当前未提供编辑器。

## 可选图形构建与离屏验证

`GNEISS_PRODUCT` 选择当前构建需要的图形依赖。原生 CLIENT 可另行启用[窗口入口](#运行原生窗口客户端)，编辑器尚无独立入口。

| 配置 | 图形后端 | 限制 |
| --- | --- | --- |
| HEADLESS（默认）、SERVER、COOKER | 无 | Cooker 要求本机资产工具。Server、Cooker 禁用音频设备 |
| CLIENT、EDITOR | Vulkan | Windows、Linux 原生目标 |
| WEB | WebGPU | Emscripten 浏览器，需要 emdawnwebgpu Port，禁用原生音频设备 |

[依赖声明](../../cmake/dependencies/granit.cmake)固定 Granit v0.95.0 发布源码及摘要，沿用父工程的缓存、
Caors 0.24.x 与可选 Tracy 目标。选择源码是为了让 Clang 构建和 CPU 插桩共享同一运行库。
Granit 0.95.0 调整了蒙皮矩阵布局，旧版蒙皮 Shader 归档不能复用。
升级时同步重编宿主、插件与 Shader 工具，重新生成 Shader 归档和绘制样本。
离线构建资产命令行工具或宿主 Shader 编译器前，需在共享依赖缓存中准备 CLI11 2.7.2 归档。
`gneiss_assetc` 和 `gneiss_client_assetc` 共用解析入口，执行 `--help` 查看当前工具支持的参数。
父工程也可以预先提供 `CLI11::CLI11`。引擎运行时无需链接 CLI11。
标准 Forward 光照入口将视图资源放在组 0、材质放在组 1。独立材质入口仍使用组 0。
窗口只编译 `forward-renderer,base-color,pbr,post,picking,skinning` 所需程序。双后端测试使用全量标准归档，检查基色贴图与完整贴图模板的绑定组和资源槽。
切换版本后先重建宿主的 `gneiss_shader_cases`，再编译使用这些样本的 CLIENT 和 WEB。
静态 Caors 配静态 Granit。预编译 SDK 不包含 Tracy Client，本入口不额外加载 SDK。
图形库只用于构建树，当前安装包仍提供无图形的基础接口。切换产品建议使用独立目录。

```powershell
cmake --preset windows-clang-tracy-basic -B build/client -DGNEISS_PRODUCT=CLIENT
cmake --build build/client --target gneiss_gpu_test
ctest --test-dir build/client -R "gneiss_gpu|gneiss_products" -V

emcmake cmake -G Ninja -S . -B build/web-gpu -DGNEISS_PRODUCT=WEB -DCAORS_LIBRARY_TYPE=STATIC -DCMAKE_BUILD_TYPE=Release
cmake --build build/web-gpu --target gneiss_gpu_test
python tests/integration/rendering/check_browser.py build/web-gpu --chrome "$env:CHROME"
```

[渲染宿主测试](../../tests/integration/rendering/gpu.cpp)创建两个 World，各自发布空场景快照。
共用一台设备向同一离屏目标清屏两次，分别关联两个宿主帧。停止第一轮后立即开启第二轮，旧停止请求必须被拒绝。
唯一收集者按采集代与提交点匹配来源，最多保留 64 条关联，每轮至多消费 8 条。曲线
`gpu.clear_duration_ns` 的横轴是 CPU 发布时刻。这里每次提交只有一个清屏通道，不覆盖多视图或多通道归属。
原生测试输出 timed 或 untimed，后者表示未获得计时能力。浏览器检查要求分别通过计时和主动禁用两种情形。
原生程序传 `--capture` 可留出四秒连接 Tracy。传 `--disabled` 可检查不请求时间戳时的提交、回收和关闭。
产品配置与非法组合可单独运行 `cmake -P cmake/testing/check_products.cmake` 检查。

### 验证无图形服务器配置

```powershell
cmake --preset windows-clang-debug -B build/server -DGNEISS_PRODUCT=SERVER -DGNEISS_BUILD_WINDOWED=OFF -DGNEISS_AUDIO_DEVICE=OFF -DGNEISS_BUILD_ASSET_TOOLS=OFF -DGNEISS_BUILD_SHADER_TOOLS=OFF
cmake --build build/server --target gneiss_headless
ctest --test-dir build/server -R "^gneiss_headless$" --output-on-failure
```

`SERVER` 选择无 GPU 产品配置。当前可运行[无窗口宿主](../../runtime/app/headless/main.cpp)
验证应用和 World 生命周期，尚未提供独立的联网游戏服务器。

### 运行原生窗口客户端

`GNEISS_BUILD_WINDOWED` 默认关闭。仅原生 CLIENT 可启用，需要桌面会话、Vulkan 设备和下节的宿主 Shader 工具。
以下命令假定 Tint 已放入 PATH，或在配置时另传下节的 `GRANIT_SHADER_TOOLCHAIN_ROOT`。

```powershell
cmake --preset windows-clang-tracy-basic -B build/window -DGNEISS_PRODUCT=CLIENT -DGNEISS_BUILD_WINDOWED=ON -DGNEISS_BUILD_ASSET_TOOLS=ON -DGNEISS_BUILD_SHADER_TOOLS=ON
cmake --build build/window --target gneiss_client_demo gneiss_cook_test
ctest --test-dir build/window -R "^gneiss_client_" --output-on-failure
& ./build/window/runtime/client/RelWithDebInfo/gneiss_client.exe
```

[客户端](../../runtime/app/client/CMakeLists.txt)通过 Granit 的 SDL3 解析规则复用已有目标或安装包，源码回退使用 SDL 3.4.10。
离线源码构建还需缓存该归档。窗口与事件由 SDL3 处理，Surface、交换链和呈现由 Granit 处理。
在窗口内用鼠标左键拾取网格。坐标从窗口单位换算为物理像素，命中时标题显示“已选中网格”，点击背景恢复原始标题。
回读异步完成，新点击替代未完成的旧请求。窗口缩放、最小化或交换链重配会丢弃旧请求。
冒烟测试在调整尺寸后发起中心像素拾取并等待回读完成，具体命中与遮罩由离屏用例验证。

单独构建 `gneiss_client` 只嵌入标准 Shader 库，不生成示例场景。可关闭
`GNEISS_BUILD_ASSET_TOOLS`，保留 `GNEISS_BUILD_SHADER_TOOLS`，启动时显式指定已有分包和入口 GUID。
使用相同配置构建并运行[双区地牢](../../examples/dungeon/README.md)，执行
`cmake --build build/window --target gneiss_dungeon_run`。该命令会打开窗口并沿固定路线往返一次。
将目标换为 `gneiss_dungeon_zones` 可沿同一路线按区装卸。使用 `gneiss_dungeon_views` 可验证
[低频预览与图集预算](../../examples/dungeon/README.md#低频预览与图集预算)。只生成程序和数据可改用 `gneiss_dungeon_demo`。
启用测试后可运行 `ctest --test-dir build/window -R "^gneiss_dungeon_" -V` 检查采样点、共享网格和退出状态。

提供固定的 `GNEISS_KNIGHT_SOURCE` 后，可运行[双骑士动画窗口](../../examples/knight/README.md)。
该选项自动启用 ozz 骨架采样，使用现有原生窗口和资产工具。
运行 `cmake --build build/window --target gneiss_journey_run` 可验证[角色双区往返](../../examples/knight/README.md#双区往返)。

开启资产工具后，`gneiss_client_demo` 同时构建窗口宿主和示例数据。`gneiss_client_assetc` 导出[项目组件描述](../reference/cooking.md#项目组件描述)，通用 `gneiss_assetc` 将[示例场景和渲染资产](../../examples/crystals/assets)打包到程序旁的 `scene` 目录。

启动后可看到三颗旋转的晶体。左侧和中间共享 OBJ 网格，右侧使用[双图元 GLB](../../examples/crystals/assets/faceted.glb)，主体为玫红色，尖端为琥珀色。转速由场景指定。
调整窗口大小会重配交换链，最小化暂停绘制，按 Esc 或关闭窗口退出。
传入 `--smoke preview.png` 可保存首帧的 sRGB 读回图，检查示例中四个位置在缩放前后的颜色并自动退出。
同一次窗口验收还会创建临时调试相机。它相对场景相机向右平移，使用同一 World 的网格和灯光。
预览在主窗口继续绘制两帧后才消费配方，先读回 128×96 的图像，释放视图后再以 192×128 重建。
两次都检查青色主体在预览左侧。晶体场景还检查预览中央的玫红色，Prefab 检查中央的背景。
预览相机随验收结束销毁，无需修改场景资产。Crystals 还会在旧场景中移动父节点、重装网格组件、
更换材质并发起拾取。在独立 World 呈现替换场景后解绑旧场景，检查旧请求失效。
测试还会验证清单损坏、缺少方向光、缺少材质实例、槽数不符、贴图缺少 UV0、法线贴图缺少有效切线（包括 UV 退化且无法生成切线）和缺少环境纹理时的错误退出路径。

也可传入两个参数 `分包目录 入口GUID`。入口可用场景或[静态 GLB 生成的 Prefab](../reference/glb-reimport.md#从静态-glb-生成-prefab)。
Prefab 入口使用 `.meta` 中 `glb.prefab.*` 行末的资产 GUID。相机和方向光都缺失时，客户端为 Prefab
创建临时预览视图，相机位于 (0, 0, 3.6)，不会自动调整取景。普通场景仍须自行提供相机和方向光。
`--smoke 分包目录 入口GUID` 用于固定验收夹具，会核对指定位置的颜色，任意模型请使用普通预览模式。
窗口读取目标 1 的 GNMS1 分包集。目录中须有 `manifest.txt`、`assets.gnms` 和按清单顺序从
`part-0.gnpk` 开始连续编号的 1 至 256 个文件。随包清单用于检查一致性。启动时校验全部分包索引。
配置时加 `-DGNEISS_NATIVE_IO=ON` 可通过原生文件句柄按范围读取内容，每个文件上限 64 MiB。
关闭该选项时，客户端先将分包全部读入内存，合计上限 64 MiB。
客户端用场景事务恢复对象层级和组件，选择一个启用的透视相机、一个启用的方向光及至少一个启用的模型。
这些对象都需要变换组件。场景和 Prefab 通过引擎组件 `gneiss::mesh_renderer` 引用网格和材质实例。
普通预览使用单级网格。[地牢分区路线](../../examples/dungeon/README.md#楼梯与图集的精度切换)支持两级网格，并按主视图需求切换共享图集的 Mip 范围。
`mesh_renderer_description` 保存资产 GUID。异步实例化按目标取得资产句柄，未登记或类型错误会导致准备失败。
句柄不保证内容已就绪，客户端仍需在绘制前检查加载结果。
示例用独立的 `rotation_speed` 组件指定绕局部 Y 轴的转速（弧度每秒），省略时静止。旧版 `mesh_instance` 仍由客户端读取。
[场景示例](../../examples/crystals/assets/scene.json)中的 `surface` 绑定第一个图元，
可选的 `additional_surfaces` 按顺序绑定后续图元。槽数须与图元数相同，多个槽可以引用同一材质。
客户端按固定版本读取材质、模板和 Shader 归档，选择唯一的 `surface` 绘制遍，验证并发布标准表面的三个向量。
Forward 使用 Granit 标准光照程序，接受默认绘制状态、标准常量和[成对声明的标准贴图](../reference/cooking.md#标准贴图省略规则)。
[基色模板](../../examples/crystals/assets/textured.json)使用 Granit 的 `base_color_map` 和 `base_color_sampler` 参数身份。
独立 Shader 归档用于核对布局。绘制时由 Forward 选择光照程序，基色纹理按 sRGB 采样并乘以线性基色，设备可选用已上传的各级 mip。
贴图网格须提供 [UV0](../reference/cooking.md#构建并按块读取网格和纹理)。纯色材质可用仅含位置的网格。
[完整贴图模板](../../examples/crystals/assets/mapped.json)要求五对贴图和采样器，网格须提供位置、UV0 和法线。
没有法线贴图时，含金属粗糙度、遮蔽或自发光贴图的材质使用 `mapped_no_normal`，无需切线。
基色和自发光按 sRGB 采样，切线空间法线和其余数据按线性值采样。示例中的金属粗糙度和遮蔽槽共用
`orm.ppm`，R 为遮蔽，G 为粗糙度，B 为金属度。声明了法线贴图但无法提供有效切线时，客户端拒绝绘制。
同一场景的模型按 GUID 共享已上传的网格和已发布的材质。既有内嵌表面和 `scene_record` 单网格包仍可预览。

可选的环境组件引用一张 2×12 的线性 RGB 纹理。按 +X、−X、+Y、−Y、+Z、−Z 从上到下排列六个 2×2 面。
客户端在启动时读取第 0 级像素，生成并上传环境光。省略组件时使用默认光照，显式引用失效时启动失败。

`gneiss_client_assetc` 与通用 `gneiss_assetc` 共用命令和打包逻辑，额外注册[客户端组件](../../runtime/src/client/components.cpp)。
使用 `--slang` 后可在同一批输入中提供 Shader、模板和材质，标准表面头来自锁定的 Granit 源码。
在前述 Windows 构建下，确保 spirv-val 和 Tint 在 PATH 中，或将下列命令中的工具参数换成可执行文件路径。
输出目录须为新目录。修改入口资产身份后需传入对应 GUID。

```powershell
$sample = "examples/crystals/assets"
$files = "scene.json", "crystal.obj", "faceted.glb", "sky.ppm", "surface.slang", "surface.json", "azure.json", "amber.json", "rose.json", "textured.slang", "textured.json", "azure.ppm",
  "mapped.slang", "mapped.json", "albedo.png", "orm.ppm", "normal.ppm", "emission.ppm" | ForEach-Object { "$sample/$_" }
& ./build/window/tools/assetc/client/gneiss_client_assetc.exe --slang (Get-Command spirv-val).Source (Get-Command tint).Source --split $files.Count 1 1 msgpack build/window/demo @files
& ./build/window/runtime/client/RelWithDebInfo/gneiss_client.exe build/window/demo 6a45e7c2-648e-45a2-aef7-d3e22a3b84d9
```

### 宿主 Shader 工具与跨后端绘制验证

`GNEISS_BUILD_SHADER_TOOLS` 默认关闭。仅在原生宿主启用，COOKER 无需 GPU。
宿主需要 Python 3、`spirv-val` 和 Tint。Granit 按 CaorsBuild 缓存和离线策略解析 Slang SDK 2026.24.1，
也可用 `GRANIT_SLANG_ROOT` 指定匹配的 SDK。首次联网构建后，离线缓存需保留 Slang SDK 的 zip、
Granit、SPIRV-Headers 和 SPIRV-Reflect 的源码归档。
Gneiss 在 [Granit 根入口](../../cmake/dependencies/granit.cmake)一次选择所需组件。
图形产品启用 `GRANIT_BUILD_RUNTIME`，本机 Shader 工具启用 `GRANIT_BUILD_SHADER_TOOLS`。
两者可同时启用。仅构建宿主工具时无需图形运行库，Web 只消费原生宿主生成的样本。
若父工程已经引入 Granit，须在首次引入时启用全部所需组件，并使用 CaorsBuild 0.3.0 和 Caors 0.24.0 或更新的 0.24.x 补丁。

对比测试另需本机 `slangc` 和 `dxc`，两者齐备时注册 `gneiss_shader_cases`。
将上述命令放入 PATH，或用 `GRANIT_SHADER_TOOLCHAIN_ROOT` 指向含 bin/tint 和 bin/dxc 的工具目录。
已有 Windows x64 工具包可用以下命令。缓存齐备后追加 `-DCAORS_BUILD_OFFLINE=ON`。

```powershell
$root = "$PWD/vendor/cache/toolchains/shader-toolchain/granit-shader-toolchain-v20260720.160313-windows-x64"
cmake --preset windows-clang-debug -B build/shader-host -DGNEISS_PRODUCT=COOKER -DGNEISS_BUILD_SHADER_TOOLS=ON "-DGRANIT_SHADER_TOOLCHAIN_ROOT=$root"
cmake --build build/shader-host --target gneiss_shader_cases
```

将 `"-DGNEISS_SHADER_CASES=$PWD/build/shader-host/shader-cases"` 追加到上节 CLIENT 和 WEB 的配置命令，
重新构建并运行对应测试。浏览器脚本追加 `--shaders` 检查六个对照用例。宿主同时启用资产工具时，
再追加 `--shader-asset` 核对 Shader 分包的蓝色和材质覆盖的洋红色像素回读。
[光照样例](../../tests/tools/shader/lighting.slang)还检查四个区域，左右切换红绿数组层，
上下分别通过和未通过深度比较，主通道应约为 148 和 128，其中 128 来自 Cube 环境贴图。
修改样本或升级 Granit 后先重新生成，再构建消费端。

宿主还用同一版本的 `granit_shader_compiler` 生成 Vulkan 和 WebGPU 共用的 `standard.grshlib`，
嵌入测试头。[Forward 用例](../../tests/integration/rendering/forward.h)向已绑定的 World 提交网格和标准材质，
使用上传后的环境贴图、正交相机和方向光，读取色调映射后的离屏颜色。检查日志中的 `SHADER_OK=forward`。
相机、方向光、网格姿态和资产引用从 ECS 提取。前五帧检查天空和网格颜色、降低光强、横移相机、加入投影物和移除投影物。
移除投影物后接收面中心应变亮。第六帧检查同一接收面从红色变为绿色。

启用宿主资产工具时，还应看到 `SHADER_OK=forward-package`、`SHADER_OK=forward-lod`、`SHADER_OK=forward-uv1` 和 `SHADER_OK=forward-slot`。
用例从分包读取共享位置和最粗级索引，按绕序计算面法线，再换包更新同一材质实例的颜色。
两个视图对同一版本的同级需求只发起一次读取。撤销后重新请求，旧结果不能写回。第七帧补入精细级，左侧采样点从背景变为绿色。
第八帧拉远相机，缺失的中间级回退到粗级。中间级已发起设备上传时，零额度暂停推进，拉近相机后撤销交付。
第九帧拉近相机，构建绘制图后、提交前撤销精细级驻留。该帧仍应显示精细级，第十帧才回退到粗级。
读回后再加载两个精细级，单轮最多新发起一次级别读取并推进一次上传。仅访问中间级后清空需求，
将驻留字节额度降至 72 字节，确认只保留中间级。精细级需要 144 字节，少一个字节时不得接纳上传。
第十一帧使用双色条纹贴图。UV1 的 U 坐标加上基色槽偏移后命中蓝色，误用 UV0 或遗漏偏移都会采到红色。
第十二帧两个对象共享网格和材质，只有中心对象的槽覆盖为红色。第十三帧清除覆盖后两者都显示蓝色。

调度先选可见需求，再选预取和后台需求。同类按重要度从高到低处理，相同时沿用输入顺序。
多个视图请求同一级时取最高优先级，每轮只计一次。默认有需求即可读取，`stable_ticks` 可要求连续多轮出现。
用例设为两轮，需求中断后重新计数。该策略只延迟新读取，不改变 Granit 的绘制距离阈值。

读取按[固定版本块目录](../reference/assets.md#查询固定版本的块大小)中共享位置和目标索引的存储长度计费，
命中缓存也按相同额度接纳。上传按发起设备请求时的展开顶点长度计一次，后续轮询只占次数。
驻留统计仅包含资源表中的精细级顶点，不包含最粗级、暂存、在途上传或旧绘制图保留的资源。
因此这些数值不能用于推算实际磁盘流量或物理显存峰值。

距离阈值由渲染宿主提供，从零严格递增。最粗级随网格常驻，其他级可独立加入和撤销。
驻留变化后需要重新提交受影响的场景代理。渲染服务按当前视图快照中的 Granit 对象身份反查资产版本。
Granit 在发起几何上传时复制输入，提交完成后才交付网格。发起请求和每次轮询各占一次上传推进额度。
撤销请求会放弃结果，已接纳的提交仍由设备完成。平面着色路径按三角形展开顶点，
单次展开上限为 64 MiB，拒绝零面积三角形。标准 Forward 按图元检查材质槽和 Granit
`standard_surface` 所需的顶点属性。测试覆盖同一顶点流中退化 UV 图元与有效切线图元并存的情况。用例引用上游 `surface.slangh`，由 Granit 标准管线负责绘制。
未启用宿主资产工具时，用例使用内置三角形和标准材质，仅验证绘制与换色。

#### Slang 归档与模块依赖

同时启用 `GNEISS_BUILD_ASSET_TOOLS` 和 `GNEISS_BUILD_SHADER_TOOLS` 后，可以单独构建归档。
归档和增量测试均无需 DXC、slangc 或 GPU。沿用上面的 Windows 目录。

```powershell
cmake --build build/shader-host --target gneiss_shader_cook gneiss_shader_incremental gneiss_material_test
& ./build/shader-host/tools/shader/gneiss_shader_cook.exe tests/tools/shader/blue.slang build/shader-host/blue.grshlib (Get-Command spirv-val).Source "$root/bin/tint.exe" --module palette.slang --module scale.slangh
ctest --test-dir build/shader-host -R "gneiss_(shader_archive|shader_incremental|material_test)" --output-on-failure
```

输入是[根源码](../../tests/tools/shader/blue.slang)和同名的
[.slang.meta](../../tests/tools/shader/blue.slang.meta)。保留源 GUID 和有效的 `shader` 资产 GUID，
后者用于运行时查询。默认由唯一顶点入口和片元入口自动组成 `default` 程序。
需要多程序时，在 Shader 的 `GNMETA1` 身份行之后按键排序写入全部配对，每行依次为
`P`、局部 Program 键、顶点函数名和片元函数名。例如两个程序共用 `vs` 时可写为

```text
P default vs fs
P swap vs alternate
```

显式配置最多 64 项，不再隐式追加程序。按阶段匹配唯一入口，缺失或重载歧义会阻止构建。
需要材质离线变体时，在所有 `P` 行后按 Feature GUID 升序追加 `F` 行。下例只为 `swap` 保留两个变体。

```text
F 2d066040-cf04-4082-810d-a8f372a04f32 Mode COLOR_MODE 0 2 0 0 1 9 swap
```

字段依次为稳定 GUID、名称、整数宏名、默认逻辑值（`-` 表示必填）、值对数量、
按逻辑值升序排列的逻辑值与宏值对、按键排序的消费程序列表。沿用同一 GUID 可以修改宏编码。
示例中省略 Mode 时宏值为 0，显式指定逻辑值 1 时宏值为 9。`default` 不消费该维度。
源码在入口分析时也须能在未定义宏的条件下解析，可使用 `#ifndef` 提供分析用的宏值。
默认展开每个程序消费的值域组合。只有确认某个程序的全部调用都来自本次打包的材质时，
才在全部 `P` 行后、`F` 行前增加 `R` 行，按程序键升序排列。例如上面的程序可以这样配置。

```text
P default vs fs
P swap vs alternate
R swap
F 2d066040-cf04-4082-810d-a8f372a04f32 Mode COLOR_MODE 0 2 0 0 1 9 swap
```

`R swap` 让 Cooker 按模板默认值和材质实例的完整覆盖组合保留 `swap` 变体。
使用 `--package` 并提供相关模板和材质。独立编译缺少请求时会失败。
有脚本、动态加载或其他未纳入打包的调用方时，应省略对应的 `R` 行。
单个 Shader 在补齐默认值和去重后合计最多保留 64 个程序变体，包含无维度程序。超限时整批失败。
所有程序的两个目标均验证成功且输入复核通过后，工具才替换输出文件。材质选择见[烘焙参考](../reference/cooking.md)。

每个外部源码用一个 `--module` 显式提供。样本通过 `import palette` 加载
[palette.slang](../../tests/tools/shader/palette.slang)，它又通过 `#include` 读取
[scale.slangh](../../tests/tools/shader/scale.slangh)。路径相对根源码所在目录，使用正斜杠，
只接受规范的 `.slang` 和 `.slangh` 文件名。`source.slang` 是根源码的保留逻辑路径。
共享模块不需身份文件。无依赖时省略所有 `--module`。

归档使用 Granit GRSL，含 SPIR-V、WGSL 和目标反射。要生成[通用资产分包](../reference/cooking.md#shader-分包)，
把输出改为尚不存在的目录，追加 `--package` 和正版本号。

```powershell
& ./build/shader-host/tools/shader/gneiss_shader_cook.exe tests/tools/shader/blue.slang build/shader-host/blue-v1 (Get-Command spirv-val).Source "$root/bin/tint.exe" --package 1 --module palette.slang --module scale.slangh
```

绘制测试嵌入分包、清单和预期摘要。在 World 任务中打开包集合并安装注册表，按资产 GUID
异步读取归档，再按当前后端选择程序，检查 Uniform 数组布局、实际入口和读回颜色。
分包样本使用内存文件，尚未覆盖磁盘或网络交付。

独立的[材质联合校验](../reference/cooking.md#材质联合校验)用例在宿主上编译并检查另一个程序。
在 `--package revision` 后可重复追加 `--template base.json`、`--material surface.json` 和 `--texture color.ppm`，
文件路径相对当前工作目录或使用绝对路径。相邻的 `.meta` 分别需要有效的 `material_template`、`material` 和 `texture` 身份。纹理使用二进制 P6。
同一分包还可用 `--mesh triangle.obj` 追加网格，要求相邻的 `.meta` 包含有效的 `mesh` 身份，
沿用[资产构建工具](../reference/cooking.md#构建并按块读取网格和纹理)的 OBJ 与静态 GLB 导入规则。
同一源码目录中的其他 Shader 可在分包模式下用 `--shader other.slang` 追加，分别读取自己的身份文件与 Program 配对。
所有根源码共用已声明的模块集合，各自按实际使用的模块构建。
绘制测试从分包读取三个材质、一个模板、两个 Shader 和两张纹理。通过引擎准备并发布材质后释放请求，
模板参数反序存放，Shader 同时使用两张纹理和两个采样器。两张纹理共享一个采样器，
其中一张还使用第二个采样器。核对默认绿色纹理的两种过滤配置和覆盖纹理的洋红色像素。三个材质共申请两张纹理与两个采样器。
跨 Shader 顺序测试共用一个深度附件。首项写入深度，等深度项绘制黄色，更远的青色项通过大于比较且不写深度。
接下来的小于比较被拒绝，保留青色。半透明黄色叠加后核对混合像素，最后重绘洋红色。
青色绘制项只使用三个参数，字段名和绑定号均不同。
清空缓存后重新申请并确认原绑定仍可绘制。

#### 前端对照

[离线脚本](../../tools/shader/cook.py)只处理独立源码的 main 入口。显式选择 `dxc`（DXC 加 Tint）、
`slang`（Granit 调用 Slang SDK 直接生成两个目标）或 `slang-glsl`（SPIR-V 经 GLSL，WGSL 直接生成）。
三条路径均验证三角形和带数组的材质。失败时保留上次成功的单个文件，不自动切换前端。
JSON 和生成头仅供实验，未接入正式资产格式。反射数组大小按整个数组报告，运行时绑定布局使用单元素大小。

## 依赖与运行库

- 宿主资产工具通过 CaorsBuild 获取 [cgltf 1.15](https://github.com/jkuhlmann/cgltf/tree/360db1a95480fe102ae9c69b27c5d101167ff5ba)（MIT）。
  离线构建需先缓存[锁定归档](../../tools/asset/CMakeLists.txt)。它只用于[静态 GLB 网格导入](../reference/cooking.md#构建并按块读取网格和纹理)，运行时不解析 GLB。
- 宿主资产工具通过 CaorsBuild 获取 [stb_image 2.30](https://github.com/nothings/stb/tree/013ac3beddff3dbffafd5177e7972067cd2b5083)（MIT 或公有领域），
  只启用 PNG 内存解码。离线构建需先缓存 [固定归档](../../tools/asset/CMakeLists.txt)。运行时和 Web 目标无需这个头文件，
  只读取构建后的 RGBA8 块。无 PNG 需求时仍可使用 P6 PPM 输入。
- 源码构建默认使用仓库 `vendor/cache`，锁等待 300 秒。可指定绝对路径 `CAORS_BUILD_CACHE_DIR`、
  非负秒数 `CAORS_BUILD_LOCK_TIMEOUT` 和 `CAORS_BUILD_OFFLINE=ON`。
  联网配置一次后，将 `archives` 中以名称和 SHA-256 命名的 caors-build、caors、glm 归档
  复制到离线缓存的同名子目录。启用原生 IO 时还需 libuv。保留完整文件名。
  core 使用 [Release 附件](https://github.com/synchronized/caors-core/releases/tag/v0.24.0)，
  自动生成的源码归档不能通过该摘要。EnTT、miniaudio 和 miniz 仍按 Git 子模块固定，离线前按需初始化。
- 已有安装包可分别指定 `CaorsBuild_DIR` 和 `caors_DIR`，两者均指向相应 Config 文件的目录。
  也可用 `CAORS_TOOLS_ARCHIVE` 指定固定工具归档的绝对路径。切换源码和安装包时使用新构建目录。
- 父工程先加载兼容的 CaorsBuild 0.3.0 至 0.4 之前的版本（构建 Granit 0.95.0 时必须为 0.3.0），调用 `caors_configure_dependencies` 设置全局策略，
  再用 `caors_declare_dependency` 精确锁定 `caors` 和可选的 `libuv`。Gneiss 仅提供目录默认值，
  接受 0.24.x 的 core 和 1.52.1 至 2.0 之前的 libuv。相同版本须匹配摘要。
  多个子工程共享时建议由父工程先 `caors_add_dependency(caors ...)`，再 `add_subdirectory`。
  引入预装包时在共同父目录调用 `find_package(caors ...)`，确保所有子目录可见。
- `CAORS_LIBRARY_TYPE` 接受 `AUTO`、`STATIC` 或 `SHARED`。本地单体可用静态库，Web 使用静态库。
  跨模块共享 CAORS 对象时，父工程选择 `SHARED`，宿主与插件使用同一套目标和同一份运行库文件，
  工具链、配置及 CRT 必须匹配。Windows 下仓内可执行目标构建后会复制所选 DLL 到运行目录。
  Caors 0.24.x 默认关闭性能采集（`CAORS_PROFILING_BACKEND=NONE`）。Web 保持关闭。升级时一起重编译运行库、宿主和插件。
  安装包和宿主验证见[独立核验](../engineering/checklists/reconstruction.md#独立核验-caors)。

## 源码组织和默认装配

源码工程用 `add_subdirectory`，安装后用 `find_package(Gneiss CONFIG REQUIRED)`。
两种方式均可链接 `gneiss::engine` 使用原生 C++20 对象，公开入口位于
[engine/include/gneiss](../../engine/include/gneiss/)。消费者通过 `<gneiss/application/application.h>` 接入，使用目标提供的包含目录。

```cmake
find_package(Gneiss CONFIG REQUIRED)
add_executable(my_host main.cpp)
target_link_libraries(my_host PRIVATE gneiss::engine)
```

[消费者用例](../../tests/engine/headers/consumer.cpp)展示启动、创建 World、更新和停机。
只使用无依赖值类型时可链接 `gneiss::headers`。调用领域接口时选择对应的
`gneiss::io`、`gneiss::vfs`、`gneiss::assets`、`gneiss::world`、
`gneiss::scene_data`、`gneiss::scene_runtime` 或 `gneiss::application`。
`gneiss::audio` 仅在启用音频时提供。`<gneiss/config.h>` 的
`GNEISS_HAS_NATIVE_IO`、`GNEISS_HAS_OFFLINE_AUDIO` 和 `GNEISS_HAS_AUDIO_DEVICE`
控制可用接口。宿主与插件应使用同一配置头和匹配的工具链，不能自行修改宏。

[头文件验收](../../tests/engine/headers/tests.cmake)逐头独立编译。
公开头可以使用 Caors 类型。EnTT 由 ECS 模板的安装细节使用。
不要直接包含 `detail/`、引用 `engine/src` 或将私有原生句柄当作业务身份。
链接不会启动项目或自动注册业务类型。

### 安装与独立消费

顶层默认打开 `GNEISS_INSTALL`，作为子工程时默认关闭。以下命令在完成根工程 Release 构建后运行。
先选择尚不存在的安装目录，再移动整个前缀，以验证消费工程不依赖原位置。

```powershell
cmake --install build/foundation --config Release --prefix build/sdk-stage
Move-Item -LiteralPath build/sdk-stage -Destination build/sdk-relocated
cmake -S tests/engine/headers -B build/sdk-consumer "-DCMAKE_PREFIX_PATH=$PWD/build/sdk-relocated"
cmake --build build/sdk-consumer --config Release
ctest --test-dir build/sdk-consumer -C Release --output-on-failure --no-tests=error
```

Gneiss 领域库采用静态归档。安装包按构建时的版本和静态或共享链接方式核对 Caors。原生对象接口不承诺跨版本二进制兼容。
从源码引入的 Caors 随独立构建安装。使用外部 Caors 时需同时提供相同版本、相同链接配置的包前缀。
Windows 共享模式参见[消费工程](../../tests/engine/headers/CMakeLists.txt)中的 DLL 部署。
同进程的宿主和插件须复用同一个 Caors 共享库。

[引擎分层和目标归属](../concepts/architecture.md) · [模块接口与示例](../reference/README.md)

## 运行无窗口宿主

顶层构建生成 [gneiss_headless](../../runtime/app/headless/main.cpp)。下面以 Windows 多配置生成器为例。单配置生成器的程序位于构建目录下。

```powershell
$exe = "./build/foundation/Release/gneiss_headless.exe"
& $exe
Set-Content -LiteralPath build/foundation/scene.json -Encoding utf8 -Value '{"revision":29}'
& $exe build/foundation/scene.json
```

无参数时使用内置记录。指定文件时读取 UTF-8 JSON，成功打印 World B 接收的版本号并返回 0。
输入包含必填整数 `revision` 和可选网格引用 `geometry`，本轮运行时拒绝未知字段。
无效记录或任务失败返回 1，参数错误或文件不可读返回 2。此入口验证最小记录，未承诺完整场景格式或作者文档回写。

[Application](../../engine/include/gneiss/application/application.h) 启动后才提供项目借用。两个 World 共享同一次解码。
A 暂停并取消等待后，B 仍可读取结果。无窗口示例在支持后台线程的原生平台启用两个工作线程。
嵌入宿主默认使用手动模式，需要后台解码时在构造时选择线程数。

```cpp
gneiss::application app{gneiss::application_options{.background_threads = 2}};
```

设置为 0 时，Game 和 Data 在宿主线程分轮推进。原生后台模式至少需要两个线程。
Web 仅支持 0。非法配置使 `start()` 返回 `invalid_config`，不会发布项目。
解码回调须允许后台调用，不能借用 Game 域对象。线程和队列边界见[执行域](../concepts/architecture.md#执行域)。

只有 `tick` 推进帧。它先确定本帧的 World 与等待范围，再有限轮询任务，最后更新 World。
轮询期间发起停止时跳过更新。单独 `poll` 只处理任务和清理。停止后重复调用 `poll` 直到 `stopped`，再销毁宿主。
外部操作必须保活所属注册代。项目及 World 指针不可跨关闭完成点使用。
可向 `create_world(config)` 传入各自的固定步长、单帧裁剪和最大步数。非法配置或停止期间返回空指针。
注册回调返回失败时不发布项目。启用异常的宿主中，回调抛出异常时先启动清理再向调用者传播异常。

仓内调用 `project.load_scene_file(path, limit)` 默认按 JSON 解码。二进制记录显式传入第三个参数
`scene_format::messagepack`，不会按扩展名猜测。读取失败时检查 `scene_load::read_error` 获取 IO 错误。
场景中的 `geometry` 是 [`asset::ref<mesh>`](../../engine/include/gneiss/infrastructure/asset/ref.h)，只保存 GUID。
扫描会校验引用域和声明类型，不会触发加载。缺少字段、显式空 GUID 和未解析引用由 `decoded_scene::geometry` 区分。

## 浏览器区间读取

使用已激活的 Emscripten、Ninja、Python 3.10 以上和 Chrome。将 CHROME 设为浏览器可执行文件。此专项不需要窗口或 Granit。

```powershell
emcmake cmake -G Ninja -S . -B build/io-web/app -DCAORS_LIBRARY_TYPE=STATIC -DCMAKE_BUILD_TYPE=Release
cmake --build build/io-web/app --target gneiss_browser_io gneiss_headless gneiss_application_test gneiss_ecs_test gneiss_assets_test gneiss_scene_instance_test
node build/io-web/app/gneiss_headless.js
node build/io-web/app/tests/integration/caors/gneiss_application_test.js
node build/io-web/app/tests/integration/caors/gneiss_ecs_test.js
node build/io-web/app/tests/integration/caors/gneiss_assets_test.js
node build/io-web/app/tests/integration/caors/gneiss_scene_instance_test.js
python tests/integration/caors/check_browser.py build/io-web/app --chrome "$env:CHROME"
```

[测试服务](../../tests/integration/caors/check_browser.py)仅绑定本机回环地址。浏览器按轮推进 Caors 执行器，使用同源响应检查 URL 编码、区间、强 ETag、超限拒绝和取消。
Web 内部目标通过 `gneiss_foundation` 在 C++ 编译和链接时启用 `-fexceptions`。
Node 运行无窗口宿主、Application、ECS 和资产测试，覆盖手动推进、后台配置拒绝、双 World 写回及文件提供器抛出异常的失败路径。
[浏览器传输](../../engine/src/infrastructure/io/browser.cpp)仅供单线程主循环使用。清单必须指定文件大小和强 ETag。
跨源 HTTPS 部署须允许 Range 和 If-Match 请求并暴露 Content-Range、ETag、Content-Encoding，禁止重定向和压缩变换。
只接受与请求匹配的 206 响应。上限针对应用实际接收的正文，浏览器内部网络缓冲不在 Wasm 预算中。
专项通过 Application 和 World 推进 Fetch、场景解码和带在途请求的停止。输出中 `sync_ms` 是最长单轮同步耗时，
`gap_ms` 是上一轮结束到下一轮启动的最长间隔，`callback_ms` 是收到响应头到下一轮宿主推进的最长等待时间。
这是同源无窗口验收，发布平台和跨源服务需另验。
