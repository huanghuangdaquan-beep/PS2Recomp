// 落点 2：ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp（替换 EvaluateGlBatch 第 9 步 isSprite / isStrip / isFan）
    if (isSprite)
    {
        const GSVertex &v0 = batch.vertices[0];
        const GSVertex &v1 = batch.vertices[1];
        const GSVertex &prov = v1; // PS2 Sprite 颜色与 Z 取末顶点

        GSGlVertex tl = BuildVertex(v0, st, prov);
        GSGlVertex br = BuildVertex(v1, st, prov);
        // B6：FST=0 的 2D Sprite 先按各自 q 归一化到线性 UV，避免 v0.q != v1.q 时 tr/bl 透视错位
        if (!st.prim.fst)
        {
            if (std::abs(tl.q) > 1.0e-6f) { tl.s /= tl.q; tl.t /= tl.q; }
            if (std::abs(br.q) > 1.0e-6f) { br.s /= br.q; br.t /= br.q; }
            tl.q = 1.0f;
            br.q = 1.0f;
        }
        tl.z = br.z;
        tl.rgba = br.rgba;

        GSGlVertex tr = tl;
        tr.x = br.x;
        tr.s = br.s;

        GSGlVertex bl = tl;
        bl.y = br.y;
        bl.t = br.t;

        res.expandedVerts[expIdx++] = tl;
        res.expandedVerts[expIdx++] = tr;
        res.expandedVerts[expIdx++] = br;
        res.expandedVerts[expIdx++] = tl;
        res.expandedVerts[expIdx++] = br;
        res.expandedVerts[expIdx++] = bl;
    }
    else if (isStrip)
    {
        // B6：每片独立取自身末顶点作 provoking vertex（片 0 取 v2，片 1 取 v3）
        const GSVertex &prov0 = batch.vertices[2];
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[0], st, prov0);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[1], st, prov0);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov0);
        if (batch.vertexCount == 4u)
        {
            const GSVertex &prov1 = batch.vertices[3];
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov1);
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[1], st, prov1);
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[3], st, prov1);
        }
    }
    else if (isFan)
    {
        // B6：片 0 取 v2，片 1 取 v3
        const GSVertex &prov0 = batch.vertices[2];
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[0], st, prov0);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[1], st, prov0);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov0);
        if (batch.vertexCount == 4u)
        {
            const GSVertex &prov1 = batch.vertices[3];
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[0], st, prov1);
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov1);
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[3], st, prov1);
        }
    }