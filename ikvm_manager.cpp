#include "ikvm_manager.hpp"

#include <phosphor-logging/log.hpp>

#include <thread>

namespace fs = std::filesystem;

namespace ikvm
{

using namespace phosphor::logging;

#ifdef NUVOTON_ENABLED
Manager::Manager(const Args& args) :
    continueExecuting(true), serverDone(false), videoDone(true),
    input(args.getKeyboardPath(), args.getPointerPath()),
    video(args.getVideoPath(), input, args.getFrameRate(),
          args.getSubsampling()),
    server(args, input, video), monitor()
#else
Manager::Manager(const Args& args) :
    continueExecuting(true), serverDone(false), videoDone(true),
    input(args.getKeyboardPath(), args.getPointerPath(), args.getUdcName()),
    video(args.getVideoPath(), input, args.getFrameRate(),
          args.getSubsampling(), args.getFormat()),
    server(args, input, video), monitor()
#endif
{
    // Detect KVM instance based on video device path before initializing
    // utilities
    detectKvmInstance(args.getVideoPath());
}

void Manager::run()
{
    createUtilities();
    auto conn = std::make_shared<sdbusplus::asio::connection>(io);
    sdbusplus::asio::object_server objServer(conn);

    monitor.initialize(conn);

    std::thread run(serverThread, this);
    std::thread runStatusUpdate(statusUpdateThread, this);
    io.run();

    runStatusUpdate.join();
    run.join();
}

void Manager::serverThread(Manager* manager)
{
    while (manager->continueExecuting)
    {
        manager->server.run();
        manager->setServerDone();
        manager->waitVideo();
    }
}

void Manager::statusUpdateThread(Manager* manager)
{
    while (manager->continueExecuting)
    {
#ifdef NUVOTON_ENABLED
        // Capture both flags up front: dangling-else bug fix (was: the
        // trailing "else { video.stop(); }" below bound only to
        // "if (scrnshotFlag.load())", so video.stop() -- which does
        // VIDIOC_STREAMOFF and invalidates lastFrameIndex -- fired on
        // almost every loop iteration whenever a screenshot wasn't in
        // flight, constantly tearing down/restarting the V4L2 stream.
        bool wantsFrame = manager->server.wantsFrame();
        bool wantsScreenshot = scrnshotFlag.load();
        bool wantsRecord = videoRecFlag.load();

        if (wantsRecord && !recThreadStatus.load())
        {
            recThreadStatus.store(true);
            std::thread t(&Video::videoRecord, &manager->video);
            t.detach();
        }

        uint32_t seqBeforeSend = manager->video.getLastFrameSequence();

        if (wantsFrame)
        {
            // Nuvoton path is client-driven; publish frames only on update
            // demand.
            manager->server.checkClientFormat();
            manager->video.start();
            manager->server.sendFrame();
        }

        if (wantsRecord)
        {
            if (!wantsFrame)
            {
                manager->server.checkClientFormat();
                manager->video.start();
            }
            // Capture here whenever sendFrame() didn't, so recording content
            // doesn't depend on a client requesting updates. Safe for the
            // client: RGB565 frames are always full frames.
            if (manager->video.getLastFrameSequence() == seqBeforeSend &&
                manager->video.getSignalStatus() != V4L2_IN_ST_NO_SIGNAL)
            {
                manager->video.getFrame();
            }
            manager->video.pushRecFrame();
        }

        if (wantsScreenshot)
        {
            int settleRounds = 0;
            // Force a full RGB565 (COMPLETE) frame for the screenshot; the
            // stream may otherwise be in DIFF (HEXTILE) mode.
            manager->video.start();
            manager->video.setCaptureMode(true);
            manager->video.getFrame();
            if (!wantsFrame && !wantsRecord)
            {
                // A stream running for a while has its capture delay settled
                // and only holds stale frames; a fresh one needs the full
                // settle rounds (the shift took up to 24 frames to clear).
                constexpr long long warmStreamMs = 3000;
                constexpr int staleFrameRounds = 5;
                constexpr int maxSettleRounds = 60;
                const int maxRounds =
                    manager->video.streamAgeMs() >= warmStreamMs
                        ? staleFrameRounds
                        : maxSettleRounds;
                for (; settleRounds < maxRounds &&
                       manager->video.getSignalStatus() != V4L2_IN_ST_NO_SIGNAL;
                     ++settleRounds)
                {
                    manager->video.refreshTimings(false);
                    manager->video.getFrame();
                }
            }
            // getFrame() discards the first frames after a (re)start, so
            // retry until a usable frame is available.
            for (int attempt = 0;
                 attempt < 6 && !manager->video.getData() &&
                 manager->video.getSignalStatus() != V4L2_IN_ST_NO_SIGNAL;
                 ++attempt)
            {
                manager->video.getFrame();
            }
            log<level::DEBUG>(
                ("Screenshot capture: settle rounds=" +
                 std::to_string(settleRounds) + ", final seq=" +
                 std::to_string(manager->video.getLastFrameSequence()))
                    .c_str());
            manager->video.screenShot(bsodAsJpeg);
            scrnshotFlag.store(false);
            if (wantsFrame)
            {
                // The screenshot took frames the client never received.
                manager->server.requestFullFrames();
            }
        }

        if (!wantsFrame && !wantsScreenshot && !wantsRecord)
        {
            // Keep the stream open while there is a signal so the next
            // screenshot finds the capture delay already settled.
            if (manager->video.hasTimingsError())
            {
                manager->video.stop();
            }
        }
#else
        // NOTE: the "else" below (matching AST's combined if) is scoped
        // entirely inside this #else branch -- do not let it float across
        // the shared #endif, or it silently reattaches to Nuvoton code above.
        bool noSignal = false;
        if (manager->server.wantsFrame() || scrnshotFlag.load() ||
            videoRecFlag.load() || InitFlag.load())
        {
            manager->video.start();

            if (scrnshotFlag.load() || manager->video.isNewClient ||
                videoRecFlag.load())
            {
                if (manager->video.getFormat() == 2)
                {
                    log<level::DEBUG>("switching to standard jpeg...");
                    manager->video.formatChange(0);
                }
            }
            else if (manager->video.getFormat() !=
                     manager->video.getOriginalFormat())
            {
                if (!recThreadStatus.load())
                {
                    log<level::DEBUG>(
                        "Reverting to Original Streaming format...");
                    manager->video.formatChange(
                        manager->video.getOriginalFormat());
                }
            }

            noSignal =
                (manager->video.getSignalStatus() == V4L2_IN_ST_NO_SIGNAL);
            if (noSignal)
            {
                if (hostPowerState == "Off")
                {
                    manager->video.setFrame(POWER_OFF_IMG_PATH);
                }
                else
                {
                    manager->video.setFrame(NO_SIGNAL_IMG_PATH);
                }
            }
            else
            {
                manager->video.getFrame();
            }

            if (scrnshotFlag.load())
            {
                if (manager->video.getFormat() != 2)
                {
                    manager->video.screenShot(bsodAsJpeg);
                    scrnshotFlag.store(false);
                }
            }
            if (videoRecFlag.load())
            {
                if (!recThreadStatus.load())
                {
                    if (manager->video.getFormat() != 2)
                    {
                        recThreadStatus.store(true);
                        // Create and start the record thread
                        std::thread t(&Video::videoRecord, &manager->video);
                        // Detach the thread for non-blocking proceeding
                        t.detach();
                    }
                }
            }

            if (manager->server.wantsFrame())
            {
                manager->video.pushRecFrame();
                manager->server.sendFrame();
            }
            else
            {
                manager->video.pushRecFrame();
                manager->video.releaseFrames();
            }
            if (InitFlag.load())
            {
                log<level::DEBUG>("Init flag Downed");
                InitFlag.store(false);
            }
        }
        else
        {
            manager->video.stop();
        }
#endif

        if (manager->video.needsResize())
        {
            manager->waitServer();
            manager->videoDone = false;
            manager->video.resize();
            manager->server.resize();
            manager->setVideoDone();
        }
        else
        {
            manager->setVideoDone();
            manager->waitServer();
        }
    }
}

void Manager::setServerDone()
{
    std::unique_lock<std::mutex> ulock(lock);

    serverDone = true;
    sync.notify_all();
}

void Manager::setVideoDone()
{
    std::unique_lock<std::mutex> ulock(lock);

    videoDone = true;
    sync.notify_all();
}

void Manager::waitServer()
{
    std::unique_lock<std::mutex> ulock(lock);

    while (!serverDone)
    {
        sync.wait(ulock);
    }

    serverDone = false;
}

void Manager::waitVideo()
{
    std::unique_lock<std::mutex> ulock(lock);

    while (!videoDone)
    {
        sync.wait(ulock);
    }

    // don't reset videoDone
}

} // namespace ikvm
