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