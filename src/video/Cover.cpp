// TornaDJ — carátulas
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Cover.h"
#include "engine/FFmpeg.h"

namespace torna::ffmpeg
{
bool makeCoverJpeg (const juce::Image& source, const juce::File& outJpeg)
{
    if (! source.isValid()) return false;
    // recorte cuadrado centrado y como mucho 1000×1000 (lo que usan las tiendas de música)
    const int side = juce::jmin (source.getWidth(), source.getHeight());
    auto sq = source.getClippedImage ({ (source.getWidth() - side) / 2, (source.getHeight() - side) / 2, side, side });
    const int target = juce::jmin (1000, side);
    auto img = target == side ? sq.convertedToFormat (juce::Image::RGB) : sq.rescaled (target, target, juce::Graphics::highResamplingQuality).convertedToFormat (juce::Image::RGB);
    outJpeg.deleteFile();
    juce::FileOutputStream out (outJpeg);
    if (! out.openedOk()) return false;
    juce::JPEGImageFormat jpg;
    jpg.setQuality (0.9f);
    return jpg.writeImageToStream (img, out);
}

juce::Image readCover (const juce::File& f)
{
    const auto exe = tool ("ffmpeg");
    if (exe.existsAsFile())
    {
        juce::ChildProcess p;
        if (p.start (juce::StringArray { exe.getFullPathName(), "-nostdin", "-v", "error", "-i", f.getFullPathName(), "-an", "-frames:v", "1",
                                         "-f", "image2pipe", "-c:v", "mjpeg", "-q:v", "3", "-" }, juce::ChildProcess::wantStdOut))
        {
            juce::MemoryOutputStream mo;
            char buf[65536];
            for (;;) { const int n = p.readProcessOutput (buf, sizeof (buf)); if (n <= 0) break; mo.write (buf, (size_t) n); }
            p.waitForProcessToFinish (10000);
            if (mo.getDataSize() > 100)
            {
                auto im = juce::ImageFileFormat::loadFrom (mo.getData(), mo.getDataSize());
                if (im.isValid()) return im;
            }
        }
    }
    for (const auto& side : { f.withFileExtension ("jpg"), f.withFileExtension ("png"), f.getSiblingFile ("cover.jpg"),
                              f.getSiblingFile ("folder.jpg"), f.getSiblingFile ("Folder.jpg"), f.getSiblingFile ("cover.png") })
        if (side.existsAsFile())
            if (auto im = juce::ImageFileFormat::loadFrom (side); im.isValid()) return im;
    return {};
}

} // namespace torna::ffmpeg
