#pragma once
/*
 * ****************************************************************************
 *
 * KVM Utilities
 * Filename : ikvm_utils.hpp
 *
 * @brief Implementation of various utilities
 *  used by different classes under ikvm namespace.
 *
 * Author: Amlana Bhuyan [amlanab@ami.com]
 *
 * ****************************************************************************
 */
#include <string.h>

#include <phosphor-logging/elog-errors.hpp>
#include <phosphor-logging/elog.hpp>
#include <phosphor-logging/log.hpp>
#include <sdbusplus/asio/object_server.hpp>
#include <sdbusplus/bus.hpp>
#include <sdbusplus/exception.hpp>
#include <sdbusplus/message.hpp>
#include <sdbusplus/server/interface.hpp>
#include <sdbusplus/server/object.hpp>
#include <xyz/openbmc_project/Common/File/error.hpp>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <variant>

/* @brief Implementation of IVTP extension
 *
 * Extension to the Remote Framebuffer (RFB) protocol by incorporating AMI’s
 * Intelligent Video Transfer Protocol (IVTP) to enhance communication
 * capabilities between the KVM server and clients (H5Viewer & JViewer
 *
 * Refer MegaRAC OneTree™ - RFB Extension - Intelligent Video Transfer Protocol
 * Design document for additional information
 */

/* Define macros for handling IVTP */
#define SERVER_CUT_TEXT 3
#define CLIENT_CUT_TEXT 6

constexpr uint32_t IVTP_HEADER_SIZE = 4;
constexpr uint32_t IVTP_NUMBER_SIZE = 2;
constexpr uint32_t IVTP_PAYLOAD_LENGTH_HOLDER_SIZE = 4;
constexpr uint32_t IVTP_STATUS_SIZE = 2;
constexpr uint32_t IVTP_MIN_SIZE = 12;
// Allow delayed IVTP client registration messages.
constexpr uint32_t IVTP_MAX_WAIT_CYCLES = 200;

#define IVTP_STOP_SESSION_IMMEDIATE 0x0008

/* Define macros for sending the error code as status */
#define STOP_SESSION_TIMED_OUT 0x0009
#define STOP_SESSION_IMMEDIATE 0x0002

const short IVTP_VALIDATE_VIDEO_SESSION = 0x0012;
const short IVTP_GET_WEB_TOKEN = 0x0015;
const short IVTP_SESSION_ACCEPTED = 0x0017;

struct IVTPMessage
{
    std::string header = "";    // 4-byte header
    uint16_t num = 0;           // Message number/type
    uint32_t payloadLength = 0; // Length of payload
    uint16_t status = 0;        // Status code
    std::string payload = "";   // Payload data
    bool valid = false;         // set true if the message is valid

    // Default constructor, added for completeness
    IVTPMessage() = default;
};

namespace ikvm
{
namespace fs = std::filesystem;
using namespace phosphor::logging;

extern const char* DBUS_PROPERTIES_INTERFACE;
/*@brief common objectpath for kvm dbus interface */
extern const std::string kvmObjPath;
extern const std::string videoRecObjPath;
/*@brief  well-known name for kvm service */
extern const std::string kvmServiceName;
/*@brief screenshot interface name */
extern const std::string scrnshotInterface;

/*@brief KVM Dbus Details */
extern const std::string videoRecInterface;
extern const std::string remoteStorageInterface;
extern const std::string prEventInterface;

/*@brief required parameter for BSOD monitor */
extern const std::string bsodObjPath;
extern const std::string bsodTarget;
extern const std::string bsodSennType;

/*@brief Screenshot flag for capturing screenshot*/
extern std::atomic<bool> scrnshotFlag;

/*@brief flag for Initiating the Server*/
extern std::atomic<bool> InitFlag;

/*@brief Screenshot store paths*/
extern const std::string bsodAsJpeg;
extern const std::string bsodDir;

/*@brief pointer to Screenshot interface */
extern std::shared_ptr<sdbusplus::asio::dbus_interface> kvmScrnshotIface;
/*@brief pointer to Video Record interface */
extern std::shared_ptr<sdbusplus::asio::dbus_interface> kvmScrnRecIface;

/*@brief set the time duration for session timeout*/
extern std::chrono::duration<uint64_t> timeoutValue;
#define DEFAULT_TIMEOUT_VALUE 86401

/*@brief session manager DBus- details*/
extern const std::string smgrService;
extern const std::string smgrKVMObjPath;
extern const std::string smgrWEBObjPath;
extern const std::string smgrKVMIface;
extern const std::string smgrWebIface;

/*@brief service manager DBus- details*/
extern const std::string serviceMgrService;
extern const std::string serviceMgrKvmObjPath;
extern const std::string serviceMgrIface;

using sessionInfo =
    std::tuple<uint8_t, std::string, std::string, uint8_t, uint8_t, uint8_t>;
using sessionRet = std::vector<sessionInfo>;
using propertyValue = std::variant<sessionRet>;
using RemoteConfigValue = std::variant<uint8_t, std::string, bool>;
using RemoteConfigProperties = std::map<std::string, RemoteConfigValue>;

using PropertyValue =
    std::variant<int, uint8_t, int16_t, int32_t, int64_t, uint16_t, uint32_t,
                 uint64_t, double, std::string, bool>;

using credentialVariant = std::variant<int32_t, sdbusplus::message::unix_fd>;

extern std::vector<uint8_t> activeSessionIDs;

/*@brief Host Power status D-Bus details*/
extern std::string pwrStatService;
extern std::string pwrStatObjPath;
extern const std::string pwrStatIface;

/*@brief KVM instance tracking*/
extern std::string videoDevicePath;
extern uint8_t kvmInstanceId; // 0 for kvm (video0), 1 for kvm1 (video1)

/*@brief Event Log D-Bus details */
extern const std::string eventLogService;
extern const std::string eventLogObjPath;
extern const std::string eventLogIface;

/* @brief Holds the Host Power status
 *
 * @param[value] "Off": The host is powered off
 * @param[value] "On": The host is powered on
 * @param[value] "Unknown": The host power state is unknown
 */
extern std::string hostPowerState;

/*@brief storing the KVM status */
extern bool isKvmDisabled;

/*@brief NO SIGNAL image stored Path */
extern const char* NO_SIGNAL_IMG_PATH;
/*@brief POWER OFF image stored Path */
extern const char* POWER_OFF_IMG_PATH;

/*@brief video Record flags */
extern std::atomic<bool> videoRecFlag;
extern std::atomic<bool> recThreadStatus;
extern const std::string recProcessDir;
extern const std::string screenRecPath;

/*@brief Video Remote Storage Config. */
extern uint8_t maxDumps;
extern uint8_t maxDuration;
extern uint8_t maxSize;
extern std::string serverIP;
extern std::string pathInServer;
extern std::string shareType;
extern std::string options;
extern bool recordToRemote;
extern bool active;

/*@brief 2700 specific Config. */
#ifdef IKVM_UT_VHUB_PATH_PREFIX
static constexpr const char* usbVirtualHubPath2700A0 = IKVM_UT_VHUB_PATH_PREFIX
    "/12011000.usb-vhub";
static constexpr const char* usbVirtualHubPath2700A1 = IKVM_UT_VHUB_PATH_PREFIX
    "/12060000.usb-vhub";
#else
static constexpr const char* usbVirtualHubPath2700A0 =
    "/sys/bus/platform/devices/12011000.usb-vhub";
static constexpr const char* usbVirtualHubPath2700A1 =
    "/sys/bus/platform/devices/12060000.usb-vhub";
#endif

static constexpr int NO_VALID_FRAME_COUNT_THRESHOLD = 2;
static constexpr int NO_VALID_FRAME_COUNT_RESET = 0;
extern bool isAst2700Platform;

sdbusplus::bus_t makeDbusBus();

void setUSBPowerSaveModeDbus(int status);
propertyValue getSessionManagerProperty(const std::string& interfaceName,
                                        const std::string& propertyName);
bool registerSessionDbus(uint8_t sessionId, const std::string& ipAddress,
                         const std::string& userName, uint8_t sessionType,
                         uint8_t privilege, uint8_t userId);
bool unregisterSessionDbus(uint8_t sessionId, uint8_t sessionType,
                           uint8_t reason);

#ifdef TEST
using SessionManagerPropertyHook =
    std::function<propertyValue(const std::string&, const std::string&)>;
using SessionRegisterHook =
    std::function<bool(uint8_t, const std::string&, const std::string&, uint8_t,
                       uint8_t, uint8_t)>;
using SessionUnregisterHook = std::function<bool(uint8_t, uint8_t, uint8_t)>;
using PowerSaveModeHook = std::function<void(int)>;
using PowerStateQueryHook = std::function<std::string()>;
using SessionTimeoutQueryHook = std::function<uint64_t()>;
using RemoteConfigQueryHook = std::function<RemoteConfigProperties()>;
using EventLogHook = std::function<void(const std::string&)>;
using UpdateRecStatusHook = std::function<bool(const std::string&)>;

extern SessionManagerPropertyHook testSessionManagerPropertyHook;
extern SessionRegisterHook testSessionRegisterHook;
extern SessionUnregisterHook testSessionUnregisterHook;
extern PowerSaveModeHook testPowerSaveModeHook;
extern PowerStateQueryHook testPowerStateQueryHook;
extern SessionTimeoutQueryHook testSessionTimeoutQueryHook;
extern RemoteConfigQueryHook testRemoteConfigQueryHook;
extern EventLogHook testEventLogHook;
extern UpdateRecStatusHook testUpdateRecStatusHook;
#endif

/*
 * ==========================================================
 * <<<<<<<<<<<<<<<<<< UTILITY METHODS >>>>>>>>>>>>>>>>>>>>>>
 * ==========================================================
 */

/* @brief Wrapper method for essential utility methods */
void createUtilities();
/*
 * @brief Create  directory in Persistent memory of BMC.
 * @param[in] path - path to new directory
 */
bool isDir(const std::string& path);

/*
 * @brief Detects KVM instance ID based on video device path and sets
 *        the appropriate chassis path for power monitoring.
 *        - /dev/video0 -> kvm (chassis1 for dual node)
 *        - /dev/video1 -> kvm1 (chassis2 for dual node)
 *
 * @param[in] videoPath - The video device path (e.g., /dev/video0)
 */
void detectKvmInstance(const std::string& videoPath);

/*
 * @brief Gets the initial value of hostPowerState from external service.
 */
void powerStatusInit();

/*
 * @brief Gets the updated session timeout value from external service..
 */
void sessionTimeout();

/*
 * @brief Gets Video Remote Storage latest Configurations
 */
void getRemoteConf();

/*
 * @brief Extracts the session ID from the session information string.
 *
 * @param[in] infoStr - The session information string.
 * @return The extracted session ID as an 8-bit unsigned integer.
 */
uint8_t extractSessionId(const std::string& infoStr);

/*
 * @brief Trims leading and trailing whitespace from a string.
 *
 * @param[in] s - The input string to be trimmed.
 * @return A new string with leading and trailing whitespace removed.
 */
std::string trim(const std::string& s);

/*
 * @brief Parses a key-value string into a map.
 *
 * @param[in] input - The input string containing key-value pairs.
 * @return A map where keys are strings and values are strings.
 */
std::map<std::string, std::string> parseKeyValueString(
    const std::string& input);

/*
 * @brief Creates an event log entry with the given message.
 *
 * @param[in] msg - The message to log.
 */
void eventLogSupport(const std::string& msg);

#ifdef NUVOTON_ENABLED
/*
 * @brief Encode an RGB565 framebuffer to a JPEG byte stream. Nuvoton delivers
 *        RGB565 (no hardware JPEG) but consumers (web BSOD page, record) need
 *        JPEG.
 *
 * @param[in]  rgb565  - width*height*2 bytes of RGB565 pixels
 * @param[in]  width   - frame width in pixels
 * @param[in]  height  - frame height in pixels
 * @param[out] jpegOut - receives the encoded JPEG bytes
 * @param[in]  quality - JPEG quality (1-100)
 * @return true on success
 */
bool rgb565ToJpeg(const uint8_t* rgb565, int width, int height,
                  std::vector<uint8_t>& jpegOut, int quality = 80);

/*
 * @brief Decode a JPEG file's bytes to an RGB565 buffer sized width*height,
 *        nearest-neighbor resampling if the JPEG's native size differs.
 *        Used to show the real POWER_OFF/NO_SIGNAL artwork on the Nuvoton
 *        live stream instead of a generic solid-color placeholder.
 *
 * @param[in]  jpeg     - encoded JPEG bytes
 * @param[in]  jpegSize - size of jpeg in bytes
 * @param[in]  width    - target frame width in pixels
 * @param[in]  height   - target frame height in pixels
 * @param[out] rgb565Out - receives width*height*2 bytes of RGB565 pixels
 * @return true on success
 */
bool jpegToRgb565(const uint8_t* jpeg, size_t jpegSize, int width, int height,
                  std::vector<uint8_t>& rgb565Out);
#endif // NUVOTON_ENABLED

} // namespace ikvm
