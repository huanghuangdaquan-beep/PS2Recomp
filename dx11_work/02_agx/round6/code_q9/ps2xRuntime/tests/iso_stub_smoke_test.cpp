#include "Kernel/Stubs/config_stub_registry.h"
#include "Kernel/Stubs/iso_disc.h"
#include "Kernel/Stubs/runtime_probes.h"

#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <unordered_map>
#include <vector>

namespace
{
    void writeLe16(uint8_t *p, uint16_t v)
    {
        p[0] = static_cast<uint8_t>(v & 0xFFu);
        p[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
    }

    void writeLe32(uint8_t *p, uint32_t v)
    {
        p[0] = static_cast<uint8_t>(v & 0xFFu);
        p[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
        p[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
        p[3] = static_cast<uint8_t>((v >> 24u) & 0xFFu);
    }

    // 构造一个 24 扇区最小合法 ISO9660 镜像：LBN16=PVD, LBN18=RootDir, LBN19=BOOT.BIN;1
    void createMinimalTestIso(const std::filesystem::path &isoPath, const std::vector<uint8_t> &payload)
    {
        constexpr uint32_t kSector = 2048u;
        constexpr uint32_t kTotalSectors = 24u;
        std::vector<uint8_t> img(static_cast<size_t>(kTotalSectors) * kSector, 0u);

        // 1. PVD (LBN 16)
        uint8_t *pvd = img.data() + 16u * kSector;
        pvd[0] = 0x01u;
        std::memcpy(pvd + 1, "CD001", 5);
        pvd[6] = 0x01u;
        std::memcpy(pvd + 40, "PS2X_TEST_DISC                  ", 32);
        writeLe32(pvd + 80, kTotalSectors);
        writeLe16(pvd + 128, static_cast<uint16_t>(kSector));

        // PVD 内根目录记录（偏移 156，长度 34）
        uint8_t *rootRec = pvd + 156;
        rootRec[0] = 34u;
        writeLe32(rootRec + 2, 18u);        // 根目录在 LBN 18
        writeLe32(rootRec + 10, kSector);   // 根目录大小 1 扇区
        rootRec[25] = 0x02u;                // Directory flag
        rootRec[32] = 1u;
        rootRec[33] = 0x00u;

        // 2. 根目录扇区 (LBN 18)：写入单个文件条目 "BOOT.BIN;1" -> LBN 19
        uint8_t *dir = img.data() + 18u * kSector;
        const char *fileName = "BOOT.BIN;1";
        const uint8_t nameLen = static_cast<uint8_t>(std::strlen(fileName));
        const uint8_t recLen = static_cast<uint8_t>(33u + nameLen + ((33u + nameLen) & 1u));
        dir[0] = recLen;
        writeLe32(dir + 2, 19u);
        writeLe32(dir + 10, static_cast<uint32_t>(payload.size()));
        dir[25] = 0x00u; // Regular file
        dir[32] = nameLen;
        std::memcpy(dir + 33, fileName, nameLen);

        // 3. 文件数据扇区 (LBN 19)
        std::memcpy(img.data() + 19u * kSector, payload.data(), payload.size());

        std::ofstream ofs(isoPath, std::ios::binary | std::ios::trunc);
        ofs.write(reinterpret_cast<const char *>(img.data()), static_cast<std::streamsize>(img.size()));
    }
} // namespace

int main()
{
    using namespace ps2_stubs;

    const std::filesystem::path tmpDir = std::filesystem::temp_directory_path();
    const std::filesystem::path isoPath = tmpDir / "ps2x_smoke_test.iso";
    const std::filesystem::path tomlPath = tmpDir / "ps2x_smoke_stubs.toml";

    // === 验收 1：IsoDisc 挂载 -> TOC -> 搜索命中 -> 扇区读入模拟 RDRAM 校验 ===
    std::vector<uint8_t> expectedPayload(512u);
    for (size_t i = 0; i < expectedPayload.size(); ++i)
    {
        expectedPayload[i] = static_cast<uint8_t>((i * 37u + 11u) & 0xFFu);
    }
    createMinimalTestIso(isoPath, expectedPayload);

    IsoDisc &iso = IsoDisc::instance();
    std::string err;
    assert(iso.mount(isoPath, &err));
    assert(iso.isMounted());

    std::array<uint8_t, 1024> toc{};
    assert(iso.fillToc(toc.data()));
    assert(toc[2] == 0xA0u && toc[12] == 0xA1u && toc[22] == 0xA2u);

    IsoFileEntry found{};
    assert(iso.searchFile("cdrom0:\\boot.bin;1", found));
    assert(found.lbn == 19u && found.sizeBytes == expectedPayload.size() && found.sectors == 1u);

    std::vector<uint8_t> simulatedRdram(2048u, 0xCCu);
    assert(iso.readSectors(found.lbn, found.sectors, simulatedRdram.data(), simulatedRdram.size()));
    assert(std::memcmp(simulatedRdram.data(), expectedPayload.data(), expectedPayload.size()) == 0);
    iso.unmount();

    // === 验收 2：TOML 桩表解析 -> 函数表注册 -> missing-target 计数对比 ===
    {
        std::ofstream ofs(tomlPath, std::ios::trunc);
        ofs << "[[stubs]]\n"
            << "name = \"sceCdRead\"\n"
            << "address = 0x00102000\n"
            << "note = \"smoke test cd read\"\n\n"
            << "[[stubs]]\n"
            << "name = \"sceUnknownDummyFn\"\n"
            << "address = 0x00102010\n";
    }

    RuntimeProbes &probes = RuntimeProbes::instance();
    probes.setEnabledForTest(true, true);
    probes.resetCounters();

    std::unordered_map<uint32_t, StubFn> fakeFuncTable;
    auto dispatchSim = [&](uint32_t addr) -> bool {
        if (fakeFuncTable.count(addr) != 0u)
        {
            probes.recordLookupHit();
            return true;
        }
        probes.recordMissingTarget(0x00100000u, addr, 0x00100008u);
        return false;
    };

    // 注册前：调用 0x00102000 记为 missing-target
    assert(!dispatchSim(0x00102000u));
    assert(probes.snapshot().lookupMisses == 1u);

    StubRegisterCallbacks cbs{};
    cbs.hasFunction = [&](uint32_t a) { return fakeFuncTable.count(a) != 0u; };
    cbs.registerFunction = [&](uint32_t a, StubFn fn) { fakeFuncTable[a] = fn; };

    const ConfigStubLoadStats stats = ConfigStubRegistry::instance().loadAndRegisterFile(tomlPath, cbs);
    assert(stats.parseOk && stats.registeredCount == 1u && stats.unmatchedCount == 1u);

    // 注册后：再次调用 0x00102000 命中，lookupHits 递增且 lookupMisses 不再增长
    assert(dispatchSim(0x00102000u));
    const ProbeSnapshot snap = probes.snapshot();
    assert(snap.lookupHits == 1u && snap.lookupMisses == 1u);

    std::error_code ec;
    std::filesystem::remove(isoPath, ec);
    std::filesystem::remove(tomlPath, ec);
    std::cout << "[smoke-test] PASS: IsoDisc + ConfigStubRegistry + RuntimeProbes verified." << std::endl;
    return 0;
}