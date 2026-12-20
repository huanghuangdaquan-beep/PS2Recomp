#include "iop_memory.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ps2x::iop::detail
{
    namespace
    {
        constexpr uint32_t kDmaSpu0Chcr = 0x1F8010C8u;
        constexpr uint32_t kDmaSpu1Chcr = 0x1F801508u;
        constexpr uint32_t kDmaStart = 1u << 24u;
        constexpr int kDmaSpu0Irq = 0x24;
        constexpr int kDmaSpu1Irq = 0x28;

        // R16: gated SPU DMA INTC forensics probe (PS2X_R16_PROBE=1). Records the DMA-side
        // dispatch aligned with the latched INTC_STAT / INTC_MASK snapshot. Probe-only: the
        // configured 0x24/0x28 source numbers are NOT remapped here; real IRQ mapping waits on
        // runtime evidence (intrman registered handler table).
        struct R16IopDmaProbe
        {
            std::atomic<uint32_t> spu0Trig{0};
            std::atomic<uint32_t> spu1Trig{0};
            std::atomic<uint32_t> spu0Words{0};
            std::atomic<uint32_t> spu1Words{0};
            std::atomic<uint32_t> spu0LastStatus{0};
            std::atomic<uint32_t> spu0LastMask{0};
            std::atomic<uint32_t> spu1LastStatus{0};
            std::atomic<uint32_t> spu1LastMask{0};
        };
        R16IopDmaProbe g_r16IopDmaProbe;

        static inline bool r16IopProbeOn()
        {
            static const bool s_on = []() {
                const char *e = std::getenv("PS2X_R16_PROBE");
                return e && (e[0] == '1' || e[0] == 't' || e[0] == 'T');
            }();
            return s_on;
        }

        uint32_t alignUp(uint32_t value, uint32_t alignment)
        {
            return (value + alignment - 1u) & ~(alignment - 1u);
        }
    }

    IopMemory::IopMemory()
        : m_ram(RamSize), m_owned(RamSize), m_scratch(ScratchSize)
    {
        reset();
    }

    void IopMemory::reset()
    {
        std::fill(m_ram.begin(), m_ram.end(), uint8_t{0});
        std::fill(m_owned.begin(), m_owned.end(), uint8_t{0});
        std::fill(m_scratch.begin(), m_scratch.end(), uint8_t{0});
        m_hardware.clear();
        m_allocations.clear();
        m_heapCursor = HeapBase;
        m_interruptStatus = 0;
        m_interruptMask = 0;
        m_interruptControl = 1;
        m_dmaStart.reset();
    }

    uint32_t IopMemory::physicalAddress(uint32_t address) noexcept
    {
        return address & 0x1FFFFFFFu;
    }

    uint8_t IopMemory::read8(uint32_t address) const
    {
        const uint32_t phys = physicalAddress(address);
        if (phys < RamSize)
            return m_ram[phys];
        if (phys >= ScratchBase && phys < ScratchBase + ScratchSize)
            return m_scratch[phys - ScratchBase];
        const uint32_t value = readHardware32(phys & ~3u);
        return static_cast<uint8_t>(value >> ((phys & 3u) * 8u));
    }

    uint16_t IopMemory::read16(uint32_t address) const
    {
        const uint32_t phys = physicalAddress(address);
        if (phys + 1u < RamSize)
        {
            uint16_t value;
            std::memcpy(&value, m_ram.data() + phys, sizeof(value));
            return value;
        }
        return static_cast<uint16_t>(read8(address) | (static_cast<uint16_t>(read8(address + 1u)) << 8u));
    }

    uint32_t IopMemory::read32(uint32_t address) const
    {
        const uint32_t phys = physicalAddress(address);
        if ((phys & 3u) == 0u && phys + 3u < RamSize)
        {
            uint32_t value;
            std::memcpy(&value, m_ram.data() + phys, sizeof(value));
            return value;
        }
        if ((phys & 3u) == 0u && phys >= ScratchBase && phys + 3u < ScratchBase + ScratchSize)
        {
            uint32_t value;
            std::memcpy(&value, m_scratch.data() + (phys - ScratchBase), sizeof(value));
            return value;
        }
        if ((phys & 3u) == 0u && isHardwareAddress(phys))
            return readHardware32(phys);

        return static_cast<uint32_t>(read8(address)) |
               (static_cast<uint32_t>(read8(address + 1u)) << 8u) |
               (static_cast<uint32_t>(read8(address + 2u)) << 16u) |
               (static_cast<uint32_t>(read8(address + 3u)) << 24u);
    }

    void IopMemory::write8(uint32_t address, uint8_t value)
    {
        const uint32_t phys = physicalAddress(address);
        if (phys < RamSize)
        {
            m_ram[phys] = value;
            markOwned(phys, sizeof(value));
            return;
        }
        if (phys >= ScratchBase && phys < ScratchBase + ScratchSize)
        {
            m_scratch[phys - ScratchBase] = value;
            return;
        }
        const uint32_t aligned = phys & ~3u;
        uint32_t current = readHardware32(aligned);
        const uint32_t shift = (phys & 3u) * 8u;
        current = (current & ~(0xFFu << shift)) | (static_cast<uint32_t>(value) << shift);
        writeHardware32(aligned, current);
    }

    void IopMemory::write16(uint32_t address, uint16_t value)
    {
        const uint32_t phys = physicalAddress(address);
        if (phys + 1u < RamSize)
        {
            std::memcpy(m_ram.data() + phys, &value, sizeof(value));
            markOwned(phys, sizeof(value));
            return;
        }
        write8(address, static_cast<uint8_t>(value));
        write8(address + 1u, static_cast<uint8_t>(value >> 8u));
    }

    void IopMemory::write32(uint32_t address, uint32_t value)
    {
        const uint32_t phys = physicalAddress(address);
        if ((phys & 3u) == 0u && phys + 3u < RamSize)
        {
            std::memcpy(m_ram.data() + phys, &value, sizeof(value));
            markOwned(phys, sizeof(value));
            return;
        }
        if ((phys & 3u) == 0u && phys >= ScratchBase && phys + 3u < ScratchBase + ScratchSize)
        {
            std::memcpy(m_scratch.data() + (phys - ScratchBase), &value, sizeof(value));
            return;
        }
        if ((phys & 3u) == 0u)
        {
            writeHardware32(phys, value);
            return;
        }
        write8(address, static_cast<uint8_t>(value));
        write8(address + 1u, static_cast<uint8_t>(value >> 8u));
        write8(address + 2u, static_cast<uint8_t>(value >> 16u));
        write8(address + 3u, static_cast<uint8_t>(value >> 24u));
    }

    bool IopMemory::readRam(uint32_t address, void *destination, size_t size) const
    {
        const uint32_t phys = physicalAddress(address);
        if ((!destination && size != 0u) || phys > RamSize || size > RamSize - phys)
            return false;
        if (size != 0u)
            std::memcpy(destination, m_ram.data() + phys, size);
        return true;
    }

    bool IopMemory::writeRam(uint32_t address, const void *source, size_t size)
    {
        const uint32_t phys = physicalAddress(address);
        if ((!source && size != 0u) || phys > RamSize || size > RamSize - phys)
            return false;
        if (size != 0u)
        {
            std::memcpy(m_ram.data() + phys, source, size);
            markOwned(phys, size);
        }
        return true;
    }

    bool IopMemory::zeroRam(uint32_t address, size_t size)
    {
        const uint32_t phys = physicalAddress(address);
        if (phys > RamSize || size > RamSize - phys)
            return false;
        if (size != 0u)
        {
            std::memset(m_ram.data() + phys, 0, size);
            markOwned(phys, size);
        }
        return true;
    }

    bool IopMemory::ownsRamRange(uint32_t address, size_t size) const
    {
        const uint32_t phys = physicalAddress(address);
        if (phys > RamSize || size > RamSize - phys)
            return false;
        return std::all_of(m_owned.begin() + phys, m_owned.begin() + phys + size,
                           [](uint8_t value)
                           { return value != 0u; });
    }

    void IopMemory::markOwned(uint32_t address, size_t size)
    {
        if (address > RamSize || size > RamSize - address)
            return;
        std::fill(m_owned.begin() + address, m_owned.begin() + address + size, uint8_t{1});
    }

    bool IopMemory::isHardwareAddress(uint32_t address) const
    {
        const uint32_t phys = physicalAddress(address);
        return (phys >= HardwareBase && phys < HardwareEnd) ||
               (phys >= Spu2Base && phys < Spu2End) ||
               (phys >= SifBase && phys < SifEnd);
    }

    uint32_t IopMemory::readHardware32(uint32_t address) const
    {
        const auto value = m_hardware.find(address);
        if (value != m_hardware.end())
            return value->second;
        switch (address)
        {
        case 0x1F801070u:
            return m_interruptStatus;
        case 0x1F801074u:
            return m_interruptMask;
        case 0x1F801078u:
            return m_interruptControl;
        default:
            return 0u;
        }
    }

    void IopMemory::writeHardware32(uint32_t address, uint32_t value)
    {
        switch (address)
        {
        case 0x1F801070u:
            m_interruptStatus &= value;
            return;
        case 0x1F801074u:
            m_interruptMask = value;
            return;
        case 0x1F801078u:
            m_interruptControl = value & 1u;
            return;
        default:
            break;
        }

        m_hardware[address] = value;

        // DIAG (ALLOW_DIAG_ONLY): 其余 IOP DMAC 通道未建模搬运。CHCR 启动位 (1<<24) 置位时按通道
        // 地址去重限流告警；不搬运、不伪造完成中断、不改寄存器语义。通道 CHCR 表见 PS2Tek IOP DMA。
        if ((value & kDmaStart) != 0u && address != kDmaSpu0Chcr && address != kDmaSpu1Chcr)
        {
            static constexpr uint32_t kUnmodeledChcr[] = {
                0x1F801088u, // ch0  MDECin
                0x1F801098u, // ch1  MDECout
                0x1F8010A8u, // ch2  SIF2
                0x1F8010B8u, // ch3  CDVD
                0x1F8010D8u, // ch5  PIO
                0x1F8010E8u, // ch6  OTC
                0x1F801518u, // ch8  DEV9
                0x1F801528u, // ch9  SIF0
                0x1F801538u, // ch10 SIF1
                0x1F801548u, // ch11 SIO2in
                0x1F801558u, // ch12 SIO2out
            };
            int chIdx = -1;
            for (int i = 0; i < static_cast<int>(sizeof(kUnmodeledChcr) / sizeof(kUnmodeledChcr[0])); ++i)
            {
                if (kUnmodeledChcr[i] == address) { chIdx = i; break; }
            }
            if (chIdx >= 0)
            {
                static std::atomic<uint32_t> s_reportedMask{0u};
                const uint32_t bit = 1u << static_cast<uint32_t>(chIdx);
                if ((s_reportedMask.fetch_or(bit, std::memory_order_relaxed) & bit) == 0u)
                    std::fprintf(stderr, "[iop-dma] unmodeled channel CHCR=0x%08X chcr=0x%08X (DIAG only: no transfer, no IRQ)\n", address, value);
            }
            return;
        }

        // 落到这里的只可能是 SPU0/SPU1 且启动位置位；启动位未置位的 SPU 写不触发搬运。
        if ((value & kDmaStart) == 0u)
            return;

        const bool secondCore = address == kDmaSpu1Chcr;
        m_hardware[address] = value & ~kDmaStart;

        const uint32_t statusAddress = 0x1F900344u + (secondCore ? 0x400u : 0u);
        const uint32_t alignedStatus = statusAddress & ~3u;
        const uint32_t shift = (statusAddress & 2u) * 8u;
        uint32_t status = 0u;
        if (const auto current = m_hardware.find(alignedStatus); current != m_hardware.end())
            status = current->second;
        status |= 0x80u << shift;
        m_hardware[alignedStatus] = status;

        const uint32_t blockControlAddress = address - sizeof(uint32_t);
        uint32_t blockControl = 0u;
        if (const auto current = m_hardware.find(blockControlAddress); current != m_hardware.end())
            blockControl = current->second;
        const uint32_t wordsPerBlock = std::max<uint32_t>(blockControl & 0xFFFFu, 1u);
        const uint32_t blockCount = std::max<uint32_t>(blockControl >> 16u, 1u);
        const uint64_t transferWords = static_cast<uint64_t>(wordsPerBlock) * blockCount;
        // HW-B1-06 FIX: SPU0/SPU1 DMA trigger latches the INTC_STAT interrupt bit by bitwise OR
        // (write-zero-clear register, so an OR must be used instead of overwriting).
        const uint32_t dmaIrq = secondCore ? static_cast<uint32_t>(kDmaSpu1Irq)
                                            : static_cast<uint32_t>(kDmaSpu0Irq);
        if (dmaIrq < 32u)
        {
            m_interruptStatus |= (1u << dmaIrq);
        }
        else
        {
            // DIAG (ALLOW_DIAG_ONLY): kDmaSpu0Irq/0x28 = 36/40 均 ≥32，INTC_STAT 为 32 位，OR 锁存被
            // 守卫跳过；MD §4.6 的 INTC 武装对这两路未生效。真实源号（DMAC 完成归 IRQ3/bit3，逐通道标志在
            // DICR；SPU2 中断 IRQ9）必须以运行期 intrman 注册表（RegisterIntrHandler a0）为准，本轮不改
            // 常量、不猜位。dispatch 路径（pendingDmaInterrupts→dispatchInterrupt）不读 INTC 状态字。
            static std::atomic<uint32_t> s_oobReported{0u};
            const uint32_t oobBit = secondCore ? 2u : 1u;
            if ((s_oobReported.fetch_or(oobBit, std::memory_order_relaxed) & oobBit) == 0u)
                std::fprintf(stderr, "[iop-dma] irq %u (0x%02X) >= 32: INTC_STAT latch skipped (MD §4.6 ineffective; real IRQ mapping pending runtime evidence)\n",
                             dmaIrq, dmaIrq);
        }
        // R16 probe: capture the DMA trigger alongside the latched INTC_STAT / INTC_MASK.
        // The 0x24/0x28 configured source numbers are preserved; no bit is guessed or remapped.
        if (r16IopProbeOn())
        {
            const uint32_t intcStat = m_interruptStatus;
            const uint32_t intcMask = m_interruptMask;
            if (secondCore)
            {
                g_r16IopDmaProbe.spu1Trig.fetch_add(1u, std::memory_order_relaxed);
                g_r16IopDmaProbe.spu1Words.fetch_add(static_cast<uint32_t>(transferWords), std::memory_order_relaxed);
                g_r16IopDmaProbe.spu1LastStatus.store(intcStat, std::memory_order_relaxed);
                g_r16IopDmaProbe.spu1LastMask.store(intcMask, std::memory_order_relaxed);
            }
            else
            {
                g_r16IopDmaProbe.spu0Trig.fetch_add(1u, std::memory_order_relaxed);
                g_r16IopDmaProbe.spu0Words.fetch_add(static_cast<uint32_t>(transferWords), std::memory_order_relaxed);
                g_r16IopDmaProbe.spu0LastStatus.store(intcStat, std::memory_order_relaxed);
                g_r16IopDmaProbe.spu0LastMask.store(intcMask, std::memory_order_relaxed);
            }
        }
        m_dmaStart = DmaStart{
            static_cast<int>(dmaIrq),
            std::max<uint64_t>(transferWords * 2u, 64u),
        };
    }

    std::optional<IopMemory::DmaStart> IopMemory::takeDmaStart() noexcept
    {
        std::optional<DmaStart> result = m_dmaStart;
        m_dmaStart.reset();
        return result;
    }

    // R16: dump the gated SPU DMA INTC probe. Gated by PS2X_R16_PROBE=1; prints configured
    // source numbers and the last latched I_STAT / MASK per channel. Does not infer bit mapping.
    extern "C" void ps2x_r16_probe_iop_dump()
    {
        if (!r16IopProbeOn()) return;
        std::fprintf(stderr,
            "[r16-probe] IOP DMA INTC: spu0 trig=%u words=%u last I_STAT=0x%08X MASK=0x%08X (cfg irq=0x24=36); "
            "spu1 trig=%u words=%u last I_STAT=0x%08X MASK=0x%08X (cfg irq=0x28=40)\n",
            g_r16IopDmaProbe.spu0Trig.load(std::memory_order_relaxed),
            g_r16IopDmaProbe.spu0Words.load(std::memory_order_relaxed),
            g_r16IopDmaProbe.spu0LastStatus.load(std::memory_order_relaxed),
            g_r16IopDmaProbe.spu0LastMask.load(std::memory_order_relaxed),
            g_r16IopDmaProbe.spu1Trig.load(std::memory_order_relaxed),
            g_r16IopDmaProbe.spu1Words.load(std::memory_order_relaxed),
            g_r16IopDmaProbe.spu1LastStatus.load(std::memory_order_relaxed),
            g_r16IopDmaProbe.spu1LastMask.load(std::memory_order_relaxed));
    }

    uint32_t IopMemory::allocate(uint32_t size, uint32_t alignment, std::optional<uint32_t> fixed)
    {
        size = alignUp(std::max(size, 1u), 16u);
        alignment = std::max<uint32_t>(alignment, 4u);
        if (fixed)
        {
            const uint32_t address = *fixed;
            if (address < HeapBase || address + size > HeapLimit)
                return 0u;
            for (const auto &block : m_allocations)
                if (address < block.address + block.size && block.address < address + size)
                    return 0u;
            m_allocations.push_back({address, size});
            markOwned(address, size);
            return address;
        }

        uint32_t candidate = alignUp(m_heapCursor, alignment);
        for (;;)
        {
            bool overlap = false;
            for (const auto &block : m_allocations)
            {
                if (candidate < block.address + block.size && block.address < candidate + size)
                {
                    candidate = alignUp(block.address + block.size, alignment);
                    overlap = true;
                    break;
                }
            }
            if (!overlap)
                break;
        }
        if (candidate > HeapLimit || size > HeapLimit - candidate)
            return 0u;
        m_allocations.push_back({candidate, size});
        markOwned(candidate, size);
        m_heapCursor = std::max(m_heapCursor, candidate + size);
        return candidate;
    }

    bool IopMemory::freeAllocation(uint32_t address)
    {
        const auto block = std::find_if(m_allocations.begin(), m_allocations.end(),
                                        [&](const Allocation &candidate)
                                        { return candidate.address == address; });
        if (block == m_allocations.end())
            return false;
        std::fill(m_owned.begin() + block->address,
                  m_owned.begin() + block->address + block->size,
                  uint8_t{0});
        m_allocations.erase(block);
        return true;
    }

    uint32_t IopMemory::maxFreeMemory() const
    {
        return m_heapCursor < HeapLimit ? HeapLimit - m_heapCursor : 0u;
    }

    std::optional<IopMemory::Allocation> IopMemory::allocationContaining(uint32_t address) const
    {
        const auto block = std::find_if(m_allocations.begin(), m_allocations.end(),
                                        [&](const Allocation &candidate)
                                        {
                                            return address >= candidate.address &&
                                                   address < candidate.address + candidate.size;
                                        });
        if (block == m_allocations.end())
            return std::nullopt;
        return *block;
    }

    std::string IopMemory::readString(uint32_t address, size_t limit) const
    {
        std::string result;
        result.reserve(std::min<size_t>(limit, 64u));
        for (size_t i = 0; i < limit; ++i)
        {
            const char ch = static_cast<char>(read8(address + static_cast<uint32_t>(i)));
            if (ch == '\0')
                break;
            result.push_back(ch);
        }
        return result;
    }
}
