/*
 * ****************************************************************************
 *
 * KVM Utilities
 * Filename : ikvm_utils.cpp
 *
 * @brief Implementation of various utilities
 *  used by different classes under ikvm namespace.
 *
 * Author: Amlana Bhuyan [amlanab@ami.com]
 *
 * ****************************************************************************
 */
#include "ami/include/ikvm_utils.hpp"

#include <chrono>
#include <thread>

#ifdef NUVOTON_ENABLED
#include <jpeglib.h>

#include <csetjmp>
#include <cstdlib>
#endif

namespace ikvm
{
const char* DBUS_PROPERTIES_INTERFACE = "org.freedesktop.DBus.Properties";

std::atomic<bool> scrnshotFlag{false};
std::atomic<bool> InitFlag{true};

std::string kvmObjPath = "/xyz/openbmc_project/Kvm";
std::string kvmServiceName = "xyz.openbmc_project.Kvm";
std::string videoRecObjPath = "/xyz/openbmc_project/Kvm/VideoRecord";

std::string scrnshotInterface = "xyz.openbmc_project.Kvm.Screenshot";
std::string videoRecInterface = "xyz.openbmc_project.Kvm.VideoRecord";
std::string remoteStorageInterface = "xyz.openbmc_project.Kvm.VideoRecord";

std::string scrnRecTriggInterface =
    "xyz.openbmc_project.Kvm.VideoRecord.TriggerSettings";
std::string scrnRecRmtStoreInterface =
    "xyz.openbmc_project.Kvm.VideoRecord.RemoteStorage";
std::string scrnRecPreEvntInterface =
    "xyz.openbmc_project.Kvm.VideoRecord.PreEventRecording";

const std::string bsodObjPath = "/xyz/openbmc_project/sensors/os/";
const std::string bsodTarget = "/xyz/openbmc_project/sensors/os";
const std::string bsodSennType = "xyz.openbmc_project.Sensor.State";

std::string bsodAsJpeg = "/etc/bsod/screenShotBSOD.jpeg";
std::string bsodDir = "/etc/bsod";

std::shared_ptr<sdbusplus::asio::dbus_interface> kvmScrnshotIface = nullptr;
std::shared_ptr<sdbusplus::asio::dbus_interface> kvmScrnRecIface = nullptr;

std::chrono::duration<uint64_t> timeoutValue =
    std::chrono::seconds(DEFAULT_TIMEOUT_VALUE);
const std::string smgrService = "xyz.openbmc_project.SessionManager";
const std::string smgrKVMObjPath = "/xyz/openbmc_project/SessionManager/kvm";
const std::string smgrWEBObjPath = "/xyz/openbmc_project/SessionManager/web";
const std::string smgrKVMIface =
    "xyz.openbmc_project.SessionManager.KvmSessionInfo";
const std::string smgrWebIface =
    "xyz.openbmc_project.SessionManager.WebSessionInfo";

const std::string serviceMgrService =
    "xyz.openbmc_project.Control.Service.Manager";
std::string serviceMgrKvmObjPath =
    "/xyz/openbmc_project/control/service/start_2dipkvm";
const std::string serviceMgrIface =
    "xyz.openbmc_project.Control.Service.Attributes";

std::vector<uint8_t> activeSessionIDs;

std::string pwrStatService = "xyz.openbmc_project.State.Chassis";
std::string pwrStatObjPath = "/xyz/openbmc_project/state/chassis0";
const std::string pwrStatIface = "xyz.openbmc_project.State.Chassis";
std::string hostPowerState = "Unknown";

std::string videoDevicePath = "/dev/video0"; // Default to video0
uint8_t kvmInstanceId = 0; // 0 for kvm (video0), 1 for kvm1 (video1)

const std::string eventLogService = "xyz.openbmc_project.Logging";
const std::string eventLogObjPath = "/xyz/openbmc_project/logging";
const std::string eventLogIface = "xyz.openbmc_project.Logging.Create";
const std::string eventlogServerity =
    "xyz.openbmc_project.Logging.Entry.Level.Informational";

bool isKvmDisabled = false;

const char* NO_SIGNAL_IMG_PATH = "/etc/NO_SIGNAL.jpg";
const char* POWER_OFF_IMG_PATH = "/etc/POWER_OFF.jpg";

std::atomic<bool> videoRecFlag{false};
std::atomic<bool> recThreadStatus{false};
const std::string recProcessDir = "/tmp/video";
const std::string screenRecPath = "/tmp/video/video.dat";

uint8_t maxDumps = 1;
uint8_t maxDuration = 1;
uint8_t maxSize = 1;
std::string serverIP = "";
std::string pathInServer = "";
std::string shareType = "nfs";
std::string options = "";
bool recordToRemote = false;
bool active = false;

bool isAst2700Platform = false;

#ifdef TEST
SessionManagerPropertyHook testSessionManagerPropertyHook;
SessionRegisterHook testSessionRegisterHook;
SessionUnregisterHook testSessionUnregisterHook;
PowerSaveModeHook testPowerSaveModeHook;
PowerStateQueryHook testPowerStateQueryHook;
SessionTimeoutQueryHook testSessionTimeoutQueryHook;
RemoteConfigQueryHook testRemoteConfigQueryHook;
EventLogHook testEventLogHook;
UpdateRecStatusHook testUpdateRecStatusHook;
#endif

namespace
{
void applyHostPowerState(const std::string& powerState)
{
    if (powerState.find("Off") != std::string::npos)
    {
        hostPowerState = "Off";
    }
    else if (powerState.find("On") != std::string::npos)
    {
        hostPowerState = "On";
    }
    else
    {
        hostPowerState = "Unknown";
    }
}

void applyRemoteConfig(const RemoteConfigProperties& properties)
{
    for (const auto& [key, value] : properties)
    {
        if (key == "Active")
        {
            if (auto config = std::get_if<bool>(&value))
            {
                active = *config;
            }
        }
        else if (key == "MaxDumps")
        {
            if (auto config = std::get_if<uint8_t>(&value))
            {
                maxDumps = *config;
            }
        }
        else if (key == "MaxDuration")
        {
            if (auto config = std::get_if<uint8_t>(&value))
            {
                maxDuration = *config;
            }
        }
        else if (key == "MaxSize")
        {
            if (auto config = std::get_if<uint8_t>(&value))
            {
                maxSize = *config;
            }
        }
        else if (key == "PathInServer")
        {
            if (auto config = std::get_if<std::string>(&value))
            {
                pathInServer = *config;
            }
        }
        else if (key == "RecordToRemote")
        {
            if (auto config = std::get_if<bool>(&value))
            {
                recordToRemote = *config;
            }
        }
        else if (key == "ServerIP")
        {
            if (auto config = std::get_if<std::string>(&value))
            {
                serverIP = *config;
            }
        }
        else if (key == "ShareType")
        {
            if (auto config = std::get_if<std::string>(&value))
            {
                shareType = *config;
            }
        }
        else
        {
            log<level::DEBUG>("Unknown data...");
        }
    }
}
} // namespace

#ifdef TEST
sdbusplus::bus_t makeDbusBus()
{
    return sdbusplus::bus::new_default_user();
}
#else
sdbusplus::bus_t makeDbusBus()
{
    return sdbusplus::bus::new_default_system();
}
#endif

void setUSBPowerSaveModeDbus(int status)
{
#ifdef TEST
    if (testPowerSaveModeHook)
    {
        testPowerSaveModeHook(status);
        return;
    }
#endif
    auto bus = makeDbusBus();
    auto methodCall = bus.new_method_call(
        "xyz.openbmc_project.Settings", "/xyz/openbmc_project/logging/settings",
        "xyz.openbmc_project.USB", "SetUSBPowerSaveMode");
    methodCall.append(status);
    bus.call(methodCall);
}

propertyValue getSessionManagerProperty(const std::string& interfaceName,
                                        const std::string& propertyName)
{
#ifdef TEST
    if (testSessionManagerPropertyHook)
    {
        return testSessionManagerPropertyHook(interfaceName, propertyName);
    }
#endif
    const std::string& objectPath =
        interfaceName == smgrWebIface ? smgrWEBObjPath : smgrKVMObjPath;
    auto bus = makeDbusBus();
    auto msg = bus.new_method_call(smgrService.c_str(), objectPath.c_str(),
                                   DBUS_PROPERTIES_INTERFACE, "Get");
    msg.append(interfaceName.c_str(), propertyName.c_str());

    auto reply = bus.call(msg);
    propertyValue propertyVal;
    reply.read(propertyVal);
    return propertyVal;
}

bool registerSessionDbus(uint8_t sessionId, const std::string& ipAddress,
                         const std::string& userName, uint8_t sessionType,
                         uint8_t privilege, uint8_t userId)
{
#ifdef TEST
    if (testSessionRegisterHook)
    {
        return testSessionRegisterHook(sessionId, ipAddress, userName,
                                       sessionType, privilege, userId);
    }
#endif
    auto bus = makeDbusBus();
    auto msg = bus.new_method_call(smgrService.c_str(), smgrKVMObjPath.c_str(),
                                   smgrKVMIface.c_str(), "KvmSessionRegister");
    msg.append(sessionId, ipAddress, userName, sessionType, privilege, userId);

    auto reply = bus.call(msg);
    bool status = false;
    reply.read(status);
    return status;
}

bool unregisterSessionDbus(uint8_t sessionId, uint8_t sessionType,
                           uint8_t reason)
{
#ifdef TEST
    if (testSessionUnregisterHook)
    {
        return testSessionUnregisterHook(sessionId, sessionType, reason);
    }
#endif
    auto bus = makeDbusBus();
    auto msg =
        bus.new_method_call(smgrService.c_str(), smgrKVMObjPath.c_str(),
                            smgrKVMIface.c_str(), "KvmSessionUnregister");
    msg.append(sessionId, sessionType, reason);

    auto reply = bus.call(msg);
    bool status = false;
    reply.read(status);
    return status;
}

/*
 * ===============================================================
 *  <<<<<<<<<<<<<<< UTILITY METHOD DEFINATIONS >>>>>>>>>>>>>>>>>>
 * ===============================================================
 */

void detectKvmInstance(const std::string& videoPath)
{
    videoDevicePath = videoPath;

    const std::string suffix = (videoPath == "/dev/video1") ? "1" : "";
    const std::string baseObjPath = "/xyz/openbmc_project/Kvm" + suffix;
    const std::string baseInterface = "xyz.openbmc_project.Kvm" + suffix;

    kvmObjPath = baseObjPath;
    kvmServiceName = baseInterface;
    videoRecObjPath = baseObjPath + "/VideoRecord";

    scrnshotInterface = baseInterface + ".Screenshot";
    videoRecInterface = baseInterface + ".VideoRecord";
    remoteStorageInterface = baseInterface + ".VideoRecord";
    scrnRecTriggInterface = baseInterface + ".VideoRecord.TriggerSettings";
    scrnRecRmtStoreInterface = baseInterface + ".VideoRecord.RemoteStorage";
    scrnRecPreEvntInterface = baseInterface + ".VideoRecord.PreEventRecording";

    bsodDir = "/etc/bsod" + suffix;
    bsodAsJpeg = bsodDir + "/screenShotBSOD.jpeg";
    // Service manager object path differs per instance
    serviceMgrKvmObjPath =
        "/xyz/openbmc_project/control/service/start_2dipkvm" + suffix;

#ifdef MULTI_HOST_DEFAULT_MODE
    // Dual-node: try chassis1/chassis2, fallback to chassis0
    if (videoPath == "/dev/video1")
    {
        kvmInstanceId = 1;
        pwrStatService = "xyz.openbmc_project.State.Chassis2";
        pwrStatObjPath = "/xyz/openbmc_project/state/chassis2";
    }
    else
    {
        kvmInstanceId = 0;
        pwrStatService = "xyz.openbmc_project.State.Chassis1";
        pwrStatObjPath = "/xyz/openbmc_project/state/chassis1";
    }
#else
    // Single-node
    kvmInstanceId = 0;
    pwrStatService = "xyz.openbmc_project.State.Chassis";
    pwrStatObjPath = "/xyz/openbmc_project/state/chassis0";
#endif
}

void createUtilities()
{
    isDir(bsodDir);
    isDir(recProcessDir);
    powerStatusInit();
    sessionTimeout();
}

bool isDir(const std::string& path)
{
    try
    {
        if (!(fs::is_directory(path.c_str())))
        {
            fs::create_directories(path.c_str());
        }
    }
    catch (const std::exception& e)
    {
        log<level::ERR>("Failed to create folder", entry("ERROR=%s", e.what()));
        return false;
    }
    return true;
}

void powerStatusInit()
{
    // Retry up to 5 times with 1 second delays to wait for chassis service
    // to start
    const int maxRetries = 5;
#ifdef MULTI_HOST_DEFAULT_MODE
    bool fallbackAttempted = false;
#endif

    for (int retry = 0; retry < maxRetries; retry++)
    {
        if (retry > 0)
        {
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }

        try
        {
#ifdef TEST
            if (testPowerStateQueryHook)
            {
                applyHostPowerState(testPowerStateQueryHook());
                return;
            }
#endif
            auto busPowerStat = makeDbusBus();
            auto msgPowerStat = busPowerStat.new_method_call(
                pwrStatService.c_str(), pwrStatObjPath.c_str(),
                DBUS_PROPERTIES_INTERFACE, "Get");
            msgPowerStat.append(pwrStatIface.c_str(), "CurrentPowerState");

            auto reply = busPowerStat.call(msgPowerStat);
            std::variant<std::string> powerStr;
            reply.read(powerStr);

            if (auto pws = std::get_if<std::string>(&powerStr))
            {
                applyHostPowerState(*pws);

                log<level::DEBUG>("Power state initialized",
                                  entry("STATE=%s", hostPowerState.c_str()),
                                  entry("PATH=%s", pwrStatObjPath.c_str()));
                return; // Successfully got power state
            }
        }
        catch (const sdbusplus::exception::SdBusError& e)
        {
#ifdef MULTI_HOST_DEFAULT_MODE
            // On first failure, try chassis0 fallback once
            if (!fallbackAttempted &&
                (pwrStatObjPath == "/xyz/openbmc_project/state/chassis1" ||
                 pwrStatObjPath == "/xyz/openbmc_project/state/chassis2"))
            {
                pwrStatService = "xyz.openbmc_project.State.Chassis";
                pwrStatObjPath = "/xyz/openbmc_project/state/chassis0";
                fallbackAttempted = true;
                retry = -1; // Reset retry counter for chassis0
                continue;
            }
#endif
        }
    }

    // Failed to get power state after all retries
    hostPowerState = "Unknown";
    log<level::ERR>("Failed to get power state after retries");
}

void sessionTimeout()
{
    try
    {
#ifdef TEST
        if (testSessionTimeoutQueryHook)
        {
            timeoutValue = std::chrono::seconds(testSessionTimeoutQueryHook());
            return;
        }
#endif
        auto busSessTimoutValue = makeDbusBus();
        auto msgSessTimoutValue = busSessTimoutValue.new_method_call(
            serviceMgrService.c_str(), serviceMgrKvmObjPath.c_str(),
            DBUS_PROPERTIES_INTERFACE, "Get");
        msgSessTimoutValue.append(serviceMgrIface.c_str(), "SessionTimeOut");

        auto reply = busSessTimoutValue.call(msgSessTimoutValue);

        if (reply.is_method_error())
        {
            log<level::ERR>("D-Bus method call error.");
            return;
        }

        // Extract the value from the reply
        std::variant<uint64_t> sessionTimeoutValue;
        reply.read(sessionTimeoutValue);

        uint64_t timeoutSeconds = std::get<uint64_t>(sessionTimeoutValue);
        timeoutValue = std::chrono::seconds(timeoutSeconds);
    }

    catch (const sdbusplus::exception::SdBusError& e)
    {
        log<level::ERR>("D-Bus call Failed", entry("ERROR=%s", e.what()));
        return;
    }

    catch (const std::exception& e)
    {
        log<level::ERR>("Error handling for session timeout",
                        entry("ERROR=%s", e.what()));
        return;
    }
}

void getRemoteConf()
{
    try
    {
#ifdef TEST
        if (testRemoteConfigQueryHook)
        {
            applyRemoteConfig(testRemoteConfigQueryHook());
            return;
        }
#endif
        auto busRemotConf = makeDbusBus();
        auto msgRemoteConf = busRemotConf.new_method_call(
            kvmServiceName.c_str(), videoRecObjPath.c_str(),
            DBUS_PROPERTIES_INTERFACE, "GetAll");

        msgRemoteConf.append(scrnRecRmtStoreInterface.c_str());

        auto reply = busRemotConf.call(msgRemoteConf);

        if (reply.is_method_error())
        {
            log<level::ERR>("D-Bus method call error.");
            return;
        }

        // Parse the returned dictionary of properties yyysssv
        RemoteConfigProperties properties;
        reply.read(properties);

        applyRemoteConfig(properties);
    }
    catch (const sdbusplus::exception::SdBusError& e)
    {
        log<level::ERR>(" D-Bus call Failed", entry("ERROR=%s", e.what()));
        maxDuration = 1;
        maxSize = 1;
        serverIP = "";
        pathInServer = "";
        shareType = "";
        recordToRemote = false;
        active = false;
        return;
    }
    catch (const std::exception& e)
    {
        log<level::ERR>("Error in fetching video remote Storage config.",
                        entry("ERROR=%s", e.what()));
        return;
    }
}

uint8_t extractSessionId(const std::string& infoStr)
{
    try
    {
        static const std::regex sessionPattern(R"(session_(\d+))");
        std::smatch match;

        if (!std::regex_search(infoStr, match, sessionPattern))
        {
            throw std::invalid_argument(
                "Expected format 'session_N' not found.");
        }

        int sessionId = std::stoi(match[1].str());
        if (sessionId < 0 || sessionId > 255)
            throw std::out_of_range("Session ID must be in range 0-255.");

        return static_cast<uint8_t>(sessionId);
    }
    catch (const std::exception& e)
    {
        log<level::ERR>("extractSessionId exception",
                        entry("ERROR=%s", e.what()));
        return 0; // Return default session ID on error
    }
}

inline std::string trim(const std::string& s)
{
    auto start = s.find_first_not_of(" \t");
    auto end = s.find_last_not_of(" \t");
    return (start == std::string::npos) ? "" : s.substr(start, end - start + 1);
}

// Parse "key=value ,key2=value2" into a map
std::map<std::string, std::string> parseKeyValueString(const std::string& input)
{
    std::map<std::string, std::string> result;
    std::istringstream ss(input);
    std::string pair;
    while (std::getline(ss, pair, ','))
    {
        auto eq = pair.find('=');
        if (eq != std::string::npos)
        {
            std::string key = trim(pair.substr(0, eq));
            std::string value = trim(pair.substr(eq + 1));
            result[key] = value;
        }
    }
    return result;
}

void eventLogSupport(const std::string& msg)
{
    try
    {
#ifdef TEST
        if (testEventLogHook)
        {
            testEventLogHook(msg);
            return;
        }
#endif
        auto bus = makeDbusBus();
        sdbusplus::message::message m = bus.new_method_call(
            eventLogService.c_str(), eventLogObjPath.c_str(),
            eventLogIface.c_str(), "Create");
        m.append(msg, eventlogServerity.c_str(),
                 std::map<std::string, std::string>());
        bus.call(m);
    }
    catch (const sdbusplus::exception::SdBusError& e)
    {
        log<level::ERR>("D-Bus call Failed", entry("ERROR=%s", e.what()));
    }
    catch (const std::exception& e)
    {
        log<level::ERR>("Error in Event Log support",
                        entry("ERROR=%s", e.what()));
    }
}

#ifdef NUVOTON_ENABLED
namespace
{
// setjmp target so a fatal libjpeg error returns false instead of exit().
struct JpegErrorMgr
{
    struct jpeg_error_mgr pub;
    jmp_buf setjmpBuffer;
};

void jpegErrorExit(j_common_ptr cinfo)
{
    JpegErrorMgr* err = reinterpret_cast<JpegErrorMgr*>(cinfo->err);
    longjmp(err->setjmpBuffer, 1);
}
} // namespace

bool rgb565ToJpeg(const uint8_t* rgb565, int width, int height,
                  std::vector<uint8_t>& jpegOut, int quality)
{
    if (!rgb565 || width <= 0 || height <= 0)
    {
        return false;
    }

    jpeg_compress_struct cinfo;
    JpegErrorMgr jerr;
    unsigned char* outBuffer = nullptr;
    unsigned long outSize = 0;
    // Raw buffer (not std::vector): a libjpeg longjmp can't skip a C++
    // destructor, so this is freed explicitly on every path.
    JSAMPLE* row = nullptr;

    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = jpegErrorExit;

    if (setjmp(jerr.setjmpBuffer))
    {
        // Reached on any fatal libjpeg error.
        jpeg_destroy_compress(&cinfo);
        free(row);
        free(outBuffer);
        return false;
    }

    jpeg_create_compress(&cinfo);
    jpeg_mem_dest(&cinfo, &outBuffer, &outSize);

    cinfo.image_width = static_cast<JDIMENSION>(width);
    cinfo.image_height = static_cast<JDIMENSION>(height);
    cinfo.input_components = 3;
    cinfo.in_color_space = JCS_RGB;

    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, quality, TRUE);
    jpeg_start_compress(&cinfo, TRUE);

    row = static_cast<JSAMPLE*>(malloc(static_cast<size_t>(width) * 3));
    if (!row)
    {
        jpeg_destroy_compress(&cinfo);
        free(outBuffer);
        return false;
    }

    // Expand each RGB565 scanline to RGB888 on the fly for libjpeg.
    const uint16_t* src = reinterpret_cast<const uint16_t*>(rgb565);
    while (cinfo.next_scanline < cinfo.image_height)
    {
        const uint16_t* line = src + static_cast<size_t>(cinfo.next_scanline) *
                                         static_cast<size_t>(width);
        for (int x = 0; x < width; ++x)
        {
            uint16_t px = line[x];
            uint8_t r5 = static_cast<uint8_t>((px >> 11) & 0x1F);
            uint8_t g6 = static_cast<uint8_t>((px >> 5) & 0x3F);
            uint8_t b5 = static_cast<uint8_t>(px & 0x1F);
            row[x * 3 + 0] = static_cast<JSAMPLE>((r5 << 3) | (r5 >> 2));
            row[x * 3 + 1] = static_cast<JSAMPLE>((g6 << 2) | (g6 >> 4));
            row[x * 3 + 2] = static_cast<JSAMPLE>((b5 << 3) | (b5 >> 2));
        }
        jpeg_write_scanlines(&cinfo, &row, 1);
    }

    jpeg_finish_compress(&cinfo);

    bool ok = (outBuffer != nullptr && outSize > 0);
    if (ok)
    {
        jpegOut.assign(outBuffer, outBuffer + outSize);
    }

    jpeg_destroy_compress(&cinfo);
    free(row);
    free(outBuffer);
    return ok;
}

bool jpegToRgb565(const uint8_t* jpeg, size_t jpegSize, int width, int height,
                  std::vector<uint8_t>& rgb565Out)
{
    if (!jpeg || jpegSize == 0 || width <= 0 || height <= 0)
    {
        return false;
    }

    jpeg_decompress_struct cinfo;
    JpegErrorMgr jerr;
    // Raw buffer (not std::vector): a libjpeg longjmp can't skip a C++
    // destructor, so this is freed explicitly on every path.
    JSAMPLE* row = nullptr;
    std::vector<uint8_t> rgb888; // native-size decode, resampled below

    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = jpegErrorExit;

    if (setjmp(jerr.setjmpBuffer))
    {
        // Reached on any fatal libjpeg error.
        jpeg_destroy_decompress(&cinfo);
        free(row);
        return false;
    }

    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, jpeg, static_cast<unsigned long>(jpegSize));

    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK)
    {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }

    cinfo.out_color_space = JCS_RGB;
    jpeg_start_decompress(&cinfo);

    int srcWidth = static_cast<int>(cinfo.output_width);
    int srcHeight = static_cast<int>(cinfo.output_height);
    if (srcWidth <= 0 || srcHeight <= 0 || cinfo.output_components != 3)
    {
        jpeg_abort_decompress(&cinfo);
        jpeg_destroy_decompress(&cinfo);
        return false;
    }

    row = static_cast<JSAMPLE*>(malloc(static_cast<size_t>(srcWidth) * 3));
    if (!row)
    {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }

    rgb888.resize(
        static_cast<size_t>(srcWidth) * static_cast<size_t>(srcHeight) * 3);

    while (cinfo.output_scanline < cinfo.output_height)
    {
        JDIMENSION scanline = cinfo.output_scanline;
        jpeg_read_scanlines(&cinfo, &row, 1);
        size_t destOffset =
            static_cast<size_t>(scanline) * static_cast<size_t>(srcWidth) * 3;
        // Explicit bound (redundant with output_height == srcHeight, but
        // keeps this call self-evidently safe and logs instead of silently
        // corrupting/skip if that assumption is ever violated).
        if (destOffset + static_cast<size_t>(srcWidth) * 3 > rgb888.size())
        {
            log<level::ERR>("JPEG scanline write out of bounds during decode");
            break;
        }
        memcpy(rgb888.data() + destOffset, row,
               static_cast<size_t>(srcWidth) * 3);
    }

    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    free(row);
    row = nullptr;

    // Nearest-neighbor resample to the target (video) resolution -- a
    // static placeholder doesn't need high-quality scaling, and this
    // avoids requiring the asset to exactly match the live resolution.
    rgb565Out.resize(static_cast<size_t>(width) * static_cast<size_t>(height) *
                     sizeof(uint16_t));
    uint16_t* dst = reinterpret_cast<uint16_t*>(rgb565Out.data());

    for (int y = 0; y < height; ++y)
    {
        int srcY = (y * srcHeight) / height;
        if (srcY >= srcHeight)
            srcY = srcHeight - 1;
        const uint8_t* srcRow =
            rgb888.data() + static_cast<size_t>(srcY) * srcWidth * 3;
        uint16_t* dstRow = dst + static_cast<size_t>(y) * width;

        for (int x = 0; x < width; ++x)
        {
            int srcX = (x * srcWidth) / width;
            if (srcX >= srcWidth)
                srcX = srcWidth - 1;
            const uint8_t* px = srcRow + static_cast<size_t>(srcX) * 3;
            dstRow[x] = static_cast<uint16_t>(
                ((px[0] >> 3) << 11) | ((px[1] >> 2) << 5) | (px[2] >> 3));
        }
    }

    return true;
}
#endif // NUVOTON_ENABLED

} // namespace ikvm
