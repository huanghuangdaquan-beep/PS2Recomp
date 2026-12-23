bool MakeCurrentInternal(void *&outPrevDc, void *&outPrevRc, bool &outChanged) noexcept;
    static void RestoreCurrentStatic(void *prevDc, void *prevRc, bool changed) noexcept;