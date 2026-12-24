// Bundled neural voices: Piper (GPL-3.0) + espeak-ng (GPL-3.0) +
// onnxruntime 1.11.1 (MIT). Everything here runs from the app's own folder,
// with no dependency on the voices installed in Windows.
#pragma once

#include <string>
#include <vector>

struct BundledVoice {
    std::wstring id;     // file name without extension, e.g. en_US-lessac-medium
    std::wstring label;  // what the picker shows
};

// Looks for <exeDir>\voices\*.onnx and the espeak-ng data directory.
// Returns false and fills error when there is nothing usable.
bool BundledInit(const std::wstring& exeDir, std::wstring& error);

const std::vector<BundledVoice>& BundledVoiceList();

// Synthesizes and plays. lengthPercent 100 is normal, 50 is twice as slow.
bool BundledSpeak(int index, const std::wstring& text, int lengthPercent, std::wstring& error);

// Stops playback and abandons the current synthesis.
void BundledStop();

// Synthesizes into a WAV file instead of the speakers (used by the smoke test).
bool BundledWriteWav(int index, const std::wstring& text, int lengthPercent,
                     const std::wstring& wavPath, std::wstring& error);
