# 取码阶段 · 批次 11：最终自审（审计前几轮全部产出）

请以审查者视角，对前几轮你自己产出的全部 DX11 后端代码做一次**严格自审**。真实接口以本项目头文件为准（下方逐字列出），不得臆造。输出：审查台账（问题分级 P0 阻断 / P1 应修 / P2 备注）+ 必要的最小修复片段。

## 真实基类与数据结构（逐字）

`include/runtime/gs/gs_backend.h` —— `GSRasterBackend`（16 个纯虚方法 + 1 虚析构）：
1. `Initialize(uint8_t* vram, uint32_t vramSize)`
2. `Reset()`
3. `Submit(const GSPrimitiveBatch& batch)`
4. `LoadClut(const GSTex0Reg& tex0, const GSTexClutReg& clut)`
5. `BeginTransfer(const GSTransferCommand& cmd)`
6. `UploadImage(const uint8_t* pixels, uint32_t byteCount)`
7. `Flush()`
8. `TextureFlush()`
9. `Sync(GSSyncReason reason)`
10. `Present(const GSPresentationRequest& request)`
11. `ClearFramebuffer(const GSContext& context, uint32_t clearMask)`
12. `ConsumeLocalToHostBytes(uint8_t* dst, uint32_t dstCapacity)`
13. `ReadVram(uint32_t addr, uint32_t bytes, uint32_t dstX, uint32_t dstY, uint32_t dstPitch) const`
14. `WriteVram(uint32_t addr, uint32_t bytes, uint32_t srcX, uint32_t srcY, uint32_t srcPitch)`
15. `SnapshotVram(std::vector<uint8_t>& out) const`
16. `GetTransferSnapshot() const`

`gs_types.h`：
- `GSPrimitiveBatch{std::array<GSVertex,3> vertices; uint8_t vertexCount; GSDrawState state;}`
- `GSVertex{float x,y; double z; uint8_t r,g,b,a; float q,s,t; uint16_t u,v; uint8_t fog;}`
- `GSDrawState{GSContext context; GSPrimReg prim; GSTexaReg texa; GSTexClutReg texclut; bool pabe; uint64_t scanmsk,dimx,dthe,colclamp; uint8_t fogR/G/B; uint16_t textureWidth/Height; bool linearFilter;}`
- `GSContext{GSFrameReg frame; GSScissorReg scissor; GSTex0Reg tex0; GSXYOffsetReg xyoffset; GSZbufReg zbuf; uint64_t tex1,miptbp1,miptbp2,clamp,alpha,test,fba;}`
- `GSPrimReg{GSPrimType type; bool iip,tme,fge,abe,aa1,fst,ctxt,fix;}`

## 自审清单（逐项给结论）

### 1. 接口一致性
- 16 个纯虚方法在 `GSDx11Backend` 上是否**全部**实现且签名逐字一致（const/引用/返回值）；有无漏实现、签名漂移、把非虚方法误写成 override。
- 工厂 `CreateGSRasterBackendFromEnv(const GSRegisters*)` 与 `CreateGSDx11Backend(const GSDx11Config&)` 声明/定义是否一致；`SetDisplayRegisters(const GSRegisters*)` 在后端类上是否声明。
- 配置加载器引用的所有环境变量是否都有对应字段；字段类型/默认值/钳位范围是否自洽。

### 2. D3D11 API 正确性
- HRESULT 返回值是否漏检（创建设备/上下文/缓冲/纹理/视图/着色器/采样器/混合态/深度态/编译）；失败路径是否回退 CPU 而不是继续解空指针。
- 资源生命周期：缓冲/视图/着色器/采样器/状态对象在析构与 `OnDeviceLost` 是否释放；有无重复 Shutdown、悬空指针。
- 绑定顺序：UAV 与 SRV 不得同资源同时绑定；动态缓冲映射/解除映射配对；IA/VB/CB 槽位号与 HLSL 一致。
- 设备枚举/能力：实例化、UAV 数量、D3D11 设备级别；不支持时安全回退。

### 3. 内存/边界/越界
- 顶点/常量环缓冲切片：偏移/步长/容量检查；`vertexCount` 超 3 时的处理；pp 区域/纹理尺寸越界防护。
- VRAM 8KB 页 PageSet：页号上界；`ReadVram/WriteVram/SnapshotVram` 字节范围；CLUT 256×1 槽位上界。
- 数组下标、位掩码取值、字符串缓冲（lastError_）长度；`std::bit_cast` 类型宽度。

### 4. HLSL ↔ C++ 布局对齐
- `VsInputCpu` 与 HLSL `VsInput` 逐字段类型/偏移/对齐一致；`GsDrawCbCpu` 与 `GsDrawCB` 一致；指出已知不一致（如 `VsInput.uv` uint2 vs `GsvIn.uv` float2、`zDs` 与 `vZBits` 双路径）并给修正方向。
- cbuffer 打包规则（float4 对齐、16B 步长掩码槽）；semantic（POSITION/TEXCOORD/SV_InstanceID/SV_Position）对应。

### 5. 默认行为回归风险
- 未设环境变量 / `PS2X_ENABLE_DX11=OFF` / 设备初始化失败 / 着色器编译失败：是否 100% 等价基线 `GSCpuBackend`；有无残留 DX11 状态、默认打开的未验路径。
- 回退顺序：Submit/Flush/Present/Sync 各阶段失败后剩余图元/传输是否按序交 CPU；`ConsumeLocalToHostBytes` 委派 cpu_ 是否破坏既有语义。
- 锁口径：前端 `m_backendLifetimeMutex`/`m_stateMutex` 不在后端加锁；后端内部线程一期不存在。

### 6. 已知风险台账（复核前几轮疑点）
- 逐条复核：eval 自枚举镜像 D3D11 值需映射；`ctx.hasZ = !gs.zbuf.zmask` 口径；alpha>128 路径未贯通；CLUT 备忘录未比 tbp0/tbw/psm；线性地址 swizzle 占位；双源混合探测未绑 RT 格式；ztst 比较方向依赖反深度；HLSL VS z=0.0/PS 不写 SV_Depth/整数 Z 缺口；M1 UAV Z 检查口径偏宽。给出每条当前代码位置与风险等级。

## 输出要求

- 台账表格：`编号 | 问题 | 级别(P0/P1/P2) | 位置 | 修复片段/方向 | 是否阻断第 3 棒编译`。
- 修复片段沿用既有命名；不改纯虚签名；缺口标 `【实现待定】`；不省略号。
- 若输出截断，结尾标注「未完成: <节/清单>」，下一轮 `-r` 续问。
