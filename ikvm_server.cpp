#include "ikvm_server.hpp"

#include <arpa/inet.h>
#include <linux/videodev2.h>
#include <rfb/rfbproto.h>

#include <boost/crc.hpp>
#include <phosphor-logging/elog-errors.hpp>
#include <phosphor-logging/elog.hpp>
#include <phosphor-logging/log.hpp>
#include <xyz/openbmc_project/Common/error.hpp>

#include <algorithm>
#include <cctype>
#include <iomanip>
#include <iostream>

#define ROUND_DOWN(x, r) ((x) & ~((r) - 1))

#define DEFAULT_IP "~"        // Loopback IP address
#define USER_NAME "local"     // Default user
#define KVM 0                 // KVM session type
#define PRIV_LEVEL_ADMIN 0x04 // Privilege level for admin
#define KVM_DEFAULT_USER_ID 0 // Default user ID
#define LOGOUT 1              // Reason for session unregister
#define MOUNTING_METHOD ""    // Empty mounting method

namespace ikvm
{

using namespace phosphor::logging;
using namespace sdbusplus::xyz::openbmc_project::Common::Error;

Server::Server(const Args& args, Input& i, Video& v) :
    pendingResize(false), frameCounter(0), numClients(0), input(i), video(v)
#ifdef NUVOTON_ENABLED
    ,
    captureModeCounter(COMPLETE_FRAME_COUNT), fpsCounter(0)
#endif
{
    std::string ip("localhost");
    const Args::CommandLine& commandLine = args.getCommandLine();
    int argc = commandLine.argc;

    server = rfbGetScreen(&argc, commandLine.argv, video.getWidth(),
                          video.getHeight(), Video::bitsPerSample,
                          Video::samplesPerPixel, Video::bytesPerPixel);

    if (!server)
    {
        log<level::ERR>("Failed to get VNC screen due to invalid arguments");
        elog<InvalidArgument>(
            xyz::openbmc_project::Common::InvalidArgument::ARGUMENT_NAME(""),
            xyz::openbmc_project::Common::InvalidArgument::ARGUMENT_VALUE(""));
    }

    framebuffer.resize(
        video.getHeight() * video.getWidth() * Video::bytesPerPixel, 0);
#ifdef NUVOTON_ENABLED
    framebufferStaging.resize(framebuffer.size(), 0);
#endif

#ifdef NUVOTON_ENABLED
    rfbNuInitRfbFormat(server);
#endif
    server->screenData = this;
    server->frameBuffer = framebuffer.data();
    server->newClientHook = newClient;
    server->cursor = rfbMakeXCursor(cursorWidth, cursorHeight, (char*)cursor,
                                    (char*)cursorMask);
    server->cursor->xhot = 1;
    server->cursor->yhot = 1;
#ifndef NUVOTON_ENABLED
    rfbStringToAddr(&ip[0], &server->listenInterface);
#endif

    /* Support AST2750 dual nodes */
    if (args.getVideoPath() == "/dev/video1")
    {
        server->port = 5901;
    }

#ifndef TEST
    rfbInitServer(server);

    rfbMarkRectAsModified(server, 0, 0, video.getWidth(), video.getHeight());
#endif

    server->kbdAddEvent = Input::keyEvent;
    server->ptrAddEvent = Input::pointerEvent;

    processTime = (1000000 / video.getFrameRate()) - 100;
#ifdef NUVOTON_ENABLED
    // Keep the server/video handshake latency bounded for interactive input:
    // large processTime values (for lower configured frame rates) make each
    // server round block too long before statusUpdateThread can publish the
    // next frame.
    constexpr long minProcessTimeUsec = 2000;
    constexpr long maxProcessTimeUsec = 8000;
    processTime =
        std::clamp(processTime, minProcessTimeUsec, maxProcessTimeUsec);
#endif

    calcFrameCRC = args.getCalcFrameCRC();
    video.isNewClient = false;
}

Server::~Server()
{
#ifndef TEST
    rfbScreenCleanup(server);
#endif
}

void Server::resize()
{
    if (frameCounter > video.getFrameRate())
    {
        doResize();
    }
    else
    {
        pendingResize = true;
    }
}

void Server::run()
{
#ifndef TEST
#ifdef NUVOTON_ENABLED
    // Call rfbProcessEvents() in a small, fixed number of slices (not a
    // fixed slice duration). Keeping this path lock-free avoids persistent
    // contention with sendFrame's RGB565 publish path.
    constexpr long numSlices = 5;
    long remaining = processTime;
    long sliceUsec = processTime / numSlices;

    if (sliceUsec < 1000)
    {
        sliceUsec = processTime > 0 ? processTime : 1000;
    }

    do
    {
        long slice = remaining < sliceUsec ? remaining : sliceUsec;
        rfbProcessEvents(server, slice);
        remaining -= slice;
    } while (remaining > 0);
#else
    rfbProcessEvents(server, processTime);
#endif
#endif
    rfbClientPtr cl = server->clientHead;
    while (cl)
    {
        ClientData* cd = (ClientData*)cl->clientData;
        if (!cd)
        {
            cl = cl->next;
            continue;
        }

        // Initial IVTP wait counter logic
        if (cd->clientType == ClientData::ClientType::UNKNOWN)
        {
            cd->ivtpWaitCycles++;
            if (cd->ivtpWaitCycles > IVTP_MAX_WAIT_CYCLES)
            {
                cd->clientType = ClientData::ClientType::VNC;
                log<level::INFO>(
                    "Assuming client is a generic VNC (no IVTP received)");
            }
        }

        // Session registration logic
        if (cd->isNewSession)
        {
            if ((cd->clientType == ClientData::ClientType::H5Viewer ||
                 cd->clientType == ClientData::ClientType::JViewer))
            {
                if (cd->clientInfoReceived)
                {
                    sessionRegister(cl);
                }
            }
            else if (cd->clientType == ClientData::ClientType::VNC)
            {
                sessionRegister(cl);
            }
        }

        cl = cl->next;
    }

    if (server->clientHead)
    {
        frameCounter++;
        if (pendingResize && frameCounter > video.getFrameRate())
        {
            doResize();
            pendingResize = false;
        }
    }
}

rfbBool Server::rfbSendCompressedDataHextile(rfbClientPtr cl, char* buf,
                                             int compressedLen)
{
    int i, portionLen;
    portionLen = UPDATE_BUF_SIZE;

    for (i = 0; i < compressedLen; i += portionLen)
    {
        if (i + portionLen > compressedLen)
        {
            portionLen = compressedLen - i;
        }
        if (cl->ublen + portionLen > UPDATE_BUF_SIZE)
        {
            if (!rfbSendUpdateBuf(cl))
                return FALSE;
        }
        memcpy(&cl->updateBuf[cl->ublen], &buf[i], portionLen);
        cl->ublen += portionLen;
    }

    return TRUE;
}

void Server::checkClientFormat()
{
    // Force RGB565 raw from the driver for all Nuvoton clients; per-client
    // encoding negotiation (e.g. HW Hextile) is not performed here.
    uint32_t format = V4L2_PIX_FMT_RGB565;

    if (video.getWantedPixelFormat() != format)
    {
        video.setWantedPixelFormat(format);
        video.restart();
    }
}

void Server::sendFrame()
{
#ifdef NUVOTON_ENABLED
    char* data = nullptr;
    rfbClientIteratorPtr it;
    rfbClientPtr cl;
    bool anyClientNeedUpdate = false;
    bool anyClientSkipFrame = false;
    bool noSignal = false;
    unsigned int rectCount = 0;
    size_t dataSize = 0;

    if (pendingResize)
    {
        return;
    }

    // Video dimensions can change while no client is attached (e.g. a
    // screenshot), and newClient() clears any resize queued for that.
    if (server->width != static_cast<int>(video.getWidth()) ||
        server->height != static_cast<int>(video.getHeight()))
    {
        pendingResize = true;
        return;
    }

    it = rfbGetClientIterator(server);

    while ((cl = rfbClientIteratorNext(it)))
    {
        ClientData* cd = (ClientData*)cl->clientData;

        if (!cd)
            continue;

        sessionTimeOut(cl);

        /* Disconnecting the clients immediately when KVM has been disabled from
         * WebUI*/
        if (isKvmDisabled)
        {
            handleKVMServiceDisabled(cl->screen);
            rfbCloseClient(cl);
            // Log the event of KVM redirection being disabled
            ikvm::eventLogSupport("OpenBMC.0.1.KVMRedirectionDisabled");
            continue;
        }
        /* Disconnect the clients when unregister happen from other services*/
        if (cd->sessionId)
        {
            bool found = false;
            for (const auto& id : activeSessionIDs)
            {
                if (cd->sessionId == id)
                {
                    found = true;
                    break;
                }
            }
            if (!found)
            {
                rfbCloseClient(cl);
                // Log the event of terminated session
                ikvm::eventLogSupport("OpenBMC.0.1.KVMSessionTerminated");
            }
        }

        if (cd->skipFrame)
        {
            cd->skipFrame--;
            anyClientSkipFrame = true;
            continue;
        }

        if (cd->needUpdate)
            anyClientNeedUpdate = true;
    }

    rfbReleaseClientIterator(it);

    if (!anyClientSkipFrame && anyClientNeedUpdate)
    {
        noSignal = (video.getSignalStatus() == V4L2_IN_ST_NO_SIGNAL);

        if (noSignal)
        {
            video.getPlaceholderFrame(placeholderFrame);
            data = placeholderFrame.data();
            dataSize = placeholderFrame.size();
        }
        else
        {
            video.getFrame();
            data = video.getData();

            if (!data)
            {
                return;
            }

            // Send initial full frames, then switch to diff mode for
            // steady-state throughput.
            if (captureModeCounter == COMPLETE_FRAME_COUNT)
                video.setCaptureMode(true);

            if (captureModeCounter != 0)
                captureModeCounter--;
            else
                video.setCaptureMode(false);

            rectCount = video.getRectCount();

            if (!rectCount)
            {
                // Keep the last client frame while the static screen has no
                // changes.
                return;
            }

            dataSize = video.getFrameSize();
        }

        // RGB565 framebuffer write is global, not per-client: do it once here,
        // before taking libvncserver's client-list lock below, so
        // frameBufferMutex is never held nested inside it (that ordering
        // deadlocks against Server::run()'s rfbProcessEvents(), which takes
        // the client-list lock while already holding frameBufferMutex).
        if (video.getPixelFormat() == V4L2_PIX_FMT_RGB565)
        {
            if (framebufferStaging.size() != dataSize)
            {
                framebufferStaging.resize(dataSize);
            }
            {
                // Perform the heavy memcpy outside the shared lock.
                std::copy_n(data, dataSize, framebufferStaging.data());
            }

            {
                // Keep lock hold minimal: only buffer swap + pointer update.
                std::lock_guard<std::mutex> fbLock(frameBufferMutex);
                framebuffer.swap(framebufferStaging);
                server->frameBuffer = framebuffer.data();
                rfbMarkRectAsModified(server, 0, 0, video.getWidth(),
                                      video.getHeight());
            }
        }

        // video.getFrame() may get the differences compared with last frame
        // so that all clients need to be updated simultaneously for
        // synchronization
        it = rfbGetClientIterator(server);
        while ((cl = rfbClientIteratorNext(it)))
        {
            ClientData* cd = (ClientData*)cl->clientData;
            rfbFramebufferUpdateMsg* fu =
                (rfbFramebufferUpdateMsg*)cl->updateBuf;

            cd->needUpdate = false;

            if (cl->enableLastRectEncoding)
            {
                fu->nRects = 0xFFFF;
            }
            else
            {
                fu->nRects = Swap16IfLE(noSignal ? 1 : rectCount);
            }

            switch (video.getPixelFormat())
            {
                case V4L2_PIX_FMT_RGB565:
                    break;

                case 0x4C545848: /* V4L2_PIX_FMT_HEXTILE Four-character-code */
                    fu->type = rfbFramebufferUpdate;
                    cl->ublen = sz_rfbFramebufferUpdateMsg;
                    rfbSendUpdateBuf(cl);

                    rfbSendCompressedDataHextile(cl, data, dataSize);

                    if (cl->enableLastRectEncoding)
                    {
                        rfbSendLastRectMarker(cl);
                    }
                    rfbSendUpdateBuf(cl);
                    break;

                default:
                    break;
            }
        }

        rfbReleaseClientIterator(it);
        dumpFps();
    }

#else

    static int noValidDataFrameCount = NO_VALID_FRAME_COUNT_RESET;
    char* data = video.getData();
    rfbClientIteratorPtr it;
    rfbClientPtr cl;
    int64_t frame_crc = -1;
    bool frame_sent = false;
    Server* serverdata = (Server*)server->screenData;

    it = rfbGetClientIterator(server);

    while ((cl = rfbClientIteratorNext(it)))
    {
        ClientData* cd = (ClientData*)cl->clientData;
        rfbFramebufferUpdateMsg* fu = (rfbFramebufferUpdateMsg*)cl->updateBuf;

        if (!cd)
        {
            continue;
        }

        sessionTimeOut(cl);

        if (video.buffersDone.empty())
        {
            continue;
        }

        auto i = video.buffersDone.front();

        /* Disconnecting the clients immediately when KVM has been disabled from
         * WebUI*/
#ifndef MULTI_HOST_DEFAULT_MODE
        if (isKvmDisabled)
        {
            handleKVMServiceDisabled(cl->screen);
            rfbCloseClient(cl);
            // Log the event of KVM redirection being disabled
            ikvm::eventLogSupport("OpenBMC.0.1.KVMRedirectionDisabled");
            continue;
        }
#endif

        /* Disconnect the clients when unregister happen from other services*/
        if (cd->sessionId)
        {
            bool found = false;
            for (const auto& id : activeSessionIDs)
            {
                if (cd->sessionId == id)
                {
                    found = true;
                    break;
                }
            }
            if (!found)
            {
                rfbCloseClient(cl);
                // Log the event of terminated session
                ikvm::eventLogSupport("OpenBMC.0.1.KVMSessionTerminated");
            }
        }

        if (cd->skipFrame)
        {
            cd->skipFrame--;
            continue;
        }

        if (!cd->needUpdate)
        {
            continue;
        }

        if (!data || pendingResize)
        {
            if (isAst2700Platform)
            {
                if (!data)
                {
                    noValidDataFrameCount++;
                }

                if (noValidDataFrameCount > NO_VALID_FRAME_COUNT_THRESHOLD)
                {
                    noValidDataFrameCount = NO_VALID_FRAME_COUNT_RESET;
                    video.restart();
                    break;
                }
            }
            continue;
        }

        noValidDataFrameCount = NO_VALID_FRAME_COUNT_RESET;

        if (!(data[video.getFrameSize(i) - 2] == 255 &&
              data[video.getFrameSize(i) - 1] == 217))
        {
            video.releaseFrames();
            video.getFrame();
            continue;
        }

        if (calcFrameCRC)
        {
            if (frame_crc == -1)
            {
                /* JFIF header contains some varying data so skip it for
                 * checksum calculation */
                frame_crc =
                    boost::crc<32, 0x04C11DB7, 0xFFFFFFFF, 0xFFFFFFFF, true,
                               true>(data + 0x30, video.getFrameSize(i) - 0x30);
            }

            if (cd->last_crc == frame_crc)
            {
                video.releaseFrames();
                video.getFrame();
                continue;
            }

            cd->last_crc = frame_crc;
        }

        // Avoid sending rectangles larger than the advertised framebuffer size,
        // which can cause RFB clients to abort with a protocol error.
        if (server->width != (int)video.getWidth() ||
            server->height != (int)video.getHeight())
        {
            pendingResize = true;
            continue;
        }

        cd->needUpdate = false;
        frame_sent = true;

        if (serverdata->input.getkeyboardLedState() == INITIAL_LED_STATE)
        {
            /*
             * ============================================================
             * When Keyboard LED state in Server is at INITIAL_LED_STATE
             * Server sends fake keyevent to Host for getting the original
             * Host KeyboardLED State
             *
             *  NOTE: 0xFF7F : keysym value of NumLock key
             * ============================================================
             */
            serverdata->input.keyEvent(true, 0xFF7F, cl);
            serverdata->input.keyEvent(false, 0xFF7F, cl);
            serverdata->input.keyEvent(true, 0xFF7F, cl);
            serverdata->input.keyEvent(false, 0xFF7F, cl);
        }
        /* Provide extra rectangle for the HostKeyboard LED
         * state data */
        if (cl->enableKeyboardLedState)
        {
            fu->nRects = 0xFFFF;
        }
        else
        {
            fu->nRects = Swap16IfLE(1);
        }

        if (cl->enableLastRectEncoding)
        {
            fu->nRects = 0xFFFF;
        }
        else
        {
            fu->nRects = Swap16IfLE(1);
        }

        switch (video.getPixelformat())
        {
            case V4L2_PIX_FMT_RGB24:
                framebuffer.assign(data, data + video.getFrameSize());
                rfbMarkRectAsModified(server, 0, 0, video.getWidth(),
                                      video.getHeight());
                break;

            case V4L2_PIX_FMT_JPEG:
                fu->type = rfbFramebufferUpdate;
                cl->ublen = sz_rfbFramebufferUpdateMsg;
                rfbSendUpdateBuf(cl);
                if (cl->tightEncodingSupport)
                {
                    cl->tightEncoding = rfbEncodingTight;
                }
                else
                    cl->tightEncoding = rfbEncodingJPEG;

                if (video.getFormat() == 2)
                {
                    v4l2_rect r = video.getBoundingBox(i);

                    rfbSendTightHeader(cl, r.left, r.top, r.width, r.height);
                }
                else
                {
                    rfbSendTightHeader(cl, 0, 0, video.getWidth(),
                                       video.getHeight());
                }
                if (cl->tightEncodingSupport)
                {
                    cl->updateBuf[cl->ublen++] = (char)(rfbTightJpeg << 4);
                }
                rfbSendCompressedDataTight(cl, data, video.getFrameSize(i));
                rfbSendUpdateBuf(cl);
                break;

            default:
                break;
        }

        /* Send the Host LED status to client */
        if (cl->enableKeyboardLedState)
        {
            if ((cl->lastKeyboardLedState) !=
                (serverdata->input.getkeyboardLedState()))
            {
                log<level::DEBUG>(
                    " \n === Host Keyboard LED status changed ==== \n",
                    entry("FROM: %d ----> TO: %d", cl->lastKeyboardLedState,
                          serverdata->input.getkeyboardLedState()));

                cl->lastKeyboardLedState =
                    serverdata->input.getkeyboardLedState();

                rfbSendKeyboardLedState(cl);
            }
        }
        if (cl->enableLastRectEncoding)
        {
            rfbSendLastRectMarker(cl);
        }
        rfbSendUpdateBuf(cl);
    }

    rfbReleaseClientIterator(it);

    if (frame_sent || isAst2700Platform)
        video.releaseFrames();
#endif
}

void Server::clientFramebufferUpdateRequest(
    rfbClientPtr cl, rfbFramebufferUpdateRequestMsg* furMsg)
{
    ClientData* cd = (ClientData*)cl->clientData;

    if (!cd)
    {
        return;
    }

    // Ignore the furMsg info. This service uses full frame update always.
    (void)furMsg;

    cd->needUpdate = true;
}

void Server::clientGone(rfbClientPtr cl)
{
    Server* server = (Server*)cl->screen->screenData;
    ClientData* cd = (ClientData*)cl->clientData;

    server->numClients--;

    if (!cl->viewOnly)
    {
        server->kvmFullPrivSession = false;
    }

    if (cl->desktopName)
    {
        free((void*)cl->desktopName);
        cl->desktopName = NULL;
    }

    try
    {
        /* Method call for unregistering */
        for (const auto& id : activeSessionIDs)
        {
            if (cd->sessionId == id)
            {
                uint8_t sessionType = KVM;
                uint8_t reason = LOGOUT;
                unregisterSessionDbus(cd->sessionId, sessionType, reason);
            }
        }
    }

    catch (const sdbusplus::exception::SdBusError& e)
    {
        log<level::ERR>("D-Bus call Failed", entry("ERROR=%s", e.what()));
        return;
    }

    catch (const std::exception& e)
    {
        log<level::ERR>("Error handling for session unregistering",
                        entry("ERROR=%s", e.what()));
        return;
    }

    // Log the event of a KVM disconnection
    ikvm::eventLogSupport("OpenBMC.0.1.KVMDisconnected");

    delete (ClientData*)cl->clientData;
    cl->clientData = nullptr;

    if (server->numClients == 0)
    {
        try
        {
            server->input.disconnect();
        }
        catch (const std::exception& e)
        {
            log<level::ERR>("Error disconnecting input",
                            entry("ERROR=%s", e.what()));
        }
#ifndef NUVOTON_ENABLED
        updatePowerSaveMode(1);
#endif
        rfbMarkRectAsModified(server->server, 0, 0, server->video.getWidth(),
                              server->video.getHeight());
    }

    if (server->numClients <= 1)
        server->video.isNewClient = false;
}

enum rfbNewClientAction Server::newClient(rfbClientPtr cl)
{
    Server* server = (Server*)cl->screen->screenData;

    if (server->numClients >= 2)
    {
        return RFB_CLIENT_REFUSE;
    }

    cl->clientData = new ClientData(ROUND_DOWN(server->video.getFrameRate(), 8),
                                    &server->input);

    cl->clientGoneHook = clientGone;
    cl->clientFramebufferUpdateRequestHook = clientFramebufferUpdateRequest;
#ifdef NUVOTON_ENABLED
    server->captureModeCounter = COMPLETE_FRAME_COUNT;
#endif
    cl->clientCutTextMsgHandlerHook = clientCutTextMsgHandler;

    ClientData* cd = (ClientData*)cl->clientData;

#ifndef NUVOTON_ENABLED
    updatePowerSaveMode(0); // Disable power saving mode
#endif
    cd->isNewSession = true;

    // Log the event of a new KVM connection
    ikvm::eventLogSupport("OpenBMC.0.1.KVMConnected");

    if (!server->numClients++)
    {
        server->input.connect();
        server->pendingResize = false;
        server->frameCounter = 0;
#ifdef NUVOTON_ENABLED
        // After daemon-only restart with host already in a graphical mode,
        // force a clean stream/capture reset so we don't reuse stale driver
        // state that can render as a scrambled first screen.
        server->video.restart();
        server->captureModeCounter = COMPLETE_FRAME_COUNT;
        rfbMarkRectAsModified(server->server, 0, 0, server->video.getWidth(),
                              server->video.getHeight());
#endif
    }

    if (server->numClients > 1)
        server->video.isNewClient = true;

    // Set per-client desktop name based on viewOnly flag
    if (server->kvmFullPrivSession)
    {
        cl->viewOnly = true;
        cd->desktopName = "OneTree IKVM (View Only)";
        cl->desktopName = strdup(cd->desktopName);
    }
    else
    {
        cl->viewOnly = false;
        server->kvmFullPrivSession = true;
        cd->desktopName = "OneTree IKVM";
        cl->desktopName = strdup(cd->desktopName);
    }
    return RFB_CLIENT_ACCEPT;
}

#ifdef NUVOTON_ENABLED

void Server::rfbNuInitRfbFormat(rfbScreenInfoPtr screen)
{
    rfbPixelFormat* format = &screen->serverFormat;

    format->redMax = 31;
    format->greenMax = 63;
    format->blueMax = 31;
    format->redShift = 11;
    format->greenShift = 5;
    format->blueShift = 0;
}

void Server::rfbNuNewFramebuffer(rfbScreenInfoPtr screen, char* framebuffer,
                                 int width, int height, int bitsPerSample,
                                 int samplesPerPixel, int bytesPerPixel)
{
    rfbClientIteratorPtr iterator;
    rfbClientPtr cl;

    // Update information in the screenInfo structure
    if (width & 3)
        rfbErr("WARNING: New width (%d) is not a multiple of 4.\n", width);

    screen->width = width;
    screen->height = height;
    screen->bitsPerPixel = screen->depth = 8 * bytesPerPixel;
    screen->paddedWidthInBytes = width * bytesPerPixel;

    rfbNuInitRfbFormat(screen);

    screen->frameBuffer = framebuffer;

    // Adjust pointer position if necessary
    if (screen->cursorX >= width)
        screen->cursorX = width - 1;

    if (screen->cursorY >= height)
        screen->cursorY = height - 1;

    // For each client
    iterator = rfbGetClientIterator(screen);
    while ((cl = rfbClientIteratorNext(iterator)) != NULL)
    {
        /* Mark the screen contents as changed, and schedule sending
           NewFBSize message if supported by this client. */

        LOCK(cl->updateMutex);

        if (cl->useNewFBSize)
            cl->newFBSizePending = TRUE;

        TSIGNAL(cl->updateCond);
        UNLOCK(cl->updateMutex);
    }
    rfbReleaseClientIterator(iterator);
}
#endif

void Server::doResize()
{
    rfbClientIteratorPtr it;
    rfbClientPtr cl;

    {
#ifdef NUVOTON_ENABLED
        std::lock_guard<std::mutex> fbLock(frameBufferMutex);
#endif
        framebuffer.resize(
            video.getHeight() * video.getWidth() * Video::bytesPerPixel, 0);
#ifdef NUVOTON_ENABLED
        rfbNuNewFramebuffer(server, framebuffer.data(), video.getWidth(),
                            video.getHeight(), Video::bitsPerSample,
                            Video::samplesPerPixel, Video::bytesPerPixel);
#else
        rfbNewFramebuffer(server, framebuffer.data(), video.getWidth(),
                          video.getHeight(), Video::bitsPerSample,
                          Video::samplesPerPixel, Video::bytesPerPixel);
#endif
        rfbMarkRectAsModified(server, 0, 0, video.getWidth(),
                              video.getHeight());
    }

    it = rfbGetClientIterator(server);

    while ((cl = rfbClientIteratorNext(it)))
    {
        ClientData* cd = (ClientData*)cl->clientData;

        if (!cd)
        {
            continue;
        }

        // let skipFrame round-down per interval of aspeed's I frame
        // delay video updates to give the client time to resize
        cd->skipFrame = ROUND_DOWN(video.getFrameRate(), 8);
    }

    rfbReleaseClientIterator(it);
#ifdef NUVOTON_ENABLED
    captureModeCounter = COMPLETE_FRAME_COUNT;
#endif
}

void Server::dumpFps()
{
    timespec end;

    if (!fpsCounter)
    {
        clock_gettime(CLOCK_MONOTONIC, &start);
        fpsCounter++;
        return;
    }

    clock_gettime(CLOCK_MONOTONIC, &end);

    if ((end.tv_sec - start.tv_sec) >= FPS_DUMP_RATE)
    {
        rfbLog("Sent %d frames in %ds, fps: %d\n", fpsCounter, FPS_DUMP_RATE,
               fpsCounter / FPS_DUMP_RATE);
        fpsCounter = 0;
    }
    else
    {
        fpsCounter++;
    }
}
} // namespace ikvm
