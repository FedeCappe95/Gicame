#include "common.h"
#include "network/TcpSocket.h"
#include "os/ErrorHandling.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <climits>
#include <chrono>

#ifdef WINDOWS
#else
#include <unistd.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <poll.h>
#include <errno.h>
#include <codecvt>
#endif


#ifdef MSVC
#pragma comment(lib, "ws2_32.lib")
#endif


using namespace Gicame;


// Writing to a socket closed by the peer raises SIGPIPE on POSIX, which kills the process before
// send() can report the error. Where send() has no MSG_NOSIGNAL (Apple), the socket must opt out.
#if defined(MSG_NOSIGNAL)
static constexpr int SEND_FLAGS = MSG_NOSIGNAL;
#else
static constexpr int SEND_FLAGS = 0;
#endif

static void disableSigPipe(const SocketDescriptor sockfd) {
#if !defined(MSG_NOSIGNAL) && defined(SO_NOSIGPIPE)
	const int on = 1;
	setsockopt(sockfd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#else
	UNUSED(sockfd);
#endif
}


TcpSocket::TcpSocket(
	const SocketDescriptor sockfd, const SocketStatus socketStatus, const short sin_family
) : 
	sockfd(sockfd), socketStatus(socketStatus), sin_family(sin_family), flagReceptionBlocking(false),
	flagRetryOnInterrupt(false)
{
	disableSigPipe(sockfd);
}

TcpSocket::TcpSocket(const InternetProtocolVersion ipv) :
	sockfd(INVALID_SOCKET_DESCRIPTOR),
	socketStatus(SocketStatus::CLOSED),
	flagReceptionBlocking(false),
	flagRetryOnInterrupt(false)
{
	#ifdef WINDOWS
	Gicame::startWsaIfNeeded();
	#endif
	sin_family = (ipv == InternetProtocolVersion::IPv4 ? AF_INET : AF_INET6);
	sockfd = socket(sin_family, SOCK_STREAM, 0);
	if (sockfd == INVALID_SOCKET_DESCRIPTOR)
		throw RUNTIME_ERROR("Invalid sockfd");
	disableSigPipe(sockfd);
}

TcpSocket::TcpSocket(TcpSocket&& other) noexcept :
	sockfd(other.sockfd),
	socketStatus(other.socketStatus),
	sin_family(other.sin_family),
	flagReceptionBlocking(other.flagReceptionBlocking),
	flagRetryOnInterrupt(other.flagRetryOnInterrupt)
{
	other.sockfd = INVALID_SOCKET_DESCRIPTOR;  // Prevent close() on destructor
}

// Do not close the socket in the destructor unless the TcpSocket is "NOT_COPYABLE"!!
// If you close it here and your TcpSocket can be copied you will spend the entire day looking for
// bugs... Just like I did...
// When you copy a TcpSocket, the old one will have an invalid socketfd as a private data member!
// In this implementation, TcpSocket is "NOT_COPYABLE", so it's safe (and required) to
// close the socket here.
TcpSocket::~TcpSocket() {
	this->close();
}

void TcpSocket::renewSocket() {
	// After a failed connect() the state of a socket is unspecified (POSIX): another attempt
	// needs a new one.
	close();
	sockfd = socket(sin_family, SOCK_STREAM, 0);
	if (sockfd == INVALID_SOCKET_DESCRIPTOR)
		throw RUNTIME_ERROR("Invalid sockfd: " + Error::getLastErrorAsString());
	disableSigPipe(sockfd);
}

bool TcpSocket::connectToHost(const std::string& host, const uint16_t port) {
	if (isConnected())
		throw RUNTIME_ERROR("Already connected socket");

	if (sin_family == AF_INET) {
		const std::vector<IPv4> addresses = IPv4::resolve(host);
		for (size_t i = 0; i < addresses.size(); ++i) {
			if (i > 0)
				renewSocket();
			if (connectTo(addresses[i], port))
				return true;
		}
	}
	else if (sin_family == AF_INET6) {
		const std::vector<IPv6> addresses = IPv6::resolve(host);
		for (size_t i = 0; i < addresses.size(); ++i) {
			if (i > 0)
				renewSocket();
			if (connectTo(addresses[i], port))
				return true;
		}
	}
	else {
		throw RUNTIME_ERROR("Invalid sin_family");
	}

	return false;
}

bool TcpSocket::connectTo(const std::string& ip, const uint16_t port) {
	if (isConnected())
		throw RUNTIME_ERROR("Already connected socket");

	if (sin_family == AF_INET)
		return connectTo(IPv4(ip), port);
	else if (sin_family == AF_INET6)
		return connectTo(IPv6(ip), port);
	else
		throw RUNTIME_ERROR("Invalid sin_family");
}

bool TcpSocket::connectTo(const IPv4& ip, const uint16_t port) {
	if (isConnected())
		throw RUNTIME_ERROR("Already connected socket");

	if (sin_family != AF_INET)
		throw RUNTIME_ERROR("Trying to connect to a IPv4 using a IPv6 socket");

	struct sockaddr_in serverAddr;
	memset(&serverAddr, 0x00, sizeof(serverAddr));
	serverAddr.sin_family = sin_family;
	serverAddr.sin_port = htons(port);
	serverAddr.sin_addr = ip.toInAddr();
	int connectionStatus = connect(sockfd, (struct sockaddr*)&serverAddr, sizeof(serverAddr));
	socketStatus = connectionStatus == 0 ? SocketStatus::CONNECTED : SocketStatus::SS_ERROR;

	return isConnected();
}

bool TcpSocket::connectTo(const IPv6& ip, const uint16_t port) {
	if (isConnected())
		throw RUNTIME_ERROR("Already connected socket");

	if (sin_family != AF_INET6)
		throw RUNTIME_ERROR("Trying to connect to a IPv6 using a IPv4 socket");

	struct sockaddr_in6 serverAddr;
	memset(&serverAddr, 0x00, sizeof(serverAddr));
	serverAddr.sin6_family = sin_family;
	serverAddr.sin6_port = htons(port);
	serverAddr.sin6_addr = ip.toIn6Addr();
	int connectionStatus = connect(sockfd, (struct sockaddr*)&serverAddr, sizeof(serverAddr));
	socketStatus = connectionStatus == 0 ? SocketStatus::CONNECTED : SocketStatus::SS_ERROR;

	return isConnected();
}

size_t TcpSocket::send(const void* buffer, const size_t size) {
	if (size > static_cast<size_t>(INT_MAX))
		throw RUNTIME_ERROR("Size too big");

	if (!isConnected())
		throw RUNTIME_ERROR("Socket not connected");

	#ifdef WINDOWS
	int actuallySent = ::send(sockfd, (const char*)buffer, (int)size, SEND_FLAGS);
	#else
	int actuallySent = ::send(sockfd, buffer, size, SEND_FLAGS);
	// A signal handler interrupting send() before any data went out is not a socket error.
	while (actuallySent < 0 && errno == EINTR && flagRetryOnInterrupt)
		actuallySent = ::send(sockfd, buffer, size, SEND_FLAGS);
	#endif

	if (actuallySent < 0) {
		const std::string reason = Error::getLastErrorAsString();
		socketStatus = SocketStatus::SS_ERROR;
		throw RUNTIME_ERROR("Error sending socket data: " + reason);
	}

	return static_cast<size_t>(actuallySent);
}

size_t TcpSocket::receive(void* buffer, const size_t size) {
	if (size > static_cast<size_t>(INT_MAX))
		throw RUNTIME_ERROR("Receiving too much");

	if (!isConnected())
		throw RUNTIME_ERROR("Socket not connected");

	const int flags = flagReceptionBlocking ? MSG_WAITALL : 0;
	#ifdef WINDOWS
	int actuallyReceived = recv(sockfd, (char*)buffer, (int)size, flags);
	#else
	int actuallyReceived = recv(sockfd, buffer, size, flags);
	// A signal handler interrupting recv() before any data arrived is not a socket error.
	while (actuallyReceived < 0 && errno == EINTR && flagRetryOnInterrupt)
		actuallyReceived = recv(sockfd, buffer, size, flags);
	#endif

	if (actuallyReceived < 0) {
		const std::string reason = Error::getLastErrorAsString();
		socketStatus = SocketStatus::SS_ERROR;
		throw RUNTIME_ERROR("Error receiving socket data: " + reason);
	}

	// For a non-empty request, 0 means the peer has closed the connection: marking it makes the
	// next receive() throw, instead of returning 0 forever to callers looping until they have all
	// the bytes they expect.
	if (actuallyReceived == 0 && size > 0u)
		socketStatus = SocketStatus::CLOSED;

	return static_cast<size_t>(actuallyReceived);
}

void TcpSocket::close() {
	// 0 is a valid descriptor on POSIX (e.g. once stdin is closed), so it cannot mean "none".
	if (sockfd != INVALID_SOCKET_DESCRIPTOR) {
		#ifdef WINDOWS
		closesocket(sockfd);
		#else
		::close(sockfd);
		#endif
		sockfd = INVALID_SOCKET_DESCRIPTOR;
	}
	socketStatus = SocketStatus::CLOSED;
}

bool TcpSocket::shutdown() {
	// close() from another thread does not wake a blocked recv() on Linux, and the descriptor
	// could be reused while still in use; shutdown() wakes it and leaves the descriptor alone.
	#ifdef WINDOWS
	return ::shutdown(sockfd, SD_BOTH) == 0;
	#else
	return ::shutdown(sockfd, SHUT_RDWR) == 0;
	#endif
}

bool TcpSocket::waitReadable(const std::chrono::milliseconds timeout) const {
	const auto deadline = std::chrono::steady_clock::now() + timeout;
	while (true) {
		const long long remainingMs = std::chrono::duration_cast<std::chrono::milliseconds>(
			deadline - std::chrono::steady_clock::now()
		).count();
		const int pollTimeoutMs = remainingMs < 0 ? 0 : (remainingMs > INT_MAX ? INT_MAX : static_cast<int>(remainingMs));

		pollfd pfd = {};
		pfd.fd = sockfd;
		pfd.events = POLLIN;
		#ifdef WINDOWS
		const int ready = WSAPoll(&pfd, 1, pollTimeoutMs);
		#else
		const int ready = poll(&pfd, 1, pollTimeoutMs);
		#endif

		if (ready == 0)
			return false;
		if (ready < 0) {
			#ifndef WINDOWS
			if (errno == EINTR)
				continue;
			#endif
			throw RUNTIME_ERROR("poll(...) failed");
		}
		if (pfd.revents & POLLNVAL)
			throw RUNTIME_ERROR("Invalid socket");

		// POLLHUP and POLLERR also mean that receive() will not block: it returns 0 or reports
		// the error, and the caller needs to see that rather than wait forever.
		return true;
	}
}

size_t TcpSocket::availableBytes() const {
	#ifdef WINDOWS
	u_long count = 0u;
	if (ioctlsocket(sockfd, FIONREAD, &count) != 0)
		throw RUNTIME_ERROR("ioctlsocket(FIONREAD) failed");
	#else
	int count = 0;
	if (ioctl(sockfd, FIONREAD, &count) != 0 || count < 0)
		throw RUNTIME_ERROR("ioctl(FIONREAD) failed");
	#endif
	return static_cast<size_t>(count);
}

bool TcpSocket::isConnected() const {
	return socketStatus == SocketStatus::CONNECTED;
}

TcpSocket TcpSocket::fromSockfd(SocketDescriptor sockfd, const SocketStatus socketStatus, const short sin_family) {
	if (sockfd == INVALID_SOCKET_DESCRIPTOR)
		throw RUNTIME_ERROR("Invalid sockfd");

	return TcpSocket(sockfd, socketStatus, sin_family);
}

IPv4 TcpSocket::getPeerIPv4() const {
	if (sin_family != AF_INET)
		throw RUNTIME_ERROR("Socket is not IPv4");

    struct sockaddr_in addr;
    socklen_t addr_size = sizeof(addr);
    if(getpeername(sockfd, (struct sockaddr *)&addr, &addr_size) < 0)
        throw RUNTIME_ERROR("getpeername(...) falied");
	return IPv4((uint32_t)addr.sin_addr.s_addr);
}

void TcpSocket::setReceptionBlocking(const bool rb) {
	flagReceptionBlocking = rb;
}

void TcpSocket::setRetryOnInterrupt(const bool roi) {
	flagRetryOnInterrupt = roi;
}

bool TcpSocket::getSockOptions(const int level, const int optname, void* outValue, const uint32_t outValueSize) const {
	#ifdef WINDOWS
	if(outValueSize > static_cast<uint32_t>(INT_MAX))
		throw RUNTIME_ERROR("outValueSize too large. Winsock2 take an integer, max value is INT_MAX");
	#endif

	// getsockopt writes back the actual length: it needs a variable of its own, not the const
	// parameter, whose modification would be undefined behaviour.
	#ifdef WINDOWS
	int length = static_cast<int>(outValueSize);
	#else
	socklen_t length = static_cast<socklen_t>(outValueSize);
	#endif

	int success = getsockopt(
		sockfd, level, optname,
		#ifdef WINDOWS
		(char*)outValue, &length
		#else
		outValue, &length
		#endif
	);

	return success == 0;
}

bool TcpSocket::setSockOptions(const int level, const int optname, const void* inValue, const uint32_t inValueSize) {
	#ifdef WINDOWS
	if(inValueSize > static_cast<uint32_t>(INT_MAX))
		throw RUNTIME_ERROR("inValueSize too large. Winsock2 take an integer, max value is INT_MAX");
	#endif

	int success = setsockopt(
		sockfd, level, optname,
		#ifdef WINDOWS
		(const char*)inValue, (int)inValueSize
		#else
		inValue, (socklen_t)inValueSize
		#endif
	);

	return success == 0;
}
