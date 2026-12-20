import io, sys
u = sys.argv[1]
p = r"C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\_work\read2\shards\%s.md" % u
for ln in io.open(p, encoding="utf-8", errors="replace"):
    if ln.startswith("ARCLINE"):
        print(ln.rstrip()[:150])