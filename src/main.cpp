// رضا — انطق الإنجليزية
// A tiny Windows program: type or paste an English sentence, press play, hear it.
//
// Built for Windows 7 (32-bit): native Win32 + SAPI 5, static CRT, no runtime
// or framework dependency. One .exe, nothing to install.

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <sapi.h>

#include <cstdlib>
#include <cwchar>
#include <string>
#include <vector>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "advapi32.lib")

#ifdef PIPER_ENABLED
#include "piper_engine.h"
#endif

namespace {

const wchar_t* const kAppTitle = L"رضا — انطق الإنجليزية";
const wchar_t* const kRegKey = L"Software\\RedaSpeak";
const wchar_t* const kVersion = L"1.0.0";

// Client area of the main window.
const int kClientW = 700;
const int kClientH = 566;

const int kSpeedRates[5] = {-4, -2, 0, 2, 4};
const wchar_t* const kSpeedLabels[5] = {L"بطيء جدًا", L"بطيء", L"عادي", L"سريع", L"سريع جدًا"};

struct VoiceEntry {
    std::wstring name;
    std::wstring language;  // raw Language attribute, printed by --list-voices
    bool enUs;
    ISpObjectToken* token;  // owned, released in FreeVoices
};

ISpVoice* g_voice = nullptr;
std::vector<VoiceEntry> g_voices;

// What each item in the voice picker means: 0 = a voice bundled inside the
// program (Piper), 1 = a voice installed in Windows (SAPI).
std::vector<int> g_pickKind;
std::vector<int> g_pickIndex;
#ifdef PIPER_ENABLED
std::wstring g_bundledError;
#endif

HWND g_edit = nullptr;
HWND g_voiceCombo = nullptr;
HWND g_speedCombo = nullptr;
HWND g_note = nullptr;
HWND g_status = nullptr;

HFONT g_fontUi = nullptr;
HFONT g_fontEdit = nullptr;
HFONT g_fontTitle = nullptr;

void FreeVoices() {
    for (size_t i = 0; i < g_voices.size(); ++i) {
        if (g_voices[i].token) g_voices[i].token->Release();
    }
    g_voices.clear();
}

std::wstring ExeDirectory() {
    wchar_t buffer[MAX_PATH] = {0};
    DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    if (length == 0) return std::wstring();
    std::wstring path(buffer, length);
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}

std::wstring Hex(unsigned long value) {
    wchar_t buf[16];
    wsprintfW(buf, L"0x%08lX", value);
    return std::wstring(buf);
}

// True when the token is an English (United States) voice.
//
// The Language attribute is a hex LCID, but not every voice fills in the
// sublanguage (some carry just "9" for English), so the description is the
// fallback: it spells the language out, for example
// "Microsoft Anna - English (United States)".
bool LooksEnglishUnitedStates(const std::wstring& name, const std::wstring& language) {
    if (!language.empty()) {
        unsigned long lcid = wcstoul(language.c_str(), nullptr, 16);
        unsigned long primary = lcid & 0x3FF;
        if ((primary & 0xFF) == 0x09) {  // LANG_ENGLISH
            unsigned long sub = (primary >> 10) & 0x3F;
            if (sub == 0x01 || sub == 0x00) return true;  // en-US, or English with no sublanguage
        }
    }
    return name.find(L"English (United States)") != std::wstring::npos ||
           name.find(L"United States") != std::wstring::npos ||
           name.find(L"en-US") != std::wstring::npos;
}

// Reads a string value under the token's Attributes key.
std::wstring TokenAttribute(ISpObjectToken* token, const wchar_t* name) {
    if (!token) return std::wstring();
    ISpDataKey* attrs = nullptr;
    if (FAILED(token->OpenKey(L"Attributes", &attrs)) || !attrs) return std::wstring();
    LPWSTR raw = nullptr;
    std::wstring result;
    if (SUCCEEDED(attrs->GetStringValue(name, &raw)) && raw) {
        result.assign(raw);
        CoTaskMemFree(raw);
    }
    attrs->Release();
    return result;
}

// Enumerates every SAPI 5 voice installed on the machine.
HRESULT EnumerateVoices(std::vector<VoiceEntry>& out) {
    FreeVoices();
    out.clear();

    ISpObjectTokenCategory* category = nullptr;
    HRESULT hr = CoCreateInstance(__uuidof(SpObjectTokenCategory), nullptr, CLSCTX_ALL,
                                  __uuidof(ISpObjectTokenCategory),
                                  reinterpret_cast<void**>(&category));
    if (FAILED(hr) || !category) return hr;

    hr = category->SetId(SPCAT_VOICES, FALSE);
    if (FAILED(hr)) {
        category->Release();
        return hr;
    }

    IEnumSpObjectTokens* tokens = nullptr;
    hr = category->EnumTokens(nullptr, nullptr, &tokens);
    category->Release();
    if (FAILED(hr) || !tokens) return hr;

    ULONG count = 0;
    tokens->GetCount(&count);
    for (ULONG i = 0; i < count; ++i) {
        ISpObjectToken* token = nullptr;
        if (FAILED(tokens->Item(i, &token)) || !token) continue;

        std::wstring name = TokenAttribute(token, L"Name");
        if (name.empty()) {
            LPWSTR raw = nullptr;
            if (SUCCEEDED(token->GetStringValue(nullptr, &raw)) && raw) {
                name.assign(raw);
                CoTaskMemFree(raw);
            }
        }
        if (name.empty()) name = L"(صوت بدون اسم)";

        // Language is a hex LCID list, for example "409" for en-US.
        std::wstring language = TokenAttribute(token, L"Language");

        VoiceEntry entry;
        entry.name = name;
        entry.language = language;
        entry.enUs = LooksEnglishUnitedStates(name, language);
        entry.token = token;
        out.push_back(entry);
    }
    tokens->Release();
    g_voices = out;
    return S_OK;
}

void WriteToStdout(const std::wstring& text) {
    HANDLE handle = GetStdHandle(STD_OUTPUT_HANDLE);
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
        if (!AttachConsole(ATTACH_PARENT_PROCESS)) return;
        handle = GetStdHandle(STD_OUTPUT_HANDLE);
        if (handle == nullptr || handle == INVALID_HANDLE_VALUE) return;
    }
    int need = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                                   nullptr, 0, nullptr, nullptr);
    if (need <= 0) return;
    std::string utf8(static_cast<size_t>(need), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                        &utf8[0], need, nullptr, nullptr);
    DWORD written = 0;
    WriteFile(handle, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
}

#ifdef PIPER_ENABLED
// Headless synthesis for the smoke test: --say-bundled <index> <out.wav> <text>
int RunSayBundled(const std::wstring& commandLine) {
    const std::wstring flag = L"--say-bundled";
    std::wstring rest = commandLine.substr(commandLine.find(flag) + flag.size());
    while (!rest.empty() && rest[0] == L' ') rest = rest.substr(1);

    const size_t firstSpace = rest.find(L' ');
    if (firstSpace == std::wstring::npos) {
        WriteToStdout(L"usage: --say-bundled <voiceIndex> <out.wav> <text>\n");
        return 2;
    }
    const int index = _wtoi(rest.substr(0, firstSpace).c_str());
    rest = rest.substr(firstSpace + 1);

    std::wstring out;
    if (!rest.empty() && rest[0] == L'"') {
        const size_t close = rest.find(L'"', 1);
        if (close == std::wstring::npos) return 2;
        out = rest.substr(1, close - 1);
        rest = rest.substr(close + 1);
    } else {
        const size_t space = rest.find(L' ');
        out = rest.substr(0, space);
        rest = space == std::wstring::npos ? std::wstring() : rest.substr(space + 1);
    }
    while (!rest.empty() && rest[0] == L' ') rest = rest.substr(1);

    std::wstring error;
    if (!BundledInit(ExeDirectory(), error)) {
        std::wstring message = L"bundled init failed: ";
        message += error;
        message += L"\n";
        WriteToStdout(message);
        return 2;
    }
    if (!BundledWriteWav(index, rest, 100, out, error)) {
        std::wstring message = L"synthesis failed: ";
        message += error;
        message += L"\n";
        WriteToStdout(message);
        return 2;
    }
    LARGE_INTEGER bytes = {};
    HANDLE file = CreateFileW(out.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              0, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        GetFileSizeEx(file, &bytes);
        CloseHandle(file);
    }
    wchar_t line[160];
    wsprintfW(line, L"ok: voice %d wrote %lld bytes of audio to %s\n", index,
              static_cast<long long>(bytes.QuadPart), out.c_str());
    WriteToStdout(line);
    return 0;
}
#endif

// Headless smoke test: enumerates the SAPI voices and prints them.
// Exit codes: 0 the voice path ran, 2 the SAPI voice path failed.
int RunListVoices() {
    std::wstring report;
    report += L"reda-speak ";
    report += kVersion;
    report += L"\n";
    report += (sizeof(void*) == 4) ? L"bitness: x86 (32-bit)\n" : L"bitness: x64\n";

    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) {
        report += L"sapi: failed, CoInitializeEx ";
        report += Hex(static_cast<unsigned long>(hr));
        report += L"\n";
        WriteToStdout(report);
        return 2;
    }

    std::vector<VoiceEntry> voices;
    HRESULT voicesHr = EnumerateVoices(voices);

    ISpVoice* voice = nullptr;
    HRESULT voiceHr = CoCreateInstance(__uuidof(SpVoice), nullptr, CLSCTX_ALL,
                                       __uuidof(ISpVoice), reinterpret_cast<void**>(&voice));

    report += L"sapi: ";
    report += (SUCCEEDED(voiceHr) && voice) ? L"ok\n" : L"failed\n";
    report += L"voice_enumeration: ";
    report += SUCCEEDED(voicesHr) ? L"ok\n" : L"failed\n";
    report += L"voices: ";
    report += std::to_wstring(voices.size());
    report += L"\n";
    for (size_t i = 0; i < voices.size(); ++i) {
        report += L"- ";
        report += voices[i].name;
        report += L" [language=";
        report += voices[i].language.empty() ? L"(none)" : voices[i].language;
        report += L"]";
        report += voices[i].enUs ? L" [en-US]\n" : L" [not en-US]\n";
    }

    if (SUCCEEDED(voiceHr) && voice) {
        ISpObjectToken* current = nullptr;
        if (SUCCEEDED(voice->GetVoice(&current)) && current) {
            std::wstring currentName = TokenAttribute(current, L"Name");
            if (currentName.empty()) {
                LPWSTR raw = nullptr;
                if (SUCCEEDED(current->GetStringValue(nullptr, &raw)) && raw) {
                    currentName.assign(raw);
                    CoTaskMemFree(raw);
                }
            }
            report += L"default_voice: ";
            report += currentName.empty() ? L"(unknown)" : currentName;
            report += L"\n";
            current->Release();
        }
        voice->Release();
    }

    WriteToStdout(report);
    FreeVoices();
    return (SUCCEEDED(voiceHr) && SUCCEEDED(voicesHr)) ? 0 : 2;
}

void SaveSettings() {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegKey, 0, nullptr, 0, KEY_WRITE, nullptr, &key,
                        nullptr) != ERROR_SUCCESS) {
        return;
    }
    if (g_edit) {
        int length = GetWindowTextLengthW(g_edit);
        std::wstring text(static_cast<size_t>(length) + 1, L'\0');
        GetWindowTextW(g_edit, &text[0], length + 1);
        text.resize(static_cast<size_t>(length));
        RegSetValueExW(key, L"LastSentence", 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(text.c_str()),
                       static_cast<DWORD>((text.size() + 1) * sizeof(wchar_t)));
    }
    if (g_voiceCombo) {
        DWORD selected = static_cast<DWORD>(SendMessageW(g_voiceCombo, CB_GETCURSEL, 0, 0));
        RegSetValueExW(key, L"Voice", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&selected),
                       sizeof(selected));
    }
    if (g_speedCombo) {
        DWORD selected = static_cast<DWORD>(SendMessageW(g_speedCombo, CB_GETCURSEL, 0, 0));
        RegSetValueExW(key, L"Speed", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&selected),
                       sizeof(selected));
    }
    RegCloseKey(key);
}

DWORD LoadDword(const wchar_t* name, DWORD fallback) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegKey, 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return fallback;
    }
    DWORD value = 0;
    DWORD size = sizeof(value);
    DWORD type = 0;
    DWORD result = fallback;
    if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(&value), &size) ==
            ERROR_SUCCESS &&
        type == REG_DWORD) {
        result = value;
    }
    RegCloseKey(key);
    return result;
}

std::wstring LoadString(const wchar_t* name) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegKey, 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return std::wstring();
    }
    DWORD size = 0;
    DWORD type = 0;
    std::wstring result;
    if (RegQueryValueExW(key, name, nullptr, &type, nullptr, &size) == ERROR_SUCCESS &&
        type == REG_SZ && size >= sizeof(wchar_t)) {
        std::wstring buffer(size / sizeof(wchar_t) + 1, L'\0');
        if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(&buffer[0]),
                             &size) == ERROR_SUCCESS) {
            result.assign(buffer.c_str());
        }
    }
    RegCloseKey(key);
    return result;
}

void SetStatus(const std::wstring& text) {
    if (g_status) SetWindowTextW(g_status, text.c_str());
}

void SetNote(const std::wstring& text) {
    if (g_note) SetWindowTextW(g_note, text.c_str());
}

void FillVoiceCombo() {
    SendMessageW(g_voiceCombo, CB_RESETCONTENT, 0, 0);
    g_pickKind.clear();
    g_pickIndex.clear();

    int firstBundled = -1;
#ifdef PIPER_ENABLED
    const std::vector<BundledVoice>& bundled = BundledVoiceList();
    for (size_t i = 0; i < bundled.size(); ++i) {
        std::wstring label = L"مدمج · " + bundled[i].label;
        SendMessageW(g_voiceCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        g_pickKind.push_back(0);
        g_pickIndex.push_back(static_cast<int>(i));
        if (firstBundled < 0) firstBundled = static_cast<int>(g_pickKind.size()) - 1;
    }
#endif

    int firstEnUs = -1;
    int enUsCount = 0;
    for (size_t i = 0; i < g_voices.size(); ++i) {
        std::wstring label = L"ويندوز · " + g_voices[i].name;
        if (g_voices[i].enUs) {
            label += L"  (إنجليزي أمريكي)";
            ++enUsCount;
        }
        SendMessageW(g_voiceCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        g_pickKind.push_back(1);
        g_pickIndex.push_back(static_cast<int>(i));
        if (g_voices[i].enUs && firstEnUs < 0) firstEnUs = static_cast<int>(g_pickKind.size()) - 1;
    }

    int wanted = firstBundled >= 0 ? firstBundled : (firstEnUs >= 0 ? firstEnUs : 0);
    DWORD saved = LoadDword(L"Voice", static_cast<DWORD>(wanted));
    if (saved < g_pickKind.size()) wanted = static_cast<int>(saved);
    SendMessageW(g_voiceCombo, CB_SETCURSEL, static_cast<WPARAM>(wanted), 0);

    if (g_pickKind.empty()) {
        SetNote(L"مفيش أي صوت متاح: لا صوت مدمج جنب البرنامج ولا صوت في ويندوز. "
                L"اتأكد إن مجلد voices موجود جنب البرنامج.");
    } else if (firstBundled >= 0) {
        SetNote(L"الأصوات المدمجة جوّه البرنامج ومش محتاجة أي حاجة من ويندوز. "
                L"والأصوات اللي تحت بعلامة «ويندوز» هي اللي متثبتة على الجهاز (زي Anna) — "
                L"قارن بينهم واختار اللي يعجبك.");
    } else if (enUsCount == 1) {
        SetNote(L"الجهاز فيه صوت إنجليزي أمريكي واحد بس. "
                L"Control Panel ← Speech Recognition ← Text to Speech ← Voice selection.");
    } else {
        SetNote(L"لو الصوت مش واضح أو عايز أصوات تانية: "
                L"Control Panel ← Speech Recognition ← Text to Speech ← Voice selection.");
    }
#ifdef PIPER_ENABLED
    if (firstBundled < 0 && !g_bundledError.empty()) SetStatus(g_bundledError);
#endif
}

void ApplyVoiceAndRate() {
    if (!g_voice) return;
    int index = static_cast<int>(SendMessageW(g_voiceCombo, CB_GETCURSEL, 0, 0));
    if (index >= 0 && static_cast<size_t>(index) < g_voices.size()) {
        g_voice->SetVoice(g_voices[static_cast<size_t>(index)].token);
    }
    int speed = static_cast<int>(SendMessageW(g_speedCombo, CB_GETCURSEL, 0, 0));
    if (speed < 0 || speed > 4) speed = 2;
    g_voice->SetRate(kSpeedRates[speed]);
}

void PlaySentence() {
    int length = GetWindowTextLengthW(g_edit);
    if (length <= 0) {
        SetStatus(L"اكتب أو الزق جملة إنجليزي الأول.");
        SetFocus(g_edit);
        return;
    }
    std::wstring text(static_cast<size_t>(length) + 1, L'\0');
    GetWindowTextW(g_edit, &text[0], length + 1);
    text.resize(static_cast<size_t>(length));

    int item = static_cast<int>(SendMessageW(g_voiceCombo, CB_GETCURSEL, 0, 0));
    int speed = static_cast<int>(SendMessageW(g_speedCombo, CB_GETCURSEL, 0, 0));
    if (speed < 0 || speed > 4) speed = 2;

#ifdef PIPER_ENABLED
    if (item >= 0 && static_cast<size_t>(item) < g_pickKind.size() && g_pickKind[item] == 0) {
        // Same five steps, mapped to Piper's length scale: slower = longer.
        static const int kLengthPercent[5] = {70, 85, 100, 118, 140};
        std::wstring error;
        if (!BundledSpeak(g_pickIndex[item], text, kLengthPercent[speed], error)) {
            SetStatus(error);
            MessageBoxW(nullptr, error.c_str(), kAppTitle, MB_ICONERROR | MB_OK);
            return;
        }
        SetStatus(L"بينطق… (صوت مدمج)");
        SaveSettings();
        return;
    }
#endif

    if (!g_voice) {
        MessageBoxW(nullptr, L"مفيش محرك نطق متاح على الجهاز.", kAppTitle, MB_ICONERROR | MB_OK);
        return;
    }
    ApplyVoiceAndRate();
    HRESULT hr = g_voice->Speak(text.c_str(), SPF_ASYNC, nullptr);
    if (FAILED(hr)) {
        std::wstring message = L"النطق فشل. كود الخطأ: ";
        message += Hex(static_cast<unsigned long>(hr));
        SetStatus(message);
        MessageBoxW(nullptr, message.c_str(), kAppTitle, MB_ICONERROR | MB_OK);
        return;
    }
    SetStatus(L"بينطق…");
    SaveSettings();
}

void StopSpeaking() {
#ifdef PIPER_ENABLED
    BundledStop();
#endif
    if (!g_voice) {
        SetStatus(L"وقّف.");
        return;
    }
    g_voice->Speak(nullptr, SPF_ASYNC | SPF_PURGEBEFORESPEAK, nullptr);
    SetStatus(L"وقّف.");
}

HFONT MakeFont(int height, int weight, const wchar_t* face) {
    return CreateFontW(-height, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH | FF_DONTCARE, face);
}

void CreateControls(HWND hwnd) {
    HINSTANCE instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(hwnd, GWLP_HINSTANCE));

    g_fontUi = MakeFont(15, FW_NORMAL, L"Tahoma");
    g_fontEdit = MakeFont(17, FW_NORMAL, L"Segoe UI");
    g_fontTitle = MakeFont(21, FW_BOLD, L"Tahoma");

    HWND title = CreateWindowExW(0, L"STATIC", kAppTitle, WS_CHILD | WS_VISIBLE | SS_RIGHT, 16,
                                 10, kClientW - 32, 30, hwnd, nullptr, instance, nullptr);
    SendMessageW(title, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontTitle), TRUE);

    HWND hint = CreateWindowExW(
        0, L"STATIC", L"اكتب أو الزق جملة إنجليزي تحت، وبعدين اضغط «انطق».",
        WS_CHILD | WS_VISIBLE | SS_RIGHT, 16, 44, kClientW - 32, 20, hwnd, nullptr, instance,
        nullptr);
    SendMessageW(hint, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontUi), TRUE);

    g_edit = CreateWindowExW(
        WS_EX_CLIENTEDGE, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL |
            ES_LEFT,
        16, 70, kClientW - 32, 190, hwnd, reinterpret_cast<HMENU>(101), instance, nullptr);
    SendMessageW(g_edit, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontEdit), TRUE);
    SendMessageW(g_edit, EM_SETLIMITTEXT, 4000, 0);

    HWND play = CreateWindowExW(0, L"BUTTON", L"انطق",
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, kClientW - 150,
                                274, 134, 38, hwnd, reinterpret_cast<HMENU>(102), instance,
                                nullptr);
    SendMessageW(play, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontUi), TRUE);

    HWND stop = CreateWindowExW(0, L"BUTTON", L"وقّف",
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, kClientW - 294,
                                274, 134, 38, hwnd, reinterpret_cast<HMENU>(103), instance,
                                nullptr);
    SendMessageW(stop, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontUi), TRUE);

    HWND voiceLabel = CreateWindowExW(0, L"STATIC", L"الصوت:", WS_CHILD | WS_VISIBLE | SS_RIGHT,
                                      kClientW - 150, 326, 134, 20, hwnd, nullptr, instance,
                                      nullptr);
    SendMessageW(voiceLabel, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontUi), TRUE);

    g_voiceCombo = CreateWindowExW(0, L"COMBOBOX", L"",
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL |
                                       CBS_DROPDOWNLIST,
                                   16, 322, kClientW - 182, 220, hwnd,
                                   reinterpret_cast<HMENU>(104), instance, nullptr);
    SendMessageW(g_voiceCombo, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontUi), TRUE);

    HWND speedLabel = CreateWindowExW(0, L"STATIC", L"السرعة:", WS_CHILD | WS_VISIBLE | SS_RIGHT,
                                      kClientW - 150, 362, 134, 20, hwnd, nullptr, instance,
                                      nullptr);
    SendMessageW(speedLabel, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontUi), TRUE);

    g_speedCombo = CreateWindowExW(0, L"COMBOBOX", L"",
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST, 16,
                                   358, 220, 200, hwnd, reinterpret_cast<HMENU>(105), instance,
                                   nullptr);
    SendMessageW(g_speedCombo, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontUi), TRUE);
    for (int i = 0; i < 5; ++i) {
        SendMessageW(g_speedCombo, CB_ADDSTRING, 0,
                     reinterpret_cast<LPARAM>(kSpeedLabels[i]));
    }
    DWORD savedSpeed = LoadDword(L"Speed", 2);
    if (savedSpeed > 4) savedSpeed = 2;
    SendMessageW(g_speedCombo, CB_SETCURSEL, static_cast<WPARAM>(savedSpeed), 0);

    g_note = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_RIGHT,
                             16, 400, kClientW - 32, 90, hwnd, nullptr, instance, nullptr);
    SendMessageW(g_note, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontUi), TRUE);

    g_status = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_RIGHT, 16, 502,
                               kClientW - 32, 40, hwnd, nullptr, instance, nullptr);
    SendMessageW(g_status, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontUi), TRUE);

    std::wstring last = LoadString(L"LastSentence");
    if (!last.empty()) SetWindowTextW(g_edit, last.c_str());
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_CREATE:
            CreateControls(hwnd);
            return 0;
        case WM_COMMAND: {
            int id = LOWORD(wParam);
            if (id == 102) {
                PlaySentence();
                return 0;
            }
            if (id == 103) {
                StopSpeaking();
                return 0;
            }
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            HDC dc = reinterpret_cast<HDC>(wParam);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(32, 32, 32));
            return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
        }
        case WM_CLOSE:
#ifdef PIPER_ENABLED
            BundledStop();
#endif
            SaveSettings();
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

int RunWindowed(HINSTANCE instance, int showCommand) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    HRESULT hr = CoCreateInstance(__uuidof(SpVoice), nullptr, CLSCTX_ALL, __uuidof(ISpVoice),
                                  reinterpret_cast<void**>(&g_voice));
    std::vector<VoiceEntry> voices;
    HRESULT voicesHr = EnumerateVoices(voices);

#ifdef PIPER_ENABLED
    if (!BundledInit(ExeDirectory(), g_bundledError)) {
        g_bundledError = L"الأصوات المدمجة مش متاحة: " + g_bundledError;
    }
#endif

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    wc.lpszClassName = L"RedaSpeakWindow";
    if (!RegisterClassExW(&wc)) return 1;

    RECT rect = {0, 0, kClientW, kClientH};
    AdjustWindowRectEx(&rect, WS_OVERLAPPEDWINDOW, FALSE, 0);
    HWND hwnd = CreateWindowExW(0, L"RedaSpeakWindow", kAppTitle, WS_OVERLAPPEDWINDOW,
                                CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left,
                                rect.bottom - rect.top, nullptr, nullptr, instance, nullptr);
    if (!hwnd) return 1;

    ShowWindow(hwnd, showCommand);
    UpdateWindow(hwnd);

    if (FAILED(hr) || !g_voice) {
        std::wstring message = L"مفيش محرك نطق (SAPI) متاح على الجهاز. كود الخطأ: ";
        message += Hex(static_cast<unsigned long>(hr));
        SetStatus(message);
        MessageBoxW(hwnd, message.c_str(), kAppTitle, MB_ICONERROR | MB_OK);
    } else if (FAILED(voicesHr)) {
        std::wstring note = L"مش قادر أقرا قايمة الأصوات. كود الخطأ: ";
        note += Hex(static_cast<unsigned long>(voicesHr));
        SetStatus(note);
    }

    FillVoiceCombo();

    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_voice) g_voice->Release();
    FreeVoices();
    if (g_fontUi) DeleteObject(g_fontUi);
    if (g_fontEdit) DeleteObject(g_fontEdit);
    if (g_fontTitle) DeleteObject(g_fontTitle);
    CoUninitialize();
    return 0;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR commandLine, int showCommand) {
    if (commandLine && wcsstr(commandLine, L"--say-bundled") != nullptr) {
#ifdef PIPER_ENABLED
        return RunSayBundled(commandLine);
#else
        WriteToStdout(L"this build has no bundled voices\n");
        return 3;
#endif
    }
    if (commandLine && wcsstr(commandLine, L"--list-voices") != nullptr) {
        return RunListVoices();
    }
    return RunWindowed(instance, showCommand);
}
