#include "ikvm_video.hpp"

#include "npcm-video.h"

#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

#include <phosphor-logging/elog-errors.hpp>
#include <phosphor-logging/elog.hpp>
#include <phosphor-logging/log.hpp>
#include <xyz/openbmc_project/Common/Device/error.hpp>
#include <xyz/openbmc_project/Common/File/error.hpp>
#ifndef NUVOTON_ENABLED
#define V4L2_PIX_FMT_FLAG_PARTIAL_JPG 0x00000004
#define DEFAULT_WIDTH 800
#define DEFAULT_HEIGHT 600
#endif
namespace ikvm
{
#ifdef NUVOTON_ENABLED
const int Video::bitsPerSample(5);
const int Video::bytesPerPixel(2);
const int Video::samplesPerPixel(1);
#else
const int Video::bitsPerSample(8);
const int Video::bytesPerPixel(4);
const int Video::samplesPerPixel(3);
#endif

using namespace phosphor::logging;
using namespace sdbusplus::xyz::openbmc_project::Common::File::Error;
using namespace sdbusplus::xyz::openbmc_project::Common::Device::Error;
#ifdef NUVOTON_ENABLED
Video::Video(const std::string& p, Input& input, int fr, int sub) :
    resizeAfterOpen(false), timingsError(false), fd(-1), frameRate(fr),
    lastFrameIndex(-1), height(600), width(800), subSampling(sub), quality(4),
    input(input), format(0), originalFormat(0), path(p),
    pixelformat(V4L2_PIX_FMT_RGB565), pixelFormat(V4L2_PIX_FMT_RGB565),
    wantedPixelFormat(V4L2_PIX_FMT_RGB565),
    curCaptureMode(V4L2_NPCM_CAPTURE_MODE_COMPLETE)
#else
Video::Video(const std::string& p, Input& input, int fr, int sub, int fmt) :
    resizeAfterOpen(false), timingsError(false), fd(-1), frameRate(fr),
    height(600), width(800), subSampling(sub), quality(4), input(input),
    format(fmt), originalFormat(fmt), path(p), pixelformat(V4L2_PIX_FMT_JPEG)
#endif
{}

Video::~Video()
{
    stop();
}

void Video::setCaptureMode(bool completeFrame)
{
    int rc(0);
    v4l2_control control;

    if (fd < 0)
    {
        return;
    }

    control.value = completeFrame ? V4L2_NPCM_CAPTURE_MODE_COMPLETE
                                  : V4L2_NPCM_CAPTURE_MODE_DIFF;

    if (control.value == curCaptureMode)
    {
        return;
    }

    control.id = V4L2_CID_NPCM_CAPTURE_MODE;

    rc = ioctl(fd, VIDIOC_S_CTRL, &control);
    if (rc < 0)
    {
        log<level::ERR>("Failed to set control",
                        entry("ERROR=%s", strerror(errno)));
    }
    else
    {
        curCaptureMode = control.value;
    }
}

unsigned int Video::getRectCount()
{
    int rc(0);
    v4l2_control control;

    if (fd < 0)
    {
        return 0;
    }

    control.id = V4L2_CID_NPCM_RECT_COUNT;

    rc = ioctl(fd, VIDIOC_G_CTRL, &control);
    if (rc < 0)
    {
        log<level::ERR>("Failed to get control",
                        entry("ERROR=%s", strerror(errno)));

        return 0;
    }

    return control.value;
}
#ifdef NUVOTON_ENABLED
long long Video::streamAgeMs() const
{
    if (fd < 0)
    {
        return 0;
    }

    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now() - streamStartedAt)
        .count();
}

void Video::refreshTimings(bool dropFrames)
{
    v4l2_dv_timings timings;

    if (fd < 0)
    {
        return;
    }

    // Only a timings query makes the driver re-program the DVO delay, using
    // the horizontal active time the VCD measured after its first frame.
    memset(&timings, 0, sizeof(v4l2_dv_timings));
    if (ioctl(fd, VIDIOC_QUERY_DV_TIMINGS, &timings) < 0)
    {
        log<level::WARNING>("Failed to query timings",
                            entry("ERROR=%s", strerror(errno)));
        return;
    }

    if (dropFrames)
    {
        lastFrameIndex = -1;
        framesToSkip = 3;
    }
}
#endif
#ifdef NUVOTON_ENABLED
char* Video::getData()
{
    if (lastFrameIndex >= 0)
    {
        return (char*)buffers[lastFrameIndex].data;
    }

    return nullptr;
}
#else
char* Video::getData()
{
    if (buffersDone.empty())
    {
        return nullptr;
    }

    return (char*)buffers[buffersDone.front()].data;
}
#endif
char* Video::getData(unsigned int i)
{
    if (i >= buffers.size())
    {
        return nullptr;
    }
    return (char*)buffers[i].data;
}

void Video::getFrame()
{
    int rc(0);
    int fd_flags;
    v4l2_buffer buf;
    fd_set fds;
    timeval tv;
#ifndef NUVOTON_ENABLED
    v4l2_selection comp = {.type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
                           .target = V4L2_SEL_TGT_CROP_DEFAULT};

    // Don't get more new frames until we run out of previous ones
    if (!buffersDone.empty())
    {
        return;
    }
#endif

    if (fd < 0)
    {
        return;
    }

    FD_ZERO(&fds);
    FD_SET(fd, &fds);

    tv.tv_sec = 1;
    tv.tv_usec = 0;

    memset(&buf, 0, sizeof(v4l2_buffer));
    buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buf.memory = V4L2_MEMORY_MMAP;

    // Switch to non-blocking in order to safely dequeue all buffers; if the
    // video signal is lost while blocking to dequeue, the video driver may
    // wait forever if signal is not re-acquired
    fd_flags = fcntl(fd, F_GETFL);
    fcntl(fd, F_SETFL, fd_flags | O_NONBLOCK);

    rc = select(fd + 1, &fds, NULL, NULL, &tv);
    if (rc > 0)
    {
        do
        {
            rc = ioctl(fd, VIDIOC_DQBUF, &buf);
            if (rc >= 0)
            {
                buffers[buf.index].queued = false;

                if (!(buf.flags & V4L2_BUF_FLAG_ERROR))
                {
#ifdef NUVOTON_ENABLED
                    if (framesToSkip > 0)
                    {
                        // Left unqueued here; the requeue loop below returns
                        // it to the driver.
                        --framesToSkip;
                        continue;
                    }

                    lastFrameIndex = buf.index;
                    buffers[lastFrameIndex].payload = buf.bytesused;
                    buffers[lastFrameIndex].sequence = buf.sequence;
                    break;
#else
                    buffers[buf.index].payload = buf.bytesused;
                    buffers[buf.index].sequence = buf.sequence;
                    if (format == 2)
                    {
                        rc = ioctl(fd, VIDIOC_G_SELECTION, &comp);
                        if (rc)
                        {
                            log<level::ERR>("Failed to get selection box",
                                            entry("ERROR=%s", strerror(errno)));
                            comp.r.left = 0;
                            comp.r.top = 0;
                            comp.r.width = width;
                            comp.r.height = height;
                        }
                        buffers[buf.index].box = comp.r;
                    }
                    buffersDone.push_back(buf.index);
#endif
                }
                else
                {
                    buffers[buf.index].payload = 0;
#ifndef NUVOTON_ENABLED
                    qbuf(buf.index);
#endif
                }
            }
        } while (rc >= 0);
    }

    fcntl(fd, F_SETFL, fd_flags);
#ifdef NUVOTON_ENABLED
    for (unsigned int i = 0; i < buffers.size(); ++i)
    {
        if (i == (unsigned int)lastFrameIndex)
        {
            continue;
        }

        if (!buffers[i].queued)
        {
            memset(&buf, 0, sizeof(v4l2_buffer));
            buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            buf.memory = V4L2_MEMORY_MMAP;
            buf.index = i;

            rc = ioctl(fd, VIDIOC_QBUF, &buf);
            if (rc)
            {
                log<level::ERR>("Failed to queue buffer",
                                entry("ERROR=%s", strerror(errno)));
            }
            else
            {
                buffers[i].queued = true;
            }
        }
    }
#endif
}
#ifndef NUVOTON_ENABLED
void Video::qbuf(int i)
{
    int rc;
    v4l2_buffer buf;
    if (!buffers[i].queued)
    {
        memset(&buf, 0, sizeof(v4l2_buffer));
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index = i;

        rc = ioctl(fd, VIDIOC_QBUF, &buf);
        if (rc)
        {
            log<level::ERR>("Failed to queue buffer",
                            entry("ERROR=%s", strerror(errno)));
        }
        else
        {
            buffers[i].queued = true;
        }
    }
}

void Video::releaseFrames()
{
    int i;

    if (!buffersDone.empty())
    {
        i = buffersDone.front();
        buffersDone.pop_front();
        qbuf(i);
    }
}
#endif

bool Video::needsResize()
{
    int rc;
    v4l2_dv_timings timings;
#ifdef NUVOTON_ENABLED
    int fd_flags;
    v4l2_event evt;
#endif
    if (fd < 0)
    {
        return false;
    }

    if (resizeAfterOpen)
    {
        return true;
    }

    memset(&timings, 0, sizeof(v4l2_dv_timings));
    rc = ioctl(fd, VIDIOC_QUERY_DV_TIMINGS, &timings);
    if (rc < 0)
    {
        if (!timingsError)
        {
            log<level::ERR>("Failed to query timings",
                            entry("ERROR=%s", strerror(errno)));
            timingsError = true;
        }

        restart();
        return false;
    }
    else
    {
        timingsError = false;
    }

    if (timings.bt.width != width || timings.bt.height != height)
    {
        width = timings.bt.width;
        height = timings.bt.height;

        if (!width || !height)
        {
            log<level::ERR>("Failed to get new resolution",
                            entry("WIDTH=%d", width),
                            entry("HEIGHT=%d", height));
            try
            {
                elog<Open>(
                    xyz::openbmc_project::Common::File::Open::ERRNO(-EPROTO),
                    xyz::openbmc_project::Common::File::Open::PATH(
                        path.c_str()));
            }
            catch (const std::exception& e)
            {
                log<level::ERR>("Exception caught during open logging",
                                entry("ERROR=%s", e.what()));
            }
        }
#ifdef NUVOTON_ENABLED
        lastFrameIndex = -1;
        return true;
    }

    memset(&evt, 0, sizeof(v4l2_event));

    // Switch to non-blocking mode for DQEVENT
    fd_flags = fcntl(fd, F_GETFL);
    fcntl(fd, F_SETFL, fd_flags | O_NONBLOCK);

    rc = ioctl(fd, VIDIOC_DQEVENT, &evt);
    fcntl(fd, F_SETFL, fd_flags);

    if (!rc)
    {
        if (evt.type == V4L2_EVENT_SOURCE_CHANGE &&
            (evt.u.src_change.changes & V4L2_EVENT_SRC_CH_RESOLUTION))
        {
            rfbLog("Get V4L2_EVENT_SRC_CH_RESOLUTION\n");
            return true;
        }
    }

    return false;
}

#else

        buffersDone.clear();
        return true;
    }

    return false;
}
#endif

void Video::resize()
{
    int rc;
    unsigned int i;
    bool needsResizeCall(false);
    v4l2_buf_type type(V4L2_BUF_TYPE_VIDEO_CAPTURE);
    v4l2_requestbuffers req;

    if (fd < 0)
    {
        return;
    }

    if (resizeAfterOpen)
    {
        resizeAfterOpen = false;
        return;
    }

    for (i = 0; i < buffers.size(); ++i)
    {
        if (buffers[i].data)
        {
            needsResizeCall = true;
            break;
        }
    }

    // If buffers vector is not empty,need to deallocate even if data is nullptr
    if (!needsResizeCall && buffers.size() > 0)
    {
        needsResizeCall = true;
    }

    if (needsResizeCall)
    {
        rc = ioctl(fd, VIDIOC_STREAMOFF, &type);
        if (rc)
        {
            log<level::ERR>("Failed to stop streaming",
                            entry("ERROR=%s", strerror(errno)));
            try
            {
                elog<ReadFailure>(
                    xyz::openbmc_project::Common::Device::ReadFailure::
                        CALLOUT_ERRNO(errno),
                    xyz::openbmc_project::Common::Device::ReadFailure::
                        CALLOUT_DEVICE_PATH(path.c_str()));
            }
            catch (const std::exception& e)
            {
                log<level::ERR>("Exception caught during ReadFailure logging",
                                entry("ERROR=%s", e.what()));
            }
        }
    }

    for (i = 0; i < buffers.size(); ++i)
    {
        if (buffers[i].data)
        {
            munmap(buffers[i].data, buffers[i].size);
            buffers[i].data = nullptr;
            buffers[i].queued = false;
        }
    }

    if (needsResizeCall)
    {
        v4l2_dv_timings timings;

        memset(&req, 0, sizeof(v4l2_requestbuffers));
        req.count = 0;
        req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        req.memory = V4L2_MEMORY_MMAP;
        rc = ioctl(fd, VIDIOC_REQBUFS, &req);
        if (rc < 0)
        {
            log<level::ERR>("Failed to zero streaming buffers",
                            entry("ERROR=%s", strerror(errno)));
            try
            {
                elog<ReadFailure>(
                    xyz::openbmc_project::Common::Device::ReadFailure::
                        CALLOUT_ERRNO(errno),
                    xyz::openbmc_project::Common::Device::ReadFailure::
                        CALLOUT_DEVICE_PATH(path.c_str()));
            }
            catch (const std::exception& e)
            {
                log<level::ERR>("Exception caught during ReadFailure logging",
                                entry("ERROR=%s", e.what()));
            }
        }

        memset(&timings, 0, sizeof(v4l2_dv_timings));
        rc = ioctl(fd, VIDIOC_QUERY_DV_TIMINGS, &timings);
        if (rc < 0)
        {
            log<level::ERR>("Failed to query timings, restart",
                            entry("ERROR=%s", strerror(errno)));
            restart();
            return;
        }

        rc = ioctl(fd, VIDIOC_S_DV_TIMINGS, &timings);
        if (rc < 0)
        {
            log<level::ERR>("Failed to set timings",
                            entry("ERROR=%s", strerror(errno)));
            try
            {
                elog<ReadFailure>(
                    xyz::openbmc_project::Common::Device::ReadFailure::
                        CALLOUT_ERRNO(errno),
                    xyz::openbmc_project::Common::Device::ReadFailure::
                        CALLOUT_DEVICE_PATH(path.c_str()));
            }
            catch (const std::exception& e)
            {
                log<level::ERR>("Exception caught during ReadFailure logging",
                                entry("ERROR=%s", e.what()));
            }
        }

        buffers.clear();
    }

    memset(&req, 0, sizeof(v4l2_requestbuffers));
    req.count = 3;
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;
    rc = ioctl(fd, VIDIOC_REQBUFS, &req);
    if (rc < 0 || req.count < 2)
    {
        log<level::ERR>("Failed to request streaming buffers",
                        entry("ERROR=%s", strerror(errno)));
        try
        {
            elog<ReadFailure>(
                xyz::openbmc_project::Common::Device::ReadFailure::
                    CALLOUT_ERRNO(errno),
                xyz::openbmc_project::Common::Device::ReadFailure::
                    CALLOUT_DEVICE_PATH(path.c_str()));
        }
        catch (const std::exception& e)
        {
            log<level::ERR>("Exception caught during ReadFailure logging",
                            entry("ERROR=%s", e.what()));
        }
        return;
    }

    buffers.resize(req.count);

    for (i = 0; i < buffers.size(); ++i)
    {
        v4l2_buffer buf;

        memset(&buf, 0, sizeof(v4l2_buffer));
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index = i;

        rc = ioctl(fd, VIDIOC_QUERYBUF, &buf);
        if (rc < 0)
        {
            log<level::ERR>("Failed to query buffer",
                            entry("ERROR=%s", strerror(errno)));
            try
            {
                elog<ReadFailure>(
                    xyz::openbmc_project::Common::Device::ReadFailure::
                        CALLOUT_ERRNO(errno),
                    xyz::openbmc_project::Common::Device::ReadFailure::
                        CALLOUT_DEVICE_PATH(path.c_str()));
            }
            catch (const std::exception& e)
            {
                log<level::ERR>("Exception caught during ReadFailure logging",
                                entry("ERROR=%s", e.what()));
            }
        }

        buffers[i].data = mmap(NULL, buf.length, PROT_READ | PROT_WRITE,
                               MAP_SHARED, fd, buf.m.offset);
        if (buffers[i].data == MAP_FAILED)
        {
            log<level::ERR>("Failed to mmap buffer",
                            entry("ERROR=%s", strerror(errno)));
            try
            {
                elog<ReadFailure>(
                    xyz::openbmc_project::Common::Device::ReadFailure::
                        CALLOUT_ERRNO(errno),
                    xyz::openbmc_project::Common::Device::ReadFailure::
                        CALLOUT_DEVICE_PATH(path.c_str()));
            }
            catch (const std::exception& e)
            {
                log<level::ERR>("Exception caught during ReadFailure logging",
                                entry("ERROR=%s", e.what()));
            }
        }

        buffers[i].size = buf.length;

        rc = ioctl(fd, VIDIOC_QBUF, &buf);
        if (rc < 0)
        {
            log<level::ERR>("Failed to queue buffer",
                            entry("ERROR=%s", strerror(errno)));
            try
            {
                elog<ReadFailure>(
                    xyz::openbmc_project::Common::Device::ReadFailure::
                        CALLOUT_ERRNO(errno),
                    xyz::openbmc_project::Common::Device::ReadFailure::
                        CALLOUT_DEVICE_PATH(path.c_str()));
            }
            catch (const std::exception& e)
            {
                log<level::ERR>("Exception caught during ReadFailure logging",
                                entry("ERROR=%s", e.what()));
            }
        }

        buffers[i].queued = true;
    }

    rc = ioctl(fd, VIDIOC_STREAMON, &type);
    if (rc)
    {
        log<level::ERR>("Failed to start streaming",
                        entry("ERROR=%s", strerror(errno)));

        try
        {
            elog<ReadFailure>(
                xyz::openbmc_project::Common::Device::ReadFailure::
                    CALLOUT_ERRNO(errno),
                xyz::openbmc_project::Common::Device::ReadFailure::
                    CALLOUT_DEVICE_PATH(path.c_str()));
        }
        catch (const std::exception& e)
        {
            log<level::ERR>("Exception caught during ReadFailure logging",
                            entry("ERROR=%s", e.what()));
        }
    }
#ifdef NUVOTON_ENABLED
    else
    {
        framesToSkip = 3;
        streamStartedAt = std::chrono::steady_clock::now();
    }
#endif
}

void Video::start()
{
    int rc;
    size_t oldHeight = height;
    size_t oldWidth = width;
    v4l2_capability cap;
    v4l2_format fmt;
    v4l2_streamparm sparm;
#ifndef NUVOTON_ENABLED
    v4l2_control ctrl;
#endif
#ifdef NUVOTON_ENABLED
    v4l2_event_subscription sub;
#endif

    if (fd >= 0)
    {
        return;
    }

#ifdef NUVOTON_ENABLED
    input.sendWakeupPacket();
#endif

    fd = open(path.c_str(), O_RDWR);
    if (fd < 0)
    {
        log<level::ERR>("Failed to open video device",
                        entry("PATH=%s", path.c_str()),
                        entry("ERROR=%s", strerror(errno)));
        try
        {
            elog<Open>(
                xyz::openbmc_project::Common::File::Open::ERRNO(errno),
                xyz::openbmc_project::Common::File::Open::PATH(path.c_str()));
        }
        catch (const std::exception& e)
        {
            log<level::ERR>("Exception caught during Open logging",
                            entry("ERROR=%s", e.what()));
        }
    }

    memset(&cap, 0, sizeof(v4l2_capability));
    rc = ioctl(fd, VIDIOC_QUERYCAP, &cap);
    if (rc < 0)
    {
        log<level::ERR>("Failed to query video device capabilities",
                        entry("ERROR=%s", strerror(errno)));

        try
        {
            elog<ReadFailure>(
                xyz::openbmc_project::Common::Device::ReadFailure::
                    CALLOUT_ERRNO(errno),
                xyz::openbmc_project::Common::Device::ReadFailure::
                    CALLOUT_DEVICE_PATH(path.c_str()));
        }
        catch (const std::exception& e)
        {
            log<level::ERR>("Exception caught during ReadFailure logging",
                            entry("ERROR=%s", e.what()));
        }
    }

    if (!(cap.capabilities & V4L2_CAP_VIDEO_CAPTURE) ||
        !(cap.capabilities & V4L2_CAP_STREAMING))
    {
        log<level::ERR>("Video device doesn't support this application");
        try
        {
            elog<Open>(
                xyz::openbmc_project::Common::File::Open::ERRNO(errno),
                xyz::openbmc_project::Common::File::Open::PATH(path.c_str()));
        }
        catch (const std::exception& e)
        {
            log<level::ERR>("Exception caught during Open logging",
                            entry("ERROR=%s", e.what()));
        }
    }

    memset(&fmt, 0, sizeof(v4l2_format));
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;

#ifdef NUVOTON_ENABLED

    fmt.fmt.pix.pixelformat = wantedPixelFormat;
    // The no-signal restart loop reopens the device many times per second;
    // keep these per-restart lines out of the journal while it runs.
    if (!timingsError)
    {
        rfbLog("Wanted pixelformat fourcc = %x\n", wantedPixelFormat);
    }

    rc = ioctl(fd, VIDIOC_S_FMT, &fmt);
    if (rc < 0)
    {
        log<level::ERR>("Failed to set format",
                        entry("ERROR=%s", strerror(errno)));
    }

    rc = ioctl(fd, VIDIOC_G_FMT, &fmt);
    if (rc < 0)
    {
        log<level::ERR>("Failed to query video device format",
                        entry("ERROR=%s", strerror(errno)));
        elog<ReadFailure>(
            xyz::openbmc_project::Common::Device::ReadFailure::CALLOUT_ERRNO(
                errno),
            xyz::openbmc_project::Common::Device::ReadFailure::
                CALLOUT_DEVICE_PATH(path.c_str()));
    }

#else
    rc = ioctl(fd, VIDIOC_G_FMT, &fmt);
    if (rc < 0)
    {
        log<level::ERR>("Failed to query video device format",
                        entry("ERROR=%s", strerror(errno)));

        try
        {
            elog<ReadFailure>(
                xyz::openbmc_project::Common::Device::ReadFailure::
                    CALLOUT_ERRNO(errno),
                xyz::openbmc_project::Common::Device::ReadFailure::
                    CALLOUT_DEVICE_PATH(path.c_str()));
        }
        catch (const std::exception& e)
        {
            log<level::ERR>("Exception caught during ReadFailure logging",
                            entry("ERROR=%s", e.what()));
        }
    }

    switch (format)
    {
        case 2:
            fmt.fmt.pix.flags = V4L2_PIX_FMT_FLAG_PARTIAL_JPG;
        default:
        case 0:
            fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_JPEG;
            break;
    }
    rc = ioctl(fd, VIDIOC_S_FMT, &fmt);
    if (rc < 0)
    {
        log<level::ERR>("Failed to set video device format",
                        entry("ERROR=%s", strerror(errno)));
        try
        {
            elog<ReadFailure>(
                xyz::openbmc_project::Common::Device::ReadFailure::
                    CALLOUT_ERRNO(errno),
                xyz::openbmc_project::Common::Device::ReadFailure::
                    CALLOUT_DEVICE_PATH(path.c_str()));
        }
        catch (const std::exception& e)
        {
            log<level::ERR>("Exception caught during ReadFailure logging",
                            entry("ERROR=%s", e.what()));
        }
    }
#endif
    memset(&sparm, 0, sizeof(v4l2_streamparm));
    sparm.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    sparm.parm.capture.timeperframe.numerator = 1;
    sparm.parm.capture.timeperframe.denominator = frameRate;
    rc = ioctl(fd, VIDIOC_S_PARM, &sparm);
    if (rc < 0 && !timingsError)
    {
        log<level::WARNING>("Failed to set video device frame rate",
                            entry("ERROR=%s", strerror(errno)));
    }

#ifndef NUVOTON_ENABLED
    ctrl.id = V4L2_CID_JPEG_COMPRESSION_QUALITY;
    ctrl.value = quality;
    rc = ioctl(fd, VIDIOC_S_CTRL, &ctrl);
    if (rc < 0)
    {
        log<level::WARNING>("Failed to set video jpeg quality",
                            entry("ERROR=%s", strerror(errno)));
    }

    ctrl.id = V4L2_CID_JPEG_CHROMA_SUBSAMPLING;
    ctrl.value = subSampling ? V4L2_JPEG_CHROMA_SUBSAMPLING_420
                             : V4L2_JPEG_CHROMA_SUBSAMPLING_444;
    rc = ioctl(fd, VIDIOC_S_CTRL, &ctrl);
    if (rc < 0)
    {
        log<level::WARNING>("Failed to set video jpeg subsampling",
                            entry("ERROR=%s", strerror(errno)));
    }
#endif

#ifndef NUVOTON_ENABLED
    // Updating the width and height according to the power-off or no-signal JPG
    // image
    if (getSignalStatus() == V4L2_IN_ST_NO_SIGNAL)
    {
        height = DEFAULT_HEIGHT;
        width = DEFAULT_WIDTH;
    }
    else
    {
        height = fmt.fmt.pix.height;
        width = fmt.fmt.pix.width;
    }
    pixelformat = fmt.fmt.pix.pixelformat;

    if (pixelformat != V4L2_PIX_FMT_RGB24 && pixelformat != V4L2_PIX_FMT_JPEG)
    {
        log<level::ERR>("Pixel Format not supported",
                        entry("PIXELFORMAT=%d", pixelformat));
    }
#else

    // Don't trust the driver's reported width/height while there's no
    // signal (e.g. host powered off) -- it can report a degenerate size
    // (seen: 1x240), which would otherwise resize the live RFB screen to
    // something broken. Keep the last known-good resolution instead; the
    // no-signal placeholder in sendFrame() already indicates the loss.
    if (getSignalStatus() == V4L2_IN_ST_NO_SIGNAL)
    {
        height = oldHeight;
        width = oldWidth;
    }
    else
    {
        height = fmt.fmt.pix.height;
        width = fmt.fmt.pix.width;
    }

    pixelFormat = fmt.fmt.pix.pixelformat;
    if (!timingsError)
    {
        rfbLog("Actual pixelformat fourcc = %x\n", pixelFormat);
    }

    memset(&sub, 0, sizeof(v4l2_event_subscription));
    sub.type = V4L2_EVENT_SOURCE_CHANGE;

    rc = ioctl(fd, VIDIOC_SUBSCRIBE_EVENT, &sub);
    if (rc < 0)
    {
        log<level::WARNING>("Failed to subscribe event",
                            entry("ERROR=%s", strerror(errno)));
    }
#endif

    resize();

#ifdef NUVOTON_ENABLED
    if (oldHeight != height || oldWidth != width)
    {
        resizeAfterOpen = true;
    }
#else
    if (isNewClient || getSignalStatus() == V4L2_IN_ST_NO_SIGNAL)
    {
        if (oldHeight != height || oldWidth != width)
        {
            resizeAfterOpen = true;
        }
    }
#endif
}

void Video::stop()
{
    int rc;
    unsigned int i;
    v4l2_buf_type type(V4L2_BUF_TYPE_VIDEO_CAPTURE);
#ifdef NUVOTON_ENABLED
    v4l2_event_subscription sub;
#endif

    if (fd < 0)
    {
        return;
    }
#ifdef NUVOTON_ENABLED
    lastFrameIndex = -1;
    memset(&sub, 0, sizeof(v4l2_event_subscription));
    sub.type = V4L2_EVENT_SOURCE_CHANGE;

    rc = ioctl(fd, VIDIOC_UNSUBSCRIBE_EVENT, &sub);
    if (rc < 0)
    {
        log<level::WARNING>("Failed to unsubscribe event",
                            entry("ERROR=%s", strerror(errno)));
    }
#else
    buffersDone.clear();
    resizeAfterOpen = false;
#endif

    rc = ioctl(fd, VIDIOC_STREAMOFF, &type);
    if (rc)
    {
        log<level::ERR>("Failed to stop streaming",
                        entry("ERROR=%s", strerror(errno)));
    }

    for (i = 0; i < buffers.size(); ++i)
    {
        if (buffers[i].data)
        {
            munmap(buffers[i].data, buffers[i].size);
            buffers[i].data = nullptr;
            buffers[i].queued = false;
        }
    }

    buffers.clear();

    close(fd);
    fd = -1;
}

} // namespace ikvm
