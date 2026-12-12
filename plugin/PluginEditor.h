// MANNA editor on Caleb's painted art (0.10). UI RENDERING LIVES HERE (+ MannaLookAndFeel.h).
// The art (plugin/art/*.jpg, cleaned of painted values by tools/clean_art.py) is the background;
// every value is drawn live on top at the exact geometry in ArtLayout.h (generated, same numbers).
// Everything sits in `content` at base size 1280 x 640 (expanded) or 1280 x 227 (compact) and is
// scaled by an AffineTransform, so vectors are sharp at any size. The background is resampled once
// per physical size (cached), so repaints stay cheap. Size and view are saved in the plugin state.
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "MannaLookAndFeel.h"
#include "ArtLayout.h"

namespace mannaui {

constexpr int kBaseW = 1280, kCompactH = 227, kExpandedH = 640;
constexpr double kMinScale = 0.65, kMaxScale = 1.5;

// Rotary knob drawn over a painted cap: live blue arc + tip, engraved pointer, optional value on the cap.
class ArtKnob : public juce::Slider {
public:
    ArtKnob() { setSliderStyle(RotaryVerticalDrag); setTextBoxStyle(NoTextBox, true, 0, 0);
                setRotaryParameters(-2.35619f, 2.35619f, true); setMouseDragSensitivity(220); }
    void setGeometry(const mannaart::Knob& k) { geo = k; }
    enum class ValueOnCap { Never, Hover, Always };
    bool bipolar = false;
    ValueOnCap valueOnCap = ValueOnCap::Never;
    float breath = 0.0f; // 0..1 extra glow (breathing with the duck)
    void paint(juce::Graphics&) override;
    bool hitTest(int x, int y) override;
    void mouseEnter(const juce::MouseEvent& e) override { Slider::mouseEnter(e); repaint(); }
    void mouseExit(const juce::MouseEvent& e) override { Slider::mouseExit(e); repaint(); }
    const mannaart::Knob& geometry() const { return geo; }
private:
    mannaart::Knob geo {};
};

// Value text inside a painted pill (follows a slider).
class ValueText : public juce::Component {
public:
    explicit ValueText(juce::Slider& s) : slider(s) { setInterceptsMouseClicks(false, false); }
    void paint(juce::Graphics&) override;
    float fontScale = 0.62f;
private:
    juce::Slider& slider;
};

// Toggle on a painted button face: draws only its LED (+ hover light).
class LedToggle : public juce::ToggleButton {
public:
    juce::Point<float> led; // in parent coordinates
    void paintButton(juce::Graphics&, bool over, bool down) override;
};

// Small live-drawn pill switch (for controls the painted art has no button for).
class PillToggle : public juce::ToggleButton {
public:
    void paintButton(juce::Graphics&, bool over, bool down) override;
};

// Momentary live-drawn pill (opens a menu, e.g. SHAPES).
class PillButton : public juce::Button {
public:
    PillButton() : juce::Button({}) {}
    bool chevron = true;
    void paintButton(juce::Graphics&, bool over, bool down) override;
};

// Drag-to-set value pill (e.g. SWING 54%). Vertical drag, double-click resets.
class DragPill : public juce::Slider {
public:
    DragPill() : juce::Slider(juce::Slider::RotaryVerticalDrag, juce::Slider::NoTextBox) {}
    juce::String label;
    void paint(juce::Graphics&) override;
};

// Momentary button over painted art (SAVE, LOAD, PRESETS, AUTO-FIT, view switch).
class ArtButton : public juce::Button {
public:
    enum class Kind { Plain, AutoFitLed, AutoFitGold, ViewExpand, ViewCollapse };
    ArtButton() : juce::Button({}) {}
    Kind kind = Kind::Plain;
    juce::Point<float> led;
    bool busy = false; float time = 0.0f;
    void paintButton(juce::Graphics&, bool over, bool down) override;
};

// Input / sidechain / output scope with the editable envelope curve behind it.
class Scope : public juce::Component {
public:
    explicit Scope(MannaProcessor& p) : proc(p) { reload(); }
    void reload() { pts = proc.getCurvePoints(); repaint(); }
    void pushFrame(float in, float sc, float out);
    juce::String status;
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override { dragIndex = -1; }
    void mouseDoubleClick(const juce::MouseEvent&) override;
    void mouseEnter(const juce::MouseEvent&) override { hover = true; repaint(); }
    void mouseExit(const juce::MouseEvent&) override { hover = false; repaint(); }
private:
    juce::Rectangle<float> plot() const { return getLocalBounds().toFloat().reduced(10.0f, 8.0f); }
    juce::Point<float> toScreen(manna::CurvePoint c) const;
    manna::CurvePoint fromScreen(juce::Point<float> p) const;
    int hit(juce::Point<float> p) const;
    MannaProcessor& proc;
    std::vector<manna::CurvePoint> pts;
    int dragIndex = -1;
    bool hover = false;
    static constexpr int kHist = 320;
    float hIn[kHist] = {}, hSc[kHist] = {}, hOut[kHist] = {};
    int histPos = 0;
};

class GateSteps : public juce::Component, public juce::SettableTooltipClient {
public:
    explicit GateSteps(MannaProcessor& p) : proc(p) {}
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void showMenu();
private:
    juce::Rectangle<float> cell16(int i) const;
    juce::Rectangle<float> cell(int i) const;
    int cellCount() const;
    int stepAt(float x) const;
    MannaProcessor& proc;
    bool paintValue = true, levelDrag = false;
    int lastStep = -1;
};

class Meter : public juce::Component {
public:
    Meter() { setInterceptsMouseClicks(false, false); }
    void push(float peak);
    void paint(juce::Graphics&) override;
private:
    float level = 0.0f, hold = 0.0f; int holdFrames = 0;
};

} // namespace mannaui

class MannaEditor : public juce::AudioProcessorEditor, private juce::Timer, private juce::ComboBox::Listener {
public:
    explicit MannaEditor(MannaProcessor&);
    ~MannaEditor() override;
    void paint(juce::Graphics&) override {}
    void resized() override;
    void setExpanded(bool expanded);
    bool isExpanded() const { return expanded; }
    juce::Component& getContent() { return content; } // headless check hook
    void pumpVisualsForTest() { timerCallback(); }      // headless check hook
private:
    void timerCallback() override;
    void comboBoxChanged(juce::ComboBox* cb) override { cb->resized(); } // refit text to the painted box
    void layoutContent();
    void applyConstrainer();
    void showPresetMenu();
    void savePreset();
    void loadPreset();
    void syncPresetDisplay();

    struct Content : public juce::Component {
        bool expanded = false;
        std::function<void()> onTitleDoubleClick;
        void paint(juce::Graphics&) override;
        void mouseDoubleClick(const juce::MouseEvent& e) override;
        juce::Image cache; int cacheW = 0; bool cacheExpanded = false;
    };

    MannaProcessor& proc;
    mannaui::MannaLookAndFeel lnf;
    Content content;
    bool expanded = false;

    // expanded view
    mannaui::Scope scope;
    mannaui::GateSteps gate;
    mannaui::ArtKnob depth, low, high, xover, length, offset, thresh, gateAtk, gateRel, output;
    std::vector<std::unique_ptr<mannaui::ValueText>> pills;
    mannaui::LedToggle soloLow, preDuck, kickFocus, autoGain;
    mannaui::PillToggle spectral;
    mannaui::PillButton shapesBtn;
    mannaui::DragPill swing, humanize;
    mannaui::PillButton patternsBtn, cutsBtn, undoBtn, redoBtn;
    std::vector<juce::MemoryBlock> undoStack, redoStack;
    juce::MemoryBlock lastSnap;
    int snapFrames = 0;
    void trackUndo();
    void undo();
    void redo();
    void afterStateRestore();
    bool keyPressed(const juce::KeyPress&) override;
    void showCutsMenu();
    void refreshCutsText();
    int grooveShownFrames = 0;
    void showShapeMenu();
    mannaui::ArtButton autoFit, presetsBtn, saveBtn, loadBtn, viewBtnExp;
    juce::ComboBox presetBox, gateDivBox, modeBox, divisionBox;
    mannaui::Meter meterIn, meterOut;
    mannaui::ValueText outValue {output};
    // compact view
    mannaui::ArtKnob cDepth, cLow, cHigh;
    juce::ComboBox cModeBox, cDivisionBox;
    mannaui::ArtButton cAutoFit, viewBtnCmp;

    juce::TooltipWindow tooltips {this, 600};
    std::unique_ptr<juce::FileChooser> chooser;

    using SA = juce::AudioProcessorValueTreeState::SliderAttachment;
    using BA = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using CA = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    std::vector<std::unique_ptr<SA>> sAtt;
    std::vector<std::unique_ptr<BA>> bAtt;
    std::vector<std::unique_ptr<CA>> cAtt;

    float animTime = 0.0f, duckDisplay = 0.0f;
    int agg = 0; float aIn = 0, aSc = 0, aOut = 0; // scope aggregation (per editor)
    int lastPreset = -1;
    juce::String fitText;
    juce::ComponentBoundsConstrainer constrainer;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MannaEditor)
};
