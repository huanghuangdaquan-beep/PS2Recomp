// E-bit 位于 upper 指令 bit30，用于正常结束微码程序（随后再执行 1 条延迟槽包即停机）
static constexpr uint32_t kUpperEBit = 0x40000000u;

// Upper NOP：specialOp=0x2F (NOP)，可选附加 E-bit
static constexpr uint32_t UpperNop(bool eBit = false) {
    // 0x2F >> 2 = 0x0B (bits 10:6), 0x3C | (0x2F & 3) = 0x3F (bits 5:0) => 0x000002FFu
    return (eBit ? kUpperEBit : 0u) | 0x000002FFu;
}

// Upper special2 编码器（适用于 CLIP=0x1F, ITOF0=0x10, FTOI0=0x14, MADDA=0x29 等）
static constexpr uint32_t UpperSpecial(uint32_t specialOp,
                                       uint32_t dest,
                                       uint32_t ft,
                                       uint32_t fs,
                                       bool eBit = false) {
    // bits 10:6 存 specialOp[6:2]，bits 5:0 必须置 0x3C 门控位并合入 specialOp[1:0]
    return (eBit ? kUpperEBit : 0u)
         | ((dest & 0xFu) << 21)
         | ((ft & 0x1Fu) << 16)
         | ((fs & 0x1Fu) << 11)
         | (((specialOp >> 2) & 0x1Fu) << 6)
         | 0x3Cu
         | (specialOp & 3u);
}

// Lower opHi==0x40 扩展指令编码器（适用于 MFIR=0x3D, XGKICK=0x38, ERSQRT=0x79, ERCPR=0x7A, WAITP=0x7B, EEXP=0x7E, MFP=0x64）
static constexpr uint32_t LowerSpecial(uint32_t funct2,
                                       uint32_t destOrFields,
                                       uint32_t ft,
                                       uint32_t fs) {
    // bit31=1 表示 opHi==0x40；bits 5:0 必须 >= 0x3C 才会进入 funct2 二级分发，否则 cycle 0 触发 reserved
    return 0x80000000u
         | ((destOrFields & 0xFu) << 21)
         | ((ft & 0x1Fu) << 16)
         | ((fs & 0x1Fu) << 11)
         | (((funct2 >> 2) & 0x1Fu) << 6)
         | 0x3Cu
         | (funct2 & 3u);
}

// 已逐位核验的代表性机器码常量（解码式：(w & 3u) | ((w >> 4) & 0x7Cu)）
static constexpr uint32_t kEncClip_F_ft2_fs1   = UpperSpecial(0x1Fu, 0xFu, 2u, 1u); // 0x01E209FFu
static constexpr uint32_t kEncItof0_F_ft2_fs1  = UpperSpecial(0x10u, 0xFu, 2u, 1u); // 0x01E2093Cu
static constexpr uint32_t kEncFtoi0_F_ft2_fs1  = UpperSpecial(0x14u, 0xFu, 2u, 1u); // 0x01E2097Cu
static constexpr uint32_t kEncMadda_F_ft2_fs1  = UpperSpecial(0x29u, 0xFu, 2u, 1u); // 0x01E20ABDu
static constexpr uint32_t kEncMfir_F_ft3_is1   = LowerSpecial(0x3Du, 0xFu, 3u, 1u); // 0x81E30BFDu
static constexpr uint32_t kEncXgKick_is1       = LowerSpecial(0x38u, 0x0u, 0u, 1u); // 0x80000BBCu
static constexpr uint32_t kEncErsqrt_fs1x      = LowerSpecial(0x79u, 0x0u, 0u, 1u); // 0x80000FBDu
static constexpr uint32_t kEncErcpr_fs1x       = LowerSpecial(0x7Au, 0x0u, 0u, 1u); // 0x80000FBEu
static constexpr uint32_t kEncWaitp            = LowerSpecial(0x7Bu, 0x0u, 0u, 0u); // 0x800007BFu
static constexpr uint32_t kEncEexp_fs1x        = LowerSpecial(0x7Eu, 0x0u, 0u, 1u); // 0x80000FFEu
static constexpr uint32_t kEncMfp_F_ft2        = LowerSpecial(0x64u, 0xFu, 2u, 0u); // 0x81E2067Cu

// Headless XGKICK 安全空结束 GIFtag：NLOOP=0, EOP=1 (bit15), FLG=0, NREG=1 (bit60)
static constexpr uint64_t kSafeEmptyGifTagLo   = (1ull << 60) | (1ull << 15);
static constexpr uint64_t kSafeEmptyGifTagHi   = 0ull;