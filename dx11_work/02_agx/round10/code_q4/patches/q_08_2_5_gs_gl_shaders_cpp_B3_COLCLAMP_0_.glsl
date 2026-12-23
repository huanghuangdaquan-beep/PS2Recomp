// 替换原 fract(color.rgb)（fract(1.0)==0.0 会把 R=255 错折为 0）；
// PS2 GS COLCLAMP=0 为 8 位无符号掩码 (val & 0xFF)：255 保持 255，256 才回绕为 0。
if (uColClamp == 0u) {
    vec3 c255 = floor(color.rgb * 255.0 + 0.5);
    color.rgb = mod(c255, 256.0) / 255.0;
} else {
    color.rgb = clamp(color.rgb, 0.0, 1.0);
}