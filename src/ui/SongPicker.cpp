// TornaDJ — elegir una canción de la biblioteca escribiendo parte del título, el artista o el género.
// Lo usan Restaurar y Sonido parejo («De mi biblioteca…»).
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MainComponent.h"

namespace torna
{
namespace
{
bool isVideoFile (const juce::File& f) { return f.hasFileExtension ("mp4;mkv;webm;avi;mov;m4v;mpg;mpeg;wmv;flv;vob"); }

class SongPickerContent : public juce::Component, private juce::ListBoxModel
{
public:
    SongPickerContent (AppContext& c, std::function<void (const juce::String&)> picked, bool onlyAudio)
        : ctx (c), onPick (std::move (picked))
    {
        for (const auto& e : ctx.library.allEntries())
        {
            if (onlyAudio && isVideoFile (juce::File (e.path))) continue;
            all.push_back ({ e.path, (e.artist.isNotEmpty() ? e.artist + T (" — ") : juce::String()) + (e.title.isNotEmpty() ? e.title : juce::File (e.path).getFileNameWithoutExtension()),
                             e.genre, e.duration });
        }
        std::sort (all.begin(), all.end(), [] (const Item& a, const Item& b) { return a.name.compareNatural (b.name) < 0; });
        search.setTextToShowWhenEmpty (T ("Escribe parte del título, el artista o el género…"), colours::dim);
        search.onTextChange = [this] { filter(); };
        search.onReturnKey = [this] { if (! shown.empty()) choose ((int) juce::jmax (0, list.getSelectedRow())); };
        addAndMakeVisible (search);
        list.setModel (this);
        list.setRowHeight (26);
        list.setColour (juce::ListBox::backgroundColourId, colours::well);
        addAndMakeVisible (list);
        filter();
        setSize (560, 440);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (10);
        search.setBounds (r.removeFromTop (30));
        r.removeFromTop (6);
        info = r.removeFromBottom (18);
        list.setBounds (r.withTrimmedBottom (4));
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::dim);
        g.setFont (uiFont (12.0f));
        g.drawText (all.empty() ? T ("Tu biblioteca está vacía: añade tu carpeta de música primero")
                                : juce::String ((int) shown.size()) + T (" de ") + juce::String ((int) all.size()) + T (" canciones · doble clic o Intro para elegir"),
                    info, juce::Justification::centredLeft, true);
    }
    void visibilityChanged() override { if (isShowing()) search.grabKeyboardFocus(); }

private:
    struct Item { juce::String path, name, genre; double duration = 0; };

    void filter()
    {
        const auto words = juce::StringArray::fromTokens (search.getText().trim(), " ", {});
        shown.clear();
        for (int i = 0; i < (int) all.size() && shown.size() < 1000; ++i)
        {
            const auto hay = all[(size_t) i].name + " " + all[(size_t) i].genre + " " + juce::File (all[(size_t) i].path).getFileName();
            bool ok = true;
            for (const auto& w : words) if (! hay.containsIgnoreCase (w)) { ok = false; break; }
            if (ok) shown.push_back (i);
        }
        list.updateContent();
        list.selectRow (0);
        repaint();
    }
    void choose (int row)
    {
        if (row < 0 || row >= (int) shown.size()) return;
        const auto path = all[(size_t) shown[(size_t) row]].path;
        auto cb = onPick;
        if (auto* box = findParentComponentOfClass<juce::CallOutBox>()) box->dismiss();
        if (cb) juce::MessageManager::callAsync ([cb, path] { cb (path); });
    }

    int getNumRows() override { return (int) shown.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool sel) override
    {
        if (row < 0 || row >= (int) shown.size()) return;
        const auto& it = all[(size_t) shown[(size_t) row]];
        if (sel) g.fillAll (colours::loop.withAlpha (0.3f));
        g.setColour (colours::text);
        g.setFont (uiFont (13.0f));
        g.drawText (it.name, 8, 0, w - 170, h, juce::Justification::centredLeft, true);
        g.setColour (colours::dim);
        g.setFont (uiFont (11.5f));
        g.drawText (it.genre, w - 160, 0, 100, h, juce::Justification::centredRight, true);
        g.drawText (it.duration > 0 ? formatTime (it.duration, false) : juce::String(), w - 56, 0, 50, h, juce::Justification::centredRight);
    }
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override { choose (row); }
    void returnKeyPressed (int row) override { choose (row); }

    AppContext& ctx;
    std::function<void (const juce::String&)> onPick;
    std::vector<Item> all;
    std::vector<int> shown;
    juce::TextEditor search;
    juce::ListBox list;
    juce::Rectangle<int> info;
};
} // namespace

void pickLibrarySong (AppContext& ctx, juce::Component& near, std::function<void (const juce::String&)> picked, bool onlyAudio)
{
    auto content = std::make_unique<SongPickerContent> (ctx, std::move (picked), onlyAudio);
    auto* top = near.getTopLevelComponent();
    const auto area = top != nullptr ? top->getLocalArea (&near, near.getLocalBounds()) : near.getLocalBounds();
    juce::CallOutBox::launchAsynchronously (std::move (content), area, top);
}
} // namespace torna
