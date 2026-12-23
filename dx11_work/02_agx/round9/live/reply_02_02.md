生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 编写C++20代码实现
模型输出:
### 结论与定位

对照 `ps2_vu1_core.cpp` 与现有 `dx11_work/03_impl/smoke/vu_headless_selfcheck.cpp`，定位到现有夹具中 **3 处实质缺陷**（导致部分红线用例实际未测到目标路径）：

1. **`LowerSpecial` 缺少 `| 0x3Cu` 置位**：`decodeLowerUsage` 在 `opHi == 0x40` 时先检查 `direct = lower & 0x3Fu`，仅当 `direct >= 0x3Cu` 才进入 `special` 分派；现有 `LowerSpecial` 漏了 `0x3Cu`，导致 `MFIR (0x3D)`、`XGKICK (0x6C)`、`ERSQRT/ERCPR/EEXP (0x79/0x7A/0x7E)` 均在第 0 周期触发 `reportReservedInstruction` 提前退出，从未真正执行。
2. **所有夹具均缺少 E-bit 停机对**：未置位 `upper` bit30（`0x40000000u`）时，`run()` 会在 `nextPc >= codeSize` 处回绕到 `0x0000` 并重复跑满 65536 周期，且 `programEnded == false` 不会触发 `flushPipelines()`，导致延迟管线状态与预期脱节。
3. **`V08_FtoiItof` 顺序颠倒**：向 `ITOF0` 直接喂入 IEEE-754 浮点位模式而非 `int32_t` 位模式，未形成有效往返。

此外澄清一项 ISA 口径：**PS2 VU1 与 `ps2_vu1_core.cpp` 中不存在写入 `VI` 的整数 `MAXI/MINI` 指令**；`MAX/MINI`（`op=0x2B/0x2F`）与 `MAXi/MINIi`（`op=0x1D/0x1F`）均为上位 VF 浮点比较选大/选小（后者与 `I` 标量寄存器比较）。本版夹具实测 `MAX/MINI/MAXi/MINIi` 四条指令并配合 `FTOI0/MTIR` 覆盖 `VF -> VI` 链路。

`compile_vu_headless.bat` **沿用现有 bat，无需改动**（本文件仅依赖现有 `%INC%` 下的 `runtime/ps2_vu1.h`、`runtime/gs/gs_frontend.h` 与 C++20 标准库，不引入新头路径或链接库）。

---

### ① 完整可编译文件

=== FILE: dx11_work/03_impl/smoke/vu_headless_selfcheck.cpp ===
```cpp
// VU1 真实微码位级快照自检夹具（headless，无窗口/无音频，不修改解释器/快路径代码）。
//
// 期望值来源口径：
//   1. 精确解释器 oracle 双跑：每条夹具在两份全新 VU1Interpreter 实例上同输入运行，
//      先断言 SnapshotHash 完全一致（零非确定性/未初始化状态漂移）。
//   2. 公开 VU1 指令语义 + ps2_vu1_core.cpp 解码/管线口径手算：对可严格推导的
//      VF/VI/ACC/Q/P/I/MAC/CLIP/STATUS/PC/TOP/ITOP 与守卫不变量做硬断言。
//   3. 严禁固化特定游戏微码；GS 仅默认构造（不 init()），XGKICK 仅投递 NLOOP=0/EOP=1 空包。
#include "runtime/ps2_vu1.h"
#include "runtime/gs/gs_frontend.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <vector>

namespace
{
int g_failures = 0;

void Check(bool cond, const char *fixtureTag, const char *name)
{
    std::printf("[vu-headless] %-24s %-42s %s\n", fixtureTag, name, cond ? "PASS" : "FAIL");
    if (!cond)
        ++g_failures;
}

// 严格沿用既有 SnapshotHash 打包字段与 FNV-1a 口径，不增删字段顺序，避免破坏历史基线哈希。
uint64_t SnapshotHash(const VU1State &s)
{
    std::vector<uint8_t> buf;
    buf.reserve(sizeof(s.vf) + sizeof(s.vi) + sizeof(s.acc) + 96u);
    auto Push = [&buf](const void *p, size_t n)
    {
        const auto *b = static_cast<const uint8_t *>(p);
        buf.insert(buf.end(), b, b + n);
    };
    Push(s.vf, sizeof(s.vf));
    Push(s.vi, sizeof(s.vi));
    Push(s.acc, sizeof(s.acc));
    Push(&s.q, sizeof(s.q));
    Push(&s.p, sizeof(s.p));
    Push(&s.i, sizeof(s.i));
    Push(&s.r, sizeof(s.r));
    Push(&s.pc, sizeof(s.pc));
    Push(&s.mac, sizeof(s.mac));
    Push(&s.clip, sizeof(s.clip));
    Push(&s.status, sizeof(s.status));
    Push(&s.cycles, sizeof(s.cycles));
    Push(&s.ebit, sizeof(s.ebit));
    Push(&s.haltAfterDelaySlot, sizeof(s.haltAfterDelaySlot));
    Push(&s.dBitEnabled, sizeof(s.dBitEnabled));
    Push(&s.tBitEnabled, sizeof(s.tBitEnabled));
    Push(&s.stoppedByD, sizeof(s.stoppedByD));
    Push(&s.stoppedByT, sizeof(s.stoppedByT));
    Push(&s.top, sizeof(s.top));
    Push(&s.itop, sizeof(s.itop));
    Push(&s.branchPending, sizeof(s.branchPending));
    Push(&s.branchTarget, sizeof(s.branchTarget));
    Push(&s.branchDelay, sizeof(s.branchDelay));

    uint64_t h = 14695981039346656037ull;
    for (uint8_t b : buf)
    {
        h ^= b;
        h *= 1099511628211ull;
    }
    return h;
}

constexpr uint32_t kCodeBytes = 16u * 1024u;
constexpr uint32_t kDataBytes = 16u * 1024u;
constexpr uint32_t kMaxPairs = kCodeBytes / 8u; // 2048 条 64-bit 指令对

// 上位控制位（对照 decodeInstructionPair）。
constexpr uint32_t kUpperIBit = 0x80000000u; // bit31: lower 字作为 IEEE-754 立即数加载到 I
constexpr uint32_t kUpperEBit = 0x40000000u; // bit30: 执行完下一条延迟槽后停机并 flushPipelines

// dest 通道掩码（X=bit3, Y=bit2, Z=bit1, W=bit0，对照 applyDest / laneForComponent）。
constexpr uint8_t kDestX = 0x8u;
constexpr uint8_t kDestY = 0x4u;
constexpr uint8_t kDestZ = 0x2u;
constexpr uint8_t kDestW = 0x1u;
constexpr uint8_t kDestXY = 0xCu;
constexpr uint8_t kDestXYZ = 0xEu;
constexpr uint8_t kDestXYZW = 0xFu;

// 上位常规操作码（bits 5:0 <= 0x2F，对照 decodeUpperUsage / calculateFmacExactResult）。
constexpr uint8_t kOpMulq = 0x1Cu;  // vd = vs * Q
constexpr uint8_t kOpMaxi = 0x1Du;  // vd = max(vs, I)
constexpr uint8_t kOpMuli = 0x1Eu;  // vd = vs * I
constexpr uint8_t kOpMinii = 0x1Fu; // vd = min(vs, I)
constexpr uint8_t kOpAddq = 0x20u;  // vd = vs + Q
constexpr uint8_t kOpAddi = 0x22u;  // vd = vs + I
constexpr uint8_t kOpAdd = 0x28u;   // vd = vs + vt
constexpr uint8_t kOpMadd = 0x29u;  // vd = ACC + vs * vt
constexpr uint8_t kOpMul = 0x2Au;   // vd = vs * vt
constexpr uint8_t kOpMax = 0x2Bu;   // vd = max(vs, vt)
constexpr uint8_t kOpMini = 0x2Fu;  // vd = min(vs, vt)
constexpr uint8_t kOpUpperReserved = 0x30u; // 0x30..0x3B 在 decodeUpperUsage 中标记 reserved

// 上位 special 选择子（op >= 0x3C；special = (instr&3) | ((instr>>4)&0x7C)）。
constexpr uint8_t kSpItof0 = 0x10u; // ft = (float)int32(fs)
constexpr uint8_t kSpFtoi0 = 0x14u; // ft = int32(fs) 截断位模式
constexpr uint8_t kSpClip = 0x1Fu;  // CLIPw.xyz fs, ft.w
constexpr uint8_t kSpMadda = 0x29u; // ACC = ACC + fs * ft（1 周期 ACC 转发）
constexpr uint8_t kSpMula = 0x2Au;  // ACC = fs * ft
constexpr uint8_t kSpUpperNop = 0x2Fu;

// 下位 opHi（bits 31:25，对照 decodeLowerUsage）。
constexpr uint8_t kLoIaddiu = 0x08u; // viT = viS + imm15（delaysNextBranchRead=true）
constexpr uint8_t kLoFcset = 0x11u;  // CLIP = imm24
constexpr uint8_t kLoFcget = 0x1Cu;  // viT = CLIP[15:0]
constexpr uint8_t kLoB = 0x20u;      // 无条件相对分支
constexpr uint8_t kLoIbeq = 0x28u;   // viS == viT 分支
constexpr uint8_t kLoIbne = 0x29u;   // viS != viT 分支
constexpr uint8_t kLoLowerReservedOpHi = 0x7Fu; // decodeLowerUsage default -> reserved

// 下位 special 选择子（opHi == 0x40 且 direct >= 0x3C，与上位 special 同位布局）。
constexpr uint8_t kLoSpDiv = 0x38u;    // Q = fs.fsf / ft.ftf（latency=7）
constexpr uint8_t kLoSpSqrt = 0x39u;   // Q = sqrt(ft.ftf)（latency=7）
constexpr uint8_t kLoSpWaitq = 0x3Bu;  // 等待 FDIV 管线
constexpr uint8_t kLoSpMtir = 0x3Cu;   // viT = bits16(fs.fsf)
constexpr uint8_t kLoSpMfir = 0x3Du;   // ft.dest = sign_extend_i16(viS)
constexpr uint8_t kLoSpMfp = 0x64u;    // ft.dest = P（latency=4）
constexpr uint8_t kLoSpXtop = 0x68u;   // viT = TOP
constexpr uint8_t kLoSpXitop = 0x69u;  // viT = ITOP
constexpr uint8_t kLoSpXgkick = 0x6Cu; // 启动 PATH1 XGKICK（源地址 viS*16 % dataSize）
constexpr uint8_t kLoSpEsqrt = 0x78u;  // P = sqrt(fs.fsf)（latency=12）
constexpr uint8_t kLoSpErsqrt = 0x79u; // P = 1/sqrt(fs.fsf)（latency=18）
constexpr uint8_t kLoSpErcpr = 0x7Au;  // P = 1/fs.fsf（latency=12）
constexpr uint8_t kLoSpWaitp = 0x7Bu;  // 等待 EFU 管线

constexpr uint32_t kLowerNop = 0x8000033Cu; // decodeLowerUsage 显式免解码 NOP

uint32_t FloatToBits(float v)
{
    uint32_t bits = 0u;
    std::memcpy(&bits, &v, sizeof(bits));
    return bits;
}

float BitsToFloat(uint32_t bits)
{
    float v = 0.0f;
    std::memcpy(&v, &bits, sizeof(v));
    return v;
}

// 拼装上位常规指令：ctrl(31:27) | dest(24:21) | ft(20:16) | fs(15:11) | fd(10:6) | op(5:0)。
uint32_t UpperWord(uint8_t dest, uint8_t ft, uint8_t fs, uint8_t fd, uint8_t op, uint32_t ctrl = 0u)
{
    return ctrl |
           (static_cast<uint32_t>(dest & 0xFu) << 21) |
           (static_cast<uint32_t>(ft & 0x1Fu) << 16) |
           (static_cast<uint32_t>(fs & 0x1Fu) << 11) |
           (static_cast<uint32_t>(fd & 0x1Fu) << 6) |
           static_cast<uint32_t>(op & 0x3Fu);
}

// 拼装上位 special 指令：bits 5:2 必须置 0x3C 才能命中 op >= 0x3C 分支。
uint32_t UpperSpecial(uint8_t dest, uint8_t ft, uint8_t fs, uint8_t special, uint32_t ctrl = 0u)
{
    return ctrl |
           (static_cast<uint32_t>(dest & 0xFu) << 21) |
           (static_cast<uint32_t>(ft & 0x1Fu) << 16) |
           (static_cast<uint32_t>(fs & 0x1Fu) << 11) |
           (static_cast<uint32_t>((special >> 2) & 0x1Fu) << 6) |
           0x3Cu |
           static_cast<uint32_t>(special & 3u);
}

uint32_t UpperNop(uint32_t ctrl = 0u)
{
    return UpperSpecial(0u, 0u, 0u, kSpUpperNop, ctrl);
}

// 拼装下位 special 指令（opHi=0x40，强制置 0x3Cu 以命中 direct >= 0x3C 分支）。
// 对 DIV/SQRT/RSQRT/EFU：destOrFields = (ftf << 2) | fsf，分别落入 bits 24:23 与 bits 22:21。
uint32_t LowerSpecial(uint8_t destOrFields, uint8_t ft, uint8_t fs, uint8_t special)
{
    return (0x40u << 25) |
           (static_cast<uint32_t>(destOrFields & 0xFu) << 21) |
           (static_cast<uint32_t>(ft & 0x1Fu) << 16) |
           (static_cast<uint32_t>(fs & 0x1Fu) << 11) |
           (static_cast<uint32_t>((special >> 2) & 0x1Fu) << 6) |
           0x3Cu |
           static_cast<uint32_t>(special & 3u);
}

// 拼装下位分支指令：opHi(31:25) | it(20:16) | is(15:11) | signed imm11(10:0)。
uint32_t LowerBranch(uint8_t opHi, uint8_t it, uint8_t is, int16_t imm11)
{
    return (static_cast<uint32_t>(opHi & 0x7Fu) << 25) |
           (static_cast<uint32_t>(it & 0xFu) << 16) |
           (static_cast<uint32_t>(is & 0xFu) << 11) |
           (static_cast<uint32_t>(imm11) & 0x7FFu);
}

// 拼装 IADDIU / ISUBIU：imm15 高 4 位在 bits 24:21，低 11 位在 bits 10:0。
uint32_t LowerIaddiu(uint8_t it, uint8_t is, uint16_t imm15)
{
    return (static_cast<uint32_t>(kLoIaddiu) << 25) |
           (static_cast<uint32_t>((imm15 >> 11) & 0xFu) << 21) |
           (static_cast<uint32_t>(it & 0xFu) << 16) |
           (static_cast<uint32_t>(is & 0xFu) << 11) |
           static_cast<uint32_t>(imm15 & 0x7FFu);
}

// 拼装 FCSET（24-bit 立即数落入 bits 23:0）。
uint32_t LowerFcset(uint32_t imm24)
{
    return (static_cast<uint32_t>(kLoFcset) << 25) | (imm24 & 0x00FFFFFFu);
}

// 拼装 FCGET（读取 CLIP 低 16 位到 viT）。
uint32_t LowerFcget(uint8_t it)
{
    return (static_cast<uint32_t>(kLoFcget) << 25) | (static_cast<uint32_t>(it & 0xFu) << 16);
}

bool LanesExact(const float a[4], const float b[4])
{
    for (int c = 0; c < 4; ++c)
    {
        if (FloatToBits(a[c]) != FloatToBits(b[c]))
            return false;
    }
    return true;
}

bool LanesEqualVal(const float a[4], const float b[4])
{
    for (int c = 0; c < 4; ++c)
    {
        if (a[c] != b[c])
            return false;
    }
    return true;
}

struct PairWrite
{
    uint32_t index = 0u;
    uint32_t upper = UpperNop();
    uint32_t lower = kLowerNop;
};

struct Fixture
{
    const char *tag = "";
    std::vector<PairWrite> pairs;
    std::function<void(VU1State &)> seedState;
    std::function<void(std::array<uint8_t, kDataBytes> &)> seedData;
    uint32_t startPC = 0u;
    uint32_t top = 0u;
    uint32_t itop = 0u;
    uint32_t maxCycles = 65536u;

    // 顺序追加一对指令（从 nextIndex 起）。
    void Add(uint32_t upper, uint32_t lower = kLowerNop)
    {
        const uint32_t idx = pairs.empty() ? 0u : (pairs.back().index + 1u);
        pairs.push_back({idx, upper, lower});
    }

    // 在指定 pair 索引处写入指令（用于验证 PC 负偏移回绕到 0x3FF8 等边界）。
    void SetAt(uint32_t index, uint32_t upper, uint32_t lower = kLowerNop)
    {
        pairs.push_back({index, upper, lower});
    }

    // 追加标准 E-bit 停机序列：E-bit NOP + 1 条延迟槽 NOP，确保程序经由 flushPipelines 干净结束。
    void AddHalt()
    {
        Add(UpperNop(kUpperEBit), kLowerNop);
        Add(UpperNop(), kLowerNop);
    }
};

VU1State RunFixture(GS &gs, const Fixture &fx)
{
    std::array<uint8_t, kCodeBytes> code{};
    std::array<uint8_t, kDataBytes> data{};
    // 未显式填充的微码槽预置合法 NOP 对，避免越界误踩全零语义。
    const uint32_t defLower = kLowerNop;
    const uint32_t defUpper = UpperNop();
    for (uint32_t i = 0u; i < kMaxPairs; ++i)
    {
        std::memcpy(code.data() + i * 8u, &defLower, 4u);
        std::memcpy(code.data() + i * 8u + 4u, &defUpper, 4u);
    }
    for (const PairWrite &pw : fx.pairs)
    {
        if (pw.index < kMaxPairs)
        {
            std::memcpy(code.data() + pw.index * 8u, &pw.lower, 4u);
            std::memcpy(code.data() + pw.index * 8u + 4u, &pw.upper, 4u);
        }
    }
    if (fx.seedData)
        fx.seedData(data);

    VU1Interpreter vu(VU1Interpreter::Unit::VU1);
    vu.reset();
    if (fx.seedState)
        fx.seedState(vu.state());
    vu.execute(code.data(), static_cast<uint32_t>(code.size()),
               data.data(), static_cast<uint32_t>(data.size()),
               gs, nullptr, fx.startPC, fx.top, fx.itop, fx.maxCycles);
    return vu.state();
}

// 保留原有全零微码基线（验证零缓冲确定性 / 周期有界 / PC 有界 / Q=1.0 复位）。
VU1State RunZeroProgram(GS &gs)
{
    std::array<uint8_t, kCodeBytes> code{};
    std::array<uint8_t, kDataBytes> data{};
    VU1Interpreter vu(VU1Interpreter::Unit::VU1);
    vu.execute(code.data(), static_cast<uint32_t>(code.size()),
               data.data(), static_cast<uint32_t>(data.size()),
               gs, nullptr, 0u, 0u, 0u, 65536u);
    return vu.state();
}

// 通用守卫不变量：oracle 双跑哈希一致 + 周期有界 + PC 不越界 + VF0/VI0 常量不变量。
uint64_t CheckCommon(const Fixture &fx, const VU1State &s1, const VU1State &s2)
{
    const uint64_t h1 = SnapshotHash(s1);
    const uint64_t h2 = SnapshotHash(s2);
    Check(h1 == h2, fx.tag, "oracle dual-run SnapshotHash match");
    Check(s1.cycles <= fx.maxCycles, fx.tag, "cycles bounded");
    Check(s1.pc < kCodeBytes && (s1.pc & 7u) == 0u, fx.tag, "pc aligned & inside code");
    const float vf0[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    Check(LanesExact(s1.vf[0], vf0), fx.tag, "VF0=(0,0,0,1) constant preserved");
    Check(s1.vi[0] == 0, fx.tag, "VI0=0 constant preserved");
    return h1;
}

} // namespace

int main()
{
    std::printf("[vu-headless] main entered (headless, no window/audio)\n");
    GS gs;

    // ============ Baseline: 全零微码（保留原有 4 条基线断言）============
    {
        const VU1State a = RunZeroProgram(gs);
        const VU1State b = RunZeroProgram(gs);
        const uint64_t ha = SnapshotHash(a);
        const uint64_t hb = SnapshotHash(b);
        Check(ha == hb, "V00_ZeroBaseline", "zero-program deterministic hash");
        Check(a.cycles <= 65536u, "V00_ZeroBaseline", "zero cycles bounded");
        Check(a.pc < kCodeBytes, "V00_ZeroBaseline", "zero pc inside code");
        Check(a.q == 1.0f, "V00_ZeroBaseline", "VU Q reset to 1.0");
        std::printf("[vu-headless] V00_ZeroBaseline hash=0x%016llx cycles=%llu pc=0x%04x\n",
                    static_cast<unsigned long long>(ha),
                    static_cast<unsigned long long>(a.cycles), a.pc);
    }

    // ============ V01: FMAC 基本与累加（ADD / MUL / MULA / MADDA / MADD）============
    // 语义：验证 4-lane 精确算术与 ACC 1 周期前推（kAccForwardLatency=1）。
    // 期望值来源：手算精确二进制浮点 + oracle 双跑一致。
    {
        Fixture fx;
        fx.tag = "V01_FMAC_AccChain";
        fx.Add(UpperWord(kDestXYZW, 2u, 1u, 3u, kOpAdd));   // vf3 = vf1 + vf2
        fx.Add(UpperWord(kDestXYZW, 2u, 1u, 4u, kOpMul));   // vf4 = vf1 * vf2
        fx.Add(UpperSpecial(kDestXYZW, 2u, 1u, kSpMula));   // ACC = vf1 * vf2
        fx.Add(UpperSpecial(kDestXYZW, 5u, 1u, kSpMadda));  // ACC = ACC + vf1 * vf5（紧邻 1 周期转发）
        fx.Add(UpperWord(kDestXYZW, 5u, 2u, 6u, kOpMadd));  // vf6 = ACC + vf2 * vf5
        fx.AddHalt();
        fx.seedState = [](VU1State &s)
        {
            const float v1[4] = {1.0f, 2.0f, 3.0f, 4.0f};
            const float v2[4] = {5.0f, 6.0f, 7.0f, 8.0f};
            const float v5[4] = {0.5f, 1.5f, 2.5f, 3.5f};
            std::memcpy(s.vf[1], v1, sizeof(v1));
            std::memcpy(s.vf[2], v2, sizeof(v2));
            std::memcpy(s.vf[5], v5, sizeof(v5));
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        const uint64_t h = CheckCommon(fx, s1, s2);

        const float expVf3[4] = {6.0f, 8.0f, 10.0f, 12.0f};
        const float expVf4[4] = {5.0f, 12.0f, 21.0f, 32.0f};
        const float expAcc[4] = {5.5f, 15.0f, 28.5f, 46.0f};
        const float expVf6[4] = {8.0f, 24.0f, 46.0f, 74.0f};
        Check(LanesExact(s1.vf[3], expVf3), fx.tag, "ADD vf3=(6,8,10,12)");
        Check(LanesExact(s1.vf[4], expVf4), fx.tag, "MUL vf4=(5,12,21,32)");
        Check(LanesExact(s1.acc, expAcc), fx.tag, "MULA->MADDA ACC=(5.5,15,28.5,46)");
        Check(LanesExact(s1.vf[6], expVf6), fx.tag, "MADD vf6=(8,24,46,74)");
        Check(s1.mac == 0u && (s1.status & 0x3CFu) == 0u, fx.tag, "clean positive FMAC mac/status=0");
        std::printf("[vu-headless] %s cycles=%llu pc=0x%04x hash=0x%016llx\n",
                    fx.tag, static_cast<unsigned long long>(s1.cycles), s1.pc,
                    static_cast<unsigned long long>(h));
    }

    // ============ V02: FMAC sticky / 下溢 / 溢出 / Inf / NaN 边界 ============
    // 语义：normalizeOperand 将 Inf/NaN 钳位为 ±FLT_MAX；溢出置 O(0x8) 并钳位 ±FLT_MAX；
    //       下溢置 U|Z(0x5) 并归零；后续干净 ADD 清除当前 mac/status[3:0] 但保留 sticky status[9:6]。
    // 期望值来源：对照 ps2_vu1_core.cpp normalizeOperand/normalizeFmacExactResult/commitReadyPipelines 手算 + oracle 双跑。
    {
        Fixture fx;
        fx.tag = "V02_FMAC_StickyEdge";
        fx.Add(UpperWord(kDestXYZW, 2u, 1u, 3u, kOpMul)); // 触发 X/Z/W 溢出(W 负)、Y 下溢归零
        fx.Add(UpperWord(kDestXYZW, 6u, 5u, 4u, kOpAdd)); // 干净加法，验证 sticky 持久保持
        fx.AddHalt();
        fx.seedState = [](VU1State &s)
        {
            s.vf[1][0] = std::numeric_limits<float>::max();      // +FLT_MAX
            s.vf[1][1] = std::ldexp(1.0f, -120);                 // 小规格化数
            s.vf[1][2] = std::numeric_limits<float>::infinity(); // +Inf -> 钳位 +FLT_MAX
            s.vf[1][3] = BitsToFloat(0xFFC00000u);               // -qNaN -> 钳位 -FLT_MAX
            s.vf[2][0] = 2.0f;
            s.vf[2][1] = std::ldexp(1.0f, -20);                  // 乘积 2^-140 < FLT_MIN -> 下溢
            s.vf[2][2] = 2.0f;
            s.vf[2][3] = 2.0f;
            for (int c = 0; c < 4; ++c)
            {
                s.vf[5][c] = 1.0f;
                s.vf[6][c] = 1.0f;
            }
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        const uint64_t h = CheckCommon(fx, s1, s2);

        const float fmax = std::numeric_limits<float>::max();
        const float expVf3[4] = {fmax, 0.0f, fmax, -fmax};
        const float expVf4[4] = {2.0f, 2.0f, 2.0f, 2.0f};
        Check(LanesExact(s1.vf[3], expVf3), fx.tag, "overflow/underflow/Inf/NaN clamped lanes");
        Check(LanesExact(s1.vf[4], expVf4), fx.tag, "subsequent clean ADD vf4=(2,2,2,2)");
        Check(s1.mac == 0u, fx.tag, "clean ADD clears current mac");
        Check((s1.status & 0xFu) == 0u, fx.tag, "clean ADD clears current status[3:0]");
        Check((s1.status & 0x3C0u) == 0x3C0u, fx.tag, "sticky ZS|SS|US|OS (0x3C0) preserved");
        std::printf("[vu-headless] %s mac=0x%04x status=0x%04x hash=0x%016llx\n",
                    fx.tag, s1.mac, s1.status, static_cast<unsigned long long>(h));
    }

    // ============ V03: CLIP 24-bit 移位历史 + FCSET + dest 掩码未写通道保持 ============
    // 语义：FCSET 写入 24-bit 工作 CLIP；每次 CLIP 左移 6 位并压入新 6-bit 判定；
    //       ADD.xy 只写 X/Y，未写 Z/W 必须保留原值。
    // 期望值来源：对照 queueFcset/queueClip/applyDest 手算 + oracle 双跑。
    {
        Fixture fx;
        fx.tag = "V03_CLIP_FcsetMask";
        fx.Add(UpperWord(kDestXY, 2u, 1u, 3u, kOpAdd), LowerFcset(0x000015u)); // FCSET=0x15 + 部分掩码 ADD.xy
        fx.Add(UpperSpecial(kDestXYZ, 5u, 4u, kSpClip));                       // CLIP #1: 超界 -> 非零 6-bit
        fx.Add(UpperSpecial(kDestXYZ, 5u, 6u, kSpClip));                       // CLIP #2: 全零在界内 -> 0
        // 留 4 个 NOP 等待 FMAC/CLIP 4 周期管线落盘后由 FCGET 读出低 16 位。
        fx.Add(UpperNop());
        fx.Add(UpperNop());
        fx.Add(UpperNop());
        fx.Add(UpperNop());
        fx.Add(UpperNop(), LowerFcget(2u)); // vi2 = clip[15:0]
        fx.AddHalt();
        fx.seedState = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c)
            {
                s.vf[1][c] = 1.0f;
                s.vf[2][c] = 2.0f;
            }
            s.vf[3][2] = 9.0f;
            s.vf[3][3] = -7.0f;
            s.vf[4][0] = 10.0f;
            s.vf[4][1] = 10.0f;
            s.vf[4][2] = 10.0f; // 相对 w=5 全部超正界
            s.vf[5][3] = 5.0f;
            s.vf[6][0] = 0.0f;
            s.vf[6][1] = 0.0f;
            s.vf[6][2] = 0.0f; // 界内，6-bit 判定为 0
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        const uint64_t h = CheckCommon(fx, s1, s2);

        const float expVf3[4] = {3.0f, 3.0f, 9.0f, -7.0f};
        Check(LanesExact(s1.vf[3], expVf3), fx.tag, "ADD.xy writes X/Y and preserves Z/W");
        Check((s1.clip & ~0xFFFFFFu) == 0u, fx.tag, "clip stays within 24-bit width");
        Check((s1.clip >> 12) == 0x15u, fx.tag, "FCSET 0x15 shifted left by 12 bits");
        Check(((s1.clip >> 6) & 0x3Fu) != 0u, fx.tag, "CLIP #1 out-of-bounds bits set");
        Check((s1.clip & 0x3Fu) == 0u, fx.tag, "CLIP #2 in-bounds bits cleared");
        Check(static_cast<uint16_t>(s1.vi[2]) == static_cast<uint16_t>(s1.clip & 0xFFFFu),
              fx.tag, "FCGET vi2 matches clip[15:0]");
        std::printf("[vu-headless] %s clip=0x%06x vi2=0x%04x hash=0x%016llx\n",
                    fx.tag, s1.clip, static_cast<uint16_t>(s1.vi[2]),
                    static_cast<unsigned long long>(h));
    }

    // ============ V04: FTOI0 / ITOF0 往返 + MFIR / MTIR（VF <-> VI）============
    // 语义：FTOI0 按向零截断写入 int32 位模式；ITOF0 从 int32 位模式还原 float；
    //       MFIR 将 VI 符号扩展写进 VF 原始位，MTIR 取 VF.x 低 16 位写回 VI。
    // 期望值来源：手算精确结果 + oracle 双跑。
    {
        Fixture fx;
        fx.tag = "V04_FtoiItof_ViVf";
        fx.Add(UpperSpecial(kDestXYZW, 2u, 1u, kSpFtoi0), LowerSpecial(kDestX, 5u, 1u, kLoSpMfir));
        fx.Add(UpperSpecial(kDestXYZW, 3u, 2u, kSpItof0));
        fx.Add(UpperSpecial(kDestX, 6u, 5u, kSpItof0), LowerSpecial(0u, 2u, 2u, kLoSpMtir));
        fx.AddHalt();
        fx.seedState = [](VU1State &s)
        {
            s.vf[1][0] = 10.75f;
            s.vf[1][1] = -3.5f;
            s.vf[1][2] = 0.0f;
            s.vf[1][3] = 128.25f;
            s.vi[1] = -42;
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        const uint64_t h = CheckCommon(fx, s1, s2);

        const int32_t expRaw[4] = {10, -3, 0, 128};
        int32_t gotRaw[4]{};
        std::memcpy(gotRaw, s1.vf[2], sizeof(gotRaw));
        const float expVf3[4] = {10.0f, -3.0f, 0.0f, 128.0f};
        Check(std::memcmp(gotRaw, expRaw, sizeof(expRaw)) == 0, fx.tag, "FTOI0 truncates to (10,-3,0,128)");
        Check(LanesExact(s1.vf[3], expVf3), fx.tag, "ITOF0 reconstructs (10,-3,0,128)");
        Check(s1.vf[6][0] == -42.0f, fx.tag, "MFIR(-42)->ITOF0 yields -42.0f");
        Check(s1.vi[2] == 10, fx.tag, "MTIR reads truncated vf2.x -> vi2=10");
        std::printf("[vu-headless] %s vi2=%d vf6.x=%g hash=0x%016llx\n",
                    fx.tag, s1.vi[2], s1.vf[6][0], static_cast<unsigned long long>(h));
    }

    // ============ V05: MAX / MINI / MAXi / MINIi 比较选大选小 ============
    // 语义：VU1 的 MAX/MINI/MAXi/MINIi 为上位 VF 浮点 lane 比较（i 表示标量 I 寄存器，非 VI）。
    // 期望值来源：手算逐 lane 极值 + oracle 双跑。
    {
        Fixture fx;
        fx.tag = "V05_MaxMini_I";
        fx.Add(UpperWord(kDestXYZW, 2u, 1u, 3u, kOpMax));                  // vf3 = max(vf1, vf2)
        fx.Add(UpperWord(kDestXYZW, 2u, 1u, 4u, kOpMini));                 // vf4 = min(vf1, vf2)
        fx.Add(UpperNop(kUpperIBit), FloatToBits(2.5f));                   // I = 2.5f
        fx.Add(UpperWord(kDestXYZW, 0u, 1u, 5u, kOpMaxi));                 // vf5 = max(vf1, I)
        fx.Add(UpperWord(kDestXYZW, 0u, 1u, 6u, kOpMinii));                // vf6 = min(vf1, I)
        fx.AddHalt();
        fx.seedState = [](VU1State &s)
        {
            const float v1[4] = {1.0f, -5.0f, 10.0f, 0.0f};
            const float v2[4] = {4.0f, -2.0f, 3.0f, -0.5f};
            std::memcpy(s.vf[1], v1, sizeof(v1));
            std::memcpy(s.vf[2], v2, sizeof(v2));
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        const uint64_t h = CheckCommon(fx, s1, s2);

        const float expMax[4] = {4.0f, -2.0f, 10.0f, 0.0f};
        const float expMin[4] = {1.0f, -5.0f, 3.0f, -0.5f};
        const float expMaxi[4] = {2.5f, 2.5f, 10.0f, 2.5f};
        const float expMinii[4] = {1.0f, -5.0f, 2.5f, 0.0f};
        Check(s1.i == 2.5f, fx.tag, "I-bit loads I=2.5f");
        Check(LanesExact(s1.vf[3], expMax), fx.tag, "MAX vf3=(4,-2,10,0)");
        Check(LanesExact(s1.vf[4], expMin), fx.tag, "MINI vf4=(1,-5,3,-0.5)");
        Check(LanesExact(s1.vf[5], expMaxi), fx.tag, "MAXi vf5=(2.5,2.5,10,2.5)");
        Check(LanesExact(s1.vf[6], expMinii), fx.tag, "MINIi vf6=(1,-5,2.5,0)");
        std::printf("[vu-headless] %s i=%g hash=0x%016llx\n",
                    fx.tag, s1.i, static_cast<unsigned long long>(h));
    }

    // ============ V06: 分支延迟槽提交 + 跳过槽不执行 + E-bit 延迟槽停机状态 ============
    // 语义：Pair 0 B +2 跳到 Pair 3；Pair 1 延迟槽必须提交；Pair 2 被跳过；
    //       Pair 3 置 E-bit，Pair 4 执行后停机且清理 branchPending/ebit/haltAfterDelaySlot。
    // 期望值来源：手算控制流与停机状态 + oracle 双跑。
    {
        Fixture fx;
        fx.tag = "V06_BranchDelaySlot";
        fx.SetAt(0u, UpperNop(), LowerBranch(kLoB, 0u, 0u, 2));                // pc=0x00 -> 目标 0x18 (Pair 3)
        fx.SetAt(1u, UpperWord(kDestXYZW, 2u, 1u, 4u, kOpAdd), kLowerNop);     // 延迟槽：vf4=(3,3,3,3)
        fx.SetAt(2u, UpperWord(kDestXYZW, 2u, 1u, 5u, kOpAdd), kLowerNop);     // 被跳过：vf5 保持 0
        fx.SetAt(3u, UpperWord(kDestXYZW, 2u, 1u, 6u, kOpMul, kUpperEBit), kLowerNop); // 目标+E-bit：vf6=(2,2,2,2)
        fx.SetAt(4u, UpperWord(kDestXYZW, 1u, 1u, 7u, kOpAdd), kLowerNop);     // E-bit 延迟槽：vf7=(2,2,2,2)
        fx.seedState = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c)
            {
                s.vf[1][c] = 1.0f;
                s.vf[2][c] = 2.0f;
            }
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        const uint64_t h = CheckCommon(fx, s1, s2);

        const float exp3[4] = {3.0f, 3.0f, 3.0f, 3.0f};
        const float exp0[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        const float exp2[4] = {2.0f, 2.0f, 2.0f, 2.0f};
        Check(LanesExact(s1.vf[4], exp3), fx.tag, "branch delay-slot ADD vf4 committed");
        Check(LanesExact(s1.vf[5], exp0), fx.tag, "skipped pair vf5 untouched");
        Check(LanesExact(s1.vf[6], exp2), fx.tag, "branch target MUL vf6 committed");
        Check(LanesExact(s1.vf[7], exp2), fx.tag, "E-bit delay-slot ADD vf7 committed");
        Check(!s1.branchPending && s1.branchDelay == 0u && !s1.ebit && !s1.haltAfterDelaySlot,
              fx.tag, "branch & halt flags cleared after stop");
        Check(s1.pc == 0x28u, fx.tag, "pc advances to 0x28 after E-bit delay slot");
        std::printf("[vu-headless] %s pc=0x%04x cycles=%llu hash=0x%016llx\n",
                    fx.tag, s1.pc, static_cast<unsigned long long>(s1.cycles),
                    static_cast<unsigned long long>(h));
    }

    // ============ V07: 上下校写同一 VF 碰撞 suppress ============
    // 语义：同周期上位 MUL 写 vf3、下位 MFIR 写 vf3；decodeInstructionPair 设置 suppressedLowerVf=3，
    //       run() 保留上位写结果并抑制下位写。下一周期用无碰撞 MFIR 写 vf4 证明下位 MFIR 本身生效。
    // 期望值来源：ps2_vu1_core.cpp upperVfShadowReg/suppressedLowerVf + vu1_guards 守卫不变量 + oracle 双跑。
    {
        Fixture fx;
        fx.tag = "V07_UpperLowerSuppress";
        fx.Add(UpperWord(kDestXYZW, 2u, 1u, 3u, kOpMul), LowerSpecial(kDestXYZW, 3u, 1u, kLoSpMfir));
        fx.Add(UpperNop(), LowerSpecial(kDestXYZW, 4u, 1u, kLoSpMfir)); // 对照组：无碰撞 MFIR 写 vf4
        fx.AddHalt();
        fx.seedState = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c)
            {
                s.vf[1][c] = 2.0f;
                s.vf[2][c] = 3.0f;
            }
            s.vi[1] = 999;
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        const uint64_t h = CheckCommon(fx, s1, s2);

        const float expVf3[4] = {6.0f, 6.0f, 6.0f, 6.0f};
        Check(LanesExact(s1.vf[3], expVf3), fx.tag, "upper MUL wins; lower MFIR suppressed");
        Check(FloatToBits(s1.vf[4][0]) == 999u, fx.tag, "non-colliding MFIR writes vf4=999");
        std::printf("[vu-headless] %s vf3.x=%g vf4.x_bits=%u hash=0x%016llx\n",
                    fx.tag, s1.vf[3][0], FloatToBits(s1.vf[4][0]),
                    static_cast<unsigned long long>(h));
    }

    // ============ V08: VI 分支延迟槽旧值备份（delaysNextBranchRead）+ PC 回绕 ============
    // 语义：Pair 1 IADDIU vi1,vi0,5 写入 vi1=5 并备份旧值 0；紧邻 Pair 2 IBEQ vi1,vi0,+2
    //       经 readBranchVi(1) 读到旧值 0 从而跳转至 Pair 5（跳过 Pair 4）；
    //       Pair 5 IBNE vi1,vi0,-7 负偏移按 microAddressMask(0x3FFF) 回绕到 Pair 2047 (0x3FF8)，
    //       执行 E-bit MUL 后 nextPc 回绕到 0x0000 走完 E-bit 延迟槽停机。
    // 期望值来源：ps2_vu1_core.cpp recordViWriteForBranch/readBranchVi/microAddressMask + oracle 双跑。
    {
        Fixture fx;
        fx.tag = "V08_ViBranchBackupWrap";
        fx.startPC = 0x08u;                                                             // 从 Pair 1 起跑；Pair 0 留作回绕后 E-bit 延迟槽
        fx.SetAt(0u, UpperNop(), kLowerNop);                                            // pc=0x00: 回绕后 E-bit 延迟槽
        fx.SetAt(1u, UpperNop(), LowerIaddiu(1u, 0u, 5u));                              // pc=0x08: vi1: 0 -> 5（备份 0）
        fx.SetAt(2u, UpperNop(), LowerBranch(kLoIbeq, 0u, 1u, 2));                      // pc=0x10: 读备份 0==0 命中 -> 0x28 (Pair 5)
        fx.SetAt(3u, UpperWord(kDestXYZW, 2u, 1u, 3u, kOpAdd), kLowerNop);              // pc=0x18: 延迟槽 vf3=(3,3,3,3)
        fx.SetAt(4u, UpperWord(kDestXYZW, 2u, 1u, 4u, kOpAdd), kLowerNop);              // pc=0x20: 被跳过 vf4=(0,0,0,0)
        fx.SetAt(5u, UpperNop(), LowerBranch(kLoIbne, 0u, 1u, -7));                     // pc=0x28: vi1=5!=0 -> (0x30-0x38)&0x3FFF = 0x3FF8
        fx.SetAt(6u, UpperNop(), kLowerNop);                                            // pc=0x30: IBNE 延迟槽
        fx.SetAt(2047u, UpperWord(kDestXYZW, 2u, 1u, 5u, kOpMul, kUpperEBit), kLowerNop); // pc=0x3FF8: 目标+E-bit，nextPc 回绕至 0x00
        fx.seedState = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c)
            {
                s.vf[1][c] = 1.0f;
                s.vf[2][c] = 2.0f;
            }
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        const uint64_t h = CheckCommon(fx, s1, s2);

        const float exp3[4] = {3.0f, 3.0f, 3.0f, 3.0f};
        const float exp0[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        const float exp2[4] = {2.0f, 2.0f, 2.0f, 2.0f};
        Check(s1.vi[1] == 5, fx.tag, "IADDIU committed vi1=5");
        Check(LanesExact(s1.vf[3], exp3), fx.tag, "IBEQ delay-slot vf3=(3,3,3,3)");
        Check(LanesExact(s1.vf[4], exp0), fx.tag, "IBEQ used backup vi1=0 and skipped Pair 4");
        Check(LanesExact(s1.vf[5], exp2), fx.tag, "IBNE wrapped to 0x3FF8 and ran vf5=(2,2,2,2)");
        Check(s1.pc == 0x08u, fx.tag, "E-bit wrapped 0x3FF8->0x0000->0x0008");
        std::printf("[vu-headless] %s vi1=%d pc=0x%04x cycles=%llu hash=0x%016llx\n",
                    fx.tag, s1.vi[1], s1.pc, static_cast<unsigned long long>(s1.cycles),
                    static_cast<unsigned long long>(h));
    }

    // ============ V09: XGKICK 16KB 边界回绕 + XTOP / XITOP ============
    // 语义：在 vuData 末尾 qword(1023, 0x3FF0) 与超界回绕 qword(1025 % 1024 = 1, 0x0010)
    //       放置合法 NLOOP=0/EOP=1 空 GIFtag，连续两次 XGKICK 不触发真实绘制且安全落盘；
    //       同步核对 XTOP/XITOP 与 state.top/itop。
    // 期望值来源：ps2_vu1_core.cpp startXgkick/progressXgkick 口径 + oracle 双跑。
    {
        Fixture fx;
        fx.tag = "V09_XGKICK_TopItop";
        fx.top = 0x120u;
        fx.itop = 0x055u;
        fx.Add(UpperNop(), LowerSpecial(0u, 3u, 0u, kLoSpXtop));   // vi3 = TOP (0x120)
        fx.Add(UpperNop(), LowerSpecial(0u, 4u, 0u, kLoSpXitop));  // vi4 = ITOP (0x055)
        fx.Add(UpperNop(), LowerSpecial(0u, 0u, 1u, kLoSpXgkick)); // qword=1023 (0x3FF0 边界)
        fx.Add(UpperNop(), LowerSpecial(0u, 0u, 2u, kLoSpXgkick)); // qword=1025 -> 回绕至 0x0010（等待前包结束）
        fx.AddHalt();
        fx.seedState = [](VU1State &s)
        {
            s.vi[1] = 1023;
            s.vi[2] = 1025;
        };
        fx.seedData = [](std::array<uint8_t, kDataBytes> &d)
        {
            // GIFtag: NLOOP=0, EOP=1 (bit15), FLG=0 (PACKED), NREG=1 (bit60) -> 16 字节合法空包。
            const uint64_t emptyEopTagLo = (1ull << 60) | (1ull << 15);
            const uint64_t emptyEopTagHi = 0ull;
            auto WriteTag = [&](uint32_t byteOff)
            {
                std::memcpy(d.data() + byteOff, &emptyEopTagLo, 8u);
                std::memcpy(d.data() + byteOff + 8u, &emptyEopTagHi, 8u);
            };
            WriteTag(1023u * 16u); // 0x3FF0
            WriteTag(1u * 16u);    // 0x0010 (1025 % 1024)
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        const uint64_t h = CheckCommon(fx, s1, s2);

        Check(s1.top == 0x120u && s1.itop == 0x055u, fx.tag, "top/itop state preserved");
        Check(s1.vi[3] == 0x120 && s1.vi[4] == 0x055, fx.tag, "XTOP/XITOP load vi3/vi4");
        Check(s1.cycles < 64u, fx.tag, "XGKICK drained cleanly with bounded cycles");
        std::printf("[vu-headless] %s top=0x%x itop=0x%x cycles=%llu hash=0x%016llx\n",
                    fx.tag, s1.top, s1.itop, static_cast<unsigned long long>(s1.cycles),
                    static_cast<unsigned long long>(h));
    }

    // ============ V10: Q/P/I 复位值 + FDIV(DIV/WAITQ) + EFU(ERCPR/WAITP/MFP) ============
    // 语义：先检查 reset() 后 Q=1.0/P=0.0/I=0.0/R=0x3F800000；再运行 DIV(10/4)->WAITQ->MULq
    //       与 ERCPR(4)->WAITP->MFP，验证标量管线值、等待延迟与结果转发。
    // 期望值来源：手算标量结果与管线延迟下界 + oracle 双跑。
    {
        VU1Interpreter fresh(VU1Interpreter::Unit::VU1);
        fresh.reset();
        Check(fresh.state().q == 1.0f && fresh.state().p == 0.0f &&
                  fresh.state().i == 0.0f && fresh.state().r == 0x3F800000u,
              "V10_QPI_ScalarPipe", "reset Q=1.0, P=0.0, I=0.0, R=0x3F800000");

        Fixture fx;
        fx.tag = "V10_QPI_ScalarPipe";
        fx.Add(UpperNop(kUpperIBit), FloatToBits(3.5f));                 // I = 3.5f
        fx.Add(UpperNop(), LowerSpecial(0x0u, 2u, 1u, kLoSpDiv));        // Q = vf1.x / vf2.x = 10/4 = 2.5 (lat=7)
        fx.Add(UpperNop(), LowerSpecial(0x0u, 0u, 0u, kLoSpWaitq));      // 等待 Q 就绪
        fx.Add(UpperWord(kDestXYZW, 0u, 1u, 3u, kOpMulq),
               LowerSpecial(0x0u, 0u, 2u, kLoSpErcpr));                  // vf3 = vf1 * Q; P = 1/vf2.x = 0.25 (lat=12)
        fx.Add(UpperNop(), LowerSpecial(0x0u, 0u, 0u, kLoSpWaitp));      // 等待 P 就绪
        fx.Add(UpperNop(), LowerSpecial(kDestX, 4u, 0u, kLoSpMfp));      // vf4.x = P
        fx.AddHalt();
        fx.seedState = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c)
            {
                s.vf[1][c] = 10.0f;
                s.vf[2][c] = 4.0f;
            }
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        const uint64_t h = CheckCommon(fx, s1, s2);

        Check(s1.i == 3.5f, fx.tag, "I=3.5f");
        Check(s1.q == 2.5f, fx.tag, "DIV Q=10/4=2.5f");
        Check(s1.vf[3][0] == 25.0f, fx.tag, "MULq vf3.x=25.0f");
        Check(std::fabs(s1.p - 0.25f) <= 1e-5f, fx.tag, "ERCPR P~=0.25f");
        Check(FloatToBits(s1.vf[4][0]) == FloatToBits(s1.p), fx.tag, "MFP forwards P to vf4.x");
        Check((s1.status & 0x30u) == 0u, fx.tag, "clean DIV leaves D/I flags=0");
        Check(s1.cycles >= 19u, fx.tag, "WAITQ+WAITP respected FDIV(7)+EFU(12) latency");
        std::printf("[vu-headless] %s q=%g p=%g i=%g cycles=%llu hash=0x%016llx\n",
                    fx.tag, s1.q, s1.p, s1.i, static_cast<unsigned long long>(s1.cycles),
                    static_cast<unsigned long long>(h));
    }

    // ============ V11: FDIV / EFU 边界（除零、负开方、Inf/NaN 输入）============
    // 语义：DIV(1/0) 置 D/DS(0x20/0x800)，SQRT(-4) 置 I/IS(0x10/0x400) 且保留 DS；
    //       ERSQRT(0) / ESQRT(+Inf) 经 queueP -> normalizeResult 钳位为有限值（无 Inf/NaN 泄漏）。
    // 期望值来源：ps2_vu1_core.cpp queueQ/queueP/normalizeResult + oracle 双跑。
    {
        Fixture fx;
        fx.tag = "V11_FdivEfu_Edge";
        fx.Add(UpperNop(), LowerSpecial(0x0u, 2u, 1u, kLoSpDiv));    // 1.0 / 0.0 -> D flag
        fx.Add(UpperNop(), LowerSpecial(0x0u, 0u, 0u, kLoSpWaitq));
        fx.Add(UpperNop(), LowerSpecial(0x4u, 2u, 0u, kLoSpSqrt));   // sqrt(vf2.y = -4.0) -> I flag (ftf=1 -> bits24:23=1)
        fx.Add(UpperNop(), LowerSpecial(0x0u, 0u, 0u, kLoSpWaitq));
        fx.Add(UpperNop(), LowerSpecial(0x0u, 0u, 2u, kLoSpErsqrt)); // ersqrt(vf2.x = 0.0)
        fx.Add(UpperNop(), LowerSpecial(0x0u, 0u, 0u, kLoSpWaitp));
        fx.Add(UpperNop(), LowerSpecial(0x1u, 0u, 1u, kLoSpEsqrt));  // esqrt(vf1.y = +Inf) (fsf=1 -> bits22:21=1)
        fx.Add(UpperNop(), LowerSpecial(0x0u, 0u, 0u, kLoSpWaitp));
        fx.AddHalt();
        fx.seedState = [](VU1State &s)
        {
            s.vf[1][0] = 1.0f;
            s.vf[1][1] = std::numeric_limits<float>::infinity();
            s.vf[2][0] = 0.0f;
            s.vf[2][1] = -4.0f;
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        const uint64_t h = CheckCommon(fx, s1, s2);

        Check(std::isfinite(s1.q), fx.tag, "Q normalized finite (no Inf/NaN)");
        Check(std::isfinite(s1.p), fx.tag, "P normalized finite (no Inf/NaN)");
        Check((s1.status & 0xC00u) != 0u, fx.tag, "FDIV sticky D/I bits (0xC00) set");
        std::printf("[vu-headless] %s q=%g p=%g status=0x%04x hash=0x%016llx\n",
                    fx.tag, s1.q, s1.p, s1.status, static_cast<unsigned long long>(h));
    }

    // ============ V12: 保留/非法指令安全退出（上位 reserved + 下位 reserved）============
    // 语义：decodeUpperUsage (op=0x30) 与 decodeLowerUsage (opHi=0x7F) 均置 reserved=true，
    //       run() 调用 reportReservedInstruction 并立即 break，不跑飞、不越界、不执行后续指令。
    // 期望值来源：ps2_vu1_core.cpp run()/reportReservedInstruction + oracle 双跑。
    {
        // V12a: 上位保留指令
        Fixture fxU;
        fxU.tag = "V12a_ReservedUpper";
        fxU.Add(UpperNop());                                                  // pc=0x00
        fxU.Add(UpperWord(kDestXYZW, 2u, 1u, 3u, kOpUpperReserved));          // pc=0x08: reserved upper
        fxU.Add(UpperWord(kDestXYZW, 2u, 1u, 4u, kOpAdd));                    // pc=0x10: 不可执行
        fxU.seedState = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c) { s.vf[1][c] = 1.0f; s.vf[2][c] = 2.0f; }
        };
        const VU1State u1 = RunFixture(gs, fxU);
        const VU1State u2 = RunFixture(gs, fxU);
        const uint64_t hu = CheckCommon(fxU, u1, u2);
        const float exp0[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        Check(u1.pc == 0x08u, fxU.tag, "halted cleanly at reserved upper pc=0x08");
        Check(LanesEqualVal(u1.vf[4], exp0), fxU.tag, "post-reserved pair not executed");
        Check(u1.cycles <= 16u, fxU.tag, "reserved upper stops with bounded cycles");
        std::printf("[vu-headless] %s pc=0x%04x cycles=%llu hash=0x%016llx\n",
                    fxU.tag, u1.pc, static_cast<unsigned long long>(u1.cycles),
                    static_cast<unsigned long long>(hu));

        // V12b: 下位保留指令
        Fixture fxL;
        fxL.tag = "V12b_ReservedLower";
        fxL.Add(UpperNop());                                                  // pc=0x00
        fxL.Add(UpperNop(), LowerBranch(kLoLowerReservedOpHi, 0u, 0u, 0));    // pc=0x08: reserved lower (opHi=0x7F)
        fxL.Add(UpperWord(kDestXYZW, 2u, 1u, 4u, kOpAdd));                    // pc=0x10: 不可执行
        fxL.seedState = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c) { s.vf[1][c] = 1.0f; s.vf[2][c] = 2.0f; }
        };
        const VU1State l1 = RunFixture(gs, fxL);
        const VU1State l2 = RunFixture(gs, fxL);
        const uint64_t hl = CheckCommon(fxL, l1, l2);
        Check(l1.pc == 0x08u, fxL.tag, "halted cleanly at reserved lower pc=0x08");
        Check(LanesEqualVal(l1.vf[4], exp0), fxL.tag, "post-reserved pair not executed");
        Check(l1.cycles <= 16u, fxL.tag, "reserved lower stops with bounded cycles");
        std::printf("[vu-headless] %s pc=0x%04x cycles=%llu hash=0x%016llx\n",
                    fxL.tag, l1.pc, static_cast<unsigned long long>(l1.cycles),
                    static_cast<unsigned long long>(hl));
    }

    const bool pass = g_failures == 0;
    std::printf("[vu-headless] STATUS: %s (failures=%d)\n", pass ? "PASS" : "FAIL", g_failures);
    return pass ? 0 : 3;
}
```

---

### ③ 断言口径说明与构建核对

#### 1. `SnapshotHash` 口径
`SnapshotHash` 严格保持原有 `VU1State` 字段打包顺序（`vf`/`vi`/`acc`/`q`/`p`/`i`/`r`/`pc`/`mac`/`clip`/`status`/`cycles`/`ebit`/`haltAfterDelaySlot`/`dBitEnabled`/`tBitEnabled`/`stoppedByD`/`stoppedByT`/`top`/`itop`/`branchPending`/`branchTarget`/`branchDelay`）与 FNV-1a 64-bit 常量，不破坏既有哈希基线。

#### 2. 全量夹具覆盖与期望值来源矩阵

每条夹具均先执行 `CheckCommon`（两份全新 `VU1Interpreter` 双跑 `SnapshotHash` 一致、`cycles <= maxCycles`、`pc` 8 字节对齐且 `< 16KB`、`VF0 == (0,0,0,1)`、`VI0 == 0`），再执行专属断言：

| 夹具 | 输入预置 | 关键断言表达式 | 期望值来源 |
| :--- | :--- | :--- | :--- |
| `V00_ZeroBaseline` | 全零 16KB 代码/数据 | `ha == hb`、`cycles <= 65536`、`pc < 16KB`、`q == 1.0f` | 沿用原有基线 + oracle 双跑 |
| `V01_FMAC_AccChain` | `vf1=(1..4)`, `vf2=(5..8)`, `vf5=(0.5..3.5)` | `vf3=(6,8,10,12)`、`vf4=(5,12,21,32)`、`acc=(5.5,15,28.5,46)`、`vf6=(8,24,46,74)`、`mac==0`、`status&0x3CF==0` | 手算精确二进制浮点 + `kAccForwardLatency=1` + oracle 双跑 |
| `V02_FMAC_StickyEdge` | `vf1=(+FLT_MAX, 2^-120, +Inf, -qNaN)`, `vf2=(2, 2^-20, 2, 2)`, `vf5=vf6=(1..1)` | `vf3=(+FLT_MAX, 0, +FLT_MAX, -FLT_MAX)`、`vf4=(2,2,2,2)`、`mac==0`、`status&0xF==0`、`status&0x3C0==0x3C0` | 对照 `normalizeOperand` / `normalizeFmacExactResult` / `commitReadyPipelines` 手算 + oracle 双跑 |
| `V03_CLIP_FcsetMask` | `vf3.zw=(9,-7)`, `FCSET 0x15`, `vf4=(10,10,10)`, `vf5.w=5`, `vf6=(0,0,0)` | `vf3=(3,3,9,-7)`、`clip` 在 24-bit 内、`clip>>12 == 0x15`、`(clip>>6)&0x3F != 0`、`clip&0x3F == 0`、`vi2 == clip[15:0]` | 对照 `queueFcset` / `queueClip` / `applyDest` 手算 + oracle 双跑 |
| `V04_FtoiItof_ViVf` | `vf1=(10.75,-3.5,0,128.25)`, `vi1=-42` | `int32(vf2)=(10,-3,0,128)`、`vf3=(10,-3,0,128)`、`vf6.x==-42.0f`、`vi2==10` | 手算向零截断与位搬运 + oracle 双跑 |
| `V05_MaxMini_I` | `vf1=(1,-5,10,0)`, `vf2=(4,-2,3,-0.5)`, `I=2.5f` | `i==2.5f`、`vf3=(4,-2,10,0)`、`vf4=(1,-5,3,-0.5)`、`vf5=(2.5,2.5,10,2.5)`、`vf6=(1,-5,2.5,0)` | 手算逐 lane 极值 + oracle 双跑 |
| `V06_BranchDelaySlot` | `B +2`、`vf1=(1..1)`, `vf2=(2..2)` | `vf4=(3..3)`、`vf5=(0..0)`、`vf6=(2..2)`、`vf7=(2..2)`、`!branchPending && branchDelay==0 && !ebit && !haltAfterDelaySlot`、`pc==0x28` | 手算分支/E-bit 延迟槽状态机 + oracle 双跑 |
| `V07_UpperLowerSuppress` | 同周期 `MUL vf3` + `MFIR vf3, vi1(999)`；次周期 `MFIR vf4, vi1(999)` | `vf3=(6,6,6,6)`、`FloatToBits(vf4[0])==999u` | `suppressedLowerVf` + `vu1_guards_selfcheck.cpp` 同 VF 抑制不变量 + oracle 双跑 |
| `V08_ViBranchBackupWrap` | `startPC=0x08`、`IADDIU vi1,0,5` 紧接 `IBEQ vi1,vi0,+2` 再接 `IBNE vi1,vi0,-7` | `vi1==5`、`vf3=(3..3)`、`vf4=(0..0)`、`vf5=(2..2)`、`pc==0x08` | `recordViWriteForBranch`/`readBranchVi` 备份口径 + `microAddressMask(0x3FFF)` 回绕 + oracle 双跑 |
| `V09_XGKICK_TopItop` | `top=0x120`, `itop=0x055`, `vi1=1023`, `vi2=1025`, `vuData[0x3FF0/0x0010]` 置 `NLOOP=0,EOP=1` | `top==0x120 && itop==0x055`、`vi3==0x120 && vi4==0x055`、`cycles < 64` | `startXgkick`/`progressXgkick` 模 `dataSize` 口径 + oracle 双跑 |
| `V10_QPI_ScalarPipe` | `reset()` 核对；`I=3.5`, `DIV(10/4)`, `WAITQ`, `MULq`, `ERCPR(4)`, `WAITP`, `MFP` | `q==1/p==0/i==0/r==0x3F800000`（复位）；`q==2.5`、`vf3.x==25`、`|p-0.25|<=1e-5`、`vf4.x==p`、`status&0x30==0`、`cycles>=19` | 手算标量值与 FDIV(7)+EFU(12) 延迟下界 + oracle 双跑 |
| `V11_FdivEfu_Edge` | `DIV(1/0)`, `SQRT(-4)`, `ERSQRT(0)`, `ESQRT(+Inf)` | `isfinite(q)`、`isfinite(p)`、`status&0xC00 != 0` | `queueQ`/`queueP`/`normalizeResult` 有限钳位与 sticky D/I + oracle 双跑 |
| `V12a/b_ReservedUpper/Lower` | `pc=0x08` 放上位 `op=0x30` / 下位 `opHi=0x7F`，`pc=0x10` 放 `ADD vf4` | `pc==0x08`、`vf4==(0..0)`、`cycles<=16` | `decodeUpperUsage`/`decodeLowerUsage` `reserved` 标志与 `reportReservedInstruction` + oracle 双跑 |

#### 3. `compile_vu_headless.bat` 说明
**沿用现有 `dx11_work/03_impl/smoke/compile_vu_headless.bat`，无需任何改动。** 直接运行该 bat 即可编译产出 `vu_headless_selfcheck.exe`，返回码 `0` 表示全部通过、`3` 表示存在失败项。
WebChannel 会话已建立并关闭 (SID=a9Wpfr...SmFw)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_e36330c8b6350a51 requestId=r_d28a0ff91e2a33ff responseId=rc_a20f4f6232b8ca9f
生成遥测: 出 16.0K tok · 解码 40.4 t/s (峰值 1854) · 端到端 29.7 t/s · 首字 140.8s · 总 539.8s
