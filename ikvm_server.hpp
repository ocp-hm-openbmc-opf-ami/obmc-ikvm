#pragma once

#include "ami/include/ikvm_utils.hpp"
#include "ikvm_args.hpp"
#include "ikvm_input.hpp"
#include "ikvm_video.hpp"

#include <rfb/rfb.h>

#include <atomic>
#include <mutex>
#include <vector>

#define DEFAULT_SID 0         // Default Session ID
#define DEFAULT_IP "~"        // Loopback IP address
#define USER_NAME "local"     // Default user
#define KVM 0                 // KVM session type
#define PRIV_LEVEL_ADMIN 0x04 // Privilege level for admin
#define KVM_DEFAULT_USER_ID 0 // Default user ID
#define LOGOUT 1              // Reason for session unregister
#define MOUNTING_METHOD ""    // Empty mounting method

namespace ikvm
{
/*
 * @class Server
 * @brief Manages the RFB server connection and updates
 */
class Server
{
  public:
    /*
     * @struct ClientData
     * @brief Store necessary data for each connected RFB client
     */
    struct ClientData
    {
        /*
         * @brief Constructs ClientData object
         *
         * @param[in] s - Number of frames to skip when client connects
         * @param[in] i - Pointer to Input object
         */

        enum class ClientType
        {
            UNKNOWN = 0,
            H5Viewer,
            JViewer,
            VNC,
        };
        ClientData(int s, Input* i) : skipFrame(s), input(i), last_crc{-1}
        {
            needUpdate = false;
            lastActivityTime = std::chrono::steady_clock::now();
            sessionId = DEFAULT_SID;
            isNewSession = false;
            webSessionId = DEFAULT_SID;
            clientType = ClientType::UNKNOWN;
            clientInfo =
                std::make_tuple(DEFAULT_SID, DEFAULT_IP, USER_NAME, KVM,
                                PRIV_LEVEL_ADMIN, KVM_DEFAULT_USER_ID);
            clientInfoReceived = false;
            ivtpWaitCycles = 0;
            desktopName = nullptr;
        }
        ~ClientData() = default;
        ClientData(const ClientData&) = default;
        ClientData& operator=(const ClientData&) = default;
        ClientData(ClientData&&) = default;
        ClientData& operator=(ClientData&&) = default;

        int skipFrame;
        Input* input;
        bool needUpdate;
        int64_t last_crc;
        uint8_t sessionId;
        bool isNewSession;
        uint8_t webSessionId;
        ClientType clientType;
        sessionInfo clientInfo;
        bool clientInfoReceived;
        uint32_t ivtpWaitCycles;
        const char* desktopName;

        /* @brief Getting last activity time based on key and pointer event */
        std::chrono::time_point<std::chrono::steady_clock> lastActivityTime;
    };

    /*
     * @brief Constructs Server object
     *
     * @param[in] args - Reference to Args object
     * @param[in] i    - Reference to Input object
     * @param[in] v    - Reference to Video object
     */
    Server(const Args& args, Input& i, Video& v);
    ~Server();
    Server(const Server&) = default;
    Server& operator=(const Server&) = default;
    Server(Server&&) = default;
    Server& operator=(Server&&) = default;

#ifdef TEST
    Server(Input& testInput, Video& testVideo) :
        kvmFullPrivSession(false), pendingResize(false), frameCounter(0),
        numClients(0), processTime(0), server(nullptr), input(testInput),
        video(testVideo), calcFrameCRC(false)
    {}
#endif

    /* @brief Resizes the RFB framebuffer */
    void resize();
    /* @brief Executes any pending RFB updates and client input */
    void run();
    /* @brief Sends pending video frame to clients */
    void sendFrame();

    /*
     * @brief Indicates whether or not video data is desired
     *
     * @return Boolean to indicate whether any clients need a video frame
     */
    inline bool wantsFrame() const
    {
        return server->clientHead;
    }
    /*
     * @brief Get the Video object
     *
     * @return Reference to the Video object
     */
    inline const Video& getVideo() const
    {
        return video;
    }

    void checkClientFormat();
#ifdef NUVOTON_ENABLED
    // Restart the full-frame phase so clients resync after frames were taken
    // by another consumer (e.g. a screenshot).
    inline void requestFullFrames()
    {
        captureModeCounter = COMPLETE_FRAME_COUNT;
    }
#endif
    void dumpFps();

#ifdef TEST
    rfbScreenInfoPtr getScreenInfoPtr() const
    {
        return server;
    }
    void setTestFrameCounter(int fc)
    {
        frameCounter = fc;
    }
    static std::vector<unsigned char> testCreateIVTPStopSessionPacket(
        unsigned short stopReason, unsigned short status)
    {
        return createIVTPStopSessionPacket(stopReason, status);
    }
    static IVTPMessage testParseIvtpBuffer(const char* buffer,
                                           uint32_t totalLength)
    {
        return parseIvtpBuffer(buffer, totalLength);
    }
    static void testHandleKVMServiceDisabled(rfbScreenInfoPtr rfbScreen)
    {
        handleKVMServiceDisabled(rfbScreen);
    }
    static void testSessionRegister(rfbClientPtr cl)
    {
        sessionRegister(cl);
    }
#endif

  private:
    /*
     * @brief Handler for a client frame update message
     *
     * @param[in] cl - Handle to the client object
     * @param[in] furMsg - Pointer of the FUR message
     */
    static void clientFramebufferUpdateRequest(
        rfbClientPtr cl, rfbFramebufferUpdateRequestMsg* furMsg);

    /*
     * @brief Handler for Client cut text message
     *
     * @param[in] cl - Handle to the client object
     * @param[in] text - CCT(ClientCutText) message
     * @param[in] length - Length of the CCT message
     */
    static void clientCutTextMsgHandler(rfbClientPtr cl, const char* text,
                                        uint32_t length);

    /*
     * @brief Parser for IVTP Message.
     *
     * @param[in] buffer - Pointer to the buffer containing the IVTP message
     * @param[in] totalLength - Total length of the IVTP message
     *
     * @return Parsed IVTPMessage object
     */
    static IVTPMessage parseIvtpBuffer(const char* buffer,
                                       uint32_t totalLength);

    /*
     * @brief Handler for a client disconnecting
     *
     * @param[in] cl - Handle to the client object
     */
    static void clientGone(rfbClientPtr cl);
    /*
     * @brief Handler for client connecting
     *
     * @param[in] cl - Handle to the client object
     */
    static enum rfbNewClientAction newClient(rfbClientPtr cl);

    /* @brief Performs the resize operation on the framebuffer */
    void doResize();

    /*
     * @brief Updates USB Power Save Mode Status. (AMI Extension)
     *
     * @param[in] status 0 for disable 1 for enable
     */
    static void updatePowerSaveMode(int status);

    /*
     * @brief Handle the KVM service disabled scenario by sending the
     * appropriate disconnect message.
     *
     * @param[in] rfbScreen Pointer to the screen info structure for handling
     * all connected clients.
     */
    static void handleKVMServiceDisabled(rfbScreenInfoPtr rfbScreen);

    /*
     * @brief Send a disconnect message to all connected clients in IVTP format.
     *
     * @param[in] rfbScreen  Pointer to the screen info structure containing
     * client information.
     * @param[in] stopReason Reason code for stopping the session (e.g., service
     * disabled, timeout, etc.).
     * @param[in] status     Status code providing additional context for the
     * stop (e.g., success, failure, etc.).
     */
    static void sendDisconnectMessageToClients(rfbScreenInfoPtr rfbScreen,
                                               unsigned short stopReason,
                                               unsigned short status);

    /*
     * @brief Send an IVTP message wrapped in a ServerCutText message to a
     * specific client.
     *
     * @param[in] client     Pointer to the client structure to which the
     * message is sent.
     * @param[in] ivtpPacket Pointer to the IVTP packet to be sent.
     * @param[in] ivtpLength Length of the IVTP packet.
     */
    static void sendIVTPMessageToClient(rfbClientPtr client,
                                        const unsigned char* ivtpPacket,
                                        unsigned int ivtpLength);

    /*
     * @brief Create an IVTP packet for session stop.
     *
     * @param[in] stopReason Reason code for stopping the session (e.g., service
     * disabled, timeout, etc.).
     * @param[in] status     Status code providing additional context for the
     * stop (e.g., success, failure, etc.).
     *
     * @return A vector containing the IVTP packet.
     */
    static std::vector<unsigned char> createIVTPStopSessionPacket(
        unsigned short stopReason, unsigned short status);

    /* @brief Disconnect the client if there is no activity from client side,
     * Once the timeSinceLastActive surpasses the timeout value.
     *
     * @param[in] cl - Handle to the client object
     */
    static void sessionTimeOut(rfbClientPtr cl);

    /* @brief Register Client to session Manger Service,
     * based on the information provided by the client
     *
     * @param[in] cl - Handle to the client object
     */
    static void sessionRegister(rfbClientPtr cl);

    /// @brief Denotes KVM permission status. true if full permission session
    /// already exist. false otherwise.
    bool kvmFullPrivSession = false;
    /* @brief Boolean to indicate if a resize operation is on-going */
    bool pendingResize;
    /* @brief Number of frames handled since a client connected */
    int frameCounter;
    /* @brief Number of connected clients */
    unsigned int numClients;
    /* @brief Microseconds to process RFB events every frame */
    long int processTime;
    /* @brief Handle to the RFB server object */
    rfbScreenInfoPtr server;
    /* @brief Reference to the Input object */
    Input& input;
    /* @brief Reference to the Video object */
    Video& video;
    /* @brief Default framebuffer storage */
    std::vector<char> framebuffer;
#ifdef NUVOTON_ENABLED
    /* @brief Staging framebuffer for lock-minimized RGB565 updates */
    std::vector<char> framebufferStaging;
    /* @brief Guards framebuffer/screen dimensions against concurrent
     * resize (video thread) vs RFB client processing (server thread).
     * Nuvoton-only: its RGB565 path relies on libvncserver's generic
     * auto-send mechanism, which raced against buffer reallocation; the
     * AST/JPEG path sends synchronously per-client and isn't exposed to
     * that race. */
    std::mutex frameBufferMutex;
    /* @brief Solid-color frame sent while there is no video signal */
    std::vector<char> placeholderFrame;
#endif
    /* @brief Identical frames detection */
    bool calcFrameCRC;
    /* @brief Cursor bitmap width */
    static constexpr int cursorWidth = 20;
    /* @brief Cursor bitmap height */
    static constexpr int cursorHeight = 20;
    /* @brief Cursor bitmap */
    static constexpr char cursor[] =
        "                    "
        " x                  "
        " xx                 "
        " xxx                "
        " xxxx               "
        " xxxxx              "
        " xxxxxx             "
        " xxxxxxx            "
        " xxxxxxxx           "
        " xxxxxxxxx          "
        " xxxxxxxxxx         "
        " xxxxxxxxxxx        "
        " xxxxxxx            "
        " xxxxxxx            "
        " xxx  xxx           "
        " xx   xxx           "
        " x     xxx          "
        "       xxx          "
        "        x           "
        "                    ";
    /* @brief Cursor bitmap mask */
    static constexpr char cursorMask[] =
        " o                  "
        "oxo                 "
        "oxxo                "
        "oxxxo               "
        "oxxxxo              "
        "oxxxxxo             "
        "oxxxxxxo            "
        "oxxxxxxxo           "
        "oxxxxxxxxo          "
        "oxxxxxxxxxo         "
        "oxxxxxxxxxxo        "
        "oxxxxxxxxxxxo       "
        "oxxxxxxxoooo        "
        "oxxxxxxxo           "
        "oxxxooxxxo          "
        "oxxo oxxxo          "
        "oxo   oxxxo         "
        " o    oxxxo         "
        "       oxo          "
        "        o           ";
#ifdef NUVOTON_ENABLED
    static constexpr int COMPLETE_FRAME_COUNT = 5;
    // Written on newClient (serverThread) and read/decremented in sendFrame
    // (statusUpdateThread); atomic guards that cross-thread access.
    std::atomic<int> captureModeCounter;
#endif
    /* Dump FPS every 10 seconds */
    static constexpr int FPS_DUMP_RATE = 10;
    unsigned int fpsCounter;
    timespec start;

    rfbBool rfbSendCompressedDataHextile(rfbClientPtr cl, char* buf,
                                         int compressedLen);

    void rfbNuInitRfbFormat(rfbScreenInfoPtr screen);
    void rfbNuNewFramebuffer(rfbScreenInfoPtr screen, char* framebuffer,
                             int width, int height, int bitsPerSample,
                             int samplesPerPixel, int bytesPerPixel);
};

} // namespace ikvm
