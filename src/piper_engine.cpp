#include "piper_engine.h"

#include <windows.h>
#include <mmsystem.h>

#include <cstdio>
#include <vector>

#include "piper.h"

#pragma comment(lib, "winmm.lib")

namespace {

std::vector<BundledVoice> g_voices;
std::wstring g_exeDir;
std::wstring g_dataDir;
piper_synthesizer* g_synth = nullptr;
int g_synthIndex = -1;
volatile LONG g_stopRequested = 0;
HANDLE g_worker = nullptr;

std::string ToUtf8(const std::wstring& wide) {
    if (wide.empty()) return std::string();
    int need = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()),
                                   nullptr, 0, nullptr, nullptr);
    if (need <= 0) return std::string();
    std::string out(static_cast<size_t>(need), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()), &out[0], need,
                        nullptr, nullptr);
    return out;
}

std::wstring ArabicLabelFor(const std::wstring& id) {
    struct Known {
        const wchar_t* fragment;
        const wchar_t* label;
    };
    static const Known known[] = {
        {L"lessac", L"ليساك — رجالي أمريكي، واضح"},
        {L"ryan", L"رايان — رجالي أمريكي، أسرع"},
        {L"amy", L"إيمي — نسائي أمريكي"},
        {L"hfc_female", L"إتش إف سي — نسائي أمريكي"},
        {L"joe", L"جو — رجالي أمريكي"},
        {L"kathleen", L"كاثلين — نسائي أمريكي"},
        {L"norman", L"نورمان — رجالي أمريكي"},
        {L"danny", L"داني — رجالي أمريكي"},
        {L"kusal", L"كوسال — رجالي أمريكي"},
        {L"ljspeech", L"إل جيه — نسائي أمريكي"},
    };
    for (const Known& entry : known) {
        if (id.find(entry.fragment) != std::wstring::npos) return std::wstring(entry.label);
    }
    return id;
}

bool FileExists(const std::wstring& path) {
    DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

// Releases the cached synthesizer so the next voice loads fresh.
void DropSynth() {
    if (g_synth != nullptr) {
        piper_free(g_synth);
        g_synth = nullptr;
    }
    g_synthIndex = -1;
}

piper_synthesizer* SynthFor(int index, std::wstring& error) {
    if (index < 0 || static_cast<size_t>(index) >= g_voices.size()) {
        error = L"الصوت المختار مش موجود.";
        return nullptr;
    }
    if (g_synth != nullptr && g_synthIndex == index) return g_synth;
    DropSynth();
    const std::wstring base = g_exeDir + L"\\voices\\" + g_voices[static_cast<size_t>(index)].id;
    const std::string model = ToUtf8(base + L".onnx");
    const std::string config = ToUtf8(base + L".onnx.json");
    const std::string data = ToUtf8(g_dataDir);
    g_synth = piper_create(model.c_str(), config.c_str(), data.c_str());
    if (g_synth == nullptr) {
        error = L"مش قادر أحمّل الصوت المدمج: " + g_voices[static_cast<size_t>(index)].id +
                L" (اتأكد إن ملف الموديل وملف الـ json موجودين في مجلد voices).";
        return nullptr;
    }
    g_synthIndex = index;
    return g_synth;
}

// Synthesizes the whole sentence into 16-bit mono PCM.
bool Synthesize(int index, const std::wstring& text, int lengthPercent, std::vector<short>& pcm,
                int& sampleRate, std::wstring& error) {
    piper_synthesizer* synth = SynthFor(index, error);
    if (synth == nullptr) return false;

    piper_synthesize_options options = piper_default_synthesize_options(synth);
    int percent = lengthPercent < 40 ? 40 : (lengthPercent > 200 ? 200 : lengthPercent);
    options.length_scale = 100.0f / static_cast<float>(percent);

    const std::string utf8 = ToUtf8(text);
    if (piper_synthesize_start(synth, utf8.c_str(), &options) != PIPER_OK) {
        error = L"محرك الصوت رفض النص.";
        return false;
    }

    pcm.clear();
    sampleRate = 0;
    piper_audio_chunk chunk;
    int status = PIPER_OK;
    do {
        if (InterlockedCompareExchange(&g_stopRequested, 1, 1) == 1) return false;
        status = piper_synthesize_next(synth, &chunk);
        if (status < 0) {
            error = L"حصل خطأ أثناء توليد الصوت.";
            return false;
        }
        if (chunk.sample_rate > 0) sampleRate = chunk.sample_rate;
        for (size_t i = 0; i < chunk.num_samples; ++i) {
            float sample = chunk.samples[i];
            if (sample > 1.0f) sample = 1.0f;
            if (sample < -1.0f) sample = -1.0f;
            pcm.push_back(static_cast<short>(sample * 32767.0f));
        }
    } while (status != PIPER_DONE);

    if (pcm.empty() || sampleRate <= 0) {
        error = L"محرك الصوت رجّع مفيش صوت. جرّب جملة تانية.";
        return false;
    }
    return true;
}

bool WriteWav(const std::wstring& path, const std::vector<short>& pcm, int sampleRate) {
    FILE* file = _wfopen(path.c_str(), L"wb");
    if (file == nullptr) return false;
    const unsigned int dataBytes = static_cast<unsigned int>(pcm.size() * sizeof(short));
    const unsigned int riff = 36 + dataBytes;
    const unsigned short one = 1, bits = 16, blockAlign = 2;
    const unsigned int byteRate = static_cast<unsigned int>(sampleRate) * 2;
    fwrite("RIFF", 1, 4, file);
    fwrite(&riff, 4, 1, file);
    fwrite("WAVEfmt ", 1, 8, file);
    const unsigned int fmtSize = 16;
    const unsigned short format = 1;
    fwrite(&fmtSize, 4, 1, file);
    fwrite(&format, 2, 1, file);
    fwrite(&one, 2, 1, file);
    fwrite(&sampleRate, 4, 1, file);
    fwrite(&byteRate, 4, 1, file);
    fwrite(&blockAlign, 2, 1, file);
    fwrite(&bits, 2, 1, file);
    fwrite("data", 1, 4, file);
    fwrite(&dataBytes, 4, 1, file);
    fwrite(pcm.data(), sizeof(short), pcm.size(), file);
    fclose(file);
    return true;
}

bool PlayPcm(const std::vector<short>& pcm, int sampleRate, std::wstring& error) {
    HWAVEOUT device = nullptr;
    WAVEFORMATEX format = {};
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.nChannels = 1;
    format.nSamplesPerSec = static_cast<DWORD>(sampleRate);
    format.wBitsPerSample = 16;
    format.nBlockAlign = 2;
    format.nAvgBytesPerSec = format.nSamplesPerSec * 2;
    if (waveOutOpen(&device, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
        error = L"مش قادر أفتح مخرج الصوت.";
        return false;
    }
    std::vector<short> copy = pcm;  // the device writes from this memory
    WAVEHDR header = {};
    header.lpData = reinterpret_cast<LPSTR>(copy.data());
    header.dwBufferLength = static_cast<DWORD>(copy.size() * sizeof(short));
    waveOutPrepareHeader(device, &header, sizeof(header));
    waveOutWrite(device, &header, sizeof(header));
    while ((header.dwFlags & WHDR_DONE) == 0) {
        if (InterlockedCompareExchange(&g_stopRequested, 1, 1) == 1) break;
        Sleep(30);
    }
    waveOutReset(device);
    waveOutUnprepareHeader(device, &header, sizeof(header));
    waveOutClose(device);
    return true;
}

struct SpeakJob {
    int index;
    int lengthPercent;
    std::wstring text;
};

DWORD WINAPI SpeakThread(LPVOID parameter) {
    SpeakJob* job = static_cast<SpeakJob*>(parameter);
    std::vector<short> pcm;
    int sampleRate = 0;
    std::wstring error;
    if (Synthesize(job->index, job->text, job->lengthPercent, pcm, sampleRate, error)) {
        PlayPcm(pcm, sampleRate, error);
    }
    delete job;
    return 0;
}

}  // namespace

bool BundledInit(const std::wstring& exeDir, std::wstring& error) {
    g_exeDir = exeDir;
    g_dataDir = exeDir + L"\\espeak-ng-data";
    g_voices.clear();
    DropSynth();

    if (GetFileAttributesW(g_dataDir.c_str()) == INVALID_FILE_ATTRIBUTES) {
        error = L"مجلد espeak-ng-data مش موجود جنب البرنامج.";
        return false;
    }

    WIN32_FIND_DATAW found;
    const std::wstring pattern = exeDir + L"\\voices\\*.onnx";
    HANDLE search = FindFirstFileW(pattern.c_str(), &found);
    if (search == INVALID_HANDLE_VALUE) {
        error = L"مفيش مجلد voices جنب البرنامج، فمفيش أصوات مدمجة.";
        return false;
    }
    do {
        std::wstring id = found.cFileName;
        const size_t dot = id.rfind(L".onnx");
        if (dot == std::wstring::npos) continue;
        id = id.substr(0, dot);
        const std::wstring base = exeDir + L"\\voices\\" + id;
        if (!FileExists(base + L".onnx.json")) continue;
        BundledVoice voice;
        voice.id = id;
        voice.label = ArabicLabelFor(id);
        g_voices.push_back(voice);
    } while (FindNextFileW(search, &found));
    FindClose(search);

    if (g_voices.empty()) {
        error = L"مفيش أصوات مدمجة صالحة في مجلد voices.";
        return false;
    }
    return true;
}

const std::vector<BundledVoice>& BundledVoiceList() { return g_voices; }

bool BundledSpeak(int index, const std::wstring& text, int lengthPercent, std::wstring& error) {
    if (text.empty()) {
        error = L"مفيش نص.";
        return false;
    }
    BundledStop();
    InterlockedExchange(&g_stopRequested, 0);
    if (g_worker != nullptr) {
        WaitForSingleObject(g_worker, 3000);
        CloseHandle(g_worker);
        g_worker = nullptr;
    }
    SpeakJob* job = new SpeakJob();
    job->index = index;
    job->lengthPercent = lengthPercent;
    job->text = text;
    g_worker = CreateThread(nullptr, 0, SpeakThread, job, 0, nullptr);
    if (g_worker == nullptr) {
        delete job;
        error = L"مش قادر أشغّل خيط النطق.";
        return false;
    }
    return true;
}

void BundledStop() {
    InterlockedExchange(&g_stopRequested, 1);
}

bool BundledWriteWav(int index, const std::wstring& text, int lengthPercent,
                     const std::wstring& wavPath, std::wstring& error) {
    std::vector<short> pcm;
    int sampleRate = 0;
    InterlockedExchange(&g_stopRequested, 0);
    if (!Synthesize(index, text, lengthPercent, pcm, sampleRate, error)) return false;
    if (!WriteWav(wavPath, pcm, sampleRate)) {
        error = L"مش قادر أكتب ملف الـ wav.";
        return false;
    }
    return true;
}
