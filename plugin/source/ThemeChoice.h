// Which theme the editor wears and where the user's own themes are: one choice for every instance, kept in A-Series.settings.
#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <mutex>

namespace aseries::theme_choice {

inline std::mutex m;
inline juce::String name_{"Bauhaus Light"}, folder_;     // folder "": the default (Themes, beside the settings file)
inline std::atomic<int> generation{0};                   // an editor that sees it move dresses itself again

inline juce::String name() { std::lock_guard<std::mutex> l(m); return name_; }
inline juce::String folder() { std::lock_guard<std::mutex> l(m); return folder_; }
inline void set(const juce::String& name, const juce::String& folder)
{
    { std::lock_guard<std::mutex> l(m); name_ = name; folder_ = folder; }
    ++generation;
}

}  // namespace aseries::theme_choice
