// Q5-②：所有误差无损变换（EFT）中间量强制加 precise，禁止 FXC（ps_5_0）代数化简将
// (s - v) 与 (ca - (ca - a)) 消元，避免 48-bit Double-Single 退化为 24-bit float32。
float2 dsTwoSum(float a, float b)
{
    precise float s = a + b;
    precise float v = s - a;
    precise float e = (a - (s - v)) + (b - v);
    return float2(s, e);
}

float2 dsAdd(float2 a, float2 b)
{
    float2 s = dsTwoSum(a.x, b.x);
    float2 t = dsTwoSum(a.y, b.y);
    precise float sy = s.y + t.x;
    s = dsTwoSum(s.x, sy);
    precise float sy2 = s.y + t.y;
    return dsTwoSum(s.x, sy2);
}

float2 dsSub(float2 a, float2 b)
{
    return dsAdd(a, float2(-b.x, -b.y));
}

float2 dsTwoProd(float a, float b)
{
    precise float p = a * b;
    float split = 4097.0f;
    precise float ca = split * a;
    precise float ah = ca - (ca - a);
    precise float al = a - ah;
    precise float cb = split * b;
    precise float bh = cb - (cb - b);
    precise float bl = b - bh;
    precise float err = ((ah * bh - p) + ah * bl + al * bh) + al * bl;
    return float2(p, err);
}

float2 dsMul(float2 a, float2 b)
{
    float2 p = dsTwoProd(a.x, b.x);
    precise float py = p.y + a.x * b.y + a.y * b.x;
    return dsTwoSum(p.x, py);
}

// IEEE-754 fp64 (loBits, hiBits) -> double-single float2(hi, lo)
float2 dsFromDoubles(uint loBits, uint hiBits)
{
    int exp64 = int((hiBits >> 20u) & 0x7FFu) - 1023;
    if (exp64 < -120 || exp64 > 120) return float2(0.0f, 0.0f);
    float sgn = ((hiBits & 0x80000000u) != 0u) ? -1.0f : 1.0f;
    uint mantHi = (hiBits & 0x000FFFFFu) | 0x00100000u;
    uint top24 = (mantHi << 3u) | (loBits >> 29u);
    uint bot24 = (loBits >> 5u) & 0x00FFFFFFu;
    precise float hiVal = sgn * float(top24) * ldexp(1.0f, exp64 - 23);
    precise float loVal = sgn * float(bot24) * ldexp(1.0f, exp64 - 47);
    return dsAdd(float2(hiVal, 0.0f), float2(loVal, 0.0f));
}