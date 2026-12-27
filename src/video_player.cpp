#include "video_player.h"

#include <stdexcept>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

#ifndef AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
#define AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM 0x80000000
#endif
#ifndef AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY
#define AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY 0x08000000
#endif

namespace {

void ThrowHr(const wchar_t* what, HRESULT hr) {
    throw std::runtime_error(WideToUtf8(std::wstring(what) + L"：" + HrText(hr)));
}

class AudioRenderer {
public:
    bool Init(const WAVEFORMATEX* format, std::wstring& error) {
        ComPtr<IMMDeviceEnumerator> enumerator;
        HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator));
        if (FAILED(hr)) { error = L"无法访问音频系统：" + HrText(hr); return false; }
        ComPtr<IMMDevice> device;
        hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
        if (FAILED(hr)) { error = L"没有可用的音频输出设备：" + HrText(hr); return false; }
        hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client_.GetAddressOf()));
        if (FAILED(hr)) { error = L"无法创建音频客户端：" + HrText(hr); return false; }

        blockAlign_ = format->nBlockAlign;
        const REFERENCE_TIME durations[] = {3000000, 1000000, 400000, 0};
        HRESULT initHr = E_FAIL;
        for (REFERENCE_TIME duration : durations) {
            initHr = client_->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                         AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                             AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                         duration, 0, format, nullptr);
            if (SUCCEEDED(initHr)) break;
        }
        if (FAILED(initHr)) {
            error = L"无法初始化音频输出：" + HrText(initHr);
            client_.Reset();
            return false;
        }
        hr = client_->GetBufferSize(&bufferFrames_);
        if (FAILED(hr)) { error = L"无法获取音频缓冲区大小：" + HrText(hr); return false; }
        hr = client_->GetService(IID_PPV_ARGS(&render_));
        if (FAILED(hr)) { error = L"无法获取音频渲染接口：" + HrText(hr); return false; }
        return true;
    }

    void Reset() {
        if (client_) {
            client_->Stop();
            client_->Reset();
        }
    }

    void Start() {
        if (client_) client_->Start();
    }

    void Stop() {
        if (client_) client_->Stop();
    }

    UINT32 FreeFrames() const {
        if (!client_) return 0;
        UINT32 padding = 0;
        if (FAILED(client_->GetCurrentPadding(&padding))) return 0;
        return bufferFrames_ > padding ? bufferFrames_ - padding : 0;
    }

    bool Write(const uint8_t* data, UINT32 frames) {
        if (!render_ || frames == 0) return true;
        BYTE* dst = nullptr;
        HRESULT hr = render_->GetBuffer(frames, &dst);
        if (FAILED(hr)) return false;
        memcpy(dst, data, static_cast<size_t>(frames) * blockAlign_);
        hr = render_->ReleaseBuffer(frames, 0);
        return SUCCEEDED(hr);
    }

    UINT32 BlockAlign() const { return blockAlign_; }
    bool Ready() const { return client_ != nullptr; }

private:
    ComPtr<IAudioClient> client_;
    ComPtr<IAudioRenderClient> render_;
    UINT32 bufferFrames_ = 0;
    UINT32 blockAlign_ = 0;
};

enum class ReadResult { Frame, Eof, Skipped };

}  // namespace

struct VideoPlayer::Impl {
    std::wstring path;
    std::thread worker;
    bool workerStarted = false;

    mutable std::mutex mutex;
    std::condition_variable cv;
    bool stop = false;
    bool wantPaused = false;
    std::optional<double> seekRequest;
    bool loop = false;
    VideoState state;

    mutable std::mutex frameMutex;
    std::deque<std::shared_ptr<const VideoFrame>> frames;
    static constexpr size_t kMaxQueuedFrames = 3;

    // ---------- helper methods (UI thread) ----------
    void PushFrame(std::shared_ptr<VideoFrame> frame) {
        std::lock_guard<std::mutex> lock(frameMutex);
        if (frames.size() >= kMaxQueuedFrames) frames.pop_front();
        frames.push_back(std::move(frame));
    }

    bool TryPopFrame(std::shared_ptr<const VideoFrame>& out) {
        std::lock_guard<std::mutex> lock(frameMutex);
        if (frames.empty()) return false;
        out = frames.front();
        frames.pop_front();
        return true;
    }

    bool HasFrames() const {
        std::lock_guard<std::mutex> lock(frameMutex);
        return !frames.empty();
    }

    void ClearFrames() {
        std::lock_guard<std::mutex> lock(frameMutex);
        frames.clear();
    }

    // ---------- worker state ----------
    struct WorkerState {
        ComPtr<IMFSourceReader> videoReader;
        ComPtr<IMFSourceReader> audioReader;
        int width = 0;
        int height = 0;
        double duration = 0.0;
        LONG videoDefaultStride = 0;
        bool hasAudioStream = false;
        bool audioDevice = false;
        AudioRenderer audio;
        UINT32 audioSampleRate = 0;
        UINT32 audioBlockAlign = 0;

        std::vector<uint8_t> audioQueued;
        bool audioEof = false;
        double audioFloor = 0.0;

        bool videoEof = false;
        std::shared_ptr<VideoFrame> pending;

        bool paused = false;
        bool ended = false;
        double baseMedia = 0.0;
        double clockStart = 0.0;
    };

    void PublishStarting() {
        std::lock_guard<std::mutex> lock(mutex);
        state.started = true;
        state.ready = false;
        state.playing = false;
        state.ended = false;
        state.error.clear();
    }

    void PublishError(const std::wstring& error) {
        std::lock_guard<std::mutex> lock(mutex);
        state.error = error;
        state.ready = false;
        state.playing = false;
        state.ended = false;
    }

    void PublishOpened(const WorkerState& ws) {
        std::lock_guard<std::mutex> lock(mutex);
        state.ready = true;
        state.width = ws.width;
        state.height = ws.height;
        state.duration = ws.duration;
        state.hasAudio = ws.audioDevice;
        state.hasAudioStream = ws.hasAudioStream;
        state.loop = loop;
        state.position = 0.0;
        state.error.clear();
    }

    void PublishPosition(double position) {
        std::lock_guard<std::mutex> lock(mutex);
        state.position = position;
    }

    // ---------- open ----------
    static void OpenReader(const std::wstring& path, IMFAttributes* attributes, ComPtr<IMFSourceReader>& out) {
        ComPtr<IMFByteStream> stream;
        HRESULT hr = MFCreateFile(MF_ACCESSMODE_READ, MF_OPENMODE_FAIL_IF_NOT_EXIST, MF_FILEFLAGS_NONE,
                                  path.c_str(), &stream);
        if (FAILED(hr)) ThrowHr(L"无法打开媒体文件", hr);
        hr = MFCreateSourceReaderFromByteStream(stream.Get(), attributes, &out);
        if (FAILED(hr)) ThrowHr(L"无法创建视频读取器", hr);
    }

    void Open(WorkerState& ws) {
        HRESULT hr = S_OK;

        // Video source reader: first video stream -> RGB32.
        {
            ComPtr<IMFAttributes> attrs;
            hr = MFCreateAttributes(&attrs, 1);
            if (FAILED(hr)) ThrowHr(L"无法创建媒体属性", hr);
            hr = attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
            if (FAILED(hr)) ThrowHr(L"无法启用视频处理", hr);
            OpenReader(path, attrs.Get(), ws.videoReader);
            hr = ws.videoReader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
            if (FAILED(hr)) ThrowHr(L"无法选择视频流", hr);
            hr = ws.videoReader->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
            if (FAILED(hr)) ThrowHr(L"文件中没有可播放的视频流", hr);

            ComPtr<IMFMediaType> outputType;
            hr = MFCreateMediaType(&outputType);
            if (FAILED(hr)) ThrowHr(L"无法创建视频输出格式", hr);
            hr = outputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            if (FAILED(hr)) ThrowHr(L"无法设置视频格式", hr);
            hr = outputType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
            if (FAILED(hr)) ThrowHr(L"无法设置视频格式", hr);
            hr = ws.videoReader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, outputType.Get());
            if (FAILED(hr)) ThrowHr(L"无法设置视频输出格式（系统可能缺少对应的视频解码器）", hr);

            ComPtr<IMFMediaType> current;
            hr = ws.videoReader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &current);
            if (FAILED(hr)) ThrowHr(L"无法读取视频输出格式", hr);
            UINT64 frameSize = 0;
            hr = current->GetUINT64(MF_MT_FRAME_SIZE, &frameSize);
            if (FAILED(hr)) ThrowHr(L"无法读取视频尺寸", hr);
            ws.width = static_cast<int>(frameSize >> 32);
            ws.height = static_cast<int>(frameSize & 0xFFFFFFFFull);
            if (ws.width <= 0 || ws.height <= 0) throw std::runtime_error(WideToUtf8(L"视频尺寸无效"));
            UINT32 stride = 0;
            if (SUCCEEDED(current->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride))) {
                ws.videoDefaultStride = static_cast<LONG>(static_cast<INT32>(stride));
            }

            PROPVARIANT durationVar;
            PropVariantInit(&durationVar);
            if (SUCCEEDED(ws.videoReader->GetPresentationAttribute(MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION,
                                                                   &durationVar))) {
                if (durationVar.vt == VT_UI8) {
                    ws.duration = static_cast<double>(durationVar.uhVal.QuadPart) / 10000000.0;
                } else if (durationVar.vt == VT_I8) {
                    ws.duration = static_cast<double>(durationVar.hVal.QuadPart) / 10000000.0;
                }
            }
            PropVariantClear(&durationVar);
            if (!(ws.duration > 0.0)) ws.duration = 0.0;
        }

        // Audio source reader: first audio stream -> PCM.
        try {
            ComPtr<IMFSourceReader> audioReader;
            OpenReader(path, nullptr, audioReader);
            hr = audioReader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
            if (FAILED(hr)) throw std::runtime_error("no audio");
            hr = audioReader->SetStreamSelection(MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE);
            if (FAILED(hr)) throw std::runtime_error("no audio");
            ComPtr<IMFMediaType> wantPcm;
            hr = MFCreateMediaType(&wantPcm);
            if (FAILED(hr)) throw std::runtime_error("no audio");
            wantPcm->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            wantPcm->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
            hr = audioReader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, wantPcm.Get());
            if (FAILED(hr)) throw std::runtime_error("no audio");

            ComPtr<IMFMediaType> actual;
            hr = audioReader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, &actual);
            if (FAILED(hr)) throw std::runtime_error("no audio");
            WAVEFORMATEX* wfx = nullptr;
            hr = MFCreateWaveFormatExFromMFMediaType(actual.Get(), &wfx, nullptr);
            if (FAILED(hr) || !wfx) throw std::runtime_error("no audio");

            ws.audioSampleRate = wfx->nSamplesPerSec;
            ws.audioBlockAlign = wfx->nBlockAlign;
            std::wstring audioError;
            if (ws.audioBlockAlign > 0 && ws.audio.Init(wfx, audioError)) {
                ws.audioDevice = true;
                ws.hasAudioStream = true;
                ws.audioReader = audioReader;
            } else {
                LogLine(L"audio disabled: %s", audioError.c_str());
                ws.audioDevice = false;
            }
            CoTaskMemFree(wfx);
        } catch (const std::exception&) {
            ws.hasAudioStream = false;
            ws.audioDevice = false;
        }
    }

    static void SetReaderPosition(IMFSourceReader* reader, double seconds) {
        if (!reader) return;
        if (seconds < 0) seconds = 0;
        PROPVARIANT var;
        PropVariantInit(&var);
        var.vt = VT_I8;
        var.hVal.QuadPart = static_cast<LONGLONG>(std::llround(seconds * 10000000.0));
        HRESULT hr = reader->SetCurrentPosition(GUID_NULL, var);
        PropVariantClear(&var);
        if (FAILED(hr)) ThrowHr(L"跳转播放位置失败", hr);
    }

    static bool ReadVideoSample(WorkerState& ws, std::shared_ptr<VideoFrame>& out) {
        out.reset();
        for (;;) {
            DWORD flags = 0;
            DWORD actualStream = 0;
            LONGLONG timestamp = 0;
            ComPtr<IMFSample> sample;
            HRESULT hr = ws.videoReader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &actualStream, &flags,
                                                    &timestamp, &sample);
            if (FAILED(hr)) ThrowHr(L"读取视频帧失败", hr);
            if (sample) {
                auto frame = std::make_shared<VideoFrame>();
                frame->width = ws.width;
                frame->height = ws.height;
                LONGLONG sampleTime = timestamp;
                if (SUCCEEDED(sample->GetSampleTime(&sampleTime))) timestamp = sampleTime;
                frame->timestamp = static_cast<double>(timestamp) / 10000000.0;
                const size_t rowBytes = static_cast<size_t>(ws.width) * 4;
                const size_t totalBytes = rowBytes * static_cast<size_t>(ws.height);
                frame->bgra.resize(totalBytes);

                ComPtr<IMFMediaBuffer> buffer;
                hr = sample->ConvertToContiguousBuffer(&buffer);
                if (FAILED(hr)) ThrowHr(L"无法访问视频帧数据", hr);

                ComPtr<IMF2DBuffer> buffer2d;
                bool copied = false;
                if (SUCCEEDED(buffer.As(&buffer2d))) {
                    BYTE* scan0 = nullptr;
                    LONG pitch = 0;
                    if (SUCCEEDED(buffer2d->Lock2D(&scan0, &pitch))) {
                        const LONG rowStride = std::abs(pitch);
                        if (rowStride >= static_cast<LONG>(rowBytes)) {
                            if (pitch >= 0) {
                                for (int y = 0; y < ws.height; ++y) {
                                    memcpy(frame->bgra.data() + static_cast<size_t>(y) * rowBytes,
                                           scan0 + static_cast<size_t>(y) * rowStride, rowBytes);
                                }
                            } else {
                                for (int y = 0; y < ws.height; ++y) {
                                    memcpy(frame->bgra.data() + static_cast<size_t>(y) * rowBytes,
                                           scan0 + static_cast<size_t>(ws.height - 1 - y) * rowStride, rowBytes);
                                }
                            }
                            copied = true;
                        }
                        buffer2d->Unlock2D();
                    }
                }
                if (!copied) {
                    BYTE* raw = nullptr;
                    DWORD maxLen = 0, curLen = 0;
                    hr = buffer->Lock(&raw, &maxLen, &curLen);
                    if (FAILED(hr)) ThrowHr(L"无法访问视频帧数据", hr);
                    LONG stride = ws.videoDefaultStride != 0 ? ws.videoDefaultStride
                                                            : static_cast<LONG>(rowBytes);
                    const LONG rowStride = std::abs(stride);
                    if (static_cast<size_t>(rowStride) * ws.height > curLen) {
                        buffer->Unlock();
                        ThrowHr(L"视频帧缓冲区大小异常", E_FAIL);
                    }
                    for (int y = 0; y < ws.height; ++y) {
                        const int srcRow = stride >= 0 ? y : (ws.height - 1 - y);
                        memcpy(frame->bgra.data() + static_cast<size_t>(y) * rowBytes,
                               raw + static_cast<size_t>(srcRow) * rowStride, rowBytes);
                    }
                    buffer->Unlock();
                }
                out = std::move(frame);
                if (flags & MF_SOURCE_READERF_ENDOFSTREAM) ws.videoEof = true;
                return true;
            }
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
                ws.videoEof = true;
                return false;
            }
            // STREAMTICK / mediainfo only: keep reading.
        }
    }

    static bool AppendNextAudioSample(WorkerState& ws) {
        for (;;) {
            DWORD flags = 0;
            DWORD actualStream = 0;
            LONGLONG timestamp = 0;
            ComPtr<IMFSample> sample;
            HRESULT hr = ws.audioReader->ReadSample(MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, &actualStream, &flags,
                                                    &timestamp, &sample);
            if (FAILED(hr)) ThrowHr(L"读取音频数据失败", hr);
            if (!sample) {
                if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
                    ws.audioEof = true;
                    return false;
                }
                continue;
            }
            LONGLONG sampleTime = timestamp;
            if (SUCCEEDED(sample->GetSampleTime(&sampleTime))) timestamp = sampleTime;
            LONGLONG sampleDuration = 0;
            sample->GetSampleDuration(&sampleDuration);
            const double start = static_cast<double>(timestamp) / 10000000.0;
            const double duration = static_cast<double>(sampleDuration) / 10000000.0;
            double end = start + duration;
            if (sampleDuration <= 0) end = start + 1e9;  // unknown duration; do not skip

            if (ws.audioFloor > 0.0 && end <= ws.audioFloor) {
                if (flags & MF_SOURCE_READERF_ENDOFSTREAM) ws.audioEof = true;
                if (ws.audioEof) return false;
                continue;
            }

            size_t skipBytes = 0;
            if (ws.audioFloor > 0.0 && start < ws.audioFloor) {
                const double skipSeconds = ws.audioFloor - start;
                const UINT64 skipFrames = static_cast<UINT64>(
                    std::llround(skipSeconds * static_cast<double>(ws.audioSampleRate)));
                skipBytes = static_cast<size_t>(skipFrames) * ws.audioBlockAlign;
            }

            ComPtr<IMFMediaBuffer> buffer;
            hr = sample->ConvertToContiguousBuffer(&buffer);
            if (FAILED(hr)) ThrowHr(L"无法访问音频数据", hr);
            BYTE* raw = nullptr;
            DWORD maxLen = 0, curLen = 0;
            hr = buffer->Lock(&raw, &maxLen, &curLen);
            if (FAILED(hr)) ThrowHr(L"无法访问音频数据", hr);
            const size_t usableLen = static_cast<size_t>(curLen) - std::min(skipBytes, static_cast<size_t>(curLen));
            const size_t frameBytes = ws.audioBlockAlign;
            size_t appendLen = frameBytes > 1 ? usableLen - (usableLen % frameBytes) : usableLen;
            if (appendLen > 0) {
                const size_t oldSize = ws.audioQueued.size();
                ws.audioQueued.resize(oldSize + appendLen);
                memcpy(ws.audioQueued.data() + oldSize, raw + std::min(skipBytes, static_cast<size_t>(curLen)),
                       appendLen);
            }
            buffer->Unlock();
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) ws.audioEof = true;
            if (!ws.audioQueued.empty()) return true;
            if (ws.audioEof) return false;
        }
    }

    static void FillAudio(WorkerState& ws) {
        if (!ws.audioDevice) return;
        const UINT32 blockAlign = ws.audioBlockAlign;
        if (blockAlign == 0) return;
        for (;;) {
            UINT32 freeFrames = ws.audio.FreeFrames();
            if (freeFrames == 0) return;
            if (ws.audioQueued.size() < blockAlign) {
                if (ws.audioEof) return;
                if (!AppendNextAudioSample(ws)) {
                    if (ws.audioQueued.size() < blockAlign) return;
                }
            }
            const UINT32 queuedFrames = static_cast<UINT32>(ws.audioQueued.size() / blockAlign);
            const UINT32 frames = std::min(freeFrames, queuedFrames);
            if (frames == 0) return;
            if (!ws.audio.Write(ws.audioQueued.data(), frames)) return;
            ws.audioQueued.erase(ws.audioQueued.begin(),
                                 ws.audioQueued.begin() + static_cast<ptrdiff_t>(frames) * blockAlign);
        }
    }

    static double CurrentMediaTime(const WorkerState& ws) {
        if (ws.paused) return ws.baseMedia;
        return ws.baseMedia + (NowSeconds() - ws.clockStart);
    }

    void PublishStatePlaying(bool playing, double position) {
        std::lock_guard<std::mutex> lock(mutex);
        state.playing = playing;
        state.ended = false;
        state.position = position;
    }

    void SeekInternal(WorkerState& ws, double target, bool pause) {
        if (target < 0) target = 0;
        if (ws.duration > 0 && target > ws.duration) target = ws.duration;

        if (ws.audioDevice) ws.audio.Reset();  // Stop + Reset flushes the buffer
        ws.audioQueued.clear();
        ws.audioEof = false;
        ws.audioFloor = target;
        ws.videoEof = false;
        ws.pending.reset();
        ws.ended = false;

        SetReaderPosition(ws.videoReader.Get(), target);
        if (ws.audioReader) SetReaderPosition(ws.audioReader.Get(), target);
        ClearFrames();

        // Decode forward to the first frame at/after target, keeping a fallback for
        // seeks beyond the last frame.
        std::shared_ptr<VideoFrame> chosen;
        std::shared_ptr<VideoFrame> last;
        while (!ws.videoEof) {
            std::shared_ptr<VideoFrame> frame;
            if (!ReadVideoSample(ws, frame)) break;
            if (!frame) continue;
            if (frame->timestamp + 0.0005 >= target) {
                chosen = std::move(frame);
                break;
            }
            last = std::move(frame);
        }
        if (!chosen && last) chosen = std::move(last);
        ws.pending = std::move(chosen);

        if (ws.audioDevice) {
            FillAudio(ws);
            if (!pause) ws.audio.Start();
        }
        ws.baseMedia = target;
        ws.clockStart = NowSeconds();
        ws.paused = pause;
        if (pause) {
            if (ws.pending) {
                PushFrame(ws.pending);
                ws.pending.reset();
            }
            PublishStatePlaying(false, target);
        } else {
            PublishStatePlaying(true, target);
        }
    }

    void Run() {
        try {
            ComInit com(COINIT_MULTITHREADED);
            WorkerState ws;
            Open(ws);
            PublishOpened(ws);

            bool initialPaused;
            {
                std::lock_guard<std::mutex> lock(mutex);
                initialPaused = wantPaused;
            }
            SeekInternal(ws, 0.0, initialPaused);

            while (true) {
                bool stopNow = false;
                bool wantPausedNow = false;
                bool loopNow = false;
                std::optional<double> seek;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    stopNow = stop;
                    wantPausedNow = wantPaused;
                    loopNow = loop;
                    if (seekRequest.has_value()) {
                        seek = seekRequest;
                        seekRequest.reset();
                    }
                }
                if (stopNow) break;

                if (seek.has_value()) {
                    double target = *seek;
                    bool pauseForSeek = wantPausedNow;
                    SeekInternal(ws, target, pauseForSeek);
                    continue;
                }

                if (wantPausedNow && !ws.paused) {
                    const double now = CurrentMediaTime(ws);
                    ws.baseMedia = now;
                    ws.clockStart = NowSeconds();
                    ws.paused = true;
                    if (ws.audioDevice) ws.audio.Stop();
                    PublishStatePlaying(false, now);
                    continue;
                }
                if (!wantPausedNow && ws.paused) {
                    if (ws.ended) {
                        SeekInternal(ws, 0.0, false);
                        continue;
                    }
                    if (ws.videoEof && !loopNow) {
                        // Restart from the beginning if the file had ended.
                        SeekInternal(ws, 0.0, false);
                        continue;
                    }
                    if (ws.audioDevice) ws.audio.Start();
                    ws.clockStart = NowSeconds();
                    ws.paused = false;
                    PublishStatePlaying(true, ws.baseMedia);
                    continue;
                }

                if (ws.paused) {
                    std::unique_lock<std::mutex> lock(mutex);
                    cv.wait(lock, [&] {
                        return stop || seekRequest.has_value() || wantPaused != ws.paused;
                    });
                    continue;
                }

                // Playing.
                if (ws.audioDevice) FillAudio(ws);

                double now = CurrentMediaTime(ws);
                if (!ws.videoEof) {
                    if (!ws.pending) {
                        std::shared_ptr<VideoFrame> frame;
                        ReadVideoSample(ws, frame);
                        ws.pending = std::move(frame);
                        now = CurrentMediaTime(ws);
                    }
                    if (ws.pending) {
                        const double ts = ws.pending->timestamp;
                        if (ts + 0.10 < now) {
                            // Too late to display; drop and decode the next frame.
                            ws.pending.reset();
                        } else if (ts <= now + 0.002) {
                            PushFrame(ws.pending);
                            ws.pending.reset();
                            now = CurrentMediaTime(ws);
                        }
                    }
                }

                bool endNow = false;
                if (ws.videoEof && !ws.pending) {
                    if (ws.duration <= 0.0) {
                        endNow = true;
                    } else if (CurrentMediaTime(ws) >= ws.duration - 0.02) {
                        endNow = true;
                    }
                }
                if (endNow) {
                    if (loopNow) {
                        SeekInternal(ws, 0.0, false);
                        continue;
                    }
                    ws.ended = true;
                    ws.paused = true;
                    double endPos = ws.duration > 0 ? ws.duration : CurrentMediaTime(ws);
                    ws.baseMedia = endPos;
                    if (ws.audioDevice) ws.audio.Stop();
                    {
                        std::lock_guard<std::mutex> lock(mutex);
                        wantPaused = true;
                        state.ended = true;
                        state.playing = false;
                        state.position = endPos;
                    }
                    continue;
                }

                PublishPosition(CurrentMediaTime(ws));

                std::unique_lock<std::mutex> lock(mutex);
                cv.wait_for(lock, std::chrono::milliseconds(2), [&] {
                    return stop || seekRequest.has_value() || wantPaused != ws.paused;
                });
            }

            if (ws.audioDevice) ws.audio.Stop();
            {
                std::lock_guard<std::mutex> lock(mutex);
                state.playing = false;
            }
        } catch (const std::exception& e) {
            std::wstring msg = Utf8ToWide(e.what());
            const std::wstring ext = ExtensionOf(path);
            if (ext == L".webm") {
                msg += L"\nWebM 播放依赖 Windows 的 Media Foundation WebM 组件（VP8/VP9）。";
            } else if (ext == L".mp4") {
                msg += L"\nMP4 播放依赖 Windows 的 Media Foundation 解码组件（常见 H.264/AAC）；HEVC、AV1 等编码可能需要额外安装解码器。";
            }
            PublishError(msg);
            LogLine(L"video error: %s", msg.c_str());
        } catch (...) {
            PublishError(L"视频播放发生未知错误");
        }
    }
};

VideoPlayer::VideoPlayer(std::wstring path) : impl_(std::make_unique<Impl>()) {
    impl_->path = std::move(path);
}

VideoPlayer::~VideoPlayer() {
    Stop();
}

void VideoPlayer::Start() {
    Impl* impl = impl_.get();
    if (impl->workerStarted) return;
    impl->workerStarted = true;
    impl->PublishStarting();
    impl->worker = std::thread([impl] { impl->Run(); });
}

void VideoPlayer::Stop() {
    Impl* impl = impl_.get();
    if (!impl) return;
    bool shouldJoin = false;
    {
        std::lock_guard<std::mutex> lock(impl->mutex);
        impl->stop = true;
        impl->cv.notify_all();
        shouldJoin = impl->worker.joinable();
    }
    if (shouldJoin) impl->worker.join();
}

void VideoPlayer::Play() {
    Impl* impl = impl_.get();
    std::lock_guard<std::mutex> lock(impl->mutex);
    if (impl->state.ended) {
        impl->state.ended = false;
        impl->seekRequest = 0.0;
    }
    impl->wantPaused = false;
    impl->cv.notify_all();
}

void VideoPlayer::Pause() {
    Impl* impl = impl_.get();
    std::lock_guard<std::mutex> lock(impl->mutex);
    impl->wantPaused = true;
    impl->cv.notify_all();
}

void VideoPlayer::TogglePlay() {
    Impl* impl = impl_.get();
    std::lock_guard<std::mutex> lock(impl->mutex);
    if (impl->state.ended) {
        impl->state.ended = false;
        impl->seekRequest = 0.0;
        impl->wantPaused = false;
    } else {
        impl->wantPaused = !impl->wantPaused;
    }
    impl->cv.notify_all();
}

void VideoPlayer::Seek(double seconds) {
    Impl* impl = impl_.get();
    std::lock_guard<std::mutex> lock(impl->mutex);
    double duration = impl->state.duration;
    if (!(seconds >= 0)) seconds = 0;
    if (duration > 0 && seconds > duration) seconds = duration;
    impl->seekRequest = seconds;
    if (impl->state.ended) {
        impl->state.ended = false;
        impl->wantPaused = true;
    }
    impl->state.position = seconds;
    impl->cv.notify_all();
}

void VideoPlayer::SetLoop(bool loop) {
    Impl* impl = impl_.get();
    std::lock_guard<std::mutex> lock(impl->mutex);
    impl->loop = loop;
    impl->state.loop = loop;
    impl->cv.notify_all();
}

bool VideoPlayer::GetState(VideoState& out) const {
    const Impl* impl = impl_.get();
    std::lock_guard<std::mutex> lock(impl->mutex);
    out = impl->state;
    return true;
}

bool VideoPlayer::TryPopFrame(std::shared_ptr<const VideoFrame>& out) {
    return impl_->TryPopFrame(out);
}

bool VideoPlayer::HasFrames() const {
    return impl_->HasFrames();
}
