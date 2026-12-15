<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 注册代与领域反射

[目标设计](README.md) · [Caors 消费边界](caors-integration.md) · [组件目录、安装与写回](component-lifecycle.md)

用一次注册失败检验发布边界。构建失败时，调用方仍应能使用原来的完整注册代。候选签名只说明对象关系。

| ID | 契约 |
|---|---|
| MG20-A | 整代拥有 Registry、Plan、Schema、Catalog。 |
| MG20-B | std::shared_ptr&lt;const reflection_generation&gt; 保活整代。 |
| MG20-C | 高频内部访问使用借用。 |
| MG20-D | 跨生命周期 Operation 保活所属代。 |
| MG20-E | Catalog 从冻结 Registry 派生。 |
| MG21-A | 按依赖顺序销毁。 |
| MG21-B | 代码寿命凭证最后释放。 |
| MG21-C | Builder 与发布对象分离。 |
| MG21-D | Builder 一次性消费。 |
| MG21-E | 全部构建验证成功才发布。 |
| MG22-A | 首版无运行时原子换代机制。 |
| MG22-B | 不可变 Registry 不保证回调天然线程安全；Plan 优先不可变描述，每次执行的 Scratch/Context 独立，实际并发保证由实现决定。 |

## 候选 C++ 布局（概念类型，非已验证签名）

```cpp
class reflection_generation final {
public:
    generation_id id() const noexcept;
    registry_view registry() const noexcept;
    plan_set_view plans() const noexcept;
    const schema_catalog& schemas() const noexcept;
    const component_catalog& components() const noexcept;
    const asset_type_catalog& asset_types() const noexcept;
    const editor_metadata_catalog& editor_metadata() const noexcept;
private:
    generation_id id_;
    code_lifetime_set code_lifetimes_;
    registry_owner registry_;
    plan_set_owner plans_;
    schema_catalog schemas_;
    component_catalog components_;
    asset_type_catalog asset_types_;
    editor_metadata_catalog editor_metadata_;
};
using reflection_generation_ptr = std::shared_ptr<const reflection_generation>;
class reflection_generation_builder {
public:
    registration_context& context() noexcept;
    caors::result<reflection_generation_ptr> build() &&;
};
```

Owner/view 使用 Caors 实际公开类型，不重建 facade。成员逆序销毁只是候选布局，需验证真实依赖；回调、擦除值、Plan 及其销毁代码均须保活。Project Host、World、AssetManager 和超出宿主寿命的 Operation 共享整代。借用 Type/Property/Plan 不单独计数；跨代不得直接混用，转换走 Capture→Migration→Construct。Generation ID 与 Native Type ID 不持久化。离线 Schema Catalog 可独立导出（RG09）。

## 构建与发布

Host 显式注册：Caors 基础/数学 → Gneiss 基础领域 → Engine → 第三方（显式依赖）→ Project → Freeze → 编译所需 Capture/Construct/Restore Plan → Schema 导出 → Catalog 构建与验证 → 发布。重复 GUID、缺失必要 Capability/Plan、无效 Schema 等拒绝发布；候选 RAII 清理。Builder 成功或失败后均消费，不恢复注册状态。仅编译实际授权 Serialization Root 所需 Plan；Lazy Plan 不作为首版必需。首版初始化后固定代，通过正确同步边界交给工作线程；不支持任意动态注册或 DLL 热卸载。

## 注册上下文

```cpp
class registration_context {
public:
    registry_builder& meta() noexcept;
    component_registration& components() noexcept;
    asset_registration& assets() noexcept;
    editor_metadata_registration& editor_metadata() noexcept;
};
```

RC01：仅注册期有效，借用 Builder，不跨线程/异步保存，不访问运行服务。RC02：不建立独立 Component Registry。RC11：持久化组件注册自动收集 Description Root（显式注册是授权入口，不是扫描所有类型）。RC12：冻结后统一编译。RC13：Catalog 为不可变派生索引，不是独立注册权威。Metadata 不替代 Capability；类型级 Capability 不默认捕获 World，执行时传入合法 Context。Capability Contract Identity、ABI 与 Schema 兼容性独立。其余 RC 见 [Component Lifecycle](component-lifecycle.md)。Asset Type Capability 与 Importer/Loader Registry 分离。

## 验收与待验证

验证同项目共享、不同项目隔离；失败构建不发布；重复 GUID/缺失 Plan 拒绝；异步 Operation 保活；销毁顺序及代码寿命；跨代 Plan 拒绝；离线 Schema 导出；并发只读与领域回调线程约束。需审计 Caors Owner/View、Capability 地址稳定性、Plan 编译和 Schema 导出签名。未编译。

## Caors 跨模块接入（CI12–16）

复用 Caors Capability 与共享原生类型身份；宿主在首次使用前签发/绑定公共 Contract、metadata 和 native type。宿主显式保活模块及 allocator，先销毁 catalog、plan、registry 及所有依赖对象，再释放 allocator 和代码。registry_ref 不自动拥有动态库。Executable Reflection 与独立拥有且无模块代码依赖的 Detached Schema Data 分离；模块寿命覆盖调用、协程恢复/销毁、擦除对象析构、回调、Error Category、allocator/deleter 及控制块清理。首版 Runtime Process 重启，不支持任意热卸载，不预建通用 Module Lifetime Framework。

## Schema 与迁移接入（CDI17–36）

复用 Caors Data Schema 与 Record/Path Migration；历史 Schema 可独立保存。自定义迁移回调仍需保活代码与捕获资源，opaque 验证不代表领域完整验证。Native Reflection 与 Logical Schema 分离；简单 Component 可复用 Native Description，Runtime Handle 不默认持久化。Detached Schema 无 Native Registry/代码依赖；不建立重复 Native Schema Registry。
