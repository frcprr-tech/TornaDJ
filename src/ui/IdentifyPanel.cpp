// TornaDJ — identificar canciones
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "IdentifyPanel.h"
#include "Fullscreen.h"
#include "engine/Components.h"

namespace torna
{
IdentifyPanel::IdentifyPanel (AppContext& c, const juce::File& f, const juce::String& a, const juce::String& t, double dur, Done d)
    : ctx (c), song (f), duration (dur), done (std::move (d))
{
    juce::String ga, gt;
    identify::guessFromFileName (f.getFileName(), ga, gt);
    artist.setText (a.isNotEmpty() ? a : ga, false);
    title.setText (t.isNotEmpty() && t != f.getFileNameWithoutExtension() ? t : gt, false);
    artist.setTextToShowWhenEmpty (T ("Artista"), colours::dim);
    title.setTextToShowWhenEmpty (T ("Título"), colours::dim);
    title.onReturnKey = [this] { searchByName(); };
    key.setText (ctx.props.getUserSettings()->getValue ("acoustidKey"), false);
    key.setTextToShowWhenEmpty (T ("clave de aplicación de AcoustID"), colours::dim);
    key.onTextChange = [this] { ctx.props.getUserSettings()->setValue ("acoustidKey", key.getText().trim()); };
    byName.setButtonText (T ("Buscar por el nombre"));
    byName.onClick = [this] { searchByName(); };
    bySound.setButtonText (T ("Identificar por el sonido"));
    bySound.onClick = [this] { searchBySound(); };
    getKey.setButtonText (T ("Conseguir clave gratis"));
    getKey.onClick = [] { openExternal ("https://acoustid.org/new-application"); };
    installFp.setButtonText (T ("Instalar fpcalc"));
    installFp.onClick = [this]
    {
        juce::Component::SafePointer<IdentifyPanel> safe (this);
       #if JUCE_WINDOWS
        status = T ("Buscando fpcalc…"); repaint();
       #else
        status = T ("Instalando fpcalc (pedirá tu contraseña)…"); repaint();
       #endif
        components::sharedInstaller().start (components::Installer::Task::InstallFingerprint, {}, [safe] (bool ok, const juce::String& s)
        {
            if (safe == nullptr) return;
            safe->status = s; safe->installFp.setVisible (! ok); safe->repaint();
        });
    };
    installFp.setVisible (! identify::fpcalcProgram().existsAsFile());
    useBtn.setButtonText (T ("Usar este resultado"));
    setAccent (useBtn, colours::loop);
    useBtn.onClick = [this] { use (list.getSelectedRow()); };
    withCover.setButtonText (T ("Traer también la portada del disco"));
    withCover.setToggleState (true, juce::dontSendNotification);
    for (auto* x : std::initializer_list<juce::Component*> { &artist, &title, &key, &byName, &bySound, &getKey, &installFp, &useBtn, &withCover, &list }) addAndMakeVisible (x);
    list.setRowHeight (40);
    list.setColour (juce::ListBox::backgroundColourId, colours::well);
    status = T ("Por el nombre: busca en MusicBrainz (gratis, sin clave). Por el sonido: reconoce la grabación aunque el archivo no tenga nombre (AcoustID).");
    setSize (700, 500);
}

void IdentifyPanel::show (AppContext& c, const juce::File& song, const juce::String& a, const juce::String& t, double dur, Done d)
{
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (new IdentifyPanel (c, song, a, t, dur, std::move (d)));
    o.dialogTitle = T ("Identificar: ") + song.getFileName();
    o.dialogBackgroundColour = colours::panel;
    o.useNativeTitleBar = false;
    o.resizable = true;
    launchWithAllButtons (o);
}

void IdentifyPanel::setResults (std::vector<identify::Candidate> r, const juce::String& err)
{
    busy = false;
    results = std::move (r);
    status = err.isNotEmpty() && results.empty() ? err
           : juce::String ((int) results.size()) + T (" resultado(s). Elige uno y pulsa «Usar este resultado» (o doble clic).");
    list.updateContent();
    if (! results.empty()) list.selectRow (0);
    repaint();
}

void IdentifyPanel::searchByName()
{
    if (busy) return;
    busy = true;
    status = T ("Buscando en MusicBrainz…"); repaint();
    juce::Component::SafePointer<IdentifyPanel> safe (this);
    const auto a = artist.getText(), t = title.getText(); const double dur = duration;
    launchBackground ([safe, a, t, dur]
    {
        juce::String err;
        auto r = identify::byName (a, t, dur, err);
        juce::MessageManager::callAsync ([safe, r, err] { if (safe != nullptr) safe->setResults (r, err); });
    }, 5);
}

void IdentifyPanel::searchBySound()
{
    if (busy) return;
    if (key.getText().trim().isEmpty())
    {
        status = T ("Para identificar por el sonido hace falta una clave gratuita de AcoustID: pulsa «Conseguir clave gratis», crea una «aplicación» (nombre: TornaDJ) y pega aquí su clave.");
        repaint(); return;
    }
    busy = true;
    status = T ("Escuchando la canción y consultando AcoustID…"); repaint();
    juce::Component::SafePointer<IdentifyPanel> safe (this);
    const auto f = song; const auto k = key.getText();
    launchBackground ([safe, f, k]
    {
        juce::String err;
        auto r = identify::bySound (f, k, err);
        juce::MessageManager::callAsync ([safe, r, err] { if (safe != nullptr) safe->setResults (r, err); });
    }, 5);
}

void IdentifyPanel::use (int row)
{
    if (row < 0 || row >= (int) results.size()) return;
    const auto c0 = results[(size_t) row];
    const bool cover = withCover.getToggleState() && c0.releaseId.isNotEmpty();
    status = cover ? T ("Buscando el género y la portada…") : T ("Buscando el género…"); repaint();
    juce::Component::SafePointer<IdentifyPanel> safe (this);
    launchBackground ([safe, c0, cover]
    {
        auto c = c0;
        juce::String gerr;
        identify::fetchGenre (c, gerr);   // sin género no es un error: se deja como estaba
        juce::TemporaryFile tmp (".jpg");
        juce::String err;
        juce::Image img;
        if (cover && identify::downloadCover (c.releaseId, tmp.getFile(), err)) img = juce::ImageFileFormat::loadFrom (tmp.getFile());
        juce::MessageManager::callAsync ([safe, c, img, err, cover]
        {
            if (safe == nullptr) return;
            if (cover && ! img.isValid()) safe->ctx.notify (T ("Datos aplicados; portada: ") + err);
            if (safe->done) safe->done (c, img);
            ToolDialog::closeLater (safe.getComponent());
        });
    }, 5);
}

void IdentifyPanel::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row < 0 || row >= (int) results.size()) return;
    const auto& c = results[(size_t) row];
    g.fillAll (selected ? colours::panel2 : (row % 2 ? colours::well : colours::well.brighter (0.03f)));
    const int pct = (int) std::lround (c.score * 100);
    g.setColour (pct >= 80 ? colours::loop : (pct >= 50 ? colours::cue : colours::dim));
    g.setFont (uiFont (12.0f, true));
    g.drawText (juce::String (pct) + " %", w - 58, 0, 50, h, juce::Justification::centredRight);
    g.setColour (colours::text);
    g.setFont (uiFont (13.5f, true));
    g.drawText (c.title + T ("  ·  ") + c.artist, 10, 3, w - 80, h / 2, juce::Justification::centredLeft, true);
    g.setColour (colours::dim);
    g.setFont (uiFont (11.5f));
    juce::String sub = c.album.isNotEmpty() ? c.album : T ("(sin disco)");
    if (c.year.isNotEmpty()) sub << " (" << c.year << ")";
    if (c.genre.isNotEmpty()) sub << " · " << c.genre;
    if (c.duration > 0) sub << T ("  ·  ") << formatTime (c.duration, false);
    sub << T ("  ·  ") << c.source;
    g.drawText (sub, 10, h / 2, w - 80, h / 2 - 3, juce::Justification::centredLeft, true);
}

void IdentifyPanel::paint (juce::Graphics& g)
{
    g.fillAll (colours::panel);
    g.setColour (colours::dim);
    g.setFont (uiFont (12.0f));
    g.drawFittedText (status, statusArea, juce::Justification::centredLeft, 3);
    g.drawText (T ("AcoustID:"), keyLabel, juce::Justification::centredLeft);
}

void IdentifyPanel::resized()
{
    auto r = getLocalBounds().reduced (12);
    auto row = r.removeFromTop (28);
    byName.setBounds (row.removeFromRight (170)); row.removeFromRight (8);
    artist.setBounds (row.removeFromLeft (row.getWidth() / 2 - 4)); row.removeFromLeft (8);
    title.setBounds (row);
    r.removeFromTop (8);
    auto row2 = r.removeFromTop (28);
    keyLabel = row2.removeFromLeft (70);
    bySound.setBounds (row2.removeFromRight (170)); row2.removeFromRight (8);
    if (installFp.isVisible()) { installFp.setBounds (row2.removeFromRight (120)); row2.removeFromRight (6); }
    getKey.setBounds (row2.removeFromRight (150)); row2.removeFromRight (6);
    key.setBounds (row2);
    r.removeFromTop (6);
    statusArea = r.removeFromTop (40);
    auto bottom = r.removeFromBottom (32);
    useBtn.setBounds (bottom.removeFromRight (190));
    withCover.setBounds (bottom);
    r.removeFromBottom (8);
    list.setBounds (r);
}
} // namespace torna
