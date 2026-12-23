# 本轮交付：GL 后端实现（上半）：Initialize/Reset/Submit/LoadClut/BeginTransfer/UploadImage/Flush/TextureFlush/Sync

承接设备、VRAM、缓冲环、着色器子系统。本轮产出 `ps2xRuntime/src/lib/gs/gl/gs_gl_backend.cpp` 的上半部分完整源码（Present/读写 VRAM/Snapshot 留第 08 轮）。

## 必须覆盖（对照真实 16 纯虚签名，逐字一致）

1. **Initialize(vram, vramSize)**：保存 host VRAM 指针；创建/初始化 GL 设备、VRAM 簿记、缓冲环、着色器缓存；任一失败 → 粘性回退 `GSCpuBackend` 并把后续全部方法委托 `cpu_`；不崩、不留半初始化对象。
2. **Reset()**：清空合批缓冲、CLUT 槽、纹理缓存、粘性脏页；设备丢失状态处理；必要时委托 `cpu_->Reset()`。
3. **Submit(batch)**：准入判定（状态键完整性、PSM/混合/深度/纹理是否在放行集合内）；放行则累积进顶点环/常量环，按状态分组；不可放行整批委托 `cpu_->Submit(batch)`；不准因单图元触发 Flush/Sync/PushGpu 往返（对照第 E.6/E.2）。bbox 与 scissor 掩码剔除；软路径冲突拆批、硬件路径不拆批（第 E.3）。
4. **LoadClut(tex0, texclut)**：更新 CLUT 槽与失效序号；使相关纹理缓存失效；CLUT 变化不重解码索引纹理；簿记口径写清。
5. **BeginTransfer(command)**：解析 BitBltBuf/TrxPos/TrxReg/方向；登记源/目标区间；与 VRAM 脏页/纹理失效联动；不支持的传输委托 CPU。
6. **UploadImage(data, sizeBytes)**：按 BeginTransfer 登记的方向/区间上传；局部区间写入；避免整包冗余拷贝（第 E.6）。
7. **Flush()**：把待批顶点/常量一次提交，冲刷缓冲环；同步点选择（不得每图元 `glFinish`）；边界后脏页/脏行簿记。
8. **TextureFlush()**：纹理上传/CLUT 刷新的落地；不得当 no-op（第 E.9）；与 BeginTransfer/UploadImage 的顺序语义。
9. **Sync(reason)**：按 `GSSyncReason`（Finish / LocalToHost / Presentation / DebugReadback / Reset）选择等待/排空强度；等待走既有队列口径；不引入 EE 线程在 VIF1 DMA 等待处自旋忙等（第 E.11）；需要读回的点插 fence。
10. 回退委托规则：每个方法写清"何时直接转 `cpu_->...`"；设备丢失粘性标记后不再使用 GL 资源。

## 约束复述

- C++20；不发明新的纯虚接口；不修改既有接口签名；新后端默认 OFF；诊断开关默认关；不破坏 CPU 路径。
- 代码块内不要省略，不要写 `...`/`TODO`；每文件 `=== FILE: <相对路径> ===`；未验证项单列「未验证 / 风险」，不编造实测结果。
