// === PATCH: ps2xRecomp/src/lib/vu_translator.cpp ===
// [替换 1] 替换 switch (format) 中的 case COP2_CFC2 / COP2_QMTC2 / COP2_CTC2

        case COP2_CFC2:
        {
            if (rd < 16)
            {
                // PS2 EE 规范：CFC2 读 16 位 VI 寄存器必须做有符号扩展
                return fmt::format(
                    "SET_GPR_U32(ctx, {}, static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(ctx->vi[{}]))));",
                    rt, rd);
            }

            switch (rd)
            {
            case VU0_CR_STATUS:
                return fmt::format("SET_GPR_U32(ctx, {}, ctx->vu0_status);", rt);
            case VU0_CR_MAC:
                return fmt::format("SET_GPR_U32(ctx, {}, ctx->vu0_mac_flags);", rt);
            case VU0_CR_CLIP:
                return fmt::format("SET_GPR_U32(ctx, {}, ctx->vu0_clip_flags & 0x00FFFFFFu);", rt);
            case VU0_CR_R:
                // R 寄存器高位固定 0x3F800000（[1.0, 2.0)）
                return fmt::format(
                    "SET_GPR_U32(ctx, {}, 0x3F800000u | (static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_castps_si128(ctx->vu0_r))) & 0x007FFFFFu));",
                    rt);
            case VU0_CR_I:
                return fmt::format("{{ uint32_t bits; std::memcpy(&bits, &ctx->vu0_i, sizeof(bits)); SET_GPR_U32(ctx, {}, bits); }}", rt);
            case VU0_CR_Q:
                return fmt::format("{{ uint32_t bits; std::memcpy(&bits, &ctx->vu0_q, sizeof(bits)); SET_GPR_U32(ctx, {}, bits); }}", rt);
            case VU0_CR_TPC:
                return fmt::format("SET_GPR_U32(ctx, {}, ctx->vu0_tpc >> 3);", rt);
            case VU0_CR_CMSAR0:
                return fmt::format("SET_GPR_U32(ctx, {}, ctx->vu0_cmsar0);", rt);
            case VU0_CR_FBRST:
                return fmt::format("SET_GPR_U32(ctx, {}, ctx->vu0_fbrst);", rt);
            case VU0_CR_VPU_STAT:
                return fmt::format("SET_GPR_U32(ctx, {}, ctx->vu0_vpu_stat);", rt);
            case VU0_CR_CMSAR1:
                return fmt::format("SET_GPR_U32(ctx, {}, ctx->vu0_cmsar1);", rt);
            default:
                return fmt::format("// Unimplemented CFC2 VU control register: {}", rd);
            }
        }
        case COP2_QMTC2:
        {
            // VF0 硬连线为 (0,0,0,1)，禁止写入
            if (rd == 0)
            {
                return "// QMTC2 write to VF0 ignored";
            }
            return fmt::format("ctx->vu0_vf[{}] = _mm_castsi128_ps(GPR_VEC(ctx, {}));", rd, rt);
        }
        case COP2_CTC2:
        {
            if (rd < 16)
            {
                if (rd == 0)
                {
                    return "// CTC2 write to VI0 ignored";
                }
                return fmt::format("ctx->vi[{}] = static_cast<uint16_t>(GPR_U32(ctx, {}));", rd, rt);
            }

            switch (rd)
            {
            case VU0_CR_STATUS:
                return fmt::format("ctx->vu0_status = static_cast<uint16_t>(GPR_U32(ctx, {}) & 0xFFFFu);", rt);
            case VU0_CR_MAC:
            case VU0_CR_TPC:
            case VU0_CR_VPU_STAT:
                return fmt::format("// CTC2 write to read-only VU control register {} ignored", rd);
            case VU0_CR_CLIP:
                return fmt::format("ctx->vu0_clip_flags = GPR_U32(ctx, {}) & 0x00FFFFFFu;", rt);
            case VU0_CR_R:
                // 保持 0x3F800000 指数域不变，仅更新低 23 位尾数
                return fmt::format(
                    "ctx->vu0_r = _mm_castsi128_ps(_mm_set1_epi32(static_cast<int32_t>(0x3F800000u | (GPR_U32(ctx, {}) & 0x007FFFFFu))));",
                    rt);
            case VU0_CR_I:
                return fmt::format("{{ uint32_t tmp = GPR_U32(ctx, {}); std::memcpy(&ctx->vu0_i, &tmp, sizeof(tmp)); }}", rt);
            case VU0_CR_Q:
                return fmt::format("{{ uint32_t tmp = GPR_U32(ctx, {}); std::memcpy(&ctx->vu0_q, &tmp, sizeof(tmp)); }}", rt);
            case VU0_CR_CMSAR0:
                return fmt::format("ctx->vu0_cmsar0 = GPR_U32(ctx, {});", rt);
            case VU0_CR_FBRST:
                return fmt::format("ctx->vu0_fbrst = GPR_U32(ctx, {}) & 0x00000C0Cu;", rt);
            case VU0_CR_CMSAR1:
                return fmt::format("ctx->vu0_cmsar1 = GPR_U32(ctx, {});", rt);
            default:
                return fmt::format("// Unimplemented CTC2 VU control register: {}", rd);
            }
        }