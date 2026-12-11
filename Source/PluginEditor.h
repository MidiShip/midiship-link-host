// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
// MidiShip Link Host — редактор: только устройство MidiShip-M (как в Link). Всё управление — правой кнопкой
// по устройству (DeviceView): инструмент, привязки фейдеров/энкодера, пресеты, подписи, настройки.
#pragma once

#include "PluginProcessor.h"
#include "DeviceView.h"

class LinkHostEditor : public juce::AudioProcessorEditor
{
public:
    explicit LinkHostEditor (LinkHostProcessor&);
    ~LinkHostEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    static constexpr int kDeviceW = 306, kDeviceH = 551;

private:
    LinkHostProcessor& proc;
    DeviceView device;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LinkHostEditor)
};
