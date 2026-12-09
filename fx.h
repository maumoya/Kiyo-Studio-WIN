/* Kiyo Studio for Windows: the effects engine, ported from the Mac's Effects.swift and Looks.swift (background
 * blur and scenes, eye contact, skins, gestures and motions with particles, try-on looks, skin metrics).
 * This header is what the app (C++14) sees; the engine is fx-engine.cpp, fx-looks.cpp and fx-core.cpp.
 * Everything runs on this PC; frames are never saved or sent. */
#pragma once
#include <string>
#include "mp.h"

struct FxSettings {
    std::string bg = "none";        // none, blur, fixed, dynamic, custom
    double blur = 16;               // 4..40
    std::wstring media;             // custom: a picture file (PNG/JPG) shown behind the person
    std::string scene = "studio";   // fixed: studio, grid, sunset, office; dynamic: aurora, flow, bokeh, pulse
    bool eyes = false;              // eye contact (beta)
    double eyeStrength = 0.6;       // 0..1
    std::string light = "natural";  // the app does the light itself; the engine only reads it
    std::string skin = "none";      // none, dog, cat, bunny, shades, crown
    bool hearts = true, thumbs = true, peace = true, rock = true, tears = true;
    bool wave = true, clap = true, confetti = true;
    bool debug = false;             // face box, points and the gesture name
    std::string character = "none";// none, wizard, strongman, techsuit, fox, mechanic, bughero
    std::string tone = "none";      // none, porcelain, warm, olive, tan, deep, glow
    std::string hair = "none";      // none, buzz, bob, curls, long, afro, mohawk
    std::string hairColor = "brown";// black, brown, blonde, auburn, silver, teal, pink
    std::string outfit = "none";    // none, suit, hoodie, tee, sweater
    std::string skinView = "off";   // off, texture, even (cosmetic only, never a diagnosis)
    bool skinMetrics = false;       // cosmetic estimates of texture, lines and redness (never a diagnosis)
    bool wantsLooks() const { return character != "none" || tone != "none" || hair != "none" || outfit != "none" || skinView != "off"; }
    bool needMask() const { return bg != "none" || outfit != "none"; }
    bool needFace() const { return eyes || skin != "none" || tears || debug || wantsLooks() || skinMetrics; }
    bool needHands() const { return hearts || thumbs || peace || rock || wave || clap || confetti; }
};

/* The latest ML results, in the full camera frame (normalized, y down). at_* are GetTickCount64 times; 0 = none. */
struct FxMl {
    MpFace face;
    MpHand hands[2];
    int nhands;
    unsigned char mask[MP_MASK * MP_MASK];
    unsigned long long at_face, at_hands, at_mask;
};

struct FxEngine;
FxEngine *fxe_new();
/* ML thread, after each pass: turns hands into gestures and motions, a pout into tears, and stores the results. */
void fxe_ml(FxEngine *e, const FxSettings &s, const FxMl &ml);
/* Capture thread, once a frame: draws every effect into bgra (top down, stride w*4) in place. crop is the part of
 * the full frame this picture shows (x0, y0, w, h, 0..1), so the ML points land on the right spot. */
void fxe_render(FxEngine *e, unsigned char *bgra, int w, int h, const FxSettings &s, const double crop[4]);
/* What the panel shows: the last gesture ("none"), whether a face, hands and the mask are live, and the skin
 * metrics as "texture 42, lines 18, redness 30" (empty when off). */
struct FxStatus { std::string gesture; bool face, hands, mask, crying; std::wstring skin; };
FxStatus fxe_status(FxEngine *e);
/* A one-off shake (NUDGE) and a burst of confetti, as on the Mac. */
void fxe_confetti(FxEngine *e);
/* Fires one gesture or motion as if the hands made it (hearts, thumbs, peace, rock, wave, clap, confetti; x, y in
 * the full frame, 0..1, y down) or "tears" (a pout): used by the self-test and the panel's preview buttons. */
void fxe_fire(FxEngine *e, const char *name, float x, float y);
