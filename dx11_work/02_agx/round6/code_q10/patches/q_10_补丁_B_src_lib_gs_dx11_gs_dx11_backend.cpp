// R6-D14：本批即将走 UAV 光栅路径时，若当前仍挂着 HW_RT 表面，先 resolve → PushGpu → 解绑 RTV，再进入 BindAndDraw
    if (!config_.enableHwRt && hwRtResolve_ &&
        (hwRtResolve_->IsTargetActive() || hwRtResolve_->HasDirtyOrInFlight()))
    {
        if (!TransitionHwRtToUav("UavFallback"))
        {
            for (const auto &item : pending_)
            {
                if (cpu_) cpu_->Submit(item.batch);
            }
            pending_.clear();
            batchColorPages_.clearAll();
            batchZPages_.clearAll();
            return;
        }
    }