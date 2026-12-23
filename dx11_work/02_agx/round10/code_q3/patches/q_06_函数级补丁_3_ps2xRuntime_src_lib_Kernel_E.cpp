if (m_feedback->CommitReadyPromotionsOnMainThread())
            {
                // 主线程安全点提交新提升/降级产物后立即失效旧 S2 缓存
                m_runtime.fastDispatchTable().invalidateAll();
            }