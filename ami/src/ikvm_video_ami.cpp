/*
 * ****************************************************************************
 *
 * AMI Extension of Video Class
 * Filename : ikvm_video_ami.cpp
 *
 * @brief AMI Extension of Video Class to support various Feature
 * Implementation.
 *
 *
 * Author: Amlana Bhuyan [amlanab@ami.com]
 *
 * ****************************************************************************
 */
#include "ami/include/ikvm_utils.hpp"
#include "ikvm_video.hpp"

#include <linux/videodev2.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib> // for system()
#include <exception>
#include <stdexcept>
#include <thread>

namespace ikvm
{
uint32_t Video::getSignalStatus()
{
    int rc(0);
    v4l2_input in;

    if (fd < 0)
    {
        log<level::DEBUG>("Video device not open");
        return UINT32_MAX;
    }

    memset(&in, 0, sizeof(v4l2_input));
    // Query the first input
    in.index = 0;

    rc = ioctl(fd, VIDIOC_ENUMINPUT, &in);
    if (rc < 0)
    {
        log<level::ERR>("Failed to query VIDIOC_ENUMINPUT ",
                        entry("ERROR=%s", strerror(errno)));
        return UINT32_MAX;
    }

    // This is on the per-frame live path (Server::sendFrame); log only on
    // change so the journal isn't flooded. atomics because AST's
    // statusUpdateThread and Nuvoton's serverThread/sendFrame path can both
    // reach here.
    static std::atomic<uint32_t> lastLoggedStatus{UINT32_MAX};
    static std::atomic<bool> loggedOnce{false};
    if (!loggedOnce.load() || in.status != lastLoggedStatus.load())
    {
        log<level::DEBUG>("Signal status changed",
                          entry("STATUS=%u", in.status));
        lastLoggedStatus.store(in.status);
        loggedOnce.store(true);
    }

    log<level::INFO>(" Input Video INFO :",
                     entry(" Signal Status : %u", in.status));

    return in.status;
}

#ifdef NUVOTON_ENABLED
void Video::getPlaceholderFrame(std::vector<char>& buf)
{
    // Show the real POWER_OFF/NO_SIGNAL artwork (matches AST's setFrame()
    // live-stream behavior) instead of a generic solid color, when
    // possible. Decode is cached since this runs on every no-signal live
    // frame -- re-reading/re-decoding the same JPEG every frame would be
    // wasteful.
    std::string imagePath =
        (hostPowerState == "Off") ? POWER_OFF_IMG_PATH : NO_SIGNAL_IMG_PATH;

    static std::string cachedPath;
    static size_t cachedWidth = 0;
    static size_t cachedHeight = 0;
    static std::vector<uint8_t> cachedRgb565;
    static bool cacheValid = false;

    if (!cacheValid || cachedPath != imagePath || cachedWidth != width ||
        cachedHeight != height)
    {
        cacheValid = false;
        std::ifstream file(imagePath, std::ios::binary | std::ios::ate);
        if (file.is_open())
        {
            size_t size = static_cast<size_t>(file.tellg());
            // Sanity-bound the read: reject empty/implausibly large files
            // instead of allocating/reading an untrusted size.
            constexpr size_t maxPlaceholderImageSize = 16 * 1024 * 1024;
            if (size == 0 || size > maxPlaceholderImageSize)
            {
                log<level::WARNING>(
                    "Placeholder image file size out of expected range",
                    entry("IMAGE_PATH=%s", imagePath.c_str()),
                    entry("SIZE=%zu", size));
            }
            else
            {
                file.seekg(0, std::ios::beg);
                std::vector<uint8_t> jpegBytes(size);
                if (file.read(reinterpret_cast<char*>(jpegBytes.data()),
                              static_cast<std::streamsize>(size)))
                {
                    std::vector<uint8_t> decoded;
                    if (jpegToRgb565(jpegBytes.data(), jpegBytes.size(), width,
                                     height, decoded))
                    {
                        cachedRgb565 = std::move(decoded);
                        cachedPath = imagePath;
                        cachedWidth = width;
                        cachedHeight = height;
                        cacheValid = true;
                    }
                }
            }
        }
        if (!cacheValid)
        {
            log<level::WARNING>(
                "Falling back to solid-color no-signal placeholder",
                entry("IMAGE_PATH=%s", imagePath.c_str()));
        }
    }

    if (cacheValid)
    {
        buf.assign(cachedRgb565.begin(), cachedRgb565.end());
        return;
    }

    // Dark-gray solid color (RGB565) fallback -- avoids needing a
    // format-matched image asset; used whenever the branded image can't be
    // loaded/decoded.
    constexpr uint16_t NO_SIGNAL_COLOR = 0x2104;
    size_t pixelCount = static_cast<size_t>(width) * height;

    buf.assign(pixelCount * sizeof(uint16_t), 0);
    uint16_t* pixels = reinterpret_cast<uint16_t*>(buf.data());
    std::fill(pixels, pixels + pixelCount, NO_SIGNAL_COLOR);
}
#endif

void Video::formatChange(int newformat)
{
    stop();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
    setFormat(newformat);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
    start();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

void Video::screenShot(const std::string& screenShotPath)
{
#ifndef NUVOTON_ENABLED
    if (buffersDone.empty() || buffersDone.front() < 0)
    {
        log<level::ERR>("Buffer front empty");
        return;
    }
#endif
    // NUVOTON: intentionally no top-level lastFrameIndex guard here. The
    // static NO_SIGNAL/POWER_OFF fallback below doesn't need a captured
    // frame at all (e.g. host powered off -> driver never produces one),
    // and the live-encode branch already handles lastFrameIndex<0 via
    // getData() returning nullptr. An early return here was silently
    // skipping the ENTIRE function (no file written, trigger looked
    // successful but bsodAsJpeg was never updated) whenever no frame had
    // ever been captured -- exactly the power-off case this is meant to
    // handle.
    if (!(isDir(bsodDir)))
    {
        log<level::ERR>("Unable to create destination Path");
        return;
    }

    try
    {
        std::ofstream screenshot(screenShotPath,
                                 std::ios::out | std::ios::binary);
        if (!screenshot)
        {
            log<level::ERR>(" Failed to create destination file",
                            entry("FILE_PATH=%s", screenShotPath.c_str()));
            return;
        }

        uint32_t stat = getSignalStatus();

        // Lambda function to avoid boiler plate code
        auto copyImageToScreenshot = [&](const std::string& imagePath) {
            std::ifstream imageFile(imagePath, std::ios::binary);
            if (imageFile)
            {
                screenshot << imageFile.rdbuf();
                imageFile.close();
            }
            else
            {
                log<level::ERR>("Failed to open image file",
                                entry("IMAGE_PATH=%s", imagePath.c_str()));
            }
        };

        if (stat == UINT32_MAX)
        {
            log<level::ERR>("ERROR in getting HOST Signal status");
            copyImageToScreenshot(NO_SIGNAL_IMG_PATH);
        }
        else if (stat == V4L2_IN_ST_NO_SIGNAL)
        {
            if (hostPowerState == "Off")
            {
                copyImageToScreenshot(POWER_OFF_IMG_PATH);
                log<level::INFO>("[screenshot] Host POWER OFF ");
            }
            else
            {
                copyImageToScreenshot(NO_SIGNAL_IMG_PATH);
                log<level::INFO>("[screenshot] Host NO SIGNAL ");
            }
        }
        else
        {
#ifdef NUVOTON_ENABLED
            // Nuvoton current frame = buffers[lastFrameIndex] (via getData/
            // getFrameSize). RGB565 has no HW JPEG, so encode it; fall back to
            // the static image on failure so the .jpeg is always valid.
            char* frameData = getData();
            size_t frameSize = getFrameSize();
            bool wrote = false;
            if (frameData && getPixelFormat() == V4L2_PIX_FMT_RGB565 &&
                frameSize == static_cast<size_t>(width) *
                                 static_cast<size_t>(height) * 2)
            {
                std::vector<uint8_t> jpeg;
                if (rgb565ToJpeg(reinterpret_cast<const uint8_t*>(frameData),
                                 width, height, jpeg))
                {
                    screenshot.write(reinterpret_cast<const char*>(jpeg.data()),
                                     static_cast<std::streamsize>(jpeg.size()));
                    wrote = true;
                }
            }
            if (wrote)
            {
                log<level::INFO>("[screenshot] Host Video Stream Buffer ");
            }
            else
            {
                copyImageToScreenshot(hostPowerState == "Off"
                                          ? POWER_OFF_IMG_PATH
                                          : NO_SIGNAL_IMG_PATH);
                log<level::ERR>(
                    "[screenshot] RGB565->JPEG failed; wrote static backup");
            }
#else
            auto& buff = buffers[buffersDone.front()];
            screenshot.write(reinterpret_cast<char*>(buff.data), buff.size);
            log<level::INFO>("[screenshot] Host Video Stream Buffer ");
#endif
        }

        screenshot.close();
    }
    catch (const std::exception& e)
    {
        log<level::ERR>("Error in handling screenshot ",
                        entry("ERROR=%s", e.what()));
    }
}

void Video::setFrame(const char* ImgPath)
{
    static int sequenceNumber = 1;
    size_t size = 0;

    buffers[0].queued = false;
    std::ifstream file(ImgPath, std::ios::binary | std::ios::ate);
    if (!file.is_open())
    {
        log<level::ERR>("Failed to open image file",
                        entry("ERROR=%s", strerror(errno)));
        return;
    }

    size = file.tellg();
    file.seekg(0, std::ios::beg);
    std::vector<char> buffer(size);
    std::fill(buffer.begin(), buffer.end(), 0);

    if (!file.read(buffer.data(),
                   size)) // Reading the image file into the buffer
    {
        log<level::ERR>("Failed to read image file",
                        entry("ERROR=%s", strerror(errno)));
        file.close();
        return;
    }
    file.close(); // Close the file after reading

    if (!buffers[0].queued)
    {
        memcpy(buffers[0].data, buffer.data(), size);
        buffers[0].payload = size;
        buffers[0].sequence = sequenceNumber++;
        buffers[0].box = {0, 0, static_cast<unsigned int>(width),
                          static_cast<unsigned int>(height)};
        buffers[0].queued = true;
        buffersDone.push_back(0);
    }
}

void Video::pushRecFrame()
{
    if (!videoRecFlag.load() || !recThreadStatus.load())
        return;

#ifdef NUVOTON_ENABLED
    // Sentinel "sequence" values so an unchanged placeholder isn't re-queued
    // (and re-encoded) every loop; driver sequences start at 0.
    constexpr uint32_t noSignalPlaceholderSeq = UINT32_MAX - 1;
    constexpr uint32_t powerOffPlaceholderSeq = UINT32_MAX - 2;

    std::vector<char> frame;
    uint32_t seq;

    if (getSignalStatus() == V4L2_IN_ST_NO_SIGNAL)
    {
        seq = (hostPowerState == "Off") ? powerOffPlaceholderSeq
                                        : noSignalPlaceholderSeq;
        {
            std::lock_guard<std::mutex> lk(recMutex);
            if (seq == lastPushedSeq)
                return;
        }
        getPlaceholderFrame(frame);
    }
    else
    {
        char* data = getData();
        size_t size = getFrameSize();
        if (!data || getPixelFormat() != V4L2_PIX_FMT_RGB565 ||
            size != width * height * 2)
            return;

        seq = buffers[lastFrameIndex].sequence;
        {
            std::lock_guard<std::mutex> lk(recMutex);
            if (seq == lastPushedSeq)
                return;
        }
        frame.assign(data, data + size);
    }

    std::lock_guard<std::mutex> lk(recMutex);
    // videoRecord() only consumes the newest frame; keeping one bounds memory
    // (a full RGB565 frame is ~2.4 MB at 1280x960).
    recFrameQueue.clear();
    recFrameQueue.emplace_back(std::move(frame));
    recFrameWidth = width;
    recFrameHeight = height;
    lastPushedSeq = seq;
#else
    if (buffersDone.empty())
        return;

    auto i = buffersDone.front();
    char* data = getData(i);
    size_t size = getFrameSize(i);
    if (!data || size == 0)
        return;

    {
        std::lock_guard<std::mutex> lk(recMutex);
        // Skip if same V4L2 frame (sendFrame skipped releaseFrames); guard is
        // inside lock to avoid data race with clearRecQueue().
        if (buffers[i].sequence == lastPushedSeq)
            return;
        if (recFrameQueue.size() < 30)
        {
            recFrameQueue.emplace_back(data, data + size);
            lastPushedSeq = buffers[i].sequence;
        }
    }
#endif
}

#ifdef NUVOTON_ENABLED
bool Video::takeRecJpeg(std::vector<char>& out)
{
    std::vector<char> raw;
    size_t w = 0;
    size_t h = 0;
    {
        std::lock_guard<std::mutex> lk(recMutex);
        if (recFrameQueue.empty())
            return false;
        raw = std::move(recFrameQueue.back());
        recFrameQueue.clear();
        w = recFrameWidth;
        h = recFrameHeight;
    }

    // Encode outside the lock so pushRecFrame() on the capture thread never
    // waits on libjpeg.
    if (raw.size() != w * h * 2)
        return false;

    std::vector<uint8_t> jpeg;
    if (!rgb565ToJpeg(reinterpret_cast<const uint8_t*>(raw.data()),
                      static_cast<int>(w), static_cast<int>(h), jpeg))
    {
        log<level::ERR>("Failed to encode video record frame to JPEG");
        return false;
    }

    out.assign(jpeg.begin(), jpeg.end());
    return true;
}
#endif

void Video::clearRecQueue()
{
    std::lock_guard<std::mutex> lk(recMutex);
    recFrameQueue.clear();
    lastPushedSeq = UINT32_MAX; // reset so the first frame of next recording is
                                // always captured
}

void Video::videoRecord(Video* video)
{
    if (!(ikvm::active))
    {
        log<level::ERR>(
            "Remote Storage not Active(Available) requires reconfiguration");
        Video::updateRecStat("Stop");
        recThreadStatus.store(false);
        return;
    }
    if (!(isDir(recProcessDir)))
    {
        log<level::ERR>("Unable to create destination Path");
        Video::updateRecStat("Stop");
        recThreadStatus.store(false);
        return;
    }

    size_t outputSize = 0;
    size_t maxSize = 7 * 1024 * 1024;
    auto recDuration = std::chrono::seconds(10);

    if (ikvm::recordToRemote)
    {
        recDuration = std::chrono::seconds(ikvm::maxDuration);
        maxSize = (ikvm::maxSize) * 1024 * 1024;
    }

    video->clearRecQueue();

    try
    {
        /*clear the previous data*/
        std::ofstream screenRec(ikvm::screenRecPath,
                                std::ios::out | std::ios::trunc);
        screenRec.close();
        outputSize = fs::file_size(ikvm::screenRecPath);

        screenRec.open(ikvm::screenRecPath,
                       std::ios::out | std::ios::binary | std::ios::app);

        log<level::INFO>("recording Started...");

        // Log the event of video recording start
        ikvm::eventLogSupport("OpenBMC.0.1.KVMAVRStart");

        // Fixed-period clock: guarantees exactly maxDuration×frameRate frames
        // written.
#ifdef NUVOTON_ENABLED
        // Record at AST's 15 fps (-f 15) so all platforms decode at one rate;
        // the live stream keeps its own frame rate.
        constexpr int recFrameRate = 15;
        auto frameInterval = std::chrono::microseconds(1000000 / recFrameRate);
#else
        auto frameInterval =
            std::chrono::microseconds(1000000 / video->getFrameRate());
#endif

        // Wait for first frame before starting clock so the full duration
        // budget isn't consumed while statusUpdateThread is busy in
        // sendFrame().
        std::vector<char> lastFrameData;
        while (videoRecFlag.load() && lastFrameData.empty())
        {
#ifdef NUVOTON_ENABLED
            video->takeRecJpeg(lastFrameData);
#else
            {
                std::lock_guard<std::mutex> lk(video->recMutex);
                if (!video->recFrameQueue.empty())
                {
                    lastFrameData = std::move(video->recFrameQueue.front());
                    video->recFrameQueue.clear();
                }
            }
#endif
            if (lastFrameData.empty())
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        if (lastFrameData.empty())
        {
            // videoRecFlag was cleared before first frame arrived
            screenRec.close();
            Video::updateRecStat("Stop");
            recThreadStatus.store(false);
            video->clearRecQueue();
            return;
        }

        auto recStart = std::chrono::steady_clock::now();
        auto nextTick = recStart + frameInterval;

        // Write first frame immediately, then proceed with timed loop.
        outputSize += lastFrameData.size();
        screenRec.write(lastFrameData.data(), lastFrameData.size());

        while (videoRecFlag.load())
        {
            std::this_thread::sleep_until(nextTick);
            nextTick += frameInterval;

            if (std::chrono::steady_clock::now() - recStart >= recDuration)
            {
                videoRecFlag.store(false);
                log<level::INFO>("recording stopped...");
                // Log the event of video recording stop
                ikvm::eventLogSupport("OpenBMC.0.1.KVMAVRStop");
                break;
            }

            // Take latest frame for this tick; pad with last frame if none
            // arrived.
#ifdef NUVOTON_ENABLED
            std::vector<char> encoded;
            if (video->takeRecJpeg(encoded))
            {
                lastFrameData = std::move(encoded);
            }

            // The software JPEG encode can outlast a frame interval; repeat
            // the frame for every tick that elapsed meanwhile so the
            // timestamp-less file keeps real-time length on playback.
            size_t missedTicks = 0;
            auto encodedAt = std::chrono::steady_clock::now();
            while (nextTick <= encodedAt && nextTick - recStart < recDuration)
            {
                nextTick += frameInterval;
                ++missedTicks;
            }

            bool maxSizeReached = false;
            for (size_t n = 0; n < missedTicks; ++n)
            {
                outputSize += lastFrameData.size();
                if (outputSize > maxSize)
                {
                    maxSizeReached = true;
                    break;
                }
                screenRec.write(lastFrameData.data(), lastFrameData.size());
            }
            if (maxSizeReached)
            {
                videoRecFlag.store(false);
                log<level::INFO>("recording stopped[MaxSize reached]...");
                break;
            }
#else
            {
                std::lock_guard<std::mutex> lk(video->recMutex);
                if (!video->recFrameQueue.empty())
                {
                    lastFrameData = std::move(video->recFrameQueue.back());
                    video->recFrameQueue.clear();
                }
            }
#endif

            outputSize += lastFrameData.size();

            if (outputSize > maxSize)
            {
                videoRecFlag.store(false);
                log<level::INFO>("recording stopped[MaxSize reached]...");
                break;
            }

            screenRec.write(lastFrameData.data(), lastFrameData.size());
        }
        screenRec.close();

        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        /*
         * At this point it is safe to send record flag to false
         * interface
         *
         */
        if (!Video::updateRecStat("Stop"))
        {
            throw std::runtime_error("failed in D-bus call");
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        recThreadStatus.store(false);
        video->clearRecQueue();
    }
    catch (const sdbusplus::exception::SdBusError& e)
    {
        // As the D bus failed not calling it during clean-up

        log<level::ERR>(" Exception caught in dbus call");
        log<level::ERR>("Error: ", entry("ERROR=%s", e.what()));

        videoRecFlag.store(false);
        recThreadStatus.store(false);
        video->clearRecQueue();

        return;
    }
    catch (const std::exception& e)
    {
        log<level::ERR>("Exception caught during video record");
        log<level::ERR>("Error : ", entry("ERROR=%s", e.what()));

        videoRecFlag.store(false);
        Video::updateRecStat("Stop");
        recThreadStatus.store(false);
        video->clearRecQueue();

        return;
    }

    log<level::DEBUG>(" Recording process completed successfully ");
}

bool Video::updateRecStat(std::string recType)
{
    bool status = false;

#ifdef TEST
    if (testUpdateRecStatusHook)
    {
        return testUpdateRecStatusHook(recType);
    }
    return false;
#else
    try
    {
        auto bus = sdbusplus::bus::new_default_system();

        auto msg = bus.new_method_call(
            "xyz.openbmc_project.Kvm", "/xyz/openbmc_project/Kvm",
            "xyz.openbmc_project.Kvm.VideoRecord", "TriggerRecord");

        std::string result;
        msg.append(recType);
        auto reply = bus.call(msg);
        reply.read(result);

        if (result == "Success")
        {
            status = true;
        }
        else
        {
            throw std::runtime_error(result);
        }
    }
    catch (const sdbusplus::exception::SdBusError& e)
    {
        log<level::ERR>(" Exception caught in dbus call");
        log<level::ERR>("Error: ", entry("ERROR=%s", e.what()));
        status = false;
        // return;
    }
    catch (const std::exception& e)
    {
        log<level::ERR>(" Exception caught in handling Host power state");
        log<level::ERR>("Error: ", entry("ERROR=%s", e.what()));
        status = false;
    }
#endif

    return status;
}

} // namespace ikvm
