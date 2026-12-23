// === PATCH: ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp ===
// [替换 2] 替换 normalizeFmacResult / normalizeFmacExactResult / applyFmacDest / applyFmacDestAcc，
//          并新增 tryNormalizeFmacFastSse（O4 SSE2 128-bit，默认关，Inf/NaN 自动回退标量精确路径）

bool VU1Interpreter::tryNormalizeFmacFastSse(float *result, uint8_t dest,
                                             uint8_t laneFlags[4]) const
{
#if PS2X_VU1_HAS_SSE2
    const __m128i raw = _mm_loadu_si128(reinterpret_cast<const __m128i *>(result));
    const __m128i absMask = _mm_set1_epi32(0x7FFFFFFF);
    const __m128i signMask = _mm_set1_epi32(static_cast<int32_t>(0x80000000u));
    const __m128i expMask = _mm_set1_epi32(0x7F800000);
    const __m128i zero = _mm_setzero_si128();

    const __m128i mag = _mm_and_si128(raw, absMask);
    const __m128i exp = _mm_and_si128(raw, expMask);

    // 任一有效写入 lane 出现 Inf/NaN（exp == 0x7F800000）时直接返回 false，回退精确路径钳位与置 O 位
    const int infNanMask = _mm_movemask_ps(_mm_castsi128_ps(_mm_cmpeq_epi32(exp, expMask)));
    for (uint32_t component = 0; component < 4u; ++component)
    {
        if ((dest & laneForComponent(component)) != 0u && ((infNanMask >> component) & 1) != 0)
            return false;
    }

    const __m128i isZeroMag = _mm_cmpeq_epi32(mag, zero);
    const __m128i isZeroExp = _mm_cmpeq_epi32(exp, zero);
    // 非规格化数（exp == 0 且 mag != 0）按 PS2 FTZ 规则冲刷为带符号零，并置 Z+U(0x5)
    const __m128i isDenorm = _mm_andnot_si128(isZeroMag, isZeroExp);
    const __m128i signBits = _mm_and_si128(raw, signMask);
    const __m128i flushed = _mm_or_si128(_mm_and_si128(isDenorm, signBits),
                                         _mm_andnot_si128(isDenorm, raw));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(result), flushed);

    const int signMovemask = _mm_movemask_ps(_mm_castsi128_ps(raw));
    const int zeroMovemask = _mm_movemask_ps(_mm_castsi128_ps(isZeroMag));
    const int denormMovemask = _mm_movemask_ps(_mm_castsi128_ps(isDenorm));

    // CLIP 位与 MAC/Status 状态更新不在此向量函数内执行，仅返回 4-lane 标志供既有标量管线入队
    for (uint32_t component = 0; component < 4u; ++component)
    {
        laneFlags[component] = 0u;
        if ((dest & laneForComponent(component)) == 0u)
            continue;
        uint8_t f = ((signMovemask >> component) & 1) != 0 ? 0x2u : 0u;
        if (((zeroMovemask >> component) & 1) != 0)
            f |= 0x1u;
        else if (((denormMovemask >> component) & 1) != 0)
            f |= 0x5u;
        laneFlags[component] = f;
    }
    return true;
#else
    (void)result;
    (void)dest;
    (void)laneFlags;
    return false;
#endif
}

void VU1Interpreter::normalizeFmacResult(float *result, uint8_t dest,
                                         uint8_t laneFlags[4])
{
    if (GetVu1OptConfigOnce().fastFmac &&
        tryNormalizeFmacFastSse(result, dest, laneFlags))
    {
        return;
    }

    for (uint32_t component = 0; component < 4u; ++component)
    {
        laneFlags[component] = 0u;
        if ((dest & laneForComponent(component)) == 0u)
            continue;

        long double exactResult = 0.0L;
        if (calculateFmacExactResult(component, exactResult))
        {
            laneFlags[component] = normalizeFmacExactResult(result[component], exactResult);
            continue;
        }

        uint32_t flags = 0u;
        result[component] = normalizeResult(result[component], flags);
        laneFlags[component] = static_cast<uint8_t>(flags);
    }
}

uint8_t VU1Interpreter::normalizeFmacExactResult(float &value,
                                                  long double exactResult) const
{
    const bool negative = std::signbit(exactResult);
    const long double magnitude = std::fabs(exactResult);
    const long double maximum = static_cast<long double>(std::numeric_limits<float>::max());
    const long double minimum = static_cast<long double>(std::numeric_limits<float>::min());
    uint8_t flags = negative ? 0x2u : 0u;

    uint32_t bits = negative ? 0x80000000u : 0u;
    if (magnitude == 0.0L)
    {
        flags |= 0x1u;
        std::memcpy(&value, &bits, sizeof(value));
    }
    else if (magnitude > maximum)
    {
        flags |= 0x8u;
        bits |= 0x7F7FFFFFu;
        std::memcpy(&value, &bits, sizeof(value));
    }
    else if (magnitude < minimum)
    {
        flags |= 0x5u;
        std::memcpy(&value, &bits, sizeof(value));
    }
    else
    {
        // 修复原实现在有限正常区间不回写 value，避免 execUpper 中间 float 溢出产生的 Inf/NaN 残留
        value = static_cast<float>(exactResult);
    }

    return flags;
}

void VU1Interpreter::applyFmacDest(float *dst, float *result, uint8_t dest)
{
    uint8_t laneFlags[4]{};
    normalizeFmacResult(result, dest, laneFlags);
    const uint32_t extraSticky = GetVu1OptConfigOnce().fastFmac ? 0u : calculateFmacProductSticky(dest);
    updateFmacFlags(laneFlags, dest, extraSticky);
    applyDest(dst, result, dest);
}

void VU1Interpreter::applyFmacDestAcc(float *result, uint8_t dest)
{
    uint8_t laneFlags[4]{};
    normalizeFmacResult(result, dest, laneFlags);
    const uint32_t extraSticky = GetVu1OptConfigOnce().fastFmac ? 0u : calculateFmacProductSticky(dest);
    updateFmacFlags(laneFlags, dest, extraSticky);
    applyDestAcc(result, dest);
}