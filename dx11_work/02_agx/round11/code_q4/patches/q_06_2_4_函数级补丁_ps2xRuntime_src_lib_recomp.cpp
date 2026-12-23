c.enableIncrementalTick = ParseEnvBool("PS2X_FEEDBACK_INCREMENTAL_TICK", false);
        c.incrementalScanBudget = ParseEnvU32("PS2X_FEEDBACK_INC_SCAN_BUDGET", 64u, 8u, 4096u);
        c.enableStageProbe = ParseEnvBool("PS2X_FEEDBACK_STAGE_PROBE", false);