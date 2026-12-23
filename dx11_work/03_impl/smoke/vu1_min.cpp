#include "runtime/gs/gs_types.h"
#include "ps2_vu1_safety_guards.h"
#include <cstdio>
int main()
{
    std::printf("[vu1_min] hello %d\n", (int)ps2x::vu1::ShouldDeclineNativeEntry(ps2x::vu1::Vu1EntryGuardState{}));
    return 0;
}
