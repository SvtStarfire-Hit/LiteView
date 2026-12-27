#pragma once
#include "common.h"

struct VideoFrame {
    int width = 0;
    int height = 0;
    double timestamp = 0.0;
    std::vector<uint8_t> bgra;  // 4 bytes per pixel, B,G,R,X
};

struct VideoState {
    bool started = false;
    bool ready = false;
    bool playing = false;
    bool ended = false;
    bool hasAudio = false;        // audio stream present and output device initialized
    bool hasAudioStream = false;  // file contains an audio track (may be muted if no device)
    bool loop = false;
    double duration = 0.0;
    double position = 0.0;
    int width = 0;
    int height = 0;
    std::wstring error;
};

// Plays a WebM or MP4 file via Media Foundation (whatever system decoders support)
// Source Reader and WASAPI. All decoding/audio runs on a worker thread; the UI
// polls GetState() and pops rendered frames from TryPopFrame().
class VideoPlayer {
public:
    explicit VideoPlayer(std::wstring path);
    ~VideoPlayer();
    VideoPlayer(const VideoPlayer&) = delete;
    VideoPlayer& operator=(const VideoPlayer&) = delete;

    void Start();
    void Stop();

    void Play();
    void Pause();
    void TogglePlay();
    void Seek(double seconds);
    void SetLoop(bool loop);

    bool GetState(VideoState& out) const;
    bool TryPopFrame(std::shared_ptr<const VideoFrame>& out);
    bool HasFrames() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
