生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 建立光盘读取层并完善系统配置桩表
[Agent 状态] 实现 IsoDisc 读取层逻辑
[思考] 梳理真机移植方案对接 CD stub 适配层
模型输出:
### 总体结论与阻断根因裁决

当前 clean 树在真机/零售 ELF 路径上 70s 超时且卡死于 `DirectJump 0x100134→0x100134`（`[guest-branch:missing-target]`）、无出帧、无读盘，由**两层正交缺口**叠加导致：

1. **函数地址表层缺口（第一阻断点）**：`Syscalls/Dispatcher.cpp` 仅处理数值型 `syscall` 指令；而 guest ELF 内部的函数调用与入口跳转走 `PS2Runtime` 的**地址→函数表**。clean 树在未静态链接重编译函数表时表槽为空，且缺少外部 config 桩表注册通道，导致入口或库函数地址查表全部命中 `missing-target`。
2. **光盘镜像读取层缺口（第二阻断点）**：`CD.cpp` 已具备流式读取计时状态机（`CdStreamTimingState`）与多参数回退逻辑（`sceCdRead`），但底层仅依赖宿主机 loose 目录索引与伪 LBN（`g_cdFilesByKey` / `g_nextPseudoLbn`），没有 ISO9660 文件系统解析与真实扇区读取层，面对打包在镜像内的文件（如根目录 `SYSTEM.CNF`、数据归档）只能返回失败或零填充。

**落地裁决**：
- 新增独立的 `IsoDisc` 只读镜像层，经由环境变量 `PS2X_ISO_PATH` 显式开启；未设置或打开失败时 100% 回退现有 loose 目录/计时桩行为。
- 新增零依赖 TOML 子集解析器与 `ConfigStubRegistry`，挂接在 `PS2Runtime::loadELF()` 之后、`run()` 之前，经由 `PS2X_STUB_CONFIG`（别名 `PS2X_VM_CONFIG_PATH`）显式开启；未设置时零改动。
- 新增默认关闭的分支与 CD 探针（`PS2X_STUB_PROBE` / `PS2X_CD_PROBE`），在 i3-4170 上对热路径采用单次原子/启动期布尔门控与日志限频，避免拖慢调度器。

---

### ① IsoDisc 层在现有 CD stub 接口上的补齐面

#### 1.1 `CD.h` 全集（42 桩）分类裁决

| 分类 | 涉及 `CD.h` 桩函数 | 处理策略 |
|---|---|---|
| **必须接真实镜像读 / ISO9660 元数据** | `sceCdRead`、`sceCdReadChain`、`sceCdReadIOPm`、`sceCdStRead`、`sceCdSearchFile`、`sceCdLayerSearchFile`、`sceCdGetToc`、`sceCdGetDiskType` | 统一通过底层桥接 `readCdSectors` / `registerCdFile` / `isResolvableCdLbn` 优先走 `IsoDisc`；`sceCdGetToc` 按镜像总扇区填充有效 Lead-Out MSF；`sceCdGetDiskType` 按镜像扇区格式/容量返回 `0x12`(PS2CD) 或 `0x14`(PS2DVD)。 |
| **需要同步镜像边界 / 状态机** | `sceCdInit`、`sceCdSeek`、`sceCdStStart`、`sceCdStSeek`、`sceCdStSeekF`、`sceCdGetReadPos`、`sceCdSync`、`sceCdSyncS`、`sceCdCallback`、`sceCdInitEeCB`、`sceCdBreak`、`sceCdStatus`、`sceCdDiskReady`、`sceCdNcmdDiskReady` | `Seek/StStart` 结合 `IsoDisc::totalSectors()` 校验合法范围；`Callback/InitEeCB` 记录 EE 回调地址并在读完成时安全触发（见 1.3 状态机）；`Sync/SyncS` 查询异步状态机（默认同步完成返回 `0`）。 |
| **保持现有桩时序 / 纯计算即可** | `sceCdGetError`、`sceCdMmode`、`sceCdIntToPos`、`sceCdPosToInt`、`sceCdReadClock`、`sceCdStInit`、`sceCdStPause`、`sceCdStResume`、`sceCdStStat`、`sceCdStStop`、`sceCdStream`、`sceCdPause`、`sceCdStandby`、`sceCdStop`、`sceCdTrayReq`、`sceCdApplyNCmd`、`sceCdChangeThreadPriority`、`sceCdDelayThread`、`sceCdRI`、`sceCdRM` | `CD.cpp` 已有完整计时器/BCD/RTC/流环形缓冲逻辑，无需触碰；`sceCdRI`/`sceCdRM` 维持 `TODO_NAMED`（属硬件 EEPROM/ID 查询，非光盘扇区读）。 |

#### 1.2 与 `CdDebugSnapshot` 及镜像来源选择口径

- **镜像来源优先级**：
  1. 显式设置 `PS2X_ISO_PATH`（非空且文件可读、PVD 校验通过）→ 挂载 `IsoDisc`，所有 `readCdSectors` / `registerCdFile` 优先查 ISO9660。
  2. 未设置 `PS2X_ISO_PATH` 或挂载失败 → 自动回退 `cdRoot` 下的 loose 目录与伪 LBN 索引（现状行为零改动）。
- **与 `CdDebugSnapshot` 关系**：挂载 `IsoDisc` 后，`getCdDebugSnapshot()` 将 `snapshot.cdImage` 指向当前挂载镜像路径，`snapshot.imageSizeBytes` 与 `snapshot.imageSizeValid` 同步自 `IsoDisc`，保留 `cdRoot` / `leafIndexRoot` / `loosePathIndexCount` 反映宿主机回退目录状态，便于对比镜像与 loose 命中情况。

#### 1.3 异步读 / Seek 时序与 EE 线程同步状态机

在无真实 IOP/CDVD 硬件中断的模拟器环境里，若 `sceCdRead` 挂起但无异步完成推进，guest 调用 `sceCdSync(0)`（阻塞等完成）会直接死锁。设计如下可控状态机：

- **状态定义**：`Idle` → `Pending`（仅 `PS2X_CD_ASYNC_MODE=1` 时进入，记录目标 `completeVSyncTick = now + 1`）→ `Completed`（切回 `Idle`，触发已注册的 `sceCdCallback`）→ `Error`（设置 `g_lastCdError`）。
- **默认口径（`PS2X_CD_ASYNC_MODE=0`）**：`sceCdRead` / `sceCdSeek` 同步完成拷贝并立即进入 `Idle`，`sceCdSync(mode)` 恒返回 `0`（不忙）；若 guest 通过 `sceCdCallback(fn)` 注册了回调函数且 `PS2X_CD_INVOKE_CB=1`（默认 `0` 防未重编译回调地址触发 missing-target），则在 `runtime->lookupFunction(cbAddr)` 命中时派发回调（`a0 = cmdCode`），未命中则记录探针日志并安全跳过，绝不卡死。
- **回退判据**：若异步模式下 VSync 超过 120 tick 仍未推进（调度器无 VSync 驱动），`sceCdSync(0)` 强制将状态推进至 `Completed` 并回退同步返回 `0`，避免永久自旋。

#### 1.4 完整文件：`iso_disc.h` 与 `iso_disc.cpp`

=== FILE: src/lib/Kernel/Stubs/iso_disc.h ===
```h
#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ps2_stubs
{

    // ISO9660 目录项元数据（只读，不绑定任何特定游戏结构）
    struct IsoFileEntry
    {
        std::string normalizedPath; // 规范化路径：大写、正斜杠、无前导斜杠、无 ";1" 后缀
        std::string rawName;        // 原始 ISO9660 文件名（含版本后缀）
        uint32_t lbn = 0;           // 起始逻辑块号（2048B 扇区索引）
        uint32_t sizeBytes = 0;     // 文件字节大小
        uint32_t sectors = 0;       // 占用扇区数 ceil(sizeBytes / 2048)
        uint8_t flags = 0;          // ISO9660 File Flags（bit1 = 0x02 表示目录）
    };

    // 光盘几何与格式探测结果
    struct IsoDiscInfo
    {
        std::filesystem::path imagePath;
        uint64_t fileSizeBytes = 0;
        uint32_t sectorStride = 2048;   // 2048 (ISO) 或 2352 (RAW BIN)
        uint32_t userDataOffset = 0;    // 0 (ISO) / 16 (Mode1 RAW) / 24 (Mode2 Form1 RAW)
        uint32_t logicalBlockSize = 2048;
        uint32_t totalSectors = 0;
        uint32_t rootDirLbn = 0;
        uint32_t rootDirSize = 0;
        bool isDvd = true;              // true -> SCECdPS2DVD(0x14), false -> SCECdPS2CD(0x12)
        std::string volumeId;
    };

    // 最小只读 ISO9660 光盘读取层（线程安全，默认未挂载）
    class IsoDisc
    {
    public:
        static constexpr uint32_t kUserSectorSize = 2048u;
        static constexpr uint32_t kRawSectorSize = 2352u;
        static constexpr uint32_t kPvdLbn = 16u;

        static IsoDisc &instance();

        // 显式挂载/卸载镜像；失败时保持未挂载状态并返回 false
        bool mount(const std::filesystem::path &imagePath, std::string *errorOut = nullptr);
        void unmount();

        // 按环境变量 PS2X_ISO_PATH 惰性尝试一次挂载；未设置时直接返回 false（零开销）
        bool tryAutoMountFromEnv();

        bool isMounted() const;
        IsoDiscInfo getInfo() const;

        // ISO9660 路径查找（自动剥离 cdrom0:/cdrom: 前缀与 ;1 后缀，大小写不敏感）
        bool searchFile(std::string_view guestPath, IsoFileEntry &outEntry) const;

        // 按 LBN 读取连续扇区到目标缓冲（自动按用户数据偏移解包 2048B 有效载荷）
        bool readSectors(uint32_t lbn, uint32_t sectorCount, uint8_t *dst, size_t dstBytes) const;

        // 判断 LBN 是否位于合法镜像扇区范围内
        bool isValidLbn(uint32_t lbn) const;

        // 填充标准 1024 字节 PS2 TOC 缓冲（含 Lead-Out MSF）
        bool fillToc(uint8_t *toc1024) const;

        // 调试用：列出已索引文件数量
        size_t indexedFileCount() const;

        // 路径规范化工具（供外部测试与 CD stub 复用）
        static std::string normalizeIsoPath(std::string_view rawPath);

    private:
        IsoDisc() = default;
        ~IsoDisc() = default;
        IsoDisc(const IsoDisc &) = delete;
        IsoDisc &operator=(const IsoDisc &) = delete;

        bool detectSectorLayoutLocked();
        bool parsePrimaryVolumeDescriptorLocked(std::string *errorOut);
        bool indexDirectoryRecursiveLocked(uint32_t dirLbn,
                                           uint32_t dirSizeBytes,
                                           const std::string &prefix,
                                           uint32_t depth);
        bool readRawUserSectorLocked(uint32_t lbn, uint8_t *dst2048) const;

        mutable std::mutex m_mutex;
        mutable std::ifstream m_stream;
        bool m_mounted = false;
        bool m_envAutoMountAttempted = false;
        IsoDiscInfo m_info{};
        std::unordered_map<std::string, IsoFileEntry> m_entriesByPath;
    };

} // namespace ps2_stubs
```
=== END FILE ===

=== FILE: src/lib/Kernel/Stubs/iso_disc.cpp ===
```cpp
#include "iso_disc.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <iostream>

namespace ps2_stubs
{
    namespace
    {
        constexpr uint32_t kMaxIsoDirDepth = 16u;
        constexpr uint32_t kCdMaxSectorsHeuristic = 360000u; // ~737MB 以下且 2352B 扇区视为 CD

        // 跨平台安全读取环境变量（避免 MSVC getenv C4996 告警）
        std::string readEnvVar(const char *name)
        {
#ifdef _WIN32
            char *buf = nullptr;
            size_t len = 0;
            if (_dupenv_s(&buf, &len, name) != 0 || buf == nullptr)
            {
                return {};
            }
            std::string value(buf);
            std::free(buf);
            return value;
#else
            const char *val = std::getenv(name);
            return val != nullptr ? std::string(val) : std::string();
#endif
        }

        uint16_t readLe16(const uint8_t *p)
        {
            return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8u);
        }

        uint32_t readLe32(const uint8_t *p)
        {
            return static_cast<uint32_t>(p[0]) |
                   (static_cast<uint32_t>(p[1]) << 8u) |
                   (static_cast<uint32_t>(p[2]) << 16u) |
                   (static_cast<uint32_t>(p[3]) << 24u);
        }

        uint8_t toBcdByte(uint32_t val)
        {
            const uint32_t clamped = val % 100u;
            return static_cast<uint8_t>(((clamped / 10u) << 4u) | (clamped % 10u));
        }

        std::string trimRightSpaces(std::string_view sv)
        {
            while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\0'))
            {
                sv.remove_suffix(1);
            }
            return std::string(sv);
        }
    } // namespace

    IsoDisc &IsoDisc::instance()
    {
        static IsoDisc g_instance;
        return g_instance;
    }

    std::string IsoDisc::normalizeIsoPath(std::string_view rawPath)
    {
        std::string s(rawPath);
        // 统一斜杠方向为 '/'
        for (char &ch : s)
        {
            if (ch == '\\')
            {
                ch = '/';
            }
            else
            {
                ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            }
        }

        // 剥离常见 PS2 设备前缀（如 CDROM0:, CDROM:, HOST0:）
        const size_t colonPos = s.find(':');
        if (colonPos != std::string::npos)
        {
            s.erase(0, colonPos + 1);
        }

        // 去掉前导斜杠与冗余连续斜杠
        while (!s.empty() && s.front() == '/')
        {
            s.erase(s.begin());
        }

        std::string collapsed;
        collapsed.reserve(s.size());
        bool prevSlash = false;
        for (char ch : s)
        {
            if (ch == '/')
            {
                if (!prevSlash)
                {
                    collapsed.push_back(ch);
                    prevSlash = true;
                }
            }
            else
            {
                collapsed.push_back(ch);
                prevSlash = false;
            }
        }

        // 剥离 ISO9660 版本后缀（例如 ";1"）
        const size_t semiPos = collapsed.find(';');
        if (semiPos != std::string::npos)
        {
            collapsed.erase(semiPos);
        }

        // 去掉尾部多余斜杠
        while (!collapsed.empty() && collapsed.back() == '/')
        {
            collapsed.pop_back();
        }
        return collapsed;
    }

    bool IsoDisc::tryAutoMountFromEnv()
    {
        std::string envPath;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_mounted)
            {
                return true;
            }
            if (m_envAutoMountAttempted)
            {
                return false;
            }
            m_envAutoMountAttempted = true;
            envPath = readEnvVar("PS2X_ISO_PATH");
        }

        if (envPath.empty())
        {
            return false; // 默认关闭：未配置环境变量时不挂载，零改动旧行为
        }

        std::string err;
        if (!mount(std::filesystem::path(envPath), &err))
        {
            std::cerr << "[IsoDisc] auto-mount failed for PS2X_ISO_PATH=\"" << envPath
                      << "\": " << err << " (falling back to legacy CD stub)" << std::endl;
            return false;
        }
        return true;
    }

    bool IsoDisc::mount(const std::filesystem::path &imagePath, std::string *errorOut)
    {
        std::lock_guard<std::mutex> lock(m_mutex);

        m_mounted = false;
        m_entriesByPath.clear();
        m_info = {};
        if (m_stream.is_open())
        {
            m_stream.close();
        }

        std::error_code ec;
        if (!std::filesystem::exists(imagePath, ec) || !std::filesystem::is_regular_file(imagePath, ec))
        {
            if (errorOut)
            {
                *errorOut = "ISO image file does not exist or is not a regular file";
            }
            return false;
        }

        const uint64_t fileSize = std::filesystem::file_size(imagePath, ec);
        if (ec || fileSize < static_cast<uint64_t>(kPvdLbn + 1u) * kUserSectorSize)
        {
            if (errorOut)
            {
                *errorOut = "ISO image file is too small to contain a Primary Volume Descriptor";
            }
            return false;
        }

        m_stream.open(imagePath, std::ios::binary | std::ios::in);
        if (!m_stream.is_open())
        {
            if (errorOut)
            {
                *errorOut = "Failed to open ISO image stream";
            }
            return false;
        }

        m_info.imagePath = imagePath;
        m_info.fileSizeBytes = fileSize;

        // 1. 探测扇区步长与用户数据偏移（2048 ISO / 2352 Mode1 / 2352 Mode2 Form1）
        if (!detectSectorLayoutLocked())
        {
            m_stream.close();
            if (errorOut)
            {
                *errorOut = "Unable to locate valid ISO9660 CD001 Primary Volume Descriptor";
            }
            return false;
        }

        // 2. 解析 PVD 与根目录记录
        if (!parsePrimaryVolumeDescriptorLocked(errorOut))
        {
            m_stream.close();
            return false;
        }

        // 3. 递归建立路径索引表（目录树一般数千项以内，内存占用极低）
        if (!indexDirectoryRecursiveLocked(m_info.rootDirLbn, m_info.rootDirSize, "", 0u))
        {
            m_stream.close();
            m_entriesByPath.clear();
            if (errorOut)
            {
                *errorOut = "Failed to index ISO9660 directory tree";
            }
            return false;
        }

        m_mounted = true;
        std::cerr << "[IsoDisc] Mounted: " << m_info.imagePath.string()
                  << " size=" << m_info.fileSizeBytes
                  << " stride=" << m_info.sectorStride
                  << " sectors=" << m_info.totalSectors
                  << " files=" << m_entriesByPath.size()
                  << " type=" << (m_info.isDvd ? "DVD" : "CD")
                  << std::endl;
        return true;
    }

    void IsoDisc::unmount()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_stream.is_open())
        {
            m_stream.close();
        }
        m_mounted = false;
        m_entriesByPath.clear();
        m_info = {};
    }

    bool IsoDisc::isMounted() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_mounted;
    }

    IsoDiscInfo IsoDisc::getInfo() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_info;
    }

    size_t IsoDisc::indexedFileCount() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_entriesByPath.size();
    }

    bool IsoDisc::detectSectorLayoutLocked()
    {
        struct LayoutCandidate
        {
            uint32_t stride;
            uint32_t offset;
        };

        // 按常见顺序探测：标准 2048 ISO -> 2352 Mode1 -> 2352 Mode2 Form1
        constexpr std::array<LayoutCandidate, 3> kCandidates = {{
            {kUserSectorSize, 0u},
            {kRawSectorSize, 16u},
            {kRawSectorSize, 24u},
        }};

        std::array<uint8_t, 8> header{};
        for (const auto &cand : kCandidates)
        {
            const uint64_t pvdPos = static_cast<uint64_t>(kPvdLbn) * cand.stride + cand.offset;
            if (pvdPos + header.size() > m_info.fileSizeBytes)
            {
                continue;
            }
            m_stream.clear();
            m_stream.seekg(static_cast<std::streamoff>(pvdPos), std::ios::beg);
            if (!m_stream.read(reinterpret_cast<char *>(header.data()), static_cast<std::streamsize>(header.size())))
            {
                continue;
            }
            // ECMA-119 PVD: byte[0]=0x01 (Primary), byte[1..5]="CD001", byte[6]=0x01
            if (header[0] == 0x01u && std::memcmp(header.data() + 1, "CD001", 5) == 0)
            {
                m_info.sectorStride = cand.stride;
                m_info.userDataOffset = cand.offset;
                return true;
            }
        }
        return false;
    }

    bool IsoDisc::readRawUserSectorLocked(uint32_t lbn, uint8_t *dst2048) const
    {
        const uint64_t fileOffset = static_cast<uint64_t>(lbn) * m_info.sectorStride + m_info.userDataOffset;
        if (fileOffset + kUserSectorSize > m_info.fileSizeBytes)
        {
            return false;
        }
        m_stream.clear();
        m_stream.seekg(static_cast<std::streamoff>(fileOffset), std::ios::beg);
        m_stream.read(reinterpret_cast<char *>(dst2048), static_cast<std::streamsize>(kUserSectorSize));
        return m_stream.gcount() == static_cast<std::streamsize>(kUserSectorSize);
    }

    bool IsoDisc::parsePrimaryVolumeDescriptorLocked(std::string *errorOut)
    {
        std::array<uint8_t, kUserSectorSize> pvd{};
        if (!readRawUserSectorLocked(kPvdLbn, pvd.data()))
        {
            if (errorOut)
            {
                *errorOut = "Failed to read PVD sector 16";
            }
            return false;
        }

        if (pvd[0] != 0x01u || std::memcmp(pvd.data() + 1, "CD001", 5) != 0)
        {
            if (errorOut)
            {
                *errorOut = "Invalid PVD signature";
            }
            return false;
        }

        const uint32_t volumeSectors = readLe32(pvd.data() + 80);
        const uint16_t blockSize = readLe16(pvd.data() + 128);
        const uint32_t fileBackedSectors = static_cast<uint32_t>(m_info.fileSizeBytes / m_info.sectorStride);

        m_info.logicalBlockSize = (blockSize == kUserSectorSize) ? blockSize : kUserSectorSize;
        // 取 PVD 声明扇区数与实际文件扇区数的合理有效值，防止截断镜像越界
        m_info.totalSectors = (volumeSectors > 0u) ? std::min(volumeSectors, fileBackedSectors) : fileBackedSectors;
        m_info.volumeId = trimRightSpaces(std::string_view(reinterpret_cast<const char *>(pvd.data() + 40), 32));

        // 根目录记录固定位于 PVD 偏移 156，长度 34 字节
        const uint8_t *rootRec = pvd.data() + 156;
        if (rootRec[0] < 34u)
        {
            if (errorOut)
            {
                *errorOut = "Malformed ISO9660 root directory record";
            }
            return false;
        }
        m_info.rootDirLbn = readLe32(rootRec + 2);
        m_info.rootDirSize = readLe32(rootRec + 10);

        // 根据扇区步长与总容量区分 CD / DVD（不硬编码任何游戏名）
        m_info.isDvd = !(m_info.sectorStride == kRawSectorSize && m_info.totalSectors <= kCdMaxSectorsHeuristic);
        return m_info.rootDirLbn < m_info.totalSectors && m_info.rootDirSize > 0u;
    }

    bool IsoDisc::indexDirectoryRecursiveLocked(uint32_t dirLbn,
                                                uint32_t dirSizeBytes,
                                                const std::string &prefix,
                                                uint32_t depth)
    {
        if (depth > kMaxIsoDirDepth || dirSizeBytes == 0u)
        {
            return true;
        }

        const uint32_t dirSectors = (dirSizeBytes + kUserSectorSize - 1u) / kUserSectorSize;
        std::vector<uint8_t> dirBuf(static_cast<size_t>(dirSectors) * kUserSectorSize);
        for (uint32_t s = 0; s < dirSectors; ++s)
        {
            if (!readRawUserSectorLocked(dirLbn + s, dirBuf.data() + static_cast<size_t>(s) * kUserSectorSize))
            {
                return false;
            }
        }

        size_t pos = 0;
        const size_t limit = std::min<size_t>(dirSizeBytes, dirBuf.size());
        while (pos < limit)
        {
            const uint8_t recLen = dirBuf[pos];
            if (recLen == 0u)
            {
                // ECMA-119：记录长度为 0 表示当前扇区剩余字节为填充，跳到下一 2048B 扇区起点
                const size_t nextSector = ((pos / kUserSectorSize) + 1u) * kUserSectorSize;
                if (nextSector >= limit)
                {
                    break;
                }
                pos = nextSector;
                continue;
            }

            if (recLen < 33u || pos + recLen > limit)
            {
                break;
            }

            const uint8_t *rec = dirBuf.data() + pos;
            const uint32_t extentLbn = readLe32(rec + 2);
            const uint32_t dataLen = readLe32(rec + 10);
            const uint8_t flags = rec[25];
            const uint8_t nameLen = rec[32];

            if (33u + nameLen <= recLen && nameLen > 0u)
            {
                const bool isDot = (nameLen == 1u && (rec[33] == 0x00u || rec[33] == 0x01u));
                if (!isDot)
                {
                    std::string rawName(reinterpret_cast<const char *>(rec + 33), nameLen);
                    std::string fullPath = prefix.empty() ? rawName : (prefix + "/" + rawName);
                    std::string normPath = normalizeIsoPath(fullPath);

                    if (!normPath.empty())
                    {
                        IsoFileEntry entry{};
                        entry.normalizedPath = normPath;
                        entry.rawName = rawName;
                        entry.lbn = extentLbn;
                        entry.sizeBytes = dataLen;
                        entry.sectors = (dataLen + kUserSectorSize - 1u) / kUserSectorSize;
                        entry.flags = flags;
                        m_entriesByPath[normPath] = entry;

                        if ((flags & 0x02u) != 0u && extentLbn != dirLbn)
                        {
                            indexDirectoryRecursiveLocked(extentLbn, dataLen, normPath, depth + 1u);
                        }
                    }
                }
            }

            pos += recLen;
        }
        return true;
    }

    bool IsoDisc::searchFile(std::string_view guestPath, IsoFileEntry &outEntry) const
    {
        const std::string key = normalizeIsoPath(guestPath);
        if (key.empty())
        {
            return false;
        }

        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_mounted)
        {
            return false;
        }

        const auto it = m_entriesByPath.find(key);
        if (it == m_entriesByPath.end())
        {
            return false;
        }
        outEntry = it->second;
        return true;
    }

    bool IsoDisc::isValidLbn(uint32_t lbn) const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_mounted && lbn < m_info.totalSectors;
    }

    bool IsoDisc::readSectors(uint32_t lbn, uint32_t sectorCount, uint8_t *dst, size_t dstBytes) const
    {
        if (dst == nullptr || sectorCount == 0u || dstBytes == 0u)
        {
            return true;
        }

        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_mounted || lbn >= m_info.totalSectors)
        {
            return false;
        }

        // 逐扇区解包拷贝到 RDRAM，自动兼容 2048B 与 2352B 镜像，并在尾部不足整扇区时裁剪
        std::array<uint8_t, kUserSectorSize> scratch{};
        size_t written = 0;
        for (uint32_t i = 0; i < sectorCount && written < dstBytes; ++i)
        {
            const uint32_t curLbn = lbn + i;
            if (curLbn >= m_info.totalSectors)
            {
                // 超出镜像尾部的剩余字节零填充，避免留脏数据
                std::memset(dst + written, 0, dstBytes - written);
                return false;
            }
            if (!readRawUserSectorLocked(curLbn, scratch.data()))
            {
                return false;
            }
            const size_t chunk = std::min<size_t>(kUserSectorSize, dstBytes - written);
            std::memcpy(dst + written, scratch.data(), chunk);
            written += chunk;
        }
        return true;
    }

    bool IsoDisc::fillToc(uint8_t *toc1024) const
    {
        if (toc1024 == nullptr)
        {
            return false;
        }
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_mounted)
        {
            return false;
        }

        std::memset(toc1024, 0, 1024);
        // 计算 Lead-Out MSF（LSN + 150 pregap，75 扇区/秒）
        const uint32_t leadOut = m_info.totalSectors + 150u;
        const uint32_t minutes = leadOut / (60u * 75u);
        const uint32_t seconds = (leadOut / 75u) % 60u;
        const uint32_t frames = leadOut % 75u;

        // 标准 PS2 CD/DVD TOC 头部项（A0 首轨=1, A1 末轨=1, A2 Lead-Out MSF）
        // Entry 0 (A0): first track = 1, disc type
        toc1024[0] = 0x41u;
        toc1024[2] = 0xA0u;
        toc1024[7] = 0x01u;
        toc1024[8] = m_info.isDvd ? 0x00u : 0x20u;
        // Entry 1 (A1): last track = 1
        toc1024[10] = 0x41u;
        toc1024[12] = 0xA1u;
        toc1024[17] = 0x01u;
        // Entry 2 (A2): lead-out MSF (BCD)
        toc1024[20] = 0x41u;
        toc1024[22] = 0xA2u;
        toc1024[27] = toBcdByte(minutes);
        toc1024[28] = toBcdByte(seconds);
        toc1024[29] = toBcdByte(frames);
        // Entry 3 (Track 1): start at 00:02:00
        toc1024[30] = 0x41u;
        toc1024[32] = 0x01u;
        toc1024[37] = 0x00u;
        toc1024[38] = 0x02u;
        toc1024[39] = 0x00u;
        return true;
    }

} // namespace ps2_stubs
```
=== END FILE ===

#### 1.5 函数级补丁：`CD.cpp` 与底层桥接落点

**落点 1**：`ps2xRuntime/src/lib/Kernel/Stubs/CD.cpp` 顶部 `#include` 区域与匿名命名空间（新增 `iso_disc.h`、`runtime_probes.h` 引用及 CD 异步状态机与回调门控）。

```cpp
// 插入位置：CD.cpp 第 4 行 `#include "runtime/ee_scheduler.h"` 之后
#include "iso_disc.h"
#include "runtime_probes.h"
```

```cpp
// 插入位置：CD.cpp 匿名命名空间内，`CdStreamTimingState g_cdStreamTiming;` 之后
        enum class CdAsyncPhase : uint8_t
        {
            Idle = 0,
            Pending = 1,
            Completed = 2,
            Error = 3
        };

        struct CdAsyncState
        {
            CdAsyncPhase phase = CdAsyncPhase::Idle;
            uint32_t eeCallbackAddr = 0u;      // sceCdCallback 注册的回调地址
            uint32_t lastCommandCode = 0u;     // 1=Read, 4=Seek 等
            uint64_t completeVSyncTick = 0u;   // 异步模式下预计完成 tick
            uint32_t syncPollCount = 0u;       // 防止无 VSync 时永久阻塞的兜底计数
        };

        CdAsyncState g_cdAsyncState{};

        bool isCdAsyncModeEnabled()
        {
            static const bool enabled = []() -> bool {
#ifdef _WIN32
                char *v = nullptr;
                size_t len = 0;
                if (_dupenv_s(&v, &len, "PS2X_CD_ASYNC_MODE") != 0 || v == nullptr)
                    return false;
                bool ok = (v[0] == '1' || v[0] == 't' || v[0] == 'T');
                std::free(v);
                return ok;
#else
                const char *v = std::getenv("PS2X_CD_ASYNC_MODE");
                return v != nullptr && (v[0] == '1' || v[0] == 't' || v[0] == 'T');
#endif
            }();
            return enabled;
        }

        // 在安全前提下派发 sceCdCallback（默认关，仅当 PS2X_CD_INVOKE_CB=1 且目标函数存在时执行）
        void maybeDispatchCdCallback(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, uint32_t cmdCode)
        {
            static const bool invokeCb = []() -> bool {
#ifdef _WIN32
                char *v = nullptr;
                size_t len = 0;
                if (_dupenv_s(&v, &len, "PS2X_CD_INVOKE_CB") != 0 || v == nullptr)
                    return false;
                bool ok = (v[0] == '1');
                std::free(v);
                return ok;
#else
                const char *v = std::getenv("PS2X_CD_INVOKE_CB");
                return v != nullptr && v[0] == '1';
#endif
            }();

            if (!invokeCb || g_cdAsyncState.eeCallbackAddr == 0u || runtime == nullptr || ctx == nullptr)
            {
                return;
            }
            // 仅在函数表实际命中时调用，避免未注册回调地址导致递归 missing-target
            if (auto fn = runtime->lookupFunction(g_cdAsyncState.eeCallbackAddr))
            {
                const uint32_t savedA0 = getRegU32(ctx, 4);
                const uint32_t savedV0 = getRegU32(ctx, 2);
                ctx->r[4] = _mm_set_epi32(0, 0, 0, static_cast<int32_t>(cmdCode));
                fn(rdram, ctx, runtime);
                ctx->r[4] = _mm_set_epi32(0, 0, 0, static_cast<int32_t>(savedA0));
                ctx->r[2] = _mm_set_epi32(0, 0, 0, static_cast<int32_t>(savedV0));
            }
        }

        // 统一扇区读入口：优先 IsoDisc（仅在显式挂载时），否则回退既有 readCdSectors
        bool readCdSectorsUnified(uint32_t lbn, uint32_t sectors, uint8_t *dst, size_t bytes, const char **sourceOut = nullptr)
        {
            IsoDisc &iso = IsoDisc::instance();
            iso.tryAutoMountFromEnv();
            if (iso.isMounted())
            {
                if (sourceOut)
                    *sourceOut = "iso";
                return iso.readSectors(lbn, sectors, dst, bytes);
            }
            if (sourceOut)
                *sourceOut = "loose";
            return readCdSectors(lbn, sectors, dst, bytes);
        }

        bool isResolvableCdLbnUnified(uint32_t lbn)
        {
            IsoDisc &iso = IsoDisc::instance();
            iso.tryAutoMountFromEnv();
            if (iso.isMounted())
            {
                return iso.isValidLbn(lbn);
            }
            return isResolvableCdLbn(lbn);
        }
```

**落点 2**：`ps2xRuntime/src/lib/Kernel/Stubs/CD.cpp` 替换 `getCdDebugSnapshot`、`sceCdSync`、`sceCdCallback`、`sceCdGetDiskType`、`sceCdGetToc`、`sceCdSearchFile`、`sceCdRead`（其中 `sceCdRead` 与 `sceCdSearchFile` 均接入 `IsoDisc` 与探针，未挂载时完全保持原行为）：

```cpp
// 替换位置：CD.cpp 中 `getCdDebugSnapshot()`、`sceCdSync()`、`sceCdCallback()`、`sceCdGetDiskType()`、`sceCdGetToc()`
    CdDebugSnapshot getCdDebugSnapshot()
    {
        CdDebugSnapshot snapshot{};
        snapshot.initialized = g_cdInitialized;
        snapshot.lastError = g_lastCdError;
        snapshot.mode = g_cdMode;
        snapshot.streamingLbn = g_cdStreamingLbn;
        snapshot.streamingEndLbn = g_cdStreamingEndLbn;
        snapshot.nextPseudoLbn = g_nextPseudoLbn;
        snapshot.imageSizeBytes = g_cdImageSizeBytes;
        snapshot.imageSizeValid = g_cdImageSizeValid;
        snapshot.cdRoot = getCdRootPath();
        snapshot.cdImage = getCdImagePath();
        snapshot.imageSizePath = g_cdImageSizePath;
        snapshot.leafIndexRoot = g_cdLeafIndexRoot;
        snapshot.leafIndexBuilt = g_cdLeafIndexBuilt;
        snapshot.leafIndexCount = g_cdLeafIndex.size();
        snapshot.loosePathIndexCount = g_cdLoosePathIndex.size();

        // 若 IsoDisc 已挂载，同步镜像元数据到调试快照，不破坏 loose 索引字段
        IsoDisc &iso = IsoDisc::instance();
        if (iso.isMounted())
        {
            const IsoDiscInfo info = iso.getInfo();
            snapshot.cdImage = info.imagePath;
            snapshot.imageSizePath = info.imagePath;
            snapshot.imageSizeBytes = info.fileSizeBytes;
            snapshot.imageSizeValid = true;
        }

        snapshot.files.reserve(g_cdFilesByKey.size());
        for (const auto &[key, entry] : g_cdFilesByKey)
        {
            CdDebugFileEntry row{};
            row.key = key;
            row.hostPath = entry.hostPath;
            row.sizeBytes = entry.sizeBytes;
            row.baseLbn = entry.baseLbn;
            row.sectors = entry.sectors;
            snapshot.files.push_back(std::move(row));
        }
        std::sort(snapshot.files.begin(), snapshot.files.end(), [](const CdDebugFileEntry &a, const CdDebugFileEntry &b)
                  { return a.baseLbn < b.baseLbn; });
        return snapshot;
    }

    void sceCdSync(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t mode = getRegU32(ctx, 4); // 0=阻塞等待, 1=非阻塞查询
        if (!isCdAsyncModeEnabled() || g_cdAsyncState.phase != CdAsyncPhase::Pending)
        {
            setReturnS32(ctx, 0); // 0 = completed/not busy
            return;
        }

        const uint64_t now = currentCdStreamTick(runtime);
        ++g_cdAsyncState.syncPollCount;
        // 到达完成 tick 或阻塞轮询超阈值（防无 VSync 死锁）时强制推进完成
        if (now >= g_cdAsyncState.completeVSyncTick || (mode == 0u && g_cdAsyncState.syncPollCount >= 120u))
        {
            g_cdAsyncState.phase = CdAsyncPhase::Idle;
            g_cdAsyncState.syncPollCount = 0u;
            maybeDispatchCdCallback(rdram, ctx, runtime, g_cdAsyncState.lastCommandCode);
            setReturnS32(ctx, 0);
            return;
        }
        setReturnS32(ctx, 1); // 1 = busy
    }

    void sceCdCallback(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t prev = g_cdAsyncState.eeCallbackAddr;
        g_cdAsyncState.eeCallbackAddr = getRegU32(ctx, 4);
        setReturnU32(ctx, prev);
    }

    void sceCdGetDiskType(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        IsoDisc &iso = IsoDisc::instance();
        iso.tryAutoMountFromEnv();
        if (iso.isMounted())
        {
            // SCECdPS2DVD=0x14, SCECdPS2CD=0x12
            setReturnS32(ctx, iso.getInfo().isDvd ? 0x14 : 0x12);
            return;
        }
        setReturnS32(ctx, 0x14);
    }

    void sceCdGetToc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t tocAddr = getRegU32(ctx, 4);
        if (uint8_t *toc = getMemPtr(rdram, tocAddr))
        {
            IsoDisc &iso = IsoDisc::instance();
            iso.tryAutoMountFromEnv();
            if (!iso.isMounted() || !iso.fillToc(toc))
            {
                std::memset(toc, 0, 1024);
            }
        }
        RuntimeProbes::instance().recordCdOp("sceCdGetToc", 0u, 0u, tocAddr,
                                             IsoDisc::instance().isMounted() ? "iso" : "stub-zero", 1, g_lastCdError);
        setReturnS32(ctx, 1);
    }
```

**落点 3**：`ps2xRuntime/src/lib/Kernel/Stubs/CD.cpp` 中 `sceCdRead` 与 `sceCdSearchFile` 的接入替换点：
- 在 `sceCdRead` 中，将 `tryRead` 内的 `readCdSectors(...)` 替换为 `readCdSectorsUnified(args.lbn, args.sectors, rdram + offset, bytes, &sourceTag)`，将 `isResolvableCdLbn(...)` 替换为 `isResolvableCdLbnUnified(...)`；在返回前记录探针 `RuntimeProbes::instance().recordCdOp("sceCdRead", selected.lbn, selected.sectors, selected.buf, ok ? sourceTag : "zero-fallback", ok ? 1 : 0, g_lastCdError)`，并在 `ok` 分支按 `isCdAsyncModeEnabled()` 更新 `g_cdAsyncState` 或调用 `maybeDispatchCdCallback`。
- 在 `sceCdSearchFile` 中，在 `bool found = registerCdFile(path, entry);` 之前插入 IsoDisc 优先查找：

```cpp
// 插入位置：CD.cpp `sceCdSearchFile()` 中 `CdFileEntry entry;` 之后、`bool found = registerCdFile(path, entry);` 之前
        bool found = false;
        const char *searchSource = "loose";
        IsoDisc &iso = IsoDisc::instance();
        iso.tryAutoMountFromEnv();
        if (iso.isMounted())
        {
            IsoFileEntry isoEntry{};
            if (iso.searchFile(path, isoEntry))
            {
                entry.hostPath = iso.getInfo().imagePath;
                entry.baseLbn = isoEntry.lbn;
                entry.sizeBytes = isoEntry.sizeBytes;
                entry.sectors = isoEntry.sectors;
                found = true;
                searchSource = "iso";
            }
        }
        if (!found)
        {
            found = registerCdFile(path, entry);
        }
        RuntimeProbes::instance().recordCdOp("sceCdSearchFile", found ? entry.baseLbn : 0u,
                                             found ? entry.sectors : 0u, fileAddr,
                                             found ? searchSource : "miss", found ? 1 : 0, g_lastCdError);
```

- 同理，将 `sceCdReadChain`、`sceCdReadIOPm`、`continueCdStRead` 内的 `readCdSectors(...)` 统一替换为 `readCdSectorsUnified(...)`，即可在不改动原有流式缓冲算法的前提下全线打通真实 ISO 读盘。

---

### ② config 桩表注册格式与既有范例

#### 2.1 既有范例对照与挂接层裁决

- **既有数值 syscall 层（`Syscalls/Dispatcher.cpp`）**：以 `switch (syscallNumber)` 分发 `0x01..0x85`，并先走 `dispatchSyscallOverride`。所有 handler 统一签名 `void fn(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)`。
- **既有地址函数表层（`PS2Runtime`）**：保存 `uint32_t guestAddress → PS2Function` 映射（静态重编译表 `g_ps2RecompiledFunctionTableBase/End` + 运行期动态注册表）。
- **挂接层裁决**：config 桩表必须挂在 **`PS2Runtime` 地址函数表层**（`loadELF()` 成功之后、`run()` 启动之前），**不挂在 `Dispatcher.cpp`**。原因是配置桩表把特定 ELF 内的 SDK 库函数地址（如 `sceCdRead`、`sceSifSendCmd` 在该 ELF 中的虚拟地址）绑定到宿主机 C++ 桩函数，用于拦截 `jal`/`DirectJump` 并在查表阶段消除 `missing-target`。
- **TOML 解析依赖**：clean 树未默认引入 `toml++`。为了避免给 Windows MSVC/CMake 带来额外依赖风险，在 `config_stub_registry.cpp` 内置一个 ~180 行的**零依赖 TOML 子集解析器**，兼容常见两种配置风格：
  1. 表数组：`[[stubs]]`（含 `name`、`address`/`addr`、`signature`、`note`、`override`）
  2. 简写映射节：`[stubs]` 下 `sceCdRead = 0x00123450` 或 `0x00123450 = "sceCdRead"`

#### 2.2 新增配置项与环境变量表（默认全关，零改动旧行为）

| 环境变量名 | 别名 / 配置字段 | 默认值 | 生效范围与读取落点 | 回滚方式 |
|---|---|---|---|---|
| `PS2X_STUB_CONFIG` | `PS2X_VM_CONFIG_PATH`（次优先） | `""`（空，关闭） | `PS2Runtime::loadELF()` 末尾调用 `ConfigStubRegistry::loadAndRegisterFromEnv()` | 清空环境变量或设为 `""`，即完全不加载配置桩表 |
| `PS2X_ISO_PATH` | 无 | `""`（空，关闭） | `IsoDisc::tryAutoMountFromEnv()`（首次 CD 调用或 `loadELF()` 后） | 清空环境变量，自动回退 loose 目录与伪 LBN 桩 |
| `PS2X_CD_ASYNC_MODE` | 无 | `0`（同步即时完成） | `CD.cpp::isCdAsyncModeEnabled()` | 设为 `0` 或取消设置 |
| `PS2X_CD_INVOKE_CB` | 无 | `0`（不自动派发 EE 回调） | `CD.cpp::maybeDispatchCdCallback()` | 设为 `0` 或取消设置 |
| `PS2X_STUB_PROBE` | 无 | `0`（关闭） | `RuntimeProbes::initFromEnv()` | 设为 `0` 或取消设置 |
| `PS2X_CD_PROBE` | 无 | `0`（关闭） | `RuntimeProbes::initFromEnv()` | 设为 `0` 或取消设置 |

#### 2.3 桩表条目结构、注册顺序与 missing-target 兜底

- **注册顺序**：
  1. 构建内置 C++ 符号目录（`stubName → PS2Function`），涵盖 `CD.h` 全部已知桩及可扩展的 `SIF/Kernel` 桩。
  2. 若二进制已链接静态重编译函数表，先保留原有表项。
  3. 仅当设置了 `PS2X_STUB_CONFIG` 或 `PS2X_VM_CONFIG_PATH` 时解析 TOML：
     - 地址对齐校验（4 字节对齐、落在有效用户态地址空间）。
     - 若该地址已有注册函数且配置项 `override == false`（默认），跳过以免覆盖已编译函数。
     - 按 `name` 查内置 C++ 符号目录：命中则注册到 `PS2Runtime`，`registeredCount++`；未命中则记入 `unmatchedCount`（默认跳过不覆盖，避免把真实指令覆盖成空桩；仅当条目显式设 `bind_unmatched_noop = true` 时才绑定带日志的兜底桩返回 `0`）。

#### 2.4 完整文件：`config_stub_registry.h` 与 `config_stub_registry.cpp`

=== FILE: src/lib/Kernel/Stubs/config_stub_registry.h ===
```h
#pragma once

#include "ps2_stubs.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace ps2_stubs
{
    using StubFn = void (*)(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);

    // 单条配置桩表项（通用结构，不含任何特定游戏硬编码）
    struct ConfigStubEntry
    {
        std::string name;              // 桩符号名（如 "sceCdRead"）
        uint32_t address = 0u;         // Guest EE 虚拟地址（4 字节对齐）
        std::string signature;         // 可选：参数/返回值签名备注
        std::string note;              // 可选：来源/版本说明
        bool overrideExisting = false; // 默认不覆盖已有静态重编译函数
        bool bindUnmatchedNoop = false;// 未匹配内置桩时是否绑定诊断兜底空桩（默认 false）
    };

    // 桩表加载与注册统计结果
    struct ConfigStubLoadStats
    {
        bool configProvided = false;
        bool parseOk = false;
        std::filesystem::path configPath;
        size_t totalEntries = 0;
        size_t registeredCount = 0;
        size_t unmatchedCount = 0;
        size_t skippedExistingCount = 0;
        size_t invalidEntryCount = 0;
        std::vector<std::string> unmatchedSampleNames;
    };

    // 运行期函数表写入回调（解耦具体 PS2Runtime 内部容器实现）
    struct StubRegisterCallbacks
    {
        std::function<bool(uint32_t addr)> hasFunction;
        std::function<void(uint32_t addr, StubFn fn)> registerFunction;
    };

    class ConfigStubRegistry
    {
    public:
        static ConfigStubRegistry &instance();

        // 解析 TOML 子集文件到条目列表（零外部依赖）
        static bool parseTomlFile(const std::filesystem::path &path,
                                  std::vector<ConfigStubEntry> &outEntries,
                                  std::string *errorOut = nullptr);

        // 查询内置符号表（包含 CD.h 全集及可扩展内核桩）
        StubFn resolveBuiltinStub(const std::string &name) const;

        // 允许其他模块（如 SIF/Pad/Audio）在启动期追加内置桩符号
        void registerBuiltinSymbol(const std::string &name, StubFn fn);

        // 从显式路径加载并注册到运行时函数表
        ConfigStubLoadStats loadAndRegisterFile(const std::filesystem::path &path,
                                                const StubRegisterCallbacks &callbacks);

        // 读取环境变量 PS2X_STUB_CONFIG（或别名 PS2X_VM_CONFIG_PATH）；未设置则返回 configProvided=false
        ConfigStubLoadStats loadAndRegisterFromEnv(const StubRegisterCallbacks &callbacks);

        // 获取最近一次加载统计
        ConfigStubLoadStats lastStats() const;

    private:
        ConfigStubRegistry();
        void initDefaultBuiltinSymbols();

        std::unordered_map<std::string, StubFn> m_builtinSymbols;
        ConfigStubLoadStats m_lastStats{};
    };

} // namespace ps2_stubs
```
=== END FILE ===

=== FILE: src/lib/Kernel/Stubs/config_stub_registry.cpp ===
```cpp
#include "config_stub_registry.h"
#include "CD.h"
#include "runtime_probes.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>

namespace ps2_stubs
{
    namespace
    {
        std::string readEnvVar(const char *name)
        {
#ifdef _WIN32
            char *buf = nullptr;
            size_t len = 0;
            if (_dupenv_s(&buf, &len, name) != 0 || buf == nullptr)
            {
                return {};
            }
            std::string value(buf);
            std::free(buf);
            return value;
#else
            const char *val = std::getenv(name);
            return val != nullptr ? std::string(val) : std::string();
#endif
        }

        std::string trim(std::string_view sv)
        {
            size_t start = 0;
            while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start])))
            {
                ++start;
            }
            size_t end = sv.size();
            while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1])))
            {
                --end;
            }
            return std::string(sv.substr(start, end - start));
        }

        // 剥离行尾 '#' 注释（保留引号内的 '#'）
        std::string stripTomlComment(std::string_view line)
        {
            bool inDouble = false;
            bool inSingle = false;
            for (size_t i = 0; i < line.size(); ++i)
            {
                const char c = line[i];
                if (c == '"' && !inSingle)
                {
                    inDouble = !inDouble;
                }
                else if (c == '\'' && !inDouble)
                {
                    inSingle = !inSingle;
                }
                else if (c == '#' && !inDouble && !inSingle)
                {
                    return std::string(line.substr(0, i));
                }
            }
            return std::string(line);
        }

        std::string unquote(std::string_view sv)
        {
            std::string s = trim(sv);
            if (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') ||
                                  (s.front() == '\'' && s.back() == '\'')))
            {
                return s.substr(1, s.size() - 2);
            }
            return s;
        }

        bool parseU32(std::string_view sv, uint32_t &out)
        {
            std::string s = unquote(sv);
            if (s.empty())
            {
                return false;
            }
            try
            {
                size_t idx = 0;
                const unsigned long val = std::stoul(s, &idx, 0); // 自动支持 0x 十六进制与十进制
                if (idx != s.size() || val > 0xFFFFFFFFul)
                {
                    return false;
                }
                out = static_cast<uint32_t>(val);
                return true;
            }
            catch (...)
            {
                return false;
            }
        }

        bool parseBool(std::string_view sv)
        {
            std::string s = unquote(sv);
            std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return s == "true" || s == "1" || s == "yes";
        }

        // 仅在条目显式声明 bind_unmatched_noop=true 时绑定的安全诊断兜底桩
        void unmatchedConfigStubFallback(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            (void)rdram;
            (void)runtime;
            if (ctx != nullptr)
            {
                RuntimeProbes::instance().recordMissingTarget(ctx->pc, ctx->pc, 0u);
                // 返回 0 避免死循环，同时不伪造成功句柄
                ctx->r[2] = _mm_setzero_si128();
            }
        }
    } // namespace

    ConfigStubRegistry &ConfigStubRegistry::instance()
    {
        static ConfigStubRegistry g_registry;
        return g_registry;
    }

    ConfigStubRegistry::ConfigStubRegistry()
    {
        initDefaultBuiltinSymbols();
    }

    void ConfigStubRegistry::initDefaultBuiltinSymbols()
    {
        // 注册 CD.h 全集已知桩符号，供配置表按名称精确解析
        registerBuiltinSymbol("sceCdRead", &sceCdRead);
        registerBuiltinSymbol("sceCdSync", &sceCdSync);
        registerBuiltinSymbol("sceCdGetError", &sceCdGetError);
        registerBuiltinSymbol("sceCdRI", &sceCdRI);
        registerBuiltinSymbol("sceCdRM", &sceCdRM);
        registerBuiltinSymbol("sceCdApplyNCmd", &sceCdApplyNCmd);
        registerBuiltinSymbol("sceCdBreak", &sceCdBreak);
        registerBuiltinSymbol("sceCdCallback", &sceCdCallback);
        registerBuiltinSymbol("sceCdChangeThreadPriority", &sceCdChangeThreadPriority);
        registerBuiltinSymbol("sceCdDelayThread", &sceCdDelayThread);
        registerBuiltinSymbol("sceCdDiskReady", &sceCdDiskReady);
        registerBuiltinSymbol("sceCdGetDiskType", &sceCdGetDiskType);
        registerBuiltinSymbol("sceCdGetReadPos", &sceCdGetReadPos);
        registerBuiltinSymbol("sceCdGetToc", &sceCdGetToc);
        registerBuiltinSymbol("sceCdInit", &sceCdInit);
        registerBuiltinSymbol("sceCdInitEeCB", &sceCdInitEeCB);
        registerBuiltinSymbol("sceCdIntToPos", &sceCdIntToPos);
        registerBuiltinSymbol("sceCdLayerSearchFile", &sceCdLayerSearchFile);
        registerBuiltinSymbol("sceCdMmode", &sceCdMmode);
        registerBuiltinSymbol("sceCdNcmdDiskReady", &sceCdNcmdDiskReady);
        registerBuiltinSymbol("sceCdPause", &sceCdPause);
        registerBuiltinSymbol("sceCdPosToInt", &sceCdPosToInt);
        registerBuiltinSymbol("sceCdReadChain", &sceCdReadChain);
        registerBuiltinSymbol("sceCdReadClock", &sceCdReadClock);
        registerBuiltinSymbol("sceCdReadIOPm", &sceCdReadIOPm);
        registerBuiltinSymbol("sceCdSearchFile", &sceCdSearchFile);
        registerBuiltinSymbol("sceCdSeek", &sceCdSeek);
        registerBuiltinSymbol("sceCdStandby", &sceCdStandby);
        registerBuiltinSymbol("sceCdStatus", &sceCdStatus);
        registerBuiltinSymbol("sceCdStInit", &sceCdStInit);
        registerBuiltinSymbol("sceCdStop", &sceCdStop);
        registerBuiltinSymbol("sceCdStPause", &sceCdStPause);
        registerBuiltinSymbol("sceCdStRead", &sceCdStRead);
        registerBuiltinSymbol("sceCdStream", &sceCdStream);
        registerBuiltinSymbol("sceCdStResume", &sceCdStResume);
        registerBuiltinSymbol("sceCdStSeek", &sceCdStSeek);
        registerBuiltinSymbol("sceCdStSeekF", &sceCdStSeekF);
        registerBuiltinSymbol("sceCdStStart", &sceCdStStart);
        registerBuiltinSymbol("sceCdStStat", &sceCdStStat);
        registerBuiltinSymbol("sceCdStStop", &sceCdStStop);
        registerBuiltinSymbol("sceCdSyncS", &sceCdSyncS);
        registerBuiltinSymbol("sceCdTrayReq", &sceCdTrayReq);
    }

    void ConfigStubRegistry::registerBuiltinSymbol(const std::string &name, StubFn fn)
    {
        if (!name.empty() && fn != nullptr)
        {
            m_builtinSymbols[name] = fn;
        }
    }

    StubFn ConfigStubRegistry::resolveBuiltinStub(const std::string &name) const
    {
        const auto it = m_builtinSymbols.find(name);
        return it != m_builtinSymbols.end() ? it->second : nullptr;
    }

    bool ConfigStubRegistry::parseTomlFile(const std::filesystem::path &path,
                                           std::vector<ConfigStubEntry> &outEntries,
                                           std::string *errorOut)
    {
        outEntries.clear();
        std::ifstream ifs(path);
        if (!ifs.is_open())
        {
            if (errorOut)
            {
                *errorOut = "Unable to open TOML stub config file";
            }
            return false;
        }

        enum class SectionMode
        {
            None,
            StubArrayItem, // [[stubs]]
            StubKeyMap     // [stubs]
        };

        SectionMode mode = SectionMode::None;
        ConfigStubEntry current{};
        bool hasActiveItem = false;

        auto flushCurrent = [&]() {
            if (hasActiveItem && (!current.name.empty() || current.address != 0u))
            {
                outEntries.push_back(current);
            }
            current = {};
            hasActiveItem = false;
        };

        std::string rawLine;
        while (std::getline(ifs, rawLine))
        {
            const std::string line = trim(stripTomlComment(rawLine));
            if (line.empty())
            {
                continue;
            }

            // 解析节头 [[stubs]] 或 [stubs] / [other]
            if (line.size() >= 4 && line.rfind("[[", 0) == 0 && line.substr(line.size() - 2) == "]]")
            {
                flushCurrent();
                const std::string sec = trim(line.substr(2, line.size() - 4));
                if (sec == "stubs" || sec == "stub")
                {
                    mode = SectionMode::StubArrayItem;
                    hasActiveItem = true;
                }
                else
                {
                    mode = SectionMode::None;
                }
                continue;
            }
            if (line.size() >= 2 && line.front() == '[' && line.back() == ']')
            {
                flushCurrent();
                const std::string sec = trim(line.substr(1, line.size() - 2));
                mode = (sec == "stubs" || sec == "stub_map") ? SectionMode::StubKeyMap : SectionMode::None;
                continue;
            }

            const size_t eqPos = line.find('=');
            if (eqPos == std::string::npos)
            {
                continue;
            }

            const std::string key = trim(line.substr(0, eqPos));
            const std::string val = trim(line.substr(eqPos + 1));

            if (mode == SectionMode::StubArrayItem)
            {
                if (key == "name" || key == "symbol")
                {
                    current.name = unquote(val);
                }
                else if (key == "address" || key == "addr" || key == "pc")
                {
                    parseU32(val, current.address);
                }
                else if (key == "signature" || key == "sig")
                {
                    current.signature = unquote(val);
                }
                else if (key == "note" || key == "comment")
                {
                    current.note = unquote(val);
                }
                else if (key == "override")
                {
                    current.overrideExisting = parseBool(val);
                }
                else if (key == "bind_unmatched_noop")
                {
                    current.bindUnmatchedNoop = parseBool(val);
                }
            }
            else if (mode == SectionMode::StubKeyMap)
            {
                // 兼容 [stubs] 下 "sceCdRead = 0x00123450" 与 "0x00123450 = \"sceCdRead\"" 两种写法
                ConfigStubEntry mapped{};
                uint32_t addr = 0u;
                if (parseU32(val, addr))
                {
                    mapped.name = unquote(key);
                    mapped.address = addr;
                    outEntries.push_back(std::move(mapped));
                }
                else if (parseU32(key, addr))
                {
                    mapped.name = unquote(val);
                    mapped.address = addr;
                    outEntries.push_back(std::move(mapped));
                }
            }
        }

        flushCurrent();
        return true;
    }

    ConfigStubLoadStats ConfigStubRegistry::loadAndRegisterFile(const std::filesystem::path &path,
                                                                const StubRegisterCallbacks &callbacks)
    {
        ConfigStubLoadStats stats{};
        stats.configProvided = true;
        stats.configPath = path;

        std::vector<ConfigStubEntry> entries;
        std::string parseErr;
        if (!parseTomlFile(path, entries, &parseErr))
        {
            std::cerr << "[config-stubs] failed to parse " << path.string() << ": " << parseErr << std::endl;
            m_lastStats = stats;
            return stats;
        }

        stats.parseOk = true;
        stats.totalEntries = entries.size();

        for (const ConfigStubEntry &entry : entries)
        {
            // 地址必须 4 字节对齐且非零
            if (entry.address == 0u || (entry.address & 3u) != 0u || entry.name.empty())
            {
                ++stats.invalidEntryCount;
                continue;
            }

            if (callbacks.hasFunction && callbacks.hasFunction(entry.address) && !entry.overrideExisting)
            {
                ++stats.skippedExistingCount;
                continue;
            }

            StubFn fn = resolveBuiltinStub(entry.name);
            if (fn != nullptr)
            {
                if (callbacks.registerFunction)
                {
                    callbacks.registerFunction(entry.address, fn);
                }
                ++stats.registeredCount;
            }
            else
            {
                ++stats.unmatchedCount;
                if (stats.unmatchedSampleNames.size() < 16u)
                {
                    stats.unmatchedSampleNames.push_back(entry.name);
                }
                if (entry.bindUnmatchedNoop && callbacks.registerFunction)
                {
                    callbacks.registerFunction(entry.address, &unmatchedConfigStubFallback);
                }
            }
        }

        std::cerr << "[config-stubs] Registered " << stats.registeredCount
                  << " stubs from " << path.string()
                  << " (" << stats.unmatchedCount << " unmatched, "
                  << stats.skippedExistingCount << " kept existing, "
                  << stats.invalidEntryCount << " invalid)" << std::endl;

        m_lastStats = stats;
        return stats;
    }

    ConfigStubLoadStats ConfigStubRegistry::loadAndRegisterFromEnv(const StubRegisterCallbacks &callbacks)
    {
        std::string cfgPath = readEnvVar("PS2X_STUB_CONFIG");
        if (cfgPath.empty())
        {
            cfgPath = readEnvVar("PS2X_VM_CONFIG_PATH");
        }
        if (cfgPath.empty())
        {
            ConfigStubLoadStats empty{};
            m_lastStats = empty;
            return empty; // 默认关闭：未设环境变量时零改动
        }
        return loadAndRegisterFile(std::filesystem::path(cfgPath), callbacks);
    }

    ConfigStubLoadStats ConfigStubRegistry::lastStats() const
    {
        return m_lastStats;
    }

} // namespace ps2_stubs
```
=== END FILE ===

#### 2.5 函数级补丁：`ps2_runtime.cpp` 启动期挂接落点

**落点**：`ps2xRuntime/src/lib/ps2_runtime.cpp`，在 `PS2Runtime::loadELF()` 成功加载段表并设置入口地址之后、`return true;` 之前插入（确保仅在显式配置了环境变量时才执行挂载与桩注册）：

```cpp
// 插入位置：ps2xRuntime/src/lib/ps2_runtime.cpp `PS2Runtime::loadELF()` 末尾 `return true;` 之前
#include "Kernel/Stubs/config_stub_registry.h"
#include "Kernel/Stubs/iso_disc.h"
#include "Kernel/Stubs/runtime_probes.h"

    // 1. 初始化探针开关（默认全关，仅在启动期读一次环境变量）
    ps2_stubs::RuntimeProbes::instance().initFromEnv();

    // 2. 若设置了 PS2X_ISO_PATH，显式挂载只读 ISO9660 镜像；未设置则保持旧 CD 桩
    ps2_stubs::IsoDisc::instance().tryAutoMountFromEnv();

    // 3. 若设置了 PS2X_STUB_CONFIG / PS2X_VM_CONFIG_PATH，按配置表注册地址级桩函数
    ps2_stubs::StubRegisterCallbacks stubCallbacks{};
    stubCallbacks.hasFunction = [this](uint32_t addr) -> bool {
        return this->lookupFunction(addr) != nullptr;
    };
    stubCallbacks.registerFunction = [this](uint32_t addr, ps2_stubs::StubFn fn) {
        this->registerFunction(addr, fn);
    };
    ps2_stubs::ConfigStubRegistry::instance().loadAndRegisterFromEnv(stubCallbacks);
```

---

### ③ 模拟器侧探针与最小验收

#### 3.1 探针设计与完整文件：`runtime_probes.h` / `runtime_probes.cpp`

探针默认全关（`m_stubProbeEnabled=false`、`m_cdProbeEnabled=false`），热路径仅做一次 `std::atomic<bool>::load(memory_order_relaxed)` 判断，i3-4170 上开销可忽略；开启后自动去重统计 Top missing-target，并对 CD 命令做前 128 条全量 + 每 512 条采样限频。

=== FILE: src/lib/Kernel/Stubs/runtime_probes.h ===
```h
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace ps2_stubs
{
    struct MissingTargetRecord
    {
        uint32_t targetAddr = 0u;
        uint32_t firstSourcePc = 0u;
        uint32_t firstCallerRa = 0u;
        uint64_t hitCount = 0u;
    };

    struct ProbeSnapshot
    {
        uint64_t lookupHits = 0u;
        uint64_t lookupMisses = 0u;
        uint64_t cdOpTotal = 0u;
        uint64_t cdReadSectorsTotal = 0u;
        uint64_t cdReadFailures = 0u;
        std::vector<MissingTargetRecord> topMissingTargets;
    };

    class RuntimeProbes
    {
    public:
        static RuntimeProbes &instance();

        // 从环境变量初始化（PS2X_STUB_PROBE / PS2X_CD_PROBE），默认全关
        void initFromEnv();
        void setEnabledForTest(bool stubProbe, bool cdProbe);
        void resetCounters();

        bool isStubProbeEnabled() const { return m_stubProbeEnabled.load(std::memory_order_relaxed); }
        bool isCdProbeEnabled() const { return m_cdProbeEnabled.load(std::memory_order_relaxed); }

        // 分支目标查表命中/未命中探针（挂接在 EE 分发器 lookupFunction 处）
        void recordLookupHit();
        void recordMissingTarget(uint32_t sourcePc, uint32_t targetAddr, uint32_t callerRa);

        // CD 命令与扇区读探针（挂接在 CD.cpp）
        void recordCdOp(const char *opName,
                        uint32_t lbn,
                        uint32_t sectors,
                        uint32_t dstAddr,
                        const char *sourceTag,
                        int32_t retCode,
                        int32_t lastError);

        ProbeSnapshot snapshot(size_t maxMissingEntries = 16u) const;
        void dumpSummaryToStderr(size_t maxMissingEntries = 16u) const;

    private:
        RuntimeProbes() = default;

        std::atomic<bool> m_stubProbeEnabled{false};
        std::atomic<bool> m_cdProbeEnabled{false};
        std::atomic<uint64_t> m_lookupHits{0u};
        std::atomic<uint64_t> m_lookupMisses{0u};
        std::atomic<uint64_t> m_cdOpTotal{0u};
        std::atomic<uint64_t> m_cdReadSectorsTotal{0u};
        std::atomic<uint64_t> m_cdReadFailures{0u};

        mutable std::mutex m_mutex;
        std::unordered_map<uint32_t, MissingTargetRecord> m_missingByTarget;
    };

} // namespace ps2_stubs
```
=== END FILE ===

=== FILE: src/lib/Kernel/Stubs/runtime_probes.cpp ===
```cpp
#include "runtime_probes.h"

#include <algorithm>
#include <cstdlib>
#include <iomanip>
#include <iostream>

namespace ps2_stubs
{
    namespace
    {
        bool readEnvFlag(const char *name)
        {
#ifdef _WIN32
            char *buf = nullptr;
            size_t len = 0;
            if (_dupenv_s(&buf, &len, name) != 0 || buf == nullptr)
            {
                return false;
            }
            const bool enabled = (buf[0] == '1' || buf[0] == 't' || buf[0] == 'T');
            std::free(buf);
            return enabled;
#else
            const char *val = std::getenv(name);
            return val != nullptr && (val[0] == '1' || val[0] == 't' || val[0] == 'T');
#endif
        }
    } // namespace

    RuntimeProbes &RuntimeProbes::instance()
    {
        static RuntimeProbes g_probes;
        return g_probes;
    }

    void RuntimeProbes::initFromEnv()
    {
        m_stubProbeEnabled.store(readEnvFlag("PS2X_STUB_PROBE"), std::memory_order_relaxed);
        m_cdProbeEnabled.store(readEnvFlag("PS2X_CD_PROBE"), std::memory_order_relaxed);
    }

    void RuntimeProbes::setEnabledForTest(bool stubProbe, bool cdProbe)
    {
        m_stubProbeEnabled.store(stubProbe, std::memory_order_relaxed);
        m_cdProbeEnabled.store(cdProbe, std::memory_order_relaxed);
    }

    void RuntimeProbes::resetCounters()
    {
        m_lookupHits.store(0u, std::memory_order_relaxed);
        m_lookupMisses.store(0u, std::memory_order_relaxed);
        m_cdOpTotal.store(0u, std::memory_order_relaxed);
        m_cdReadSectorsTotal.store(0u, std::memory_order_relaxed);
        m_cdReadFailures.store(0u, std::memory_order_relaxed);
        std::lock_guard<std::mutex> lock(m_mutex);
        m_missingByTarget.clear();
    }

    void RuntimeProbes::recordLookupHit()
    {
        if (!m_stubProbeEnabled.load(std::memory_order_relaxed))
        {
            return;
        }
        m_lookupHits.fetch_add(1u, std::memory_order_relaxed);
    }

    void RuntimeProbes::recordMissingTarget(uint32_t sourcePc, uint32_t targetAddr, uint32_t callerRa)
    {
        if (!m_stubProbeEnabled.load(std::memory_order_relaxed))
        {
            return;
        }

        const uint64_t totalMisses = m_lookupMisses.fetch_add(1u, std::memory_order_relaxed) + 1u;
        bool shouldLog = false;
        uint64_t targetHits = 0u;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            auto &rec = m_missingByTarget[targetAddr];
            if (rec.hitCount == 0u)
            {
                rec.targetAddr = targetAddr;
                rec.firstSourcePc = sourcePc;
                rec.firstCallerRa = callerRa;
                shouldLog = (m_missingByTarget.size() <= 64u);
            }
            ++rec.hitCount;
            targetHits = rec.hitCount;
        }

        // 首次命中前 64 个缺失目标，或总次数每 4096 次采样打印，避免刷屏拖慢 CPU
        if (shouldLog || (totalMisses % 4096u) == 0u)
        {
            std::cerr << "[probe:missing-target] pc=0x" << std::hex << sourcePc
                      << " target=0x" << targetAddr
                      << " ra=0x" << callerRa << std::dec
                      << " targetHits=" << targetHits
                      << " totalMisses=" << totalMisses << std::endl;
        }
    }

    void RuntimeProbes::recordCdOp(const char *opName,
                                   uint32_t lbn,
                                   uint32_t sectors,
                                   uint32_t dstAddr,
                                   const char *sourceTag,
                                   int32_t retCode,
                                   int32_t lastError)
    {
        if (!m_cdProbeEnabled.load(std::memory_order_relaxed))
        {
            return;
        }

        const uint64_t opIdx = m_cdOpTotal.fetch_add(1u, std::memory_order_relaxed) + 1u;
        if (retCode > 0 && sectors > 0u)
        {
            m_cdReadSectorsTotal.fetch_add(sectors, std::memory_order_relaxed);
        }
        else if (retCode <= 0)
        {
            m_cdReadFailures.fetch_add(1u, std::memory_order_relaxed);
        }

        if (opIdx <= 128u || (opIdx % 512u) == 0u || retCode <= 0)
        {
            std::cerr << "[probe:cd] #" << opIdx
                      << " op=" << (opName ? opName : "?")
                      << " src=" << (sourceTag ? sourceTag : "?")
                      << " lbn=0x" << std::hex << lbn
                      << " sectors=" << std::dec << sectors
                      << " dst=0x" << std::hex << dstAddr << std::dec
                      << " ret=" << retCode
                      << " err=" << lastError << std::endl;
        }
    }

    ProbeSnapshot RuntimeProbes::snapshot(size_t maxMissingEntries) const
    {
        ProbeSnapshot snap{};
        snap.lookupHits = m_lookupHits.load(std::memory_order_relaxed);
        snap.lookupMisses = m_lookupMisses.load(std::memory_order_relaxed);
        snap.cdOpTotal = m_cdOpTotal.load(std::memory_order_relaxed);
        snap.cdReadSectorsTotal = m_cdReadSectorsTotal.load(std::memory_order_relaxed);
        snap.cdReadFailures = m_cdReadFailures.load(std::memory_order_relaxed);

        std::lock_guard<std::mutex> lock(m_mutex);
        snap.topMissingTargets.reserve(m_missingByTarget.size());
        for (const auto &[addr, rec] : m_missingByTarget)
        {
            snap.topMissingTargets.push_back(rec);
        }
        std::sort(snap.topMissingTargets.begin(), snap.topMissingTargets.end(),
                  [](const MissingTargetRecord &a, const MissingTargetRecord &b) {
                      return a.hitCount > b.hitCount;
                  });
        if (snap.topMissingTargets.size() > maxMissingEntries)
        {
            snap.topMissingTargets.resize(maxMissingEntries);
        }
        return snap;
    }

    void RuntimeProbes::dumpSummaryToStderr(size_t maxMissingEntries) const
    {
        if (!isStubProbeEnabled() && !isCdProbeEnabled())
        {
            return;
        }
        const ProbeSnapshot snap = snapshot(maxMissingEntries);
        std::cerr << "[probe:summary] lookupHits=" << snap.lookupHits
                  << " lookupMisses=" << snap.lookupMisses
                  << " cdOps=" << snap.cdOpTotal
                  << " cdSectors=" << snap.cdReadSectorsTotal
                  << " cdFail=" << snap.cdReadFailures << std::endl;
        for (const auto &rec : snap.topMissingTargets)
        {
            std::cerr << "  missing target=0x" << std::hex << rec.targetAddr
                      << " firstPc=0x" << rec.firstSourcePc
                      << " ra=0x" << rec.firstCallerRa << std::dec
                      << " count=" << rec.hitCount << std::endl;
        }
    }

} // namespace ps2_stubs
```
=== END FILE ===

#### 3.2 最小验收用例（独立冒烟测试，零游戏特化）

=== FILE: tests/iso_stub_smoke_test.cpp ===
```cpp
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
```
=== END FILE ===

#### 3.3 未出帧时的四层排查顺序

当 `PS2X_STUB_PROBE=1`、`PS2X_CD_PROBE=1` 开启后仍未出帧，按严格漏斗顺序逐层裁决（前一层未过不查下一层）：

1. **第 1 层：ELF 加载与入口校验**
   - 正常信号：打印 `ELF file loaded successfully. Entry point: 0x...` 且程序头段均落入有效 EE RAM。
   - 失败判据：magic/machine 失败或入口落在未映射区 → 检查 ELF 路径与 `loadELF()` 段映射，不查 CD/GS。
2. **第 2 层：函数表与配置桩表覆盖度**
   - 正常信号：`[config-stubs] Registered N stubs ...`，运行期 `lookupHits` 持续增长，入口地址不再出现 `[probe:missing-target]`。
   - 失败判据：仍卡在入口 `DirectJump X→X` 且 `lookupHits == 0` → 说明当前构建未链接静态重编译函数表（clean 树仅靠桩表无法执行主逻辑代码，必须先提供对应 ELF 的重编译函数表或解释器，再用 config 桩表补齐库函数）。
3. **第 3 层：CD 初始化与首文件读盘**
   - 正常信号：`[IsoDisc] Mounted: ... files=N`，`[probe:cd]` 出现 `sceCdSearchFile src=iso ret=1` 后紧跟 `sceCdRead src=iso ret=1`，`cdReadSectorsTotal > 0` 且 `cdFail == 0`。
   - 失败判据：`src=loose` 说明 `PS2X_ISO_PATH` 未生效或 PVD 校验失败；`sceCdSearchFile src=miss` 说明路径规范化或目录递归异常；`sceCdRead` 之后卡死且无后续日志，检查 `sceCdSync` 是否被 `PS2X_CD_ASYNC_MODE=1` 阻塞（切回 `0` 验证）。
4. **第 4 层：GS / VSync 首帧提交**
   - 正常信号：读盘推进后出现 `GsSetCrt`、GIF/VIF 包提交与 `Present` 调用，`vsyncTick` 递增。
   - 失败判据：CD 读盘正常但 `prims=0` 且无 `Present`，先用默认 `PS2X_GS_BACKEND=cpu` 排除 GL/DX11 后端问题，再核对 `Dispatcher.cpp` 是否仍有未实现的高频 `Unimplemented PS2 syscall` 或 SIF/RPC 阻塞。
WebChannel 会话已建立并关闭 (SID=s7kDUU...Qq8g)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_67173f0b2c1f9e16 requestId=r_c12d1d2ad2ec61d0 responseId=rc_837be5778e270da5
生成遥测: 出 20.0K tok · 解码 146.7 t/s (峰值 307) · 端到端 104.9 t/s · 首字 48.1s · 总 190.0s
