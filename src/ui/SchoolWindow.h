// TornaDJ — escuela DJ: lecciones que se comprueban solas y entrenador de beatmatching.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"

namespace torna
{
class SchoolWindow : public juce::DocumentWindow
{
public:
    explicit SchoolWindow (AppContext& c);
    ~SchoolWindow() override;
    void closeButtonPressed() override { setVisible (false); }
private:
    class Lessons;
    class Trainer;
    AppContext& ctx;
};
}
