// MANNA UI styling (316 house style, on Caleb's painted art).
// The painted background carries every frame, label, knob cap and arrow; this look-and-feel only
// draws what is LIVE: combo text, popup menus, toggle LEDs, hover light and tooltips.
// Fonts are embedded (OFL): Cinzel SemiBold for words, Montserrat SemiBold for numbers.
#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "BinaryData.h"

namespace mannaui {

namespace colours {
    const juce::Colour ink      {0xff05070b};
    const juce::Colour navy     {0xff0a1424};
    const juce::Colour blue     {0xff2a8dff};
    const juce::Colour blueGlow {0xff3fa6ff};
    const juce::Colour ice      {0xffddf0ff};
    const juce::Colour cyan     {0xff6fe3ff};
    const juce::Colour gold     {0xffd9ae55};
    const juce::Colour goldHi   {0xfffbe6a8};
    const juce::Colour goldDeep {0xff8a6420};
    const juce::Colour amber    {0xfff2b04a};
    const juce::Colour text     {0xfff4ead2};
    const juce::Colour textDim  {0xffa9b4c6};
    const juce::Colour engraved {0xdc1a1206};
}

inline juce::Typeface::Ptr serifFace() {
    static juce::Typeface::Ptr t = juce::Typeface::createSystemTypefaceFor(BinaryData::CinzelSemiBold_ttf, (size_t)BinaryData::CinzelSemiBold_ttfSize);
    return t;
}
inline juce::Typeface::Ptr sansFace() {
    static juce::Typeface::Ptr t = juce::Typeface::createSystemTypefaceFor(BinaryData::MontserratSemiBold_ttf, (size_t)BinaryData::MontserratSemiBold_ttfSize);
    return t;
}
inline juce::Font serif(float h, float tracking = 0.04f) { return juce::Font(juce::FontOptions(serifFace()).withHeight(h)).withExtraKerningFactor(tracking); }
inline juce::Font sans(float h, float tracking = 0.0f) { return juce::Font(juce::FontOptions(sansFace()).withHeight(h)).withExtraKerningFactor(tracking); }

// Soft electric-blue LED bar like the painted ones (on = glowing cyan, off = dark glass).
inline void drawLedBar(juce::Graphics& g, juce::Point<float> c, float w, float h, bool on, float pulse = 1.0f) {
    using namespace juce;
    auto r = Rectangle<float>(w, h).withCentre(c);
    if (on) {
        for (int k = 3; k >= 1; --k) {
            g.setColour(colours::blueGlow.withAlpha(0.13f * pulse));
            g.fillRoundedRectangle(r.expanded(h * 0.55f * (float)k), h * (0.5f + 0.55f * (float)k));
        }
        g.setGradientFill(ColourGradient(Colour(0xffbff3ff), c.x, r.getY(), Colour(0xff2fb6ff), c.x, r.getBottom(), false));
        g.fillRoundedRectangle(r, h * 0.5f);
        g.setColour(Colours::white.withAlpha(0.75f * pulse));
        g.fillRoundedRectangle(r.reduced(w * 0.18f, h * 0.32f), h * 0.2f);
    } else {
        g.setColour(Colour(0xff08111c)); g.fillRoundedRectangle(r, h * 0.5f);
        g.setColour(Colour(0xff1f3850)); g.drawRoundedRectangle(r, h * 0.5f, 0.8f);
    }
}

class MannaLookAndFeel : public juce::LookAndFeel_V4 {
public:
    MannaLookAndFeel() {
        using namespace juce;
        setColour(ComboBox::textColourId, colours::text);
        setColour(ComboBox::backgroundColourId, Colours::transparentBlack);
        setColour(ComboBox::outlineColourId, Colours::transparentBlack);
        setColour(PopupMenu::backgroundColourId, Colour(0xf2070c16));
        setColour(PopupMenu::textColourId, colours::text);
        setColour(PopupMenu::highlightedBackgroundColourId, colours::goldDeep.withAlpha(0.55f));
        setColour(PopupMenu::highlightedTextColourId, colours::goldHi);
        setColour(PopupMenu::headerTextColourId, colours::gold);
        setColour(Label::textColourId, colours::text);
        setColour(TooltipWindow::backgroundColourId, Colour(0xf2070c16));
        setColour(TooltipWindow::textColourId, colours::text);
        setColour(TooltipWindow::outlineColourId, colours::goldDeep);
    }

    // ---- combo boxes: box + arrow are painted in the art; we draw only text + hover light ----
    void drawComboBox(juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box) override {
        if (box.isMouseOver(true)) {
            g.setColour(juce::Colours::white.withAlpha(0.045f));
            g.fillRoundedRectangle(juce::Rectangle<float>((float)w, (float)h).reduced(4.0f, 3.0f), (float)h * 0.25f);
        }
    }
    juce::Font getComboBoxFont(juce::ComboBox& box) override {
        // shrink long names (e.g. "Covenant Listen" in the compact strip) to fit the painted box
        const float h = (float)box.getHeight();
        const float avail = (float)box.getWidth() - h * 1.63f;
        float fh = h * 0.56f;
        const float w = juce::GlyphArrangement::getStringWidth(serif(fh), box.getText());
        if (w > avail && w > 0.0f) fh = juce::jmax(h * 0.34f, fh * avail / w);
        return serif(fh);
    }
    void positionComboBoxText(juce::ComboBox& box, juce::Label& label) override {
        const int h = box.getHeight();
        const bool centred = box.getProperties()["centred"];
        label.setBounds(juce::roundToInt((float)h * 0.38f), 0, box.getWidth() - juce::roundToInt((float)h * 1.25f), h);
        label.setFont(getComboBoxFont(box));
        label.setJustificationType(centred ? juce::Justification::centred : juce::Justification::centredLeft);
        label.setMinimumHorizontalScale(0.7f);
    }

    // ---- popup menus: dark glass with a gold edge ----
    void drawPopupMenuBackground(juce::Graphics& g, int w, int h) override {
        g.fillAll(findColour(juce::PopupMenu::backgroundColourId));
        g.setColour(colours::goldDeep); g.drawRect(0, 0, w, h, 1);
    }
    juce::Font getPopupMenuFont() override { return sans(15.0f); }

    // ---- buttons: the art draws the face; we draw hover light only (children draw LEDs/icons) ----
    void drawButtonBackground(juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down) override {
        if (!over && !down) return;
        g.setColour(juce::Colours::white.withAlpha(down ? 0.08f : 0.045f));
        g.fillRoundedRectangle(b.getLocalBounds().toFloat().reduced(3.0f), (float)b.getHeight() * 0.18f);
    }
    void drawButtonText(juce::Graphics&, juce::TextButton&, bool, bool) override {}

    void drawTooltip(juce::Graphics& g, const juce::String& t, int w, int h) override {
        g.fillAll(findColour(juce::TooltipWindow::backgroundColourId));
        g.setColour(colours::goldDeep); g.drawRect(0, 0, w, h, 1);
        g.setColour(colours::text); g.setFont(sans(13.0f));
        g.drawFittedText(t, juce::Rectangle<int>(w, h).reduced(8, 4), juce::Justification::centredLeft, 4);
    }
    juce::Rectangle<int> getTooltipBounds(const juce::String& t, juce::Point<int> pos, juce::Rectangle<int> parent) override {
        juce::GlyphArrangement ga; ga.addFittedText(sans(13.0f), t, 0, 0, 300.0f, 200.0f, juce::Justification::topLeft, 4);
        auto bb = ga.getBoundingBox(0, -1, true);
        const int w = juce::jmin(320, (int)bb.getWidth() + 20), h = (int)bb.getHeight() + 12;
        return juce::Rectangle<int>(pos.x > parent.getCentreX() ? pos.x - (w + 12) : pos.x + 18,
                                    pos.y > parent.getCentreY() ? pos.y - (h + 6) : pos.y + 12, w, h).constrainedWithin(parent);
    }
};

} // namespace mannaui
