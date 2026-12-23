// 插入位置：ps2xRuntime/src/lib/ps2_runtime.cpp `PS2Runtime::loadELF()` 末尾 `return true;` 之前
#include "Kernel/Stubs/config_stub_registry.h"
#include "Kernel/Stubs/iso_disc.h"
#include "Kernel/Stubs/runtime_probes.h"

    // 1. 初始化探针开关（默认全关，仅在启动期读一次环境变量）
    ps2_stubs::RuntimeProbes::instance().initFromEnv();

    // 2. 若设置了 PS2X_ISO_PATH，显式挂载只读 ISO9660 镜像；未设置则保持旧 CD 桩
    ps2_stubs::IsoDisc::instance().tryAutoMountFromEnv();

    // 3. 若设置了 PS2X_STUB_CONFIG / PS2X_VM_CONFIG_PATH，按配置表注册地址级桩函数
    ps2_stubs::StubRegisterCallbacks stubCallbacks{};
    stubCallbacks.hasFunction = [this](uint32_t addr) -> bool {
        return this->lookupFunction(addr) != nullptr;
    };
    stubCallbacks.registerFunction = [this](uint32_t addr, ps2_stubs::StubFn fn) {
        this->registerFunction(addr, fn);
    };
    ps2_stubs::ConfigStubRegistry::instance().loadAndRegisterFromEnv(stubCallbacks);