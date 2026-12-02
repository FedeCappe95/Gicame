#ifndef __GICAME__TCPLISTENINGSOCKET_H__
#define __GICAME__TCPLISTENINGSOCKET_H__


#include <string>
#include <vector>
#include <optional>
#include <chrono>
#include "../common.h"
#include "../utils/NotCopyable.h"
#include "../interfaces/IDataExchanger.h"
#include "./NetworkUtility.h"
#include "./NetworkDefinitions.h"
#include "./TcpSocket.h"


namespace Gicame {

	class GICAME_API TcpListeningSocket {

		NOT_COPYABLE(TcpListeningSocket)

	private:
		static constexpr uint16_t DEFAULT_BACKLOG = 100u;

	private:
		SocketDescriptor sockfd;
		bool listening;
		short sin_family; //IPv4 (AF_INET) or IPv6 (AF_INET6)

	public:
		TcpListeningSocket(const InternetProtocolVersion ipv = InternetProtocolVersion::IPv4);
		~TcpListeningSocket();
		bool listenTo(const uint16_t port, const uint16_t backlog = DEFAULT_BACKLOG);
		TcpSocket acceptRequest();

		/**
		 * Accept a connection, waiting for it at most timeout.
		 * Return an empty optional when none arrives in time; throw on errors, as acceptRequest().
		 */
		std::optional<TcpSocket> acceptRequest(const std::chrono::milliseconds timeout);

		void close();

	};

};


#endif
