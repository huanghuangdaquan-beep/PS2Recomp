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