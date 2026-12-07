#include "engine.hpp"

#include <mmsystem.h>
#include <mmreg.h>

#include <algorithm>
#include <chrono>
#include <cstring>

namespace vp {

using namespace lxvoxel::container;

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}
std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

namespace {

bool read_all(const std::wstring& path, std::vector<uint8_t>& out) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    bool ok = GetFileSizeEx(f, &sz) && sz.QuadPart >= 0 && sz.QuadPart < (int64_t(4) << 30);
    if (ok) {
        out.resize(size_t(sz.QuadPart));
        size_t got = 0;
        while (ok && got < out.size()) {
            DWORD n = 0;
            const DWORD want = DWORD(std::min<size_t>(out.size() - got, 1u << 24));
            ok = ReadFile(f, out.data() + got, want, &n, nullptr) && n > 0;
            got += n;
        }
    }
    CloseHandle(f);
    return ok;
}

std::wstring tag(const TrackInfo& t, const char* key) { const std::string* v = t.tag(key); return v ? widen(*v) : std::wstring(); }

std::wstring stem(const std::wstring& path) {
    size_t a = path.find_last_of(L"\\/");
    a = a == std::wstring::npos ? 0 : a + 1;
    size_t b = path.find_last_of(L'.');
    if (b == std::wstring::npos || b < a) b = path.size();
    return path.substr(a, b - a);
}

// A decoder that is no longer needed is ended on its own thread: its destructor waits until it lets go of the
// process-wide LX decoder, which can take a moment.
void bury(std::unique_ptr<Decoder>& d) {
    if (!d) return;
    d->abort();
    std::thread([p = d.release()] { delete p; }).detach();
}

} // namespace

std::vector<ItemP> load_items(const std::wstring& path, std::wstring& err) {
    std::vector<ItemP> out;
    std::vector<uint8_t> bytes;
    if (!read_all(path, bytes)) { err = L"cannot read the file"; return out; }
    auto file = std::make_shared<File>();
    std::string e;
    if (!load_any(bytes.data(), bytes.size(), *file, e)) { err = widen(e); return out; }
    bytes.clear(); bytes.shrink_to_fit();
    const std::wstring name = stem(path);
    const size_t n = file->tracks.size();
    for (size_t i = 0; i < n; ++i) {
        const Track& t = file->tracks[i];
        if (t.info.codec != CODEC_LX || t.frames.empty()) continue;
        auto it = std::make_shared<Item>();
        it->file = file; it->track = uint32_t(i); it->path = path;
        it->title = tag(t.info, "TITLE");
        if (it->title.empty()) it->title = n > 1 ? name + L" (" + std::to_wstring(i + 1) + L")" : name;
        it->artist = tag(t.info, "ARTIST");
        if (it->artist.empty()) it->artist = tag(t.info, "ALBUMARTIST");
        it->album = tag(t.info, "ALBUM");
        if (it->album.empty() && !file->stream.name.empty()) it->album = widen(file->stream.name);
        it->number = tag(t.info, "TRACKNUMBER");
        if (const size_t s = it->number.find(L'/'); s != std::wstring::npos) it->number.resize(s);
        if (it->number.empty() && n > 1) it->number = std::to_wstring(i + 1);
        it->samples = t.info.samples;
        it->rate = t.info.sample_rate ? t.info.sample_rate : 48000;
        out.push_back(std::move(it));
    }
    if (out.empty()) err = L"no playable track";
    return out;
}

// ---------------------------------------------------------------- engine
Engine::~Engine() { stop(); }

void Engine::start(HWND notify) {
    hwnd_ = notify;
    if (!th_.joinable()) th_ = std::thread([this] { run(); });
}

void Engine::stop() {
    quit_ = true;
    if (th_.joinable()) th_.join();
    std::lock_guard<std::mutex> lk(mu_);
    bury(dcur_); bury(dnxt_);
}

void Engine::notify() { if (hwnd_) PostMessageW(hwnd_, WM_ENGINE, 0, 0); }

std::unique_ptr<Decoder> Engine::make(const ItemP& it) {
    auto d = std::make_unique<Decoder>();
    std::string err;
    if (!d->start(it->t().info, err)) { it->error = widen(err); return nullptr; }
    for (const auto& f : it->t().frames) d->push(f);
    d->finish();
    return d;
}

int Engine::index_of(const ItemP& it) const {
    if (!it) return -1;
    if (cur_idx_ >= 0 && cur_idx_ < int(list_.size()) && list_[size_t(cur_idx_)] == it) return cur_idx_;
    for (size_t i = 0; i < list_.size(); ++i) if (list_[i] == it) return int(i);
    return -1;
}

ItemP Engine::following() const {
    if (list_.empty()) return nullptr;
    const int i = index_of(cur_);
    int n = (i >= 0 ? i : cur_idx_) + 1;
    if (n >= int(list_.size())) { if (!repeat_) return nullptr; n = 0; }
    if (n < 0) n = 0;
    return list_[size_t(n)];
}

void Engine::play_locked(int i) {
    if (i < 0 || i >= int(list_.size())) return;
    const ItemP it = list_[size_t(i)];
    bury(dcur_);
    if (nxt_ == it && dnxt_) dcur_ = std::move(dnxt_);
    else bury(dnxt_);
    nxt_ = nullptr;
    cur_ = it; cur_idx_ = i; pos_ = 0;
    playing_ = true; ended_ = false;
    heard_ = cur_; heard_pos_ = 0; ++gen_;
    flush_ = true;
    notify();
}

// The current track is over: the next one starts on the very next sample (gapless).
bool Engine::advance() {
    const ItemP n = following();
    if (!n) return false;
    bury(dcur_);
    if (nxt_ == n && dnxt_) dcur_ = std::move(dnxt_);
    else bury(dnxt_);
    nxt_ = nullptr;
    cur_ = n; cur_idx_ = index_of(n); pos_ = 0;
    notify();
    return true;
}

size_t Engine::fill(float* out, size_t n, ItemP& item_end, uint64_t& pos_end, uint32_t& gen) {
    std::lock_guard<std::mutex> lk(mu_);
    size_t got = 0;
    for (int guard = 0; got < n && playing_ && cur_ && guard < 64; ++guard) {
        if (!dcur_) {
            if (cur_->error.empty()) dcur_ = make(cur_);
            if (!dcur_) { if (!advance()) { playing_ = false; ended_ = true; notify(); } continue; }
        }
        const uint64_t total = cur_->samples;
        uint64_t end = total;
        const bool done = dcur_->done();
        if (done) end = std::min(end, dcur_->ready());   // a damaged track ends where its samples end
        if (pos_ < end) {
            const uint64_t ready = std::min(dcur_->ready(), end);
            if (ready <= pos_) break;                     // still decoding
            const size_t k = size_t(std::min<uint64_t>(ready - pos_, n - got));
            const float* src = dcur_->pcm() + 2 * pos_;
            const float g = silent_ ? 0.0f : vol_ * vol_;
            for (size_t j = 0; j < 2 * k; ++j) out[2 * got + j] = src[j] * g;
            got += k; pos_ += k;
            continue;
        }
        if (!done && pos_ < total) break;
        if (!advance()) { playing_ = false; ended_ = true; notify(); break; }
    }
    // the next track is decoded as soon as the current one is finished (one LX decode at a time)
    const ItemP want = following();
    if (nxt_ != want) { bury(dnxt_); nxt_ = nullptr; }
    if (want && !nxt_ && dcur_ && dcur_->done() && want != cur_ && want->error.empty()) { nxt_ = want; dnxt_ = make(want); }
    item_end = cur_; pos_end = pos_; gen = gen_;
    return got;
}

void Engine::run() {
    WAVEFORMATEX wf{};
    wf.wFormatTag = WAVE_FORMAT_IEEE_FLOAT; wf.nChannels = 2; wf.nSamplesPerSec = 48000;
    wf.wBitsPerSample = 32; wf.nBlockAlign = 8; wf.nAvgBytesPerSec = 48000 * 8;
    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HWAVEOUT wo = nullptr;
    constexpr int NB = 6;
    constexpr size_t FR = 1024;   // 6 x 21 ms
    struct Buf { std::vector<float> s = std::vector<float>(FR * 2); WAVEHDR h{}; bool busy = false; ItemP item; uint64_t pos = 0; uint32_t gen = 0; };
    std::vector<Buf> bufs(NB);
    bool dev_paused = false;
    auto drop_all = [&] {
        waveOutReset(wo);
        for (auto& b : bufs) if (b.busy) { waveOutUnprepareHeader(wo, &b.h, sizeof(WAVEHDR)); b.busy = false; b.item.reset(); }
    };
    while (!quit_) {
        if (!wo) {
            if (waveOutOpen(&wo, WAVE_MAPPER, &wf, DWORD_PTR(ev), 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) {
                wo = nullptr;
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                continue;
            }
            dev_paused = false;
        }
        if (flush_.exchange(false)) {
            drop_all();
            if (dev_paused) { waveOutRestart(wo); dev_paused = false; }
        }
        bool want;
        { std::lock_guard<std::mutex> lk(mu_); want = playing_; }
        if (!want && !dev_paused) { waveOutPause(wo); dev_paused = true; }
        if (want && dev_paused) { waveOutRestart(wo); dev_paused = false; }
        for (auto& b : bufs) {
            if (b.busy && (b.h.dwFlags & WHDR_DONE)) {
                waveOutUnprepareHeader(wo, &b.h, sizeof(WAVEHDR));
                b.busy = false;
                std::lock_guard<std::mutex> lk(mu_);
                if (b.gen == gen_ && b.item) { heard_ = b.item; heard_pos_ = b.pos; }
                b.item.reset();
            }
        }
        if (want) {
            for (auto& b : bufs) {
                if (b.busy) continue;
                const size_t n = fill(b.s.data(), FR, b.item, b.pos, b.gen);
                if (!n) break;
                b.h = WAVEHDR{};
                b.h.lpData = reinterpret_cast<LPSTR>(b.s.data());
                b.h.dwBufferLength = DWORD(n * 8);
                waveOutPrepareHeader(wo, &b.h, sizeof(WAVEHDR));
                waveOutWrite(wo, &b.h, sizeof(WAVEHDR));
                b.busy = true;
            }
        }
        WaitForSingleObject(ev, 15);
    }
    if (wo) { drop_all(); waveOutClose(wo); }
    CloseHandle(ev);
}

uint64_t Engine::render(HANDLE out) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        vol_ = 1.0f;
        if (!cur_) play_locked(0);
    }
    std::vector<float> buf(4096 * 2);
    uint64_t total = 0;
    for (;;) {
        ItemP it; uint64_t p = 0; uint32_t g = 0;
        const size_t n = fill(buf.data(), 4096, it, p, g);
        if (n) {
            DWORD w = 0;
            if (!WriteFile(out, buf.data(), DWORD(n * 8), &w, nullptr)) break;
            total += n;
            continue;
        }
        { std::lock_guard<std::mutex> lk(mu_); if (!playing_) break; }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return total;
}

// ---------------------------------------------------------------- list and transport
std::vector<ItemP> Engine::items() const { std::lock_guard<std::mutex> lk(mu_); return list_; }

void Engine::replace(std::vector<ItemP> v, bool play_first) {
    std::lock_guard<std::mutex> lk(mu_);
    bury(dcur_); bury(dnxt_);
    list_ = std::move(v);
    cur_ = nullptr; nxt_ = nullptr; cur_idx_ = -1; pos_ = 0;
    playing_ = false; ended_ = false;
    heard_ = nullptr; heard_pos_ = 0; ++gen_;
    flush_ = true;
    if (play_first && !list_.empty()) play_locked(0);
    else notify();
}

void Engine::append(std::vector<ItemP> v) {
    std::lock_guard<std::mutex> lk(mu_);
    list_.insert(list_.end(), v.begin(), v.end());
    notify();
}

void Engine::remove(int i) {
    std::lock_guard<std::mutex> lk(mu_);
    if (i < 0 || i >= int(list_.size())) return;
    const int ci = index_of(cur_);
    list_.erase(list_.begin() + i);
    if (ci >= 0) cur_idx_ = i < ci ? ci - 1 : i == ci ? i - 1 : ci;
    notify();
}

void Engine::clear() { replace({}, false); }

void Engine::play(int i) { std::lock_guard<std::mutex> lk(mu_); play_locked(i); }

void Engine::toggle() {
    std::lock_guard<std::mutex> lk(mu_);
    if (!cur_ || ended_) { if (!list_.empty()) play_locked(cur_ && !ended_ ? index_of(cur_) : 0); return; }
    playing_ = !playing_;
    notify();
}

void Engine::next() {
    std::lock_guard<std::mutex> lk(mu_);
    if (!cur_) { play_locked(0); return; }
    const ItemP n = following();
    if (n) play_locked(index_of(n));
}

void Engine::prev() {
    std::lock_guard<std::mutex> lk(mu_);
    if (!cur_) { play_locked(0); return; }
    const uint64_t heard = heard_ == cur_ ? heard_pos_ : pos_;
    const int i = index_of(cur_);
    if (heard > uint64_t(cur_->rate) * 3 || i <= 0) {
        pos_ = 0; heard_ = cur_; heard_pos_ = 0; ++gen_; flush_ = true; ended_ = false; playing_ = true;
        notify();
        return;
    }
    play_locked(i - 1);
}

void Engine::seek(uint64_t sample) {
    std::lock_guard<std::mutex> lk(mu_);
    if (!cur_) return;
    if (ended_) { ended_ = false; }
    pos_ = std::min(sample, cur_->samples);
    heard_ = cur_; heard_pos_ = pos_; ++gen_;
    flush_ = true;
}

void Engine::set_volume(float v) { std::lock_guard<std::mutex> lk(mu_); vol_ = std::clamp(v, 0.0f, 1.0f); }
float Engine::volume() const { std::lock_guard<std::mutex> lk(mu_); return vol_; }
void Engine::set_repeat(bool r) { std::lock_guard<std::mutex> lk(mu_); repeat_ = r; }

Engine::Status Engine::status() const {
    std::lock_guard<std::mutex> lk(mu_);
    Status s;
    s.item = heard_ ? heard_ : cur_;
    s.pos = heard_ ? heard_pos_ : pos_;
    s.index = index_of(s.item);
    s.total = s.item ? s.item->samples : 0;
    s.pos = std::min(s.pos, s.total);
    s.playing = playing_;
    s.ended = ended_;
    s.repeat = repeat_;
    s.waiting = playing_ && dcur_ && !dcur_->done() && dcur_->ready() <= pos_;
    return s;
}

} // namespace vp
