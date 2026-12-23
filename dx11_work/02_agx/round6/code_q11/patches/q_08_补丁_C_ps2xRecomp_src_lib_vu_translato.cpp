// === PATCH: ps2xRecomp/src/lib/vu_translator.cpp ===
// [替换 2] 替换 Special2 switch (vu_func) 中的 VU0_S2_VABS / VU0_S2_VMOVE / VU0_S2_VMR32 / VU0_S2_VCLIPw

                case VU0_S2_VABS:
                {
                    if (inst.rt == 0)
                        return "// VABS write to VF0 ignored";
                    uint8_t dest_mask = inst.vectorInfo.vectorField;
                    return fmt::format("{{ __m128 res = _mm_and_ps(ctx->vu0_vf[{}], _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF))); "
                                       "__m128i mask = _mm_set_epi32({}, {}, {}, {}); "
                                       "ctx->vu0_vf[{}] = _mm_blendv_ps(ctx->vu0_vf[{}], res, _mm_castsi128_ps(mask)); }}",
                                       inst.rd,
                                       (dest_mask & 0x1) ? -1 : 0, (dest_mask & 0x2) ? -1 : 0,
                                       (dest_mask & 0x4) ? -1 : 0, (dest_mask & 0x8) ? -1 : 0,
                                       inst.rt, inst.rt);
                }
                case VU0_S2_VMOVE:
                {
                    if (inst.rt == 0)
                        return "// VMOVE write to VF0 ignored";
                    uint8_t dest_mask = inst.vectorInfo.vectorField;
                    return fmt::format(
                        "{{ __m128i mask = _mm_set_epi32({}, {}, {}, {}); "
                        "ctx->vu0_vf[{}] = _mm_blendv_ps(ctx->vu0_vf[{}], ctx->vu0_vf[{}], _mm_castsi128_ps(mask)); }}",
                        (dest_mask & 0x1) ? -1 : 0,
                        (dest_mask & 0x2) ? -1 : 0,
                        (dest_mask & 0x4) ? -1 : 0,
                        (dest_mask & 0x8) ? -1 : 0,
                        inst.rt, inst.rt, inst.rd);
                }
                case VU0_S2_VMR32:
                {
                    if (inst.rt == 0)
                        return "// VMR32 write to VF0 ignored";
                    uint8_t dest_mask = inst.vectorInfo.vectorField;
                    return fmt::format(
                        "{{ __m128 res = _mm_shuffle_ps(ctx->vu0_vf[{}], ctx->vu0_vf[{}], _MM_SHUFFLE(0,3,2,1)); "
                        "__m128i mask = _mm_set_epi32({}, {}, {}, {}); "
                        "ctx->vu0_vf[{}] = _mm_blendv_ps(ctx->vu0_vf[{}], res, _mm_castsi128_ps(mask)); }}",
                        inst.rd, inst.rd,
                        (dest_mask & 0x1) ? -1 : 0,
                        (dest_mask & 0x2) ? -1 : 0,
                        (dest_mask & 0x4) ? -1 : 0,
                        (dest_mask & 0x8) ? -1 : 0,
                        inst.rt, inst.rt);
                }
                case VU0_S2_VCLIPw:
                {
                    // 修复 1：取 |ft.w| 再构造 ±|ft.w|，防止 ft.w < 0 时正负裁剪面反转
                    // 修复 2：按 PS2 规范排列 bit0=+X(gt), bit1=-X(lt), bit2=+Y, bit3=-Y, bit4=+Z, bit5=-Z
                    return fmt::format(
                        "{{ __m128 fs = ctx->vu0_vf[{}]; "
                        "__m128 ft_w = _mm_shuffle_ps(ctx->vu0_vf[{}], ctx->vu0_vf[{}], _MM_SHUFFLE(3,3,3,3)); "
                        "__m128 abs_w = _mm_and_ps(ft_w, _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF))); "
                        "__m128 neg_w = _mm_xor_ps(abs_w, _mm_castsi128_ps(_mm_set1_epi32(0x80000000))); "
                        "uint32_t gt_mask = static_cast<uint32_t>(_mm_movemask_ps(_mm_cmpgt_ps(fs, abs_w))); "
                        "uint32_t lt_mask = static_cast<uint32_t>(_mm_movemask_ps(_mm_cmplt_ps(fs, neg_w))); "
                        "uint32_t flags = "
                        "((gt_mask & 0x1u) << 0) | ((lt_mask & 0x1u) << 1) | "
                        "((gt_mask & 0x2u) << 1) | ((lt_mask & 0x2u) << 2) | "
                        "((gt_mask & 0x4u) << 2) | ((lt_mask & 0x4u) << 3); "
                        "ctx->vu0_clip_flags = ((ctx->vu0_clip_flags << 6) | (flags & 0x3Fu)) & 0xFFFFFFu; }}",
                        inst.rd, inst.rt, inst.rt);
                }