#include "common.h"
#include "network/TcpSocket.h"
#include "network/TcpListeningSocket.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <climits>
#include <string>
#include <iostream>
#include <optional>
#include <chrono>

#ifdef WINDOWS
#else
#include <unistd.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <poll.h>
#include <fcntl.h>
#include <errno.h>
#endif


#ifdef MSVC
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "Iphlpapi.lib")
#endif


using namespace Gicame;


static bool setNonBlocking(const SocketDescriptor fd, const bool nonBlocking) {
#ifdef WINDOWS
	u_long mode = nonBlocking ? 1u : 0u;
	return ioctlsocket(fd, FIONBIO, &mode) == 0;
#else
	const int flags = fcntl(fd, F_GETFL, 0);
	if (flags < 0)
		return false;
	return fcntl(fd, F_SETFL, nonBlocking ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK)) == 0;
#endif
}


TcpListeningSocket::TcpListeningSocket(const InternetProtocolVersion ipv) :
	sockfd(0),
	listening(false)
{
	sin_family = (ipv == InternetProtocolVersion::IPv4 ? AF_INET : AF_INET6);
}

// Do not close the socket in the destructor unless the class is "NOT_COPYABLE"!!
// If you close it here and your instance can be copied you will spend the entire day looking for
// bugs... Just like I did...
// When you copy an instance, the old one will have an invalid socketfd as a private data member!
TcpListeningSocket::~TcpListeningSocket() {
	this->close();
}

bool TcpListeningSocket::listenTo(const uint16_t port, const uint16_t backlog) {
	if (listening)
		throw RUNTIME_ERROR("Socket already in listening state");

	int errorCode;

	#ifdef WINDOWS

	// I'm going to copy all the procedure from the Microsoft offcial documentation
	startWsaIfNeeded();
	struct addrinfo *result = NULL;
    struct addrinfo hints;
	ZeroMemory(&hints, sizeof(hints));
    hints.ai_family = this->sin_family;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    hints.ai_flags = AI_PASSIVE;
	// Resolve the server address and port
	std::string portString = std::to_string(port);
    errorCode = getaddrinfo(NULL, portString.c_str(), &hints, &result);
    if(errorCode != 0) {
		throw RUNTIME_ERROR("getaddrinfo(...) failed");
    }

	sockfd = socket(result->ai_family, result->ai_socktype, result->ai_protocol);
    if(sockfd == INVALID_SOCKET) {
        freeaddrinfo(result);
        WSACleanup();
        throw RUNTIME_ERROR("socket(...) failed");
    }

	errorCode = bind(sockfd, result->ai_addr, (int)result->ai_addrlen);
    if(errorCode == SOCKET_ERROR) {
        freeaddrinfo(result);
        closesocket(sockfd);
        WSACleanup();
        throw RUNTIME_ERROR("bind(...) failed");
    }

    freeaddrinfo(result);

    errorCode = listen(sockfd, backlog);
    if (errorCode == SOCKET_ERROR) {
        closesocket(sockfd);
        WSACleanup();
        throw RUNTIME_ERROR("listen(...) failed");
    }

	#else

	sockfd = socket(sin_family, SOCK_STREAM, 0);
	if (sockfd < 0) {
		throw RUNTIME_ERROR("socket(...) failed");
    }

	//The bind procedure is different if IPv4 or IPv6 is used
	if (sin_family == AF_INET) {

		//IPv4 case
		struct sockaddr_in myAddr;
		memset(&myAddr, 0x00, sizeof(myAddr));
		myAddr.sin_family = AF_INET;
		myAddr.sin_addr.s_addr = INADDR_ANY;
		myAddr.sin_port = htons(port);
		errorCode = bind(sockfd, (struct sockaddr*) &myAddr, sizeof(myAddr));
		if(errorCode < 0) {
			::close(sockfd);
			throw RUNTIME_ERROR("bind(...) failed");
		}

	} else {

		//IPv6 case
		struct sockaddr_in6 myAddr;
		memset(&myAddr, 0x00, sizeof(myAddr));
		myAddr.sin6_family = AF_INET6;
		myAddr.sin6_addr = in6addr_any;
		myAddr.sin6_port = htons(port);
		errorCode = bind(sockfd, (struct sockaddr*) &myAddr, sizeof(myAddr));
		if(errorCode < 0) {
			::close(sockfd);
			throw RUNTIME_ERROR("bind(...) failed");
		}

	}

	errorCode = listen(sockfd,backlog);
	if (errorCode < 0) {
        ::close(sockfd);
        throw RUNTIME_ERROR("listen(...) failed");
    }

	#endif

	listening = true;

	return listening;
}

TcpSocket TcpListeningSocket::acceptRequest() {
	SocketDescriptor newsockfd = accept(sockfd, NULL, NULL);

	#ifdef WINDOWS
	if(newsockfd == INVALID_SOCKET)
	#else
	if(newsockfd < 0)
	#endif
		throw RUNTIME_ERROR("accept(...) failed");

	return TcpSocket::fromSockfd(newsockfd, SocketStatus::CONNECTED, sin_family);
}

std::optional<TcpSocket> TcpListeningSocket::acceptRequest(const std::chrono::milliseconds timeout) {
	// A client resetting its connection between poll() and accept() empties the queue, and a
	// blocking accept() would then wait past the timeout. Non-blocking only within this call.
	if (!setNonBlocking(sockfd, true))
		throw RUNTIME_ERROR("Unable to make the socket non-blocking");

	// Act as a scope guard
	struct BlockingRestorer {
		SocketDescriptor fd;
		~BlockingRestorer() { setNonBlocking(fd, false); }
	} restorer{ sockfd };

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
			return std::nullopt;

		if (ready < 0) {
			#ifndef WINDOWS
			if (errno == EINTR)
				continue;
			#endif
			throw RUNTIME_ERROR("poll(...) failed");
		}

		const SocketDescriptor newsockfd = accept(sockfd, NULL, NULL);

		#ifdef WINDOWS
		if (newsockfd == INVALID_SOCKET) {
			const int error = WSAGetLastError();
			if (error == WSAEWOULDBLOCK || error == WSAECONNRESET)
				continue;  // The connection went away after poll()
			throw RUNTIME_ERROR("accept(...) failed");
		}
		#else
		if (newsockfd < 0) {
			if (errno == EAGAIN || errno == EWOULDBLOCK || errno == ECONNABORTED || errno == EINTR)
				continue;  // The connection went away after poll(), or a signal arrived
			throw RUNTIME_ERROR("accept(...) failed");
		}
		#endif

		// Built first, so that the descriptor is closed if the next step throws.
		TcpSocket accepted = TcpSocket::fromSockfd(newsockfd, SocketStatus::CONNECTED, sin_family);

		// Windows, macOS and BSD pass the non-blocking mode on to the accepted socket, Linux
		// does not: TcpSocket expects a blocking one everywhere.
		if (!setNonBlocking(newsockfd, false))
			throw RUNTIME_ERROR("Unable to make the accepted socket blocking");

		return std::optional<TcpSocket>(std::move(accepted));
	}
}

void TcpListeningSocket::close() {
	if(sockfd > 0) {
		#ifdef WINDOWS
		closesocket(sockfd);
		#else
		::close(sockfd);
		#endif
		sockfd = 0;
	}
	listening = false;
}
