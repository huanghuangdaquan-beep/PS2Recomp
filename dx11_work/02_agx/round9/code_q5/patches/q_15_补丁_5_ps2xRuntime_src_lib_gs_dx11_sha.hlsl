// Q5-②：将 double-single (hi, lo) 精确转为 32-bit 无符号整数，避免 zd.x + zd.y 在 float32 下截断 >24-bit Z32 尾数
uint DsToUint32(float2 ds)
{
    float hiClamped = max(0.0f, ds.x);
    if (hiClamped >= 4294967295.0f) return 0xFFFFFFFFu;
    uint hiU = uint(hiClamped);
    float fracPart = (hiClamped - float(hiU)) + ds.y;
    int loI = int(floor(fracPart + 0.5f));
    if (loI < 0)
    {
        uint mag = uint(-loI);
        return (hiU > mag) ? (hiU - mag) : 0u;
    }
    uint addU = uint(loI);
    return (hiU > (0xFFFFFFFFu - addU)) ? 0xFFFFFFFFu : (hiU + addU);
}