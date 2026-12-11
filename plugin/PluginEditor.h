// MANNA editor. UI RENDERING LIVES HERE (+ MannaLookAndFeel.h).
// All drawing happens at a fixed base size inside `content`; the editor scales it with an
// AffineTransform, so any window size is pixel-sharp. Two views:
//   compact  (880 x 250): logo, title, Depth knob, mode list, preset/division/Kick Fit bar
//   expanded (880 x 640): + curve editor with live sidechain/output waveform, band + timing
//                          knobs, toggles, and the gate step grid
// Size and view are saved in the plugin state.
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "MannaLookAndFeel.h"

namespace mannaui {

constexpr int kBaseW = 880, kCompactH = 250, kExpandedH = 640;

// Falling-manna logo (logo A, default): halo, light beam, drifting drops; glows with the duck.
class LogoView : public juce::Component {
public:
    void setLevel(float duck, float t) { duckAmount = duck; time = t; repaint(); }
    void paint(juce::Graphics&) override;
private:
    float duckAmount = 0.0f, time = 0.0f;
};

class ModeList : public juce::Component {
public:
    explicit ModeList(juce::RangedAudioParameter& p) : param(p) {}
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent& e) override { hover = rowAt(e.y); repaint(); }
    void mouseExit(const juce::MouseEvent&) override { hover = -1; repaint(); }
private:
    int rowAt(int y) const { return juce::jlimit(0, 4, y * 5 / juce::jmax(1, getHeight())); }
    juce::RangedAudioParameter& param;
    int hover = -1;
};

class CurveEditor : public juce::Component {
public:
    explicit CurveEditor(MannaProcessor& p) : proc(p) { reload(); }
    void reload() { pts = proc.getCurvePoints(); repaint(); }
    void pushFrame(float sc, float out, float gain);
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
private:
    juce::Rectangle<float> plot() const { return getLocalBounds().toFloat().reduced(14.0f, 12.0f); }
    juce::Point<float> toScreen(manna::CurvePoint c) const;
    manna::CurvePoint fromScreen(juce::Point<float> p) const;
    int hit(juce::Point<float> p) const;
    void commit() { proc.setCurvePoints(pts); }
    MannaProcessor& proc;
    std::vector<manna::CurvePoint> pts;
    int dragIndex = -1;
    static constexpr int kHist = 400;
    float histSc[kHist] = {}, histOut[kHist] = {}, histGain[kHist] = {};
    int histPos = 0;
};

class GateGrid : public juce::Component {
public:
    explicit GateGrid(MannaProcessor& p) : proc(p) {}
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
private:
    int stepAt(float x) const { return juce::jlimit(0, 15, (int)(x * 16.0f / (float)juce::jmax(1, getWidth()))); }
    MannaProcessor& proc;
    bool paintValue = true;
    int lastStep = -1;
};

} // namespace mannaui

class MannaEditor : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit MannaEditor(MannaProcessor&);
    ~MannaEditor() override;
    void paint(juce::Graphics&) override {}
    void resized() override;
    void setExpanded(bool expanded);
    bool isExpanded() const { return expanded; }

    // headless check hooks
    juce::Component& getContent() { return content; }
private:
    void timerCallback() override;
    void layoutContent();
    void applyConstrainer();

    struct Content : public juce::Component {
        bool expanded = false;
        void paint(juce::Graphics&) override;
    };

    MannaProcessor& proc;
    mannaui::MannaLookAndFeel lnf;
    Content content;
    bool expanded = false;
    bool ignoreResize = false;

    mannaui::LogoView logo;
    mannaui::ModeList modeList;
    mannaui::CurveEditor curve;
    mannaui::GateGrid gate;
    juce::Slider depth, low, high, xover, length, offset, thresh, gateAtk, gateRel;
    juce::ToggleButton soloLow{"SOLO LOW"}, preDuck{"PRE-DUCK"}, autoGain{"AUTO GAIN"}, kickFocus{"KICK FOCUS"};
    juce::ComboBox presetBox, divisionBox, gateDivBox;
    juce::TextButton kickFit{"KICK FIT"}, viewToggle;
    juce::Label scStatus, fitStatus;
    std::vector<std::unique_ptr<juce::Label>> knobLabels;

    using SA = juce::AudioProcessorValueTreeState::SliderAttachment;
    using BA = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using CA = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    std::vector<std::unique_ptr<SA>> sAtt;
    std::vector<std::unique_ptr<BA>> bAtt;
    std::vector<std::unique_ptr<CA>> cAtt;

    float animTime = 0.0f, duckDisplay = 0.0f;
    int agg = 0; float aSc = 0, aOut = 0, aGain = 1; // waveform aggregation (per editor)
    int lastPreset = -1;
    juce::ComponentBoundsConstrainer constrainer;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MannaEditor)
};
