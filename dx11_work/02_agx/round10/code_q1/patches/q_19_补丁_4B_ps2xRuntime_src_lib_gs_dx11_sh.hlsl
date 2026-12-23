// 落点 1：gs_uav_ps.hlsl，替换 DsToUint32
// Q5-②：4294967295.0f 在 float32 舍入为 4294967296.0f (2^32)，不能直接用 >= 4294967295.0f 提前饱和；
// 改用 4294967296.0f 配合 ds.y 精确拆解，确保 [0xFFFFFF00, 0xFFFFFFFF] 区间逐比特无损。
uint DsToUint32(float2 ds)
{
    if (ds.x < 0.0f || (ds.x == 0.0f && ds.y <= 0.0f)) return 0u;

    if (ds.x >= 4294967296.0f)
    {
        if (ds.x > 4294967296.0f || ds.y >= -0.5f) return 0xFFFFFFFFu;
        precise float negOff = floor(-ds.y + 0.5f);
        uint subU = uint(max(negOff, 1.0f));
        return (subU >= 0xFFFFFFFFu) ? 0u : (0xFFFFFFFFu - (subU - 1u));
    }

    uint hiU = uint(ds.x);
    precise float fracPart = (ds.x - float(hiU)) + ds.y;
    int loI = int(floor(fracPart + 0.5f));
    if (loI < 0)
    {
        uint mag = uint(-loI);
        return (hiU > mag) ? (hiU - mag) : 0u;
    }
    uint addU = uint(loI);
    return (hiU > (0xFFFFFFFFu - addU)) ? 0xFFFFFFFFu : (hiU + addU);
}