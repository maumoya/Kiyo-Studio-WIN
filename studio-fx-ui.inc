/* Kiyo Studio for Windows: the effects panels, laid out as the Mac's (SCREEN: eye contact and background; STYLE:
   MASKS, FRAMES, GESTURES, ANALYSIS; CHECK). The engine and its state are in studio-fx.inc. */

static const char *BG_K[] = {"none", "blur", "fixed", "dynamic", "custom"};
static const wchar_t *BG_N[] = {L"none", L"blur", L"fixed", L"dynamic", L"custom"};
static const char *FIXED_K[] = {"studio", "grid", "sunset", "office"};
static const wchar_t *FIXED_N[] = {L"studio", L"grid", L"sunset", L"office"};
static const char *DYN_K[] = {"aurora", "flow", "bokeh", "pulse"};
static const wchar_t *DYN_N[] = {L"aurora", L"flow", L"bokeh", L"pulse"};
static const char *SKIN_K[] = {"none", "dog", "cat", "bunny", "shades", "crown"};
static const wchar_t *SKIN_N[] = {L"none", L"dog", L"cat", L"bunny", L"shades", L"crown"};
static const char *CHAR_K[] = {"none", "wizard", "strongman", "techsuit", "fox", "mechanic", "bughero"};
static const wchar_t *CHAR_N[] = {L"none", L"wizard", L"strongman", L"tech suit", L"fox", L"mechanic", L"bug hero"};
static const char *TONE_K[] = {"none", "porcelain", "warm", "olive", "tan", "deep", "glow"};
static const wchar_t *TONE_N[] = {L"none", L"porcelain", L"warm", L"olive", L"tan", L"deep", L"glow"};
static const char *HAIR_K[] = {"none", "buzz", "bob", "curls", "long", "afro", "mohawk"};
static const wchar_t *HAIR_N[] = {L"none", L"buzz", L"bob", L"curls", L"long", L"afro", L"mohawk"};
static const char *HCOL_K[] = {"black", "brown", "blonde", "auburn", "silver", "teal", "pink"};
static const wchar_t *HCOL_N[] = {L"black", L"brown", L"blonde", L"auburn", L"silver", L"teal", L"pink"};
static const char *OUT_K[] = {"none", "suit", "hoodie", "tee", "sweater"};
static const wchar_t *OUT_N[] = {L"none", L"suit", L"hoodie", L"tee", L"sweater"};
static const char *SV_K[] = {"off", "texture", "even"};
static const wchar_t *SV_N[] = {L"off", L"texture", L"even"};
static const char *GEST_K[] = {"hearts", "thumbs", "peace", "rock", "tears", "wave", "clap", "confetti"};
static const wchar_t *GEST_N[] = {L"Hearts", L"Thumbs up", L"Peace", L"Rock on", L"Pout: tears", L"Wave", L"Clap", L"Confetti"};
static const wchar_t *GEST_S[] = {L"Two hands make a heart: hearts float up.", L"A thumb up: a big thumb and sparkles.",
                                  L"Two fingers up: peace and sparkles.", L"Index and little finger up: rock on.",
                                  L"Pout your lips: tears run down.", L"Wave a hand: sparkles follow it.",
                                  L"Clap your hands: a flash and sparkles.", L"Both hands up high: confetti."};
#define NK(a) ((int)(sizeof a / sizeof *a))

template <int N> static int key_index(const char *const (&keys)[N], const std::string &v) {
    for (int i = 0; i < N; i++) if (v == keys[i]) return i;
    return 0;
}
static std::string narrow(const std::wstring &w) { /* ASCII keys only */
    std::string r;
    for (wchar_t c : w) r += (char)(c < 128 ? c : '?');
    return r;
}
static bool *gest_flag(FxSettings &s, int i) {
    bool *f[] = {&s.hearts, &s.thumbs, &s.peace, &s.rock, &s.tears, &s.wave, &s.clap, &s.confetti};
    return f[i];
}

/* ---------- saved in settings.ini, section "studio" ---------- */
static void fxx_load() {
    {
        std::lock_guard<std::mutex> l(g_fxsmx);
        FxSettings &s = g_fxs;
        s.bg = narrow(ini_get(L"FxBg", L"none"));
        s.blur = _wtof(ini_get(L"FxBlur", L"16").c_str());
        if (s.blur < 4 || s.blur > 40) s.blur = 16;
        s.media = ini_get(L"FxMedia", L"");
        s.scene = narrow(ini_get(L"FxScene", L"studio"));
        s.eyes = ini_get(L"FxEyes", L"0") == L"1";
        s.eyeStrength = _wtof(ini_get(L"FxEyeStrength", L"0.6").c_str());
        if (s.eyeStrength < 0 || s.eyeStrength > 1) s.eyeStrength = 0.6;
        s.skin = narrow(ini_get(L"FxSkin", L"none"));
        s.character = narrow(ini_get(L"FxCharacter", L"none"));
        s.tone = narrow(ini_get(L"FxTone", L"none"));
        s.hair = narrow(ini_get(L"FxHair", L"none"));
        s.hairColor = narrow(ini_get(L"FxHairColor", L"brown"));
        s.outfit = narrow(ini_get(L"FxOutfit", L"none"));
        s.skinView = narrow(ini_get(L"FxSkinView", L"off"));
        s.skinMetrics = ini_get(L"FxSkinMetrics", L"0") == L"1";
        std::wstring g = ini_get(L"FxGestures", L"11111111");
        for (int i = 0; i < 8; i++) *gest_flag(s, i) = i >= (int)g.size() || g[i] != L'0';
        g_fx_detect = ini_get(L"FxDetect", L"0") == L"1";
    }
    fx_refresh();
}
static void fxx_save_all() {
    FxSettings s;
    bool det;
    {
        std::lock_guard<std::mutex> l(g_fxsmx);
        s = g_fxs;
        det = g_fx_detect;
    }
    wchar_t b[32];
    ini_put(L"FxBg", widen(s.bg));
    swprintf(b, 32, L"%.0f", s.blur);
    ini_put(L"FxBlur", b);
    ini_put(L"FxMedia", s.media);
    ini_put(L"FxScene", widen(s.scene));
    ini_put(L"FxEyes", s.eyes ? L"1" : L"0");
    swprintf(b, 32, L"%.2f", s.eyeStrength);
    ini_put(L"FxEyeStrength", b);
    ini_put(L"FxSkin", widen(s.skin));
    ini_put(L"FxCharacter", widen(s.character));
    ini_put(L"FxTone", widen(s.tone));
    ini_put(L"FxHair", widen(s.hair));
    ini_put(L"FxHairColor", widen(s.hairColor));
    ini_put(L"FxOutfit", widen(s.outfit));
    ini_put(L"FxSkinView", widen(s.skinView));
    ini_put(L"FxSkinMetrics", s.skinMetrics ? L"1" : L"0");
    std::wstring g;
    for (int i = 0; i < 8; i++) g += *gest_flag(s, i) ? L'1' : L'0';
    ini_put(L"FxGestures", g);
    ini_put(L"FxDetect", det ? L"1" : L"0");
}
template <class F> static void fx_edit(F f) {
    {
        std::lock_guard<std::mutex> l(g_fxsmx);
        f(g_fxs);
    }
    fx_refresh();
    fxx_save_all();
}

/* A slider for an engine value (0..1000 on the track, shown with fmt after dividing by div). */
static void fxe_slider(Flow &f, const wchar_t *label, const char *key, double v, double lo, double hi, const wchar_t *fmt, double shown) {
    RECT r = {f.x, f.y, f.x + f.w, f.y + S(16)};
    text(f.d, label, r, f_ui, C_TEXT);
    wchar_t b[32];
    swprintf(b, 32, fmt, shown);
    text(f.d, b, r, f_mono, C_NEON, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    f.y += S(20);
    RECT tr = {f.x + S(6), f.y + S(5), f.x + f.w - S(6), f.y + S(9)};
    fill(f.d, tr, C_SURFACE);
    double t = (v - lo) / (hi - lo);
    int kx = tr.left + (int)((tr.right - tr.left) * t);
    fill(f.d, {tr.left, tr.top, kx, tr.bottom}, C_NEON);
    std::string k = std::string("fxe:") + key;
    RECT kn = {kx - S(6), tr.top - S(5), kx + S(6), tr.bottom + S(5)};
    HBRUSH br = CreateSolidBrush(g_drag_ctl == k ? C_GLOW : C_TEXT);
    HPEN p = CreatePen(PS_SOLID, 1, C_CANVAS);
    HGDIOBJ ob = SelectObject(f.d, br), op = SelectObject(f.d, p);
    Ellipse(f.d, kn.left, kn.top, kn.right, kn.bottom);
    SelectObject(f.d, ob);
    SelectObject(f.d, op);
    DeleteObject(br);
    DeleteObject(p);
    g_hits.push_back({{f.x, f.y - S(2), f.x + f.w, f.y + S(16)}, H_SLIDER, L"", k, 0, 1000, tr});
    f.y += S(22);
}
/* slider_at: an engine slider moved to v (0..1000). */
static bool fx_slider_at(const std::string &ctl, long v) {
    if (ctl == "fxe:blur") { fx_edit([v](FxSettings &s) { s.blur = 4 + 36 * v / 1000.0; }); return true; }
    if (ctl == "fxe:eye") { fx_edit([v](FxSettings &s) { s.eyeStrength = v / 1000.0; }); return true; }
    return false;
}

static std::wstring fx_mp_note() {
    int b = g_mp_bits;
    if (b < 0) return L"The face, hand and person models load the first time an effect needs them.";
    std::wstring why = mp_why();
    return why.empty() ? L"MediaPipe face, hand and person models loaded (admitted, hash checked)." : L"Some models are off: " + why;
}

/* ---------- SCREEN: framing and eyes, background ---------- */
static void fx_screen_x(Flow &f) {
    FxSettings s = fxs_eff();
    FxStatus st = fxe_status(g_fxe);
    section(f, L"Framing and eyes", s.eyes ? (st.face ? L"eyes on you" : L"looking for a face") : L"");
    card(f, [&s](Flow &in) {
        switch_row(in, L"Eye contact (beta)", L"Moves your eyes toward the lens while you read the screen.", s.eyes, L"fx:eyes");
        if (s.eyes) fxe_slider(in, L"Strength", "eye", s.eyeStrength, 0, 1, L"%.2f", s.eyeStrength);
    });
    section(f, L"Background", BG_N[key_index(BG_K, s.bg)]);
    card(f, [&s, &st](Flow &in) {
        chip_row(in, BG_N, NK(BG_N), key_index(BG_K, s.bg), L"fxbg:");
        if (s.bg == "blur") fxe_slider(in, L"Blur", "blur", s.blur, 4, 40, L"%.0f", s.blur);
        if (s.bg == "fixed") chip_row(in, FIXED_N, NK(FIXED_N), key_index(FIXED_K, s.scene), L"fxfix:");
        if (s.bg == "dynamic") chip_row(in, DYN_N, NK(DYN_N), key_index(DYN_K, s.scene), L"fxdyn:");
        if (s.bg == "custom") {
            int w = button_w(in.d, L"PICK A PICTURE");
            outline_button(in.d, {in.x, in.y, in.x + w, in.y + S(26)}, L"PICK A PICTURE", C_NEON, true, L"fx:media");
            in.y += S(34);
            std::wstring m = s.media;
            size_t k = m.find_last_of(L"\\/");
            para(in, m.empty() ? L"No picture yet (PNG or JPG)." : m.substr(k == std::wstring::npos ? 0 : k + 1), C_SECOND, f_small);
        }
        if (s.bg != "none")
            para(in, st.mask ? L"The person mask is live: only what is behind you changes." : L"Waiting for the person mask\x2026", C_SECOND, f_small);
        para(in, fx_mp_note(), C_SECOND, f_small);
    });
}

/* ---------- STYLE ---------- */
static void tab_style(Flow &f) {
    FxSettings s;
    bool det;
    {
        std::lock_guard<std::mutex> l(g_fxsmx);
        s = g_fxs;
        det = g_fx_detect;
    }
    FxStatus st = fxe_status(g_fxe);
    card(f, [det, &st](Flow &in) {
        std::wstring sub = !det ? L"Turn on for masks, looks, gestures and skin analysis." :
                           st.face || st.hands ? std::wstring(L"Live: ") + (st.face ? L"face " : L"") + (st.hands ? L"hands" : L"") :
                                                 std::wstring(L"Looking for a face and hands\x2026");
        switch_row(in, L"Detection", sub.c_str(), det, L"fx:detect");
    }, det);
    if (g_sub_style == L"MASKS") {
        section(f, L"Pet skins", SKIN_N[key_index(SKIN_K, s.skin)]);
        card(f, [&s](Flow &in) { chip_row(in, SKIN_N, NK(SKIN_N), key_index(SKIN_K, s.skin), L"fxsk:"); });
        section(f, L"Characters", CHAR_N[key_index(CHAR_K, s.character)]);
        card(f, [&s](Flow &in) { chip_row(in, CHAR_N, NK(CHAR_N), key_index(CHAR_K, s.character), L"fxch:"); });
        section(f, L"Try-on", L"looks only, nothing is saved");
        card(f, [&s](Flow &in) {
            text(in.d, L"Skin tone", {in.x, in.y, in.x + in.w, in.y + S(16)}, f_ui, C_TEXT);
            in.y += S(22);
            chip_row(in, TONE_N, NK(TONE_N), key_index(TONE_K, s.tone), L"fxto:");
            text(in.d, L"Hair", {in.x, in.y, in.x + in.w, in.y + S(16)}, f_ui, C_TEXT);
            in.y += S(22);
            chip_row(in, HAIR_N, NK(HAIR_N), key_index(HAIR_K, s.hair), L"fxha:");
            text(in.d, L"Hair colour", {in.x, in.y, in.x + in.w, in.y + S(16)}, f_ui, C_TEXT);
            in.y += S(22);
            chip_row(in, HCOL_N, NK(HCOL_N), key_index(HCOL_K, s.hairColor), L"fxhc:");
            text(in.d, L"Clothes", {in.x, in.y, in.x + in.w, in.y + S(16)}, f_ui, C_TEXT);
            in.y += S(22);
            chip_row(in, OUT_N, NK(OUT_N), key_index(OUT_K, s.outfit), L"fxou:");
        });
    } else if (g_sub_style == L"FRAMES") {
        section(f, L"Frame", FRAMES[g_overlay]);
        card(f, [](Flow &in) { chip_row(in, FRAMES, NK(FRAMES), g_overlay, L"frame:"); });
    } else if (g_sub_style == L"GESTURES") {
        section(f, L"Nudge", L"shake and confetti");
        card(f, [](Flow &in) {
            int w = button_w(in.d, L"NUDGE");
            outline_button(in.d, {in.x, in.y, in.x + w, in.y + S(26)}, L"NUDGE", C_NEON, true, L"nudge");
            in.y += S(34);
        });
        section(f, L"Gestures and motions", st.gesture.empty() || st.gesture == "none" ? L"" : L"last: " + widen(st.gesture));
        card(f, [&s](Flow &in) {
            for (int i = 0; i < 8; i++) switch_row(in, GEST_N[i], GEST_S[i], *gest_flag(s, i), (std::wstring(L"fxg:") + widen(GEST_K[i])).c_str());
            text(in.d, L"Try one without your hands", {in.x, in.y, in.x + in.w, in.y + S(16)}, f_ui, C_TEXT);
            in.y += S(22);
            static const wchar_t *TRY_N[] = {L"hearts", L"thumbs", L"peace", L"rock", L"tears", L"wave", L"clap", L"confetti"};
            chip_row(in, TRY_N, NK(TRY_N), -1, L"fxtry:");
        });
    } else {
        section(f, L"Skin view", SV_N[key_index(SV_K, s.skinView)]);
        card(f, [&s](Flow &in) { chip_row(in, SV_N, NK(SV_N), key_index(SV_K, s.skinView), L"fxsv:"); });
        section(f, L"Skin metrics", s.skinMetrics ? L"on" : L"off");
        card(f, [&s, &st](Flow &in) {
            switch_row(in, L"Skin metrics", L"Cosmetic estimates of texture, lines, redness and LOOK AGE.", s.skinMetrics, L"fx:metrics");
            if (s.skinMetrics) para(in, st.skin.empty() ? L"Waiting for a face\x2026" : st.skin, C_NEON, f_mono);
            para(in, L"Cosmetic estimates only, from the picture's light. Not medical advice and never a diagnosis.", C_SECOND, f_small);
            para(in, L"LOOK AGE: a rough guess for fun, not a measurement and not a diagnosis.", C_SECOND, f_small);
        });
    }
    para(f, fx_mp_note(), C_SECOND, f_small);
}

/* ---------- CHECK ---------- */
static void tab_check(Flow &f) {
    section(f, L"Check a call", check_open() ? L"open" : L"");
    card(f, [](Flow &in) {
        para(in, L"Pick a call window (Zoom, Meet, Teams, a browser) or a camera, and read a live score for how likely "
                 L"the face in it is generated or face-swapped.", C_TEXT, f_ui);
        int w = button_w(in.d, L"OPEN CHECK");
        outline_button(in.d, {in.x, in.y, in.x + w, in.y + S(26)}, L"OPEN CHECK", C_NEON, true, L"check:open");
        in.y += S(34);
        para(in, L"A heuristic, never proof. Frames stay in memory on this PC: nothing is saved or uploaded.", C_SECOND, f_small);
    });
}

/* ---------- clicks ---------- */
static bool fx_switch(const std::wstring &id) {
    if (id == L"fx:detect") {
        { std::lock_guard<std::mutex> l(g_fxsmx); g_fx_detect = !g_fx_detect; }
        fx_refresh();
        fxx_save_all();
        return true;
    }
    if (id == L"fx:eyes") { fx_edit([](FxSettings &s) { s.eyes = !s.eyes; }); return true; }
    if (id == L"fx:metrics") { fx_edit([](FxSettings &s) { s.skinMetrics = !s.skinMetrics; }); return true; }
    if (id.rfind(L"fxg:", 0) == 0) {
        std::string k = narrow(id.substr(4));
        for (int i = 0; i < 8; i++)
            if (k == GEST_K[i]) fx_edit([i](FxSettings &s) { *gest_flag(s, i) = !*gest_flag(s, i); });
        return true;
    }
    return false;
}
static bool fx_button(const std::wstring &id) {
    auto starts = [&id](const wchar_t *p) { return id.rfind(p, 0) == 0; };
    int n = id.find(L':') == std::wstring::npos ? 0 : _wtoi(id.c_str() + id.find(L':') + 1);
    auto pick = [n](auto &keys) { return std::string(keys[n >= 0 && n < (int)(sizeof keys / sizeof *keys) ? n : 0]); };
    if (starts(L"fxbg:")) { std::string v = pick(BG_K); fx_edit([v](FxSettings &s) {
        s.bg = v;
        if (v == "fixed" && key_index(FIXED_K, s.scene) == 0 && s.scene != "studio") s.scene = "studio";
        if (v == "dynamic" && key_index(DYN_K, s.scene) == 0 && s.scene != "aurora") s.scene = "aurora";
    }); return true; }
    if (starts(L"fxfix:")) { std::string v = pick(FIXED_K); fx_edit([v](FxSettings &s) { s.scene = v; }); return true; }
    if (starts(L"fxdyn:")) { std::string v = pick(DYN_K); fx_edit([v](FxSettings &s) { s.scene = v; }); return true; }
    if (starts(L"fxsk:")) { std::string v = pick(SKIN_K); fx_edit([v](FxSettings &s) { s.skin = v; }); return true; }
    if (starts(L"fxch:")) { std::string v = pick(CHAR_K); fx_edit([v](FxSettings &s) { s.character = v; }); return true; }
    if (starts(L"fxto:")) { std::string v = pick(TONE_K); fx_edit([v](FxSettings &s) { s.tone = v; }); return true; }
    if (starts(L"fxha:")) { std::string v = pick(HAIR_K); fx_edit([v](FxSettings &s) { s.hair = v; }); return true; }
    if (starts(L"fxhc:")) { std::string v = pick(HCOL_K); fx_edit([v](FxSettings &s) { s.hairColor = v; }); return true; }
    if (starts(L"fxou:")) { std::string v = pick(OUT_K); fx_edit([v](FxSettings &s) { s.outfit = v; }); return true; }
    if (starts(L"fxsv:")) { std::string v = pick(SV_K); fx_edit([v](FxSettings &s) { s.skinView = v; }); return true; }
    if (starts(L"fxtry:")) { std::string v = pick(GEST_K); fxe_fire(g_fxe, v.c_str(), 0.5f, 0.45f); return true; }
    if (id == L"fx:looksoff") { fx_edit([](FxSettings &s) { s.skin = s.character = s.tone = s.hair = s.outfit = "none"; s.skinView = "off"; }); return true; }
    if (id == L"fx:eyesoff") { fx_edit([](FxSettings &s) { s.eyes = false; }); return true; }
    if (id == L"fx:detectoff") { { std::lock_guard<std::mutex> l(g_fxsmx); g_fx_detect = false; } fx_refresh(); fxx_save_all(); return true; }
    if (id == L"check:open") { check_set_models(fx_models_dir().c_str()); check_show(g_wnd); return true; }
    if (id == L"fx:media") {
        wchar_t file[MAX_PATH] = L"";
        OPENFILENAMEW of = {};
        of.lStructSize = sizeof of;
        of.hwndOwner = g_wnd;
        of.lpstrFilter = L"Pictures (*.png;*.jpg;*.jpeg)\0*.png;*.jpg;*.jpeg\0All files\0*.*\0";
        of.lpstrFile = file;
        of.nMaxFile = MAX_PATH;
        of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
        if (GetOpenFileNameW(&of)) { std::wstring m = file; fx_edit([m](FxSettings &s) { s.media = m; }); }
        return true;
    }
    return false;
}
/* The chips under the picture for the engine's effects; a click turns that one off. */
static void fx_chips(std::vector<std::pair<std::wstring, std::wstring>> &chips) {
    FxSettings s = fxs_eff();
    if (s.bg != "none") chips.push_back({L"BG \x00B7 " + widen(s.bg == "fixed" || s.bg == "dynamic" ? s.scene : s.bg), L"fxbg:0"});
    if (s.eyes) chips.push_back({L"EYES", L"fx:eyesoff"});
    if (s.skin != "none") chips.push_back({L"SKIN \x00B7 " + widen(s.skin), L"fxsk:0"});
    if (s.wantsLooks()) chips.push_back({L"LOOKS", L"fx:looksoff"});
    bool det;
    { std::lock_guard<std::mutex> l(g_fxsmx); det = g_fx_detect; }
    if (det) chips.push_back({L"DETECTION", L"fx:detectoff"});
}
