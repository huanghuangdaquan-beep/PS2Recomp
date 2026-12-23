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