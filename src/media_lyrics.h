#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct LyricLine {
    int64_t ms = 0;
    std::wstring text;
};

struct MediaSnapshot {
    bool hasSession = false;
    bool isPlaying = false;
    std::wstring title;
    std::wstring artist;
    std::wstring currentLyric;
    std::wstring nextLyric;
    double progress = 0.0;
};

class MediaLyricsService {
public:
    void Start();
    void Stop();
    MediaSnapshot GetSnapshot();
    void TogglePlayPause();
    void NextTrack();
    void PrevTrack();

private:
    enum class Cmd { None, Toggle, Next, Prev };

    void WorkerLoop();
    void FetchLyricsFor(const std::wstring& artist, const std::wstring& title);
    void ParseLrc(const std::string& utf8Lrc);

    std::atomic<bool> m_running{ false };
    std::atomic<int> m_pendingCmd{ 0 };
    std::thread m_worker;

    std::mutex m_mtx;
    MediaSnapshot m_snap;
    std::wstring m_lastKey;
    std::vector<LyricLine> m_lyrics;
    int64_t m_posBaseMs = 0;
    int64_t m_durMs = 0;
    ULONGLONG m_posTick = 0;
};
