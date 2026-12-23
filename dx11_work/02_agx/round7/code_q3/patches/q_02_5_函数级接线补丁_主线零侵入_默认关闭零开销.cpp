// 插入位置：EeScheduler 每次调度检查点（非指令中间）
uint32_t sliceBudget = defaultSliceBudget;
if (feedbackEngine_.IsEnabled())
{
    // 仅从主线程安全点读取像素不变切片预算
    sliceBudget = feedbackEngine_.CurrentHotState().eeSliceBudget;
}