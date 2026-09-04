/*
 * ****************************************************************************
 *
 * AMI Extension of Input Class
 * Filename : ikvm_input_ami.cpp
 *
 * @brief AMI Extension of Input Class to support various Feature
 * Implementation.
 *
 *
 * Author: Amlana Bhuyan [amlanab@ami.com]
 *
 * ****************************************************************************
 */
#include "ami/include/ikvm_utils.hpp"
#include "ikvm_input.hpp"

#include <phosphor-logging/log.hpp>
#include <xyz/openbmc_project/Common/File/error.hpp>

namespace ikvm
{
using namespace phosphor::logging;
using namespace sdbusplus::xyz::openbmc_project::Common::File::Error;

int Input::readKeyBoardOutReport(int waitMs)
{
    char buf[KEY_REPORT_LENGTH] = {0};
    int ret = 0;
    int cmd_len = -1;

    if (keyboardFd < 0)
    {
        log<level::ERR>("Keyboard fd not open",
                        entry("PATH=%s", keyboardPath.c_str()));
        return -1;
    }

    fd_set rfds;
    struct timeval tv;

    for (int pass = 0; pass < HOST_LED_DRAIN_MAX; ++pass)
    {
        tv.tv_sec = (pass == 0) ? waitMs / 1000 : 0;
        tv.tv_usec = (pass == 0) ? (waitMs % 1000) * 1000 : 0;

        FD_ZERO(&rfds);
        FD_SET(keyboardFd, &rfds);
        ret = select(keyboardFd + 1, &rfds, NULL, NULL, &tv);

        if (ret < 0)
        {
            log<level::ERR>("select() : ", entry("ERROR=%s", strerror(errno)));
            return -errno;
        }
        if (ret == 0 || !FD_ISSET(keyboardFd, &rfds))
        {
            break;
        }

        cmd_len = read(keyboardFd, buf, KEY_REPORT_LENGTH - 1);
        if (cmd_len < 0)
        {
            if (errno == EAGAIN || errno == EWOULDBLOCK)
            {
                break;
            }
            log<level::ERR>("Failed to read keyboard report",
                            entry("ERROR=%s", strerror(errno)));
            return -errno;
        }

        keyboardLedState.Byte = static_cast<uint8_t>(buf[0]);
    }
    log<level::DEBUG>(
        "\n === keyboardLedState === \n",
        entry("keyboardLedState:%2x", keyboardLedState.Byte),
        entry("NumLock : %s  ",
              (std::string{(keyboardLedState.NumLock ? "ON" : "OFF")}).c_str()),
        entry(
            "CapsLock : %s  ",
            (std::string{(keyboardLedState.CapsLock ? "ON" : "OFF")}).c_str()),
        entry("ScrollLock : %s\n",
              (std::string{(keyboardLedState.ScrollLock ? "ON" : "OFF")})
                  .c_str()));

    return cmd_len;
}

int Input::getkeyboardLedState()
{
    return keyboardLedState.Byte;
}

} // namespace ikvm
