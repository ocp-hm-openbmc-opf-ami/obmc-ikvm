#pragma once

#include "ami/include/ikvm_utils.hpp"
#include "ikvm_input.hpp"

#include <linux/videodev2.h>

#include <chrono>
#include <deque>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

namespace ikvm
{
/*
 * @class Video
 * @brief Sets up the V4L2 video device and performs read operations
 */
class Video
{
  public:
    bool isNewClient;
    /*
     * @brief Constructs Video object
     *
     * @param[in] p     - Path to the V4L2 video device
     * @param[in] input - Reference to the Input object
     * @param[in] fr    - desired frame rate of the video
     */
#ifdef NUVOTON_ENABLED
    Video(const std::string& p, Input& input, int fr = 30, int sub = 0);
#else
    Video(const std::string& p, Input& input, int fr = 30, int sub = 0,
          int fmt = 0);
#endif
    ~Video();
    Video(const Video&) = default;
    Video& operator=(const Video&) = default;
    Video(Video&&) = default;
    Video& operator=(Video&&) = default;

#ifdef TEST
    Video(Input& inputRef, int testWidth, int testHeight, int fr = 30) :
        isNewClient(false), resizeAfterOpen(false), timingsError(false), fd(-1),
        frameRate(fr), lastFrameIndex(-1), height(testHeight), width(testWidth),
        subSampling(0), quality(4), input(inputRef), format(0),
        originalFormat(0), path(""), pixelformat(V4L2_PIX_FMT_JPEG)
    {}
#endif

    /*
     * @brief Gets the video frame data
     *
     * @return Pointer to the video frame data
     */
    char* getData();
    char* getData(unsigned int i);

    /* @brief Writes the given image to the buffer*/
    void setFrame(const char*);
    /* @brief Performs read to grab latest video frame */
    void getFrame();
    /* @brief Performs return done video frames back to driver */
    void releaseFrames();
    /*
     * @brief Gets whether or not the video frame needs to be resized
     *
     * @return Boolean indicating if the frame needs to be resized
     */
    bool needsResize();
    /* @brief Performs the resize and re-allocates framebuffer */
    void resize();
    /* @brief Starts streaming from the video device */
    void start();
    /* @brief Stops streaming from the video device */
    void stop();
    /* @brief Restarts streaming from the video device */
    void restart()
    {
        stop();
        start();
    }

    /*
     * @brief Gets the desired video frame rate in frames per second
     *
     * @return Value of the desired frame rate
     */
    inline int getFrameRate() const
    {
        return frameRate;
    }
    /*
     * @brief Gets the size of the video frame data
     *
     * @return Value of the size of the video frame data in bytes
     */
    inline size_t getFrameSize() const
    {
#ifdef NUVOTON_ENABLED
        if (lastFrameIndex < 0)
            return 0;
        return buffers[lastFrameIndex].payload;
#else
        if (buffersDone.empty())
            return 0;
        return buffers[buffersDone.front()].payload;
#endif
    }
    inline size_t getFrameSize(unsigned int i) const
    {
        return buffers[i].payload;
    }
#ifdef NUVOTON_ENABLED
    /*
     * @brief Gets the driver sequence number of the current frame
     *
     * @return Sequence of buffers[lastFrameIndex], UINT32_MAX if none
     */
    inline uint32_t getLastFrameSequence() const
    {
        if (lastFrameIndex < 0)
            return UINT32_MAX;
        return buffers[lastFrameIndex].sequence;
    }
    /*
     * @brief Re-queries DV timings so the driver re-programs the capture
     *        window delay, then drops the current and next few frames.
     */
    void refreshTimings(bool dropFrames = true);
    /*
     * @brief Milliseconds since streaming was last started, 0 if closed
     */
    long long streamAgeMs() const;
    /*
     * @brief True while the last timings query failed (no video signal)
     */
    inline bool hasTimingsError() const
    {
        return timingsError;
    }
#endif
    /*
     * @brief Gets the video frame count in sequence
     *
     * @return Value of video frame count in sequence
     */

#ifndef NUVOTON_ENABLED
    inline size_t getFrameCount() const
    {
        if (buffersDone.empty())
            return 0;
        return buffers[buffersDone.front()].sequence;
    }
    inline size_t getFrameCount(unsigned int i) const
    {
        return buffers[i].sequence;
    }
#endif
    /*
     * @brief Gets the height of the video frame
     *
     * @return Value of the height of video frame in pixels
     */
    inline size_t getHeight() const
    {
        return height;
    }
    /*
     * @brief Gets the pixel format  of the video frame
     *
     * @return Value of the pixel format of video frame */
    inline uint32_t getPixelformat() const
    {
        return pixelformat;
    }
    /*
     * @brief Gets the actual pixel format of the video frame - nuvoton
     *
     * @return Value of the actual pixel format of video frame - nuvoton
     */
    inline uint32_t getPixelFormat() const
    {
        return pixelFormat;
    }
    /*
     * @brief Gets the pixel format that we want to use - nuvoton
     *
     * @return Value of the pixel format that we want to use - nuvoton
     */
    inline uint32_t getWantedPixelFormat() const
    {
        return wantedPixelFormat;
    }
    /*
     * @brief Gets the width of the video frame
     *
     * @return Value of the width of video frame in pixels
     */
    inline size_t getWidth() const
    {
        return width;
    }
    /*
     * @brief Gets the subsampling of the video frame
     *
     * @return Value of the subsampling of video frame, 1:420/0:444
     */
    inline int getSubsampling() const
    {
        return subSampling;
    }
    /*
     * @brief Sets the subsampling of the video frame
     *
     * @return Value of the subsampling of video frame, 1:420/0:444
     */
    inline void setSubsampling(int _sub)
    {
        subSampling = _sub;
    }
    /*
     * @brief Gets the quality of the jpeg compression result
     *
     * @return Value of the jpeg quality
     */
    inline int getQuality() const
    {
        return quality;
    }
    /*
     * @brief Gets the jpeg format of the video frame
     *
     * @return Value of the jpeg format of video frame
     *         0:standard jpeg, 1:reserved, 2:partial jpeg
     */
    inline int getFormat() const
    {
        return format;
    }
    /*
     * @brief Sets the jpeg format of the video frame
     *
     * @return Value of the jpeg format of video frame
     *         0:standard jpeg, 1:reserved, 2:partial jpeg
     */
    inline void setFormat(int _fmt)
    {
        format = _fmt;
    }
    /*
     * @brief gets the jpeg format of the video frame
     * set by OpenBMC ipKVM daemon.
     *
     * @return Value of the jpeg format of video frame
     *         0:standard jpeg, 1:reserved, 2:Partial jpeg
     */
    inline int getOriginalFormat() const
    {
        return originalFormat;
    }
    /*
     * @brief Gets the bounding-box of the partial-jpeg
     *
     * @return Bounding-box of the video frame
     */
#ifndef NUVOTON_ENABLED
    inline v4l2_rect getBoundingBox(unsigned int i) const
    {
        return buffers[i].box;
    }
#endif

    unsigned int getRectCount();

    void setCaptureMode(bool completeFrame);

    inline void setWantedPixelFormat(uint32_t format)
    {
        wantedPixelFormat = format;
    }
    /* @brief Number of bits per component of a pixel */
    static const int bitsPerSample;
    /* @brief Number of bytes of storage for a pixel */
    static const int bytesPerPixel;
    /* @brief Number of components in a pixel (i.e. 3 for RGB pixel) */
    static const int samplesPerPixel;
    /* @brief done buffer storage */
    std::deque<int> buffersDone;

#ifdef TEST
    void setTestFd(int f)
    {
        fd = f;
    }
    void resizeTestBuffers(size_t n)
    {
        buffers.resize(n);
    }
    void setResizeAfterOpen(bool val)
    {
        resizeAfterOpen = val;
    }
    void setTestBufferData(unsigned int i, void* data, size_t size,
                           uint32_t sequence)
    {
        buffers[i].data = data;
        buffers[i].size = size;
        buffers[i].sequence = sequence;
    }
#endif
    /*
     * =============================================
     * <<<<<<<<<<<<< AMI Extensions >>>>>>>>>>>>>>>>
     * =============================================
     */
    /*
     * @brief Gets the video Input Signal information
     *
     * @return Host video Signal status
     */
    uint32_t getSignalStatus();
#ifdef NUVOTON_ENABLED
    /*
     * @brief Builds a solid-color RGB565 placeholder frame, sized to the
     * current width/height, shown when there is no video signal.
     */
    void getPlaceholderFrame(std::vector<char>& buf);
#endif
    /* @brief Performs the video frame jpeg-capture format change operation*/
    void formatChange(int newformat);
    /*
     * @brief captures video frame and
     * stores as an image(.jpeg) in BMC local memory(screenShotPath).
     * @param[in] screenShotPath : path to store Image
     */
    void screenShot(const std::string& screenShotPath);
    /*
     * @brief captures video frame and
     * stores as an raw file(.dat) in memory
     * @param[in] video Video object
     */
    static void videoRecord(Video* video);
    void pushRecFrame();
    void clearRecQueue();
#ifdef NUVOTON_ENABLED
    /*
     * @brief Takes the newest queued raw RGB565 record frame and encodes it
     * to JPEG. Called from the record thread, off the capture path.
     *
     * @param[out] out - encoded JPEG bytes
     * @return true if a frame was taken and encoded
     */
    bool takeRecJpeg(std::vector<char>& out);
#endif
    /*
     * @brief dbus call to update video record status
     *
     * @param[in] recType
     * allowed values
     *      Start - Video Record Start
     *      Stop  - Video Record Stop
     *
     */
    static bool updateRecStat(std::string recType);

  private:
    void qbuf(int i);
    /*
     * @struct Buffer
     * @brief Store the address and size of frame data from streaming
     *        operations
     */
    struct Buffer
    {
        Buffer() : data(nullptr), queued(false), payload(0), size(0) {}
        ~Buffer() = default;
        Buffer(const Buffer&) = default;
        Buffer& operator=(const Buffer&) = default;
        Buffer(Buffer&&) = default;
        Buffer& operator=(Buffer&&) = default;

        void* data;
        bool queued;
        size_t payload;
        size_t size;
        uint32_t sequence;
        v4l2_rect box;
    };

    /*
     * @brief Boolean to indicate whether the resize was triggered during
     *        the open operation
     */
    bool resizeAfterOpen;
    /* @brief Indicates whether or not timings query was last sucessful */
    bool timingsError;
    /* @brief File descriptor for the V4L2 video device */
    int fd;
    /* @brief Desired frame rate of video stream in frames per second */
    int frameRate;
    /* @brief Buffer index for the last video frame */
    int lastFrameIndex;
    /* @brief Height in pixels of the video frame */
    size_t height;
    /* @brief Width in pixels of the video frame */
    size_t width;
    /* @brief jpeg's subsampling, 1:420/0:444 */
    int subSampling;
    /* @brief jpeg's quality */
    int quality;
    /* @brief Reference to the Input object */
    Input& input;
    /* @brief jpeg format */
    int format;
    /* @brief jpeg fomat set by openBMC ikvm Daemon*/
    int originalFormat;
    /* @brief Path to the V4L2 video device */
    const std::string path;
    /* @brief Streaming buffer storage */
    std::vector<Buffer> buffers;

    /* @brief Pixel Format  */
    uint32_t pixelformat;

    /* @brief Recording frame queue (fed by statusUpdateThread) */
    std::mutex recMutex;
    std::deque<std::vector<char>> recFrameQueue;
    /* @brief Sequence number of the last frame pushed to recFrameQueue;
     *        prevents pushing duplicate frames when sendFrame() skips
     *        releaseFrames() (VNC client has needUpdate=false). */
    uint32_t lastPushedSeq = UINT32_MAX;
#ifdef NUVOTON_ENABLED
    /* @brief Dimensions of the frame in recFrameQueue (guarded by recMutex) */
    size_t recFrameWidth = 0;
    size_t recFrameHeight = 0;
    /* @brief Frames still to discard after STREAMON; the first frames come
     *        back horizontally offset (black band on the left). */
    int framesToSkip = 0;
    /* @brief When STREAMON last succeeded; a long-running stream has its
     *        capture delay settled. */
    std::chrono::steady_clock::time_point streamStartedAt{};
#endif

    /* @brief Actual pixel format that driver used - nuvoton*/
    uint32_t pixelFormat;
    /* @brief Pixel format that we want to use - nuvoton*/
    uint32_t wantedPixelFormat;
    /* @brief Current capture mode that driver used - nuvoton*/
    int curCaptureMode;
};

} // namespace ikvm
