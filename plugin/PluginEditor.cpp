#include "PluginEditor.h"

using namespace juce;
using namespace mannaui;

namespace {
Point<float> onCircle(float cx, float cy, float r, float a) { return {cx + r * std::sin(a), cy - r * std::cos(a)}; }

// Downscale with repeated 2x box steps, then one high-quality pass: no aliasing in the art.
Image resampleArt(const Image& src, int tw, int th) {
    Image cur = src;
    while (cur.getWidth() >= tw * 2) {
        Image half(Image::RGB, cur.getWidth() / 2, cur.getHeight() / 2, false);
        Graphics hg(half);
        hg.setImageResamplingQuality(Graphics::mediumResamplingQuality);
        hg.drawImage(cur, 0, 0, half.getWidth(), half.getHeight(), 0, 0, cur.getWidth(), cur.getHeight());
        cur = half;
    }
    Image out(Image::RGB, jmax(1, tw), jmax(1, th), false);
    Graphics og(out);
    og.setImageResamplingQuality(Graphics::highResamplingQuality);
    og.drawImage(cur, 0, 0, out.getWidth(), out.getHeight(), 0, 0, cur.getWidth(), cur.getHeight());
    return out;
}

const Image& artImage(bool exp) {
    static Image e = ImageCache::getFromMemory(BinaryData::bg_expanded_jpg, BinaryData::bg_expanded_jpgSize);
    static Image c = ImageCache::getFromMemory(BinaryData::bg_compact_jpg, BinaryData::bg_compact_jpgSize);
    return exp ? e : c;
}

Rectangle<int> snap(Rectangle<float> r) { return r.getSmallestIntegerContainer(); }
Rectangle<int> knobBounds(const mannaart::Knob& k) {
    const float R = k.arcR + jmax(4.0f, (k.arcR - k.rimR) * 0.9f);
    return snap(Rectangle<float>(k.cx - R, k.cy - R, 2 * R, 2 * R));
}
const char* const kPresetCategories[] = {"Pump", "Bass & Sub", "Mix & Vocal", "Triplet & Swing", "Gates", "Builds & Cuts", "Creative"};
const StringArray& modeItems() { static StringArray a{"Auto Sync", "Sidechain", "MIDI", "Sync", "Gate", "Covenant Listen", "Covenant Send", "Covenant Live"}; return a; }
float levelNorm(float peak) { // -48..0 dBFS -> 0..1
    const float db = 20.0f * std::log10(jmax(1.0e-5f, peak));
    return jlimit(0.0f, 1.0f, (db + 48.0f) / 48.0f);
}
} // namespace

// =============================== ArtKnob ===============================
bool ArtKnob::hitTest(int x, int y) {
    const float cx = geo.cx - (float)getX(), cy = geo.cy - (float)getY();
    return Point<float>((float)x, (float)y).getDistanceFrom({cx, cy}) <= geo.arcR + 4.0f;
}

void ArtKnob::paint(Graphics& g) {
    const float cx = geo.cx - (float)getX(), cy = geo.cy - (float)getY();
    const auto rp = getRotaryParameters();
    const float a0 = rp.startAngleRadians, a1 = rp.endAngleRadians;
    const float pos = (float)valueToProportionOfLength(getValue());
    const float av = a0 + pos * (a1 - a0);
    const float from = bipolar ? (a0 + a1) * 0.5f : a0;
    const float R = geo.arcR, w = jmax(1.6f, (geo.arcR - geo.rimR) * 0.36f);
    const bool hot = isMouseOverOrDragging();
    const float glowK = 1.0f + 0.6f * breath + (hot ? 0.25f : 0.0f);

    Path track; track.addCentredArc(cx, cy, R, R, 0.0f, a0, a1, true);
    g.setColour(Colour(0xff0c1a2b)); g.strokePath(track, PathStrokeType(w, PathStrokeType::curved, PathStrokeType::rounded));

    if (std::abs(av - from) > 0.001f) {
        Path arc; arc.addCentredArc(cx, cy, R, R, 0.0f, jmin(from, av), jmax(from, av), true);
        const PathStrokeType st(w, PathStrokeType::curved, PathStrokeType::rounded);
        g.setColour(colours::blueGlow.withAlpha(jmin(1.0f, 0.10f * glowK))); g.strokePath(arc, PathStrokeType(w * 3.4f, PathStrokeType::curved, PathStrokeType::rounded));
        g.setColour(colours::blueGlow.withAlpha(jmin(1.0f, 0.22f * glowK))); g.strokePath(arc, PathStrokeType(w * 2.0f, PathStrokeType::curved, PathStrokeType::rounded));
        g.setColour(colours::blue); g.strokePath(arc, st);
        g.setColour(colours::ice.withAlpha(0.9f)); g.strokePath(arc, PathStrokeType(w * 0.34f, PathStrokeType::curved, PathStrokeType::rounded));
    }
    // tip
    const auto tip = onCircle(cx, cy, R, av);
    g.setColour(colours::blueGlow.withAlpha(0.35f)); g.fillEllipse(Rectangle<float>(w * 3.2f, w * 3.2f).withCentre(tip));
    g.setColour(Colours::white); g.fillEllipse(Rectangle<float>(w * 1.35f, w * 1.35f).withCentre(tip));

    // engraved pointer slot near the rim of the painted cap (like the painted oval slot)
    const float r0 = geo.rimR * 0.52f, r1 = geo.rimR * 0.86f, sw = jmax(2.2f, geo.rimR * 0.11f);
    const auto p0 = onCircle(cx, cy, r0, av), p1 = onCircle(cx, cy, r1, av);
    Path slot; slot.addLineSegment(Line<float>(p0, p1), 0.0f);
    g.setColour(Colour(0x60fff6dc)); g.strokePath(slot, PathStrokeType(sw + 1.4f, PathStrokeType::curved, PathStrokeType::rounded), AffineTransform::translation(0.0f, 0.6f));
    g.setColour(colours::engraved); g.strokePath(slot, PathStrokeType(sw, PathStrokeType::curved, PathStrokeType::rounded));
    g.setColour(Colour(0xfffff1cc)); g.strokePath(slot, PathStrokeType(sw * 0.36f, PathStrokeType::curved, PathStrokeType::rounded));

    if (valueOnCap == ValueOnCap::Always || (valueOnCap == ValueOnCap::Hover && hot)) {
        const float fh = jmax(8.5f, geo.rimR * 0.25f);
        auto tr = Rectangle<float>(geo.rimR * 0.95f, fh * 1.3f).withCentre({cx, cy});
        const auto t = getTextFromValue(getValue());
        g.setFont(sans(fh));
        g.setColour(Colour(0x90fff6de)); g.drawText(t, tr.translated(0.0f, 0.8f), Justification::centred, false);
        g.setColour(Colour(0xf2120b03)); g.drawText(t, tr, Justification::centred, false);
    }
}

// =============================== ValueText ===============================
void ValueText::paint(Graphics& g) {
    g.setColour(colours::text);
    g.setFont(sans((float)getHeight() * fontScale));
    g.drawText(slider.getTextFromValue(slider.getValue()), getLocalBounds(), Justification::centred, false);
}

// =============================== Buttons ===============================
void LedToggle::paintButton(Graphics& g, bool over, bool down) {
    getLookAndFeel().drawButtonBackground(g, *this, {}, over, down);
    const auto c = led - getPosition().toFloat();
    drawLedBar(g, c, 18.0f, 5.2f, getToggleState());
}

void PillToggle::paintButton(Graphics& g, bool over, bool) {
    auto r = getLocalBounds().toFloat().reduced(1.0f);
    const bool on = getToggleState();
    g.setColour(colours::ink.withAlpha(over ? 0.92f : 0.78f)); g.fillRoundedRectangle(r, r.getHeight() * 0.5f);
    g.setColour(on ? colours::goldHi : colours::goldDeep.brighter(over ? 0.5f : 0.2f)); g.drawRoundedRectangle(r, r.getHeight() * 0.5f, 1.0f);
    const auto c = Point<float>(r.getX() + r.getHeight() * 0.62f, r.getCentreY());
    if (on) { g.setColour(colours::blueGlow.withAlpha(0.35f)); g.fillEllipse(Rectangle<float>(9.0f, 9.0f).withCentre(c)); }
    g.setColour(on ? Colour(0xffbff3ff) : Colour(0xff1f3850)); g.fillEllipse(Rectangle<float>(4.6f, 4.6f).withCentre(c));
    g.setColour(on ? colours::goldHi : colours::textDim); g.setFont(sans(r.getHeight() * 0.52f, 0.06f));
    g.drawText(getButtonText(), r.withTrimmedLeft(r.getHeight() * 1.05f).withTrimmedRight(r.getHeight() * 0.35f), Justification::centred, false);
}

void PillButton::paintButton(Graphics& g, bool over, bool down) {
    auto r = getLocalBounds().toFloat().reduced(1.0f);
    g.setColour(colours::ink.withAlpha(down ? 0.98f : (over ? 0.92f : 0.78f))); g.fillRoundedRectangle(r, r.getHeight() * 0.5f);
    g.setColour(colours::goldDeep.brighter(over ? 0.6f : 0.25f)); g.drawRoundedRectangle(r, r.getHeight() * 0.5f, 1.0f);
    g.setColour(over ? colours::goldHi : colours::textDim); g.setFont(sans(r.getHeight() * 0.52f, 0.06f));
    auto t = chevron ? r.withTrimmedLeft(r.getHeight() * 0.45f).withTrimmedRight(r.getHeight() * 0.9f) : r;
    if (!isEnabled()) g.setColour(colours::textDim.withAlpha(0.45f));
    g.drawText(getButtonText(), t, Justification::centred, false);
    if (!chevron) return;
    const float cx = r.getRight() - r.getHeight() * 0.62f, cy = r.getCentreY(), s = r.getHeight() * 0.14f;
    Path tri; tri.addTriangle(cx - s, cy - s * 0.6f, cx + s, cy - s * 0.6f, cx, cy + s * 0.8f);
    g.fillPath(tri);
}

void DragPill::paint(Graphics& g) {
    auto r = getLocalBounds().toFloat().reduced(1.0f);
    const bool over = isMouseOverOrDragging();
    g.setColour(colours::ink.withAlpha(over ? 0.92f : 0.78f)); g.fillRoundedRectangle(r, r.getHeight() * 0.5f);
    const float v = (float)valueToProportionOfLength(getValue());
    auto bar = r.reduced(r.getHeight() * 0.32f, r.getHeight() * 0.40f).withTrimmedTop(r.getHeight() * 0.38f);
    g.setColour(colours::blueGlow.withAlpha(0.25f)); g.fillRoundedRectangle(bar, bar.getHeight() * 0.5f);
    g.setColour(colours::blueGlow.withAlpha(0.9f)); g.fillRoundedRectangle(bar.withWidth(jmax(bar.getHeight(), bar.getWidth() * v)), bar.getHeight() * 0.5f);
    g.setColour(colours::goldDeep.brighter(over ? 0.6f : 0.25f)); g.drawRoundedRectangle(r, r.getHeight() * 0.5f, 1.0f);
    g.setColour(v > 0.0f ? colours::goldHi : colours::textDim); g.setFont(sans(r.getHeight() * 0.48f, 0.06f));
    g.drawText(label + " " + String(roundToInt(v * 100.0f)) + "%", r.withTrimmedBottom(r.getHeight() * 0.28f), Justification::centred, false);
}

void ArtButton::paintButton(Graphics& g, bool over, bool down) {
    auto b = getLocalBounds().toFloat();
    switch (kind) {
        case Kind::Plain:
        case Kind::AutoFitLed:
            getLookAndFeel().drawButtonBackground(g, *this, {}, over, down);
            if (kind == Kind::AutoFitLed)
                drawLedBar(g, led - getPosition().toFloat(), 18.0f, 5.2f, true, busy ? 0.55f + 0.45f * std::sin(time * 9.0f) : 1.0f);
            break;
        case Kind::AutoFitGold: {
            const float a = busy ? 0.10f + 0.10f * std::sin(time * 9.0f) : (down ? 0.10f : (over ? 0.06f : 0.0f));
            if (a > 0.0f) { g.setColour(Colours::white.withAlpha(a)); g.fillRoundedRectangle(b.reduced(6.0f, 5.0f), b.getHeight() * 0.25f); }
            break;
        }
        case Kind::ViewExpand:
        case Kind::ViewCollapse: {
            auto r = b.reduced(2.0f);
            g.setColour(colours::ink.withAlpha(over ? 0.85f : 0.6f)); g.fillRoundedRectangle(r, 5.0f);
            g.setColour(over ? colours::goldHi : colours::gold); g.drawRoundedRectangle(r, 5.0f, 1.2f);
            Path p; const float cx = r.getCentreX(), cy = r.getCentreY(), s = r.getHeight() * 0.18f;
            const float dir = kind == Kind::ViewExpand ? 1.0f : -1.0f; // expand = chevrons down
            for (int k = 0; k < 2; ++k) {
                const float y = cy + dir * ((float)k * s * 1.1f - s * 0.55f);
                p.startNewSubPath(cx - s * 1.5f, y - dir * s * 0.6f); p.lineTo(cx, y + dir * s * 0.6f); p.lineTo(cx + s * 1.5f, y - dir * s * 0.6f);
            }
            g.strokePath(p, PathStrokeType(1.4f, PathStrokeType::curved, PathStrokeType::rounded));
            break;
        }
    }
}

// =============================== Scope ===============================
Point<float> Scope::toScreen(manna::CurvePoint c) const {
    auto p = plot(); return {p.getX() + c.x * p.getWidth(), p.getBottom() - c.y * p.getHeight()};
}
manna::CurvePoint Scope::fromScreen(Point<float> s) const {
    auto p = plot();
    return {jlimit(0.0f, 1.0f, (s.x - p.getX()) / p.getWidth()), jlimit(0.0f, 1.0f, (p.getBottom() - s.y) / p.getHeight())};
}
int Scope::hit(Point<float> s) const {
    for (int i = (int)pts.size() - 1; i >= 0; --i)
        if (toScreen(pts[(size_t)i]).getDistanceFrom(s) < 8.0f) return i;
    return -1;
}
void Scope::pushFrame(float in, float sc, float out) {
    hIn[histPos] = in; hSc[histPos] = sc; hOut[histPos] = out; histPos = (histPos + 1) % kHist;
}

void Scope::paint(Graphics& g) {
    auto p = plot();
    // grid (the art keeps its frame; we redraw the faint grid)
    g.setColour(Colour(0x1e4a7ab0));
    for (int i = 1; i < 12; ++i) g.drawVerticalLine(roundToInt(p.getX() + p.getWidth() * (float)i / 12.0f), p.getY(), p.getBottom());
    for (int i = 1; i < 6; ++i) g.drawHorizontalLine(roundToInt(p.getY() + p.getHeight() * (float)i / 6.0f), p.getX(), p.getRight());

    // envelope curve (one cycle), rasterized exactly like the engine
    manna::CurveSpec spec; spec.count = (int)std::min(pts.size(), (size_t)manna::kMaxCurvePoints);
    for (int i = 0; i < spec.count; ++i) spec.points[(size_t)i] = pts[(size_t)i];
    spec.tension = proc.getCurveTension();
    manna::LutTable lut; manna::rasterizeCurve(spec, lut);
    Path c;
    for (int i = 0; i <= 200; ++i) {
        const float x = (float)i / 200.0f; const auto s = toScreen({x, manna::readLut(lut, x)});
        if (i == 0) c.startNewSubPath(s); else c.lineTo(s);
    }
    g.setColour(colours::goldHi.withAlpha(hover ? 0.55f : 0.22f)); g.strokePath(c, PathStrokeType(hover ? 1.6f : 1.2f));

    // live traces: input (blue), sidechain (gold), output (cyan, filled)
    auto trace = [&](const float* h, float lift) {
        Path t;
        for (int i = 0; i < kHist; ++i) {
            const float v = levelNorm(h[(histPos + i) % kHist]);
            const Point<float> q(p.getX() + p.getWidth() * (float)i / (float)(kHist - 1), p.getBottom() - (lift + v * (1.0f - lift)) * p.getHeight() * 0.92f);
            if (i == 0) t.startNewSubPath(q); else t.lineTo(q);
        }
        return t;
    };
    const Path tin = trace(hIn, 0.0f), tsc = trace(hSc, 0.0f), tout = trace(hOut, 0.0f);
    Path fill(tout); fill.lineTo(p.getRight(), p.getBottom()); fill.lineTo(p.getX(), p.getBottom()); fill.closeSubPath();
    g.setGradientFill(ColourGradient(colours::cyan.withAlpha(0.28f), 0, p.getY(), colours::blue.withAlpha(0.02f), 0, p.getBottom(), false));
    g.fillPath(fill);
    auto glowLine = [&](const Path& t, Colour col, float w) {
        g.setColour(col.withAlpha(0.18f)); g.strokePath(t, PathStrokeType(w * 3.5f, PathStrokeType::curved, PathStrokeType::rounded));
        g.setColour(col); g.strokePath(t, PathStrokeType(w, PathStrokeType::curved, PathStrokeType::rounded));
    };
    glowLine(tin, colours::blueGlow.withAlpha(0.85f), 1.2f);
    glowLine(tsc, colours::amber, 1.5f);
    glowLine(tout, colours::cyan, 1.8f);

    if (hover) {
        for (size_t i = 0; i < pts.size(); ++i) {
            const auto s = toScreen(pts[i]);
            g.setColour(colours::gold); g.fillEllipse(s.x - 4.0f, s.y - 4.0f, 8.0f, 8.0f);
            g.setColour(colours::ink); g.drawEllipse(s.x - 4.0f, s.y - 4.0f, 8.0f, 8.0f, 1.0f);
        }
        g.setColour(colours::textDim); g.setFont(sans(9.5f));
        g.drawText("CURVE: DRAG POINTS  -  DOUBLE-CLICK ADD / REMOVE", p.reduced(4.0f, 2.0f), Justification::bottomRight);
    }
    if (status.isNotEmpty()) {
        const auto f = sans(10.0f);
        const float tw = jmin(p.getWidth() - 8.0f, GlyphArrangement::getStringWidth(f, status) + 12.0f);
        auto r = Rectangle<float>(tw, 15.0f);
        r = hover ? r.withPosition(p.getX() + 2.0f, p.getBottom() - 17.0f) : r.withPosition(p.getRight() - tw - 2.0f, p.getBottom() - 17.0f);
        g.setColour(colours::ink.withAlpha(0.72f)); g.fillRoundedRectangle(r, 4.0f);
        g.setColour(colours::text.withAlpha(0.85f)); g.setFont(f);
        g.drawFittedText(status, r.reduced(6.0f, 0.0f).toNearestInt(), Justification::centred, 1, 0.8f);
    }
}

void Scope::mouseDown(const MouseEvent& e) { dragIndex = hit(e.position); }
void Scope::mouseDrag(const MouseEvent& e) {
    if (dragIndex < 0) return;
    auto c = fromScreen(e.position); const size_t i = (size_t)dragIndex;
    if (i == 0) c.x = 0.0f; else if (i == pts.size() - 1) c.x = 1.0f; else c.x = jlimit(pts[i - 1].x, pts[i + 1].x, c.x);
    pts[i] = c; proc.setCurvePoints(pts); repaint();
}
void Scope::mouseDoubleClick(const MouseEvent& e) {
    const int h = hit(e.position);
    if (h > 0 && h < (int)pts.size() - 1) pts.erase(pts.begin() + h);
    else if (h < 0 && pts.size() < (size_t)manna::kMaxCurvePoints) {
        auto c = fromScreen(e.position);
        auto it = std::upper_bound(pts.begin(), pts.end(), c.x, [](float x, const manna::CurvePoint& q) { return x < q.x; });
        pts.insert(it, c);
    }
    proc.setCurvePoints(pts); repaint();
}

// =============================== GateSteps ===============================
// Cells in four groups of four, matching the painted plate (20-unit cells, small and group gaps).
Rectangle<float> GateSteps::cell16(int i) const {
    const float W = (float)getWidth(), H = (float)getHeight();
    const float x0 = W * 0.0253f, span = W * 0.951f;            // painted cells run from 870 to 1247
    const float small = span * 0.0074f, group = span * 0.0204f;
    const float cw = (span - 12.0f * small - 3.0f * group) / 16.0f;
    const float x = x0 + (float)i * cw + (float)(i - i / 4) * small + (float)(i / 4) * group;
    const float ch = jmin(H * 0.64f, cw * 1.03f);
    return {x, H * 0.5f - ch * 0.5f, cw, ch};
}
Rectangle<float> GateSteps::cell(int i) const {
    if (cellCount() == 16) return cell16(i);
    auto r = cell16(i / 2);                                       // 32 steps: each painted cell holds two
    const float hw = (r.getWidth() - 1.5f) * 0.5f;
    return (i & 1) ? r.withTrimmedLeft(hw + 1.5f) : r.withWidth(hw);
}
int GateSteps::cellCount() const { return roundToInt(proc.apvts.getRawParameterValue("gatesteps")->load()) > 16 ? 32 : 16; }
int GateSteps::stepAt(float x) const {
    const int n = cellCount();
    for (int i = 0; i < n; ++i) { auto c = cell(i); if (x < c.getRight() + 1.0f) return i; }
    return n - 1;
}
void GateSteps::paint(Graphics& g) {
    const uint32_t pat = proc.getGatePattern();
    const int steps = roundToInt(proc.apvts.getRawParameterValue("gatesteps")->load());
    const bool gateMode = roundToInt(proc.apvts.getRawParameterValue("mode")->load()) == 4;
    const int n = cellCount();
    const float rad = n == 32 ? 2.0f : 3.0f;
    if (n == 32) // cover the painted 16-cell faces so half cells read cleanly
        for (int i = 0; i < 16; ++i) { g.setColour(Colour(0xff050a12)); g.fillRoundedRectangle(cell16(i).expanded(0.6f), 3.5f); }
    for (int i = 0; i < n; ++i) {
        auto r = cell(i);
        const bool on = (pat >> i) & 1u;
        if (i >= steps) {
            g.setColour(Colour(0xff060b13)); g.fillRoundedRectangle(r, rad);
            g.setColour(Colour(0xff17222f)); g.drawRoundedRectangle(r, rad, 0.8f);
            continue;
        }
        if (on) {
            const float a = gateMode ? 1.0f : 0.7f, lv = jlimit(0.05f, 1.0f, proc.getGateLevel(i));
            g.setColour(Colour(0xff2a1a08)); g.fillRoundedRectangle(r, rad);                // empty part = volume headroom
            auto f = r.withTrimmedTop(r.getHeight() * (1.0f - lv));
            g.setColour(colours::amber.withAlpha(0.20f * a * lv)); g.fillRoundedRectangle(r.expanded(n == 32 ? 1.5f : 3.0f), rad + 2.0f);
            g.setGradientFill(ColourGradient(colours::goldHi.withMultipliedAlpha(a), r.getCentreX(), r.getY(), Colour(0xffe09a3a).withMultipliedAlpha(a), r.getCentreX(), r.getBottom(), false));
            g.fillRoundedRectangle(f, rad);
            g.setColour(Colour(0xfffff3cf).withAlpha(0.9f * a)); g.drawRoundedRectangle(r.reduced(0.5f), rad, 0.8f);
        } else {
            g.setGradientFill(ColourGradient(Colour(0xff17406e), r.getCentreX(), r.getY(), Colour(0xff0b2140), r.getCentreX(), r.getBottom(), false));
            g.fillRoundedRectangle(r, rad);
            g.setColour(Colour(0xff3d78b4)); g.drawRoundedRectangle(r.reduced(0.5f), rad, 0.8f);
        }
    }
}
void GateSteps::showMenu() {
    PopupMenu m, pats; const int steps = roundToInt(proc.apvts.getRawParameterValue("gatesteps")->load());
    String cat;
    for (int i = 0; i < manna::kNumGatePatterns; ++i) {
        const auto& gp = manna::gatePattern(i);
        if (cat != gp.category) { cat = gp.category; pats.addSectionHeader(cat.toUpperCase()); }
        pats.addItem(100 + i, gp.name);
    }
    m.addSubMenu("Patterns", pats);
    m.addItem(200, "Random (musical)");
    m.addItem(201, "Reset volumes");
    m.addSectionHeader("GATE LENGTH");
    for (int s : {4, 6, 8, 12, 16, 24, 32}) m.addItem(s, String(s) + " steps", true, s == steps);
    m.showMenuAsync(PopupMenu::Options().withTargetComponent(this), [this](int r) {
        if (r <= 0) return;
        if (r >= 100 && r < 100 + manna::kNumGatePatterns) proc.applyGatePattern(r - 100);
        else if (r == 200) proc.randomizeGate();
        else if (r == 201) for (int s = 0; s < 32; ++s) proc.setGateLevel(s, 1.0f);
        else if (r <= 32) proc.setParamPlain("gatesteps", (float)r);
        repaint();
    });
}
void GateSteps::mouseDown(const MouseEvent& e) {
    if (e.mods.isPopupMenu()) { showMenu(); return; }
    levelDrag = e.mods.isShiftDown() || e.mods.isAltDown();
    const int s = stepAt(e.position.x);
    paintValue = !((proc.getGatePattern() >> s) & 1u);
    lastStep = -1; mouseDrag(e);
}
void GateSteps::mouseDrag(const MouseEvent& e) {
    if (e.mods.isPopupMenu()) return;
    const int s = stepAt(e.position.x);
    if (levelDrag) { // SHIFT-drag: draw step volumes
        auto r = cell(s);
        proc.setGateLevel(s, jlimit(0.05f, 1.0f, (r.getBottom() - e.position.y) / r.getHeight()));
        if (!((proc.getGatePattern() >> s) & 1u)) proc.setGatePattern(proc.getGatePattern() | (1u << s));
        repaint(); return;
    }
    if (s == lastStep) return;
    lastStep = s;
    uint32_t pat = proc.getGatePattern();
    pat = paintValue ? (pat | (1u << s)) : (pat & ~(1u << s));
    proc.setGatePattern(pat); repaint();
}

// =============================== Meter ===============================
void Meter::push(float peak) {
    const float v = levelNorm(peak);
    level = v > level ? v : level - (level - v) * 0.18f;
    if (v >= hold) { hold = v; holdFrames = 30; } else if (--holdFrames < 0) hold = jmax(level, hold - 0.02f);
}
void Meter::paint(Graphics& g) {
    auto b = getLocalBounds().toFloat().reduced(3.0f, 4.0f);
    constexpr int n = 24;
    const float sh = b.getHeight() / (float)n;
    for (int i = 0; i < n; ++i) {
        const float frac = ((float)i + 0.5f) / (float)n;
        auto r = Rectangle<float>(b.getX(), b.getBottom() - (float)(i + 1) * sh + 0.8f, b.getWidth(), sh - 1.6f);
        const bool lit = frac <= level;
        const Colour col = frac > 0.78f ? colours::amber : (frac > 0.6f ? Colour(0xff66d4ff) : colours::blue);
        g.setColour(lit ? col : Colour(0xff0a1422)); g.fillRoundedRectangle(r, 1.2f);
        if (lit) { g.setColour(col.withAlpha(0.25f)); g.fillRoundedRectangle(r.expanded(1.5f, 0.6f), 2.0f); }
    }
    if (hold > 0.02f) { g.setColour(Colours::white.withAlpha(0.9f)); g.fillRect(b.getX(), b.getBottom() - hold * b.getHeight(), b.getWidth(), 1.3f); }
}

// =============================== Editor ===============================
void MannaEditor::Content::paint(Graphics& g) {
    const float artH = expanded ? mannaart::kExpH : mannaart::kCmpH;
    const float phys = jmax(0.1f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const int tw = roundToInt(mannaart::kW * phys), th = roundToInt(artH * phys);
    if (cache.isNull() || cacheW != tw || cacheExpanded != expanded) {
        cache = resampleArt(artImage(expanded), tw, th);
        cacheW = tw; cacheExpanded = expanded;
    }
    g.fillAll(colours::ink);
    g.drawImageTransformed(cache, AffineTransform::scale(mannaart::kW / (float)cache.getWidth(), artH / (float)cache.getHeight()), false);
}
void MannaEditor::Content::mouseDoubleClick(const MouseEvent& e) {
    const auto title = expanded ? Rectangle<float>(480, 0, 320, 64) : Rectangle<float>(10, 20, 320, 160);
    if (title.contains(e.position) && onTitleDoubleClick) onTitleDoubleClick();
}

MannaEditor::MannaEditor(MannaProcessor& p) : AudioProcessorEditor(p), proc(p), scope(p), gate(p) {
    // Read the saved size/view FIRST: setResizable()/setConstrainer() can call resized().
    const double savedScale = jlimit(kMinScale, kMaxScale, proc.uiScale);
    const bool savedExpanded = proc.uiExpanded;
    setLookAndFeel(&lnf);
    addAndMakeVisible(content);
    content.onTitleDoubleClick = [this] { setExpanded(!expanded); };

    namespace E = mannaart::exp; namespace C = mannaart::cmp;
    auto knob = [this](ArtKnob& k, const mannaart::Knob& geo, const char* id, const char* tip) {
        k.setGeometry(geo);
        auto* prm = proc.apvts.getParameter(id);
        sAtt.push_back(std::make_unique<SA>(proc.apvts, id, k));
        k.setDoubleClickReturnValue(true, (double)prm->convertFrom0to1(prm->getDefaultValue()));
        k.setTooltip(tip);
        content.addAndMakeVisible(k);
        k.setBounds(knobBounds(geo));
    };
    knob(depth, E::k_depth, "depth", "DEPTH: how deep MANNA ducks.");
    knob(low, E::k_low, "low", "LOW DEPTH: duck depth below the crossover (sub and bass).");
    knob(high, E::k_high, "high", "HIGH DEPTH: duck depth above the crossover.");
    knob(xover, E::k_xover, "crossover", "CROSSOVER between the low and high bands.");
    knob(length, E::k_length, "length", "LENGTH of each duck. AUTO = one division. AUTO-FIT sets it from your kick.");
    knob(offset, E::k_offset, "offset", "OFFSET: nudge the duck earlier or later.");
    knob(thresh, E::k_thresh, "threshold", "SC THRESHOLD: how loud a sidechain hit must be to trigger.");
    knob(gateAtk, E::k_gateatk, "gateatk", "GATE ATTACK: fade-in of each gate step.");
    knob(gateRel, E::k_gaterel, "gaterel", "GATE RELEASE: fade-out of each gate step.");
    knob(output, E::k_output, "output", "OUTPUT level after MANNA.");
    knob(cDepth, C::k_depth, "depth", "DEPTH: how deep MANNA ducks.");
    knob(cLow, C::k_low, "low", "LOW DEPTH: duck depth below the crossover.");
    knob(cHigh, C::k_high, "high", "HIGH DEPTH: duck depth above the crossover.");
    offset.bipolar = true; output.bipolar = true;
    for (auto* k : {&depth, &gateAtk, &gateRel, &cDepth}) k->valueOnCap = ArtKnob::ValueOnCap::Always;
    for (auto* k : {&cLow, &cHigh}) k->valueOnCap = ArtKnob::ValueOnCap::Hover;

    std::pair<ArtKnob*, Rectangle<float>> pillMap[] = {{&low, E::pill_low}, {&high, E::pill_high}, {&xover, E::pill_xover},
                                                       {&length, E::pill_length}, {&offset, E::pill_offset}, {&thresh, E::pill_thresh}};
    for (auto& [k, r] : pillMap) {
        pills.push_back(std::make_unique<ValueText>(*k));
        content.addAndMakeVisible(*pills.back());
        pills.back()->setBounds(snap(r));
        k->onValueChange = [v = pills.back().get()] { v->repaint(); };
    }
    content.addAndMakeVisible(outValue);
    outValue.setBounds(snap(E::outvalue)); outValue.fontScale = 0.68f;
    output.onValueChange = [this] { outValue.repaint(); };

    auto toggle = [this](LedToggle& t, Rectangle<float> r, Point<float> led, const char* id, const char* tip) {
        t.led = led; t.setTooltip(tip);
        bAtt.push_back(std::make_unique<BA>(proc.apvts, id, t));
        content.addAndMakeVisible(t); t.setBounds(snap(r));
    };
    toggle(soloLow, E::tog_sololow, E::led_sololow, "sololow", "SOLO LOW: hear only the low band (to set the crossover).");
    toggle(preDuck, E::tog_preduck, E::led_preduck, "preduck", "AUTO PRE-DUCK: starts the duck a few ms early so the kick hits clean.");
    toggle(kickFocus, E::tog_kickfocus, E::led_kickfocus, "kickfocus", "KICK FOCUS: the trigger listens only to the kick's low end.");
    toggle(autoGain, E::tog_autogain, E::led_autogain, "autogain", "AUTO GAIN: keeps level consistent, never louder than the dry peak.");

    spectral.setButtonText("SPECTRAL");
    spectral.setTooltip("SPECTRAL DUCK: dips only the frequencies your kick uses (learned from the sidechain), so the bass keeps its body.");
    bAtt.push_back(std::make_unique<BA>(proc.apvts, "spectral", spectral));
    content.addAndMakeVisible(spectral); spectral.setBounds(380, 78, 66, 18);

    shapesBtn.setButtonText("SHAPES");
    shapesBtn.setTooltip("SHAPES: 16 one-click pump shapes. You can still drag the curve after.");
    shapesBtn.onClick = [this] { showShapeMenu(); };
    content.addAndMakeVisible(shapesBtn); shapesBtn.setBounds(22, 78, 66, 18);
    swing.label = "SWING";
    swing.setTooltip("SWING: pushes every second pump and gate step later for groove. Drag up/down, double-click to reset.");
    sAtt.push_back(std::make_unique<SA>(proc.apvts, "swing", swing));
    swing.setDoubleClickReturnValue(true, 0.0);
    content.addAndMakeVisible(swing); swing.setBounds(22, 252, 78, 20);
    cutsBtn.setButtonText("CUTS");
    cutsBtn.setTooltip("SMART CUTS: drop out the end of every 4/8/16 bars, or learn your drums' groove and cut with it.");
    cutsBtn.onClick = [this] { showCutsMenu(); };
    content.addAndMakeVisible(cutsBtn); cutsBtn.setBounds(106, 252, 96, 20);
    for (auto* b : {&undoBtn, &redoBtn}) { b->chevron = false; content.addAndMakeVisible(*b); }
    undoBtn.setButtonText("UNDO"); undoBtn.setTooltip("Undo (Cmd/Ctrl+Z)"); undoBtn.onClick = [this] { undo(); };
    redoBtn.setButtonText("REDO"); redoBtn.setTooltip("Redo (Shift+Cmd/Ctrl+Z)"); redoBtn.onClick = [this] { redo(); };
    undoBtn.setBounds(392, 18, 46, 22); redoBtn.setBounds(442, 18, 46, 22);
    setWantsKeyboardFocus(true);
    patternsBtn.setButtonText("PATTERNS");
    patternsBtn.setTooltip("GATE PATTERNS: 30 factory patterns and a musical random.");
    patternsBtn.onClick = [this] { gate.showMenu(); };
    content.addAndMakeVisible(patternsBtn); patternsBtn.setBounds(872, 225, 84, 18);
    humanize.label = "HUMAN";
    humanize.setTooltip("HUMANIZE: small per-step volume and timing drift so the gate feels played, not programmed.");
    sAtt.push_back(std::make_unique<SA>(proc.apvts, "gatehuman", humanize));
    humanize.setDoubleClickReturnValue(true, 0.0);
    content.addAndMakeVisible(humanize); humanize.setBounds(1160, 224, 86, 20);

    auto button = [this](ArtButton& b, Rectangle<float> r, ArtButton::Kind kind, const char* tip, std::function<void()> fn) {
        b.kind = kind; b.setTooltip(tip); b.onClick = std::move(fn);
        content.addAndMakeVisible(b); b.setBounds(snap(r));
    };
    button(autoFit, E::tog_autofit, ArtButton::Kind::AutoFitLed, "AUTO-FIT: listens to the next 4 kicks and fits length and crossover to them.", [this] { proc.startAutoFit(); });
    autoFit.led = E::led_autofit;
    button(cAutoFit, C::btn_autofit, ArtButton::Kind::AutoFitGold, "AUTO-FIT: listens to the next 4 kicks and fits length and crossover to them.", [this] { proc.startAutoFit(); });
    button(presetsBtn, E::combo_presetsBtn, ArtButton::Kind::Plain, "Factory presets", [this] { showPresetMenu(); });
    button(saveBtn, E::btn_save, ArtButton::Kind::Plain, "Save your own preset to a file", [this] { savePreset(); });
    button(loadBtn, E::btn_load, ArtButton::Kind::Plain, "Load a preset file", [this] { loadPreset(); });
    button(viewBtnExp, E::btn_view, ArtButton::Kind::ViewCollapse, "Compact view", [this] { setExpanded(false); });
    button(viewBtnCmp, C::btn_view, ArtButton::Kind::ViewExpand, "Full view", [this] { setExpanded(true); });

    auto combo = [this](ComboBox& cb, Rectangle<float> r, const char* id, const StringArray& items, bool centred, const char* tip) {
        cb.addItemList(items, 1); cb.getProperties().set("centred", centred); cb.setTooltip(tip);
        if (id != nullptr) cAtt.push_back(std::make_unique<CA>(proc.apvts, id, cb));
        content.addAndMakeVisible(cb); cb.setBounds(snap(r));
        cb.addListener(this);
    };
    combo(modeBox, E::combo_mode, "mode", modeItems(), false, "MODE: Auto Sync follows the sidechain when it plays, tempo when it stops. "
          "Covenant: put a MANNA on your kick in Covenant Send and this one in Covenant Listen - no sidechain routing. Covenant Live: same, with zero latency for live looping (predicts the kick from the last bars).");
    combo(divisionBox, E::combo_division, "division", divisionNames(), false, "DIVISION of the tempo-synced pump");
    modeBox.onChange = [this] { gate.repaint(); };
    combo(gateDivBox, E::combo_gatediv, "gatediv", divisionNames(), false, "GATE DIVISION: length of each gate step");
    combo(cModeBox, C::combo_mode, "mode", modeItems(), false, "MODE");
    combo(cDivisionBox, C::combo_division, "division", divisionNames(), true, "DIVISION");
    combo(presetBox, E::combo_preset, nullptr, {}, false, "Factory presets");
    for (const char* cat : kPresetCategories) {
        presetBox.addSectionHeading(cat);
        for (int i = 0; i < manna::kNumPresets; ++i)
            if (String(manna::factoryPreset(i).category) == cat) presetBox.addItem(manna::factoryPreset(i).name, i + 1);
    }
    presetBox.onChange = [this] {
        const int idx = presetBox.getSelectedId() - 1;
        if (idx >= 0 && idx != proc.getCurrentProgram()) { proc.setCurrentProgram(idx); scope.reload(); gate.repaint(); }
    };

    content.addAndMakeVisible(scope); scope.setBounds(snap(E::scope));
    swing.toFront(false); cutsBtn.toFront(false);
    content.addAndMakeVisible(gate); gate.setBounds(snap(E::gatesteps));
    gate.setTooltip("GATE STEPS (Gate mode): click or drag to paint. SHIFT-drag sets each step's volume. Right-click: patterns, random, length up to 32.");
    content.addAndMakeVisible(meterIn); meterIn.setBounds(snap(E::meter_in));
    content.addAndMakeVisible(meterOut); meterOut.setBounds(snap(E::meter_out));

    syncPresetDisplay();
    expanded = savedExpanded;
    content.expanded = expanded;
    setResizable(true, true);
    applyConstrainer();
    setSize(roundToInt(kBaseW * savedScale), roundToInt((expanded ? kExpandedH : kCompactH) * savedScale));
    layoutContent();
    startTimerHz(30);
}

MannaEditor::~MannaEditor() { stopTimer(); setLookAndFeel(nullptr); }

void MannaEditor::applyConstrainer() {
    const int h = expanded ? kExpandedH : kCompactH;
    constrainer.setFixedAspectRatio((double)kBaseW / (double)h);
    constrainer.setSizeLimits(roundToInt(kBaseW * kMinScale), roundToInt(h * kMinScale), roundToInt(kBaseW * kMaxScale), roundToInt(h * kMaxScale));
    setConstrainer(&constrainer);
}

void MannaEditor::setExpanded(bool e) {
    expanded = e; proc.uiExpanded = e; content.expanded = e;
    const double s = (double)getWidth() / kBaseW;
    applyConstrainer();
    setSize(roundToInt(kBaseW * s), roundToInt((e ? kExpandedH : kCompactH) * s));
    layoutContent();
    content.repaint();
}

void MannaEditor::resized() {
    const int h = expanded ? kExpandedH : kCompactH;
    const float s = (float)getWidth() / (float)kBaseW;
    proc.uiScale = s;
    content.setBounds(0, 0, kBaseW, h);
    content.setTransform(AffineTransform::scale(s, (float)getHeight() / (float)h));
    layoutContent();
}

void MannaEditor::layoutContent() {
    Component* expOnly[] = {&scope, &gate, &depth, &low, &high, &xover, &length, &offset, &thresh, &gateAtk, &gateRel, &output, &soloLow, &preDuck,
                            &kickFocus, &autoGain, &spectral, &autoFit, &presetsBtn, &saveBtn, &loadBtn, &viewBtnExp, &presetBox, &gateDivBox, &modeBox,
                            &divisionBox, &meterIn, &meterOut, &outValue};
    Component* cmpOnly[] = {&cDepth, &cLow, &cHigh, &cModeBox, &cDivisionBox, &cAutoFit, &viewBtnCmp};
    for (auto* c : expOnly) c->setVisible(expanded);
    for (auto& v : pills) v->setVisible(expanded);
    for (auto* c : cmpOnly) c->setVisible(!expanded);
}

void MannaEditor::syncPresetDisplay() {
    lastPreset = proc.getCurrentProgram();
    presetBox.setSelectedId(lastPreset + 1, dontSendNotification);
}

// Undo/redo: snapshot the sound state (no UI size) every 0.5 s while no mouse button is held,
// so one drag/gesture = one step. Message thread only.
void MannaEditor::trackUndo() {
    undoBtn.setEnabled(!undoStack.empty()); redoBtn.setEnabled(!redoStack.empty());
    if (++snapFrames < 15 || ModifierKeys::currentModifiers.isAnyMouseButtonDown()) return;
    snapFrames = 0;
    MemoryBlock now; proc.getSoundState(now);
    if (lastSnap.isEmpty()) { lastSnap = now; return; }
    if (now == lastSnap) return;
    undoStack.push_back(std::move(lastSnap));
    if (undoStack.size() > 64) undoStack.erase(undoStack.begin());
    redoStack.clear();
    lastSnap = std::move(now);
}
void MannaEditor::undo() {
    trackUndo(); snapFrames = 15; trackUndo();    // capture any pending change first
    if (undoStack.empty()) return;
    redoStack.push_back(std::move(lastSnap));
    lastSnap = std::move(undoStack.back()); undoStack.pop_back();
    proc.setSoundState(lastSnap); afterStateRestore();
}
void MannaEditor::redo() {
    if (redoStack.empty()) return;
    undoStack.push_back(std::move(lastSnap));
    lastSnap = std::move(redoStack.back()); redoStack.pop_back();
    proc.setSoundState(lastSnap); afterStateRestore();
}
void MannaEditor::afterStateRestore() {
    scope.reload(); gate.repaint(); syncPresetDisplay(); refreshCutsText();
    undoBtn.setEnabled(!undoStack.empty()); redoBtn.setEnabled(!redoStack.empty());
}
bool MannaEditor::keyPressed(const KeyPress& k) {
    const bool cmd = k.getModifiers().isCommandDown();
    if (cmd && (k.getKeyCode() == 'Z' || k.getKeyCode() == 'z')) { if (k.getModifiers().isShiftDown()) redo(); else undo(); return true; }
    if (cmd && (k.getKeyCode() == 'Y' || k.getKeyCode() == 'y')) { redo(); return true; }
    return false;
}

void MannaEditor::showCutsMenu() {
    PopupMenu m;
    auto choiceSub = [this](const char* id, const char* title) {
        PopupMenu s; s.addSectionHeader(title);
        auto* prm = dynamic_cast<AudioParameterChoice*>(proc.apvts.getParameter(id));
        for (int i = 0; i < prm->choices.size(); ++i) s.addItem(prm->choices[i], true, prm->getIndex() == i, [this, id, i] { proc.setParamPlain(id, (float)i); refreshCutsText(); });
        return s;
    };
    m.addSectionHeader("PHRASE DROP-OUTS");
    m.addSubMenu("Every", choiceSub("cutevery", "DROP OUT EVERY"));
    m.addSubMenu("Length", choiceSub("cutlen", "DROP-OUT LENGTH (END OF PHRASE)"));
    m.addSubMenu("Style", choiceSub("cutstyle", "WHAT DROPS OUT"));
    m.addSectionHeader("GROOVE CUTS (needs sidechain drums)");
    m.addItem("Learn groove: play on the hits", [this] { proc.startGrooveLearn(false); });
    m.addItem("Learn groove: cut on the hits", [this] { proc.startGrooveLearn(true); });
    m.showMenuAsync(PopupMenu::Options().withTargetComponent(&cutsBtn));
}

void MannaEditor::refreshCutsText() {
    auto* every = dynamic_cast<AudioParameterChoice*>(proc.apvts.getParameter("cutevery"));
    const String t = every->getIndex() == 0 ? String("CUTS OFF") : "CUTS " + every->getCurrentChoiceName().replace(" BARS", "B");
    if (cutsBtn.getButtonText() != t) cutsBtn.setButtonText(t);
}

void MannaEditor::showShapeMenu() {
    PopupMenu m;
    m.addSectionHeader("PUMP SHAPES");
    for (int i = 0; i < manna::kNumShapes; ++i) {
        const auto& s = manna::shape(i);
        manna::LutTable t; manna::rasterizeCurve(s.curve, t);
        Path p; const float w = 40.0f, h = 16.0f;
        for (int k = 0; k <= 40; ++k) {
            const float y = h - h * t[(size_t)(k * (manna::kLutSize - 1) / 40)];
            if (k == 0) p.startNewSubPath(0.0f, y); else p.lineTo((float)k * w / 40.0f, y);
        }
        auto d = std::make_unique<DrawablePath>();
        d->setPath(p); d->setFill(Colours::transparentBlack);
        d->setStrokeFill(colours::blueGlow); d->setStrokeType(PathStrokeType(1.6f));
        PopupMenu::Item it(s.name); it.itemID = i + 1; it.image = std::move(d);
        m.addItem(std::move(it));
    }
    m.showMenuAsync(PopupMenu::Options().withTargetComponent(&shapesBtn), [this](int r) {
        if (r > 0) { proc.applyShape(r - 1); scope.reload(); }
    });
}

void MannaEditor::showPresetMenu() {
    PopupMenu m;
    m.addSectionHeader("MANNA PRESETS");
    for (const char* cat : kPresetCategories) {
        PopupMenu sub; bool current = false;
        for (int i = 0; i < manna::kNumPresets; ++i)
            if (String(manna::factoryPreset(i).category) == cat) { sub.addItem(i + 1, manna::factoryPreset(i).name, true, i == proc.getCurrentProgram()); current |= i == proc.getCurrentProgram(); }
        m.addSubMenu(cat, sub, true, nullptr, current);
    }
    m.addSeparator();
    m.addItem(1001, "Save preset...");
    m.addItem(1002, "Load preset...");
    m.showMenuAsync(PopupMenu::Options().withTargetComponent(&presetsBtn), [this](int r) {
        if (r == 1001) savePreset();
        else if (r == 1002) loadPreset();
        else if (r > 0) { proc.setCurrentProgram(r - 1); scope.reload(); gate.repaint(); syncPresetDisplay(); }
    });
}

static File presetDir() {
    auto d = File::getSpecialLocation(File::userDocumentsDirectory).getChildFile("316").getChildFile("MANNA Presets");
    d.createDirectory();
    return d;
}

void MannaEditor::savePreset() {
    chooser = std::make_unique<FileChooser>("Save MANNA preset", presetDir().getChildFile("My Preset.mannapreset"), "*.mannapreset");
    chooser->launchAsync(FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::warnAboutOverwriting,
                         [this](const FileChooser& fc) {
        auto f = fc.getResult();
        if (f == File()) return;
        f = f.withFileExtension("mannapreset");
        MemoryBlock m; proc.getStateInformation(m);
        if (auto xml = AudioProcessor::getXmlFromBinary(m.getData(), (int)m.getSize())) {
            xml->removeAttribute("uiScale"); xml->removeAttribute("uiExpanded");
            xml->writeTo(f);
            presetBox.setText(f.getFileNameWithoutExtension(), dontSendNotification);
        }
    });
}

void MannaEditor::loadPreset() {
    chooser = std::make_unique<FileChooser>("Load MANNA preset", presetDir(), "*.mannapreset");
    chooser->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [this](const FileChooser& fc) {
        auto f = fc.getResult();
        if (!f.existsAsFile()) return;
        auto xml = parseXML(f);
        if (xml == nullptr || !xml->hasTagName(proc.apvts.state.getType())) return;
        const double keepScale = proc.uiScale; const bool keepExpanded = proc.uiExpanded;
        MemoryBlock m; AudioProcessor::copyXmlToBinary(*xml, m);
        proc.setStateInformation(m.getData(), (int)m.getSize());
        proc.uiScale = keepScale; proc.uiExpanded = keepExpanded;
        scope.reload(); gate.repaint();
        lastPreset = proc.getCurrentProgram();
        presetBox.setText(f.getFileNameWithoutExtension(), dontSendNotification);
    });
}

void MannaEditor::timerCallback() {
    if (proc.finishGrooveIfReady()) { grooveShownFrames = 90; gate.repaint(); }
    refreshCutsText();
    trackUndo();
    animTime += 1.0f / 30.0f;
    // Drain the lock-free visual FIFO (single consumer = this timer)
    manna::VisualFrame f; int count = 0; float gain = 1.0f, pin = 0.0f, pout = 0.0f;
    const float outGain = Decibels::decibelsToGain((float)output.getValue());
    while (proc.engine().popVisual(f)) {
        aIn = jmax(aIn, f.inPeak); aSc = jmax(aSc, f.scPeak); aOut = jmax(aOut, f.outPeak * outGain);
        if (++agg >= 3) { scope.pushFrame(aIn, aSc, aOut); agg = 0; aIn = aSc = aOut = 0; }
        pin = jmax(pin, f.inPeak); pout = jmax(pout, f.outPeak * outGain);
        gain = jmin(gain, f.gainLow); ++count;
    }
    if (count > 0) duckDisplay = 1.0f - gain; else duckDisplay *= 0.9f;
    const float breath = jlimit(0.0f, 1.0f, duckDisplay);

    manna::AutoFitResult r;
    if (proc.pollAutoFitAndApply(r))
        fitText = "FIT " + String(roundToInt(r.decayMs)) + " ms" + (r.fundamentalHz > 0 ? "  -  KICK " + String(roundToInt(r.fundamentalHz)) + " Hz" : String());
    const bool busy = proc.autoFitBusy();
    for (auto* b : {&autoFit, &cAutoFit})
        if (b->busy != busy || busy) { b->busy = busy; b->time = animTime; b->repaint(); }

    if (proc.getCurrentProgram() != lastPreset) { syncPresetDisplay(); scope.reload(); gate.repaint(); }

    if (expanded) {
        meterIn.push(pin); meterOut.push(pout);
        meterIn.repaint(); meterOut.repaint();
        const int modeIdx = roundToInt(proc.apvts.getRawParameterValue("mode")->load());
        const auto& bus = proc.engine().linkBus();
        String link;
        if (modeIdx == 5) link = bus.hasSender() ? "COVENANT: KICK LINKED" : "COVENANT: no kick yet - set your kick's MANNA to Covenant Send and press play";
        else if (modeIdx == 7) link = bus.hasSender() ? "COVENANT LIVE: ZERO LATENCY - PREDICTING YOUR KICK" : "COVENANT LIVE: no kick yet - set your kick's MANNA to Covenant Send";
        else if (modeIdx == 6) link = String("COVENANT: SENDING KICKS") + (bus.hasListener() ? " - LINKED" : " - set your bass MANNA to Covenant Listen");
        else link = proc.sidechainConnected() ? "SIDECHAIN CONNECTED" : "NO SIDECHAIN - SYNCED TO TEMPO";
        if (proc.grooveBusy()) link = "LEARNING GROOVE (2 BARS)...";
        else if (grooveShownFrames > 0) { --grooveShownFrames; link = "GROOVE LEARNED - GATE SET"; }
        scope.status = (busy ? String("LISTENING FOR KICKS...") : fitText) + (fitText.isNotEmpty() || busy ? "   " : "") + link;
        scope.repaint();
        if (std::abs(depth.breath - breath) > 0.01f) { depth.breath = breath; depth.repaint(); }
    } else if (std::abs(cDepth.breath - breath) > 0.01f) { cDepth.breath = breath; cDepth.repaint(); }
}
