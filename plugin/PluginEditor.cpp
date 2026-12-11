#include "PluginEditor.h"

using namespace juce;
using namespace mannaui;

// =============================== LogoView ===============================
void LogoView::paint(Graphics& g) {
    auto r = getLocalBounds().toFloat();
    const float cx = r.getCentreX();
    const float glow = 0.55f + 0.45f * duckAmount; // brighter while MANNA is ducking

    // light beam (soft layers + hot core)
    for (int i = 5; i >= 1; --i) {
        const float w = (float)i * 7.0f;
        g.setColour(colours::blue.withAlpha(0.05f * glow));
        g.fillRect(Rectangle<float>(cx - w * 0.5f, r.getY(), w, r.getHeight()));
    }
    ColourGradient core(colours::blueHot.withAlpha(0.0f), cx, r.getY(), colours::blueHot.withAlpha(0.0f), cx, r.getBottom(), false);
    core.addColour(0.15, colours::blueHot.withAlpha(0.9f * glow));
    core.addColour(0.85, colours::blueHot.withAlpha(0.9f * glow));
    g.setGradientFill(core);
    g.fillRect(Rectangle<float>(cx - 1.2f, r.getY(), 2.4f, r.getHeight()));

    // halo
    const float hw = r.getWidth() * 0.5f, hy = r.getY() + r.getHeight() * 0.2f;
    Rectangle<float> halo(cx - hw * 0.5f, hy - 9.0f, hw, 18.0f);
    for (int i = 3; i >= 1; --i) {
        g.setColour(colours::blue.withAlpha(0.12f * glow));
        g.drawEllipse(halo, 3.0f + (float)i * 3.0f);
    }
    g.setColour(colours::blueHot.withAlpha(0.95f));
    g.drawEllipse(halo, 2.6f);

    // drops: fixed constellation from the logo, drifting slowly downward and fading
    static const float drops[][3] = { // x offset (fraction of width), y (fraction of height), size
        {-0.24f, 0.36f, 1.0f}, {0.24f, 0.36f, 1.0f}, {-0.40f, 0.50f, 0.75f}, {-0.12f, 0.49f, 1.15f},
        {0.12f, 0.49f, 1.15f}, {0.40f, 0.50f, 0.75f}, {-0.26f, 0.63f, 1.0f}, {0.0f, 0.65f, 1.2f},
        {0.26f, 0.63f, 1.0f}, {-0.12f, 0.77f, 0.95f}, {0.12f, 0.77f, 0.95f}};
    const float span = r.getHeight() * 0.62f;
    for (int i = 0; i < 11; ++i) {
        const float phase = std::fmod(time * 0.06f + (float)i * 0.0f, 1.0f);
        float y = r.getY() + drops[i][1] * r.getHeight() + phase * span * 0.25f;
        float alpha = 1.0f;
        const float fall = std::fmod(time * 0.18f + (float)i * 0.37f, 1.0f); // individual shimmer
        alpha = 0.75f + 0.25f * std::sin(fall * MathConstants<float>::twoPi);
        if (y > r.getBottom() - 8.0f) y -= span * 0.25f;
        const float s = drops[i][2] * r.getWidth() * 0.055f;
        const float x = cx + drops[i][0] * r.getWidth() * 0.8f;
        Path d; // teardrop
        d.startNewSubPath(x, y - s * 1.6f);
        d.cubicTo(x + s * 0.2f, y - s * 0.9f, x + s, y - s * 0.2f, x + s, y + s * 0.35f);
        d.addCentredArc(x, y + s * 0.35f, s, s, 0.0f, MathConstants<float>::halfPi, MathConstants<float>::pi * 1.5f, false);
        d.cubicTo(x - s, y - s * 0.2f, x - s * 0.2f, y - s * 0.9f, x, y - s * 1.6f);
        d.closeSubPath();
        for (int k = 3; k >= 1; --k) { // soft electric glow
            g.setColour(colours::blue.withAlpha(0.10f * alpha * glow));
            g.strokePath(d, PathStrokeType(s * 0.45f * (float)k));
        }
        ColourGradient dg(Colours::white, x, y - s * 0.6f, colours::blueHot.withAlpha(0.95f), x, y + s * 1.3f, false);
        g.setGradientFill(dg);
        g.setOpacity(alpha);
        g.fillPath(d);
        g.setOpacity(1.0f);
    }
}

// =============================== ModeList ===============================
void ModeList::paint(Graphics& g) {
    const int sel = roundToInt(param.convertFrom0to1(param.getValue()));
    const float rowH = (float)getHeight() / 5.0f;
    // thin connector line between LEDs, like the banner
    g.setColour(Colour(0xff3a3a3a));
    g.drawLine(16.0f, rowH * 0.5f, 16.0f, rowH * 4.5f, 1.0f);
    for (int i = 0; i < 5; ++i) {
        auto row = Rectangle<float>(0, rowH * (float)i, (float)getWidth(), rowH);
        auto led = Rectangle<float>(10.0f, row.getCentreY() - 6.0f, 12.0f, 12.0f);
        MannaLookAndFeel::drawLed(g, led, i == sel, i == hover);
        g.setColour(i == sel ? colours::text : (i == hover ? colours::text.withAlpha(0.85f) : colours::textDim));
        g.setFont(labelFont(rowH * 0.42f, 0.1f));
        g.drawText(modeNames()[i], row.withTrimmedLeft(36.0f), Justification::centredLeft);
    }
}

void ModeList::mouseDown(const MouseEvent& e) {
    const int r = rowAt(e.y);
    param.beginChangeGesture();
    param.setValueNotifyingHost(param.convertTo0to1((float)r));
    param.endChangeGesture();
    repaint();
}

// =============================== CurveEditor ===============================
Point<float> CurveEditor::toScreen(manna::CurvePoint c) const {
    auto p = plot();
    return {p.getX() + c.x * p.getWidth(), p.getBottom() - c.y * p.getHeight()};
}
manna::CurvePoint CurveEditor::fromScreen(Point<float> s) const {
    auto p = plot();
    return {jlimit(0.0f, 1.0f, (s.x - p.getX()) / p.getWidth()), jlimit(0.0f, 1.0f, (p.getBottom() - s.y) / p.getHeight())};
}
int CurveEditor::hit(Point<float> s) const {
    for (int i = (int)pts.size() - 1; i >= 0; --i)
        if (toScreen(pts[(size_t)i]).getDistanceFrom(s) < 9.0f) return i;
    return -1;
}

void CurveEditor::pushFrame(float sc, float out, float gain) {
    histSc[histPos] = sc; histOut[histPos] = out; histGain[histPos] = gain;
    histPos = (histPos + 1) % kHist;
}

void CurveEditor::paint(Graphics& g) {
    auto b = getLocalBounds().toFloat();
    g.setColour(Colour(0xff060a12)); g.fillRoundedRectangle(b, 8.0f);
    g.setColour(colours::panelEdge); g.drawRoundedRectangle(b.reduced(0.5f), 8.0f, 1.0f);
    auto p = plot();

    // grid
    g.setColour(Colour(0xff121a28));
    for (int i = 1; i < 4; ++i) {
        const float x = p.getX() + p.getWidth() * (float)i / 4.0f; g.drawVerticalLine(roundToInt(x), p.getY(), p.getBottom());
        const float y = p.getY() + p.getHeight() * (float)i / 4.0f; g.drawHorizontalLine(roundToInt(y), p.getX(), p.getRight());
    }

    // live waveform overlay: sidechain (blue) behind, shaped output (gold) in front
    const float bw = p.getWidth() / (float)kHist;
    for (int i = 0; i < kHist; ++i) {
        const int idx = (histPos + i) % kHist;
        const float x = p.getX() + (float)i * bw;
        const float hs = jmin(1.0f, histSc[idx]) * p.getHeight() * 0.48f;
        const float ho = jmin(1.0f, histOut[idx]) * p.getHeight() * 0.48f;
        g.setColour(colours::blue.withAlpha(0.22f));
        g.fillRect(x, p.getCentreY() - hs, bw + 0.3f, hs * 2.0f);
        g.setColour(colours::gold.withAlpha(0.32f));
        g.fillRect(x, p.getCentreY() - ho, bw + 0.3f, ho * 2.0f);
    }

    // envelope curve, rasterized exactly like the engine does
    manna::CurveSpec spec; spec.count = (int)std::min(pts.size(), (size_t)manna::kMaxCurvePoints);
    for (int i = 0; i < spec.count; ++i) spec.points[(size_t)i] = pts[(size_t)i];
    spec.tension = proc.getCurveTension();
    manna::LutTable lut; manna::rasterizeCurve(spec, lut);
    Path c;
    for (int i = 0; i <= 256; ++i) {
        const float x = (float)i / 256.0f;
        const auto s = toScreen({x, manna::readLut(lut, x)});
        if (i == 0) c.startNewSubPath(s); else c.lineTo(s);
    }
    Path fill(c); fill.lineTo(p.getRight(), p.getBottom()); fill.lineTo(p.getX(), p.getBottom()); fill.closeSubPath();
    g.setGradientFill(ColourGradient(colours::blue.withAlpha(0.20f), 0, p.getY(), colours::blue.withAlpha(0.0f), 0, p.getBottom(), false));
    g.fillPath(fill);
    g.setColour(colours::blue.withAlpha(0.25f)); g.strokePath(c, PathStrokeType(6.0f));
    g.setColour(colours::blueHot); g.strokePath(c, PathStrokeType(2.0f));
    for (size_t i = 0; i < pts.size(); ++i) {
        const auto s = toScreen(pts[i]);
        g.setColour(colours::gold); g.fillEllipse(s.x - 4.5f, s.y - 4.5f, 9.0f, 9.0f);
        g.setColour(Colour(0xff1a1206)); g.drawEllipse(s.x - 4.5f, s.y - 4.5f, 9.0f, 9.0f, 1.0f);
    }
    g.setColour(colours::textDim); g.setFont(labelFont(10.0f));
    g.drawText("DRAG POINTS  -  DOUBLE-CLICK TO ADD / REMOVE", b.reduced(12, 4), Justification::bottomRight);
}

void CurveEditor::mouseDown(const MouseEvent& e) { dragIndex = hit(e.position); }
void CurveEditor::mouseDrag(const MouseEvent& e) {
    if (dragIndex < 0) return;
    auto c = fromScreen(e.position);
    const size_t i = (size_t)dragIndex;
    if (i == 0) c.x = 0.0f;
    else if (i == pts.size() - 1) c.x = 1.0f;
    else c.x = jlimit(pts[i - 1].x, pts[i + 1].x, c.x);
    pts[i] = c;
    commit(); repaint();
}
void CurveEditor::mouseUp(const MouseEvent&) { dragIndex = -1; }
void CurveEditor::mouseDoubleClick(const MouseEvent& e) {
    const int h = hit(e.position);
    if (h > 0 && h < (int)pts.size() - 1) pts.erase(pts.begin() + h);
    else if (h < 0 && pts.size() < (size_t)manna::kMaxCurvePoints) {
        auto c = fromScreen(e.position);
        auto it = std::upper_bound(pts.begin(), pts.end(), c.x, [](float x, const manna::CurvePoint& q) { return x < q.x; });
        pts.insert(it, c);
    }
    commit(); repaint();
}

// =============================== GateGrid ===============================
void GateGrid::paint(Graphics& g) {
    const uint32_t pat = proc.getGatePattern();
    const float w = (float)getWidth() / 16.0f;
    const bool active = roundToInt(proc.apvts.getRawParameterValue("mode")->load()) == 4;
    const int steps = roundToInt(proc.apvts.getRawParameterValue("gatesteps")->load());
    for (int i = 0; i < 16; ++i) {
        auto cell = Rectangle<float>((float)i * w, 0, w, (float)getHeight()).reduced(2.0f);
        const bool on = (pat >> i) & 1u;
        if (i >= steps) { g.setColour(Colour(0xff080c14)); g.fillRoundedRectangle(cell, 3.0f); continue; } // beyond the loop length
        g.setColour(on ? (active ? colours::gold : colours::goldDim) : Colour(0xff0d131e));
        g.fillRoundedRectangle(cell, 3.0f);
        g.setColour(i % 4 == 0 ? colours::textDim : colours::panelEdge);
        g.drawRoundedRectangle(cell, 3.0f, 1.0f);
    }
}
void GateGrid::mouseDown(const MouseEvent& e) {
    const int s = stepAt(e.position.x);
    const uint32_t pat = proc.getGatePattern();
    paintValue = !((pat >> s) & 1u);
    lastStep = -1;
    mouseDrag(e);
}
void GateGrid::mouseDrag(const MouseEvent& e) {
    const int s = stepAt(e.position.x);
    if (s == lastStep) return;
    lastStep = s;
    uint32_t pat = proc.getGatePattern();
    pat = paintValue ? (pat | (1u << s)) : (pat & ~(1u << s));
    proc.setGatePattern(pat);
    repaint();
}

// =============================== Editor ===============================
void MannaEditor::Content::paint(Graphics& g) {
    auto b = getLocalBounds().toFloat();
    g.setGradientFill(ColourGradient(colours::bgTop, 0, 0, colours::bgBottom, 0, b.getBottom(), false));
    g.fillAll();
    // soft blue haze behind the logo and the knob
    g.setGradientFill(ColourGradient(colours::blue.withAlpha(0.10f), 100, 120, colours::blue.withAlpha(0.0f), 330, 120, true));
    g.fillRect(b);
    // stars
    Random rng(316);
    for (int i = 0; i < 70; ++i) {
        const float x = rng.nextFloat() * b.getWidth(), y = rng.nextFloat() * b.getHeight();
        g.setColour(Colours::white.withAlpha(0.05f + rng.nextFloat() * 0.18f));
        g.fillEllipse(x, y, 1.2f, 1.2f);
    }
    // title
    g.setColour(colours::text);
    g.setFont(titleFont(58.0f, 0.42f));
    g.drawText("MANNA", Rectangle<float>(180, 70, 370, 80).translated(10.0f, 0), Justification::centred, false); // tracking adds a trailing gap; nudge right
    g.setColour(colours::text.withAlpha(0.8f));
    g.setFont(labelFont(15.0f, 0.42f));
    g.drawText("SIDECHAIN SHAPER", Rectangle<float>(195, 148, 340, 24), Justification::centred);
    g.setColour(colours::textDim);
    g.setFont(labelFont(10.0f, 0.3f));
    g.drawText("316", Rectangle<float>(195, 210, 340, 16), Justification::centred);
    // gold divider
    g.setGradientFill(ColourGradient(colours::gold.withAlpha(0.0f), 0, 46, colours::gold.withAlpha(0.0f), 0, 240, false));
    ColourGradient dg(colours::gold.withAlpha(0.0f), 545, 46, colours::gold.withAlpha(0.0f), 545, 240, false);
    dg.addColour(0.5, colours::gold);
    g.setGradientFill(dg);
    g.fillRect(Rectangle<float>(544.5f, 46, 1.5f, 194));

    if (expanded) {
        ColourGradient sg(colours::gold.withAlpha(0.0f), 0, 250, colours::gold.withAlpha(0.0f), b.getWidth(), 250, false);
        sg.addColour(0.5, colours::goldDim);
        g.setGradientFill(sg);
        g.fillRect(Rectangle<float>(20, 250, b.getWidth() - 40, 1.0f));
        g.setColour(colours::textDim);
        g.setFont(labelFont(11.0f, 0.3f));
        g.drawText("CURVE", Rectangle<float>(16, 256, 200, 16), Justification::centredLeft);
        g.drawText("GATE PATTERN", Rectangle<float>(16, 540, 200, 16), Justification::centredLeft);
        g.drawText("BANDS + TIMING", Rectangle<float>(590, 256, 260, 16), Justification::centredLeft);
        g.setColour(colours::panelEdge);
        g.drawRoundedRectangle(Rectangle<float>(580, 274, 290, 352), 8.0f, 1.0f);
    }
}

MannaEditor::MannaEditor(MannaProcessor& p)
    : AudioProcessorEditor(p), proc(p),
      modeList(*p.apvts.getParameter("mode")), curve(p), gate(p) {
    // Read the saved size/view FIRST: setResizable()/setConstrainer() can call resized(),
    // which would overwrite proc.uiScale before we use it.
    const double savedScale = juce::jlimit(0.7, 2.5, proc.uiScale);
    const bool savedExpanded = proc.uiExpanded;
    setLookAndFeel(&lnf);
    addAndMakeVisible(content);
    for (Component* c : std::initializer_list<Component*>{&logo, &modeList, &curve, &gate, &depth, &low, &high, &xover, &length, &offset, &thresh,
                                                          &soloLow, &preDuck, &autoGain, &kickFocus, &presetBox, &divisionBox, &gateDivBox,
                                                          &kickFit, &viewToggle, &scStatus, &fitStatus})
        content.addAndMakeVisible(c);
    logo.setInterceptsMouseClicks(false, false);

    auto knob = [this](Slider& s, const char* id, const char* name, bool big = false) {
        s.setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
        s.setTextBoxStyle(Slider::TextBoxBelow, false, big ? 90 : 70, big ? 22 : 16);
        s.setDoubleClickReturnValue(true, (double)proc.apvts.getParameter(id)->convertFrom0to1(proc.apvts.getParameter(id)->getDefaultValue()));
        sAtt.push_back(std::make_unique<SA>(proc.apvts, id, s));
        auto l = std::make_unique<Label>(String(), name);
        l->setJustificationType(Justification::centred);
        l->setFont(labelFont(big ? 13.0f : 11.0f, 0.25f));
        l->setColour(Label::textColourId, colours::textDim);
        l->setInterceptsMouseClicks(false, false);
        l->getProperties().set("for", s.getComponentID());
        content.addAndMakeVisible(*l);
        knobLabels.push_back(std::move(l));
    };
    knob(depth, "depth", "DEPTH", true);
    knob(low, "low", "LOW"); knob(high, "high", "HIGH"); knob(xover, "crossover", "XOVER");
    knob(length, "length", "LENGTH"); knob(offset, "offset", "OFFSET"); knob(thresh, "threshold", "SC THRESH");
    depth.setTooltip("How deep MANNA ducks.");
    low.setTooltip("Duck depth below the crossover (sub/bass).");
    high.setTooltip("Duck depth above the crossover.");
    length.setTooltip("Envelope length. AUTO = one division. KICK FIT sets this from your kick.");

    bAtt.push_back(std::make_unique<BA>(proc.apvts, "sololow", soloLow));
    bAtt.push_back(std::make_unique<BA>(proc.apvts, "preduck", preDuck));
    bAtt.push_back(std::make_unique<BA>(proc.apvts, "autogain", autoGain));
    bAtt.push_back(std::make_unique<BA>(proc.apvts, "kickfocus", kickFocus));
    autoGain.setTooltip("Keeps level consistent and never louder than the dry signal's peak.");

    divisionBox.addItemList(divisionNames(), 1);
    cAtt.push_back(std::make_unique<CA>(proc.apvts, "division", divisionBox));
    gateDivBox.addItemList(divisionNames(), 1);
    cAtt.push_back(std::make_unique<CA>(proc.apvts, "gatediv", gateDivBox));
    for (int i = 0; i < manna::kNumPresets; ++i) presetBox.addItem(manna::factoryPreset(i).name, i + 1);
    presetBox.setSelectedId(proc.getCurrentProgram() + 1, dontSendNotification);
    presetBox.onChange = [this] {
        const int idx = presetBox.getSelectedId() - 1;
        if (idx >= 0 && idx != proc.getCurrentProgram()) { proc.setCurrentProgram(idx); curve.reload(); gate.repaint(); }
    };

    kickFit.setTooltip("Plays nothing: listens to the next 4 sidechain kicks and fits the duck length to their tail.");
    kickFit.onClick = [this] { proc.startAutoFit(); };
    viewToggle.onClick = [this] { setExpanded(!expanded); };
    for (auto* l : {&scStatus, &fitStatus}) { l->setFont(labelFont(10.0f, 0.15f)); l->setColour(Label::textColourId, colours::textDim); }

    expanded = savedExpanded;
    content.expanded = expanded;
    setResizable(true, true);
    applyConstrainer();
    setSize(roundToInt(kBaseW * savedScale), roundToInt((expanded ? kExpandedH : kCompactH) * savedScale));
    startTimerHz(30);
}

MannaEditor::~MannaEditor() { stopTimer(); setLookAndFeel(nullptr); }

void MannaEditor::applyConstrainer() {
    const int h = expanded ? kExpandedH : kCompactH;
    constrainer.setFixedAspectRatio((double)kBaseW / (double)h);
    constrainer.setSizeLimits(roundToInt(kBaseW * 0.7), roundToInt(h * 0.7), roundToInt(kBaseW * 2.5), roundToInt(h * 2.5));
    setConstrainer(&constrainer);
}

void MannaEditor::setExpanded(bool e) {
    expanded = e;
    proc.uiExpanded = e;
    content.expanded = e;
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
    // ---- compact view (always shown) ----
    logo.setBounds(8, 0, 180, kCompactH);
    presetBox.setBounds(200, 12, 236, 26);
    divisionBox.setBounds(444, 12, 86, 26);
    kickFit.setBounds(560, 12, 104, 26);
    fitStatus.setBounds(668, 12, 140, 26);
    viewToggle.setBounds(818, 12, 52, 26);
    viewToggle.setButtonText(expanded ? "LESS" : "MORE");
    depth.setBounds(560, 52, 160, 176);
    modeList.setBounds(728, 58, 148, 172);
    scStatus.setBounds(200, 222, 340, 18);
    scStatus.setJustificationType(Justification::centred);

    // ---- expanded view ----
    for (Component* c : std::initializer_list<Component*>{&curve, &gate, &low, &high, &xover, &length, &offset, &thresh,
                                                          &soloLow, &preDuck, &autoGain, &kickFocus, &gateDivBox})
        c->setVisible(expanded);
    curve.setBounds(12, 274, 556, 258);
    gate.setBounds(12, 560, 440, 56);
    gateDivBox.setBounds(464, 574, 100, 26);
    const int kx = 590, kw = 90;
    Slider* row1[] = {&low, &high, &xover};
    Slider* row2[] = {&length, &offset, &thresh};
    for (int i = 0; i < 3; ++i) {
        row1[i]->setBounds(kx + i * kw, 300, kw, 96);
        row2[i]->setBounds(kx + i * kw, 418, kw, 96);
    }
    soloLow.setBounds(600, 530, 130, 26); preDuck.setBounds(735, 530, 130, 26);
    autoGain.setBounds(600, 566, 130, 26); kickFocus.setBounds(735, 566, 130, 26);

    // knob name labels sit just above each knob
    Slider* all[] = {&depth, &low, &high, &xover, &length, &offset, &thresh};
    for (size_t i = 0; i < knobLabels.size() && i < 7; ++i) {
        auto kb = all[i]->getBounds();
        knobLabels[i]->setBounds(kb.getX(), kb.getY() - (i == 0 ? 8 : 18), kb.getWidth(), 16);
        knobLabels[i]->setVisible(i == 0 || expanded);
    }
    knobLabels[0]->setBounds(depth.getX(), depth.getBottom() - 4, depth.getWidth(), 16);
    depth.setTextBoxStyle(Slider::TextBoxBelow, false, 0, 0); // value is drawn by the label line below
}

void MannaEditor::timerCallback() {
    animTime += 1.0f / 30.0f;
    // Drain the lock-free visual FIFO (single consumer = this timer)
    manna::VisualFrame f; int count = 0; float sc = 0, out = 0, gain = 1;
    while (proc.engine().popVisual(f)) {
        aSc = jmax(aSc, f.scPeak); aOut = jmax(aOut, f.outPeak); aGain = jmin(aGain, f.gainLow);
        if (++agg >= 3) { curve.pushFrame(aSc, aOut, aGain); agg = 0; aSc = aOut = 0; aGain = 1; }
        sc = f.scPeak; out = f.outPeak; gain = f.gainLow; ++count;
    }
    ignoreUnused(sc, out);
    if (count > 0) duckDisplay = 1.0f - gain;
    else duckDisplay *= 0.9f;
    logo.setLevel(jlimit(0.0f, 1.0f, duckDisplay), animTime);
    if (expanded) curve.repaint();

    // Depth readout + status lines
    knobLabels[0]->setText("DEPTH  " + String(roundToInt(depth.getValue() * 100.0)) + " %", dontSendNotification);
    scStatus.setText(proc.sidechainConnected() ? "SIDECHAIN CONNECTED" : "NO SIDECHAIN  -  SYNCED TO TEMPO", dontSendNotification);
    manna::AutoFitResult r;
    if (proc.pollAutoFitAndApply(r))
        fitStatus.setText("FIT " + String(roundToInt(r.decayMs)) + " ms" + (r.fundamentalHz > 0 ? "  /  " + String(roundToInt(r.suggestedCrossoverHz)) + " Hz" : String()), dontSendNotification);
    kickFit.setButtonText(proc.autoFitBusy() ? "LISTENING" : "KICK FIT");
    kickFit.setToggleState(proc.autoFitBusy(), dontSendNotification);
    if (proc.getCurrentProgram() != lastPreset) {
        lastPreset = proc.getCurrentProgram();
        presetBox.setSelectedId(lastPreset + 1, dontSendNotification);
        curve.reload(); gate.repaint();
    }
    modeList.repaint();
    if (expanded) gate.repaint();
}
