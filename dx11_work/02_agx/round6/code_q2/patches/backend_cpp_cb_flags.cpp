// 与 gs_uav_common.hlsl FLAG_* 逐位对应，三项均默认 false（旧路径零改动）
if (cfg_.enableTexMirrorLayout) cb.flags[0] |= (1u << 8u);  // FLAG_TEX_MIRROR_LAYOUT
if (cfg_.enableSwizzleC16)      cb.flags[0] |= (1u << 9u);  // FLAG_SWIZZLE_C16
if (cfg_.enableSwizzleZ32)      cb.flags[0] |= (1u << 10u); // FLAG_SWIZZLE_Z32