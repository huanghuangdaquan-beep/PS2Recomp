stop();
        if (!getFfmpegRuntimeConfig().dllProbe.hasCoreRecord())
            return false;
        if (outputPath.empty() || width <= 0 || height <= 0 || fps <= 0)
            return false;