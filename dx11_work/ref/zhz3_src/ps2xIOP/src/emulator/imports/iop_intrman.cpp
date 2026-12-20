#include "iop_intrman.h"

#include "../core/iop_cpu.h"
#include "../core/iop_memory.h"
#include "../services/iop_rpc.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>

namespace ps2x::iop::detail
{
    // R16 (§8.4.1 / F3): gated intrman registry forensics snapshot. Records the raw guest source
    // number (a0), handler PC, argument, gp, dispatch PC and caller RA at registration time.
    // Probe-only: no INTC bit mapping is inferred; the 0x24/0x28 DMA constants are untouched.
    namespace
    {
        struct R16IntrmanRec
        {
            uint32_t function = 0u;
            uint32_t argument = 0u;
            uint32_t gp = 0u;
            uint32_t dispatchPc = 0u;
            uint32_t callerRa = 0u;
            uint32_t regCount = 0u;
            bool registered = false;
            bool enabled = false;
        };

        std::mutex g_r16IntrmanMutex;
        std::map<int, R16IntrmanRec> g_r16IntrmanRegs;
        std::atomic<uint32_t> g_r16IntrmanRegTotal{0u};
        std::atomic<uint32_t> g_r16IntrmanReleaseTotal{0u};

        bool r16IntrmanProbeOn()
        {
            static const bool s_on = []() {
                const char *e = std::getenv("PS2X_R16_PROBE");
                return e && (e[0] == '1' || e[0] == 't' || e[0] == 'T');
            }();
            return s_on;
        }
    }

    IopIntrman::IopIntrman(IopMemory &memory) noexcept
        : m_memory(memory)
    {
    }

    void IopIntrman::reset()
    {
        m_handlers.clear();
        m_enabled.clear();
        if (r16IntrmanProbeOn())
        {
            std::lock_guard<std::mutex> lk(g_r16IntrmanMutex);
            g_r16IntrmanRegs.clear();
        }
    }

    bool IopIntrman::dispatchImport(uint16_t ordinal, IopCpuState &cpu, IopGuestExecutor &executor)
    {
        const uint32_t a0 = cpu.gpr[4];
        const uint32_t a1 = cpu.gpr[5];
        const uint32_t a2 = cpu.gpr[6];
        const uint32_t a3 = cpu.gpr[7];
        const auto setV0 = [&](uint32_t value)
        {
            cpu.gpr[2] = value;
        };

        switch (ordinal)
        {
        case 3:
            setV0(0u);
            return true;
        case 4: // RegisterIntrHandler
            m_handlers[static_cast<int>(a0)] = {a2, a3, cpu.gpr[28]};
            if (r16IntrmanProbeOn())
            {
                std::lock_guard<std::mutex> lk(g_r16IntrmanMutex);
                auto &r = g_r16IntrmanRegs[static_cast<int>(a0)];
                r.function = a2;
                r.argument = a3;
                r.gp = cpu.gpr[28];
                r.dispatchPc = cpu.pc;
                r.callerRa = cpu.gpr[31];
                r.registered = true;
                ++r.regCount;
                g_r16IntrmanRegTotal.fetch_add(1u, std::memory_order_relaxed);
            }
            setV0(0u);
            return true;
        case 5: // ReleaseIntrHandler
            m_handlers.erase(static_cast<int>(a0));
            if (r16IntrmanProbeOn())
            {
                std::lock_guard<std::mutex> lk(g_r16IntrmanMutex);
                auto it = g_r16IntrmanRegs.find(static_cast<int>(a0));
                if (it != g_r16IntrmanRegs.end())
                {
                    it->second.registered = false;
                    it->second.enabled = false;
                }
                g_r16IntrmanReleaseTotal.fetch_add(1u, std::memory_order_relaxed);
            }
            setV0(0u);
            return true;
        case 6: // EnableIntr
            m_enabled[static_cast<int>(a0)] = true;
            if (a0 < 32u)
                m_memory.setInterruptMask(m_memory.interruptMask() | (1u << a0));
            if (r16IntrmanProbeOn())
            {
                std::lock_guard<std::mutex> lk(g_r16IntrmanMutex);
                g_r16IntrmanRegs[static_cast<int>(a0)].enabled = true;
            }
            setV0(0u);
            return true;
        case 7: // DisableIntr
            if (a1 != 0u)
                m_memory.write32(a1, a0);
            if (a0 < 32u)
                m_memory.setInterruptMask(m_memory.interruptMask() & ~(1u << a0));
            m_enabled[static_cast<int>(a0)] = false;
            if (r16IntrmanProbeOn())
            {
                std::lock_guard<std::mutex> lk(g_r16IntrmanMutex);
                g_r16IntrmanRegs[static_cast<int>(a0)].enabled = false;
            }
            setV0(0u);
            return true;
        case 8: // CpuDisableIntr
            m_memory.setInterruptControl(0u);
            setV0(0u);
            return true;
        case 9: // CpuEnableIntr
            m_memory.setInterruptControl(1u);
            setV0(0u);
            return true;
        case 14:
            setV0(a0 != 0u
                      ? executor.executeGuestFunctionWithBudget(a0, a1, a2, a3, 0u, cpu.gpr[28], 100000u)
                      : 0u);
            return true;
        case 15:
        case 16:
        case 23:
        case 24:
        case 25:
        case 28:
        case 30:
            setV0(0u);
            return true;
        case 17:
            if (a0 != 0u)
                m_memory.write32(a0, m_memory.interruptControl());
            m_memory.setInterruptControl(0u);
            setV0(0u);
            return true;
        case 18:
            m_memory.setInterruptControl(a0 != 0u ? 1u : 0u);
            setV0(0u);
            return true;
        default:
            return false;
        }
    }

    bool IopIntrman::dispatchInterrupt(int irq, IopGuestExecutor &executor) const
    {
        const auto enabled = m_enabled.find(irq);
        if (enabled == m_enabled.end() || !enabled->second)
            return false;
        const auto handler = m_handlers.find(irq);
        if (handler == m_handlers.end() || handler->second.function == 0u)
            return false;

        (void)executor.executeGuestFunctionWithBudget(handler->second.function,
                                                      handler->second.argument,
                                                      0u,
                                                      0u,
                                                      0u,
                                                      handler->second.gp,
                                                      100000u);
        return true;
    }

    // R16: dump the gated intrman registry snapshot. Idempotent; no-op when PS2X_R16_PROBE is off.
    extern "C" void ps2x_r16_probe_intrman_dump()
    {
        if (!r16IntrmanProbeOn()) return;
        std::lock_guard<std::mutex> lk(g_r16IntrmanMutex);
        std::fprintf(stderr, "[r16-probe] intrman registry: regTotal=%u releaseTotal=%u entries=%zu\n",
                      g_r16IntrmanRegTotal.load(std::memory_order_relaxed),
                      g_r16IntrmanReleaseTotal.load(std::memory_order_relaxed),
                      g_r16IntrmanRegs.size());
        for (const auto &entry : g_r16IntrmanRegs)
        {
            const int irq = entry.first;
            const R16IntrmanRec &r = entry.second;
            std::fprintf(stderr,
                "[r16-probe] intrman irq=%d(0x%02X) registered=%u enabled=%u handler=0x%08X arg=0x%08X gp=0x%08X dispPc=0x%08X callerRa=0x%08X regCount=%u\n",
                irq, irq, r.registered ? 1u : 0u, r.enabled ? 1u : 0u,
                r.function, r.argument, r.gp, r.dispatchPc, r.callerRa, r.regCount);
        }
    }
}
