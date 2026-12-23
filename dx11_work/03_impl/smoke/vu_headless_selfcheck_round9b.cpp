// round8 项1：VU1 headless 位级快照对照脚手架（不接入新快路径）。
// round9-1：真实 FMAC ADD/MUL/MADD 逐 lane 断言 + 确定性哈希（已过）。
// round9b-1：按 01_experience/round9_optimization_directions.md 第 1 项 V1–V12 清单增量补齐。
//
// 口径（重要）：
//  - 每条夹具跑两份全新解释器（同输入），先比 SnapshotHash 一致（确定性 oracle），再核对可推导字段。
//  - 仅对能从 ps2_vu1_upper/lower.cpp 实现直接推导的结果写死期望值；sticky/红旗位级、CLIP 24-bit
//    历史、EFU/P 写回、XGKICK 状态、碰撞保留侧等解释器口径尚未与 ISA 逐项核对的字段，本轮只记录
//    实际值/哈希作为基线，标注「待 agx 确认」，不强行造 PASS。
//  - 不建窗口/音频；GS 为桩，不触发取画/提交路径。
#include "runtime/ps2_vu1.h"
#include "runtime/gs/gs_frontend.h"

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <array>
#include <vector>
#include <cmath>
#include <functional>

namespace
{
int g_failures = 0;

void Check(bool cond, const char *name)
{
    std::printf("[vu-headless] %-46s %s\n", name, cond ? "OK" : "FAIL");
    if (!cond) ++g_failures;
}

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
constexpr uint32_t kPairs = 16u;

// 上位 FMAC 操作码（对照 ps2_vu1_upper.cpp）。
constexpr uint8_t kOpAdd = 0x28u;   // vd = vs + vt
constexpr uint8_t kOpMul = 0x2Au;   // vd = vs * vt
constexpr uint8_t kOpMadd = 0x29u;  // vd = acc + vs * vt
constexpr uint8_t kOpMulq = 0x1Cu;  // vd = vs * q
constexpr uint8_t kOpMuli = 0x1Eu;  // vd = vs * i
constexpr uint8_t kOpAddq = 0x20u;  // vd = vs + q
constexpr uint8_t kOpAddi = 0x22u;  // vd = vs + i

// 上位 special 组选择子（ITOF0/FTOI0/CLIP 等）。
constexpr uint8_t kSpItof0 = 0x10u;
constexpr uint8_t kSpFtoi0 = 0x14u;
constexpr uint8_t kSpClip = 0x1Fu;

// 下位操作码（对照 ps2_vu1_lower.cpp）。
constexpr uint8_t kLoB = 0x20u;     // 无条件分支
constexpr uint8_t kLoIbeq = 0x28u;
constexpr uint8_t kLoIbne = 0x29u;
constexpr uint8_t kLoXgkick = 0x6Cu;
constexpr uint8_t kLoErsqrt = 0x79u;
constexpr uint8_t kLoErcpr = 0x7Au;
constexpr uint8_t kLoEexp = 0x7Eu;

// 上位常规字：dest 21-24 / ft 16-20 / fs 11-15 / fd 6-10 / op 0-5。
uint32_t UpperWord(uint8_t dest, uint8_t ft, uint8_t fs, uint8_t fd, uint8_t op)
{
    return (static_cast<uint32_t>(dest) << 21) | (static_cast<uint32_t>(ft) << 16) |
           (static_cast<uint32_t>(fs) << 11) | (static_cast<uint32_t>(fd) << 6) | op;
}

// 上位 special 字：选择子 = (instr&3) | ((instr>>4)&0x7C)；opcode 位 0-5 = 0x3C 才进 special 组分派。
uint32_t UpperSpecial(uint8_t specialOp, uint8_t fs, uint8_t ft, uint8_t dest)
{
    return (static_cast<uint32_t>(dest) << 21) | (static_cast<uint32_t>(ft) << 16) |
           (static_cast<uint32_t>(fs) << 11) | 0x3Cu |
           ((static_cast<uint32_t>(specialOp >> 2)) << 6) | (specialOp & 3u);
}

// 下位 special 字：outer opHi=0x40 进 Lower1 分派，内部 funct2 选择子与上位同布局。
uint32_t LowerSpecial(uint8_t funct, uint8_t ft, uint8_t fs, uint8_t fd, int16_t imm)
{
    return (static_cast<uint32_t>(0x40u) << 25) | (static_cast<uint32_t>(ft) << 16) |
           (static_cast<uint32_t>(fs) << 11) |
           ((static_cast<uint32_t>(funct >> 2)) << 6) | (funct & 3u) |
           (static_cast<uint32_t>(imm & 0x7FF));
}

// 下位字：opHi 25-31 / ft 16-20 / fs 11-15 / fd 6-10 / imm11 0-10。
uint32_t LowerWord(uint8_t opHi, uint8_t ft, uint8_t fs, uint8_t fd, int16_t imm)
{
    return (static_cast<uint32_t>(opHi) << 25) | (static_cast<uint32_t>(ft) << 16) |
           (static_cast<uint32_t>(fs) << 11) | (static_cast<uint32_t>(fd) << 6) |
           (static_cast<uint32_t>(imm & 0x7FF));
}

bool LanesEqual(const float a[4], const float b[4])
{
    for (int c = 0; c < 4; ++c)
    {
        if (a[c] != b[c]) return false;
    }
    return true;
}

struct Fixture
{
    const char *tag;
    std::array<uint32_t, kPairs> upper{};
    std::array<uint32_t, kPairs> lower{};
    // 种子：在 execute 前写 vf/vi/acc/q/p/i。
    std::function<void(VU1State &)> seed;
};

VU1State RunFixture(GS &gs, const Fixture &fx)
{
    std::array<uint8_t, kCodeBytes> code{};
    std::array<uint8_t, kDataBytes> data{};
    for (uint32_t i = 0; i < kPairs; ++i)
    {
        std::memcpy(code.data() + i * 8u, &fx.lower[i], 4);
        std::memcpy(code.data() + i * 8u + 4, &fx.upper[i], 4);
    }
    VU1Interpreter vu(VU1Interpreter::Unit::VU1);
    vu.reset();
    if (fx.seed) fx.seed(vu.state());
    vu.execute(code.data(), static_cast<uint32_t>(code.size()),
               data.data(), static_cast<uint32_t>(data.size()),
               gs, nullptr, 0u, 0u, 0u, 65536u);
    return vu.state();
}

// 全零微码缓冲基线（保留原断言）。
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

// 通用确定性 + 边界约束检查。
void CheckCommon(const Fixture &fx, const VU1State &s1, const VU1State &s2)
{
    Check(SnapshotHash(s1) == SnapshotHash(s2), "deterministic snapshot hash");
    Check(s1.cycles <= 65536u, "cycles bounded");
    Check(s1.pc < kCodeBytes, "pc stays inside code memory");
    const float vf0[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    Check(LanesEqual(s1.vf[0], vf0), "VF0 constant channels preserved");
}

} // namespace

int main()
{
    std::printf("[vu-headless] main entered (headless, no window/audio)\n");
    GS gs;

    // ---- 基线：全零程序（保留原 4 断言口径）----
    const VU1State a = RunZeroProgram(gs);
    const VU1State b = RunZeroProgram(gs);
    const uint64_t ha = SnapshotHash(a);
    const uint64_t hb = SnapshotHash(b);
    Check(ha == hb, "zero-program deterministic hash");
    std::printf("[vu-headless] zero snapshot hash=0x%016llx cycles=%llu pc=0x%08x\n",
                static_cast<unsigned long long>(ha),
                static_cast<unsigned long long>(a.cycles), a.pc);
    Check(a.cycles <= 65536u, "zero cycles bounded");
    Check(a.pc < kCodeBytes, "zero pc inside code");
    Check(a.q == 1.0f, "VU Q reset to 1.0");

    // ============ V1 FMAC 累加（MADD 三轮）============
    {
        Fixture fx;
        fx.tag = "V01_FMAC_accumulate";
        for (uint32_t i = 0; i < kPairs; ++i)
        {
            fx.upper[i] = UpperWord(0xFu, 2u, 1u, 3u, kOpMadd);
            fx.lower[i] = 0x8000033Cu; // NOP
        }
        fx.seed = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c) { s.vf[1][c] = 2.0f + c; s.vf[2][c] = 3.0f + c; }
            for (int c = 0; c < 4; ++c) s.acc[c] = 0.0f;
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        // 源可推导：vs*vt 每轮 (6,12,20,30)；acc 链是否三轮累加取决于解释器 MADD 写 ACC 口径，
        // 此处记录实际 vf3/acc 作为 oracle 基线；acc 三轮累加期望值待 agx 确认。
        std::printf("[vu-headless] %s vf3=(%g,%g,%g,%g) acc=(%g,%g,%g,%g) mac=0x%08x hash=0x%016llx\n",
                    fx.tag, s1.vf[3][0], s1.vf[3][1], s1.vf[3][2], s1.vf[3][3],
                    s1.acc[0], s1.acc[1], s1.acc[2], s1.acc[3], s1.mac,
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    // ============ V2 sticky 位保持（MADD 后干净 MUL）============
    {
        Fixture fx;
        fx.tag = "V02_StickyKeep";
        fx.upper[0] = UpperWord(0xFu, 2u, 1u, 3u, kOpMadd);
        fx.upper[1] = UpperWord(0xFu, 2u, 1u, 4u, kOpMul);
        fx.seed = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c) { s.vf[1][c] = 1.0f; s.vf[2][c] = 1.0f; }
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        // sticky/红旗位级口径待 agx 确认：本轮只记录 mac/status 实际值与确定性。
        std::printf("[vu-headless] %s mac=0x%08x status=0x%08x hash=0x%016llx\n",
                    fx.tag, s1.mac, s1.status,
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    // ============ V3 CLIP 24-bit 移位历史 ============
    {
        Fixture fx;
        fx.tag = "V03_CLIP_history";
        fx.upper[0] = UpperSpecial(kSpClip, 1u, 2u, 0xFu);
        fx.seed = [](VU1State &s)
        {
            // vf1 取超大正值，使 clip 平面判定置位；vf2 提供 limit 通道（第 4 分量）。
            for (int c = 0; c < 4; ++c) s.vf[1][c] = 1.0e20f;
            s.vf[2][3] = 0.0f;
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        std::printf("[vu-headless] %s clip=0x%08x hash=0x%016llx\n",
                    fx.tag, s1.clip,
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    // ============ V4 延迟槽内有效指令 ============
    {
        Fixture fx;
        fx.tag = "V04_DelaySlot";
        fx.lower[0] = LowerWord(kLoB, 0u, 0u, 0u, 2); // 跳 +2 指令（越过延迟槽）
        fx.upper[1] = UpperWord(0xFu, 2u, 1u, 4u, kOpAdd); // 延迟槽 ADD vf4
        fx.seed = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c) { s.vf[1][c] = 1.0f; s.vf[2][c] = 2.0f; }
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        // 延迟槽指令必须先执行：vf4 应为 vf1+vf2=(3,3,3,3)；分支挂起状态由解释器状态机记录。
        const float expect[4] = {3.0f, 3.0f, 3.0f, 3.0f};
        Check(LanesEqual(s1.vf[4], expect), "delay-slot ADD vf4 lanes match");
        std::printf("[vu-headless] %s vf4=(%g,%g,%g,%g) branchPending=%d target=0x%x delay=%u hash=0x%016llx\n",
                    fx.tag, s1.vf[4][0], s1.vf[4][1], s1.vf[4][2], s1.vf[4][3],
                    (int)s1.branchPending, s1.branchTarget, s1.branchDelay,
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    // ============ V5 上下校同 VF 碰撞 suppress ============
    {
        Fixture fx;
        fx.tag = "V05_RawCollision";
        fx.upper[0] = UpperWord(0xFu, 2u, 1u, 3u, kOpMul); // 上写 vf3
        // 下位 MFIR(funct2=0x3D)：viS=vi1 移入 vfT=vf3，构造同 VF 竞争。
        fx.lower[0] = LowerSpecial(0x3Du, 3u, 1u, 0u, 0);
        fx.seed = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c) { s.vf[1][c] = 2.0f; s.vf[2][c] = 3.0f; }
            s.vi[1] = 5;
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        // 碰撞保留侧由解释器上下校口径决定；本轮记录实际 vf3 与确定性，suppress 计数见 vu1_guards。
        std::printf("[vu-headless] %s vf3=(%g,%g,%g,%g) hash=0x%016llx\n",
                    fx.tag, s1.vf[3][0], s1.vf[3][1], s1.vf[3][2], s1.vf[3][3],
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    // ============ V6 VI 条件分支回绕 / 越界保护 ============
    {
        Fixture fx;
        fx.tag = "V06_VIBranchWrap";
        // IBNE vi0,vi1：不相等则跳远距 imm，目标按 microAddressMask 回绕；断言 pc 不越界。
        fx.lower[0] = LowerWord(kLoIbne, 1u, 0u, 0u, 0x3FF);
        fx.seed = [](VU1State &s) { s.vi[0] = 1; s.vi[1] = 2; };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        std::printf("[vu-headless] %s pc=0x%x branchPending=%d target=0x%x cycles=%llu hash=0x%016llx\n",
                    fx.tag, s1.pc, (int)s1.branchPending, s1.branchTarget,
                    static_cast<unsigned long long>(s1.cycles),
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    // ============ V7 Q/P/I 标量链路 ============
    {
        Fixture fx;
        fx.tag = "V07_QPI_scalar";
        fx.upper[0] = UpperWord(0xFu, 0u, 1u, 3u, kOpMulq); // vf3 = vf1 * q
        fx.upper[1] = UpperWord(0xFu, 0u, 1u, 4u, kOpAddi); // vf4 = vf1 + i
        fx.seed = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c) s.vf[1][c] = 7.0f;
            s.q = 1.0f; s.i = 0.0f;
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        // 复位 q=1、i=0：MULq 结果=vs，ADDi 结果=vs，标量不污染 vf。
        const float expect[4] = {7.0f, 7.0f, 7.0f, 7.0f};
        Check(LanesEqual(s1.vf[3], expect), "MULq vf3 = vf1*q");
        Check(LanesEqual(s1.vf[4], expect), "ADDi vf4 = vf1+i");
        std::printf("[vu-headless] %s vf3=(%g,%g,%g,%g) vf4=(%g,%g,%g,%g) q=%g i=%g p=%g hash=0x%016llx\n",
                    fx.tag, s1.vf[3][0], s1.vf[3][1], s1.vf[3][2], s1.vf[3][3],
                    s1.vf[4][0], s1.vf[4][1], s1.vf[4][2], s1.vf[4][3],
                    s1.q, s1.i, s1.p,
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    // ============ V8 浮点↔整数转换（ITOF0/FTOI0）============
    {
        Fixture fx;
        fx.tag = "V08_FtoiItof";
        fx.upper[0] = UpperSpecial(kSpItof0, 1u, 2u, 0xFu); // vf2 = (float)int32(vf1)
        fx.upper[1] = UpperSpecial(kSpFtoi0, 2u, 3u, 0xFu); // vf3 = int(vf2) 位
        fx.seed = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c) s.vf[1][c] = 10.0f + c;
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        std::printf("[vu-headless] %s vf2=(%g,%g,%g,%g) vf3 raw=(%g,%g,%g,%g) hash=0x%016llx\n",
                    fx.tag, s1.vf[2][0], s1.vf[2][1], s1.vf[2][2], s1.vf[2][3],
                    s1.vf[3][0], s1.vf[3][1], s1.vf[3][2], s1.vf[3][3],
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    // ============ V9 EFU 超越函数（ERSQRT/ERCPR/EEXP）============
    {
        Fixture fx;
        fx.tag = "V09_EFU";
        fx.lower[0] = LowerSpecial(kLoErsqrt, 0u, 1u, 0u, 0);
        fx.lower[1] = LowerSpecial(kLoErcpr, 0u, 1u, 0u, 0);
        fx.lower[2] = LowerSpecial(kLoEexp, 0u, 1u, 0u, 0);
        fx.seed = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c) s.vf[1][c] = 4.0f;
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        // EFU 结果写 P 队列；精度/排队延迟口径待 agx 确认，记录实际 p 与确定性。
        std::printf("[vu-headless] %s p=%g status=0x%08x hash=0x%016llx\n",
                    fx.tag, s1.p, s1.status,
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    // ============ V10 XGKICK 边界（桩 GS 不实际提交）============
    {
        Fixture fx;
        fx.tag = "V10_XGKICK";
        fx.lower[0] = LowerSpecial(kLoXgkick, 0u, 1u, 0u, 0);
        fx.seed = [](VU1State &s) { s.vi[1] = 0; };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        std::printf("[vu-headless] %s cycles=%llu hash=0x%016llx\n",
                    fx.tag, static_cast<unsigned long long>(s1.cycles),
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    // ============ V11 边界浮点（0 / 负 / 非规格化）============
    {
        Fixture fx;
        fx.tag = "V11_BoundaryFloat";
        fx.upper[0] = UpperWord(0xFu, 2u, 1u, 3u, kOpMul);
        fx.upper[1] = UpperWord(0xFu, 2u, 1u, 4u, kOpAdd);
        fx.seed = [](VU1State &s)
        {
            const float denorm = std::ldexp(1.0f, -126);
            s.vf[1][0] = 0.0f; s.vf[1][1] = -2.0f; s.vf[1][2] = denorm; s.vf[1][3] = 3.0f;
            s.vf[2][0] = 5.0f; s.vf[2][1] = 1.0f; s.vf[2][2] = 2.0f; s.vf[2][3] = 0.0f;
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        std::printf("[vu-headless] %s vf3=(%g,%g,%g,%g) vf4=(%g,%g,%g,%g) mac=0x%08x status=0x%08x hash=0x%016llx\n",
                    fx.tag, s1.vf[3][0], s1.vf[3][1], s1.vf[3][2], s1.vf[3][3],
                    s1.vf[4][0], s1.vf[4][1], s1.vf[4][2], s1.vf[4][3],
                    s1.mac, s1.status,
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    // ============ V12 裁剪叠加（dest 掩码 + 未写 lane 保持）============
    {
        Fixture fx;
        fx.tag = "V12_ClipOverlay";
        // 只写 X/Y 通道（dest=0xC：X=0x8,Y=0x4），Z/W 保持种子；前置 ADD 结果 + CLIP 判定。
        fx.upper[0] = UpperWord(0xCu, 2u, 1u, 3u, kOpAdd);
        fx.upper[1] = UpperSpecial(kSpClip, 1u, 2u, 0xFu);
        fx.seed = [](VU1State &s)
        {
            for (int c = 0; c < 4; ++c) { s.vf[1][c] = 1.0f; s.vf[2][c] = 1.0f; }
            s.vf[3][2] = 9.0f; s.vf[3][3] = 9.0f; // 未写 lane 种子，应保持
        };
        const VU1State s1 = RunFixture(gs, fx);
        const VU1State s2 = RunFixture(gs, fx);
        CheckCommon(fx, s1, s2);
        Check(s1.vf[3][2] == 9.0f, "unwritten Z lane preserved");
        Check(s1.vf[3][3] == 9.0f, "unwritten W lane preserved");
        std::printf("[vu-headless] %s vf3=(%g,%g,%g,%g) clip=0x%08x hash=0x%016llx\n",
                    fx.tag, s1.vf[3][0], s1.vf[3][1], s1.vf[3][2], s1.vf[3][3],
                    s1.clip,
                    static_cast<unsigned long long>(SnapshotHash(s1)));
    }

    const bool pass = g_failures == 0;
    std::printf("[vu-headless] STATUS: %s (failures=%d)\n", pass ? "PASS" : "FAIL", g_failures);
    return pass ? 0 : 3;
}
