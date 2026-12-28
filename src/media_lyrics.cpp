#include "media_lyrics.h"
#include "config.h"
#include <winhttp.h>
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace winrt::Windows::Media::Control;

namespace {
std::string ToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int sz = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string out(sz > 0 ? sz - 1 : 0, '\0');
    if (sz > 1) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, out.data(), sz, nullptr, nullptr);
    return out;
}

std::wstring FromUtf8(const std::string& s) {
    if (s.empty()) return {};
    int sz = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring out(sz > 0 ? sz - 1 : 0, L'\0');
    if (sz > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), sz);
    return out;
}

std::string UrlEncode(const std::string& s) {
    static const char hex[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(hex[(c >> 4) & 0xF]);
            out.push_back(hex[c & 0xF]);
        }
    }
    return out;
}

std::string ExtractJsonString(const std::string& json, const char* key) {
    std::string pat = std::string("\"") + key + "\"";
    auto p = json.find(pat);
    if (p == std::string::npos) return {};
    p = json.find(':', p + pat.size());
    if (p == std::string::npos) return {};
    while (p + 1 < json.size() && (json[p + 1] == ' ' || json[p + 1] == '\t')) ++p;
    if (p + 1 >= json.size() || json[p + 1] != '"') return {};
    p += 2;
    std::string out;
    for (size_t i = p; i < json.size(); ++i) {
        char c = json[i];
        if (c == '\\' && i + 1 < json.size()) {
            char n = json[++i];
            if (n == 'n') out.push_back('\n');
            else if (n == 'r') out.push_back('\r');
            else if (n == 't') out.push_back('\t');
            else if (n == '"' || n == '\\' || n == '/') out.push_back(n);
        } else if (c == '"') {
            break;
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::filesystem::path LyricsCacheFile(const std::wstring& key) {
    std::wstring dir = GetAppDataDir() + L"\\lyrics";
    CreateDirectoryW(dir.c_str(), nullptr);
    size_t h = std::hash<std::wstring>{}(key);
    return std::filesystem::path(dir) / (std::to_wstring(h) + L".lrc");
}
} // namespace

void MediaLyricsService::Start() {
    if (m_running.exchange(true)) return;
    m_worker = std::thread(&MediaLyricsService::WorkerLoop, this);
}

void MediaLyricsService::Stop() {
    m_running.store(false);
    if (m_worker.joinable()) m_worker.join();
}

void MediaLyricsService::TogglePlayPause() { m_pendingCmd.store(static_cast<int>(Cmd::Toggle)); }
void MediaLyricsService::NextTrack()       { m_pendingCmd.store(static_cast<int>(Cmd::Next)); }
void MediaLyricsService::PrevTrack()       { m_pendingCmd.store(static_cast<int>(Cmd::Prev)); }

MediaSnapshot MediaLyricsService::GetSnapshot() {
    std::lock_guard<std::mutex> lk(m_mtx);
    MediaSnapshot out = m_snap;
    int64_t livePos = m_posBaseMs;
    if (out.isPlaying && m_posTick > 0) {
        livePos += static_cast<int64_t>(GetTickCount64() - m_posTick);
    }
    if (m_durMs > 0) {
        out.progress = std::clamp(static_cast<double>(livePos) / static_cast<double>(m_durMs), 0.0, 1.0);
    }
    if (!m_lyrics.empty()) {
        size_t idx = 0;
        bool found = false;
        for (size_t i = 0; i < m_lyrics.size(); ++i) {
            if (m_lyrics[i].ms <= livePos) { idx = i; found = true; }
            else break;
        }
        if (found) {
            out.currentLyric = m_lyrics[idx].text;
            if (idx + 1 < m_lyrics.size()) out.nextLyric = m_lyrics[idx + 1].text;
        } else {
            out.currentLyric = m_lyrics[0].text;
        }
    }
    return out;
}

void MediaLyricsService::ParseLrc(const std::string& utf8Lrc) {
    std::vector<LyricLine> lines;
    std::istringstream iss(utf8Lrc);
    std::string raw;
    while (std::getline(iss, raw)) {
        if (raw.size() > 6 && raw[0] == '[') {
            auto close = raw.find(']');
            if (close != std::string::npos) {
                std::string ts = raw.substr(1, close - 1);
                int mm = 0, ss = 0, frac = 0;
                char colon = 0, dot = 0;
                std::istringstream tss(ts);
                if (tss >> mm >> colon >> ss && colon == ':') {
                    int64_t ms = (mm * 60 + ss) * 1000LL;
                    if (tss >> dot >> frac && dot == '.') {
                        ms += (frac < 100 ? frac * 10 : frac);
                    }
                    std::wstring txt = FromUtf8(raw.substr(close + 1));
                    while (!txt.empty() && (txt.front() == L' ' || txt.front() == L'\t')) txt.erase(txt.begin());
                    while (!txt.empty() && (txt.back() == L'\r' || txt.back() == L' ')) txt.pop_back();
                    if (!txt.empty()) lines.push_back({ ms, txt });
                }
            }
        }
    }
    std::sort(lines.begin(), lines.end(), [](const auto& a, const auto& b) { return a.ms < b.ms; });
    std::lock_guard<std::mutex> lk(m_mtx);
    m_lyrics = std::move(lines);
}

void MediaLyricsService::FetchLyricsFor(const std::wstring& artist, const std::wstring& title) {
    std::wstring key = artist + L"|" + title;
    auto cache = LyricsCacheFile(key);
    {
        std::ifstream ifs(cache, std::ios::binary);
        if (ifs.is_open()) {
            std::string body((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            ParseLrc(body);
            return;
        }
    }
    if (title.empty()) return;

    std::string path = "/api/get?artist_name=" + UrlEncode(ToUtf8(artist)) +
                       "&track_name=" + UrlEncode(ToUtf8(title));
    std::wstring wpath = FromUtf8(path);

    HINTERNET hSession = WinHttpOpen(L"LiteShell/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0);
    if (!hSession) return;
    WinHttpSetTimeouts(hSession, 3000, 3000, 3000, 4000);
    HINTERNET hConn = WinHttpConnect(hSession, L"lrclib.net", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConn) { WinHttpCloseHandle(hSession); return; }

    HINTERNET hReq = WinHttpOpenRequest(hConn, L"GET", wpath.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    std::string body;
    if (hReq && WinHttpSendRequest(hReq, nullptr, 0, nullptr, 0, 0, 0) &&
        WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD status = 0, sz = sizeof(status);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            nullptr, &status, &sz, nullptr);
        if (status == 200) {
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0 && body.size() < 262144) {
                std::string chunk(avail, '\0');
                DWORD read = 0;
                if (!WinHttpReadData(hReq, chunk.data(), avail, &read)) break;
                body.append(chunk.data(), read);
            }
        }
    }
    if (hReq) WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSession);

    if (body.empty()) return;
    std::string synced = ExtractJsonString(body, "syncedLyrics");
    if (!synced.empty()) {
        std::ofstream ofs(cache, std::ios::binary);
        if (ofs.is_open()) ofs.write(synced.data(), static_cast<std::streamsize>(synced.size()));
        ParseLrc(synced);
    } else {
        std::string plain = ExtractJsonString(body, "plainLyrics");
        if (!plain.empty()) {
            std::istringstream iss(plain);
            std::string first;
            std::getline(iss, first);
            std::lock_guard<std::mutex> lk(m_mtx);
            m_lyrics = { { 0, FromUtf8(first) } };
        }
    }
}

void MediaLyricsService::WorkerLoop() {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    GlobalSystemMediaTransportControlsSessionManager mgr{ nullptr };

    while (m_running.load()) {
        try {
            if (!mgr) {
                mgr = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
            }
            auto session = mgr ? mgr.GetCurrentSession() : nullptr;

            int cmdVal = m_pendingCmd.exchange(0);
            if (session && cmdVal != 0) {
                auto cmd = static_cast<Cmd>(cmdVal);
                if (cmd == Cmd::Toggle) session.TryTogglePlayPauseAsync().get();
                else if (cmd == Cmd::Next) session.TrySkipNextAsync().get();
                else if (cmd == Cmd::Prev) session.TrySkipPreviousAsync().get();
            }

            if (session) {
                auto props = session.TryGetMediaPropertiesAsync().get();
                auto pinfo = session.GetPlaybackInfo();
                auto tl = session.GetTimelineProperties();

                std::wstring title = props ? std::wstring(props.Title().c_str()) : L"";
                std::wstring artist = props ? std::wstring(props.Artist().c_str()) : L"";
                bool playing = pinfo &&
                    pinfo.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
                int64_t posMs = std::chrono::duration_cast<std::chrono::milliseconds>(tl.Position()).count();
                int64_t durMs = std::chrono::duration_cast<std::chrono::milliseconds>(tl.EndTime() - tl.StartTime()).count();

                std::wstring key = artist + L"|" + title;
                bool changed = false;
                {
                    std::lock_guard<std::mutex> lk(m_mtx);
                    m_snap.hasSession = true;
                    m_snap.isPlaying = playing;
                    m_snap.title = title;
                    m_snap.artist = artist;
                    m_posBaseMs = posMs;
                    m_durMs = durMs;
                    m_posTick = GetTickCount64();
                    if (key != m_lastKey) {
                        m_lastKey = key;
                        m_lyrics.clear();
                        m_snap.currentLyric.clear();
                        m_snap.nextLyric.clear();
                        changed = true;
                    }
                }
                if (changed) FetchLyricsFor(artist, title);
            } else {
                std::lock_guard<std::mutex> lk(m_mtx);
                m_snap = {};
                m_lastKey.clear();
                m_lyrics.clear();
            }
        } catch (...) {
            mgr = nullptr;
        }
        for (int i = 0; i < 8 && m_running.load(); ++i) Sleep(100);
    }
    winrt::uninit_apartment();
}
