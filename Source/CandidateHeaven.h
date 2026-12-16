#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>

// The heaven animation (Caleb, 2026-12-12): light rising up the staircase, driven by the music.
//  - it breathes (a slow 5.5 s swell under everything) and follows the loudness;
//  - every hit sends a gold ring out of the center knob and a puff of sparks up the stairs;
//  - sustained loud music builds "euphoria": more and brighter sparks, the rays open, the stars sing;
//  - every spark is a soul (Caleb, 2026-12-12), rising calmly as in the first video (the dancing version was too busy);
//  - at full euphoria the light flashes and gold confetti bursts out (no soul figure).
// GUI thread only. Reads nothing from the audio thread except the meter values the editor already has.
// Fixed pools, no allocation per frame. One pre-rendered soft sprite tinted per particle keeps it cheap.
namespace omega_ui
{
using namespace juce;

struct Heaven
{
    struct Column { float cx, top, bottom, halfW, scale; Point<float> ringC; float ringR; };

    // outputs other parts of the interface may follow
    float breath = 0.5f, energy = 0.0f, euphoria = 0.0f, punch = 0.0f, flash = 0.0f, drive = 0.0f;
    float glory = 0.5f;            // 0.5..1: the GLORY knob (0.5 = Glory 0 %, the approved look; 1 = Glory 100 %)
    bool soulOn = false;
    double t = 0;

    // once per frame (30 Hz). loud01: momentary loudness mapped to 0..1. peakDb: the frame's output peak.
    void update (float loud01, float peakDb, bool bypassed, float dt = 1.0f / 30.0f)
    {
        t += dt;
        breath = 0.5f + 0.5f * (float) std::sin (t * MathConstants<double>::twoPi / 5.5);
        const float target = bypassed ? 0.0f : jlimit (0.0f, 1.0f, loud01);
        energy += (target - energy) * 0.18f;
        drive = jlimit (0.0f, 1.0f, energy * (0.55f + 0.9f * glory));

        // hits: the peak jumps clearly above its own recent level
        if (! bypassed && peakDb > slowPk + 3.5f && peakDb > -32.0f && hitCool <= 0)
        {
            punch = 1.0f; hitCool = 0.11f;
            burst (6 + (int) (10 * drive), 0);
        }
        slowPk += (jmax (peakDb, -90.0f) - slowPk) * 0.12f;
        hitCool -= dt;
        punch *= 0.86f;
        flash *= 0.90f;

        // euphoria builds over ~6 s of loud music, falls over ~4 s
        euphoria = jlimit (0.0f, 1.0f, euphoria + (drive > 0.80f ? dt / 6.0f : -dt / 4.0f));

        // sparks rising all the time; more with the music and with euphoria
        spawnAcc += dt * (bypassed ? 0.0f : (10.0f + 80.0f * drive + 110.0f * euphoria) * (0.2f + 1.6f * glory));   // more Glory, more souls
        while (spawnAcc >= 1.0f) { spawnAcc -= 1.0f; spawn (rng.nextFloat() < 0.08f + 0.14f * euphoria ? 1 : 0); }

        // the rapture: a surge of souls races up the stairs into the light, which flashes
        soulCool -= dt;
        if (soulCool <= 0 && euphoria > 0.92f)
        {
            soulCool = 9.0f; flash = 1.0f;
            burst (90, 2);
        }

        for (auto& p : ps)
        {
            if (! p.on) continue;
            p.life += dt;
            if (p.life >= p.max) { p.on = false; continue; }
            // souls climb faster with the music, leap on hits, and speed up as they near the light
            const float sp = (p.kind == 2 ? 1.0f : 0.35f + 1.1f * drive + 0.5f * euphoria);   // the first video's calm climb (Caleb, 2026-12-12)
            p.x += p.vx * dt;
            p.y += p.vy * dt * sp;
            if (p.kind == 2) { p.vx *= 0.975f; p.vy = p.vy * 0.975f + 0.06f * dt; }   // confetti slows and drifts down
        }
        for (auto& r : rings)
            if (r.on) { r.r += dt * (1.6f + r.a); r.a *= 0.93f; if (r.a < 0.01f || r.r > 2.2f) r.on = false; }
    }

    void clearAudioMotion() noexcept
    {
        for (auto& p : ps) p.on = false;
        for (auto& r : rings) r.on = false;
        spawnAcc = 0.0f;
        drive = energy = euphoria = punch = flash = 0.0f;
        slowPk = -90.0f;
        hitCool = 0.0f;
    }

    int activeCount() const { int n = 0; for (auto& p : ps) n += p.on ? 1 : 0; return n; }

    // the whole show, behind the panels (call before the panels are drawn).
    // Everything is drawn into one layer image by writing pixels directly (no per-spark draw calls), then blitted once.
    void draw (Graphics& g, const Column& c, bool bypassed) const
    {
        const float s = c.scale, h = c.bottom - c.top;
        if (bypassed || activeCount() == 0) return;
        const float lift = 0.75f + 0.25f * breath;
        const float glow = bypassed ? 0.0f : jlimit (0.0f, 1.6f, (0.30f + 0.70f * drive) * lift + 0.6f * euphoria + 0.8f * flash);
        const float phys = g.getInternalContext().getPhysicalPixelScaleFactor();
        q = phys;   // one layer pixel per screen pixel (half resolution showed blocky sparks)   // half resolution: the light is soft anyway, and the blit costs by area (Animation CPU gate)
        lr = Rectangle<float> (c.cx - c.halfW * 1.5f, c.top - 30 * s, c.halfW * 3.0f, h + 40 * s);
        lr = Rectangle<float> (std::floor (lr.getX() * q) / q, std::floor (lr.getY() * q) / q, std::ceil (lr.getWidth() * q) / q, std::ceil (lr.getHeight() * q) / q);
        const int lw = (int) std::ceil (lr.getWidth() * q), lh = (int) std::ceil (lr.getHeight() * q);
        if (layer.getWidth() != lw || layer.getHeight() != lh) layer = Image (Image::ARGB, lw, lh, true, SoftwareImageType());
        else layer.clear (layer.getBounds());
        if (glow > 0.01f)
        {
            Image::BitmapData bd (layer, Image::BitmapData::readWrite);
            px = &bd;
            if (! bypassed)
            {
                forParticles (c, [&] (const P& p, Point<float> at, float a, float sz, Colour col)
                {
                    // each soul: a warm halo, a gold body and a white-hot heart, so it reads against the gold art
                    const float big = 1.0f;
                    dot (g, at, sz * big * 2.1f, gold.withAlpha (jlimit (0.0f, 1.0f, a * (p.kind == 0 ? 0.55f + 0.25f * drive : 0.6f))));
                    core (g, at, sz * big * (p.kind == 0 ? 0.9f : 0.55f), col.withAlpha (jlimit (0.0f, 1.0f, a)));
                    if (a > 0.45f) core (g, at, sz * big * 0.45f, Colour (0xfffffbf0).withAlpha (jlimit (0.0f, 1.0f, a * (0.7f + 0.3f * drive))));   // the white-hot heart
                });
            }
            px = nullptr;
        }
        if (glow > 0.01f)
        {
            Graphics::ScopedSaveState ss (g);
            g.setImageResamplingQuality (Graphics::lowResamplingQuality);
            g.setOpacity (1.0f);   // drawImage uses the current colour's alpha: never inherit a faded star's
            g.drawImage (layer, lr);
        }


    }

    template <typename Fn>
    void forParticles (const Column& c, Fn&& fn) const
    {
        const float s = c.scale, h = c.bottom - c.top;
        for (auto& p : ps)
        {
            if (! p.on) continue;
            const float u = p.life / p.max;
            float a = jmin (1.0f, 1.6f * std::sin (u * MathConstants<float>::pi));  // quick fade in, long bright life, fade out
            a *= 0.55f + 0.45f * (float) std::sin (t * (3.0 + p.ph) + p.ph * 7.0);     // twinkle
            // the dance: each soul sways and spirals at its own pace, wider and quicker with the music's excitement
            const float sway = 5.0f * s * (float) std::sin (t * 1.7 + p.ph * 5.0);   // a gentle drift, as in the first video
            const float x = c.cx + p.x * c.halfW * (1.0f - 0.55f * jlimit (0.0f, 1.0f, p.y)) + sway;
            const float y = c.bottom - p.y * h;
            if (y < c.top - 20 * s) continue;
            const Colour col = p.kind == 2 ? (p.ph > 3.0f ? Colours::white : goldHi) : (p.kind >= 3 ? Colour (0xffeaf6ff) : goldHi);
            fn (p, Point<float> (x, y), a, p.size * s * (p.kind == 1 ? 1.0f + 0.6f * euphoria : 1.0f), col);
        }
    }

    // the soul: a figure of light with opening wings, rising into the light (glow pass, then body pass)
    void soul (Graphics& g, const Column& c, bool glowPass) const
    {
        const float s = c.scale, h = c.bottom - c.top;
        const auto p = soulPos01();
        const float x = c.cx + p.x * c.halfW, y = c.bottom - p.y * h;
        const float e = 0.6f + 0.4f * (float) std::sin (t * 4.0);
        const float grow = (1.9f - 0.7f * soulT) * s;
        const float beat = 0.5f + 0.5f * (float) std::sin (t * 2.6);
        const float span = (40.0f + 22.0f * soulT + 10.0f * beat) * grow, lift = (18.0f + 12.0f * beat) * grow;
        if (glowPass)
        {
            dot (g, { x, y }, 170.0f * grow, gold.withAlpha (0.40f));
            dot (g, { x, y }, 80.0f * grow, Colours::white.withAlpha (0.65f));
            dot (g, { x, y - 20.0f * grow }, 50.0f * grow, goldHi.withAlpha (0.5f * e));
        }
        for (int side = -1; side <= 1; side += 2)
            for (int f = 0; f < 8; ++f)
            {
                const float k = (float) (f + 1) / 8.0f;
                const Point<float> tip (x + side * span * k, y - 6.0f * grow - lift * std::sin (k * MathConstants<float>::pi * 0.8f) + 10.0f * k * k * grow);
                if (glowPass) dot (g, tip, (24.0f - 9.0f * k) * grow, goldHi.withAlpha (0.6f * e));
                else          core (g, tip, (8.0f - 3.5f * k) * grow, Colours::white.withAlpha (0.9f * (1.0f - 0.4f * k)));
            }
        if (glowPass) return;
        for (int k = 0; k < 6; ++k)
            core (g, { x, y + (14.0f - 5.0f * k) * grow }, (10.0f + 2.5f * k) * grow, Colours::white);
        core (g, { x, y - 20.0f * grow }, 13.0f * grow, Colours::white);
        for (int k = 0; k < 14; ++k)   // halo: a ring of tiny lights over the head
        {
            const float a = (float) k * MathConstants<float>::twoPi / 14.0f;
            core (g, { x + 10.0f * grow * std::cos (a), y - 31.0f * grow + 3.5f * grow * std::sin (a) }, 3.2f * grow, goldHi.withAlpha (0.8f * e));
        }
    }

private:
    struct P { float x, y, vx, vy, life, max, size, ph; int kind; bool on; };   // x: -1..1 of the column, y: 0 bottom .. 1 top
    struct Ring { float r, a; bool on; };
    std::array<P, 360> ps {};   // at most 360 souls at once: calmer (Caleb: "too busy") and lighter on the CPU
    std::array<Ring, 8> rings {};
    int next = 0;
    float spawnAcc = 0, slowPk = -60, hitCool = 0, soulT = 0, soulCool = 0;
    Random rng { 3160 };
    const Colour gold { 0xffd9a650 }, goldHi { 0xfff6dc9a };
    mutable Image layer;

    // splat a soft dot (dot) or a bright-centred one (core) straight into the layer's pixels
    void core (Graphics&, Point<float> c, float size, Colour col) const { splat (c, size, col, coreLut); }
    void dot  (Graphics&, Point<float> c, float size, Colour col) const { splat (c, size, col, glowLut); }

    void splat (Point<float> c, float size, Colour col, const std::array<uint8_t, 256>& lut) const
    {
        if (px == nullptr) return;
        const float a0 = col.getFloatAlpha();
        if (a0 < 0.004f || size < 0.3f) return;
        const float cx = (c.x - lr.getX()) * q, cy = (c.y - lr.getY()) * q, r = jmax (0.6f, size * 0.5f * q);
        const int x0 = jmax (0, (int) (cx - r)), x1 = jmin (px->width - 1, (int) (cx + r) + 1);
        const int y0 = jmax (0, (int) (cy - r)), y1 = jmin (px->height - 1, (int) (cy + r) + 1);
        if (x0 > x1 || y0 > y1) return;
        const float inv = 255.0f / (r * r);
        const int A = (int) (a0 * 256.0f), R = col.getRed(), G = col.getGreen(), B = col.getBlue();
        uint16_t k8[256];                                        // coverage table for this dot's alpha
        for (int i = 0; i < 256; ++i) k8[i] = (uint16_t) ((A * lut[(size_t) i]) >> 8);
        for (int y = y0; y <= y1; ++y)
        {
            const float dy = (float) y + 0.5f - cy, rem = r * r - dy * dy;
            if (rem <= 0) continue;
            const float half = std::sqrt (rem);
            const int xa = jmax (x0, (int) (cx - half)), xb = jmin (x1, (int) (cx + half));
            auto* row = reinterpret_cast<PixelARGB*> (px->getLinePointer (y));
            const float dy2 = dy * dy;
            float dx = (float) xa + 0.5f - cx;
            for (int x = xa; x <= xb; ++x, dx += 1.0f)
            {
                const int ui = (int) ((dx * dx + dy2) * inv);
                if (ui > 255) continue;
                const int k = k8[ui];
                if (k == 0) continue;
                auto& d = row[x];
                const int ik = 256 - k;
                d.setARGB ((uint8_t) ((255 * k + d.getAlpha() * ik) >> 8), (uint8_t) ((R * k + d.getRed() * ik) >> 8),
                           (uint8_t) ((G * k + d.getGreen() * ik) >> 8), (uint8_t) ((B * k + d.getBlue() * ik) >> 8));
            }
        }
    }

    static std::array<uint8_t, 256> makeLut (bool sharp)
    {
        std::array<uint8_t, 256> l {};
        for (int i = 0; i < 256; ++i)
        {
            const float u = (float) i / 255.0f, d = std::sqrt (u);
            float v = sharp ? (d < 0.35f ? 1.0f : std::exp (-7.0f * (d - 0.35f)) * (1.0f - u))
                            : std::exp (-3.2f * d) * (1.0f - u) * 1.05f;
            l[(size_t) i] = (uint8_t) jlimit (0, 255, (int) (v * 255.0f));
        }
        return l;
    }
    const std::array<uint8_t, 256> glowLut = makeLut (false), coreLut = makeLut (true);
    mutable Image::BitmapData* px = nullptr;
    mutable Rectangle<float> lr;
    mutable float q = 1.0f;

    P& slot() { auto& p = ps[(size_t) next]; next = (next + 1) % (int) ps.size(); return p; }

    void spawn (int kind)
    {
        auto& p = slot();
        p = { (rng.nextFloat() * 2 - 1) * (kind == 1 ? 0.8f : 1.0f), rng.nextFloat() * 0.15f, 0, 0.10f + rng.nextFloat() * 0.12f,
              0, 2.5f + rng.nextFloat() * 3.0f, kind == 1 ? 14.0f + rng.nextFloat() * 10.0f : 6.0f + rng.nextFloat() * 6.0f, rng.nextFloat() * 6.28f, kind, true };
    }

    void spawnAt (Point<float> pos01, int kind)
    {
        auto& p = slot();
        p = { pos01.x + (rng.nextFloat() - 0.5f) * 0.1f, pos01.y - rng.nextFloat() * 0.02f, (rng.nextFloat() - 0.5f) * 0.1f, -0.02f - rng.nextFloat() * 0.05f,
              0, 0.8f + rng.nextFloat() * 0.8f, 9.0f + rng.nextFloat() * 8.0f, rng.nextFloat() * 6.28f, kind, true };
    }

    void burst (int n, int kind)
    {
        for (int i = 0; i < n; ++i)
        {
            auto& p = slot();
            if (kind == 2)
            {   // confetti from the light at the top, fanning out and drifting down
                const float a = rng.nextFloat() * MathConstants<float>::twoPi, v = 0.4f + rng.nextFloat() * 1.1f;
                p = { 0, 0.97f, std::cos (a) * v * 1.4f, std::sin (a) * v * 0.6f - 0.15f, 0, 1.8f + rng.nextFloat() * 2.2f,
                      7.0f + rng.nextFloat() * 9.0f, rng.nextFloat() * 6.28f, 2, true };
            }
            else if (kind == 4)   // the rapture: bright souls racing up from the whole staircase
                p = { (rng.nextFloat() * 2 - 1) * 0.9f, rng.nextFloat() * 0.2f, 0, 0.30f + rng.nextFloat() * 0.25f,
                      0, 1.4f + rng.nextFloat() * 0.8f, 9.0f + rng.nextFloat() * 8.0f, rng.nextFloat() * 6.28f, 4, true };
            else
                p = { (rng.nextFloat() * 2 - 1) * 0.5f, rng.nextFloat() * 0.08f, (rng.nextFloat() - 0.5f) * 0.4f, 0.25f + rng.nextFloat() * 0.3f,
                      0, 1.2f + rng.nextFloat() * 1.2f, 6.0f + rng.nextFloat() * 8.0f, rng.nextFloat() * 6.28f, 0, true };
        }
    }

    void startRing (float strength)
    {
        for (auto& r : rings) if (! r.on) { r = { 0.0f, strength, true }; return; }
    }

    Point<float> soulPos01() const
    {
        const float e = soulT * soulT * (3.0f - 2.0f * soulT);                       // smoothstep: lifts off gently, glides in
        return { 0.06f * (float) std::sin (soulT * 9.0f), 0.02f + 0.96f * e };
    }
};
} // namespace omega_ui
