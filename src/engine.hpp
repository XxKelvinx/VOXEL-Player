// Playback engine: the play list, one running LX decoder for the current track and one for the next, gapless
// output through waveOut (float32 stereo, 48 kHz).
#pragma once
#include "container/lx_track.hpp"

#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace vp {

using lxvoxel::container::Cover;
using lxvoxel::container::Decoder;
using lxvoxel::container::File;
using lxvoxel::container::Track;

struct Item {
    std::shared_ptr<const File> file;
    uint32_t track = 0;                 // index in file->tracks
    std::wstring path, title, artist, album, number;
    uint64_t samples = 0;
    uint32_t rate = 48000;
    std::wstring error;                 // set when the track cannot be decoded
    const Track& t() const { return file->tracks[track]; }
};
using ItemP = std::shared_ptr<Item>;

// One item per track of a .voxel file (container or the layout before v0.65).
std::vector<ItemP> load_items(const std::wstring& path, std::wstring& err);

std::wstring widen(const std::string& s);
std::string narrow(const std::wstring& s);

constexpr UINT WM_ENGINE = WM_APP + 1;   // posted when the track changes or the list ends

class Engine {
public:
    struct Status {
        ItemP item;                     // the track that is heard (or about to be)
        int index = -1;
        uint64_t pos = 0, total = 0;    // samples
        bool playing = false, waiting = false, ended = false, repeat = false;
    };
    ~Engine();
    void start(HWND notify);            // starts the audio thread
    void stop();

    std::vector<ItemP> items() const;
    void replace(std::vector<ItemP> v, bool play_first);
    void append(std::vector<ItemP> v);
    void remove(int i);
    void clear();
    void play(int i);
    void toggle();
    void next();
    void prev();
    void seek(uint64_t sample);
    void set_volume(float v);           // 0..1
    float volume() const;
    void set_repeat(bool r);
    void set_silent(bool s) { silent_ = s; }   // test aid: plays without sound
    Status status() const;

    // Test aid: plays the whole list without a sound card and writes the samples (float32 stereo). Returns frames.
    uint64_t render(HANDLE out);

private:
    std::unique_ptr<Decoder> make(const ItemP& it);
    int index_of(const ItemP& it) const;
    ItemP following() const;
    void play_locked(int i);
    bool advance();
    size_t fill(float* out, size_t n, ItemP& item_end, uint64_t& pos_end, uint32_t& gen);
    void run();
    void notify();

    mutable std::mutex mu_;
    std::vector<ItemP> list_;
    ItemP cur_;
    int cur_idx_ = -1;                  // position of cur_ (or where it was, if it was removed)
    std::unique_ptr<Decoder> dcur_;
    ItemP nxt_;
    std::unique_ptr<Decoder> dnxt_;
    uint64_t pos_ = 0;
    bool playing_ = false, ended_ = false, repeat_ = false;
    float vol_ = 0.8f;
    ItemP heard_;
    uint64_t heard_pos_ = 0;
    uint32_t gen_ = 0;                  // bumps on play/seek: older buffers no longer move the position
    std::atomic<bool> flush_{false}, quit_{false}, silent_{false};
    HWND hwnd_ = nullptr;
    std::thread th_;
};

} // namespace vp
