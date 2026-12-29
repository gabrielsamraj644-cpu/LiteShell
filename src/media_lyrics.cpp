#include "media_lyrics.h"
#include <windows.h>
#include <winhttp.h>
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cwctype>
#include <memory>

namespace {
using namespace winrt::Windows::Media::Control;
using namespace winrt::Windows::Storage::Streams;

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

std::wstring UrlEncodeUtf8(const std::wstring& w) {
    std::string u8 = WideToUtf8(w);
    std::wstring out;
    out.reserve(u8.size() * 2);
    static constexpr wchar_t HEX[] = L"0123456789ABCDEF";
    for (unsigned char c : u8) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<wchar_t>(c));
        } else {
            out.push_back(L'%');
            out.push_back(HEX[(c >> 4) & 0xF]);
            out.push_back(HEX[c & 0xF]);
        }
    }
    return out;
}

void AppendCodepointUtf8(std::string& dst, uint32_t cp) {
    if (cp <= 0x7Fu) {
        dst.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        dst.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        dst.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        dst.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        dst.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        dst.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        dst.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        dst.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        dst.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        dst.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

uint32_t ParseHex4(const std::string& s, size_t pos, bool& ok) {
    if (pos + 4 > s.size()) { ok = false; return 0; }
    uint32_t val = 0;
    for (size_t i = 0; i < 4; ++i) {
        char c = s[pos + i];
        val <<= 4;
        if (c >= '0' && c <= '9') val |= static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') val |= static_cast<uint32_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') val |= static_cast<uint32_t>(c - 'A' + 10);
        else { ok = false; return 0; }
    }
    ok = true;
    return val;
}

std::string ExtractSyncedLyricsJson(const std::string& json) {
    const std::string key = "\"syncedLyrics\"";
    size_t pos = json.find(key);
    if (pos == std::string::npos) return {};
    pos = json.find(':', pos + key.size());
    if (pos == std::string::npos) return {};
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) {
        ++pos;
    }
    if (pos >= json.size() || json[pos] != '"') return {};
    ++pos;

    std::string out;
    out.reserve(1024);
    while (pos < json.size()) {
        char c = json[pos++];
        if (c == '"') break;
        if (c == '\\' && pos < json.size()) {
            char e = json[pos++];
            switch (e) {
            case '"':  out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/':  out.push_back('/'); break;
            case 'b':  out.push_back('\b'); break;
            case 'f':  out.push_back('\f'); break;
            case 'n':  out.push_back('\n'); break;
            case 'r':  out.push_back('\r'); break;
            case 't':  out.push_back('\t'); break;
            case 'u': {
                bool ok = false;
                uint32_t cp = ParseHex4(json, pos, ok);
                if (!ok) break;
                pos += 4;
                if (cp >= 0xD800u && cp <= 0xDBFFu && pos + 6 <= json.size() &&
                    json[pos] == '\\' && json[pos + 1] == 'u') {
                    bool ok2 = false;
                    uint32_t low = ParseHex4(json, pos + 2, ok2);
                    if (ok2 && low >= 0xDC00u && low <= 0xDFFFu) {
                        pos += 6;
                        cp = 0x10000u + (((cp - 0xD800u) << 10) | (low - 0xDC00u));
                    }
                }
                AppendCodepointUtf8(out, cp);
                break;
            }
            default: out.push_back(e); break;
            }
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::wstring TrimWide(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && iswspace(s[a])) ++a;
    while (b > a && iswspace(s[b - 1])) --b;
    return s.substr(a, b - a);
}
} // namespace

void MediaLyricsService::Start() {
    if (m_running.exchange(true)) return;
    m_stop = false;
    m_thread = std::thread([this]() { WorkerLoop(); });
}

void MediaLyricsService::Stop() {
    if (!m_running.exchange(false)) return;
    m_stop = true;
    m_cv.notify_all();
    if (m_thread.joinable()) m_thread.join();
}

MediaSnapshot MediaLyricsService::GetSnapshot() const {
    std::lock_guard<std::mutex> lock(m_mtx);
    return m_snap;
}

void MediaLyricsService::TogglePlayPause() {
    m_cmdPlayPause = true;
    m_cv.notify_all();
}

void MediaLyricsService::NextTrack() {
    m_cmdNext = true;
    m_cv.notify_all();
}

void MediaLyricsService::PrevTrack() {
    m_cmdPrev = true;
    m_cv.notify_all();
}

std::vector<MediaLyricsService::LyricLine> MediaLyricsService::FetchSyncedLyrics(
    const std::wstring& title, const std::wstring& artist) {
    std::vector<LyricLine> lines;
    if (title.empty()) return lines;

    std::wstring path = L"/api/get?track_name=" + UrlEncodeUtf8(title);
    if (!artist.empty()) {
        path += L"&artist_name=" + UrlEncodeUtf8(artist);
    }

    HINTERNET hSess = WinHttpOpen(L"LiteShell/2.1", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSess) return lines;
    WinHttpSetTimeouts(hSess, 3000, 3000, 3000, 3000);

    HINTERNET hConn = WinHttpConnect(hSess, L"lrclib.net", INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET hReq = hConn ? WinHttpOpenRequest(hConn, L"GET", path.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;

    std::string body;
    if (hReq && WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD status = 0, stSz = sizeof(status);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &stSz, WINHTTP_NO_HEADER_INDEX);
        if (status == 200) {
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0 && body.size() < 262144) {
                size_t oldSz = body.size();
                body.resize(oldSz + avail);
                DWORD read = 0;
                if (WinHttpReadData(hReq, body.data() + oldSz, avail, &read)) {
                    body.resize(oldSz + read);
                } else {
                    body.resize(oldSz);
                    break;
                }
                if (m_stop) break;
            }
        }
    }

    if (hReq) WinHttpCloseHandle(hReq);
    if (hConn) WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSess);

    if (body.empty() || m_stop) return lines;
    std::string lrcU8 = ExtractSyncedLyricsJson(body);
    if (lrcU8.empty()) return lines;
    std::wstring lrc = Utf8ToWide(lrcU8);

    size_t start = 0;
    while (start < lrc.size()) {
        size_t nl = lrc.find(L'\n', start);
        std::wstring row = (nl == std::wstring::npos) ? lrc.substr(start) : lrc.substr(start, nl - start);
        start = (nl == std::wstring::npos) ? lrc.size() : nl + 1;
        if (row.size() < 6 || row[0] != L'[' || !iswdigit(row[1])) continue;
        size_t close = row.find(L']');
        if (close == std::wstring::npos) continue;

        std::wstring stamp = row.substr(1, close - 1);
        int mins = 0;
        double secs = 0.0;
        if (swscanf_s(stamp.c_str(), L"%d:%lf", &mins, &secs) == 2 && mins >= 0 && secs >= 0.0) {
            std::wstring txt = TrimWide(row.substr(close + 1));
            if (!txt.empty()) {
                lines.push_back({ static_cast<double>(mins) * 60.0 + secs, std::move(txt) });
            }
        }
    }

    std::sort(lines.begin(), lines.end(), [](const LyricLine& a, const LyricLine& b) {
        return a.timeSec < b.timeSec;
    });
    return lines;
}

void MediaLyricsService::WorkerLoop() {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);

    struct EventBridge {
        std::mutex mtx;
        MediaLyricsService* owner = nullptr;
        std::atomic<bool> propsDirty{ true };
        std::atomic<bool> eventFired{ false };
    };

    auto bridge = std::make_shared<EventBridge>();
    bridge->owner = this;

    auto signalWake = [bridge](bool markProps) {
        if (markProps) bridge->propsDirty.store(true, std::memory_order_release);
        bridge->eventFired.store(true, std::memory_order_release);
        std::lock_guard<std::mutex> lk(bridge->mtx);
        if (bridge->owner) bridge->owner->m_cv.notify_all();
    };

    GlobalSystemMediaTransportControlsSessionManager mgr{ nullptr };
    winrt::event_token tokMgr{};
    bool hasMgrToken = false;

    GlobalSystemMediaTransportControlsSession subscribedSession{ nullptr };
    winrt::event_token tokPb{}, tokProps{}, tokTl{};
    bool hasSessionTokens = false;

    auto detachSession = [&]() {
        if (subscribedSession && hasSessionTokens) {
            try {
                subscribedSession.PlaybackInfoChanged(tokPb);
                subscribedSession.MediaPropertiesChanged(tokProps);
                subscribedSession.TimelinePropertiesChanged(tokTl);
            } catch (...) {}
        }
        subscribedSession = nullptr;
        hasSessionTokens = false;
    };

    auto detachMgr = [&]() {
        detachSession();
        if (mgr && hasMgrToken) {
            try { mgr.CurrentSessionChanged(tokMgr); } catch (...) {}
        }
        mgr = nullptr;
        hasMgrToken = false;
    };

    std::wstring lastTrackKey;
    std::wstring cachedTitle;
    std::wstring cachedArtist;
    std::vector<LyricLine> cachedLyrics;
    std::vector<uint8_t> cachedArt;
    uint64_t artVersion = 0;

    while (!m_stop) {
        bool hasActiveSession = false;
        bool isPlayingNow = false;

        try {
            if (!mgr) {
                mgr = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
                if (mgr) {
                    tokMgr = mgr.CurrentSessionChanged([signalWake](auto const&, auto const&) {
                        signalWake(true);
                    });
                    hasMgrToken = true;
                }
            }

            GlobalSystemMediaTransportControlsSession session = mgr ? mgr.GetCurrentSession() : nullptr;

            if (session != subscribedSession) {
                detachSession();
                subscribedSession = session;
                if (subscribedSession) {
                    tokPb = subscribedSession.PlaybackInfoChanged([signalWake](auto const&, auto const&) {
                        signalWake(false);
                    });
                    tokProps = subscribedSession.MediaPropertiesChanged([signalWake](auto const&, auto const&) {
                        signalWake(true);
                    });
                    tokTl = subscribedSession.TimelinePropertiesChanged([signalWake](auto const&, auto const&) {
                        signalWake(false);
                    });
                    hasSessionTokens = true;
                    bridge->propsDirty.store(true, std::memory_order_release);
                }
            }

            if (session) {
                hasActiveSession = true;
                if (m_cmdPlayPause.exchange(false)) session.TryTogglePlayPauseAsync().get();
                if (m_cmdNext.exchange(false))      session.TrySkipNextAsync().get();
                if (m_cmdPrev.exchange(false))      session.TrySkipPreviousAsync().get();
            } else {
                m_cmdPlayPause = false;
                m_cmdNext = false;
                m_cmdPrev = false;
            }

            if (session) {
                MediaSnapshot nextSnap;
                nextSnap.hasSession = true;
                auto pb = session.GetPlaybackInfo();
                nextSnap.isPlaying = (pb.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing);
                isPlayingNow = nextSnap.isPlaying;

                bool needProps = bridge->propsDirty.exchange(false, std::memory_order_acq_rel) || cachedTitle.empty();
                if (needProps) {
                    auto props = session.TryGetMediaPropertiesAsync().get();
                    if (props) {
                        cachedTitle  = props.Title().c_str();
                        cachedArtist = props.Artist().c_str();
                    }

                    std::wstring key = cachedTitle + L"|" + cachedArtist;
                    if (key != lastTrackKey) {
                        lastTrackKey = key;
                        cachedArt.clear();
                        cachedLyrics.clear();

                        if (props && props.Thumbnail()) {
                            try {
                                auto stream = props.Thumbnail().OpenReadAsync().get();
                                uint64_t sz64 = stream.Size();
                                if (sz64 > 0 && sz64 <= 4ULL * 1024ULL * 1024ULL) {
                                    uint32_t sz = static_cast<uint32_t>(sz64);
                                    DataReader reader(stream.GetInputStreamAt(0));
                                    uint32_t loaded = reader.LoadAsync(sz).get();
                                    if (loaded > 0) {
                                        cachedArt.resize(loaded);
                                        reader.ReadBytes(winrt::array_view<uint8_t>(
                                            cachedArt.data(), cachedArt.data() + cachedArt.size()));
                                    }
                                    reader.Close();
                                }
                                stream.Close();
                            } catch (...) {
                                cachedArt.clear();
                            }
                        }
                        ++artVersion;

                        if (!cachedTitle.empty() && !m_stop) {
                            cachedLyrics = FetchSyncedLyrics(cachedTitle, cachedArtist);
                        }
                    }
                }

                nextSnap.title  = cachedTitle;
                nextSnap.artist = cachedArtist;

                auto tl = session.GetTimelineProperties();
                double startSec = std::chrono::duration<double>(tl.StartTime()).count();
                double endSec   = std::chrono::duration<double>(tl.EndTime()).count();
                double durSec   = std::max(0.0, endSec - startSec);
                double posSec   = std::chrono::duration<double>(tl.Position()).count() - startSec;

                if (nextSnap.isPlaying && tl.LastUpdatedTime().time_since_epoch().count() > 0) {
                    double elapsed = std::chrono::duration<double>(winrt::clock::now() - tl.LastUpdatedTime()).count();
                    if (elapsed > 0.0 && elapsed < 3600.0) posSec += elapsed;
                }
                if (durSec > 0.0) {
                    posSec = std::clamp(posSec, 0.0, durSec);
                    nextSnap.progress = posSec / durSec;
                }

                if (!cachedLyrics.empty()) {
                    size_t match = static_cast<size_t>(-1);
                    for (size_t i = 0; i < cachedLyrics.size(); ++i) {
                        if (cachedLyrics[i].timeSec <= posSec + 0.15) match = i;
                        else break;
                    }
                    if (match != static_cast<size_t>(-1)) {
                        nextSnap.currentLyric = cachedLyrics[match].text;
                        if (match + 1 < cachedLyrics.size()) {
                            nextSnap.nextLyric = cachedLyrics[match + 1].text;
                        }
                    }
                }

                nextSnap.artVersion = artVersion;
                nextSnap.artBytes = cachedArt;

                std::lock_guard<std::mutex> lock(m_mtx);
                m_snap = std::move(nextSnap);
            } else if (!lastTrackKey.empty()) {
                lastTrackKey.clear();
                cachedTitle.clear();
                cachedArtist.clear();
                cachedLyrics.clear();
                cachedArt.clear();
                ++artVersion;

                MediaSnapshot emptySnap;
                emptySnap.artVersion = artVersion;
                std::lock_guard<std::mutex> lock(m_mtx);
                m_snap = std::move(emptySnap);
            }
        } catch (...) {
            detachMgr();
        }

        const auto waitMs = !hasActiveSession
            ? std::chrono::milliseconds(30000)
            : (isPlayingNow ? std::chrono::milliseconds(500) : std::chrono::milliseconds(15000));

        std::unique_lock<std::mutex> cvLock(m_cvMtx);
        m_cv.wait_for(cvLock, waitMs, [&]() {
            return m_stop.load() || m_cmdPlayPause.load() || m_cmdNext.load() ||
                   m_cmdPrev.load() || bridge->eventFired.load(std::memory_order_acquire);
        });
        bridge->eventFired.store(false, std::memory_order_release);
    }

    detachMgr();
    {
        std::lock_guard<std::mutex> lk(bridge->mtx);
        bridge->owner = nullptr;
    }
    winrt::uninit_apartment();
}
