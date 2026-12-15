#pragma once

#include <rfb/rfb.h>

#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>

namespace ikvm
{
/*
 * data type to hold output report from USB device
 * as of now the first three bits are used by USB
 * device. (AMI Extension)
 */
typedef union
{
    uint8_t Byte;
    struct
    {
        uint8_t NumLock:1;
        uint8_t CapsLock:1;
        uint8_t ScrollLock:1;
        uint8_t Compose:1;
        uint8_t Kana:1;
        uint8_t Constant:3;
    };
} LEDData_t;

/* @brief Initial value of Host LED state In Server*/
constexpr uint8_t INITIAL_LED_STATE = 0xFF;

/* @brief Bounded wait (ms) for the host LED report after a lock-key change */
constexpr int HOST_LED_READ_TIMEOUT_MS = 50;

/* @brief Max queued host LED reports drained per read so a stale backlog
 * value is never mistaken for the current host state */
constexpr int HOST_LED_DRAIN_MAX = 8;

/*
 * @class Input
 * @brief Receives events from RFB clients and sends reports to the USB input
 *        device
 */
class Input
{
  public:
#ifndef NUVOTON_ENABLED
    /*
     * @brief Constructs Input object
     *
     * @param[in] kbdPath - Path to the USB keyboard device
     * @param[in] ptrPath - Path to the USB mouse device
     * @param[in] udc - Name of UDC
     */
    Input(const std::string& kbdPath, const std::string& ptrPath,
          const std::string& udc);
#else
    /*
     * @brief Constructs Input object
     *
     * @param[in] kbdPath - Path to the USB keyboard device
     * @param[in] ptrPath - Path to the USB mouse device
     */
    Input(const std::string& kbdPath, const std::string& ptrPath);
#endif
    ~Input();
    Input(const Input&) = default;
    Input& operator=(const Input&) = default;
    Input(Input&&) = default;
    Input& operator=(Input&&) = default;

#ifdef TEST
    Input() :
        keyboardFd(-1), pointerFd(-1), keyboardReport{0}, pointerReport{0},
        keyboardPath{}, pointerPath{}, udcName{},
        keyboardLedState{INITIAL_LED_STATE}
    {}
#endif

    /* @brief Connects HID gadget to host */
    void connect();
    /* @brief Disconnects HID gadget from host */
    void disconnect();
    /*
     * @brief RFB client key event handler
     *
     * @param[in] down - Boolean indicating whether key is pressed or not
     * @param[in] key  - Key code
     * @param[in] cl   - Handle to the RFB client
     */
    static void keyEvent(rfbBool down, rfbKeySym key, rfbClientPtr cl);
    /*
     * @brief RFB client pointer event handler
     *
     * @param[in] buttonMask - Bitmask indicating which buttons have been
     *                         pressed
     * @param[in] x          - Pointer x-coordinate
     * @param[in] y          - Pointer y-coordinate
     * @param[in] cl         - Handle to the RFB client
     */
    static void pointerEvent(int buttonMask, int x, int y, rfbClientPtr cl);

    /* @brief Sends a wakeup data packet to the USB input device */
    void sendWakeupPacket();

    /* @brief getter method for keyboardLedState (AMI Extension) */
    int getkeyboardLedState();

#ifdef TEST
    void setTestKeyboardFd(int fd)
    {
        keyboardFd = fd;
    }
    void setTestPointerFd(int fd)
    {
        pointerFd = fd;
    }
    static uint8_t testKeyToScancode(rfbKeySym key)
    {
        return keyToScancode(key);
    }
    bool testWriteKeyboard(const uint8_t* report)
    {
        return writeKeyboard(report);
    }
    void testWritePointer(const uint8_t* report)
    {
        writePointer(report);
    }
#endif

  private:
    static constexpr int NUM_MODIFIER_BITS = 4;
    static constexpr int KEY_REPORT_LENGTH = 8;
    static constexpr int PTR_REPORT_LENGTH = 6;

    /* @brief HID modifier bits mapped to shift and control key codes */
    static constexpr uint8_t shiftCtrlMap[NUM_MODIFIER_BITS] = {
        0x02, // left shift
        0x20, // right shift
        0x01, // left control
        0x10  // right control
    };
    /* @brief HID modifier bits mapped to meta and alt key codes */
    static constexpr uint8_t metaAltMap[NUM_MODIFIER_BITS] = {
        0x08, // left meta
        0x80, // right meta
        0x04, // left alt
        0x40  // right alt
    };
    /* @brief Path to the HID gadget UDC */
    static constexpr const char* OBMC_HID_PATH_node0 =
        "/sys/kernel/config/usb_gadget/obmc_hid/UDC";
#ifdef MULTI_HOST_DEFAULT_MODE
    static constexpr const char* OBMC_HID_PATH_node1 =
        "/sys/kernel/config/usb_gadget/obmc_hid1/UDC";
#endif
    /* @brief Path to the USB virtual hub */
#ifdef NUVOTON_ENABLED
    static constexpr const char* usbVirtualHubPath =
        "/sys/bus/platform/devices/f0830000.udc";
#else
    static constexpr const char* usbVirtualHubPath =
        "/sys/bus/platform/devices/1e6a0000.usb-vhub";
#endif
    /* @brief Path to the AST2700 A0 and A1 USB virtual hub */
    static constexpr const char* usbVirtualHubPath2700A0 =
        "/sys/bus/platform/devices/12011000.usb-vhub";
    /* @brief Path to Venice single node and dual node0 USB virtual hub */
    static constexpr const char* usbVirtualHubPath2700A1_node0 =
        "/sys/bus/platform/devices/12060000.usb-vhub";
#ifdef MULTI_HOST_DEFAULT_MODE
    /* Node 1 - Venice platform (12021000) */
    static constexpr const char* usbVirtualHubPath2700A1_node1 =
        "/sys/bus/platform/devices/12021000.usb-vhub";
    /* Node 1 - EVB platform (12062000) */
    static constexpr const char* usbVirtualHubPath2700A1_node1b =
        "/sys/bus/platform/devices/12062000.usb-vhub";
#endif
    /* @brief Retry limit for writing an HID report */
    static constexpr int HID_REPORT_RETRY_MAX = 5;
    /*
     * @brief Translates a RFB-specific key code to HID modifier bit
     *
     * @param[in] key - key code
     */
    static uint8_t keyToMod(rfbKeySym key);
    /*
     * @brief Translates a RFB-specific key code to HID scancode
     *
     * @param[in] key - key code
     */
    static uint8_t keyToScancode(rfbKeySym key);

    /*
     * @brief Reads the Host keyboard-output report
     * & updates the hostkeyboardLEDState. (AMI Extension)
     *
     * @param[in] waitMs - max time to wait for a host LED report; 0 = poll
     */
    int readKeyBoardOutReport(int waitMs = 0);

    bool writeKeyboard(const uint8_t* report);
    void writePointer(const uint8_t* report);

    /* @brief Taps a host lock key so the host LED converges to the client */
    void sendLockKeyTap(uint8_t scancode);

    /* @brief File descriptor for the USB keyboard device */
    int keyboardFd;
    /* @brief File descriptor for the USB mouse device */
    int pointerFd;
    /* @brief Data for keyboard report */
    uint8_t keyboardReport[KEY_REPORT_LENGTH];
    /* @brief Data for pointer report */
    uint8_t pointerReport[PTR_REPORT_LENGTH];
    /* @brief Path to the USB keyboard device */
    std::string keyboardPath;
    /* @brief Path to the USB mouse device */
    std::string pointerPath;
    /* @brief Name of UDC */
    std::string udcName;
    /* @brief Holds the KeyboardLED state of Host (AMI Extension) */
    LEDData_t keyboardLedState;
    /* @brief Path to the HID gadget UDC */
    std::string hidUdcPath;
    /*
     * @brief Mapping of RFB key code to report data index to keep track
     *        of which keys are down
     */
    std::map<int, int> keysDown;
    /* @brief Handle of the HID gadget UDC */
    std::ofstream hidUdcStream;
    /* @brief Mutex for sending keyboard reports */
    std::mutex keyMutex;
    /* @brief Mutex for sending pointer reports */
    std::mutex ptrMutex;
    /* @brief Mutex for key events */
    std::mutex keyEventMutex;
};

} // namespace ikvm
