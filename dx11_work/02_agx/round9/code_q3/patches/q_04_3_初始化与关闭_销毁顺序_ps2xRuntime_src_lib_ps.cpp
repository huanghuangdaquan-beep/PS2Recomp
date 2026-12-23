// 落点：ps2xRuntime/src/lib/ps2_runtime.cpp（新增成员函数定义）
void PS2Runtime::initializeFeedbackEngineIfEnabled(const GSDx11Config &gsStaticCfg)
{
    // 总闸关闭即严格 no-op：不分配引擎对象、不启线程、子系统指针恒为 nullptr
    const RecompFeedbackConfig &fbCfg = LoadRecompFeedbackConfigFromEnv();
    if (!fbCfg.enable)
    {
        if (m_eeScheduler) m_eeScheduler->setFeedbackEngine(nullptr);
        m_vu1.setFeedbackEngine(nullptr);
        return;
    }

    if (!m_feedbackEngine)
    {
        m_feedbackEngine = std::make_unique<ps2x::feedback::RecompFeedbackEngine>();
    }

    // 绑定静态配置与镜像哈希；默认 builder 为空（零 JIT，待 L3 显式开启时注入）
    m_feedbackEngine->Initialize(fbCfg, gsStaticCfg, m_codeImageHash64, nullptr);
    if (fbCfg.pgoLoadOnStart && !fbCfg.pgoProfilePath.empty())
    {
        // 损坏或镜像哈希不符时 LoadPgoProfileAndSeed 内部自动丢弃并回退基线
        (void)m_feedbackEngine->LoadPgoProfileAndSeed(fbCfg.pgoProfilePath);
    }

    if (m_eeScheduler)
    {
        m_eeScheduler->setFeedbackEngine(m_feedbackEngine.get());
    }
    m_vu1.setFeedbackEngine(m_feedbackEngine.get());
}

void PS2Runtime::shutdownFeedbackEngine() noexcept
{
    // 1. 先断开各子系统的非拥有指针，防止残余调用访问已停机引擎
    if (m_eeScheduler)
    {
        m_eeScheduler->setFeedbackEngine(nullptr);
    }
    m_vu1.setFeedbackEngine(nullptr);

    if (!m_feedbackEngine)
    {
        return;
    }

    // 2. 可选 PGO 落盘与符号排序导出（此时 gameThread 已 join，无写者竞争）
    const RecompFeedbackConfig &fbCfg = LoadRecompFeedbackConfigFromEnv();
    if (fbCfg.pgoSaveOnShutdown && !fbCfg.pgoProfilePath.empty())
    {
        (void)m_feedbackEngine->SavePgoProfile(fbCfg.pgoProfilePath);
    }
    if (fbCfg.pgoSaveOnShutdown && !fbCfg.pgoOrderOutputPath.empty())
    {
        (void)m_feedbackEngine->ExportSymbolOrderFile(fbCfg.pgoOrderOutputPath);
    }

    // 3. 先停后台提升线程，再释放缓存与引擎本体
    m_feedbackEngine->Shutdown();
    m_feedbackEngine.reset();
}

void PS2Runtime::notifyEeCodeModified() noexcept
{
    if (m_eeScheduler)
    {
        m_eeScheduler->markSmcDirty();
    }
    if (m_feedbackEngine)
    {
        m_feedbackEngine->NotifyCodeInvalidated();
    }
}