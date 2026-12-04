#include <sstream>
#include <iomanip>
#include <memory>
#include "common.h"
#include "network/NetworkDefinitions.h"
#include "network/NetworkUtility.h"
#include "os/ErrorHandling.h"

#ifdef WINDOWS
#include <Ws2tcpip.h>
#ifndef MINGW           //With MSVC2019 we need ip2string.h that is from the Windows SDK Kit
#include <ip2string.h>  //With MinGW everything is in ws2rcpip.h
#endif
#else
#include <unistd.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <netinet/in.h>
#endif

#include <cstring>


#ifdef WINDOWS
#pragma comment(lib, "ws2_32.lib")
#endif


using namespace Gicame;


using AddressList = std::unique_ptr<struct addrinfo, decltype(&freeaddrinfo)>;

// getaddrinfo() restricted to one family. Throws when host has no address of that family.
static AddressList lookUpHost(const std::string& host, const int family) {
    #ifdef WINDOWS
    startWsaIfNeeded();
    #endif

    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = family;
    hints.ai_socktype = SOCK_STREAM;  // One entry per address, instead of one per socket type

    struct addrinfo* list = nullptr;
    const int errorCode = getaddrinfo(host.c_str(), nullptr, &hints, &list);
    if (errorCode != 0) {
        // getaddrinfo reports through its own codes on POSIX, through the socket error on Windows
        #ifdef WINDOWS
        const std::string reason = Error::getLastErrorAsString();
        #else
        const std::string reason = (errorCode == EAI_SYSTEM) ? Error::getLastErrorAsString() : gai_strerror(errorCode);
        #endif
        throw RUNTIME_ERROR("Unable to resolve " + host + ": " + reason);
    }
    return AddressList(list, &freeaddrinfo);
}


IPv4::IPv4(const std::string& strValue) : value{} {
    // inet_pton returns 0 for a malformed address (a host name included) and leaves value alone
    if (inet_pton(AF_INET, strValue.c_str(), (void*)&value) != 1)
        throw RUNTIME_ERROR("Invalid IPv4 address: " + strValue);
}

std::vector<IPv4> IPv4::resolve(const std::string& host) {
    const AddressList list = lookUpHost(host, AF_INET);
    std::vector<IPv4> addresses;
    for (const struct addrinfo* entry = list.get(); entry; entry = entry->ai_next) {
        const struct sockaddr_in* const address = reinterpret_cast<const struct sockaddr_in*>(entry->ai_addr);
        addresses.emplace_back(static_cast<uint32_t>(address->sin_addr.s_addr));
    }
    return addresses;
}

std::string IPv4::toString() const {
    char strBuffer[128] = { 0 };
    inet_ntop(AF_INET, &value, strBuffer, sizeof(strBuffer));
    return std::string(strBuffer);
}

in_addr IPv4::toInAddr() const {
    in_addr addr;
    addr.s_addr = value;
    return addr;
}

std::string MacAddress::toString() const {
    std::stringstream ss;
    ss << std::hex;

    uint64_t tempValue = value;
    for (size_t i = 0; i < 5u; ++i, tempValue >>= 8)
        ss << std::setfill('0') << std::setw(2) << (unsigned int)(tempValue & 0xFFull) << ":";
    ss << std::setfill('0') << std::setw(2) << (unsigned int)(tempValue & 0xFFull);

    return ss.str();
}

IPv6::IPv6(const std::string& strValue) : value{} {
    if (inet_pton(AF_INET6, strValue.c_str(), (void*)&value) != 1)
        throw RUNTIME_ERROR("Invalid IPv6 address: " + strValue);
}

std::vector<IPv6> IPv6::resolve(const std::string& host) {
    const AddressList list = lookUpHost(host, AF_INET6);
    std::vector<IPv6> addresses;
    for (const struct addrinfo* entry = list.get(); entry; entry = entry->ai_next) {
        const struct sockaddr_in6* const address = reinterpret_cast<const struct sockaddr_in6*>(entry->ai_addr);
        IPv6 ipv6;
        std::memcpy(ipv6.value.data(), &address->sin6_addr, ipv6.value.size());
        addresses.push_back(ipv6);
    }
    return addresses;
}

std::string IPv6::toString() const {
    char strBuffer[128] = { 0 };
    inet_ntop(AF_INET6, &value, strBuffer, sizeof(strBuffer));
    return std::string(strBuffer);
}

in6_addr IPv6::toIn6Addr() const {
    return *((in6_addr*)this);
}

IPv6 IPv6::fromIPv4(const IPv4& ipv4) {
    IPv6 ipv6;

    for (size_t i = 4; i < ipv6.value.size(); ++i)
        ipv6.value[i] = 0;

#ifdef MSVC
#pragma warning (push, 0)
#endif
    memcpy(ipv6.value.data(), &(ipv4.value), sizeof(ipv4.value));
#ifdef MSVC
#pragma warning (pop)
#endif

    return ipv6;
}
