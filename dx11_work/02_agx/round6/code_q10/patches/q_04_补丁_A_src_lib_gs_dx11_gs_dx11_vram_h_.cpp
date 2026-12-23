// R6-D14：从在途 UAV 异步回读槽剔除已被 HW_RT resolve 写回 hostVram_ 的页，防止旧槽倒灌覆盖
    void DiscardInFlightPages(const GSDx11PageSet &pages) const noexcept;