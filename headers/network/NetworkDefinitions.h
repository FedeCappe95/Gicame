#ifndef __GICAME__NETWORK_DEFINITIONS_H__
#define __GICAME__NETWORK_DEFINITIONS_H__


#include "../common.h"
#include <array>

#ifdef WINDOWS
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netinet/in.h>
#endif
#include <string>
#include <vector>


namespace Gicame {


    /*
     * Types and enums
     */

    typedef uint32_t IPv4NetMask;

    #ifdef WINDOWS
    typedef SOCKET SocketDescriptor;
    static constexpr SocketDescriptor INVALID_SOCKET_DESCRIPTOR = INVALID_SOCKET;
    #else
    typedef int SocketDescriptor;
    static constexpr SocketDescriptor INVALID_SOCKET_DESCRIPTOR = -1;
    #endif

    enum class InternetProtocolVersion { IPv4, IPv6 };
    enum class SocketStatus { CONNECTED, CLOSED, SS_ERROR };


    /*
     * Constants
     */

    static constexpr IPv4NetMask NETMASK_32BIT = 0xFFFFFFFFU;
    static constexpr IPv4NetMask NETMASK_24BIT = 0x00FFFFFFU;
    static constexpr IPv4NetMask NETMASK_16BIT = 0x0000FFFFU;
    static constexpr IPv4NetMask NETMASK_8BIT = 0x000000FFU;


    /*
     * Struct and classes
     */

    struct GICAME_API IPv4 {
        uint32_t value;

        constexpr IPv4() : value{} {}
        constexpr IPv4(const uint32_t value) : value(value) {}
        IPv4(const std::string& strValue);
        std::string toString() const;
        in_addr toInAddr() const;
        bool matchSubnet(const IPv4& subnet, const IPv4NetMask netmask = NETMASK_24BIT) const;
        IPv4 getSubnet(const IPv4NetMask netmask = NETMASK_24BIT) const;
        IPv4 broadcastAddress(const IPv4NetMask netmask = NETMASK_24BIT) const;
        bool isBroadcastAddress(const IPv4NetMask netmask = NETMASK_24BIT) const;
        bool operator==(const IPv4& other) const;
        bool operator!=(const IPv4& other) const;

        /**
         * IPv4 addresses of host, a name or a numeric address, in the order the system gives them.
         * Blocking: it may query the DNS, with no timeout. Throws when host has no IPv4 address.
         */
        static std::vector<IPv4> resolve(const std::string& host);
	};

    struct GICAME_API IPv6 {
        std::array<uint8_t, 16> value;

        constexpr IPv6() : value{} {}
        IPv6(const std::string& strValue);
        std::string toString() const;
        in6_addr toIn6Addr() const;
        bool operator==(const IPv6& other) const;
        bool operator!=(const IPv6& other) const;
        static IPv6 fromIPv4(const IPv4& ipv4);

        /**
         * IPv6 addresses of host, as IPv4::resolve(). Throws when host has no IPv6 address.
         */
        static std::vector<IPv6> resolve(const std::string& host);
    };

	struct GICAME_API MacAddress {
        uint64_t value;

        constexpr MacAddress() : value(0x0ULL) {}
        constexpr MacAddress(const uint64_t value) : value(value) {}
        std::string toString() const;
        bool operator==(const MacAddress& other) const;
        bool operator!=(const MacAddress& other) const;
	};


    /*
     * IPv4 inline implementation
     */

    inline bool IPv4::matchSubnet(const IPv4& subnet, const IPv4NetMask netmask) const {
        return (value & netmask) == (subnet.value & netmask);
    }

    inline IPv4 IPv4::getSubnet(const IPv4NetMask netmask) const {
        return IPv4(value & netmask);
    }

    inline IPv4 IPv4::broadcastAddress(const IPv4NetMask netmask) const {
        return IPv4(value | ~netmask);
    }

    inline bool IPv4::isBroadcastAddress(const IPv4NetMask netmask) const {
        return (value & ~netmask) == ~netmask;
    }

    inline bool IPv4::operator==(const IPv4& other) const {
        return value == other.value;
    }

    inline bool IPv4::operator!=(const IPv4& other) const {
        return value != other.value;
    }


    /*
     * IPv6 inline implementation
     */

    inline bool IPv6::operator==(const IPv6& other) const {
        return value == other.value;
    }

    inline bool IPv6::operator!=(const IPv6& other) const {
        return value != other.value;
    }


    /*
     * MacAddress inline implementation
     */

    inline bool MacAddress::operator==(const MacAddress& other) const {
        return value == other.value;
    }

    inline bool MacAddress::operator!=(const MacAddress& other) const {
        return value != other.value;
    }

};


#endif
