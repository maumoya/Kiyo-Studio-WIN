/* Kiyo Studio 0.4.0, part 2 (included in kiyo-studio.cpp before paint): the camera-off switch, the Kiyo Pro card,
   follow me, LUTs, zoom spots, TEST, COMPARE, DEVICE, COACH, guard, verify, camera access and the tab layout.
   In-box Windows only (WinRT FaceDetector and OcrEngine, SetupAPI, SAPI): no models, no packages, no network. */
static void set_control(const std::string &name, long v);
#define WM_APP_X (WM_APP + 20) /* wp: 1 verify result, 2 allow list, 3 OCR text, 4 guard ended; lp: new std::wstring */
#define TIMER_X 4

static void say_line(const std::wstring &s);
/* GAMER lives in studio-gamer.inc (included right after this file) */
static void gamer_card(Flow &f);
static bool gamer_switch(const std::wstring &id);
static bool gamer_button(const std::wstring &id);
static void gamer_tick();
static void gamer_start();
static void gamer_quit();

/* ---------- camera off (privacy) ---------- */
static std::thread g_pv_feed;
static void privacy_apply(bool on) {
    if (on != g_privacy.load()) {
        if (on) {
            g_privacy = true;
            preview_stop();
            {
                std::lock_guard<std::mutex> l(g_fmx);
                g_cap_err = L"Camera off: the Razer camera is closed and apps get a \"Camera off\" picture. Ctrl+Alt+K turns it back on.";
            }
            if (!g_pv_feed.joinable())
                g_pv_feed = std::thread([] { while (g_privacy && !g_quit) { vcam_feed(); Sleep(33); } });
            set_msg(L"Camera off.");
        } else {
            g_privacy = false;
            if (g_pv_feed.joinable()) g_pv_feed.join();
            {
                std::lock_guard<std::mutex> l(g_fmx);
                g_cap_err.clear();
            }
            if (!g_terms_open && !g_paused) preview_start();
            set_msg(L"Camera on.");
        }
    }
    reg_put(L"privacy-seen", on ? 1 : 0);
    InvalidateRect(g_wnd, NULL, FALSE);
}

/* ---------- small ini helpers for strings ---------- */
static std::wstring ini_get(const wchar_t *k, const wchar_t *def) {
    wchar_t b[1024];
    GetPrivateProfileStringW(L"studio", k, def, b, 1024, settings_path().c_str());
    return b;
}
static void ini_put(const wchar_t *k, const std::wstring &v) { WritePrivateProfileStringW(L"studio", k, v.c_str(), settings_path().c_str()); }

/* ---------- tab layout (the layout editor in APP) ---------- */
static std::vector<std::wstring> g_order = {L"CAMERA", L"EFFECTS", L"STYLE", L"COACH", L"CHECK", L"APP"};
static std::wstring g_hidden_tabs; /* "|COACH|" */
static std::wstring g_start_tab = L"EFFECTS";
static bool tab_hidden(const std::wstring &t) { return t != L"APP" && g_hidden_tabs.find(L"|" + t + L"|") != std::wstring::npos; }
static std::vector<std::wstring> tabs_shown() {
    std::vector<std::wstring> v;
    for (auto &t : g_order) if (!tab_hidden(t)) v.push_back(t);
    return v;
}
static void layout_save() {
    std::wstring o;
    for (auto &t : g_order) o += (o.empty() ? L"" : L",") + t;
    ini_put(L"TabOrder", o);
    ini_put(L"Hidden", g_hidden_tabs);
    ini_put(L"StartTab", g_start_tab);
}
static void layout_load() {
    std::wstring o = ini_get(L"TabOrder", L"");
    std::vector<std::wstring> v;
    size_t a = 0;
    while (!o.empty() && a <= o.size()) {
        size_t b = o.find(L',', a);
        std::wstring t = o.substr(a, b == std::wstring::npos ? std::wstring::npos : b - a);
        if (std::find(g_order.begin(), g_order.end(), t) != g_order.end() && std::find(v.begin(), v.end(), t) == v.end()) v.push_back(t);
        if (b == std::wstring::npos) break;
        a = b + 1;
    }
    for (auto &t : g_order) if (std::find(v.begin(), v.end(), t) == v.end()) v.push_back(t);
    g_order = v;
    g_hidden_tabs = ini_get(L"Hidden", L"");
    g_start_tab = ini_get(L"StartTab", L"EFFECTS");
    if (std::find(g_order.begin(), g_order.end(), g_start_tab) == g_order.end() || tab_hidden(g_start_tab)) g_start_tab = L"EFFECTS";
    if (tab_hidden(g_start_tab)) g_start_tab = L"APP";
    g_tab = g_start_tab;
}

/* ---------- Kiyo Pro / Pro Ultra extras ---------- */
static const wchar_t *PRO_FOV_N[] = {L"wide", L"medium", L"narrow"}, *PRO_HDR_N[] = {L"off", L"on"},
                     *PRO_HDRM_N[] = {L"dark", L"bright"}, *PRO_AF_N[] = {L"responsive", L"passive"};
static void pro_x(Flow &f) {
    if (g_usb != L"1532:0e05" && g_usb != L"1532:0e08") return;
    section(f, g_usb == L"1532:0e08" ? L"Kiyo Pro Ultra" : L"Kiyo Pro", L"set here; the camera does not report them");
    card(f, [](Flow &in) {
        text(in.d, L"Field of view (103 / 90 / 80 degrees)", {in.x, in.y, in.x + in.w, in.y + S(16)}, f_ui, C_TEXT);
        in.y += S(22);
        chip_row(in, PRO_FOV_N, 3, (int)reg_get(L"ProFov", 9), L"pro:fov:");
        text(in.d, L"HDR", {in.x, in.y, in.x + in.w, in.y + S(16)}, f_ui, C_TEXT);
        in.y += S(22);
        chip_row(in, PRO_HDR_N, 2, (int)reg_get(L"ProHdr", 9), L"pro:hdr:");
        text(in.d, L"HDR mode", {in.x, in.y, in.x + in.w, in.y + S(16)}, f_ui, C_TEXT);
        in.y += S(22);
        chip_row(in, PRO_HDRM_N, 2, (int)reg_get(L"ProHdrMode", 9), L"pro:hdrm:");
        text(in.d, L"Autofocus", {in.x, in.y, in.x + in.w, in.y + S(16)}, f_ui, C_TEXT);
        in.y += S(22);
        chip_row(in, PRO_AF_N, 2, (int)reg_get(L"ProAf", 9), L"pro:af:");
        para(in, L"Sent with kiyoctl razer (Razer's own extension-unit commands). They stay until the camera is unplugged.", C_SECOND, f_small);
    });
}

/* ---------- SCREEN: follow me, LUT ---------- */
static std::wstring g_lut_name;
static void lut_set(const std::wstring &path, bool tell) {
    if (path.empty()) {
        std::atomic_store(&g_lut, std::shared_ptr<const Lut>());
        g_lut_name.clear();
        ini_put(L"LutFile", L"");
        if (tell) set_msg(L"LUT off.");
        return;
    }
    std::wstring why;
    auto L = lut_load(path, why);
    if (!L) { if (tell) set_msg(L"Not a LUT Kiyo Studio can use: " + why + L".", true); return; }
    std::atomic_store(&g_lut, L);
    g_lut_name = path.substr(path.find_last_of(L"\\/") + 1);
    ini_put(L"LutFile", path);
    if (tell) set_msg(L"LUT on: " + g_lut_name + L" (" + std::to_wstring(L->n) + L" points a side).");
}
static void smart_x(Flow &f) {
    section(f, L"Smart framing", g_face_count > 0 && GetTickCount64() - g_face_at < 1000 ? L"face found" : L"");
    card(f, [](Flow &in) {
        switch_row(in, L"Follow me", L"Keeps your face centred (Windows' face detector).", g_follow, L"follow");
        para(in, L"The STUDIO light (below) aims at your face too. Both run on this PC with Windows' in-box face detector; "
                 L"no picture leaves it.", C_SECOND, f_small);
    });
    section(f, L"Look (LUT)", g_lut_name.empty() ? L"off" : g_lut_name);
    card(f, [](Flow &in) {
        int w1 = button_w(in.d, L"LOAD .CUBE"), w2 = button_w(in.d, L"LUT OFF");
        outline_button(in.d, {in.x, in.y, in.x + w1, in.y + S(26)}, L"LOAD .CUBE", C_NEON, true, L"lut:load");
        outline_button(in.d, {in.x + w1 + S(8), in.y, in.x + w1 + S(8) + w2, in.y + S(26)}, L"LUT OFF", C_SECOND, !g_lut_name.empty(), L"lut:off");
        in.y += S(34);
        para(in, L"A 3D .cube file (Resolve, Premiere, OBS). Applied after the picture sliders, in the preview and the virtual camera.", C_SECOND, f_small);
    });
}

/* ---------- PRESETS: zoom spots ---------- */
static const wchar_t *SPOT_N[] = {L"spot 1", L"spot 2", L"spot 3"}, *SET_N[] = {L"set 1", L"set 2", L"set 3"};
static void presets_x(Flow &f) {
    section(f, L"Zoom spots", L"zoom-abs");
    card(f, [](Flow &in) {
        chip_row(in, SPOT_N, 3, -1, L"spot:go:");
        chip_row(in, SET_N, 3, -1, L"spot:set:");
        std::wstring s;
        for (int i = 1; i <= 3; i++) {
            DWORD v = reg_get((L"zoomspot" + std::to_wstring(i)).c_str(), 0);
            s += L"SPOT " + std::to_wstring(i) + L": " + (v ? std::to_wstring(v) : L"empty") + (i < 3 ? L"    " : L"");
        }
        para(in, s + L"\nSET stores the zoom you have now; SPOT goes back to it.", C_SECOND, f_small);
    });
}

/* ---------- TEST: a 5 second picture check ---------- */
struct TestRes { bool ok; std::wstring cam, note; int w, h, colors; double mp, fps, drop, noise, lum, score; };
static int g_test_state; /* 0 idle, 1 running */
static ULONGLONG g_test_t0;
static TestRes g_test_last = {};
static double immerkaer(const std::vector<BYTE> &px, int w, int h) {
    int s = w > 320 ? w / 320 : 1, W = w / s, H = h / s;
    if (W < 3 || H < 3) return 0;
    std::vector<double> y((size_t)W * H);
    for (int j = 0; j < H; j++)
        for (int i = 0; i < W; i++) {
            const BYTE *p = &px[((size_t)j * s * w + (size_t)i * s) * 4];
            y[(size_t)j * W + i] = 0.114 * p[0] + 0.587 * p[1] + 0.299 * p[2];
        }
    double sum = 0;
    for (int j = 1; j < H - 1; j++)
        for (int i = 1; i < W - 1; i++) {
            const double *a = &y[(size_t)(j - 1) * W + i], *b = &y[(size_t)j * W + i], *c = &y[(size_t)(j + 1) * W + i];
            double v = a[-1] - 2 * a[0] + a[1] - 2 * b[-1] + 4 * b[0] - 2 * b[1] + c[-1] - 2 * c[0] + c[1];
            sum += fabs(v);
        }
    return sum * sqrt(3.14159265358979 / 2) / (6.0 * (W - 2) * (H - 2));
}
static TestRes test_measure() {
    TestRes r = {};
    std::vector<BYTE> px;
    int w, h;
    {
        std::lock_guard<std::mutex> l(g_fmx);
        w = g_fw;
        h = g_fh;
        if (w > 0 && h > 0 && g_frame.size() >= (size_t)w * h * 4) px.assign(g_frame.begin(), g_frame.begin() + (size_t)w * h * 4);
    }
    std::vector<ULONGLONG> t;
    {
        std::lock_guard<std::mutex> l(g_mlmx);
        g_ticking = false;
        t.swap(g_ticks);
    }
    r.cam = g_camname;
    if (px.empty() || t.size() < 3) { r.note = L"No picture: start the preview (and close other apps using the camera)."; return r; }
    r.ok = true;
    r.w = w;
    r.h = h;
    r.mp = w * (double)h / 1e6;
    r.fps = (t.size() - 1) * 1000.0 / (double)(t.back() - t.front() ? t.back() - t.front() : 1);
    std::vector<ULONGLONG> gaps;
    for (size_t i = 1; i < t.size(); i++) gaps.push_back(t[i] - t[i - 1]);
    std::vector<ULONGLONG> sorted = gaps;
    std::sort(sorted.begin(), sorted.end());
    double med = (double)sorted[sorted.size() / 2];
    int drops = 0;
    for (auto g : gaps) if (g > 1.8 * med) drops++;
    r.drop = drops / (double)gaps.size();
    r.noise = immerkaer(px, w, h);
    double sum = 0;
    std::vector<unsigned long long> bits((size_t)1 << 18, 0); /* 2^24 colours, 2 MB */
    for (size_t i = 0; i < px.size(); i += 4) {
        sum += 0.114 * px[i] + 0.587 * px[i + 1] + 0.299 * px[i + 2];
        unsigned c = px[i] | (px[i + 1] << 8) | (px[i + 2] << 16);
        bits[c >> 6] |= 1ull << (c & 63);
    }
    r.lum = sum / (px.size() / 4) / 255.0;
    int colors = 0;
    for (auto b : bits) { while (b) { b &= b - 1; colors++; } }
    r.colors = colors;
    double s = 25 * (std::min)(r.mp / 2.07, 1.0) + 25 * (std::min)(r.fps / 30, 1.0) * (1 - r.drop) + 20 * (std::max)(0.0, 1 - r.noise / 8) +
               15 * (1 - 2 * fabs(r.lum - 0.5)) + 15 * (std::min)(colors / 250000.0, 1.0);
    r.score = s;
    if (r.lum < 0.3) r.note = L"Dark picture: add light in front of you.";
    else if (r.lum > 0.75) r.note = L"Bright picture: lower exposure or move away from the window.";
    else if (r.noise > 6) r.note = L"Grainy picture: more light lets the camera lower its gain.";
    else if (r.fps < 25) r.note = L"Low frame rate: more light, or turn off low-light compensation.";
    else if (r.drop > 0.05) r.note = L"Dropped frames: try another USB port (USB 3 for the Kiyo Pro).";
    else r.note = L"Good picture.";
    return r;
}
static bool test_begin() {
    bool have;
    {
        std::lock_guard<std::mutex> l(g_fmx);
        have = g_fw > 0;
    }
    if (!g_cap_run || !have || g_privacy) { set_msg(L"TEST needs the preview running (camera on, not paused).", true); return false; }
    {
        std::lock_guard<std::mutex> l(g_mlmx);
        g_ticks.clear();
        g_ticking = true;
    }
    g_test_state = 1;
    g_test_t0 = GetTickCount64();
    set_msg(L"Testing for 5 seconds\x2026");
    return true;
}
static void res_rows(Flow &in, const TestRes &r) {
    wchar_t b[160];
    struct Row { const wchar_t *k; std::wstring v; };
    swprintf(b, 160, L"%dx%d (%.1f MP)", r.w, r.h, r.mp);
    std::wstring res = b;
    swprintf(b, 160, L"%.1f fps, %.0f%% dropped", r.fps, r.drop * 100);
    std::wstring fps = b;
    swprintf(b, 160, L"%.1f (under 3 is clean)", r.noise);
    std::wstring noise = b;
    swprintf(b, 160, L"%.0f%% (about 50%% is right)", r.lum * 100);
    std::wstring lum = b;
    std::wstring cols = std::to_wstring(r.colors);
    const Row rows[] = {{L"Resolution", res}, {L"Frame rate", fps}, {L"Noise", noise}, {L"Brightness", lum}, {L"Colours", cols}};
    for (const Row &x : rows) {
        RECT rr = {in.x, in.y, in.x + in.w, in.y + S(16)};
        text(in.d, x.k, rr, f_ui, C_TEXT);
        text(in.d, x.v, rr, f_mono, C_SECOND, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        in.y += S(20);
    }
}
static std::wstring grade(double s) { return s >= 85 ? L"excellent" : s >= 70 ? L"good" : s >= 50 ? L"fair" : L"poor"; }
static void tab_test(Flow &f) {
    section(f, L"Picture test", g_test_state ? L"running" : L"5 seconds");
    card(f, [](Flow &in) {
        const wchar_t *l = g_test_state ? L"TESTING\x2026" : L"RUN TEST";
        int w = button_w(in.d, l);
        outline_button(in.d, {in.x, in.y, in.x + w, in.y + S(26)}, l, C_NEON, !g_test_state, L"test:run");
        in.y += S(34);
        para(in, L"Measures the live picture: resolution, frame rate and dropped frames, noise, brightness and colours, "
                 L"and gives a score out of 100. Nothing is saved or sent.", C_SECOND, f_small);
    });
    const TestRes &r = g_test_last;
    if (!r.ok && r.note.empty()) return;
    section(f, L"Result", r.cam);
    card(f, [&r](Flow &in) {
        if (!r.ok) { para(in, r.note, C_DANGER, f_ui); return; }
        RECT rr = {in.x, in.y, in.x + in.w, in.y + S(30)};
        wchar_t b[64];
        swprintf(b, 64, L"%.0f / 100", r.score);
        text(in.d, b, rr, f_title, C_NEON);
        text(in.d, grade(r.score), rr, f_monob, C_SECOND, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        in.y += S(38);
        res_rows(in, r);
        para(in, r.note, C_TEXT, f_small);
    }, true);
}

/* ---------- COMPARE: the same test on every camera, one after another ---------- */
static int g_cmp_state, g_cmp_i, g_cmp_pick0;
static ULONGLONG g_cmp_t0, g_cmp_seen;
static std::vector<TestRes> g_cmp_res;
static std::vector<Cam> g_cmp_cams;
static void cmp_next() {
    g_cmp_i++;
    if (g_cmp_i >= (int)g_cmp_cams.size()) {
        g_cmp_state = 0;
        g_pick = g_cmp_pick0;
        enqueue(L"show --json", TAG_SHOW);
        set_msg(L"Compare done.");
        return;
    }
    g_pick = g_cmp_cams[g_cmp_i].index;
    enqueue(L"show --json", TAG_SHOW);
    g_cmp_state = 1;
    g_cmp_t0 = GetTickCount64();
    g_cmp_seen = 0;
    set_msg(L"Compare: opening " + g_cmp_cams[g_cmp_i].name + L"\x2026");
}
static void cmp_tick() {
    if (!g_cmp_state) return;
    ULONGLONG now = GetTickCount64();
    if (g_cmp_state == 1) {
        bool have;
        {
            std::lock_guard<std::mutex> l(g_fmx);
            have = g_fw > 0;
        }
        bool here = g_usb == g_cmp_cams[g_cmp_i].usb && g_cap_run && have;
        if (here && !g_cmp_seen) g_cmp_seen = now;
        if (g_cmp_seen && now - g_cmp_seen >= 1500) { if (test_begin()) g_cmp_state = 2; }
        else if (now - g_cmp_t0 > 8000) {
            TestRes r = {};
            r.cam = g_cmp_cams[g_cmp_i].name;
            r.note = L"no picture in 8 s";
            g_cmp_res.push_back(r);
            cmp_next();
        }
    } else if (g_cmp_state == 2 && !g_test_state) {
        TestRes r = g_test_last;
        r.cam = g_cmp_cams[g_cmp_i].name;
        g_cmp_res.push_back(r);
        cmp_next();
    }
}
static void tab_compare(Flow &f) {
    section(f, L"Compare cameras", std::to_wstring(g_cams.size()) + L" found");
    card(f, [](Flow &in) {
        const wchar_t *l = g_cmp_state ? L"COMPARING\x2026" : L"COMPARE ALL";
        int w = button_w(in.d, l);
        outline_button(in.d, {in.x, in.y, in.x + w, in.y + S(26)}, l, C_NEON, !g_cmp_state && !g_cams.empty() && !g_privacy, L"cmp:run");
        in.y += S(34);
        para(in, L"Opens each camera in turn, waits for the picture to settle and runs the 5 second TEST on it, "
                 L"then goes back to the camera you had. Same light, same scene: the score shows which camera is better here.", C_SECOND, f_small);
    });
    if (g_cmp_res.empty()) return;
    int best = -1;
    for (size_t i = 0; i < g_cmp_res.size(); i++) if (g_cmp_res[i].ok && (best < 0 || g_cmp_res[i].score > g_cmp_res[best].score)) best = (int)i;
    for (size_t i = 0; i < g_cmp_res.size(); i++) {
        const TestRes &r = g_cmp_res[i];
        wchar_t b[64];
        swprintf(b, 64, L"%.0f / 100", r.score);
        section(f, r.cam, r.ok ? std::wstring(b) + ((int)i == best ? L"  best" : L"") : L"failed");
        card(f, [&r](Flow &in) {
            if (!r.ok) { para(in, r.note, C_DANGER, f_small); return; }
            res_rows(in, r);
        }, (int)i == best);
    }
}

/* ---------- DEVICE: what Windows knows about the camera ---------- */
static std::vector<DevInfo> g_devs;
static ULONGLONG g_devs_at;
static const wchar_t *razer_model(const std::wstring &vp) {
    if (vp == L"1532:0e03") return L"Razer Kiyo";
    if (vp == L"1532:0e05") return L"Razer Kiyo Pro";
    if (vp == L"1532:0e08") return L"Razer Kiyo Pro Ultra";
    if (vp == L"1532:0e0a") return L"Razer Kiyo V2 Pro";
    if (vp == L"1532:0e0c") return L"Razer Kiyo V2 X";
    return L"";
}
static void tab_device(Flow &f) {
    if (GetTickCount64() - g_devs_at > 3000) { g_devs_at = GetTickCount64(); g_devs.clear(); dev_list(g_devs); }
    section(f, L"USB cameras", std::to_wstring(g_devs.size()) + L" present");
    if (g_devs.empty()) card(f, [](Flow &in) { para(in, L"No USB camera found.", C_SECOND, f_ui); });
    for (const DevInfo &dv : g_devs) {
        std::wstring vp = dv.vidpid;
        for (auto &c : vp) c = (wchar_t)towlower(c);
        std::wstring model = razer_model(vp);
        bool pro = vp == L"1532:0e05" || vp == L"1532:0e08" || vp == L"1532:0e0a";
        bool warn = pro && dv.speed_code >= 0 && dv.speed_code < 3;
        card(f, [&](Flow &in) {
            RECT r = {in.x, in.y, in.x + in.w, in.y + S(18)};
            text(in.d, model.empty() ? dv.name : model, r, f_uib, C_TEXT);
            text(in.d, vp == g_usb ? L"in Kiyo Studio" : L"", r, f_mono, C_NEON, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            in.y += S(24);
            struct Row { const wchar_t *k; std::wstring v; };
            const Row rows[] = {{L"Windows name", dv.name}, {L"USB id", dv.vidpid}, {L"Hardware revision", dv.rev.empty() ? L"n/a" : dv.rev},
                                {L"Driver", dv.driver.empty() ? L"n/a" : dv.driver}, {L"USB speed", dv.speed}};
            for (const Row &x : rows) {
                RECT rr = {in.x, in.y, in.x + in.w, in.y + S(16)};
                text(in.d, x.k, rr, f_ui, C_SECOND);
                text(in.d, x.v, rr, f_mono, C_TEXT, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
                in.y += S(20);
            }
            if (warn) para(in, L"This camera is on a USB 2 link: it needs USB 3 for 4K and 60 fps. Use a blue (USB 3) port, no hub.", C_DANGER, f_small);
        }, warn);
    }
    para(f, L"Read from Windows (SetupAPI and the USB hub). The firmware version is not readable on Windows without Razer Synapse.", C_SECOND, f_small);
}

/* ---------- COACH: reads a screen you film and says the next step ---------- */
struct CoachStep { const wchar_t *key, *say; const char *phrases[8]; };
struct CoachProc { const wchar_t *name; const CoachStep *steps; int n; };
static const CoachStep BIOS[] = {
    {L"DEL", L"Restart the PC and tap Delete while the logo shows.", {"press del", "del to enter", "entering setup", "bios setup", "del:", 0}},
    {L"\x2192", L"Use the arrow keys to reach the flash tool, usually under Advanced or Tools.", {"advanced", "tools", "utility", "m-flash", "ez flash", "q-flash", 0}},
    {L"ENTER", L"Open the BIOS update tool and press Enter.", {"flash", "update bios", "bios update", "instant flash", 0}},
    {L"fs0", L"In the shell, type f s 0 colon, then Enter.", {"shell>", "fs0", "efi shell", "mapping table", 0}},
    {L".bin", L"Pick the update file for your board on the USB stick.", {".bin", ".cap", ".rom", "select file", "file name", 0}},
    {L"YES", L"Check the file name, then confirm with Yes.", {"are you sure", "confirm", "proceed", "y/n", 0}},
    {L"HANDS OFF", L"Updating. Hands off: do not turn off the PC or press any key.", {"do not turn off", "do not power off", "updating", "flashing", "erasing", "writing", "verifying", 0}},
    {L"WAIT", L"Done. Let it restart on its own; the first start can take a few minutes.", {"complete", "success", "finished", "rebooting", "restart", 0}},
};
static const CoachStep MAC[] = {
    {L"\xF8FF", L"Open System Settings, General, Software Update.", {"software update", "general", "system settings", 0}},
    {L"UPDATE", L"Click Update Now.", {"update now", "upgrade now", "restart now", 0}},
    {L"AGREE", L"Read the terms and click Agree.", {"agree", "terms", "license", 0}},
    {L"PASSWORD", L"Type your Mac password yourself.", {"password", "enter your password", "administrator", 0}},
    {L"WAIT", L"Downloading. Keep the Mac plugged in.", {"downloading", "preparing", "remaining", 0}},
    {L"HANDS OFF", L"Restarting to install. Hands off until the login screen.", {"restarting", "installing", "about ", "minutes remaining", 0}},
    {L"LOG IN", L"Done. Log in as usual.", {"log in", "login", "enter password", "touch id", 0}},
};
static const CoachStep WIN[] = {
    {L"\x229E", L"Open Settings, Windows Update.", {"windows update", "check for updates", "settings", 0}},
    {L"INSTALL", L"Click Download and install.", {"download & install", "download and install", "install all", "install now", 0}},
    {L"WAIT", L"Downloading and preparing. You can keep working.", {"downloading", "installing - ", "pending install", "%", 0}},
    {L"RESTART", L"Save your work, then click Restart now.", {"restart now", "restart required", "schedule the restart", 0}},
    {L"HANDS OFF", L"Working on updates. Hands off: do not turn off the PC.", {"working on updates", "don't turn off", "do not turn off", "configuring", 0}},
    {L"SIGN IN", L"Done. Sign in as usual.", {"sign in", "pin", "password", "welcome", 0}},
};
static const CoachStep INST[] = {
    {L"OPEN", L"Run the setup file you downloaded from the maker's site.", {"setup", "welcome to", "wizard", 0}},
    {L"LICENSE", L"Read the license, then accept it if you agree.", {"license", "agreement", "i accept", "i agree", 0}},
    {L"FOLDER", L"Keep the suggested folder unless you need another one.", {"folder", "destination", "location", "browse", 0}},
    {L"INSTALL", L"Click Install.", {"install", "ready to install", 0}},
    {L"WAIT", L"Installing. Wait for it to finish.", {"installing", "please wait", "copying", "extracting", 0}},
    {L"FINISH", L"Done. Click Finish.", {"finish", "completed", "successfully", 0}},
};
static const CoachProc PROCS[] = {{L"bios", BIOS, 8}, {L"mac", MAC, 7}, {L"windows", WIN, 6}, {L"installer", INST, 6}};
static const wchar_t *PROC_N[] = {L"bios", L"mac", L"windows", L"installer"};
static int g_coach_proc = 0, g_coach_step = -1, g_coach_cand = -1, g_coach_cand_n = 0;
static bool g_coach_voice = true, g_coach_error = false, g_coach_stall_said = false;
static ULONGLONG g_coach_t0, g_coach_step_at, g_coach_ocr_at;
static int g_coach_ocr_rc = 0;
static std::wstring g_coach_seen, g_coach_keys;
static std::deque<std::wstring> g_coach_log;
static void coach_log(const std::wstring &s) {
    ULONGLONG t = (GetTickCount64() - g_coach_t0) / 1000;
    wchar_t b[16];
    swprintf(b, 16, L"%02u:%02u ", (unsigned)(t / 60), (unsigned)(t % 60));
    g_coach_log.push_front(b + s);
    while (g_coach_log.size() > 40) g_coach_log.pop_back();
}
static void say_line(const std::wstring &s) { if (g_coach_voice) ml_say(s); }
static void coach_start(bool on) {
    g_coach_on = on;
    if (on) {
        g_coach_t0 = GetTickCount64();
        g_coach_step = g_coach_cand = -1;
        g_coach_cand_n = 0;
        g_coach_error = g_coach_stall_said = false;
        g_coach_log.clear();
        g_coach_seen.clear();
        g_coach_keys.clear();
        coach_log(L"started: " + std::wstring(PROCS[g_coach_proc].name));
        say_line(L"Coach on. Point the camera at the screen.");
    } else coach_log(L"stopped");
}
static void coach_text(int rc, const std::wstring &all) {
    g_coach_ocr_rc = rc;
    g_coach_ocr_at = GetTickCount64();
    if (!g_coach_on) return;
    std::string low;
    for (wchar_t c : all) low += c < 128 ? (char)tolower((int)c) : ' ';
    g_coach_seen = all.size() > 400 ? all.substr(0, 400) + L"\x2026" : all;
    const CoachProc &P = PROCS[g_coach_proc];
    int best = -1, best_n = 0;
    for (int i = 0; i < P.n; i++) {
        int n = 0;
        for (int k = 0; k < 8 && P.steps[i].phrases[k]; k++) if (low.find(P.steps[i].phrases[k]) != std::string::npos) n++;
        if (n > 0 && n >= best_n) { best = i; best_n = n; } /* a tie goes to the later step */
    }
    static const char *ERR[] = {"error", "failed", "failure", "invalid", "not found", "mismatch", "corrupt", "unsupported"};
    bool err = false;
    for (const char *e : ERR) if (low.find(e) != std::string::npos) err = true;
    if (err && !g_coach_error) { coach_log(L"error words on screen"); say_line(L"The screen shows an error. Stop, read it, and do not turn anything off."); }
    g_coach_error = err;
    static const char *HANDS[] = {"do not turn off", "do not power off", "don't turn off", "do not unplug", "do not remove"};
    for (const char *e : HANDS)
        if (low.find(e) != std::string::npos && best >= 0 && wcscmp(P.steps[best].key, L"HANDS OFF")) {
            for (int i = 0; i < P.n; i++) if (!wcscmp(P.steps[i].key, L"HANDS OFF")) best = i;
        }
    try {
        std::wregex key(L"\\b(F1[0-2]|F[1-9]|DEL|ESC|ENTER|TAB|Y/N|YES|NO)\\b", std::regex_constants::icase);
        std::wstring keys;
        int nk = 0;
        for (std::wsregex_iterator it(all.begin(), all.end(), key), end; it != end && nk < 6; ++it, ++nk) keys += (keys.empty() ? L"" : L"  ") + it->str();
        g_coach_keys = keys;
    } catch (...) { g_coach_keys.clear(); }
    if (best < 0 || best == g_coach_step) { g_coach_cand_n = 0; return; }
    if (best == g_coach_cand) g_coach_cand_n++;
    else { g_coach_cand = best; g_coach_cand_n = 1; }
    if (g_coach_cand_n < 2) return; /* two reads in a row before the step changes */
    g_coach_step = best;
    g_coach_step_at = GetTickCount64();
    g_coach_stall_said = false;
    coach_log(std::wstring(P.steps[best].key) + L": " + P.steps[best].say);
    say_line(P.steps[best].say);
}
static void coach_tick() {
    if (!g_coach_on || g_coach_step < 0 || g_coach_stall_said) return;
    if (GetTickCount64() - g_coach_step_at > 900000) {
        g_coach_stall_said = true;
        coach_log(L"no change in 15 minutes");
        say_line(L"Still on this step after 15 minutes. If the screen has not changed, ask for help before turning anything off.");
    }
}
static void tab_coach(Flow &f) {
    section(f, L"Screen coach", g_coach_on ? L"watching" : L"off");
    card(f, [](Flow &in) {
        chip_row(in, PROC_N, 4, g_coach_proc, L"coach:p:");
        const wchar_t *l = g_coach_on ? L"STOP" : L"START";
        int w = button_w(in.d, l), w2 = button_w(in.d, L"REPEAT");
        outline_button(in.d, {in.x, in.y, in.x + w, in.y + S(26)}, l, C_NEON, !g_privacy, L"coach:go");
        outline_button(in.d, {in.x + w + S(8), in.y, in.x + w + S(8) + w2, in.y + S(26)}, L"REPEAT", C_SECOND, g_coach_step >= 0, L"coach:repeat");
        in.y += S(34);
        switch_row(in, L"Talk", L"Says each step out loud (Windows' own voice, on this PC).", g_coach_voice, L"coachvoice");
        para(in, L"Point the camera at the screen you are updating (a BIOS, a Mac, Windows Update, an installer). Coach reads it "
                 L"with Windows' in-box text recognition and says the next step. It never presses anything itself.", C_SECOND, f_small);
    });
    const CoachProc &P = PROCS[g_coach_proc];
    /* the Mac's step checklist: done, current, still to do */
    section(f, L"Steps", std::to_wstring(P.n));
    card(f, [&P](Flow &in) {
        for (int i = 0; i < P.n; i++) {
            bool done = i < g_coach_step, cur = i == g_coach_step;
            RECT r = {in.x, in.y, in.x + in.w, in.y + S(20)};
            text(in.d, done ? L"\x2714" : cur ? L"\x25B6" : L"\x25CB", {r.left, r.top, r.left + S(18), r.bottom}, f_monob,
                 done || cur ? C_NEON : C_SECOND, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            int kw = cur ? text_w(in.d, P.steps[i].key, f_monob) + S(8) : 0;
            text(in.d, std::to_wstring(i + 1) + L". " + P.steps[i].say, {r.left + S(24), r.top, r.right - kw, r.bottom}, cur ? f_uib : f_small,
                 cur ? C_TEXT : C_SECOND, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            if (cur) text(in.d, P.steps[i].key, {r.right - kw, r.top, r.right, r.bottom}, f_monob, hex(0xFFD60A), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            in.y += S(22);
        }
    });
    if (!g_coach_on && g_coach_log.empty()) return;
    section(f, L"Now", g_coach_step >= 0 ? L"step " + std::to_wstring(g_coach_step + 1) + L" of " + std::to_wstring(P.n) : L"looking");
    card(f, [&P](Flow &in) {
        if (g_coach_ocr_rc < 0) { para(in, L"No text recognition language on this PC: add one in Settings > Time & language > Language.", C_DANGER, f_small); return; }
        if (g_coach_step < 0) { para(in, L"Looking for a screen I know\x2026 Fill the picture with the screen, no glare.", C_SECOND, f_ui); }
        else {
            RECT r = {in.x, in.y, in.x + in.w, in.y + S(30)};
            text(in.d, P.steps[g_coach_step].key, r, f_title, wcscmp(P.steps[g_coach_step].key, L"HANDS OFF") ? C_NEON : C_DANGER);
            in.y += S(36);
            para(in, P.steps[g_coach_step].say, C_TEXT, f_ui);
        }
        if (g_coach_error) para(in, L"Error words on the screen: stop and read it.", C_DANGER, f_uib);
        if (!g_coach_keys.empty()) para(in, L"Keys on screen: " + g_coach_keys, C_SECOND, f_mono);
    }, g_coach_step >= 0);
    section(f, L"Log", std::to_wstring(g_coach_log.size()));
    card(f, [](Flow &in) {
        std::wstring s;
        for (size_t i = 0; i < g_coach_log.size() && i < 12; i++) s += g_coach_log[i] + L"\n";
        para(in, s.empty() ? L"(empty)" : s, C_SECOND, f_mono);
        if (!g_coach_seen.empty()) para(in, L"Last read: " + g_coach_seen, C_SECOND, f_small);
    });
}

/* ---------- the ML thread: faces every 200 ms, text every 700 ms (COACH only) ---------- */
static std::thread g_ml;
static void ml_loop() {
    ml_thread_init();
    std::vector<BYTE> buf, gray;
    int w = 0, h = 0;
    ULONGLONG last_face = 0, last_ocr = 0;
    while (!g_quit) {
        {
            std::unique_lock<std::mutex> ul(g_mlmx);
            g_mlcv.wait_for(ul, std::chrono::milliseconds(50), [] { return g_ml_new || g_quit; });
        }
        bool coach = g_coach_on, faces = g_follow || g_light == 6, fx = g_fx_ml;
        if (!coach && !faces && !fx) { Sleep(50); continue; }
        {
            std::lock_guard<std::mutex> l(g_mlmx);
            if (!g_ml_new) continue;
            buf = g_mlbuf;
            w = g_mlw;
            h = g_mlh;
            g_ml_new = false;
        }
        if (fx) fx_ml_pass(buf, w, h);
        ULONGLONG now = GetTickCount64();
        if (faces && now - last_face >= 200) {
            last_face = now;
            gray.resize((size_t)w * h);
            for (size_t i = 0; i < gray.size(); i++) gray[i] = (BYTE)((buf[i * 4] * 29 + buf[i * 4 + 1] * 150 + buf[i * 4 + 2] * 77) >> 8);
            MlFace fc[8];
            int n = ml_faces(gray.data(), w, h, fc, 8);
            std::lock_guard<std::mutex> l(g_mlmx);
            g_face_count = n;
            if (n > 0) {
                int bi = 0;
                for (int i = 1; i < n; i++) if (fc[i].w * fc[i].h > fc[bi].w * fc[bi].h) bi = i;
                g_face_n[0] = fc[bi].x / (double)w;
                g_face_n[1] = fc[bi].y / (double)h;
                g_face_n[2] = fc[bi].w / (double)w;
                g_face_n[3] = fc[bi].h / (double)h;
                g_face_at = now;
            }
        }
        if (coach && now - last_ocr >= 700) {
            last_ocr = now;
            std::vector<MlLine> lines;
            int rc = ml_ocr(buf.data(), w, h, lines);
            std::wstring all;
            for (auto &ln : lines) all += ln.text + L"\n";
            PostMessage(g_wnd, WM_APP_X, 3, (LPARAM) new std::pair<int, std::wstring>(rc, all));
        }
    }
}

/* ---------- APP: camera off, guard, verify, camera access, layout ---------- */
static HANDLE g_guard_job, g_guard_proc;
static bool g_guard_on;
static std::wstring g_verify_out, g_allow_out;
static bool g_verify_ok, g_allow_busy;
static ULONGLONG g_allow_at;
static bool guard_start() {
    if (g_guard_proc) return true;
    g_guard_job = CreateJobObjectW(NULL, NULL);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {};
    li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(g_guard_job, JobObjectExtendedLimitInformation, &li, sizeof li);
    std::wstring exe = g_dir + L"\\kiyoctl.exe", cl = L"\"" + exe + L"\" guard --notify";
    std::vector<wchar_t> b(cl.begin(), cl.end());
    b.push_back(0);
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(exe.c_str(), b.data(), NULL, NULL, FALSE, CREATE_NO_WINDOW | CREATE_SUSPENDED, NULL, g_dir.c_str(), &si, &pi)) {
        CloseHandle(g_guard_job);
        g_guard_job = NULL;
        return false;
    }
    AssignProcessToJobObject(g_guard_job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    g_guard_proc = pi.hProcess;
    return true;
}
static void guard_stop() {
    if (g_guard_job) { TerminateJobObject(g_guard_job, 0); CloseHandle(g_guard_job); g_guard_job = NULL; }
    if (g_guard_proc) { CloseHandle(g_guard_proc); g_guard_proc = NULL; }
}
static void kiyoctl_async(const std::wstring &args, WPARAM kind) {
    std::thread([args, kind] {
        std::string out;
        int code = run_kiyoctl(args, out, false);
        auto *p = new std::pair<int, std::wstring>(code, widen(out));
        if (!PostMessage(g_wnd, WM_APP_X, kind, (LPARAM)p)) delete p;
    }).detach();
}
static void allow_refresh() {
    if (g_allow_busy) return;
    g_allow_busy = true;
    g_allow_at = GetTickCount64();
    kiyoctl_async(L"allow list", 2);
}
static const wchar_t *TAB_N[] = {L"CAMERA", L"EFFECTS", L"STYLE", L"COACH", L"CHECK", L"APP"};
static void app_x(Flow &f) {
    section(f, L"Camera off", g_privacy ? L"camera is off" : L"camera is on");
    card(f, [](Flow &in) {
        switch_row(in, L"Camera off (privacy)", L"Apps get a \"Camera off\" picture. Ctrl+Alt+K or the tray.", g_privacy, L"privacy");
    }, g_privacy);
    gamer_card(f);
    section(f, L"Guard", g_guard_proc ? L"watching" : L"off");
    card(f, [](Flow &in) {
        switch_row(in, L"Tell me when an app opens the camera", L"kiyoctl guard --notify, while Studio runs.", g_guard_on, L"guard");
        int w = button_w(in.d, L"VERIFY FILES");
        outline_button(in.d, {in.x, in.y, in.x + w, in.y + S(26)}, L"VERIFY FILES", C_NEON, true, L"verify");
        in.y += S(34);
        para(in, g_verify_out.empty() ? L"Checks kiyoctl.exe, Kiyo Studio and the DLL against the release's SHA256SUMS (next to them)." : g_verify_out,
             g_verify_out.empty() ? C_SECOND : g_verify_ok ? C_NEON : C_DANGER, f_small);
    });
    if (!g_allow_busy && GetTickCount64() - g_allow_at > 30000) allow_refresh();
    section(f, L"Camera access", L"Windows decides");
    card(f, [](Flow &in) {
        para(in, g_allow_out.empty() ? L"Reading\x2026" : g_allow_out, C_SECOND, f_monos);
        int w = button_w(in.d, L"WINDOWS CAMERA SETTINGS"), w2 = button_w(in.d, L"REFRESH");
        outline_button(in.d, {in.x, in.y, in.x + w, in.y + S(26)}, L"WINDOWS CAMERA SETTINGS", C_NEON, true, L"allow:settings");
        outline_button(in.d, {in.x + w + S(8), in.y, in.x + w + S(8) + w2, in.y + S(26)}, L"REFRESH", C_SECOND, !g_allow_busy, L"allow:refresh");
        in.y += S(34);
    });
    section(f, L"Tabs", L"start: " + g_start_tab);
    card(f, [](Flow &in) {
        for (size_t i = 0; i < g_order.size(); i++) {
            const std::wstring &t = g_order[i];
            RECT r = {in.x, in.y, in.x + in.w, in.y + S(26)};
            text(in.d, t, r, f_monob, tab_hidden(t) ? C_SECOND : C_TEXT);
            struct B { const wchar_t *l; std::wstring id; bool on; };
            const B bs[] = {{L"UP", L"tabs:up:" + t, i > 0}, {L"DOWN", L"tabs:down:" + t, i + 1 < g_order.size()},
                            {tab_hidden(t) ? L"SHOW" : L"HIDE", L"tabs:hide:" + t, t != L"APP"}, {L"START", L"tabs:start:" + t, g_start_tab != t && !tab_hidden(t)}};
            int x = in.x + in.w;
            for (int k = 3; k >= 0; k--) {
                int w = button_w(in.d, bs[k].l);
                x -= w;
                outline_button(in.d, {x, in.y, x + w, in.y + S(26)}, bs[k].l, C_SECOND, bs[k].on, bs[k].id);
                x -= S(6);
            }
            in.y += S(32);
        }
        para(in, L"APP always stays, so this editor can be reached.", C_SECOND, f_small);
    });
}

/* ---------- clicks and the clock ---------- */
static bool switch_x(const std::wstring &id) {
    if (gamer_switch(id)) return true;
    if (id == L"follow") { g_follow = !g_follow; reg_put(L"Follow", g_follow ? 1 : 0); set_msg(g_follow ? L"Follow me on." : L"Follow me off."); return true; }
    if (id == L"privacy") { enqueue(g_privacy ? L"privacy off --via studio" : L"privacy on --via studio"); return true; }
    if (id == L"coachvoice") { g_coach_voice = !g_coach_voice; reg_put(L"CoachVoice", g_coach_voice ? 1 : 0); return true; }
    if (id == L"guard") {
        g_guard_on = !g_guard_on;
        reg_put(L"GuardOn", g_guard_on ? 1 : 0);
        if (g_guard_on) { if (!guard_start()) { g_guard_on = false; set_msg(L"Could not start kiyoctl guard.", true); } else set_msg(L"Guard on: you get a notice when an app opens the camera."); }
        else { guard_stop(); set_msg(L"Guard off."); }
        return true;
    }
    return false;
}
static bool button_x(const std::wstring &id) {
    auto starts = [&id](const wchar_t *p) { return id.rfind(p, 0) == 0; };
    if (starts(L"gamer:")) return gamer_button(id);
    if (starts(L"pro:")) {
        size_t c = id.find(L':', 4);
        std::wstring what = id.substr(4, c - 4);
        int i = _wtoi(id.c_str() + c + 1);
        const wchar_t *v = what == L"fov" ? PRO_FOV_N[i % 3] : what == L"hdr" ? PRO_HDR_N[i % 2] : what == L"hdrm" ? PRO_HDRM_N[i % 2] : PRO_AF_N[i % 2];
        const wchar_t *key = what == L"fov" ? L"ProFov" : what == L"hdr" ? L"ProHdr" : what == L"hdrm" ? L"ProHdrMode" : L"ProAf";
        reg_put(key, (DWORD)i);
        enqueue(L"razer " + std::wstring(what == L"hdrm" ? L"hdr-mode" : what) + L" " + v, TAG_REFRESH_AFTER);
        return true;
    }
    if (id == L"lut:off") { lut_set(L"", true); return true; }
    if (id == L"lut:load") {
        wchar_t file[MAX_PATH] = L"";
        OPENFILENAMEW of = {};
        of.lStructSize = sizeof of;
        of.hwndOwner = g_wnd;
        of.lpstrFilter = L"3D LUT (*.cube)\0*.cube\0All files\0*.*\0";
        of.lpstrFile = file;
        of.nMaxFile = MAX_PATH;
        of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&of)) lut_set(file, true);
        return true;
    }
    if (starts(L"spot:")) {
        int i = _wtoi(id.c_str() + 9) + 1;
        std::wstring k = L"zoomspot" + std::to_wstring(i);
        Ctl *z = ctl("zoom-abs");
        if (!z) { set_msg(L"This camera has no zoom control.", true); return true; }
        if (starts(L"spot:set:")) { reg_put(k.c_str(), (DWORD)z->value); set_msg(L"Spot " + std::to_wstring(i) + L" = zoom " + std::to_wstring(z->value) + L"."); }
        else {
            DWORD v = reg_get(k.c_str(), 0);
            if (!v) set_msg(L"Spot " + std::to_wstring(i) + L" is empty: press SET first.", true);
            else set_control("zoom-abs", (long)v);
        }
        return true;
    }
    if (id == L"test:run") { test_begin(); return true; }
    if (id == L"cmp:run") {
        if (g_cams.empty() || g_cmp_state) return true;
        g_cmp_cams = g_cams;
        g_cmp_res.clear();
        g_cmp_pick0 = g_pick;
        g_cmp_i = -1;
        cmp_next();
        return true;
    }
    if (starts(L"coach:p:")) { g_coach_proc = _wtoi(id.c_str() + 8) % 4; if (g_coach_on) coach_start(true); return true; }
    if (id == L"coach:go") { coach_start(!g_coach_on); return true; }
    if (id == L"coach:repeat") { if (g_coach_step >= 0) { bool v = g_coach_voice; g_coach_voice = true; say_line(PROCS[g_coach_proc].steps[g_coach_step].say); g_coach_voice = v; } return true; }
    if (id == L"verify") {
        g_verify_out = L"Checking\x2026";
        kiyoctl_async(L"verify \"" + g_dir + L"\\SHA256SUMS\" \"" + g_dir + L"\"", 1);
        return true;
    }
    if (id == L"allow:settings") { ShellExecuteW(g_wnd, L"open", L"ms-settings:privacy-webcam", NULL, NULL, SW_SHOWNORMAL); return true; }
    if (id == L"allow:refresh") { allow_refresh(); return true; }
    if (starts(L"tabs:")) {
        size_t c = id.find(L':', 5);
        std::wstring op = id.substr(5, c - 5), t = id.substr(c + 1);
        auto it = std::find(g_order.begin(), g_order.end(), t);
        if (it == g_order.end()) return true;
        if (op == L"up" && it != g_order.begin()) std::iter_swap(it, it - 1);
        else if (op == L"down" && it + 1 != g_order.end()) std::iter_swap(it, it + 1);
        else if (op == L"hide" && t != L"APP") {
            if (tab_hidden(t)) { size_t p = g_hidden_tabs.find(L"|" + t + L"|"); g_hidden_tabs.erase(p, t.size() + 1); if (g_hidden_tabs == L"|") g_hidden_tabs.clear(); }
            else g_hidden_tabs += (g_hidden_tabs.empty() ? L"|" : L"") + t + L"|";
            if (tab_hidden(g_start_tab)) g_start_tab = L"APP";
        } else if (op == L"start") g_start_tab = t;
        layout_save();
        return true;
    }
    return false;
}
static void x_msg(WPARAM kind, LPARAM lp) {
    auto *p = (std::pair<int, std::wstring> *)lp;
    std::wstring s = p->second;
    int code = p->first;
    delete p;
    s.erase(std::remove(s.begin(), s.end(), L'\r'), s.end());
    while (!s.empty() && s.back() == L'\n') s.pop_back();
    if (kind == 1) { g_verify_ok = code == 0; g_verify_out = s.empty() ? L"kiyoctl verify exit " + std::to_wstring(code) : s; }
    else if (kind == 2) { g_allow_busy = false; g_allow_out = s; }
    else if (kind == 3) coach_text(code, s);
    InvalidateRect(g_wnd, NULL, FALSE);
}
static void x_tick() {
    bool want = reg_get(L"privacy", 0) != 0;
    if (want != g_privacy.load() || (DWORD)want != reg_get(L"privacy-seen", 9)) privacy_apply(want);
    if (g_test_state && GetTickCount64() - g_test_t0 >= 5000) {
        g_test_state = 0;
        g_test_last = test_measure();
        if (g_test_last.ok) {
            wchar_t b[96];
            swprintf(b, 96, L"Test: %.0f / 100 (%s).", g_test_last.score, grade(g_test_last.score).c_str());
            set_msg(b);
        } else set_msg(g_test_last.note, true);
    }
    cmp_tick();
    coach_tick();
    gamer_tick();
    if (g_guard_on && g_guard_proc && WaitForSingleObject(g_guard_proc, 0) == WAIT_OBJECT_0) { guard_stop(); g_guard_on = false; set_msg(L"kiyoctl guard stopped.", true); }
    if (g_test_state || g_cmp_state || g_coach_on || g_follow || (g_tab == L"APP")) InvalidateRect(g_wnd, NULL, FALSE);
}
/* before the first preview: settings that decide whether the camera opens at all */
static void x_load() {
    g_privacy = reg_get(L"privacy", 0) != 0;
    g_follow = reg_get(L"Follow", 0) != 0;
    g_coach_voice = reg_get(L"CoachVoice", 1) != 0;
    std::wstring lut = ini_get(L"LutFile", L"");
    if (!lut.empty()) lut_set(lut, false);
    layout_load();
}
/* once the window exists */
static void x_start() {
    SetTimer(g_wnd, TIMER_X, 250, NULL);
    if (!RegisterHotKey(g_wnd, 1, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'K')) post_line("Ctrl+Alt+K is taken by another app; use the tray or APP > Camera off.", true);
    if (g_privacy) { g_privacy = false; privacy_apply(true); }
    else reg_put(L"privacy-seen", 0);
    if (reg_get(L"GuardOn", 0)) { g_guard_on = guard_start(); }
    g_fxe = fxe_new();
    fxx_load();
    g_ml = std::thread(ml_loop);
    gamer_start();
}
static void x_quit() {
    KillTimer(g_wnd, TIMER_X);
    UnregisterHotKey(g_wnd, 1);
    gamer_quit();
    guard_stop();
    if (g_pv_feed.joinable()) g_pv_feed.join();
    if (g_ml.joinable()) g_ml.join();
}
