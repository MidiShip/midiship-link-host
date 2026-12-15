// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DeviceView.h"

namespace
{
    // Layout in millimetres. The box is the real MidiShip-M top: 85 x 182 mm. Cable end at the top:
    // encoder top-left, OLED top-right, the four faders below them.
    constexpr float kBoxX = 0.0f, kBoxY = 0.0f, kBoxW = 85.0f, kBoxH = 148.0f, kFrontH = 5.0f;
    constexpr float kWinW = kBoxW;   // the case fills the window edge to edge
    constexpr float kFaderX[kNumFaders] = { 14.5f, 33.0f, 51.5f, 70.0f };
    constexpr float kSlotTop = 45.0f, kSlotBottom = 136.0f, kScrewTop = 40.0f, kScrewBottom = 141.0f;
    constexpr float kCapW = 11.0f, kCapH = 13.0f, kTravelTop = 53.0f, kTravel = 75.0f;    // the window shows 3/4 of the real 100 mm travel (more compact)
    constexpr float kOledX = 27.0f, kOledY = 5.0f, kOledW = 54.0f, kOledH = 28.0f;
    constexpr float kActX = 28.4f, kActY = 6.2f, kActW = 51.2f, kActH = 25.6f;            // 128 x 64 px, 0.4 mm
    constexpr float kKnobX = 14.5f, kKnobY = 19.0f, kKnobR = 8.0f;

    const juce::Colour oledOn   { 0xff6fd6ff };

    constexpr juce::uint32 kHoldMs = 1200;      // HOLD_TIME
    constexpr juce::uint32 kClickGapMs = 300;   // clicks are counted until this pause
    constexpr juce::uint32 kFastMs = 30;        // FAST_TIME

    juce::uint32 nowMs() { return juce::Time::getMillisecondCounter(); }

}

//==============================================================================
//==============================================================================
// Searchable synth parameter list (in a CallOutBox)
namespace
{
    juce::String u8 (const char* s) { return juce::String::fromUTF8 (s); }
    juce::String slotName (int s) { return s == kEncSlot ? juce::String ("Encoder") : juce::String ("Fader ") + juce::String (s + 1); }
}

class ParamPicker : public juce::Component,
                    private juce::ListBoxModel
{
public:
    ParamPicker (const juce::StringArray& names, int current, std::function<void (int)> chosen)
        : all (names), currentIndex (current), onChosen (std::move (chosen))
    {
        search.setTextToShowWhenEmpty (juce::String::fromUTF8 ("Search parameter…"), kDim);
        search.onTextChange = [this] { refilter(); };
        search.onReturnKey = [this] { if (filtered.size() > 1) choose (filtered[1]); };
        addAndMakeVisible (search);
        list.setModel (this);
        list.setRowHeight (20);
        list.setColour (juce::ListBox::backgroundColourId, juce::Colour (0xff1d1d20));
        addAndMakeVisible (list);
        refilter();
        setSize (320, 420);
    }

    void resized() override
    {
        auto b = getLocalBounds().reduced (4);
        search.setBounds (b.removeFromTop (26));
        b.removeFromTop (4);
        list.setBounds (b);
    }
    void parentHierarchyChanged() override { search.grabKeyboardFocus(); }

private:
    static inline const juce::Colour kText { 0xffd9dade }, kDim { 0xff8a8c92 }, kAccent { 0xff6fd6ff };

    void refilter()
    {
        filtered.clearQuick();
        filtered.add (-1);   // "not bound"
        const auto q = search.getText().trim();
        for (int i = 0; i < all.size(); ++i)
            if (q.isEmpty() || all[i].containsIgnoreCase (q) || juce::String (i) == q)
                filtered.add (i);
        list.updateContent();
        const int sel = filtered.indexOf (currentIndex);
        if (sel >= 0) { list.selectRow (sel); list.scrollToEnsureRowIsOnscreen (sel); }
        else list.deselectAllRows();
    }

    int getNumRows() override { return filtered.size(); }
    void paintListBoxItem (int rowNumber, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (! juce::isPositiveAndBelow (rowNumber, filtered.size())) return;
        const int i = filtered[rowNumber];
        if (selected) g.fillAll (kAccent.withAlpha (0.25f));
        g.setColour (i < 0 ? kDim : kText);
        g.setFont (juce::FontOptions (13.0f));
        const auto text = i < 0 ? juce::String::fromUTF8 ("— not bound (CC)") : juce::String (i) + ":  " + all[i];
        g.drawText (text, 6, 0, w - 8, h, juce::Justification::centredLeft, true);
    }
    void listBoxItemClicked (int rowNumber, const juce::MouseEvent&) override { pick (rowNumber); }
    void returnKeyPressed (int rowNumber) override { pick (rowNumber); }
    void pick (int rowNumber)
    {
        if (juce::isPositiveAndBelow (rowNumber, filtered.size())) choose (filtered[rowNumber]);
    }
    void choose (int index)
    {
        auto cb = onChosen;
        if (auto* box = findParentComponentOfClass<juce::CallOutBox>()) box->dismiss();
        if (cb) cb (index);
    }

    juce::StringArray all;
    juce::Array<int> filtered;
    int currentIndex;
    std::function<void (int)> onChosen;
    juce::TextEditor search;
    juce::ListBox list;
};

//==============================================================================
DeviceView::DeviceView (LinkHostProcessor& p)
    : proc (p)
{
    if (! proc.ui.splashShown)
    {
        proc.ui.splashShown = true;
        proc.ui.showSplash();
    }
    startTimerHz (60);
}

DeviceView::~DeviceView()
{
    for (int i = 0; i < kNumSlots; ++i) proc.uiEndGesture (i);
}

//==============================================================================
float DeviceView::k() const                        { return (float) getWidth() / kWinW; }
juce::Point<float> DeviceView::boxOrigin() const   { return { kBoxX * k(), kBoxY * k() }; }
juce::Point<float> DeviceView::mm (float x, float y) const { return boxOrigin() + juce::Point<float> (x * k(), y * k()); }
juce::Rectangle<float> DeviceView::mmRect (float x, float y, float w, float h) const
{
    return { mm (x, y).x, mm (x, y).y, w * k(), h * k() };
}

float DeviceView::faderNorm (int i) const
{
    if (proc.ui.mode == ShipUi::Mode::edit) return (float) proc.ui.editPos7[i] / 127.0f;
    return proc.slotNorm (i);
}

float DeviceView::capCentreY (float norm) const
{
    return mm (0, kTravelTop + (1.0f - norm) * kTravel).y;
}

int DeviceView::faderAt (juce::Point<float> p) const
{
    for (int i = 0; i < kNumFaders; ++i)
    {
        const auto c = mm (kFaderX[i], 0);
        if (std::abs (p.x - c.x) < 7.0f * k() && p.y > mm (0, kSlotTop - 4).y && p.y < mm (0, kSlotBottom + 4).y)
            return i;
    }
    return -1;
}

bool DeviceView::onKnob (juce::Point<float> p) const  { return p.getDistanceFrom (mm (kKnobX, kKnobY)) < (kKnobR + 1.5f) * k(); }
bool DeviceView::onOled (juce::Point<float> p) const  { return mmRect (kOledX, kOledY, kOledW, kOledH).contains (p); }

void DeviceView::resized()
{
    // matte powder-coat texture for the top surface
    const int w = juce::jmax (1, juce::roundToInt (kBoxW * k())), h = juce::jmax (1, juce::roundToInt (kBoxH * k()));
    noise = juce::Image (juce::Image::ARGB, w, h, true);
    juce::Random rng (0x5eed);
    juce::Image::BitmapData bd (noise, juce::Image::BitmapData::writeOnly);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const auto r = rng.nextFloat();
            if (r < 0.18f)      bd.setPixelColour (x, y, juce::Colours::white.withAlpha (0.035f));
            else if (r < 0.36f) bd.setPixelColour (x, y, juce::Colours::black.withAlpha (0.10f));
        }
}

//==============================================================================
void DeviceView::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    juce::ignoreUnused (b);
    g.fillAll (juce::Colour (0xff0b0b0c));   // no margins: the window is the case

    drawBox (g);
    drawOled (g);
    drawKnob (g);
    for (int i = 0; i < kNumFaders; ++i) drawFader (g, i);

    // status LED under the encoder: lit = this track drives MidiShip-M
    const auto led = mm (kKnobX, kKnobY + kKnobR + 4.0f);
    const float lr = 0.75f * k();
    shownDriving = proc.drivesDevice();
    if (shownDriving)
    {
        g.setColour (juce::Colour (0xff3cff7a).withAlpha (0.25f));
        g.fillEllipse (led.x - lr * 2.2f, led.y - lr * 2.2f, lr * 4.4f, lr * 4.4f);
    }
    g.setColour (shownDriving ? juce::Colour (0xff5dff8f) : juce::Colour (0xff1f2a22));
    g.fillEllipse (led.x - lr, led.y - lr, lr * 2, lr * 2);
    g.setColour (juce::Colours::black.withAlpha (0.6f));
    g.drawEllipse (led.x - lr, led.y - lr, lr * 2, lr * 2, 0.6f);
}

void DeviceView::drawBox (juce::Graphics& g)
{
    const float K = k(), r = 0.0f;   // square: the case edge is the window edge
    const auto top   = mmRect (0, 0, kBoxW, kBoxH);
    const auto whole = mmRect (0, 0, kBoxW, kBoxH + kFrontH);

    // side face (box height) seen below the top
    juce::Path front;
    front.addRoundedRectangle (whole.getX(), whole.getY(), whole.getWidth(), whole.getHeight(), r, r, false, false, true, true);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1c1c1e), 0, top.getBottom(),
                                             juce::Colour (0xff0b0b0c), 0, whole.getBottom(), false));
    g.fillPath (front);

    // top surface: matte black powder coat
    juce::Path topPath;
    topPath.addRoundedRectangle (top, r);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff27272a), top.getX(), top.getY(),
                                             juce::Colour (0xff141415), top.getRight(), top.getBottom(), false));
    g.fillPath (topPath);
    {
        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (topPath);
        g.drawImageAt (noise, juce::roundToInt (top.getX()), juce::roundToInt (top.getY()));
    }
    g.setColour (juce::Colours::white.withAlpha (0.10f));
    g.drawLine (top.getX() + r, top.getY() + 0.6f, top.getRight() - r, top.getY() + 0.6f, 1.0f);
    g.setColour (juce::Colours::black.withAlpha (0.6f));
    g.drawRoundedRectangle (top, r, 1.0f);

    // fader slots and screws
    for (int i = 0; i < kNumFaders; ++i)
    {
        const float x = kFaderX[i];
        auto slot = mmRect (x - 1.1f, kSlotTop, 2.2f, kSlotBottom - kSlotTop);
        g.setColour (juce::Colour (0xff030303));
        g.fillRoundedRectangle (slot, 1.1f * K);
        g.setColour (juce::Colours::white.withAlpha (0.07f));
        g.drawLine (slot.getRight() + 0.5f, slot.getY() + K, slot.getRight() + 0.5f, slot.getBottom() - K, 1.0f);

        for (float sy : { kScrewTop, kScrewBottom })
        {
            const auto c = mm (x, sy);
            const float sr = 1.25f * K;
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff4a4a4d), c.x - sr * 0.5f, c.y - sr * 0.5f,
                                                     juce::Colour (0xff0d0d0e), c.x + sr, c.y + sr, true));
            g.fillEllipse (c.x - sr, c.y - sr, sr * 2, sr * 2);
            juce::Path hex;
            hex.addPolygon (c, 6, sr * 0.48f);
            g.setColour (juce::Colour (0xff050505));
            g.fillPath (hex);
        }
    }
}

void DeviceView::drawFader (juce::Graphics& g, int i)
{
    const float K = k();
    const float cx = mm (kFaderX[i], 0).x, cy = capCentreY (faderNorm (i));
    const juce::Rectangle<float> cap (cx - kCapW * 0.5f * K, cy - kCapH * 0.5f * K, kCapW * K, kCapH * K);
    const float r = 1.2f * K;

    juce::Path p;
    p.addRoundedRectangle (cap, r);
    juce::DropShadow (juce::Colours::black.withAlpha (0.75f), juce::roundToInt (2.6f * K), { 0, juce::roundToInt (1.6f * K) }).drawForPath (g, p);

    // brushed aluminium with a concave grip: light edges, darker middle
    juce::ColourGradient grad (juce::Colour (0xfffbfbfb), 0, cap.getY(), juce::Colour (0xffe2e3e5), 0, cap.getBottom(), false);
    grad.addColour (0.16, juce::Colour (0xffdcdde0));
    grad.addColour (0.47, juce::Colour (0xff8d8f93));
    grad.addColour (0.53, juce::Colour (0xff9fa1a5));
    grad.addColour (0.85, juce::Colour (0xffd0d1d4));
    g.setGradientFill (grad);
    g.fillPath (p);

    {
        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (p);
        juce::Random rng (77 + i);
        for (int n = 0; n < 26; ++n)
        {
            const float y = cap.getY() + rng.nextFloat() * cap.getHeight();
            g.setColour ((n & 1 ? juce::Colours::white : juce::Colours::black).withAlpha (0.06f));
            g.drawHorizontalLine (juce::roundToInt (y), cap.getX(), cap.getRight());
        }
    }

    g.setColour (juce::Colours::black.withAlpha (0.55f));
    g.fillRect (cap.getX() + 0.8f * K, cy - 0.17f * K, cap.getWidth() - 1.6f * K, juce::jmax (1.0f, 0.34f * K));
    g.setColour (juce::Colour (0xff5d5e61).withAlpha (0.8f));
    g.drawRoundedRectangle (cap, r, 0.8f);

    const bool touched = proc.uiGestureActive (i) || proc.hwTouched[i].load();
    if (touched)
    {
        g.setColour (oledOn.withAlpha (0.8f));
        g.drawRoundedRectangle (cap.expanded (0.5f * K), r * 1.3f, 1.2f);
    }
}

void DeviceView::drawOled (juce::Graphics& g)
{
    const float K = k();
    auto bezel = mmRect (kOledX, kOledY, kOledW, kOledH);
    g.setColour (juce::Colour (0xff09090a));
    g.fillRoundedRectangle (bezel, 0.6f * K);
    g.setColour (juce::Colour (0xff36373a));
    g.drawRoundedRectangle (bezel, 0.6f * K, 0.8f);

    const auto act = mmRect (kActX, kActY, kActW, kActH);
    g.setColour (juce::Colour (0xff020305));
    g.fillRect (act.expanded (0.3f * K));

    const float px = act.getWidth() / 128.0f, py = act.getHeight() / 64.0f;
    // Cell edges are snapped to physical screen pixels: with fractional display scaling (Windows 125 %/150 %)
    // unsnapped cells of ~1.5 px leave whole rows/columns blank. The dark gap between dots is drawn
    // only when a dot is at least 4 physical pixels wide.
    const float phys = juce::jmax (0.1f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto snap = [phys] (float v) { return std::round (v * phys) / phys; };
    const bool gaps = px * phys >= 4.0f && py * phys >= 4.0f;
    const float gap = 1.0f / phys;
    juce::RectangleList<float> glow, lit;
    const auto& pix = proc.ui.pixels;
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 128; ++x)
            if (pix[y][x])
            {
                const float x0 = snap (act.getX() + x * px), x1 = snap (act.getX() + (x + 1) * px);
                const float y0 = snap (act.getY() + y * py), y1 = snap (act.getY() + (y + 1) * py);
                const auto cell = juce::Rectangle<float>::leftTopRightBottom (x0, y0, x1, y1);
                lit.addWithoutMerging (gaps ? cell.withTrimmedRight (gap).withTrimmedBottom (gap) : cell);
                glow.addWithoutMerging (cell.expanded (px * 0.35f, py * 0.35f));
            }
    g.setColour (oledOn.withAlpha (0.10f));
    g.fillRectList (glow);
    g.setColour (oledOn);
    g.fillRectList (lit);

    g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.06f), 0, bezel.getY(),
                                             juce::Colours::transparentWhite, 0, bezel.getCentreY(), false));
    g.fillRoundedRectangle (bezel.reduced (0.6f * K), 0.5f * K);
}

void DeviceView::drawKnob (juce::Graphics& g)
{
    const float K = k();
    const auto c = mm (kKnobX, kKnobY);
    const float R = kKnobR * K, rTop = 6.3f * K;

    juce::Path outer;
    outer.addEllipse (c.x - R, c.y - R, R * 2, R * 2);
    juce::DropShadow (juce::Colours::black.withAlpha (0.8f), juce::roundToInt (3.5f * K), { juce::roundToInt (0.6f * K), juce::roundToInt (2.0f * K) }).drawForPath (g, outer);

    // knurled side seen from above
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xffe9eaec), c.x - R, c.y - R,
                                             juce::Colour (0xff77797d), c.x + R, c.y + R, false));
    g.fillPath (outer);
    const int ridges = 64;
    for (int n = 0; n < ridges; ++n)
    {
        const float a = shownKnobAngle + juce::MathConstants<float>::twoPi * (float) n / ridges;
        const auto p1 = c.getPointOnCircumference (rTop + 0.2f * K, a), p2 = c.getPointOnCircumference (R - 0.3f, a);
        g.setColour ((n & 1) ? juce::Colours::white.withAlpha (0.45f) : juce::Colour (0xff3d3e41).withAlpha (0.55f));
        g.drawLine ({ p1, p2 }, juce::jmax (0.7f, 0.22f * K));
    }
    g.setColour (juce::Colours::black.withAlpha (0.35f));
    g.drawEllipse (c.x - R, c.y - R, R * 2, R * 2, 0.8f);

    // top face: plain aluminium, nothing on it
    g.setColour (juce::Colour (0xffd3d4d7));
    g.fillEllipse (c.x - rTop, c.y - rTop, rTop * 2, rTop * 2);
    g.setColour (juce::Colours::black.withAlpha (0.25f));
    g.drawEllipse (c.x - rTop, c.y - rTop, rTop * 2, rTop * 2, 0.8f);
}

//==============================================================================
void DeviceView::timerCallback()
{
    const auto now = nowMs();

    // encoder button: hold and click counting (EncButton: hold(), hasClicks(n))
    if (knobDown && ! knobDragged && ! knobHoldFired && now - knobDownMs >= kHoldMs)
    {
        knobHoldFired = true;
        clickCount = 0;
        proc.ui.hold();
    }
    if (clickCount > 0 && ! knobDown && now - lastClickMs > kClickGapMs)
    {
        const int n = clickCount;
        clickCount = 0;
        proc.ui.clicks (n);
    }
    for (int i = 0; i < kNumFaders; ++i)
        if (wheelGestureUntil[i] != 0 && now >= wheelGestureUntil[i])
        {
            wheelGestureUntil[i] = 0;
            if (dragFader != i) proc.uiEndGesture (i);
        }

    bool dirty = proc.drivesDevice() != shownDriving;

    // the hardware encoder (or automation) changed the value: turn the knob one detent per step
    const int enc7 = proc.value7 (kEncSlot);
    if (shownEnc7 < 0) shownEnc7 = enc7;
    if (enc7 != shownEnc7)
    {
        knobAngle += (float) juce::jlimit (-6, 6, enc7 - shownEnc7) * juce::MathConstants<float>::twoPi / 24.0f;
        shownEnc7 = enc7;
    }
    if (std::abs (knobAngle - shownKnobAngle) > 0.002f)
    {
        shownKnobAngle += (knobAngle - shownKnobAngle) * 0.45f;   // smooth turn, visible motion
        dirty = true;
    }
    if (proc.ui.version.load() != shownOledVersion) { shownOledVersion = proc.ui.version.load(); dirty = true; }
    for (int i = 0; i < kNumFaders; ++i)
    {
        const float n = faderNorm (i);
        const bool t = proc.uiGestureActive (i) || proc.hwTouched[i].load();
        if (! juce::approximatelyEqual (n, shownNorm[i]) || t != shownTouch[i]) { shownNorm[i] = n; shownTouch[i] = t; dirty = true; }
    }
    if (dirty) repaint();

}

//==============================================================================
void DeviceView::knobTurn (bool right, bool pressed)
{
    const auto now = nowMs();
    const bool fast = now - lastTurnMs < kFastMs;
    lastTurnMs = now;
    knobAngle += (right ? 1.0f : -1.0f) * juce::MathConstants<float>::twoPi / 24.0f;   // 24 detents
    proc.ui.turn (right, pressed, fast);
    shownEnc7 = proc.value7 (kEncSlot);   // our own turn: don't rotate a second time in the timer
    repaint();
}

void DeviceView::mouseDown (const juce::MouseEvent& e)
{
    proc.claimByUser();   // working in this window = this track drives MidiShip-M
    const auto p = e.position;
    const int f = faderAt (p);

    if (e.mods.isPopupMenu())
    {
        showMenu (f >= 0 ? f : (onKnob (p) ? kEncSlot : -1));
        return;
    }

    if (onOled (p))
    {
        oledClick (p);
        return;
    }

    if (onKnob (p))
    {
        knobDown = true;
        knobDragged = false;
        knobHoldFired = false;
        knobDownMs = nowMs();
        knobAccum = 0.0f;
        lastDragY = p.y;
        lastDragX = p.x;
        return;
    }

    if (f >= 0)
    {
        dragFader = f;
        const float cy = capCentreY (faderNorm (f));
        dragOffsetPx = std::abs (p.y - cy) < kCapH * 0.5f * k() ? p.y - cy : 0.0f;
        dragStartNorm = faderNorm (f);
        dragStartY = p.y;
        if (proc.ui.mode != ShipUi::Mode::edit) proc.uiBeginGesture (f);
        else proc.ui.setTouch (f, true);
        mouseDrag (e);
    }
}

void DeviceView::mouseDrag (const juce::MouseEvent& e)
{
    const auto p = e.position;

    if (knobDown)
    {
        if (! knobDragged && e.getDistanceFromDragStart() < 4) return;   // a click may wobble a few pixels
        knobAccum += (lastDragY - p.y) + (p.x - lastDragX) * 0.5f;
        lastDragY = p.y;
        lastDragX = p.x;
        const float step = 1.6f * k();
        const bool pressed = e.mods.isShiftDown() || e.mods.isAltDown();
        while (std::abs (knobAccum) >= step)
        {
            const bool right = knobAccum > 0;
            knobAccum -= right ? step : -step;
            knobDragged = true;
            knobTurn (right, pressed);
        }
        return;
    }

    if (dragFader < 0) return;
    const float travelPx = kTravel * k();
    float norm;
    if (e.mods.isShiftDown())
        norm = dragStartNorm - (p.y - dragStartY) / travelPx * 0.2f;   // fine
    else
        norm = 1.0f - ((p.y - dragOffsetPx) - mm (0, kTravelTop).y) / travelPx;
    norm = juce::jlimit (0.0f, 1.0f, norm);

    if (proc.ui.mode == ShipUi::Mode::edit)
        proc.ui.editFader (dragFader, juce::roundToInt (norm * 127.0f));
    else
        proc.uiSetValue (dragFader, norm);
    repaint();
}

void DeviceView::mouseUp (const juce::MouseEvent& e)
{
    if (knobDown)
    {
        knobDown = false;
        if (! knobDragged && ! knobHoldFired && ! e.mods.isPopupMenu())
        {
            ++clickCount;
            lastClickMs = nowMs();
        }
        return;
    }
    if (dragFader >= 0)
    {
        proc.uiEndGesture (dragFader);
        proc.ui.setTouch (dragFader, false);
        dragFader = -1;
    }
}

void DeviceView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const auto p = e.position;
    const float d = w.deltaY + w.deltaX;
    if (onKnob (p))
    {
        wheelAccum += w.isReversed ? -d : d;
        const bool pressed = e.mods.isShiftDown() || e.mods.isAltDown();
        while (std::abs (wheelAccum) >= 0.07f)
        {
            const bool right = wheelAccum > 0;
            wheelAccum -= right ? 0.07f : -0.07f;
            knobTurn (right, pressed);
        }
        return;
    }
    const int f = faderAt (p);
    if (f < 0) return;
    const float norm = juce::jlimit (0.0f, 1.0f, faderNorm (f) + d * 0.25f);
    if (proc.ui.mode == ShipUi::Mode::edit)
    {
        proc.ui.editFader (f, juce::roundToInt (norm * 127.0f));
    }
    else
    {
        proc.uiBeginGesture (f);
        proc.uiSetValue (f, norm);
        wheelGestureUntil[f] = nowMs() + 400;
    }
    repaint();
}

//==============================================================================
// Click on the OLED: the CC number of a fader, "Preset:N", "Ch:C" or "Enc: N" opens a picker.
void DeviceView::oledClick (juce::Point<float> p)
{
    auto& ui = proc.ui;
    if (ui.mode == ShipUi::Mode::service || ui.busy()) return;
    const auto act = mmRect (kActX, kActY, kActW, kActH);
    const int ox = (int) ((p.x - act.getX()) / act.getWidth() * 128.0f);
    const int oy = (int) ((p.y - act.getY()) / act.getHeight() * 64.0f);
    auto& pr = proc.presets[proc.currentPreset];

    auto pick = [this] (int lo, int hi, int current, int offset, int columns, std::function<void (int)> set)
    {
        juce::PopupMenu m;
        for (int v = lo; v <= hi; ++v)
            m.addItem (juce::String (v + offset), true, v == current, [set, v] { set (v); });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition()
                             .withMinimumNumColumns (columns).withMaximumNumColumns (columns));
    };
    auto changed = [this] { proc.applyPresetFromUser(); repaint(); };

    if (oy < 16)   // header: " Preset:N" or "Pr:N  Ch:C"
    {
        if (proc.extended.load() && ox >= 70)
            pick (0, 15, pr.channel, 1, 4, [this, changed] (int v) { proc.presets[proc.currentPreset].channel = v; changed(); });
        else
            pick (0, kNumPresets - 1, proc.currentPreset, 1, 2, [this, changed] (int v)
            {
                proc.currentPreset = v;
                proc.ui.view = ShipUi::View::faders;
                changed();
            });
        return;
    }
    if (oy < 48) return;

    // control label: in names mode pick a synth parameter, otherwise the CC number
    const int slot = ui.view == ShipUi::View::encoder ? kEncSlot : juce::jlimit (0, kNumFaders - 1, ox / 32);
    if (ui.mode == ShipUi::Mode::normal && proc.showParamNames.load() && proc.hasInstrument())
    {
        showParamPicker (slot);
        return;
    }
    if (slot == kEncSlot)   // "Enc:N"
    {
        pick (0, 95, pr.encCC, 0, 8, [this, changed] (int v) { proc.presets[proc.currentPreset].encCC = v; changed(); });
        return;
    }
    pick (0, 95, pr.faderCC[slot], 0, 8, [this, changed, slot] (int v) { proc.presets[proc.currentPreset].faderCC[slot] = v; changed(); });
}

juce::Rectangle<int> DeviceView::slotScreenBounds (int slot) const
{
    juce::Rectangle<float> r;
    if (slot == kEncSlot) r = mmRect (kKnobX - kKnobR, kKnobY - kKnobR, 2.0f * kKnobR, 2.0f * kKnobR);
    else r = mmRect (kActX + kActW * (float) slot / 4.0f, kActY, kActW / 4.0f, kActH);
    return localAreaToGlobal (r.getSmallestIntegerContainer());
}

void DeviceView::showParamPicker (int slot)
{
    if (! proc.hasInstrument())
    {
        juce::PopupMenu m;
        m.addItem (juce::String ("Load an instrument first"), false, false, nullptr);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
        return;
    }
    auto picker = std::make_unique<ParamPicker> (proc.instrumentParamNames(), proc.rowTargetIndex (slot),
                                                 [this, slot] (int index) { proc.bindRow (slot, index); repaint(); });
    juce::CallOutBox::launchAsynchronously (std::move (picker), slotScreenBounds (slot), nullptr);
}

juce::PopupMenu DeviceView::instrumentMenu()
{
    auto& sc = *proc.scanner;
    auto types = sc.getInstruments();
    std::map<juce::String, juce::Array<juce::PluginDescription>> byMaker;
    for (auto& t : types) byMaker[t.manufacturerName.isNotEmpty() ? t.manufacturerName : juce::String ("(no manufacturer)")].add (t);

    juce::PopupMenu m;
    const auto current = proc.hasInstrument() ? proc.getInstrument()->getPluginDescription() : juce::PluginDescription();
    for (auto& [maker, list] : byMaker)
    {
        std::sort (list.begin(), list.end(), [] (const auto& a, const auto& b) { return a.name.compareNatural (b.name) < 0; });
        juce::PopupMenu sub;
        for (auto& t : list)
        {
            const auto fmt = t.pluginFormatName == "AudioUnit" ? juce::String ("AU") : t.pluginFormatName;
            const bool ticked = proc.hasInstrument() && current.fileOrIdentifier == t.fileOrIdentifier;
            sub.addItem (t.name + "  (" + fmt + ")", true, ticked, [this, t] { proc.loadInstrument (t, nullptr, true); });
        }
        m.addSubMenu (maker, sub, true, nullptr, proc.hasInstrument() && current.manufacturerName == maker);
    }
    if (types.isEmpty()) m.addItem (juce::String ("No instruments found"), false, false, nullptr);

    m.addSeparator();
    if (sc.isScanning())
        m.addItem (juce::String ("Stop VST3 scan (") + juce::String (juce::roundToInt (sc.scanProgress() * 100.0f)) + "%)",
                   [&sc] { sc.cancelScan(); });
    else
        m.addItem (sc.vst3Scanned() ? juce::String ("Rescan VST3 (new/changed)") : juce::String::fromUTF8 ("Scan VST3 instruments…"),
                   [&sc] { sc.startVst3Scan(); });
    if (sc.numBlacklisted() > 0)
        m.addItem (juce::String ("Clear VST3 blacklist (") + juce::String (sc.numBlacklisted()) + ")", [&sc] { sc.clearBlacklist(); });
    return m;
}

void DeviceView::showMenu (int forSlot)
{
    juce::PopupMenu m;
    const bool has = proc.hasInstrument();

    // --- fader / encoder under the mouse ---
    if (forSlot >= 0)
    {
        auto pname = proc.slotParamName (forSlot);
        m.addSectionHeader (slotName (forSlot) + ": " + (pname.isNotEmpty() ? pname : u8 ("CC ")
                            + juce::String (forSlot == kEncSlot ? proc.presets[proc.currentPreset].encCC
                                                                : proc.presets[proc.currentPreset].faderCC[forSlot])));
        m.addItem (juce::String::fromUTF8 ("Bind synth parameter…"), has, false, [this, forSlot] { showParamPicker (forSlot); });
        m.addItem (juce::String ("Learn: move a knob in the synth window"), has, proc.learnRow.load() == forSlot, [this, forSlot]
        {
            if (proc.learnRow.load() == forSlot) { proc.cancelParamLearn(); return; }
            proc.startParamLearn (forSlot);
            proc.showSynthWindow();
        });
        m.addItem (juce::String ("Unbind parameter (back to CC)"), proc.row (forSlot).hasParam(), false, [this, forSlot] { proc.bindRow (forSlot, -1); });
        m.addItem (juce::String ("Learn CC: next CC from MidiShip-M"), true, proc.learnSlot.load() == forSlot, [this, forSlot]
        {
            if (proc.learnSlot.load() == forSlot) proc.cancelLearn(); else proc.startLearn (forSlot);
        });
        juce::PopupMenu cc;
        auto& pr = proc.presets[proc.currentPreset];
        const int cur = forSlot == kEncSlot ? pr.encCC : pr.faderCC[forSlot];
        for (int v = 0; v <= 95; ++v)
        {
            if (v > 0 && v % 16 == 0) cc.addColumnBreak();
            cc.addItem (juce::String (v), true, v == cur, [this, forSlot, v]
            {
                auto& p = proc.presets[proc.currentPreset];
                (forSlot == kEncSlot ? p.encCC : p.faderCC[forSlot]) = v;
                proc.applyPresetFromUser();
                repaint();
            });
        }
        m.addSubMenu (juce::String ("CC number (preset ") + juce::String (proc.currentPreset + 1) + ")", cc);
        m.addSeparator();
    }
    else if (proc.learnRow.load() >= 0 || proc.learnSlot.load() >= 0)
    {
        m.addItem (juce::String ("Cancel Learn"), [this] { proc.cancelParamLearn(); proc.cancelLearn(); });
        m.addSeparator();
    }

    // --- instrument ---
    if (LinkHostProcessor::kMidiFxBuild)
    {
        m.addSectionHeader (juce::String ("MIDI FX: faders send CC to the instrument"));
        m.addItem (juce::String ("In the synth: MIDI Learn, or Logic Smart Controls"), false, false, nullptr);
    }
    else
    {
    m.addSectionHeader (has ? juce::String ("Synth: ") + proc.instrumentName()
                            : (proc.isLoading() ? juce::String::fromUTF8 ("Loading: ") + proc.instrumentName() : juce::String ("No synth loaded")));
    if (proc.loadError.isNotEmpty() && ! has) m.addItem (proc.loadError, false, false, nullptr);
    {
        // A: a plug-in hosted inside Link Host; B: the faders drive the other plug-ins on this track through the DAW
        juce::PopupMenu src;
        const bool daw = proc.isDawInstrument();
        src.addItem (juce::String ("Hosted plug-in"), true, ! daw, [this] { if (proc.isDawInstrument()) proc.unloadInstrument(); });
        const bool canDaw = proc.canUseDawInstrument();
        src.addItem (! canDaw ? juce::String ("DAW instrument (REAPER and Cubase only)")
                     : proc.hostIsCubase() ? juce::String ("DAW instrument (Quick Controls of the selected track)")
                                           : juce::String ("DAW instrument (plug-ins on this track)"),
                     canDaw, daw, [this] { if (! proc.isDawInstrument()) proc.useDawInstrument(); });
        m.addSubMenu (juce::String ("Instrument source"), src);
    }
    if (proc.isDawInstrument())
        m.addItem (juce::String ("Show track plug-in window"), has, false, [this] { proc.showSynthWindow(); });
    else
    {
        m.addSubMenu (has ? juce::String ("Replace instrument") : juce::String ("Load instrument"), instrumentMenu());
        m.addItem (juce::String ("Show instrument window"), has, false, [this] { proc.showSynthWindow(); });
        m.addItem (juce::String ("Unload instrument"), has, false, [this] { proc.unloadInstrument(); });
    }
    }
    m.addSeparator();

    // --- presets and screen ---
    juce::PopupMenu presets;
    for (int i = 0; i < kNumPresets; ++i)
        presets.addItem (juce::String ("Preset ") + juce::String (i + 1), true, i == proc.currentPreset, [this, i]
        {
            proc.currentPreset = i;
            proc.ui.view = ShipUi::View::faders;
            proc.applyPresetFromUser();
            repaint();
        });
    m.addSubMenu (juce::String ("Preset: ") + juce::String (proc.currentPreset + 1), presets);
    juce::PopupMenu labels;
    labels.addItem (juce::String ("Synth parameter name"), true, proc.showParamNames.load(), [this] { proc.showParamNames = true; });
    labels.addItem (juce::String ("CC number"), true, ! proc.showParamNames.load(), [this] { proc.showParamNames = false; });
    m.addSubMenu (juce::String ("Screen labels"), labels);
    m.addSubMenu (juce::String ("Settings"), settingsMenu());

    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
}

juce::PopupMenu DeviceView::settingsMenu()
{
    juce::PopupMenu m, ports, learn, offset, release, resend;
    auto& port = *proc.port;

    const auto names = port.getDestinationNames();
    const auto pref = port.getPreferredName();
    for (int i = 0; i < names.size(); ++i)
        ports.addItem (names[i], true, names[i] == pref || names[i] == port.getConnectedName(),
                       [this, n = names[i]] { proc.port->setPreferredName (n); });
    if (names.isEmpty()) ports.addItem (juce::String ("No MIDI ports"), false, false, nullptr);
    ports.addSeparator();
    ports.addItem (juce::String ("Refresh list"), [this] { proc.port->rescanNow(); });
    m.addSubMenu (juce::String ("MidiShip-M MIDI port"), ports);
    {
        // port to the Cubase MIDI Remote script: any virtual port; Auto finds it by the script's beacon
        juce::PopupMenu host;
        const auto choice = port.getHostPortChoice(), found = port.getHostPortName();
        host.addItem (found.isNotEmpty() && port.surfaceHandshake() ? "Auto (found: " + found + ")" : juce::String ("Auto"),
                      true, choice.isEmpty(), [this] { proc.port->setHostPortChoice ({}); });
        host.addSeparator();
        for (auto& n : port.getHostPortCandidates())
            host.addItem (n, true, n == choice, [this, n] { proc.port->setHostPortChoice (n); });
        host.addSeparator();
        host.addItem (juce::String ("Rescan"), [this] { proc.port->rescanHostPort (true); });
        m.addSubMenu (juce::String ("Cubase link port"), host);
    }
    m.addSeparator();

    for (int i = 0; i < kNumSlots; ++i)
        learn.addItem (slotName (i), true, proc.learnSlot.load() == i, [this, i] { proc.startLearn (i); });
    m.addSubMenu (juce::String ("Learn CC (current preset)"), learn);
    m.addItem (juce::String ("Edit CC (hold encoder)"), proc.ui.mode != ShipUi::Mode::service, proc.ui.mode == ShipUi::Mode::edit,
               [this] { proc.ui.hold(); });
    m.addItem (juce::String ("Service menu (10 clicks)"), proc.ui.mode == ShipUi::Mode::normal, false, [this] { proc.ui.clicks (10); });
    m.addSeparator();

    m.addItem ("14-bit CC", true, proc.cc14.load(), [this] { proc.cc14 = ! proc.cc14.load(); proc.applyPreset (true); });
    m.addItem (juce::String ("Encoder click sends all CC (Send All CC)"), true, proc.sendAllCC.load(), [this] { proc.sendAllCC = ! proc.sendAllCC.load(); });
    m.addItem (juce::String ("Show MIDI channel (5 clicks)"), true, proc.extended.load(), [this] { proc.extended = ! proc.extended.load(); proc.ui.presetsChangedExternally(); });
    m.addItem (juce::String::fromUTF8 ("Unbound faders send CC to the synth"), true, proc.thruToInstrument.load(), [this] { proc.thruToInstrument = ! proc.thruToInstrument.load(); });
    m.addItem (juce::String ("Open instrument window with plug-in"), true, proc.openSynthWithEditor.load(),
               [this] { proc.openSynthWithEditor = ! proc.openSynthWithEditor.load(); });
    m.addItem (juce::String ("Use host buffer time"), true, proc.useHostTime.load(), [this] { proc.useHostTime = ! proc.useHostTime.load(); });

    for (float ms : { -20.0f, -10.0f, -5.0f, -2.0f, 0.0f, 2.0f, 5.0f, 10.0f, 20.0f })
        offset.addItem ((ms > 0 ? "+" : "") + juce::String ((int) ms) + juce::String (" ms"), true, juce::approximatelyEqual (proc.latencyMs.load(), ms),
                        [this, ms] { proc.latencyMs = ms; });
    m.addSubMenu (juce::String ("Send offset to MidiShip-M"), offset);
    for (int ms : { 200, 400, 800, 1500 })
        release.addItem (juce::String (ms) + juce::String (" ms"), true, proc.touchTimeoutMs.load() == ms, [this, ms] { proc.touchTimeoutMs = ms; });
    m.addSubMenu (juce::String ("Release (without touch notes)"), release);
    for (int ms : { 0, 500, 1000, 2000 })
        resend.addItem (ms == 0 ? juce::String ("Off") : juce::String (ms) + juce::String (" ms"), true, proc.refreshMs.load() == ms, [this, ms] { proc.refreshMs = ms; });
    m.addSubMenu (juce::String ("Resend values to MidiShip-M"), resend);

    m.addSeparator();
    juce::PopupMenu follow;
    follow.addItem (juce::String ("Off (every track sends)"), true, ! proc.followTrack.load(), [this]
    {
        proc.followTrack = false; repaint();
    });
    follow.addItem (juce::String ("On touch / click on the controller"), true, proc.followTrack.load() && ! proc.followSurface.load(), [this]
    {
        proc.followTrack = true; proc.followSurface = false; proc.claimByUser(); repaint();
    });
    follow.addItem (juce::String ("On track selection (Logic, Cubase, REAPER) + touch"), true, proc.followTrack.load() && proc.followSurface.load(), [this]
    {
        proc.followTrack = true; proc.followSurface = true; proc.claimByUser(); repaint();
    });
    m.addSubMenu (juce::String ("Follow selected track"), follow);
    m.addItem (juce::String ("MidiShip-M Wi-Fi address") + (proc.deviceIp.isNotEmpty() ? ": " + proc.deviceIp : juce::String ("...")), [this]
    {
        auto* w = new juce::AlertWindow (juce::String ("MidiShip-M Wi-Fi address"),
                                         juce::String::fromUTF8 ("Device IP (Info in the service menu). The plug-in writes CC assignments there.\nEmpty = off."),
                                         juce::MessageBoxIconType::NoIcon, this);
        w->addTextEditor ("ip", proc.deviceIp);
        w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton (juce::String ("Cancel"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
        w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w] (int r)
        {
            if (r == 1) { proc.deviceIp = w->getTextEditorContents ("ip").trim(); proc.applyPresetFromUser (true); }
        }), true);
    });
    return m;
}
