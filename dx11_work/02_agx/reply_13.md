生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 编写用于 PS2 模拟的 HLSL 着色器源码
[Agent 状态] 创建 gs_uav_common.hlsl 并定义共享结构体与辅助函数
[思考] 编写针对你的 HLSL 文件的着色器说明文档
模型输出:
### 1. `ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl`

```hlsl
// File: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl
// SM5.0 M1 UAV 公共定义：无 fp64、无 fragment interlock、cbuffer 严格 16B 对齐

static const uint PSM_CT32  = 0u;
static const uint PSM_CT24  = 1u;
static const uint PSM_CT16  = 2u;
static const uint PSM_CT16S = 10u;
static const uint PSM_T8    = 19u;
static const uint PSM_T4    = 20u;
static const uint PSM_Z32   = 48u;
static const uint PSM_Z24   = 49u;
static const uint PSM_Z16   = 50u;
static const uint PSM_Z16S  = 58u;

cbuffer GsDrawCB : register(b0)
{
    uint4 g_fbInfo;      // x=fbp(blocks), y=fbw(64px), z=fbPsm, w=fbmsk
    uint4 g_zInfo;       // x=zbp(blocks), y=zPsm, z=ztst(0..3), w=zmask(0写1
WebChannel 会话已建立并关闭 (SID=qUuR8m...t5GA)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_ec61fd0eef49aed9 responseId=rc_8ecc6877c22a444a
生成遥测: 出 254 tok · 解码 142.1 t/s (峰值 164) · 端到端 3.9 t/s · 首字 31.3s · 总 64.3s
