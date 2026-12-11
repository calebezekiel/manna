// MANNA UI styling - 316 house style as seen in the MANNA banners:
// near-black night sky, electric-blue light, thin wide-tracked pale titles,
// gold divider/accents, dark brushed-metal knobs with gold + blue rings, gold LEDs.
// Everything is vector-drawn, so it stays sharp at any UI scale / Retina.
#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace mannaui {

namespace colours {
    const juce::Colour bgTop    {0xff070b14};
    const juce::Colour bgBottom {0xff02040a};
    const juce::Colour panel    {0xff0b111d};
    const juce::Colour panelEdge{0xff1c2536};
    const juce::Colour blue     {0xff5aa8ff};
    const juce::Colour blueHot  {0xffcfe6ff};
    const juce::Colour gold     {0xffd8b072};
    const juce::Colour goldDim  {0xff7a6038};
    const juce::Colour text     {0xffc9d6ee};
    const juce::Colour textDim  {0xff7f8aa3};
}

inline juce::Font titleFont(float h, float tracking = 0.0f) {
    return juce::Font(juce::FontOptions(h).withStyle("Light")).withExtraKerningFactor(tracking);
}
inline juce::Font labelFont(float h, float tracking = 0.12f) {
    return juce::Font(juce::FontOptions(h)).withExtraKerningFactor(tracking);
}

class MannaLookAndFeel : public juce::LookAndFeel_V4 {
public:
    MannaLookAndFeel() {
        setColour(juce::ComboBox::backgroundColourId, colours::panel);
        setColour(juce::ComboBox::outlineColourId, colours::panelEdge);
        setColour(juce::ComboBox::textColourId, colours::text);
        setColour(juce::ComboBox::arrowColourId, colours::gold);
        setColour(juce::PopupMenu::backgroundColourId, juce::Colour(0xff0a0f19));
        setColour(juce::PopupMenu::textColourId, colours::text);
        setColour(juce::PopupMenu::highlightedBackgroundColourId, colours::goldDim.withAlpha(0.5f));
        setColour(juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
        setColour(juce::TextButton::buttonColourId, colours::panel);
        setColour(juce::TextButton::textColourOffId, colours::text);
        setColour(juce::TextButton::textColourOnId, colours::gold);
        setColour(juce::Slider::textBoxTextColourId, colours::text);
        setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour(juce::Label::textColourId, colours::text);
        setColour(juce::TooltipWindow::backgroundColourId, juce::Colour(0xff0a0f19));
        setColour(juce::TooltipWindow::textColourId, colours::text);
    }

    void drawRotarySlider(juce::Graphics& g, int x, int y, int w, int h, float pos,
                          float startA, float endA, juce::Slider& s) override {
        using namespace juce;
        const auto full = Rectangle<float>((float)x, (float)y, (float)w, (float)h);
        const auto bounds = full.reduced(jmin(full.getWidth(), full.getHeight()) * 0.09f); // room for the glow
        const float r = jmin(bounds.getWidth(), bounds.getHeight()) * 0.5f;
        const auto c = bounds.getCentre();
        const bool big = r > 50.0f;
        const float ringW = big ? r * 0.07f : jmax(2.0f, r * 0.11f);
        const float angle = startA + pos * (endA - startA);

        // outer glow + track
        Path track; track.addCentredArc(c.x, c.y, r - ringW, r - ringW, 0.0f, startA, endA, true);
        g.setColour(Colour(0xff1a2130)); g.strokePath(track, PathStrokeType(ringW, PathStrokeType::curved, PathStrokeType::rounded));

        // value arc: gold -> blue gradient
        Path arc; arc.addCentredArc(c.x, c.y, r - ringW, r - ringW, 0.0f, startA, angle, true);
        ColourGradient grad(colours::gold, c.x - r, c.y, colours::blue, c.x + r, c.y, false);
        g.setGradientFill(grad);
        for (int i = 3; i >= 1; --i) { // soft glow
            g.setOpacity(0.08f * (float)i);
            g.strokePath(arc, PathStrokeType(ringW * (1.0f + (float)i * 1.2f), PathStrokeType::curved, PathStrokeType::rounded));
        }
        g.setOpacity(1.0f);
        g.strokePath(arc, PathStrokeType(ringW, PathStrokeType::curved, PathStrokeType::rounded));

        // knob body: brushed dark metal
        const float br = r - ringW * 2.6f;
        ColourGradient body(Colour(0xff2a303b), c.x - br, c.y - br, Colour(0xff07090d), c.x + br, c.y + br, false);
        g.setGradientFill(body); g.fillEllipse(c.x - br, c.y - br, br * 2, br * 2);
        g.setColour(Colour(0xff3b4352)); g.drawEllipse(c.x - br, c.y - br, br * 2, br * 2, 1.0f);
        const float ir = br * 0.82f;
        g.setColour(Colour(0xff0a0d13)); g.fillEllipse(c.x - ir, c.y - ir, ir * 2, ir * 2);
        g.setColour(colours::gold.withAlpha(0.35f)); g.drawEllipse(c.x - ir, c.y - ir, ir * 2, ir * 2, 0.8f);
        if (big) { // tick marks like the banner knob
            g.setColour(Colour(0xff495366));
            for (int i = 0; i < 8; ++i) {
                const float a = (float)i * MathConstants<float>::twoPi / 8.0f;
                const auto p = c.getPointOnCircumference(ir * 0.8f, a);
                g.fillEllipse(p.x - 1.2f, p.y - 1.2f, 2.4f, 2.4f);
            }
        }
        // pointer
        const auto p1 = c.getPointOnCircumference(ir * 0.55f, angle), p2 = c.getPointOnCircumference(ir * 0.95f, angle);
        g.setColour(colours::blueHot); g.drawLine({p1, p2}, big ? 3.0f : 2.0f);
        ignoreUnused(s);
    }

    void drawToggleButton(juce::Graphics& g, juce::ToggleButton& b, bool over, bool) override {
        using namespace juce;
        auto r = b.getLocalBounds().toFloat();
        const float d = jmin(12.0f, r.getHeight() * 0.6f);
        auto led = Rectangle<float>(r.getX() + d * 0.8f, r.getCentreY() - d / 2, d, d);
        drawLed(g, led, b.getToggleState(), over);
        g.setColour(b.getToggleState() ? colours::text : colours::textDim);
        g.setFont(labelFont(r.getHeight() * 0.5f));
        g.drawText(b.getButtonText(), r.withTrimmedLeft(d * 1.8f + 10), Justification::centredLeft);
    }

    static void drawLed(juce::Graphics& g, juce::Rectangle<float> led, bool on, bool over) {
        using namespace juce;
        if (on) {
            g.setColour(colours::gold.withAlpha(0.25f)); g.fillEllipse(led.expanded(led.getWidth() * 0.6f));
            ColourGradient cg(Colour(0xfffff1cf), led.getCentreX(), led.getCentreY(), colours::gold, led.getRight(), led.getBottom(), true);
            g.setGradientFill(cg); g.fillEllipse(led);
        } else {
            g.setColour(Colour(0xff0d1118)); g.fillEllipse(led);
            g.setColour(over ? colours::gold : Colour(0xff8f8a80)); g.drawEllipse(led.reduced(0.5f), 1.6f);
        }
    }

    void drawButtonBackground(juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down) override {
        using namespace juce;
        auto r = b.getLocalBounds().toFloat().reduced(0.5f);
        g.setColour(down ? Colour(0xff151c2a) : colours::panel); g.fillRoundedRectangle(r, r.getHeight() * 0.5f);
        g.setColour((over || b.getToggleState()) ? colours::gold : colours::goldDim); g.drawRoundedRectangle(r, r.getHeight() * 0.5f, 1.0f);
    }
    juce::Font getTextButtonFont(juce::TextButton&, int h) override { return labelFont((float)h * 0.42f); }
    juce::Font getComboBoxFont(juce::ComboBox& c) override { return labelFont((float)c.getHeight() * 0.48f, 0.06f); }
    juce::Font getPopupMenuFont() override { return labelFont(15.0f, 0.04f); }
    void drawComboBox(juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box) override {
        using namespace juce;
        auto r = Rectangle<float>(0, 0, (float)w, (float)h).reduced(0.5f);
        g.setColour(colours::panel); g.fillRoundedRectangle(r, 4.0f);
        g.setColour(box.isMouseOver(true) ? colours::gold : colours::panelEdge); g.drawRoundedRectangle(r, 4.0f, 1.0f);
        Path arrow; const float ax = (float)w - 14.0f, ay = (float)h * 0.5f;
        arrow.addTriangle(ax - 4, ay - 2, ax + 4, ay - 2, ax, ay + 3);
        g.setColour(colours::gold); g.fillPath(arrow);
    }
    void positionComboBoxText(juce::ComboBox& box, juce::Label& label) override {
        label.setBounds(6, 0, box.getWidth() - 24, box.getHeight());
        label.setFont(getComboBoxFont(box));
    }
};

} // namespace mannaui
