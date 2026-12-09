/* Kiyo Studio 0.4.0, part 1 (included in kiyo-studio.cpp before fx_active): the camera-off switch, follow me,
   the face-aimed studio light, .cube LUTs and the TEST frame clock. In-box Windows only: no models, no packages. */
static std::atomic<bool> g_privacy{false}, g_follow{false}, g_coach_on{false};
static std::atomic<bool> g_fx_on{false}, g_fx_ml{false}; /* the effects engine has work / needs the ML copy (studio-fx.inc) */
static std::mutex g_mlmx;            /* lock order: g_fmx first, then g_mlmx */
static double g_face_n[4];           /* the biggest face, 0..1 of the full camera frame (before follow's crop) */
static ULONGLONG g_face_at;          /* when it was seen; older than 1 s = no face */
static int g_face_count;
static double g_fol_cx = 0.5, g_fol_cy = 0.5, g_fol_z = 1.0;
static double g_crop[4] = {0, 0, 1, 1}; /* follow's crop: x0, y0, w, h (0..1 of the full frame) */
static std::vector<BYTE> g_mlbuf;    /* a full-frame copy for the ML thread, at most 1280 wide, every 200 ms */
static int g_mlw, g_mlh;
static ULONGLONG g_ml_at;
static bool g_ml_new;
static std::condition_variable g_mlcv; /* wakes the ML thread as soon as a frame copy lands */
static std::vector<ULONGLONG> g_ticks; /* frame arrival times while TEST runs */
static bool g_ticking;

/* The face, in the coordinates of the picture the preview shows (after follow's crop). */
static bool face_get(double o[4]) {
    std::lock_guard<std::mutex> l(g_mlmx);
    if (GetTickCount64() - g_face_at > 1000) return false;
    o[0] = (g_face_n[0] - g_crop[0]) / g_crop[2];
    o[1] = (g_face_n[1] - g_crop[1]) / g_crop[3];
    o[2] = g_face_n[2] / g_crop[2];
    o[3] = g_face_n[3] / g_crop[3];
    return true;
}

/* A 3D LUT from a .cube file: n*n*n RGB entries, red changes fastest. */
struct Lut { int n; std::vector<float> v; };
static std::shared_ptr<const Lut> g_lut;
static double lut_c(double x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
/* Tetrahedral interpolation (as Resolve does): 4 lookups instead of trilinear's 8, in float. */
static void lut_apply(const Lut &L, double &r, double &g, double &b) {
    const int n = L.n;
    const float m = (float)(n - 1);
    float fr = (float)lut_c(r) * m, fg = (float)lut_c(g) * m, fb = (float)lut_c(b) * m;
    int r0 = (int)fr, g0 = (int)fg, b0 = (int)fb;
    if (r0 > n - 2) r0 = n - 2;
    if (g0 > n - 2) g0 = n - 2;
    if (b0 > n - 2) b0 = n - 2;
    fr -= (float)r0;
    fg -= (float)g0;
    fb -= (float)b0;
    const size_t SR = 3, SG = (size_t)3 * n, SB = (size_t)3 * n * n;
    const float *p0 = L.v.data() + (size_t)b0 * SB + (size_t)g0 * SG + (size_t)r0 * SR;
    const float *p1 = p0 + SR + SG + SB; /* the far corner */
    const float *pa, *pb;
    float w0, wa, wb, w1;
    if (fr >= fg) {
        if (fg >= fb) { pa = p0 + SR; pb = p0 + SR + SG; w0 = 1 - fr; wa = fr - fg; wb = fg - fb; w1 = fb; }
        else if (fr >= fb) { pa = p0 + SR; pb = p0 + SR + SB; w0 = 1 - fr; wa = fr - fb; wb = fb - fg; w1 = fg; }
        else { pa = p0 + SB; pb = p0 + SR + SB; w0 = 1 - fb; wa = fb - fr; wb = fr - fg; w1 = fg; }
    } else {
        if (fb >= fg) { pa = p0 + SB; pb = p0 + SG + SB; w0 = 1 - fb; wa = fb - fg; wb = fg - fr; w1 = fr; }
        else if (fb >= fr) { pa = p0 + SG; pb = p0 + SG + SB; w0 = 1 - fg; wa = fg - fb; wb = fb - fr; w1 = fr; }
        else { pa = p0 + SG; pb = p0 + SR + SG; w0 = 1 - fg; wa = fg - fr; wb = fr - fb; w1 = fb; }
    }
    r = w0 * p0[0] + wa * pa[0] + wb * pb[0] + w1 * p1[0];
    g = w0 * p0[1] + wa * pa[1] + wb * pb[1] + w1 * p1[1];
    b = w0 * p0[2] + wa * pa[2] + wb * pb[2] + w1 * p1[2];
}
/* Reads a .cube file (Adobe/Resolve 3D LUT). Returns an empty pointer and a reason when it is not one. */
static std::shared_ptr<const Lut> lut_load(const std::wstring &path, std::wstring &why) {
    FILE *fp = _wfopen(path.c_str(), L"rb");
    if (!fp) { why = L"cannot open the file"; return nullptr; }
    auto L = std::make_shared<Lut>();
    L->n = 0;
    double lo[3] = {0, 0, 0}, hi[3] = {1, 1, 1};
    char line[512];
    while (fgets(line, sizeof line, fp)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\r' || *p == '\n' || !*p) continue;
        if (!strncmp(p, "LUT_3D_SIZE", 11)) { L->n = atoi(p + 11); if (L->n < 2 || L->n > 65) break; L->v.reserve((size_t)L->n * L->n * L->n * 3); continue; }
        if (!strncmp(p, "DOMAIN_MIN", 10)) { sscanf(p + 10, "%lf %lf %lf", &lo[0], &lo[1], &lo[2]); continue; }
        if (!strncmp(p, "DOMAIN_MAX", 10)) { sscanf(p + 10, "%lf %lf %lf", &hi[0], &hi[1], &hi[2]); continue; }
        if (!strncmp(p, "LUT_1D_SIZE", 11)) { L->n = -1; break; }
        if (isalpha((unsigned char)*p)) continue; /* TITLE and other keywords */
        double a, b, c;
        if (sscanf(p, "%lf %lf %lf", &a, &b, &c) != 3) continue;
        if (L->n < 2) break;
        L->v.push_back((float)((a - lo[0]) / (hi[0] - lo[0])));
        L->v.push_back((float)((b - lo[1]) / (hi[1] - lo[1])));
        L->v.push_back((float)((c - lo[2]) / (hi[2] - lo[2])));
        if (L->v.size() > (size_t)L->n * L->n * L->n * 3) break;
    }
    fclose(fp);
    if (L->n == -1) { why = L"a 1D LUT; Kiyo Studio reads 3D LUTs (LUT_3D_SIZE)"; return nullptr; }
    if (L->n < 2 || L->n > 65) { why = L"no LUT_3D_SIZE between 2 and 65"; return nullptr; }
    if (L->v.size() != (size_t)L->n * L->n * L->n * 3) { why = L"the number of entries does not match LUT_3D_SIZE"; return nullptr; }
    return L;
}

/* The picture apps get while the camera is off: 1280x720, drawn once. */
static const std::vector<BYTE> &privacy_card() {
    static std::vector<BYTE> px;
    if (!px.empty()) return px;
    const int W = KIYO_VCAM_W, H = KIYO_VCAM_H;
    px.assign((size_t)W * H * 4, 0);
    HDC dc = CreateCompatibleDC(NULL);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = W;
    bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    HBITMAP bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (bm && bits) {
        HGDIOBJ old = SelectObject(dc, bm);
        RECT r = {0, 0, W, H};
        HBRUSH bg = CreateSolidBrush(RGB(9, 11, 10));
        FillRect(dc, &r, bg);
        DeleteObject(bg);
        HFONT big = CreateFontW(-72, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Consolas");
        HFONT sml = CreateFontW(-28, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Consolas");
        SetBkMode(dc, TRANSPARENT);
        SelectObject(dc, big);
        SetTextColor(dc, RGB(0x44, 0xD6, 0x2C));
        RECT t = {0, H / 2 - 80, W, H / 2 + 10};
        DrawTextW(dc, L"CAMERA OFF", -1, &t, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, sml);
        SetTextColor(dc, RGB(0x8E, 0x9B, 0x91));
        RECT u = {0, H / 2 + 20, W, H / 2 + 70};
        DrawTextW(dc, L"Kiyo Studio privacy switch is on", -1, &u, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        GdiFlush();
        memcpy(px.data(), bits, px.size());
        for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
        SelectObject(dc, old);
        DeleteObject(big);
        DeleteObject(sml);
    }
    if (bm) DeleteObject(bm);
    DeleteDC(dc);
    return px;
}

/* Runs on the capture thread right after a frame lands in g_frame (g_fmx held): the TEST clock, the copy for the
   ML thread, and follow me (a smooth crop toward the face, zoom 1.4, back to the full picture without one). */
static void cap_post_copy() {
    ULONGLONG now = GetTickCount64();
    int w = g_fw, h = g_fh;
    if (w <= 0 || h <= 0) return;
    bool fol = g_follow;
    bool fxml = g_fx_ml, need_ml = fol || g_light == 6 || g_coach_on || fxml;
    std::lock_guard<std::mutex> l(g_mlmx);
    if (g_ticking) g_ticks.push_back(now);
    if (need_ml && now - g_ml_at >= (fxml ? 30u : 200u)) { /* effects: every frame, so the blur edge keeps up with movement */
        int s = (w + 1279) / 1280, mw = w / s, mh = h / s;
        g_mlbuf.resize((size_t)mw * mh * 4);
        for (int y = 0; y < mh; y++) {
            const UINT32 *src = (const UINT32 *)&g_frame[(size_t)y * s * w * 4];
            UINT32 *dst = (UINT32 *)&g_mlbuf[(size_t)y * mw * 4];
            for (int x = 0; x < mw; x++) dst[x] = src[x * s];
        }
        g_mlw = mw;
        g_mlh = mh;
        g_ml_at = now;
        g_ml_new = true;
        g_mlcv.notify_one();
    }
    double tx = 0.5, ty = 0.5, tz = 1.0;
    if (fol && now - g_face_at < 1000) { tx = g_face_n[0] + g_face_n[2] / 2; ty = g_face_n[1] + g_face_n[3] / 2; tz = 1.4; }
    if (!fol && g_fol_z < 1.002) { g_fol_z = 1.0; g_fol_cx = 0.5; g_fol_cy = 0.5; g_crop[0] = g_crop[1] = 0; g_crop[2] = g_crop[3] = 1; return; }
    g_fol_cx += (tx - g_fol_cx) * 0.08;
    g_fol_cy += (ty - g_fol_cy) * 0.08;
    g_fol_z += (tz - g_fol_z) * 0.05;
    double cw = 1.0 / g_fol_z, ch = cw;
    double x0 = g_fol_cx - cw / 2, y0 = g_fol_cy - ch / 2;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x0 > 1 - cw) x0 = 1 - cw;
    if (y0 > 1 - ch) y0 = 1 - ch;
    g_crop[0] = x0;
    g_crop[1] = y0;
    g_crop[2] = cw;
    g_crop[3] = ch;
    if (g_fol_z < 1.002) return;
    static thread_local std::vector<BYTE> out;
    static thread_local std::vector<int> xs;
    out.resize((size_t)w * h * 4);
    xs.resize((size_t)w);
    int px0 = (int)(x0 * w), py0 = (int)(y0 * h), pcw = (int)(cw * w), pch = (int)(ch * h);
    if (pcw < 1) pcw = 1;
    if (pch < 1) pch = 1;
    for (int x = 0; x < w; x++) xs[x] = px0 + x * pcw / w;
    for (int y = 0; y < h; y++) {
        const UINT32 *src = (const UINT32 *)&g_frame[(size_t)(py0 + y * pch / h) * w * 4];
        UINT32 *dst = (UINT32 *)&out[(size_t)y * w * 4];
        for (int x = 0; x < w; x++) dst[x] = src[xs[x]];
    }
    g_frame.swap(out);
}
static bool fx_active() { return fx_changed() || g_light != 0 || g_fxv[FX_SHARP] > 0 || std::atomic_load(&g_lut) != nullptr; }
