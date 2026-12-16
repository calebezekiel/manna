#include "PluginEditor.h"
#include "Presets.h"
#include "CandidateHeaven.h"
#include <iostream>
#include <chrono>
#include <map>

int omegaTagStyle = 0;
int omegaNumStyle = 2;   // 3:16 on the knob: 0 gold on onyx, 1 black with a gold edge on onyx, 2 black on a gold face, 3 black on a brushed champagne face   // tagline mockups for review; 0 = the shipping tagline
#include "BinaryData.h"

using namespace juce;
using namespace house316;

namespace
{
// Caleb's artwork, decoded once and shared by every open editor.
const Image& artImage (bool expanded)
{
    static Image e = ImageCache::getFromMemory (BinaryData::omegaclean_jpg, BinaryData::omegaclean_jpgSize);
    static Image c = ImageCache::getFromMemory (BinaryData::omegacompact_jpg, BinaryData::omegacompact_jpgSize);
    return expanded ? e : c;
}

Rectangle<float> rc (float x, float y, float w, float h) { return { x, y, w, h }; }

struct KnobSpec
{
    const char* id;
    const char* label;      // drawn above the knob ("" = none)
    float cx, cy, ringR;    // ringR = radius of the painted socket's outer arc
    Rectangle<float> well;  // painted value well under the knob (empty = draw a pill)
    const char* tip;
};

// Expanded suite, in pixels of the 1408 x 704 clean art (any higher-resolution export of the same art drops in).
const KnobSpec expandedKnobs[] = {
    { "eqLow",       "LOW",       95,  300, 30, rc (68, 337, 55, 16),    "Low shelf at 100 Hz." },
    { "eqMid",       "MID",       195, 300, 30, rc (168, 337, 55, 16),   "Mid bell at 1 kHz." },
    { "eqHigh",      "HIGH",      293, 300, 30, rc (266, 337, 55, 16),   "High bell at 4.5 kHz: presence." },
    { "eqAir",       "AIR",       390, 300, 30, rc (363, 337, 55, 16),   "Air shelf at 14 kHz." },
    { "compThresh",  "THRESHOLD", 72,  450, 24, rc (43, 495, 56, 17),    "Compressor threshold." },
    { "compRatio",   "RATIO",     142, 450, 24, rc (117, 495, 52, 17),   "Compressor ratio." },
    { "compAmount",  "AMOUNT",    237, 452, 42, rc (200, 495, 76, 17),   "Compression amount: how much of the compressor you hear (0 % = off)." },
    { "compAttack",  "ATTACK",    332, 450, 24, rc (307, 495, 52, 17),   "Compressor attack." },
    { "compRelease", "RELEASE",   402, 450, 24, rc (377, 495, 50, 17),   "Compressor release." },
    { "trAttack",    "ATTACK",    86,  615, 26, rc (62, 653, 48, 17),    "Transient attack: more or less punch on every hit." },
    { "trSustain",   "SUSTAIN",   171, 615, 26, rc (147, 653, 48, 17),   "Transient sustain: more or less body and room after each hit." },
    { "width",       "WIDTH",     1170, 360, 38, rc (1145, 412, 53, 17), "Stereo width of everything above 150 Hz (the bass stays centred)." },
    { "pan",         "PAN",       1268, 364, 25, rc (1244, 407, 46, 17), "Balance." },
    { "swap",        "SWAP",      1340, 364, 25, rc (1318, 407, 45, 17), "Swap left and right." },
    { "satDrive",    "DRIVE",     1037, 492, 27, rc (1012, 521, 47, 15), "Saturation amount. Pick the colour in the meter." },
    { "input",       "THRESHOLD", 1016, 615, 26, rc (991, 653, 50, 17),  "Limiter threshold (manual). With Auto Gain on, OMEGA sets it for you." },
    { "ceiling",     "CEILING",   1097, 615, 26, rc (1072, 653, 50, 17), "Highest true peak OMEGA lets out (dBTP)." },
};

// compact strip: Caleb's clean 2349 x 416 art drawn at 1280 x 227; everything on it is drawn by the plugin
const KnobSpec compactKnobs[] = {
    { "input",      "INPUT",       150,  124, 34, {}, "Input gain (manual). With Auto Gain on, OMEGA sets it for you." },
    { "tone",       "TONE",        290,  124, 34, {}, "Tone: turn left for warmer, right for brighter." },
    { "clarity",    "CLARITY",     430,  124, 34, {}, "Clarity: lifts the vocal and presence range." },
    { "compAmount", "COMPRESSION", 850,  124, 34, {}, "Compression amount." },
    { "width",      "WIDTH",       990,  124, 34, {}, "Stereo width (the bass stays centred)." },
    { "glory",      "GLORY",       1130, 124, 34, {}, "GLORY: turn it up and the whole master gets bigger at once. The limiter and auto gain keep it clean." },
};

static Font sealFont (float h) { return house316::blackletter (h, BinaryData::UnifrakturMaguntiaBook_ttf, (size_t) BinaryData::UnifrakturMaguntiaBook_ttfSize); }

// Frequency <-> x on the displays (20 Hz .. 20 kHz, log).
float logX (double hz, Rectangle<float> r) { return r.getX() + r.getWidth() * (float) (std::log10 (hz / 20.0) / 3.0); }
} // namespace
void omegaDrawSealForTest (Graphics& g, Point<float> c, float r, int variant) { house316::draw316Signet (g, c, r, sealFont (r), variant); }

//==============================================================================
// Caleb's 3:16 crest (Assets/316-crest.jpg, gold on black): the black becomes transparent, the gold keeps its colour.
// animation state for the blessed center (set by the interface each frame): time, glow 0..1+, breath 0..1
float omegaBless[5] = { 0.0f, 0.5f, 0.5f, 0.0f, 0.0f };   // + punch (hits), flash (the rapture)

static Image loadGold (const void* data, int size)
{
    auto src = ImageCache::getFromMemory (data, size).convertedToFormat (Image::ARGB);
    Image::BitmapData d (src, Image::BitmapData::readWrite);
    for (int y = 0; y < d.height; ++y)
        for (int x = 0; x < d.width; ++x)
        {
            const auto c = d.getPixelColour (x, y);
            const float m = jmax (c.getFloatRed(), c.getFloatGreen(), c.getFloatBlue());
            const float a = jlimit (0.0f, 1.0f, (m - 0.07f) / 0.22f);
            const float k = m > 0.0f ? jmin (1.0f / jmax (a, 0.01f), 1.0f / m) : 1.0f;   // un-mix the black so the edges stay gold
            d.setPixelColour (x, y, Colour::fromFloatRGBA (jmin (1.0f, c.getFloatRed() * k), jmin (1.0f, c.getFloatGreen() * k), jmin (1.0f, c.getFloatBlue() * k), a * c.getFloatAlpha()));
        }
    return src;
}

struct OmegaEditor::ArtLook : public house316::Look
{
    Image cap = ImageCache::getFromMemory (BinaryData::knobcap_png, BinaryData::knobcap_pngSize);
    Image crest = loadGold (BinaryData::_316numerals_png, BinaryData::_316numerals_pngSize);
    // the crest inlaid on the center knob, rendered once per size (sharp at every size, a plain blit per frame)
    Image crestInlay; int crestPx = 0;

    Image stoneImg, numImg, numGlowImg; int cachePx = 0;
    // optical centre of the numerals: halfway between their bounding box centre and their weight (the 3's tail pulls left)
    Point<float> optical = [this]
    {
        Image::BitmapData d (crest, Image::BitmapData::readOnly);
        double sx = 0, sy = 0, sw = 0; int x0 = d.width, x1 = 0, y0 = d.height, y1 = 0;
        for (int y = 0; y < d.height; ++y)
            for (int x = 0; x < d.width; ++x)
                if (const float a = d.getPixelColour (x, y).getFloatAlpha(); a > 0.3f)
                { sx += a * x; sy += a * y; sw += a; x0 = jmin (x0, x); x1 = jmax (x1, x); y0 = jmin (y0, y); y1 = jmax (y1, y); }
        if (sw <= 0) return Point<float> (crest.getWidth() * 0.5f, crest.getHeight() * 0.5f);
        return Point<float> (0.5f * (float) ((x0 + x1) * 0.5 + sx / sw), 0.5f * (float) ((y0 + y1) * 0.5 + sy / sw));
    }();

    // the stone (onyx in a gold bezel) and the numerals (cut in and filled with gold), rendered once per size
    void buildCenter (int px)
    {
        cachePx = px;
        const float R = px * 0.5f;
        const Point<float> c (R, R);
        const float rd = R * 0.94f;
        stoneImg = Image (Image::ARGB, px, px, true);
        {
            Graphics g (stoneImg);
            if (omegaNumStyle == 2)
            {   // a polished gold face
                ColourGradient face (Colour (0xfff7dc9a), c.x - rd * 0.35f, c.y - rd * 0.45f, Colour (0xff8a5e22), c.x + rd * 0.6f, c.y + rd * 0.9f, true);
                face.addColour (0.45, Colour (0xffd9ab5a));
                g.setGradientFill (face);
            }
            else if (omegaNumStyle == 3)
            {   // a brushed champagne face
                ColourGradient face (Colour (0xffece2cc), c.x - rd * 0.35f, c.y - rd * 0.45f, Colour (0xff7d7262), c.x + rd * 0.6f, c.y + rd * 0.9f, true);
                face.addColour (0.5, Colour (0xffc2b49a));
                g.setGradientFill (face);
            }
            else
            {
                ColourGradient onyx (Colour (0xff22242a), c.x - rd * 0.4f, c.y - rd * 0.5f, Colour (0xff030304), c.x + rd * 0.5f, c.y + rd * 0.8f, true);
                g.setGradientFill (onyx);
            }
            g.fillEllipse (Rectangle<float> (2 * rd, 2 * rd).withCentre (c));
            if (omegaNumStyle == 3)
            {   // fine circular brushing
                Random rr (316);
                for (int i = 0; i < 160; ++i)
                {
                    const float rad = rd * rr.nextFloat();
                    g.setColour ((rr.nextBool() ? Colours::white : Colours::black).withAlpha (0.05f));
                    g.drawEllipse (Rectangle<float> (2 * rad, 2 * rad).withCentre (c), jmax (0.5f, R * 0.004f));
                }
            }
            ColourGradient sh (Colours::white.withAlpha (0.10f), c.x, c.y - rd, Colours::white.withAlpha (0.0f), c.x, c.y, false);
            g.setGradientFill (sh);
            g.fillEllipse (Rectangle<float> (rd * 1.7f, rd * 1.1f).withCentre ({ c.x, c.y - rd * 0.42f }));
            ColourGradient bez (Colour (0xfffff0c8), c.x, c.y - R, Colour (0xff5a380c), c.x, c.y + R, false);
            bez.addColour (0.35, Colour (0xffe2b764)); bez.addColour (0.7, Colour (0xff9b6a28));
            g.setGradientFill (bez);
            g.drawEllipse (Rectangle<float> (2 * rd, 2 * rd).withCentre (c), R * 0.05f);
            g.setColour (Colour (0xa0000000));
            g.drawEllipse (Rectangle<float> (2 * rd, 2 * rd).withCentre (c).reduced (R * 0.035f), R * 0.015f);
        }
        numImg = Image (Image::ARGB, px, px, true);
        {
            Graphics g (numImg);
            g.setImageResamplingQuality (Graphics::highResamplingQuality);
            const float s = rd * 1.30f / (float) crest.getWidth();   // smaller: room for the light around it (Caleb, 2026-12-12)
            const auto at = [&] (float dx, float dy) { return AffineTransform::scale (s).translated (c.x - optical.x * s + dx, c.y - optical.y * s + dy); };
            const float d = jmax (0.6f, R * 0.014f);
            g.setColour (Colours::black.withAlpha (0.9f));                      // where the cut drops away
            g.drawImageTransformed (crest, at (-d * 0.5f, -d), true);
            g.setColour (Colour (0xfffff2c8).withAlpha (0.6f));                 // the lit lower rim of the cut
            g.drawImageTransformed (crest, at (d * 0.4f, d * 0.9f), true);
            if (omegaNumStyle != 0)
            {   // black numerals (Caleb, 2026-12-12): on onyx a thin gold edge keeps them visible; on a light face they are engraved
                if (omegaNumStyle == 1)
                {
                    const float e = jmax (0.7f, R * 0.012f);
                    g.setColour (Colour (0xffe9c46e));
                    for (int i = 0; i < 12; ++i)
                    {
                        const float a = (float) i * MathConstants<float>::twoPi / 12.0f;
                        g.drawImageTransformed (crest, at (e * std::cos (a), e * std::sin (a)), true);
                    }
                }
                g.setOpacity (1.0f);
                g.drawImageTransformed (crest, at (0, 0), false);           // keeps the carved detail faintly
                g.setColour (Colour (0xff070708).withAlpha (0.88f));
                g.drawImageTransformed (crest, at (0, 0), true);
                ColourGradient sheen (Colours::white.withAlpha (0.10f), c.x, c.y - rd * 0.45f, Colours::white.withAlpha (0.0f), c.x, c.y + rd * 0.1f, false);
                g.setGradientFill (sheen);
                g.drawImageTransformed (crest, at (0, 0), true);
            }
            else
            {
                g.setOpacity (1.0f);
                g.drawImageTransformed (crest, at (0, 0), false);
                // blend the gold into the knob's light: warm and bright at the top, deeper toward the bottom
                ColourGradient tint (Colour (0xfffff1c4).withAlpha (0.30f), c.x, c.y - rd * 0.4f, Colour (0xff8a5a20).withAlpha (0.30f), c.x, c.y + rd * 0.4f, false);
                g.setGradientFill (tint);
                g.drawImageTransformed (crest, at (0, 0), true);
            }
        }
        // the numerals' own glow: their shape in warm light, blurred once here (drawn each frame with the music)
        {
            Image shape (Image::ARGB, px, px, true, SoftwareImageType());
            {
                Graphics g (shape);
                const float s = rd * 1.30f / (float) crest.getWidth();
                g.setColour (omegaNumStyle >= 2 ? Colour (0xfffff4d8) : Colour (0xffffe2a0));
                g.drawImageTransformed (crest, AffineTransform::scale (s).translated (c.x - optical.x * s, c.y - optical.y * s), true);
            }
            numGlowImg = Image (Image::ARGB, px, px, true, SoftwareImageType());
            ImageConvolutionKernel k (jlimit (3, 31, (int) (R * 0.10f) | 1));
            k.createGaussianBlur (R * 0.035f);
            k.applyToImage (numGlowImg, shape, shape.getBounds());
            Image twice = numGlowImg.createCopy();
            k.applyToImage (numGlowImg, twice, twice.getBounds());
            {   // stronger, slightly wider: the glow drawn twice, baked once
                Image wide = numGlowImg.createCopy();
                Graphics gw (numGlowImg);
                gw.drawImage (wide, Rectangle<float> ((float) px, (float) px).withSizeKeepingCentre (px * 1.04f, px * 1.04f));
            }
        }
    }

    // The center knob, drawn from cached images: the brushed cap (re-rendered only when the knob turns), the aura, halo
    // and rays (pre-rendered, drawn with a breathing opacity), the stone and the numerals. Per frame: a handful of blits.
    Image capImg, auraImg, haloImg, raysImg; float capAng = -100.0f; int bigPx = 0;
    void drawBigKnob (Graphics& g, Point<float> c, float capR, float ang, float phys, bool enabled)
    {
        const int px = roundToInt (2.0f * capR * phys);
        if (px != bigPx)
        {
            bigPx = px; capAng = -100.0f;
            const float sz = capR * 2.0f * 0.90f, rd = sz * 0.5f * 0.94f;
            buildCenter (roundToInt (sz * phys));
            auto sprite = [] (int w, auto&& fn) { Image im (Image::ARGB, jmax (1, w), jmax (1, w), true); Graphics gg (im); fn (gg, (float) w); return im; };
            auraImg = sprite (roundToInt (capR * 3.6f * phys), [] (Graphics& gg, float w)
            {
                ColourGradient a (Colour (0xfff6dc9a).withAlpha (0.0f), w * 0.5f, w * 0.5f, Colour (0xfff6dc9a).withAlpha (0.0f), w, w * 0.5f, true);
                a.addColour (0.5, Colour (0xfff6dc9a).withAlpha (1.0f));
                gg.setGradientFill (a); gg.fillEllipse (0, 0, w, w);
            });
            haloImg = sprite (roundToInt (2 * rd * phys), [] (Graphics& gg, float w)
            {
                ColourGradient h (Colour (0xfffff4d6), w * 0.5f, w * 0.5f, Colour (0xffd9a650).withAlpha (0.0f), w, w * 0.5f, true);
                h.addColour (0.35, Colour (0xfff0c878).withAlpha (0.5f));
                gg.setGradientFill (h); gg.fillEllipse (0, 0, w, w);
            });
            raysImg = sprite (roundToInt (2 * rd * phys), [] (Graphics& gg, float w)
            {
                const Point<float> cc (w * 0.5f, w * 0.5f);
                Path clip; clip.addEllipse (0, 0, w, w); gg.reduceClipRegion (clip);
                for (int i = 0; i < 12; ++i)
                {
                    const float a = (float) i * MathConstants<float>::twoPi / 12.0f, wd = 0.07f;
                    Path ray; ray.startNewSubPath (cc);
                    ray.lineTo (cc.getPointOnCircumference (w * 0.5f, a - wd)); ray.lineTo (cc.getPointOnCircumference (w * 0.5f, a + wd)); ray.closeSubPath();
                    ColourGradient rg (Colour (0xfffff0c0).withAlpha (i % 2 ? 0.6f : 1.0f), cc.x, cc.y, Colour (0xfffff0c0).withAlpha (0.0f), cc.x + w * 0.5f, cc.y, true);
                    gg.setGradientFill (rg); gg.fillPath (ray);
                }
            });
        }
        if (std::abs (ang - capAng) > 0.0005f)
        {
            capAng = ang;
            capImg = Image (Image::ARGB, px, px, true);
            Graphics gg (capImg);
            gg.setImageResamplingQuality (Graphics::highResamplingQuality);
            const float r = px * 0.5f;
            Path clip; clip.addEllipse (0, 0, (float) px, (float) px);
            gg.reduceClipRegion (clip);
            const float k = r / (cap.getWidth() * 0.5f - 1.0f);
            gg.drawImageTransformed (cap, AffineTransform::translation (-cap.getWidth() * 0.5f, -cap.getHeight() * 0.5f).rotated (ang).scaled (k).translated (r, r), false);
            ColourGradient sh (Colours::white.withAlpha (0.08f), r, 0, Colours::black.withAlpha (0.3f), r, (float) px, false);
            gg.setGradientFill (sh);
            gg.fillEllipse (0, 0, (float) px, (float) px);
            // the stone and its seat shadow sit on the cap in the same image: one blit per frame instead of three
            const float sp = (float) px * 0.90f;
            gg.setColour (Colours::black.withAlpha (0.55f));
            gg.fillEllipse (Rectangle<float> (sp, sp).withCentre ({ r, r + sp * 0.012f }));
            gg.drawImage (stoneImg, Rectangle<float> (sp, sp).withCentre ({ r, r }));
        }
        const float t = omegaBless[0], glow = jlimit (0.0f, 1.4f, omegaBless[1]), br = omegaBless[2];
        const float sz = capR * 2.0f * 0.90f, rd = sz * 0.5f * 0.94f;
        Graphics::ScopedSaveState ss (g);
        g.setImageResamplingQuality (Graphics::lowResamplingQuality);
        g.setOpacity (jlimit (0.0f, 1.0f, 0.10f + 0.14f * glow * (0.7f + 0.3f * br)));
        g.drawImage (auraImg, Rectangle<float> (capR * 2.06f, capR * 2.06f).withCentre (c));   // stays inside the knob's own bounds (a bigger one showed a square edge)
        g.setOpacity (1.0f);
        g.drawImage (capImg, Rectangle<float> (2 * capR, 2 * capR).withCentre (c));
        g.setOpacity (jlimit (0.0f, 1.0f, 0.45f + 0.35f * glow * (0.6f + 0.4f * br)));
        g.drawImage (haloImg, Rectangle<float> (2 * rd, 2 * rd).withCentre (c));
        g.setOpacity (jlimit (0.0f, 1.0f, 0.08f + 0.12f * glow));
        g.drawImageTransformed (raysImg, AffineTransform::translation (-raysImg.getWidth() * 0.5f, -raysImg.getHeight() * 0.5f)
                                             .rotated (t * 0.12f).scaled (2 * rd / (float) raysImg.getWidth()).translated (c.x, c.y));
        {   // the 3:16 glows with the music: breathing, a pulse on every hit, a blaze at the rapture
            const float punch = omegaBless[3], flash = omegaBless[4];
            g.setOpacity (jlimit (0.0f, 1.0f, 0.35f + 0.35f * glow * (0.6f + 0.4f * br) + 0.35f * punch + 0.6f * flash));
            g.drawImage (numGlowImg, Rectangle<float> (sz, sz).withCentre (c));
        }
        g.setOpacity (1.0f);
        g.drawImage (numImg, Rectangle<float> (sz, sz).withCentre (c));
        const float ph = std::fmod (t, 4.5f) / 1.4f;   // a band of light sweeps across the gold every few seconds
        if (ph < 1.0f)
        {
            const float x = c.x - rd + 2.0f * rd * ph;
            ColourGradient band (Colours::white.withAlpha (0.0f), x - rd * 0.25f, c.y - rd * 0.2f, Colours::white.withAlpha (0.0f), x + rd * 0.25f, c.y + rd * 0.2f, false);
            band.addColour (0.5, Colours::white.withAlpha (0.75f));
            g.setGradientFill (band);
            g.drawImage (numImg, Rectangle<float> (sz, sz).withCentre (c), RectanglePlacement::stretchToFit, true);
        }
        if (! enabled) { g.setColour (Colour (0x9a050912)); g.fillEllipse (Rectangle<float> (2 * capR, 2 * capR).withCentre (c)); }
    }

    void drawRotarySlider (Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, Slider& s) override
    {
        const auto b = Rectangle<float> ((float) x, (float) y, (float) w, (float) h);
        const auto c = b.getCentre();
        const float ang = a0 + pos * (a1 - a0);
        const bool bigCap = (bool) s.getProperties().getWithDefault ("bigCap", false);
        const bool socket = (bool) s.getProperties().getWithDefault ("socket", false);
        const float R = (float) s.getProperties().getWithDefault ("ringR", w * 0.4f);
        const float capR = bigCap ? R : (socket ? R * 0.74f : R * 0.72f);
        if (bigCap)
        {
            const float phys = jmax (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
            drawBigKnob (g, c, capR, ang, phys, s.isEnabled());
            return;
        }

        if (! bigCap)
        {
            if (! socket)
            {
                ColourGradient bg (Colour (0xff060a14), c.x, c.y, Colour (0x00060a14), c.x + R + 7.0f, c.y, true);
                bg.addColour ((R + 2.0f) / (R + 7.0f), Colour (0xff060a14));
                g.setGradientFill (bg);
                g.fillEllipse (Rectangle<float> (2 * (R + 7), 2 * (R + 7)).withCentre (c));
            }
            // the mockup's electric-blue ring: always lit, white-hot up to the value
            const float rr = socket ? R * 0.92f : R * 0.9f, wv = R * 0.13f;
            Path ring; ring.addCentredArc (c.x, c.y, rr, rr, 0, a0, a1, true);
            g.setColour (Colour (0x302f8dff));
            g.strokePath (ring, PathStrokeType (wv * 3.0f, PathStrokeType::curved, PathStrokeType::butt));
            ColourGradient rg (Colour (0xff5fd8ff), c.x, c.y - rr, Colour (0xff1660f0), c.x, c.y + rr, false);
            g.setGradientFill (rg);
            g.strokePath (ring, PathStrokeType (wv, PathStrokeType::curved, PathStrokeType::butt));
            if (pos > 0.001f)
            {
                Path val; val.addCentredArc (c.x, c.y, rr, rr, 0, a0, ang, true);
                g.setColour (Colour (0xd0d8f4ff));
                g.strokePath (val, PathStrokeType (wv * 0.38f, PathStrokeType::curved, PathStrokeType::rounded));
            }
            const auto tip = c.getPointOnCircumference (rr, ang);
            g.setColour (Colour (0x705fd8ff)); g.fillEllipse (Rectangle<float> (wv * 2.6f, wv * 2.6f).withCentre (tip));
            g.setColour (Colours::white);      g.fillEllipse (Rectangle<float> (wv * 1.1f, wv * 1.1f).withCentre (tip));
            // small tick dots left, top and right, as in the mockup
            g.setColour (Colour (0xb0c8d0dc));
            for (float ta : { -MathConstants<float>::halfPi, 0.0f, MathConstants<float>::halfPi })
                g.fillEllipse (Rectangle<float> (R * 0.07f, R * 0.07f).withCentre (c.getPointOnCircumference (rr + wv * 1.5f, ta)));
            // dark bevel with a bronze lower edge around the cap
            g.setColour (Colours::black.withAlpha (0.6f));
            g.fillEllipse (Rectangle<float> (2 * capR + R * 0.16f, 2 * capR + R * 0.16f).withCentre (c.translated (0, R * 0.03f)));
            ColourGradient edge (Colour (0xff2a2e36), c.x, c.y - capR, Colour (0xffb07a3a), c.x, c.y + capR, false);
            g.setGradientFill (edge);
            g.drawEllipse (Rectangle<float> (2 * capR + R * 0.05f, 2 * capR + R * 0.05f).withCentre (c), R * 0.045f);
        }

        // brushed-metal cap, turned to the value
        {
            Graphics::ScopedSaveState ss (g);
            Path clip; clip.addEllipse (Rectangle<float> (2 * capR, 2 * capR).withCentre (c));
            g.reduceClipRegion (clip);
            const float k = capR / (cap.getWidth() * 0.5f - 1.0f);
            g.drawImageTransformed (cap, AffineTransform::translation (-cap.getWidth() * 0.5f, -cap.getHeight() * 0.5f)
                                             .rotated (ang).scaled (k).translated (c.x, c.y), false);
            ColourGradient sh (Colours::white.withAlpha (0.08f), c.x, c.y - capR, Colours::black.withAlpha (0.3f), c.x, c.y + capR, false);
            g.setGradientFill (sh);
            g.fillEllipse (Rectangle<float> (2 * capR, 2 * capR).withCentre (c));
            if (! socket && ! bigCap)
            {
                // compact strip: blue-steel caps, as in the compact mockup
                ColourGradient tint (Colour (0x9a2a6fd0), c.x, c.y - capR, Colour (0xc0040c1e), c.x, c.y + capR, false);
                g.setGradientFill (tint);
                g.fillEllipse (Rectangle<float> (2 * capR, 2 * capR).withCentre (c));
                ColourGradient sheen (Colour (0x7090d8ff), c.x, c.y, Colour (0x0090d8ff), c.x + capR * 0.9f, c.y, true);
                g.setGradientFill (sheen);
                Path wedge; wedge.addPieSegment (Rectangle<float> (2 * capR, 2 * capR).withCentre (c), -0.35f, 0.35f, 0.0f);
                wedge.addPieSegment (Rectangle<float> (2 * capR, 2 * capR).withCentre (c), MathConstants<float>::pi - 0.35f, MathConstants<float>::pi + 0.35f, 0.0f);
                g.fillPath (wedge, AffineTransform::rotation (ang, c.x, c.y));
            }
        }
        if (! s.isEnabled())
        {
            g.setColour (Colour (0x9a050912));
            g.fillEllipse (Rectangle<float> (2 * capR, 2 * capR).withCentre (c));
        }
    }
};

//==============================================================================
struct OmegaEditor::Root : public Component, public SettableTooltipClient, private AudioProcessorValueTreeState::Listener
{
    struct Knob
    {
        KnobSpec spec;
        Slider s;
        std::unique_ptr<AudioProcessorValueTreeState::SliderAttachment> att;
    };

    static constexpr const char* watched[] = { "eqLow", "eqMid", "eqHigh", "eqAir", "tone", "clarity",
                                               "eqLowF", "eqMidF", "eqHighF", "eqAirF", "eqMidQ", "eqHighQ", "eqOn" };
    static constexpr const char* eqGainId[4] = { "eqLow", "eqMid", "eqHigh", "eqAir" };
    static constexpr const char* eqFreqId[4] = { "eqLowF", "eqMidF", "eqHighF", "eqAirF" };
    static constexpr const char* eqQId[4]    = { nullptr, "eqMidQ", "eqHighQ", nullptr };

    Root (OmegaEditor& e, OmegaAudioProcessor& p) : ed (e), proc (p)
    {
        setOpaque (true);
        for (auto* id : watched) proc.apvts.addParameterListener (id, this);
        for (int i = 0; i < 40; ++i)
            sparks.push_back ({ rng.nextFloat(), rng.nextFloat(), 0.05f + rng.nextFloat() * 0.08f, rng.nextFloat() * 6.28f });
        for (int i = 0; i < 60; ++i)
            stars.push_back ({ rng.nextFloat(), rng.nextFloat(), 0.6f + rng.nextFloat() * rng.nextFloat() * 1.6f, rng.nextFloat() * 6.28f, 0.6f + rng.nextFloat() * 2.4f });
    }

    ~Root() override
    {
        for (auto* id : watched) proc.apvts.removeParameterListener (id, this);
    }

    void parameterChanged (const String&, float) override { eqDirty = true; }

    void setupSlider (Slider& s, const String& id, const String& tip)
    {
        s.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
        s.setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
        s.setRotaryParameters (MathConstants<float>::pi * 1.25f, MathConstants<float>::pi * 2.75f, true);
        s.setMouseDragSensitivity (240);
        s.setTooltip (tip);
        s.setBufferedToImage (true); // redrawn only when it moves
        if (auto* prm = proc.apvts.getParameter (id))
            s.setDoubleClickReturnValue (true, prm->convertFrom0to1 (prm->getDefaultValue()));
    }

    Knob& addKnob (const KnobSpec& spec, bool socket, bool bigCap)
    {
        auto k = std::make_unique<Knob>();
        k->spec = spec;
        setupSlider (k->s, spec.id, spec.tip);
        k->s.getProperties().set ("ringR", spec.ringR);
        k->s.getProperties().set ("socket", socket);
        k->s.getProperties().set ("bigCap", bigCap);
        if (bigCap) k->s.setBufferedToImage (false);   // the blessed center moves every frame
        k->att = std::make_unique<AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, spec.id, k->s);
        const float half = spec.ringR + (bigCap ? 2.0f : 8.0f);
        k->s.setBounds (Rectangle<float> (2 * half, 2 * half).withCentre ({ spec.cx, spec.cy }).getSmallestIntegerContainer());
        addAndMakeVisible (k->s);
        knobs.push_back (std::move (k));
        return *knobs.back();
    }

    //==========================================================================
    void setExpanded (bool e)
    {
        expanded = e;
        knobs.clear();
        removeAllChildren();
        if (e)
        {
            for (auto& k : expandedKnobs) addKnob (k, true, false);
            addKnob ({ "glory", "", outC.x, outC.y, 50, {}, "GLORY: turn it up and the whole master gets bigger at once: warmth, air, presence, punch, glue, width and loudness, in balance. The limiter and auto gain keep it clean." }, false, true);
            addKnob ({ "output", "", 852, 671, 11, rc (752, 663, 82, 16), "Output level after the limiter. It only turns down, so the ceiling always holds." }, true, false);
        }
        else
            for (auto& k : compactKnobs) addKnob (k, false, false);
        setSize (designW (e), designH (e));
        cachePhys = 0;
        eqDirty = true;
        repaint();
    }

    //==========================================================================
    // clickable spots (design coordinates)
    Rectangle<float> viewBtn() const    { return expanded ? rc (14, 15, 30, 30) : rc (1150, 14, 52, 22); }
    Rectangle<float> gearBtn() const    { return expanded ? rc (1360, 14, 32, 32) : rc (1210, 14, 52, 22); }
    Rectangle<float> autoPill() const   { return expanded ? rc (944, 16, 86, 28) : rc (36, 14, 104, 22); }
    Rectangle<float> presetBox() const  { return rc (52, 16, 200, 28); }
    Rectangle<float> prevBtn() const    { return rc (206, 16, 22, 28); }
    Rectangle<float> nextBtn() const    { return rc (228, 16, 22, 28); }
    Rectangle<float> saveBtn() const    { return rc (258, 16, 50, 28); }
    Rectangle<float> loadBtn() const    { return rc (312, 16, 50, 28); }
    Rectangle<float> segBtn (int i) const { return rc (1040.0f + (float) i * 104.0f, 16, 104, 28); }
    Rectangle<float> satBtn (int i) const { const float x[] = { 1116, 1170, 1226, 1344 }; return rc (x[i], 522, x[i + 1] - x[i], 14); }
    Rectangle<float> limOnBtn() const   { return rc (1328, 588, 36, 54); }
    // module power buttons, just left of each panel title
    struct PowerSpec { const char* id; const char* title; float cx, cy, size; };
    static constexpr PowerSpec powerSpecs[5] = { { "eqOn", "EQ", 236, 102, 17.0f }, { "compOn", "COMPRESSOR", 238, 389, 15.5f },
                                                 { "trOn", "TRANSIENT CONTROL", 239, 566, 14.5f }, { "stereoOn", "STEREO IMAGING", 1176, 296, 16.0f },
                                                 { "satOn", "SATURATION", 1168, 452, 15.0f } };
    Rectangle<float> powerBtn (int i) const
    {
        static const auto widths = [] { std::array<float, 5> w {}; for (int k = 0; k < 5; ++k) w[(size_t) k] = textPath (powerSpecs[k].title, serif (powerSpecs[k].size), 0, 0, 0.08f).getBounds().getWidth(); return w; }();
        const auto& ps = powerSpecs[i];
        return rc (ps.cx - widths[(size_t) i] * 0.5f - 24.0f, ps.cy - 8.0f, 16, 16);
    }
    Rectangle<float> omegaHit() const   { return expanded ? rc (590, 100, 230, 210) : rc (585, 85, 110, 100); }

    void mouseMove (const MouseEvent& e) override
    {
        const auto h = hitName (e.position);
        if (h != hover) { hover = h; repaint(); }
        setMouseCursor (hover.isNotEmpty() ? MouseCursor::PointingHandCursor : MouseCursor::NormalCursor);
        setTooltip (tipFor (hover));
    }
    void mouseExit (const MouseEvent&) override { hover = {}; }

    String hitName (Point<float> p) const
    {
        if (viewBtn().contains (p)) return "view";
        if (gearBtn().contains (p)) return "gear";
        if (autoPill().contains (p)) return "auto";
        if (omegaHit().contains (p)) return "omega";
        if (! expanded) return {};
        if (const int k = eqNodeAt (p); k >= 0) return "eqn" + String (k);
        if (prevBtn().contains (p)) return "prev";
        if (nextBtn().contains (p)) return "next";
        if (presetBox().contains (p)) return "presets";
        if (saveBtn().contains (p)) return "save";
        if (loadBtn().contains (p)) return "load";
        for (int i = 0; i < 3; ++i) if (segBtn (i).contains (p)) return "seg" + String (i);
        for (int i = 0; i < 3; ++i) if (satBtn (i).contains (p)) return "sat" + String (i);
        if (limOnBtn().contains (p)) return "limOn";
        for (int i = 0; i < 5; ++i) if (powerBtn (i).expanded (3).contains (p)) return "pwr" + String (i);
        return {};
    }

    String tipFor (const String& h) const
    {
        if (h == "view")  return expanded ? "Compact view" : "Full suite view";
        if (h == "gear")  return "Settings: loudness target, auto gain, window size";
        if (h == "auto")  return "Auto Gain: sets the level the moment audio arrives, then holds one gain per song so the output sits on the loudness target. Click to switch on or off.";
        if (h == "omega") return "Click to compare with the untouched signal (bypass).";
        if (h == "save")  return "Save the current settings as a preset file.";
        if (h == "load")  return "Load a preset file.";
        if (h == "seg0")  return "MASTER: the whole chain.";
        if (h == "seg1")  return "LIMITER: auto gain and the limiter only.";
        if (h == "seg2")  return "BYPASS: the untouched signal, same timing.";
        if (h.startsWith ("sat")) return "Saturation colour: Tube (warm, even), Tape (soft, glued), Transform (dense, forward).";
        if (h == "limOn") return "Limiter on or off. Off lets peaks through: keep it on for releases.";
        if (h.startsWith ("pwr")) return "Switch this module on or off (it fades, no clicks).";
        if (h.startsWith ("eqn")) return "Drag: frequency and boost/cut. Scroll: width (Q). Double-click: reset.";
        return {};
    }

    void setParam (const char* id, float plain)
    {
        if (auto* prm = proc.apvts.getParameter (id))
        {
            prm->beginChangeGesture();
            prm->setValueNotifyingHost (prm->convertTo0to1 (plain));
            prm->endChangeGesture();
        }
    }
    float param (const char* id) const { return proc.apvts.getRawParameterValue (id)->load(); }

    void mouseUp (const MouseEvent& e) override
    {
        if (dragBand >= 0)
        {
            for (auto* id : { eqGainId[dragBand], eqFreqId[dragBand] }) if (auto* prm = proc.apvts.getParameter (id)) prm->endChangeGesture();
            dragBand = -1; repaint();
            return;
        }
        if (! e.mouseWasClicked()) return;
        const auto h = hitName (e.position);
        if (h == "view")  { ed.setExpandedView (! expanded); return; }
        if (h == "gear")  { showGearMenu(); return; }
        if (h == "auto")  { setParam ("autogain", param ("autogain") > 0.5f ? 0.0f : 1.0f); return; }
        if (h == "omega") { setParam ("bypass", param ("bypass") > 0.5f ? 0.0f : 1.0f); return; }
        if (h == "seg0")  { setParam ("mode", 0); setParam ("bypass", 0); return; }
        if (h == "seg1")  { setParam ("mode", 1); setParam ("bypass", 0); return; }
        if (h == "seg2")  { setParam ("bypass", param ("bypass") > 0.5f ? 0.0f : 1.0f); return; }
        if (h.startsWith ("sat")) { setParam ("satType", (float) h.getTrailingIntValue()); return; }
        if (h == "limOn") { setParam ("limOn", param ("limOn") > 0.5f ? 0.0f : 1.0f); return; }
        if (h.startsWith ("pwr")) { const char* id = powerSpecs[h.getTrailingIntValue()].id; setParam (id, param (id) > 0.5f ? 0.0f : 1.0f); return; }
        if (h == "prev" || h == "next") { stepPreset (h == "next" ? 1 : -1); return; }
        if (h == "presets") { showPresetMenu(); return; }
        if (h == "save")  { savePreset(); return; }
        if (h == "load")  { loadPreset(); return; }
    }

    //==========================================================================
    // presets: the factory default plus the user's preset files
    static File presetDir()
    {
        return File::getSpecialLocation (File::userApplicationDataDirectory)
        #if JUCE_MAC
            .getChildFile ("Audio/Presets/316/OMEGA");
        #else
            .getChildFile ("316/OMEGA/Presets");
        #endif
    }
    Array<File> presetFiles() const
    {
        auto files = presetDir().findChildFiles (File::findFiles, false, "*.omegapreset");
        files.sort();
        return files;
    }
    String presetName() const { return proc.apvts.state.getProperty ("presetName", omega::factoryPresets[0].name).toString(); }

    void applyPresetFile (const File& f)
    {
        if (auto xml = XmlDocument::parse (f))
            if (xml->hasTagName (proc.apvts.state.getType()))
            {
                auto keepUi = proc.apvts.state.createCopy();
                proc.apvts.replaceState (ValueTree::fromXml (*xml));
                for (auto* prop : { "uiExpanded", "uiWidthE", "uiWidthC" })
                    if (keepUi.hasProperty (prop)) proc.apvts.state.setProperty (prop, keepUi.getProperty (prop), nullptr);
                proc.apvts.state.setProperty ("presetName", f.getFileNameWithoutExtension(), nullptr);
                proc.currentProgram = -1;
            }
    }
    void applyDefault() { proc.setCurrentProgram (0); }
    // factory presets first (0 .. n-1), then the user's preset files
    int presetCount() const { return omega::numFactoryPresets + presetFiles().size(); }
    int presetIndex() const
    {
        if (proc.currentProgram.load() >= 0) return proc.currentProgram.load();
        auto files = presetFiles();
        for (int i = 0; i < files.size(); ++i) if (files[i].getFileNameWithoutExtension() == presetName()) return omega::numFactoryPresets + i;
        return -1;
    }
    void loadPresetIndex (int i)
    {
        if (i < omega::numFactoryPresets) { proc.setCurrentProgram (i); return; }
        auto files = presetFiles();
        if (isPositiveAndBelow (i - omega::numFactoryPresets, files.size())) applyPresetFile (files[i - omega::numFactoryPresets]);
    }
    void stepPreset (int dir)
    {
        if (dir != -1 && dir != 1) return;
        const auto factoryCount = omega::numFactoryPresets;
        int idx = proc.currentProgram.load();
        const int next = idx + dir;
        if (isPositiveAndBelow (idx, factoryCount) && isPositiveAndBelow (next, factoryCount))
        {
            // Sequential factory browsing does not touch the preset directory.
            proc.setCurrentProgram (next);
        }
        else
        {
            // At a list boundary (or on a user preset) use one consistent disk snapshot.
            const auto files = presetFiles();
            if (idx < 0)
            {
                const auto currentName = presetName();
                for (int i = 0; i < files.size(); ++i)
                    if (files[i].getFileNameWithoutExtension() == currentName) { idx = factoryCount + i; break; }
            }
            const int total = factoryCount + files.size();
            const int target = ((idx < 0 ? (dir > 0 ? -1 : 0) : idx) + dir + total) % total;
            if (target < factoryCount) proc.setCurrentProgram (target);
            else applyPresetFile (files[target - factoryCount]);
        }
        repaint (presetBox().getSmallestIntegerContainer());
        for (const auto& k : knobs)
            if (! k->spec.well.isEmpty()) repaint (k->spec.well.getSmallestIntegerContainer());
    }
    PopupMenu buildPresetMenu() const
    {
        PopupMenu m;
        m.addSectionHeader ("OMEGA");
        const int cur = presetIndex();
        for (int i = 0; i < omega::numFactoryPresets; ++i)
        {
            if (i == omega::classicFactoryPresetIndex || i == omega::metalFactoryPresetIndex) m.addSeparator();
            m.addItem (1 + i, omega::factoryPresets[i].name, true, cur == i);
        }
        auto files = presetFiles();
        if (! files.isEmpty()) { m.addSeparator(); m.addSectionHeader ("Your presets"); }
        for (int i = 0; i < files.size(); ++i)
            m.addItem (1 + omega::numFactoryPresets + i, files[i].getFileNameWithoutExtension(), true, cur == omega::numFactoryPresets + i);
        return m;
    }
    void showPresetMenu()
    {
        Component::SafePointer<Root> safe (this);
        buildPresetMenu().showMenuAsync (PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (presetBox().toNearestInt())), [safe] (int r)
        {
            if (safe != nullptr && r > 0) safe->loadPresetIndex (r - 1);
        });
    }
    void savePreset()
    {
        presetDir().createDirectory();
        chooser = std::make_unique<FileChooser> ("Save OMEGA preset", presetDir().getChildFile (presetName() + ".omegapreset"), "*.omegapreset");
        Component::SafePointer<Root> safe (this);
        chooser->launchAsync (FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::warnAboutOverwriting,
                              [safe] (const FileChooser& fc)
        {
            if (safe == nullptr) return;
            auto f = fc.getResult();
            if (f == File()) return;
            f = f.withFileExtension ("omegapreset");
            auto state = safe->proc.apvts.copyState();
            for (auto* prop : { "uiExpanded", "uiWidthE", "uiWidthC", "presetName" }) state.removeProperty (prop, nullptr);
            if (auto xml = state.createXml()) xml->writeTo (f);
            safe->proc.apvts.state.setProperty ("presetName", f.getFileNameWithoutExtension(), nullptr);
            safe->proc.currentProgram = -1;
        });
    }
    void loadPreset()
    {
        chooser = std::make_unique<FileChooser> ("Load OMEGA preset", presetDir(), "*.omegapreset");
        Component::SafePointer<Root> safe (this);
        chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [safe] (const FileChooser& fc)
        {
            if (safe != nullptr && fc.getResult().existsAsFile()) safe->applyPresetFile (fc.getResult());
        });
    }

    void showGearMenu()
    {
        PopupMenu m, targets, sizes;
        const float tgt = param ("target");
        const std::pair<float, const char*> tl[] = { { -14.0f, "-14 LUFS  (streaming)" }, { -11.0f, "-11 LUFS  (balanced)" },
                                                     { -9.0f, "-9 LUFS  (loud)" }, { -7.0f, "-7 LUFS  (club)" } };
        for (int i = 0; i < 4; ++i) targets.addItem (10 + i, tl[i].second, true, std::abs (tgt - tl[i].first) < 0.05f);
        m.addItem (1, "Auto Gain", true, param ("autogain") > 0.5f);
        m.addSubMenu ("Loudness target (" + String (tgt, 1) + " LUFS)", targets);
        m.addItem (2, "Restart loudness reading");
        m.addSeparator();
        m.addItem (3, expanded ? "Compact view" : "Full suite view");
        const int ws[] = { 960, 1100, 1280, 1408, 1600, 1920 }, wc[] = { 768, 960, 1100, 1280, 1600, 1920 };
        const char* names[] = { "Small", "Medium", "Large", "X-Large", "XX-Large", "Huge" };
        for (int i = 0; i < 6; ++i)
        {
            const int w = expanded ? ws[i] : wc[i];
            sizes.addItem (20 + i, String (names[i]) + "  (" + String (w) + " px)", true, std::abs (ed.getWidth() - w) < 4);
        }
        m.addSubMenu ("Window size", sizes);
        PopupMenu anims;
        const int am = ed.animation(), eff = ed.effectiveAnimation();
        anims.addItem (40, "Full (30 frames/s)", true, am == 0);
        anims.addItem (41, String ("Light (15 frames/s)") + (am == 0 && eff == 1 ? "  - on automatically to save CPU" : ""), true, am == 1 || (am == 0 && eff == 1));
        anims.addItem (42, "Off (meters only)", true, am == 2);
        m.addSubMenu ("Animation", anims);
        Component::SafePointer<Root> safe (this);
        m.showMenuAsync (PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (gearBtn().toNearestInt())), [safe, tl, ws, wc] (int r)
        {
            if (safe == nullptr || r == 0) return;
            auto& s = *safe;
            if (r == 1) s.setParam ("autogain", s.param ("autogain") > 0.5f ? 0.0f : 1.0f);
            else if (r == 2) s.proc.meters.resetIntegrated = true;
            else if (r == 3) s.ed.setExpandedView (! s.expanded);
            else if (r >= 10 && r < 14) s.setParam ("target", tl[r - 10].first);
            else if (r >= 20 && r < 26) s.ed.applyView (s.expanded ? ws[r - 20] : wc[r - 20]);
            else if (r >= 40 && r <= 42) s.ed.setAnimation (r - 40);
        });
    }

    //==========================================================================
    void tick()
    {
        auto& m = proc.meters;
        mom = m.momentary.load(); st = m.shortTerm.load(); integ = m.integrated.load();
        gainDb = m.autoGainDb.load(); grDb = m.grDb.load(); state = m.riderState.load(); budget = m.atBudget.load();
        const float inputPeak = m.peakIn.exchange (0.0f);
        const float pin = Decibels::gainToDecibels (inputPeak, -90.0f);
        if (inputPeak > 0.0f) audioMotionTicks = 2;
        else if (audioMotionTicks > 0) --audioMotionTicks;
        const float pout = Decibels::gainToDecibels (m.peakOut.exchange (0.0f), -90.0f);
        inPk  = jmax (pin, inPk - 1.2f);   outPk = jmax (pout, outPk - 1.2f);
        inHold  = pin >= inHold ? pin : inHold - 0.2f;
        outHold = pout >= outHold ? pout : outHold - 0.2f;
        bypassed = param ("bypass") > 0.5f;
        autoOn = param ("autogain") > 0.5f;
        for (auto& k : knobs)
            if (String (k->spec.id) == "input") k->s.setEnabled (! autoOn);

        hOut[(size_t) hHead] = jmax (-60.0f, pout); hGr[(size_t) hHead] = grDb; hIn[(size_t) hHead] = jmax (-60.0f, pin);
        hHead = (hHead + 1) % histN;

        const float target = jlimit (0.0f, 1.0f, (mom + 30.0f) / 24.0f);
        energy += (target - energy) * 0.2f;
        const float satTarget = jlimit (0.0f, 1.0f, (pout + 30.0f) / 30.0f) * (0.3f + 0.7f * param ("satDrive") / 100.0f);
        vu += (satTarget - vu) * 0.25f;
        t += 1.0 / 30.0;
        // the show follows the music relative to where OMEGA is taking it: at the target loudness it is in full flight
        if (anim != 2) { omegaBless[0] = (float) t; omegaBless[1] = glowAmount(); omegaBless[2] = heaven.breath; omegaBless[3] = heaven.punch; omegaBless[4] = heaven.flash; }
        else           { omegaBless[0] = 1.0f; omegaBless[1] = 0.6f; omegaBless[2] = 0.5f; omegaBless[3] = 0.0f; omegaBless[4] = 0.0f; }
        heaven.glory = 0.5f + 0.5f * param ("glory") / 100.0f;   // more Glory, more souls and light
        if (audioMotionTicks > 0 && ! bypassed && anim != 2)
            heaven.update (jlimit (0.0f, 1.0f, (mom - (param ("target") - 20.0f)) / 20.0f), pout, false);
        else heaven.clearAudioMotion();
        if (std::getenv ("OMEGA_HEAVEN_DEBUG") && ((int) (t * 30) % 30 == 0))
            std::cerr << "t " << t << " mom " << mom << " target " << target << " drive " << heaven.drive << " euph " << heaven.euphoria << " soul " << heaven.soulOn << " bypass " << bypassed << "\n";
        readFifos();
    }

    void readFifos()
    {
        {
            auto& f = proc.specFifo;
            int s1, n1, s2, n2;
            f.prepareToRead (f.getNumReady(), s1, n1, s2, n2);
            auto push = [this] (int start, int count)
            {
                for (int i = 0; i < count; ++i)
                {
                    ring[(size_t) ringPos] = proc.specBuf[(size_t) (start + i)];
                    preRing[(size_t) ringPos] = proc.preEqSpecBuf[(size_t) (start + i)];
                    ringPos = (ringPos + 1) % fftSize;
                }
            };
            push (s1, n1); push (s2, n2);
            f.finishedRead (n1 + n2);
        }
        {
            auto& f = proc.scopeFifo;
            int s1, n1, s2, n2;
            f.prepareToRead (f.getNumReady(), s1, n1, s2, n2);
            auto push = [this] (int s, int n) { for (int i = 0; i < n; ++i) { scope[(size_t) scopePos] = { proc.scopeBuf[(size_t) (2 * (s + i))], proc.scopeBuf[(size_t) (2 * (s + i) + 1)] }; scopePos = (scopePos + 1) % scopeN; } };
            push (s1, n1); push (s2, n2);
            f.finishedRead (n1 + n2);
        }
        if (! expanded) return;
        auto analyze = [&] (const auto& input, auto& spectrum)
        {
            for (int i = 0; i < fftSize; ++i) fftData[(size_t) i] = input[(size_t) ((ringPos + i) % fftSize)];
            std::fill (fftData.begin() + fftSize, fftData.end(), 0.0f);
            window.multiplyWithWindowingTable (fftData.data(), fftSize);
            fft.performFrequencyOnlyForwardTransform (fftData.data());
            const double fs = proc.getSampleRate() > 0 ? proc.getSampleRate() : 48000.0;
            for (int b = 0; b < nBars; ++b)
            {
                const double f0 = 20.0 * std::pow (1000.0, (double) b / nBars), f1 = 20.0 * std::pow (1000.0, (double) (b + 1) / nBars);
                const int k0 = jlimit (1, fftSize / 2 - 1, (int) (f0 / fs * fftSize)), k1 = jlimit (k0, fftSize / 2 - 1, (int) (f1 / fs * fftSize));
                float mag = 0;
                for (int k = k0; k <= k1; ++k) mag = jmax (mag, fftData[(size_t) k]);
                const float db = Decibels::gainToDecibels (mag / (fftSize * 0.25f), -120.0f) + (float) (3.0 * std::log2 (std::sqrt (f0 * f1) / 1000.0));
                spectrum[(size_t) b] = jmax (-90.0f, db > spectrum[(size_t) b] ? db : spectrum[(size_t) b] - 1.5f);
            }
        };
        analyze (preRing, ghostBars);
        analyze (ring, bars);
    }

    //==========================================================================
    void buildCaches (float phys)
    {
        cachePhys = phys;
        const float ps = jlimit (1.0f, 3.0f, phys);
        const int W = designW (expanded), H = designH (expanded);
        back = Image (Image::RGB, (int) std::ceil (W * ps), (int) std::ceil (H * ps), false);
        Graphics g (back);
        g.setImageResamplingQuality (Graphics::highResamplingQuality);
        g.addTransform (AffineTransform::scale (ps));
        g.drawImage (artImage (expanded), Rectangle<float> (0, 0, (float) W, (float) H));
        if (expanded) drawStaticExpanded (g); else drawStaticCompact (g);
    }

    static void glass (Graphics& g, Rectangle<float> r, float corner = 5.0f, float alpha = 0.55f)
    {
        g.setColour (Colour (0xff02050c).withAlpha (alpha));
        g.fillRoundedRectangle (r, corner);
    }

    static void panelTitle (Graphics& g, const String& text, float cx, float cy, float size = 15.0f)
    {
        auto p = textPath (text, serif (size), cx, cy + size * 0.35f, 0.08f);
        g.setColour (Colours::black.withAlpha (0.6f));
        g.fillPath (p, AffineTransform::translation (0, 1.2f));
        ColourGradient gold (Colour (0xfffff0c8), 0, cy - size * 0.5f, Colour (0xffd7a24e), 0, cy + size * 0.5f, false);
        g.setGradientFill (gold);
        g.fillPath (p);
    }

    static void label (Graphics& g, const String& text, float cx, float cy, float size = 9.5f)
    {
        g.setColour (Colour (0xffdfe6f3));
        g.setFont (sans (size, true).withExtraKerningFactor (0.06f));
        g.drawText (text, Rectangle<float> (90, size + 4).withCentre ({ cx, cy }), Justification::centred);
    }

    // everything that only changes when the window size changes
    void drawStaticExpanded (Graphics& g)
    {
        // subtitle under the painted OMEGA title, and the panel titles on the frames
        {
            auto sub = textPath ("MASTERING SUITE", serif (10.5f, false), 707, 66, 0.42f);
            g.setColour (Colours::black.withAlpha (0.7f));
            g.fillPath (sub, AffineTransform::translation (0, 1));
            g.setColour (Colour (0xfff3d79c));
            g.fillPath (sub);
            const auto sb = sub.getBounds();
            g.setColour (col::gold.withAlpha (0.7f));
            g.drawLine (sb.getX() - 48, sb.getCentreY(), sb.getX() - 10, sb.getCentreY(), 0.8f);
            g.drawLine (sb.getRight() + 10, sb.getCentreY(), sb.getRight() + 48, sb.getCentreY(), 0.8f);
        }
        panelTitle (g, "EQ", 236, 102, 17.0f);
        panelTitle (g, "COMPRESSOR", 238, 389, 15.5f);
        panelTitle (g, "TRANSIENT CONTROL", 239, 566, 14.5f);
        panelTitle (g, "SPECTRUM", 1168, 104, 17.0f);
        panelTitle (g, "STEREO IMAGING", 1176, 296, 16.0f);
        panelTitle (g, "SATURATION", 1168, 452, 15.0f);
        panelTitle (g, "LIMITER", 1155, 567, 15.0f);
        panelTitle (g, "GLORY", outC.x, 437, 14.0f);

        for (auto& k : expandedKnobs)
            if (*k.label != 0)
            {
                float ly = k.cy - k.ringR - 9.0f;
                if (String (k.id) == "satDrive" || String (k.id) == "compAmount") continue;
                if (k.cy > 560) ly = k.cy - k.ringR - 6.5f;
                label (g, k.label, k.cx, ly, k.ringR > 35 ? 10.5f : 9.5f);
            }

        // EQ screen: grid and axis
        glass (g, eqScreen);
        g.setFont (sans (8.5f));
        for (double f : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
        {
            const float x = logX (f, eqPlot);
            g.setColour (Colour (0x206fb6ff));
            g.drawVerticalLine ((int) x, eqPlot.getY(), eqPlot.getBottom());
            g.setColour (Colour (0xff9fb0cc));
            g.drawText (f >= 1000 ? String (f / 1000.0, 0) + "k" : String ((int) f), Rectangle<float> (30, 10).withCentre ({ x, eqPlot.getBottom() + 8 }), Justification::centred);
        }
        for (int d = -12; d <= 12; d += 6)
        {
            g.setColour (Colour (d == 0 ? 0x406fb6ff : 0x186fb6ff));
            g.drawHorizontalLine ((int) eqY ((float) d), eqPlot.getX(), eqPlot.getRight());
        }

        // spectrum screen
        glass (g, specScreen);
        g.setFont (sans (8.5f));
        for (double f : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
        {
            const float x = logX (f, specPlot);
            g.setColour (Colour (0x1a6fb6ff));
            g.drawVerticalLine ((int) x, specPlot.getY(), specPlot.getBottom());
            g.setColour (Colour (0xff9fb0cc));
            g.drawText (f >= 1000 ? String (f / 1000.0, 0) + "k" : String ((int) f), Rectangle<float> (30, 10).withCentre ({ x, specPlot.getBottom() + 8 }), Justification::centred);
        }
        for (int d = 0; d >= -60; d -= 12)
        {
            const float y = specY ((float) d);
            g.setColour (Colour (0x1a6fb6ff));
            g.drawHorizontalLine ((int) y, specPlot.getX(), specPlot.getRight());
            g.setColour (Colour (0xff9fb0cc));
            g.drawText (d == 0 ? String ("0 dB") : String (d), Rectangle<float> (specScreen.getX() + 2, y - 5, 24, 10), Justification::centredLeft);
        }

        // stereo scope
        glass (g, scopeScreen, 8.0f);
        {
            const auto c = scopeC;
            g.setColour (Colour (0x505aa8ff));
            g.drawEllipse (Rectangle<float> (2 * scopeRad, 2 * scopeRad).withCentre (c), 1.0f);
            g.setColour (Colour (0x285aa8ff));
            g.drawLine (c.x, c.y - scopeRad, c.x, c.y + scopeRad, 0.8f);
            g.drawLine (c.x - scopeRad, c.y, c.x + scopeRad, c.y, 0.8f);
            const float d = scopeRad * 0.7071f;
            g.drawLine (c.x - d, c.y - d, c.x + d, c.y + d, 0.7f);
            g.drawLine (c.x - d, c.y + d, c.x + d, c.y - d, 0.7f);
            g.setColour (Colour (0x90a9d4ff));
            g.setFont (sans (8.0f, true));
            g.drawText ("L", Rectangle<float> (c.x - d - 10, c.y - d - 10, 10, 10), Justification::centred);
            g.drawText ("R", Rectangle<float> (c.x + d, c.y - d - 10, 10, 10), Justification::centred);
        }

        glass (g, transScreen);
        glass (g, limScreen);
        for (int d = 3; d <= 12; d += 3)
        {
            g.setColour (Colour (0x186fb6ff));
            g.drawHorizontalLine ((int) (limScreen.getY() + 3 + (limScreen.getHeight() - 6) * d / 12.0f), limScreen.getX() + 2, limScreen.getRight() - 2);
        }
        g.setColour (Colour (0xff9fb0cc));
        g.setFont (sans (8.0f, true));
        g.drawText ("IN", Rectangle<float> (40, 10).withCentre ({ 532, 455 }), Justification::centred);
        g.drawText ("OUT", Rectangle<float> (40, 10).withCentre ({ 877, 455 }), Justification::centred);

        drawVuFace (g);

        // tagline in the long well under the output (mockup styles 1-4 for Caleb's pick; 0 = shipping)
        drawTagline (g);

        // top bar frames (static parts)
        auto frameBtn = [&g] (Rectangle<float> r, float corner)
        {
            g.setColour (Colour (0xe6030509));
            g.fillRoundedRectangle (r, corner);
            ColourGradient edge (Colour (0xffb9c0cc), r.getX(), r.getY(), Colour (0xff4a505c), r.getX(), r.getBottom(), false);
            g.setGradientFill (edge);
            g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.0f);
        };
        frameBtn (presetBox(), 6);
        frameBtn (saveBtn(), 6);
        frameBtn (loadBtn(), 6);
        g.setColour (Colours::white);
        g.setFont (sans (11.5f, true).withExtraKerningFactor (0.05f));
        g.drawText ("SAVE", saveBtn(), Justification::centred);
        g.drawText ("LOAD", loadBtn(), Justification::centred);
    }

    void drawTagline (Graphics& g)
    {
        const float cx = 707, base = 677;
        auto rule = [&g] (float x0, float x1, float y, bool fadeLeft)
        {
            ColourGradient cg (col::gold.withAlpha (fadeLeft ? 0.0f : 0.85f), x0, y, col::gold.withAlpha (fadeLeft ? 0.85f : 0.0f), x1, y, false);
            g.setGradientFill (cg);
            g.fillRect (Rectangle<float> (x0, y - 0.5f, x1 - x0, 1.0f));
        };
        auto diamond = [&g] (float x, float y, float r)
        {
            Path d; d.addQuadrilateral (x, y - r, x + r, y, x, y + r, x - r, y);
            fillGold (g, d, 0.0f);
        };
        switch (omegaTagStyle == 0 ? 5 : omegaTagStyle)   // shipping (Caleb, 2026-12-12): the crest is on the center knob, the bar keeps a fine rule
        {
            case 1:   // engraved 3:16 with fading rules
            {
                auto t = textPath ("3:16", serif (19.0f, true), cx, base + 2.5f, 0.12f);
                fillGold (g, t, 0.9f);
                const auto b = t.getBounds();
                rule (b.getX() - 120, b.getX() - 14, b.getCentreY(), true);
                rule (b.getRight() + 14, b.getRight() + 120, b.getCentreY(), false);
                diamond (b.getX() - 9, b.getCentreY(), 2.2f);
                diamond (b.getRight() + 9, b.getCentreY(), 2.2f);
                break;
            }
            case 2:   // JOHN 3:16, spaced like MASTERING SUITE
            {
                auto t = textPath ("JOHN 3:16", serif (13.5f, true), cx, base + 0.5f, 0.42f);
                fillGold (g, t, 0.3f);
                break;
            }
            case 3:   // 3:16 badge (the future website link)
            {
                auto t = textPath ("3:16", serif (13.5f, true), cx, base + 1, 0.10f);
                const auto b = t.getBounds();
                const auto pill = b.expanded (16, 5).withCentre (b.getCentre());
                g.setColour (Colour (0xcc04070f));
                g.fillRoundedRectangle (pill, pill.getHeight() * 0.5f);
                Path rim; rim.addRoundedRectangle (pill, pill.getHeight() * 0.5f);
                fillGold (g, rim.createPathWithRoundedCorners (0), 0.0f);
                g.setColour (Colour (0xff04070f));
                g.fillRoundedRectangle (pill.reduced (1.3f), pill.getHeight() * 0.5f - 1.3f);
                fillGold (g, t, 0.3f);
                break;
            }
            case 4:   // cross and 3:16
            {
                auto t = textPath ("3:16", serif (17.0f, true), cx + 9, base + 2, 0.12f);
                const auto b = t.getBounds();
                const float x = b.getX() - 11, y = b.getCentreY();
                Path cross;
                cross.addRectangle (x - 1.1f, y - 7.5f, 2.2f, 15.0f);
                cross.addRectangle (x - 4.5f, y - 3.8f, 9.0f, 2.2f);
                fillGold (g, cross, 0.8f);
                fillGold (g, t, 0.8f);
                rule (b.getX() - 110, x - 10, y, true);
                rule (b.getRight() + 10, b.getRight() + 110, y, false);
                break;
            }
            case 5: case 6: case 7:   // the seal is on the center knob now: the bar keeps only a fine rule with a diamond (Caleb, 2026-12-12)
            {
                rule (cx - 150, cx - 10, base - 4, true);
                rule (cx + 10, cx + 150, base - 4, false);
                diamond (cx, base - 4, 3.0f);
                break;
            }
            default:
            {
                auto tag = textPath (String (CharPointer_UTF8 ("MASTER LOUDER \xe2\x80\xa2 CLEANER \xe2\x80\xa2 BIGGER")), serif (12.0f, false), cx, base, 0.2f);
                fillGold (g, tag, 0.0f);
            }
        }
    }

    void drawStaticCompact (Graphics& g)
    {
        // soft dark pools behind the knob rows so they read over the clouds
        for (float cx : { 290.0f, 990.0f })
        {
            ColourGradient pool (Colour (0x90020610), cx, 140, Colour (0x00020610), cx + 230, 140, true);
            g.setGradientFill (pool);
            g.fillEllipse (cx - 230, 40, 460, 200);
        }
        for (auto& k : compactKnobs)
        {
            auto lp = textPath (k.label, sans (12.5f, true), k.cx, 186, 0.04f);
            g.setColour (Colours::black.withAlpha (0.75f));
            g.fillPath (lp, AffineTransform::translation (0, 1.4f));
            g.setColour (Colour (0xfff2f5fa));
            g.fillPath (lp);
        }
        for (auto r : { cInL, cInR, cOutL, cOutR })
        {
            g.setColour (Colour (0xff03060d));
            g.fillRect (r.expanded (1.5f, 2.0f));
        }
    }

    void drawVuFace (Graphics& g)
    {
        const auto r = vuFace;
        ColourGradient face (Colour (0xfffff3d0), r.getCentreX(), r.getBottom() - 4, Colour (0xffc98a2c), r.getX(), r.getY(), true);
        face.addColour (0.45, Colour (0xfff5c46c));
        g.setGradientFill (face);
        g.fillRoundedRectangle (r, 5);
        g.setColour (Colour (0x80000000));
        g.drawRoundedRectangle (r, 5, 1.2f);
        const auto pv = vuPivot;
        const float rad = vuRadius;
        Path arc; arc.addCentredArc (pv.x, pv.y, rad, rad, 0, vuA0, vuA1, true);
        g.setColour (Colour (0xff3b2410));
        g.strokePath (arc, PathStrokeType (1.1f));
        Path red; red.addCentredArc (pv.x, pv.y, rad + 2.5f, rad + 2.5f, 0, vuA0 + (vuA1 - vuA0) * 0.72f, vuA1, true);
        g.setColour (Colour (0xffc8261b));
        g.strokePath (red, PathStrokeType (4.0f));
        for (int i = 0; i <= 20; ++i)
        {
            const float f = (float) i / 20.0f, a = vuA0 + (vuA1 - vuA0) * f;
            const float len = (i % 5 == 0) ? 7.0f : 4.0f;
            g.setColour (f > 0.72f ? Colour (0xffb81f15) : Colour (0xff3b2410));
            g.drawLine (Line<float> (pv.getPointOnCircumference (rad, a), pv.getPointOnCircumference (rad + len, a)), i % 5 == 0 ? 1.2f : 0.8f);
        }
        const char* labels[] = { "-20", "-10", "-7", "-5", "-3", "-1", "0", "+1", "+3" };
        g.setFont (sans (7.0f, true));
        for (int i = 0; i < 9; ++i)
        {
            const float f = (float) i / 8.0f, a = vuA0 + (vuA1 - vuA0) * f;
            g.setColour (f > 0.72f ? Colour (0xffb81f15) : Colour (0xff3b2410));
            g.drawText (labels[i], Rectangle<float> (20, 8).withCentre (pv.getPointOnCircumference (rad + 13, a)), Justification::centred);
        }
        g.setColour (Colour (0xff3b2410));
        g.setFont (serif (8.0f));
        g.drawText ("VU", Rectangle<float> (30, 9).withCentre ({ pv.x, r.getBottom() - 8 }), Justification::centred);
    }

    //==========================================================================
    double paintMsAvg = 0.0, paintBudgetMs = 12.0;
    int anim = 0;   // effective animation mode, set by the editor each tick
    void paint (Graphics& g) override
    {
        const auto p0 = std::chrono::steady_clock::now();
        paintInner (g);
        const double ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - p0).count();
        paintMsAvg += (ms - paintMsAvg) * 0.1;
    }
    void paintInner (Graphics& g)
    {
        const float phys = g.getInternalContext().getPhysicalPixelScaleFactor();
        if (cachePhys <= 0 || std::abs (phys - cachePhys) > 0.02f) buildCaches (phys);
        timed (11, [&] { g.drawImage (back, Rectangle<float> (0, 0, (float) designW (expanded), (float) designH (expanded))); });
        if (expanded) paintExpanded (g); else paintCompact (g);
    }

    float glowAmount() const { return bypassed ? 0.0f : jmin (1.3f, (0.35f + 0.65f * energy) * (0.85f + 0.15f * heaven.breath) + 0.3f * heaven.euphoria + 0.25f * heaven.punch); }

    void drawStars (Graphics& g, Rectangle<float> area)
    {
        for (auto& s : stars)
        {
            const float a = 0.5f + 0.5f * (float) std::sin (t * s.sp + s.ph);
            const float x = area.getX() + s.x * area.getWidth(), y = area.getY() + s.y * area.getHeight();
            g.setColour (Colours::white.withAlpha (a * a * 0.9f));
            g.fillEllipse (x - s.r * 0.5f, y - s.r * 0.5f, s.r, s.r);
            if (s.r > 1.5f && a > 0.7f)
            {
                g.setColour (col::blueHi.withAlpha ((a - 0.7f) * 1.6f));
                g.drawHorizontalLine ((int) y, x - s.r * 3, x + s.r * 3);
                g.drawVerticalLine ((int) x, y - s.r * 3, y + s.r * 3);
            }
        }
    }

    void drawGlow (Graphics& g, Point<float> c, float size, float a)
    {
        if (a <= 0.01f) return;
        ColourGradient glow (Colours::white.withAlpha (0.5f * a), c.x, c.y, col::blue.withAlpha (0.0f), c.x + size, c.y, true);
        glow.addColour (0.2, col::blueHi.withAlpha (0.32f * a));
        g.setGradientFill (glow);
        g.fillEllipse (Rectangle<float> (2 * size, 2 * size).withCentre (c));
    }

    // What moves from frame to frame. The timer repaints only these; everything else (the art, the panels, the knobs)
    // is redrawn only when something changes it (a knob turned, a click, a resize).
    mutable int offTick = 0;
    RectangleList<int> liveRegions() const
    {
        RectangleList<int> r;
        if (! expanded) { r.add (getLocalBounds()); return r; }
        auto add = [&r] (Rectangle<float> a) { r.add (a.getSmallestIntegerContainer()); };
        if (anim == 2)
        {   // Off: only the meters move
            add (rc (1120, 560, 280, 130));
            add (vuFace.getUnion (Rectangle<float> (vuPivot, vuPivot).expanded (8)));
            for (auto m : { inL, inR, outL, outR }) add (m.expanded (3));
            if (offTick++ % 15 == 0) add (autoPill().expanded (4));   // the auto-gain pill twice a second (it sits apart, at the top)
            return r;
        }
        add (rc (470, 70, 470, 60));                                              // stars
        add (Rectangle<float> (706.0f - 195.0f, 40.0f, 390.0f, 400.0f));          // the column of light
        add (Rectangle<float> (310, 310).withCentre (outC));                      // center knob, its halo, the rings
        add (eqScreen); add (specScreen); add (scopeScreen); add (transScreen); add (limScreen);
        add (vuFace.getUnion (Rectangle<float> (vuPivot, vuPivot).expanded (8)));
        for (auto m : { inL, inR, outL, outR }) add (m.expanded (3));
        add (autoPill().expanded (4));
        return r;
    }
    bool visible (Graphics& g, Rectangle<float> a) const { return g.clipRegionIntersects (a.getSmallestIntegerContainer()); }

    // per-section timing for the frame-cost check (OMEGA_PROF=1): what each part of a frame costs
    std::array<double, 16> profMs {}; int profFrames = 0;
    template <typename F> void timed (int i, F&& f)
    {
        static const bool on = std::getenv ("OMEGA_PROF") != nullptr;
        if (! on) { f(); return; }
        const auto t0 = std::chrono::steady_clock::now(); f();
        profMs[(size_t) i] += std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
    }

    void paintExpanded (Graphics& g)
    {
        ++profFrames;
        if (anim != 2 && audioMotionTicks > 0 && ! bypassed && visible (g, rc (470, 70, 470, 60)))  timed (0, [&] { drawStars (g, rc (470, 70, 470, 60)); });
        if (anim != 2 && audioMotionTicks > 0 && visible (g, rc (511, 40, 390, 465))) timed (1, [&] { heaven.draw (g, { 706.0f, 70.0f, 425.0f, 130.0f, 1.0f, outC, 70.0f }, bypassed); });
        if (visible (g, rc (0, 0, 1408, 64)))     timed (2, [&] { paintTopBar (g); });
        if (visible (g, rc (20, 90, 440, 280)))   timed (3, [&] { paintEq (g); });
        if (visible (g, specScreen))             timed (4, [&] { paintSpectrum (g); });
        if (visible (g, scopeScreen))            timed (5, [&] { paintScope (g); });
        if (visible (g, transScreen))            timed (6, [&] { paintTransient (g); });
        if (visible (g, rc (1120, 560, 280, 130))) timed (7, [&] { paintLimiter (g); });
        if (visible (g, vuFace.getUnion (Rectangle<float> (vuPivot, vuPivot).expanded (8)))) timed (8, [&] { paintVu (g); });
        if (visible (g, Rectangle<float> (310, 310).withCentre (outC))) timed (9, [&] { paintOutput (g); });
        timed (10, [&] { drawMeter (g, inL, inPk, inHold, 30);  drawMeter (g, inR, inPk, inHold, 30);
                         drawMeter (g, outL, outPk, outHold, 30); drawMeter (g, outR, outPk, outHold, 30); });

        timed (12, [&] {
        for (auto& k : knobs)
            if (! k->spec.well.isEmpty() && visible (g, k->spec.well))
                wellText (g, k->spec.well, valueText (*k));
        });
        if (bypassed)
        {
            g.setColour (Colour (0x5a000000));
            g.fillRect (rc (470, 80, 470, 330));
            g.setColour (col::warn);
            g.setFont (serif (15.0f).withExtraKerningFactor (0.25f));
            g.drawText ("BYPASSED", rc (556, 330, 300, 20), Justification::centred);
        }
    }

    String valueText (const Knob& k) const
    {
        const String id (k.spec.id);
        if (id == "input") return autoOn ? String ("AUTO") : String (-param ("input"), 1) + " dB";
        if (id == "swap")  return param ("swap") > 0.5f ? "ON" : "OFF";
        if (id == "output") return "OUT " + String (param ("output"), 1) + " dB";
        if (auto* prm = proc.apvts.getParameter (id)) return prm->getCurrentValueAsText();
        return {};
    }

    // Text that changes only now and then (values, readouts) is rendered once into an image and blitted: drawing
    // glyphs through the window's scale costs far more than a small blit. Kept per string; cleared when it grows.
    std::map<String, Image> textCache;
    void cachedText (Graphics& g, const String& text, Rectangle<float> r, const Font& f, Colour c, bool fitted)
    {
        const float phys = jmax (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
        const String key = text + "|" + r.toString() + "|" + String (f.getHeight()) + (f.isBold() ? "b" : "") + "|" + c.toString() + "|" + String (phys, 2) + (fitted ? "f" : "");
        auto it = textCache.find (key);
        if (it == textCache.end())
        {
            if (textCache.size() > 256) textCache.clear();
            Image im (Image::ARGB, jmax (1, roundToInt (r.getWidth() * phys)), jmax (1, roundToInt (r.getHeight() * phys)), true);
            {
                Graphics t (im); t.addTransform (AffineTransform::scale (phys));
                t.setColour (c); t.setFont (f);
                const auto lr = Rectangle<float> (r.getWidth(), r.getHeight());
                if (fitted) t.drawFittedText (text, lr.toNearestInt(), Justification::centred, 1, 0.8f);
                else        t.drawText (text, lr, Justification::centred);
            }
            it = textCache.emplace (key, im).first;
        }
        g.setOpacity (1.0f);
        g.drawImage (it->second, r);
    }

    void wellText (Graphics& g, Rectangle<float> r, const String& text)
    {
        cachedText (g, text, r.toNearestInt().toFloat(), sans (jmin (11.0f, r.getHeight() * 0.68f), true), Colours::white, true);
    }

    void pill (Graphics& g, Rectangle<float> r, const String& text)
    {
        g.setColour (Colour (0xff03060c));
        g.fillRoundedRectangle (r, r.getHeight() * 0.32f);
        g.setColour (Colour (0x40b0c4e8));
        g.drawRoundedRectangle (r.reduced (0.5f), r.getHeight() * 0.32f, 1.0f);
        cachedText (g, text, r, sans (r.getHeight() * 0.56f, true), Colours::white, false);
    }

    void paintTopBar (Graphics& g)
    {
        // compact-view button
        {
            const auto r = viewBtn();
            g.setColour (Colour (0xe6030509)); g.fillEllipse (r);
            g.setColour (col::gold.withAlpha (hover == "view" ? 1.0f : 0.65f)); g.drawEllipse (r.reduced (0.5f), 1.2f);
            Path arrow; arrow.addTriangle (r.getCentreX() + 4, r.getCentreY() - 6, r.getCentreX() + 4, r.getCentreY() + 6, r.getCentreX() - 5, r.getCentreY());
            g.setColour (col::gold); g.fillPath (arrow);
        }
        // preset box
        g.setColour (col::goldHi);
        Path star; star.addStar ({ 66, 30 }, 4, 1.8f, 6.0f);
        g.fillPath (star);
        g.setColour (Colours::white);
        g.setFont (sans (12.5f));
        g.drawText (presetName(), rc (78, 16, 126, 28), Justification::centredLeft);
        g.setFont (sans (14.0f, true));
        g.setColour (Colours::white.withAlpha (hover == "prev" ? 1.0f : 0.7f));
        g.drawText ("<", prevBtn(), Justification::centred);
        g.setColour (Colours::white.withAlpha (hover == "next" ? 1.0f : 0.7f));
        g.drawText (">", nextBtn(), Justification::centred);
        for (auto* h : { "save", "load" })
            if (hover == h)
            {
                g.setColour (col::gold.withAlpha (0.8f));
                g.drawRoundedRectangle ((String (h) == "save" ? saveBtn() : loadBtn()).reduced (0.5f), 6, 1.2f);
            }
        // MASTER / LIMITER / BYPASS
        const int mode = roundToInt (param ("mode"));
        const char* segs[] = { "MASTER", "LIMITER", "BYPASS" };
        for (int i = 0; i < 3; ++i)
        {
            const auto r = segBtn (i).reduced (2, 0);
            const bool on = i == 2 ? bypassed : (! bypassed && mode == i);
            if (on)
            {
                ColourGradient gg (Colour (0xff2a1d08), r.getX(), r.getY(), Colour (0xff120c04), r.getX(), r.getBottom(), false);
                g.setGradientFill (gg);
                g.fillRoundedRectangle (r, 6);
                ColourGradient edge (col::goldHi, r.getX(), r.getY(), col::goldDeep, r.getRight(), r.getBottom(), false);
                g.setGradientFill (edge);
                g.drawRoundedRectangle (r.reduced (0.5f), 6, 1.4f);
            }
            else
            {
                g.setColour (Colour (0xe6030509));
                g.fillRoundedRectangle (r, 6);
                g.setColour (Colour (hover == "seg" + String (i) ? 0xb0d0d8ea : 0x60a0a8ba));
                g.drawRoundedRectangle (r.reduced (0.5f), 6, 1.0f);
            }
            g.setColour (on ? col::gold : Colour (0xffd4dae6));
            g.setFont (sans (12.5f, true).withExtraKerningFactor (0.06f));
            g.drawText (segs[i], r, Justification::centred);
        }
        // settings
        {
            const auto r = gearBtn();
            g.setColour (Colour (0xe6030509)); g.fillEllipse (r);
            g.setColour (Colour (hover == "gear" ? 0xffe6c27a : 0xff8c94a4)); g.drawEllipse (r.reduced (0.5f), 1.2f);
            const auto c = r.getCentre();
            Path gear;
            for (int i = 0; i < 8; ++i)
            {
                const float a = (float) i * MathConstants<float>::twoPi / 8.0f;
                gear.addRectangle (Rectangle<float> (3.6f, 4.5f).withCentre ({ 0, -8.0f }));
                gear.applyTransform (AffineTransform::rotation (MathConstants<float>::twoPi / 8.0f));
                ignoreUnused (a);
            }
            gear.addEllipse (-6.8f, -6.8f, 13.6f, 13.6f);
            gear.applyTransform (AffineTransform::translation (c));
            g.setColour (Colours::white); g.fillPath (gear);
            g.setColour (Colour (0xff03050a)); g.fillEllipse (Rectangle<float> (5.5f, 5.5f).withCentre (c));
        }
        paintAutoPill (g, autoPill(), 12.0f);
    }

    void paintAutoPill (Graphics& g, Rectangle<float> r, float fontH)
    {
        const bool on = autoOn && ! bypassed;
        g.setColour (Colour (0xe6030509));
        g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
        ColourGradient edge (on ? col::goldHi : Colour (0xff6d7890), r.getX(), r.getY(), on ? col::goldDeep : Colour (0xff3a4255), r.getRight(), r.getBottom(), false);
        g.setGradientFill (edge);
        g.drawRoundedRectangle (r.reduced (0.5f), r.getHeight() * 0.5f, hover == "auto" ? 1.8f : 1.2f);
        const Colour dot = ! on ? Colour (0xff59627a) : budget ? col::warn : state == 2 ? Colour (0xff59d0ff) : col::gold;
        const float pulse = on && state < 2 ? 0.6f + 0.4f * (float) std::sin (t * 6.0) : 1.0f;
        const auto dc = Point<float> (r.getX() + r.getHeight() * 0.55f, r.getCentreY());
        g.setColour (dot.withAlpha (0.3f * pulse));
        g.fillEllipse (Rectangle<float> (12, 12).withCentre (dc));
        g.setColour (dot.withAlpha (pulse));
        g.fillEllipse (Rectangle<float> (6, 6).withCentre (dc));
        g.setColour (on ? col::gold : Colour (0xffaab3c6));
        g.setFont (sans (fontH, true).withExtraKerningFactor (0.06f));
        g.drawText ("AUTO", r.withTrimmedLeft (r.getHeight() * 0.9f).withTrimmedRight (6), Justification::centred);
    }

    float eqY (float db) const { return eqPlot.getCentreY() - db * eqPlot.getHeight() / 30.0f; }
    float specY (float db) const { return specPlot.getY() + (-db / 66.0f) * specPlot.getHeight(); }

    void paintEq (Graphics& g)
    {
        if (eqDirty)
        {
            eqDirty = false;
            const double fs = 48000.0;
            omega::Biquad f[7];
            const bool eqOn = param ("eqOn") > 0.5f;
            for (int k = 0; k < 4; ++k)
                omega::designEq (f[k], (omega::EqBand) k, eqOn ? param (eqGainId[k]) : 0.0f, fs, param (eqFreqId[k]), eqQId[k] ? param (eqQId[k]) : 0.0f);
            const float tone = param ("tone") / 100.0f;
            omega::designEq (f[4], omega::EqBand::toneLow, -3.0 * tone, fs);
            omega::designEq (f[5], omega::EqBand::toneHigh, 3.0 * tone, fs);
            omega::designEq (f[6], omega::EqBand::clarity, 4.0 * param ("clarity") / 100.0f, fs);
            for (int i = 0; i < eqN; ++i)
            {
                const double hz = 20.0 * std::pow (1000.0, (double) i / (eqN - 1));
                double db = 0;
                for (auto& b : f) db += omega::biquadDb (b, hz, fs);
                eqCurve[(size_t) i] = (float) db;
            }
        }
        Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (eqPlot.expanded (0, 2).toNearestInt());
        // live spectrum of the output (after the EQ) behind the curve, so every knob move shows in the music
        {
            Path area;
            const float bw = eqPlot.getWidth() / (float) nBars;
            auto yOf = [this] (float db) { return eqPlot.getY() + eqPlot.getHeight() * jlimit (0.0f, 1.0f, -db / 66.0f); };
            area.startNewSubPath (eqPlot.getX(), eqPlot.getBottom() + 2);
            Path top;
            for (int b = 0; b < nBars; ++b)
            {
                // light smoothing across neighbours so it reads as a shape, not bars
                float v = 0, w = 0;
                for (int j = -2; j <= 2; ++j)
                    if (b + j >= 0 && b + j < nBars) { const float k = 3.0f - (float) std::abs (j); v += bars[(size_t) (b + j)] * k; w += k; }
                const float x = eqPlot.getX() + bw * ((float) b + 0.5f), y = yOf (v / w);
                area.lineTo (x, y);
                if (b == 0) top.startNewSubPath (x, y); else top.lineTo (x, y);
            }
            area.lineTo (eqPlot.getRight(), eqPlot.getBottom() + 2);
            area.closeSubPath();
            const float a = bypassed ? 0.4f : 1.0f;
            ColourGradient sg (Colour (0x483a8dff).withMultipliedAlpha (a), 0, eqPlot.getY() + eqPlot.getHeight() * 0.25f, Colour (0x063a6dff), 0, eqPlot.getBottom(), false);
            g.setGradientFill (sg);
            g.fillPath (area);
            g.setColour (Colour (0x709fc8ff).withMultipliedAlpha (a));
            g.strokePath (top, PathStrokeType (0.9f));
        }
        Path p;
        for (int i = 0; i < eqN; ++i)
        {
            const double hz = 20.0 * std::pow (1000.0, (double) i / (eqN - 1));
            const float x = logX (hz, eqPlot), y = eqY (jlimit (-15.0f, 15.0f, eqCurve[(size_t) i]));
            if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        Path fill (p);
        fill.lineTo (eqPlot.getRight(), eqY (0)); fill.lineTo (eqPlot.getX(), eqY (0)); fill.closeSubPath();
        ColourGradient fg (Colour (0x552f8dff), eqPlot.getX(), 0, Colour (0x55ffb347), eqPlot.getRight(), 0, false);
        g.setGradientFill (fg);
        g.fillPath (fill);
        ColourGradient lg (Colour (0xff5fb4ff), eqPlot.getX(), 0, Colour (0xffffc35c), eqPlot.getRight(), 0, false);
        lg.addColour (0.45, Colour (0xffc9e6ff));
        g.setGradientFill (lg);
        g.strokePath (p, PathStrokeType (2.0f));
        for (int k = 0; k < 4; ++k)
        {
            const auto pt = eqNodePos (k);
            const bool hot = dragBand == k || hover == "eqn" + String (k);
            const Colour c = k < 2 ? Colour (0xff7cc4ff) : Colour (0xffffd27a);
            g.setColour (c.withAlpha (hot ? 0.45f : 0.3f)); g.fillEllipse (Rectangle<float> (hot ? 16.0f : 12.0f, hot ? 16.0f : 12.0f).withCentre (pt));
            g.setColour (c); g.fillEllipse (Rectangle<float> (hot ? 8.0f : 6.0f, hot ? 8.0f : 6.0f).withCentre (pt));
            if (hot)
            {
                const float hzv = param (eqFreqId[k]);
                String txt = (hzv >= 1000 ? String (hzv / 1000.0f, 2) + " kHz" : String (roundToInt (hzv)) + " Hz") + "   "
                           + (param (eqGainId[k]) > 0.04f ? "+" : "") + String (param (eqGainId[k]), 1) + " dB";
                if (eqQId[k] != nullptr) txt << "   Q " << String (param (eqQId[k]), 2);
                const auto box = Rectangle<float> (128, 14).withCentre ({ jlimit (eqPlot.getX() + 64, eqPlot.getRight() - 64, pt.x), pt.y < eqPlot.getCentreY() ? pt.y + 16 : pt.y - 16 });
                g.setColour (Colour (0xd0040810)); g.fillRoundedRectangle (box, 4);
                g.setColour (Colours::white); g.setFont (sans (9.0f, true));
                g.drawText (txt, box, Justification::centred);
            }
        }
    }

    // parametric EQ dots: drag = frequency + gain, wheel = Q (mid and high), double-click = reset
    Point<float> eqNodePos (int k) const
    {
        return { logX (param (eqFreqId[k]), eqPlot), eqY (jlimit (-12.0f, 12.0f, param (eqGainId[k]))) };
    }
    int eqNodeAt (Point<float> p) const
    {
        if (! expanded) return -1;
        int best = -1; float bd = 11.0f;
        for (int k = 0; k < 4; ++k) { const float d = eqNodePos (k).getDistanceFrom (p); if (d < bd) { bd = d; best = k; } }
        return best;
    }
    void setPlain (const char* id, float plain)
    {
        if (auto* prm = proc.apvts.getParameter (id)) prm->setValueNotifyingHost (prm->convertTo0to1 (plain));
    }
    void mouseDown (const MouseEvent& e) override
    {
        dragBand = eqNodeAt (e.position);
        if (dragBand < 0) return;
        for (auto* id : { eqGainId[dragBand], eqFreqId[dragBand] }) if (auto* prm = proc.apvts.getParameter (id)) prm->beginChangeGesture();
    }
    void mouseDrag (const MouseEvent& e) override
    {
        if (dragBand < 0) return;
        const float x = jlimit (eqPlot.getX(), eqPlot.getRight(), e.position.x);
        const float hz = 20.0f * std::pow (1000.0f, (x - eqPlot.getX()) / eqPlot.getWidth());
        setPlain (eqFreqId[dragBand], hz);
        setPlain (eqGainId[dragBand], jlimit (-12.0f, 12.0f, (eqPlot.getCentreY() - e.position.y) * 30.0f / eqPlot.getHeight()));
        repaint();
    }
    void mouseDoubleClick (const MouseEvent& e) override
    {
        const int k = eqNodeAt (e.position);
        if (k < 0) return;
        for (auto* id : { eqGainId[k], eqFreqId[k], eqQId[k] })
            if (id != nullptr) if (auto* prm = proc.apvts.getParameter (id)) { prm->beginChangeGesture(); prm->setValueNotifyingHost (prm->getDefaultValue()); prm->endChangeGesture(); }
    }
    void mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w) override
    {
        const int k = eqNodeAt (e.position);
        if (k < 0 || eqQId[k] == nullptr) return;
        if (auto* prm = proc.apvts.getParameter (eqQId[k]))
        {
            const float q = param (eqQId[k]) * std::exp ((w.isReversed ? -w.deltaY : w.deltaY) * 1.2f);
            prm->beginChangeGesture(); setPlain (eqQId[k], jlimit (0.3f, 4.0f, q)); prm->endChangeGesture();
        }
    }

    // Bars drawn as one clipped blit of a pre-rendered full-height image (two per display), not a gradient per bar.
    Image specHalo, specCore, limBars; float barsPhys = 0;
    void buildBarImages (float phys)
    {
        barsPhys = phys;
        auto make = [phys] (Rectangle<float> area, auto&& paintFn)
        {
            Image im (Image::ARGB, jmax (1, roundToInt (area.getWidth() * phys)), jmax (1, roundToInt (area.getHeight() * phys)), true, SoftwareImageType());
            Graphics g (im); g.addTransform (AffineTransform::translation (-area.getX(), -area.getY()).scaled (phys));
            paintFn (g);
            return im;
        };
        const float bw = specPlot.getWidth() / (float) nBars;
        specHalo = make (specPlot, [&] (Graphics& g)
        {
            for (int b = 0; b < nBars; ++b)
            {
                const Colour c = Colour (0xff2b8cff).interpolatedWith (Colour (0xffb05cff), jlimit (0.0f, 1.0f, ((float) b / nBars - 0.45f) / 0.55f));
                g.setColour (c.withAlpha (0.22f));
                g.fillRect (specPlot.getX() + bw * (float) b, specPlot.getY(), bw, specPlot.getHeight());
            }
        });
        specCore = make (specPlot, [&] (Graphics& g)
        {
            for (int b = 0; b < nBars; ++b)
            {
                const Colour c = Colour (0xff2b8cff).interpolatedWith (Colour (0xffb05cff), jlimit (0.0f, 1.0f, ((float) b / nBars - 0.45f) / 0.55f));
                ColourGradient bg (c.brighter (0.6f), 0, specPlot.getY(), c.withAlpha (0.35f), 0, specPlot.getBottom(), false);
                g.setGradientFill (bg);
                g.fillRect (specPlot.getX() + bw * (float) b, specPlot.getY(), bw, specPlot.getHeight());
            }
        });
        const auto r = limScreen.reduced (2);
        limBars = make (r, [&] (Graphics& g)
        {
            ColourGradient bg (Colour (0xff6cc6ff), 0, r.getY(), Colour (0x301f6fd0), 0, r.getBottom(), false);
            g.setGradientFill (bg);
            g.fillRect (r);
        });
    }

    // premultiplied "over" of one pre-rendered pixel onto the frame's pixel
    static inline void over (PixelARGB& d, const PixelARGB& sp) noexcept
    {
        const int ia = 255 - sp.getAlpha();
        if (ia == 255) return;
        d.setARGB ((uint8_t) (sp.getAlpha() + d.getAlpha() * ia / 255), (uint8_t) (sp.getRed() + d.getRed() * ia / 255),
                   (uint8_t) (sp.getGreen() + d.getGreen() * ia / 255), (uint8_t) (sp.getBlue() + d.getBlue() * ia / 255));
    }
    Image specFrame, limFrame;

    void paintSpectrum (Graphics& g)
    {
        const float phys = g.getInternalContext().getPhysicalPixelScaleFactor();
        if (std::abs (phys - barsPhys) > 0.01f || ! specHalo.isValid()) buildBarImages (phys);
        const int W = specHalo.getWidth(), H = specHalo.getHeight();
        if (specFrame.getWidth() != W || specFrame.getHeight() != H) specFrame = Image (Image::ARGB, W, H, true, SoftwareImageType());
        else specFrame.clear (specFrame.getBounds());
        Path top;
        {
            Image::BitmapData dst (specFrame, Image::BitmapData::readWrite), hb (specHalo, Image::BitmapData::readOnly), cb (specCore, Image::BitmapData::readOnly);
            const float bw = specPlot.getWidth() / (float) nBars, k = (float) W / specPlot.getWidth();
            for (int b = 0; b < nBars; ++b)
            {
                const float y = jmin (specPlot.getBottom(), specY (bars[(size_t) b]));
                const float cx = specPlot.getX() + bw * (float) b + bw * 0.5f;
                if (b == 0) top.startNewSubPath (cx, y); else top.lineTo (cx, y);
                const int py = jlimit (0, H, (int) ((y - specPlot.getY()) * k));
                const float lx = (cx - specPlot.getX()) * k;
                const int h0 = jmax (0, (int) (lx - bw * 0.9f * k)), h1 = jmin (W - 1, (int) (lx + bw * 0.9f * k));
                const int c0 = jmax (0, (int) (lx - bw * 0.3f * k)), c1 = jmin (W - 1, (int) std::ceil (lx + bw * 0.3f * k));
                for (int row = py; row < H; ++row)
                {
                    auto* d = reinterpret_cast<PixelARGB*> (dst.getLinePointer (row));
                    auto* hs = reinterpret_cast<const PixelARGB*> (hb.getLinePointer (row));
                    auto* cs = reinterpret_cast<const PixelARGB*> (cb.getLinePointer (row));
                    for (int x = h0; x <= h1; ++x) over (d[x], hs[x]);
                    for (int x = c0; x <= c1; ++x) over (d[x], cs[x]);
                }
            }
        }
        Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (specPlot.toNearestInt());
        g.setOpacity (1.0f);
        Path ghost;
        const auto step = specPlot.getWidth() / (float) nBars;
        for (int k = 0; k < nBars; ++k)
        {
            const auto x = specPlot.getX() + step * ((float) k + 0.5f);
            const auto y = jmin (specPlot.getBottom(), specY (ghostBars[(size_t) k]));
            if (k == 0) ghost.startNewSubPath (x, y); else ghost.lineTo (x, y);
        }
        g.setColour (Colour (0x408ea6d8));
        g.strokePath (ghost, PathStrokeType (1.15f));
        g.drawImage (specFrame, specPlot);
        g.setColour (Colour (0x50d8ecff));
        g.strokePath (top, PathStrokeType (0.7f));
    }

    void paintScope (Graphics& g)
    {
        float pk = 1e-4f;
        for (auto& s : scope) pk = jmax (pk, std::abs (s.first), std::abs (s.second));
        scopeGain += ((0.9f / pk) - scopeGain) * (0.9f / pk < scopeGain ? 0.5f : 0.08f);
        const float k = scopeRad * scopeGain * 0.7071f;
        drawGlow (g, scopeC, scopeRad * 0.8f, 0.55f * glowAmount());
        // the newest 512 pairs as glowing dots (filled, no self-intersecting stroke: a third of the cost)
        Path halo, core;
        for (int i = scopeN / 2; i < scopeN; ++i)
        {
            const auto& s = scope[(size_t) ((scopePos + i) % scopeN)];
            auto pt = Point<float> (scopeC.x + (s.second - s.first) * k, scopeC.y - (s.first + s.second) * k);
            if (scopeC.getDistanceFrom (pt) > scopeRad) pt = scopeC + (pt - scopeC) * (scopeRad / scopeC.getDistanceFrom (pt));
            if ((i & 1) == 0) halo.addRectangle (pt.x - 1.1f, pt.y - 1.1f, 2.2f, 2.2f);
            core.addRectangle (pt.x - 0.45f, pt.y - 0.45f, 0.9f, 0.9f);
        }
        const float a = bypassed ? 0.4f : 1.0f;
        g.setColour (Colour (0xff2f8dff).withAlpha (0.22f * a));
        g.fillPath (halo);
        g.setColour (Colour (0xffbfe6ff).withAlpha (0.6f * a));
        g.fillPath (core);
    }

    void paintTransient (Graphics& g)
    {
        Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (transScreen.reduced (1).toNearestInt());
        const auto r = transScreen.reduced (3);
        auto line = [&] (const std::array<float, histN>& h, Colour c, bool fill)
        {
            Path p;
            for (int i = 0; i < histN; ++i)
            {
                const float v = h[(size_t) ((hHead + i) % histN)];
                const float x = r.getX() + r.getWidth() * (float) i / (float) (histN - 1);
                const float y = r.getBottom() - r.getHeight() * jlimit (0.0f, 1.0f, (v + 48.0f) / 48.0f);
                if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
            }
            if (fill)
            {
                Path f (p); f.lineTo (r.getRight(), r.getBottom()); f.lineTo (r.getX(), r.getBottom()); f.closeSubPath();
                ColourGradient cg (c.withAlpha (0.45f), 0, r.getY(), c.withAlpha (0.05f), 0, r.getBottom(), false);
                g.setGradientFill (cg); g.fillPath (f);
            }
            g.setColour (c.withAlpha (0.3f));
            g.strokePath (p, PathStrokeType (4.0f));
            g.setColour (c.brighter (0.5f));
            g.strokePath (p, PathStrokeType (1.5f));
        };
        std::array<float, histN> sm {};
        for (int i = 0; i < histN; ++i)
        {
            float acc = 0; int n = 0;
            for (int j = -4; j <= 4; ++j)
                if (i + j >= 0 && i + j < histN) { acc += hIn[(size_t) ((hHead + i + j) % histN)]; ++n; }
            sm[(size_t) ((hHead + i) % histN)] = acc / (float) n;
        }
        // the shaper's hit envelope, shaped by ATTACK and SUSTAIN (as in the mockup), over the live level
        {
            const float atk = param ("trAttack") / 100.0f, sus = param ("trSustain") / 100.0f;
            const float peak = 0.62f + 0.3f * atk, tail = jlimit (0.05f, 0.9f, 0.32f + 0.3f * sus);
            Path env;
            const int n = 90;
            for (int i = 0; i <= n; ++i)
            {
                const float u = (float) i / (float) n;
                float v;
                if (u < 0.62f) { const float q = u / 0.62f; v = 0.12f + (peak - 0.12f) * std::pow (q, 2.2f - 1.2f * atk); }
                else           { const float q = (u - 0.62f) / 0.38f; v = tail * peak + (peak - tail * peak) * std::exp (-q * (3.5f - 2.5f * sus)); }
                const float x = r.getX() + r.getWidth() * u, y = r.getBottom() - r.getHeight() * 0.92f * v;
                if (i == 0) env.startNewSubPath (x, y); else env.lineTo (x, y);
            }
            Path fill (env); fill.lineTo (r.getRight(), r.getBottom()); fill.lineTo (r.getX(), r.getBottom()); fill.closeSubPath();
            ColourGradient cg (Colour (0xd03a9bff), 0, r.getY() + r.getHeight() * 0.3f, Colour (0x203a9bff), 0, r.getBottom(), false);
            g.setGradientFill (cg); g.fillPath (fill);
            g.setColour (Colour (0x803a9bff)); g.strokePath (env, PathStrokeType (5.0f));
            g.setColour (Colour (0xff8fd0ff)); g.strokePath (env, PathStrokeType (1.6f));
        }
        line (sm, Colour (0x803a9bff), false);
    }

    void paintLimiter (Graphics& g)
    {
        {
            Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (limScreen.reduced (1).toNearestInt());
            const auto r = limScreen.reduced (2);
            const float bw = r.getWidth() / (float) histN;
            {
                const float phys = g.getInternalContext().getPhysicalPixelScaleFactor();
                if (std::abs (phys - barsPhys) > 0.01f) buildBarImages (phys);
                // the history columns written straight into a frame image from the pre-rendered gradient (one blit)
                const int W = limBars.getWidth(), H = limBars.getHeight();
                if (limFrame.getWidth() != W || limFrame.getHeight() != H) limFrame = Image (Image::ARGB, W, H, true, SoftwareImageType());
                else limFrame.clear (limFrame.getBounds());
                {
                    Image::BitmapData dst (limFrame, Image::BitmapData::writeOnly), src (limBars, Image::BitmapData::readOnly);
                    for (int x = 0; x < W; ++x)
                    {
                        const int i = jlimit (0, histN - 1, (int) ((float) x / (float) W * (float) histN));
                        const float v = hOut[(size_t) ((hHead + i) % histN)];
                        const int top = H - jlimit (0, H, roundToInt ((float) H * jlimit (0.0f, 1.0f, (v + 36.0f) / 36.0f)));
                        for (int y = top; y < H; ++y)
                            *reinterpret_cast<PixelARGB*> (dst.getPixelPointer (x, y)) = *reinterpret_cast<const PixelARGB*> (src.getPixelPointer (x, y));
                    }
                }
                g.setOpacity (1.0f);
                g.drawImage (limFrame, r);
            }
            Path gr;
            for (int i = 0; i < histN; ++i)
            {
                const float v = hGr[(size_t) ((hHead + i) % histN)];
                const float x = r.getX() + bw * ((float) i + 0.5f);
                const float y = r.getY() + 2 + (r.getHeight() - 4) * jlimit (0.0f, 1.0f, v / 12.0f);
                if (i == 0) gr.startNewSubPath (x, y); else gr.lineTo (x, y);
            }
            g.setColour (col::gold.withAlpha (0.75f));
            g.strokePath (gr, PathStrokeType (1.0f));
            g.setColour (col::goldHi);
            g.fillRect (r.getRight() - 6.0f, r.getY() + 2, 1.6f, r.getHeight() - 4);
            g.setColour (Colours::white);
            g.setFont (sans (9.0f, true));
            g.drawText ((st <= -69 ? String ("--") : String (st, 1)) + " LUFS", rc (r.getX() + 4, r.getBottom() - 13, 70, 11), Justification::centredLeft);
            g.setColour (col::gold);
            g.drawText ("GR " + String (-grDb, 1) + " dB", rc (r.getRight() - 80, r.getBottom() - 13, 70, 11), Justification::centredRight);
        }
        // module power buttons
        for (int i = 0; i < 5; ++i)
        {
            const bool pon = param (powerSpecs[i].id) > 0.5f;
            const auto r = powerBtn (i);
            const auto c = r.getCentre();
            const float rad = r.getWidth() * 0.5f;
            if (pon) { g.setColour (Colour (0x305fd0ff)); g.fillEllipse (r.expanded (3)); }
            g.setColour (Colour (0xe6050912)); g.fillEllipse (r);
            g.setColour (pon ? Colour (0xff6fd4ff) : Colour (0xff5a6274));
            g.drawEllipse (r.reduced (0.6f), 1.0f);
            Path icon;
            icon.addCentredArc (c.x, c.y, rad * 0.48f, rad * 0.48f, 0.0f, 0.65f, MathConstants<float>::twoPi - 0.65f, true);
            g.setColour (pon ? Colours::white : Colour (0xff7a8396));
            g.strokePath (icon, PathStrokeType (1.4f, PathStrokeType::curved, PathStrokeType::rounded));
            g.drawLine (c.x, c.y - rad * 0.62f, c.x, c.y - rad * 0.05f, 1.4f);
        }
        // ON switch on the painted LED and button
        const bool on = param ("limOn") > 0.5f;
        const auto led = rc (1334, 593, 21, 7);
        g.setColour (on ? Colour (0xff5fd0ff) : Colour (0xff1a2436)); g.fillRoundedRectangle (led, 3.5f);
        if (on) { g.setColour (Colour (0x405fd0ff)); g.fillRoundedRectangle (led.expanded (4), 7); }
        const auto bc = Point<float> (1345.7f, 624);
        ColourGradient face (on ? Colour (0xff2a7fe0) : Colour (0xff1b2333), bc.x, bc.y - 10, on ? Colour (0xff0b2a60) : Colour (0xff090c13), bc.x, bc.y + 10, false);
        g.setGradientFill (face); g.fillEllipse (Rectangle<float> (19, 19).withCentre (bc));
        g.setColour (on ? Colours::white : Colour (0xff8a93a6));
        g.setFont (sans (9.5f, true));
        g.drawText (on ? "ON" : "OFF", rc (1326, 640, 40, 12), Justification::centred);
    }

    void paintVu (Graphics& g)
    {
        {
            const float a = vuA0 + (vuA1 - vuA0) * jlimit (0.0f, 1.0f, vu);
            Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (vuFace.reduced (1).toNearestInt());
            g.setColour (Colour (0x40000000));
            g.drawLine (Line<float> (vuPivot.translated (1.5f, 1.5f), vuPivot.getPointOnCircumference (vuRadius + 5, a).translated (1.5f, 1.5f)), 1.6f);
            g.setColour (Colour (0xff1a1008));
            g.drawLine (Line<float> (vuPivot, vuPivot.getPointOnCircumference (vuRadius + 5, a)), 1.4f);
        }
        const int type = roundToInt (param ("satType"));
        const char* names[] = { "TUBE", "TAPE", "TRANSFORM" };
        g.setFont (serif (11.0f, false).withExtraKerningFactor (0.08f));
        for (int i = 0; i < 3; ++i)
        {
            g.setColour (i == type ? col::goldHi : Colour (hover == "sat" + String (i) ? 0xffc9cfdb : 0xff7e8696));
            g.drawText (names[i], satBtn (i), Justification::centred);
        }
        for (float x : { 1170.0f, 1226.0f })
        {
            g.setColour (col::gold.withAlpha (0.8f));
            g.fillEllipse (Rectangle<float> (3.5f, 3.5f).withCentre ({ x, 529 }));
        }
    }

    void paintOutput (Graphics& g)
    {
        // Keep the engraved face and value; no expanding or glowing ring.
        cachedText (g, String (roundToInt (param ("glory"))) + " %", rc (660, 597, 88, 26), sans (16.0f, true), Colours::white, false);
    }

    void drawMeter (Graphics& g, Rectangle<float> r, float db, float hold, int segs)
    {
        const float segH = r.getHeight() / (float) segs;
        const float lvl = jlimit (0.0f, 1.0f, (db + 48.0f) / 48.0f);
        for (int i = 0; i < segs; ++i)
        {
            const float f = (float) (i + 1) / (float) segs;
            const auto seg = Rectangle<float> (r.getX(), r.getBottom() - (float) (i + 1) * segH + 0.8f, r.getWidth(), segH - 1.6f);
            const Colour c = f > 0.62f ? Colour (0xfff2b84b) : Colour (0xff22c4ff);
            g.setColour (f <= lvl ? c : c.withAlpha (0.08f));
            g.fillRect (seg);
        }
        if (hold > -47.0f)
        {
            const float hy = r.getBottom() - r.getHeight() * jlimit (0.0f, 1.0f, (hold + 48.0f) / 48.0f);
            g.setColour (Colours::white);
            g.fillRect (r.getX(), hy - 1.0f, r.getWidth(), 1.6f);
        }
    }

    //==========================================================================
    void paintCompact (Graphics& g)
    {
        const float ga = glowAmount();
        juce::ignoreUnused (ga);
        if (anim != 2 && audioMotionTicks > 0) heaven.draw (g, { 640.0f, 40.0f, 205.0f, 70.0f, 0.5f, { 640.0f, 132.0f }, 40.0f }, bypassed);
        drawMeter (g, cInL, inPk, inHold, 28);  drawMeter (g, cInR, inPk, inHold, 28);
        drawMeter (g, cOutL, outPk, outHold, 28); drawMeter (g, cOutR, outPk, outHold, 28);
        for (auto& k : knobs)
            if (k->s.isMouseOverOrDragging())
                pill (g, Rectangle<float> (70, 18).withCentre ({ k->spec.cx, 207 }), valueText (*k));
        paintAutoPill (g, autoPill(), 11.0f);
        for (auto* h : { "view", "gear" })
        {
            const auto r = String (h) == "view" ? viewBtn() : gearBtn();
            g.setColour (Colour (0xd004070d)); g.fillRoundedRectangle (r, 11);
            g.setColour (col::gold.withAlpha (hover == h ? 1.0f : 0.6f)); g.drawRoundedRectangle (r.reduced (0.5f), 11, 1.2f);
            g.setColour (col::gold);
            g.setFont (sans (10.5f, true));
            g.drawText (String (h) == "view" ? "SUITE" : "MENU", r, Justification::centred);
        }
        if (bypassed)
        {
            g.setColour (col::warn);
            g.setFont (serif (13.0f).withExtraKerningFactor (0.25f));
            g.drawText ("BYPASSED", rc (540, 200, 200, 18), Justification::centred);
        }
    }

    //==========================================================================
    OmegaEditor& ed;
    OmegaAudioProcessor& proc;
    bool expanded = true;
    std::vector<std::unique_ptr<Knob>> knobs;
    std::unique_ptr<FileChooser> chooser;
    String hover;

    float mom = -70, st = -70, integ = -70, gainDb = 0, grDb = 0;
    float inPk = -90, outPk = -90, inHold = -90, outHold = -90, energy = 0, vu = 0, scopeGain = 1;
    int state = 0;
    bool budget = false, bypassed = false, autoOn = true, eqDirty = true;
    int dragBand = -1;
    double t = 0;

    static constexpr int histN = 120;
    std::array<float, histN> hOut {}, hGr {}, hIn {};
    int hHead = 0;

    static constexpr int eqN = 160;
    std::array<float, eqN> eqCurve {};

    static constexpr int fftOrder = 12, fftSize = 1 << fftOrder, nBars = 150;
    dsp::FFT fft { fftOrder };
    dsp::WindowingFunction<float> window { (size_t) fftSize, dsp::WindowingFunction<float>::hann };
    std::array<float, fftSize> ring {}, preRing {};
    int ringPos = 0;
    std::array<float, fftSize * 2> fftData {};
    std::array<float, nBars> bars {}, ghostBars {};

    static constexpr int scopeN = 1024;
    std::array<std::pair<float, float>, scopeN> scope {};
    int scopePos = 0;

    struct Star { float x, y, r, ph, sp; };
    struct Spark { float x, y, v, ph; };
    std::vector<Star> stars;
    std::vector<Spark> sparks;
    Random rng { 316 };
    int audioMotionTicks = 0;
    omega_ui::Heaven heaven;

    Image back;
    float cachePhys = 0;

    // positions on the expanded clean art (pixels of the 1408 x 704 image)
    const Rectangle<float> eqScreen { 44, 117, 392, 135 }, eqPlot { 54, 124, 372, 106 };
    const Rectangle<float> specScreen { 981, 123, 383, 134 }, specPlot { 1010, 130, 346, 106 };
    const Rectangle<float> scopeScreen { 978, 311, 120, 108 }, transScreen { 228, 585, 203, 78 }, limScreen { 1150, 588, 161, 76 };
    const Point<float> scopeC { 1038, 365 };
    const float scopeRad = 48.0f;
    const Rectangle<float> vuFace { 1114, 469, 232, 52 };
    const Point<float> vuPivot { 1230, 560 };
    const float vuRadius = 72.0f, vuA0 = -0.85f, vuA1 = 0.85f;
    const Point<float> outC { 706.7f, 523.3f };
    const Rectangle<float> inL { 515.5f, 461, 13, 155 }, inR { 535.5f, 461, 13, 155 }, outL { 861, 461, 13, 155 }, outR { 881, 461, 13, 155 };
    // compact strip
    const Rectangle<float> cInL { 12, 48, 11, 164 }, cInR { 27, 48, 11, 164 }, cOutL { 1242, 48, 11, 164 }, cOutR { 1257, 48, 11, 164 };
};

//==============================================================================
OmegaEditor::OmegaEditor (OmegaAudioProcessor& p) : AudioProcessorEditor (p), proc (p)
{
    look = std::make_unique<ArtLook>();
    setLookAndFeel (look.get());
    root = std::make_unique<Root> (*this, p);
    addAndMakeVisible (*root);
    expanded = (bool) p.apvts.state.getProperty ("uiExpanded", true);
    root->setExpanded (expanded);
    setResizable (true, true);
    applyView ((int) p.apvts.state.getProperty (expanded ? "uiWidthE" : "uiWidthC", expanded ? 1280 : 1100));
    ++openEditors;
    setAnimation ((int) p.apvts.state.getProperty ("uiAnim", globalAnimationDefault()), false);
    startTimerHz (30);
}

int OmegaEditor::openEditors = 0;

static std::unique_ptr<juce::PropertiesFile> omegaSettings()
{
    juce::PropertiesFile::Options o;
    o.applicationName = "OMEGA"; o.folderName = "316"; o.filenameSuffix = "settings";
    o.osxLibrarySubFolder = "Application Support";
    return std::make_unique<juce::PropertiesFile> (o);
}
int OmegaEditor::globalAnimationDefault()             { return juce::jlimit (0, 2, omegaSettings()->getIntValue ("animation", animFull)); }
void OmegaEditor::saveGlobalAnimationDefault (int m)  { auto f = omegaSettings(); f->setValue ("animation", m); f->saveIfNeeded(); }

void OmegaEditor::setAnimation (int mode, bool saveAsDefault)
{
    animMode = juce::jlimit (0, 2, mode);
    autoLight = false; overBudgetTicks = 0;
    proc.apvts.state.setProperty ("uiAnim", animMode, nullptr);
    if (saveAsDefault) saveGlobalAnimationDefault (animMode);
    root->anim = effectiveAnimation();
    root->repaint();
}

int OmegaEditor::effectiveAnimation() const
{
    if (animMode == animFull && (autoLight || openEditors >= 3)) return animLight;
    return animMode;
}

void OmegaEditor::setPaintBudgetForTest (double ms) { root->paintBudgetMs = ms; }
float OmegaEditor::heavenDriveForTest() const { return (float) root->heaven.activeCount(); }

OmegaEditor::~OmegaEditor()
{
    --openEditors;
    stopTimer();
    root.reset();
    setLookAndFeel (nullptr);
}

void OmegaEditor::applyView (int width)
{
    const double aspect = (double) designW (expanded) / (double) designH (expanded);
    const int minW = expanded ? 900 : 640, maxW = 2816;
    width = jlimit (minW, maxW, width);
    setResizeLimits (minW, (int) std::round (minW / aspect), maxW, (int) std::round (maxW / aspect));
    if (auto* c = getConstrainer()) c->setFixedAspectRatio (aspect);
    setSize (width, (int) std::round (width / aspect));
}

void OmegaEditor::resized()
{
    if (root == nullptr) return;
    const float s = (float) getWidth() / (float) designW (expanded);
    root->setTransform (AffineTransform());
    root->setBounds (0, 0, designW (expanded), designH (expanded));
    root->setTransform (AffineTransform::scale (s));
    proc.apvts.state.setProperty (expanded ? "uiWidthE" : "uiWidthC", getWidth(), nullptr);
}

void OmegaEditor::setExpandedView (bool e)
{
    expanded = e;
    proc.apvts.state.setProperty ("uiExpanded", e, nullptr);
    root->setExpanded (e);
    applyView ((int) proc.apvts.state.getProperty (e ? "uiWidthE" : "uiWidthC", e ? 1280 : 1100));
    resized();
}

void OmegaEditor::showSizeMenu (Component*) { root->showGearMenu(); }

void OmegaEditor::timerCallback()
{
    if (! isShowing()) return;   // hidden window: no animation, no drawing
    tickNow();
}

void OmegaEditor::tickNow()
{
    ++ticks;
    // automatic fallback: Full frames over budget for 3 seconds -> Light, until the setting is changed by hand
    if (animMode == animFull && ! autoLight)
    {
        overBudgetTicks = root->paintMsAvg > root->paintBudgetMs ? overBudgetTicks + 1 : 0;
        if (overBudgetTicks > 90) autoLight = true;
    }
    root->anim = effectiveAnimation();
    root->timed (13, [this] { root->tick(); });
    repaintedLastTick = root->anim != animLight || (ticks & 1) == 0;
    if (repaintedLastTick)
        for (auto& r : root->liveRegions()) root->repaint (r);
}

juce::RectangleList<int> OmegaEditor::liveRegionForTest() const
{
    juce::RectangleList<int> out;
    for (auto& r : root->liveRegions()) out.add (getLocalArea (root.get(), r));
    return out;
}

void OmegaEditor::profileResetForTest() { root->profMs.fill (0.0); root->profFrames = 0; }
juce::String OmegaEditor::profileForTest() const
{
    const char* names[] = { "stars", "heaven", "top bar", "eq", "spectrum", "scope", "transient", "limiter", "vu", "output ring", "meters", "background", "value text", "tick (fft, meters)" };
    juce::String r;
    for (int i = 0; i < 14; ++i) r << names[i] << " " << juce::String (root->profMs[(size_t) i] / juce::jmax (1, root->profFrames), 2) << "  ";
    return r;
}

int OmegaEditor::presetCountForTest() const { return root->presetCount(); }
int OmegaEditor::presetIndexForTest() const { return root->presetIndex(); }
void OmegaEditor::loadPresetForTest (int i) { root->loadPresetIndex (i); }
void OmegaEditor::stepPresetForTest (int dir) { root->stepPreset (dir); }
juce::StringArray OmegaEditor::presetMenuForTest() const
{
    juce::StringArray names;
    const auto menu = root->buildPresetMenu();
    for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
        if (it.getItem().itemID > 0) names.add (it.getItem().text);
    return names;
}
juce::String OmegaEditor::presetLabelForTest() const { return root->presetName(); }
