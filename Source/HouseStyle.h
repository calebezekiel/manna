// The 316 house look (shared by every 316 plugin): a night sky with lit clouds, gold serif titles,
// a glowing centre symbol, dark metal knobs with blue light rings, gold-framed glass panels.
// Everything is drawn in code (no bitmaps), so it scales to any window size.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace house316
{
using namespace juce;

namespace col
{
    const Colour night0   { 0xff02050f }, night1 { 0xff081530 }, night2 { 0xff16356e };
    const Colour blue     { 0xff3aa6ff }, blueHi { 0xffb3e1ff }, blueDeep { 0xff0f4fa8 };
    const Colour violet   { 0xff8a5cff };
    const Colour gold     { 0xffe6be74 }, goldHi { 0xfffff1cc }, goldMid { 0xffc8954a }, goldDeep { 0xff7a4d18 };
    const Colour text     { 0xffe8eefc }, textDim { 0xff8d9fc6 };
    const Colour panel    { 0xd8050b1c };
    const Colour warn     { 0xffffb35c };
}

inline Font serif (float h, bool bold = true)
{
    return Font (FontOptions().withName ("Times New Roman").withHeight (h).withStyle (bold ? "Bold" : "Regular"));
}
inline Font sans (float h, bool bold = false)
{
    return Font (FontOptions().withHeight (h).withStyle (bold ? "Bold" : "Regular"));
}

// Text as a path, centred on cx with its baseline at y (letter spacing as a fraction of the height).
inline Path textPath (const String& t, const Font& f, float cx, float baseline, float tracking = 0.0f)
{
    GlyphArrangement ga;
    ga.addLineOfText (f.withExtraKerningFactor (tracking), t, 0.0f, 0.0f);
    Path p;
    ga.createPath (p);
    const auto b = p.getBounds();
    p.applyTransform (AffineTransform::translation (cx - b.getCentreX(), baseline));
    return p;
}

inline void fillGold (Graphics& g, const Path& p, float glow = 0.6f)
{
    const auto b = p.getBounds();
    if (glow > 0.0f)
        for (int i = 3; i >= 1; --i)
        {
            g.setColour (col::gold.withAlpha (0.05f * glow));
            g.strokePath (p, PathStrokeType ((float) i * jmax (1.5f, b.getHeight() * 0.05f)));
        }
    ColourGradient cg (col::goldHi, b.getX(), b.getY(), col::goldDeep, b.getX(), b.getBottom(), false);
    cg.addColour (0.35, col::gold);
    cg.addColour (0.55, col::goldMid);
    cg.addColour (0.75, col::goldHi.interpolatedWith (col::gold, 0.5f));
    g.setGradientFill (cg);
    g.fillPath (p);
    g.setColour (col::goldDeep.darker (0.5f).withAlpha (0.7f));
    g.strokePath (p, PathStrokeType (jmax (0.5f, b.getHeight() * 0.012f)));
}

//==============================================================================
// Procedural noise for skies and clouds.
inline float hash2 (int x, int y, int seed)
{
    uint32 h = (uint32) x * 374761393u + (uint32) y * 668265263u + (uint32) seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float) (h & 0xffffff) / 16777215.0f;
}
inline float vnoise (float x, float y, int seed)
{
    const int xi = (int) std::floor (x), yi = (int) std::floor (y);
    float fx = x - (float) xi, fy = y - (float) yi;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    const float a = hash2 (xi, yi, seed), b = hash2 (xi + 1, yi, seed);
    const float c = hash2 (xi, yi + 1, seed), d = hash2 (xi + 1, yi + 1, seed);
    return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
}
inline float fbm (float x, float y, int seed, int oct = 6)
{
    float s = 0, a = 0.5f, f = 1.0f;
    for (int o = 0; o < oct; ++o) { s += a * vnoise (x * f, y * f, seed + o * 17); f *= 2.03f; a *= 0.5f; }
    return s;
}
inline float smooth01 (float e0, float e1, float x) { const float t = jlimit (0.0f, 1.0f, (x - e0) / (e1 - e0)); return t * t * (3 - 2 * t); }

// Night sky: deep navy, brighter behind the centre symbol, faint violet / blue nebula.
inline Image renderSky (int w, int h, Point<float> glowCentre, int seed)
{
    Image img (Image::RGB, w, h, false);
    Image::BitmapData bd (img, Image::BitmapData::writeOnly);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const float u = (float) x / (float) w, v = (float) y / (float) h;
            const float dx = (u - glowCentre.x) * ((float) w / (float) h), dy = v - glowCentre.y;
            const float d = std::sqrt (dx * dx + dy * dy);
            const float glow = std::exp (-d * d * 3.0f);
            const float neb = fbm (u * 3.0f * (float) w / (float) h, v * 3.0f, seed, 5);
            const float nebB = smooth01 (0.45f, 0.8f, neb);
            Colour c = col::night0.interpolatedWith (col::night1, jlimit (0.0f, 1.0f, 0.35f + 0.65f * glow));
            c = c.interpolatedWith (col::night2, glow * 0.55f);
            c = c.interpolatedWith (col::violet.darker (1.6f), nebB * 0.25f * (1.0f - glow));
            c = c.interpolatedWith (col::blueDeep, nebB * 0.18f);
            bd.setPixelColour (x, y, c);
        }
    return img;
}

// Lit clouds with an alpha channel. 'mask' says where clouds may sit (0..1).
template <typename MaskFn>
inline Image renderClouds (int w, int h, int seed, float scale, Point<float> light, MaskFn mask)
{
    Image img (Image::ARGB, w, h, true);
    Image::BitmapData bd (img, Image::BitmapData::writeOnly);
    const float aspect = (float) w / (float) h;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const float u = (float) x / (float) w, v = (float) y / (float) h;
            const float m = mask (u, v);
            if (m <= 0.01f) continue;
            const float nx = u * scale * aspect, ny = v * scale;
            const float n = fbm (nx, ny, seed);
            const float dens = smooth01 (0.42f, 0.78f, n * (0.55f + 0.65f * m));
            if (dens <= 0.002f) continue;
            // light from the centre: compare with the noise a step towards the light
            const float lx = light.x - u, ly = light.y - v, ll = std::sqrt (lx * lx + ly * ly) + 1e-4f;
            const float n2 = fbm (nx + lx / ll * 0.08f, ny + ly / ll * 0.08f, seed);
            const float lit = jlimit (0.0f, 1.0f, 0.45f + (n - n2) * 5.0f);
            const float near = std::exp (-(ll * ll) * 4.0f);
            Colour c = Colour (0xff0c1c40).interpolatedWith (Colour (0xff86b4ea), lit * (0.55f + 0.45f * near));
            c = c.interpolatedWith (Colour (0xffffe2b0), jlimit (0.0f, 1.0f, near * lit * 0.6f));
            c = c.interpolatedWith (Colours::white, jlimit (0.0f, 1.0f, (lit - 0.75f) * 1.6f * near));
            bd.setPixelColour (x, y, c.withAlpha (jlimit (0.0f, 1.0f, dens * 0.95f)));
        }
    return img;
}

// Gold-framed glass panel with its title centred in the top border.
inline void drawPanel (Graphics& g, Rectangle<float> r, const String& title)
{
    const float cr = 14.0f;
    g.setColour (Colours::black.withAlpha (0.45f));
    g.fillRoundedRectangle (r.translated (0, 4).expanded (2), cr + 2);
    ColourGradient fill (Colour (0xe40a1430), r.getX(), r.getY(), Colour (0xe8040915), r.getX(), r.getBottom(), false);
    g.setGradientFill (fill);
    g.fillRoundedRectangle (r, cr);
    // double gold border
    ColourGradient gb (col::goldHi, r.getX(), r.getY(), col::goldDeep, r.getRight(), r.getBottom(), false);
    gb.addColour (0.5, col::gold);
    g.setGradientFill (gb);
    g.drawRoundedRectangle (r, cr, 1.8f);
    g.setColour (col::gold.withAlpha (0.35f));
    g.drawRoundedRectangle (r.reduced (5), cr - 4, 0.8f);
    // corner ornaments
    for (auto c : { r.getTopLeft(), r.getTopRight(), r.getBottomLeft(), r.getBottomRight() })
    {
        g.setColour (col::goldHi.withAlpha (0.8f));
        g.fillEllipse (Rectangle<float> (3.5f, 3.5f).withCentre (c + Point<float> (c.x < r.getCentreX() ? 9.0f : -9.0f, c.y < r.getCentreY() ? 9.0f : -9.0f)));
    }
    if (title.isNotEmpty())
    {
        const auto f = serif (19.0f);
        const auto tp = textPath (title, f, r.getCentreX(), r.getY() + 7.0f, 0.06f);
        const auto tb = tp.getBounds().expanded (14, 6);
        g.setColour (Colour (0xff060c1e));
        g.fillRoundedRectangle (tb.withY (r.getY() - 12.0f).withHeight (24.0f), 8.0f);
        g.setColour (col::gold.withAlpha (0.6f));
        g.drawLine (tb.getX() - 40, r.getY() + 0.5f, tb.getX(), r.getY() + 0.5f, 1.0f);
        g.drawLine (tb.getRight(), r.getY() + 0.5f, tb.getRight() + 40, r.getY() + 0.5f, 1.0f);
        fillGold (g, tp, 0.3f);
    }
}

//==============================================================================
// Knobs and buttons.
class Look : public LookAndFeel_V4
{
public:
    Look()
    {
        setColour (PopupMenu::backgroundColourId, Colour (0xf2081226));
        setColour (PopupMenu::textColourId, col::text);
        setColour (PopupMenu::highlightedBackgroundColourId, col::blueDeep);
        setColour (PopupMenu::highlightedTextColourId, col::goldHi);
        setColour (TooltipWindow::backgroundColourId, Colour (0xf2081226));
        setColour (TooltipWindow::textColourId, col::text);
        setColour (TooltipWindow::outlineColourId, col::gold.withAlpha (0.6f));
    }

    void drawRotarySlider (Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, Slider& s) override
    {
        auto r = Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (2.0f);
        const float size = jmin (r.getWidth(), r.getHeight());
        r = r.withSizeKeepingCentre (size, size);
        const auto c = r.getCentre();
        const float R = size * 0.5f;
        const float ang = a0 + pos * (a1 - a0);
        const float alpha = s.isEnabled() ? 1.0f : 0.4f;
        const float glow = (float) s.getProperties().getWithDefault ("glow", 0.0f);

        // seat
        g.setColour (Colour (0xff03070f));
        g.fillEllipse (r);
        // ring track and value arc (blue light)
        const float ringR = R * 0.88f, ringW = R * 0.09f;
        Path track; track.addCentredArc (c.x, c.y, ringR, ringR, 0.0f, a0, a1, true);
        g.setColour (Colour (0xff10284e));
        g.strokePath (track, PathStrokeType (ringW, PathStrokeType::curved, PathStrokeType::rounded));
        Path val; val.addCentredArc (c.x, c.y, ringR, ringR, 0.0f, a0, ang, true);
        for (int i = 3; i >= 1; --i)
        {
            g.setColour (col::blue.withAlpha ((0.07f + 0.05f * glow) * alpha));
            g.strokePath (val, PathStrokeType (ringW * (1.0f + (float) i * 1.1f), PathStrokeType::curved, PathStrokeType::rounded));
        }
        g.setColour (col::blue.withAlpha (alpha));
        g.strokePath (val, PathStrokeType (ringW * 0.8f, PathStrokeType::curved, PathStrokeType::rounded));
        g.setColour (col::blueHi.withAlpha (0.85f * alpha));
        g.strokePath (val, PathStrokeType (ringW * 0.28f, PathStrokeType::curved, PathStrokeType::rounded));

        // gold rim + dark brushed-metal cap
        auto kr = r.reduced (R * 0.25f);
        ColourGradient rim (col::goldHi, kr.getX(), kr.getY(), col::goldDeep, kr.getRight(), kr.getBottom(), false);
        rim.addColour (0.5, col::goldMid);
        g.setGradientFill (rim);
        g.fillEllipse (kr.expanded (R * 0.045f));
        ColourGradient body (Colour (0xff5b606b), c.x - kr.getWidth() * 0.22f, c.y - kr.getHeight() * 0.3f,
                             Colour (0xff090b10), c.x + kr.getWidth() * 0.45f, c.y + kr.getHeight() * 0.5f, true);
        g.setGradientFill (body);
        g.fillEllipse (kr);
        for (int i = 2; i < 9; ++i)
        {
            const float rr = kr.getWidth() * 0.5f * (float) i / 9.0f;
            g.setColour (Colours::white.withAlpha (i % 2 ? 0.03f : 0.015f));
            g.drawEllipse (Rectangle<float> (rr * 2, rr * 2).withCentre (c), 0.7f);
        }
        ColourGradient sheen (Colours::white.withAlpha (0.16f), c.x, kr.getY(), Colours::transparentWhite, c.x, c.y, false);
        g.setGradientFill (sheen);
        g.fillEllipse (kr.reduced (kr.getWidth() * 0.08f).withTrimmedBottom (kr.getHeight() * 0.45f));

        // pointer
        const auto p1 = c.getPointOnCircumference (kr.getWidth() * 0.16f, ang), p2 = c.getPointOnCircumference (kr.getWidth() * 0.43f, ang);
        g.setColour (col::goldHi.withAlpha (alpha));
        g.drawLine ({ p1, p2 }, jmax (1.6f, R * 0.055f));
        const auto tip = c.getPointOnCircumference (ringR, ang);
        g.setColour (Colours::white.withAlpha (0.9f * alpha));
        g.fillEllipse (Rectangle<float> (ringW * 1.0f, ringW * 1.0f).withCentre (tip));
    }

    void drawButtonBackground (Graphics& g, Button& b, const Colour&, bool over, bool down) override
    {
        auto r = b.getLocalBounds().toFloat().reduced (1.0f);
        const float cr = r.getHeight() * 0.32f;
        const bool on = b.getToggleState();
        if (on)
        {
            ColourGradient f (col::goldHi, r.getX(), r.getY(), col::goldMid, r.getX(), r.getBottom(), false);
            g.setGradientFill (f);
        }
        else
            g.setColour (Colour (0xe0060c1e).brighter (over ? 0.25f : 0.0f));
        g.fillRoundedRectangle (r, cr);
        g.setColour ((on ? col::goldHi : col::gold).withAlpha (down ? 1.0f : 0.85f));
        g.drawRoundedRectangle (r, cr, on ? 1.4f : 1.1f);
        if (on)
        {
            g.setColour (col::gold.withAlpha (0.25f));
            g.drawRoundedRectangle (r.expanded (2.0f), cr + 2, 2.0f);
        }
    }

    void drawButtonText (Graphics& g, TextButton& b, bool, bool) override
    {
        g.setFont (serif (b.getHeight() * 0.48f).withExtraKerningFactor (0.08f));
        g.setColour (b.getToggleState() ? Colour (0xff20140a) : col::gold);
        g.drawFittedText (b.getButtonText(), b.getLocalBounds().reduced (4, 0), Justification::centred, 1);
    }
};
} // namespace house316

namespace house316
{
//==============================================================================
// The 316 seal (Caleb, 2026-12-12): a circular, symmetrical mark. Blackletter 3:16 (UnifrakturMaguntia, SIL OFL,
// Assets/fonts/OFL.txt) over a Latin cross, inside a double gold ring. Needs the font's bytes (BinaryData).
inline Font blackletter (float h, const void* fontData, size_t fontSize)
{
    static Typeface::Ptr tf = Typeface::createSystemTypefaceFor (fontData, fontSize);
    return Font (FontOptions (tf).withHeight (h));
}

inline void drawGoldRing (Graphics& g, Point<float> c, float r, float w)
{
    Path ring; ring.addEllipse (Rectangle<float> (2 * r, 2 * r).withCentre (c));
    ColourGradient cg (house316::col::goldHi, c.x, c.y - r, house316::col::goldDeep, c.x, c.y + r, false);
    cg.addColour (0.3, house316::col::gold); cg.addColour (0.55, house316::col::goldMid); cg.addColour (0.8, house316::col::goldHi.interpolatedWith (house316::col::gold, 0.6f));
    g.setGradientFill (cg);
    g.strokePath (ring, PathStrokeType (w));
}

inline void draw316Seal (Graphics& g, Point<float> c, float R, const Font& bl, float glow = 0.5f, bool background = true, int variant = 0)
{
    using namespace house316;
    if (background)
    {
        ColourGradient bg (Colour (0xff0b1a33), c.x, c.y - R * 0.3f, Colour (0xff02050c), c.x, c.y + R, true);
        g.setGradientFill (bg);
        g.fillEllipse (Rectangle<float> (2 * R, 2 * R).withCentre (c));
    }
    // soft heavenly light behind the cross
    if (glow > 0.0f)
    {
        ColourGradient halo (col::goldHi.withAlpha (0.75f * glow), c.x, c.y - R * 0.3f, col::gold.withAlpha (0.0f), c.x + R * 0.75f, c.y - R * 0.3f, true);
        g.setGradientFill (halo);
        g.fillEllipse (Rectangle<float> (1.6f * R, 1.6f * R).withCentre (c));
        // twelve fine rays
        for (int i = 0; i < 24; ++i)
        {
            const float a = (float) i * MathConstants<float>::twoPi / 24.0f;
            const float r0 = R * 0.30f, r1 = R * (i % 2 ? 0.62f : 0.74f);
            g.setColour (col::goldHi.withAlpha ((i % 2 ? 0.16f : 0.30f) * glow));
            g.drawLine (Line<float> (c.getPointOnCircumference (r0, a), c.getPointOnCircumference (r1, a)), R * 0.012f);
        }
    }
    // double ring with a beaded band between
    drawGoldRing (g, c, R * 0.97f, R * 0.045f);
    drawGoldRing (g, c, R * 0.80f, R * 0.022f);
    if (variant == 1)
    {   // inscription around the band, in blackletter: top arc reads left to right, bottom arc too
        auto arcText = [&] (const String& txt, float centreAngle, bool bottom)
        {
            const auto f = bl.withHeight (R * 0.115f);
            GlyphArrangement ga; ga.addLineOfText (f.withExtraKerningFactor (0.08f), txt, 0, 0);
            const float total = ga.getBoundingBox (0, -1, true).getWidth(), rr = R * (bottom ? 0.855f : 0.845f);
            float x = -total * 0.5f;
            for (int i = 0; i < ga.getNumGlyphs(); ++i)
            {
                auto gl = ga.getGlyph (i);
                const float w = gl.getRight() - gl.getLeft(), mid = x + (gl.getLeft() - ga.getGlyph (0).getLeft()) + w * 0.5f;
                Path gp; gl.createPath (gp);
                const float ang = centreAngle + (bottom ? -mid : mid) / rr;
                gp.applyTransform (AffineTransform::translation (-(gl.getLeft() + w * 0.5f), bottom ? -f.getAscent() * 0.25f : f.getAscent() * 0.35f)
                                       .rotated (bottom ? ang + MathConstants<float>::pi : ang)
                                       .translated (c.getPointOnCircumference (rr, ang)));
                fillGold (g, gp, 0.0f);
            }
        };
        arcText ("For God so loved the world", 0.0f, false);
        arcText ("John 3:16", MathConstants<float>::pi, true);
    }
    else
    for (int i = 0; i < 48; ++i)
    {
        const float a = (float) i * MathConstants<float>::twoPi / 48.0f;
        if (i % 12 == 0) continue;                                   // four gaps for the ornaments
        const float d = R * (i % 2 ? 0.020f : 0.030f);
        Path dot; dot.addEllipse (Rectangle<float> (d * 2, d * 2).withCentre (c.getPointOnCircumference (R * 0.885f, a)));
        fillGold (g, dot, 0.0f);
    }
    for (int i = 0; i < 4; ++i)                                      // ornaments at north, east, south, west
    {
        if (variant == 1 && (i == 0 || i == 2)) continue;              // the inscription runs there
        const float a = (float) i * MathConstants<float>::halfPi;
        const auto p = c.getPointOnCircumference (R * 0.885f, a);
        const float s = R * 0.055f;
        Path d;
        if (i == 0)
        {   // a small cross at the top
            d.addRectangle (p.x - s * 0.22f, p.y - s * 1.1f, s * 0.44f, s * 2.2f);
            d.addRectangle (p.x - s * 0.75f, p.y - s * 0.55f, s * 1.5f, s * 0.44f);
        }
        else d.addQuadrilateral (p.x, p.y - s, p.x + s, p.y, p.x, p.y + s, p.x - s, p.y);
        fillGold (g, d, 0.4f);
    }
    // the cross: tall Latin cross, flared ends
    {
        const float h = R * 1.30f, w = R * 0.86f, t = R * 0.085f, top = c.y - R * 0.70f, armY = c.y - R * 0.30f;
        // one outline, so the arms and the post read as a single piece of gold
        const float x0 = c.x - t * 0.5f, x1 = c.x + t * 0.5f, a0 = armY - t * 0.5f, a1 = armY + t * 0.5f;
        Path cross;
        cross.startNewSubPath (x0, top); cross.lineTo (x1, top); cross.lineTo (x1, a0); cross.lineTo (c.x + w * 0.5f, a0);
        cross.lineTo (c.x + w * 0.5f, a1); cross.lineTo (x1, a1); cross.lineTo (x1, top + h); cross.lineTo (x0, top + h);
        cross.lineTo (x0, a1); cross.lineTo (c.x - w * 0.5f, a1); cross.lineTo (c.x - w * 0.5f, a0); cross.lineTo (x0, a0); cross.closeSubPath();
        cross = cross.createPathWithRoundedCorners (t * 0.18f);
        g.setColour (Colours::black.withAlpha (0.5f));
        g.fillPath (cross, AffineTransform::translation (R * 0.01f, R * 0.015f));
        fillGold (g, cross, 0.8f * glow + 0.2f);
    }
    // 3:16 in blackletter across the cross, with a dark keyline so it reads over the gold
    {
        auto t = textPath ("3:16", bl.withHeight (R * 0.62f), c.x, c.y + R * 0.36f, 0.02f);
        g.setColour (Colour (0xf0030610));
        g.strokePath (t, PathStrokeType (R * 0.05f, PathStrokeType::curved, PathStrokeType::rounded));
        fillGold (g, t, 0.6f);
    }
}

//==============================================================================
// The 316 signet (Caleb, 2026-12-12: "no cross, Old English, circular like the signet of a king's ring").
// A polished gold seal face with 3:16 engraved into it, inside a heavy bevelled rim.
//   variant 0: plain signet, deep engraving, polished rim
//   variant 1: twisted rope border and a beaded inner ring
//   variant 2: a crown above 3:16 (no crosses on it), laurel sprigs below
namespace signet_detail
{
    inline ColourGradient faceGrad (Point<float> c, float R)
    {
        ColourGradient fg (Colour (0xfffff0c0), c.x - R * 0.35f, c.y - R * 0.45f, Colour (0xff8a5a1c), c.x + R * 0.55f, c.y + R * 0.75f, true);
        fg.addColour (0.25, Colour (0xfff3cf82));
        fg.addColour (0.55, Colour (0xffd9a650));
        fg.addColour (0.80, Colour (0xffb07a30));
        return fg;
    }

    // engraved (cut into the metal): dark floor, lit lower wall, shaded upper wall, bright lip below
    inline void engrave (Graphics& g, const Path& p, float depth)
    {
        const auto b = p.getBounds();
        g.setColour (Colour (0xa0fff4d0));                                      // polished lip catching the light below the cut
        g.fillPath (p, AffineTransform::translation (depth * 0.5f, depth * 0.9f));
        ColourGradient floor (Colour (0xff3d2508), b.getX(), b.getY(), Colour (0xff6e4614), b.getX(), b.getBottom(), false);
        g.setGradientFill (floor);
        g.fillPath (p);
        Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (p);
        g.setColour (Colour (0xc0f0c878));                                      // the lower inner wall, lit from above
        g.strokePath (p, PathStrokeType (depth * 1.6f), AffineTransform::translation (-depth * 0.5f, -depth * 0.9f));
        g.setColour (Colour (0x90120800));                                      // the upper inner wall, in shadow
        g.strokePath (p, PathStrokeType (depth * 1.2f), AffineTransform::translation (depth * 0.4f, depth * 0.8f));
    }

    // raised (stands out of the face): shadow below, gold body, bright top edge
    inline void raise (Graphics& g, const Path& p, float h)
    {
        g.setColour (Colour (0x90301c04));
        g.fillPath (p, AffineTransform::translation (h * 0.4f, h * 0.9f));
        fillGold (g, p, 0.0f);
        Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (p);
        g.setColour (Colour (0xb0fff8e0));
        g.strokePath (p, PathStrokeType (h * 0.8f), AffineTransform::translation (h * 0.35f, h * 0.6f));
    }

    inline void bevelRing (Graphics& g, Point<float> c, float rOut, float rIn)
    {
        Path ring; ring.addEllipse (Rectangle<float> (2 * rOut, 2 * rOut).withCentre (c));
        ring.addEllipse (Rectangle<float> (2 * rIn, 2 * rIn).withCentre (c));
        ring.setUsingNonZeroWinding (false);
        ColourGradient rg (Colour (0xfffff4d6), c.x - rOut * 0.6f, c.y - rOut * 0.8f, Colour (0xff6a4210), c.x + rOut * 0.6f, c.y + rOut * 0.8f, false);
        rg.addColour (0.3, Colour (0xffeac27a)); rg.addColour (0.55, Colour (0xffb98a3e)); rg.addColour (0.72, Colour (0xfff6dc9a));
        g.setGradientFill (rg);
        g.fillPath (ring);
        // inner step: a dark groove where the rim meets the face, lit on its far side
        g.setColour (Colour (0xc0402806));
        g.drawEllipse (Rectangle<float> (2 * rIn, 2 * rIn).withCentre (c), jmax (1.0f, (rOut - rIn) * 0.10f));
        g.setColour (Colour (0x60fff0c8));
        g.drawEllipse (Rectangle<float> (2 * rOut, 2 * rOut).withCentre (c).reduced ((rOut - rIn) * 0.08f), jmax (0.8f, (rOut - rIn) * 0.05f));
    }
}

inline void draw316Signet (Graphics& g, Point<float> c, float R, const Font& bl, int variant = 0)
{
    using namespace signet_detail;
    // drop shadow of the whole seal
    {
        ColourGradient sh (Colour (0x90000000), c.x, c.y + R * 0.06f, Colour (0x00000000), c.x + R * 1.08f, c.y + R * 0.06f, true);
        g.setGradientFill (sh);
        g.fillEllipse (Rectangle<float> (2.2f * R, 2.2f * R).withCentre (c.translated (0, R * 0.06f)));
    }
    const float rimIn = R * (variant == 1 ? 0.80f : 0.84f);
    // the face
    g.setGradientFill (faceGrad (c, rimIn));
    g.fillEllipse (Rectangle<float> (2 * rimIn, 2 * rimIn).withCentre (c));
    // fine concentric turning marks on the polished face
    for (int i = 1; i < 40; ++i)
    {
        g.setColour ((i % 2 ? Colours::white : Colours::black).withAlpha (0.025f));
        g.drawEllipse (Rectangle<float> (2 * rimIn * i / 40.0f, 2 * rimIn * i / 40.0f).withCentre (c), R * 0.006f);
    }
    // soft specular highlight
    {
        ColourGradient sp (Colours::white.withAlpha (0.35f), c.x - R * 0.3f, c.y - R * 0.42f, Colours::white.withAlpha (0.0f), c.x - R * 0.3f + R * 0.55f, c.y - R * 0.42f, true);
        g.setGradientFill (sp);
        g.fillEllipse (Rectangle<float> (R * 1.1f, R * 0.7f).withCentre ({ c.x - R * 0.3f, c.y - R * 0.42f }));
    }

    bevelRing (g, c, R, rimIn);

    if (variant == 1)
    {   // twisted rope on the rim, beads inside the face
        const int n = 56;
        for (int i = 0; i < n; ++i)
        {
            const float a = (float) i * MathConstants<float>::twoPi / n;
            const auto p = c.getPointOnCircumference ((R + rimIn) * 0.5f, a);
            Path twist; twist.addEllipse (-R * 0.075f, -R * 0.028f, R * 0.15f, R * 0.056f);
            twist.applyTransform (AffineTransform::rotation (a + 0.9f).translated (p));
            raise (g, twist, R * 0.012f);
        }
        for (int i = 0; i < 72; ++i)
        {
            const float a = (float) i * MathConstants<float>::twoPi / 72;
            Path bead; bead.addEllipse (Rectangle<float> (R * 0.03f, R * 0.03f).withCentre (c.getPointOnCircumference (rimIn * 0.9f, a)));
            raise (g, bead, R * 0.006f);
        }
    }
    else
    {   // a single engraved line inside the rim
        Path line; line.addEllipse (Rectangle<float> (2 * rimIn * 0.9f, 2 * rimIn * 0.9f).withCentre (c));
        Path stroked; PathStrokeType (R * 0.014f).createStrokedPath (stroked, line);
        engrave (g, stroked, R * 0.008f);
    }

    const float textH = variant == 2 ? R * 0.62f : R * 0.78f, textY = variant == 2 ? c.y + R * 0.24f : c.y + R * 0.27f;
    auto t = textPath ("3:16", bl.withHeight (textH), c.x, textY, 0.02f);
    engrave (g, t, R * (variant == 2 ? 0.016f : 0.02f));

    if (variant == 2)
    {   // crown: band with five points tipped by pearls (no crosses), then two laurel sprigs under the numerals
        const float w = R * 0.62f, by = c.y - R * 0.30f, bh = R * 0.08f, top = by - R * 0.24f;
        Path crown;
        crown.startNewSubPath (c.x - w * 0.5f, by);
        const float px[] = { -0.5f, -0.25f, 0.0f, 0.25f, 0.5f }, ph[] = { 0.62f, 0.78f, 1.0f, 0.78f, 0.62f };
        for (int i = 0; i < 5; ++i)
        {
            crown.lineTo (c.x + w * px[i], by - (by - top) * ph[i]);
            if (i < 4) crown.lineTo (c.x + w * (px[i] + 0.125f), by - (by - top) * 0.32f);
        }
        crown.lineTo (c.x + w * 0.5f, by + bh); crown.lineTo (c.x - w * 0.5f, by + bh); crown.closeSubPath();
        engrave (g, crown, R * 0.012f);
        for (int i = 0; i < 5; ++i)
        {
            Path pearl; pearl.addEllipse (Rectangle<float> (R * 0.055f, R * 0.055f).withCentre ({ c.x + w * px[i], by - (by - top) * ph[i] - R * 0.03f }));
            engrave (g, pearl, R * 0.008f);
        }
        // laurel: one sprig drawn on the right, mirrored to the left; leaves in pairs along a gentle arc
        Path sprig;
        {
            Path stem; stem.startNewSubPath (c.x + R * 0.06f, c.y + R * 0.55f);
            stem.quadraticTo (c.x + R * 0.34f, c.y + R * 0.56f, c.x + R * 0.52f, c.y + R * 0.38f);
            PathStrokeType (R * 0.014f).createStrokedPath (sprig, stem);
            for (int k = 0; k < 5; ++k)
            {
                const float u = 0.12f + 0.2f * (float) k;
                // point and direction on the quadratic
                const Point<float> p0 (c.x + R * 0.06f, c.y + R * 0.55f), p1 (c.x + R * 0.34f, c.y + R * 0.56f), p2 (c.x + R * 0.52f, c.y + R * 0.38f);
                const auto pt = p0 * ((1 - u) * (1 - u)) + p1 * (2 * u * (1 - u)) + p2 * (u * u);
                const auto d = (p1 - p0) * (2 * (1 - u)) + (p2 - p1) * (2 * u);
                const float ang = std::atan2 (d.y, d.x);
                const float len = R * (0.085f - 0.008f * k);
                for (int up = -1; up <= 1; up += 2)
                {
                    Path leaf; leaf.addEllipse (0, -len * 0.19f, len, len * 0.38f);
                    leaf.applyTransform (AffineTransform::rotation (ang + up * 0.75f).translated (pt));
                    sprig.addPath (leaf);
                }
            }
            Path tip; tip.addEllipse (0, -R * 0.016f, R * 0.08f, R * 0.032f);
            tip.applyTransform (AffineTransform::rotation (std::atan2 (-0.36f, 0.36f)).translated (c.x + R * 0.52f, c.y + R * 0.38f));
            sprig.addPath (tip);
        }
        engrave (g, sprig, R * 0.006f);
        Path left (sprig); left.applyTransform (AffineTransform::scale (-1.0f, 1.0f, c.x, c.y));
        engrave (g, left, R * 0.006f);
    }
}
} // namespace house316
