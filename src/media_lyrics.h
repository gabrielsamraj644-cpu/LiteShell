#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct MediaSnapshot {
    bool hasSession = false;
    bool isPlaying = false;
    std::wstring title;
    std::wstring artist;
    std::wstring currentLyric;
    std::wstring nextLyric;
    double progress = 0.0;
    uint64_t artVersion = 0;
    std::vector<uint8_t> artBytes;
};

class MediaLyricsService {
public:
    void Start();
    void Stop();
    MediaSnapshot GetSnapshot() const;
    void TogglePlayPause();
    void NextTrack();
    void PrevTrack();

private:
    struct LyricLine {
        double timeSec = 0.0;
        std::wstring text;
    };

    void WorkerLoop();
    std::vector<LyricLine> FetchSyncedLyrics(const std::wstring& title, const std::wstring& artist);

    mutable std::mutex m_mtx;
    MediaSnapshot m_snap;

    std::atomic<bool> m_running{ false };
    std::atomic<bool> m_stop{ false };
    std::atomic<bool> m_cmdPlayPause{ false };
    std::atomic<bool> m_cmdNext{ false };
    std::atomic<bool> m_cmdPrev{ false };

    std::mutex m_cvMtx;
    std::condition_variable m_cv;
    std::thread m_thread;
};
