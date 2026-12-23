#include "runtime/ee_fast_dispatch_table.h"

#include <cassert>
#include <cstdint>
#include <cstdio>

namespace
{
using FakeFn = int (*)(int);

int BaselineFn(int x) { return x + 1; }
int PromotedFn(int x) { return x + 100; }
int PatchedFn(int x) { return x + 200; }

FakeFn LookupBaseline(uint32_t pc)
{
    return (pc == 0x00100000u) ? &BaselineFn : nullptr;
}
} // namespace

int main()
{
    ps2x::ee::EeFastDispatchTable table;

    // S2-1：默认开关关（0）时不查表，直接回退基线
    assert(!table.isEnabled());
    table.insert(0x00100000u, &PromotedFn, true);
    bool isPromoted = true;
    assert(table.lookup<FakeFn>(0x00100000u, &isPromoted) == nullptr);
    assert(!isPromoted && table.stats().lookups == 0ull);
    assert(LookupBaseline(0x00100000u)(5) == 6);

    // S2-2：空表开启查找 -> 未命中回退基线
    table.invalidateAll();
    table.setEnabled(true);
    assert(table.lookup<FakeFn>(0x00100000u, &isPromoted) == nullptr);
    assert(table.stats().misses == 1ull);

    // S2-3：插入基线后命中，promoted 覆盖后优先命中
    table.insert(0x00100000u, &BaselineFn, false);
    assert(table.lookup<FakeFn>(0x00100000u, &isPromoted) == &BaselineFn && !isPromoted);
    table.insert(0x00100000u, &PromotedFn, true);
    assert(table.lookup<FakeFn>(0x00100000u, &isPromoted) == &PromotedFn && isPromoted);
    assert(table.stats().promotedHits == 1ull);

    // S2-4：单槽失效（replaceFunction）与全表失效（SMC/SYNCI）清槽
    table.invalidate(0x00100000u);
    assert(table.lookup<FakeFn>(0x00100000u) == nullptr);
    table.insert(0x00100000u, &PatchedFn, false);
    assert(table.lookup<FakeFn>(0x00100000u)(5) == 205);
    assert(table.lookup<FakeFn>(0x00100002u) == nullptr); // 非 4 字节对齐必未命中
    table.invalidateAll();
    assert(table.lookup<FakeFn>(0x00100000u) == nullptr);
    assert(table.stats().fullInvalidations == 2ull);

    std::printf("[PASS] ee_fast_dispatch_smoke\n");
    return 0;
}