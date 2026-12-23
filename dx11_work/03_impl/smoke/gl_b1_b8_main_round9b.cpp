// round8b smoke 主入口：调用 B1-B8 离屏对照自检（runner 定义于 gl_b1_b8_selfcheck.cpp）
int RunGSGlSelfCheckB1ToB8();

int main()
{
    return RunGSGlSelfCheckB1ToB8();
}
